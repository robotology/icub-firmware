// test/host: amc.gtw on the PC for the CubeMars, the PX3Q and the macromotor. the TETHER of amc.gtw (theRPCmanager,
// theSTRmanager, the Dictionary of dictionary.amcmj1.cpp), the drivers of the CubeMars and of the PX3Q (amcmj1_cubedriver.cpp,
// amcmj1_paxdriver.cpp), the macromotor (amcmj1_motdriver.cpp built w/ AMCMJ1_MOTDRIVER_EMULATED=1: the gateway plays amc.mot)
// and the commands socket of the Speedgoat link (amcmj1_gwlink.cpp) on UDP sockets of linux, w/out the RTOS: so the host tools
// (cubelink.py, cubemars_panel.py, paxlink.py, px3q_panel.py, motorlink.py, macromotor_panel.py, tetherclient.py, tether.py)
// can be tested against the real code of the board, w/out a board.
//
//   ./tether_pcgateway [rpcport=6666] [streamport=7777] [hostport=7777] [cmdport=5001] [seconds=0 (forever)]
//
// what the gateway thread does (appl.gateway.01.cpp) is done here for the CubeMars and the PX3Q: the events of the operations
// (OPcubeINIT ... OPcubeLIMITS, OPpaxINIT ... OPpaxDISABLE), the tick of 10 ms (the setpoints of the bench, the watchdog,
// IDcubeMIT, IDcubeSTATUS, the timeout of the acks of the PX3Q), the CAN rx (IDpaxVALUE, IDpaxTORQUE) and the command frames
// (gateway::oncommands()). the CAN is the stub of embot_hw_can.h: two small models read the frames sent by the drivers. the
// motor gives IDcubeSTATE (the speed follows the last velocity or MIT, the position integrates it). the sensor (id 0x7F)
// acks stop, getVersion ("v0.pc"), setRate, start and streams three sines at the rate it was given.
// the macromotor: the bench of TETHER (OPmotorPIDS, OPmotorSETUP, OPmotorMODE -> IDmotorREPLY, OPmotorTARGET), the targets of the
// command frames, the watchdog, IDmotorSTATE and the other copies at every tick. the emulation has no calibration of the qenc.
// no state frame.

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
#include "amcmj1_paxdriver.h"
#include "amcmj1_gwlink.h"
#include "amcmj1_canbus.h"
#include "amcmj1_motdriver.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

// what the board has and the PC does not
namespace embot::svc {
    theLEDmanager &theLEDmanager::getInstance() { static theLEDmanager m {}; return m; }
    bool theLEDmanager::initialised(embot::hw::LED) const { return false; }
    LEDh &theLEDmanager::get(embot::hw::LED) { static LEDh l {}; return l; }
}

// the bus: the drivers attach their consumer, rx() gives them the frames that the models of the devices put in rxframes()
namespace amcmj1::canbus {
    namespace {
        std::vector<Consumer> &consumers() { static std::vector<Consumer> c {}; return c; }
    }
    Frames &rxframes() { static Frames f {}; return f; }
    bool open(const embot::core::Callback &) { return true; }
    bool attach(Consumer consumer) { consumers().push_back(consumer); return true; }
    void rx()
    {
        Frames &f {rxframes()};
        for(auto c : consumers()) { c(f); }
        f.clear();
    }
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

    // ---- the gateway thread, for the PX3Q (appl.gateway.01.cpp: report, publishstate, enablepax, disablepax, continuepax)

    void report(tether::SharedVariables &sv, pax::Command c, bool accepted)
    {
        sv.update(vars::vPaxStatus, [c, accepted](pax::PAXstatus &st)
        {
            st.lastcommand = c;
            if(accepted) { st.commands++; } else { st.errors++; }
        }, tether::Origin::local);
    }

    void publishstate(tether::SharedVariables &sv)
    {
        static pax::State last {pax::State::off};
        const pax::State s {paxdriver::state()};
        if(s == last) { return; }
        last = s;
        sv.update(vars::vPaxStatus, [s](pax::PAXstatus &st)
        {
            st.state = s;
            if(pax::State::error == s) { st.errors++; }
        }, tether::Origin::local);
    }

    bool paxwanted {false};

    bool enablepax(tether::SharedVariables &sv)
    {
        paxwanted = true;
        if(pax::State::error == paxdriver::state()) { report(sv, pax::Command::deinit, paxdriver::deinit()); }
        switch(paxdriver::state())
        {
            case pax::State::running: { paxwanted = false; return true; }
            case pax::State::busy: { return true; }
            case pax::State::initialised:
            {
                const bool ok {paxdriver::start()};
                report(sv, pax::Command::start, ok);
                paxwanted = ok;
                return ok;
            }
            case pax::State::off:
            {
                pax::PAXcfg cfg {};
                sv.read(vars::vPaxCfg, cfg);
                const bool ok {paxdriver::init(cfg)};
                report(sv, pax::Command::init, ok);
                paxwanted = ok;
                return ok;
            }
            default: { paxwanted = false; return false; }
        }
    }

