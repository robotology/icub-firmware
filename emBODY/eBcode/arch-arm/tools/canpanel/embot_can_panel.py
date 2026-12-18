#!/usr/bin/env python3
"""Panel for the CAN boards w/ embot: messages of the CAN protocol and tests of the CAN driver. See README.md.

    python embot_can_panel.py                                           the window
    python embot_can_panel.py --open --interface vector --channel 0     the window, w/ the CAN already open
    python embot_can_panel.py --run blocked --adr 1                     one test in the terminal, w/out window
    python embot_can_panel.py --run all --adr 1

The CAN is always at 1 Mbps, only the test canfd also uses higher data rates. Vector and the others go through python-can,
esd through its ntcan.dll.
To add a test: write a class derived from Harness and put it in HARNESSES. Its tab appears by itself.
"""
import argparse
import collections
import ctypes
import queue
import sys
import threading
import time
from dataclasses import dataclass

# --------------------------------------------------------------------------------------------------------------------
# the CAN protocol: only what is used in here
# --------------------------------------------------------------------------------------------------------------------

BOARDS = {5: "mtb", 6: "strain", 7: "mais", 11: "mtb4", 12: "strain2", 13: "rfe", 14: "sg3", 15: "psc", 16: "mtb4w",
          17: "pmc", 18: "amcbldc", 19: "bms", 20: "mtb4c", 21: "amc2c", 22: "strain2c", 23: "bat", 24: "amcfoc2c",
          25: "amcmj1_mot"}
LEGACY = (5, 6, 7)              # they are not embot: they know the polling of the analog sensors only

MC_POLLING, AS_POLLING, BOOTLOADER = 0, 2, 7
CLASSES = {0: "mc polling", 1: "mc streaming", 2: "as polling", 3: "as streaming", 4: "skin streaming",
           5: "inertial streaming", 6: "battery streaming", 7: "bootloader"}
STREAMING = (1, 3, 4, 5, 6)

BL_BROADCAST, BL_GET_TIMEOFLIFE, BL_SETCANADDRESS = 0xFF, 0x0E, 0x32
BL_NAMES = {0x00: "board (restart)", 0x01: "address", 0x02: "start", 0x03: "data", 0x04: "end",
            0x0C: "get additional info", 0x0D: "set additional info"}
MC_GET_FIRMWARE_VERSION, AS_GET_FIRMWARE_VERSION = 0x5B, 0x1C
MC_SET_BOARD_ID, AS_SET_BOARD_ADX = 0x32, 0x32

ALL = 0xF                       # the address of everybody


@dataclass
class Frame:
    id: int
    data: bytes = b""
    time: float = 0.0
    fd: bool = False
    brs: bool = False           # CAN FD only: the data are sent at the data rate


def request(cls, adr, *data):
    """a frame from the host, whose address is 0"""
    return Frame((cls << 8) | adr, bytes(data))


def discovery(adr=ALL):
    return request(BOOTLOADER, adr, BL_BROADCAST)


def boardname(t):
    return BOARDS.get(t, f"board type {t}")


@dataclass
class Board:
    adr: int
    type: int
    process: str
    version: str

    def __str__(self):
        return f"{self.adr}: {boardname(self.type)}, {self.process} {self.version}"


def parse_discovery(f):
    """the Board which sends this reply, or None if the frame is something else"""
    if f.fd or (f.id & 0x70F) != (BOOTLOADER << 8) or (f.id >> 4) & 0xF == 0:
        return None
    if len(f.data) not in (4, 5) or f.data[0] != BL_BROADCAST:
        return None
    return Board((f.id >> 4) & 0xF, f.data[1], "bootloader" if len(f.data) == 4 else "application",
                 ".".join(str(b) for b in f.data[2:]))


def duration(us):
    s = us // 1_000_000
    d, h, m, s = s // 86400, s // 3600 % 24, s // 60 % 60, s % 60
    return (f"{d} d " if d else "") + (f"{h} h " if d or h else "") + (f"{m} min " if d or h or m else "") + f"{s} s"


def decode(f):
    """the meaning of a frame, in words"""
    cls, src, dst = (f.id >> 8) & 7, (f.id >> 4) & 0xF, f.id & 0xF
    d, n = f.data, len(f.data)
    if f.fd:
        return f"CAN FD frame, {n} bytes" + (", at the data rate" if f.brs else "")
    if cls in STREAMING:
        return f"{CLASSES[cls]} from {src}, type {dst}"
    if n == 0:
        return f"{CLASSES[cls]}, empty"
    to = "all" if dst == ALL else str(dst)
    host = src == 0
    if cls == BOOTLOADER:
        if d[0] == BL_BROADCAST:
            if host:
                return f"discovery, to {to}"
            b = parse_discovery(f)
            return f"board {b}" if b else f"discovery, reply of {src} not valid"
        if d[0] == BL_GET_TIMEOFLIFE:
            if host:
                return f"get time of life, to {to}"
            return f"board {src}: on since {duration(int.from_bytes(d[1:8], 'little'))}"
        if d[0] == BL_SETCANADDRESS and host:
            return f"set address {d[1]}, to {to}" if n > 1 else "set address, not valid"
        name = BL_NAMES.get(d[0], f"command 0x{d[0]:02X}")
        return f"bootloader: {name}, " + (f"to {to}" if host else f"reply of {src}")
    cmd = d[0] & 0x7F
    if cmd == (MC_GET_FIRMWARE_VERSION if cls == MC_POLLING else AS_GET_FIRMWARE_VERSION):
        if host:
            return f"get firmware version, to {to}"
        if n == 8:
            return f"board {src}: {boardname(d[1])} {d[2]}.{d[3]}.{d[4]}, protocol {d[5]}.{d[6]}"
    if host and n > 1 and cmd == (MC_SET_BOARD_ID if cls == MC_POLLING else AS_SET_BOARD_ADX):
        return f"set address {d[1]}, to {to}"
    return f"{CLASSES[cls]}: command 0x{cmd:02X}, " + (f"to {to}" if host else f"from {src} to {to}")


def parse_address(text, what="adr"):
    try:
        a = int(text.strip(), 0)
    except ValueError:
        a = 0
    if not 1 <= a <= 14:
        raise ValueError(f"{what} must be a number in [1, 14]")
    return a


def parse_frame(idtext, datatext):
    try:
        i = int(idtext.strip(), 16)
    except ValueError:
        i = -1
    if not 0 <= i <= 0x7FF:
        raise ValueError("id must be hexadecimal, in [0, 7FF]")
    try:
        values = [int(t, 16) for t in datatext.replace(",", " ").split()]
    except ValueError:
        values = [-1]
    if len(values) > 8 or any(not 0 <= v <= 0xFF for v in values):
        raise ValueError("data must be at most 8 bytes, hexadecimal and separated by spaces")
    return Frame(i, bytes(values))


# --------------------------------------------------------------------------------------------------------------------
# the adapters
# --------------------------------------------------------------------------------------------------------------------

