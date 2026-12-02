// test/host: amc.gtw on the PC for the CubeMars. the TETHER of amc.gtw (theRPCmanager, theSTRmanager, the Dictionary of
// dictionary.amcmj1.cpp), the driver of the CubeMars (amcmj1_cubedriver.cpp) and the commands socket of the Speedgoat link
// (amcmj1_gwlink.cpp) on UDP sockets of linux, w/out the RTOS: so the host tools (cubelink.py, cubemars_panel.py,
// tetherclient.py, tether.py) can be tested against the real code of the board, w/out a board.
//
//   ./tether_pcgateway [rpcport=6666] [streamport=7777] [hostport=7777] [cmdport=5001] [seconds=0 (forever)]
//
// what the gateway thread does (appl.gateway.01.cpp) is done here for the CubeMars only: the events of the operations
// (OPcubeINIT ... OPcubeLIMITS), the tick of 10 ms (the setpoints of the bench, the watchdog, IDcubeMIT, IDcubeSTATUS) and the
// command frames (gateway::oncommands()). the CAN is the stub of embot_hw_can.h: a small model of the motor reads the frames
// sent by the driver and gives IDcubeSTATE (the speed follows the last velocity or MIT, the position integrates it).
// no PX3Q, no macromotor, no state frame.

#include "embot_svc_tether_ROP.h"
#include "embot_svc_tether_SharedVariables.h"
#include "embot_svc_tether_theRPCmanager.h"
#include "embot_svc_tether_theSTRmanager.h"
#include "embot_svc_theTETHERservice.h"     // the stub of test/host/stub
#include "embot_svc_theLEDmanager.h"
#include "embot_hw_can.h"                   // the stub: the frames sent by the driver
#include "dictionary.amcmj1.h"
#include "amcmj1_gateway.h"
#include "amcmj1_cubedriver.h"
#include "amcmj1_gwlink.h"
#include "amcmj1_canbus.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

// what the board has and the PC does not
namespace embot::svc {
    theLEDmanager &theLEDmanager::getInstance() { static theLEDmanager m {}; return m; }
    bool theLEDmanager::initialised(embot::hw::LED) const { return false; }
    LEDh &theLEDmanager::get(embot::hw::LED) { static LEDh l {}; return l; }
}

namespace amcmj1::canbus {
    bool open(const embot::core::Callback &) { return true; }
    bool attach(Consumer) { return true; }
    void rx() {}
    Stats stats() { return Stats {}; }
}

namespace {

    namespace rop = embot::svc::tether::rop;
    namespace tether = embot::svc::tether;
    using namespace amcmj1;

