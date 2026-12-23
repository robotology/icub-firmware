
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_CHIP_RTL8211_H_
#define __EMBOT_HW_CHIP_RTL8211_H_

#include "embot_core.h"
#include "embot_hw_types.h"
#include "embot_hw_eth.h"


#if 0
## Description

Driver of the ethernet PHY RTL8211F of Realtek: 10 / 100 / 1000 Mbps, connected to the MAC w/ RGMII. We use it to know
the link that the PHY has negotiated on the cable, because the MAC must be configured w/ the same speed and duplex.

Its registers are read and written w/ the MDIO bus, which belongs to the MAC: so it is the bsp that gives the functions which do that.
The MDIO bus has no lock: all the calls must come from the same thread, which is the one of embot::net::eth::theIPservice.


## Basic usage, inside the bsp

```c++
constexpr embot::hw::chip::RTL8211::Config phycfg { {mdioread, mdiowrite}, 1, RTL8211::Delay::on, RTL8211::Delay::on };
embot::hw::chip::RTL8211 phy {phycfg};

phy.init();                                         // after that the MDIO is ready
embot::hw::eth::MAClink link {phy.link()};          // periodically
```


## References
[1] RTL8211F datasheet: the standard registers of IEEE 802.3 clause 22, plus PHYSR (page 0xA43) and the RGMII delays (page 0xD08)

#endif


namespace embot::hw::chip {
    
    class RTL8211
    {
    public:
        
        // access to the registers of the PHYs of the MDIO bus. they return false if the bus does not work
        struct MDIO
        {
            using Read = bool (*)(std::uint8_t phyaddress, std::uint8_t reg, std::uint16_t &value);
            using Write = bool (*)(std::uint8_t phyaddress, std::uint8_t reg, std::uint16_t value);
            
            Read read;
            Write write;
            
            constexpr MDIO(Read r, Write w) : read(r), write(w) {}
        };
        
        // RGMII wants the edges of the clock in the middle of the data. if on, it is the PHY that delays the clock by about 2 ns 
        enum class Delay : std::uint8_t { off = 0, on = 1 };
        
        struct Config
        {
            MDIO mdio;
            std::uint8_t address;       // of the PHY on the MDIO bus. it depends on the board
            Delay txdelay;              // of the clock from the MAC to the PHY
            Delay rxdelay;              // of the clock from the PHY to the MAC
            
            constexpr Config(const MDIO &m, std::uint8_t a, Delay tx, Delay rx) : mdio(m), address(a), txdelay(tx), rxdelay(rx) {}
        };
        
        constexpr RTL8211(const Config &c) : config(c) {}
        
        // it looks for the PHY, resets it, sets the RGMII delays and starts the autonegotiation. It does not wait for the link, which 
        // needs a few seconds. It returns false if the PHY does not answer or if it is not an RTL8211F.
        bool init();
        
        bool isinitialised() const;
        
        // the link on the cable now. it is quick, so it can be called periodically: w/ a stable link it reads only one register
        embot::hw::eth::MAClink link();
        
    private:
        
        static constexpr embot::hw::eth::MAClink nolink 
        { 
            embot::hw::eth::MAClink::State::down, embot::hw::eth::Speed::Mbps10, embot::hw::eth::Duplex::half 
        };
        
        Config config;
        bool initted {false};
        embot::hw::eth::MAClink last {nolink};
        
        bool read(std::uint8_t reg, std::uint16_t &value) const { return config.mdio.read(config.address, reg, value); }
        bool write(std::uint8_t reg, std::uint16_t value) const { return config.mdio.write(config.address, reg, value); }
        // the registers which are inside a page: the page is always set back to 0, where the standard registers are
        bool read(std::uint16_t page, std::uint8_t reg, std::uint16_t &value) const;
        bool change(std::uint16_t page, std::uint8_t reg, std::uint16_t mask, std::uint16_t value) const;
        bool reset() const;
    };
    
} // namespace embot::hw::chip {


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


