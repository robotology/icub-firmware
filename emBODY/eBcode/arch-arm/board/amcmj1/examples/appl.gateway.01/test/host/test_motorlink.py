#!/usr/bin/env python3
"""
The link of the macromotor panel (host/macromotor/motorlink.py) against tether_pcgateway: amc.gtw on the PC, w/ the real
TETHER, the real Dictionary and the real driver of the macromotor (amcmj1_motdriver.cpp, built w/ the emulation of amc.mot).
no board, no ICC, no GUI.

    python3 test_motorlink.py ./tether_pcgateway

It checks: the browse; a control mode before pids and setup (refused, w/ the reason); pids and setup w/ their read back;
the control mode alone (back to idle: watchdog); START = the mode and the setpoints at 50 Hz (the emulated motor follows); a new value while they run; the watchdog when they
stop; two requests in one frame (the second one: busy); another client that writes setpoints (the link stops its own and warns);
the commands socket in use (the bench refused, also the setpoints); STOP.
"""

import os
import socket
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_HOST = os.path.normpath(os.path.join(_HERE, '..', '..', 'host'))
sys.path.insert(0, os.path.join(_HOST, 'macromotor'))
sys.path.insert(0, os.path.join(_HOST, 'shared'))
import motorlink                # noqa: E402  (it finds tetherclient.py)
import tetherclient as tc       # noqa: E402
import amc_gtw as gw            # noqa: E402

RPC, STR, HOST, CMD = 16666, 17777, 17778, 15001

PIDS = {"curkp": 8.0, "curki": 2.0, "curkd": 0.0, "velkp": 0.5, "velki": 0.1, "velkd": 0.0}
SETUP = {"nominal": 1.0, "peak": 2.0, "overload": 3.0, "flags": 0x01, "poles": 7, "entlr": 0, "rotencres": 4096, "rotindexoff": 27}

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
    except motorlink.LinkError as e:
        return text in str(e), str(e)
    return False, "no error"


