
/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_app_bldc_MBD_interface_mock.h"


// --------------------------------------------------------------------------------------------------------------------
// - external dependencies
// --------------------------------------------------------------------------------------------------------------------

#include "embot_prot_can_motor_periodic.h"
#include <array>
#include <algorithm>
#include <atomic>
#include <cmath>

#include "embot_hw_motor_bldc_qenc.h"

// --------------------------------------------------------------------------------------------------------------------
// - defines
// --------------------------------------------------------------------------------------------------------------------

#if defined(USE_MOCK)
#define bldcMBDinterfaceMOCK
#endif


#if defined(bldcMBDinterfaceMOCK)

#if !defined(DEFINE_MBD_MEMORY_IN_HERE)
    #define DEFINE_MBD_MEMORY_IN_HERE
#endif

#endif

// --------------------------------------------------------------------------------------------------------------------
// - pimpl: private implementation (see scott meyers: item 22 of effective modern c++, item 31 of effective c++
// --------------------------------------------------------------------------------------------------------------------


// this is the memory of the controller that the MBD code contains inside iterative_motion_controller.cpp
// they are weak: if the generated iterative_motion_controller.cpp is also linked, its definitions are used instead
// (so the mock links w/ or w/out the MBD files)
//#define DEFINE_MBD_MEMORY_IN_HERE

#if defined(DEFINE_MBD_MEMORY_IN_HERE)
#warning the mock defines (weak) the memory of the MBD: iterative_motion_controller_U and iterative_motion_controller_Y
extern "C"
{
  // External inputs (root inport signals with default storage)
  __attribute__((weak)) ExtU_iterative_motion_controller_T iterative_motion_controller_U {};

  // External outputs (root outports fed by signals with default storage)
  __attribute__((weak)) ExtY_iterative_motion_controller_T iterative_motion_controller_Y {};
}
#endif


namespace embot::app::bldc::mbd::interface::mock::emulator {

    // labels. every behaviour of the mock tells where it comes from (grep for them):
    //   [model]       as the model: the file and the function of the generated code (mbd/<board>/..., the same
    //                 supervisor.slx for amcmj1 and amcfoc). tests that talk only w/ IO2 must give the same results
    //                 w/ the mock and w/ the generated code
    //   [emulation]   it replaces what the model computes w/ a real motor (the physics, the sensors, the duration of a
    //                 calibration): simplified on purpose, the numbers are not the ones of the real motor
    //   [prototype]   not in the model yet: what the mock anticipates (a planned change, a new control mode or message)
    //
    // the mock emulates the motor, so that a .mot application w/out the motor (and w/out the generated code) behaves
    // as seen from outside like one w/ a motor: it accepts the configuration and the control modes w/ the same rules,
    // it follows the targets and it sends back plausible feedback (position, velocity, current, pwm).
    //
    // [emulation] the motor, in place of control-foc, control-outer, estimation and the real motor. ticked every dt:
    //   velocity  the velocity follows the target w/ a first order of time constant tau
    //   current   the current is the target (clamped to the peak current); the velocity follows the dynamics of a
    //             motor w/ inertia and viscous friction: acc = (current - ampsperdps * vel) / ampsperdps2
    //   voltage   the velocity follows pwm / 100 * vmax w/ a first order of time constant tau
    //   position  [model] supervisor.cpp (entry in Position) + trajectory_planner.cpp: at the entry it holds the
    //             position; a target (position, velocity) starts a trajectory of duration
    //             T = max(|target - position| / |velocity|, 0.1 s) (velocity 0: it does not move).
    //             [emulation] a minimum jerk profile (the model: a third order filter for the same shape); the motor
    //             follows it w/ vref = dref/dt + (ref - position) / taupos, then as in velocity
    //   others    (idle, not configured, hwfault) the motor coasts: the velocity decays w/ tauidle, no current
    // in velocity and voltage the current is the one the motor needs: ampsperdps * vel + ampsperdps2 * acc. it is
    // clamped to the peak current, and then the motor accelerates only as much as the clamped current allows. so the
    // current rises in the accelerations and it is not zero at constant speed.
    // the position is the integral of the velocity. the pwm is the target in voltage, else vel / vmax * 100.
    // the units are the ones of the targets and of the FOC message: deg, deg/s, A, %.
    //
    // [emulation] the sensors of the emulated motor (see Sensors), the inputs of the FOC in place of the ones of the
    // hw driver (embot::hw::motor::bldc hall and qenc). [model] process_sensors.cpp gives the electrical angle used below:
    //   rotor     its angle is rotorstart + position [deg], measured from the index of the quad encoder. the magnet
    //             is at searchedoffset from the index: electrical angle = (rotor - searchedoffset) * pole_pairs. so
    //             the model w/ rotor_index_offset = searchedoffset estimates the electrical angle right
    //   currents  the phase currents of a FOC w/ Id = 0: Iu = -I sin(e), Iv = -I sin(e - 120), Iw = -I sin(e + 120)
    //   hall      the six sectors of embot::hw::motor::bldc::hall, w/ the sensors at halloffset (electrical): the
    //             status, the electrical angle (the configured hall offset + 60 * sector), the mechanical angle
    //             (60 / pole_pairs per step, counted since the start)
    //   qenc      as embot::hw::motor::bldc::qenc: started by a SET_MOTOR_CONFIG w/ has_quadrature_encoder, the
    //             cumulative angle since the start and the one at the last index crossing (0 before the first),
    //             in steps of 360 / (4 * rotor_encoder_resolution)
    // mock::foc() gives them to the model in place of the inputs of the hw driver, and it does not give any pwm

