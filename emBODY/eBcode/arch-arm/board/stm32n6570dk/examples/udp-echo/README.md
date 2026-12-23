# udp-echo

The first application of `embot::net` on the **STM32N6570-DK** (STM32N657X0, Cortex-M55 @ 600 MHz), on RTX: the board replies to ping
and sends back the UDP packets that it receives on port 666. The code which uses the network is the same of the amcmj1: `theIPservice`
and `Socket`. What is new is below them.

| Layer | File |
|---|---|
| `embot::net::eth`: `theIPservice`, `Socket`, `Packet` | no changes |
| lwip | target `lwip-cm55-8udp-tx8k` of `lwip.uvprojx`, no changes in the code |
| `embot::hw::lwip`: driver of the MAC and its DMA | `embot_hw_lwip.cpp`: it now supports the STM32H7 and the STM32N6 |
| PHY RTL8211F | `embot_hw_chip_RTL8211.{h,cpp}` |
| bsp: pins, clocks, access rights of the DMA | `board/stm32n6570dk/bsp/embot_hw_eth_bsp_stm32n6570dk.cpp` |

## What it does

| Who | What |
|-----|------|
| `theIPservice` | its thread runs lwip and the ethernet. Every 100 ms it asks the PHY for the link and gives its speed to the MAC |
| `tECHO` | `embot::os::EventThread` which owns the `Socket` on port 666: it sends every packet back to its sender, w/ the first byte changed to `-` |
| `tREPORT` | `embot::os::PeriodicThread` at 1 s and low priority: it prints the link when it changes and the counters of the packets when they change |
| LEDs | LED one (LD1, green) pulses at 1 Hz, LED two (LD2, red) is on when there is no link |

## Network

The same of the amcmj1: board `10.0.1.99`, PC `10.0.1.104`, netmask `255.255.255.0`, MAC address `70:9A:0B:00:00:00`. So do not connect
the two boards to the same network. The cable can be connected at any time and at 10, 100 or 1000 Mbps.

## Build

The libraries are not in git: build them before the project.

| Order | Project | Target | Result |
|---|---|---|---|
| 1 | `libs/lowlevel/stm32hal/proj/stm32hal.n6.uvprojx` | `stm32n6570dk-v140` | `stm32hal.n6.stm32n6570dk.v140.lib` |
| 2 | `libs/highlevel/abslayer/cmsisrtx/proj/cmsisrtx.uvprojx` | `debug.cm55` | `cmsisrtx.debug.cm55.lib` |
| 3 | `libs/lowlevel/lwip/proj/lwip.uvprojx` | `lwip-cm55-8udp-tx8k` | `lwip.8udp.tx8k.cm55.lib` |
| 4 | `board/stm32n6570dk/examples/udp-echo/proj/stm32n6570dk.udp-echo.uvprojx` | `stm32n6570dk.udp-echo` | `obj/n6udpecho.axf` |

Debug and prints: as in the example `os-blink`, see its README.

## Test

Windows, PowerShell:

```powershell
ping 10.0.1.99

# one echo: it prints -ello
$u = New-Object System.Net.Sockets.UdpClient; $u.Client.ReceiveTimeout = 1000
[void]$u.Send([Text.Encoding]::ASCII.GetBytes("hello"), 5, "10.0.1.99", 666)
$ep = New-Object System.Net.IPEndPoint([Net.IPAddress]::Any, 0)
[Text.Encoding]::ASCII.GetString($u.Receive([ref]$ep))

# many echoes: it checks the replies and measures the round trip time
python host\udp-echo-test.py --size 1472 --num 10000
```

Linux: `ping 10.0.1.99`, `echo -n hello | nc -u -w1 10.0.1.99 666`, `python3 host/udp-echo-test.py`.

## If it does not work

`tREPORT` tells where to look:

| Link | MAC rx | MAC tx | crc errors | Where to look |
|---|---|---|---|---|
| DOWN | - | - | - | if the LEDs of the connector are on: the MDIO bus or the init of the PHY |
| UP | 0 | grows | 0 | the PC does not understand the board: the timing of the tx clock (`txclockspeed`, `txclockdelay` in the bsp), or the IP address and the firewall of the PC |
| UP | - | - | grows | the board does not understand the PC: the timing of the rx clock (`phycfg` in the bsp) |
| UP | grows | stays | 0 | the packets do not get to lwip: the DMA (`rifinit()` in the bsp) |

The timing matters only at 1000 Mbps. To know if it is the reason, set the network card of the PC to 100 Mbps full duplex and try again.

`MAC rx` counts only the packets sent to the address of the board, not the broadcast ones. `MAC tx` counts all of them.

## Notes

- The DMA of the ETH is a master with its own access rights (RIF): without `rifinit()` it cannot use the memory of the application, which 
  is secure.
- The DMA has two channels for each direction. We use only the first, but the HAL starts both: so there are 2 x 4 descriptors for rx and
  the pool has 12 buffers.
- The descriptors and the pool have their own regions at the end of the RAM (see the scatter file). The D-cache is off, so they need
  no maintenance.

