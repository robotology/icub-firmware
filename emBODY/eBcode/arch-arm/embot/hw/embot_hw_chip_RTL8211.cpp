
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_chip_RTL8211.h"


// --------------------------------------------------------------------------------------------------------------------
// - external dependencies
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core_binary.h"
#include "embot_hw_sys.h"


// --------------------------------------------------------------------------------------------------------------------
// - the registers
// --------------------------------------------------------------------------------------------------------------------

namespace {
    
    using embot::core::binary::mask::pos2mask;
    
    // standard registers, page 0
    namespace BMCR 
    {
        constexpr std::uint8_t reg {0x00};
        constexpr std::uint16_t reset {pos2mask<std::uint16_t>(15)};
        constexpr std::uint16_t autoneg {pos2mask<std::uint16_t>(12)};
        constexpr std::uint16_t restart {pos2mask<std::uint16_t>(9)};
    }
    
    namespace BMSR
    {
        constexpr std::uint8_t reg {0x01};
        // latched low: if the link was lost since the previous read, the first read gives 0 and the second one gives the link of now 
        constexpr std::uint16_t link {pos2mask<std::uint16_t>(2)};
    }
    
    namespace PHYID
    {
        constexpr std::uint8_t reg1 {0x02};
        constexpr std::uint8_t reg2 {0x03};
        constexpr std::uint16_t value1 {0x001C};        // Realtek
        constexpr std::uint16_t value2 {0xC910};        // RTL8211F: the low nibble is the revision
        constexpr std::uint16_t mask2 {0xFFF0};
    }
    
    constexpr std::uint8_t PAGSR {0x1F};                // it selects the page
    
    // registers inside the other pages
    namespace PHYSR
    {
        constexpr std::uint16_t page {0xA43};
        constexpr std::uint8_t reg {0x1A};
        constexpr std::uint16_t fullduplex {pos2mask<std::uint16_t>(3)};
        constexpr std::uint8_t speedpos {4};            // two bits: 0 = 10 Mbps, 1 = 100, 2 = 1000
        constexpr std::uint16_t speedmask {0x3};
    }
    
    namespace RGMIIdelay
    {
        constexpr std::uint16_t page {0xD08};
        constexpr std::uint8_t regtx {0x11};
        constexpr std::uint16_t masktx {pos2mask<std::uint16_t>(8)};
        constexpr std::uint8_t regrx {0x15};
        constexpr std::uint16_t maskrx {pos2mask<std::uint16_t>(3)};
    }
    
    constexpr embot::core::relTime resettime {10*embot::core::time1millisec};      // minimum time, from the datasheet
    constexpr embot::core::relTime resetpoll {1*embot::core::time1millisec};
    constexpr std::uint8_t resetattempts {100};
    
} // namespace {


// --------------------------------------------------------------------------------------------------------------------
// - all the rest
// --------------------------------------------------------------------------------------------------------------------

namespace embot::hw::chip {
    
    bool RTL8211::read(std::uint16_t page, std::uint8_t reg, std::uint16_t &value) const
    {
        const bool ok {write(PAGSR, page) && read(reg, value)};
        return write(PAGSR, 0) && ok;
    }
    
    bool RTL8211::change(std::uint16_t page, std::uint8_t reg, std::uint16_t mask, std::uint16_t value) const
    {
        std::uint16_t v {0};
        const bool ok {write(PAGSR, page) && read(reg, v) && write(reg, static_cast<std::uint16_t>((v & ~mask) | (value & mask)))};
        return write(PAGSR, 0) && ok;
    }
    
    bool RTL8211::reset() const
    {
        if(false == write(BMCR::reg, BMCR::reset))
        {
            return false;
        }
        
        embot::hw::sys::delay(resettime);
        
        for(std::uint8_t i=0; i<resetattempts; i++)
        {
            std::uint16_t v {0};
            if(read(BMCR::reg, v) && (0 == (v & BMCR::reset)))
            {
                return true;
            }
            embot::hw::sys::delay(resetpoll);
        }
        
        return false;
    }
    
    bool RTL8211::init()
    {
        if(true == initted)
        {
            return true;
        }
        
        // the page may be not 0 if the debugger has restarted the cpu but the PHY was not powered off
        std::uint16_t id1 {0};
        std::uint16_t id2 {0};
        if((false == write(PAGSR, 0)) || (false == read(PHYID::reg1, id1)) || (false == read(PHYID::reg2, id2)))
        {
            return false;
        }
        
        if((PHYID::value1 != id1) || (PHYID::value2 != (id2 & PHYID::mask2)))
        {
            return false;
        }
        
        // the delays are also given by some pins at the power on. we always write them, so we do not depend on that
        const std::uint16_t tx {(Delay::on == config.txdelay) ? RGMIIdelay::masktx : std::uint16_t{0}};
        const std::uint16_t rx {(Delay::on == config.rxdelay) ? RGMIIdelay::maskrx : std::uint16_t{0}};
        
        initted = reset() &&
                  change(RGMIIdelay::page, RGMIIdelay::regtx, RGMIIdelay::masktx, tx) &&
                  change(RGMIIdelay::page, RGMIIdelay::regrx, RGMIIdelay::maskrx, rx) &&
                  write(BMCR::reg, BMCR::autoneg | BMCR::restart);
        
        return initted;
    }
    
    bool RTL8211::isinitialised() const
    {
        return initted;
    }
    
    embot::hw::eth::MAClink RTL8211::link()
    {
        std::uint16_t status {0};
        
        if((false == initted) || (false == read(BMSR::reg, status)))
        {
            last = nolink;
            return last;
        }
        
        if(last.isup() && (0 != (status & BMSR::link)))
        {   // never lost since the last call: so speed and duplex are the same
            return last;
        }
        
        // the link of now
        if((false == read(BMSR::reg, status)) || (0 == (status & BMSR::link)))
        {
            last = nolink;
            return last;
        }
        
        std::uint16_t physr {0};
        if(false == read(PHYSR::page, PHYSR::reg, physr))
        {
            last = nolink;
            return last;
        }
        
        last.duplex = (0 != (physr & PHYSR::fullduplex)) ? embot::hw::eth::Duplex::full : embot::hw::eth::Duplex::half;
        last.state = embot::hw::eth::MAClink::State::up;
        switch((physr >> PHYSR::speedpos) & PHYSR::speedmask)
        {
            case 0:     { last.speed = embot::hw::eth::Speed::Mbps10; }     break;
            case 1:     { last.speed = embot::hw::eth::Speed::Mbps100; }    break;
            case 2:     { last.speed = embot::hw::eth::Speed::Mbps1000; }   break;
            default:    { last = nolink; }                                  break;
        }
        
        return last;
    }
    
} // namespace embot::hw::chip {


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


