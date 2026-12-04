#!/usr/bin/env python3
"""
The CAN link of the CubeMars panel (cubelink.CanLink) against cubemars_emulator.py, in one process on a virtual bus of
python-can: no hardware, no GUI. It needs python-can (requirements.txt of host).

    py test_cubelink_can.py          (Windows)          python3 test_cubelink_can.py          (Linux)

It checks: as master, the feedback and its history (what the dial and the plots of the panel show), a velocity command
that the motor follows, the target of a position command, of a MIT w/ Kp > 0 and w/out it, STOP; as listener, the feedback
and the commands of the master decoded w/out transmitting, the target seen on the bus, that a listener refuses to transmit;
a second master detected; the "saturated" position of the status frame (+-3200 deg).
"""

import struct
import time

import can

import cubelink
import cubemars_emulator as ce

CHANNEL = "cube-test"
DEVID = 0x68
passed = 0
total = 0


def check(cond, what):
    global passed, total
    total += 1
    passed += bool(cond)
    print(f"  {'PASS' if cond else 'FAIL'}  {what}")


def main():
    ebus = can.Bus(interface="virtual", channel=CHANNEL)
    emu = ce.AK70(ebus, devid=DEVID, feedback_hz=100)
    emu.start()
    time.sleep(0.2)

    mbus = can.Bus(interface="virtual", channel=CHANNEL)
    lbus = can.Bus(interface="virtual", channel=CHANNEL)
    master = cubelink.CanLink(mbus, DEVID)
    listener = cubelink.CanLink(lbus, DEVID, listen=True)
    try:
        time.sleep(0.5)
        s = master.snapshot(since=time.time() - 1.0)
        check(s["motor"] is not None and len(s["samples"]) > 20, f'master: feedback w/out commands, {len(s["samples"])} samples in 1 s')
        check(all(a[0] <= b[0] for a, b in zip(s["samples"], s["samples"][1:])), "master: the samples are in time order")
        check(s["target"] is None, "master: no target before a position command")

        # velocity: 90 deg/s
        master.servo("velocity", 90.0 * cubelink.ERPM_PER_DEGS)
        time.sleep(1.5)
        s = master.snapshot(since=time.time() - 0.3)
        vel = sum(h[2] for h in s["samples"]) / max(1, len(s["samples"]))
        check(abs(vel - 90.0) < 10.0, f"master: velocity followed, {vel:.1f} deg/s")
        check(s["target"] is None, "master: a velocity command has no target")
        ls = listener.snapshot(since=time.time() - 1.0)
        check(len(ls["samples"]) > 20, f'listener: feedback decoded, {len(ls["samples"])} samples in 1 s')
        check(ls["buscmd"].startswith("velocity 90.0"), f'listener: the command of the master decoded: "{ls["buscmd"]}"')
        check(ls["buscount"] > 10, f'listener: the keepalive of the master seen, {ls["buscount"]} commands')
        check(master.snapshot()["warning"] == "", "master: no warning while the other one only listens")

        # position-velocity to 180 deg: the target
        master.servo("posvel", 180.0, 180.0 * cubelink.ERPM_PER_DEGS, 720.0 * cubelink.ERPM_PER_DEGS)
        time.sleep(0.2)
        check(master.snapshot()["target"] == 180.0, f'master: target of posvel {master.snapshot()["target"]}')
        ls = listener.snapshot()
        check(ls["target"] is not None and abs(ls["target"] - 180.0) < 0.01, f'listener: target seen on the bus {ls["target"]}')
        check(ls["buscmd"].startswith("position 180.0 deg at 180.0 deg/s"), f'listener: "{ls["buscmd"]}"')

        # MIT: a spring to 30 deg has a target, a velocity loop has none
        r = cubelink.DEG
        master.mit(10.0, 0.5, 30.0 / r, 0.0, 0.0)
        time.sleep(0.2)
        check(abs(master.snapshot()["target"] - 30.0) < 1e-6, "master: MIT w/ Kp > 0 has a target")
        ls = listener.snapshot()
        check(ls["buscmd"].startswith("MIT ") and abs(ls["target"] - 30.0) < 0.05,
              f'listener: MIT decoded, target {ls["target"]:.3f} deg (16 bit quantization)')
        master.mit(0.0, 1.0, 0.0, 90.0 / r, 0.0)
        time.sleep(0.2)
        check(master.snapshot()["target"] is None and listener.snapshot()["target"] is None, "MIT w/ Kp = 0: no target")

        # a listener never transmits
        try:
            listener.servo("velocity", 1000.0)
            ok, text = False, "no error"
        except cubelink.LinkError as e:
            ok, text = "listen only" in str(e), str(e)
        check(ok, f"listener: refuses to transmit ({text})")

        # STOP
        master.servo("posvel", 90.0, 90.0 * cubelink.ERPM_PER_DEGS, 360.0 * cubelink.ERPM_PER_DEGS)
        time.sleep(0.1)
        master.stop()
        time.sleep(0.2)
        s = master.snapshot()
        check(s["target"] is None and not s["keepalive"], "master: STOP clears the target and the keepalive")
        check(listener.snapshot()["buscmd"] == "disable", f'listener: "{listener.snapshot()["buscmd"]}"')

        # a second master on the bus
        obus = can.Bus(interface="virtual", channel=CHANNEL)
        other = cubelink.CanLink(obus, DEVID)
        other.servo("velocity", 0.0)
        time.sleep(0.2)
        other.close()
        obus.shutdown()
        check("another master" in master.snapshot()["warning"], f'master: "{master.snapshot()["warning"]}"')

        # the position of the status frame at its limit
        emu.stop()
        time.sleep(0.2)
        raw = can.Bus(interface="virtual", channel=CHANNEL)
        raw.send(can.Message(arbitration_id=(ce.F_STATUS << 8) | DEVID, is_extended_id=True,
                             data=struct.pack(">hhhbB", 32000, 0, 0, 25, 0)))
        time.sleep(0.2)
        s = listener.snapshot()
        check(s["saturated"] and abs(s["motor"][1] * r - 3200.0) < 1e-6, "listener: 3200 deg is saturated")
        raw.send(can.Message(arbitration_id=(ce.F_STATUS << 8) | DEVID, is_extended_id=True,
                             data=struct.pack(">hhhbB", 1234, 0, 0, 25, 0)))
        time.sleep(0.2)
        check(not listener.snapshot()["saturated"], "listener: 123.4 deg is not saturated")
        raw.shutdown()
    finally:
        master.close()
        listener.close()
        emu.stop()
        for b in (mbus, lbus, ebus):
            b.shutdown()
    print(f"{passed}/{total} cubelink can checks passed")
    return 0 if passed == total else 1


if __name__ == "__main__":
    raise SystemExit(main())
