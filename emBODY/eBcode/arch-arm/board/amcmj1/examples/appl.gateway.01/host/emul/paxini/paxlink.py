"""
The links of the PX3Q panel (px3q_panel.py) to the sensor: the same interface for the backends.

    BoardLink   px3q_panel.py --backend tether   --UDP 6666 (TETHER rpc)-->  amcmj1 (tGATEWAY)  --CAN-->  PX3Q
    CanLink     px3q_panel.py --backend can      --CAN (Vector, python-can)-------------------------->  PX3Q
    CanLink     px3q_panel.py --backend can --listen      the same, but it never transmits: it only decodes the stream

BoardLink uses only the rpc of TETHER (tetherclient.RpcClient):
  enable / disable / init           run[+ack]<OPpaxENABLE / OPpaxDISABLE / OPpaxINIT, {canid, ratehz}>
  the state and the values          ask<IDpaxSTATUS>, ask<IDpaxTORQUE>, ask<IDpaxCFG>, polled at poll_hz (20 Hz)
It does not use the stream of TETHER (7777): the stream has one destination per board, and it stays to embot-tether str,
which can show IDpaxTORQUE at every sample while the panel runs. The panel sees a sample every 1 / poll_hz s; the rate of
the sensor comes from the counter of IDpaxTORQUE.

CanLink is a CAN master, as the gateway: it sends the commands of the manual on 0x200 + id (stop, getVersion, setRate,
start) and waits for each ack on 0x180 + id, then it decodes the stream (0x280 + id: Mx My, 0x380 + id: Mz). w/ listen it
never transmits: it only decodes the stream on the bus, e.g. while the amcmj1 drives the sensor. As master, the PX3Q of the
amcmj1 must not be enabled: only one master per sensor.

The values are in N*m. Every method can be called by any thread: none touches the GUI.
"""

import collections
import os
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

STATES = {0: "off", 1: "initialised", 2: "running", 3: "error", 4: "busy"}
COMMANDS = {0: "none", 1: "init", 2: "deinit", 3: "start", 4: "stop"}

OP_SETRATE, OP_START, OP_STOP, OP_GETVERSION = 0x02, 0x03, 0x04, 0x07
OPNAMES = {OP_SETRATE: "setRate", OP_START: "start", OP_STOP: "stop", OP_GETVERSION: "getVersion"}
ACK_TIMEOUT = 0.1                                   # s, as acktimeout of amcmj1_paxdriver.cpp

CANID_RANGE = (1, 127)
RATE_RANGE = (4, 1000)                              # Hz, multiple of 4

KEEP_SECONDS = 12.0                                 # the samples kept for the plot


class LinkError(Exception):
    """a command not accepted: nak of the board or of the sensor (w/ its text), no reply, a value out of range"""


def check_cfg(canid, ratehz):
    if not CANID_RANGE[0] <= canid <= CANID_RANGE[1]:
        raise ValueError(f"canid {canid} out of [{CANID_RANGE[0]}, {CANID_RANGE[1]}]")
    if not (RATE_RANGE[0] <= ratehz <= RATE_RANGE[1]) or ratehz % 4:
        raise ValueError(f"ratehz {ratehz} not in [{RATE_RANGE[0]}, {RATE_RANGE[1]}] or not a multiple of 4")


