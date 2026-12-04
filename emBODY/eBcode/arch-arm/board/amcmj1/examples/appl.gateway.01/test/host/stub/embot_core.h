// stub for the host tests (test/host): only what amcmj1_gwlink, amcmj1_motdriver and dictionary.amcmj1 need
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
namespace embot::core {
    using Time = std::uint64_t;
    using relTime = std::uint32_t;
    constexpr relTime time1microsec {1};
    constexpr relTime time1millisec {1000};
    constexpr relTime time1second {1000000};
    constexpr relTime reltimeWaitForever {0xffffffff};
    template<typename E> constexpr auto tointegral(E e) { return static_cast<std::underlying_type_t<E>>(e); }
    // the tests move the time by hand (tether_pcgateway sets it from the clock of the PC)
    inline Time &testclock() { static Time t {0}; return t; }
    inline Time now() { return testclock(); }
    inline void print(const std::string &) {}
}

// the Callback of embot_core.h, for amcmj1_canbus.h (test_cubedriver)
namespace embot::core {
    using fpCaller = void (*)(void *);
    struct Callback
    {
        fpCaller call {nullptr};
        void *arg {nullptr};
        constexpr Callback() = default;
        constexpr Callback(fpCaller c, void *a) : call(c), arg(a) {}
        void execute() const { if(nullptr != call) { call(arg); } }
    };
}
