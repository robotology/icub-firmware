/*
 * Copyright (C) 2021 iCub Tech Facility - Istituto Italiano di Tecnologia
 * Author:  Ugo Pattacini
 * email:   ugo.pattacini@iit.it
 * Permission is granted to copy, distribute, and/or modify this program
 * under the terms of the GNU General Public License, version 2 or any
 * later version published by the Free Software Foundation.
 *
 * A copy of the license can be found at
 * http://www.robotcub.org/icub/license/gpl.txt
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General
 * Public License for more details
*/

#ifndef RTW_MUTEX_H
#define RTW_MUTEX_H

#include "stm32hal.h"

// they tell which IRQ executes the FOC
#ifdef STM32HAL_BOARD_AMCBLDC
#include "embot_hw_motor_focirq_amcbldc.h"
#endif
#ifdef STM32HAL_BOARD_AMC2C
#include "embot_hw_motor_focirq_amc2c.h"
#endif

#define rtw_mutex_init()
#define rtw_mutex_destroy()

inline bool IsException(void) 
{
    return(__get_IPSR() != 0U);
}

inline void rtw_mutex_lock(void)
{    
    if(false == IsException())
    {
    #ifdef STM32HAL_BOARD_AMCBLDC
        NVIC_DisableIRQ(embot::hw::motor::bsp::amcbldc::IRQfoc);
    #endif    
    #ifdef STM32HAL_BOARD_AMC2C
        NVIC_DisableIRQ(embot::hw::motor::bsp::amc2c::IRQfoc);
    #endif
    }  
}

inline void rtw_mutex_unlock(void)
{
    if(false == IsException())
    {
    #ifdef STM32HAL_BOARD_AMCBLDC
        NVIC_EnableIRQ(embot::hw::motor::bsp::amcbldc::IRQfoc);
    #endif
    #ifdef STM32HAL_BOARD_AMC2C
        NVIC_EnableIRQ(embot::hw::motor::bsp::amc2c::IRQfoc);
    #endif
    }
}

#endif // RTW_MUTEX_H

// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
