# How to fill and decode the frames of the motor CAN messages

This note explains how the iCub CAN protocol transports the values of the motor polling and periodic messages,
how to obtain the bytes of a frame from values in SI units (and vice versa), and how to do it with the command line
tool `canpayloadof`.

The source of truth is the code in `embot/prot/can` (`embot_prot_can_motor.h`, `embot_prot_can_motor_polling.*`,
`embot_prot_can_motor_periodic.*`), which has been compared with the document `TSD-ICUBUNIT-canprotocol-motorboards.docx`
and, for the PIDs, motor config and current limits, with the decoder of the MBD boards (`mbd/amcbldc/can-decoder/can_decoder.cpp`).

How to build the tool: see `../QUICKSTART-build.md`.


## 1. The messages managed by `canpayloadof`

| Class    | CMD         | Message                 | What `canpayloadof` does |
|----------|-------------|-------------------------|--------------------------|
| polling  | 9  (0x09)   | `SET_CONTROL_MODE`      | form, decode |
| polling  | 72 (0x48)   | `SET_CURRENT_LIMIT`     | form, decode |
| polling  | 82 (0x52)   | `SET_POS_PID`           | form, decode |
| polling  | 101 (0x65)  | `SET_CURRENT_PID`       | form, decode |
| polling  | 105 (0x69)  | `SET_VELOCITY_PID`      | form, decode |
| polling  | 119 (0x77)  | `SET_MOTOR_CONFIG`      | form, decode |
| polling  | 121 (0x79)  | `SET_TEMPERATURE_LIMIT` | form, decode |
| polling  | 1  (0x01)   | `SET_MOTOR_PARAM`       | form, decode |
| polling  | 5  (0x05)   | `SET`                   | form, decode |
| polling  | 125 (0x7D)  | `SET_PID`               | form, decode |
| polling  | 7, 124, 123, 122 | `GET_CONTROL_MODE`, `GET_CURRENT_LIMIT`, `GET_MOTOR_CONFIG`, `GET_TEMPERATURE_LIMIT` | form the request, decode request and reply |
| polling  | 83, 102, 106, 126 | `GET_POS_PID`, `GET_CURRENT_PID`, `GET_VELOCITY_PID`, `GET_PID` | form the request, decode request and reply |
| polling  | 2, 6, 91    | `GET_MOTOR_PARAM`, `GET`, `GET_FIRMWARE_VERSION` | form the request, decode request and reply |
| periodic | 15 (0xF)    | `TARGETS` (alias `EMSTO2FOC_DESIRED_CURRENT`) | form, decode |
| periodic | 0  (0x0)    | `FOC`                   | form (to simulate a board), decode |
| periodic | 3  (0x3)    | `STATUS`                | form (to simulate a board), decode |
| periodic | 12 (0xC)    | `ADDITIONAL_STATUS`     | form (to simulate a board), decode |


## 2. The frames

| Class                         | CAN ID                                            | `data[0]`                                | payload |
|-------------------------------|---------------------------------------------------|------------------------------------------|---------|
| `pollingMotorControl` (= 0)   | `0x000 \| (sender & 0xF) << 4 \| (destination & 0xF)` | `(motorindex & 1) << 7 \| (CMD & 0x7F)` | `data[1..]` |
| `periodicMotorControl` (= 1)  | `0x100 \| (sender & 0xF) << 4 \| (CMD & 0xF)`     | it is already payload                    | `data[0..]` |

So in a polling frame `data[0]` = CMD for motor 0 and CMD + 0x80 for motor 1. A periodic frame has no destination:
it is a broadcast. All multi-byte values are little endian.


## 3. Polling SET messages

### 3.1 `SET_CONTROL_MODE` (size 2)

| Byte | Field  | Value |
|------|--------|-------|
| 1    | `MODE` | Idle 0x00, Position 0x01, Current 0x06, ForceIdle 0x09, SpeedVoltage 0x0A, SpeedCurrent 0x0B, OpenLoop 0x50, HWfault 0xA0, NotConfigured 0xB0 |

