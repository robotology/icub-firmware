
/*
 * Copyright (C) 2026 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "canfd_test.h"

// --------------------------------------------------------------------------------------------------------------------
// - all the rest
// --------------------------------------------------------------------------------------------------------------------

namespace canfdtest {
    
    using namespace embot::hw;
    using Format = can::fd::Format;
    
    enum class CMD : std::uint8_t { info = 0, echo = 1, burst = 2, statistics = 3, clear = 4, datarate = 5 };
    
    constexpr std::uint8_t versionofmessages {2};
    constexpr std::uint8_t versionofapplication[3] {0, 1, 0};   // it tells that it is not the official application
    constexpr std::uint32_t maskofid {0x7FF};
    
    struct Burst
    {
        std::uint8_t number {0};
        Format format {Format::classic};
        std::uint8_t size {0};
        std::uint16_t count {0};
        std::uint16_t sent {0};
        constexpr Burst() = default;
        constexpr Burst(std::uint8_t n, Format f, std::uint8_t s, std::uint16_t c) : number(n), format(f), size(s), count(c) {}
    };
    
    // both are constant-initialised
    static Config _config {};
    static Burst _burst {};
    
    static void reply(Format format, std::uint8_t size, const std::uint8_t *data)
    {
        const std::uint32_t id = 0x600 | (static_cast<std::uint32_t>(_config.address) << 4);
        can::put(_config.bus, can::fd::Frame {id, size, data, format, false});
    }
    
    static void statistics(std::uint8_t number)
    {
        can::Statistics s {};
        can::getstatistics(_config.bus, s);
        const std::uint32_t values[] {s.txdropped, s.txrefused, s.txfailed, s.rxdropped, s.rxlost, s.rxdiscarded, s.busoff, s.txmaxfill, s.rxmaxfill, 
                                        s.buserrors, (true == s.dataphaseerror) ? 1u : 0u};
        std::uint8_t index {0};
        for(const std::uint32_t v : values)
        {
            const std::uint8_t data[8] {embot::core::tointegral(CMD::statistics), number, index++, 0, 
                static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)};
            reply(Format::classic, 8, data);
        }
    }
    
    // it keeps the tx queue full until the burst ends
    static void burst()
    {
        while((_burst.sent < _burst.count) && (can::outputqueuesize(_config.bus) < txcapacity))
        {
            std::uint8_t data[can::fd::Frame::capacity] {};
            data[0] = embot::core::tointegral(CMD::burst);
            data[1] = _burst.number;
            data[2] = static_cast<std::uint8_t>(_burst.sent);
            data[3] = static_cast<std::uint8_t>(_burst.sent >> 8);
            for(std::uint8_t i = 4; i < _burst.size; i++) 
            { 
                data[i] = static_cast<std::uint8_t>(_burst.sent + i); 
            }
            reply(_burst.format, _burst.size, data);
            _burst.sent++;
        }
    }
    
    static void process_bootloader(const can::fd::Frame &rx)
    {
        constexpr std::uint8_t BOARD {0x00};
        constexpr std::uint8_t BROADCAST {0xFF};
        
        if((BROADCAST == rx.data[0]) && (1 == rx.size))
        {
            const std::uint32_t id = 0x700 | (static_cast<std::uint32_t>(_config.address) << 4);
            const std::uint8_t data[5] {BROADCAST, _config.board, versionofapplication[0], versionofapplication[1], versionofapplication[2]};
            can::put(_config.bus, can::fd::Frame {id, 5, data, Format::classic, false});
        }
        else if((BOARD == rx.data[0]) && (nullptr != _config.gotobootloader))
        {
            _config.gotobootloader();
        }
    }
    
    static void process_test(const can::fd::Frame &rx)
    {
        const std::uint8_t number = rx.data[1];
        
        if(embot::core::tointegral(CMD::echo) == rx.data[0])
        {
            can::fd::Frame tx {rx};
            for(std::uint8_t i = 2; i < tx.size; i++) 
            { 
                tx.data[i] = static_cast<std::uint8_t>(~rx.data[i]); 
            }
            reply(tx.format, tx.size, tx.data);
            return;
        }
        
        if(false == rx.isclassic())
        {
            return;
        }
        
        switch(static_cast<CMD>(rx.data[0]))
        {
            case CMD::info:
            {
                const std::uint8_t data[6] {rx.data[0], number, versionofmessages, embot::core::tointegral(_config.datarate), txcapacity, rxcapacity};
                reply(Format::classic, sizeof(data), data);
            } break;
            
            case CMD::burst:
            {
                if((6 == rx.size) && (rx.data[2] <= embot::core::tointegral(Format::fdbrs)) && (rx.data[3] >= 4))
                {
                    const Format format = static_cast<Format>(rx.data[2]);
                    _burst = Burst {number, format, can::fd::Frame::tovalidsize(rx.data[3], format), 
                                    static_cast<std::uint16_t>(rx.data[4] | (rx.data[5] << 8))};
                }
            } break;
            
            case CMD::statistics:
            {
                statistics(number);
            } break;
            
            case CMD::clear:
            {
                can::clearstatistics(_config.bus);
                reply(Format::classic, 2, rx.data);
            } break;
            
            case CMD::datarate:
            {
                if((4 == rx.size) && (true == can::fd::supported(_config.bus, static_cast<can::fd::DataRate>(rx.data[2]))) && (static_cast<std::uint8_t>(~rx.data[2]) == rx.data[3]) && (nullptr != _config.restart))
                {
                    _config.restart(static_cast<can::fd::DataRate>(rx.data[2]));
                }
            } break;
            
            default: {} break;
        }
    }
    
    void init(const Config &config)
    {
        _config = config;
        _burst = {};
    }
    
    void tick()
    {
        can::fd::Frame rx {};
        std::uint8_t remaining {0};
        
        while(resOK == can::get(_config.bus, rx, remaining))
        {
            if(true == rx.extended)
            {
                continue;
            }
            const std::uint32_t id = rx.id & maskofid;
            if((true == rx.isclassic()) && (rx.size >= 1) && ((0x70Fu == id) || ((0x700u | _config.address) == id)))
            {
                process_bootloader(rx);
            }
            else if((rx.size >= 2) && ((0x600u | _config.address) == id))
            {
                process_test(rx);
            }
        }
        
        burst();
        can::transmit(_config.bus);
    }
    
} // namespace canfdtest {


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


