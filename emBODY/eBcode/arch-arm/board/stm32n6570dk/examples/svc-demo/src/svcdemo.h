
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __SVCDEMO_H_
#define __SVCDEMO_H_

#include "embot_core.h"

// what the operations of the Dictionary (dictionary.cpp) ask to the application (svc-demo.cpp)

namespace svcdemo {

    // it asks to theReporter one report w/ severity warning
    void warn();

    // the thread tALIVE causes a HardFault at its next period, so that who asks for it can still receive the ack
    void askfault();

} // namespace svcdemo


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