    // when the feedback (FOC and STATUS messages) is sent
    //
    // [model] supervisor.cpp, supervisor() and SupervisorFSM_TX.cpp, SupervisorFSM_TX(): at every tick the supervisor clears
    // Flags.enable_sending_msg_status and sets it only if an EventTypes_SetTarget has arrived in that tick; then
    // SupervisorFSM_TX fills and sends FOC and STATUS only if the flag is set. it does not look at the configuration
    // nor at the control mode: a target which arrives before the config, or in idle, gives FOC and STATUS anyway.
    //
    // note: marco.accame on 10dec26: in my opinion the way the supervisor emits is wrong. It should emit only after
    // motor config arrives because before we don't know how to measure position
    enum class Emission : uint8_t
    {
        asmodel = 0,    // [model] only in the tick where a target arrived, whatever the config and the control mode
        always = 1      // [prototype] at every tick once the motor is configured, in every control mode (also idle)
    };

    // all the options of the emulator. edit the constexpr object config below
    struct Config
    {
        // the external fault. true: as the model, when it is pressed the motors go to HwFaultCM (and a calibration
        // in progress is aborted); they leave it w/ a request of idle once the fault is released. false: it is not
        // considered at all (e.g. on a bench w/out the fault cable): not by the mock, and the STATUS does not tell it
        // (init() calls IO2::set_usefault(useexternalfault))
        bool useexternalfault {true};

        // when the feedback (FOC and STATUS messages) is sent: see Emission
        Emission emission {Emission::asmodel};

        // the model
        float dt {0.001f};              // [s] the period of tick()
        float vmax {1000.0f};           // [deg/s] the velocity at pwm = 100%, also the max velocity
        float tau {0.050f};             // [s] time constant of the velocity in velocity and voltage modes
        float tauidle {0.200f};         // [s] time constant of the coasting
        float ampsperdps {0.0005f};     // [A / (deg/s)] the current which keeps a velocity (viscous friction)
        float ampsperdps2 {0.00005f};   // [A / (deg/s^2)] the current which gives an acceleration (inertia)
        float temperature {40.0f};      // [C] what the motor tells
        float taupos {0.1f};            // [s] the position loop: vref = dref/dt + (ref - position) / taupos

        // the sensors (see Sensors)
        float rotorstart {37.0f};       // [deg] the angle of the rotor from the index at power on
        float halloffset {0.0f};        // [deg] electrical angle where the hall sensors really are

        // the calibration of the quad encoder (see Calibration). used only w/ qencCalibrationSignal
        float calibrationtime {20.0f};      // [s] how long the Encoder Offset Search or the Encoder Index Homing lasts
        int16_t searchedoffset {27};        // [deg] where the magnet is from the index: what the Encoder Offset Search finds
        bool calibrationfails {false};      // true: the calibration never ends (e.g. no index) and fails at the timeout
        float calibrationtimeout {60.0f};   // [s] then HwFaultCM w/ calibration_done false (the timeout planned in the model)

        constexpr Config() = default;
        constexpr Config(bool uef, Emission em, float d, float vm, float ta, float tai, float a1, float a2, float te,
                         float tp, float rs, float ho, float ct, int16_t so, bool cf, float cto)
            : useexternalfault(uef), emission(em),
              dt(d), vmax(vm), tau(ta), tauidle(tai), ampsperdps(a1), ampsperdps2(a2), temperature(te), taupos(tp),
              rotorstart(rs), halloffset(ho),
              calibrationtime(ct), searchedoffset(so), calibrationfails(cf), calibrationtimeout(cto) {}
    };

    // the configuration in use. dt is 1 ms because embot::app::bldc::mbd::interface::tick() is called every 1 ms
    constexpr Config config
    {
        false,       // useexternalfault
        Emission::asmodel,  // emission
        0.001f,     // dt [s]
        1000.0f,    // vmax [deg/s]
        0.050f,     // tau [s]
        0.200f,     // tauidle [s]
        0.0005f,    // ampsperdps [A / (deg/s)]
        0.00005f,   // ampsperdps2 [A / (deg/s^2)]
        40.0f,      // temperature [C]
        0.1f,       // taupos [s]
        37.0f,      // rotorstart [deg]
        0.0f,       // halloffset [deg electrical]
        20.0f,      // calibrationtime [s]
        27,         // searchedoffset
        false,      // calibrationfails
        60.0f       // calibrationtimeout [s]
    };

