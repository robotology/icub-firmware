
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// Startup of an application of the stm32n6570dk (STM32N657X0, Cortex-M55 in secure state), written in C for armclang (Arm Compiler 6).
//
// It is the startup_stm32n657xx_fsbl.c of STM32CubeN6 in the form of the stm32hal.h7.startup.amcmj1.c:
// - vector table __Vectors in section RESET (211 entries: 16 of the core + 195 of the NVIC). SystemInit() gives its address to VTOR,
//   so it must be aligned to 1024 bytes
// - Reset_Handler: stack pointer, SystemInit() and then __main of the Arm C library (it copies RW data, zeroes ZI data, 
//   calls the constructors and main())
// - stack of 4 KB (MSP: used by main() before the RTOS starts, then by the ISRs) and heap of 128 KB, as two separate
//   regions of the Arm C library (__use_two_region_memory + __user_initial_stackheap())
// - all handlers are weak: the application overrides them by defining a function with the same name. The faults have
//   their own infinite loop (so the debugger shows which one), all the IRQs share Default_Handler.
//
// The application is in RAM and the debugger can start it again without a reset of the mpu. For this reason Reset_Handler does not assume
// the reset values: it stops the SysTick and disables all the IRQs which were enabled by the previous run.
//
// Sizes can be changed in the project with STARTUP_STM32N6570DK_STACK_SIZE and STARTUP_STM32N6570DK_HEAP_SIZE (multiples of 8).
// --------------------------------------------------------------------------------------------------------------------

#include <stdint.h>

#if !defined(__ARMCC_VERSION) || (__ARMCC_VERSION < 6000000)
    #error this startup supports only armclang (Arm Compiler 6)
#endif

// -- configuration

#ifndef STARTUP_STM32N6570DK_STACK_SIZE
#define STARTUP_STM32N6570DK_STACK_SIZE   (0x00001000)
#endif

#ifndef STARTUP_STM32N6570DK_HEAP_SIZE
#define STARTUP_STM32N6570DK_HEAP_SIZE    (0x00020000)
#endif

#if ((STARTUP_STM32N6570DK_STACK_SIZE % 8) != 0) || ((STARTUP_STM32N6570DK_HEAP_SIZE % 8) != 0)
    #error STARTUP_STM32N6570DK_STACK_SIZE and STARTUP_STM32N6570DK_HEAP_SIZE must be multiples of 8
#endif

// -- stack and heap. uint64_t and aligned(8): the AAPCS wants the stack 8-byte aligned

static uint64_t s_stack[STARTUP_STM32N6570DK_STACK_SIZE / 8] __attribute__((section(".bss.STACK"), aligned(8), used));
static uint64_t s_heap[STARTUP_STM32N6570DK_HEAP_SIZE / 8] __attribute__((section(".bss.HEAP"), aligned(8), used));

#define STARTUP_STM32N6570DK_INITIAL_SP   ((uint32_t)&s_stack[STARTUP_STM32N6570DK_STACK_SIZE / 8])

// -- the Arm C library: memory model with separate stack and heap regions, and the function that gives them

__asm(".global __use_two_region_memory");

struct startup_stackheap
{
    uint32_t heap_base;
    uint32_t stack_base;    // the top of the stack: it grows downwards
    uint32_t heap_limit;
    uint32_t stack_limit;
};

// called by __user_setup_stackheap() inside __main, before RW / ZI data are initialised: it must not use them.
// the four values are returned in r0-r3 (value_in_regs)
__attribute__((value_in_regs)) struct startup_stackheap __user_initial_stackheap(uint32_t r0, uint32_t sp, uint32_t r2, uint32_t sl);

__attribute__((value_in_regs)) struct startup_stackheap __user_initial_stackheap(uint32_t r0, uint32_t sp, uint32_t r2, uint32_t sl)
{
    (void)r0; (void)sp; (void)r2; (void)sl;
    struct startup_stackheap r;
    r.heap_base   = (uint32_t)&s_heap[0];
    r.stack_base  = STARTUP_STM32N6570DK_INITIAL_SP;
    r.heap_limit  = (uint32_t)&s_heap[STARTUP_STM32N6570DK_HEAP_SIZE / 8];
    r.stack_limit = (uint32_t)&s_stack[0];
    return r;
}

