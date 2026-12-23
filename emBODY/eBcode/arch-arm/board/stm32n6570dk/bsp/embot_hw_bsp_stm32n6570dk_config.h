
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_BSP_STM32N6570DK_CONFIG_H_
#define __EMBOT_HW_BSP_STM32N6570DK_CONFIG_H_

#include "embot_core.h"
#include "embot_hw_types.h"
#include "embot_hw_bsp.h"

#include "stm32hal.h"


#if defined(STM32HAL_BOARD_STM32N6570DK)

// minimal bsp section

#define EMBOT_REDEFINE_hw_bsp_DRIVER_init      
#define EMBOT_ENABLE_hw_gpio
#define EMBOT_ENABLE_hw_led

// EMBOT_ENABLE_hw_flash is not defined: the STM32N6 does not have internal flash. So we have no partitions and
// embot::os::Config::codepartition must be embot::hw::FLASHpartitionID::none (SystemInit() already sets VTOR)

// emulation of embot::hw::sys::random()

#define EMBOT_ENABLE_hw_sys_emulateRAND

// further configuration: each application gives its own file

#include "embot_hw_bsp_stm32n6570dk_custom_config.h"

// embot::core::print() goes to the ITM (SWO pin), as for the other boards. If EMBOT_ENABLE_hw_bsp_putsVCP is defined it goes
// to the virtual COM port of the on-board ST-LINK (USART1, 115200 8N1) instead.

#if defined(EMBOT_ENABLE_hw_bsp_putsVCP)
    #define EMBOT_REDEFINE_hw_bsp_DRIVER_puts
#endif

#else
    #error this is the bsp config of STM32HAL_BOARD_STM32N6570DK ...
#endif


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

