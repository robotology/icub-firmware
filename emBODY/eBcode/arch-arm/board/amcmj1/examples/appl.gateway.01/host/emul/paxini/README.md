# paxini: PaXini PX3Q emulator and panel

Run on Windows, from the folder `host`:

    py emul\paxini\px3q_emulator.py --interface vector --channel 0 --app-name none --amplitude 3 3 3 --freq 1 2 3 -v   # the sensor (CAN)
    py emul\paxini\px3q_panel.py --backend tether --board 10.0.1.99                                                   # the panel, through the board

- `px3q_emulator.py` answers on the CAN bus like the PX3Q torque sensor (standard ids) and streams Mx My Mz once it is started.
  `--amplitude MX MY MZ` and `--freq FX FY FZ` [Hz]: the signal of each axis, `--noise` adds gaussian noise. `-v` prints the
  commands received and the replies, `--sniff` every frame of the bus (heavy). `--drop` / `--nak` / `--delay-ms`: make some
  commands fail or wait, to test the board or the panel. `--channel` / `--app-name` depend on your Vector Hardware Config;
  `--interface virtual` for a bench without hardware.
- `px3q_panel.py`: the panel of the sensor. The backend and the state, ENABLE / DISABLE, canid and ratehz w/ INIT, the three
  torques Mx My Mz (N·m, raw: the sensor is not calibrated), the rate measured, a plot of the last 10 s, a tooltip on every
  button, field and value.
- `paxlink.py`: the links of the panel, `BoardLink` (tether) and `CanLink` (can, master or listener), w/ the same interface.
- `test_paxlink_can.py`: `CanLink` against `px3q_emulator.py` on a virtual bus of python-can, in one process.

## The backends

`--backend tether` (the default): the panel talks to the amcmj1 w/ the rpc of TETHER only (UDP 6666): `OPpaxENABLE`,
`OPpaxDISABLE`, `OPpaxINIT`, and it polls `IDpaxSTATUS` and `IDpaxTORQUE` at 20 Hz (the plot has one point per poll; the rate
comes from the counter). It does not use the stream of TETHER (7777), which has one destination per board: `embot-tether str`
can run at the same time and show `IDpaxTORQUE` at every sample.

`--backend can`: the panel is the CAN master, no board in between:

    py emul\paxini\px3q_panel.py --backend can --interface vector --channel 0 --app-name none

ENABLE sends stop, getVersion, setRate, start (each one waits for its ack on 0x180 + id, 100 ms), then the panel decodes the
stream (0x280 + id: Mx My, 0x380 + id: Mz) and counts the frames w/out their pair (lost). `--id` and `--rate` give the start
values. **Only one master per sensor**: w/ the amcmj1 on the same bus, its PX3Q must not be enabled. Calibrate is not offered:
the sensor is never zeroed in operation.

`--backend can --listen`: the panel never transmits, it only decodes the stream on the bus. Use it to look at the frames of
the sensor while the amcmj1 drives it: it disturbs nobody.

## The tests (no hardware, no GUI)

- `py emul\paxini\test_paxlink_can.py`: the CAN link against the emulator (needs python-can).
- `../../test/host`: `tether_pcgateway` (amc.gtw on the PC, w/ the real driver of the PX3Q and a model of the sensor) and
  `test_paxlink.py` (the tether link against it).