// -- external functions

extern void SystemInit(void);
extern __attribute__((noreturn)) void __main(void);

// -- the handlers

typedef void (*startup_vector_t)(void);

__attribute__((noreturn)) void Reset_Handler(void);
void Default_Handler(void);

// core exceptions: weak, each with its own loop
void NMI_Handler(void) __attribute__((weak));
void HardFault_Handler(void) __attribute__((weak));
void MemManage_Handler(void) __attribute__((weak));
void BusFault_Handler(void) __attribute__((weak));
void UsageFault_Handler(void) __attribute__((weak));
void SecureFault_Handler(void) __attribute__((weak));
void DebugMon_Handler(void) __attribute__((weak));

// RTOS exceptions: weak (CMSIS-RTX defines them). If they are not defined, they go to Default_Handler
void SVC_Handler(void) __attribute__((weak, alias("Default_Handler")));
void PendSV_Handler(void) __attribute__((weak, alias("Default_Handler")));
void SysTick_Handler(void) __attribute__((weak, alias("Default_Handler")));

// IRQs of the STM32N657: weak, they all go to Default_Handler
void PVD_PVM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DTS_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RCC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LOCKUP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CACHE_ECC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TCM_ECC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void BKP_ECC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FPU_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RTC_S_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TAMP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RIFSC_TAMPER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void IAC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RCC_S_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RTC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void IWDG_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void WWDG_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI8_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI9_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI11_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI12_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI13_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI14_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void EXTI15_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SAES_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CRYP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void PKA_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HASH_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void RNG_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MCE1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MCE2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MCE3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MCE4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ADC1_2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CSI_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DCMIPP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void PAHB_ERR_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void NPU0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void NPU1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void NPU2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void NPU3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CACHEAXI_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LTDC_LO_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LTDC_LO_ERR_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DMA2D_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void JPEG_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void VENC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GFXMMU_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GFXTIM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPU2D_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPU2D_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ICACHE_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel8_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel9_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel11_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel12_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel13_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel14_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void HPDMA1_Channel15_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel8_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel9_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel11_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel12_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel13_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel14_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void GPDMA1_Channel15_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C1_EV_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C1_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C2_EV_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C2_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C3_EV_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C3_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C4_EV_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I2C4_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I3C1_EV_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I3C1_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I3C2_EV_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void I3C2_ER_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM1_BRK_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM1_UP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM1_TRG_COM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM1_CC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM8_BRK_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM8_UP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM8_TRG_COM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM8_CC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM9_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM11_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM12_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM13_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM14_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM15_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM16_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM17_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void TIM18_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPTIM1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPTIM2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPTIM3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPTIM4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPTIM5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ADF1_FLT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDF1_FLT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDF1_FLT1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDF1_FLT2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDF1_FLT3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDF1_FLT4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDF1_FLT5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SAI1_A_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SAI1_B_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SAI2_A_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SAI2_B_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPDIFRX1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SPI6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART4_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART5_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART6_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART7_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART8_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UART9_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USART10_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPUART1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void XSPI1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void XSPI2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void XSPI3_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FMC_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SDMMC1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void SDMMC2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void UCPD1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USB1_OTG_HS_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void USB2_OTG_HS_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void ETH1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN1_IT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN1_IT1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN2_IT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN2_IT1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN3_IT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN3_IT1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void FDCAN_CU_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void MDIOS_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void DCMI_PSSI_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void WAKEUP_PIN_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CTI_INT0_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void CTI_INT1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LTDC_UP_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LTDC_UP_ERR_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));

// -- the vector table

extern const startup_vector_t __Vectors[211];

