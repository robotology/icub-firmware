# How to put a control in sgact (for the control engineer)

The control engineer works in Simulink blocks, inside one subsystem per mode of `../sgact_panel.toml`. Everything else is made by scripts and stays as it is:

- the protocol with amc.gtw and with the panel;
- the supervisor;
- the gate.

How to build and deploy: `howto.generate.md`. How the model is made: `README.md`.

## Where

```
sgact.slx
 └─ Controller
     ├─ SUP-A                              do not touch (matlab/sgact_sup_a.m)
     ├─ USER CONTROL
     │   ├─ standard modes                 do not touch (the modes in .m: matlab/sgact_mode_<name>.m)
     │   ├─ mode_motor_cubemars_user       yours: free, for trials w/ the motor_cubemars
     │   ├─ mode_spark_dual_motor_actuation  yours: the demo w/ both motors and the sensors
     │   └─ Merge                          do not touch
     └─ SUP-B                              do not touch (the gate)
```

Work **only inside a `mode_<name>` subsystem**.

- The blocks amc.gtw RX / TX and panel RX / TX are links to `sgact_lib.slx`, which `build_sgact_lib` regenerates.
- `build_sgact(true)` rebuilds `sgact.slx` from scratch and **loses the content of every `mode_<name>`**, unless the control is in its own file (next section). That is the recommended way.

## The control in its own file (recommended)

Put the control of a mode in a **subsystem file** `mode_<name>.slx` in the folder `simulink`, which `sgact_setup` puts on the path. The subsystem `mode_<name>` of `sgact.slx` then holds only:

- the Enable;
- the ports `run`, `fb`, `sp`;
- a block `control`, which is a *Subsystem Reference* to that file.

This has three advantages:

- **The work survives a rebuild.** `build_sgact(true)` and `sgact_sync_modes` find the file (`tools/sl_mode_subsystem.m`) and put the Subsystem Reference back.
- **It is a file of its own in git.** It does not get mixed up with the binary `sgact.slx`.
- **`sgact.slx` changes no more** when the control changes.

The file must have:

- inport 1 `run`, of bus `SGACT_RUN`;
- inport 2 `fb`, of bus `SGACT_FB`;
- outport 1 `sp`, of bus `SGACT_SP`.

Inside it, the same content as described below: Bus Selectors, the control, "pack sp".

**To make it the first time**, from the subsystem that already exists:

1. Open `sgact.slx` → `Controller` → `USER CONTROL` → `mode_<name>`.
2. Select everything **except** the Enable and the ports `run`, `fb`, `sp`, then press **Ctrl+G** (create subsystem).
3. In the new subsystem, name the ports: inport 1 `run`, inport 2 `fb`, outport 1 `sp`.
4. Right-click on it → *Subsystem & Model Reference* → *Convert to* → *Subsystem Reference*. Save it as `mode_<name>.slx` in the folder `simulink`.
5. Rename the block `control`, as the generator does.
6. Save `sgact.slx`, then run `sgact_deploy`.

From then on, edit only `mode_<name>.slx`.

- If the mode is renamed in the TOML, rename the file too.
- If the file is missing, the generator makes `mode_<name>` from its starting content, as before.

## The interface of a mode

Inputs: `run` (bus `SGACT_RUN`) and `fb` (bus `SGACT_FB`), each with a Bus Selector. Output: `sp` (bus `SGACT_SP`) through the block "pack sp". The control goes between the Bus Selectors and "pack sp".

**`run`, from SUP-A** (`matlab/sgact_run_default.m`):

| field | meaning |
|---|---|
| `phase` | 1 run, 2 stop. The subsystem is enabled only in these two phases |
| `first` | true at the first step of a phase: take here what you need, e.g. the position where you start |
| `t` | [s] since the start of the phase |
| `trun` | [s] since the start of the mode |
| `p(1:8)` | the parameters, in the order of the TOML, in SI: deg → rad, deg/s → rad/s. Other units as they are |
| `inited` | mask of the devices initialised |
| `mmode` | the control mode of the motor_macro of the mode |

**`fb`, the last state frame of amc.gtw**, every 1 ms (`matlab/sgact_fb_default.m` has the full list):

| fields | unit |
|---|---|
| `motor_cubemars_pos vel current temp` | rad, rad/s, A, °C |
| `sensor_torque_mx my mz` | N·m |
| `motor_macro_pos vel current pwm` | rad, rad/s, A, %, motor side |
| `motor_macro_mode faults configured` | the state of the motor_macro |
| `sensor_position_pos` | rad (a placeholder for now) |
| `fresh`, `trx` | a new frame arrived in this step; the time of the last one [s] |

**`sp`, to "pack sp"** (`matlab/sgact_sp_default.m`):

| field | meaning |
|---|---|
| `valid` | true: there is a MIT for the motor_cubemars |
| `kp kd pos vel torque` | the MIT: `torque_out = kp (pos - p) + kd (vel - v) + torque` [-, -, rad, rad/s, N·m] |
| `mmtarget` | the setpoint of the motor_macro, in the unit of the `controlmode` of the mode: A (current), rad/s (speedvoltage), % (openloop) |
| `done` | in the stop phase: the exit is over. At the next step SUP-A goes to idle, disables the motor_cubemars and idles the motor_macro |

## Rules

