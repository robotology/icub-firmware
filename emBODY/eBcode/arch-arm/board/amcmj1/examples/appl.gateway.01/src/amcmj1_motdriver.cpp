#include "amcmj1_motdriver.h"
#include "amcmj1_motlink.h"

#include <cmath>

// 0: the state comes from amc.mot over the ICC (onamcmot()). 1: the gateway plays amc.mot: the control mode is applied
// at once and a simple model gives current, velocity, position and pwm (the host tests, or w/out amc.mot). the messages go
// to the ICC in both cases
#if !defined(AMCMJ1_MOTDRIVER_EMULATED)
#define AMCMJ1_MOTDRIVER_EMULATED 0
#endif

namespace {

    using namespace amcmj1::mot;

    // constant-initialised: no constructor runs at startup
    struct Data
    {
        MOTORpids pids {};
        MOTORsetup setup {};
        MOTORtarget target {};              // the last one used
        MOTORstate state {};
        MOTORstatus status {};
        ControlMode mode {ControlMode::idle};   // the control mode given to amc.mot
        uint8_t configured {0};
        bool hastarget {false};             // a setpoint arrived after the last change of control mode
        embot::core::Time lasttarget {0};   // for the watchdog
        embot::core::Time lastmodel {0};    // for the emulation
        embot::core::Time lastsent {0};     // the last target sent to amc.mot (by target() or keepalive())
        embot::core::Time laststate {0};    // the last state from amc.mot
        bool hasstate {false};              // a state from amc.mot arrived at least once
        bool stale {false};                 // no state from amc.mot for mot::stalestate
        embot::core::Time qencstart {0};    // when the setup w/ the quad encoder was sent
        bool qencseen {false};              // since then a state of amc.mot has shown the calibration (requested or running)
        bool qenctimeout {false};           // the calibration lasted more than mot::qenctimeout (until the next setup)
        amcmj1::motdriver::Readiness readiness {amcmj1::motdriver::Readiness::unconfigured};
    };

    Data data {};

    bool finite(const MOTORpids &p)
    {
        return std::isfinite(p.curkp) && std::isfinite(p.curki) && std::isfinite(p.curkd) &&
               std::isfinite(p.velkp) && std::isfinite(p.velki) && std::isfinite(p.velkd);
    }

    bool valid(const MOTORsetup &s)
    {
        return std::isfinite(s.nominal) && std::isfinite(s.peak) && std::isfinite(s.overload) &&
               (s.nominal >= 0.0f) && (s.peak >= s.nominal) && (s.overload >= 0.0f) && (s.poles > 0);
    }

    constexpr float clamp(float x, float lo, float hi) { return (x < lo) ? lo : ((x > hi) ? hi : x); }

    // w/out the emulation the commands go to amc.mot: they need the ICC
    bool linkdown()
    {
#if AMCMJ1_MOTDRIVER_EMULATED
        return false;
#else
        return false == amcmj1::motlink::ok();
#endif
    }


    // ---- the messages to amc.mot, over the ICC (amcmj1_motlink.h)

    void toamcmotpids(const MOTORpids &p) { amcmj1::motlink::pids(p); }
    void toamcmotsetup(const MOTORsetup &s) { amcmj1::motlink::setup(s); }
    void toamcmotmode(ControlMode m) { amcmj1::motlink::mode(m); }
    void toamcmottarget(const MOTORtarget &t) { amcmj1::motlink::target(t); }


    // ---- the emulation of amc.mot: first order responses, w/ the time constant tau. not a motor: just something that moves

#if AMCMJ1_MOTDRIVER_EMULATED
    constexpr float tau {0.05f};            // s
    constexpr float degpersecperA {200.0f}; // current mode: the velocity it reaches w/ 1 A
    constexpr float degpersecperpwm {10.0f};// openloop: the velocity it reaches w/ 1 %
    constexpr float degpersecperpwmv {0.1f};// speedvoltage: the pwm it shows for 1 deg/s
    constexpr float apercentpwm {0.02f};    // the current it shows for 1 % of pwm

    void model(embot::core::Time now)
    {
        MOTORstate &s {data.state};
        float dt {static_cast<float>(now - data.lastmodel) / 1.0e6f};
        data.lastmodel = now;
        dt = clamp(dt, 0.0f, 0.02f);
        const float k {clamp(dt / tau, 0.0f, 1.0f)};
        const float sp {data.hastarget ? data.target.value : 0.0f};
        float vref {0.0f};
        switch(data.mode)
        {
            case ControlMode::current:      { s.current = sp; vref = degpersecperA * sp; s.pwm = clamp(sp / apercentpwm, -100.0f, 100.0f); } break;
            case ControlMode::speedvoltage: { vref = sp; s.pwm = clamp(degpersecperpwmv * s.velocity, -100.0f, 100.0f); s.current = apercentpwm * s.pwm; } break;
            case ControlMode::openloop:     { s.pwm = sp; vref = degpersecperpwm * sp; s.current = apercentpwm * s.pwm; } break;
            default:                        { s.pwm = 0.0f; s.current = 0.0f; } break;
        }
        s.velocity += k * (vref - s.velocity);
        s.position += s.velocity * dt;
        s.controlmode = data.mode;
        s.configured = data.configured;
        s.emulated = 1;
        s.counter++;
    }
#endif

} // namespace


