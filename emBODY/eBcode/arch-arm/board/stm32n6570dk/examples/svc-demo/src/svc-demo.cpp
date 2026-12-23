
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// svc-demo: the services embot::svc on the STM32N6570-DK (Cortex-M55), on RTX, around the UDP echo of the example udp-echo.
//
// what it does:
// - theIPservice: lwip, the ethernet, ping
// - theTETHERservice: the host reads, writes, runs and streams what is in the Dictionary (dictionary.h). ports 6666 and 7777
// - theLogger: embot::core::print() goes to the ITM and also to the host. port 9999
// - theReporter: the reports of the application, which are printed. From tALIVE (alive, link up and down), from the operation OPwarn
//   and from the ISR of the button USER1. After a HardFault its record is the first report of the next run
// - theLEDmanager: LED one (green) pulses at 1 Hz, LED two (red) is of the host (OPled)
// - tECHO: the echo on port 666
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core.h"
#include "embot_core_binary.h"

#include "stm32hal.h"       // only for the registers of the HardFault

#include "embot_hw.h"
#include "embot_hw_button.h"
#include "embot_hw_led.h"
#include "embot_hw_lwip.h"
#include "embot_hw_sys.h"

#include "embot_os.h"
#include "embot_os_Thread.h"
#include "embot_os_theScheduler.h"
#include "embot_os_theTimerManager.h"
#include "embot_os_theCallbackManager.h"

#include "embot_net_eth.h"
#include "embot_net_eth_Packet.h"
#include "embot_net_eth_Socket.h"
#include "embot_net_eth_theIPservice.h"

#include "embot_svc_theLEDmanager.h"
#include "embot_svc_theLogger.h"
#include "embot_svc_theReporter.h"
#include "embot_svc_theTETHERservice.h"

#include "dictionary.h"
#include "svcdemo.h"

#include <atomic>
#include <string>


// ---- the network: the same addresses and ports of the amcmj1, so that nothing changes on the pc

namespace svcdemo::net {

    constexpr embot::net::eth::IPaddress localaddress {10, 0, 1, 99};
    constexpr embot::net::eth::IPaddress hostaddress {10, 0, 1, 104};

    constexpr embot::net::eth::Port portECHO {666};
    constexpr embot::net::eth::Port portRPC {6666};
    constexpr embot::net::eth::Port portSTREAM {7777};      // the stream goes from this port to the same port of the host
    constexpr embot::net::eth::Port portLOG {9999};

    constexpr size_t maxsizeofpacket {1500};

    constexpr embot::net::eth::IPconfig ipconfig
    {
        {0x70, 0x9A, 0x0B, 0x00, 0x00, 0x00},   // mac address
        localaddress,                           // ip address
        {255, 255, 255, 0},                     // netmask
        hostaddress                             // gateway
    };

    constexpr embot::net::eth::theIPservice::Config ipservice
    {
        ipconfig,
        4,                                      // number of attachable sockets: 1 echo + 2 TETHER + 1 theLogger
        embot::os::Priority::system50,          // it must be higher than the priority of the threads which own a socket
        4*1024,                                 // stack
        10*embot::core::time1millisec,          // period of the tick of lwip
        maxsizeofpacket
    };

} // namespace svcdemo::net


// ---- the configuration of the services

namespace svcdemo::config {

    using embot::svc::theLogger;
    using embot::svc::theReporter;
    using embot::svc::theTETHERservice;

    constexpr theLogger::Config logger
    {
        embot::net::eth::SocketAddress {net::hostaddress, net::portLOG},    // the destination, until embot-logger says hello
        net::localaddress,                                                  // the IP shown in the lines
        net::portLOG,
        theLogger::Activation::ON,
        theLogger::Decoration::ON,
        theLogger::Commands::ON,
        true,                                                               // the lines go also to the ITM
        1024,                                                               // bytes of lines in a frame
        embot::os::Thread::Props {embot::os::Priority::low10, 2*1024}
    };

    constexpr uint32_t applicationversion {0x01000000};

    constexpr theTETHERservice::Config tether
    {
        dict::dictionary,
        applicationversion,
        theTETHERservice::Network
        {
            net::portRPC, net::portSTREAM, net::portSTREAM,
            true, net::hostaddress,                                         // it sends an ARP request to the host at start
            embot::svc::tether::rop::maxsizeofframe
        },
        theTETHERservice::Stream
        {
            100*embot::core::time1millisec,                                 // the default period
            1*embot::core::time1millisec, 10*embot::core::time1second,      // min and max period
            10*embot::core::time1second                                     // keepalive
        },
        embot::os::Thread::Props {embot::os::Priority::abovenorm37, 6*1024},    // rpc
        embot::os::Thread::Props {embot::os::Priority::abovenorm36, 6*1024}     // stream
    };

