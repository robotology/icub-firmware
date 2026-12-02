"""
The links of the CubeMars panel (cubemars_panel.py) to the motor: the same interface for the two backends.

    BoardLink   cubemars_panel.py --backend tether   --UDP 6666 (TETHER rpc)-->  amcmj1 (tGATEWAY)  --CAN-->  CubeMars
    CanLink     cubemars_panel.py --backend can      --CAN (Vector, python-can)------------------------->  CubeMars

BoardLink uses only the rpc of TETHER (tetherclient.RpcClient): no commands socket, so the port 5001 stays to the Speedgoat.
  enable / disable / init / start / stop     run[+ack]<OPcubeENABLE / OPcubeDISABLE / OPcubeINIT / OPcubeSTART / OPcubeSTOP>
  servo                                     run[+ack]<OPcubeSERVO, {packet, a, b, c}>
  MIT                                       run[+ack]<OPcubeMIT, {kp, kd, pos, vel, torque}>     (rad, rad/s, N*m)
  limits                                    run[+ack]<OPcubeLIMITS, {...}>, ask<IDcubeLIMITS>
The board sends the active setpoint again every cfg.repeatms and stops the motor after cfg.watchdogms w/out news: the link
writes the last setpoint again at keepalive_hz (20 Hz) until stop() or another command. The board refuses the setpoints of
the bench (nak) while the Speedgoat uses the commands socket. A poller asks IDcubeSTATE and IDcubeSTATUS at poll_hz, and
the seq of IDcubeBENCH / IDcubeSERVO to see if another client writes a setpoint too: then the keepalive stops and the
snapshot carries a warning.

CanLink is a CAN master: it sends the packets of the manual and decodes the status frames (0x29). w/out a board nobody else
keeps the setpoint alive, so it sends the last one again at keepalive_hz (50 Hz) until stop(). The MIT is checked against
soft limits kept by the link (the same defaults of the board).

All the values given to and taken from the links are in the units of the protocol: MIT in rad, rad/s, N*m; servo in
ERPM, deg, A. The panel converts to degrees. Every method can be called by any thread: none touches the GUI.
"""

import math
import os
import queue
import struct
import sys
import threading
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
try:
    import tetherclient as tc                       # installed by pip install -e embot/svc/host/tether
except ImportError:                                 # else from the repo: arch-arm/embot/svc/host/tether
    sys.path.insert(0, os.path.normpath(os.path.join(_HERE, *(['..'] * 7), 'embot', 'svc', 'host', 'tether')))
    import tetherclient as tc                       # noqa: E402

import cubemars_emulator as ce                      # the encoders of the packets and the constants of the AK70-9

SERVO = {"duty": 0, "current": 1, "brake": 2, "velocity": 3, "position": 4, "origin": 5, "posvel": 6}
STATES = {0: "off", 1: "initialised", 2: "running", 3: "error"}
COMMANDS = {0: "none", 1: "init", 2: "deinit", 3: "start", 4: "stop"}

# the default limits of the MIT: the ones of the gateway (amcmj1_gwlink.h, GWlimits). rad, rad/s, N*m
DEFAULT_LIMITS = {"kp": 25.0, "kd": 3.0, "pos": ce.PMAX, "vel": 10.0, "torque": 3.0}
PROTOCOL_LIMITS = {"kp": ce.KP_MAX, "kd": ce.KD_MAX, "pos": ce.PMAX, "vel": ce.VMAX, "torque": ce.TMAX}


class LinkError(Exception):
    """a command not accepted: nak of the board (w/ its text), no reply, a value out of range"""


def num(x):
    return f"{float(x):.7g}"


def check_mit(kp, kd, pos, vel, torque, lim):
    """ValueError if a value is out of the limits lim (rad units)"""
    for name, v, lo, hi in (("Kp", kp, 0.0, lim["kp"]), ("Kd", kd, 0.0, lim["kd"]), ("pos", pos, -lim["pos"], lim["pos"]),
                            ("vel", vel, -lim["vel"], lim["vel"]), ("torque", torque, -lim["torque"], lim["torque"])):
        if not (lo <= v <= hi):
            raise ValueError(f"{name} {v:g} out of [{lo:g}, {hi:g}]")