class PythonCan:
    # the data rate [Mbps] and its timing (prescaler, tseg1, tseg2) w/ a clock of 80 MHz. the sample point is at 75 %, 80 % for 8
    DATARATES = {1: (2, 29, 10), 2: (1, 29, 10), 4: (1, 14, 5), 5: (1, 11, 4), 8: (1, 7, 2)}

    def __init__(self, interface, channel, app_name, fd, rate):
        import can
        self._can = can
        kw = dict(interface=interface, channel=channel)
        if interface == "vector":
            kw.update(channel=int(channel), app_name=None if app_name.lower() in ("", "none") else app_name)
        if fd:
            # 1 Mbps w/ sample point at 80 %. the data rate is used only by the frames w/ bit rate switch
            brp, tseg1, tseg2 = self.DATARATES[rate]
            kw.update(timing=can.BitTimingFd(f_clock=80_000_000,
                                             nom_brp=1, nom_tseg1=63, nom_tseg2=16, nom_sjw=16,
                                             data_brp=brp, data_tseg1=tseg1, data_tseg2=tseg2, data_sjw=tseg2))
        else:
            kw.update(bitrate=1_000_000)
        self._bus = can.Bus(**kw)

    def read(self):
        m = self._bus.recv(0.05)
        if m is None or m.is_error_frame or m.is_extended_id or not m.is_rx:
            return None
        return Frame(m.arbitration_id, bytes(m.data), m.timestamp, m.is_fd, m.bitrate_switch)

    def write(self, f):
        self._bus.send(self._can.Message(arbitration_id=f.id, data=f.data, is_extended_id=False, is_fd=f.fd,
                                         bitrate_switch=f.brs))

    def close(self):
        self._bus.shutdown()


class Esd:
    """adapters of esd (e.g. CAN-USB/2, CAN-USB/400-FD) by means of the NTCAN API, version 5 or later for CAN FD"""

    class CMSG(ctypes.Structure):
        _fields_ = [("id", ctypes.c_int32), ("len", ctypes.c_uint8), ("msg_lost", ctypes.c_uint8),
                    ("reserved", ctypes.c_uint8 * 2), ("data", ctypes.c_uint8 * 8)]

    class CMSG_X(ctypes.Structure):
        _fields_ = [("id", ctypes.c_int32), ("len", ctypes.c_uint8), ("msg_lost", ctypes.c_uint8),
                    ("reserved", ctypes.c_uint8), ("esi", ctypes.c_uint8), ("data", ctypes.c_uint8 * 64),
                    ("timestamp", ctypes.c_uint64)]

    class BAUDRATE_X(ctypes.Structure):
        # tdc (4 bytes) is 0: the adapter compensates the delay of the transceiver by itself
        _fields_ = [("mode", ctypes.c_uint16), ("flags", ctypes.c_uint16), ("tdc", ctypes.c_uint8 * 4),
                    ("arb", ctypes.c_uint16 * 4), ("data", ctypes.c_uint16 * 4)]    # brp, tseg1, tseg2, sjw

    MODE_FD = 0x00040000                    # NTCAN_MODE_FD
    BAUDRATE_MODE_BTR, BAUDRATE_FLAG_FD = 3, 0x0001
    LEN_FD, LEN_NO_BRS = 0x80, 0x10         # in the field len. the bits 0-3 are the DLC
    GET_TIMESTAMP_FREQ = 0x0007
    SIZES = (*range(9), 12, 16, 20, 24, 32, 48, 64)

    def __init__(self, interface, channel, app_name, fd, rate):
        self._dll = ctypes.WinDLL("ntcan.dll")
        self._h = ctypes.c_void_p()
        self._fd, self._freq = fd, 0
        if fd and not hasattr(self._dll, "canSetBaudrateX"):
            raise RuntimeError("this ntcan.dll does not support CAN FD: update the driver of esd")
        self._check(self._dll.canOpen(ctypes.c_int(int(channel)), ctypes.c_uint32(self.MODE_FD if fd else 0), ctypes.c_int32(1000),
                                      ctypes.c_int32(1000), ctypes.c_int32(500), ctypes.c_int32(50),
                                      ctypes.byref(self._h)), "canOpen")
        try:
            if fd:
                brp, tseg1, tseg2 = PythonCan.DATARATES[rate]       # the clock is 80 MHz, as for the Vector
                b = self.BAUDRATE_X(self.BAUDRATE_MODE_BTR, self.BAUDRATE_FLAG_FD)
                b.arb[:], b.data[:] = (1, 63, 16, 16), (brp, tseg1, tseg2, min(tseg2, 8))
                self._check(self._dll.canSetBaudrateX(self._h, ctypes.byref(b)), "canSetBaudrateX")
                freq = ctypes.c_uint64(0)
                if self._dll.canIoctl(self._h, ctypes.c_uint32(self.GET_TIMESTAMP_FREQ), ctypes.byref(freq)) == 0:
                    self._freq = freq.value
            else:
                self._check(self._dll.canSetBaudrate(self._h, ctypes.c_uint32(0)), "canSetBaudrate")     # 0 is 1 Mbps
            for i in range(0x800):
                self._check(self._dll.canIdAdd(self._h, ctypes.c_int32(i)), "canIdAdd")
        except Exception:
            self.close()
            raise

    def _check(self, result, what):
        if result != 0:
            raise RuntimeError(f"NTCAN {what}: error 0x{result & 0xFFFFFFFF:08X}")

    def read(self):
        m, n = (self.CMSG_X if self._fd else self.CMSG)(), ctypes.c_int32(1)
        fn = self._dll.canReadX if self._fd else self._dll.canRead
        if fn(self._h, ctypes.byref(m), ctypes.byref(n), None) != 0 or n.value != 1:
            return None
        if m.id & ~0x7FF:       # extended id or event
            return None
        fd = self._fd and bool(m.len & self.LEN_FD)
        size = self.SIZES[m.len & 0x0F] if fd else min(m.len & 0x0F, 8)
        when = m.timestamp / self._freq if self._freq else time.perf_counter()
        return Frame(m.id, bytes(m.data[:size]), when, fd, fd and not m.len & self.LEN_NO_BRS)

    def write(self, f):
        if f.fd and not self._fd:
            raise RuntimeError("the adapter is not in CAN FD mode")
        m, n = (self.CMSG_X if self._fd else self.CMSG)(), ctypes.c_int32(1)
        m.id, m.len = f.id, self.SIZES.index(len(f.data))
        if f.fd:
            m.len |= self.LEN_FD | (0 if f.brs else self.LEN_NO_BRS)
        for i, b in enumerate(f.data):
            m.data[i] = b
        fn = self._dll.canSendX if self._fd else self._dll.canSend
        self._check(fn(self._h, ctypes.byref(m), ctypes.byref(n)), "canSend")
        if n.value != 1:
            raise RuntimeError("NTCAN canSend: the tx queue is full")

    def close(self):
        self._dll.canClose(self._h)


def open_adapter(interface, channel, app_name, fd, rate):
    return (Esd if interface == "esd" else PythonCan)(interface, channel, app_name, fd, rate)