namespace amcmj1::motdriver {

    const char *why(Result r)
    {
        switch(r)
        {
            case Result::ok:            return "ok";
            case Result::notidle:       return "macromotor not idle";
            case Result::notconfigured: return "macromotor: pids and setup first";
            case Result::badvalue:      return "macromotor: value not valid";
            case Result::fault:         return "macromotor: external fault";
            case Result::calibrating:   return "macromotor: qenc calibration in progress";
            case Result::calibrationfailed: return "macromotor: qenc calibration failed, send the setup again";
            case Result::nolink:        return "macromotor: no ICC link w/ amc.mot (see IDmotorSTATE.faults bit 15)";
            default:                    return "macromotor: failed";
        }
    }

    const char *tostring(Readiness r)
    {
        switch(r)
        {
            case Readiness::unconfigured:   return "unconfigured";
            case Readiness::calibrating:    return "calibrating";
            case Readiness::ready:          return "ready";
            case Readiness::failed:         return "failed";
            default:                        return "unknown";
        }
    }

    bool init(bool iccpinged)
    {
        return amcmj1::motlink::init(iccpinged);
    }

    Readiness readiness() { return data.readiness; }

    Result setpids(const MOTORpids &pids)
    {
        if(linkdown())
        {
            data.status.refused++;
            return Result::nolink;
        }
        if(ControlMode::idle != data.mode)
        {
            data.status.refused++;
            return Result::notidle;
        }
        if(false == finite(pids))
        {
            data.status.refused++;
            return Result::badvalue;
        }
        data.pids = pids;
        data.configured |= configuredPIDS;
        data.state.configured = data.configured;
        if((Readiness::unconfigured == data.readiness) && (configuredALL == (data.configured & configuredALL)))
        {
            data.readiness = Readiness::ready;  // the setup came first, w/out the quad encoder
        }
        toamcmotpids(pids);
        return Result::ok;
    }

    Result setsetup(const MOTORsetup &setup)
    {
        if(linkdown())
        {
            data.status.refused++;
            return Result::nolink;
        }
        if(ControlMode::idle != data.mode)
        {
            data.status.refused++;
            return Result::notidle;
        }
        if(Readiness::calibrating == data.readiness)
        {
            data.status.refused++;
            return Result::calibrating;     // amc.mot would not restart it: wait for its end
        }
        if(false == valid(setup))
        {
            data.status.refused++;
            return Result::badvalue;
        }
        data.setup = setup;
        data.configured |= configuredSETUP;
        data.state.configured = data.configured;
        // w/ the quad encoder amc.mot calibrates it (the model looks only at has_quadrature_encoder): the gateway
        // follows it and refuses the control modes other than idle until it ends well
        data.qencstart = embot::core::now();
        data.qencseen = false;
        data.qenctimeout = false;
#if AMCMJ1_MOTDRIVER_EMULATED
        // the emulation has no calibration: the quad encoder is ready at once
        data.readiness = (configuredALL == (data.configured & configuredALL)) ? Readiness::ready : Readiness::unconfigured;
#else
        if(0 != (setup.flags & flags::hasQE))
        {
            data.readiness = Readiness::calibrating;
        }
        else
        {
            data.readiness = (configuredALL == (data.configured & configuredALL)) ? Readiness::ready : Readiness::unconfigured;
        }
#endif
        toamcmotsetup(setup);
        return Result::ok;
    }

    Result setmode(ControlMode mode, embot::core::Time now)
    {
        if(false == askable(mode))
        {
            data.status.refused++;
            return Result::badvalue;
        }
        if(ControlMode::idle != mode)
        {
            if(linkdown())
            {
                data.status.refused++;
                return Result::nolink;
            }
            switch(data.readiness)
            {
                case Readiness::ready:          break;
                case Readiness::calibrating:    { data.status.refused++; return Result::calibrating; }
                case Readiness::failed:         { data.status.refused++; return Result::calibrationfailed; }
                default:                        { data.status.refused++; return Result::notconfigured; }
            }
            if(0 != (data.state.faults & faults::externalfault))
            {
                data.status.refused++;
                return Result::fault;
            }
        }
        data.mode = mode;
        data.hastarget = false;             // the setpoints of the previous mode are not valid any more
        data.lasttarget = now;              // the watchdog starts now
        data.status.modes++;
        toamcmotmode(mode);
#if AMCMJ1_MOTDRIVER_EMULATED
        data.state.controlmode = mode;
#endif
        return Result::ok;
    }

