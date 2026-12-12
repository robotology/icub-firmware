# amc.gtw ↔ amc.mot: the ICC link

On the amcmj1, the gateway on the CM4 (`amcmj1.appl.gateway`, amc.gtw) commands the motor application on the CM7 (`amcmj1.appl.mot`, amc.mot) over the inter-core communication (ICC). The frames are those of `embot::prot::can::motor`, carried by `embot::app::eth::icc::theICCserviceCAN`. The code is in `src/amcmj1_motlink.h/.cpp`; `src/amcmj1_motdriver.cpp` uses it.

| who | ICC address |
|---|---|
| amc.gtw | `{icc1, 0}` |
| amc.mot | `{icc1, 1}`: it is `target[0]` of `Message_TARGETS` |

## What goes on the link

| direction | message | when |
|---|---|---|
| gtw → mot | `SET_CURRENT_PID`, `SET_VELOCITY_PID` | OPmotorPIDS |
| gtw → mot | `SET_CURRENT_LIMIT`, `SET_MOTOR_CONFIG` | OPmotorSETUP |
| gtw → mot | `SET_CONTROL_MODE` | OPmotorMODE |
| gtw → mot | periodic `TARGETS` | every target |
| mot → gtw | periodic `FOC` then `STATUS` | every tick of amc.mot |

Each transmission is followed by a flush, which waits for the ack of the other core at most `motlink::flushtimeout` (1 s for now). The rx callback of the ICC runs in the rx thread of the ICC and only sends `gateway::evtICCrx` to tGATEWAY, which parses the frames.

## Errors and recovery

The link works only if:

- the ICC ping at startup was acked (`motdriver::init(iccpinged)`);
- every flush is acked within `flushtimeout` (1 s).

Otherwise amc.mot is not running (not started yet, halted by the debugger, reset) or the ICC is stuck, and the link
goes into error, with `motlink::Error::noping` or `motlink::Error::flushtimeout`. Then:

- a single print says why;
- nothing is sent to amc.mot, so a flush never blocks tGATEWAY again;
- pids, setup and every control mode other than idle are refused with `macromotor: no ICC link w/ amc.mot (see IDmotorSTATE.faults bit 15)`;
- `MOTORstate::faults` has bit 15 (`faults::nolink`).

The error is not final. While it lasts, `motlink::tick()` (called by `motdriver::tick()` at every tick of tGATEWAY)
pings amc.mot every `pingperiod` (1 s), waiting at most `pingtimeout` (10 ms). When amc.mot answers:

- the link works again, w/ a print, and bit 15 clears;
- amc.mot may have been reset meanwhile, so the gateway forgets its config: `configured` 0, readiness `unconfigured`,
  control mode idle, and amc.mot gets `SET_CONTROL_MODE` idle;
- the host gives pids and setup again (the macromotor panel: **send all**).

So amc.mot can be started late, stopped at a breakpoint or reset by the debugger w/out a reset of the gateway.
`motlink::stats()` counts `errors` and `recoveries`.

## NOTE: the resolution of the velocity

> **With the default build, a velocity target reaches amc.mot truncated toward zero to a multiple of about 5.49 deg/s. A target of 180 deg/s arrives as 175.78 deg/s, and a target below 5.49 deg/s arrives as 0. The velocity that amc.mot reports back has the same resolution.**

The periodic `Message_TARGETS` (`Message_EMSTO2FOC_DESIRED_CURRENT`) carries each target as an `int16` in the CAN unit of the control mode. For the velocity, that unit is 1 icubdeg/ms = (360/65536) deg/ms ≈ 5.493 deg/s.

| target [deg/s] | received by amc.mot [deg/s] |
|---:|---:|
| 1 | 0 |
| 5 | 0 |
| 6 | 5.49 |
| 90 | 87.89 |
| 180 | 175.78 |
| -180 | -175.78 |

The conversion truncates toward zero (`saturate()` of `dps * dps2vel`). So the error can be almost a whole step (up to 5.49 deg/s, always toward zero), and any target below 5.49 deg/s in magnitude becomes 0: the motor does not move. The range is about ±180000 deg/s, far more than needed. The velocity of the FOC message that amc.mot sends back (`MOTORstate::velocity`) uses the same `int16` unit, so it shows the same 5.49 deg/s steps.

The other modes are fine: current is in mA, open loop in 1/320 of %.

### More resolution: planned, not implemented

For now the link uses only the traditional messages. The messages with more resolution are planned in `PLAN_motor_feedback_messages.md`:

- a velocity target as a `float` with the polling `SET` of ID `TargetVEL`;
- the periodic `MOTION` with position and velocity as `float`;
- a `SET` of ID `Feedback` to choose the periodic messages.

That plan also discusses whether the extra resolution is needed at all, given the reduction of the joint and the resolution of the encoder.