class Link:
    """an open adapter w/ its reader thread. what is received goes to rx and, as what is sent, to trace"""

    def __init__(self, interface="vector", channel="0", app_name="none"):
        self._cfg = (interface, channel, app_name)
        self.rx = queue.SimpleQueue()
        self.trace = collections.deque(maxlen=5000)     # (time, "TX" / "RX", frame)
        self._lock = threading.Lock()
        self._adapter = None
        self.fd, self.rate = False, 2
        self._open()

    def _open(self):
        self._adapter = open_adapter(*self._cfg, self.fd, self.rate)
        self._run = threading.Event()
        self._run.set()
        self._thread = threading.Thread(target=self._loop, args=(self._adapter, self._run), daemon=True)
        self._thread.start()

    def _loop(self, adapter, run):
        while run.is_set():
            try:
                f = adapter.read()
            except Exception:       # e.g. the adapter is in bus-off: who waits for a reply does not find it and reopens
                time.sleep(0.01)
                continue
            if f is not None:
                self.trace.append((time.perf_counter(), "RX", f))
                self.rx.put(f)

    def isopen(self):
        return self._adapter is not None

    def close(self):
        with self._lock:
            if self._adapter is None:
                return
            self._run.clear()
            self._thread.join(1.0)
            adapter, self._adapter = self._adapter, None
            try:
                adapter.close()
            except Exception:
                pass

    def reopen(self, fd=None, rate=None):
        self.close()
        if fd is not None:
            self.fd = fd
        if rate is not None:
            self.rate = rate
        self._open()

    def send(self, f, trace=True):
        with self._lock:
            if self._adapter is None:
                raise RuntimeError("the CAN is not open")
            self._adapter.write(f)
        if trace:
            self.trace.append((time.perf_counter(), "TX", f))

    def clear(self):
        while True:
            try:
                self.rx.get_nowait()
            except queue.Empty:
                return

    def wait(self, match, timeout, count=None):
        """the frames for which match is true: until they are count, or until the timeout"""
        out, end = [], time.perf_counter() + timeout
        while (count is None or len(out) < count) and (left := end - time.perf_counter()) > 0:
            try:
                f = self.rx.get(timeout=left)
            except queue.Empty:
                break
            if match(f):
                out.append(f)
        return out


# --------------------------------------------------------------------------------------------------------------------
# the messages
# --------------------------------------------------------------------------------------------------------------------

def discover(link, adr=ALL, timeout=0.3):
    """the boards which reply to the discovery. w/ a single address it returns at the first reply"""
    link.clear()
    link.send(discovery(adr))
    match = (lambda f: parse_discovery(f) is not None) if adr == ALL else \
            (lambda f: (b := parse_discovery(f)) is not None and b.adr == adr)
    return [parse_discovery(f) for f in link.wait(match, timeout, None if adr == ALL else 1)]


def msg_discovery(link, adr):
    found = sorted(discover(link, adr), key=lambda b: b.adr)
    return "found  " + ";  ".join(map(str, found)) if found else "nobody answers"


def msg_get_firmware_version(link, adr):
    cls, cmd = MC_POLLING, MC_GET_FIRMWARE_VERSION
    if adr != ALL:
        found = discover(link, adr)
        if found and found[0].type in LEGACY:
            cls, cmd = AS_POLLING, AS_GET_FIRMWARE_VERSION
    link.clear()
    link.send(request(cls, adr, cmd, 2, 0))
    got = link.wait(lambda f: (f.id & 0x70F) == (cls << 8) and f.id & 0xF0 and len(f.data) == 8 and f.data[0] & 0x7F == cmd,
                    0.3, None if adr == ALL else 1)
    return ";  ".join(map(decode, got)) or "nobody answers"


def msg_get_timeoflife(link, adr):
    link.clear()
    link.send(request(BOOTLOADER, adr, BL_GET_TIMEOFLIFE))
    got = link.wait(lambda f: (f.id & 0x70F) == (BOOTLOADER << 8) and f.id & 0xF0 and len(f.data) == 8
                    and f.data[0] == BL_GET_TIMEOFLIFE, 0.3, None if adr == ALL else 1)
    return ";  ".join(map(decode, got)) or "nobody answers"


def msg_set_address(link, adr, new):
    """the board does not reply to this message, so we check w/ the discovery, before and after"""
    if adr == ALL:
        raise ValueError("SET ADDRESS is for one board only: select adr")
    if adr == new:
        raise ValueError("the new address is the same as adr")
    at = [b.adr for b in discover(link)]
    if at.count(adr) != 1:
        raise ValueError(f"nobody answers at address {adr}" if adr not in at else f"more than one board at address {adr}")
    if new in at:
        raise ValueError(f"address {new} is already used by another board")
    link.send(request(BOOTLOADER, adr, BL_SETCANADDRESS, new))
    for _ in range(5):          # the board writes it in its storage
        time.sleep(0.2)
        at = [b.adr for b in discover(link)]
        if new in at and adr not in at:
            return f"address changed: {adr} -> {new}"
    raise ValueError(f"the board has not changed its address to {new}")


# --------------------------------------------------------------------------------------------------------------------
# the tests
# --------------------------------------------------------------------------------------------------------------------

PASS, FAIL, NOTVALID, NOTDONE, STOPPED = "PASS", "FAIL", "NOT VALID", "NOT DONE", "STOPPED"


class Stop(Exception):
    """the user has pressed STOP"""


class NotDone(Exception):
    """the test cannot be done, e.g. there is no board"""


class Context:
    """what a test can use. ui must have log(text), tell(text) and ask(text, button), which waits for the button"""

    def __init__(self, link, adr, ui, rate=1):
        self.link, self.adr, self.ui, self.rate = link, adr, ui, rate
        self.stop = threading.Event()

    def check(self):
        if self.stop.is_set():
            raise Stop()

    def log(self, text):
        self.ui.log(text)

    def tell(self, text):
        self.ui.tell(text)

    def ask(self, text, button):
        self.ui.ask(text, button, self.stop)
        self.check()

    def sleep(self, seconds):
        self.stop.wait(seconds)
        self.check()

    def replies(self, count, timeout):
        return self.link.wait(lambda f: (b := parse_discovery(f)) is not None and b.adr == self.adr, timeout, count)

    def alive(self, timeout=0.2):
        try:
            return len(discover(self.link, self.adr, timeout)) > 0
        except Exception:       # e.g. the adapter is in bus-off
            return False


class Harness:
    name = ""
    description = ""
    rounds = 10
    fd = False                  # True if the adapter must be opened in CAN FD mode
    rates = ()                  # the data rates [Mbps] among which the user can choose
    confirm = None              # a text that the user must confirm before the test

    def unsuitable(self, board):
        """why the test makes no sense w/ this board, or None"""
        return None

    def run(self, ctx, rounds):
        """it returns the verdict and a short detail"""
        raise NotImplementedError


FILLER = Frame(0x0E0, bytes(8))  # high priority, from the address 14 to the address 0: no board takes it
NFILLERS = 12                    # about 1.4 ms


class Blocked(Harness):
    """the bus is kept busy w/ frames of higher priority, so that the board cannot transmit its replies.
    a driver which loses the frames when the hw fifo is full sends only some of them"""
    name = "blocked"
    description = "8 discoveries while the bus is kept busy. The board must send all the 8 replies."
    NREQUESTS = 8                # more than the 3 elements of the hw tx fifo of STM32G4 and STM32L4

    def run(self, ctx, rounds):
        worst, valid, n = self.NREQUESTS, 0, self.NREQUESTS
        for r in range(rounds):
            ctx.check()
            ctx.link.clear()
            for _ in range(n):
                for _ in range(NFILLERS):
                    ctx.link.send(FILLER, trace=False)
                ctx.link.send(discovery(ctx.adr))
            for _ in range(2 * NFILLERS):
                ctx.link.send(FILLER, trace=False)
            got = ctx.replies(n, 0.5)
            # if the bus was really busy, all the replies come together at the end
            spread = (got[-1].time - got[0].time) * 1000 if got else 0.0
            ok = spread < 3.0
            ctx.log(f"round {r + 1:2}: [{'#' * len(got):.<{n}}] {len(got)} replies of {n}, in {spread:.1f} ms"
                    + ("" if ok else "  not valid: the bus had gaps"))
            if ok:
                valid += 1
                worst = min(worst, len(got))
            ctx.sleep(0.05)
        if valid == 0:
            return NOTVALID, "the adapter cannot keep the bus busy"
        return (PASS if worst == n else FAIL), f"{worst} replies of {n}" + (f", {valid} valid rounds of {rounds}" if valid < rounds else "")