class _Base:
    """what both links have: the keepalive thread, the log lines, the snapshot of the state for the GUI"""

    is_board = False

    def __init__(self, keepalive_hz):
        self.lock = threading.Lock()                # the data for the GUI
        self.sendlock = threading.RLock()           # a command and the keepalive do not interleave
        self.keep = None                            # (callable, args) sent again by the keepalive, or None
        self.keepalive = 1.0 / keepalive_hz
        self.logq = queue.SimpleQueue()             # lines for the GUI: never a call into the GUI from here
        self.lognow = False
        self.running = True
        self.motor = None                           # (time, pos rad, vel rad/s, current A, temp, error, count)
        self.board = None                           # dict of IDcubeSTATUS, or None (CAN)
        self.warning = ""                           # e.g. another client changed the setpoint
        self.last_error = ""
        self.lim = dict(DEFAULT_LIMITS)

    def log(self, text):
        if self.lognow:
            self.logq.put(text)

    def _set_keep(self, fn, args):
        self.keep = (fn, args) if fn is not None else None

    def _keepalive_loop(self):
        while self.running:
            time.sleep(self.keepalive)
            with self.sendlock:
                k = self.keep
                if k is None:
                    continue
                try:
                    k[0](*k[1], keep=True)
                except (LinkError, ValueError, OSError) as e:
                    self.keep = None                # e.g. the motor is not running any more: do not insist
                    with self.lock:
                        self.last_error = f"keepalive stopped: {e}"

    def snapshot(self):
        with self.lock:
            return {"motor": self.motor, "board": dict(self.board) if self.board else None, "warning": self.warning,
                    "error": self.last_error, "limits": dict(self.lim), "keepalive": self.keep is not None}

    def limits(self):
        with self.lock:
            return dict(self.lim)


class BoardLink(_Base):
    """the CubeMars through the amcmj1, w/ TETHER rpc only"""

    is_board = True

    def __init__(self, ip="10.0.1.99", port=6666, keepalive_hz=20.0, poll_hz=5.0):
        super().__init__(keepalive_hz)
        self.rpc = tc.RpcClient(ip, port)           # ConnectionError if the board does not answer
        for need in ("OPcubeMIT", "IDcubeBENCH", "OPcubeSERVO", "IDcubeLIMITS"):
            if not self.rpc.has(need):
                raise ConnectionError(f"{need} is not in the Dictionary of the board: it is an older firmware")
        self.peer = self.rpc.peer
        # the setpoints of the bench we wrote, to see if another client writes too: OPcubeMIT and OPcubeSERVO increment the seq of
        # IDcubeBENCH and IDcubeSERVO. if a seq grows more than our writes, someone else wrote
        self.writes = {"IDcubeBENCH": 0, "IDcubeSERVO": 0}
        self.seen = {}                              # name -> (seq, our writes) at the last poll
        self.threads = [threading.Thread(target=self._keepalive_loop, daemon=True),
                        threading.Thread(target=self._poll, args=(1.0 / poll_hz,), daemon=True)]
        for t in self.threads:
            t.start()

    def describe(self):
        return f"TETHER · {self.peer[0]} · rpc {self.peer[1]}"

    # ---- the operations of the board

    def _run(self, op, arg=None):
        try:
            self.rpc.run(op, arg)
        except tc.TetherError as e:
            raise LinkError(f"{op}: {e}") from None
        self.log(f"tx run[+ack]<{op}" + (f", {arg}" if arg else "") + ">")

    def _stop_keep(self):
        with self.sendlock:
            self.keep = None

    def enable(self):
        with self.lock:
            self.warning = ""
        self._run("OPcubeENABLE")

    def disable(self):
        self._stop_keep()
        self._run("OPcubeDISABLE")

    def stop(self):
        self._stop_keep()
        self._run("OPcubeSTOP")

    def init(self, canid, repeatms, watchdogms):
        self._run("OPcubeINIT", f"{{canid={int(canid)}, repeatms={int(repeatms)}, watchdogms={int(watchdogms)}}}")

    def deinit(self):
        self._stop_keep()
        self._run("OPcubeDEINIT")

    def setlimits(self, kp, kd, pos, vel, torque):
        self._run("OPcubeLIMITS", f"{{kp={num(kp)}, kd={num(kd)}, pos={num(pos)}, vel={num(vel)}, torque={num(torque)}}}")
        self._readlimits()

    # ---- the setpoints, kept alive

    def _servo(self, packet, a, b, c, keep=False):
        self._run("OPcubeSERVO", f"{{packet={packet}, a={num(a)}, b={num(b)}, c={num(c)}}}")
        self.writes["IDcubeSERVO"] += 1

    def _mit(self, kp, kd, pos, vel, torque, keep=False):
        self._run("OPcubeMIT", f"{{kp={num(kp)}, kd={num(kd)}, pos={num(pos)}, vel={num(vel)}, torque={num(torque)}}}")
        self.writes["IDcubeBENCH"] += 1

    def servo(self, kind, a, b=0.0, c=0.0):
        packet = SERVO[kind]
        with self.sendlock:
            with self.lock:
                self.warning = ""
            self._servo(packet, a, b, c)
            self._set_keep(None if kind == "origin" else self._servo, (packet, a, b, c))   # the origin is a one shot

    def mit(self, kp, kd, pos, vel, torque):
        check_mit(kp, kd, pos, vel, torque, self.limits())
        with self.sendlock:
            with self.lock:
                self.warning = ""
            self._mit(kp, kd, pos, vel, torque)
            self._set_keep(self._mit, (kp, kd, pos, vel, torque))

    def origin(self, permanent=False):
        self.servo("origin", 1.0 if permanent else 0.0)

    # ---- the poller

    def _readlimits(self):
        lim = self.rpc.ask("IDcubeLIMITS")
        with self.lock:
            self.lim = {k: float(lim[k]) for k in ("kp", "kd", "pos", "vel", "torque")}

    def _other_client(self):
        """True if another client wrote a setpoint of the bench since the last poll. under sendlock: none of ours is in flight"""
        other = False
        with self.sendlock:
            for name in ("IDcubeBENCH", "IDcubeSERVO"):
                seq = int(self.rpc.ask(name)["seq"])
                mine = self.writes[name]
                if name in self.seen:
                    s0, m0 = self.seen[name]
                    if ((seq - s0) & 0xFFFFFFFF) > (mine - m0):
                        other = True
                self.seen[name] = (seq, mine)
            if other and self.keep is not None:
                self.keep = None
                return True
        return False

    def _poll(self, period):
        n = 0
        while self.running:
            time.sleep(period)
            try:
                if n % 10 == 0:
                    self._readlimits()
                n += 1
                st = self.rpc.ask("IDcubeSTATE")
                bd = self.rpc.ask("IDcubeSTATUS")
                other = self._other_client()
            except (tc.TetherError, OSError, KeyError, TypeError) as e:
                with self.lock:
                    self.board = {"error": f"no answer ({e})"}
                continue
            if other:
                with self.lock:
                    self.warning = "setpoint changed by another client: keepalive stopped"
            with self.lock:
                if self.motor is None or st["counter"] != self.motor[6]:
                    self.motor = (time.time(), st["pos"], st["vel"], st["current"], int(st["temp"]), int(st["error"]), int(st["counter"]))
                self.board = {"state": STATES.get(int(bd["state"]), str(bd["state"])),
                              "lastcommand": COMMANDS.get(int(bd["lastcommand"]), str(bd["lastcommand"])),
                              "commands": int(bd["commands"]), "errors": int(bd["errors"]), "watchdogs": int(bd["watchdogs"])}

    def close(self):
        self.running = False
        with self.sendlock:
            self.keep = None
        for t in self.threads:
            t.join(0.5)
        self.rpc.close()