1. **Rate:** the whole model runs at `TS` = 1 ms (`matlab/sgact_const.m`), fixed step. A slower part goes behind a Rate Transition inside the subsystem.
2. **States:** the block states of the subsystem are reset at each enable. The persistent variables of a MATLAB Function block are **not**: re-initialise them when `first` is true in the run phase.
3. **No jumps at the start:** read `fb.motor_cubemars_pos` at `first` and start the reference from there.
4. **The stop is the mode's:** in phase 2 give a safe MIT (low `kp`, some `kd`) and `mmtarget = 0`, then `done = true`. Without `done` the mode does not end.
5. **Units:** SI in and out. The panel and the TOML use deg; the conversion is done before `run.p`.
6. **Limits:** stay within those of the mode `motor_cubemars_position`: `kp` up to 25, `kd` up to 3, |`vel`| up to 10 rad/s, |`torque`| up to 3 N·m. amc.gtw clamps the MIT anyway, and counts the clamps in `fb.gw(4)`.
7. **The gate (SUP-B) has the last word:** the MIT leaves only if the motor_cubemars is initialised; `mmtarget` only while the mode runs or stops. A device that the mode does not list in `needs` is not driven.
8. **Code generation:** only blocks and MATLAB Function code that Simulink Coder accepts. No variable-size data, no `disp` / `fprintf`, no file I/O.

## Parameters

Each mode has its section `[modes.<name>]` in `../sgact_panel.toml`. A parameter has a name, a unit, a default, a min and a max. At most 8 parameters per mode.

To add or change a parameter:

1. edit the TOML;
2. run `build_sgact_lib`;
3. use `run.p(k)` in the blocks;
4. run `sgact_deploy`, then restart the panel, because the CRC of the TOML travels in every request.

The panel shows the parameters without any change of its own.

## A new mode made of blocks

1. Add `[modes.<name>]` to the TOML with `impl = "simulink"`, an unused `id`, `needs`, `params`, and `controlmode` if it drives the motor_macro.
2. Run `build_sgact_lib`, then `sgact_sync_modes`. It creates `USER CONTROL/mode_<name>` from the template, which does nothing (valid 0, done 1). It wires the enable and the Merge, and it does not touch the existing subsystems.
3. Fill the subsystem: better, move its content into `mode_<name>.slx` as in "The control in its own file". Save, then `sgact_deploy`.

To rename a mode, first rename its subsystem by hand, then the TOML.

The modes with `impl = "simulink"` run only on the Speedgoat: the daemon on the PC does not run them.

## An example: a MATLAB Function block

A MATLAB Function block keeps a control readable. With the parameters of `spark_dual_motor_actuation`, `p = [pos vel kp kd torque]`, this block goes in 1 s from where the motor_cubemars is to `pos`, then holds it with the MIT of the parameters:

```matlab
function [valid, kp, kd, pos, vel, torque, mmtarget, done] = control(phase, first, t, p, cpos)
    T_APPROACH = 1.0;                                   % [s]
    persistent p0
    if isempty(p0) || (first && phase == 1)
        p0 = cpos;                                      % where the motor is: start from here
    end
    kp = p(3); kd = p(4); torque = p(5); mmtarget = 0;
    if phase == 1
        s = min(t / T_APPROACH, 1);
        a = 0.5 - 0.5 * cos(pi * s);                    % 0 -> 1, zero velocity at both ends
        pos = p0 + (p(1) - p0) * a;
        vel = (t < T_APPROACH) * (p(1) - p0) * 0.5 * pi / T_APPROACH * sin(pi * s);
        valid = true; done = false;
    else                                                % stop: soft hold, then done
        pos = cpos; vel = 0; kp = min(kp, 2); kd = max(kd, 0.3);
        valid = true; done = t >= 0.5;
    end
end
```

Connect its inputs to `run.phase`, `run.first`, `run.t`, `run.p` and `fb.motor_cubemars_pos`, and its outputs to "pack sp".

## Try it

1. Run `tg = sgact_deploy;`. Then, on the PC from `host`, run `py speedgoat\panel\sgact_panel.py --host 10.0.2.150`.
2. In the panel: tick the devices of the mode, then INIT. Choose the mode, set its parameters, then START.
3. Look at the result:
   - in the panel plots;
   - in the Simulink Data Inspector, which has the logged signals (`sp_motor_cubemars_*`: the MIT sent; `sp_motor_macro_target`; `motor_cubemars_pos`; `sensor_torque_*`; `motor_macro_*`);
   - for a signal of your own: right-click on its line, then "Log Selected Signals".
4. Try first with the emulated devices (the CubeMars emulator, amc.mot built as `amcmj1.1cm7-slave.mock`). Then try the real ones, at low gains, with STOP and EXTFAULT at hand.

## Git

- Commit `sgact.slx` and the files `mode_<name>.slx` together with the TOML and the generated `matlab/sgact_spec.m`, `sgact_modes_dispatch.m` and `sgact_modes_info.m`, which must match them.
- `sgact.slx` is binary: only one person at a time edits it.
- `sgact_lib.slx`, `slprj/`, `sgact_sg_rtw/` and `*.slxc` stay out of git.
- The tests (`test_golden`, `test_link`, `test_sgact_step`, `test_parity`) cover the protocol, the supervisor and the modes in `.m`. They do not cover the blocks of a `mode_<name>`: in the tests that mode is a placeholder.