    // the calibration of the quad encoder. [model] supervisor.cpp, supervisor_ConfigurationManager(),
    // supervisor_CheckCalibration(), supervisor_Calibration(), supervisor_ComputeOffset(). [emulation] its duration
    // (calibrationtime) and the offset found (searchedoffset). [prototype] the failure at calibrationtimeout (the 60 s
    // timeout planned in the model). emulated only w/ qencCalibrationSignal.
    // at a SET_MOTOR_CONFIG:
    //   - w/out the quad encoder: Flags.calibration_done = true at once
    //   - w/ the quad encoder and rotor_index_offset = -1: the Encoder Offset Search (CalibrationTypes_Full_Calibration).
    //     typically done once per motor: at the end the offset found goes in ConfigurationParameters.motor.externals
    //     .rotor_index_offset and Flags.emit_offset_calibration = true (amc.mot sends it in the DEBUG message), so that
    //     it can be saved and given in the next configs
    //   - w/ the quad encoder and rotor_index_offset >= 0 (e.g. 27): the Encoder Index Homing
    //     (CalibrationTypes_Search_Index): the rotor goes to the encoder index, then the given offset is applied
    // as the model: it depends only on has_quadrature_encoder (use_index is not checked), it is checked one tick after
    // the motor config, and it starts only from idle; meanwhile Flags.control_mode is current (IO2 tells idle outside) and the
    // requests of control mode are ignored; at the end the control mode goes to idle. Flags.calibration_done is false
    // for config.calibrationtime, then true. w/ config.calibrationfails it fails at config.calibrationtimeout:
    // HwFaultCM w/ calibration_done false. the external fault aborts it in the same way.
    struct Calibration
    {
        bool running {false};
        embot::prot::can::motor::board::mbd::QencCalibration kind {embot::prot::can::motor::board::mbd::QencCalibration::none};
        float elapsed {0.0f};           // [s]

        constexpr Calibration() = default;
    };

    // the control modes the model knows. the others (not configured, hwfault, ...) are treated as idle
    enum class Mode : uint8_t { idle = 0, current = 1, velocity = 2, voltage = 3, position = 4 };

