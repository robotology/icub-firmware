/*
 * Copyright (C) 2017 iCub Facility - Istituto Italiano di Tecnologia
 * Author:  Valentina Gaggero, Marco Accame
 * email:   valentina.gaggero@iit.it, marco.accame@iit.it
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


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_can.h"


// --------------------------------------------------------------------------------------------------------------------
// - external dependencies
// --------------------------------------------------------------------------------------------------------------------

#include "embot_hw_bsp_config.h"
#include "embot_hw_can_bsp.h"
#include "embot_hw_sys.h"
#include "embot_core_utils.h"

#include <cstring>
#include "embot_core_binary.h"

#if defined(USE_STM32HAL)
    #include "stm32hal.h"
#else
    #warning this implementation is only for stm32hal
#endif

using namespace std;


// --------------------------------------------------------------------------------------------------------------------
// - refactored in july-october 2020 by marco.accame to handle: 
//   (a) more than one embot::hw::CAN; 
//   (b) the API of FDCAN 
// - refactored in december 2026: 
//   (a) rx: the ISR drains the hw fifo, 
//   (b) tx: a single function moves the frames from the queue to the hw fifo and it fills it, 
//   (c) the queues are protected by a short critical section and not by the enable status of the CAN interrupts,
//   (d) recovery from bus-off on FDCAN, 
//   (e) statistics.
//   (f) CAN FD on the FDCAN.
//   (g) the protocol errors, counted by the peripheral. there is no interrupt for each one, else a broken bus would load the CPU
// --------------------------------------------------------------------------------------------------------------------

#undef debug_DISABLE_HAL_FDCAN_ConfigGlobalFilter

#if !defined(EMBOT_ENABLE_hw_can)

// in here we manage the case of no can module being present in stm32hal

namespace embot::hw::can {

    bool supported(embot::hw::CAN p) { return false; }
    
    bool initialised(embot::hw::CAN p) { return false; }
    
    result_t init(embot::hw::CAN p, const Config &config) { return resNOK; }
    
    result_t enable(embot::hw::CAN p)  { return resNOK; }
    
    result_t disable(embot::hw::CAN p)  { return resNOK; }
    
    bool fd::supported(embot::hw::CAN p) { return false; }
    bool fd::supported(embot::hw::CAN p, fd::DataRate r) { return false; }
    result_t put(embot::hw::CAN p, const Frame &frame)  { return resNOK; }
    result_t put(embot::hw::CAN p, const fd::Frame &frame)  { return resNOK; }
    
    std::uint8_t outputqueuesize(embot::hw::CAN p)  { return 0; }
    
    result_t transmit(embot::hw::CAN p)  { return resNOK; }
    
    std::uint8_t inputqueuesize(embot::hw::CAN p)  { return 0; }
    
    result_t get(embot::hw::CAN p, Frame &frame, std::uint8_t &remaining)  { return resNOK; }    
    result_t get(embot::hw::CAN p, fd::Frame &frame, std::uint8_t &remaining)  { return resNOK; }
    
    result_t getstatistics(embot::hw::CAN p, Statistics &statistics)  { return resNOK; }
    
    result_t clearstatistics(embot::hw::CAN p)  { return resNOK; }
	
    bool lock(embot::hw::CAN p, embot::hw::can::Direction dir) {return false;}
	
    void unlock(embot::hw::CAN p, embot::hw::can::Direction dir, bool lockstatus){}

    result_t setfilters(embot::hw::CAN p, std::uint8_t address) { return resNOK; }
    
} // namespace embot::hw::can {

#else


namespace embot::hw::can {
                         
    static std::uint32_t initialisedmask = 0;
    
    bool supported(embot::hw::CAN p)
    {
        return embot::hw::can::getBSP().supported(p);
    }

    bool initialised(embot::hw::CAN p)
    {
        return embot::core::binary::bit::check(initialisedmask, embot::core::tointegral(p));
    } 
        
    // toggling the CAN interrupts in IE does not protect the queues: its read-modify-write races w/ the ISR (tx may stall) and 
    // it does not stop other threads. BASEPRI cannot mask priority 0, used by CAN on the amcbldc. so, we mask everything.
    using embot::hw::sys::CriticalSection;
    
    // use them only inside a CriticalSection.
    // the items of FDFrameQueue are bigger: only the queues of the chosen mode get memory
    using FrameQueue = embot::core::utils::CircularQueue<Frame, std::uint8_t>;
    using FDFrameQueue = embot::core::utils::CircularQueue<fd::Frame, std::uint8_t>;
        
    struct CANdata
    {
        Config config {};
        embot::hw::can::CAN_Handle *handle {nullptr};
        FrameQueue txQ {};
        FrameQueue rxQ {};
        FDFrameQueue txfdQ {};
        FDFrameQueue rxfdQ {};
#if defined(HAL_FDCAN_MODULE_ENABLED)
        bool fdenabled {false};
#else
        static constexpr bool fdenabled {false};    // so that the compiler removes the code of CAN FD
#endif        
        std::uint8_t inflight {0};  // frames given to the peripheral whose transmission is not notified yet
        bool notifyempty {false};   // true if txqueueempty must be called when everything is transmitted
        Statistics statistics {};
        
        constexpr CANdata() = default;
        std::uint8_t txsize() const { return fdenabled ? txfdQ.size() : txQ.size(); }
        std::uint8_t rxsize() const { return fdenabled ? rxfdQ.size() : rxQ.size(); }
    };
    
   
    std::array<CANdata, embot::core::tointegral(embot::hw::CAN::maxnumberof)> _candata_array {};
        
    static embot::hw::CAN toCAN(embot::hw::can::CAN_Handle *hcan)
    {
        // look inside _candata_array               
        for(uint8_t i=0; i<_candata_array.size(); i++)
        {
            if((nullptr != hcan) && (hcan == _candata_array[i].handle))
            {
                return static_cast<embot::hw::CAN>(i);
            }
        }
        
        return embot::hw::CAN::none;        
    }
    
    // - declaration of helper functions which are not in the API  
    static bool s_tx_moveoneframe(embot::hw::CAN p);
    static void s_tx_notifyframesgone(embot::hw::CAN p);
    static void s_tx_process(embot::hw::CAN p);  
    static void s_rx_drain(embot::hw::CAN p);      
    static bool s_registercallbacks(embot::hw::can::CAN_Handle *hcan);
    static bool s_startdriver(embot::hw::can::CAN_Handle *hcan);
    static bool s_fd_configure(embot::hw::can::CAN_Handle *hcan, const bsp::fd::PROP &prop, fd::DataRate rate);
    static bool s_filters_init(embot::hw::can::CAN_Handle *hcan);
    bool s_filters_set_all(embot::hw::can::CAN_Handle *hcan, bool acceptextended);
    static result_t s_filters_set(embot::hw::can::CAN_Handle *hcan, std::uint8_t address);
    bool s_filters_set_by_class(embot::hw::can::CAN_Handle *hcan, uint8_t filternumber, uint8_t cls, uint8_t src, uint8_t dst);
    
    void callbackOnTXcompletion(embot::hw::can::CAN_Handle* hcan);    
#if defined(HAL_CAN_MODULE_ENABLED)  
    void callbackOnRXcompletion(embot::hw::can::CAN_Handle* hcan);
#elif defined(HAL_FDCAN_MODULE_ENABLED)    
    void callbackOnRXcompletion(embot::hw::can::CAN_Handle* hcan, uint32_t RxFifo0ITs);
    // void callbackOnRxFifo1(embot::hw::can::CAN_Handle* hcan, uint32_t RxFifo1ITs);
    void callbackOnErrorStatus(embot::hw::can::CAN_Handle* hcan, uint32_t ErrorStatusITs); 
    void callbackOnError(embot::hw::can::CAN_Handle* hcan); 
#endif     

        
    static void RX_IRQenable(embot::hw::CAN p);
    static void RX_IRQdisable(embot::hw::CAN p);
        
    static void tx_IRQenable(embot::hw::CAN p);
    static bool tx_IRQdisable(embot::hw::CAN p); // returns status before disabling it
    static void tx_IRQresume(embot::hw::CAN p, const bool previouslyenabled); // previouslyenabled = tx_IRQdisable();
    
    constexpr uint8_t cls_mc_polling = 0;
    constexpr uint8_t cls_mc_streaming = 1;
    constexpr uint8_t cls_as_polling = 2;
    constexpr uint8_t cls_bootloader = 7;
    
    // access to the hw fifos
    static std::uint8_t s_hw_txpending(embot::hw::can::CAN_Handle *hcan);   // frames not transmitted yet
    static bool s_hw_txhasroom(embot::hw::can::CAN_Handle *hcan);
    static bool s_hw_tx(embot::hw::can::CAN_Handle *hcan, const Frame &frame);       
    static bool s_hw_tx(embot::hw::can::CAN_Handle *hcan, fd::Frame f); // by value: some versions of the HAL want non const data
    static bool s_hw_rxavailable(embot::hw::can::CAN_Handle *hcan);
    static bool s_hw_rx(embot::hw::can::CAN_Handle *hcan, fd::Frame &frame);    // false: the frame is still in the hw fifo
    static void s_hw_collecterrors(CANdata &data);                              // use it only inside a CriticalSection
  
} // namespace embot::hw::can {


using namespace embot::hw;      

   
result_t can::init(embot::hw::CAN p, const Config &config)
{
    if(false == supported(p))
    {
        return resNOK;
    }
    
    if(true == initialised(p))
    {
        return resOK;
    }    
    
    if((true == config.fdconfig.enabled) && (false == fd::supported(p, config.fdconfig.datarate)))
    {
        return resNOK;
    }
    
    // init peripheral
    embot::hw::can::getBSP().init(p);
    
    std::uint8_t index = embot::core::tointegral(p);
    
    _candata_array[index].config = config;
    _candata_array[index].handle = embot::hw::can::getBSP().getPROP(p)->handle;
#if defined(HAL_FDCAN_MODULE_ENABLED)
    _candata_array[index].fdenabled = config.fdconfig.enabled;
#endif    
    
    // do whatever else is required .... for instance... init the buffers.
    
    if(true == _candata_array[index].fdenabled)
    {
        // it must be done before the filters because it calls the init of the peripheral again
        if(false == s_fd_configure(_candata_array[index].handle, *embot::hw::can::getBSP().getPROP(p)->fdprop, config.fdconfig.datarate))
        {
            return resNOK;
        }
        _candata_array[index].txfdQ.init(config.txcapacity);
        _candata_array[index].rxfdQ.init(config.rxcapacity);
    }
    else
    {
        _candata_array[index].txQ.init(config.txcapacity);
        _candata_array[index].rxQ.init(config.rxcapacity);
    }
              
    // init the filters
    s_filters_init(_candata_array[index].handle);
    if(false == s_filters_set_all(_candata_array[index].handle, config.acceptextended))
    {
        return resNOK;
    }
    
    // register the callbacks
    if(false == s_registercallbacks(_candata_array[index].handle))
    {
        return resNOK;
    }
    
    // start the driver
    if(false == s_startdriver(_candata_array[index].handle))
    {
        return resNOK;
    }    
        
    embot::core::binary::bit::set(initialisedmask, embot::core::tointegral(p));

    return resOK;
}


result_t can::enable(embot::hw::CAN p)
{
    if(false == initialised(p))
    {
        return resNOK;
    }  
    // i dont enable the TX interrupt because the driver sends frames only on user's request
    // the RX interrupt is instead always enabled
    CriticalSection cs {};
    can::tx_IRQdisable(p);
    can::RX_IRQenable(p);
    return resOK;
}


result_t can::disable(embot::hw::CAN p)
{
    if(false == initialised(p))
    {
        return resNOK;
    }  
    // i disable both TX and RX
    CriticalSection cs {};
    can::RX_IRQdisable(p);
    can::tx_IRQdisable(p);
    return resOK;                  
}    


bool can::fd::supported(embot::hw::CAN p)
{
#if defined(HAL_FDCAN_MODULE_ENABLED)
    return can::supported(p) && (nullptr != embot::hw::can::getBSP().getPROP(p)) && (nullptr != embot::hw::can::getBSP().getPROP(p)->fdprop);
#else
    return false;
#endif
}


bool can::fd::supported(embot::hw::CAN p, DataRate r)
{
    return (true == can::fd::supported(p)) && (embot::core::tointegral(r) < numberofDataRates) && 
           (true == embot::hw::can::getBSP().getPROP(p)->fdprop->timing(r).isused());
}


namespace embot::hw::can {
    
    // the same code for the queues of Frame and of fd::Frame    
    template<typename Q, typename F>
    static result_t s_put(CANdata &data, Q &queue, const F &frame)
    {
        CriticalSection cs {};
        
        if(true == queue.full())
        {
            if(Overflow::refuse == data.config.txoverflow)
            {
                data.statistics.txrefused++;
                return resNOK;
            }
            queue.pop();
            data.statistics.txdropped++;
        }    
        
        queue.push(frame);
        data.statistics.txmaxfill = std::max(data.statistics.txmaxfill, queue.size());
        
        return resOK; 
    }
    
    template<typename Q, typename F>
    static result_t s_get(Q &queue, F &frame, std::uint8_t &remaining)
    {
        CriticalSection cs {};
        
        if(true == queue.empty())
        {
            remaining = 0;
            frame = F {};
            return resNOK;
        }
        
        frame = queue.front();        
        queue.pop();
        remaining = queue.size();  
        
        return resOK;         
    }
    
} // namespace embot::hw::can {


result_t can::put(embot::hw::CAN p, const Frame &frame)
{
    if(false == initialised(p))
    {
        return resNOK;
    }  
    
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    return (true == data.fdenabled) ? s_put(data, data.txfdQ, fd::Frame {frame}) : s_put(data, data.txQ, frame);
}


result_t can::put(embot::hw::CAN p, const fd::Frame &frame)
{
    if(false == initialised(p))
    {
        return resNOK;
    }  
    
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    if(true == data.fdenabled)
    {
        return s_put(data, data.txfdQ, frame);
    }
    
    Frame classic {};
    return (true == frame.to(classic)) ? s_put(data, data.txQ, classic) : resNOK;
}


std::uint8_t can::outputqueuesize(embot::hw::CAN p)
{
    if(false == initialised(p))
    {
        return 0;
    } 
    
    CriticalSection cs {};
    return _candata_array[embot::core::tointegral(p)].txsize();   
}


std::uint8_t can::inputqueuesize(embot::hw::CAN p)
{
    if(false == initialised(p))
    {
        return 0;
    } 
    
    CriticalSection cs {};
    return _candata_array[embot::core::tointegral(p)].rxsize();            
}


result_t can::transmit(embot::hw::CAN p)
{
    if(false == initialised(p))
    {
        return resNOK;
    } 
    
    // it is safe also if a transmission is ongoing: the order of the frames is always the one of the put()
    can::s_tx_process(p);     
    return resOK;     
}


result_t can::get(embot::hw::CAN p, Frame &frame, std::uint8_t &remaining)
{
    if(false == initialised(p))
    {
        return resNOK;
    } 
    
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    if(true == data.fdenabled)
    {   // a CAN FD frame cannot stay in a Frame. remaining is 0, so that who loops until it is 0 does not loop forever
        remaining = 0;
        frame = Frame {};
        return resNOK;
    }
    
    return s_get(data.rxQ, frame, remaining);
}


result_t can::get(embot::hw::CAN p, fd::Frame &frame, std::uint8_t &remaining)
{
    if(false == initialised(p))
    {
        return resNOK;
    } 
    
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    if(true == data.fdenabled)
    {
        return s_get(data.rxfdQ, frame, remaining);
    }
    
    Frame classic {};
    const result_t r = s_get(data.rxQ, classic, remaining);
    frame = fd::Frame {classic};
    return r;
}


result_t can::getstatistics(embot::hw::CAN p, Statistics &statistics)
{
    if(false == initialised(p))
    {
        return resNOK;
    } 
    
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    CriticalSection cs {};
    s_hw_collecterrors(data);
    statistics = data.statistics;
    return resOK;
}


result_t can::clearstatistics(embot::hw::CAN p)
{
    if(false == initialised(p))
    {
        return resNOK;
    } 
    
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    CriticalSection cs {};
    s_hw_collecterrors(data);   // so that also the peripheral restarts from zero
    data.statistics = Statistics {};
    return resOK;
}


result_t can::setfilters(embot::hw::CAN p, std::uint8_t address)
{
    if(false == initialised(p))
    {
        return resNOK;
    } 
    
    std::uint8_t index = embot::core::tointegral(p);
    
    return s_filters_set(_candata_array[index].handle, address);
}

bool can::lock(embot::hw::CAN p, embot::hw::can::Direction dir)
{
    if(true == initialised(p))
    {
        CriticalSection cs {};
        if(embot::hw::can::Direction::TX == dir)
        {
            return can::tx_IRQdisable(p);
        }
        else
        {
            can::RX_IRQdisable(p);
            return true;
        }
    }     
    
    return false;
}


void can::unlock(embot::hw::CAN p, embot::hw::can::Direction dir, bool lockstatus)
{
    if(true == initialised(p))
    {
        CriticalSection cs {};
        if(embot::hw::can::Direction::TX == dir)
        {        
            can::tx_IRQresume(p, lockstatus);
        }
        else
        {
            can::RX_IRQenable(p);
        }
    } 
}
  

// - private part which does not depend on stm2hal


// it moves the oldest frame from the tx queue to the peripheral. false if there is nothing else to move.
// the extraction from the queue and the insertion in the hw fifo are done in the same critical section. so, the order of
// transmission is the one of put() even if the function is called at the same time by some threads and by the ISR
template<typename Q>
static bool s_tx_moveoneframe_from(can::CANdata &data, Q &queue)
{
    can::CriticalSection cs {};
    
    if((true == queue.empty()) || (false == can::s_hw_txhasroom(data.handle)))
    {
        return false;
    }
    
    if(false == can::s_hw_tx(data.handle, queue.front()))
    {   // the frame stays in the queue: the next call tries again
        data.statistics.txfailed++;
        return false;
    }
    
    queue.pop();
    data.inflight++;
    data.notifyempty = true;
    
    return true;
}


static bool can::s_tx_moveoneframe(embot::hw::CAN p)
{
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    return (true == data.fdenabled) ? s_tx_moveoneframe_from(data, data.txfdQ) : s_tx_moveoneframe_from(data, data.txQ);
}


static void can::s_tx_notifyframesgone(embot::hw::CAN p)
{
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    std::uint8_t gone {0};
    
    {
        // we ask to the peripheral how many frames are left and we dont rely on the number of interrupts
        CriticalSection cs {};
        const std::uint8_t pending = std::min(s_hw_txpending(data.handle), data.inflight);
        gone = data.inflight - pending;
        data.inflight = pending;
    }
    
    for(std::uint8_t i=0; i<gone; i++)
    {
        data.config.ontxframe.execute();
    }
}

// the tx engine. it is called by transmit() and by the CAN IRQ handler, also one on top of the other
static void can::s_tx_process(embot::hw::CAN p)
{
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    // one critical section per frame, so that the interrupts are not masked for the time of the whole filling.
    // we notify at every step because if the bus is always busy the hw fifo may never get empty and the ISR may never come
    do
    {
        s_tx_notifyframesgone(p);
    } 
    while(true == s_tx_moveoneframe(p));
    
    bool alldone {false};
    {
        CriticalSection cs {};
        if(data.inflight > 0)
        {   // if the hw fifo got empty in the meantime its flag is pending: the ISR is executed at the end of the critical section
            tx_IRQenable(p);
        }
        else
        {
            tx_IRQdisable(p);
            alldone = (0 == data.txsize()) && data.notifyempty;
            if(true == alldone)
            {
                data.notifyempty = false;
            }
        }
    }
    
    if(true == alldone)
    {
        data.config.txqueueempty.execute();
    }
}

template<typename Q, typename F>
static void s_rx_store(can::CANdata &data, Q &queue, const F &frame)
{
    can::CriticalSection cs {};
    
    if(true == queue.full())
    {   // we remove the oldest frame
        queue.pop();
        data.statistics.rxdropped++;
    }
    queue.push(frame);
    data.statistics.rxmaxfill = std::max(data.statistics.rxmaxfill, queue.size());
}


// called only by the CAN IRQ handler.
// one interrupt may be for more than one frame, so we read until the hw fifo is empty
static void can::s_rx_drain(embot::hw::CAN p)
{
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    
    while(true == s_hw_rxavailable(data.handle))
    {
        fd::Frame frame {};
        if(false == s_hw_rx(data.handle, frame))
        {   // the frame is still there: we must not loop forever inside the ISR
            return;
        }
        
        if(true == data.fdenabled)
        {
            s_rx_store(data, data.rxfdQ, frame);
        }
        else
        {
            Frame classic {};
            if(false == frame.to(classic))
            {   // it can happen only if the bsp opens the peripheral in FD mode, as on the amcbldc
                data.statistics.rxdiscarded++;
                continue;
            }
            s_rx_store(data, data.rxQ, classic);
        }
        
        data.config.onrxframe.execute();
    }
}


void can::callbackOnTXcompletion(embot::hw::can::CAN_Handle* hcan)
{
    // this function is called inside IRQ handler of stm32hal.     
    embot::hw::CAN p = toCAN(hcan); 
    
    // i need to check that the interrupt is on the peripheral I have initialised.    
    if( (embot::hw::CAN::none != p) && initialised(p) )
    {        
        s_tx_process(p);
    }
}

#if defined(HAL_CAN_MODULE_ENABLED) 
void can::callbackOnRXcompletion(embot::hw::can::CAN_Handle* hcan)
{
    // this function is called inside IRQ handler of stm32hal.
    embot::hw::CAN p = toCAN(hcan); 
    
    // i need to check that the interrupt is on the peripheral I have initialised. 
    if( (embot::hw::CAN::none != p) && initialised(p) )
    {
        s_rx_drain(p);
    }
}
#elif defined(HAL_FDCAN_MODULE_ENABLED) 
void can::callbackOnRXcompletion(embot::hw::can::CAN_Handle* hcan, uint32_t RxFifo0ITs)
{  
    // also when the fifo is full or when a message is lost there is something to read
    if((RxFifo0ITs & (FDCAN_IT_RX_FIFO0_NEW_MESSAGE | FDCAN_IT_RX_FIFO0_FULL | FDCAN_IT_RX_FIFO0_MESSAGE_LOST)) != 0) 
    {        
        // this function is called inside IRQ handler of stm32hal.
        embot::hw::CAN p = toCAN(hcan); 
        
        // i need to check that the interrupt is on the peripheral I have initialised. 
        if( (embot::hw::CAN::none != p) && initialised(p) )
        {
            if((RxFifo0ITs & FDCAN_IT_RX_FIFO0_MESSAGE_LOST) != 0)
            {
                _candata_array[embot::core::tointegral(p)].statistics.rxlost++;
            }
            s_rx_drain(p);
        }
    }
}

void can::callbackOnErrorStatus(embot::hw::can::CAN_Handle* hcan, uint32_t ErrorStatusITs)
{
    // this function is called inside IRQ handler of stm32hal.
    embot::hw::CAN p = toCAN(hcan); 
    
    if((embot::hw::CAN::none == p) || (false == initialised(p)) || (0 == (ErrorStatusITs & FDCAN_IT_BUS_OFF)))
    {
        return;
    }
    
    // the interrupt is called at every change of the bus-off status: we must act only when we enter in it
    if(0 != (hcan->Instance->PSR & FDCAN_PSR_BO))
    {
        _candata_array[embot::core::tointegral(p)].statistics.busoff++;
        // at bus-off the FDCAN sets INIT and stops. unlike the bxCAN it has no automatic recovery: we must clear INIT. 
        // then, the peripheral waits for 129 x 11 recessive bits before it uses the bus again. 
        // the frames which are in the hw tx fifo are kept.
        CLEAR_BIT(hcan->Instance->CCCR, FDCAN_CCCR_INIT);
    }
}

void can::callbackOnError(embot::hw::can::CAN_Handle* hcan)
{
    // this function is called inside IRQ handler of stm32hal, at every interrupt if ErrorCode is not zero
    embot::hw::CAN p = toCAN(hcan); 
    
    if((embot::hw::CAN::none == p) || (false == initialised(p)) || (0 == (hcan->ErrorCode & HAL_FDCAN_ERROR_LOG_OVERFLOW)))
    {
        return;
    }
    
    hcan->ErrorCode &= ~HAL_FDCAN_ERROR_LOG_OVERFLOW;
    
    // the counter of the peripheral stops at 255 and the interrupt comes w/ the next error
    CANdata &data = _candata_array[embot::core::tointegral(p)];
    CriticalSection cs {};
    s_hw_collecterrors(data);
    data.statistics.buserrors++;
}
#endif

// - private part which depends strictly on stm32 hal

// we need to manage two cases: one with HAL_CAN_MODULE_ENABLED and one with HAL_FDCAN_MODULE_ENABLED

#if defined(HAL_CAN_MODULE_ENABLED) && defined(STM32HAL_STM32L4) && (STM32HAL_DRIVER_VERSION < 0x183)
    #define STM32HAL_HAS_CAN_API_PRE_V183
    #warning using can api pre hal driver v183 ... think of updating the stm32hal
    #error UPDATE the application to use a newer version of stm32 lib
#endif


// - definition of helper functions which are not in the API

static void can::RX_IRQenable(embot::hw::CAN p)
{   
    std::uint8_t index = embot::core::tointegral(p);
#if defined(HAL_CAN_MODULE_ENABLED)
    HAL_CAN_ActivateNotification(_candata_array[index].handle, CAN_IT_RX_FIFO0_MSG_PENDING);
#elif defined(HAL_FDCAN_MODULE_ENABLED)  
    HAL_FDCAN_ActivateNotification(_candata_array[index].handle, FDCAN_IT_RX_FIFO0_NEW_MESSAGE | FDCAN_IT_RX_FIFO0_FULL | FDCAN_IT_RX_FIFO0_MESSAGE_LOST, 0);
#endif
}


static void can::RX_IRQdisable(embot::hw::CAN p)
{
    std::uint8_t index = embot::core::tointegral(p);
#if defined(HAL_CAN_MODULE_ENABLED)
    HAL_CAN_DeactivateNotification(_candata_array[index].handle, CAN_IT_RX_FIFO0_MSG_PENDING);
#elif defined(HAL_FDCAN_MODULE_ENABLED)  
    HAL_FDCAN_DeactivateNotification(_candata_array[index].handle, FDCAN_IT_RX_FIFO0_NEW_MESSAGE | FDCAN_IT_RX_FIFO0_FULL | FDCAN_IT_RX_FIFO0_MESSAGE_LOST); 
#endif        
}


static void can::tx_IRQenable(embot::hw::CAN p)
{
    std::uint8_t index = embot::core::tointegral(p);
#if defined(HAL_CAN_MODULE_ENABLED)
    HAL_CAN_ActivateNotification(_candata_array[index].handle, CAN_IT_TX_MAILBOX_EMPTY);
#elif defined(HAL_FDCAN_MODULE_ENABLED)  
    HAL_FDCAN_ActivateNotification(_candata_array[index].handle, FDCAN_IT_TX_FIFO_EMPTY, 0);
    // comments / doubts
    // 1. we use FDCAN_IT_TX_COMPLETE or FDCAN_IT_TX_FIFO_EMPTY?            
#endif
    
} 

static bool can::tx_IRQdisable(embot::hw::CAN p)
{
    std::uint8_t index = embot::core::tointegral(p);
    volatile bool enabled = true;
#if defined(HAL_CAN_MODULE_ENABLED)
    enabled = ((_candata_array[index].handle->Instance->IER & (CAN_IT_TX_MAILBOX_EMPTY)) == (CAN_IT_TX_MAILBOX_EMPTY));
    HAL_CAN_DeactivateNotification(_candata_array[index].handle, CAN_IT_TX_MAILBOX_EMPTY);
#elif defined(HAL_FDCAN_MODULE_ENABLED) 
    enabled = ((_candata_array[index].handle->Instance->IE & (FDCAN_IT_TX_FIFO_EMPTY)) == (FDCAN_IT_TX_FIFO_EMPTY));  
    HAL_FDCAN_DeactivateNotification(_candata_array[index].handle, FDCAN_IT_TX_FIFO_EMPTY);   
#endif    
    return enabled;    
}

static void can::tx_IRQresume(embot::hw::CAN p, const bool previouslyenabled)
{
    std::uint8_t index = embot::core::tointegral(p);
    if(true == previouslyenabled)
    {
#if defined(HAL_CAN_MODULE_ENABLED)        
        HAL_CAN_ActivateNotification(_candata_array[index].handle, CAN_IT_TX_MAILBOX_EMPTY);
#elif defined(HAL_FDCAN_MODULE_ENABLED)  
        HAL_FDCAN_ActivateNotification(_candata_array[index].handle, FDCAN_IT_TX_FIFO_EMPTY, 0);  
#endif         
    }
} 

static bool can::s_filters_init(embot::hw::can::CAN_Handle *hcan)
{
#if defined(HAL_CAN_MODULE_ENABLED)
    
    CAN_FilterTypeDef sFilterConfig;

    sFilterConfig.FilterMode = CAN_FILTERMODE_IDMASK;
    sFilterConfig.FilterScale = CAN_FILTERSCALE_32BIT;
    sFilterConfig.FilterIdHigh = 0x0000;
    sFilterConfig.FilterIdLow = 0x0000;
    sFilterConfig.FilterMaskIdHigh = 0x0000;
    sFilterConfig.FilterMaskIdLow = 0x0000;
    sFilterConfig.FilterFIFOAssignment = 0;
    sFilterConfig.FilterActivation = ENABLE;
    sFilterConfig.FilterBank = 0;
    sFilterConfig.SlaveStartFilterBank = 14; // For single CAN instances, this parameter is meaningless

    if(HAL_CAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {  
        return false;    
    } 
    
    return true;
    
#elif defined(HAL_FDCAN_MODULE_ENABLED)  

#if defined(debug_DISABLE_HAL_FDCAN_ConfigGlobalFilter)

    FDCAN_FilterTypeDef sFilterConfig {};     
    sFilterConfig.IdType = FDCAN_STANDARD_ID;
    sFilterConfig.FilterIndex = 0;  
    sFilterConfig.FilterType = FDCAN_FILTER_MASK; // Classic filter: FilterID1 = filter, FilterID2 = mask
    sFilterConfig.FilterConfig = FDCAN_FILTER_TO_RXFIFO0; // Store in Rx FIFO 0 if filter matches
    sFilterConfig.FilterID1 = 0; // must be a number between: 0 and 0x7FF, if IdType is FDCAN_STANDARD_ID
    sFilterConfig.FilterID2 = 0; // must be a number between: 0 and 0x7FF, if IdType is FDCAN_STANDARD_ID
       
    if(HAL_FDCAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {
        return false;
    }

#else    
    
    // marco.accame on 9 aug 2022: we must config the global filter to actually ... filter IDs
    HAL_FDCAN_ConfigGlobalFilter(hcan, FDCAN_REJECT, FDCAN_REJECT, FDCAN_FILTER_REMOTE, FDCAN_REJECT_REMOTE); // FDCAN_FILTER_REMOTE

#endif

    return true;
#endif    
}

static result_t can::s_filters_set(embot::hw::can::CAN_Handle *hcan, std::uint8_t address)
{

#if defined(HAL_CAN_MODULE_ENABLED)
    
    // for CAN driver we need two filters per class
    can::s_filters_set_by_class(hcan, 0, cls_bootloader, 0, address);
    can::s_filters_set_by_class(hcan, 2, cls_as_polling, 0, address); 
    can::s_filters_set_by_class(hcan, 4, cls_mc_polling, 0, address); 
    
#elif defined(HAL_FDCAN_MODULE_ENABLED)    

    #if 0
    for address = z i need to discard every id and keep only those which ends with 
    - 0x------0F    broadcast sent by host w/ id 0
    - 0x------0z    unicast send by host with id 0
    if i want to discard even more, i can accept only those messages belonging to a given class s such as
    mc-polling (s = 0), as-polling (s= 2), bootloader (s = 7)
    - 0x-----c0.
    
    hence i keep only:
    - 0x0000000F [ mc polling broadcast]
    - 0x0000000z [ mc polling unicast]
    - 0x0000020F [ as polling broadcast]
    - 0x0000020z [ as polling unicast] 
    - 0x0000070F [ bootloader broadcast]
    - 0x0000070z [ bootloader unicast]  

    if i use `Filter for dedicated IDs` i can use three rules with ...
    #endif 
        
    can::s_filters_set_by_class(hcan, 0, cls_bootloader, 0, address);
    can::s_filters_set_by_class(hcan, 1, cls_as_polling, 0, address); 
    can::s_filters_set_by_class(hcan, 2, cls_mc_polling, 0, address);    
    
    #if 0
    i also add the reception of mc-streaming received only from address 0
    #endif
    
    can::s_filters_set_by_class(hcan, 3, cls_mc_streaming, 0, 0);

#endif
    
    return resOK;   
}

bool can::s_filters_set_all(embot::hw::can::CAN_Handle *hcan, bool acceptextended)
{
    
#if defined(HAL_CAN_MODULE_ENABLED)
    
    // the mask is all zeros, so the filter accepts both standard and extended ids: acceptextended is not used 
    (void)acceptextended;
    
    CAN_FilterTypeDef sFilterConfig;

    sFilterConfig.FilterMode = CAN_FILTERMODE_IDMASK;
    sFilterConfig.FilterScale = CAN_FILTERSCALE_32BIT;
    sFilterConfig.FilterIdHigh = 0x0000;
    sFilterConfig.FilterIdLow = 0x0000;
    sFilterConfig.FilterMaskIdHigh = 0x0000;
    sFilterConfig.FilterMaskIdLow = 0x0000;
    sFilterConfig.FilterFIFOAssignment = 0;
    sFilterConfig.FilterActivation = ENABLE;
    sFilterConfig.FilterBank = 0;
    sFilterConfig.SlaveStartFilterBank = 14; // For single CAN instances, this parameter is meaningless

    if(HAL_CAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {  
        return false;    
    } 
    
    return true;
    
#elif defined(HAL_FDCAN_MODULE_ENABLED)

    FDCAN_FilterTypeDef sFilterConfig {};     
    sFilterConfig.IdType = FDCAN_STANDARD_ID;
    sFilterConfig.FilterIndex = 0;  
    sFilterConfig.FilterConfig = FDCAN_FILTER_TO_RXFIFO0; // Store in Rx FIFO 0 if filter matches
    sFilterConfig.FilterType = FDCAN_FILTER_RANGE; // from FilterID1 to FilterID2        
    sFilterConfig.FilterID1 = 0x000;
    sFilterConfig.FilterID2 = 0x7FF;
       
    if(HAL_FDCAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {
        return false;
    }
    
    if(true == acceptextended)
    {   // accept every extended id. it requires hcan->Init.ExtFiltersNbr >= 1, else HAL_FDCAN_ConfigFilter() fails and we return false 
        FDCAN_FilterTypeDef sExtFilterConfig {};     
        sExtFilterConfig.IdType = FDCAN_EXTENDED_ID;
        sExtFilterConfig.FilterIndex = 0;  
        sExtFilterConfig.FilterConfig = FDCAN_FILTER_TO_RXFIFO0;
        sExtFilterConfig.FilterType = FDCAN_FILTER_RANGE;
        sExtFilterConfig.FilterID1 = 0x00000000;
        sExtFilterConfig.FilterID2 = 0x1FFFFFFF;
        
        if(HAL_FDCAN_ConfigFilter(hcan, &sExtFilterConfig) != HAL_OK)
        {
            return false;
        }
    }

    return true;   
    
#endif 
}

bool can::s_filters_set_by_class(embot::hw::can::CAN_Handle *hcan, uint8_t filternumber, uint8_t cls, uint8_t src, uint8_t dst)
{
    
#if defined(HAL_CAN_MODULE_ENABLED)
    
    CAN_FilterTypeDef sFilterConfig {};

    sFilterConfig.FilterMode = CAN_FILTERMODE_IDLIST;
    sFilterConfig.FilterScale = CAN_FILTERSCALE_32BIT;
    // marco.accame on 4 aug 2022:the ID11 is shifted by 5 positions, very likely because in this way the ID11 is paled at start of the U16 boundary

    //sFilterConfig.FilterIdHigh = (0x200 | address) << 5;
    sFilterConfig.FilterIdHigh = ((static_cast<uint32_t>(cls)<<8) | (static_cast<uint32_t>(src)<<4) | (dst&0xf)) << 5;
    sFilterConfig.FilterIdLow = 0x0000;
    sFilterConfig.FilterMaskIdHigh = 0x0000;
    sFilterConfig.FilterMaskIdLow = 0x0000;
    sFilterConfig.FilterFIFOAssignment = 0;
    sFilterConfig.FilterActivation = ENABLE;
    sFilterConfig.FilterBank = filternumber;
    sFilterConfig.SlaveStartFilterBank = 0; // For single CAN instances, this parameter is meaningless

    if(HAL_CAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {
        return false;
    }
        
    // marco.accame on 4 sept 2020: i dont understand why it is shifted by 5 ... but for now i keep it as it s. i will investigate it later    
    //sFilterConfig.FilterIdHigh = 0x20F << 5;
    sFilterConfig.FilterIdHigh = ((static_cast<uint32_t>(cls)<<8) | (static_cast<uint32_t>(src)<<4) | 0x00F) << 5;
    sFilterConfig.FilterIdLow = 0x0000;
    sFilterConfig.FilterMaskIdHigh = 0x0000;
    sFilterConfig.FilterMaskIdLow = 0x0000;
    sFilterConfig.FilterActivation = ENABLE;
    sFilterConfig.FilterBank = filternumber+1;
    sFilterConfig.SlaveStartFilterBank = 0; // For single CAN instances, this parameter is meaningless
    if(HAL_CAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {
        return false;
    }  
    
    return true;
    
#elif defined(HAL_FDCAN_MODULE_ENABLED)

    // marco.accame on 13 oct 2020: 
    // tests are required to verify if the filters are effective to avoid reception of unwanted frames
    // marco.accame on 03 aug 2022:
    // tests done. all is ok

    FDCAN_FilterTypeDef sFilterConfig {};     
    sFilterConfig.IdType = FDCAN_STANDARD_ID;
    sFilterConfig.FilterIndex = filternumber;  
    sFilterConfig.FilterConfig = FDCAN_FILTER_TO_RXFIFO0; // Store in Rx FIFO 0 if filter matches
    if(cls_mc_streaming == cls)
    {
        sFilterConfig.FilterType = FDCAN_FILTER_RANGE; // from FilterID1 to FilterID2        
        sFilterConfig.FilterID1 = (static_cast<uint32_t>(cls)<<8) | (static_cast<uint32_t>(src)<<4) | 0x0; // must be a number between: 0 and 0x7FF, if IdType is FDCAN_STANDARD_ID
        sFilterConfig.FilterID2 = (static_cast<uint32_t>(cls)<<8) | (static_cast<uint32_t>(src)<<4) | 0xf; // must be a number between: 0 and 0x7FF, if IdType is FDCAN_STANDARD_ID
    }
    else
    {
        sFilterConfig.FilterType = FDCAN_FILTER_DUAL; // Dual ID filter for FilterID1 or FilterID2        
        sFilterConfig.FilterID1 = (static_cast<uint32_t>(cls)<<8) | (static_cast<uint32_t>(src)<<4) | 0x00F; // must be a number between: 0 and 0x7FF, if IdType is FDCAN_STANDARD_ID
        sFilterConfig.FilterID2 = (static_cast<uint32_t>(cls)<<8) | (static_cast<uint32_t>(src)<<4) | (dst&0xf); // must be a number between: 0 and 0x7FF, if IdType is FDCAN_STANDARD_ID
    }
       
    if(HAL_FDCAN_ConfigFilter(hcan, &sFilterConfig) != HAL_OK)
    {
        return false;
    }
    
    return true;   
    
#endif 
}


static bool can::s_registercallbacks(embot::hw::can::CAN_Handle *hcan)
{  

#if defined(HAL_CAN_MODULE_ENABLED)    
    
    if(HAL_OK != HAL_CAN_RegisterCallback(hcan, HAL_CAN_TX_MAILBOX0_COMPLETE_CB_ID, can::callbackOnTXcompletion))
        return false; //TODO: adding clear of vector
    if(HAL_OK != HAL_CAN_RegisterCallback(hcan, HAL_CAN_TX_MAILBOX1_COMPLETE_CB_ID, can::callbackOnTXcompletion))
        return false; //TODO: adding clear of vector
    if(HAL_OK != HAL_CAN_RegisterCallback(hcan, HAL_CAN_TX_MAILBOX2_COMPLETE_CB_ID, can::callbackOnTXcompletion))
        return false; //TODO: adding clear of vector
    if(HAL_OK != HAL_CAN_RegisterCallback(hcan, HAL_CAN_RX_FIFO0_MSG_PENDING_CB_ID, can::callbackOnRXcompletion))
        return false; //TODO: adding clear of vector    

#elif defined(HAL_FDCAN_MODULE_ENABLED)   
    
    HAL_FDCAN_RegisterCallback(hcan, HAL_FDCAN_TX_FIFO_EMPTY_CB_ID, can::callbackOnTXcompletion);
    HAL_FDCAN_RegisterRxFifo0Callback(hcan, can::callbackOnRXcompletion);
    HAL_FDCAN_RegisterErrorStatusCallback(hcan, can::callbackOnErrorStatus);
    HAL_FDCAN_RegisterCallback(hcan, HAL_FDCAN_ERROR_CALLBACK_CB_ID, can::callbackOnError);
    
#endif 
    
    return true;
}    


static void can::s_hw_collecterrors(CANdata &data)
{
#if defined(HAL_FDCAN_MODULE_ENABLED)
    // the peripheral counts the errors up to 255 and it clears the counter at every read of ECR
    data.statistics.buserrors += (data.handle->Instance->ECR & FDCAN_ECR_CEL) >> FDCAN_ECR_CEL_Pos;
    
    if(0 != (data.handle->Instance->IR & FDCAN_IR_PED))
    {
        __HAL_FDCAN_CLEAR_FLAG(data.handle, FDCAN_FLAG_DATA_PROTOCOL_ERROR);
        data.statistics.dataphaseerror = true;
    }
#endif
}


static bool can::s_fd_configure(embot::hw::can::CAN_Handle *hcan, const bsp::fd::PROP &prop, fd::DataRate rate)
{
#if defined(HAL_FDCAN_MODULE_ENABLED)
    // the bsp has already called HAL_FDCAN_Init(). we call it again w/ what is required by CAN FD: clocks, pins and IRQs dont change
    const bsp::fd::Timing &a = prop.arbitration;
    const bsp::fd::Timing &d = prop.timing(rate);
    
    hcan->Init.FrameFormat = FDCAN_FRAME_FD_BRS;    // it manages all the formats, also the classic one
    hcan->Init.NominalPrescaler = a.prescaler;
    hcan->Init.NominalSyncJumpWidth = a.sjw;
    hcan->Init.NominalTimeSeg1 = a.seg1;
    hcan->Init.NominalTimeSeg2 = a.seg2;
    hcan->Init.DataPrescaler = d.prescaler;
    hcan->Init.DataSyncJumpWidth = d.sjw;
    hcan->Init.DataTimeSeg1 = d.seg1;
    hcan->Init.DataTimeSeg2 = d.seg2;
#if defined(STM32HAL_STM32H7)
    // on the STM32G4 the elements of the message RAM always have 64 bytes
    hcan->Init.RxFifo0ElmtSize = FDCAN_DATA_BYTES_64;
    hcan->Init.TxElmtSize = FDCAN_DATA_BYTES_64;
#endif
    if(HAL_OK != HAL_FDCAN_Init(hcan))
    {
        return false;
    }
    
    // at high rates the transmitter receives its own bit after its sample point, because of the delay of the transceiver. so, it
    // must use a second sample point: the measured delay + this offset. the peripheral can do it only w/ prescaler 1 or 2
    if(d.prescaler <= 2)
    {
        const std::uint32_t offset = d.prescaler * (1u + d.seg1);
        if((HAL_OK != HAL_FDCAN_ConfigTxDelayCompensation(hcan, offset, 0)) || (HAL_OK != HAL_FDCAN_EnableTxDelayCompensation(hcan)))
        {
            return false;
        }
    }
    return true;
#else
    return false;
#endif
}


static bool can::s_startdriver(embot::hw::can::CAN_Handle *hcan)
{  

#if defined(HAL_CAN_MODULE_ENABLED)    
        
    if(HAL_OK != HAL_CAN_Start(hcan))
    {
        return false; 
    }

#elif defined(HAL_FDCAN_MODULE_ENABLED)   

    // always enabled, also if can::disable() is called: else the peripheral would stay in bus-off forever
    if(HAL_OK != HAL_FDCAN_ActivateNotification(hcan, FDCAN_IT_BUS_OFF | FDCAN_IT_ERROR_LOGGING_OVERFLOW, 0))
    {
        return false;
    }
    
    if(HAL_OK != HAL_FDCAN_Start(hcan))
    {
        return false;
    }
    
#endif 
    
    return true;
}  


#if defined(HAL_FDCAN_MODULE_ENABLED)

// the HAL library is definde by type (e.g., STM32HAL_STM32G4 / STM32HAL_STM32H7) and version number expressed by STM32HAL_DRIVER_VERSION (e.g., 0x1B5)
#if defined(STM32HAL_STM32H7) && (STM32HAL_DRIVER_VERSION >= 0x1B5)
    #undef STM32HAL_HAS_API_with_shifted_datalenght
    static_assert(FDCAN_DLC_BYTES_1 == ((uint32_t)0x00000001U), "error: API use datalenght w/ no shift");
#else
    // this is sadly the normal case until we found out that H7 HAL version 1B5 has become normal w/ no shift
    // but maybe some other HAL do the change, for instance STM32HAL_STM32G4
    #define STM32HAL_HAS_API_with_shifted_datalenght
    static_assert(FDCAN_DLC_BYTES_1 == ((uint32_t)0x00010000U), "error: API use datalenght shifter by 16");
#endif


namespace stm32utils {
    
// the size of the payload for each DLC, when the frame is CAN FD
constexpr uint8_t sizes[16] {0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64};

// framesize must be one of sizes[]
uint32_t todatalength(uint8_t framesize)
{
    uint32_t r {0};
    while((r < 15) && (sizes[r] < framesize)) { r++; }
#if defined(STM32HAL_HAS_API_with_shifted_datalenght)
    r = r << 16; // uses FDCAN_DLC_BYTES_0, FDCAN_DLC_BYTES_1, etc. where FDCAN_DLC_BYTES_x is x << 16
#endif    
    return r;
}

uint8_t toframesize(uint32_t datalength)
{
    uint32_t r {datalength};
#if defined(STM32HAL_HAS_API_with_shifted_datalenght)
    r = datalength >> 16;
#endif    
    return sizes[r & 0x0f];
}

} // namespace stm32utils {

#endif // #if defined(HAL_FDCAN_MODULE_ENABLED)


static std::uint8_t can::s_hw_txpending(embot::hw::can::CAN_Handle *hcan)
{
#if defined(HAL_CAN_MODULE_ENABLED)
    constexpr std::uint32_t capacity {3};
    const std::uint32_t free = HAL_CAN_GetTxMailboxesFreeLevel(hcan);
#elif defined(HAL_FDCAN_MODULE_ENABLED)
    #if defined(STM32HAL_STM32H7)
    const std::uint32_t capacity = hcan->Init.TxFifoQueueElmtsNbr;
    #else
    constexpr std::uint32_t capacity {3};  // on the STM32G4 the message RAM has a fixed layout
    #endif
    const std::uint32_t free = HAL_FDCAN_GetTxFifoFreeLevel(hcan);
#endif
    return static_cast<std::uint8_t>((free >= capacity) ? 0 : (capacity - free));
}

static bool can::s_hw_txhasroom(embot::hw::can::CAN_Handle *hcan)
{
#if defined(HAL_CAN_MODULE_ENABLED)
    // the bxCAN is not a fifo: w/ Init.TransmitFifoPriority = DISABLE the mailboxes are sent by priority of the ID. 
    // hence, we use only one at a time to keep the order of put()
    return 0 == s_hw_txpending(hcan);
#elif defined(HAL_FDCAN_MODULE_ENABLED)
    return HAL_FDCAN_GetTxFifoFreeLevel(hcan) > 0;
#endif
}

static bool can::s_hw_tx(embot::hw::can::CAN_Handle *hcan, const Frame &frame)
{
#if defined(HAL_CAN_MODULE_ENABLED)         
    // some versions of the HAL want a non const pointer
    Frame f {frame};
    
    CAN_TxHeaderTypeDef headertx = {0}; // KEEP IT IN STACK
    headertx.ExtId = f.isextended() ? (f.id & 0x1FFFFFFF) : 0;
    headertx.IDE = f.isextended() ? CAN_ID_EXT : CAN_ID_STD;
    headertx.RTR = CAN_RTR_DATA;    
    headertx.StdId = f.isextended() ? 0 : (f.id & 0x7FF);
    headertx.DLC = std::min(f.size, static_cast<std::uint8_t>(8));    
    uint32_t TxMailboxNum {0};                
    return HAL_OK == HAL_CAN_AddTxMessage(hcan, &headertx, f.data, &TxMailboxNum);

#elif defined(HAL_FDCAN_MODULE_ENABLED)  
    
    return s_hw_tx(hcan, fd::Frame {frame});
#endif         
}

static bool can::s_hw_tx(embot::hw::can::CAN_Handle *hcan, fd::Frame f)
{
#if defined(HAL_FDCAN_MODULE_ENABLED)  
    FDCAN_TxHeaderTypeDef headertx = {0}; // KEEP IT IN STACK
    headertx.Identifier = f.extended ? (f.id & 0x1FFFFFFF) : (f.id & 0x7FF);
    headertx.IdType = f.extended ? FDCAN_EXTENDED_ID : FDCAN_STANDARD_ID;
    headertx.TxFrameType = FDCAN_DATA_FRAME;
    headertx.DataLength = stm32utils::todatalength(fd::Frame::tovalidsize(f.size, f.format));
    headertx.ErrorStateIndicator = FDCAN_ESI_ACTIVE; // or FDCAN_ESI_PASSIVE ???
    headertx.BitRateSwitch = (fd::Format::fdbrs == f.format) ? FDCAN_BRS_ON : FDCAN_BRS_OFF;
    headertx.FDFormat = (fd::Format::classic == f.format) ? FDCAN_CLASSIC_CAN : FDCAN_FD_CAN;
    headertx.TxEventFifoControl = FDCAN_NO_TX_EVENTS; // or FDCAN_STORE_TX_EVENTS ??
    headertx.MessageMarker = 0; //  Specifies the message marker to be copied into Tx Event FIFO ... between 0 and 0xFF   
    return HAL_OK == HAL_FDCAN_AddMessageToTxFifoQ(hcan, &headertx, f.data);
#else
    return false;
#endif
}

static bool can::s_hw_rxavailable(embot::hw::can::CAN_Handle *hcan)
{
#if defined(HAL_CAN_MODULE_ENABLED)
    return HAL_CAN_GetRxFifoFillLevel(hcan, CAN_RX_FIFO0) > 0;
#elif defined(HAL_FDCAN_MODULE_ENABLED)
    return HAL_FDCAN_GetRxFifoFillLevel(hcan, FDCAN_RX_FIFO0) > 0;
#endif    
}

static bool can::s_hw_rx(embot::hw::can::CAN_Handle *hcan, fd::Frame &frame)
{
    // the HAL of the FDCAN copies the number of bytes told by the DLC: up to 64. and that happens also w/ classic frames,
    // because a DLC in [9, 15] is legal and means 8 bytes. fd::Frame::data always has room for them.
    std::uint8_t size {0};
    
#if defined(HAL_CAN_MODULE_ENABLED)      
    CAN_RxHeaderTypeDef headerRX = {0}; // KEEP IT IN STACK        
    if(HAL_OK != HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &headerRX, frame.data))
    {
        return false;
    }
    frame.format = fd::Format::classic;
    frame.extended = (CAN_ID_EXT == headerRX.IDE);
    frame.id = frame.extended ? headerRX.ExtId : headerRX.StdId;
    size = static_cast<std::uint8_t>(headerRX.DLC);   
#elif defined(HAL_FDCAN_MODULE_ENABLED)  
    FDCAN_RxHeaderTypeDef headerRX = {0}; // KEEP IT IN STACK   
    if(HAL_OK != HAL_FDCAN_GetRxMessage(hcan, FDCAN_RX_FIFO0, &headerRX, frame.data))
    {
        return false;
    }
    frame.format = (FDCAN_CLASSIC_CAN == headerRX.FDFormat) ? fd::Format::classic : 
                   ((FDCAN_BRS_ON == headerRX.BitRateSwitch) ? fd::Format::fdbrs : fd::Format::fd);
    frame.extended = (FDCAN_EXTENDED_ID == headerRX.IdType);
    frame.id = frame.extended ? (headerRX.Identifier & 0x1FFFFFFF) : (headerRX.Identifier & 0x7FF);
    size = stm32utils::toframesize(headerRX.DataLength);   
#endif  
    
    frame.size = fd::Frame::tovalidsize(size, frame.format);
    std::memset(&frame.data[frame.size], 0, sizeof(frame.data) - frame.size);
    return true;
}


// - stm32hal.lib needs some handlers being compiled in here: IRQ handlers and callbacks.
//   nothing is required 

#endif // EMBOT_ENABLE_hw_can







// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

