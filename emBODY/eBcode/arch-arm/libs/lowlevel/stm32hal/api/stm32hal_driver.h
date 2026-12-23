
/*
 * Copyright (C) 2017 iCub Facility - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
 * website: www.robotcub.org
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


// - include guard ----------------------------------------------------------------------------------------------------
#ifndef __STM32HAL_DRIVER_H_
#define __STM32HAL_DRIVER_H_

#ifdef __cplusplus
extern "C" {
#endif

    
    
// - external dependencies --------------------------------------------------------------------------------------------  
    
#include "stm32hal_define.h"



// - public interface  ------------------------------------------------------------------------------------------------
  
#if defined(USE_hal2_DRIVER)

    #include "../../../highlevel/abslayer/hal2/api/hal2.h"
    
#elif defined(USE_HAL_DRIVER)
  
#if     defined(STM32HAL_BOARD_NUCLEOL4)
   
    // one possible driver: the 1D3 ...
    #if !defined(STM32HAL_DRIVER_V1D3)
        #define STM32HAL_DRIVER_V1D3
    #endif        
    #define STM32HAL_DRIVER_VERSION 0x1D3   
    
#elif   defined(STM32HAL_BOARD_MTB4)

    // two possible drivers. default is the 1D3 ...
    #if     defined(STM32HAL_DRIVER_V190)    
        #define STM32HAL_DRIVER_VERSION 0x190  
    #else   
        #if !defined(STM32HAL_DRIVER_V1D3)
            #define STM32HAL_DRIVER_V1D3
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1D3   
    #endif
    
#elif   defined(STM32HAL_BOARD_STRAIN2)

    // three possible drivers. default is the 1D3 ...
    #if     defined(STM32HAL_DRIVER_V190)    
        #define STM32HAL_DRIVER_VERSION 0x190  
    #elif   defined(STM32HAL_DRIVER_V1B0)
        #define STM32HAL_DRIVER_VERSION 0x1B0
    #else   
        #if !defined(STM32HAL_DRIVER_V1D3)
            #define STM32HAL_DRIVER_V1D3
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1D3   
    #endif
    
#elif   defined(STM32HAL_BOARD_RFE)

    // only one possible driver
    #if !defined(STM32HAL_DRIVER_V183)
        #define STM32HAL_DRIVER_V183
    #endif
    #define STM32HAL_DRIVER_VERSION 0x183
    
#elif   defined(STM32HAL_BOARD_PSC)

    // only one possible driver
    #if !defined(STM32HAL_DRIVER_V190)
        #define STM32HAL_DRIVER_V190
    #endif
    #define STM32HAL_DRIVER_VERSION 0x190
      
#elif   defined(STM32HAL_BOARD_SG3)

    // only one possible driver
    #if !defined(STM32HAL_DRIVER_V190)
        #define STM32HAL_DRIVER_V190
    #endif
    #define STM32HAL_DRIVER_VERSION 0x190
      
#elif   defined(STM32HAL_BOARD_NUCLEOH7)

    // two possible drivers: v180 and v190. default is the 190 ...
    #if     defined(STM32HAL_DRIVER_V180)    
        #define STM32HAL_DRIVER_VERSION 0x180  
    #else   
        #if !defined(STM32HAL_DRIVER_V190)
            #define STM32HAL_DRIVER_V190
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x190   
    #endif

#elif   defined(STM32HAL_BOARD_STM32G4EVAL)

    // two possible drivers: v111 and v120. default is the 120 ...
    #if     defined(STM32HAL_DRIVER_V111)    
        #define STM32HAL_DRIVER_VERSION 0x111  
    #else   
        #if !defined(STM32HAL_DRIVER_V120)
            #define STM32HAL_DRIVER_V120
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x120   
    #endif

#elif   defined(STM32HAL_BOARD_PMC)

    // two possible drivers: v111 and v120. default is the 120 ...
    #if     defined(STM32HAL_DRIVER_V111)    
        #define STM32HAL_DRIVER_VERSION 0x111  
    #else   
        #if !defined(STM32HAL_DRIVER_V120)
            #define STM32HAL_DRIVER_V120
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x120   
    #endif
    
#elif   defined(STM32HAL_BOARD_AMCBLDC)

    // two possible drivers: v120 and v122. default is the 120 ...
    #if     defined(STM32HAL_DRIVER_V120)
        #define STM32HAL_DRIVER_VERSION 0x120
    #else   
        #if !defined(STM32HAL_DRIVER_V122)
            #define STM32HAL_DRIVER_V122
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x122   
    #endif

    
#elif   defined(STM32HAL_BOARD_STM32H745DISCO)

    // two possible drivers: v190 and v1A0. default is the 1A0 ...
    #if defined(STM32HAL_DRIVER_V190)    
        #define STM32HAL_DRIVER_VERSION 0x190  
    #else   
        #if !defined(STM32HAL_DRIVER_V1A0)
            #define STM32HAL_DRIVER_V1A0
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1A0   
    #endif

#elif   defined(STM32HAL_BOARD_AMC)

    // two possible drivers: v1A0 and v1B1. default is the 1B1 ...
    #if defined(STM32HAL_DRIVER_V1A0)    
        #define STM32HAL_DRIVER_VERSION 0x1A0  
    #else   
        #if !defined(STM32HAL_DRIVER_V1B1)
            #define STM32HAL_DRIVER_V1B1
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1B1   
    #endif

#elif   defined(STM32HAL_BOARD_AMC2C)

    // two possible drivers: v1A0 and v1B1. default is the 1B1 ...
    #if defined(STM32HAL_DRIVER_V1A0)    
        #define STM32HAL_DRIVER_VERSION 0x1A0  
    #else   
        #if !defined(STM32HAL_DRIVER_V1B1)
            #define STM32HAL_DRIVER_V1B1
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1B1   
    #endif
    
#elif   defined(STM32HAL_BOARD_AMC_1CM7)

    // two possible drivers: v1A0 and v1B1. default is the 1B1 ...
    #if defined(STM32HAL_DRIVER_V1A0)    
        #define STM32HAL_DRIVER_VERSION 0x1A0  
    #else   
        #if !defined(STM32HAL_DRIVER_V1B1)
            #define STM32HAL_DRIVER_V1B1
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1B1   
    #endif

#elif   defined(STM32HAL_BOARD_AMC_2CM4)

    // two possible drivers: v1A0 and v1B1. default is the 1B1 ...
    #if defined(STM32HAL_DRIVER_V1A0)    
        #define STM32HAL_DRIVER_VERSION 0x1A0  
    #else   
        #if !defined(STM32HAL_DRIVER_V1B1)
            #define STM32HAL_DRIVER_V1B1
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1B1   
    #endif  

#elif   defined(STM32HAL_BOARD_AMCFOC_1CM7)
  	
    // two possible drivers: v1A0 and v1B5. default is the 1A0 ...
    #if defined(STM32HAL_DRIVER_V1B5)    
        #define STM32HAL_DRIVER_VERSION 0x1B5  
    #else   
        #if !defined(STM32HAL_DRIVER_V1A0)
            #define STM32HAL_DRIVER_V1A0
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1A0   
    #endif  	
	
   
#elif   defined(STM32HAL_BOARD_AMCFOC_2CM4)

    // two possible drivers: v1A0 and v1B5. default is the 1A0 ...
    #if defined(STM32HAL_DRIVER_V1B5)    
        #define STM32HAL_DRIVER_VERSION 0x1B5  
    #else   
        #if !defined(STM32HAL_DRIVER_V1A0)
            #define STM32HAL_DRIVER_V1A0
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1A0   
    #endif  
 
#elif   defined(STM32HAL_BOARD_AMCMJ1_1CM7)

    // three possible drivers: v1A0, v1B5, v1B6. default is the 1A0 ...
    #if defined(STM32HAL_DRIVER_V1B5)    
        #define STM32HAL_DRIVER_VERSION 0x1B5  
    #elif defined(STM32HAL_DRIVER_V1B6)    
        #define STM32HAL_DRIVER_VERSION 0x1B6      
    #else   
        #if !defined(STM32HAL_DRIVER_V1A0)
            #define STM32HAL_DRIVER_V1A0
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1A0   
    #endif  	
    
#elif   defined(STM32HAL_BOARD_AMCMJ1_2CM4)

    // three possible drivers: v1A0, v1B5, v1B6. default is the 1A0 ...
    #if defined(STM32HAL_DRIVER_V1B5)    
        #define STM32HAL_DRIVER_VERSION 0x1B5  
    #elif defined(STM32HAL_DRIVER_V1B6)    
        #define STM32HAL_DRIVER_VERSION 0x1B6      
    #else   
        #if !defined(STM32HAL_DRIVER_V1A0)
            #define STM32HAL_DRIVER_V1A0
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1A0   
    #endif   

#elif   defined(STM32HAL_BOARD_MTB4C)

    // two possible drivers. default is the 1D3 ...
    #if   defined(STM32HAL_DRIVER_V190)      
        #define STM32HAL_DRIVER_VERSION 0x190   
    #else   
        #if !defined(STM32HAL_DRIVER_V1D3)
            #define STM32HAL_DRIVER_V1D3
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1D3   
    #endif
    
#elif   defined(STM32HAL_BOARD_STRAIN2C)

    // two possible drivers: default is the 1D3 ...
    #if defined(STM32HAL_DRIVER_V1B0)
        #define STM32HAL_DRIVER_VERSION 0x1B0
    #else
        #if !defined(STM32HAL_DRIVER_V1D3)
            #define STM32HAL_DRIVER_V1D3
        #endif        
        #define STM32HAL_DRIVER_VERSION 0x1D3     
    #endif        

#elif   defined(STM32HAL_BOARD_STM32N6570DK)

    // only one possible driver
    #if !defined(STM32HAL_DRIVER_V140)
        #define STM32HAL_DRIVER_V140
    #endif
    #define STM32HAL_DRIVER_VERSION 0x140

#else
    #error STM32HAL: the STM32HAL_BOARD_${B} is undefined
#endif


// now extra code-shaping macros which depend on the family and the driver version 
#if defined(STM32HAL_STM32L4)
    #if (STM32HAL_DRIVER_VERSION >= 0x183)
        // there is a new api for can
        #if !defined(USE_HAL_CAN_REGISTER_CALLBACKS)
        #define USE_HAL_CAN_REGISTER_CALLBACKS 1
        #endif  
    #endif
#elif defined(STM32HAL_STM32H7)
    // nothing so far for can on h7
#elif defined(STM32HAL_STM32G4)
    // for definition of USE_HAL_FDCAN_REGISTER_CALLBACKS et al... directly edit file stm32hal_driver_cfg_of_${b}_${v}.h 
#elif defined(STM32HAL_STM32N6)
    // for definition of USE_HAL_FDCAN_REGISTER_CALLBACKS et al... directly edit file stm32hal_driver_cfg_of_${b}_${v}.h 
#endif



// and only now ... include the .h which must see the code-shaping macros

#if defined(STM32HAL_STM32L4)

    #if     defined(STM32HAL_DRIVER_V172)    
        #include "../src/driver/stm32l4-v172/inc/stm32l4xx_hal.h"       
    #elif   defined(STM32HAL_DRIVER_V183)        
        #include "../src/driver/stm32l4-v183/inc/stm32l4xx_hal.h"
    #elif   defined(STM32HAL_DRIVER_V190)        
        #include "../src/driver/stm32l4-v190/inc/stm32l4xx_hal.h"
    #elif   defined(STM32HAL_DRIVER_V1B0)        
        #include "../src/driver/stm32l4-v1B0/inc/stm32l4xx_hal.h"
    #elif   defined(STM32HAL_DRIVER_V1D2)        
        #include "../src/driver/stm32l4-v1D2/inc/stm32l4xx_hal.h"        
     #elif   defined(STM32HAL_DRIVER_V1D3)        
        #include "../src/driver/stm32l4-v1D3/inc/stm32l4xx_hal.h"        
    #else
        #error STM32HAL: the STM32HAL_DRIVER_${V} is not managed
    #endif

#elif defined(STM32HAL_STM32H7)

    #if     defined(STM32HAL_DRIVER_V180)    
        #include "../src/driver/stm32h7-v180/inc/stm32h7xx_hal.h"       
    #elif   defined(STM32HAL_DRIVER_V190)    
        #include "../src/driver/stm32h7-v190/inc/stm32h7xx_hal.h"        
    #elif   defined(STM32HAL_DRIVER_V1A0)    
        #include "../src/driver/stm32h7-v1A0/inc/stm32h7xx_hal.h"       
    #elif   defined(STM32HAL_DRIVER_V1B1)    
        #include "../src/driver/stm32h7-v1B1/inc/stm32h7xx_hal.h"    
    #elif   defined(STM32HAL_DRIVER_V1B5)    
        #include "../src/driver/stm32h7-v1B5/inc/stm32h7xx_hal.h"  
    #elif   defined(STM32HAL_DRIVER_V1B6)    
        #include "../src/driver/stm32h7-v1B6/inc/stm32h7xx_hal.h"          
    #else  	    
        #error STM32HAL: the STM32HAL_DRIVER_${V} is not managed
    #endif

#elif defined(STM32HAL_STM32G4)

    #if     defined(STM32HAL_DRIVER_V111)
        // pay attention: the definition of various USE_HAL_FDCAN_REGISTER_CALLBACKS etc are inside here
        // which includes stm32hal_driver_cfg.h and in chain stm32hal_driver_cfg_of_stm32g4eval_v111.h and 
        // again stm32g4xx_hal_conf.h (see its section Register Callbacks selection)        
        // st has again changed config strategy because for L4 there is not such a thing.         
        #include "../src/driver/stm32g4-v111/inc/stm32g4xx_hal.h" 
    #elif   defined(STM32HAL_DRIVER_V120)
        // pay attention: the definition of various USE_HAL_FDCAN_REGISTER_CALLBACKS etc are inside here
        // which includes stm32hal_driver_cfg.h and in chain stm32hal_driver_cfg_of_stm32g4eval_v120.h and 
        // again stm32g4xx_hal_conf.h (see its section Register Callbacks selection)        
        // st has again changed config strategy because for L4 there is not such a thing.         
        #include "../src/driver/stm32g4-v120/inc/stm32g4xx_hal.h"
    #elif   defined(STM32HAL_DRIVER_V122)
        // TODO: check if the comment below is still true
        // pay attention: the definition of various USE_HAL_FDCAN_REGISTER_CALLBACKS etc are inside here
        // which includes stm32hal_driver_cfg.h and in chain stm32hal_driver_cfg_of_stm32g4eval_v122.h and 
        // again stm32g4xx_hal_conf.h (see its section Register Callbacks selection)
        // st has again changed config strategy because for L4 there is not such a thing.
        #include "../src/driver/stm32g4-v122/inc/stm32g4xx_hal.h" 
    #else
        #error STM32HAL: the STM32HAL_DRIVER_${V} is not managed
    #endif

#elif defined(STM32HAL_STM32N6)

    #if     defined(STM32HAL_DRIVER_V140)
        #include "../src/driver/stm32n6-v140/inc/stm32n6xx_hal.h"
    #else
        #error STM32HAL: the STM32HAL_DRIVER_${V} is not managed
    #endif
    
#else
    #error STM32HAL: the STM32HAL_${SF} is not managed
#endif   


#endif // #elif defined(USE_HAL_DRIVER)

#ifdef __cplusplus
}       // closing brace for extern "C"
#endif 

#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


