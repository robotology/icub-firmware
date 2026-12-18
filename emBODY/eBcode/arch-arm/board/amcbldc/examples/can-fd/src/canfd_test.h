
/*
 * Copyright (C) 2026 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef _CANFD_TEST_H_
#define _CANFD_TEST_H_

#include "embot_core.h"
#include "embot_hw_types.h"
#include "embot_hw_can.h"

// --------------------------------------------------------------------------------------------------------------------
// the board side of the test of CAN FD. the other side is the tab canfd of the panel embot_can_panel.py.
// it depends only on embot::hw::can, so that it can also run on the host w/ a simulated HAL.
// 
// requests:    id 0x60A, where A is the address of the board
// replies:     id 0x6A0
// data[0] is the command, data[1] is a number chosen by the host that we always copy in the replies 
// 
// INFO         request {0, n}                              reply {0, n, version of these messages, data rate, tx capacity, rx capacity}
// ECHO         request {1, n, ...}, any format and size    reply {1, n, ... w/ all the bits inverted}, same format and size
// BURST        request {2, n, format, size, count (u16)}   reply is count frames {2, n, progressive number (u16), ...}
// STATISTICS   request {3, n}                              reply is 11 frames {3, n, index, 0, value (u32)}
// CLEAR        request {4, n}                              reply {4, n}. it clears the statistics
// DATARATE     request {5, n, data rate, ~data rate}       no reply: the board restarts w/ the new rate. ignored if the board does not support it
//
// only ECHO and BURST use CAN FD. the others are in classic format, so that they work also if the data rate is wrong.
// in addition, it manages two messages of the bootloader class: BROADCAST (the discovery) and BOARD (restart in the bootloader)
// --------------------------------------------------------------------------------------------------------------------

namespace canfdtest {
    
    constexpr std::uint8_t txcapacity {32};
    constexpr std::uint8_t rxcapacity {32};
    
    struct Config
    {
        embot::hw::CAN bus {embot::hw::CAN::none};
        std::uint8_t address {0};
        std::uint8_t board {0};                                     // a value of embot::prot::can::Board: used by the reply to BROADCAST
        embot::hw::can::fd::DataRate datarate {embot::hw::can::fd::DataRate::mbps1};
        void (*restart)(embot::hw::can::fd::DataRate) {nullptr};    // it restarts the application w/ a new data rate
        void (*gotobootloader)() {nullptr};
        constexpr Config() = default;
        constexpr Config(embot::hw::CAN b, std::uint8_t a, std::uint8_t t, embot::hw::can::fd::DataRate d, 
                         void (*r)(embot::hw::can::fd::DataRate), void (*g)()) 
            : bus(b), address(a), board(t), datarate(d), restart(r), gotobootloader(g) {}
    };
    
    void init(const Config &config);
    
    // to be called by one thread only, when a frame is received and when a frame is transmitted
    void tick();
    
} // namespace canfdtest {

#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


