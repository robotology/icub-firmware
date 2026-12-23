
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// os-blink: the first embot::os application on the STM32N6570-DK (Cortex-M55), on RTX. It checks that embot::core, embot::hw and 
// embot::os work on this mpu, before we add the network.
//
// what it does:
// - LED one (green) pulses at 1 Hz, driven by embot::svc::theLEDmanager (an embot::os::Timer inside theTimerManager)
// - tBLINK, an embot::os::PeriodicThread at 500 ms, toggles LED two (red) and every 4 periods sends evtFROMBLINK to tEVENT
// - tEVENT, an embot::os::EventThread, receives evtTICK from an embot::os::Timer every second, evtFROMBLINK from tBLINK and
//   evtBUTTON from the ISR of the button USER1: it prints with embot::core::print(). At every evtBUTTON it also changes the pulse 
//   of LED one, from 1 Hz to 5 Hz and back, so that we see that the button works even without the prints
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core.h"
#include "embot_core_binary.h"

#include "embot_hw.h"
#include "embot_hw_button.h"
#include "embot_hw_led.h"
#include "embot_hw_sys.h"

#include "embot_os.h"
#include "embot_os_Thread.h"
#include "embot_os_Timer.h"
#include "embot_os_Action.h"
#include "embot_os_theScheduler.h"
#include "embot_os_theTimerManager.h"
#include "embot_os_theCallbackManager.h"

#include "embot_svc_theLEDmanager.h"

#include <string>


namespace blink {

    constexpr embot::os::Event evtTICK {embot::core::binary::mask::pos2mask<embot::os::Event>(0)};
    constexpr embot::os::Event evtFROMBLINK {embot::core::binary::mask::pos2mask<embot::os::Event>(1)};
    constexpr embot::os::Event evtBUTTON {embot::core::binary::mask::pos2mask<embot::os::Event>(2)};

    constexpr embot::core::relTime tickperiod {embot::core::time1second};
    constexpr embot::core::relTime blinkperiod {500*embot::core::time1millisec};
    constexpr uint32_t blinksperevent {4};
    
    constexpr embot::core::relTime slowpulse {embot::core::time1second};
    constexpr embot::core::relTime fastpulse {200*embot::core::time1millisec};
    
    constexpr embot::hw::BTN button {embot::hw::BTN::one};
    constexpr embot::core::relTime debouncetime {20*embot::core::time1millisec};

    // the event thread: it is started before tBLINK, which needs it
    embot::os::EventThread *tevent {nullptr};

    // written by tBLINK, read by tEVENT for the print: a torn read is not possible on a 32-bit core
    volatile uint32_t numofblinks {0};

} // namespace blink


// ---- tEVENT

namespace blink::event {
    
    // used only by tEVENT
    uint32_t numofticks {0};
    uint32_t numofbuttons {0};
    bool fast {false};

    // called by the ISR of the button
    void onbutton(void *p)
    {
        reinterpret_cast<embot::os::Thread*>(p)->setEvent(evtBUTTON);
    }

    void startup(embot::os::Thread *t, void *param)
    {
        // a timer of embot::os which sends evtTICK to this thread every tickperiod
        embot::os::Timer *tmr {new embot::os::Timer};
        const embot::os::Action act {embot::os::EventToThread(evtTICK, t)};
        const embot::os::Timer::Config cfg {tickperiod, act, embot::os::Timer::Mode::forever, 0};
        tmr->start(cfg);

        embot::core::print("tEVENT: started a timer which sends evtTICK every " + embot::core::TimeFormatter(tickperiod).to_string());
        
        // the button: its ISR sends evtBUTTON to this thread when it is released
        const embot::hw::button::Config btncfg {embot::hw::button::Mode::TriggeredOnDebouncedRelease, {onbutton, t}, debouncetime};
        if(embot::hw::resOK == embot::hw::button::init(button, btncfg))
        {
            embot::core::print("tEVENT: press the button USER1 to change the pulse of LED one");
        }
    }

