"""
The link of the macromotor panel (macromotor_panel.py) to amc.gtw: the bench of the macromotor on TETHER, rpc only.

    macromotor_panel.py  --UDP 6666 (TETHER rpc)-->  amcmj1: tGATEWAY  --ICC-->  amc.mot (CM7)

The commands socket (5001) and the rpc socket of the gateway (5002) are not used: they stay to the Speedgoat. The board
refuses the bench (nak "commands socket in use") while the Speedgoat sends command frames.

  pids, setup, control mode    run[+ack]<OPmotorPIDS / OPmotorSETUP / OPmotorMODE, ...>: the ack carries the seq of the
                               request, then the gateway thread carries it out and writes the outcome in IDmotorREPLY.
                               request() waits for IDmotorREPLY.seq == seq and raises LinkError w/ the reason if refused
  read back                    ask<IDmotorPIDS> / ask<IDmotorSETUP>: what the gateway gave to amc.mot
  setpoint                     start(): OPmotorMODE, then run[+ack]<OPmotorTARGET, {value, mode}> at target_hz (50 Hz) until
                               stop(). the watchdog of the macromotor goes back to idle w/out a setpoint for 100 ms: so the
                               control mode and the first setpoint go together, and if the panel dies the motor stops
  feedback                     ask<IDmotorSTATE> at poll_hz (50 Hz), ask<IDmotorSTATUS> and the seq of IDmotorBENCH at ~5 Hz

The seq of IDmotorBENCH tells if another client writes setpoints too: then the setpoints of this link stop and the
snapshot carries a warning. Every method can be called by any thread: none touches the GUI.

Units: as amc.gtw (amcmj1_motdriver.h): current A, velocity deg/s, position deg, pwm %, openloop %.
"""

import collections
import math
import os
import queue
import sys
import threading
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
try:
    import tetherclient as tc                       # installed by pip install -e embot/svc/host/tether
except ImportError:                                 # else from the repo: arch-arm/embot/svc/host/tether
    sys.path.insert(0, os.path.normpath(os.path.join(_HERE, *(['..'] * 6), 'embot', 'svc', 'host', 'tether')))
    import tetherclient as tc                       # noqa: E402

# the control modes of amc.mot that the bench can ask (amcmj1_motdriver.h, mot::ControlMode)
MODES = {"idle": 0x00, "current": 0x06, "speedvoltage": 0x0A, "openloop": 0x50}
MODE_NAMES = {0x00: "idle", 0x06: "current", 0x0A: "speedvoltage", 0x50: "openloop", 0xA0: "hwfault", 0xB0: "notconfigured"}
MODE_UNITS = {"current": "A", "speedvoltage": "deg/s", "openloop": "%"}

OPS = {0xD6: "OPmotorPIDS", 0xD7: "OPmotorSETUP", 0xD8: "OPmotorMODE"}

# mot::Outcome: the values of motdriver::Result, w/ its texts (motdriver::why()), and the ones of the bench
OUTCOMES = {
    0: "ok",
    1: "macromotor not idle",
    2: "macromotor: pids and setup first",
    3: "macromotor: value not valid",
    4: "macromotor: external fault",
    5: "macromotor: qenc calibration in progress",
    6: "macromotor: qenc calibration failed, send the setup again",
    7: "macromotor: no ICC link w/ amc.mot (see IDmotorSTATE.faults bit 15)",
    0xF0: "EXTFAULT of the gateway: only idle until OPgwFAULT 0",
    0xF1: "commands socket in use (Speedgoat)",
    0xFF: "no request yet",
}

# MOTORsetup.flags (SET_MOTOR_CONFIG)
FLAGS = {"qenc": 0x01, "hall": 0x02, "tsens": 0x04, "index": 0x08, "speedqe": 0x10, "verbose": 0x20}

