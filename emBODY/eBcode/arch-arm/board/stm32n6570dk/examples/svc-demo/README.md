# svc-demo

The services `embot::svc` on the **STM32N6570-DK** (STM32N657X0, Cortex-M55 @ 600 MHz), on RTX, around the UDP echo of the example
`udp-echo`. The Dictionary of TETHER is very small: for an example of every kind of variable and operation see the `amcmj1-svc-demo`.

| Port | Service | What |
|---|---|---|
| 666 | `tECHO` | it sends every packet back, w/ the first byte changed to `-` |
| 6666 | `theTETHERservice`, rpc | the host reads, writes and runs what is in the Dictionary |
| 7777 | `theTETHERservice`, stream | the variables chosen by the host, sent periodically |
| 9999 | `theLogger` | the lines of `embot::core::print()`, which also go to the ITM |
| - | `theReporter` | the reports of the application: they are printed, so they are on the ITM and in the log |
| - | `theLEDmanager` | LED one (LD1, green) pulses at 1 Hz, LED two (LD2, red) is of the host |

## The Dictionary

| Variable | Type | Access | What |
|---|---|---|---|
| `IDtimeoflife` | `uint64_t` | RO | time in us |
| `IDechoSTATS` | `{rxframes, txframes}` | RO | counters of the echo |
| `IDlink` | `{up, fullduplex, mbps}` | RO | the link of the ethernet |
| `IDgain` | `float` | RW | amplitude of `IDsignal` |
| `IDsignal` | `float` | RO | a sine at 1 Hz, to be plotted |

| Operation | Argument | What |
|---|---|---|
| `OPled` | `bool` | LED two on or off |
| `OPwarn` | - | a report w/ severity warning |
| `OPfault` | - | a HardFault on purpose, see below |

It is in `src/dictionary.h` and `src/dictionary.cpp`: a new variable or operation is one line in a table, and the host sees it w/ no changes.

## Build

The libraries are those of the example `udp-echo`: see its README if they are missing. Then build
`proj/stm32n6570dk.svc-demo.uvprojx`. Debug as in the example `os-blink`.

## Try it

Board `10.0.1.99`, PC `10.0.1.104`, as for the amcmj1: do not connect the two boards to the same network. The host tools are installed
once per clone: see `embot/svc/host/quick.startup.md`. In three PowerShell windows, each one w/ the Python environment active
(`& $HOME\venvs\icub-firmware\Scripts\Activate.ps1`) and in the folder `host` of this example:

```powershell
embot-logger --ip 10.0.1.99         # http://localhost:8090
embot-tether rpc --ip 10.0.1.99     # http://localhost:8080
embot-tether str --ip 10.0.1.99     # http://localhost:8081
```

In the page of rpc, or at the prompt of `embot-tether rpc --ip 10.0.1.99 --cli`:

```
ask<IDlink>
ask<IDechoSTATS>
run[+ack]<OPled, true>
run[+ack]<OPwarn>
set[+ack]<IDgain, 2.5>
set[+ack]<MGstreamADD, IDsignal>; set[+ack]<MGstreamSTART, 20>
set[+ack]<MGstreamSTOP>
```

The button USER1 gives a report from its ISR: in the log it has `isr` in place of the name of the thread. For the echo use
`python ..\..\udp-echo\host\udp-echo-test.py`: then `IDechoSTATS` changes.

### The record of a fault

1. `run[+ack]<OPfault>`: the board replies, then within one second tALIVE executes an undefined instruction. `HardFault_Handler()` gives the
   registers to `theReporter`, which writes its record and stops. LED two is on and LED one is off;
2. stop the debug session and start it again, w/out a power cycle, then Run;
3. the first report is the fault, w/ the `pc` where it happened: `[fatal] previous run S13:m21:u147 (isr 3, -) ... pc 0x3418.... cause 0x00010000 ...`.
   It is printed again when the link is up, so that also the log receives it.

The record is in a region of the RAM (`RW_NOINIT` in the scatter file) that neither the startup nor the debugger writes. After a fault the
application stops and does not reset the mpu, because the code is in RAM and it would not start again.