class _Base:
    """the samples for the plot, the rate, the snapshot for the GUI"""

    is_board = False
    listen = False

    def __init__(self):
        self.lock = threading.Lock()
        self.running = True
        self.samples = collections.deque()          # (t, mx, my, mz)
        self.state = "off"
        self.status = None                          # tether: dict of IDpaxSTATUS
        self.cfg = None                             # (canid, ratehz)
        self.version = None
        self.rate = 0.0                             # Hz, measured
        self.count = 0                              # samples of the sensor (its counter, or the pairs decoded)
        self.lost = 0
        self.last_error = ""
        self._ratewin = collections.deque()         # (t, count) for the rate

    def _add(self, t, mx, my, mz, count):
        """under self.lock"""
        self.samples.append((t, mx, my, mz))
        while self.samples and t - self.samples[0][0] > KEEP_SECONDS:
            self.samples.popleft()
        self.count = count
        self._ratewin.append((t, count))
        while len(self._ratewin) > 2 and t - self._ratewin[0][0] > 1.0:
            self._ratewin.popleft()
        if len(self._ratewin) >= 2:
            (t0, c0), (t1, c1) = self._ratewin[0], self._ratewin[-1]
            if t1 > t0:
                self.rate = ((c1 - c0) & 0xFFFFFFFF) / (t1 - t0)

    def snapshot(self, since=0.0):
        """the state for the GUI. the samples newer than since"""
        with self.lock:
            now = time.time()
            if self._ratewin and now - self._ratewin[-1][0] > 1.0:
                self.rate = 0.0                     # nothing for a second: no stream
            return {"state": self.state, "status": dict(self.status) if self.status else None, "cfg": self.cfg,
                    "version": self.version, "rate": self.rate, "count": self.count, "lost": self.lost,
                    "error": self.last_error, "last": self.samples[-1] if self.samples else None,
                    "samples": [s for s in self.samples if s[0] > since]}


class BoardLink(_Base):
    """the PX3Q through the amcmj1, w/ TETHER rpc only"""

    is_board = True

    def __init__(self, ip="10.0.1.99", port=6666, poll_hz=20.0):
        super().__init__()
        self.rpc = tc.RpcClient(ip, port)           # ConnectionError if the board does not answer
        for need in ("OPpaxENABLE", "OPpaxINIT", "IDpaxSTATUS", "IDpaxTORQUE", "IDpaxCFG"):
            if not self.rpc.has(need):
                raise ConnectionError(f"{need} is not in the Dictionary of the board: it is an older firmware")
        self.peer = self.rpc.peer
        self.thread = threading.Thread(target=self._poll, args=(1.0 / poll_hz,), daemon=True)
        self.thread.start()

    def describe(self):
        return f"TETHER · {self.peer[0]} · rpc {self.peer[1]}"

    def _run(self, op, arg=None):
        try:
            self.rpc.run(op, arg)
        except tc.TetherError as e:
            raise LinkError(f"{op}: {e}") from None

    def enable(self):
        self._run("OPpaxENABLE")

    def disable(self):
        self._run("OPpaxDISABLE")

    def init(self, canid, ratehz):
        check_cfg(canid, ratehz)
        self._run("OPpaxINIT", f"{{canid={int(canid)}, ratehz={int(ratehz)}}}")

    def _poll(self, period):
        n = 0
        lastcounter = None
        while self.running:
            time.sleep(period)
            try:
                if n % 10 == 0:
                    c = self.rpc.ask("IDpaxCFG")
                    with self.lock:
                        self.cfg = (int(c["canid"]), int(c["ratehz"]))
                n += 1
                st = self.rpc.ask("IDpaxSTATUS")
                tq = self.rpc.ask("IDpaxTORQUE")
            except (tc.TetherError, OSError, KeyError, TypeError) as e:
                with self.lock:
                    self.state = "no answer"
                    self.last_error = f"board: {e}"
                continue
            t = time.time()
            with self.lock:
                self.status = {"state": STATES.get(int(st["state"]), str(st["state"])),
                               "lastcommand": COMMANDS.get(int(st["lastcommand"]), str(st["lastcommand"])),
                               "errors": int(st["errors"]), "commands": int(st["commands"])}
                self.state = self.status["state"]
                self.last_error = ""
                counter = int(tq["counter"])
                if counter != lastcounter and counter != 0:      # 0: no sample yet
                    self._add(t, tq["torque"][0], tq["torque"][1], tq["torque"][2], counter)
                    lastcounter = counter

    def close(self):
        self.running = False
        self.thread.join(0.5)
        self.rpc.close()


