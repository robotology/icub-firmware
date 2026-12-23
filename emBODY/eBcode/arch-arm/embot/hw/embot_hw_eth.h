
/*
 * Copyright (C) 2022 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_ETH_H_
#define __EMBOT_HW_ETH_H_

#include "embot_core.h"
#include "embot_hw_types.h"
#include "embot_hw_gpio.h"
#include <array>

#include "embot_hw_bsp_config.h"

#if defined(EMBOT_ENABLE_hw_eth_LWIP)
#undef EMBOT_ENABLE_hw_eth_IPAL
#else
#define EMBOT_ENABLE_hw_eth_IPAL
#include "ipal.h"
#endif

#if 0
 

#endif  

namespace embot::hw::eth {
    
    enum class PORT : uint8_t { one = 0, two = 1, three = 2, none = 31, maxnumberof = 3 };
    enum class ERR  : uint8_t { RxCRCerror = 0, RXunicast = 1, TXunicast = 2, RxByteCnt = 3, TxByteCnt = 4};

    // the link of the MAC: what is at the other end of its RMII / RGMII interface, as told by the bsp of the board.
    // - if the MAC has a PHY: it is what the PHY has negotiated on the cable, so it changes at run time
    // - if the MAC has a switch (e.g. the amcmj1): it is the link MAC - switch, which is on the board and never changes.
    //   the cables are on the ports of the switch: for them use islinkup(PHY)
    enum class MediaInterface : uint8_t { RMII = 0, RGMII = 1 };
    enum class Speed : uint8_t { Mbps10 = 0, Mbps100 = 1, Mbps1000 = 2 };
    enum class Duplex : uint8_t { half = 0, full = 1 };

    struct MAClink
    {
        enum class State : uint8_t { down = 0, up = 1 };

        State state;
        Speed speed;        // meaningful only if the link is up
        Duplex duplex;      // meaningful only if the link is up
        // 4 bytes w/out padding: so std::atomic<MAClink> is lock-free and does not need a constructor at the startup
        uint8_t reserved {0};

        constexpr MAClink(State st, Speed sp, Duplex du) : state(st), speed(sp), duplex(du) {}

        constexpr bool isup() const { return State::up == state; }

        // two links which are down are equal, whatever their speed and duplex
        constexpr bool operator == (const MAClink &o) const
        {
            return (state == o.state) && ((false == isup()) || ((speed == o.speed) && (duplex == o.duplex)));
        }
    };

    // standard api
    bool supported(embot::hw::EtH b);    
    bool initialised(embot::hw::EtH b);    
    result_t init(embot::hw::EtH b, embot::hw::MACaddress mac = 0); // if 0, use value inside bsp
//    result_t deinit(embot::hw::ETH b);
    

    

#if defined(EMBOT_ENABLE_hw_eth_IPAL)        
    // these are the functions required by IPAL
    // which need to go inside ipal_cfg2_eth_t
    // so far we dont add any extra functions
    // we may later on add also PHY functions in here (e.g., link status, crc errors).
    ipal_result_t init(ipal_hal_eth_cfg_t *cfg);
    ipal_result_t enable(void);
    ipal_result_t disable(void);
    ipal_result_t sendframe(ipal_hal_eth_frame_t *frame);
    uint16_t get_frame_size(void);
    void get_frame(uint16_t length, uint8_t* frame);
    uint64_t ipal_get_mac(void);
#endif

#if defined(EMBOT_ENABLE_hw_eth_LWIP)

#endif
       

    bool islinkup(embot::hw::PHY phy);
    
    uint64_t getnumberoferrors(embot::hw::PHY phy, ERR e);
    
} // namespace embot::hw::eth {
    
    

#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


