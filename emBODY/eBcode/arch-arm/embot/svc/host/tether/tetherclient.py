#!/usr/bin/env python3
# tetherclient - the client of TETHER (embot::svc::theTETHERservice) for programs: the network side of the host.
#
#   ropcodec.py      the ROP protocol: frames, the text grammar, the Dictionary. no sockets
#   tetherclient.py  this file: RpcClient (rpc socket, 6666) and StreamClient (streaming socket, 7777) over ropcodec.py
#   tether.py        the tool for people (embot-tether rpc / str, page and --cli). its page uses RpcClient
#
# a program that drives a board uses RpcClient directly:
#
#     from tetherclient import RpcClient
#     rpc = RpcClient('10.0.1.99')                  # browses the Dictionary of the board
#     rpc.run('OPcubeENABLE')
#     rpc.run('OPcubeSERVO', '{packet=3, a=1890, b=0, c=0}')
#     print(rpc.ask('IDcubeSTATE'))                 # {'pos': ..., 'vel': ..., ...}
#
# the board serves any number of rpc clients: it replies to the IP:port of each frame, so every RpcClient gets only its
# own replies. the stream instead has one destination per board: the IP of the last sender of MGstreamSTART, port 7777.

import queue
import socket
import threading
import time

import ropcodec as rc       # next to this file (or installed w/ it by pip install -e .)


class TetherError(Exception):
    """no reply from the board, or a nak (the text of the board is in the message)"""


def value_of(spec, data):
    """the value of data as python values: a number, a list (array), a dict (struct), bytes (raw or wrong size)"""
    if len(data) != spec.size or spec.kind == rc.TypeSpec.RAW:
        return bytes(data)
    if spec.kind == rc.TypeSpec.SCALAR:
        vals = spec._values(spec.scalar, spec.count, data)
        return vals[0] if spec.count == 1 else vals
    out = {}
    for name, scalar, count, offset in spec.fields:
        n = rc.SCALARS[scalar][1] * count
        vals = spec._values(scalar, count, data[offset:offset + n])
        out[name] = vals[0] if count == 1 else vals
    return out


def reply_of(frame, vid, what):
    """the say / ack of vid in a reply. raises ProtocolError on no reply, or on a nak (w/ the text of the board)"""
    if frame is None:
        raise rc.ProtocolError(f'no reply to {what}')
    for r in frame.rops:
        if r.id == vid:
            if r.cmd == rc.CMD.nak:
                why = f': {rc.format_text(r.data)}' if r.data else ''
                raise rc.ProtocolError(f'nak to {what}{why}')
            if r.cmd in (rc.CMD.say, rc.CMD.ack):
                return r
    raise rc.ProtocolError(f'the reply to {what} does not contain it')


def transact_all(transact, codec, rops, tries=None):
    """rops in as many frames as needed (Codec.split): the rops of all the replies, in order. a frame w/out reply is
    skipped (e.g. only set w/out ack)"""
    out = []
    for chunk in codec.split(rops):
        frame = transact(chunk, tries)
        if frame is not None:
            out.extend(frame.rops)
    return out


