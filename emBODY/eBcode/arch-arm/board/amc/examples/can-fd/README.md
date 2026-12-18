
# can-fd for the cm7 of the amc

Firmware which tests CAN FD in `embot::hw::can` together w/ the tab `canfd` of `tools/canpanel`. The test is the one of the amcbldc
(`board/amcbldc/examples/can-fd/src/canfd_test.h/.cpp`). It uses `CAN::one`, the only one enabled on the cm7.

It stays in the partition of the application, at `0x08060000`: **it replaces the application of the cm7**, whereas eLoader and eUpdater
are not touched and the normal application can be restored w/ FirmwareUpdater. The cm4 is held by the eLoader: its application does not run.
Keep the motor power off.

1. Build and load `proj/amc-can-fd.uvprojx`, then power cycle. The eUpdater runs for its usual time and then it starts the firmware.
2. The led of the normal application blinks at 1 Hz. If it blinks at 10 Hz, CAN FD has not started.
3. The address is always 2. The discovery finds a `board type 253` (generic) w/ application 0.1.0.
4. Tab `canfd`, data rate 1, then 2, 4 and at last 5. The panel changes the data rate of the board, which restarts at once.

If the firmware does not start after the eUpdater, set the default process of the board to eApplication w/ FirmwareUpdater.