    uint64_t nowus()
    {
        using namespace std::chrono;
        static const steady_clock::time_point t0 {steady_clock::now()};
        return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now() - t0).count()) + 1000000u;
    }

    int opensocket(uint16_t port)
    {
        const int s {socket(AF_INET, SOCK_DGRAM, 0)};
        const int one {1};
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in a {};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if(0 != bind(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)))
        {
            std::perror("bind");
            std::exit(1);
        }
        return s;
    }

    embot::net::eth::IPaddress ipof(const sockaddr_in &a)
    {
        return embot::net::eth::IPaddress {static_cast<uint32_t>(a.sin_addr.s_addr)};
    }

    // ---- the gateway thread, for the CubeMars only (appl.gateway.01.cpp)

    void reportcube(tether::SharedVariables &sv, cube::Command c, bool accepted)
    {
        sv.update(vars::vCubeStatus, [c, accepted](cube::CUBEstatus &st)
        {
            st.lastcommand = c;
            if(accepted) { st.commands++; } else { st.errors++; }
        }, tether::Origin::local);
    }

    void publishcube(tether::SharedVariables &sv)
    {
        const cube::State s {cubedriver::state()};
        const uint32_t wd {cubedriver::stats().watchdogs};
        sv.update(vars::vCubeStatus, [s, wd](cube::CUBEstatus &st) { st.state = s; st.watchdogs = wd; }, tether::Origin::local);
    }

    bool enablecube(tether::SharedVariables &sv)
    {
        if(cube::State::running == cubedriver::state()) { return true; }
        if(cube::State::error == cubedriver::state()) { cubedriver::deinit(); }
        if(cube::State::off == cubedriver::state())
        {
            cube::CUBEcfg cfg {};
            sv.read(vars::vCubeCfg, cfg);
            const bool ok {cubedriver::init(cfg)};
            reportcube(sv, cube::Command::init, ok);
            if(false == ok) { return false; }
        }
        const bool ok {cubedriver::start()};
        reportcube(sv, cube::Command::start, ok);
        return ok;
    }

    void onevents(tether::SharedVariables &sv, embot::os::Event e)
    {
        auto has = [e](embot::os::Event x) { return 0 != (e & x); };
        if(has(gateway::evtCUBEinit))
        {
            cube::CUBEcfg cfg {};
            sv.read(vars::vCubeCfg, cfg);
            reportcube(sv, cube::Command::init, cubedriver::init(cfg));
        }
        if(has(gateway::evtCUBEstart)) { reportcube(sv, cube::Command::start, cubedriver::start()); }
        if(has(gateway::evtCUBEstop)) { reportcube(sv, cube::Command::stop, cubedriver::stop()); }
        if(has(gateway::evtCUBEdeinit)) { reportcube(sv, cube::Command::deinit, cubedriver::deinit()); }
        if(has(gateway::evtCUBEenable)) { enablecube(sv); }
        if(has(gateway::evtCUBEdisable) && (cube::State::running == cubedriver::state()))
        {
            reportcube(sv, cube::Command::stop, cubedriver::stop());
        }
        if(has(gateway::evtCUBElimits))
        {
            gateway::GWlimits l {};
            sv.read(vars::vCubeLimits, l);
            gateway::setlimits(l);
        }
    }

    void tick(tether::SharedVariables &sv, embot::core::Time now)
    {
        if(cube::State::running == cubedriver::state())
        {
            cube::CUBEservo servo {};
            sv.read(vars::vCubeServo, servo);
            cubedriver::update(servo, now);
            cube::CUBEmit bench {};
            sv.read(vars::vCubeBench, bench);
            if(true == cubedriver::updatemit(bench, now))
            {
                sv.write(vars::vCubeMIT, bench, tether::Origin::local);
            }
        }
        cubedriver::tick(now);
        cube::CUBEmit lastmit {};
        if(true == gateway::takelastmit(lastmit))
        {
            sv.write(vars::vCubeMIT, lastmit, tether::Origin::local);
        }
        sv.write(vars::vGwStats, gateway::stats(), tether::Origin::local);
        publishcube(sv);
    }

    // ---- a small model of the motor: it reads the frames of the driver

    struct Model
    {
        float pos {0.0f};       // rad
        float vel {0.0f};       // rad/s
        float target {0.0f};    // rad/s
        uint32_t counter {0};
    };

    float uintToFloat(uint32_t x, float lo, float hi, unsigned bits)
    {
        return static_cast<float>(x) * (hi - lo) / static_cast<float>((1u << bits) - 1u) + lo;
    }

    void model(Model &m, tether::SharedVariables &sv, float dt)
    {
        constexpr float erpm2rads {6.283185307f / 60.0f / (14.0f * 9.0f)};
        for(const auto &f : embot::hw::can::sent())
        {
            const uint32_t packet {f.id >> 8};
            if(3 == packet)                                         // velocity, int32 ERPM big endian
            {
                const int32_t e {static_cast<int32_t>((uint32_t(f.data[0]) << 24) | (uint32_t(f.data[1]) << 16) | (uint32_t(f.data[2]) << 8) | f.data[3])};
                m.target = static_cast<float>(e) * erpm2rads;
            }
            else if(8 == packet)                                    // MIT: only kd and vel matter here
            {
                const uint32_t kd {((f.data[1] & 0x0Fu) << 8) | f.data[2]};
                const uint32_t v {(uint32_t(f.data[5]) << 4) | (f.data[6] >> 4)};
                m.target = (uintToFloat(kd, 0.0f, 5.0f, 12) > 0.01f) ? uintToFloat(v, -30.0f, 30.0f, 12) : 0.0f;
            }
            else if(15 == packet)                                   // disable
            {
                m.target = 0.0f;
            }
        }
        embot::hw::can::sent().clear();
        m.vel += (m.target - m.vel) * std::min(1.0f, dt / 0.05f);   // a first order w/ 50 ms
        m.pos += m.vel * dt;
        m.counter++;
        cube::CUBEstate st {};
        st.pos = m.pos;
        st.vel = m.vel;
        st.current = 0.1f * (m.target - m.vel);
        st.temp = 25;
        st.counter = m.counter;
        sv.write(vars::vCubeState, st, tether::Origin::local);
    }

}