class FDframe(Harness):
    """CAN FD frames of 64 bytes w/out bit rate switch: the transceivers are not involved.
    a driver which copies them in a buffer of 8 bytes overwrites its stack"""
    name = "fdframe"
    description = "CAN FD frames of 64 bytes. The board must ignore them and still answer."
    fd = True
    confirm = "motor power is off"

    def unsuitable(self, board):
        if board.type in (17, 18):
            return None
        return f"the {boardname(board.type)} does not use the CAN FD format: such a frame is an error for it"

    def run(self, ctx, rounds):
        for r in range(rounds):
            ctx.check()
            ctx.link.clear()
            ctx.link.send(Frame(discovery(ctx.adr).id, bytes([BL_BROADCAST] * 64), fd=True))
            if ctx.replies(1, 0.1):
                ctx.log(f"frame {r + 1:2}: taken as a valid classic frame")
                return FAIL, "taken as a valid classic frame"
            if not ctx.alive():
                ctx.log(f"frame {r + 1:2}: the board does not answer any more. Switch it off and on")
                return FAIL, f"frame {r + 1}: no more answers"
            ctx.log(f"frame {r + 1:2}: ignored, the board still answers")
        return PASS, f"{rounds} frames ignored"


class BusOff(Harness):
    """w/out a recovery the peripheral stays off the bus until the reset"""
    name = "busoff"
    description = "You short CAN_H and CAN_L for a moment. The board must come back without a reset."
    rounds = 10

    def run(self, ctx, rounds):
        for r in range(rounds):
            ctx.tell(f"Round {r + 1} of {rounds}: short CAN_H and CAN_L now")
            lost = 0
            while lost < 5:
                ctx.check()
                try:            # the fillers keep the reply waiting: it is likely that the short finds the board in transmission
                    ctx.link.clear()
                    ctx.link.send(discovery(ctx.adr), trace=False)
                    for _ in range(5 * NFILLERS):
                        ctx.link.send(FILLER, trace=False)
                    lost = 0 if ctx.replies(1, 0.1) else lost + 1
                except Exception:
                    lost += 1
                    time.sleep(0.02)
            ctx.ask("Communication lost. Remove the short", "SHORT REMOVED")
            ctx.tell("Waiting for the board")
            end, back = time.perf_counter() + 10.0, False
            while not back and time.perf_counter() < end:
                ctx.check()
                try:            # also the adapter may be in bus-off
                    ctx.link.reopen()
                    time.sleep(0.1)
                    back = ctx.alive()
                except Exception:
                    time.sleep(0.5)
            if not back:
                ctx.log(f"round {r + 1:2}: the board does not come back. Switch it off and on")
                return FAIL, f"round {r + 1}: no answer in 10 s"
            ctx.log(f"round {r + 1:2}: the board is back")
        return PASS, f"back {rounds} times of {rounds}"


FDTEST = 6                      # the class used by the messages of the firmware examples/can-fd of the amcbldc
FD_INFO, FD_ECHO, FD_BURST, FD_STATISTICS, FD_CLEAR, FD_DATARATE = range(6)
FD_VERSIONS = {1: 9, 2: 11}     # of these messages: how many values has the reply to STATISTICS
FD_SIZES = (*range(2, 9), 12, 16, 20, 24, 32, 48, 64)


