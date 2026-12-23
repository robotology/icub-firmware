
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_button_bsp.h"


// --------------------------------------------------------------------------------------------------------------------
// - external dependencies
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core.h"
#include "embot_core_binary.h"

#if defined(USE_STM32HAL)
    #include "stm32hal.h"
#else
    #warning this implementation is only for stm32hal
#endif


// --------------------------------------------------------------------------------------------------------------------
// - configuration of peripherals and chips. it is done board by board. it contains a check vs correct STM32HAL_BOARD_*
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_bsp_config.h"


// --------------------------------------------------------------------------------------------------------------------
// - all the rest
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_button.h"

#if !defined(EMBOT_ENABLE_hw_button)

namespace embot::hw::button {
    
    constexpr BSP thebsp { };
    void BSP::init(embot::hw::BTN h) const {}
    void BSP::onEXTI(const embot::hw::gpio::PROP &p) const {}
    const BSP& getBSP() { return thebsp; }
    
}

#else

namespace embot::hw::button {
    
    // BTN one is the button USER1 on PC13: the pin is high when it is pressed
    constexpr PROP btn1p { .pressed = embot::hw::gpio::State::SET, .gpio = {embot::hw::GPIO::PORT::C, embot::hw::GPIO::PIN::thirteen},  
                           .pull = embot::hw::gpio::Pull::pulldown, .irqn = EXTI13_IRQn };  
        
    constexpr BSP thebsp {        
        // maskofsupported
        embot::core::binary::mask::pos2mask<uint32_t>(BTN::one),        
        // properties
        {{
            &btn1p, nullptr, nullptr            
        }}        
    };
    
    void BSP::init(embot::hw::BTN h) const {}
    
    void BSP::onEXTI(const embot::hw::gpio::PROP &p) const
    {
        if(GPIO_PIN_13 == p.stmpin)
        {
            embot::hw::button::onexti(BTN::one);
        }
    }
    
    const BSP& getBSP() 
    {
        return thebsp;
    }
    
} // namespace embot::hw::button {


// the irq handler and the callbacks of the hal. in this family the hal has one callback for each edge

extern "C" void EXTI13_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_13);
}

extern "C" void HAL_GPIO_EXTI_Rising_Callback(uint16_t GPIO_Pin)
{
    embot::hw::button::getBSP().onEXTI({nullptr, GPIO_Pin, nullptr});
}

extern "C" void HAL_GPIO_EXTI_Falling_Callback(uint16_t GPIO_Pin)
{
    embot::hw::button::getBSP().onEXTI({nullptr, GPIO_Pin, nullptr});
}

#endif // button


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