class CanLink(_Base):
    """the PX3Q as a CAN master (or a listener): the grammar of the manual on a python-can bus"""

    def __init__(self, bus, canid=0x7F, ratehz=1000, listen=False, describe=""):
        super().__init__()
        check_cfg(canid, ratehz)
        self.bus = bus
        self.listen = listen
        self.text = describe or "CAN"
        self.canid, self.ratehz = canid, ratehz
        self.cfg = (canid, ratehz)
        self.state = "listening" if listen else "off"
        self.replies = {}                           # cmd -> (status, payload) of the last ack
        self.replyevt = threading.Condition(self.lock)
        self.pending_a = None                       # (mx, my) of stream A, waiting for its B
        self.sendlock = threading.Lock()            # one sequence of commands at a time
        self.thread = threading.Thread(target=self._rx, daemon=True)
        self.thread.start()

    def describe(self):
        return self.text + (" · listen only" if self.listen else "")

    # ---- the ids
    def _id(self, base):
        return base + self.canid

    # ---- the commands, one at a time, each one waits for its ack
    def _command(self, cmd, arg=0):
        if self.listen:
            raise LinkError("listen only: the panel does not transmit")
        import can
        with self.lock:
            self.replies.pop(cmd, None)
        msg = can.Message(arbitration_id=self._id(0x200), data=bytes([cmd, arg, 0, 0, 0, 0, 0, 0]), is_extended_id=False)
        try:
            self.bus.send(msg)
        except can.CanError as e:
            raise LinkError(f"CAN: {e}") from None
        deadline = time.monotonic() + ACK_TIMEOUT
        with self.lock:
            while cmd not in self.replies:
                left = deadline - time.monotonic()
                if left <= 0:
                    raise LinkError(f"{OPNAMES.get(cmd, hex(cmd))}: no ack from the PX3Q at id 0x{self.canid:02X}")
                self.replyevt.wait(left)
            status, payload = self.replies.pop(cmd)
        if status != 0:
            raise LinkError(f"{OPNAMES.get(cmd, hex(cmd))}: negative ack (status {status})")
        return payload

    def _sequence(self, ops, target):
        with self.sendlock:
            with self.lock:
                self.state = "busy"
            try:
                for cmd, arg in ops:
                    payload = self._command(cmd, arg)
                    if cmd == OP_GETVERSION:
                        with self.lock:
                            self.version = payload[:6].split(b"\0", 1)[0].decode("ascii", "replace")
            except LinkError:
                with self.lock:
                    self.state = "error"
                raise
            with self.lock:
                self.state = target

    def init(self, canid, ratehz):
        """the configuration, then stop, getVersion, setRate: as init() of amcmj1_paxdriver.cpp"""
        check_cfg(canid, ratehz)
        with self.lock:
            self.canid, self.ratehz = int(canid), int(ratehz)
            self.cfg = (self.canid, self.ratehz)
            self.pending_a = None
        if self.listen:
            return                                  # only the id to decode
        self._sequence([(OP_STOP, 0), (OP_GETVERSION, 0), (OP_SETRATE, self.ratehz // 4)], "initialised")

    def enable(self):
        """init if needed, then start: as OPpaxENABLE"""
        if self.listen:
            raise LinkError("listen only: the panel does not transmit")
        if self.state != "initialised":
            self.init(self.canid, self.ratehz)
        self._sequence([(OP_START, 0)], "running")

    def disable(self):
        if self.listen:
            raise LinkError("listen only: the panel does not transmit")
        self._sequence([(OP_STOP, 0)], "initialised")

    # ---- rx
    def _rx(self):
        import can
        while self.running:
            try:
                m = self.bus.recv(0.1)
            except can.CanError:
                continue
            if m is None or m.is_extended_id or len(m.data) < 1:
                continue
            with self.lock:
                cid = self.canid
                if m.arbitration_id == 0x180 + cid and len(m.data) >= 2:
                    self.replies[m.data[1]] = (m.data[0], bytes(m.data[2:]))
                    self.replyevt.notify_all()
                elif m.arbitration_id == 0x280 + cid and len(m.data) >= 8:
                    if self.pending_a is not None:
                        self.lost += 1                  # an A w/out its B
                    self.pending_a = struct.unpack("<ff", bytes(m.data[:8]))
                elif m.arbitration_id == 0x380 + cid and len(m.data) >= 4:
                    if self.pending_a is None:
                        self.lost += 1                  # a B w/out its A
                        continue
                    mx, my = self.pending_a
                    self.pending_a = None
                    mz = struct.unpack("<f", bytes(m.data[:4]))[0]
                    self._add(time.time(), mx, my, mz, self.count + 1)
                    if self.listen:
                        self.state = "listening"

    def close(self):
        self.running = False
        self.thread.join(0.5)