    constexpr float clamp(float v, float lo, float hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    struct Motor
    {
        // the targets in the units of the targets: current [A], velocity [deg/s], voltage [%]
        float trgcurrent {0.0f};
        float trgvelocity {0.0f};       // in position mode: the velocity of the trajectory
        float trgvoltage {0.0f};
        float trgposition {0.0f};       // [deg]

        // the trajectory of the position mode
        float planned {0.0f};           // [deg] the target position in use
        float from {0.0f};              // [deg] the reference when it was planned
        float duration {0.0f};          // [s] T (0: it does not move)
        float elapsed {0.0f};           // [s]
        float lastref {0.0f};

        // the peak current [A]: 0 means no limit given yet
        float peak {0.0f};

        // a target arrived in this tick
        bool targetarrived {false};

        // the state
        float position {0.0f};          // [deg]
        float velocity {0.0f};          // [deg/s]
        float current {0.0f};           // [A]
        float pwm {0.0f};               // [%]

        constexpr Motor() = default;

        void settargets(float cur, float vel, float vol, float pos)
        {
            targetarrived = true;
            trgcurrent = cur;
            trgvelocity = vel;
            trgvoltage = vol;
            trgposition = pos;
        }

        // [model] supervisor.cpp, the entry in Position (from supervisor_Idle() and the other states): the setpoint
        // is the rotor angle now, trajectoryVelocity 1
        void hold()
        {
            trgposition = position;
            trgvelocity = 1.0f;
            planned = position;
            from = position;
            duration = 0.1f;
            elapsed = duration;
            lastref = position;
        }

        // [emulation] the reference of the trajectory: minimum jerk from -> planned in duration
        float reference() const
        {
            if(duration <= 0.0f)
            {
                return from;
            }
            const float x {clamp(elapsed / duration, 0.0f, 1.0f)};
            const float s {x * x * x * (10.0f - 15.0f * x + 6.0f * x * x)};
            return from + (planned - from) * s;
        }

        // [model] trajectory_planner.cpp: a new target position gives T = max(|delta| / |velocity|, 0.1 s)
        void plan()
        {
            if(trgposition == planned)
            {
                return;
            }
            from = reference();
            planned = trgposition;
            elapsed = 0.0f;
            const float delta {std::fabs(planned - position)};
            const float speed {std::fabs(trgvelocity)};
            if(speed > 0.0f)
            {
                duration = std::max(delta / speed, 0.1f);
            }
            else
            {
                duration = (delta > 0.0f) ? 0.0f : 0.1f;    // velocity 0: the model gets an infinite T
            }
        }

        void cleartargets()
        {
            trgcurrent = 0.0f;
            trgvelocity = 0.0f;
            trgvoltage = 0.0f;
            trgposition = 0.0f;
        }

        float limited(float amps) const
        {
            return (peak > 0.0f) ? clamp(amps, -peak, peak) : amps;
        }

        // the motor w/ a current: acc = (current - ampsperdps * vel) / ampsperdps2
        void accelerate(float amps, const Config &p)
        {
            current = amps;
            const float acc {(current - p.ampsperdps * velocity) / p.ampsperdps2};
            velocity = clamp(velocity + acc * p.dt, -p.vmax, p.vmax);
        }

        // the velocity follows vref w/ a first order of time constant tau, if the peak current allows it
        void follow(float vref, const Config &p)
        {
            const float acc {(vref - velocity) / p.tau};
            accelerate(limited(p.ampsperdps * velocity + p.ampsperdps2 * acc), p);
        }

        void step(Mode mode, const Config &p)
        {
            const float v0 {velocity};

            switch(mode)
            {
                case Mode::velocity:
                {
                    const float vref {clamp(trgvelocity, -p.vmax, p.vmax)};
                    follow(vref, p);
                    pwm = clamp(100.0f * velocity / p.vmax, -100.0f, 100.0f);
                } break;

                case Mode::current:
                {
                    accelerate(limited(trgcurrent), p);
                    pwm = clamp(100.0f * velocity / p.vmax, -100.0f, 100.0f);
                } break;

                case Mode::voltage:
                {
                    pwm = clamp(trgvoltage, -100.0f, 100.0f);
                    follow(p.vmax * pwm / 100.0f, p);
                } break;

                case Mode::position:
                {
                    plan();
                    elapsed += p.dt;
                    const float ref {reference()};
                    const float dref {(ref - lastref) / p.dt};
                    lastref = ref;
                    follow(clamp(dref + (ref - position) / p.taupos, -p.vmax, p.vmax), p);
                    pwm = clamp(100.0f * velocity / p.vmax, -100.0f, 100.0f);
                } break;

                case Mode::idle:
                default:
                {
                    velocity -= velocity * p.dt / p.tauidle;
                    current = 0.0f;
                    pwm = 0.0f;
                } break;
            }

            position += 0.5f * (v0 + velocity) * p.dt;
        }
    };

    inline float wrap360(float deg)
    {
        float r {std::fmod(deg, 360.0f)};
        return (r < 0.0f) ? (r + 360.0f) : r;
    }

    // [emulation] what the sensors of one motor tell: the inputs of the FOC
    struct Sensors
    {
        float electricalangle {0.0f};   // [deg] from the hall sensors
        float mechanicalangle {0.0f};   // [deg] from the hall sensors
        float iu {0.0f};                // [A]
        float iv {0.0f};
        float iw {0.0f};
        uint8_t hall {0};               // h3h2h1
        float counter {0.0f};           // [deg] quad encoder: since its start
        float indexcounter {0.0f};      // [deg] quad encoder: at the last index crossing

        constexpr Sensors() = default;
    };

    // the encoders of one motor: what they keep between two ticks
    struct Encoders
    {
        bool qencstarted {false};
        float qencstart {0.0f};         // [deg] the angle of the rotor at the start of the quad encoder
        float lastrotor {0.0f};         // [deg] the angle of the rotor at the previous tick
        float indexcounter {0.0f};      // [deg]
        bool hallstarted {false};
        uint8_t hallpolepairs {0};      // the pole pairs used at the previous reading
        float halllaststeps {0.0f};     // the absolute steps of the hall sensors at the previous reading
        float hallsteps {0.0f};         // the steps counted since the start, as the hw driver counts them

        constexpr Encoders() = default;

        // as embot::hw::motor::bldc::qenc::start(): the counters restart from 0
        void startqenc(float rotor)
        {
            qencstarted = true;
            qencstart = rotor;
            lastrotor = rotor;
            indexcounter = 0.0f;
        }

        void stopqenc()
        {
            qencstarted = false;
            indexcounter = 0.0f;
        }

        // the sensors for a motor w/ the rotor at rotor [deg] and a current amps [A]
        Sensors sense(float rotor, float amps, uint8_t polepairs, int16_t resolution, float cfghalloffset, const Config &p)
        {
            Sensors s {};
            const float pp {static_cast<float>((0 == polepairs) ? 1 : polepairs)};
            const float unwrapped {(rotor - static_cast<float>(p.searchedoffset)) * pp};   // [deg] electrical
            const float e {wrap360(unwrapped) * 0.017453292f};

            // the phase currents of a FOC w/ Id = 0
            s.iu = -amps * std::sin(e);
            s.iv = -amps * std::sin(e - 2.094395102f);
            s.iw = -amps * std::sin(e + 2.094395102f);

            // the hall sensors: sector k is centred at k * 60 deg
            constexpr uint8_t statuses[6] {0b100, 0b110, 0b010, 0b011, 0b001, 0b101};
            const float hallunwrapped {unwrapped - p.halloffset + 30.0f};
            const float steps {std::floor(hallunwrapped / 60.0f)};
            const uint8_t sector {static_cast<uint8_t>(static_cast<int>(wrap360(hallunwrapped) / 60.0f) % 6)};
            if((false == hallstarted) || (polepairs != hallpolepairs))
            {
                // the first reading, or new pole pairs (a motor config): the count goes on from here
                hallstarted = true;
                hallpolepairs = polepairs;
            }
            else
            {
                hallsteps += steps - halllaststeps;
            }
            halllaststeps = steps;
            s.hall = statuses[sector];
            s.electricalangle = cfghalloffset + 60.0f * static_cast<float>(sector);
            s.mechanicalangle = hallsteps * 60.0f / pp;

            // the quad encoder: the index is at rotor = k * 360
            if(true == qencstarted)
            {
                const float q {(resolution > 0) ? (360.0f / (4.0f * static_cast<float>(resolution))) : 0.0f};
                auto quantize = [q](float deg) { return (q > 0.0f) ? (q * std::round(deg / q)) : deg; };
                const float k0 {std::floor(lastrotor / 360.0f)};
                const float k1 {std::floor(rotor / 360.0f)};
                if(k1 != k0)
                {
                    // crossed: forward the index at k1 * 360, backward at k0 * 360 (dt is short: one crossing)
                    const float crossing {(k1 > k0) ? (k1 * 360.0f) : (k0 * 360.0f)};
                    indexcounter = quantize(crossing - qencstart);
                }
                lastrotor = rotor;
                s.counter = quantize(rotor - qencstart);
                s.indexcounter = indexcounter;
            }
            return s;
        }
    };

} // namespace embot::app::bldc::mbd::interface::mock::emulator {


namespace embot::app::bldc::mbd::interface::mock {
 