class CanFD(Harness):
    """classic, CAN FD and CAN FD w/ bit rate switch, mixed. it needs the firmware examples/can-fd, which sends back
    every frame w/ the bits inverted: so, it must receive and transmit it correctly"""
    name = "canfd"
    description = "CAN FD in both directions, at the chosen data rate. The board must have the firmware can-fd."
    fd = True
    rates = tuple(PythonCan.DATARATES)
    FORMATS = ("classic", "fd", "fd+brs")       # in the order of embot::hw::can::fd::Format
    WINDOW = 8                                  # requests sent w/out waiting
    NBURST = 500
    STATS = ("tx dropped", "tx refused", "tx failed", "rx dropped", "rx lost", "rx discarded", "bus-off", "tx max fill", "rx max fill",
             "bus errors", "data phase errors")
    ERRORS = STATS[:7]

    def __init__(self):
        self.n = 0
        self.nstats = {}        # address: how many values has the reply to STATISTICS
        self.others = []        # the contexts of the other boards on the bus

    def send(self, ctx, cmd, *data, fmt=0):
        self.n = (self.n + 1) & 0xFF
        f = request(FDTEST, ctx.adr, cmd, self.n, *data)
        f.fd, f.brs = fmt > 0, fmt > 1
        ctx.link.send(f)
        return f

    def isreply(self, ctx, f, cmd):
        return f.id == (FDTEST << 8 | ctx.adr << 4) and len(f.data) >= 2 and f.data[0] == cmd

    def ask(self, ctx, cmd, *data, count=1, timeout=0.3):
        """the replies to a command in classic format"""
        ctx.link.clear()
        q = self.send(ctx, cmd, *data)
        return ctx.link.wait(lambda f: self.isreply(ctx, f, cmd) and f.data[1] == q.data[1] and not f.fd, timeout, count)

    def prepare(self, ctx):
        """every board on the bus must have the same data rate: one w/ another data rate destroys the frames of the others"""
        self.others = []
        for adr in sorted({b.adr for b in discover(ctx.link)} - {ctx.adr}):
            o = Context(ctx.link, adr, ctx.ui, ctx.rate)
            o.stop = ctx.stop
            self.others.append(o)
        for c in (*self.others, ctx):
            try:
                self.setrate(c)
            except NotDone as e:
                raise NotDone(f"{e}. Disconnect board {c.adr}") if c is not ctx else e
        for c in (*self.others, ctx):
            if not self.ask(c, FD_CLEAR):
                raise NotDone(f"board {c.adr}: no answer to the command CLEAR")

    def setrate(self, ctx):
        """it verifies the firmware and it gives it the data rate"""
        code = self.rates.index(ctx.rate)
        got = self.ask(ctx, FD_INFO)
        if not got or len(got[0].data) != 6:
            raise NotDone(f"board {ctx.adr} does not have the firmware can-fd")
        if got[0].data[2] not in FD_VERSIONS:
            raise NotDone(f"the firmware can-fd has version {got[0].data[2]} of the messages, unknown to the panel")
        self.nstats[ctx.adr] = FD_VERSIONS[got[0].data[2]]
        if got[0].data[3] != code:
            ctx.log(f"board {ctx.adr} restarts w/ data rate {ctx.rate} Mbps")
            self.send(ctx, FD_DATARATE, code, ~code & 0xFF)
            end = time.perf_counter() + 10.0
            while True:
                ctx.sleep(0.2)
                got = self.ask(ctx, FD_INFO)
                if got and got[0].data[3] == code:
                    break
                if time.perf_counter() > end:
                    raise NotDone(f"board {ctx.adr} has not changed the data rate: maybe it does not support it")

    def echo(self, ctx, fmt):
        """every size of a format. it returns how many replies are correct, how many are expected"""
        sizes = FD_SIZES[:7] if fmt == 0 else FD_SIZES
        waiting, good = {}, 0
        todo = list(sizes)
        ctx.link.clear()
        while todo or waiting:
            ctx.check()
            while todo and len(waiting) < self.WINDOW:
                size = todo.pop(0)
                q = self.send(ctx, FD_ECHO, *((self.n * 7 + 29 * i) & 0xFF for i in range(size - 2)), fmt=fmt)
                waiting[q.data[1]] = q
            got = ctx.link.wait(lambda f: self.isreply(ctx, f, FD_ECHO) and f.data[1] in waiting, 0.3, 1)
            if not got:
                break
            f = got[0]
            q = waiting.pop(f.data[1])
            if (f.fd, f.brs) == (q.fd, q.brs) and f.data[2:] == bytes(b ^ 0xFF for b in q.data[2:]):
                good += 1
            else:
                ctx.log(f"  {self.FORMATS[fmt]}, {len(q.data)} bytes: wrong reply, {len(f.data)} bytes")
        return good, len(sizes)

    def burst(self, ctx, fmt, size):
        """the board sends many frames as fast as it can. it returns how many arrive in order and the rate in kbyte/s"""
        ctx.link.clear()
        q = self.send(ctx, FD_BURST, fmt, size, self.NBURST & 0xFF, self.NBURST >> 8)
        got = ctx.link.wait(lambda f: self.isreply(ctx, f, FD_BURST) and f.data[1] == q.data[1], 3.0, self.NBURST)
        good = 0
        for f in got:
            if (f.fd, f.brs, len(f.data)) == (fmt > 0, fmt > 1, size) and int.from_bytes(f.data[2:4], "little") == good \
                    and all(b == (good + i) & 0xFF for i, b in enumerate(f.data[4:], 4)):
                good += 1
        seconds = got[-1].time - got[0].time if len(got) > 1 else 0.0
        return good, (len(got) - 1) * size / seconds / 1000 if seconds > 0 else 0.0

    def statistics(self, ctx):
        return self.ask(ctx, FD_STATISTICS, count=self.nstats[ctx.adr])

    def recover(self, ctx):
        """the replies w/ the statistics after a failure. also the adapter may be in bus-off, so it must be opened again"""
        end = time.perf_counter() + 5.0
        while time.perf_counter() < end and not ctx.stop.is_set():
            try:
                ctx.link.reopen()
                time.sleep(0.1)
                got = self.statistics(ctx)
                if len(got) == self.nstats[ctx.adr]:
                    return got
            except Exception:
                time.sleep(0.5)
        return []

    def values(self, ctx, got):
        """the statistics of the board, from its replies"""
        values = {self.STATS[f.data[2]]: int.from_bytes(f.data[4:8], "little") for f in got if f.data[2] < len(self.STATS)}
        ctx.log(f"statistics of board {ctx.adr}: " + (", ".join(f"{k} {v}" for k, v in values.items()) or "no answer from the board"))
        return values

    def run(self, ctx, rounds):
        self.prepare(ctx)
        got = []
        try:
            for r in range(rounds):
                res = []
                for fmt, name in enumerate(self.FORMATS):
                    good, n = self.echo(ctx, fmt)
                    res.append(f"{name} {good}/{n}")
                    if good != n:
                        ctx.log(f"round {r + 1:2}: " + ", ".join(res))
                        ctx.log("the board may insist w/ a frame that nobody takes: switch it off and on")
                        return FAIL, f"{name} at {ctx.rate} Mbps: {good} replies of {n}" if fmt == 2 else f"{name}: {good} replies of {n}"
                ctx.log(f"round {r + 1:2}: " + ", ".join(res))
            for fmt, size in ((0, 8), (1, 64), (2, 64)):
                ctx.check()
                good, speed = self.burst(ctx, fmt, size)
                ctx.log(f"burst of {self.NBURST} frames, {self.FORMATS[fmt]}, {size} bytes: {good} in order, {speed:.0f} kbyte/s")
                if good != self.NBURST:
                    return FAIL, f"burst {self.FORMATS[fmt]}: {good} frames of {self.NBURST}"
            got = self.statistics(ctx)
            if len(got) != self.nstats[ctx.adr]:
                return FAIL, "no statistics from the board"
            values = self.values(ctx, got)
            bad = [f"{k} {values[k]}" for k in self.ERRORS if values.get(k)]
            if bad:
                return FAIL, "statistics: " + ", ".join(bad)
            detail = f"{ctx.rate} Mbps, {rounds} rounds, {speed:.0f} kbyte/s"
            if "bus errors" in values:      # not a failure: the hardware has sent those frames again. but it tells the margin
                where = " also in the data phase" if values["data phase errors"] else ""
                detail += f", {values['bus errors']} bus errors{where}"
            for o in self.others:           # they check all the frames and they destroy the ones that they see wrong
                detail += f"; board {o.adr}: {self.values(o, self.statistics(o)).get('bus errors', 'unknown')} bus errors"
            return PASS, detail
        finally:        # before the adapter goes back to classic CAN, the CAN FD frames must be over
            end = time.perf_counter() + 2.0
            while time.perf_counter() < end and ctx.link.wait(lambda f: True, 0.1, 1):
                pass
            if not got and not ctx.stop.is_set():       # the test has failed before its end: the statistics may tell why
                self.values(ctx, self.recover(ctx))
                for o in self.others:
                    self.values(o, self.statistics(o))


HARNESSES = [Blocked(), FDframe(), BusOff(), CanFD()]


def run_harness(h, ctx, rounds):
    """it returns the board (or None), the verdict and the detail"""
    board = None
    try:
        found = []
        for _ in range(5):
            ctx.check()
            found = discover(ctx.link, ctx.adr, 0.2)
            if found:
                break
        if not found:
            raise NotDone(f"nobody answers at address {ctx.adr}")
        board = found[0]
        if board.process == "bootloader":
            raise NotDone("the board is in the bootloader: wait for the application")
        if (why := h.unsuitable(board)):
            raise NotDone(why)
        if h.fd:
            ctx.link.reopen(fd=True, rate=ctx.rate if h.rates else None)
            if not ctx.alive(0.5):
                raise NotDone("no answer w/ the adapter in CAN FD mode")
        return board, *h.run(ctx, rounds)
    except Stop:
        return board, STOPPED, ""
    except NotDone as e:
        return board, NOTDONE, str(e)
    except Exception as e:      # noqa: e.g. the adapter has no CAN FD
        return board, NOTDONE, f"{type(e).__name__}: {e}"
    finally:
        if h.fd or not ctx.link.isopen():
            try:
                ctx.link.reopen(fd=False)
            except Exception:
                pass


# --------------------------------------------------------------------------------------------------------------------
# the terminal
# --------------------------------------------------------------------------------------------------------------------

class Terminal:
    def log(self, text):
        print("  " + text)

    def tell(self, text):
        print("  " + text)

    def ask(self, text, button, stop):
        input(f"  {text}, then press Enter ")


def run_terminal(a):
    link = Link(a.interface, a.channel, a.app_name)
    results = []
    try:
        # canfd needs its own firmware, so it is not in all
        for h in [x for x in HARNESSES if a.run == x.name or (a.run == "all" and not x.rates)]:
            print(f"\n--- {h.name}: {h.description}")
            if h.confirm and input(f"  {h.confirm}? [yes/no] ").strip().lower() != "yes":
                results.append((h.name, NOTDONE, f"not confirmed: {h.confirm}"))
                continue
            board, verdict, detail = run_harness(h, Context(link, a.adr, Terminal(), a.rate), a.rounds or h.rounds)
            print(f"  {verdict}: {detail}" + (f" [{board}]" if board else ""))
            results.append((h.name, verdict, detail))
            if a.run == "all" and verdict == FAIL:
                input("  switch the board off and on, wait 10 seconds and press Enter ")
    finally:
        link.close()
    print("\n=== summary")
    for name, verdict, detail in results:
        print(f"{name:10}{verdict:10} {detail}")
    return 0 if all(v == PASS for _, v, _ in results) else 1


