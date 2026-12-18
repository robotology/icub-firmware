
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_BSP_AMCMJ1_CUSTOM_CONFIG_H_
#define __EMBOT_HW_BSP_AMCMJ1_CUSTOM_CONFIG_H_

#include "embot_core.h"
#include "embot_hw_types.h"
#include "embot_hw_bsp.h"

#include "stm32hal.h"

#if !defined(STM32HAL_BOARD_AMCMJ1_2CM4) || !defined(EMBOT_CORE_master)
    #error amcmj1.can-fd is for the cm4 master
#endif

// gpio, led, flash and dualcore are already enabled for every application. in here only the CAN w/ its 5V

#define EMBOT_ENABLE_hw_bsp_specialize
#define EMBOT_ENABLE_hw_can
#define EMBOT_ENABLE_hw_can_one
#define EMBOT_ENABLE_hw_can_5V


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