# the bits of MOTORstate.faults (amcmj1_motdriver.h, mot::faults)
FAULT_BITS = (
    (4, "overcurrent", "amc.mot"), (7, "extfault", "amc.mot"),
    (8, "stale", "amc.gtw"), (9, "not calibrated", "amc.gtw"), (12, "calib failed", "amc.gtw"), (13, "calib timeout", "amc.gtw"),
    (14, "notready", "amc.gtw"), (15, "nolink", "amc.gtw"),
)
CALIBRATIONS = {0: "none", 1: "offsetSearch", 2: "indexHoming", 3: "?"}

PIDS_FIELDS = ("curkp", "curki", "curkd", "velkp", "velki", "velkd")
SETUP_FIELDS = ("nominal", "peak", "overload", "flags", "poles", "entlr", "rotencres", "rotindexoff")

HISTORY_S = 12.0                                    # seconds of feedback kept for the plots
REPLY_TIMEOUT_S = 2.0                               # a request waits so long for IDmotorREPLY (a flush of the ICC: up to 1 s)


class LinkError(Exception):
    """a command not accepted: nak of the board, refused by the gateway thread (w/ its reason), no reply, a bad value"""


def num(x):
    return f"{float(x):.7g}"


def calibration_of(faults):
    return CALIBRATIONS[(faults >> 10) & 0x3]


def readiness_of(state):
    """unconfigured / calibrating / ready / failed, from IDmotorSTATE (as motdriver::Readiness)"""
    f = int(state["faults"])
    if int(state["configured"]) != 0x03:
        return "unconfigured"
    if f & ((1 << 12) | (1 << 13)):
        return "failed"
    if f & (1 << 14):
        return "calibrating"
    return "ready"


def same(a, b, keys):
    """the fields of two dicts are equal (floats as float32: what the board keeps)"""
    import struct
    for k in keys:
        x, y = a[k], b[k]
        if isinstance(x, float) or isinstance(y, float):
            if struct.pack("<f", float(x)) != struct.pack("<f", float(y)):
                return False
        elif int(x) != int(y):
            return False
    return True


