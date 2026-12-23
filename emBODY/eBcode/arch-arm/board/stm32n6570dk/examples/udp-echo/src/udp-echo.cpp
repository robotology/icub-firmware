
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// --------------------------------------------------------------------------------------------------------------------
// udp-echo: the first application of embot::net on the STM32N6570-DK (Cortex-M55), on RTX. 
// The code which uses the network is the same of the amcmj1: what changes is below embot::net, inside embot::hw and the bsp.
//
// what it does:
// - embot::net::eth::theIPservice runs lwip and the ethernet: the board replies to ping
// - tECHO, an embot::os::EventThread, owns an embot::net::eth::Socket on port 666: it sends every packet back to who has sent it, with
//   the first byte changed to '-'. It never prints, because a print on the ITM needs more time than the echo
// - tREPORT, an embot::os::PeriodicThread at low priority, prints the state of the link when it changes and the counters of the packets
//   when they change
// - LED one (green) pulses at 1 Hz: the application is running. LED two (red) is on when there is no link
// --------------------------------------------------------------------------------------------------------------------

#include "embot_core.h"
#include "embot_core_binary.h"

#include "embot_hw.h"
#include "embot_hw_eth.h"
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

#include <string>


// ---- the network: the same addresses of the amcmj1, so that nothing changes on the pc

namespace udpecho::net {

    constexpr embot::net::eth::IPaddress localaddress {10, 0, 1, 99};
    constexpr embot::net::eth::IPaddress hostaddress {10, 0, 1, 104};
    constexpr embot::net::eth::Port port {666};
    
    constexpr size_t maxsizeofpacket {1500};

    constexpr embot::net::eth::IPconfig ipconfig
    {
        {0x70, 0x9A, 0x0B, 0x00, 0x00, 0x00},   // mac address
        localaddress,                           // ip address
        {255, 255, 255, 0},                     // netmask
        hostaddress                             // gateway
    };

    constexpr embot::net::eth::theIPservice::Config serviceconfig
    {
        ipconfig,
        4,                                      // number of attachable sockets
        embot::os::Priority::system50,          // it must be higher than the priority of the threads which own a socket
        4*1024,                                 // stack
        10*embot::core::time1millisec,          // period of the tick of lwip
        maxsizeofpacket
    };

} // namespace udpecho::net


// ---- tECHO

namespace udpecho::echo {
    
    constexpr embot::os::Event evtRX {embot::core::binary::mask::pos2mask<embot::os::Event>(0)};
    
    constexpr uint8_t marker {'-'};
    
    // number of packets that can wait in each direction
    constexpr uint8_t pipesize {8};

    // both are created by startup() and never deleted: static objects with a constructor would run before main().
    // tREPORT reads the statistics of the socket. the packet is used only by tECHO: it holds the received packet and then the reply
    embot::net::eth::Socket *socket {nullptr};
    embot::net::eth::Packet *packet {nullptr};
    
    // called by the thread of theIPservice when a packet is inside the input pipe of the socket
    void onpacket(void *p)
    {
        reinterpret_cast<embot::os::Thread*>(p)->setEvent(evtRX);
    }

    void startup(embot::os::Thread *t, void *param)
    {
        using embot::net::eth::Socket;
        
        // lwip, the ethernet and its phy: they are initialised by the thread of the service. since then the board replies to ping
        embot::net::eth::theIPservice::getInstance().initialise(net::serviceconfig);
        
        packet = new embot::net::eth::Packet(net::maxsizeofpacket);
        
        const Socket::Pipe pipe {Socket::Policy::dropnewest, pipesize, net::maxsizeofpacket};
        Socket *s {new Socket({pipe, pipe})};
        
        const Socket::Properties props
        {
            net::port,
            embot::net::eth::IPany,             // it accepts packets from any address
            { {onpacket, t}, {}, {} },          // only the reception: tREPORT looks at the errors 
            Socket::TXpriority::normal
        };
        const bool opened {s->open(props)};
        
        // it sends an ARP request to the host and does not wait: the cable may be not connected. The echo does not need it
        s->connect(net::hostaddress);
        
        socket = s;

        embot::core::print(std::string("tECHO: socket on port ") + std::to_string(net::port) + (opened ? " is open" : " CANNOT be opened"));
    }

    void onevent(embot::os::Thread *t, embot::os::EventMask eventmask, void *param)
    {
        if(true == embot::core::binary::mask::check(eventmask, evtRX))
        {
            // more packets may have arrived for the same event: we serve all of them
            while(true == socket->receive(*packet))
            {
                if(0 != packet->size())
                {
                    packet->data()[0] = marker;
                }
                // the address of the packet is the one of the sender, so it is already the destination of the reply
                socket->transmit(*packet);
            }
        }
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

} // namespace udpecho::echo


// ---- tREPORT

namespace udpecho::report {
    