### 3.2 `SET_CURRENT_LIMIT` (size 8)

| Byte | Field      | From SI units |
|------|------------|---------------|
| 1    | `X`        | `0` (undocumented and unused, the ems uses 0) |
| 2-3  | `NOMINAL`  | `saturate<int16_t>(1000 * nominal[A])` |
| 4-5  | `PEAK`     | `saturate<int16_t>(1000 * peak[A])` |
| 6-7  | `OVERLOAD` | `saturate<int16_t>(1000 * overload[A])` |

The conversion truncates toward zero and saturates, so the maximum is 32.767 A. In C++: `CurrentLimits::load(nominal, peak, overload)`.
Note: embot and the document use `int16_t` for all three currents, whilst the MBD decoder reads `PEAK` and `OVERLOAD` as `uint16_t`.
They give the same values in [0, 32.767] A.

### 3.3 `SET_POS_PID`, `SET_CURRENT_PID`, `SET_VELOCITY_PID` (size 8)

| Byte | Field | Type      |
|------|-------|-----------|
| 1-2  | `KP`  | `int16_t` |
| 3-4  | `KI`  | `int16_t` |
| 5-6  | `KD`  | `int16_t` |
| 7    | `KS`  | `uint8_t` in [0, 15] |

From the payload to floating point (the receiver):

    gain = static_cast<float>(k) * pow(2, -KS) / C

| PID      | `PIDtype` | it transforms       | C    | kp          | ki        | kd            |
|----------|-----------|---------------------|------|-------------|-----------|---------------|
| position | `POS`     | [deg] -> [deg/s]    | 1    | 1/s         | 1/s^2     | dimensionless |
| current  | `CURR`    | [A] -> [V]          | 1    | V/A         | V/(A s)   | V s/A         |
| velocity | `VEL`     | [deg/s] -> [A]      | 1000 | A/(deg/s)   | A/deg     | A s^2/deg     |

The factor C = 1000 of the velocity PID exists because the message transports its gains in [mA/(deg/s)].
In C++: `PID::get(PID::Gain::P)`.

From floating point to the payload (the sender):

1. choose `KS`: the largest value in [0, 15] such that `max(|kp|, |ki|, |kd|) * C * pow(2, KS) < 32768`.
   If no value fits, `KS = 0` and the gains are saturated;
2. compute each gain as `k = trunc(gain * C * pow(2, KS))`, saturated into `int16_t`.

In C++: `PID::load(type, kp, ki, kd)` does both steps and returns `false` if it saturates.
`PID::load(type, kp, ki, kd, ks)` uses a given `KS`.

Things to know:

- the conversion truncates toward zero, it does not round. It has always been so, and the code keeps it to emit the same values;
- there is a single `KS` for the three gains: a gain much smaller than the largest one loses resolution and may become 0.
  For example, kp = 20 A/(deg/s) needs KS = 0, so ki = 0.0001 A/deg becomes 0. `canpayloadof` warns about it;
- a `KS` smaller than the automatic one only loses resolution: kp = 1.2, ki = 0.2 w/ KS = 5 give 1.1875 and 0.1875,
  w/ the automatic KS = 14 they give 1.199951 and 0.1999512;
- the resolution of a gain is `pow(2, -KS) / C`.

### 3.4 `SET_MOTOR_CONFIG` (size 8)

| Byte | Field         | Type      | Notes |
|------|---------------|-----------|-------|
| 1    | `FLAGS`       | `uint8_t` | bit 0 rotor encoder, bit 1 hall, bit 2 temperature sensor, bit 3 encoder index, bit 4 speed encoder, bit 5 verbose |
| 2-3  | `ROTENCRES`   | `int16_t` | resolution of the rotor encoder |
| 4-5  | `ROTINDEXOFF` | `int16_t` | offset of the rotor encoder index |
| 6    | `POLES`       | `uint8_t` | number of poles (not of pole pairs): the MBD boards use `POLES >> 1` as pole pairs |
| 7    | `ENTLR`       | `uint8_t` | encoder tolerance |

