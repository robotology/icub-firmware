
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_bsp.h"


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

#include "embot_hw_bsp_stm32n6570dk.h"


#if     !defined(EMBOT_ENABLE_hw_bsp_specialize)
bool embot::hw::bsp::specialize() { return true; }
#else   
bool embot::hw::bsp::specialize()
{
    return true;  
}    
#endif


#if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_init)

namespace {

    uint32_t get1millitick()
    {
        return embot::core::now() / 1000;        
    }

    // if the clocks are not ok we stop in here, so that we see it with the debugger
    [[noreturn]] void onerror()
    {
        for(;;) {}
    }

    void check(HAL_StatusTypeDef r)
    {
        if(HAL_OK != r)
        {
            onerror();
        }
    }

    // taken from the example GPIO_IOToggle of STM32CubeN6 for this board. The source is the HSI (64 MHz) and PLL1 gives 1200 MHz:
    // - IC1 (/2): cpu 600 MHz
    // - IC2 (/3): axi buses 400 MHz, IC6 (/4): npu 300 MHz, IC11 (/3): AXISRAM3-6 400 MHz
    // - AHB (/2 from the 400 MHz of IC2): hclk 200 MHz, and all the APB have the same frequency
    void clockinit()
    {
        // the core voltage comes from the external smps of the board
        check(HAL_PWREx_ConfigSupply(PWR_EXTERNAL_SOURCE_SUPPLY));
        check(HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1));

        RCC_OscInitTypeDef osc {};
        osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
        osc.HSIState = RCC_HSI_ON;
        osc.HSIDiv = RCC_HSI_DIV1;
        osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
        osc.PLL1.PLLState = RCC_PLL_NONE;
        osc.PLL2.PLLState = RCC_PLL_NONE;
        osc.PLL3.PLLState = RCC_PLL_NONE;
        osc.PLL4.PLLState = RCC_PLL_NONE;
        check(HAL_RCC_OscConfig(&osc));

        // if we already use the PLL (e.g. the debugger has loaded us again without a reset) we go back to the HSI before changing it 
        RCC_ClkInitTypeDef clk {};
        HAL_RCC_GetClockConfig(&clk);
        if((RCC_CPUCLKSOURCE_IC1 == clk.CPUCLKSource) || (RCC_SYSCLKSOURCE_IC2_IC6_IC11 == clk.SYSCLKSource))
        {
            clk.ClockType = RCC_CLOCKTYPE_CPUCLK | RCC_CLOCKTYPE_SYSCLK;
            clk.CPUCLKSource = RCC_CPUCLKSOURCE_HSI;
            clk.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
            check(HAL_RCC_ClockConfig(&clk));
        }

        osc.OscillatorType = RCC_OSCILLATORTYPE_NONE;
        osc.PLL1.PLLState = RCC_PLL_ON;
        osc.PLL1.PLLSource = RCC_PLLSOURCE_HSI;
        osc.PLL1.PLLM = 4;
        osc.PLL1.PLLN = 75;
        osc.PLL1.PLLFractional = 0;
        osc.PLL1.PLLP1 = 1;
        osc.PLL1.PLLP2 = 1;
        check(HAL_RCC_OscConfig(&osc));

        clk.ClockType = RCC_CLOCKTYPE_CPUCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | 
                        RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_PCLK4 | RCC_CLOCKTYPE_PCLK5;
        clk.CPUCLKSource = RCC_CPUCLKSOURCE_IC1;
        clk.SYSCLKSource = RCC_SYSCLKSOURCE_IC2_IC6_IC11;
        clk.AHBCLKDivider = RCC_HCLK_DIV2;
        clk.APB1CLKDivider = RCC_APB1_DIV1;
        clk.APB2CLKDivider = RCC_APB2_DIV1;
        clk.APB4CLKDivider = RCC_APB4_DIV1;
        clk.APB5CLKDivider = RCC_APB5_DIV1;
        clk.IC1Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
        clk.IC1Selection.ClockDivider = 2;
        clk.IC2Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
        clk.IC2Selection.ClockDivider = 3;
        clk.IC6Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
        clk.IC6Selection.ClockDivider = 4;
        clk.IC11Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
        clk.IC11Selection.ClockDivider = 3;
        check(HAL_RCC_ClockConfig(&clk));
    }

#if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_puts)

    // the virtual COM port of the ST-LINK: USART1 with PE5 (tx) and PE6 (rx, not used)
    void vcpinit()
    {
        __HAL_RCC_GPIOE_CLK_ENABLE();
        __HAL_RCC_USART1_CLK_ENABLE();
        
        GPIO_InitTypeDef gpio {};
        gpio.Pin = GPIO_PIN_5 | GPIO_PIN_6;
        gpio.Mode = GPIO_MODE_AF_PP;
        gpio.Pull = GPIO_PULLUP;
        gpio.Speed = GPIO_SPEED_FREQ_HIGH;
        gpio.Alternate = GPIO_AF7_USART1;
        HAL_GPIO_Init(GPIOE, &gpio);

        UART_HandleTypeDef uart {};
        uart.Instance = USART1;
        uart.Init.BaudRate = 115200;
        uart.Init.WordLength = UART_WORDLENGTH_8B;
        uart.Init.StopBits = UART_STOPBITS_1;
        uart.Init.Parity = UART_PARITY_NONE;
        uart.Init.Mode = UART_MODE_TX_RX;
        uart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
        uart.Init.OverSampling = UART_OVERSAMPLING_16;
        uart.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
        uart.Init.ClockPrescaler = UART_PRESCALER_DIV1;
        uart.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
        // the handle is on the stack: after the init we use only the registers
        check(HAL_UART_Init(&uart));
    }

    void vcpputchar(char c)
    {
        while(0 == (USART1->ISR & USART_ISR_TXE_TXFNF)) {}
        USART1->TDR = static_cast<uint8_t>(c);
    }

#endif // #if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_puts)

} // namespace {

    
bool embot::hw::bsp::DRIVER::init(const embot::hw::Config &config)
{
    // configure the chosen hal
    stm32hal_config_t cfg = {0};
    cfg.tick1ms_init = config.initmicrotime;
    cfg.tick1ms_get = get1millitick;       
    stm32hal_config(&cfg);
    
    // the D-cache stays off, as in the cm7 of our boards: so the live watch of the debugger and the dma see the memory as the cpu does 
    SCB_EnableICache();
    
    check(HAL_Init());
    
    // supply of the i/o of the ports O and P (VDDIO2): LED one is on PO1
    HAL_PWREx_EnableVddIO2();
    
    clockinit();

#if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_puts)    
    vcpinit();
#endif
    
    return true;    
}

#endif // #if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_init)


#if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_puts)

int embot::hw::bsp::DRIVER::puts(const char* str)
{
    if(nullptr == str)
    {
        return 0;
    }
    
    int num {0};
    for(; '\0' != *str; str++)
    {
        vcpputchar(*str);
        num++;
    }
    vcpputchar('\r');
    vcpputchar('\n');
    
    return ++num;
}

#endif // #if defined(EMBOT_REDEFINE_hw_bsp_DRIVER_puts)


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

