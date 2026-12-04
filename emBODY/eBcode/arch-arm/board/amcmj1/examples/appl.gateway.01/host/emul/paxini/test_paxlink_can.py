#!/usr/bin/env python3
"""
The CAN link of the PX3Q panel (paxlink.CanLink) against px3q_emulator.py, in one process on a virtual bus of python-can:
no hardware, no GUI. It needs python-can (requirements.txt of host).

    py test_paxlink_can.py          (Windows)          python3 test_paxlink_can.py          (Linux)

It checks: as master, ENABLE (stop, getVersion, setRate, start w/ their acks), the version, the rate, DISABLE, a new rate,
a negative ack (nak of the emulator), a missing ack (wrong id); as listener, the stream decoded w/out transmitting, and that
a listener refuses to transmit.
"""

import sys
import threading
import time

import can

import paxlink
import px3q_emulator as pe

CHANNEL = "px3q-test"
passed = 0
total = 0


def check(cond, what):
    global passed, total
    total += 1
    passed += bool(cond)
    print(f"  {'PASS' if cond else 'FAIL'}  {what}")


def expect_error(fn, *args, text=""):
    try:
        fn(*args)
    except (paxlink.LinkError, ValueError) as e:
        return text in str(e), str(e)
    return False, "no error"


def main():
    ebus = can.Bus(interface="virtual", channel=CHANNEL)
    emu = pe.PX3Q(ebus, devid=0x7F, version="v9.8.7", amplitude=(3, 3, 3), freq=(1, 2, 3))
    threading.Thread(target=emu.run, daemon=True).start()
    time.sleep(0.2)

    mbus = can.Bus(interface="virtual", channel=CHANNEL)
    lbus = can.Bus(interface="virtual", channel=CHANNEL)
    master = paxlink.CanLink(mbus, 0x7F, 1000)
    listener = paxlink.CanLink(lbus, 0x7F, 1000, listen=True)
    try:
        master.enable()
        s = master.snapshot()
        check(s["state"] == "running" and s["version"] == "v9.8.7", f'ENABLE: running, version {s["version"]}')
        time.sleep(1.5)
        s = master.snapshot()
        check(abs(s["rate"] - 1000.0) < 150.0, f'master: rate {s["rate"]:.0f} Hz')
        check(s["last"] is not None and max(abs(v) for v in s["last"][1:]) <= 3.01, 'master: the values within the amplitude')
        check(s["lost"] == 0, f'master: lost {s["lost"]}')
        sl = listener.snapshot()
        check(sl["state"] == "listening" and abs(sl["rate"] - 1000.0) < 150.0, f'listener: the same stream, {sl["rate"]:.0f} Hz')
        ok, why = expect_error(listener.enable, text="listen only")
        check(ok, f'listener: ENABLE refused ({why})')

        master.disable()
        time.sleep(1.2)
        check(master.snapshot()["state"] == "initialised" and master.snapshot()["rate"] == 0.0, 'DISABLE: initialised, no stream')

        master.init(0x7F, 200)
        master.enable()
        time.sleep(1.5)
        r = master.snapshot()["rate"]
        check(abs(r - 200.0) < 40.0, f'INIT 200 Hz, ENABLE: {r:.0f} Hz')
        master.disable()

        emu.nak = {pe.OP_SETRATE}
        ok, why = expect_error(master.init, 0x7F, 500, text="negative ack")
        check(ok and master.snapshot()["state"] == "error", f'a nak of the sensor: error ({why})')
        emu.nak = set()

        ok, why = expect_error(master.init, 0x10, 1000, text="no ack")
        check(ok and master.snapshot()["state"] == "error", f'id 0x10: no PX3Q there ({why})')
        master.init(0x7F, 1000)
        master.enable()
        check(master.snapshot()["state"] == "running", 'back to 0x7F: running again')
        master.disable()
    finally:
        master.close()
        listener.close()
        emu.stop_evt.set()
        for b in (mbus, lbus):
            b.shutdown()
    print(f"{passed}/{total} paxlink can checks passed")
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