Open point: neither the document nor the embot code tell the units of `ROTINDEXOFF` and `ENTLR`.

### 3.5 `SET_TEMPERATURE_LIMIT` (size 3)

| Byte | Field      | Type      | Notes |
|------|------------|-----------|-------|
| 1-2  | `HW_LIMIT` | `int16_t` | raw value: it depends on the sensor (PT100, PT1000) |

### 3.6 `SET_MOTOR_PARAM` (size 8)

| Byte | Field  | Notes |
|------|--------|-------|
| 1    | `ID`   | GENERIC 0x00, BEMF 0x01, HALL 0x02, ELECTR_VMAX 0x03 |
| 2-7  | `DATA` | it depends on `ID`, see below |

| ID          | Bytes 2-7 |
|-------------|-----------|
| GENERIC     | 6 bytes |
| BEMF        | 2-5: `KBEMF` float32 [unit not documented], 6-7: unused |
| HALL        | 2-3: `OFFSET` int16_t [deg], 4: `SWAP` (0x00 none, 0x01 BC swap), 5-7: unused (in `canpayloadof`: `--offset`, `--swapmode`) |
| ELECTR_VMAX | 2-5: `VMAX` float32 [V], 6-7: unused |

### 3.7 `SET` (size 8)

| Byte | Field  | Notes |
|------|--------|-------|
| 1    | `ID`   | GENERIC 0x00, TargetPOS 0x01 |
| 2-7  | `DATA` | GENERIC: 6 bytes. TargetPOS: 2-5 `TOPOS` float32 [deg], 6-7 `WITHVEL` float16 [deg/s] |

Note: `WITHVEL` is a float16, so it has about 3 significant digits: 10.1 deg/s becomes 10.10156 deg/s. `canpayloadof` warns about it.

### 3.8 `SET_PID` (size 8)

| Byte | Field   | Notes |
|------|---------|-------|
| 1    | `TYPE`  | CURR 0, VEL 1, POS 2, VEL_CURR 3 |
| 2    | `PARAM` | LOCK 0, UNLOCK 1, KP 2, KI 3, KD 4, LIMINTEGRAL 5, LIMOUTPUT 6, KFF 7 |
| 3    | -       | 0 |
| 4-7  | `VALUE` | float32: no loss of resolution |


## 4. Polling GET messages

The request carries only what is needed to select the value: the motor in `data[0]` and, for some messages, one or two more bytes.
The reply has the same CMD in `data[0]` and the same layout of the corresponding SET.

| Message                 | Request (size)               | Reply |
|-------------------------|------------------------------|-------|
| `GET_CONTROL_MODE`      | `[M\|7]` (1)                 | `[M\|7][MODE]` |
| `GET_CURRENT_LIMIT`     | `[M\|124]` (1)               | as `SET_CURRENT_LIMIT` |
| `GET_MOTOR_CONFIG`      | `[M\|123]` (1)               | as `SET_MOTOR_CONFIG` |
| `GET_TEMPERATURE_LIMIT` | `[M\|122]` (1)               | as `SET_TEMPERATURE_LIMIT` |
| `GET_POS_PID`           | `[M\|83]` (1)                | as `SET_POS_PID` |
| `GET_CURRENT_PID`       | `[M\|102]` (1)               | as `SET_CURRENT_PID` |
| `GET_VELOCITY_PID`      | `[M\|106]` (1)               | as `SET_VELOCITY_PID` |
| `GET_PID`               | `[M\|126][TYPE][PARAM]` (3)  | as `SET_PID` |
| `GET_MOTOR_PARAM`       | `[M\|2][ID]` (2)             | as `SET_MOTOR_PARAM` |
| `GET`                   | `[M\|6][ID]` (2)             | as `SET` |
| `GET_FIRMWARE_VERSION`  | `[91][PROT.MAJOR][PROT.MINOR]` (3) | `[91][BOARD][FW.MAJOR][FW.MINOR][FW.BUILD][PROT.MAJOR][PROT.MINOR][COMPATIBLE]` |

