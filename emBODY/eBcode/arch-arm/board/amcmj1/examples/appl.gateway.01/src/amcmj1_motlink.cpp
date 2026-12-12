#include "amcmj1_motlink.h"

#include "amcmj1_gateway.h"                 // gateway::signal(evtICCrx)
#include "embot_app_eth_theICCservice.h"
#include "embot_app_eth_theICCserviceCAN.h"
#include "embot_app_eth_theICCserviceROP.h"
#include "embot_prot_can_motor_polling.h"
#include "embot_prot_can_motor_periodic.h"
#include <string>

namespace {

    using namespace amcmj1::mot;
    namespace mo = embot::prot::can::motor;
    namespace mopo = embot::prot::can::motor::polling;
    namespace mope = embot::prot::can::motor::periodic;
    namespace icc = embot::app::eth::icc;

    // the addresses on the ICC
    constexpr embot::app::msg::Location amcmot {embot::app::msg::BUS::icc1, 1};
    constexpr embot::app::msg::Location gtw {embot::app::msg::BUS::icc1, 0};

    // the values of mot::ControlMode are the ones of the CAN protocol, so that the conversion is a plain cast
    static_assert(embot::core::tointegral(ControlMode::idle)          == embot::core::tointegral(mo::ControlMode::Idle));
    static_assert(embot::core::tointegral(ControlMode::current)       == embot::core::tointegral(mo::ControlMode::Current));
    static_assert(embot::core::tointegral(ControlMode::speedvoltage)  == embot::core::tointegral(mo::ControlMode::SpeedVoltage));
    static_assert(embot::core::tointegral(ControlMode::openloop)      == embot::core::tointegral(mo::ControlMode::OpenLoop));
    static_assert(embot::core::tointegral(ControlMode::hwfault)       == embot::core::tointegral(mo::ControlMode::HWfault));
    static_assert(embot::core::tointegral(ControlMode::notconfigured) == embot::core::tointegral(mo::ControlMode::NotConfigured));

    // constant-initialised: no constructor runs at startup
    struct Data
    {
        amcmj1::motlink::Stats stats {};
        MOTORstate rxstate {};              // filled by FOC, given to motdriver at every STATUS
        bool initted {false};
        embot::core::Time nextping {0};     // in error: when tick() pings amc.mot again
    };

    Data data {};

    // the link goes in error (once): it says why, then it sends nothing until amc.mot answers a ping (tick())
    void toerror(amcmj1::motlink::Error e)
    {
        if(amcmj1::motlink::Error::none != data.stats.error)
        {
            return;
        }
        data.stats.error = e;
        data.stats.errors++;
        data.nextping = embot::core::now() + amcmj1::motlink::pingperiod;
        embot::core::print(std::string("amcmj1::motlink: the ICC w/ amc.mot is in error: ") + amcmj1::motlink::tostring(e) +
                           ". nothing is sent to amc.mot until it answers a ping (one every second)");
    }

    bool linkok()
    {
        return data.initted && (amcmj1::motlink::Error::none == data.stats.error);
    }

    // a frame in the ICC, w/out waiting: if the fifo is full the frame is lost and counted
    bool put(const embot::prot::can::Frame &frame)
    {
        if(false == linkok())
        {
            return false;
        }
        const bool ok {icc::theICCserviceCAN::getInstance().put(icc::ItemCANframe {amcmot, frame}, 0)};
        if(ok) { data.stats.txframes++; } else { data.stats.txlost++; }
        return ok;
    }

    // the flush waits for the ack of the other core at most amcmj1::motlink::flushtimeout. longer: error
    bool flush()
    {
        if(false == linkok())
        {
            return false;
        }
        if(false == icc::theICCserviceCAN::getInstance().flush(amcmj1::motlink::flushtimeout))
        {
            toerror(amcmj1::motlink::Error::flushtimeout);
            return false;
        }
        data.stats.flushes++;
        return true;
    }

    // the parser of theICCserviceCAN. it runs in the thread that calls theICCserviceCAN::parse(), i.e. tGATEWAY in rx()
    bool parser(const icc::ItemCANframe &item)
    {
        data.stats.rxframes++;

        mope::Message_FOC::Info foc {};
        if(mope::Message_FOC::Receiver::parse(foc, item.frame))
        {
            if(amcmot.adr != foc.canaddress) { data.stats.rxunknown++; return false; }
            data.rxstate.current = foc.getCurrent();
            data.rxstate.velocity = foc.getVelocity();
            data.rxstate.position = foc.getPosition();
            return true;
        }

        mope::Message_STATUS::Info status {};
        if(mope::Message_STATUS::Receiver::parse(status, item.frame))
        {
            if(amcmot.adr != status.canaddress) { data.stats.rxunknown++; return false; }
            data.rxstate.controlmode = static_cast<ControlMode>(status.controlmode);
            data.rxstate.pwm = status.getPWM();
            // the fault mask of amc.mot (board::mbd::MotorFaultState, bits 0-7) and its calibration of the quad encoder
            // (board::mbd::QEstate -> bits 9-12). the other bits are set by motdriver
            data.rxstate.faults = (status.motorfaultstate & faults::amcmotmask) | qenctofaults(status.quadencoderstate);
            data.rxstate.counter++;
            data.stats.states++;
            amcmj1::motdriver::onamcmot(data.rxstate);
            return true;
        }

        mope::Message_ADDITIONAL_STATUS::Info additional {};
        if(mope::Message_ADDITIONAL_STATUS::Receiver::parse(additional, item.frame))
        {
            return true;                    // the temperature: not used yet
        }

        data.stats.rxunknown++;
        return false;
    }

