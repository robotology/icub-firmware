
/*
 * Copyright (C) 2020 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_os_rtos.h"

#if defined(EMBOT_USE_rtos_cmsisrtx)
// with EMBOT_USE_rtos_cmsisrtx the implementation is in embot_os_rtos_cmsisrtx.cpp
#include "embot_os_rtos_cmsisrtx.cpp"
#elif defined(EMBOT_USE_rtos_freertos)
// with EMBOT_USE_rtos_freertos the implementation is in embot_os_rtos_freertos.cpp
#include "embot_os_rtos_freertos.cpp"
#else
// with EMBOT_USE_rtos_osal the implementation is the rest of this file


// --------------------------------------------------------------------------------------------------------------------
// - external dependencies
// --------------------------------------------------------------------------------------------------------------------

#include "osal.h"
extern uint32_t SystemCoreClock; // osal needs a cpu speed

#include "stdlib.h"

#include "embot_core_binary.h"

#include <map>


// --------------------------------------------------------------------------------------------------------------------
// - the code
// --------------------------------------------------------------------------------------------------------------------



// -- the implemention of thread_props_t


namespace embot { namespace os { namespace rtos {
    

    struct thread_props_Internals
    {
        osal_task_properties_t props {};                
    };
    
    struct thread_props_t::Impl
    {
        thread_props_Internals _internals {};
        
        Impl() 
        {
            _internals.props.function = nullptr;
            _internals.props.param = nullptr;
            _internals.props.priority = 1;
            _internals.props.stacksize = 1;
        }
        
        ~Impl(){}
               
        void prepare(embot::core::fpCaller function, void* param, uint8_t priority, uint16_t stacksize)
        {
           _internals.props.function = function; 
           _internals.props.param = param;
           _internals.props.priority = priority;
           _internals.props.stacksize = stacksize;    
        }
        
        void setprio(uint8_t priority)
        {
           _internals.props.priority = priority; 
        }

        uint8_t getprio() const
        {
           return _internals.props.priority; 
        }
        
        //#warning TODO: solve it       
        void * getstack(uint16_t &size) const
        {
            size = _internals.props.stacksize;
            return nullptr;
        }
        
        bool isvalid() const
        {
            return true;
        }
        
        void release()
        {
            // we do nothing because osal own the memory
        }
    }; 

    thread_props_t::thread_props_t()
    : pImpl(new Impl())
    {   
        
    }

    thread_props_t::~thread_props_t()
    {   
        delete pImpl;
    }
    
    void thread_props_t::prepare(embot::core::fpCaller function, void* param, uint8_t priority, uint16_t stacksize)
    {
        pImpl->prepare(function, param, priority, stacksize);
    }  

    void thread_props_t::setprio(uint8_t priority)
    {
        pImpl->setprio(priority);
    } 

    uint8_t thread_props_t::getprio() const
    {
        return pImpl->getprio();
    } 
    
    void * thread_props_t::getstack (uint16_t &size) const
    {
        return pImpl->getstack(size);
    }
    
    void * thread_props_t::getInternals()
    {
        return &pImpl->_internals;
    }
    
    bool thread_props_t::isvalid() const
    {
        return pImpl->isvalid();
    }
    
    bool thread_props_t::release()
    {
        pImpl->release();
        return false;
    }        

}}} // namespace embot { namespace os { namespace rtos {


// -- the memory of an mq

namespace embot { namespace os { namespace rtos {    
}}} // namespace embot { namespace os { namespace rtos {


// -- the memory of a timer

namespace embot { namespace os { namespace rtos {
}}} // namespace embot { namespace os { namespace rtos {


// -- the memory of a mutex

namespace embot { namespace os { namespace rtos {
}}} // namespace embot { namespace os { namespace rtos {


// -- the memory of a semaphore

namespace embot { namespace os { namespace rtos {
}}} // namespace embot { namespace os { namespace rtos {


// -- the implemention of scheduler_props_t

namespace embot { namespace os { namespace rtos {
        
    
    struct scheduler_props_Internals
    {
        osal_cfg_t cfg {};        
        embot::core::fpWorker oninit {nullptr};            
    };
    
    struct scheduler_props_t::Impl    
    {
        scheduler_props_t *owner {nullptr};
        
        using fpOnOSALerror = void (*) (void* thread, osal_fatalerror_t errorcode, const char * errormsg);
        
        scheduler_props_Internals _internals {};
        
        
        Impl(scheduler_props_t *o) { owner = o; }
        
        ~Impl() {}
        
        void reset()
        {
            std::memset(&_internals.cfg, 0, sizeof(osal_cfg_t));
            
            _internals.cfg.rtostype = osal_rtostype_oosiit;
            _internals.cfg.memorymodel = osal_memmode_dynamic;
            _internals.cfg.prio = 15;
            _internals.cfg.cpufam = osal_cpufam_armcm4;  
            _internals.cfg.cpufreq = 0; 
            _internals.cfg.tick = embot::core::time1millisec;
            _internals.cfg.launcherstacksize = 2048;
            _internals.cfg.idlestacksize = 512;
            _internals.cfg.roundrobin = osal_false;
            _internals.cfg.roundrobintick = 0;
            _internals.cfg.tasknum = 0;
            // etc.
            _internals.cfg.extfn.usr_on_fatal_error = nullptr;
            _internals.cfg.extfn.usr_on_idle = nullptr;    
        }
                
        void prepare(embot::core::Time ticktime, uint16_t initstacksize, uint16_t idlestacksize, uint16_t timerstacksize,
                 embot::core::fpWorker onidle, embot::core::fpWorker oninit, fpOnOSerror onerror)
        {
        
            reset();
            _internals.cfg.cpufreq = SystemCoreClock;
            _internals.cfg.tick = ticktime;            
            _internals.cfg.launcherstacksize = initstacksize;        
            _internals.cfg.idlestacksize = idlestacksize;  
            _internals.cfg.extfn.usr_on_fatal_error = reinterpret_cast<fpOnOSALerror>(onerror);
            _internals.cfg.extfn.usr_on_idle = onidle; 
            _internals.oninit = oninit;
            //timerstacksize is not used by osal
        }  

        bool isvalid() const
        {
            return true;
        }
        
        //#warning TODO: solve it
        void * getinitstack(uint16_t &stacksize) const
        {
            stacksize = _internals.cfg.launcherstacksize;
            return nullptr; //_internals.init_props.getstack();
        }  
        
        //#warning TODO: solve it
        void * getidlestack(uint16_t &stacksize) const
        {
            stacksize = _internals.cfg.idlestacksize;
            return nullptr; //_thr_idle_props.getstack();
        } 
        
        bool releaseinit()
        {
            return true;
        }
    };  



    scheduler_props_t::scheduler_props_t()
    : pImpl(new Impl(this))
    {           
    }

    scheduler_props_t::~scheduler_props_t()
    {   
        delete pImpl;
    }

    
    void scheduler_props_t::prepare(embot::core::Time ticktime, uint16_t initstacksize, uint16_t idlestacksize, uint16_t timerstacksize,
                 embot::core::fpWorker onidle, embot::core::fpWorker oninit, fpOnOSerror onerror)
    {
        pImpl->prepare(ticktime, initstacksize, idlestacksize, timerstacksize, onidle, oninit, onerror);
    }  

    void * scheduler_props_t::getInternals()
    {
        return &pImpl->_internals;
    }
   
    bool scheduler_props_t::isvalid() const
    {
        return true;
    }
    
    void * scheduler_props_t::getidlestack(uint16_t &size) const
    {
        return pImpl->getidlestack(size);
    }

    void * scheduler_props_t::getinitstack(uint16_t &size) const
    {
        return pImpl->getinitstack(size);
    }
    
    bool scheduler_props_t::release(Resource res)
    {
        return pImpl->releaseinit();
    }
    

}}} // namespace embot { namespace os { namespace rtos {





namespace embot { namespace os { namespace rtos {
    
    
    // -- scheduler section
    
    // pointer to scheduler props: it helps keeping parameters across scheduler_init() and scheduler_start()
    scheduler_props_t *the_scheduler_props {nullptr};          

    
    bool scheduler_init(scheduler_props_t &props)
    {
        
        if(false == props.isvalid())
        {
            return false;
        }
        
        std::uint32_t ram08size = 0;
        uint64_t *ram08data = NULL;
        
        scheduler_props_Internals* i = reinterpret_cast<scheduler_props_Internals*>(props.getInternals());
        osal_base_memory_getsize(&i->cfg, &ram08size);
        
        if(0 != ram08size)
        {
            ram08data = (uint64_t*)(uint64_t*)osal_base_memory_new(ram08size);
        }
        
        osal_base_initialise(&i->cfg, ram08data);   
               

        // we save the props in here 
        the_scheduler_props = &props;
        
        return true;
    }

    
    void scheduler_start()
    {

        if((nullptr == the_scheduler_props) || (false == the_scheduler_props->isvalid()))
        {
            return;
        }
        
        scheduler_props_Internals* i = reinterpret_cast<scheduler_props_Internals*>(the_scheduler_props->getInternals());        
        osal_system_start(i->oninit);  
    }
    
    
    void scheduler_start2()
    {

        if((nullptr == the_scheduler_props) || (false == the_scheduler_props->isvalid()))
        {
            return;
        }
        
        scheduler_props_Internals* i = reinterpret_cast<scheduler_props_Internals*>(the_scheduler_props->getInternals());        
        osal_system_start(i->oninit);  
    }

    
    bool scheduler_isrunning()
    { 
        return osal_info_status_running == osal_info_get_status(); 
    }

// needs stm32hal.h w/ all its stuff to see the __NOP() ....    
//    static core::Time _fakenow()
//    {
//        // if kernel is not running wait approximately 1 us then increment 
//        // and return auxiliary tick counter value
//        static volatile core::Time tt = 0;
//        //for(int i = (SystemCoreClock >> 14U); i > 0U; i--) { // that is 1 ms
//        for(int i = (SystemCoreClock >> 4U); i > 0U; i--) {
//            __NOP(); __NOP(); __NOP(); __NOP(); __NOP(); __NOP();
//            __NOP(); __NOP(); __NOP(); __NOP(); __NOP(); __NOP();
//        }        
//        return ++tt;        
//    }
    
    static core::Time _fakenow() { return 0; }
    
    embot::core::Time scheduler_timeget()
    {
        if(!scheduler_isrunning())
        {
            return _fakenow();
        }
        
        return osal_system_abstime_get();
    } 

    bool scheduler_timeset(embot::core::Time t)
    {
        if(!scheduler_isrunning())
        {
            return false;
        }
        
        osal_system_ticks_abstime_set(t);
        return true;
    } 
       
    thread_t * scheduler_thread_running()
    {
        return osal_task_get(osal_callerAUTOdetect);
    }    

    std::map<thread_t*, embot::os::Thread*> mapofthreads;
    
    void scheduler_associate(thread_t *osthread, embot::os::Thread *t)
    {
    mapofthreads.insert(std::pair<thread_t*, embot::os::Thread*>(osthread, t));        
    }
    
    void scheduler_deassociate(thread_t *osthread, embot::os::Thread *t)
    {
    mapofthreads.erase(osthread);        
    }    
    
    embot::os::Thread * scheduler_getassociated(thread_t *osthread)
    {
        if(nullptr == osthread)
        {
            return nullptr;
        }
        
        auto a = mapofthreads.find(osthread);
        if(a == mapofthreads.end())
        {
            return nullptr;
        }
        return a->second;          
        
    }

    void scheduler_lock()
    {
        osal_system_scheduling_suspend();
    }
    

    void scheduler_unlock()
    {
        osal_system_scheduling_restart();
    }        
    // -- thread section
    

    thread_t * thread_new(thread_props_t &props)
    {
        thread_props_Internals* i = reinterpret_cast<thread_props_Internals*>(props.getInternals());        
        return osal_task_new1(&i->props);
    }  

    void thread_delete(thread_t *osthread)
    {
        osal_task_delete(reinterpret_cast<osal_task_t*>(osthread));
    }    
    
    bool thread_setpriority(thread_t *osthread, embot::os::Priority priority)
    {
        osal_result_t r = osal_task_priority_set(reinterpret_cast<osal_task_t*>(osthread), embot::core::tointegral(priority));
        return (osal_res_OK == r) ? (true) : (false); 
    }

    void thread_period_set(thread_t *osthread, embot::core::relTime period)
    {
        if(0 != period)
        {
            osal_task_period_set(static_cast<osal_reltime_t>(period));
        }
    }
    

    void thread_period_wait(thread_t *osthread, embot::core::relTime period)
    {
        osal_task_period_wait();
    }

    void thread_sleep(thread_t *osthread, embot::core::relTime delay)
    {
        osal_task_wait(static_cast<osal_reltime_t>(delay));
    }    

        
    
    // -- event section
    
    bool event_set(thread_t *osthread, embot::os::Event event)
    {
        osal_result_t r = osal_eventflag_set(static_cast<osal_eventflag_t>(event), reinterpret_cast<osal_task_t*>(osthread), osal_callerAUTOdetect);
        return (osal_res_OK == r) ? (true) : (false);
    }

    embot::os::EventMask event_get(embot::core::relTime timeout)
    { 
        return osal_eventflag_getany(static_cast<osal_reltime_t>(timeout)); 
    }  

    embot::os::EventMask event_wait(const embot::os::EventMask mask, embot::os::EventWaitMode ewm, embot::core::relTime timeout)
    {
        embot::os::EventMask rxmask {0};
        static constexpr osal_eventflag_waitmode_t emap[2] = {osal_waitALLflags, osal_waitANYflag};
        osal_eventflag_get(mask, emap[embot::core::tointegral(ewm)], &rxmask, static_cast<osal_reltime_t>(timeout));
        return rxmask;                  
    }
    
    
    // -- messagequeue section
        
    messagequeue_t * messagequeue_new(uint8_t length)
    {
        return osal_messagequeue_new(length);
    }
    
    void messagequeue_delete(messagequeue_t *mq)
    {
        osal_messagequeue_delete(reinterpret_cast<osal_messagequeue_t*>(mq));
    }

    bool messagequeue_put(messagequeue_t *mq, embot::os::Message message, embot::core::relTime timeout)
    {
        osal_result_t r = osal_messagequeue_put(reinterpret_cast<osal_messagequeue_t*>(mq), reinterpret_cast<osal_message_t>(message), static_cast<osal_reltime_t>(timeout), osal_callerAUTOdetect);
        return (osal_res_OK == r) ? (true) : (false);
    }

    embot::os::Message messagequeue_get(messagequeue_t *mq,  embot::core::relTime timeout)
    {
        return reinterpret_cast<embot::os::Message>(osal_messagequeue_getquick(reinterpret_cast<osal_messagequeue_t*>(mq), static_cast<osal_reltime_t>(timeout), osal_callerAUTOdetect));
    }
    
    uint8_t messagequeue_size(messagequeue_t *mq)
    {
        return osal_messagequeue_size(reinterpret_cast<osal_messagequeue_t*>(mq), osal_callerAUTOdetect);
    }
    
    uint8_t messagequeue_available(messagequeue_t *mq)
    {
        return osal_messagequeue_available(reinterpret_cast<osal_messagequeue_t*>(mq), osal_callerAUTOdetect);
    }


    // -- callbackqueue section
   
    struct cq_t
    {
        osal_messagequeue_t *call {nullptr};
        osal_messagequeue_t *arg {nullptr};
        osal_mutex_t *mtx {nullptr};
    };

    callbackqueue_t * callbackqueue_new(uint8_t length)
    {
        cq_t *cqo = new cq_t;
        cqo->mtx = osal_mutex_new();
        cqo->call = osal_messagequeue_new(length);
        cqo->arg = osal_messagequeue_new(length);        
        return cqo;
    }
    
    void callbackqueue_delete(callbackqueue_t *cq)
    {
        cq_t *cqo =  reinterpret_cast<cq_t*>(cq);  
        osal_mutex_take(cqo->mtx, OSAL_reltimeINFINITE);         
        osal_messagequeue_delete(cqo->call);
        osal_messagequeue_delete(cqo->arg);
        osal_mutex_release(cqo->mtx); 
        osal_mutex_delete(cqo->mtx); 
        delete cqo;
    }

    bool callbackqueue_put(callbackqueue_t *cq, const embot::core::Callback &callback, embot::core::relTime timeout)
    {
        cq_t *cqo =  reinterpret_cast<cq_t*>(cq); 
//        osal_mutex_take(cqo->mtx, timeout);        
        osal_result_t r = osal_messagequeue_put(cqo->call, reinterpret_cast<osal_message_t>(callback.call), static_cast<osal_reltime_t>(timeout), osal_callerAUTOdetect);
        r = osal_messagequeue_put(cqo->arg, reinterpret_cast<osal_message_t>(callback.arg), static_cast<osal_reltime_t>(timeout), osal_callerAUTOdetect);
//        osal_mutex_release(cqo->mtx);
        return (osal_res_OK == r) ? (true) : (false);
    }

    embot::core::Callback callbackqueue_get(callbackqueue_t *cq,  embot::core::relTime timeout)
    {
        cq_t *cqo =  reinterpret_cast<cq_t*>(cq); 
        embot::core::Callback cbk {}; 
//        osal_mutex_take(cqo->mtx, timeout);            
        cbk.call = reinterpret_cast<embot::core::fpCaller>(osal_messagequeue_getquick(cqo->call, static_cast<osal_reltime_t>(timeout), osal_callerAUTOdetect));
        cbk.arg  = reinterpret_cast<void*>(osal_messagequeue_getquick(cqo->arg, static_cast<osal_reltime_t>(timeout), osal_callerAUTOdetect));
//        osal_mutex_release(cqo->mtx);
        return cbk;
    }
    
    uint8_t callbackqueue_size(callbackqueue_t *cq)
    {
        cq_t *cqo =  reinterpret_cast<cq_t*>(cq);        
        return osal_messagequeue_size(cqo->call, osal_callerAUTOdetect);
    }
    
    uint8_t callbackqueue_available(callbackqueue_t *cq)
    {
        cq_t *cqo =  reinterpret_cast<cq_t*>(cq);        
        return osal_messagequeue_available(cqo->call, osal_callerAUTOdetect);
    }
    
    // -- timer section
    
    
    timer_t * timer_new()
    {
        return osal_timer_new();
    }
    
    void timer_delete(timer_t *t)
    {
        osal_timer_delete(reinterpret_cast<osal_timer_t*>(t));
    }

    bool timer_running(timer_t *t)
    {
        
        osal_result_t r = osal_timer_isactive(reinterpret_cast<osal_timer_t*>(t), osal_callerAUTOdetect);    
        return (osal_res_OK == r) ? true : false;
        
    }

    bool timer_start(timer_t *t, timerMode mode, embot::core::relTime countdown, fpOnTimerExpiry onexpiry, void* param)
    {
        
        using osal_fpOnTimerExpiry = void (*)(osal_timer_t *, void *);
    
        osal_timer_timing_t timing { 
            .startat = OSAL_abstimeNONE, 
            .count = countdown, 
            .mode = ( (timerMode::oneshot == mode) ? (osal_tmrmodeONESHOT) : (osal_tmrmodeFOREVER) )
        };
        // osal_timer_onexpiry_t onexpi {.cbk = function, .par = param };
        osal_timer_onexpiry_t onexpi {.cbk = reinterpret_cast<osal_fpOnTimerExpiry>(onexpiry), .par = param };
        osal_result_t r = osal_timer_start(reinterpret_cast<osal_timer_t*>(t), &timing, &onexpi, osal_callerAUTOdetect);    

        return (osal_res_OK == r) ? true : false; 
    }
     
    
    void timer_stop(timer_t *t)
    {
        osal_timer_stop(reinterpret_cast<osal_timer_t*>(t), osal_callerAUTOdetect);
    }

    
    // -- mutex section
    
    mutex_t * mutex_new()
    {
        return osal_mutex_new();
    } 
    
    bool mutex_take(mutex_t *m, embot::core::relTime timeout)
    {
        return (osal_res_OK == osal_mutex_take(reinterpret_cast<osal_mutex_t*>(m), timeout)) ? true : false; 
    }
    
    void mutex_release(mutex_t *m)
    {
        osal_mutex_release(reinterpret_cast<osal_mutex_t*>(m));
    } 
    
    void mutex_delete(mutex_t *m)
    {
        osal_mutex_delete(reinterpret_cast<osal_mutex_t*>(m));
    }
    
    // -- semaphore section
    
    semaphore_t * semaphore_new(uint8_t max, uint8_t cur)
    {
        return osal_semaphore_new(max, cur);
    } 
    
    bool semaphore_acquire(semaphore_t *s, embot::core::relTime timeout)
    {
        return (osal_res_OK == osal_semaphore_decrement(reinterpret_cast<osal_semaphore_t*>(s), timeout)) ? true : false; 
    }
    
    void semaphore_release(semaphore_t *s)
    {
        osal_semaphore_increment(reinterpret_cast<osal_semaphore_t*>(s), osal_callerAUTOdetect);
    } 
    
    void semaphore_delete(semaphore_t *s)
    {
        osal_semaphore_delete(reinterpret_cast<osal_semaphore_t*>(s));
    } 
    void * memory_new(size_t size)
    {
        return osal_base_memory_new(size);
    } 
    
    void * memory_realloc(void *mem, size_t size)
    {
        return osal_base_memory_realloc(mem, size);
    }  
    
    void memory_delete(void *mem)
    {
        osal_base_memory_del(mem);
    }        
    
    
}}} // namespace embot { namespace os { namespace rtos {








    
    // osal is able to protect heap allocator/disallocator vs multithread use
    // in two equally effective modes: 
    // - the arm c libraries multithread support as described by
    //   https://developer.arm.com/documentation/dui0475/m/the-arm-c-and-c---libraries/multithreaded-support-in-arm-c-libraries?lang=en  
    // - use of custom heap manager functions (allocator and disallocator) protected by svc calls.
    //   these functions are: osal_base_memory_new() and osal_base_memory_del()
    // on eth boards we have used both modes, even if this double protection is somehow redundant. 
    // on the embot::os can boards we have used only the custom heap manager functions called inside redefined new and delete operators.

    // hence for the embot::os::rtos with osal we keep on using the same strategy. 
    // it has worked so far and we dont want to change its behaviour.
    // use macros ....
    
    // #define EMBOT_HEAP_redefine_heapoperators

    #define EMBOT_HEAP_PROTECTION_use_OSsupport
    #define EMBOT_HEAP_PROTECTION_use_armCmultithreadsupport
        
    #if defined(EMBOT_HEAP_PROTECTION_use_OSsupport) & !defined(EMBOT_HEAP_redefine_heapoperators)
        #define EMBOT_HEAP_redefine_heapoperators
    #endif  

    #if defined(EMBOT_HEAP_PROTECTION_use_armCmultithreadsupport) & !defined(EMBOT_HEAP_redefine_heapoperators)
        #define EMBOT_HEAP_redefine_heapoperators
    #endif



// -- heap protection
//    in here we redefine new and delete so that they may be thread safe. 

#if defined(EMBOT_HEAP_redefine_heapoperators)

// here is what i need with armclang and -std=c++17
void* operator new(std::size_t size) noexcept(false)
{
#if !defined(EMBOT_HEAP_PROTECTION_use_OSsupport)  
    void* ptr = calloc(size, 1);
    if(nullptr == ptr)
    {
        for(;;);
    }
#else    
    void* ptr = osal_base_memory_new(size);

#endif
    return ptr;
}

void* operator new (std::size_t size, const std::nothrow_t& nothrow_value) noexcept
{
#if !defined(EMBOT_HEAP_PROTECTION_use_OSsupport)  
    void* ptr = calloc(size, 1);
        for(;;);
#else   
    void* ptr = osal_base_memory_new(size);
#endif    
    return ptr;    
}

void operator delete (void* ptr) noexcept
{
    if(nullptr == ptr)
    {
        return;
    }
#if !defined(EMBOT_HEAP_PROTECTION_use_OSsupport)     
    free(ptr);
#else    
    osal_base_memory_del(ptr);
#endif    
}

#endif // #if defined(EMBOT_HEAP_redefine_heapoperators)




// -- C/C++ Standard Library Multithreading Interface
//    see https://developer.arm.com/documentation/dui0475/m/the-arm-c-and-c---libraries/multithreaded-support-in-arm-c-libraries?lang=en

#if defined(EMBOT_HEAP_PROTECTION_use_armCmultithreadsupport)



    // it is implemneted inside the osal
    #include "osal_arch_arm.h"

    extern "C" {

    // required by the arm c stdlib: gives a different memory space for the stdlib to each thread in the arm compiler
    __attribute__((used)) void * __user_perthread_libspace(void) ;
    void * __user_perthread_libspace(void) 
    { 
        static volatile uint8_t fc = 1; 
        void *ret = osal_arch_arm_armc99stdlib_getlibspace(fc);
        fc = 0; 
        return(ret);
    }

    // required by the arm c stdlib: initialises a mutex
    __attribute__((used)) int _mutex_initialize(void *m); 
    int _mutex_initialize(void *m) 
    { 
        return(osal_arch_arm_armc99stdlib_mutex_initialize(m)); 
    }

    // required by the arm c stdlib: takes a mutex
    __attribute__((used)) void _mutex_acquire(void *m);
    void _mutex_acquire(void *m) 
    { 
        osal_arch_arm_armc99stdlib_mutex_acquire(m); 
    } 

    // required by the arm c stdlib: releases a mutex
    __attribute__((used)) void _mutex_release(void *m);
    void _mutex_release(void *m) 
    { 
        osal_arch_arm_armc99stdlib_mutex_release(m); 
    }  

    } //  extern "C"

    

#endif // #if defined(EMBOT_HEAP_PROTECTION_use_armCmultithreadsupport)




// -- extra configuration for osal




struct osal_init_pre_main_t
{
    osal_init_pre_main_t() 
    {
        osal_set_errorhandler(on_fatal);
    }
    
    static void on_fatal(void* task, osal_fatalerror_t errorcode, const char * errormsg)
    {
        volatile uint32_t t {0};
        
        embot::core::print("osal_init_pre_main_t::on_fatal() -> " + std::string(errormsg));
        
        for(;;)
        {
            t++;
        }    
    }
    
};

// we cannot guarantee that this variable is initted as the first one.
// BUT it is initted before call of main(). hence osal_init_pre_main_t::on_fatal() is active at main() and before any override 
static osal_init_pre_main_t osal_init_pre_main {};

    #if 0
    the osal approach.
    osal follows this approach:
    - it uses osal_base_memory_new() and osal_base_memory_del() which are thread safe because executed under svc
    - requires external allocator / reallocator / deleter to get the ram; they are:
      osal_ext_calloc(), osal_ext_realloc(), osal_ext_free().
    - as in embot we use new / delete, we need to redefine them to use osal_base_memory_new() and osal_base_memory_del().
    #endif    

extern "C" void* osal_ext_calloc(uint32_t s, uint32_t n)
{
    void* ret = calloc(s, n);
    return(ret);
}

extern "C" void* osal_ext_realloc(void* m, uint32_t s)
{
    void* ret = realloc(m, s);
    return(ret);
}

extern "C" void osal_ext_free(void* m)
{
    free(m);
}


#endif // #if defined(EMBOT_USE_rtos_cmsisrtx) ... #else: osal


// --------------------------------------------------------------------------------------------------------------------
// - common to every backend: it depends only on the cpu (embot_os_rtos_cpu.h)
// --------------------------------------------------------------------------------------------------------------------

#include "embot_os_rtos_cpu.h"

namespace embot { namespace os { namespace rtos {

    uint16_t interruptid()
    {
        return cpu::interruptid();
    }

    uint32_t critical_enter()
    {
        return cpu::irqsave();
    }

    void critical_exit(uint32_t state)
    {
        cpu::irqrestore(state);
    }

}}} // namespace embot { namespace os { namespace rtos {

// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