    // note: the number of motors is embot::app::bldc::mbd::interface::maxMOTORs, which is deduced 
    // at compile time from the generated code (1 or 2). the per-motor fields of the generated code 
    // are accessed with fieldref() because they are a plain T when there is only one motor.
    
    constexpr bool validmotor(uint8_t motor)
    {
        return motor < maxMOTORs;
    }
    
    constexpr emulator::Mode tomode(ControlModes cm)
    {
        emulator::Mode m {emulator::Mode::idle};
        switch(cm)
        {
            case ControlModes_Current:  { m = emulator::Mode::current; } break;
            case ControlModes_Velocity: { m = emulator::Mode::velocity; } break;
            case ControlModes_Voltage:  { m = emulator::Mode::voltage; } break;
            case ControlModes_Position: { m = emulator::Mode::position; } break;
            default:                    { m = emulator::Mode::idle; } break;
        }
        return m;
    }

    struct theMBDdata
    {
        embot::app::bldc::mbd::interface::IO2 *io2 {nullptr};

        bool faulted {false};
        bool PIDcurOK[maxMOTORs] {};
        bool PIDvelOK[maxMOTORs] {};
        bool LIMcurOK[maxMOTORs] {};
        bool MOTcfgOK[maxMOTORs] {};
        emulator::Motor motors[maxMOTORs] {};
        emulator::Calibration calibrations[maxMOTORs] {};
        // [model] supervisor.cpp, supervisor_ConfigurationManager(): a motor config is stored at once, its
        // calibration is checked at the next tick
        bool startrequest[maxMOTORs] {};
        MotorConfigurationExternal startcfg[maxMOTORs] {};
        // the sensors: computed at every tick in one of the two buffers, then published w/ active. the FOC (an
        // interrupt, which can preempt the tick but is not preempted by it) reads the published one
        emulator::Encoders encoders[maxMOTORs] {};
        emulator::Sensors sensors[2][maxMOTORs] {};
        std::atomic<uint8_t> active {0};

        float rotor(uint8_t m) const
        {
            return emulator::config.rotorstart + motors[m].position;
        }

        void sense()
        {
            const uint8_t next {static_cast<uint8_t>(1 - active.load(std::memory_order_relaxed))};
            State &state = io2->get_state();
            for(uint8_t m=0; m<maxMOTORs; m++)
            {
                const auto &mc {*state.actcfg[m]};
                sensors[next][m] = encoders[m].sense(rotor(m), motors[m].current, mc.motor.externals.pole_pairs,
                                                     mc.motor.externals.rotor_encoder_resolution,
                                                     mc.motor.hall_sensors_offset, emulator::config);
            }
            active.store(next, std::memory_order_release);
        }
 
        constexpr theMBDdata() = default;
            
        explicit constexpr theMBDdata(embot::app::bldc::mbd::interface::IO2 *i) : io2(i) {}
            
            
        void load(embot::app::bldc::mbd::interface::IO2 *i)
        {
            io2 = i;
        }
        
        void clear()
        {
            // i assume io2 is not nullptr            
            io2->event_clearall();            
            for(auto &m : motors)
            {
                m.cleartargets();
            }
        }
        
        // [model] supervisor.cpp, supervisor_isConfigurationSet() (areLimitsSet): the motor is configured once the current
        // limits have arrived. then it goes from NotConfigured to Idle and a control mode other than idle is accepted
        // (the model does not check the PIDs nor the motor config for that)
        bool configured(uint8_t m) const
        {
            return validmotor(m) && LIMcurOK[m];
        }

        bool calibrating(uint8_t m) const
        {
            return validmotor(m) && calibrations[m].running;
        }

        // the flags of the calibration, written as the supervisor of the model writes them
        Flags & flags(uint8_t m)
        {
            return fieldref(io2->get_output()->Flags_d, m);
        }

