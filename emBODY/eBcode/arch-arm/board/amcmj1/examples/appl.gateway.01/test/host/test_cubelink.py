#!/usr/bin/env python3
"""
The link of the CubeMars panel (host/emul/cubemars/cubelink.py, BoardLink) against tether_pcgateway: amc.gtw on the PC, w/ the
real TETHER, the real Dictionary and the real driver of the CubeMars. no board, no CAN, no GUI.

    python3 test_cubelink.py ./tether_pcgateway

It checks: the browse, ENABLE, the MIT of the bench (OPcubeMIT) w/ its keepalive, the limits (nak beyond IDcubeLIMITS,
OPcubeLIMITS refused while enabled), the watchdog when the keepalive stops, the servo, another client that changes the
setpoint (the link stops its keepalive and warns), the commands socket in use (the bench refused), STOP and DISABLE.
"""

import math
import os
import socket
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_HOST = os.path.normpath(os.path.join(_HERE, '..', '..', 'host'))
sys.path.insert(0, os.path.join(_HOST, 'emul', 'cubemars'))
sys.path.insert(0, os.path.join(_HOST, 'shared'))
import cubelink                 # noqa: E402  (it finds tetherclient.py)
import tetherclient as tc       # noqa: E402
import amc_gtw as gw            # noqa: E402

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
    except (cubelink.LinkError, ValueError) as e:
        return text in str(e), str(e)
    return False, "no error"


def main():
    board = subprocess.Popen([sys.argv[1], str(RPC), str(STR), str(HOST), str(CMD), '120'], stdout=subprocess.PIPE, text=True)
    time.sleep(0.5)
    try:
        link = cubelink.BoardLink('127.0.0.1', RPC)
        check(link.rpc.has('OPcubeMIT') and link.rpc.has('IDcubeBENCH'), 'browse: OPcubeMIT and IDcubeBENCH in the Dictionary')

        link.enable()
        time.sleep(0.3)
        check(link.snapshot()['board']['state'] == 'running', 'ENABLE: the board is running')

        lim = link.limits()
        check(abs(lim['vel'] - 10.0) < 1e-6 and abs(lim['kp'] - 25.0) < 1e-6, 'IDcubeLIMITS read: the defaults (kp 25, vel 10)')

        link.mit(0.0, 2.0, 0.0, 2 * math.pi, 0.0)
        time.sleep(0.4)
        mit = link.rpc.ask('IDcubeMIT')
        check(abs(mit['vel'] - 2 * math.pi) < 1e-4 and abs(mit['kd'] - 2.0) < 1e-6, 'OPcubeMIT: IDcubeMIT holds it once active')
        m = link.snapshot()['motor']
        check(m is not None and abs(m[2] - 2 * math.pi) < 0.2, f'the model of the motor follows: vel {m[2] if m else None}')

        wd0 = link.snapshot()['board']['watchdogs']
        time.sleep(1.0)
        check(link.snapshot()['board']['watchdogs'] == wd0 and link.snapshot()['keepalive'], '1 s w/ the keepalive: no watchdog stop')

        ok, why = expect_error(link.mit, 0.0, 2.0, 0.0, 20.0, 0.0, text='out of')
        check(ok, f'vel 20 rad/s beyond the limits: refused by the link ({why})')
        r = None
        try:
            link.rpc.run('OPcubeMIT', '{kp=0, kd=2, pos=0, vel=20, torque=0}')
        except tc.TetherError as e:
            r = str(e)
        check(r is not None and 'IDcubeLIMITS' in r, f'and by the board: {r}')
        ok, why = expect_error(link.setlimits, 25, 3, 12.56, 30, 3, text='disable it first')
        check(ok, f'OPcubeLIMITS while enabled: nak ({why})')

        # the keepalive stops: the board stops the motor
        with link.sendlock:
            link.keep = None
        time.sleep(0.3)
        check(link.snapshot()['board']['watchdogs'] == wd0 + 1, 'no keepalive: the watchdog of the board stops the motor')

        link.servo('velocity', 90.0 * 21.0)
        time.sleep(0.4)
        sv = link.rpc.ask('IDcubeSERVO')
        check(int(sv['packet']) == 3 and abs(sv['a'] - 1890.0) < 1e-3, 'OPcubeSERVO velocity 90 deg/s: IDcubeSERVO')
        m = link.snapshot()['motor']
        check(m is not None and abs(m[2] * 180 / math.pi - 90.0) < 5.0, 'the model follows the servo velocity')
        snap = link.snapshot(since=time.time() - 1.0)
        n = len(snap['samples'])
        check(n >= 12, f'the history for the dial and the plots: {n} samples in 1 s (IDcubeSTATE at 20 Hz)')
        check(snap['target'] is None, 'a velocity command has no target')
        link.servo('posvel', 90.0, 90.0 * 21.0, 360.0 * 21.0)
        check(link.snapshot()['target'] == 90.0, 'a position-velocity command: target 90 deg')

        # another client changes the setpoint
        other = tc.RpcClient('127.0.0.1', RPC)
        link.mit(0.0, 2.0, 0.0, 1.0, 0.0)
        time.sleep(0.3)
        other.run('OPcubeMIT', '{kp=0, kd=1, pos=0, vel=3, torque=0}')
        time.sleep(0.6)
        snap = link.snapshot()
        check('another client' in snap['warning'] and not snap['keepalive'], f'another client: "{snap["warning"]}"')
        other.close()

        # the Speedgoat sends command frames: the bench is refused
        link.enable()
        cmd = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        cmd.sendto(gw.mit_frame(0.0, 1.0, 0.0, 1.0, 0.0, 1), ('127.0.0.1', CMD))
        time.sleep(0.05)
        ok, why = expect_error(link.mit, 0.0, 2.0, 0.0, 1.0, 0.0, text='commands socket in use')
        check(ok, f'command frames from the Speedgoat: OPcubeMIT refused ({why})')
        ok, why = expect_error(link.servo, 'velocity', 1000.0, text='commands socket in use')
        check(ok, f'and OPcubeSERVO ({why})')
        cmd.close()
        time.sleep(0.25)                                # the window is cfg.watchdogms (100 ms)
        link.mit(0.0, 2.0, 0.0, 1.0, 0.0)
        check(link.snapshot()['keepalive'], 'no more command frames: the bench is accepted again')

        link.stop()
        time.sleep(0.3)
        check(link.snapshot()['board']['state'] == 'initialised' and not link.snapshot()['keepalive'], 'STOP: initialised, no keepalive')
        check(link.snapshot()['target'] is None, 'STOP: no target')
        ok, why = expect_error(link.mit, 0.0, 2.0, 0.0, 1.0, 0.0, text='not running')
        check(ok, f'MIT when not running: nak ({why})')
        link.setlimits(25.0, 3.0, 12.56, 20.0, 3.0)
        time.sleep(0.1)
        check(abs(link.limits()['vel'] - 20.0) < 1e-6, 'OPcubeLIMITS when stopped: vel 20 rad/s')
        link.enable()
        link.disable()
        time.sleep(0.2)
        check(link.snapshot()['board']['state'] == 'initialised', 'ENABLE then DISABLE: initialised')
        link.close()
    finally:
        board.terminate()
    print(f'{passed}/{total} cubelink checks passed')
    return 0 if passed == total else 1


if __name__ == '__main__':
    sys.exit(main())
