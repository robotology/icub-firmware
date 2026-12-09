#!/usr/bin/env python3
"""
The tether link of the PX3Q panel (host/emul/paxini/paxlink.py, BoardLink) against tether_pcgateway: amc.gtw on the PC, w/ the
real TETHER, the real Dictionary and the real driver of the PX3Q, and a model of the sensor (id 0x7F). no board, no CAN, no GUI.

    python3 test_paxlink.py ./tether_pcgateway

It checks: the browse, OPpaxENABLE (init, then start when the ack arrives), the values and the rate from IDpaxTORQUE, OPpaxINIT
refused while running, OPpaxDISABLE, a new rate, a wrong id (the sensor does not answer: error), and ENABLE again after it.
"""

import os
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_HOST = os.path.normpath(os.path.join(_HERE, '..', '..', 'host'))
sys.path.insert(0, os.path.join(_HOST, 'emul', 'paxini'))
import paxlink                  # noqa: E402  (it finds tetherclient.py)

RPC, STR, HOST, CMD = 16666, 17777, 17778, 15001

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


def wait_state(link, state, seconds=1.0):
    t = time.time() + seconds
    while time.time() < t:
        if link.snapshot()["state"] == state:
            return True
        time.sleep(0.05)
    return False


def main():
    board = subprocess.Popen([sys.argv[1], str(RPC), str(STR), str(HOST), str(CMD), '120'], stdout=subprocess.PIPE, text=True)
    time.sleep(0.5)
    try:
        link = paxlink.BoardLink('127.0.0.1', RPC)
        check(wait_state(link, "off"), 'browse, then IDpaxSTATUS: off')
        time.sleep(0.6)
        check(link.snapshot()["cfg"] == (0x7F, 1000), f'IDpaxCFG: the defaults (0x7F, 1000 Hz): {link.snapshot()["cfg"]}')

        link.enable()
        check(wait_state(link, "running"), 'OPpaxENABLE: init, then start when the ack arrives: running')
        time.sleep(1.5)
        s = link.snapshot()
        check(abs(s["rate"] - 1000.0) < 100.0, f'the rate from the counter of IDpaxTORQUE: {s["rate"]:.0f} Hz')
        check(s["last"] is not None and max(abs(v) for v in s["last"][1:]) <= 3.01, f'the values: {s["last"][1:] if s["last"] else None}')
        check(len(s["samples"]) >= 20, f'{len(s["samples"])} points for the plot in 1.5 s at 20 Hz')

        ok, why = expect_error(link.init, 0x7F, 500, text="running or busy")
        check(ok, f'OPpaxINIT while running: nak ({why})')
        ok, why = expect_error(link.init, 0x7F, 333, text="multiple of 4")
        check(ok, f'ratehz 333: refused by the link ({why})')

        link.disable()
        check(wait_state(link, "initialised"), 'OPpaxDISABLE: initialised')
        time.sleep(1.5)
        check(link.snapshot()["rate"] == 0.0, 'no stream: rate 0')

        link.init(0x7F, 200)
        time.sleep(0.6)
        link.enable()
        check(wait_state(link, "running"), 'OPpaxINIT 200 Hz, then ENABLE: running')
        time.sleep(1.5)
        r = link.snapshot()["rate"]
        check(abs(r - 200.0) < 30.0, f'the new rate: {r:.0f} Hz')
        link.disable()
        wait_state(link, "initialised")

        link.init(0x10, 1000)
        check(wait_state(link, "error"), 'OPpaxINIT w/ id 0x10: no PX3Q there, no ack: error')
        link.init(0x7F, 1000)
        time.sleep(0.6)
        link.enable()
        check(wait_state(link, "running", 2.0), 'back to 0x7F, ENABLE: running again')
        link.disable()
        link.close()
    finally:
        board.terminate()
    print(f'{passed}/{total} paxlink checks passed')
    return 0 if passed == total else 1


if __name__ == '__main__':
    sys.exit(main())
