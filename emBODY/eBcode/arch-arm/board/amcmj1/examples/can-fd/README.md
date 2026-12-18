# can-fd for the cm4 of the amcmj1

Firmware which tests CAN FD in `embot::hw::can` together w/ the tab `canfd` of `tools/canpanel`. The test is the one of the amcbldc
(`board/amcbldc/examples/can-fd/src/canfd_test.h/.cpp`). It runs on the cm4, which is the master as in `appl.gateway.01`, and it
starts at `0x08100000`, w/out loader: **it overwrites what is there**, e.g. `amc.gtw`. Keep the motor power off.

It does not start the cm7, so the application of the cm7 can stay in flash. If the option byte `BCM7` is enabled the cm7 starts by
itself: the red led is on, and the application of the cm7 must not use the CAN.

1. Build and load `proj/amcmj1-can-fd.uvprojx`. It uses the same libraries of the cm4 target of `appl.gateway.01`.
2. The green led blinks at 1 Hz. If it blinks at 10 Hz, CAN FD has not started.
3. The address is always 3. The discovery finds an `amcmj1_mot` w/ application 0.1.0.
4. Tab `canfd`, data rate 1, then 2, 4 and at last 5. The panel changes the data rate of the board, which restarts at once.