const startup_vector_t __Vectors[211] __attribute__((section("RESET"), used, aligned(1024))) =
{
    (startup_vector_t)&s_stack[STARTUP_STM32N6570DK_STACK_SIZE / 8],    // top of the stack
    Reset_Handler,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    SecureFault_Handler,
    0,
    0,
    0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,

    // the IRQs
    PVD_PVM_IRQHandler,                  //   0
    0,                                   //   1 reserved
    DTS_IRQHandler,                      //   2
    RCC_IRQHandler,                      //   3
    LOCKUP_IRQHandler,                   //   4
    CACHE_ECC_IRQHandler,                //   5
    TCM_ECC_IRQHandler,                  //   6
    BKP_ECC_IRQHandler,                  //   7
    FPU_IRQHandler,                      //   8
    0,                                   //   9 reserved
    RTC_S_IRQHandler,                    //  10
    TAMP_IRQHandler,                     //  11
    RIFSC_TAMPER_IRQHandler,             //  12
    IAC_IRQHandler,                      //  13
    RCC_S_IRQHandler,                    //  14
    0,                                   //  15 reserved
    RTC_IRQHandler,                      //  16
    0,                                   //  17 reserved
    IWDG_IRQHandler,                     //  18
    WWDG_IRQHandler,                     //  19
    EXTI0_IRQHandler,                    //  20
    EXTI1_IRQHandler,                    //  21
    EXTI2_IRQHandler,                    //  22
    EXTI3_IRQHandler,                    //  23
    EXTI4_IRQHandler,                    //  24
    EXTI5_IRQHandler,                    //  25
    EXTI6_IRQHandler,                    //  26
    EXTI7_IRQHandler,                    //  27
    EXTI8_IRQHandler,                    //  28
    EXTI9_IRQHandler,                    //  29
    EXTI10_IRQHandler,                   //  30
    EXTI11_IRQHandler,                   //  31
    EXTI12_IRQHandler,                   //  32
    EXTI13_IRQHandler,                   //  33
    EXTI14_IRQHandler,                   //  34
    EXTI15_IRQHandler,                   //  35
    SAES_IRQHandler,                     //  36
    CRYP_IRQHandler,                     //  37
    PKA_IRQHandler,                      //  38
    HASH_IRQHandler,                     //  39
    RNG_IRQHandler,                      //  40
    0,                                   //  41 reserved
    MCE1_IRQHandler,                     //  42
    MCE2_IRQHandler,                     //  43
    MCE3_IRQHandler,                     //  44
    MCE4_IRQHandler,                     //  45
    ADC1_2_IRQHandler,                   //  46
    CSI_IRQHandler,                      //  47
    DCMIPP_IRQHandler,                   //  48
    0,                                   //  49 reserved
    0,                                   //  50 reserved
    0,                                   //  51 reserved
    PAHB_ERR_IRQHandler,                 //  52
    NPU0_IRQHandler,                     //  53
    NPU1_IRQHandler,                     //  54
    NPU2_IRQHandler,                     //  55
    NPU3_IRQHandler,                     //  56
    CACHEAXI_IRQHandler,                 //  57
    LTDC_LO_IRQHandler,                  //  58
    LTDC_LO_ERR_IRQHandler,              //  59
    DMA2D_IRQHandler,                    //  60
    JPEG_IRQHandler,                     //  61
    VENC_IRQHandler,                     //  62
    GFXMMU_IRQHandler,                   //  63
    GFXTIM_IRQHandler,                   //  64
    GPU2D_IRQHandler,                    //  65
    GPU2D_ER_IRQHandler,                 //  66
    ICACHE_IRQHandler,                   //  67
    HPDMA1_Channel0_IRQHandler,          //  68
    HPDMA1_Channel1_IRQHandler,          //  69
    HPDMA1_Channel2_IRQHandler,          //  70
    HPDMA1_Channel3_IRQHandler,          //  71
    HPDMA1_Channel4_IRQHandler,          //  72
    HPDMA1_Channel5_IRQHandler,          //  73
    HPDMA1_Channel6_IRQHandler,          //  74
    HPDMA1_Channel7_IRQHandler,          //  75
    HPDMA1_Channel8_IRQHandler,          //  76
    HPDMA1_Channel9_IRQHandler,          //  77
    HPDMA1_Channel10_IRQHandler,         //  78
    HPDMA1_Channel11_IRQHandler,         //  79
    HPDMA1_Channel12_IRQHandler,         //  80
    HPDMA1_Channel13_IRQHandler,         //  81
    HPDMA1_Channel14_IRQHandler,         //  82
    HPDMA1_Channel15_IRQHandler,         //  83
    GPDMA1_Channel0_IRQHandler,          //  84
    GPDMA1_Channel1_IRQHandler,          //  85
    GPDMA1_Channel2_IRQHandler,          //  86
    GPDMA1_Channel3_IRQHandler,          //  87
    GPDMA1_Channel4_IRQHandler,          //  88
    GPDMA1_Channel5_IRQHandler,          //  89
    GPDMA1_Channel6_IRQHandler,          //  90
    GPDMA1_Channel7_IRQHandler,          //  91
    GPDMA1_Channel8_IRQHandler,          //  92
    GPDMA1_Channel9_IRQHandler,          //  93
    GPDMA1_Channel10_IRQHandler,         //  94
    GPDMA1_Channel11_IRQHandler,         //  95
    GPDMA1_Channel12_IRQHandler,         //  96
    GPDMA1_Channel13_IRQHandler,         //  97
    GPDMA1_Channel14_IRQHandler,         //  98
    GPDMA1_Channel15_IRQHandler,         //  99
    I2C1_EV_IRQHandler,                  // 100
    I2C1_ER_IRQHandler,                  // 101
    I2C2_EV_IRQHandler,                  // 102
    I2C2_ER_IRQHandler,                  // 103
    I2C3_EV_IRQHandler,                  // 104
    I2C3_ER_IRQHandler,                  // 105
    I2C4_EV_IRQHandler,                  // 106
    I2C4_ER_IRQHandler,                  // 107
    I3C1_EV_IRQHandler,                  // 108
    I3C1_ER_IRQHandler,                  // 109
    I3C2_EV_IRQHandler,                  // 110
    I3C2_ER_IRQHandler,                  // 111
    TIM1_BRK_IRQHandler,                 // 112
    TIM1_UP_IRQHandler,                  // 113
    TIM1_TRG_COM_IRQHandler,             // 114
    TIM1_CC_IRQHandler,                  // 115
    TIM2_IRQHandler,                     // 116
    TIM3_IRQHandler,                     // 117
    TIM4_IRQHandler,                     // 118
    TIM5_IRQHandler,                     // 119
    TIM6_IRQHandler,                     // 120
    TIM7_IRQHandler,                     // 121
    TIM8_BRK_IRQHandler,                 // 122
    TIM8_UP_IRQHandler,                  // 123
    TIM8_TRG_COM_IRQHandler,             // 124
    TIM8_CC_IRQHandler,                  // 125
    TIM9_IRQHandler,                     // 126
    TIM10_IRQHandler,                    // 127
    TIM11_IRQHandler,                    // 128
    TIM12_IRQHandler,                    // 129
    TIM13_IRQHandler,                    // 130
    TIM14_IRQHandler,                    // 131
    TIM15_IRQHandler,                    // 132
    TIM16_IRQHandler,                    // 133
    TIM17_IRQHandler,                    // 134
    TIM18_IRQHandler,                    // 135
    LPTIM1_IRQHandler,                   // 136
    LPTIM2_IRQHandler,                   // 137
    LPTIM3_IRQHandler,                   // 138
    LPTIM4_IRQHandler,                   // 139
    LPTIM5_IRQHandler,                   // 140
    ADF1_FLT0_IRQHandler,                // 141
    MDF1_FLT0_IRQHandler,                // 142
    MDF1_FLT1_IRQHandler,                // 143
    MDF1_FLT2_IRQHandler,                // 144
    MDF1_FLT3_IRQHandler,                // 145
    MDF1_FLT4_IRQHandler,                // 146
    MDF1_FLT5_IRQHandler,                // 147
    SAI1_A_IRQHandler,                   // 148
    SAI1_B_IRQHandler,                   // 149
    SAI2_A_IRQHandler,                   // 150
    SAI2_B_IRQHandler,                   // 151
    SPDIFRX1_IRQHandler,                 // 152
    SPI1_IRQHandler,                     // 153
    SPI2_IRQHandler,                     // 154
    SPI3_IRQHandler,                     // 155
    SPI4_IRQHandler,                     // 156
    SPI5_IRQHandler,                     // 157
    SPI6_IRQHandler,                     // 158
    USART1_IRQHandler,                   // 159
    USART2_IRQHandler,                   // 160
    USART3_IRQHandler,                   // 161
    UART4_IRQHandler,                    // 162
    UART5_IRQHandler,                    // 163
    USART6_IRQHandler,                   // 164
    UART7_IRQHandler,                    // 165
    UART8_IRQHandler,                    // 166
    UART9_IRQHandler,                    // 167
    USART10_IRQHandler,                  // 168
    LPUART1_IRQHandler,                  // 169
    XSPI1_IRQHandler,                    // 170
    XSPI2_IRQHandler,                    // 171
    XSPI3_IRQHandler,                    // 172
    FMC_IRQHandler,                      // 173
    SDMMC1_IRQHandler,                   // 174
    SDMMC2_IRQHandler,                   // 175
    UCPD1_IRQHandler,                    // 176
    USB1_OTG_HS_IRQHandler,              // 177
    USB2_OTG_HS_IRQHandler,              // 178
    ETH1_IRQHandler,                     // 179
    FDCAN1_IT0_IRQHandler,               // 180
    FDCAN1_IT1_IRQHandler,               // 181
    FDCAN2_IT0_IRQHandler,               // 182
    FDCAN2_IT1_IRQHandler,               // 183
    FDCAN3_IT0_IRQHandler,               // 184
    FDCAN3_IT1_IRQHandler,               // 185
    FDCAN_CU_IRQHandler,                 // 186
    MDIOS_IRQHandler,                    // 187
    DCMI_PSSI_IRQHandler,                // 188
    WAKEUP_PIN_IRQHandler,               // 189
    CTI_INT0_IRQHandler,                 // 190
    CTI_INT1_IRQHandler,                 // 191
    0,                                   // 192 reserved
    LTDC_UP_IRQHandler,                  // 193
    LTDC_UP_ERR_IRQHandler               // 194
};

