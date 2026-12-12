// the link of the gateway (CM4) w/ amc.mot (CM7) over the ICC: the CAN frames of embot::prot::can::motor, carried by
// embot::app::eth::icc::theICCserviceCAN. it is used only by the gateway thread (tGATEWAY), so it needs no protection.
//
// tx: each function forms the frames (Sender::form()), puts them in the ICC w/out waiting (a full fifo loses the frame,
//     counted in Stats::txlost) and flushes them, waiting for the ack of the other core at most flushtimeout.
// rx: the rx callback of the ICC runs in the rx thread of theICCservice: it only sends gateway::evtICCrx to tGATEWAY,
//     which calls rx(). rx() parses all the frames received: FOC and STATUS of amc.mot (Receiver::parse()) become a
//     MOTORstate that goes to motdriver::onamcmot() at every STATUS (amc.mot sends FOC then STATUS in the same tick).
//
// errors: the link works if the ping of the ICC at startup was acked (init(true)) and if every flush is acked within
// flushtimeout. else amc.mot is not running (not started yet, halted by the debugger, reset) or the ICC is stuck: the link
// goes in error, it says why w/ a print, and it sends nothing (a flush never keeps tGATEWAY again).
// recovery: in error, tick() pings amc.mot every pingperiod, waiting at most pingtimeout. at its ack the link works again,
// w/ a print, and tick() returns true: amc.mot may have been reset, so the caller (motdriver) forgets the config and the
// host must give pids and setup again. so amc.mot can be stopped, reset or debugged at will: no reset of the gateway.
//
// the addresses on the ICC: the gateway is 0, amc.mot is 1 (the target of amc.mot is target[0] of Message_TARGETS).
//
// NOTE on the resolution of the velocity (see doc/AMCMOT_ICC_LINK.md)
// the periodic Message_TARGETS carries the target as an int16 in the CAN units of the mode. for the velocity the unit is
// 1 icubdeg/ms = 360/65536 deg/ms ~ 5.49 deg/s: a target of 180 deg/s arrives to amc.mot as 175.78 deg/s, and every
// target is truncated toward zero to a multiple of 5.49 deg/s (below 5.49 deg/s it is 0). the same holds for the velocity in the FOC message that amc.mot sends
// back (MOTORstate::velocity). the messages w/ more resolution (SET of ID TargetVEL, periodic MOTION) are planned in
// PLAN_motor_feedback_messages.md: for now the link uses only the traditional messages.

#pragma once

#include "amcmj1_motdriver.h"
#include <cstdint>

#include "embot_core.h"

namespace amcmj1::motlink {

    // the longest wait of a flush for the ack of amc.mot
    constexpr embot::core::relTime flushtimeout {1 * embot::core::time1second};

    // in error: a ping to amc.mot every pingperiod, each waiting at most pingtimeout (it keeps tGATEWAY so long, once per
    // pingperiod, only while the link is in error)
    constexpr embot::core::relTime pingperiod {1 * embot::core::time1second};
    constexpr embot::core::relTime pingtimeout {10 * embot::core::time1millisec};

    // the error of the link
    enum class Error : uint8_t { none = 0, noping = 1, flushtimeout = 2 };
    const char *tostring(Error e);

    // call it after theICCservice, theICCserviceCAN and theICCserviceROP are initialised, w/ the result of the ping of the
    // ICC at startup. it sets the parser and the rx callback of theICCserviceCAN, and the mode of tx (onflush). false if
    // pinged is false: then the link starts in error (Error::noping) and tick() tries again
    bool init(bool pinged);

    // true if the link works
    bool ok();
    // the cause of the error while the link does not work, else Error::none
    Error error();

    // call it at every tick of the gateway thread. in error, every pingperiod: a ping to amc.mot. true when the link works
    // again (once, at its recovery): amc.mot may have been reset and must be configured again
    bool tick(embot::core::Time now);

    // tx: the pids as SET_CURRENT_PID + SET_VELOCITY_PID, the setup as SET_CURRENT_LIMIT + SET_MOTOR_CONFIG, the control
    // mode as SET_CONTROL_MODE, the target as the periodic Message_TARGETS. false if a frame could not be put in the ICC
    // or if amc.mot did not ack the flush within flushtimeout (-> Error::flushtimeout), or if the link is in error
    bool pids(const amcmj1::mot::MOTORpids &p);
    bool setup(const amcmj1::mot::MOTORsetup &s);
    bool mode(amcmj1::mot::ControlMode m);
    bool target(const amcmj1::mot::MOTORtarget &t);

    // rx: call it on gateway::evtICCrx (and, to be safe, at every tick). it parses all the frames received
    void rx();

    // the counters of the link
    struct Stats
    {
        uint32_t txframes {0};          // frames put in the ICC
        uint32_t txlost {0};            // frames that the ICC did not take (fifo full)
        uint32_t rxframes {0};          // frames parsed
        uint32_t rxunknown {0};         // frames that are not FOC / STATUS / ADDITIONAL_STATUS of amc.mot
        uint32_t states {0};            // states given to motdriver::onamcmot()
        uint32_t flushes {0};           // flushes acked by amc.mot
        uint32_t errors {0};            // times the link went in error
        uint32_t recoveries {0};        // times it worked again, after a ping
        Error error {Error::none};      // the cause of the error in progress

        constexpr Stats() = default;
    };
    Stats stats();

} // namespace amcmj1::motlink
