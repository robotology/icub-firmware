
/*
 * Copyright (C) 2017 iCub Facility - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
 * website: www.robotcub.org
 * Permission is granted to copy, distribute, and/or modify this program
 * under the terms of the GNU General Public License, version 2 or any
 * later version published by the Free Software Foundation.
 *
 * A copy of the license can be found at
 * http://www.robotcub.org/icub/license/gpl.txt
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General
 * Public License for more details
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef _EMBOT_HW_CAN_H_
#define _EMBOT_HW_CAN_H_

#include "embot_core.h"
#include "embot_hw_types.h"
#include<algorithm>

namespace embot::hw::can {
    
    struct Frame            
    {
        std::uint32_t id {0};           // 11 bits if not extended, 29 bits if extended
        std::uint8_t size {0};
        std::uint8_t filler[3] {0};     // filler[0] is the extended flag: see isextended() / setextended(). sizeof(Frame) is unchanged
        std::uint8_t data[8] {0};  
        constexpr Frame() = default;
        // the old 3-argument form still builds a standard frame, so the existing code does not change
        constexpr Frame(std::uint32_t i, std::uint8_t s, std::uint8_t *d, bool extended = false) 
            : id(i), size(std::min(s, static_cast<std::uint8_t>(8))), filler{static_cast<std::uint8_t>(extended ? 1 : 0), 0, 0}
        {
            if(nullptr != d) { std::memmove(data, d, size); }
        }
        constexpr bool isextended() const { return 0 != filler[0]; }
        constexpr void setextended(bool extended) { filler[0] = extended ? 1 : 0; }
    };
    static_assert(sizeof(Frame) == 16, "embot::hw::can::Frame must stay 16 bytes");
        
    // what is specific of CAN FD
    namespace fd {
        
        // how a given frame travels on the bus. the arbitration is always at 1 Mbps
        enum class Format : std::uint8_t 
        { 
            classic = 0,    // up to 8 bytes, data at 1 Mbps
            fd = 1,         // up to 64 bytes, data at 1 Mbps
            fdbrs = 2       // up to 64 bytes, data at the rate of Config::datarate (Bit Rate Switch)
        };
        
        // mbps8 is available only if the bsp of the board has its timing
        enum class DataRate : std::uint8_t { mbps1 = 0, mbps2 = 1, mbps4 = 2, mbps5 = 3, mbps8 = 4 };
        constexpr std::uint8_t numberofDataRates {5};
        
        // it can hold any frame, also a classic one
        struct Frame
        {
            static constexpr std::uint8_t capacity {64};
            
            std::uint32_t id {0};               // 11 bits if not extended, 29 bits if extended
            std::uint8_t size {0};              // [0, 8] or, if not classic, also 12, 16, 20, 24, 32, 48, 64
            Format format {Format::classic};
            bool extended {false};
            std::uint8_t filler {0};
            std::uint8_t data[capacity] {0};
            
            constexpr Frame() = default;
            // if s is not a valid size, it is increased to the next one and data is padded w/ zeros
            constexpr Frame(std::uint32_t i, std::uint8_t s, const std::uint8_t *d, Format f, bool ext) 
                : id(i), size(tovalidsize(s, f)), format(f), extended(ext)
            {
                const std::uint8_t n = std::min(s, size);
                for(std::uint8_t k=0; (nullptr != d) && (k<n); k++) { data[k] = d[k]; }
            }
            explicit constexpr Frame(const can::Frame &f) 
                : Frame(f.id, f.size, f.data, Format::classic, f.isextended()) {}
            
            constexpr bool isclassic() const { return Format::classic == format; }
            
            // it fills a classic frame. false if this frame is not classic: in such a case f does not change
            constexpr bool to(can::Frame &f) const
            {
                if(false == isclassic()) { return false; }
                f = can::Frame {};
                f.id = id;
                f.size = size;
                f.setextended(extended);
                for(std::uint8_t k=0; k<size; k++) { f.data[k] = data[k]; }
                return true;
            }
            
            static constexpr std::uint8_t tovalidsize(std::uint8_t s, Format f)
            {
                constexpr std::uint8_t sizes[] {12, 16, 20, 24, 32, 48, 64};
                if((s <= 8) || (Format::classic == f)) { return std::min(s, static_cast<std::uint8_t>(8)); }
                for(const std::uint8_t v : sizes) { if(s <= v) { return v; } }
                return capacity;
            }
        };
        static_assert(sizeof(Frame) == 72, "embot::hw::can::fd::Frame must stay 72 bytes");
        
        struct Config
        {
            bool enabled {false};                   // true: the peripheral also manages the CAN FD frames
            DataRate datarate {DataRate::mbps4};    // the data rate of the frames w/ Format::fdbrs
            constexpr Config() = default;
            constexpr Config(bool en, DataRate dr) : enabled(en), datarate(dr) {}
        };
        
        // false if the peripheral is a bxCAN or if the bsp of the board does not allow CAN FD
        bool supported(embot::hw::CAN p);
        
        // as above, for a given data rate. init() returns resNOK if it is false
        bool supported(embot::hw::CAN p, DataRate r);
        
    } // namespace fd {
        
    // what put() does when the tx queue is full
    enum class Overflow : std::uint8_t 
    { 
        dropoldest = 0,     // it removes the oldest frame, adds the new one and returns resOK
        refuse = 1          // it keeps the queue as it is and returns resNOK
    };
        
    struct Config
    {
        std::uint8_t txcapacity {8};
        std::uint8_t rxcapacity {8};
        embot::core::Callback ontxframe {};     // called once for each transmitted frame, by the ISR or by transmit()
        embot::core::Callback txqueueempty {};  // called when every frame is transmitted, by the ISR or by transmit()
        embot::core::Callback onrxframe {};
        bool acceptextended {false};    // true: the driver also receives frames w/ extended id (29 bits). on FDCAN the bsp must have Init.ExtFiltersNbr >= 1
        Overflow txoverflow {Overflow::dropoldest};
        fd::Config fdconfig {};         // by default CAN FD is not enabled. if enabled but not supported, init() returns resNOK
        constexpr Config() = default;
        constexpr Config(uint8_t txc, uint8_t rxc, const embot::core::Callback &otx, 
                         const embot::core::Callback &etx, const embot::core::Callback &orx, bool ext = false,
                         Overflow ovf = Overflow::dropoldest, const fd::Config &fdc = fd::Config {})
                            : txcapacity(txc), rxcapacity(rxc), ontxframe(otx), txqueueempty(etx), onrxframe(orx), acceptextended(ext),
                              txoverflow(ovf), fdconfig(fdc) {}
    };
    
    // what happened since init() or since clearstatistics()
    struct Statistics
    {
        std::uint32_t txdropped {0};    // frames removed from the tx queue by put() w/ Overflow::dropoldest
        std::uint32_t txrefused {0};    // frames not accepted by put() w/ Overflow::refuse
        std::uint32_t txfailed {0};     // attempts refused by the peripheral: the frame stays in the tx queue
        std::uint32_t rxdropped {0};    // frames removed from the rx queue because get() was not called in time
        std::uint32_t rxlost {0};       // events of rx hw fifo overrun: at least one frame lost at each event. FDCAN only
        std::uint32_t rxdiscarded {0};  // CAN FD frames received when fdconfig.enabled is false. FDCAN only
        std::uint32_t busoff {0};       // events of bus-off. FDCAN only: the bxCAN recovers in hw if Init.AutoBusOff is ENABLE
        std::uint32_t buserrors {0};    // protocol errors seen on the bus (bit, stuff, CRC, form, ack): the hw sends the frame again. FDCAN only
        bool dataphaseerror {false};    // true if at least one of them is in the data phase of a frame w/ bit rate switch. FDCAN only
        std::uint8_t txmaxfill {0};     // max number of frames seen in the tx queue
        std::uint8_t rxmaxfill {0};     // max number of frames seen in the rx queue
        constexpr Statistics() = default;
    };
    
    bool supported(embot::hw::CAN p);   
    bool initialised(embot::hw::CAN p);    
    result_t init(embot::hw::CAN p, const Config &config);
    
    result_t enable(embot::hw::CAN p);
    
    result_t disable(embot::hw::CAN p);
    
    // the frame is always sent in classic format, also if CAN FD is enabled
    result_t put(embot::hw::CAN p, const Frame &frame);
    
    // the frame is sent in its own format. if CAN FD is not enabled only Format::classic is accepted, else it returns resNOK
    result_t put(embot::hw::CAN p, const fd::Frame &frame);
    
    std::uint8_t outputqueuesize(embot::hw::CAN p);
    
    result_t transmit(embot::hw::CAN p);
    
    std::uint8_t inputqueuesize(embot::hw::CAN p);
    
    // only if CAN FD is not enabled, else it returns resNOK w/ remaining = 0 and it leaves the frames in the queue
    result_t get(embot::hw::CAN p, Frame &frame, std::uint8_t &remaining);
    
    // always: it gets any frame, classic or CAN FD, in the order of reception
    result_t get(embot::hw::CAN p, fd::Frame &frame, std::uint8_t &remaining);
    
    result_t getstatistics(embot::hw::CAN p, Statistics &statistics);
    result_t clearstatistics(embot::hw::CAN p);
    
    // about filters: after init() every CAN ID is enabled for reception
    // then, setfilters() allows receptions only of the following CAN IDs sent by node @ 0
    // bootloader class towards address or towards  0xf (broadcast) 
    // analog sensor polling class towards address or towards 0xf (broadcast)
    // motion control polling class towards ID = address or towards ID = 0xf (broadcast) 
    // for motion control boards only, such as pmc and amcbldc ...
    // motion control streaming class sent by node @ 0 (but not by other boards)
    result_t setfilters(embot::hw::CAN p, std::uint8_t address);   
   
    enum class Direction : uint8_t { TX = 0, RX = 1 }; 
    bool lock(embot::hw::CAN p, embot::hw::can::Direction dir);
    void unlock(embot::hw::CAN p, embot::hw::can::Direction dir, bool lockstatus);
           
} // namespace embot::hw::can {



#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


