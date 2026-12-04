# How to fill the payload of the motor polling messages from floating point values

This note explains how the iCub CAN protocol transports the values of some motor polling messages, how to obtain the bytes
of the payload from floating point values in SI units, and how to do it with the command line tool `canpayloadof`.

The messages covered so far are:

| Message             | CMD          | `data[0]` motor 0 / 1 | embot class                                      |
|---------------------|--------------|-----------------------|--------------------------------------------------|
| `SET_CURRENT_LIMIT` | 72  (0x48)   | `0x48` / `0xC8`       | `embot::prot::can::motor::polling::Message_SET_CURRENT_LIMIT` |
| `SET_CURRENT_PID`   | 101 (0x65)   | `0x65` / `0xE5`       | `embot::prot::can::motor::polling::Message_SET_CURRENT_PID`   |
| `SET_VELOCITY_PID`  | 105 (0x69)   | `0x69` / `0xE9`       | `embot::prot::can::motor::polling::Message_SET_VELOCITY_PID`  |
| `SET_MOTOR_CONFIG`  | 119 (0x77)   | `0x77` / `0xF7`       | `embot::prot::can::motor::polling::Message_SET_MOTOR_CONFIG`  |

The source of truth is the code in `embot/prot/can` (`embot_prot_can_motor.h`, `embot_prot_can_motor_polling.cpp`), which has been
compared with the document `TSD-ICUBUNIT-canprotocol-motorboards.docx` and with the decoder of the MBD boards
(`mbd/amcbldc/can-decoder/can_decoder.cpp`). The three agree on the layouts, the units and the formulas.


## 1. The frame

All these messages belong to the class `pollingMotorControl` (= 0) and use the full frame of 8 bytes.

| Field     | Value                                                    |
|-----------|----------------------------------------------------------|
| CAN ID    | `(sender & 0xF) << 4 \| (destination & 0xF)` (the class 0 is in bits 8-10) |
| size      | 8                                                        |
| `data[0]` | `(motorindex & 1) << 7 \| (CMD & 0x7F)`                  |
| `data[1..7]` | the payload `ARG`, 7 bytes, multi-byte values in little endian |


## 2. `SET_CURRENT_LIMIT`

The currents are transported in [mA] inside an `int16_t`.

| Byte | Field      | From floating point                    |
|------|------------|----------------------------------------|
| 1    | `X`        | `0` (undocumented and unused, the ems uses 0) |
| 2-3  | `NOMINAL`  | `saturate<int16_t>(1000 * nominal[A])` |
| 4-5  | `PEAK`     | `saturate<int16_t>(1000 * peak[A])`    |
| 6-7  | `OVERLOAD` | `saturate<int16_t>(1000 * overload[A])`|

The conversion truncates toward zero and saturates, so the maximum is 32.767 A. In C++: `CurrentLimits::load(nominal, peak, overload)`.

Note: embot and the document use `int16_t` for all three currents, whilst the MBD decoder reads `PEAK` and `OVERLOAD` as `uint16_t`.
They give the same values in the range [0, 32.767] A.


## 3. `SET_CURRENT_PID` and `SET_VELOCITY_PID`

The two messages have the same layout:

| Byte | Field | Type      |
|------|-------|-----------|
| 1-2  | `KP`  | `int16_t` |
| 3-4  | `KI`  | `int16_t` |
| 5-6  | `KD`  | `int16_t` |
| 7    | `KS`  | `uint8_t` in [0, 15] |

### 3.1 From the payload to floating point (the receiver)

    gain = static_cast<float>(k) * pow(2, -KS) / C

| PID      | `PIDtype` | C    | kp          | ki        | kd          |
|----------|-----------|------|-------------|-----------|-------------|
| current  | `CURR`    | 1    | V/A         | V/(A s)   | V s/A       |
| velocity | `VEL`     | 1000 | A/(deg/s)   | A/deg     | A s^2/deg   |

The factor C = 1000 of the velocity PID exists because the message transports its gains in [mA/(deg/s)].
In C++: `PID::get(PID::Gain::P)`, and the units are given by `PID::unit(type, gain)`.

