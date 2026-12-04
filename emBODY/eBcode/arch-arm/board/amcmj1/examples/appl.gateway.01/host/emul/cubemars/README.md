# cubemars: CubeMars AK70-9 emulator, viewer, panel

Run on Windows, from the folder `host`:

    py emul\cubemars\cubemars_emulator.py --interface vector --channel 0 --app-name none --publish 127.0.0.1:5005   # the motor (CAN)
    py emul\cubemars\cubemars_viewer.py --port 5005                                                                 # the inside of the emulator (optional)
    py emul\cubemars\cubemars_panel.py --backend tether --board 10.0.1.99                                           # the panel, through the board

- `cubemars_emulator.py`: servo + MIT modes, extended ids `(packet<<8)|0x68`. `--inertia`, `--friction`, `--feedback-hz`, `-v`,
  `--sniff`. The position is saturated at +-3200 deg by the 0x29 frame: restart the emulator before long position tests.
- `cubemars_viewer.py`: reads the JSON state that the emulator publishes on UDP 5005: the truth of the emulator, w/ the
  emulator only. Optional: next to the panel it tells if the feedback that reaches the panel is what the emulated motor does.
  `--text` for a console line per second.
- `cubemars_panel.py`: the bench panel, in degrees (deg, deg/s, deg/s², N·m/deg). A dial w/ the position of the motor and the
  plots of the last 10 s (position, velocity, current), Servo tab (velocity, position w/ speed and acceleration, current,
  zero here), MIT tab (Kp, Kd, position, velocity, torque ff, three presets), STOP, a closed config, the range next to every
  field and a tooltip on every button, field and tab. The last setpoint is kept alive until STOP or another command: there is
  no repeat box. `--backend can --listen`: no commands, it only watches the bus.
- `cubelink.py`: the links of the panel, `BoardLink` (tether) and `CanLink` (can, master or listener), w/ the same interface.
- `test_cubelink_can.py`: `CanLink` against the emulator on a virtual bus (no hardware, no GUI).

## The dial and the plots

They show the **feedback of the motor**, whatever the motor is (the emulator or the real AK70-9): nothing to switch on.
tether: `IDcubeSTATE` of the board (polled at 20 Hz, `--poll-hz`); a new sample when its counter grows, i.e. when a status
frame of the motor reached the board. can: the status frames 0x29 on the bus. The needle is the position mod 360, below it
the full value and the turns; the orange mark is the target of the last position command (servo position or
position-velocity, MIT w/ Kp > 0; in listen: the one seen on the bus). Grey and "no feedback" when nothing came in the last
0.5 s: the value is old, not a motor at rest. The status frame carries the position as an int16 of 0.1 deg, ±3200 deg
(manual): beyond it the dial says "saturated" (the 0x2A frame, set w/ the feedback config, has the full position).
The motor sends the status frames at the rate of its configuration (the emulator: `--feedback-hz`, 100 by default).

## The four benches

| motor | `--backend tether` (amcmj1) | `--backend can` (no amcmj1) |
|---|---|---|
| emulator | Vector ↔ CAN of the amcmj1; `cubemars_emulator.py` on the Vector | `cubemars_emulator.py` on one Vector channel, the panel on another one (wired) or `--interface virtual` in one process |
| real AK70-9 | the motor on the CAN of the amcmj1 | the motor on the Vector |

And `--backend can --listen`: the amcmj1 drives the motor (real or emulated), the Vector is on the same bus and the panel
watches it: the feedback of the motor and the commands of the amcmj1 decoded. It never transmits, so it does not disturb.

## The two backends

`--backend tether` (the default): the panel talks to the amcmj1 w/ the rpc of TETHER only (UDP 6666, `tetherclient.py`):
`OPcubeENABLE`, `OPcubeDISABLE`, `OPcubeSTOP`, `OPcubeINIT`, `OPcubeLIMITS`, `OPcubeSERVO` and `OPcubeMIT` (the MIT of the
bench). The board sends the active setpoint on CAN every `repeatms` and stops the motor after `watchdogms` w/out news: the
panel writes the last setpoint again at 20 Hz. The panel polls `IDcubeSTATE` at 20 Hz (`--poll-hz`), `IDcubeSTATUS` at 5 Hz, and
the seq of `IDcubeBENCH` and `IDcubeSERVO`: if another client writes a setpoint, the panel stops its keepalive and says so.
The commands socket (5001) is not used: it belongs to the Speedgoat, and the board refuses `OPcubeMIT` and `OPcubeSERVO`
(nak "commands socket in use") while command frames arrive. `embot-tether rpc` and `embot-tether str` can run at the same
time, to look inside the board: give the setpoints from one client only.

`--backend can`: the panel is the CAN master, no board in between:

    py emul\cubemars\cubemars_panel.py --backend can --interface vector --channel 0 --app-name none --id 0x68

It sends the packets of the manual and decodes the status frames (0x29). Nobody else keeps the setpoint alive, so the panel
sends the last one (servo or MIT) again at 50 Hz until STOP (the MIT of rest and the disable packet). The MIT is checked
against soft limits of the panel (config; the defaults are the ones of the board). The config also has the feedback config
(packet 16) and the permanent origin: both write the flash of the motor and ask first. Use it to tell where a fault is
(board or motor), to check a real motor on CAN before the board, for the commands the board does not forward, or to test
the emulator w/out the board (`--interface virtual` in one process, or two Vector channels wired together).
**Only one master per motor**: w/ the amcmj1 on the same bus, its CubeMars must not be enabled. If the panel sees commands to
the motor that it did not send, it says "another master sends commands".

`--backend can --listen`: the panel never transmits:

    py emul\cubemars\cubemars_panel.py --backend can --listen --interface vector --channel 0 --app-name none --id 0x68

It decodes the status frames and the commands to the motor (MIT, velocity, position, position-velocity, current, disable ...),
shows the last one and how many, and puts the target of a position command on the dial.

The Speedgoat side (the Speedgoat, `speedgoat/emul/sgact_daemon.py`, `speedgoat_emulator.py`) sends the commands on 5001:
one of them at a time.

## The tests (no hardware, no GUI)

`../../test/host`: `tether_pcgateway` (amc.gtw on the PC: the real TETHER, Dictionary and CubeMars driver) and
`test_cubelink.py` (the tether link of the panel against it, 24 checks). Here: `test_cubelink_can.py` (the CAN link, master
and listener, against the emulator on a virtual bus, 21 checks):

    py emul\cubemars\test_cubelink_can.py
