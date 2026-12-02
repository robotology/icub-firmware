# test/host: the rules of amc.gtw on a PC

The parts of `appl.gateway.01` that have no hardware are compiled and tested on a PC, with small stubs of the embot headers
(`stub/`):
- `amcmj1_gwlink.cpp`: the commands, rpc and state frames of the Speedgoat link, and `commandsrecent()` (the commands socket
  in use, which the operations of the bench check);
- `amcmj1_motdriver.cpp`: the macromotor (pids, setup, control mode, setpoints, watchdog, emulation of amc.mot);
- `amcmj1_posdriver.cpp`: the position sensor, in its emulated version (the state frame carries it in its sixth ROP);
- `amcmj1_cubedriver.cpp`: the driver of the CubeMars w/ the CAN of `stub/embot_hw_can.h` (the frames are collected): the MIT
  of the bench (`OPcubeMIT`) and the servo setpoints sent again every repeatms, the watchdog, the take over of the command
  packets (`test_cubedriver.cpp`);
- `dictionary.amcmj1.cpp`: compiled, so that `TETHER_VALIDATE()` checks the Dictionary (IDs, names, sizes);
- `tether_pcgateway.cpp`: amc.gtw on the PC for the CubeMars and the PX3Q: the real TETHER (`embot/svc`), the real Dictionary
  and the real drivers of the CubeMars and of the PX3Q on UDP sockets of linux, w/ a small model of the motor and one of the
  sensor (id 0x7F: the acks, then three sines at the rate it was given). `test_cubelink.py` and `test_paxlink.py` test the
  tether links of the bench panels (`host/emul/cubemars/cubelink.py`, `host/emul/paxini/paxlink.py`) against it; the panels
  themselves can be tried on it too.

On Ubuntu 24.04 / 26.04 (WSL2 or native), once: `sudo apt install g++ python3` (g++ 13 on 24.04, 15 on 26.04; g++ 11
or later is enough). On Windows: in WSL2, or w/ the g++ of MSYS2 (the sanitizers `-fsanitize=...` are not there: leave
them out). From the folder `appl.gateway.01`:

```bash
E=../../../../embot/svc              # emBODY/eBcode/arch-arm/embot/svc
g++ -std=c++20 -Wall -Wextra -Itest/host/stub -Isrc -I$E test/host/test_gwlink.cpp src/amcmj1_gwlink.cpp src/amcmj1_motdriver.cpp src/amcmj1_posdriver.cpp -o test_gwlink && ./test_gwlink
g++ -std=c++20 -Wall -Wextra -Itest/host/stub -Isrc -I$E test/host/test_cubedriver.cpp src/amcmj1_cubedriver.cpp -o test_cubedriver && ./test_cubedriver
g++ -std=c++20 -fsyntax-only -Wall -Itest/host/stub -Isrc -I$E src/dictionary.amcmj1.cpp
SRC="src/dictionary.amcmj1.cpp src/amcmj1_cubedriver.cpp src/amcmj1_paxdriver.cpp src/amcmj1_gwlink.cpp src/amcmj1_motdriver.cpp src/amcmj1_posdriver.cpp $E/embot_svc_tether_SharedVariables.cpp $E/embot_svc_tether_theRPCmanager.cpp $E/embot_svc_tether_theSTRmanager.cpp"
g++ -std=c++20 -O1 -Itest/host/stub -Isrc -I$E test/host/tether_pcgateway.cpp $SRC -o tether_pcgateway
python3 test/host/test_cubelink.py ./tether_pcgateway
python3 test/host/test_paxlink.py ./tether_pcgateway
```

Expected: `32/32 gateway checks passed`, `14/14 cubedriver checks passed`, no error from the Dictionary, `20/20 cubelink
checks passed`, `14/14 paxlink checks passed`.

`tether_pcgateway` by hand, to try the panel or `embot-tether` w/out a board (the panel needs Python w/ tkinter):

```bash
./tether_pcgateway 16666 17777 7777 15001       # rpc 16666, stream from 17777 to the host port 7777, commands 15001
python3 host/emul/cubemars/cubemars_panel.py --backend tether --board 127.0.0.1 --board-port 16666
python3 host/emul/paxini/px3q_panel.py --backend tether --board 127.0.0.1 --board-port 16666
embot-tether rpc --ip 127.0.0.1 --port 16666
```

In WSL2 the panel opens on Windows w/ WSLg (Windows 11).
