
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// the Dictionary of the svc-demo of the stm32n6570dk. see dictionary.h for its content and embot_svc_tether.h for the rules

#include "dictionary.h"

#include "svcdemo.h"

#include "embot_hw_led.h"
#include "embot_hw_lwip.h"
#include "embot_svc_theLEDmanager.h"

#include <cmath>

namespace tether = embot::svc::tether;


// ---- the variables

namespace svcdemo::vars {

    // their memory. everybody else uses the handles
    namespace {

        uint64_t timeoflife {0};
        types::EchoSTATS echostats {};
        types::Link link {};
        float gain {1.0f};
        float signal {0.0f};

    } // namespace

    // the functions called just before the variable is read, by an ask or by the stream

    void refreshtimeoflife(tether::ID, void *memory, uint16_t)
    {
        *static_cast<uint64_t *>(memory) = static_cast<uint64_t>(embot::core::now());
    }

    void refreshlink(tether::ID, void *memory, uint16_t)
    {
        using embot::hw::eth::Speed;
        const embot::hw::eth::MAClink l {embot::hw::lwip::link()};
        const uint16_t mbps = (Speed::Mbps1000 == l.speed) ? 1000 : ((Speed::Mbps100 == l.speed) ? 100 : 10);
        *static_cast<types::Link *>(memory) = l.isup() ? types::Link {true, embot::hw::eth::Duplex::full == l.duplex, mbps} : types::Link {};
    }

    // it reads gain directly and not w/ the handle, because the SharedVariables are already locked in here
    void refreshsignal(tether::ID, void *memory, uint16_t)
    {
        constexpr float twopi {6.2831853f};
        const float seconds {static_cast<float>(embot::core::now() % embot::core::time1second) / static_cast<float>(embot::core::time1second)};
        *static_cast<float *>(memory) = gain * std::sin(twopi * seconds);
    }

    constexpr tether::Field echostatsfields[]
    {
        TETHER_FIELD(types::EchoSTATS, rxframes), TETHER_FIELD(types::EchoSTATS, txframes)
    };

    constexpr tether::Field linkfields[]
    {
        TETHER_FIELD(types::Link, up), TETHER_FIELD(types::Link, fullduplex), TETHER_FIELD(types::Link, mbps)
    };

    constexpr tether::Variable variables[]
    {
        tether::variable(vTimeoflife, timeoflife, tether::Access::RO, "IDtimeoflife", refreshtimeoflife),
        tether::variable(vEchoStats,  echostats,  tether::Access::RO, "IDechoSTATS",  echostatsfields),
        tether::variable(vLink,       link,       tether::Access::RO, "IDlink",       linkfields, refreshlink),
        tether::variable(vGain,       gain,       tether::Access::RW, "IDgain"),
        tether::variable(vSignal,     signal,     tether::Access::RO, "IDsignal",     refreshsignal)
    };

} // namespace svcdemo::vars


// ---- the operations. they are executed by the rpc thread of TETHER

namespace svcdemo::ops {

    // run[+ack]<OPled, true>
    bool led(const bool &on, tether::Result &result)
    {
        auto &led2 = embot::svc::theLEDmanager::getInstance().get(embot::hw::LED::two);
        on ? led2.on() : led2.off();
        return true;
    }

    // run[+ack]<OPwarn>
    bool warn(tether::Result &result)
    {
        svcdemo::warn();
        return true;
    }

    // run[+ack]<OPfault>
    bool fault(tether::Result &result)
    {
        svcdemo::askfault();
        return true;
    }

    constexpr tether::Operation operations[]
    {
        tether::operation<led>(0xA0, "OPled", "on"),
        tether::operation<warn>(0xA1, "OPwarn"),
        tether::operation<fault>(0xA2, "OPfault")
    };

} // namespace svcdemo::ops


// ---- the Dictionary

namespace svcdemo::dict {

    constexpr tether::Dictionary dictionary {vars::variables, ops::operations};

    TETHER_VALIDATE(dictionary);

} // namespace svcdemo::dict


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

