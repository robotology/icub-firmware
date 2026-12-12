# macromotor: the bench panel of the macromotor (amc.mot) through amc.gtw

`macromotor_panel.py` drives the macromotor of the amcmj1 from a PC, w/ the rpc of TETHER only:

```
macromotor_panel.py  --UDP 6666 (TETHER rpc)-->  amcmj1: amc.gtw (CM4, tGATEWAY)  --ICC-->  amc.mot (CM7)
```

The commands socket (5001) and the rpc socket of the gateway (5002) are not used: they stay to the Speedgoat. amc.gtw
refuses the bench (nak `commands socket in use (Speedgoat)`) while command frames arrive.

| file | what it is |
|---|---|
| `macromotor_panel.py` | the window (tkinter) |
| `motorlink.py` | the link: requests, setpoints, poller. no GUI: the tests use it too (`test/host/test_motorlink.py`) |

## What the board offers (dictionary.amcmj1.h)

| ROP | what it does |
|---|---|
| `run[+ack]<OPmotorPIDS, {curkp, curki, curkd, velkp, velki, velkd}>` | the current and velocity PIDs. only in idle |
| `run[+ack]<OPmotorSETUP, {nominal, peak, overload, flags, poles, entlr, reserved, rotencres, rotindexoff}>` | current limits and motor config. only in idle. w/ the qenc, amc.mot then calibrates it |
| `run[+ack]<OPmotorMODE, mode>` | the control mode: 0x00 idle, 0x06 current, 0x0A speedvoltage, 0x50 openloop |
| `run[+ack]<OPmotorTARGET, {value, mode}>` | a setpoint (A, deg/s or %). the watchdog of amc.gtw wants one every 100 ms |
| `ask<IDmotorSTATE>` | current, velocity, position, pwm, faults, counter, control mode, configured, emulated, gwfault |
| `ask<IDmotorSTATUS>` | setpoints used and rejected, watchdogs, modes accepted and refused |
| `ask<IDmotorPIDS>`, `ask<IDmotorSETUP>` | what amc.gtw gave to amc.mot |
| `ask<IDmotorREPLY>` | the outcome of the last OPmotorPIDS / OPmotorSETUP / OPmotorMODE |
| `ask<IDmotorBENCH>` | the last setpoint of the bench, w/ its seq |

The macromotor belongs to the gateway thread and the operations run in the rpc thread of TETHER. So OPmotorPIDS,
OPmotorSETUP and OPmotorMODE leave a request (`IDmotorREQUEST`) and their ack only means "accepted": it carries the `seq`
of the request. The gateway thread carries it out at once, w/ the same rules of the rpc socket 5002, and writes the outcome
in `IDmotorREPLY`. The link waits for `IDmotorREPLY.seq` to be that `seq`, and shows the reason if it was refused, e.g.
`macromotor: qenc calibration in progress`. A second request while the first one is pending gets a nak `busy`.

By hand, w/ `embot-tether rpc --ip 10.0.1.99` (from `host/tether`):

```
run[+ack]<OPmotorSETUP, {nominal=1, peak=2, overload=3, flags=1, poles=7, entlr=0, reserved=0, rotencres=4096, rotindexoff=27}>
ask<IDmotorREPLY>
run[+ack]<OPmotorPIDS, {curkp=8, curki=2, curkd=0, velkp=0.5, velki=0.1, velkd=0}>
run[+ack]<OPmotorMODE, 10>; run<OPmotorTARGET, {value=90, mode=10}>
```

By hand the setpoints do not keep up with the watchdog (100 ms): the macromotor goes back to idle at once. The panel
sends them at 50 Hz.

## The window

- **Top:** the link, the readiness of the macromotor (unconfigured, calibrating w/ the calibration in progress and its
  time, ready, failed), STOP.
- **Configuration:** current limits and motor config, the two PIDs. Each has send and read; read compares
  `IDmotorSETUP` / `IDmotorPIDS` w/ the fields (equal / different). The defaults are `[devices.motor_macro.config]` of
  `host/speedgoat/sgact_panel.toml` (`--spec` for another file, `load` to read it again): the same config that the
  Speedgoat gives at its init.
- **Control:**
  - **START** sends the control mode chosen and then the setpoints at 50 Hz, w/ the value of the field or of the
    slider. The value can change while it runs. It is enabled when the macromotor is ready.
  - **STOP → idle** stops the setpoints and sends idle.
  - The mode and the setpoints go together because a control mode other than idle w/out setpoints goes back to idle
    after 100 ms: if the panel dies, the motor stops.
  - **send OPmotorMODE** sends the mode alone, e.g. to see why it is refused.
- **Feedback:** `IDmotorSTATE` at 50 Hz, w/ the bits of `faults`: 4 overcurrent and 7 extfault from amc.mot; 8 stale,
  9 not calibrated, 10-11 the calibration in progress, 12 calibration failed, 13 calibration timeout, 14 notready and
  15 nolink from amc.gtw. Also `IDmotorSTATUS`.
- **Plots** of the last 10 s: velocity and setpoint, position, current and pwm.
- **Log:** the requests and their outcome.

If amc.mot stops (debugger, reset), bit 15 `nolink` lights up and the requests are refused. amc.gtw pings amc.mot every
second: when it answers, the bit clears and the readiness goes back to unconfigured. Press **send all** again.

If another client writes setpoints (`IDmotorBENCH.seq` grows more than the writes of the panel), the panel stops its own
and warns.

## Run it

Python 3.11 or later w/ tkinter (see `host/README.md`), from this folder:

```
py macromotor_panel.py --board 10.0.1.99                                      # Windows, the board
python3 macromotor_panel.py --board 127.0.0.1 --board-port 16666              # tether_pcgateway (test/host): emulated motor
```

Options: `--spec` the TOML of the defaults, `--target-hz` the rate of the setpoints (20 to 200, default 50),
`--poll-hz` the rate of `IDmotorSTATE` (default 50).

With amc.mot built as `amcmj1.1cm7-slave.mock`, the motor is the emulated one of the MBD mock: w/ the qenc in the
motor config, the calibration lasts about 20 s and the readiness shows it. With `tether_pcgateway` amc.gtw plays amc.mot
itself (`AMCMJ1_MOTDRIVER_EMULATED=1`): no calibration, ready at once.

## Units and resolution

Current A, velocity deg/s, position deg, pwm and openloop %. Between amc.gtw and amc.mot the velocity travels as an
int16 in icubdeg/ms: the setpoint and the feedback are truncated toward zero to multiples of about 5.49 deg/s (see
`doc/AMCMOT_ICC_LINK.md`).
