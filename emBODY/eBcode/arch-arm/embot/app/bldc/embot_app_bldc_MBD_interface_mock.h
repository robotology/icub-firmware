
/*
 * Copyright (C) 2026 iMESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_APP_BLDC_MBD_INTERFACE_MOCK_H_
#define __EMBOT_APP_BLDC_MBD_INTERFACE_MOCK_H_

#include "embot_core.h"
#include "embot_app_bldc_MBD_interface.h"
#include <vector>

#if 0

this code is enabled by either -DUSE_MOCK or by -DbldcMBDinterfaceMOCK
the above two macros define the following: DEFINE_MBD_MEMORY_IN_HERE

we use it to compile a .mot application w/out the actual generated code
it is embot::app::bldc::mbd::interface functions that use it

#endif

namespace embot::app::bldc::mbd::interface::mock {
    
    void init(IO2 *io2);
    void process_01_input();
    void process_02_activity();
    void process_03_output();   

    // [emulation] the FOC of the mock, called by embot::app::bldc::mbd::interface::foc() at every PWM period (interrupt).
    // i (what the hw driver measures) is discarded: the inputs of the model are the sensors of the emulated motor
    // (the phase currents, the hall status and angles, the quad encoder counter and counter at the last index),
    // computed at every tick and published w/ a double buffer, so it is safe to call it from the interrupt.
    // o is not modified: the mock does not give a real pwm
    void foc(const std::vector<IO2::FOCinput> &i, std::vector<IO2::FOCoutput> &o);
}



#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
