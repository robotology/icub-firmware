# Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
# Author:  Marco Accame
# email:   marco.accame@iit.it
#
# it sends packets to the echo of the board one after the other, checks the replies and prints the round trip time.
# it needs only python 3. examples:
#   python udp-echo-test.py                         1000 packets of 1000 bytes to 10.0.1.99:666
#   python udp-echo-test.py --size 1472 --num 100000

import argparse
import socket
import time

MARKER = ord("-")   # the board changes the first byte to this value


def main():
    p = argparse.ArgumentParser(description="test of the udp echo of the board")
    p.add_argument("--ip", default="10.0.1.99")
    p.add_argument("--port", type=int, default=666)
    p.add_argument("--size", type=int, default=1000, help="bytes of the payload, from 5 to 1472")
    p.add_argument("--num", type=int, default=1000)
    p.add_argument("--timeout", type=float, default=0.5, help="seconds")
    a = p.parse_args()
    if not 5 <= a.size <= 1472:
        p.error("--size must be from 5 to 1472")

    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(a.timeout)
    lost, wrong, rtt = 0, 0, []
    start = time.perf_counter()

    for n in range(a.num):
        # the first byte, the number of the packet, then a pattern
        tx = bytes([0]) + n.to_bytes(4, "little") + bytes((n + i) & 0xFF for i in range(a.size - 5))
        t0 = time.perf_counter()
        s.sendto(tx, (a.ip, a.port))
        while True:
            try:
                rx, _ = s.recvfrom(2048)
            except socket.timeout:
                lost += 1
                break
            except ConnectionResetError:    # windows: the host replied that nobody listens to the port
                lost += 1
                break
            if rx[1:5] != tx[1:5]:
                continue                    # the late reply of a packet already counted as lost
            rtt.append(time.perf_counter() - t0)
            if len(rx) != len(tx) or rx[0] != MARKER or rx[1:] != tx[1:]:
                wrong += 1
            break

    elapsed = time.perf_counter() - start
    print(f"{a.num} packets of {a.size} bytes in {elapsed:.1f} s: lost {lost}, wrong {wrong}")
    if rtt:
        rtt.sort()
        us = [1e6 * x for x in (rtt[0], sum(rtt) / len(rtt), rtt[int(0.99 * (len(rtt) - 1))], rtt[-1])]
        print("round trip [us]: min {:.0f}, mean {:.0f}, 99% {:.0f}, max {:.0f}".format(*us))


if __name__ == "__main__":
    main()
