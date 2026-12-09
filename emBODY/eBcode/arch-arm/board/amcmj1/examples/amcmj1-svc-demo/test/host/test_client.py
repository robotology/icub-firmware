#!/usr/bin/env python3
"""
tetherclient.py (RpcClient, StreamClient: the client of TETHER for programs) against tether_pcboard: protocol 6 end to end,
w/out a board.

    python3 test_client.py ./tether_pcboard
"""

import os
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(_HERE, '..', '..', '..', '..', '..', '..', 'embot', 'svc', 'host', 'tether')))
import tetherclient as tc        # noqa: E402

RPC, STR, HOST = 16666, 17777, 17778        # the ports of the board on the PC, and where this test gets the stream

passed = 0
total = 0


def check(cond, what):
    global passed, total
    total += 1
    passed += bool(cond)
    print(f"  {'PASS' if cond else 'FAIL'}  {what}")


def main():
    board = subprocess.Popen([sys.argv[1], str(RPC), str(STR), str(HOST), '60'], stdout=subprocess.PIPE, text=True)
    time.sleep(0.5)
    try:
        rpc = tc.RpcClient('127.0.0.1', RPC)
        check(rpc.info is not None and rpc.has('IDgain') and not rpc.has('IDnotthere'), 'browse: the Dictionary of the board')
        rpc.set('IDgain', 2.5, ack=True)
        check(abs(rpc.ask('IDgain') - 2.5) < 1e-6, 'set w/ ack, then ask: a float')
        v = rpc.ask('IDtable')
        check(isinstance(v, list) and len(v) == 100, 'ask: an array of 100 floats')
        check(isinstance(rpc.ask('IDechoCONFIG'), dict), 'ask: a struct as a dict')
        check(isinstance(rpc.run('OPgetUptime'), int), 'run w/ a scalar result')
        r = rpc.run('OPadd', '{a=30000, b=30000}')
        check(r == 60000, f'run w/ a struct argument and a result: {r}')
        try:
            rpc.run('OPreadRegister', 9)
            check(False, 'run that fails: a nak')
        except tc.TetherError as e:
            check('address' in str(e), f'run that fails: TetherError w/ the text of the board ({e})')
        r = rpc.line('ask<IDgain>; ask<MGstreamSTART>')
        check(len(r) == 2, 'line(): the grammar of the prompt, two replies')

        st = tc.StreamClient(rpc, localport=HOST, boardport=STR)
        st.add('IDgain')
        st.start(20)
        time.sleep(0.6)
        check(st.frames >= 10, f'StreamClient: {st.frames} frames in 0.6 s at 20 ms')
        t, values = st.last.get(timeout=1.0)
        check(values and values[0][0] == 'IDgain' and abs(values[0][1] - 2.5) < 1e-6, 'StreamClient: the values by name')
        st.stop()
        st.close()

        other = tc.RpcClient('127.0.0.1', RPC)
        check(abs(other.ask('IDgain') - 2.5) < 1e-6, 'a second client at the same time')
        other.close()
        rpc.close()
    finally:
        board.terminate()
    print(f'{passed}/{total} client checks passed')
    return 0 if passed == total else 1


if __name__ == '__main__':
    sys.exit(main())
