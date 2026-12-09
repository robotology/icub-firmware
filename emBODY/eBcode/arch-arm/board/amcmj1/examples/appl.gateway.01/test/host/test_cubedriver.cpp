// the driver of the CubeMars on a PC (amcmj1_cubedriver.cpp): what goes to the CAN for the MIT of the command packets, the
// servo setpoints and the MIT of the bench (OPcubeMIT), the repetition every repeatms, the watchdog, the take over of the
// command packets. the CAN is the stub of embot_hw_can.h: the frames are collected in embot::hw::can::sent()

#include "amcmj1_cubedriver.h"
#include "amcmj1_canbus.h"
#include "embot_hw_can.h"

#include <algorithm>
#include <cstdio>
#include <string>

// the bus of the driver: attach() only, the rx is not used here
namespace amcmj1::canbus {
    bool open(const embot::core::Callback &) { return true; }
    bool attach(Consumer) { return true; }
    void rx() {}
    Stats stats() { return Stats {}; }
}

namespace {

    int passed {0};
    int total {0};

    void check(const std::string &what, bool ok)
    {
        total++;
        if(ok) { passed++; }
        std::printf("  %s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    }

    using embot::core::Time;
    constexpr Time ms {embot::core::time1millisec};

    // the packet of the frames sent since the last call: (id >> 8)
    std::vector<uint32_t> packets()
    {
        std::vector<uint32_t> p {};
        for(const auto &f : embot::hw::can::sent()) { p.push_back(f.id >> 8); }
        embot::hw::can::sent().clear();
        return p;
    }

    constexpr uint32_t pMIT {8};
    constexpr uint32_t pVEL {3};
    constexpr uint32_t pDISABLE {15};

    // what the gateway thread does at every tick (appl.gateway.01.cpp): update(servo), updatemit(bench), tick()
    void tickat(Time now, const amcmj1::cube::CUBEservo &servo, const amcmj1::cube::CUBEmit &bench)
    {
        amcmj1::cubedriver::update(servo, now);
        amcmj1::cubedriver::updatemit(bench, now);
        amcmj1::cubedriver::tick(now);
    }

} // namespace

int main()
{
    using namespace amcmj1;
    std::printf("the CubeMars driver on a PC\n");

    check("open, init (repeat 10 ms, watchdog 100 ms), start", cubedriver::open() && cubedriver::init(cube::CUBEcfg(0x68, 10, 100)) &&
          cubedriver::start() && cube::State::running == cubedriver::state());

    cube::CUBEservo servo {};
    cube::CUBEmit bench {};
    Time t {1000 * ms};

    // a bench MIT already in the variable at start() is not used
    bench.kd = 2.0f; bench.vel = 6.283f; bench.seq = 7;
    tickat(t, servo, bench);
    check("a bench MIT already there at start(): nothing sent", packets().empty());

    // OPcubeMIT: seq changes -> sent at once, then every repeatms
    bench.seq++;
    t += 10 * ms;
    tickat(t, servo, bench);
    check("OPcubeMIT: a MIT frame at once", packets() == std::vector<uint32_t>{pMIT});
    for(int i = 0; i < 5; i++) { t += 10 * ms; tickat(t, servo, bench); }
    check("the bench MIT again every 10 ms: 5 ticks, 5 MIT frames", packets() == std::vector<uint32_t>(5, pMIT));

    // the keepalive of the panel: the same values w/ seq + 1 before the watchdog
    for(int i = 0; i < 30; i++)
    {
        t += 10 * ms;
        if(0 == (i % 5)) { bench.seq++; }          // every 50 ms
        tickat(t, servo, bench);
    }
    const auto p1 {packets()};
    check("w/ the keepalive of the panel: 300 ms of MIT frames, no disable", 30 == p1.size() && std::count(p1.begin(), p1.end(), pDISABLE) == 0);

    // no keepalive: the watchdog stops it, w/ the MIT of rest and the disable
    for(int i = 0; i < 12; i++) { t += 10 * ms; tickat(t, servo, bench); }
    const auto p2 {packets()};
    check("no keepalive for 120 ms: the watchdog sends the MIT of rest and the disable", p2.size() >= 2 &&
          p2[p2.size() - 2] == pMIT && p2.back() == pDISABLE && 1 == cubedriver::stats().watchdogs);
    for(int i = 0; i < 5; i++) { t += 10 * ms; tickat(t, servo, bench); }
    check("after the watchdog: nothing more", packets().empty());

    // the bench MIT again, then a MIT of the command packets takes over: the bench is not repeated any more
    bench.seq++;
    t += 10 * ms;
    tickat(t, servo, bench);
    packets();
    cubedriver::command(cube::CUBEmit(0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1), t + 1 * ms);    // the first after start() is dropped
    const auto res {cubedriver::command(cube::CUBEmit(0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 2), t + 2 * ms)};
    check("a MIT of the command packets: sent", cubedriver::Result::sent == res && packets() == std::vector<uint32_t>{pMIT});
    for(int i = 0; i < 3; i++) { t += 10 * ms; tickat(t, servo, bench); }
    check("after it the bench MIT is not repeated: the packets are the clock", packets().empty());

    // a servo setpoint then a bench MIT: the last one wins
    for(int i = 0; i < 12; i++) { t += 10 * ms; tickat(t, servo, bench); }     // let the watchdog stop the packet MIT
    packets();
    servo.packet = cube::Servo::velocity; servo.a = 1890.0f; servo.seq++;
    t += 10 * ms;
    tickat(t, servo, bench);
    check("OPcubeSERVO velocity: a velocity frame", packets() == std::vector<uint32_t>{pVEL});
    bench.seq++;
    t += 10 * ms;
    tickat(t, servo, bench);
    check("then OPcubeMIT: the MIT replaces the servo", packets() == std::vector<uint32_t>{pMIT});

    // stop: the MIT of rest and the disable, then nothing
    check("stop w/ a bench MIT active: the MIT of rest and the disable", cubedriver::stop() && packets() == std::vector<uint32_t>({pMIT, pDISABLE}));
    bench.seq++;
    t += 10 * ms;
    tickat(t, servo, bench);
    check("not running: a new bench MIT is not sent", packets().empty());

    check(std::to_string(cubedriver::stats().bench) + " bench MITs became active", cubedriver::stats().bench >= 4);

    std::printf("%d/%d cubedriver checks passed\n", passed, total);
    return (passed == total) ? 0 : 1;
}