        static constexpr bool isidle(ControlModes cm)
        {
            return (ControlModes_Idle == cm) || (ControlModes_NotConfigured == cm);
        }

        // [model] supervisor.cpp, supervisor_ControlModeHandler(): from NotConfigured to Idle once the motor is configured
        void checkconfigured(uint8_t m)
        {
            if(configured(m) && (ControlModes_NotConfigured == io2->get_controlmode(m)))
            {
                io2->set_controlmode(ControlModes_Idle, m);
            }
        }

        // [model] supervisor.cpp, supervisor_Idle(), supervisor_Current(), supervisor_Velocity(),
        // supervisor_Calibration(): a fault brings the motor to HwFaultCM, a calibration in progress is aborted w/
        // calibration_done false. [prototype] the same for the timeout of a calibration
        void tohwfault(uint8_t m)
        {
            if(true == calibrations[m].running)
            {
                Flags &f {flags(m)};
                calibrations[m].running = false;
                f.calibration_done = false;
                f.calibration_type = CalibrationTypes_None;
                f.emit_offset_calibration = false;
            }
            motors[m].cleartargets();
            io2->set_controlmode(ControlModes_HwFaultCM, m);
        }

        void startcalibration(const MotorConfigurationExternal &mcfg, uint8_t m)
        {
            using QC = embot::prot::can::motor::board::mbd::QencCalibration;
            Flags &f {flags(m)};
            f.emit_offset_calibration = false;
            if(0 != mcfg.has_quadrature_encoder)
            {
                const QC kind {(-1 == mcfg.rotor_index_offset) ? QC::offsetSearch : QC::indexHoming};
                // [model] supervisor_CheckCalibration(): it starts only from idle (EnableCalibration only in Idle).
                // else nothing changes: IO2 tells calibration_failed when it does not start (qencstarttimeout)
                if(ControlModes_Idle == io2->get_controlmode(m))
                {
                    f.calibration_done = false;
                    f.calibration_type = (QC::offsetSearch == kind) ? CalibrationTypes_Full_Calibration : CalibrationTypes_Search_Index;
                    calibrations[m].running = true;
                    calibrations[m].kind = kind;
                    calibrations[m].elapsed = 0.0f;
                    motors[m].cleartargets();
                    io2->set_controlmode(ControlModes_Current, m);  // as the supervisor does internally
                }
            }
            else
            {
                calibrations[m].running = false;
                f.calibration_done = true;
                f.calibration_type = CalibrationTypes_None;
            }
        }

        void stepcalibration(uint8_t m)
        {
            using QC = embot::prot::can::motor::board::mbd::QencCalibration;
            if(false == calibrations[m].running)
            {
                return;
            }
            calibrations[m].elapsed += emulator::config.dt;

            if(true == emulator::config.calibrationfails)
            {
                if(calibrations[m].elapsed >= emulator::config.calibrationtimeout)
                {
                    tohwfault(m);       // [prototype] the timeout: the calibration failed
                }
                return;
            }

            if(calibrations[m].elapsed < emulator::config.calibrationtime)
            {
                return;
            }

            Flags &f {flags(m)};
            calibrations[m].running = false;
            f.calibration_type = CalibrationTypes_None;
            f.calibration_done = true;
            if(QC::offsetSearch == calibrations[m].kind)
            {
                // [model] supervisor_Calibration(), supervisor_ComputeOffset(): the Encoder Offset Search found the
                // offset: it is given back, to be saved and used in the next configs. [emulation] its value
                fieldref(io2->get_output()->ConfigurationParameters, m).motor.externals.rotor_index_offset = emulator::config.searchedoffset;
                f.emit_offset_calibration = true;
            }
            motors[m].cleartargets();
            io2->set_controlmode(ControlModes_Idle, m);
        }
        
        // the feedback (FOC and STATUS messages): see emulator::Emission
        bool emit(uint8_t m) const
        {
            if(!validmotor(m))
            {
                return false;
            }
            if constexpr(emulator::Emission::always == emulator::config.emission)
            {
                return configured(m);
            }
            else
            {
                return motors[m].targetarrived;
            }
        }

        void onSetControlMode(ControlModes cm, uint8_t m)
        {
            const ControlModes now {io2->get_controlmode(m)};

            if(ControlModes_HwFaultCM == now)
            {
                // [model] supervisor_ControlModeHandler(): it leaves HwFaultCM only w/ a request of idle and w/out a fault
                if(isidle(cm) && !faulted)
                {
                    motors[m].cleartargets();
                    io2->set_controlmode(configured(m) ? ControlModes_Idle : ControlModes_NotConfigured, m);
                }
                return;
            }

            if(calibrating(m))
            {
                // [model] supervisor_Calibration(): the requests are ignored during the calibration
                return;
            }

            if(isidle(cm))
            {
                motors[m].cleartargets();
                io2->set_controlmode(configured(m) ? ControlModes_Idle : ControlModes_NotConfigured, m);
                return;
            }

            if(!configured(m) || faulted)
            {
                // refused: the control mode stays the one it was
                return;
            }
            // [model] supervisor_Idle() and the other states, supervisor_TargetsManager(): a new control mode starts
            // w/out targets: the receiver must send the ones for it. in position it holds the position it has
            motors[m].cleartargets();
            if(ControlModes_Position == cm)
            {
                motors[m].hold();
            }
            io2->set_controlmode(cm, m);
        } 


