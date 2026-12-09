// stub for the host tests (test/host): only what amcmj1_cubedriver and theprothandler need. the frames put by the driver
// go in a vector that the test reads (test_cubedriver.cpp)
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
namespace embot::hw {
    enum class CAN : std::uint8_t { one = 0, two = 1, none = 32 };
    using result_t = std::int8_t;
    constexpr result_t resOK {0};
    constexpr result_t resNOK {-1};
}
namespace embot::hw::can {
    struct Frame
    {
        std::uint32_t id {0};
        std::uint8_t size {0};
        std::uint8_t filler[3] {0};
        std::uint8_t data[8] {0};
        constexpr Frame() = default;
        Frame(std::uint32_t i, std::uint8_t s, std::uint8_t *d, bool extended = false)
            : id(i), size(std::min(s, static_cast<std::uint8_t>(8))), filler{static_cast<std::uint8_t>(extended ? 1 : 0), 0, 0}
        {
            if(nullptr != d) { std::memmove(data, d, size); }
        }
        constexpr bool isextended() const { return 0 != filler[0]; }
        constexpr void setextended(bool extended) { filler[0] = extended ? 1 : 0; }
    };
    inline std::vector<Frame> &sent() { static std::vector<Frame> v {}; return v; }
    inline result_t put(embot::hw::CAN, const Frame &f) { sent().push_back(f); return resOK; }
    inline result_t transmit(embot::hw::CAN) { return resOK; }
}
