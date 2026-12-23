
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_HW_MOTOR_FOCIRQ_AMCBLDC_H_
#define __EMBOT_HW_MOTOR_FOCIRQ_AMCBLDC_H_

// it tells which interrupt executes the FOC on the amcbldc. see also embot_hw_motor_focirq_amc2c.h
//
// - normal case: the FOC runs inside the handler of the DMA which acquires the currents.
// - w/ EMBOT_ENABLE_hw_motor_FOCinsoftirq: the handler of the DMA is short. it only stores the currents and sets pending a software
//   interrupt, which executes the FOC at a lower priority. so, all the other interrupts can preempt the FOC but the RTOS cannot.
//
// who shares data w/ the FOC and how the data are protected:
// - the 1 ms tick shares the data of the MBD: it disables IRQfoc (see rtw_mutex.h). the DMA keeps on working and if the software
//   interrupt is set pending in the meantime, it executes as soon as the tick enables it again.
// - the handler of the DMA writes the currents: the FOC copies them at its start, well before the next ones.
// - the handlers of the timers of hall sensors and encoder write the position. they have priority 0 and BASEPRI cannot mask it: the
//   FOC reads the position w/ all the interrupts disabled, for a fraction of microsecond.
// - the handler of the motor fault (TIM1 break) disables the phases of the driver. if it interrupts the FOC, the FOC may still write
//   the compare registers of the PWM, but the phases stay disabled because the FOC never enables them.

// EMBOT_ENABLE_hw_motor_FOCinsoftirq is defined here, so that every file which uses it sees the same value: those files must include
// this header. it is enabled by default. to execute the FOC inside the handler of the DMA, define EMBOT_DISABLE_hw_motor_FOCinsoftirq
// in the project.
#if !defined(EMBOT_DISABLE_hw_motor_FOCinsoftirq) && !defined(EMBOT_ENABLE_hw_motor_FOCinsoftirq)
#define EMBOT_ENABLE_hw_motor_FOCinsoftirq
#endif

#include "stm32hal.h"

namespace embot::hw::motor::bsp::amcbldc {

    // the IRQ of the DMA of the currents
    constexpr IRQn_Type IRQdma {DMA1_Channel2_IRQn};

#if defined(EMBOT_ENABLE_hw_motor_FOCinsoftirq)
    // no peripheral of the board uses this IRQ: only the software sets it pending
    constexpr IRQn_Type IRQfoc {FMAC_IRQn};
    // the lowest priority which is still above the RTOS: RTX uses 14 for SVC and 15 for PendSV and SysTick
    constexpr uint32_t IRQfocpriority {13};
#else
    constexpr IRQn_Type IRQfoc {IRQdma};
    constexpr uint32_t IRQfocpriority {0};
#endif

} // namespace embot::hw::motor::bsp::amcbldc

#endif  // include-guard

// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

