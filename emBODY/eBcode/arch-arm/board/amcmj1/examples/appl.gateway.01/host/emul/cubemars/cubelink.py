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
soft limits kept by the link (the same defaults of the board). w/ listen=True it never transmits: it decodes the status
frames and also the commands that another master (e.g. the amcmj1) sends to the motor, to watch the bus w/ a Vector.
If a command to the motor appears on the bus while the link is a master, the snapshot carries a warning: two masters.

Both links keep the history of the feedback (the last HISTORY_S seconds: time, pos deg, vel deg/s, current A) for the plots
of the panel, and the target of the last position command (servo position / position-velocity, MIT w/ Kp > 0) for the dial.
The position of the status frame is an int16 of 0.1 deg: +-3200 deg (manual). Beyond it the snapshot says "saturated":
the 0x2A frame (int32, feedback config) carries the full position.

All the values given to and taken from the links are in the units of the protocol: MIT in rad, rad/s, N*m; servo in
ERPM, deg, A. The panel converts to degrees. Every method can be called by any thread: none touches the GUI.
"""

import collections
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

DEG = 180.0 / math.pi
ERPM_PER_DEGS = 126.0 / 6.0             # ERPM = 21 * deg/s at the output (14 pole pairs, reduction 9)
HISTORY_S = 12.0                        # seconds of feedback kept for the plots
POS16_DEG = 3200.0                      # the range of the position in the status frame (int16, 0.1 deg; manual: +-32000)


class LinkError(Exception):
    """a command not accepted: nak of the board (w/ its text), no reply, a value out of range"""


def num(x):
    return f"{float(x):.7g}"


def target_of_servo(packet, a):
    """the target position [deg] of a servo command, or None if it is not a position command"""
    return float(a) if packet in (SERVO["position"], SERVO["posvel"]) else None


def target_of_mit(kp, pos):
    """the target position [deg] of a MIT command: only w/ a spring (Kp > 0)"""
    return pos * DEG if kp > 0.0 else None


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
        self.hist = collections.deque()             # (time, pos deg, vel deg/s, current A) of the last HISTORY_S
        self.target = None                          # deg: the target of the last position command, or None
        self.saturated = False                      # the position of the status frame is at its limit (+-3200 deg)
        self.buscmd = ""                            # can: the last command to the motor seen on the bus
        self.buscount = 0                           # can: how many commands to the motor seen on the bus
        self.listen = False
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

    def _store(self, t, pos, vel, current, temp, error, count, sat=False):
        """a new feedback of the motor (pos rad, vel rad/s). under self.lock"""
        self.motor = (t, pos, vel, current, temp, error, count)
        self.saturated = sat
        self.hist.append((t, pos * DEG, vel * DEG, current))
        while self.hist and self.hist[0][0] < t - HISTORY_S:
            self.hist.popleft()

    def _set_target(self, deg):
        with self.lock:
            self.target = deg

    def snapshot(self, since=None):
        """the state for the GUI. since: a time, to have also the samples of the feedback after it"""
        with self.lock:
            snap = {"motor": self.motor, "board": dict(self.board) if self.board else None, "warning": self.warning,
                    "error": self.last_error, "limits": dict(self.lim), "keepalive": self.keep is not None,
                    "target": self.target, "saturated": self.saturated, "buscmd": self.buscmd, "buscount": self.buscount}
            if since is not None:
                snap["samples"] = [h for h in self.hist if h[0] >= since]
            return snap

    def limits(self):
        with self.lock:
            return dict(self.lim)


class BoardLink(_Base):
    """the CubeMars through the amcmj1, w/ TETHER rpc only"""

    is_board = True

    def __init__(self, ip="10.0.1.99", port=6666, keepalive_hz=20.0, poll_hz=20.0):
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
        self._set_target(None)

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
            if kind != "origin":
                self._set_target(target_of_servo(packet, a))

    def mit(self, kp, kd, pos, vel, torque):
        check_mit(kp, kd, pos, vel, torque, self.limits())
        with self.sendlock:
            with self.lock:
                self.warning = ""
            self._mit(kp, kd, pos, vel, torque)
            self._set_keep(self._mit, (kp, kd, pos, vel, torque))
            self._set_target(target_of_mit(kp, pos))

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
        """IDcubeSTATE at every period (the dial and the plots); IDcubeSTATUS and the check of another client at ~5 Hz, the
        limits at ~0.5 Hz: fewer transactions on the rpc"""
        slow = max(1, round(0.2 / period))
        n = 0
        while self.running:
            time.sleep(period)
            try:
                if n % (10 * slow) == 0:
                    self._readlimits()
                st = self.rpc.ask("IDcubeSTATE")
                bd, other = None, False
                if n % slow == 0:
                    bd = self.rpc.ask("IDcubeSTATUS")
                    other = self._other_client()
                n += 1
            except (tc.TetherError, OSError, KeyError, TypeError) as e:
                n += 1
                with self.lock:
                    self.board = {"error": f"no answer ({e})"}
                continue
            if other:
                self._set_target(None)
                with self.lock:
                    self.warning = "setpoint changed by another client: keepalive stopped"
            with self.lock:
                if self.motor is None or st["counter"] != self.motor[6]:        # a new status frame reached the board
                    pos = float(st["pos"])
                    self._store(time.time(), pos, float(st["vel"]), float(st["current"]), int(st["temp"]), int(st["error"]),
                                int(st["counter"]), sat=abs(pos * DEG) >= POS16_DEG - 0.05)
                if bd is not None:
                    self.board = {"state": STATES.get(int(bd["state"]), str(bd["state"])),
                                  "lastcommand": COMMANDS.get(int(bd["lastcommand"]), str(bd["lastcommand"])),
                                  "commands": int(bd["commands"]), "errors": int(bd["errors"]),
                                  "watchdogs": int(bd["watchdogs"])}

    def close(self):
        self.running = False
        with self.sendlock:
            self.keep = None
        for t in self.threads:
            t.join(0.5)
        self.rpc.close()


class CanLink(_Base):
    """the CubeMars as a CAN master: the packets of the manual on a python-can bus"""

    def __init__(self, bus, devid=ce.DEFAULT_ID, keepalive_hz=50.0, describe="", listen=False):
        super().__init__(keepalive_hz)
        self.bus, self.devid, self.listen = bus, devid, listen
        self.text = (describe or f"CAN · id 0x{devid:02X}") + (" · listen only" if listen else "")
        self.start_frames = 0
        self.disable_acks = 0
        self.pos32 = None
        self.threads = [threading.Thread(target=self._rx, daemon=True)]
        if not listen:
            self.threads.append(threading.Thread(target=self._keepalive_loop, daemon=True))
        for t in self.threads:
            t.start()

    def describe(self):
        return self.text

    def _send(self, packet, data):
        import can
        if self.listen:
            raise LinkError("listen only: the panel does not transmit")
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
            if kind != "origin":
                self._set_target(target_of_servo(packet, a))

    def mit(self, kp, kd, pos, vel, torque):
        check_mit(kp, kd, pos, vel, torque, self.limits())
        with self.sendlock:
            self._mit(kp, kd, pos, vel, torque)
            self._set_keep(self._mit, (kp, kd, pos, vel, torque))
            self._set_target(target_of_mit(kp, pos))

    def origin(self, permanent=False):
        self.servo("origin", 1.0 if permanent else 0.0)

    def stop(self):
        """the keepalive stops, then the MIT of rest if a MIT was active, then the disable packet (packet 15)"""
        with self.sendlock:
            k = self.keep
            self.keep = None
            self._set_target(None)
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

    @staticmethod
    def decode_command(packet, data):
        """(text, target) of a command to the motor seen on the bus. target: deg, None (no position), or False (unchanged)"""
        d = bytes(data)

        def i32(o=0):
            return struct.unpack(">i", d[o:o + 4])[0]
        try:
            if packet == ce.P_MIT and len(d) == 8:
                kp, kd, pos, vel, tq = ce.unpack_mit(d)
                return (f"MIT kp {kp / DEG:.4g} N·m/deg  kd {kd / DEG:.4g} N·m·s/deg  pos {pos * DEG:.1f} deg  "
                        f"vel {vel * DEG:.1f} deg/s  τff {tq:.3f} N·m"), target_of_mit(kp, pos)
            if packet == ce.P_RPM:
                return f"velocity {i32() / ERPM_PER_DEGS:.1f} deg/s", None
            if packet == ce.P_POS:
                return f"position {i32() / 10000.0:.1f} deg", i32() / 10000.0
            if packet == ce.P_POSSPD and len(d) == 8:
                p = i32() / 10000.0
                sp, ac = struct.unpack(">hh", d[4:8])
                return (f"position {p:.1f} deg at {sp * 10 / ERPM_PER_DEGS:.1f} deg/s, "
                        f"{ac * 10 / ERPM_PER_DEGS:.1f} deg/s²"), p
            if packet == ce.P_CURRENT:
                return f"current {i32() / 1000.0:.3f} A", None
            if packet == ce.P_BRAKE:
                return f"brake {i32() / 1000.0:.3f} A", None
            if packet == ce.P_DUTY:
                return f"duty {i32() / 100000.0:.4f}", None
            if packet == ce.P_ORIGIN:
                kind = "permanent" if d[:1] == bytes([1]) else "temporary"
                return f"set origin ({kind})", False
            if packet == ce.P_DISABLE:
                return "disable", None
            if packet == ce.P_FRAMECFG:
                return "feedback config (writes the flash)", False
        except struct.error:
            pass
        return f"packet {packet}: {d.hex(' ')}", False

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
            if fid in ce.PNAMES:                    # a command to the motor: another master (in listen: the one we watch)
                text, target = self.decode_command(fid, m.data)
                with self.lock:
                    self.buscmd = text
                    self.buscount += 1
                    if self.listen:
                        if target is not False:
                            self.target = target
                    else:
                        self.warning = f"another master sends commands to id 0x{self.devid:02X}: {text}"
                self.log(f"rx command {text}")
                continue
            with self.lock:
                if fid == ce.F_STATUS and len(m.data) == 8:
                    p, s, c = struct.unpack(">hhh", bytes(m.data[:6]))
                    if m.data[7] == 0x77:
                        self.disable_acks += 1
                        continue                    # the answer to the disable packet: the error byte is not an error
                    count = (self.motor[6] + 1) if self.motor else 1
                    sat = self.pos32 is None and abs(p) >= 32000
                    pos = (self.pos32 if self.pos32 is not None else p / 10.0) * math.pi / 180.0
                    self._store(time.time(), pos, s * 10 * ce.ERPM2RADS, c / 100.0, m.data[6], m.data[7], count, sat)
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