### 3.2 From floating point to the payload (the sender)

1. Choose `KS`: the largest value in [0, 15] such that `max(|kp|, |ki|, |kd|) * C * pow(2, KS) < 32768`.
   If no value fits, `KS = 0` and the gains are saturated.
2. Compute each gain as `k = trunc(gain * C * pow(2, KS))`, saturated into `int16_t`.

In C++: `PID::load(type, kp, ki, kd)` does both steps and returns `false` if it saturates.
`PID::load(type, kp, ki, kd, ks)` uses a given `KS`.

Things to know:

- the conversion truncates toward zero, it does not round. It has always been so, and the code keeps it to emit the same values.
- there is a single `KS` for the three gains: a gain much smaller than the largest one loses resolution and may become 0.
  For example, kp = 20 A/(deg/s) needs KS = 0, so ki = 0.0001 A/deg becomes 0. `canpayloadof` warns about it.
- the resolution of a gain is `pow(2, -KS) / C`: with KS = 15 it is about 3.05e-5 for the current PID and 3.05e-8 for the velocity PID.


## 4. `SET_MOTOR_CONFIG`

It does not contain floating point values: the integers are transported as they are.

| Byte | Field         | Type      | Notes |
|------|---------------|-----------|-------|
| 1    | `FLAGS`       | `uint8_t` | bit 0 rotor encoder, bit 1 hall, bit 2 temperature sensor, bit 3 encoder index, bit 4 speed encoder, bit 5 verbose |
| 2-3  | `ROTENCRES`   | `int16_t` | resolution of the rotor encoder |
| 4-5  | `ROTINDEXOFF` | `int16_t` | offset of the rotor encoder index |
| 6    | `POLES`       | `uint8_t` | number of poles (not of pole pairs): the MBD boards use `POLES >> 1` as pole pairs |
| 7    | `ENTLR`       | `uint8_t` | encoder tolerance |

Open point: neither the document nor the embot code tell the units of `ROTINDEXOFF` and `ENTLR`.


## 5. Examples

They are produced by `canpayloadof`, so with the float32 arithmetic of the boards.

| Input                                                   | KS | `data[0..7]`                |
|---------------------------------------------------------|----|-----------------------------|
| current PID kp = 7.0, ki = 1.0, kd = 2.0                | 12 | `65 00 70 00 10 00 20 0C`   |
| current PID kp = 5.0, ki = 2000, kd = 0                 | 4  | `65 50 00 00 7D 00 00 04`   |
| velocity PID kp = 0.05, ki = 1.2, kd = 0, motor 1       | 4  | `E9 20 03 00 4B 00 00 04`   |
| current limits 2.5 A, 5.0 A, 3.0 A                      | -  | `48 00 C4 09 88 13 B8 0B`   |
| motor config encoder + index, 4096, 0, 8 poles, 0       | -  | `77 09 00 10 00 00 08 00`   |


## 6. The tool `canpayloadof`

It uses the very same classes of the boards:

- it forms the frame with `MSG::Sender::form()`,
- it obtains the effective values by parsing the frame back with `MSG::Receiver::parse()`, so they are exactly those used by a board,
- it prints what `MSG::Info::to_string()` prints on the receiving board.

### 6.1 Build

From this folder's parent (`embot/prot/can/test`):

    cmake -S . -B build -DICUB_FWSH=~/rob/icub-firmware-shared
    cmake --build build
    ctest --test-dir build

`ICUB_FWSH` is the folder of icub-firmware-shared (it holds `embot/core`). If omitted, it is searched beside icub-firmware.

### 6.2 Usage

Without values, it tells what the message needs:

    > canpayloadof --cls pollingMotorControl --cmd SET_CURRENT_PID
    --cmd SET_CURRENT_PID needs: --kp float [V/A] --ki float [V/(A s)] --kd float [V s/A]
      optional: --ks int [0..15] (default auto) --motor 0|1 (default 0) --from addr [0..15] (default 0) --to addr [0..15] (default 1)