# --------------------------------------------------------------------------------------------------------------------
# the window. the calls to the CAN run in a thread, one at a time. only the main thread touches tkinter
# --------------------------------------------------------------------------------------------------------------------

class Tooltip:
    """a tooltip on a widget, after 500 ms of hover"""

    def __init__(self, widget, text):
        self.w, self.text, self.tip, self.after = widget, text, None, None
        widget.bind("<Enter>", self._enter, add="+")
        widget.bind("<Leave>", self._leave, add="+")
        widget.bind("<ButtonPress>", self._leave, add="+")

    def _enter(self, _ev):
        if self.after is None:
            self.after = self.w.after(500, self._show)

    def _show(self):
        import tkinter as tk
        self.after = None
        self.tip = tk.Toplevel(self.w)
        self.tip.wm_overrideredirect(True)
        self.tip.wm_geometry(f"+{self.w.winfo_rootx() + 12}+{self.w.winfo_rooty() + self.w.winfo_height() + 6}")
        tk.Label(self.tip, text=self.text, justify="left", background="#ffffe8", relief="solid", borderwidth=1,
                 font=("Segoe UI", 9), padx=6, pady=4).pack()

    def _leave(self, _ev=None):
        if self.after is not None:
            self.w.after_cancel(self.after)
            self.after = None
        if self.tip is not None:
            self.tip.destroy()
            self.tip = None


class Worker:
    """runs the calls one at a time in its own thread. done(ok, value) is executed by the window, w/ its timer"""

    def __init__(self):
        self.q, self.results = queue.SimpleQueue(), queue.SimpleQueue()
        self.busy = False
        threading.Thread(target=self._loop, daemon=True).start()

    def submit(self, fn, done):
        self.busy = True
        self.q.put((fn, done))

    def _loop(self):
        while True:
            fn, done = self.q.get()
            try:
                r = (True, fn())
            except Exception as e:      # noqa: the window shows it
                r = (False, str(e) or type(e).__name__)
            self.results.put((done, *r))

    def poll(self):
        while True:
            try:
                done, ok, value = self.results.get_nowait()
            except queue.Empty:
                return
            self.busy = False
            done(ok, value)


TIPS = {
    "app": "Vector only: the application in Vector Hardware Config.\nnone: the channel is the global one, 0 is the first.",
    "channel": "vector: the number of the channel. esd: the number of the net.",
    "DISCOVERY": "Who is on the bus: type, process and version.",
    "VERSION": "Version of the application and of the CAN protocol.",
    "LIFE": "Time since the last restart of the board.",
    "SET": "It gives a new address to the board at adr. The board keeps it also after the power off.\n"
           "The panel checks before that the new address is free, and after that the board has it.",
    "SEND": "id: hexadecimal, standard. data: up to 8 bytes, hexadecimal.",
    "repeat": "SEND every so many ms, until STOP. The period is not precise.",
    "streaming": "It does not show the frames that the boards stream.",
    "rate": "The speed of the data when the frame has the bit rate switch. The arbitration is always at 1 Mbps.\n"
            "If the board has another one, the panel changes it and the board restarts.",
    "note": "A free text for the results, e.g. which firmware is on the board.",
    "report": "It copies the results of all the tests as a markdown table.",
}
COLORS = {PASS: "#15803d", FAIL: "#b91c1c"}
MAXROWS = 2000


