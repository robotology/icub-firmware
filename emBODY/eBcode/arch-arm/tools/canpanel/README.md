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

- **`fdframe`: motor power off.** A driver w/ the defect can crash and leave the PWMs in any state. It needs an adapter w/
  CAN FD and it is only for the amcbldc and the pmc: for the other boards such a frame is an error.
- `blocked` is NOT VALID if the adapter leaves gaps between the frames: the replies slip in them and nothing is proven.
- `busoff`: the board goes in bus-off only if the short finds it while it transmits. A single PASS proves little, a FAIL is
  always significant.
- `note` is a free text for the results, e.g. which firmware is on the board. COPY REPORT copies all of them in markdown.

In the terminal, w/out window:

    python embot_can_panel.py --run all --adr 1
    python embot_can_panel.py --run blocked --adr 3 --interface esd

To add a test, write a class derived from `Harness` and put it in `HARNESSES`: its tab appears by itself.

Used w/ a Vector adapter on the amcbldc (all the tests) and on the strain2c (`blocked`, `busoff`). Not tried yet w/ an esd adapter.
