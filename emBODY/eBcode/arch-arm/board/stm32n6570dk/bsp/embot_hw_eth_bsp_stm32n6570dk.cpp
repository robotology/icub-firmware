/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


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

#if defined(HAL_ETH_MODULE_ENABLED) && defined(EMBOT_ENABLE_hw_eth)

#if !defined(EMBOT_ENABLE_hw_eth_LWIP)
    #error the stm32n6570dk supports the ethernet only with lwip: define EMBOT_ENABLE_hw_eth_LWIP
#endif

#include "embot_hw_eth.h"
#include "embot_hw_eth_bsp.h"
#include "embot_hw_lwip.h"
#include "embot_hw_chip_RTL8211.h"


namespace embot::hw::eth::bsp {
    
    // - the MAC: ETH1 with RGMII ----------------------------------------------------------------------------------------
    
    ETH_HandleTypeDef theETHhandle {};
    constexpr PROP eth1p {&theETHhandle, embot::hw::eth::MediaInterface::RGMII};
    
    constexpr BSP thebsp {        
        // maskofsupported
        embot::core::binary::mask::pos2mask<uint32_t>(EtH::one),        
        // properties
        {{
            &eth1p            
        }}        
    }; 
    
    embot::hw::MACaddress theMAC {0};
    
    // it must allow the use of the functions of embot::os inside the ISR, as in the other boards 
    constexpr uint32_t irqpriority {5};
    
    
    // - the timing of RGMII ---------------------------------------------------------------------------------------------
    // The data change at both edges of the clock, so at 1 Gbps they are stable for 4 ns and the clock must have its edges in the middle: 
    // it must be late by about 2 ns. The PHY delays both clocks (see phycfg). For the tx that is not enough: PF0 must also be a bit 
    // slower than the pins of the data, so it has a lower speed. With the same speed for all the pins the PC does not receive good
    // frames at 1 Gbps. If you see that, change these values.
    
    constexpr uint32_t datapinsspeed {GPIO_SPEED_FREQ_VERY_HIGH};
    constexpr uint32_t txclockspeed {GPIO_SPEED_FREQ_MEDIUM};
    // another delay, made by the pin itself: from GPIO_DELAY_PS_0 (off) to GPIO_DELAY_PS_3250. The alternative to the values in here is
    // txclockspeed = GPIO_SPEED_FREQ_VERY_HIGH and txclockdelay = GPIO_DELAY_PS_1000
    constexpr uint32_t txclockdelay {GPIO_DELAY_PS_0};
    
    
    // - the PHY: RTL8211F -----------------------------------------------------------------------------------------------
    
    bool mdioread(uint8_t phyaddress, uint8_t reg, uint16_t &value)
    {
        uint32_t v {0};
        const bool ok {HAL_OK == HAL_ETH_ReadPHYRegister(&theETHhandle, phyaddress, reg, &v)};
        value = static_cast<uint16_t>(v);
        return ok;
    }
    
    bool mdiowrite(uint8_t phyaddress, uint8_t reg, uint16_t value)
    {
        return HAL_OK == HAL_ETH_WritePHYRegister(&theETHhandle, phyaddress, reg, value);
    }
    
    constexpr embot::hw::chip::RTL8211::Config phycfg
    {
        {mdioread, mdiowrite},
        1,                                              // address on the MDIO bus
        embot::hw::chip::RTL8211::Delay::on,            // tx
        embot::hw::chip::RTL8211::Delay::on             // rx
    };
    
    // used only by the thread of theIPservice
    embot::hw::chip::RTL8211 phy {phycfg};

    
    // - the pins --------------------------------------------------------------------------------------------------------
    
    void pininit(GPIO_TypeDef *port, uint32_t pins, uint32_t speed, uint8_t alternate)
    {
        GPIO_InitTypeDef gpio {};
        gpio.Pin = pins;
        gpio.Mode = GPIO_MODE_AF_PP;
        gpio.Pull = GPIO_NOPULL;
        gpio.Speed = speed;
        gpio.Alternate = alternate;
        HAL_GPIO_Init(port, &gpio);
    }
    
    void pinsinit()
    {
        __HAL_RCC_GPIOD_CLK_ENABLE();
        __HAL_RCC_GPIOF_CLK_ENABLE();
        __HAL_RCC_GPIOG_CLK_ENABLE();
        
        // PD1 = MDC, PD12 = MDIO
        pininit(GPIOD, GPIO_PIN_1 | GPIO_PIN_12, datapinsspeed, GPIO_AF11_ETH1);
        
        // PF2 = CLK125, the 125 MHz from the PHY
        // PF7 = RX_CLK, PF10 = RX_CTL, PF14 = RXD0, PF15 = RXD1, PF8 = RXD2, PF9 = RXD3
        pininit(GPIOF, GPIO_PIN_2 | GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_14 | GPIO_PIN_15, 
                datapinsspeed, GPIO_AF11_ETH1);
        
        // PF11 = TX_CTL, PF12 = TXD0, PF13 = TXD1, PG3 = TXD2, PG4 = TXD3
        pininit(GPIOF, GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13, datapinsspeed, GPIO_AF11_ETH1);
        pininit(GPIOG, GPIO_PIN_3 | GPIO_PIN_4, datapinsspeed, GPIO_AF11_ETH1);
        
        // PF0 = GTX_CLK, the clock of the tx: it is the only one with AF12
        pininit(GPIOF, GPIO_PIN_0, txclockspeed, GPIO_AF12_ETH1);
        const GPIO_DelayTypeDef delay {txclockdelay, GPIO_PATH_OUT};
        HAL_GPIO_SetDelay(GPIOF, GPIO_PIN_0, &delay);
    }
    
    
    // - the rest --------------------------------------------------------------------------------------------------------
    