class Window:
    def __init__(self, a):
        import tkinter as tk
        from tkinter import ttk
        self.tk, self.ttk = tk, ttk
        self.link, self.worker = None, Worker()
        self.ctx = None                 # the test which is running
        self.repeating = None           # the stop event of the repeated send
        self.t0 = None
        self.root = root = tk.Tk()
        root.title("embot CAN panel")
        root.minsize(860, 560)
        self.mono = ("Consolas", 10)
        self.status = tk.StringVar(value="open the CAN")
        self._top(a)
        self.tabs = ttk.Notebook(root)
        self.tabs.pack(fill="both", expand=True, padx=10, pady=(4, 0))
        self._messages(a)
        self.pages = [HarnessPage(self, h) for h in HARNESSES]
        low = ttk.Frame(root, padding=(10, 6))
        low.pack(fill="x")
        ttk.Label(low, textvariable=self.status).pack(side="left")
        root.protocol("WM_DELETE_WINDOW", self.close)
        self._poll()
        if a.open:
            self.open_close()

    # ---- pieces
    def button(self, parent, text, command, tip=None, **pack):
        b = self.ttk.Button(parent, text=text, command=command)
        b.pack(**{"side": "left", "padx": 4, **pack})
        if tip:
            Tooltip(b, tip)
        return b

    def entry(self, parent, label, value, width, tip=None):
        v = self.tk.StringVar(value=value)
        w = self.ttk.Label(parent, text=label)
        w.pack(side="left", padx=(4, 2))
        e = self.ttk.Entry(parent, textvariable=v, width=width)
        e.pack(side="left", padx=(0, 6))
        if tip:
            Tooltip(w, tip)
            Tooltip(e, tip)
        v.widget = e
        return v

    def _top(self, a):
        ttk, top = self.ttk, self.ttk.Frame(self.root, padding=(10, 8))
        top.pack(fill="x")
        ttk.Label(top, text="interface").pack(side="left")
        self.interface = self.tk.StringVar(value=a.interface)
        ttk.Combobox(top, textvariable=self.interface, values=("vector", "esd"), width=9).pack(side="left", padx=4)
        self.channel = self.entry(top, "channel", a.channel, 5, TIPS["channel"])
        self.app = self.entry(top, "app", a.app_name, 11, TIPS["app"])
        ttk.Label(top, text="1 Mbps").pack(side="left", padx=4)
        self.openbutton = self.button(top, "OPEN", self.open_close)
        self.led = self.tk.Label(top, text="● closed", fg="#6b7280")
        self.led.pack(side="left", padx=6)

    def _messages(self, a):
        tk, ttk = self.tk, self.ttk
        page = ttk.Frame(self.tabs, padding=(6, 8))
        self.tabs.add(page, text="Messages")
        r = ttk.Frame(page)
        r.pack(fill="x", pady=2)
        ttk.Label(r, text="to:").pack(side="left", padx=4)
        self.to = tk.StringVar(value="adr")
        ttk.Radiobutton(r, text="all", variable=self.to, value="all").pack(side="left", padx=4)
        ttk.Radiobutton(r, text="adr", variable=self.to, value="adr").pack(side="left", padx=(4, 0))
        self.adr = tk.StringVar(value=str(a.adr))       # shared w/ the tabs of the tests
        e = ttk.Entry(r, textvariable=self.adr, width=4)
        e.pack(side="left", padx=(2, 12))
        e.bind("<FocusIn>", lambda _e: self.to.set("adr"))
        self.button(r, "DISCOVERY", lambda: self.message(msg_discovery), TIPS["DISCOVERY"])
        self.button(r, "GET FW VERSION", lambda: self.message(msg_get_firmware_version), TIPS["VERSION"])
        self.button(r, "GET TIME OF LIFE", lambda: self.message(msg_get_timeoflife), TIPS["LIFE"])
        self.button(r, "SET ADDRESS", self.set_address, TIPS["SET"], side="right")
        self.newadr = tk.StringVar(value="")
        ttk.Entry(r, textvariable=self.newadr, width=4).pack(side="right")
        ttk.Label(r, text="new address").pack(side="right", padx=4)

        r = ttk.Frame(page)
        r.pack(fill="x", pady=2)
        self.freeid = self.entry(r, "free frame:  id", "701", 6, TIPS["SEND"])
        self.freedata = self.entry(r, "data", "FF", 26, TIPS["SEND"])
        self.sendbutton = self.button(r, "SEND", self.send_free, TIPS["SEND"])
        self.repeat = tk.BooleanVar(value=False)
        c = ttk.Checkbutton(r, text="repeat every", variable=self.repeat)
        c.pack(side="left", padx=(10, 2))
        Tooltip(c, TIPS["repeat"])
        self.period = tk.StringVar(value="100")
        ttk.Entry(r, textvariable=self.period, width=6).pack(side="left")
        ttk.Label(r, text="ms").pack(side="left", padx=2)

        r = ttk.Frame(page)
        r.pack(fill="x", pady=(8, 2))
        ttk.Label(r, text="Traffic", font=("Segoe UI", 10, "bold")).pack(side="left", padx=4)
        self.button(r, "SAVE", self.save, side="right")
        self.button(r, "CLEAR", self.clear, side="right")
        self.hide = tk.BooleanVar(value=True)
        c = ttk.Checkbutton(r, text="hide streaming", variable=self.hide)
        c.pack(side="right", padx=8)
        Tooltip(c, TIPS["streaming"])
        self.traffic = self.table(page, (("time [s]", 80), ("", 40), ("id", 60), ("data", 210), ("meaning", 380)), 14)

    def table(self, parent, columns, height):
        ttk = self.ttk
        f = ttk.Frame(parent)
        f.pack(fill="both", expand=True, padx=4, pady=2)
        t = ttk.Treeview(f, columns=[str(i) for i in range(len(columns))], show="headings", height=height)
        for i, (name, width) in enumerate(columns):
            t.heading(str(i), text=name, anchor="w")
            t.column(str(i), width=width, stretch=i == len(columns) - 1, anchor="w")
        s = ttk.Scrollbar(f, command=t.yview)
        t.configure(yscrollcommand=s.set)
        s.pack(side="right", fill="y")
        t.pack(side="left", fill="both", expand=True)
        t.tag_configure("TX", foreground="#1f6fb4", font=self.mono)
        t.tag_configure("RX", font=self.mono)
        for k, c in COLORS.items():
            t.tag_configure(k, foreground=c)
        return t

    # ---- actions
    def ready(self):
        """True if a new operation can start"""
        if self.link is None:
            self.status.set("the CAN is not open")
        elif self.ctx is not None:
            self.status.set("a test is running: press its STOP first")
        elif self.repeating is not None:
            self.status.set("a frame is being repeated: press STOP first")
        elif self.worker.busy:
            self.status.set("wait for the end of the previous operation")
        else:
            return True
        return False

    def open_close(self):
        if self.link is not None:
            if self.repeating is not None:
                self.send_free()
            if self.ctx is not None or self.worker.busy:
                self.status.set("stop the test first" if self.ctx else "wait for the end of the previous operation")
                return
            self.link.close()
            self.link = None
            self._show_open("closed")
            return
        if self.worker.busy:
            return
        cfg = (self.interface.get().strip(), self.channel.get().strip(), self.app.get().strip())
        self.status.set("opening ...")

        def done(ok, value):
            if ok:
                self.link = value
                self._show_open("open")
            else:
                self.status.set(f"cannot open the CAN: {value}")
        self.worker.submit(lambda: Link(*cfg), done)

    def _show_open(self, text):
        is_open = self.link is not None
        self.led.configure(text=f"● {text}", fg=COLORS[PASS] if is_open else "#6b7280")
        self.openbutton.configure(text="CLOSE" if is_open else "OPEN")
        self.status.set(text)

    def show_outcome(self, ok, value):
        self.status.set(value if ok else f"NOT done: {value}")

    def message(self, fn):
        try:
            adr = ALL if self.to.get() == "all" else parse_address(self.adr.get())
        except ValueError as e:
            self.status.set(f"NOT sent: {e}")
            return
        if self.ready():
            link = self.link
            self.status.set("...")
            self.worker.submit(lambda: fn(link, adr), self.show_outcome)

    def set_address(self):
        try:
            if self.to.get() == "all":
                raise ValueError("SET ADDRESS is for one board only: select adr")
            adr, new = parse_address(self.adr.get()), parse_address(self.newadr.get(), "the new address")
        except ValueError as e:
            self.status.set(f"NOT sent: {e}")
            return

        def done(ok, value):
            self.show_outcome(ok, value)
            if ok:
                self.adr.set(str(new))
        if self.ready():
            link = self.link
            self.status.set("...")
            self.worker.submit(lambda: msg_set_address(link, adr, new), done)

    def send_free(self):
        if self.repeating is not None:
            self.repeating.set()
            return
        try:
            f = parse_frame(self.freeid.get(), self.freedata.get())
            period = None
            if self.repeat.get():
                if not self.period.get().strip().isdigit() or int(self.period.get()) < 1:
                    raise ValueError("the period must be at least 1 ms")
                period = int(self.period.get()) / 1000
        except ValueError as e:
            self.status.set(f"NOT sent: {e}")
            return
        if not self.ready():
            return
        link = self.link
        if period is None:
            self.worker.submit(lambda: link.send(f) or f"sent 0x{f.id:03X}", self.show_outcome)
            return
        self.repeating = stop = threading.Event()
        self.sendbutton.configure(text="STOP")
        self.status.set("repeating ...")

        def loop():
            n, t = 0, time.perf_counter()
            while not stop.is_set():
                link.send(f)
                n += 1
                t = max(t + period, time.perf_counter() - period)       # if late, we dont send a burst
                stop.wait(max(0.0, t - time.perf_counter()))
            return f"sent 0x{f.id:03X} {n} times"

        def done(ok, value):
            self.repeating = None
            self.sendbutton.configure(text="SEND")
            self.show_outcome(ok, value)
        self.worker.submit(loop, done)

    def clear(self):
        self.traffic.delete(*self.traffic.get_children())
        self.t0 = None

    def save(self):
        from tkinter import filedialog
        name = filedialog.asksaveasfilename(defaultextension=".txt", filetypes=[("text", "*.txt")], initialfile="can-traffic.txt")
        if not name:
            return
        rows = [self.traffic.item(i, "values") for i in self.traffic.get_children()]
        try:
            with open(name, "w", encoding="utf-8") as out:
                for t, way, i, data, meaning in rows:
                    out.write(f"{t:>10}  {way}  {i}  {data:<24} {meaning}\n")
            self.status.set(f"saved {len(rows)} frames")
        except OSError as e:
            self.status.set(f"NOT saved: {e}")

    def report(self):
        lines = ["| Time | Test | Board | Note | Result | Detail |", "|---|---|---|---|---|---|"]
        for p in self.pages:
            for i in p.results.get_children():
                t, board, note, verdict, detail = (str(v).replace("|", "/") for v in p.results.item(i, "values"))
                lines.append(f"| {t} | {p.h.name} | {board} | {note} | {verdict} | {detail} |")
        self.root.clipboard_clear()
        self.root.clipboard_append("\n".join(lines) + "\n")
        self.status.set(f"copied {len(lines) - 2} results")

    # ---- the timer
    def _poll(self):
        self.worker.poll()
        for p in self.pages:
            p.poll()
        if self.link is not None:
            self._show_traffic()
        self.root.after(50, self._poll)

    def _show_traffic(self):
        t, trace = self.traffic, self.link.trace
        follow = t.yview()[1] >= 0.999
        n = 0
        while trace and n < 200:
            when, way, f = trace.popleft()
            if self.hide.get() and way == "RX" and (f.id >> 8) & 7 in STREAMING:
                continue
            if self.t0 is None:
                self.t0 = when
            data = f.data.hex(" ").upper() if len(f.data) <= 8 else f.data[:6].hex(" ").upper() + f" ... ({len(f.data)})"
            t.insert("", "end", values=(f"{when - self.t0:.3f}", way, f"0x{f.id:03X}", data, decode(f)), tags=(way,))
            n += 1
        if n:
            rows = t.get_children()
            if len(rows) > MAXROWS:
                t.delete(*rows[:len(rows) - MAXROWS])
            if follow:
                t.yview_moveto(1.0)

    def close(self):
        if self.ctx is not None:
            self.ctx.stop.set()
        if self.repeating is not None:
            self.repeating.set()
        if self.link is not None:
            self.link.close()
        self.root.destroy()


