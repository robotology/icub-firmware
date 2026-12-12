# host: the PC side of amcmj1.appl.gateway.01

Only the commands: [quick.startup.md](quick.startup.md). The services of embot (TETHER, theLogger, theLEDmanager) and
where to start: `embot/svc/README.md`.

```
host/
├── shared/       the codecs of the links and the reader of sgact_panel.toml, imported by the tools below
├── tether/       dictionary.toml of amc.gtw, for embot-tether (embot/svc/host/tether): rpc 6666, stream 7777
├── macromotor/   macromotor_panel.py: the bench of the macromotor (amc.mot) w/ TETHER rpc only
├── emul/         emulators of the devices on the CAN of the amcmj1 (Vector interface)            -> Windows
│   ├── cubemars/     CubeMars AK70-9: emulator, viewer, bench panel (TETHER rpc, or a CAN master)
│   └── paxini/       PaXini PX3Q: emulator, panel (TETHER rpc, or a CAN master or listener)
└── speedgoat/    sgact, the Speedgoat actuator                                                  -> Windows + Speedgoat
    ├── sgact_panel.toml   devices, config of the motor_macro, modes, parameters, plots: one file for the three below
    ├── panel/        sgact_panel.py: the window that drives sgact
    ├── emul/         the PC that plays the Speedgoat: sgact_daemon.py (for the panel), speedgoat_emulator.py (streamer)
    └── simulink/     sgact on the Speedgoat: MATLAB / Simulink R2026b project
```

Who talks to whom:

```
  sgact_panel.py --CTL 6000-->   sgact (the Speedgoat, or sgact_daemon.py)  --commands 5001-->  amc.gtw (CM4)  --CAN-->  motor_cubemars, sensor_torque
                 <--STATUS 6001--                                           --rpc 5002------->         |       --ICC-->  amc.mot (CM7) -> motor_macro
                                                                            <--state 5003-----         |       --SPI-->  sensor_position
  embot-tether   --rpc 6666 / stream 7777 (diagnostics, any time)------------------------------------->
  cubemars_panel.py --rpc 6666 (bench: OPcubeENABLE, OPcubeSERVO, OPcubeMIT ...)----------------------->
  px3q_panel.py     --rpc 6666 (OPpaxENABLE, OPpaxINIT, IDpaxSTATUS, IDpaxTORQUE)-------------------------->
  macromotor_panel.py --rpc 6666 (OPmotorSETUP, OPmotorPIDS, OPmotorMODE, OPmotorTARGET, IDmotorSTATE)------>
```

The bench panels (CubeMars, PX3Q, macromotor) use only the rpc of TETHER: the commands socket 5001 belongs to the Speedgoat,
and amc.gtw refuses the setpoints of the bench of the CubeMars (OPcubeMIT, OPcubeSERVO) and the bench of the macromotor
(OPmotorPIDS, OPmotorSETUP, OPmotorMODE, OPmotorTARGET) while command frames arrive.

The codec of the ROP protocol (v6), `ropcodec.py`, and the client of TETHER for programs, `tetherclient.py`, are not here:
they are in `embot/svc/host/tether` w/ `tether.py`, the host of the service. `amc_gtw.py` (ROP v6 frames of the Speedgoat
link) imports `ropcodec.py` from there, `emul/cubemars/cubelink.py` and `emul/paxini/paxlink.py` import `tetherclient.py`
(or both from the venv, after
`pip install -e embot/svc/host/tether`).

| file in `shared/` | what it is | used by |
|---|---|---|
| `amc_gtw.py` | the frames of amc.gtw: commands (MIT, target of the motor_macro), rpc (with argument), state (w/ the position sensor) | sgact_daemon.py, speedgoat_emulator.py, the tests, make_golden.py |
| `sgctl.py` | the link panel <-> sgact, version 4: CTL (100 bytes, flags bit 0 EXTFAULT), STATUS (104 bytes), the Client of the panel | sgact_panel.py, sgact_daemon.py, the tests, make_golden.py |
| `sgact_spec.py` | the reader of `speedgoat/sgact_panel.toml` | sgact_panel.py, sgact_daemon.py, speedgoat_emulator.py (`--mm`), gen_sgact_spec.py |

Install (once): Python 3.11 or later, then from this folder:
- Windows 11: `py -m pip install -r requirements.txt` (the tools here run w/ `py`; tkinter comes with the Python of
  python.org). The emulators on the Vector CAN run on Windows only.
- Ubuntu 24.04 / 26.04: in a venv (Ubuntu allows `pip install` only there), e.g. the one of the host tools:
  `source ~/venvs/icub-firmware/bin/activate`, then `pip install -r requirements.txt`; tkinter: `sudo apt install python3-tk`.

Typical session (board 10.0.1.99, emulators on the Vector wired to the CAN of the board), from this folder:
1. Windows: `py emul\cubemars\cubemars_emulator.py ...` and `py emul\paxini\px3q_emulator.py ...` (see the README of each folder)
2. power the board
3. the Speedgoat runs sgact (`speedgoat/simulink/README.md`), or the PC plays it: `py speedgoat\emul\sgact_daemon.py`
4. Windows: `py speedgoat\panel\sgact_panel.py --host 10.0.2.150` (the Speedgoat) or `py speedgoat\panel\sgact_panel.py` (the daemon)
5. any time: `embot-tether rpc --ip 10.0.1.99` / `embot-tether str`, from `tether\` (see `tether/README.md`)

Ports of the board: 5001 commands, 5002 rpc, 5003 state (sent to the IP that sends the commands); TETHER 6666 rpc, 7777 stream.
Windows firewall: allow Python to receive UDP on 5003 (daemon, streamer), 6000 (daemon) and 6001 (panel).

Tests w/out hardware:

    the bench panels against amc.gtw on the PC: ../test/host (tether_pcgateway, test_cubelink.py, test_paxlink.py)
    py emul\paxini\test_paxlink_can.py              # the CAN link of the PX3Q panel against the emulator

    py speedgoat\emul\test_sgact_supervisor.py      # the supervisor of the daemon; writes speedgoat/simulink/tests/parity_trace.txt.gz
    py speedgoat\emul\test_daemon_loopback.py       # daemon + panel client + a fake amc.gtw over UDP on 127.0.0.1

and, in MATLAB or Octave, the tests of `speedgoat/simulink/tests`. The firmware of amc.gtw has its own tests on a PC: `../test/host`.