In `--decode`, `canpayloadof` tells request from reply by the size of the frame.


## 5. Periodic messages

### 5.1 `TARGETS` (alias `EMSTO2FOC_DESIRED_CURRENT`), CMD 15, size 8

It is sent in broadcast, typically by the ems (address 0, so CAN ID = 0x10F), and it carries the setpoints of the boards
w/ address 1, 2, 3 and 4.

| Bytes | Field       |
|-------|-------------|
| 0-1   | target of the board w/ address 1, `int16_t` |
| 2-3   | target of the board w/ address 2, `int16_t` |
| 4-5   | target of the board w/ address 3, `int16_t` |
| 6-7   | target of the board w/ address 4, `int16_t` |

The four targets have the same type, which each board knows from the control mode imposed by a previous `SET_CONTROL_MODE`:

| Control mode   | Type     | SI unit | CAN unit                   | Resolution        | Range |
|----------------|----------|---------|----------------------------|-------------------|-------|
| `Current`      | current  | A       | mA                         | 0.001 A           | +/-32.767 A, saturated |
| `OpenLoop`     | voltage  | %       | +/-1% -> +/-320            | 1/320 %           | +/-100 %, clamped |
| `SpeedVoltage` | velocity | deg/s   | icubdeg/ms                 | **5.493164 deg/s** | about +/-180000 deg/s, saturated |
| `Position`     | position | deg     | icubdeg (360 deg = 65536)  | 0.0054931640625 deg | [-180, +180) deg, it wraps around |

Attention: the velocity target has a resolution of 5.49 deg/s and the conversion truncates, so 90 deg/s becomes 87.89 deg/s
and -10 deg/s becomes -5.49 deg/s. A position of 190 deg wraps to -170 deg.

In C++: `Message_TARGETS::Info::set(i, value, Type)` and `get(i, Type)`.

### 5.2 Messages sent by the boards

`canpayloadof` decodes them and also forms them, which is useful to simulate a board towards its receiver
(the ems, a simulink model, ...). The address of the board is `--from`.

| Message             | CMD | CAN ID          | Payload | Values of `canpayloadof` |
|---------------------|-----|-----------------|---------|--------------------------|
| `FOC`               | 0   | `0x1<address>0` | 0-1 current `int16_t` [mA], 2-3 velocity `int16_t` [icubdeg/ms], 4-7 position `int32_t` [icubdeg] | `--current` [A], `--velocity` [deg/s], `--position` [deg] |
| `STATUS`            | 3   | `0x1<address>3` | 0 control mode, 1 quad encoder state (flags), 2-3 pwm `int16_t` (+/-32000 = +/-100 %), 4-7 motor fault state (flags) | `--mode` (a name or a number), `--qestate`, `--pwm` [%], `--faults` |
| `ADDITIONAL_STATUS` | 12  | `0x1<address>C` | 0-1 tbd, 2-3 temperature `int16_t` [raw] (size 4) | `--temperature`, `--tbd` |

Things to know:

- in `FOC` the velocity has the same resolution of 5.49 deg/s of `TARGETS`, whilst the position is on 32 bits,
  so it does not wrap around at +/-180 deg (720 deg is 131072 icubdeg);
- in `STATUS` `--mode` takes also a number, to send a value which is not a valid control mode (e.g. `--mode 0x77`);
- the values of these messages all have a default: w/ only `--cmd` the tool tells what they accept,
  w/ at least one value (also `--from`) it forms the frame.


## 6. Examples

All produced by `canpayloadof`, so w/ the float32 arithmetic of the boards (motor 0, from 0 to 1, unless stated).