    // the record of a fatal. the scatter file puts it in RW_NOINIT: it keeps its value when the debugger starts the application again
    alignas(8) uint8_t fatalmemory[theReporter::fatalmemorysize] __attribute__((section(".bss.noinit")));

    // called at a fatal, without the RTOS
    void safestate()
    {
        embot::hw::led::off(embot::hw::LED::one);
        embot::hw::led::on(embot::hw::LED::two);
    }

    constexpr theReporter::Config reporter
    {
        theReporter::Print::ON,                                             // the reports are printed: on the ITM and to theLogger
        theReporter::Severity::trace,                                       // all of them
        16,                                                                 // reports that can wait
        embot::core::time1second,                                           // the same report inside this window is only counted
        8,                                                                  // different reports followed by that
        theReporter::OnFatal::hang,                                         // not reset: the code is in RAM and it would not start again
        safestate,
        100*embot::core::time1millisec,                                     // time for theLogger to send the fatal
        embot::core::Data {fatalmemory, sizeof(fatalmemory)},
        embot::os::Thread::Props {embot::os::Priority::low12, 2*1024}
    };

} // namespace svcdemo::config


// ---- the reports of this application

namespace svcdemo::report {

    using embot::svc::theReporter;

    constexpr const char *object {"svcdemo"};

    constexpr uint32_t codeALIVE {0x00010001};
    constexpr uint32_t codeLINK {0x00010002};
    constexpr uint32_t codeBUTTON {0x00010003};
    constexpr uint32_t codeHOST {0x00010004};

    // called by the ISR of the button
    void onbutton(void *)
    {
        theReporter::getInstance().report(theReporter::Severity::info, theReporter::Descriptor {codeBUTTON, 0, 0}, "USER1 pressed", object);
    }

} // namespace svcdemo::report


// ---- tECHO: the same of the example udp-echo. It also shares its counters with the host

namespace svcdemo::echo {

    constexpr embot::os::Event evtRX {embot::core::binary::mask::pos2mask<embot::os::Event>(0)};
    constexpr uint8_t marker {'-'};
    constexpr uint8_t pipesize {8};

    // created by startup() and never deleted
    embot::net::eth::Socket *socket {nullptr};
    embot::net::eth::Packet *packet {nullptr};

    // called by the thread of theIPservice
    void onpacket(void *p)
    {
        reinterpret_cast<embot::os::Thread*>(p)->setEvent(evtRX);
    }

    void startup(embot::os::Thread *t, void *param)
    {
        using embot::net::eth::Socket;

        packet = new embot::net::eth::Packet(net::maxsizeofpacket);

        const Socket::Pipe pipe {Socket::Policy::dropnewest, pipesize, net::maxsizeofpacket};
        socket = new Socket({pipe, pipe});

        const Socket::Properties props
        {
            net::portECHO,
            embot::net::eth::IPany,
            { {onpacket, t}, {}, {} },
            Socket::TXpriority::normal
        };
        socket->open(props);
    }

    void onevent(embot::os::Thread *t, embot::os::EventMask eventmask, void *param)
    {
        if(false == embot::core::binary::mask::check(eventmask, evtRX))
        {
            return;
        }

        uint32_t rx {0};
        uint32_t tx {0};
        while(true == socket->receive(*packet))
        {
            rx++;
            if(0 != packet->size())
            {
                packet->data()[0] = marker;
            }
            tx += socket->transmit(*packet) ? 1 : 0;
        }

        // the counters of the Dictionary: we update them once, after the replies
        embot::svc::theTETHERservice::getInstance().sharedvariables().update(vars::vEchoStats, [rx, tx](types::EchoSTATS &s)
        {
            s.rxframes += rx;
            s.txframes += tx;
        }, embot::svc::tether::Origin::local);
    }

    void tECHO(void *p) { reinterpret_cast<embot::os::Thread*>(p)->run(); }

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
            "tECHO"
        };

        embot::os::EventThread *t {new embot::os::EventThread};
        t->start(config, tECHO);
    }

} // namespace svcdemo::echo


// ---- tALIVE: it reports that the application is alive and when the link changes

namespace svcdemo::alive {

    using embot::svc::theReporter;

    constexpr embot::core::relTime period {embot::core::time1second};
    constexpr uint32_t periodsperreport {10};

    // set by OPfault
    std::atomic<bool> faultasked {false};

    // used only by tALIVE
    uint32_t numofperiods {0};
    bool linkisup {false};
    bool firstlink {true};