    // the cpu runs in secure and privileged state and the memory of the application is secure. The DMA of ETH1 must have the same
    // attributes, otherwise it can neither read nor write it: no error and no packet
    void rifinit()
    {
        __HAL_RCC_RIFSC_CLK_ENABLE();
        
        RIMC_MasterConfig_t master {};
        master.MasterCID = RIF_CID_1;
        master.SecPriv = RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV;
        HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_ETH1, &master);
        
        HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_ETH1, RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
    }
    
    // called by HAL_ETH_MspInit(), so by HAL_ETH_Init()
    void mspinit()
    {
        RCC_PeriphCLKInitTypeDef clk {};
        clk.PeriphClockSelection = RCC_PERIPHCLK_ETH1;
        clk.Eth1ClockSelection = RCC_ETH1CLKSOURCE_HCLK;
        HAL_RCCEx_PeriphCLKConfig(&clk);
        
        __HAL_RCC_ETH1_CLK_ENABLE();
        __HAL_RCC_ETH1MAC_CLK_ENABLE();
        __HAL_RCC_ETH1TX_CLK_ENABLE();
        __HAL_RCC_ETH1RX_CLK_ENABLE();
        
        // the debugger can start the application again without a reset of the mpu: the MAC and its DMA may still be running
        __HAL_RCC_ETH1_FORCE_RESET();
        __HAL_RCC_ETH1_RELEASE_RESET();
        
        rifinit();
        pinsinit();
        
        HAL_NVIC_SetPriority(ETH1_IRQn, irqpriority, 0);
        HAL_NVIC_EnableIRQ(ETH1_IRQn);
    }
    
    
    bool BSP::init(embot::hw::EtH e, const embot::hw::MACaddress m) const
    {
        static bool initted {false};
        
        if(true == initted)
        {
            return true;
        }
        
        theMAC = m;
        
        // it calls HAL_ETH_Init(), which needs the clocks that the PHY gives as soon as it is powered. After that we have the MDIO bus
        embot::hw::lwip::hal_ETH_init();
        
        initted = phy.init();
        
        return initted;
    }
    
    embot::hw::MACaddress BSP::macadddress(embot::hw::EtH e) const
    {
        return theMAC;
    }
    
    embot::hw::eth::MAClink BSP::maclink(embot::hw::EtH e) const
    {
        // the MAC has a PHY: its link is the one of the cable
        return phy.link();
    }
    
    // there is one connector only: PHY::one. any thread can call it: it does not use the MDIO bus
    bool BSP::islinkup(embot::hw::PHY p) const
    {
        return (embot::hw::PHY::one == p) ? embot::hw::lwip::link().isup() : false;
    }
    
    uint64_t BSP::errors(embot::hw::PHY p, embot::hw::eth::ERR e) const
    {
        if((embot::hw::PHY::one != p) || (nullptr == theETHhandle.Instance))
        {
            return 0;
        }
        
        // the RTL8211F has no counters: we use those of the MAC, which start from 0 at the init
        switch(e)
        {
            case embot::hw::eth::ERR::RxCRCerror:   return theETHhandle.Instance->MMCRCRCEPR;
            case embot::hw::eth::ERR::RXunicast:    return theETHhandle.Instance->MMCRUPGR;
            case embot::hw::eth::ERR::TXunicast:    return theETHhandle.Instance->MMCTPCGR;     // every good packet, broadcast too
            default:                                return 0;
        }
    }
    
    const BSP& getBSP() 
    {
        return thebsp;
    }
    
    ETH_Device* getDEVICE(embot::hw::EtH h)
    {
        return (embot::hw::EtH::one == h) ? ETH1 : nullptr;
    }
    
} // namespace embot::hw::eth::bsp {


// needed by the stm32 hal. ETH1_IRQHandler() is in embot_hw_lwip.cpp

extern "C"
{
    void HAL_ETH_MspInit(ETH_HandleTypeDef *heth)
    {
        if(ETH1 == heth->Instance)
        {
            embot::hw::eth::bsp::mspinit();
        }
    }
}

#endif // #if defined(HAL_ETH_MODULE_ENABLED) && defined(EMBOT_ENABLE_hw_eth)


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