| Input                                                       | Frame (`data`)              |
|-------------------------------------------------------------|-----------------------------|
| `SET_CONTROL_MODE --mode Current --motor 1 --to 3`          | `89 06` (ID 0x003) |
| `SET_CURRENT_LIMIT` 2.5 A, 5.0 A, 3.0 A                     | `48 00 C4 09 88 13 B8 0B` |
| `SET_POS_PID` kp = 2.5, ki = 0.1, kd = 0 (KS = 13)          | `52 00 50 33 03 00 00 0D` |
| `SET_CURRENT_PID` kp = 7.0, ki = 1.0, kd = 2.0 (KS = 12)    | `65 00 70 00 10 00 20 0C` |
| `SET_CURRENT_PID` kp = 1.2, ki = 0.2, kd = 0 (KS = 14)      | `65 CC 4C CC 0C 00 00 0E` |
| `SET_VELOCITY_PID` kp = 0.05, ki = 1.2, kd = 0, motor 1     | `E9 20 03 00 4B 00 00 04` |
| `SET_MOTOR_CONFIG` encoder + index, 4096, 0, 8 poles, 0     | `77 09 00 10 00 00 08 00` |
| `SET_TEMPERATURE_LIMIT` 3000                                | `79 B8 0B` |
| `SET_MOTOR_PARAM` HALL offset -30 deg, swapmode bc          | `01 02 E2 FF 01 00 00 00` |
| `SET_MOTOR_PARAM` ELECTR_VMAX 24 V                          | `01 03 00 00 C0 41 00 00` |
| `SET` TargetPOS 45.5 deg w/ 10 deg/s                        | `05 01 00 00 36 42 00 49` |
| `SET_PID` VEL KFF 0.75                                      | `7D 01 07 00 00 00 40 3F` |
| `GET_PID` CURR KP (request)                                 | `7E 00 02` |
| `TARGETS --type current --t1 1.5 --t2 -0.25`                | `DC 05 06 FF 00 00 00 00` (ID 0x10F) |
| `FOC --current 1.5 --velocity -90 --position 123.4 --from 3` | `DC 05 F0 FF C0 57 00 00` (ID 0x130) |
| `STATUS --mode Current --qestate 0x02 --pwm 30 --faults 0x40 --from 3` | `06 02 80 25 40 00 00 00` (ID 0x133) |
| `ADDITIONAL_STATUS --temperature 812 --tbd "11 22" --from 3` | `11 22 2C 03` (ID 0x13C) |


## 7. The tool `canpayloadof`

It uses the very same classes of the boards:

- it forms the frame with `MSG::Sender::form()`,
- it obtains the effective values by parsing the frame back with `MSG::Receiver::parse()` (the reply of a GET w/ `MSG::Sender::parse()`),
  so they are exactly those used by a board,
- it prints what `Info::to_string()` (or `ReplyInfo::to_string()`) prints on the board.

### 7.1 Usage

W/ only `--cmd` it tells what the message needs, the options of the frame and an example, which is formed for real:

    > canpayloadof --cmd SET_CURRENT_PID
    --cmd SET_CURRENT_PID needs: --kp float [V/A] --ki float [V/(A s)] --kd float [V s/A] [--ks 0..15 (default auto)]
    frame options: [--motor 0|1 (default 0)] [--from 0..15 (default 0)] [--to 0..15 (default 1)]
    example: canpayloadof --cmd SET_CURRENT_PID --kp 1.2 --ki 0.2 --kd 0
       gives: [65 CC 4C CC 0C 00 00 0E] w/ id = 0x001

When the values depend on a selector (`--id` of `SET_MOTOR_PARAM` and `SET`, `--param` of `SET_PID`, `--type` of `TARGETS`),
the help has one line per variant. The values of each `--id` come from the tables of fields of embot (see section 8):

    > canpayloadof --cmd SET_MOTOR_PARAM
    --cmd SET_MOTOR_PARAM needs: --id, and then:
      --id GENERIC      [--data "6 bytes in hex" (default zeros)]
      --id BEMF         --kbemf float [?]
      --id HALL         --offset int [deg] [--swapmode none|bc (default none)]
      --id ELECTR_VMAX  --vmax float [V]
    frame options: [--motor 0|1 (default 0)] [--from 0..15 (default 0)] [--to 0..15 (default 1)]
    note: the values of each --id come from embot::prot::can::motor::motorparam::fields()
    example: canpayloadof --cmd SET_MOTOR_PARAM --id HALL --offset -30 --swapmode bc
       gives: [01 02 E2 FF 01 00 00 00] w/ id = 0x001