    bool disablepax(tether::SharedVariables &sv)
    {
        paxwanted = false;
        if(pax::State::running != paxdriver::state()) { return true; }
        const bool ok {paxdriver::stop()};
        report(sv, pax::Command::stop, ok);
        return ok;
    }

    void continuepax(tether::SharedVariables &sv)
    {
        if(false == paxwanted) { return; }
        switch(paxdriver::state())
        {
            case pax::State::initialised: { paxwanted = false; report(sv, pax::Command::start, paxdriver::start()); } break;
            case pax::State::busy: {} break;
            default: { paxwanted = false; } break;
        }
    }

    void onpaxevents(tether::SharedVariables &sv, embot::os::Event e)
    {
        auto has = [e](embot::os::Event x) { return 0 != (e & x); };
        if(has(gateway::evtPAXinit))
        {
            pax::PAXcfg cfg {};
            sv.read(vars::vPaxCfg, cfg);
            report(sv, pax::Command::init, paxdriver::init(cfg));
        }
        if(has(gateway::evtPAXstart)) { report(sv, pax::Command::start, paxdriver::start()); }
        if(has(gateway::evtPAXstop)) { report(sv, pax::Command::stop, paxdriver::stop()); }
        if(has(gateway::evtPAXdeinit)) { report(sv, pax::Command::deinit, paxdriver::deinit()); }
        if(has(gateway::evtPAXenable)) { enablepax(sv); }
        if(has(gateway::evtPAXdisable)) { disablepax(sv); }
    }

    // after the CAN rx: as in appl.gateway.01.cpp, IDpaxVALUE and IDpaxTORQUE
    void canrx(tether::SharedVariables &sv)
    {
        canbus::rx();
        continuepax(sv);
        pax::PAXvalue value {};
        if(true == paxdriver::take(value))
        {
            sv.write(vars::vPaxValue, value, tether::Origin::local);
            gateway::PAXtorque t {};
            t.torque[0] = value.torque[0];
            t.torque[1] = value.torque[1];
            t.torque[2] = value.torque[2];
            t.counter = value.counter;
            sv.write(vars::vPaxTorque, t, tether::Origin::local);
        }
        publishstate(sv);
    }