        void onSetMotorConfig(const MotorConfigurationExternal &mcfg)
        {
#if defined(STM32HAL_BOARD_AMCFOC_1CM7) || defined(STM32HAL_BOARD_AMCFOC_2CM4) 
            #warning fill in here code you need for testing 
            embot::core::print("onSetMotorConfig() called"); 
#elif defined(STM32HAL_BOARD_AMCMJ1)
            
            // this code is here because i want to test qenc 
            // i would like to start the qenc according to received values
            if(1 == mcfg.has_quadrature_encoder)                
            {
                constexpr embot::hw::motor::bldc::qenc::Mode encmode {
                    8*1024,             // resolution
                    {}                  // onindex
                };     
                embot::hw::motor::bldc::qenc::init(embot::hw::MOTOR::one, {});
                embot::hw::motor::bldc::qenc::start(embot::hw::MOTOR::one, encmode);  
                embot::core::print("embot::hw::motor::bldc::qenc::init() + ::start()");                     
            }
            else
            {
                embot::hw::motor::bldc::qenc::deinit(embot::hw::MOTOR::one); 
                embot::core::print("embot::hw::motor::bldc::qenc::deinit()");                
            }
#endif
        }  
    
        
    };
    
        
    theMBDdata _thembddata {};
        
            
    void init(embot::app::bldc::mbd::interface::IO2 *io2)
    {        
        _thembddata.load(io2);
        _thembddata.clear();
        // the external fault: see Config::useexternalfault
        io2->set_usefault(emulator::config.useexternalfault);
    }
    
    
    void process(const ReceivedEvents &e)
    {
        if(EventTypes_None == e.event_type)
        {
            return;
        }
        
        if(!validmotor(e.motor_id))
        {
            return;
        }
        
        State &state = _thembddata.io2->get_state();
        
        switch(e.event_type)
        {
            case EventTypes_SetLimit:
            {
                state.actcfg[e.motor_id]->thresholds.motorNominalCurrents = e.limits_content.nominal;
                state.actcfg[e.motor_id]->thresholds.motorPeakCurrents = e.limits_content.peak;
                state.actcfg[e.motor_id]->thresholds.motorOverloadCurrents = e.limits_content.overload;
                _thembddata.motors[e.motor_id].peak = e.limits_content.peak;
                _thembddata.LIMcurOK[e.motor_id] = true;
                _thembddata.checkconfigured(e.motor_id);
            } break;
            
            case EventTypes_SetControlMode:
            {
                _thembddata.onSetControlMode(e.control_mode_content, e.motor_id);
            } break;

            case EventTypes_SetMotorConfig:
            {
                state.actcfg[e.motor_id]->motor.externals = e.motor_config_content;
                _thembddata.MOTcfgOK[e.motor_id] = true;
                // [emulation] the emulated quad encoder restarts, as the real one in onSetMotorConfig()
                if(0 != e.motor_config_content.has_quadrature_encoder)
                {
                    _thembddata.encoders[e.motor_id].startqenc(_thembddata.rotor(e.motor_id));
                }
                else
                {
                    _thembddata.encoders[e.motor_id].stopqenc();
                }
                _thembddata.checkconfigured(e.motor_id);
                if constexpr(qencCalibrationSignal)
                {
                    // as the model: the calibration is checked at the next tick (see process_01_input())
                    _thembddata.startrequest[e.motor_id] = true;
                    _thembddata.startcfg[e.motor_id] = e.motor_config_content;
                }
                _thembddata.onSetMotorConfig(e.motor_config_content);
            } break;

            case EventTypes_SetPid:
            {
                if(ControlModes_Current == e.pid_content.type)
                {
                    state.actcfg[e.motor_id]->pids.currentPID = e.pid_content;
                    _thembddata.PIDcurOK[e.motor_id] = true;
                    _thembddata.checkconfigured(e.motor_id);
                }
                else if(ControlModes_Velocity == e.pid_content.type)
                {
                    state.actcfg[e.motor_id]->pids.velocityPID = e.pid_content;
                    _thembddata.PIDvelOK[e.motor_id] = true;
                    _thembddata.checkconfigured(e.motor_id);
                }
            } break;

            case EventTypes_SetTarget:
            {
                // [model] supervisor_SetTarget(), supervisor_TargetsManager(): the target holds the same value in all
                // the units, the model uses the one of the active control mode. it is kept until the next one
                const Targets &t {e.targets_content};
                _thembddata.motors[e.motor_id].settargets(t.current, t.velocity, t.voltage, t.position);
            } break; 

            default: {} break;
        }       
        
    }    
    
    
    void process_01_input()
    {

        // flags 
        // faulted stays inside IO2::input but can be retrieved by _thembddata.io2->get_fault()
        // w/ emulator::config.useexternalfault false it is not considered
        _thembddata.faulted = emulator::config.useexternalfault && _thembddata.io2->get_fault();

        // the targets of the previous tick are not new any more
        for(auto &mot : _thembddata.motors)
        {
            mot.targetarrived = false;
        }

        // the motor configs of the previous tick: now their calibration is checked, as the model does
        if constexpr(qencCalibrationSignal)
        {
            for(uint8_t m=0; m<maxMOTORs; m++)
            {
                if(true == _thembddata.startrequest[m])
                {
                    _thembddata.startrequest[m] = false;
                    _thembddata.startcalibration(_thembddata.startcfg[m], m);
                }
            }
        }
        
        // retrieve the message events
        for(const auto &i : _thembddata.io2->get_input()->EventsList)
        {
            process(i); 
        }

        // [model] the external fault: the configured motors go to HwFaultCM (a calibration in progress is
        // aborted). they leave it w/ a request of idle once the fault is released
        if(true == _thembddata.faulted)
        {
            for(uint8_t m=0; m<maxMOTORs; m++)
            {
                const ControlModes cm {_thembddata.io2->get_controlmode(m)};
                if((ControlModes_NotConfigured != cm) && (ControlModes_HwFaultCM != cm))
                {
                    _thembddata.tohwfault(m);
                }
            }
        }

        // sensor data 
        // they stay inside IO2::input and can be retrieved w/ following code        
        //for(uint8_t m=0; m<maxMOTORs; m++)
        //{
        //    process(fieldref(_thembddata.io2->get_input()->SensorData, m), m);
        //}     
        
    }
    