W/ the selector only, it tells what that variant needs:

    > canpayloadof --cmd SET_MOTOR_PARAM --id HALL
    --cmd SET_MOTOR_PARAM needs: --id HALL --offset int [deg] [--swapmode none|bc (default none)]
    frame options: [--motor 0|1 (default 0)] [--from 0..15 (default 0)] [--to 0..15 (default 1)]
    note: the values of each --id come from embot::prot::can::motor::motorparam::fields()
    example: canpayloadof --cmd SET_MOTOR_PARAM --id HALL --offset -30 --swapmode bc
       gives: [01 02 E2 FF 01 00 00 00] w/ id = 0x001

A value which does not belong to the chosen variant is an error, and so is a missing value:

    > canpayloadof --cmd SET_MOTOR_PARAM --id HALL --kbemf 3
    error: --kbemf is not a value of SET_MOTOR_PARAM --id HALL: it is of --id BEMF

    --cmd SET_MOTOR_PARAM needs: --id HALL --offset int [deg] [--swapmode none|bc (default none)]
    frame options: [--motor 0|1 (default 0)] [--from 0..15 (default 0)] [--to 0..15 (default 1)]
    note: the values of each --id come from embot::prot::can::motor::motorparam::fields()
    example: canpayloadof --cmd SET_MOTOR_PARAM --id HALL --offset -30 --swapmode bc
       gives: [01 02 E2 FF 01 00 00 00] w/ id = 0x001

W/ the values, it prints the frame and the effective values:

    > canpayloadof --cmd SET_CURRENT_PID --kp 7.0 --ki 1.0 --kd 2.0
    SET_CURRENT_PID: payload = [65 00 70 00 10 00 20 0C]
      corresponding to kp = 7 V/A, ki = 1 V/(A s), kd = 2 V s/A   (ks = 12), motor 0
      frame: id = 0x001 (class pollingMotorControl, from 0 to 1), size = 8
      Info::to_string() on the receiver: set<CURRENT_PID = {CURR (kp, ki, kd, ks) = (28672, 4096, 8192, 12) -> (kp, ki, kd) = (7 V/A, 1 V/(A s), 2 V s/A)}, MotIndex::one>

The periodic messages need `--cls periodicMotorControl`:

    > canpayloadof --cls periodicMotorControl --cmd TARGETS --type velocity --t1 90 --t2 -10
    TARGETS: payload = [10 00 FF FF 00 00 00 00]
      corresponding to from 0: board 1 = 87.89062 deg/s, board 2 = -5.493164 deg/s, board 3 = 0 deg/s, board 4 = 0 deg/s
      frame: id = 0x10F (class periodicMotorControl, from 0, broadcast), size = 8
      Info::to_string() on the receiver: sig<TARGETS = (canaddress = 0, targets = (16, -1, 0, 0))>

It decodes a frame. Without `--id` the frame is of class polling; w/ `--id` the class (and, for periodic, the CMD) comes from the ID:

    > canpayloadof --decode "87 01" --id 0x030
    GET_CONTROL_MODE (reply): payload = [87 01]
      corresponding to mode = Position (0x01), motor 1
      frame: id = 0x030 (class pollingMotorControl, from 3 to 0), size = 2
      ReplyInfo::to_string() on the sender of the request: reply<CONTROL_MODE = ControlMode::Position, MotIndex::two>

    > canpayloadof --decode "DC 05 F0 FF C0 57 00 00" --id 0x130
    FOC: payload = [DC 05 F0 FF C0 57 00 00]
      corresponding to from 3: current = 1.5 A, velocity = -87.89062 deg/s, position = 123.3984 deg
      frame: id = 0x130 (class periodicMotorControl, from 3, broadcast), size = 8
      Info::to_string() on the receiver: sig<FOC = (canaddress = 3, current [mA] = 1500, velocity [icubdeg/ms] = -16, position [icubdeg] = 22464)>