class MotorLink:
    """the macromotor of the amcmj1 through TETHER rpc"""

    def __init__(self, ip="10.0.1.99", port=6666, target_hz=50.0, poll_hz=50.0):
        self.rpc = tc.RpcClient(ip, port)           # ConnectionError if the board does not answer
        for need in ("OPmotorPIDS", "OPmotorSETUP", "OPmotorMODE", "OPmotorTARGET", "IDmotorREPLY", "IDmotorBENCH"):
            if not self.rpc.has(need):
                raise ConnectionError(f"{need} is not in the Dictionary of the board: it is an older firmware")
        self.peer = self.rpc.peer
        self.lock = threading.Lock()                # the data for the GUI
        self.rpclock = threading.RLock()            # one transaction at a time on the rpc client
        self.logq = queue.SimpleQueue()             # lines for the GUI: never a call into the GUI from here
        self.lognow = False
        self.running = True
        self.state = None                           # the last IDmotorSTATE (dict) and when it arrived
        self.statetime = 0.0
        self.status = None                          # the last IDmotorSTATUS (dict)
        self.hist = collections.deque()             # (time, velocity, position, current, pwm, target or None)
        self.stream = None                          # (value, mode name) while the setpoints run
        self.streamed = 0                           # setpoints sent since start()
        self.writes = 0                             # all our OPmotorTARGET: to see another client in IDmotorBENCH.seq
        self.seen = None                            # (seq of IDmotorBENCH, our writes) at the last check
        self.warning = ""
        self.last_error = ""
        self.lastreply = None                       # (op name, done, text)
        self.target_period = 1.0 / target_hz
        self.threads = [threading.Thread(target=self._poll, args=(1.0 / poll_hz,), daemon=True),
                        threading.Thread(target=self._stream, daemon=True)]
        for t in self.threads:
            t.start()

    def describe(self):
        return f"TETHER · {self.peer[0]} · rpc {self.peer[1]}"

    def log(self, text):
        if self.lognow:
            self.logq.put(f"{time.strftime('%H:%M:%S')}  {text}")

    # ---- the requests: pids, setup, control mode

    def request(self, op, arg):
        """run[+ack]<op, arg>, then wait for its outcome in IDmotorREPLY. it returns the text of the outcome (ok) or raises
        LinkError w/ the reason"""
        try:
            with self.rpclock:
                seq = self.rpc.run(op, arg)
        except tc.TetherError as e:
            self.log(f"tx run[+ack]<{op}, {arg}>  -> {e}")
            raise LinkError(f"{op}: {e}") from None
        deadline = time.monotonic() + REPLY_TIMEOUT_S
        while time.monotonic() < deadline:
            try:
                with self.rpclock:
                    rep = self.rpc.ask("IDmotorREPLY")
            except tc.TetherError:
                rep = None
            if rep is not None and int(rep["seq"]) == int(seq):
                text = OUTCOMES.get(int(rep["outcome"]), f"outcome 0x{int(rep['outcome']):02X}")
                done = bool(rep["done"])
                with self.lock:
                    self.lastreply = (op, done, text)
                self.log(f"tx run[+ack]<{op}, {arg}>  -> seq {seq}: {'done' if done else 'REFUSED: ' + text}")
                if not done:
                    raise LinkError(f"{op}: {text}")
                return text
            time.sleep(0.005)
        self.log(f"tx run[+ack]<{op}, {arg}>  -> seq {seq}: no outcome in {REPLY_TIMEOUT_S} s")
        raise LinkError(f"{op}: no outcome in IDmotorREPLY after {REPLY_TIMEOUT_S} s")

    def setpids(self, p):
        """p: dict w/ PIDS_FIELDS"""
        arg = "{" + ", ".join(f"{k}={num(p[k])}" for k in PIDS_FIELDS) + "}"
        return self.request("OPmotorPIDS", arg)

    def setsetup(self, s):
        """s: dict w/ SETUP_FIELDS"""
        for k, lo, hi in (("flags", 0, 255), ("poles", 0, 255), ("entlr", 0, 255), ("rotencres", -32768, 32767),
                          ("rotindexoff", -32768, 32767)):
            if not lo <= int(s[k]) <= hi:
                raise LinkError(f"{k} {s[k]} out of [{lo}, {hi}]")
        arg = (f"{{nominal={num(s['nominal'])}, peak={num(s['peak'])}, overload={num(s['overload'])}, flags={int(s['flags'])}, "
               f"poles={int(s['poles'])}, entlr={int(s['entlr'])}, reserved=0, rotencres={int(s['rotencres'])}, "
               f"rotindexoff={int(s['rotindexoff'])}}}")
        return self.request("OPmotorSETUP", arg)

    def setmode(self, mode):
        """mode: a name of MODES"""
        if mode not in MODES:
            raise LinkError(f"control mode {mode}: one of {', '.join(MODES)}")
        if mode == "idle":
            self._stop_stream()
        return self.request("OPmotorMODE", str(MODES[mode]))

    def readpids(self):
        with self.rpclock:
            return self.rpc.ask("IDmotorPIDS")

    def readsetup(self):
        with self.rpclock:
            return self.rpc.ask("IDmotorSETUP")

    def checkpids(self, p):
        """True if the board holds these pids (after a tick of the gateway)"""
        return same(self.readpids(), p, PIDS_FIELDS)

    def checksetup(self, s):
        return same(self.readsetup(), s, SETUP_FIELDS)

    # ---- the setpoints

    def start(self, value, mode):
        """OPmotorMODE w/ this control mode, then the setpoints at target_hz w/ this value. both at once: w/ a control mode
        other than idle the watchdog of amc.gtw goes back to idle if no setpoint arrives within 100 ms"""
        if mode not in MODE_UNITS:
            raise LinkError(f"no setpoint for the control mode {mode}")
        if not math.isfinite(float(value)):
            raise LinkError("value not finite")
        with self.lock:
            self.stream = None
        self.request("OPmotorMODE", str(MODES[mode]))        # LinkError if refused (e.g. calibrating)
        with self.lock:
            self.warning = ""
            self.last_error = ""
            self.stream = (float(value), mode)
            self.streamed = 0
        self.log(f"setpoints of {mode} at {1.0 / self.target_period:.0f} Hz: {value:g} {MODE_UNITS[mode]}")

    def setvalue(self, value):
        """a new value for the setpoints that run"""
        if not math.isfinite(float(value)):
            return
        with self.lock:
            if self.stream is not None:
                self.stream = (float(value), self.stream[1])

    def _stop_stream(self):
        with self.lock:
            was = self.stream is not None
            self.stream = None
        if was:
            self.log("setpoints stopped")

    def stop(self):
        """STOP: no more setpoints, and the control mode idle"""
        self._stop_stream()
        return self.request("OPmotorMODE", str(MODES["idle"]))

    def _stream(self):
        nxt = time.monotonic()
        while self.running:
            nxt += self.target_period
            dt = nxt - time.monotonic()
            if dt > 0:
                time.sleep(dt)
            else:
                nxt = time.monotonic()
            with self.lock:
                s = self.stream
            if s is None:
                continue
            value, mode = s
            try:
                with self.rpclock:
                    self.rpc.run("OPmotorTARGET", f"{{value={num(value)}, mode={MODES[mode]}}}")
                    self.writes += 1
                with self.lock:
                    self.streamed += 1
            except tc.TetherError as e:
                with self.lock:
                    self.stream = None
                    self.last_error = f"setpoints stopped: {e}"
                self.log(f"setpoints stopped: {e}")

    # ---- the poller

    def _other_client(self):
        """True if another client wrote setpoints of the bench since the last check"""
        with self.rpclock:
            seq = int(self.rpc.ask("IDmotorBENCH")["seq"])
            mine = self.writes
        other = False
        if self.seen is not None:
            s0, m0 = self.seen
            other = ((seq - s0) & 0xFFFFFFFF) > (mine - m0)
        self.seen = (seq, mine)
        return other

    def _poll(self, period):
        slow = max(1, round(0.2 / period))
        n = 0
        while self.running:
            time.sleep(period)
            try:
                with self.rpclock:
                    st = self.rpc.ask("IDmotorSTATE")
                status, other = None, False
                if n % slow == 0:
                    with self.rpclock:
                        status = self.rpc.ask("IDmotorSTATUS")
                    other = self._other_client()
                n += 1
            except (tc.TetherError, OSError, KeyError, TypeError) as e:
                n += 1
                with self.lock:
                    self.last_error = f"no answer ({e})"
                continue
            now = time.time()
            with self.lock:
                if other and self.stream is not None:
                    self.stream = None
                    self.warning = "setpoints written by another client: the ones of this panel are stopped"
                if self.state is None or st["counter"] != self.state["counter"]:
                    self.statetime = now
                self.state = st
                if status is not None:
                    self.status = status
                target = self.stream[0] if self.stream is not None else None
                self.hist.append((now, float(st["velocity"]), float(st["position"]), float(st["current"]), float(st["pwm"]), target))
                while self.hist and self.hist[0][0] < now - HISTORY_S:
                    self.hist.popleft()
                if self.last_error.startswith("no answer"):
                    self.last_error = ""

    def snapshot(self, since=None):
        """the state for the GUI. since: a time, to have also the samples of the feedback after it"""
        with self.lock:
            snap = {"state": dict(self.state) if self.state else None, "statetime": self.statetime,
                    "status": dict(self.status) if self.status else None, "stream": self.stream, "streamed": self.streamed,
                    "warning": self.warning, "error": self.last_error, "lastreply": self.lastreply}
            if since is not None:
                snap["samples"] = [h for h in self.hist if h[0] >= since]
            return snap

    def close(self):
        self.running = False
        self._stop_stream()
        for t in self.threads:
            t.join(0.5)
        self.rpc.close()
