# can-fd

Firmware which tests CAN FD in `embot::hw::can` together w/ the tab `canfd` of `tools/canpanel`. It uses the real driver, the
real bsp and the RTOS. It is not the application of the board: **keep the motor power off**.

1. Build `proj/amcbldc-can-fd.uvprojx`. It stays in the partition of the application, so the bootloader is the usual one. Load
   it w/ the debugger, or load `bin/amcbldc.can-fd.hex` w/ the FirmwareUpdater.
2. The led blinks at 1 Hz. If it blinks at 10 Hz, CAN FD has not started. The discovery finds an amcbldc w/ application 0.1.0.
3. `python embot_can_panel.py`, tab `canfd`, data rate 1, then 2, 4 and at last 5. The panel changes the data rate of the board, which
   restarts. After a power off it is 1 again.
4. Load the application again.

The address is the one stored in the board. The messages are described in `src/canfd_test.h`.