    constexpr embot::core::relTime period {embot::core::time1second};
    
    // used only by tREPORT
    bool linkisup {false};
    uint32_t lastactivity {0};
    
    std::string to_string(const embot::hw::eth::MAClink &link)
    {
        if(false == link.isup())
        {
            return "DOWN";
        }
        
        std::string s {"UP @ "};
        switch(link.speed)
        {
            case embot::hw::eth::Speed::Mbps10:     { s += "10"; }      break;
            case embot::hw::eth::Speed::Mbps100:    { s += "100"; }     break;
            case embot::hw::eth::Speed::Mbps1000:   { s += "1000"; }    break;
        }
        s += " Mbps, ";
        s += (embot::hw::eth::Duplex::full == link.duplex) ? "full duplex" : "half duplex";
        return s;
    }
    
    void showlink(const embot::hw::eth::MAClink &link)
    {
        auto &led = embot::svc::theLEDmanager::getInstance().get(embot::hw::LED::two);
        link.isup() ? led.off() : led.on();
        
        embot::core::print("tREPORT: @ " + embot::core::TimeFormatter(embot::core::now()).to_string() + " link is " + to_string(link));
    }
    
    void startup(embot::os::Thread *t, void *param)
    {
        embot::core::print("tREPORT: the board is " + net::localaddress.to_string() + ", waiting for the link");
        showlink(embot::hw::lwip::link());
    }

    void onperiod(embot::os::Thread *t, void *param)
    {
        const embot::hw::eth::MAClink link {embot::hw::lwip::link()};
        if(linkisup != link.isup())
        {
            linkisup = link.isup();
            showlink(link);
        }
        
        if((false == linkisup) || (nullptr == echo::socket))
        {
            return;
        }
        
        // the counters of the MAC: they also count what is not for our socket, such as ping and ARP
        using embot::hw::eth::ERR;
        const uint32_t macrx {static_cast<uint32_t>(embot::hw::eth::getnumberoferrors(embot::hw::PHY::one, ERR::RXunicast))};
        const uint32_t mactx {static_cast<uint32_t>(embot::hw::eth::getnumberoferrors(embot::hw::PHY::one, ERR::TXunicast))};
        const uint32_t maccrc {static_cast<uint32_t>(embot::hw::eth::getnumberoferrors(embot::hw::PHY::one, ERR::RxCRCerror))};
        
        const uint32_t activity {macrx + mactx + maccrc};
        if(activity == lastactivity)
        {
            return;
        }
        lastactivity = activity;
        
        const embot::net::eth::Socket::Stats stats {echo::socket->stats()};
        const uint32_t lost {stats.rxpipefull + stats.rxtoobig + stats.txpipefull + stats.txtoobig + stats.txnomemory + stats.txsendfailed};
        
        embot::core::print("tREPORT: MAC rx = " + std::to_string(macrx) + ", tx = " + std::to_string(mactx) + 
                           ", crc errors = " + std::to_string(maccrc) + 
                           " | echo rx = " + std::to_string(stats.rxok) + ", tx = " + std::to_string(stats.txok) + 
                           ", lost = " + std::to_string(lost));
    }

    void tREPORT(void *p) { reinterpret_cast<embot::os::Thread*>(p)->run(); }

    void start()
    {
        const embot::os::PeriodicThread::Config config
        {
            2*1024,
            embot::os::Priority::normal24,
            startup,
            nullptr,
            period,
            onperiod,
            "tREPORT"
        };

        embot::os::PeriodicThread *t {new embot::os::PeriodicThread};
        t->start(config, tREPORT);
    }

} // namespace udpecho::report


// ---- the init thread, the idle thread, main()

void onIdle(embot::os::Thread *t, void *idleparam)
{
    static uint32_t i {0};
    i++;
}

void initSystem(embot::os::Thread *t, void *initparam)
{
    const uint32_t cpufreq {embot::hw::sys::clock(embot::hw::CLOCK::syscore)};
    embot::core::print("udp-echo: embot::net on RTX on the Cortex-M55 of the STM32N6570-DK @ " + std::to_string(cpufreq/1000000) + " MHz");

    embot::os::theTimerManager::getInstance().start({});
    embot::os::theCallbackManager::getInstance().start({});

    static const std::initializer_list<embot::hw::LED> allleds = {embot::hw::LED::one, embot::hw::LED::two};

    embot::svc::theLEDmanager &theleds = embot::svc::theLEDmanager::getInstance();
    theleds.init(allleds);
    theleds.get(embot::hw::LED::one).pulse(embot::core::time1second);

    udpecho::echo::start();
    udpecho::report::start();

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