    Target target(const MOTORtarget &t, embot::core::Time now)
    {
        if(ControlMode::idle == data.mode)
        {
            return Target::idle;
        }
        if((t.mode != data.mode) || (false == std::isfinite(t.value)))
        {
            data.status.rejected++;
            return Target::wrongmode;
        }
        MOTORtarget use {t};
        if(ControlMode::openloop == use.mode)
        {
            use.value = clamp(use.value, -100.0f, 100.0f);
        }
        else if((ControlMode::current == use.mode) && (data.setup.peak > 0.0f))
        {
            use.value = clamp(use.value, -data.setup.peak, data.setup.peak);
        }
        data.target = use;
        data.hastarget = true;
        data.lasttarget = now;
        data.lastsent = now;
        data.status.targets++;
        toamcmottarget(use);
#if AMCMJ1_MOTDRIVER_EMULATED
        model(now);
#endif
        return Target::used;
    }

    void tick(embot::core::Time now)
    {
#if !AMCMJ1_MOTDRIVER_EMULATED
        // the link w/ amc.mot works again after an error: amc.mot may have been reset (e.g. by the debugger), so its config
        // is unknown. the gateway forgets it: unconfigured and idle, and amc.mot gets idle. the host gives pids and setup again
        if(true == amcmj1::motlink::tick(now))
        {
            data.configured = 0;
            data.state.configured = 0;
            data.readiness = Readiness::unconfigured;
            data.mode = ControlMode::idle;
            data.hastarget = false;
            data.hasstate = false;
            data.qencseen = false;
            data.qenctimeout = false;
            toamcmotmode(ControlMode::idle);
        }
#endif
        if((ControlMode::idle != data.mode) && ((now - data.lasttarget) > mot::watchdog))
        {
            data.status.watchdogs++;
            setmode(ControlMode::idle, now);
        }
#if !AMCMJ1_MOTDRIVER_EMULATED
        data.stale = (false == data.hasstate) || ((now - data.laststate) > mot::stalestate);

        // the calibration of the quad encoder. amc.mot tells it from the motor config on (not calibrated, and the
        // calibration requested or running). it ends well w/ a state that tells calibrated, made after the setup: one
        // after the calibration was seen, or one that arrived mot::qencsettle after the setup. it fails when amc.mot
        // tells calibration failed (also: invalid offset, abort by a fault, its own timeout) or after mot::qenctimeout
        if(Readiness::calibrating == data.readiness)
        {
            const uint32_t f {data.state.faults};
            const bool fresh {data.hasstate && (data.laststate > data.qencstart)};
            if(fresh && (0 != (f & (faults::notcalibrated | faults::calibrationmask))))
            {
                data.qencseen = true;
            }
            const bool trusted {fresh && (data.qencseen || ((data.laststate - data.qencstart) > mot::qencsettle))};
            if(trusted && (0 != (f & faults::calibrationfailed)))
            {
                data.readiness = Readiness::failed;
            }
            else if(trusted && (0 == (f & (faults::notcalibrated | faults::calibrationmask))))
            {
                data.readiness = (configuredALL == (data.configured & configuredALL)) ? Readiness::ready : Readiness::unconfigured;
            }
            else if((now - data.qencstart) > mot::qenctimeout)
            {
                data.readiness = Readiness::failed;
                data.qenctimeout = true;
            }
        }
#endif
#if AMCMJ1_MOTDRIVER_EMULATED
        if((now - data.lastmodel) > (5 * embot::core::time1millisec))
        {
            model(now);                     // no setpoints: the model goes on at the rate of the tick
        }
#endif
    }

    void keepalive(embot::core::Time now)
    {
        if(configuredALL != (data.configured & configuredALL))
        {
            return;                         // before the config amc.mot does not know how to measure: no target
        }
        if((now - data.lastsent) < mot::keepalive)
        {
            return;                         // a target went to amc.mot not long ago
        }
        MOTORtarget t {0.0f, data.mode, 0};
        if((ControlMode::idle != data.mode) && (true == data.hastarget))
        {
            t = data.target;                // the last setpoint used: the same, again
        }
        data.lastsent = now;
        toamcmottarget(t);
    }

    void onamcmot(const MOTORstate &state)
    {
#if !AMCMJ1_MOTDRIVER_EMULATED
        data.laststate = embot::core::now();
        data.hasstate = true;
        data.stale = false;
        data.state = state;
        data.state.configured = data.configured;
        data.state.emulated = 0;
        if(ControlMode::hwfault == state.controlmode)
        {
            data.mode = ControlMode::idle;  // amc.mot left the mode: a new one must be asked
        }
#else
        (void)state;
#endif
    }

    MOTORstate state()
    {
        MOTORstate s {data.state};
        if(true == data.stale)
        {
            s.faults |= faults::stalestate;
        }
        if(true == data.qenctimeout)
        {
            s.faults |= faults::calibrationtimeout;
        }
        if(Readiness::ready != data.readiness)
        {
            s.faults |= faults::notready;
        }
        if(linkdown())
        {
            s.faults |= faults::nolink;
        }
        return s;
    }
    MOTORpids pids() { return data.pids; }
    MOTORsetup setup() { return data.setup; }
    MOTORtarget lasttarget() { return data.target; }
    MOTORstatus status() { return data.status; }

} // namespace amcmj1::motdriver