int main(int argc, char **argv)
{
    const uint16_t rpcport {static_cast<uint16_t>((argc > 1) ? std::atoi(argv[1]) : 6666)};
    const uint16_t strport {static_cast<uint16_t>((argc > 2) ? std::atoi(argv[2]) : 7777)};
    const uint16_t hostport {static_cast<uint16_t>((argc > 3) ? std::atoi(argv[3]) : 7777)};
    const uint16_t cmdport {static_cast<uint16_t>((argc > 4) ? std::atoi(argv[4]) : 5001)};
    const int seconds {(argc > 5) ? std::atoi(argv[5]) : 0};

    embot::core::testclock() = nowus();
    const auto &d {amcmj1::dict::dictionary};
    static tether::SharedVariablesLUT vars {d.variables, d.numberofvariables};
    if(false == vars.initialise())
    {
        std::printf("[error] the SharedVariables: entry %d\n", vars.invalidentry());
        return 1;
    }
    embot::svc::theTETHERservice::getInstance().set(&vars);

    rop::theSTRmanager &str {rop::theSTRmanager::getInstance()};
    const rop::theSTRmanager::Config sc {&vars, 100 * embot::core::time1millisec, embot::core::time1millisec,
                                         10 * embot::core::time1second, hostport, 10 * embot::core::time1second, nullptr, nullptr,
                                         rop::maxsizeofframe};
    rop::theRPCmanager &rpc {rop::theRPCmanager::getInstance()};
    const rop::theRPCmanager::Config rc {&vars, &str, d.operations, d.numberofoperations, nullptr, nullptr, 0x01000000, rop::maxsizeofframe};
    if((false == str.initialise(sc)) || (false == rpc.initialise(rc)))
    {
        std::printf("[error] the managers of TETHER\n");
        return 1;
    }

    // the gateway "thread": signal() needs it, its events are collected by the stub of embot::os::Thread
    static embot::os::EventThread gw {};
    gateway::thread = &gw;
    gateway::sharedvars = &vars;
    cubedriver::open();

    const int srpc {opensocket(rpcport)};
    const int sstr {opensocket(strport)};
    const int scmd {opensocket(cmdport)};
    std::printf("[info] tether_pcgateway: rpc on UDP %u, stream on UDP %u, commands on UDP %u, crc32 0x%08X\n", rpcport, strport,
                cmdport, rpc.crc32());
    std::fflush(stdout);

    uint8_t rx[2048];
    uint64_t next {0};
    uint64_t nexttick {0};
    Model m {};
    const uint64_t end {(seconds > 0) ? static_cast<uint64_t>(seconds) * 1000000u + nowus() : 0};
    for(;;)
    {
        embot::core::testclock() = nowus();
        if((0 != end) && (embot::core::now() > end))
        {
            break;
        }
        pollfd fds[3] {{srpc, POLLIN, 0}, {sstr, POLLIN, 0}, {scmd, POLLIN, 0}};
        poll(fds, 3, 1);
        embot::core::testclock() = nowus();
        const embot::core::Time now {embot::core::now()};

        if(fds[0].revents & POLLIN)
        {
            sockaddr_in from {};
            socklen_t fl {sizeof(from)};
            const ssize_t n {recvfrom(srpc, rx, sizeof(rx), 0, reinterpret_cast<sockaddr *>(&from), &fl)};
            if(n > 0)
            {
                rpc.parse(rx, static_cast<size_t>(n), ipof(from));
                const void *p {nullptr};
                size_t s {0};
                if(rpc.get(p, s))
                {
                    sendto(srpc, p, s, 0, reinterpret_cast<sockaddr *>(&from), fl);
                }
            }
        }

        if(fds[1].revents & POLLIN)
        {
            sockaddr_in from {};
            socklen_t fl {sizeof(from)};
            const ssize_t n {recvfrom(sstr, rx, sizeof(rx), 0, reinterpret_cast<sockaddr *>(&from), &fl)};
            const void *p {nullptr};
            size_t s {0};
            if((n > 0) && str.onrx(rx, static_cast<size_t>(n), ipof(from), p, s))
            {
                sendto(sstr, p, s, 0, reinterpret_cast<sockaddr *>(&from), fl);
            }
        }

        if(fds[2].revents & POLLIN)
        {
            const ssize_t n {recv(scmd, rx, sizeof(rx), 0)};
            if(n > 0)
            {
                gateway::oncommands(rx, static_cast<size_t>(n), now);        // no state frame back: not needed here
            }
        }

        // the events posted by the operations, then the tick of 10 ms
        const embot::os::Event e {embot::os::Thread::pending()};
        embot::os::Thread::pending() = 0;
        if(0 != e)
        {
            onevents(vars, e);
            publishcube(vars);
        }
        if(now >= nexttick)
        {
            nexttick = now + 10 * embot::core::time1millisec;
            tick(vars, now);
            model(m, vars, 0.01f);
        }

        const uint64_t period {str.period()};
        if((0 != period) && (now >= next))
        {
            next = now + period;
            const void *p {nullptr};
            size_t s {0};
            rop::theSTRmanager::Destination dst {};
            if(str.get(p, s, dst))
            {
                sockaddr_in to {};
                to.sin_family = AF_INET;
                to.sin_port = htons(dst.port);
                to.sin_addr.s_addr = dst.ip.value();
                sendto(sstr, p, s, 0, reinterpret_cast<sockaddr *>(&to), sizeof(to));
            }
        }
    }
    close(srpc);
    close(sstr);
    close(scmd);
    return 0;
}