    void onevent(embot::os::Thread *t, embot::os::EventMask eventmask, void *param)
    {
        if(0 == eventmask)
        {   // timeout: never, because the timeout is reltimeWaitForever
            return;
        }

        const std::string now {embot::core::TimeFormatter(embot::core::now()).to_string(embot::core::TimeFormatter::Mode::full)};

        if(true == embot::core::binary::mask::check(eventmask, evtTICK))
        {
            numofticks++;
            embot::core::print("tEVENT: evtTICK #" + std::to_string(numofticks) + " @ " + now);
        }

        if(true == embot::core::binary::mask::check(eventmask, evtFROMBLINK))
        {
            embot::core::print("tEVENT: evtFROMBLINK after " + std::to_string(numofblinks) + " blinks @ " + now);
        }
        
        if(true == embot::core::binary::mask::check(eventmask, evtBUTTON))
        {
            numofbuttons++;
            fast = !fast;
            const embot::core::relTime pulse {fast ? fastpulse : slowpulse};
            embot::svc::theLEDmanager::getInstance().get(embot::hw::LED::one).pulse(pulse);
            embot::core::print("tEVENT: evtBUTTON #" + std::to_string(numofbuttons) + " @ " + now + ": LED one now pulses every " + 
                               embot::core::TimeFormatter(pulse).to_string());
        }
    }

    void tEVENT(void *p) { reinterpret_cast<embot::os::Thread*>(p)->run(); }

    void start()
    {
        const embot::os::EventThread::Config config
        {
            2*1024,
            embot::os::Priority::high40,
            startup,
            nullptr,
            embot::core::reltimeWaitForever,
            onevent,
            "tEVENT"
        };

        tevent = new embot::os::EventThread;
        tevent->start(config, tEVENT);
    }

} // namespace blink::event


// ---- tBLINK

namespace blink::periodic {

    void startup(embot::os::Thread *t, void *param)
    {
        embot::core::print("tBLINK: it toggles LED two every " + embot::core::TimeFormatter(blinkperiod).to_string());
    }

    void onperiod(embot::os::Thread *t, void *param)
    {
        embot::svc::theLEDmanager::getInstance().get(embot::hw::LED::two).toggle();

        numofblinks = numofblinks + 1;
        if(0 == (numofblinks % blinksperevent))
        {
            tevent->setEvent(evtFROMBLINK);
        }
    }

    void tBLINK(void *p) { reinterpret_cast<embot::os::Thread*>(p)->run(); }

    void start()
    {
        const embot::os::PeriodicThread::Config config
        {
            1024,
            embot::os::Priority::normal24,
            startup,
            nullptr,
            blinkperiod,
            onperiod,
            "tBLINK"
        };

        embot::os::PeriodicThread *t {new embot::os::PeriodicThread};
        t->start(config, tBLINK);
    }

} // namespace blink::periodic


// ---- the init thread, the idle thread, main()

void onIdle(embot::os::Thread *t, void *idleparam)
{
    static uint32_t i {0};
    i++;
}

void initSystem(embot::os::Thread *t, void *initparam)
{
    const uint32_t cpufreq {embot::hw::sys::clock(embot::hw::CLOCK::syscore)};
    embot::core::print("os-blink: embot::os on RTX on the Cortex-M55 of the STM32N6570-DK @ " + std::to_string(cpufreq/1000000) + " MHz");

    embot::os::theTimerManager::getInstance().start({});
    embot::os::theCallbackManager::getInstance().start({});

    static const std::initializer_list<embot::hw::LED> allleds = {embot::hw::LED::one, embot::hw::LED::two};

    embot::svc::theLEDmanager &theleds = embot::svc::theLEDmanager::getInstance();
    theleds.init(allleds);
    theleds.get(embot::hw::LED::one).pulse(blink::slowpulse);

    blink::event::start();
    blink::periodic::start();

    embot::core::print("quitting the INIT thread. Normal scheduling starts");
}

int main(void)
{
    constexpr embot::os::InitThread::Config initcfg = { 4*1024, initSystem, nullptr };
    constexpr embot::os::IdleThread::Config idlecfg = { 2*1024, nullptr, nullptr, onIdle };
    constexpr embot::core::Callback onOSerror = { };
    constexpr embot::os::Config osconfig
    {
        embot::core::time1millisec, initcfg, idlecfg, onOSerror,
        embot::hw::FLASHpartitionID::none   // the code is in RAM: there is no partition of the flash
    };

    // embot::os::init() internally calls embot::hw::bsp::init() which also calls embot::core::init()
    embot::os::init(osconfig);

    // it starts the RTOS: it does not return
    embot::os::start();
}


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

