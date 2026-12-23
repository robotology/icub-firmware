

This library just wraps what in lwip is used for a ETH network interface. You must provide a proper  `lwipopts.h` file that in our case enables:

- UDP up to 6 sockets;
- 12K bytes for packets, that holds up to 9 packets maximum size before you process and release them

Obviously, you must then provide for an implementation of a HW network interface and for the calls of`lwip`.



However, the above is already done so that it can used in an `embot` project. There are functions in `embot::hw::lwip` that allow a simplified use of `lwip` and in `embot::net::lwip` there is a network interface for `lwip` that works w/ latest HAL versions of a STM32H7 and of a STM32N6 MPU. You also need a proper `embot::hw::eth::bsp` that does low level ETH initialization for the board. You can refer to the one for the `amcmj1` (switch, RMII) or for the `stm32n6570dk` (PHY, RGMII).

So, to use all that you must:

- include `lib/lwip.6udp.9pkt.cm7.lib` or its `cm4` variant in a project
- or `lib/lwip.8udp.tx8k.cm7.lib` / `cm4` (targets `lwip-<core>-8udp-tx8k` of `lwip.uvprojx`): 8 UDP sockets, a TX heap of
  8 KB and a pbuf pool of 2 (`MEMP_NUM_UDP_PCB=8 MEM_SIZE=8192 PBUF_POOL_SIZE=2`). the csolution of `proj/lwip.csol` makes
  the same configuration as `lib/lwip.csol.8udp.tx8k.<core>.lib`
- or `lib/lwip.8udp.tx8k.cm55.lib` (target `lwip-cm55-8udp-tx8k`): the same configuration for the Cortex-M55 of the STM32N6
- add the following paths (sadly lwip dos not allow to have a single inclusion path with a single `lwip.h` file):
  - `LwIP\src\include`;
  - `LwIP\system`;
  - `cfg` to see `lwipopts.h`.
- add the files `embot_net_lwip.cpp` and `embot_hw_lwip.cpp` and the `embot::hw::eth::bsp` low level ETH initialization for the board you are using.