With the values, it prints the payload and the effective values:

    > canpayloadof --cls pollingMotorControl --cmd SET_CURRENT_PID --kp 7.0 --ki 1.0 --kd 2.0
    SET_CURRENT_PID: payload = [65 00 70 00 10 00 20 0C]
      corresponding to kp = 7 V/A, ki = 1 V/(A s), kd = 2 V s/A   (ks = 12)
      frame: id = 0x001 (from 0 to 1), size = 8
      Info::to_string() on the receiver: set<CURRENT_PID = {CURR (kp, ki, kd, ks) = (28672, 4096, 8192, 12) -> (kp, ki, kd) = (7 V/A, 1 V/(A s), 2 V s/A)}, MotIndex::one>

It also decodes a payload:

    > canpayloadof --decode "E9 20 03 00 4B 00 00 04"
    SET_VELOCITY_PID: payload = [E9 20 03 00 4B 00 00 04]
      corresponding to kp = 0.05 A/(deg/s), ki = 1.2 A/deg, kd = 0 A s^2/deg   (ks = 4)
      Info::to_string() on the receiver: set<VELOCITY_PID = {VEL (kp, ki, kd, ks) = (800, 19200, 0, 4) -> (kp, ki, kd) = (0.05 A/(deg/s), 1.2 A/deg, 0 A s^2/deg)}, MotIndex::two>

Other notes:

- `--msg` is an alias of `--cmd`; `--cls` is `pollingMotorControl` if omitted.
- the flags of `SET_MOTOR_CONFIG` are given as a list (`--flags encoder,index`), as a number (`--flags 0x09`) or as `none`.
- it warns when a value is saturated, when a gain becomes 0 because of the common `KS`, and when `--poles` is odd.

### 6.3 How to add a message

Every message is an `Entry` of `registry()` in `canpayloadof.cpp`:

- the list of its parameters w/ name, type, unit and default (`nullptr` = mandatory),
- a former, which reads the parameters, fills `MSG::Info` and calls `MSG::Sender::form()`,
- a describer, which calls `MSG::Receiver::parse()` and gives the effective values and `MSG::Info::to_string()`.

The PID messages use the templates `formPID<MSG, PIDtype>` and `describePID<MSG>`, so `SET_POS_PID` needs only one more `Entry`.
For the periodic messages the class has its CMD in the CAN ID instead of `data[0]`: the decoder will need the ID as well
(e.g. `--decode "id:payload"`).


## 7. The change to `to_string()`

To print the effective values on the board as well, `embot_prot_can_motor.h` has:

- `PID::unit(PIDtype, Gain)`: the unit of each gain,
- `PID::to_string()`: it prints the `int16_t` values and also the effective floats w/ their units,
- `CurrentLimits::to_string()`: it prints the currents in [mA] and also in [A].

So `Message_SET_CURRENT_PID::Info::to_string()` on the amcmj1 prints the same values that `canpayloadof` prints.

`canpayloadof` does not depend on this change: it builds also against robotology devel as it is. In that case its line
`Info::to_string() on the receiver` is exactly what a board running devel prints (only the `int16_t` values), e.g.:

    set<CURRENT_PID = {CURR (kp, ki, kd, ks) = (38, 6, 0, 5)}, MotIndex::one>

Note: `to_string()` uses `snprintf()` w/ `%g`, so on the target the C library must support the formatting of floats
(it does w/ the standard library of Arm Compiler 6; with microlib or newlib-nano it may need to be enabled).


## 8. Errata of `TSD-ICUBUNIT-canprotocol-motorboards.docx`

- `SET_MOTOR_CONFIG`: the CMD column says `0x77` / `0xF9`, it must be `0x77` / `0xF7`.
- `SET_MOTOR_CONFIG`: the format of the payload lacks the line "M is either 0x00 (when motor m is 0) or 0x80 (when motor m is 1)".
- `SET_CURRENT_PID` and `SET_VELOCITY_PID`, notes: "The KI is hence ... and the KP [...]" must say KD.
- the document tells how to go from the payload to floating point but not the inverse: section 3.2 of this note could be added.