class RpcClient:
    """the rpc socket of a board. thread safe: one transaction at a time, late replies are discarded.

    ip, port         the board (default port 6666)
    localport        0 = any free port (more clients on the same PC are fine)
    timeout, tries   per transaction. a run is never repeated (tries = 1): it is not idempotent
    dictionary       path of a dictionary.toml to use instead of the browse (browse = False), or None
    browse           True: ask the board its Dictionary at once (ConnectionError if it does not answer)"""

    def __init__(self, ip, port=6666, localport=0, timeout=0.5, tries=3, dictionary=None, browse=True):
        self.peer = (ip, port)
        self.timeout = timeout
        self.tries = tries
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        rc.bind_or_exit(self.sock, localport)
        self.sock.connect(self.peer)    # we only receive from the board
        self.lock = threading.Lock()
        self.codec = rc.Codec(rc.Protocol())
        self.protocol = None
        self.info = None
        self.transactions = 0
        self.failures = 0
        if dictionary is not None and not browse:
            self.set_dictionary(rc.Protocol.load(dictionary), None)
        elif browse:
            self.browse()

    # ---- the Dictionary

    def set_dictionary(self, proto, info):
        self.protocol = proto
        self.info = info
        self.codec = rc.Codec(proto if proto is not None else rc.Protocol())
        self.codec.set_limits(info)

    def browse(self):
        """reads the Dictionary of the board. ConnectionError if it does not answer, ProtocolError if it is wrong"""
        info = rc.browse_info(self.transact)
        if info is None:
            raise ConnectionError(f'the board does not answer at {self.peer[0]}:{self.peer[1]}')
        self.set_dictionary(rc.browse(self.transact, info), info)
        return info

    def has(self, name):
        """True if name is in the Dictionary"""
        try:
            vid = self.codec.resolve_id(name)[0]
        except rc.ProtocolError:
            return False
        return self.codec.protocol.entry(vid) is not None

    # ---- transport

    def _drain(self):
        """discards late replies of previous transactions"""
        self.sock.setblocking(False)
        try:
            while True:
                self.sock.recv(65535)
        except (BlockingIOError, OSError):
            pass
        finally:
            self.sock.setblocking(True)

    def transact(self, rops, tries=None):
        """sends rops, returns the decoded reply Frame or None. use tries=1 for what must not be repeated (run)"""
        frame = self.codec.build_frame(rops)
        with self.lock:
            self.transactions += 1
            self._drain()
            for _ in range(tries or self.tries):
                try:
                    self.sock.send(frame)
                except OSError:
                    continue
                deadline = time.monotonic() + self.timeout
                while (left := deadline - time.monotonic()) > 0:
                    self.sock.settimeout(left)
                    try:
                        data = self.sock.recv(65535)
                    except (socket.timeout, OSError):     # OSError: ICMP port unreachable
                        break
                    try:
                        return self.codec.decode_frame(data)
                    except rc.ProtocolError:
                        continue
            self.failures += 1
        return None

    def send(self, rops):
        """sends rops w/out waiting for a reply (e.g. set w/out ack)"""
        with self.lock:
            for frame in self.codec.build_frames(rops):
                self.sock.send(frame)

    # ---- the text grammar of embot-tether rpc --cli

    def line(self, text, tries=None):
        """a line as typed at the prompt, e.g. 'ask<IDcubeSTATE>; run[+ack]<OPcubeSTOP>': the rops of the replies"""
        rops = self.codec.parse_line(text)
        return transact_all(self.transact, self.codec, rops, tries)

    # ---- one ROP, as python values

    def ask(self, name):
        """the value of a variable: a number, a list or a dict {field: value}. TetherError if no reply or nak"""
        vid = self.codec.resolve_id(name)[0]
        try:
            r = reply_of(self.transact([rc.make_rop(rc.CMD.ask, vid)]), vid, f'ask<{name}>')
        except rc.ProtocolError as e:
            raise TetherError(str(e)) from None
        entry = self.codec.protocol.entry(vid)
        return value_of(entry.spec, r.data) if entry is not None else bytes(r.data)

    def set(self, name, value='', ack=False):
        """set<name, value> (value as text in the grammar of the prompt). w/ ack: TetherError if no reply or nak"""
        value = str(value)
        rops = self.codec.parse_line(f'set{"[+ack]" if ack else ""}<{name}' + (f', {value}' if value != '' else '') + '>')
        if not ack:
            self.send(rops)
            return
        try:
            reply_of(self.transact(rops), rops[0].id, f'set<{name}>')
        except rc.ProtocolError as e:
            raise TetherError(str(e)) from None

    def run(self, op, arg=None, ack=True):
        """run<op[, arg]> (arg as text in the grammar of the prompt). w/ ack it returns the result of the operation
        (None if it has none) and raises TetherError on no reply or nak. it is sent once: a run is not repeated"""
        text = f'run{"[+ack]" if ack else ""}<{op}' + (f', {arg}' if arg not in (None, '') else '') + '>'
        rops = self.codec.parse_line(text)
        if not ack:
            self.send(rops)
            return None
        try:
            r = reply_of(self.transact(rops, tries=1), rops[0].id, f'run<{op}>')
        except rc.ProtocolError as e:
            raise TetherError(str(e)) from None
        entry = self.codec.protocol.entry(rops[0].id)
        if not r.data or entry is None:
            return None
        return value_of(entry.result, r.data)

    def close(self):
        self.sock.close()


class StreamClient:
    """the streaming socket: receives the sig<> frames of the board on localport (7777) and pings it every ping
    seconds, so that the stream does not stop (the keepalive of the board). the stream itself is started and stopped
    through an RpcClient: add(), start(), stop() here are shortcuts for it.

    on_frame(frame, rops)  called by the rx thread for every frame of the board: rops = [(name, value)] of its sig<>"""

    def __init__(self, rpc, localport=7777, boardport=7777, ping=2.0, on_frame=None):
        self.rpc = rpc
        self.target = (rpc.peer[0], boardport)
        self.ping_period = ping
        self.on_frame = on_frame
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        rc.bind_or_exit(self.sock, localport)
        self.sock.settimeout(0.05)
        self.frames = 0
        self.bad = 0
        self.last = queue.Queue(maxsize=1)      # the last decoded frame, for a poller
        self.running = True
        self.seq = 0
        self.thread = threading.Thread(target=self._rx, daemon=True)
        self.thread.start()

    # ---- control, through the rpc client

    def add(self, *names):
        for n in names:
            self.rpc.set('MGstreamADD', n, ack=True)

    def start(self, ms=0):
        self.rpc.set('MGstreamSTART', ms, ack=True)

    def stop(self):
        self.rpc.set('MGstreamSTOP', '', ack=True)

    # ---- rx

    def _ping(self):
        self.seq = self.seq % 255 + 1
        try:
            self.sock.sendto(self.rpc.codec.build_frame([rc.make_rop(rc.CMD.ping, self.seq)]), self.target)
        except OSError:
            pass

    def _rx(self):
        nextping = 0.0
        while self.running:
            now = time.monotonic()
            if now >= nextping:
                self._ping()
                nextping = now + self.ping_period
            try:
                data, src = self.sock.recvfrom(65535)
            except (socket.timeout, ConnectionResetError, ConnectionRefusedError):
                continue
            except OSError:
                if not self.running:
                    break
                continue
            if src[0] != self.target[0]:
                continue
            try:
                frame = self.rpc.codec.decode_frame(data)
            except rc.ProtocolError:
                self.bad += 1
                continue
            values = []
            for r in frame.rops:
                if r.cmd != rc.CMD.sig:
                    continue                    # the acks of the pings
                entry = self.rpc.codec.protocol.entry(r.id)
                name = entry.name if entry is not None else f'0x{r.id:02X}'
                values.append((name, value_of(entry.spec, r.data) if entry is not None else bytes(r.data)))
            if not values:
                continue
            self.frames += 1
            if self.last.full():
                try:
                    self.last.get_nowait()
                except queue.Empty:
                    pass
            self.last.put_nowait((frame.time, values))
            if self.on_frame is not None:
                self.on_frame(frame, values)

    def close(self):
        self.running = False
        self.thread.join(0.5)
        self.sock.close()
