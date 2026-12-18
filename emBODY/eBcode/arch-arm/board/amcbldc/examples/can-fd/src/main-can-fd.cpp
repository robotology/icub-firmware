
/*
 * Copyright (C) 2026 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// it tests embot::hw::can w/ CAN FD enabled. see README.md.
// it stays in the partition of the application, so the bootloader is the usual one. it does not write in flash.
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core.h"
#include "embot_core_binary.h"
#include "embot_hw.h"
#include "embot_hw_sys.h"
#include "embot_hw_can.h"
#include "embot_hw_flash.h"
#include "embot_os_Thread.h"
#include "embot_os_theScheduler.h"
#include "embot_os_theTimerManager.h"
#include "embot_os_theCallbackManager.h"
#include "embot_app_theApplication.h"
#include "embot_app_theCANboardInfo.h"
#include "embot_app_theJumper.h"
#include "embot_app_theLEDmanager.h"

#include "canfd_test.h"


using embot::hw::can::fd::DataRate;

constexpr embot::hw::CAN bus {embot::hw::CAN::one};
constexpr DataRate defaultrate {DataRate::mbps1};
constexpr std::uint8_t board {18};      // embot::prot::can::Board::amcbldc

constexpr embot::os::Event evtRX {0x00000001};
constexpr embot::os::Event evtTX {0x00000002};

// --------------------------------------------------------------------------------------------------------------------
// the data rate survives a restart but not a power off. 
// it stays in the 32 bytes at the beginning of the RAM which neither the bootloader nor the application initialise. 
// embot::app::theJumper uses only the first 12 of them.

namespace kept {
    
    constexpr std::uint32_t signature {0xCA00FD00};
    
    static volatile std::uint32_t & word() 
    { 
        return *reinterpret_cast<volatile std::uint32_t*>(0x20000010); 
    }
    
    static DataRate get() 
    { 
        const std::uint32_t v = word();
        const bool valid = (signature == (v & 0xFFFFFF00)) && ((v & 0xFF) < embot::hw::can::fd::numberofDataRates);
        return valid ? static_cast<DataRate>(v & 0xFF) : defaultrate;
    }
    
    static void set(DataRate r) 
    { 
        word() = signature | embot::core::tointegral(r); 
    }
    
} // namespace kept {


// --------------------------------------------------------------------------------------------------------------------

static void gotobootloader()
{   // as every application does when it receives the message BOARD: the bootloader starts its countdown
    embot::hw::sys::reset();
}

static void restart(DataRate rate)
{   // the bootloader immediately jumps to the application
    kept::set(rate);
    const embot::hw::flash::ADDR application = embot::hw::sys::partition(embot::hw::flash::Partition::ID::application).address;
    embot::app::theJumper::getInstance().set(embot::app::theJumper::Command::jump, application);
    embot::hw::sys::reset();
}

// --------------------------------------------------------------------------------------------------------------------

static void onrxframe(void *p) { reinterpret_cast<embot::os::EventThread*>(p)->setEvent(evtRX); }
static void ontxframe(void *p) { reinterpret_cast<embot::os::EventThread*>(p)->setEvent(evtTX); }

static void startup(embot::os::Thread *t, void *p)
{
    const DataRate rate {kept::get()};
    std::uint8_t address = embot::app::theCANboardInfo::getInstance().getCANaddress();
    if((0 == address) || (address > 14))
    {
        address = 1;
    }
    
    canfdtest::init({bus, address, board, rate, restart, gotobootloader});
    
    // refuse: the test must see every lost frame
    const embot::hw::can::Config config {canfdtest::txcapacity, canfdtest::rxcapacity, {ontxframe, t}, {}, {onrxframe, t}, false, 
                                         embot::hw::can::Overflow::refuse, {true, rate}};
    const bool ok = (embot::hw::resOK == embot::hw::can::init(bus, config)) && (embot::hw::resOK == embot::hw::can::enable(bus));
    
    // the led blinks at 1 Hz. at 10 Hz if CAN FD cannot start
    static const std::initializer_list<embot::hw::LED> leds {embot::hw::LED::one};
    embot::app::theLEDmanager &theleds = embot::app::theLEDmanager::getInstance();
    theleds.init(leds);
    theleds.get(embot::hw::LED::one).pulse(ok ? embot::core::time1second : 100*embot::core::time1millisec);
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
    const embot::os::InitThread::Config initconfig {4*1024, start, nullptr};
    const embot::os::IdleThread::Config idleconfig {2*1024, nullptr, nullptr, onidle};
    const embot::os::theScheduler::Behaviour behaviour {initconfig, idleconfig, {}};
    
    const std::uint32_t address = embot::hw::sys::partition(embot::hw::flash::Partition::ID::application).address;
    
    embot::app::theApplication::getInstance().execute({address, true, embot::core::time1millisec, behaviour});
    
    for(;;);
}


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