    void foc(const std::vector<IO2::FOCinput> &i, std::vector<IO2::FOCoutput> &o)
    {
        // [emulation] the inputs of the model are the sensors of the emulated motor
        static_cast<void>(i);   // discarded: w/out a motor the hw driver gives zero currents and still angles
        static_cast<void>(o);   // not modified: no real pwm

        const uint8_t a {_thembddata.active.load(std::memory_order_acquire)};
        for(uint8_t m=0; m<maxMOTORs; m++)
        {
            const emulator::Sensors &s {_thembddata.sensors[a][m]};
            const IO2::FOCinput emulated {s.electricalangle, {s.iu, s.iv, s.iw}, s.mechanicalangle, s.hall, {s.counter, s.indexcounter}};
            _thembddata.io2->set(emulated, m);
        }
    }

    size_t num {0};
    void process_02_activity()
    {
        num++;
        
        // the calibrations go on, the emulated motors move (during a calibration the rotor is emulated still)
        for(uint8_t m=0; m<maxMOTORs; m++)
        {
            if constexpr(qencCalibrationSignal)
            {
                _thembddata.stepcalibration(m);
            }
            const emulator::Mode mode {_thembddata.calibrating(m) ? emulator::Mode::idle : tomode(_thembddata.io2->get_controlmode(m))};
            _thembddata.motors[m].step(mode, emulator::config);
        }

        // what the sensors tell, for the FOC
        _thembddata.sense();
    }
    
    void process_03_output()
    {
        // [model] SupervisorFSM_TX.cpp: which fields go in FOC and STATUS. [emulation] their values.
        // fill up the output status. the values are filled at every tick once the motor is configured, because w/
        // qencCalibrationSignal IO2 may send them also when the mock does not ask (see IO2::get_transmit())
        
        for(uint8_t m=0; m<maxMOTORs; m++)
        {
            auto &flags = fieldref(_thembddata.io2->get_output()->Flags_d, m);

            flags.enable_sending_msg_status = _thembddata.emit(m);

            if(true == _thembddata.configured(m))
            {
                const emulator::Motor &mot {_thembddata.motors[m]};
                
                // i fill what will be used for the CAN messages:
                
                // 1. embot::prot::can::motor::periodic::CMD::FOC 
                
                embot::app::bldc::mbd::interface::IO2::canFOCinfo cfi {};
                cfi.current = mot.current;
                cfi.position = mot.position;
                cfi.velocity = mot.velocity;
                _thembddata.io2->set(cfi, m);    
                 
                
                // 2. embot::prot::can::motor::periodic::CMD::STATUS
                    
                embot::app::bldc::mbd::interface::IO2::canSTATUSinfo csi {};
                               
                csi.controlmode = _thembddata.io2->get_controlmode(m); // - controlmode is maintained  
                csi.quadencoderstate = 0; // no flags: w/ qencCalibrationSignal IO2 adds the calibration from Flags
                csi.pwmfeedback = mot.pwm;
                csi.motorfaultstate = 0; // no flags: the external fault is added by IO2 from get_fault()
                _thembddata.io2->set(csi, m);

                
                // 3. embot::prot::can::motor::periodic::CMD::ADDITIONAL_STATUS
                // - temperature
                fieldref(_thembddata.io2->get_output()->Estimates, m).motor_temperature = emulator::config.temperature;
            }
            
        }
                
    }        
}



// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

