
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_led_bsp.h"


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

#if !defined(EMBOT_ENABLE_hw_led)

namespace embot::hw::led {
    
    constexpr BSP thebsp { };
    void BSP::init(embot::hw::LED h) const {}    
    const BSP& getBSP() { return thebsp; }
    
}

#else

#include "embot_hw_gpio_bsp.h"

namespace embot::hw::led {         
    
    // LED one is LD1 (green, on when the pin is high), LED two is LD2 (red, on when the pin is low)
    constexpr PROP pled1 { .on = embot::hw::gpio::State::SET, .off = embot::hw::gpio::State::RESET, .gpio = {embot::hw::GPIO::PORT::O, embot::hw::GPIO::PIN::one} };
    constexpr PROP pled2 { .on = embot::hw::gpio::State::RESET, .off = embot::hw::gpio::State::SET, .gpio = {embot::hw::GPIO::PORT::G, embot::hw::GPIO::PIN::ten} };
    
    constexpr BSP thebsp {        
        // maskofsupported
        embot::core::binary::mask::pos2mask<uint32_t>(LED::one) | embot::core::binary::mask::pos2mask<uint32_t>(LED::two) 
        ,        
        // properties
        {{
            &pled1, &pled2, 
            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr         
        }}        
    };
    
    void BSP::init(embot::hw::LED h) const 
    {
        const embot::hw::GPIO &g = thebsp.properties[embot::core::tointegral(h)]->gpio;
        
        // init the gpio
        embot::hw::gpio::getBSP().getPROP(g).clockenable();
        embot::hw::gpio::configure(g, embot::hw::gpio::Mode::OUTPUTpushpull, embot::hw::gpio::Pull::nopull, embot::hw::gpio::Speed::low);                        
    } 

    const BSP& getBSP() 
    {
        return thebsp;
    }
              
} // namespace embot::hw::led { 

#endif // led


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