class HarnessPage:
    """the tab of a test. log, tell and ask are called by the thread of the test: they only put in a queue"""

    def __init__(self, window, harness):
        w, h, tk, ttk = window, harness, window.tk, window.ttk
        self.w, self.h = window, harness
        self.q = queue.SimpleQueue()
        self.answer = threading.Event()
        page = ttk.Frame(w.tabs, padding=(6, 8))
        w.tabs.add(page, text=h.name)
        ttk.Label(page, text=h.description).pack(anchor="w", padx=4, pady=(0, 4))
        self.confirmed = tk.BooleanVar(value=h.confirm is None)
        if h.confirm:
            ttk.Checkbutton(page, text=h.confirm, variable=self.confirmed).pack(anchor="w", padx=4, pady=2)
        r = ttk.Frame(page)
        r.pack(fill="x", pady=2)
        ttk.Label(r, text="adr").pack(side="left", padx=(4, 2))
        ttk.Entry(r, textvariable=w.adr, width=4).pack(side="left", padx=(0, 6))
        self.rounds = w.entry(r, "rounds", str(h.rounds), 5)
        self.rate = tk.StringVar(value=str(h.rates[0]) if h.rates else "1")
        if h.rates:
            ttk.Label(r, text="data rate [Mbps]").pack(side="left", padx=(4, 2))
            c = ttk.Combobox(r, textvariable=self.rate, values=[str(x) for x in h.rates], width=4, state="readonly")
            c.pack(side="left", padx=(0, 6))
            Tooltip(c, TIPS["rate"])
        self.note = w.entry(r, "note", "", 28, TIPS["note"])
        w.button(r, "RUN", self.run)
        w.button(r, "STOP", self.stop)
        self.bar = tk.Frame(page, height=44)
        self.bar.pack(fill="x", padx=4, pady=4)
        self.bar.pack_propagate(False)
        self.plain = self.bar.cget("background")
        self.told = tk.Label(self.bar, text="", font=("Segoe UI", 12, "bold"), anchor="w")
        self.told.pack(side="left", padx=8)
        self.ok = ttk.Button(self.bar, command=self._answered)
        self.text = tk.Text(page, height=11, font=w.mono, state="disabled", background="white", relief="solid", borderwidth=1)
        self.text.pack(fill="both", expand=True, padx=4, pady=2)
        r = ttk.Frame(page)
        r.pack(fill="x", pady=(6, 2))
        ttk.Label(r, text="Results", font=("Segoe UI", 10, "bold")).pack(side="left", padx=4)
        w.button(r, "COPY REPORT", w.report, TIPS["report"], side="right")
        w.button(r, "CLEAR", lambda: self.results.delete(*self.results.get_children()), side="right")
        self.results = w.table(page, (("time", 80), ("board", 210), ("note", 150), ("result", 80), ("detail", 300)), 6)

    # ---- called by the thread of the test
    def log(self, text):
        self.q.put(("log", text))

    def tell(self, text):
        self.q.put(("tell", text))

    def ask(self, text, button, stop):
        self.answer.clear()
        self.q.put(("ask", text, button))
        while not self.answer.wait(0.05) and not stop.is_set():
            pass

    # ---- called by the window
    def _answered(self):
        self._instruct("")
        self.answer.set()

    def _instruct(self, text, button=None):
        color = "#fef3c7" if text else self.plain
        self.bar.configure(background=color)
        self.told.configure(text=text, background=color, foreground="#92400e")
        if button:
            self.ok.configure(text=button)
            self.ok.pack(side="right", padx=8)
        else:
            self.ok.pack_forget()

    def run(self):
        w = self.w
        try:
            adr = parse_address(w.adr.get())
            if not self.rounds.get().strip().isdigit() or int(self.rounds.get()) < 1:
                raise ValueError("rounds must be at least 1")
            if not self.confirmed.get():
                raise ValueError(f"tick '{self.h.confirm}' first")
        except ValueError as e:
            w.status.set(f"NOT started: {e}")
            return
        if not w.ready():
            return
        rounds, note = int(self.rounds.get()), self.note.get().strip()
        self.text.configure(state="normal")
        self.text.delete("1.0", "end")
        self.text.configure(state="disabled")
        ctx = w.ctx = Context(w.link, adr, self, int(self.rate.get()))
        w.status.set(f"{self.h.name}: running")

        def done(_ok, value):
            self.poll()
            w.ctx = None
            self._instruct("")
            board, verdict, detail = value if _ok else (None, NOTDONE, value)
            self.results.insert("", 0, values=(time.strftime("%H:%M:%S"), str(board) if board else f"{adr}: ?", note, verdict, detail),
                                tags=(verdict,))
            w.status.set(f"{self.h.name}: {verdict}" + (f", {detail}" if detail else ""))
        w.worker.submit(lambda: run_harness(self.h, ctx, rounds), done)

    def stop(self):
        if self.w.ctx is not None and self.w.ctx.ui is self:
            self.w.ctx.stop.set()

    def poll(self):
        while True:
            try:
                what, text, *more = self.q.get_nowait()
            except queue.Empty:
                return
            if what == "log":
                self.text.configure(state="normal")
                self.text.insert("end", text + "\n")
                self.text.see("end")
                self.text.configure(state="disabled")
            else:
                self._instruct(text, *more)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--interface", default="vector", help="vector, esd or any interface of python-can")
    p.add_argument("--channel", default="0", help="channel of the adapter. w/ esd: the net number")
    p.add_argument("--app-name", default="none", help="vector only: application in Vector Hardware Config, or none")
    p.add_argument("--adr", type=int, default=1, choices=range(1, 15), metavar="[1-14]", help="CAN address of the board")
    p.add_argument("--open", action="store_true", help="open the CAN at startup")
    p.add_argument("--run", choices=["all", *(h.name for h in HARNESSES)], help="run the test in the terminal, w/out window")
    p.add_argument("--rounds", type=int, default=None, help="w/ --run: repetitions, default 10")
    p.add_argument("--rate", type=int, default=1, choices=sorted(PythonCan.DATARATES), help="w/ --run canfd: data rate in Mbps, default 1")
    a = p.parse_args(argv)
    if a.run:
        return run_terminal(a)
    Window(a).root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
