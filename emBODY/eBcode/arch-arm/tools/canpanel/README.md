# embot CAN panel

It sends the basic messages of the CAN protocol to the boards w/ embot and tests their CAN driver. Python 3.8 or later, on
Windows w/ a Vector or an esd adapter. The CAN is at 1 Mbps.

    pip install python-can
    python embot_can_panel.py
    python embot_can_panel.py --open --interface vector --channel 0 --adr 1

`app` is the application in Vector Hardware Config; w/ `none` the channel is the global one. `esd` uses `ntcan.dll`.

## Messages

| Button | To | What it does |
|---|---|---|
| DISCOVERY | all, adr | type, process and version of the boards |
| GET FW VERSION | all, adr | version of the application and of the CAN protocol |
| GET TIME OF LIFE | all, adr | time since the last restart |
| SET ADDRESS | adr only | new address, **kept also after the power off**. Refused if it is already used. Checked w/ a discovery |
| SEND | - | a free frame, also repeated. The period is not precise |

## Tests

Only the PC and the board on the bus, w/ the two terminations. The board must be in its application.

| Test | What it does | PASS if |
|---|---|---|
| `blocked` | 8 discoveries while the bus is kept busy | all the 8 replies arrive |
| `fdframe` | CAN FD frames of 64 bytes, w/out bit rate switch | they are ignored and the board still answers |
| `busoff` | you short CAN_H and CAN_L when asked | the board comes back without a reset |
| `canfd` | classic, CAN FD and CAN FD w/ bit rate switch, every size, then bursts | every frame comes back correct and in order, no errors in the statistics. The bus errors are only reported: the hardware has sent those frames again |

- **`fdframe`: motor power off.** A driver w/ the defect can crash and leave the PWMs in any state. It needs an adapter w/
  CAN FD and it is only for the amcbldc and the pmc: for the other boards such a frame is an error.
- `blocked` is NOT VALID if the adapter leaves gaps between the frames: the replies slip in them and nothing is proven.
- `busoff`: the board goes in bus-off only if the short finds it while it transmits. A single PASS proves little, a FAIL is
  always significant.
- `canfd` needs an adapter w/ CAN FD (Vector or esd, e.g. CAN-USB/400-FD) and the firmware `examples/can-fd` of the board
  (amcbldc, amcmj1 or amc). Start w/ data rate 1. If it fails, switch the board
  off and on: it may insist w/ a frame that nobody takes. `--run all` does not include it.
  There can be more boards on the bus, if all of them have this firmware and different addresses: they get the same data rate and the
  result tells the bus errors seen by each one.
- `note` is a free text for the results, e.g. which firmware is on the board. COPY REPORT copies all of them in markdown.

In the terminal, w/out window:

    python embot_can_panel.py --run all --adr 1
    python embot_can_panel.py --run blocked --adr 3 --interface esd
    python embot_can_panel.py --run canfd --rate 2

To add a test, write a class derived from `Harness` and put it in `HARNESSES`: its tab appears by itself.

Used w/ a Vector adapter on the amcbldc (all the tests), on the strain2c (`blocked`, `busoff`), on the amcmj1 (`blocked`, `canfd`) and on the
amc (`canfd`, also together w/ the amcbldc). Used w/ an esd CAN-USB/400-FD on the amcbldc (`canfd`).