For `TARGETS` the type cannot be deduced from the frame: give it w/ `--type`, otherwise the values are shown raw.

Other notes:

- `--help` w/ `--cmd` prints the help also when values are given; `--list` lists the messages;
- `--msg` is an alias of `--cmd`, `EMSTO2FOC_DESIRED_CURRENT` is an alias of `TARGETS`; `--cls` is `pollingMotorControl` if omitted;
- the names (`--mode`, `--type`, `--param`, `--id`, `--swapmode`) are case insensitive;
- the names of control modes, PID types and params, IDs and boards come from the converters of embot, so they follow the code;
- the flags of `SET_MOTOR_CONFIG` are given as a list (`--flags encoder,index`), as a number (`--flags 0x09`) or as `none`;
- it warns when a value is saturated or wraps around, when a gain becomes 0 because of the common `KS`,
  when a float16 loses resolution and when `--poles` is odd.

### 7.2 How to add a message

Every message is an `Entry` of `registry()` in `canpayloadof.cpp`:

- the class, the name and the CMD,
- a `Spec`: the values used always (`Param` w/ name, type, unit, mandatory or default, example value) and, if the values
  depend on a selector, the name of the selector and its variants (`Variant`: the values of the selector and their `Param`),
- a former, which reads the values, fills `MSG::Info` and calls `MSG::Sender::form()`,
- a describer, which parses the frame and gives the effective values and the `to_string()`,
- a note shown w/ the help of the message.

The templates `formPID<MSG, PIDtype>`, `describePID<MSG>`, `formGETmotor<MSG>` and `describeGET<MSG, REQSIZE, REQ, REP>`
make most messages a single `Entry`. For a new ID of `SET_MOTOR_PARAM` or `SET` nothing is needed in the tool: it is enough
to add its `vXXX` w/ its table of fields in embot (section 8).


## 8. The tables of fields in embot

The 6 bytes of DATA of `SET_MOTOR_PARAM` / `GET_MOTOR_PARAM` and of `SET` / `GET` depend on the ID. In `embot_prot_can_motor.h`
every `vXXX` (`motorparam::vGENERIC`, `vBEMF`, `vHALL`, `vELECTR_VMAX`, `generic::vGENERIC`, `vTargetPOS`) has a `constexpr` table
of its fields, and the functions `motorparam::fields(ID)` and `generic::fields(ID)` give the table of an ID:

    struct vHALL
    {
        ...
        static constexpr std::array<basic::Field, 2> fields {{
            basic::Field {"offset", "deg", basic::FieldType::i16, 0, 2, ""},
            basic::Field {"swapmode", "", basic::FieldType::u8, 2, 1, "none|bc"}
        }};
    };  static_assert(sizeof(vHALL) == 8, "size must be 8");
        static_assert((offsetof(vHALL, offset) == 0) && (offsetof(vHALL, swapmode) == 2), "fields of vHALL");

- a `basic::Field` has the name of the member, its unit (`""` none, `"?"` not documented), its type (`f32`, `f16`, `i16`, `u8`, `bytes`),
  its offset and size inside the 6 bytes and, for an enum, the names of its values (`"none|bc"`);
- the tables are `constexpr`, so there is no dynamic initialisation at startup on the boards;
- the `static_assert()` on `offsetof()` stops the build if a struct changes and its table is not updated.

`canpayloadof` builds its help, reads the values, forms the 6 bytes and decodes them only from these tables. Hence the tool
needs the version of `embot_prot_can_motor.h` w/ the tables: w/ an older one CMake does not build it and says so
(`roundtrip`, `compat` and `tostrings` are built anyway).


### 8.1 The change to `to_string()`

To print the effective values on the board as well, the modified `embot_prot_can_motor.h` has:

- `PID::unit(PIDtype, Gain)`: the unit of each gain,
- `PID::to_string()`: it prints the `int16_t` values and also the effective floats w/ their units,
- `CurrentLimits::to_string()`: it prints the currents in [mA] and also in [A].