    // the rx callback of theICCserviceCAN: it runs in the rx thread of theICCservice, so it only wakes tGATEWAY
    void onrx(void *)
    {
        amcmj1::gateway::signal(amcmj1::gateway::evtICCrx);
    }

} // namespace


namespace amcmj1::motlink {

    const char *tostring(Error e)
    {
        switch(e)
        {
            case Error::none:           return "none";
            case Error::noping:         return "no ack to the ping of the ICC at startup";
            case Error::flushtimeout:   return "a flush was not acked within flushtimeout";
            default:                    return "unknown";
        }
    }

    bool init(bool pinged)
    {
        icc::theICCserviceCAN &s {icc::theICCserviceCAN::getInstance()};
        s.set(icc::theICCservice::modeTX::onflush);
        s.set(parser);
        s.set(embot::core::Callback {onrx, nullptr});
        s.parse();                          // what arrived before
        data.initted = true;
        if(false == pinged)
        {
            toerror(Error::noping);
        }
        return linkok();
    }

    bool ok() { return linkok(); }

    bool tick(embot::core::Time now)
    {
        if((false == data.initted) || (Error::none == data.stats.error) || (now < data.nextping))
        {
            return false;
        }
        data.nextping = now + pingperiod;
        if(false == icc::theICCserviceROP::getInstance().ping(pingtimeout))
        {
            return false;
        }
        embot::core::print(std::string("amcmj1::motlink: the ICC w/ amc.mot works again (it was: ") + tostring(data.stats.error) +
                           "). give pids and setup again");
        data.stats.error = Error::none;
        data.stats.recoveries++;
        icc::theICCserviceCAN::getInstance().parse();      // what arrived meanwhile: old, but it empties the fifo
        return true;
    }
    Error error() { return data.stats.error; }

    bool pids(const MOTORpids &p)
    {
        embot::prot::can::Frame frame {};
        mo::PID pid {};
        bool ok {true};

        pid.load(mo::PIDtype::CURR, p.curkp, p.curki, p.curkd);
        mopo::Message_SET_CURRENT_PID::Sender::form(frame, mopo::Message_SET_CURRENT_PID::Info {pid, mo::MotIndex::one}, amcmot.adr, gtw.adr);
        ok = put(frame) && ok;

        pid.load(mo::PIDtype::VEL, p.velkp, p.velki, p.velkd);
        mopo::Message_SET_VELOCITY_PID::Sender::form(frame, mopo::Message_SET_VELOCITY_PID::Info {pid, mo::MotIndex::one}, amcmot.adr, gtw.adr);
        ok = put(frame) && ok;

        ok = flush() && ok;
        return ok;
    }

    bool setup(const MOTORsetup &s)
    {
        // the limits before the config: w/ them amc.mot is configured (NotConfigured -> Idle) and can start the
        // calibration of the quad encoder that the config may ask. note: the hall setup (offset, swap) is not sent yet
        embot::prot::can::Frame frame {};
        bool ok {true};

        mo::CurrentLimits cl {};
        cl.load(s.nominal, s.peak, s.overload);
        mopo::Message_SET_CURRENT_LIMIT::Sender::form(frame, mopo::Message_SET_CURRENT_LIMIT::Info {cl, mo::MotIndex::one}, amcmot.adr, gtw.adr);
        ok = put(frame) && ok;

        const mo::MotorConfig mc {s.flags, s.rotencres, s.rotindexoff, s.poles, s.entlr};
        mopo::Message_SET_MOTOR_CONFIG::Sender::form(frame, mopo::Message_SET_MOTOR_CONFIG::Info {mc, mo::MotIndex::one}, amcmot.adr, gtw.adr);
        ok = put(frame) && ok;

        ok = flush() && ok;
        return ok;
    }

    bool mode(ControlMode m)
    {
        embot::prot::can::Frame frame {};
        const mopo::Message_SET_CONTROL_MODE::Info info {mo::Converter::toControlMode(embot::core::tointegral(m)), mo::MotIndex::one};
        mopo::Message_SET_CONTROL_MODE::Sender::form(frame, info, amcmot.adr, gtw.adr);
        bool ok {put(frame)};
        ok = flush() && ok;
        return ok;
    }

    bool target(const MOTORtarget &t)
    {
        embot::prot::can::Frame frame {};
        const auto type {mope::Message_TARGETS::Info::toType(mo::Converter::toControlMode(embot::core::tointegral(t.mode)))};
        // target[i] is for the board w/ address i+1: amc.mot (address 1) is target[0]
        mope::Message_TARGETS::Info info {gtw.adr};
        info.set(amcmot.adr - 1, t.value, type);
        mope::Message_TARGETS::Sender::form(frame, info, gtw.adr);
        bool ok {put(frame)};
        ok = flush() && ok;
        return ok;
    }

    void rx()
    {
        icc::theICCserviceCAN::getInstance().parse();
    }

    Stats stats() { return data.stats; }

} // namespace amcmj1::motlink