// -- Reset_Handler

#define STARTUP_REG(address)    (*(volatile uint32_t *)(address))

// it runs on the final stack: Reset_Handler() has already set it
__attribute__((noreturn, used)) void startup_run(void)
{
    // we dont set the limit of the stack (MSPLIM): __main moves the stack pointer for a moment inside its own data 
    // (__user_libspace), which can be below our stack, and that would give a fault

    // stop what the previous run may have left on: SysTick, all the IRQs and their pending state, pending SysTick and PendSV
    STARTUP_REG(0xE000E010) = 0;                                // SysTick->CTRL
    for(uint32_t i = 0; i < 16; i++)
    {
        STARTUP_REG(0xE000E180 + 4*i) = 0xFFFFFFFF;             // NVIC->ICER[i]
        STARTUP_REG(0xE000E280 + 4*i) = 0xFFFFFFFF;             // NVIC->ICPR[i]
    }
    STARTUP_REG(0xE000ED04) = (1UL << 25) | (1UL << 27);        // SCB->ICSR: PENDSTCLR, PENDSVCLR
    __asm volatile ("dsb \n isb \n cpsie i" : : : "memory");

    SystemInit();   // it also enables the fpu
    __main();
}

// it does not use the stack, because it does not know which one is active (the boot rom or the previous run may use the PSP).
// IRQs off, privileged thread mode on the MSP, no limit on it, then the first word of the vector table is the stack pointer
__attribute__((naked, noreturn)) void Reset_Handler(void)
{
    __asm volatile
    (
        "cpsid  i                           \n"
        "movs   r0, #0                      \n"
        "msr    basepri, r0                 \n"
        "msr    faultmask, r0               \n"
        "msr    control, r0                 \n"
        "isb                                \n"
        "msr    msplim, r0                  \n"
        "movw   r0, #:lower16:__Vectors     \n"
        "movt   r0, #:upper16:__Vectors     \n"
        "ldr    r0, [r0]                    \n"
        "msr    msp, r0                     \n"
        "b      startup_run                 \n"
    );
}

// -- default handlers

void NMI_Handler(void)          { for(;;) {} }
void HardFault_Handler(void)    { for(;;) {} }
void MemManage_Handler(void)    { for(;;) {} }
void BusFault_Handler(void)     { for(;;) {} }
void UsageFault_Handler(void)   { for(;;) {} }
void SecureFault_Handler(void)  { for(;;) {} }
void DebugMon_Handler(void)     { for(;;) {} }
void Default_Handler(void)      { for(;;) {} }


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