Note: `to_string()` uses `snprintf()` w/ `%g`, so on the target the C library must support the formatting of floats
(it does w/ the standard library of Arm Compiler 6; with microlib or newlib-nano it may need to be enabled).


## 9. Changes to the `to_string()` of embot::prot::can

Checked w/ `../tostrings.cpp`, which fills every `Info` / `ReplyInfo` of the motor messages w/ known values and prints the values
beside what `to_string()` gives (it builds also against robotology devel: where a `to_string()` is missing it prints `(none)`).

Fixed in the code of this change:

| Where | Before | After |
|-------|--------|-------|
| `GET_MOTOR_PARAM::Info` | `ID::ID::HALL` | `ID::HALL`: `motorparam::Converter::to_string()` gives the bare name, as `generic::` and `pid::` do |
| `GET_*_PIDLIMITS::Info` | `get<POS_PIDLIMIT, ...>` | `get<POS_PIDLIMITS, ...>` |
| `SET_PID`, `GET_PID` reply | `0.750000` (6 fixed decimals: 1e-7 gave `0.000000`) | `%.7g`: `0.75`, `1e-07` |
| `SET/GET_TEMPERATURE_LIMIT` | `3000[?]` | `3000 [raw]` |
| `SET_MOTOR_PARAM`, `SET`, replies of `GET_MOTOR_PARAM` and `GET` | raw bytes `{id = 02, data = e2 ff 01 00 00 00}` | decoded by ID: `[ID::HALL \| offset = -30 deg, swapmode = SwapMode::bc]`, via `motorparam::to_string()` and `generic::to_string()` |
| `PID`, `CurrentLimits` | only the `int16_t` values | also the effective values w/ units |
| `GET_FIRMWARE_VERSION`, `SET_BOARD_ID` (shared `GET_VERSION`, `SET_ID`) | no `to_string()` | `get<VERSION, requiredprotocol = 1.3>`, `reply<VERSION = (board = amcmj1_mot, firmware = 1.2.3, protocol = 1.4)>`, `set<ID = 5>` |
| `Board` | no conversion to a name | `embot::prot::can::tostring(Board)`: the name of the enum (`amc_mot` and `amcfoc_mot` for 21 and 24), `Board(<n>)` for a value not in the enum |
| periodic `TARGETS`, `FOC`, `STATUS`, `ADDITIONAL_STATUS`, `DEBUG` | no `canaddress` | `canaddress = ...` |
| `ADDITIONAL_STATUS` | no `tbd` | `tbd = 0x11 0x22`, temperature w/ `[raw]` |
| `STATUS` | an unknown control mode gave `none`; flags in decimal | `ctrlmode = none [0x77]`; flags in hex |
| `DEBUG` | payload in decimal | payload in hex |
| `PRINT` | no `to_string()` | `sig<PRINT = (canaddress = 3, text = "hello")>` |
| `FOC` | `", " + + "velocity..."` | the double `+` removed |

Note: some `to_string()` use `snprintf()` w/ `%g` and `%llX`, so on the target the C library must support them
(the standard library of Arm Compiler 6 does; w/ microlib or newlib-nano the float formatting may need to be enabled).


## 10. Things found in the document

In `TSD-ICUBUNIT-canprotocol-motorboards.docx`:

- `SET_MOTOR_CONFIG`: the CMD column says `0x77` / `0xF9`, it must be `0x77` / `0xF7`;
- `SET_MOTOR_CONFIG`: the format of the payload lacks the line "M is either 0x00 (when motor m is 0) or 0x80 (when motor m is 1)";
- `SET_CURRENT_PID` and `SET_VELOCITY_PID`, notes: "The KI is hence ... and the KP [...]" must say KD;
- `SET_PID`: the document lists also `STICTION_UP = 8` and `STICTION_DOWN = 9`, which are not in `pid::Param` of the code;
- `SET_MOTOR_PARAM` BEMF: the unit of `KBEMF` is `[?]`;
- the document tells how to go from the payload to floating point but not the inverse: section 3.3 of this note could be added.