    void onperiod(embot::os::Thread *t, void *param)
    {
        theReporter &reporter = theReporter::getInstance();

        if(true == faultasked.load())
        {
            __asm volatile ("udf #0");      // an undefined instruction
        }

        const bool up {embot::hw::lwip::link().isup()};
        if(linkisup != up)
        {
            linkisup = up;
            const theReporter::Descriptor descriptor {report::codeLINK, static_cast<uint16_t>(up ? 1 : 0), 0};
            reporter.report(up ? theReporter::Severity::info : theReporter::Severity::warning, descriptor, up ? "link is up" : "link is down", report::object);

            // the first report of the run is the fatal of the previous one, if any. but it came before the link, so it is only on the 
            // ITM: we print it again so that theLogger can send it to the host
            theReporter::Report previous {};
            if((true == firstlink) && (true == reporter.previousfatal(previous)))
            {
                theReporter::printsink(previous, nullptr);
            }
            firstlink = false;
        }

        numofperiods++;
        if(0 == (numofperiods % periodsperreport))
        {
            const theReporter::Descriptor descriptor {report::codeALIVE, 0, numofperiods};
            reporter.report(theReporter::Severity::trace, descriptor, "alive since " + std::to_string(numofperiods) + " s", report::object);
        }
    }

    void tALIVE(void *p) { reinterpret_cast<embot::os::Thread*>(p)->run(); }

    void start()
    {
        const embot::os::PeriodicThread::Config config
        {
            2*1024,
            embot::os::Priority::normal24,
            nullptr,
            nullptr,
            period,
            onperiod,
            "tALIVE"
        };

        embot::os::PeriodicThread *t {new embot::os::PeriodicThread};
        t->start(config, tALIVE);
    }

} // namespace svcdemo::alive


// ---- what the operations of the Dictionary use

namespace svcdemo {

    void warn()
    {
        using embot::svc::theReporter;
        theReporter::getInstance().report(theReporter::Severity::warning, theReporter::Descriptor {report::codeHOST, 0, 0}, "asked by the host", report::object);
    }

    void askfault()
    {
        alive::faultasked.store(true);
    }

} // namespace svcdemo


// ---- the HardFault: theReporter keeps the registers in its record, calls the safe state and stops. It replaces the weak
//      HardFault_Handler() of the startup

extern "C" __attribute__((used)) void svcdemo_HardFault(const uint32_t *frame)      // the stacked r0, r1, r2, r3, r12, lr, pc, xpsr
{
    using embot::svc::theReporter;

    const uint32_t cfsr {SCB->CFSR};
    const uint32_t address {(0 != (cfsr & SCB_CFSR_MMARVALID_Msk)) ? SCB->MMFAR : ((0 != (cfsr & SCB_CFSR_BFARVALID_Msk)) ? SCB->BFAR : 0)};
    const theReporter::Fault fault {theReporter::CPU::cortexm, frame[6], frame[5], frame[7], cfsr, SCB->HFSR, address};
    theReporter::fatal(fault, svcdemo::config::reporter.fatalmemory, svcdemo::config::reporter.onfatal, svcdemo::config::reporter.safestate);
}

extern "C" __attribute__((naked)) void HardFault_Handler()
{   // bit 2 of LR (EXC_RETURN) tells if the frame is on the MSP or on the PSP
    __asm volatile
    (
        "tst lr, #4             \n"
        "ite eq                 \n"
        "mrseq r0, msp          \n"
        "mrsne r0, psp          \n"
        "b svcdemo_HardFault    \n"
    );
}


// ---- the init thread, the idle thread, main()

void onIdle(embot::os::Thread *t, void *idleparam)
{
    static uint32_t i {0};
    i++;
}

void initSystem(embot::os::Thread *t, void *initparam)
{
    embot::os::theTimerManager::getInstance().start({});
    embot::os::theCallbackManager::getInstance().start({});

    // the first one: its thread runs after this init thread and, if the previous run ended with a fatal, it reports that at once
    embot::svc::theReporter::getInstance().initialise(svcdemo::config::reporter);

    // from now on it keeps the lines of print(), then its thread sends them
    embot::svc::theLogger::getInstance().initialise(svcdemo::config::logger);

    const uint32_t cpufreq {embot::hw::sys::clock(embot::hw::CLOCK::syscore)};
    embot::core::print("svc-demo: embot::svc on RTX on the Cortex-M55 of the STM32N6570-DK @ " + std::to_string(cpufreq/1000000) + " MHz");

    static const std::initializer_list<embot::hw::LED> allleds = {embot::hw::LED::one, embot::hw::LED::two};
    embot::svc::theLEDmanager &theleds = embot::svc::theLEDmanager::getInstance();
    theleds.init(allleds);
    theleds.get(embot::hw::LED::one).pulse(embot::core::time1second);

    embot::hw::button::init(embot::hw::BTN::one,
                            {embot::hw::button::Mode::TriggeredOnDebouncedRelease, {svcdemo::report::onbutton, nullptr}, 20*embot::core::time1millisec});

    // before the services which use the sockets
    embot::net::eth::theIPservice::getInstance().initialise(svcdemo::net::ipservice);

    if(false == embot::svc::theTETHERservice::getInstance().initialise(svcdemo::config::tether))
    {
        embot::core::print("theTETHERservice::initialise() failed");
    }

    // after TETHER, because tECHO uses its SharedVariables
    svcdemo::echo::start();
    svcdemo::alive::start();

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

