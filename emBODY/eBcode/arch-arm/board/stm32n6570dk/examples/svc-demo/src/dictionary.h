
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __SVCDEMO_DICTIONARY_H_
#define __SVCDEMO_DICTIONARY_H_

#include "embot_core.h"
#include "embot_svc_tether.h"

#if 0

The Dictionary of TETHER for the svc-demo of the stm32n6570dk. It is very small: the one of the amcmj1-svc-demo has an example
of every kind of variable and of operation.

| ID   | Variable      | Type                      | Access | What it is                                                     |
|------|---------------|---------------------------|--------|----------------------------------------------------------------|
| 0x01 | IDtimeoflife  | uint64_t                  | RO     | time in us, computed when the host reads it                    |
| 0x02 | IDechoSTATS   | {rxframes, txframes}      | RO     | counters of the echo, written by tECHO                         |
| 0x03 | IDlink        | {up, mbps, fullduplex}    | RO     | the link of the ethernet, computed when the host reads it      |
| 0x04 | IDgain        | float                     | RW     | the amplitude of IDsignal                                      |
| 0x05 | IDsignal      | float                     | RO     | a sine at 1 Hz, computed when the host reads it: to be plotted |

| ID   | Operation     | Argument   | What it does                                                                              |
|------|---------------|------------|-------------------------------------------------------------------------------------------|
| 0xA0 | OPled         | bool "on"  | LED two (red) on or off                                                                   |
| 0xA1 | OPwarn        | -          | a report of theReporter w/ severity warning                                               |
| 0xA2 | OPfault       | -          | a HardFault on purpose, to see the record of theReporter at the next start                |

#endif


namespace svcdemo::types {

    struct EchoSTATS
    {
        uint32_t rxframes {0};
        uint32_t txframes {0};

        constexpr EchoSTATS() = default;
        constexpr explicit EchoSTATS(uint32_t r, uint32_t t) : rxframes(r), txframes(t) {}
    };

    struct Link
    {
        bool up {false};
        bool fullduplex {false};
        uint16_t mbps {0};

        constexpr Link() = default;
        constexpr explicit Link(bool u, bool f, uint16_t m) : up(u), fullduplex(f), mbps(m) {}
    };

} // namespace svcdemo::types


// the typed handles: the threads of the board use them w/ theTETHERservice::sharedvariables()

namespace svcdemo::vars {

    inline constexpr embot::svc::tether::Var<uint64_t> vTimeoflife {0x01};
    inline constexpr embot::svc::tether::Var<types::EchoSTATS> vEchoStats {0x02};
    inline constexpr embot::svc::tether::Var<types::Link> vLink {0x03};
    inline constexpr embot::svc::tether::Var<float> vGain {0x04};
    inline constexpr embot::svc::tether::Var<float> vSignal {0x05};

} // namespace svcdemo::vars


// it is defined in dictionary.cpp

namespace svcdemo::dict {

    extern const embot::svc::tether::Dictionary dictionary;

} // namespace svcdemo::dict


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