    void tick(tether::SharedVariables &sv, embot::core::Time now)
    {
        paxdriver::tick(now);
        continuepax(sv);
        publishstate(sv);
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

    // ---- the gateway thread, for the macromotor (appl.gateway.01.cpp: motorrequest, motortarget, and the copies of the tick)

    constexpr uint32_t motorcommandswindowms {static_cast<uint32_t>(mot::watchdog / embot::core::time1millisec)};

    void motorrequest(tether::SharedVariables &sv, embot::core::Time now)
    {
        mot::MOTORrequest req {};
        mot::MOTORreply reply {};
        sv.read(vars::vMotorRequest, req);
        sv.read(vars::vMotorReply, reply);
        if(req.seq == reply.seq)
        {
            return;
        }
        mot::Outcome out {mot::Outcome::badvalue};
        if(true == gateway::commandsrecent(now, motorcommandswindowms))
        {
            out = mot::Outcome::commandsinuse;
        }
        else
        {
            switch(req.op)
            {
                case gateway::ids::OPmotorPIDS:  { out = static_cast<mot::Outcome>(motdriver::setpids(req.pids())); } break;
                case gateway::ids::OPmotorSETUP: { out = static_cast<mot::Outcome>(motdriver::setsetup(req.setup())); } break;
                case gateway::ids::OPmotorMODE:
                {
                    if((true == gateway::fault()) && (mot::ControlMode::idle != req.mode))
                    {
                        out = mot::Outcome::extfault;
                        break;
                    }
                    out = static_cast<mot::Outcome>(motdriver::setmode(req.mode, now));
                } break;
                default: {} break;
            }
        }
        sv.write(vars::vMotorReply, mot::MOTORreply {req.seq, req.op, out}, tether::Origin::local);
    }

    void motortarget(tether::SharedVariables &sv, embot::core::Time now)
    {
        static uint32_t lastseq {0};
        mot::MOTORtarget t {};
        sv.read(vars::vMotorBench, t);
        if(t.seq == lastseq)
        {
            return;
        }
        lastseq = t.seq;
        if(false == gateway::commandsrecent(now, motorcommandswindowms))
        {
            motdriver::target(t, now);
        }
    }

    void onmotorevents(tether::SharedVariables &sv, embot::os::Event e, embot::core::Time now)
    {
        if(0 != (e & gateway::evtMOTrequest)) { motorrequest(sv, now); }
        if(0 != (e & gateway::evtMOTtarget)) { motortarget(sv, now); }
    }

    void motortick(tether::SharedVariables &sv, embot::core::Time now)
    {
        motorrequest(sv, now);
        motortarget(sv, now);
        motdriver::tick(now);
        sv.write(vars::vMotorState, motdriver::state(), tether::Origin::local);
        sv.write(vars::vMotorPids, motdriver::pids(), tether::Origin::local);
        sv.write(vars::vMotorSetup, motdriver::setup(), tether::Origin::local);
        sv.write(vars::vMotorTarget, motdriver::lasttarget(), tether::Origin::local);
        sv.write(vars::vMotorStatus, motdriver::status(), tether::Origin::local);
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

    // ---- a small model of the PX3Q, id 0x7F: the acks of its commands, then the stream

    struct Sensor
    {
        static constexpr uint32_t id {0x7F};
        bool streaming {false};
        uint32_t ratehz {100};
        uint64_t next {0};
        uint64_t n {0};
    };

    void put(uint32_t canid, const uint8_t *d)
    {
        uint8_t data[8] {};
        std::memcpy(data, d, 8);
        canbus::rxframes().push_back(embot::hw::can::Frame(canid, 8, data));
    }

    void sensorcommand(Sensor &x, const embot::hw::can::Frame &f)
    {
        if((f.id != 0x200 + Sensor::id) || (f.size < 2))
        {
            return;                                                 // another id: no PX3Q there, no ack
        }
        const uint8_t cmd {f.data[0]};
        uint8_t r[8] {0, cmd, 0, 0, 0, 0, 0, 0};
        switch(cmd)
        {
            case 0x04: { x.streaming = false; } break;              // stop
            case 0x07: { std::memcpy(&r[2], "v0.pc", 5); } break;   // getVersion
            case 0x02:                                              // setRate, arg = Hz / 4
            {
                if((0 == f.data[1]) || (f.data[1] > 250)) { r[0] = 1; } else { x.ratehz = 4u * f.data[1]; }
            } break;
            case 0x03: { x.streaming = true; x.next = embot::core::now(); } break;  // start: the ack, then the stream
            default: { r[0] = 1; } break;
        }
        put(0x180 + Sensor::id, r);
    }

    void sensorstream(Sensor &x, uint64_t now)
    {
        if(false == x.streaming) { return; }
        const uint64_t period {1000000u / x.ratehz};
        int burst {0};
        while((now >= x.next) && (burst++ < 50))
        {
            const float t {static_cast<float>(x.n++) / static_cast<float>(x.ratehz)};
            const float v[4] {3.0f * std::sin(6.2831853f * 1.0f * t), 3.0f * std::sin(6.2831853f * 2.0f * t),
                              3.0f * std::sin(6.2831853f * 3.0f * t), 0.0f};
            uint8_t a[8] {};
            uint8_t b[8] {};
            std::memcpy(a, &v[0], 8);
            std::memcpy(b, &v[2], 8);
            put(0x280 + Sensor::id, a);
            put(0x380 + Sensor::id, b);
            x.next += period;
        }
        if(now > x.next + 100000u) { x.next = now; }                // far behind: no burst
    }

    void model(Model &m, Sensor &x, tether::SharedVariables &sv, float dt)
    {
        constexpr float erpm2rads {6.283185307f / 60.0f / (14.0f * 9.0f)};
        for(const auto &f : embot::hw::can::sent())
        {
            if(false == f.isextended())
            {
                sensorcommand(x, f);                                // the PX3Q speaks standard ids
                continue;
            }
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
    paxdriver::open();
    motdriver::init(true);                  // the stub of the ICC (motlink_stub.cpp): w/ the emulation it is not used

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
    Sensor sensor {};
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
            onpaxevents(vars, e);
            onmotorevents(vars, e, now);
            publishcube(vars);
        }
        // the commands sent to the PX3Q get their acks at once, the stream follows the clock
        for(const auto &f : embot::hw::can::sent())
        {
            if(false == f.isextended()) { sensorcommand(sensor, f); }
        }
        std::vector<embot::hw::can::Frame> &sent {embot::hw::can::sent()};
        sent.erase(std::remove_if(sent.begin(), sent.end(), [](const embot::hw::can::Frame &f) { return false == f.isextended(); }), sent.end());
        sensorstream(sensor, now);
        if(false == canbus::rxframes().empty())
        {
            canrx(vars);
        }
        if(now >= nexttick)
        {
            nexttick = now + 10 * embot::core::time1millisec;
            tick(vars, now);
            motortick(vars, now);
            model(m, sensor, vars, 0.01f);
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
