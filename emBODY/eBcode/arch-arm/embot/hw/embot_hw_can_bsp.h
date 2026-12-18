
/*
 * Copyright (C) 2020 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef _EMBOT_HW_CAN_BSP_H_
#define _EMBOT_HW_CAN_BSP_H_


#include "embot_core.h"
#include "embot_hw_types.h"
#include "embot_hw_bsp.h"
#include "embot_hw_can.h"


namespace embot::hw::can::bsp {
    
    #if defined(HAL_CAN_MODULE_ENABLED)
        using CAN_Handle = CAN_HandleTypeDef;    
    #elif defined(HAL_FDCAN_MODULE_ENABLED)
        using CAN_Handle = FDCAN_HandleTypeDef;
    #else
        using CAN_Handle = void;
    #endif
    
    // in here fd:: is embot::hw::can::bsp::fd, so the types of the API must be written as can::fd::
    namespace fd {
        
        // the timing of a phase of the frame. the bit has also 1 quantum of sync: its sample point is at (1+seg1)/(1+seg1+seg2)
        struct Timing
        {
            std::uint8_t prescaler {1};
            std::uint8_t seg1 {0};
            std::uint8_t seg2 {0};
            std::uint8_t sjw {0};
            constexpr Timing() = default;
            constexpr Timing(std::uint8_t p, std::uint8_t s1, std::uint8_t s2, std::uint8_t j) : prescaler(p), seg1(s1), seg2(s2), sjw(j) {}
            constexpr bool isused() const { return 0 != seg1; }     // by default it is not used
            constexpr std::uint32_t bitrate(std::uint32_t clock) const { return clock / (prescaler*(1u + seg1 + seg2)); }
            constexpr std::uint32_t samplepoint() const { return (1000u*(1u + seg1)) / (1u + seg1 + seg2); } // in 1/1000
        };
        
        struct PROP
        {
            std::uint32_t clock {0};                            // the kernel clock of the FDCAN in Hz
            Timing arbitration {};                              // 1 Mbps. it replaces the one of the bsp if CAN FD is enabled
            std::array<Timing, can::fd::numberofDataRates> timings {};   // of the data phase, in the order of DataRate. the last one, mbps8, can be missing
            constexpr PROP() = default;
            constexpr PROP(std::uint32_t c, const Timing &a, const std::array<Timing, can::fd::numberofDataRates> &t) 
                : clock(c), arbitration(a), timings(t) {}
            constexpr const Timing & timing(can::fd::DataRate r) const { return timings[embot::core::tointegral(r)]; }
            // to be used in a static_assert() by the bsp. 
            // - the change of rate happens at the sample point of the arbitration: it must be the same in all the boards. we use 80 %
            // - mbps5 can have an error up to 1.5 %: some clocks cannot give it exactly 
            // - mbps8 must be exact, if used
            constexpr bool isvalid() const 
            { 
                if((1000000 != arbitration.bitrate(clock)) || (arbitration.samplepoint() < 795) || (arbitration.samplepoint() > 805)) { return false; }
                const Timing &t8 = timing(can::fd::DataRate::mbps8);
                if((true == t8.isused()) && (8000000 != t8.bitrate(clock))) { return false; }
                const std::uint32_t r5 = timing(can::fd::DataRate::mbps5).bitrate(clock);
                return  (1000000 == timing(can::fd::DataRate::mbps1).bitrate(clock)) && (2000000 == timing(can::fd::DataRate::mbps2).bitrate(clock)) && 
                        (4000000 == timing(can::fd::DataRate::mbps4).bitrate(clock)) && (r5 >= 4925000) && (r5 <= 5075000); 
            }
        };
        
    } // namespace fd {
    
    struct PROP
    { 
        CAN_Handle* handle {nullptr};
        const fd::PROP* fdprop {nullptr};   // nullptr: CAN FD is not allowed on this peripheral
    };
   
    
    struct BSP : public embot::hw::bsp::SUPP
    {
        constexpr static std::uint8_t maxnumberof = embot::core::tointegral(embot::hw::CAN::maxnumberof);
        constexpr BSP(std::uint32_t msk, std::array<const PROP*, maxnumberof> pro) : SUPP(msk), properties(pro) {}
        constexpr BSP() : SUPP(0), properties({0}) {}            
            
        std::array<const PROP*, maxnumberof> properties;    
        constexpr const PROP * getPROP(embot::hw::CAN h) const { return supported(h) ? properties[embot::core::tointegral(h)] : nullptr; }
        void init(embot::hw::CAN h) const;
        constexpr embot::hw::CAN toID(const PROP& p) const
        { 
            if(nullptr == p.handle) { return embot::hw::CAN::none; }
            for(uint8_t i=0; i<maxnumberof; i++) { if(p.handle == properties[i]->handle) return static_cast<embot::hw::CAN>(i); }
            return embot::hw::CAN::none;
        }
    };
    
} // namespace embot::hw::can::bsp {


// the boards define embot::hw::can::getBSP() and BSP::init() in namespace embot::hw::can: so, the types must be visible also in there
namespace embot::hw::can {
    
    using bsp::CAN_Handle;
    using bsp::PROP;
    using bsp::BSP;
    
    const BSP& getBSP();
    
} // namespace embot::hw::can {


namespace embot::hw::can::bsp {
    
    inline const BSP& getBSP() { return can::getBSP(); }
    
} // namespace embot::hw::can::bsp {



#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