def main():
    board = subprocess.Popen([sys.argv[1], str(RPC), str(STR), str(HOST), str(CMD), '120'], stdout=subprocess.PIPE, text=True)
    time.sleep(0.5)
    try:
        link = motorlink.MotorLink('127.0.0.1', RPC)
        check(link.rpc.has('OPmotorTARGET') and link.rpc.has('IDmotorREPLY'), 'browse: the bench of the macromotor is in the Dictionary')

        time.sleep(0.2)
        snap = link.snapshot()
        check(snap['state'] is not None and motorlink.readiness_of(snap['state']) == 'unconfigured', 'at start: unconfigured')

        ok, why = expect_error(link.setmode, 'speedvoltage', text='pids and setup first')
        check(ok, f'speedvoltage before pids and setup: refused ({why})')

        check(link.setpids(PIDS) == 'ok', 'OPmotorPIDS: done')
        check(link.setsetup(SETUP) == 'ok', 'OPmotorSETUP: done')
        time.sleep(0.05)                                # the copies are written at the tick of 10 ms
        check(link.checkpids(PIDS) and link.checksetup(SETUP), 'IDmotorPIDS and IDmotorSETUP equal to what was sent')
        time.sleep(0.05)
        check(motorlink.readiness_of(link.snapshot()['state']) == 'ready', 'ready (the emulation has no calibration)')

        # the control mode alone: w/out setpoints the watchdog goes back to idle after 100 ms
        check(link.setmode('speedvoltage') == 'ok', 'OPmotorMODE speedvoltage alone: done')
        time.sleep(0.3)
        check(link.snapshot()['state']['controlmode'] == 0x00, 'w/out setpoints: idle again after 100 ms (watchdog)')
        link.start(90.0, 'speedvoltage')                # the mode and then the setpoints at once
        time.sleep(1.0)
        snap = link.snapshot()
        st = snap['state']
        check(st['controlmode'] == 0x0A and abs(st['velocity'] - 90.0) < 1.0, f'setpoints at 50 Hz: velocity {st["velocity"]:.2f} deg/s')
        check(snap['streamed'] > 30, f'setpoints sent in 1 s: {snap["streamed"]}')
        bench = link.rpc.ask('IDmotorBENCH')
        check(abs(bench['value'] - 90.0) < 1e-6 and bench['mode'] == 0x0A, 'IDmotorBENCH holds the setpoint')

        link.setvalue(-45.0)
        time.sleep(0.6)
        check(abs(link.snapshot()['state']['velocity'] + 45.0) < 1.0, 'a new value while they run: -45 deg/s')

        ok, why = expect_error(link.setpids, PIDS, text='not idle')
        check(ok, f'OPmotorPIDS while running: refused ({why})')

        # the setpoints stop: the watchdog of the macromotor (100 ms) goes back to idle
        time.sleep(0.25)                                # IDmotorSTATUS is read at ~5 Hz
        wd0 = link.snapshot()['status']['watchdogs']
        link._stop_stream()
        time.sleep(0.4)
        snap = link.snapshot()
        check(snap['state']['controlmode'] == 0x00 and snap['status']['watchdogs'] == wd0 + 1, 'the setpoints stop: idle after 100 ms (watchdog)')

        # another client writes setpoints: the link stops its own and warns
        link.start(30.0, 'speedvoltage')
        time.sleep(0.3)
        other = tc.RpcClient('127.0.0.1', RPC)
        for _ in range(5):
            other.run('OPmotorTARGET', '{value=60, mode=10}')
        time.sleep(0.6)
        snap = link.snapshot()
        check('another client' in snap['warning'] and snap['stream'] is None, f'another client: "{snap["warning"]}"')

        # a request still pending when another one arrives: busy. the gateway thread carries out a request between two
        # frames of the rpc, so two requests in the same frame: the second one finds the first still pending
        import ropcodec as rc
        rops = link.rpc.codec.parse_line('run[+ack]<OPmotorMODE, 0>') * 2
        with link.rpclock:
            fr = link.rpc.transact(rops)
        cmds = [r.cmd for r in fr.rops] if fr is not None else []
        texts = [rc.format_text(r.data) for r in fr.rops if r.cmd == rc.CMD.nak] if fr is not None else []
        check(cmds == [rc.CMD.ack, rc.CMD.nak] and 'busy' in ''.join(texts), f'two requests in one frame: ack, then nak "{"".join(texts)}"')
        time.sleep(0.05)
        req, rep = link.rpc.ask('IDmotorREQUEST'), link.rpc.ask('IDmotorREPLY')
        check(req['seq'] == rep['seq'] and rep['done'] == 1, 'then the first one is carried out: IDmotorREPLY has its seq')
        other.close()

        # the Speedgoat sends command frames: the bench is refused
        cmd = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        cmd.sendto(gw.command_frame(None, (0.0, 0x00, 1)), ('127.0.0.1', CMD))
        time.sleep(0.02)
        ok, why = expect_error(link.setmode, 'idle', text='commands socket in use')
        check(ok, f'command frames from the Speedgoat: OPmotorMODE refused ({why})')
        try:
            link.rpc.run('OPmotorTARGET', '{value=1, mode=10}')
            ok, why = False, 'no nak'
        except tc.TetherError as e:
            ok, why = 'commands socket in use' in str(e), str(e)
        check(ok, f'and OPmotorTARGET ({why})')
        cmd.close()
        time.sleep(0.25)                                # the window is mot::watchdog (100 ms)

        check(link.stop() == 'ok' and link.snapshot()['stream'] is None, 'no more command frames: STOP accepted, no setpoints')
        time.sleep(0.05)
        check(link.snapshot()['state']['controlmode'] == 0x00, 'STOP: idle')
        ok, why = expect_error(link.start, 1.0, 'idle', text='no setpoint')
        check(ok, f'no setpoint for idle ({why})')
        link.close()
    finally:
        board.terminate()
        board.wait(2)
    print(f"{passed}/{total} motorlink checks passed")
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
