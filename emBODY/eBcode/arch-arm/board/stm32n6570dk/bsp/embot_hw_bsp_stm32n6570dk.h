
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_BSP_STM32N6570DK_H_
#define __EMBOT_HW_BSP_STM32N6570DK_H_

#include "embot_core.h"
#include "embot_hw_types.h"

namespace embot::hw::bsp::stm32n6570dk {
    
    // the clocks set by embot::hw::bsp::DRIVER::init()
    constexpr std::uint32_t cpuclock {600000000};   // cortex-m55
    constexpr std::uint32_t axiclock {400000000};   // buses of the axi srams
    constexpr std::uint32_t ahbclock {200000000};   // hclk and all the pclk
    
    // the frequency to write in the trace settings of the debugger ("Core Clock"): the trace port uses cpuclock / 8
    constexpr std::uint32_t traceclock {cpuclock / 8}; 
    
}

#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

