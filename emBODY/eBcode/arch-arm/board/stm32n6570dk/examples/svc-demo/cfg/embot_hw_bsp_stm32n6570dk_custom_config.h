
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_BSP_STM32N6570DK_CUSTOM_CONFIG_H_
#define __EMBOT_HW_BSP_STM32N6570DK_CUSTOM_CONFIG_H_

#if !defined(EMBOT_HW_BSP__svc_demo) || !defined(STM32HAL_BOARD_STM32N6570DK)
    #error this bsp config is for the example svc-demo of the stm32n6570dk
#endif

// the minimal bsp of embot_hw_bsp_stm32n6570dk_config.h already has gpio and led. we add the ethernet, managed by lwip, and the button

#define EMBOT_ENABLE_hw_eth
#define EMBOT_ENABLE_hw_eth_LWIP

#define EMBOT_ENABLE_hw_button

// embot::core::print() goes to the ITM: Debug (printf) Viewer of uVision. Enable this line to have it on the virtual COM port
// of the ST-LINK (115200 8N1) instead: it needs a terminal on the pc but not the trace

//#define EMBOT_ENABLE_hw_bsp_putsVCP


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