class CanLink(_Base):
    """the CubeMars as a CAN master: the packets of the manual on a python-can bus"""

    def __init__(self, bus, devid=ce.DEFAULT_ID, keepalive_hz=50.0, describe=""):
        super().__init__(keepalive_hz)
        self.bus, self.devid = bus, devid
        self.text = describe or f"CAN · id 0x{devid:02X}"
        self.start_frames = 0
        self.disable_acks = 0
        self.pos32 = None
        self.threads = [threading.Thread(target=self._keepalive_loop, daemon=True),
                        threading.Thread(target=self._rx, daemon=True)]
        for t in self.threads:
            t.start()

    def describe(self):
        return self.text

    def _send(self, packet, data):
        import can
        msg = can.Message(arbitration_id=(packet << 8) | self.devid, data=bytes(data), is_extended_id=True)
        try:
            self.bus.send(msg)
        except can.CanError as e:
            raise LinkError(f"CAN: {e}") from None
        self.log(f"tx {ce.PNAMES.get(packet, packet)} id=0x{msg.arbitration_id:08X} data={bytes(data).hex(' ')}")

    # ---- the packets of the manual

    @staticmethod
    def _chk(name, x, lo, hi):
        if not lo <= x <= hi:
            raise ValueError(f"{name} {x:g} out of [{lo:g}, {hi:g}]")
        return x

    def _servo(self, packet, a, b, c, keep=False):
        chk = self._chk
        if packet == SERVO["duty"]:
            data = struct.pack(">i", round(chk("duty", a, -1.0, 1.0) * 100000.0))
        elif packet == SERVO["current"]:
            data = struct.pack(">i", round(chk("current [A]", a, -60.0, 60.0) * 1000.0))
        elif packet == SERVO["brake"]:
            data = struct.pack(">i", round(chk("brake [A]", a, 0.0, 60.0) * 1000.0))
        elif packet == SERVO["velocity"]:
            data = struct.pack(">i", round(chk("speed [ERPM]", a, -100000.0, 100000.0)))
        elif packet == SERVO["position"]:
            data = struct.pack(">i", round(chk("position [deg]", a, -36000.0, 36000.0) * 10000.0))
        elif packet == SERVO["origin"]:
            data = bytes([1 if a >= 0.5 else 0])
        elif packet == SERVO["posvel"]:
            data = (struct.pack(">i", round(chk("position [deg]", a, -36000.0, 36000.0) * 10000.0))
                    + struct.pack(">h", round(chk("speed [ERPM]", b, -327680.0, 327670.0) / 10.0))
                    + struct.pack(">h", round(chk("acceleration [ERPM/s2]", c, 0.0, 327670.0) / 10.0)))
        else:
            raise ValueError(f"servo packet {packet} unknown")
        self._send(packet, data)

    def _mit(self, kp, kd, pos, vel, torque, keep=False):
        self._send(ce.P_MIT, ce.pack_mit(kp, kd, pos, vel, torque))

    def servo(self, kind, a, b=0.0, c=0.0):
        packet = SERVO[kind]
        with self.sendlock:
            self._servo(packet, a, b, c)
            self._set_keep(None if kind == "origin" else self._servo, (packet, a, b, c))

    def mit(self, kp, kd, pos, vel, torque):
        check_mit(kp, kd, pos, vel, torque, self.limits())
        with self.sendlock:
            self._mit(kp, kd, pos, vel, torque)
            self._set_keep(self._mit, (kp, kd, pos, vel, torque))

    def origin(self, permanent=False):
        self.servo("origin", 1.0 if permanent else 0.0)

    def stop(self):
        """the keepalive stops, then the MIT of rest if a MIT was active, then the disable packet (packet 15)"""
        with self.sendlock:
            k = self.keep
            self.keep = None
            if k is not None and k[0] == self._mit:
                self._mit(0.0, 0.0, 0.0, 0.0, 0.0)
            self._send(ce.P_DISABLE, b"")

    disable = stop

    def feedbackcfg(self, pos32, single_turn):
        """packet 16: it writes the flash of a real motor"""
        flags = (0x8000 if pos32 else 0) | (0x4000 if single_turn else 0)
        with self.sendlock:
            self._send(ce.P_FRAMECFG, bytes(6) + struct.pack(">H", flags))

    def setlimits(self, kp, kd, pos, vel, torque):
        """the soft limits of the panel: at most the ranges of the protocol"""
        new = {"kp": kp, "kd": kd, "pos": pos, "vel": vel, "torque": torque}
        for k, v in new.items():
            if not 0.0 <= v <= PROTOCOL_LIMITS[k]:
                raise ValueError(f"limit {k} {v:g} out of [0, {PROTOCOL_LIMITS[k]:g}]")
        with self.lock:
            self.lim = new

    # ---- rx

    def _rx(self):
        import can
        while self.running:
            try:
                m = self.bus.recv(0.1)
            except can.CanError:
                continue
            if m is None or not m.is_extended_id or (m.arbitration_id & 0xFF) != self.devid:
                continue
            fid = (m.arbitration_id >> 8) & 0x1FFFFF
            with self.lock:
                if fid == ce.F_STATUS and len(m.data) == 8:
                    p, s, c = struct.unpack(">hhh", bytes(m.data[:6]))
                    if m.data[7] == 0x77:
                        self.disable_acks += 1
                        continue                    # the answer to the disable packet: the error byte is not an error
                    count = (self.motor[6] + 1) if self.motor else 1
                    pos = (self.pos32 if self.pos32 is not None else p / 10.0) * math.pi / 180.0
                    self.motor = (time.time(), pos, s * 10 * ce.ERPM2RADS, c / 100.0, m.data[6], m.data[7], count)
                elif fid == ce.F_POS32 and len(m.data) >= 4:
                    self.pos32 = struct.unpack(">i", bytes(m.data[:4]))[0] / 10000.0
                elif fid == ce.F_START:
                    self.start_frames += 1
            if fid == ce.F_START:
                self.log(f"rx start frame {bytes(m.data).hex(' ')}")

    def close(self):
        self.running = False
        with self.sendlock:
            self.keep = None
        for t in self.threads:
            t.join(0.5)
