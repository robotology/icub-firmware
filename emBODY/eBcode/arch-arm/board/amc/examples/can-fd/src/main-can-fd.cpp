
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// it tests embot::hw::can w/ CAN FD enabled. see README.md.
// it runs on the cm7 in the partition of the application: eLoader and eUpdater stay in flash and start it as they do w/ the normal one.
// the eLoader starts the cm4 and holds it. this application never releases it.
// the test is in canfd_test.cpp, the same of the amcbldc.
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core.h"
#include "embot_hw.h"
#include "embot_hw_sys.h"
#include "embot_hw_can.h"
#include "embot_os.h"
#include "embot_os_Thread.h"
#include "embot_os_theTimerManager.h"
#include "embot_os_theCallbackManager.h"
#include "embot_svc_theLEDmanager.h"

#include "stm32hal.h"

#include "shalBASE.h"

#include "canfd_test.h"


using embot::hw::can::fd::DataRate;

constexpr embot::hw::CAN bus {embot::hw::CAN::one};
constexpr std::uint8_t address {2};     // fixed: this firmware does not read the EEPROM. 1 is often the one of the amcbldc
constexpr std::uint8_t board {253};     // embot::prot::can::Board::generic: the cm7 of the amc is not a CAN board
constexpr DataRate defaultrate {DataRate::mbps1};

constexpr embot::os::Event evtRX {0x00000001};
constexpr embot::os::Event evtTX {0x00000002};

// --------------------------------------------------------------------------------------------------------------------
// the data rate survives a restart because it stays in the last backup register of the RTC

namespace kept {
    
    constexpr std::uint32_t signature {0xCA00FD00};
    
    static DataRate get() 
    { 
        const std::uint32_t v = RTC->BKP31R;
        const bool valid = (signature == (v & 0xFFFFFF00)) && ((v & 0xFF) < embot::hw::can::fd::numberofDataRates);
        return valid ? static_cast<DataRate>(v & 0xFF) : defaultrate;
    }
    
    static void set(DataRate r) 
    { 
        HAL_PWR_EnableBkUpAccess();
        RTC->BKP31R = signature | embot::core::tointegral(r);
        __DSB();
    }
    
} // namespace kept {


// --------------------------------------------------------------------------------------------------------------------

static void restart(DataRate rate)
{   // the eLoader immediately jumps to the application, w/out passing through the eUpdater and its countdown
    kept::set(rate);
    shalbase_ipc_gotoproc_set(ee_procApplication);
    __DSB();
    embot::hw::sys::reset();
}

// --------------------------------------------------------------------------------------------------------------------

static void onrxframe(void *p) { reinterpret_cast<embot::os::EventThread*>(p)->setEvent(evtRX); }
static void ontxframe(void *p) { reinterpret_cast<embot::os::EventThread*>(p)->setEvent(evtTX); }

static void startup(embot::os::Thread *t, void *p)
{
    const DataRate rate {kept::get()};
    
    canfdtest::init({bus, address, board, rate, restart, nullptr});
    
    // refuse: the test must see every lost frame
    const embot::hw::can::Config config {canfdtest::txcapacity, canfdtest::rxcapacity, {ontxframe, t}, {}, {onrxframe, t}, false, 
                                         embot::hw::can::Overflow::refuse, {true, rate}};
    const bool ok = (embot::hw::resOK == embot::hw::can::init(bus, config)) && (embot::hw::resOK == embot::hw::can::enable(bus));
    
    // the led blinks at 1 Hz. at 10 Hz if CAN FD cannot start. it is the same of the normal application
    static const std::initializer_list<embot::hw::LED> leds {embot::hw::LED::three};
    embot::svc::theLEDmanager &theleds = embot::svc::theLEDmanager::getInstance();
    theleds.init(leds);
    theleds.get(embot::hw::LED::three).pulse(ok ? embot::core::time1second : 100*embot::core::time1millisec);
}

static void onevent(embot::os::Thread *t, embot::os::EventMask eventmask, void *p)
{   // also at the timeout: in case of an error on the bus we try again to transmit
    canfdtest::tick();
}

static void start(embot::os::Thread *t, void *p)
{
    embot::os::theTimerManager::getInstance().start({});     
    embot::os::theCallbackManager::getInstance().start({});  
    
    constexpr embot::os::EventThread::Config config {6*1024, embot::os::Priority::high40, startup, nullptr, 50*embot::core::time1millisec, onevent};
    embot::os::EventThread *thread = new embot::os::EventThread;
    thread->start(config);
}

static void onidle(embot::os::Thread *t, void *p) {}


int main(void)
{ 
    constexpr embot::os::InitThread::Config initconfig {4*1024, start, nullptr};
    constexpr embot::os::IdleThread::Config idleconfig {2*1024, nullptr, nullptr, onidle};
    constexpr embot::os::Config osconfig {embot::core::time1millisec, initconfig, idleconfig, {}, embot::hw::FLASHpartitionID::eapplication00};
    
    embot::os::init(osconfig);
    embot::os::start();
}


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


