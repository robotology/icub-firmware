#!/usr/bin/env python3
"""
Panel of the PaXini PX3Q torque sensor, real or emulated (px3q_emulator.py). Two backends, the same window:

    px3q_panel.py --backend tether --board 10.0.1.99                                  through the amcmj1: TETHER rpc only
    px3q_panel.py --backend can --interface vector --channel 0 --app-name none        a CAN master, no board
    px3q_panel.py --backend can ... --listen                                          it only decodes the stream on the bus

The window: the backend and the state, ENABLE / DISABLE, the configuration (canid, ratehz, INIT), the three torques Mx My Mz
(N*m) w/ the rate measured and the samples lost, a plot of the last 10 s, a tooltip on every button, field and value.
tether: the board drives the sensor (OPpaxENABLE ...) and the panel polls IDpaxSTATUS and IDpaxTORQUE at 20 Hz; the stream
of TETHER (7777) stays free for embot-tether str. can: the panel is the master (only one master: the PX3Q of the amcmj1 must
not be enabled); w/ --listen it never transmits, e.g. to look at the frames of the sensor while the amcmj1 drives it.
The calls to the link run in a worker thread, the window reads the link w/ a timer: the link never calls the GUI.
"""

import argparse
import os
import queue
import sys
import time

import paxlink

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "shared"))
from panelkit import Tooltip, Worker     # noqa: E402

PLOT_SECONDS = 10.0
COLORS = {"Mx": "#1f6fb4", "My": "#e07b00", "Mz": "#2a9d3a"}

TIPS = {
    "backend_tether": "Tether: the panel talks to the amcmj1 w/ the rpc of TETHER (UDP 6666) and the board drives the CAN.\n"
                      "It polls IDpaxSTATUS and IDpaxTORQUE at 20 Hz: the stream of TETHER (7777) stays free for\n"
                      "embot-tether str, which shows IDpaxTORQUE at every sample.",
    "backend_can": "CAN: the panel is the CAN master, no board in between. Only one master per sensor:\n"
                   "the PX3Q of the amcmj1 must not be enabled.",
    "backend_listen": "CAN, listen only: the panel never transmits, it decodes the stream of the sensor on the bus\n"
                      "(0x280 + id: Mx My, 0x380 + id: Mz), e.g. while the amcmj1 drives it.",
    "ENABLE": "Init w/ the configuration if needed, then start: the sensor streams Mx My Mz at ratehz.\n"
              "Tether: OPpaxENABLE. CAN: stop, getVersion, setRate, start, each one w/ its ack.",
    "DISABLE": "Stop: the sensor stops streaming. Tether: OPpaxDISABLE. CAN: stop.",
    "INIT": "The configuration, then stop, getVersion, setRate (no start). Only when the sensor is not running.\n"
            "Tether: OPpaxINIT. CAN: the commands of the manual. Listen only: the id to decode.",
    "canid": "The device id of the PX3Q, in [1, 127] (default 0x7F). It is not written in the sensor: it is the id\n"
             "it already has. CAN ids: commands 0x200 + id, replies 0x180 + id, stream 0x280 / 0x380 + id.",
    "ratehz": "The rate of the stream, in [4, 1000] Hz and a multiple of 4 (the command carries Hz / 4).",
    "values": "The last sample: the three torques of the PX3Q in N·m, raw (not zeroed: the sensor is not calibrated).",
    "rate": "The rate measured from the samples (tether: from the counter of IDpaxTORQUE).",
    "lost": "CAN: frames A w/out their B (or the other way round). Tether: not available.",
    "plot": "The last 10 s. Tether: one point per poll (20 Hz); CAN: every sample.",
}


def run_gui(link):
    import tkinter as tk
    from tkinter import ttk

    worker = Worker()
    root = tk.Tk()
    root.title("PX3Q panel")
    root.minsize(860, 0)
    mono = ("Consolas", 10)
    status = tk.StringVar(value="ready")

    def do(what, fn, *args):
        status.set(f"{what} ...")
        worker.submit(what, fn, *args)

    # ---- top
    top = ttk.Frame(root, padding=(10, 8))
    top.pack(fill="x")
    ttk.Label(top, text="PX3Q panel", font=("Segoe UI", 11, "bold")).pack(side="left")
    chip = ttk.Label(top, text=link.describe(), padding=(8, 2), relief="groove")
    chip.pack(side="left", padx=10)
    Tooltip(chip, TIPS["backend_tether"] if link.is_board else TIPS["backend_listen"] if link.listen else TIPS["backend_can"])
    statechip = tk.StringVar(value="")
    ttk.Label(top, textvariable=statechip, padding=(6, 2)).pack(side="left")
    if not link.listen:
        b = ttk.Button(top, text="DISABLE", command=lambda: do("DISABLE", link.disable))
        b.pack(side="right", padx=4)
        Tooltip(b, TIPS["DISABLE"])
        b = ttk.Button(top, text="ENABLE", command=lambda: do("ENABLE", link.enable))
        b.pack(side="right", padx=4)
        Tooltip(b, TIPS["ENABLE"])

    # ---- configuration
    cf = ttk.Frame(root, padding=(10, 2))
    cf.pack(fill="x")
    canid = tk.StringVar(value=hex(link.cfg[0]) if link.cfg else "0x7f")
    ratehz = tk.StringVar(value=str(link.cfg[1]) if link.cfg else "1000")
    lbl = ttk.Label(cf, text="canid")
    lbl.pack(side="left")
    Tooltip(lbl, TIPS["canid"])
    e = ttk.Entry(cf, textvariable=canid, width=7, justify="right")
    e.pack(side="left", padx=4)
    Tooltip(e, TIPS["canid"])
    ttk.Label(cf, text="1 … 127", font=mono, foreground="#555").pack(side="left", padx=(0, 16))
    if not link.listen:
        lbl = ttk.Label(cf, text="ratehz")
        lbl.pack(side="left")
        Tooltip(lbl, TIPS["ratehz"])
        e = ttk.Entry(cf, textvariable=ratehz, width=7, justify="right")
        e.pack(side="left", padx=4)
        Tooltip(e, TIPS["ratehz"])
        ttk.Label(cf, text="4 … 1000, ×4", font=mono, foreground="#555").pack(side="left", padx=(0, 16))

    def do_init():
        try:
            cid = int(canid.get(), 0)
            hz = int(ratehz.get(), 0) if not link.listen else (link.cfg[1] if link.cfg else 1000)
            paxlink.check_cfg(cid, hz)
        except ValueError as ex:
            status.set(f"NOT sent: {ex}")
            return
        do("INIT" if not link.listen else "id to decode", link.init, cid, hz)
    b = ttk.Button(cf, text="INIT" if not link.listen else "Apply", command=do_init)
    b.pack(side="left")
    Tooltip(b, TIPS["INIT"])
    cfgtext = tk.StringVar(value="")
    ttk.Label(cf, textvariable=cfgtext, font=mono, foreground="#555").pack(side="left", padx=12)

    # ---- the values
    vf = ttk.Frame(root, padding=(10, 8))
    vf.pack(fill="x")
    vals = {}
    for name in ("Mx", "My", "Mz"):
        f = ttk.Frame(vf)
        f.pack(side="left", padx=(0, 28))
        ttk.Label(f, text=name, foreground=COLORS[name], font=("Segoe UI", 10, "bold")).pack(anchor="w")
        vals[name] = tk.StringVar(value="—")
        lv = ttk.Label(f, textvariable=vals[name], font=("Consolas", 18))
        lv.pack(anchor="w")
        Tooltip(lv, TIPS["values"])
        ttk.Label(f, text="N·m", foreground="#555").pack(anchor="w")
    side = ttk.Frame(vf)
    side.pack(side="left", padx=10)
    ratetext, losttext, vertext = tk.StringVar(value=""), tk.StringVar(value=""), tk.StringVar(value="")
    lr = ttk.Label(side, textvariable=ratetext, font=mono)
    lr.pack(anchor="w")
    Tooltip(lr, TIPS["rate"])
    ll = ttk.Label(side, textvariable=losttext, font=mono)
    ll.pack(anchor="w")
    Tooltip(ll, TIPS["lost"])
    ttk.Label(side, textvariable=vertext, font=mono, foreground="#555").pack(anchor="w")
    boardtext = tk.StringVar(value="")
    ttk.Label(root, textvariable=boardtext, font=mono, foreground="#555", padding=(10, 0)).pack(anchor="w")

    # ---- the plot: a canvas, three polylines, a symmetric y axis that follows the data
    W, H, PAD = 840, 260, 44
    cv = tk.Canvas(root, width=W, height=H, background="white", highlightthickness=1, highlightbackground="#ccc")
    cv.pack(padx=10, pady=8)
    Tooltip(cv, TIPS["plot"])
    leg = ttk.Frame(root, padding=(10, 0))
    leg.pack(anchor="w")
    for name, col in COLORS.items():
        tk.Label(leg, text=f"— {name}", fg=col, font=("Segoe UI", 9, "bold")).pack(side="left", padx=(0, 12))
    ttk.Label(leg, text=f"last {PLOT_SECONDS:g} s", foreground="#555").pack(side="left")
    yscale = {"max": 1.0}

    def draw(samples, now):
        cv.delete("all")
        if samples:
            peak = max(max(abs(s[1]), abs(s[2]), abs(s[3])) for s in samples)
            target = max(0.1, peak * 1.2)
            yscale["max"] = target if target > yscale["max"] else max(target, yscale["max"] * 0.98)
        ymax = yscale["max"]
        x0, x1, y0, y1 = PAD, W - 10, 10, H - 24

        def X(t):
            return x0 + (x1 - x0) * (1.0 - (now - t) / PLOT_SECONDS)

        def Y(v):
            return (y0 + y1) / 2 - (y1 - y0) / 2 * (v / ymax)
        for v in (-ymax, -ymax / 2, 0.0, ymax / 2, ymax):
            y = Y(v)
            cv.create_line(x0, y, x1, y, fill="#e6e6e6" if v else "#bbbbbb")
            cv.create_text(x0 - 4, y, text=f"{v:.3g}", anchor="e", fill="#555", font=("Segoe UI", 8))
        for k in range(0, int(PLOT_SECONDS) + 1, 2):
            x = X(now - k)
            cv.create_line(x, y1, x, y1 + 4, fill="#999")
            cv.create_text(x, y1 + 12, text=f"-{k} s" if k else "now", fill="#555", font=("Segoe UI", 8))
        if len(samples) < 2:
            return
        step = max(1, len(samples) // (x1 - x0))              # at most one point per pixel
        pts = samples[::step]
        for i, name in enumerate(("Mx", "My", "Mz"), start=1):
            coords = []
            for s in pts:
                coords.extend((X(s[0]), Y(s[i])))
            cv.create_line(*coords, fill=COLORS[name], width=1.5)

    # ---- status line
    low = ttk.Frame(root, padding=(10, 6))
    low.pack(fill="x")
    ttk.Label(low, textvariable=status).pack(side="left")
    errtext = tk.StringVar(value="")
    ttk.Label(low, textvariable=errtext, foreground="#b45309").pack(side="left", padx=12)

    def poll():
        while True:
            try:
                ok, text = worker.results.get_nowait()
            except queue.Empty:
                break
            status.set(text if ok else f"NOT done: {text}")
        now = time.time()
        snap = link.snapshot(since=now - PLOT_SECONDS)
        statechip.set(snap["state"])
        if snap["cfg"]:
            cfgtext.set(f"in use: id 0x{snap['cfg'][0]:02X}" + ("" if link.listen else f", {snap['cfg'][1]} Hz"))
        if snap["last"]:
            _, mx, my, mz = snap["last"]
            for name, v in zip(("Mx", "My", "Mz"), (mx, my, mz)):
                vals[name].set(f"{v:+8.4f}")
        ratetext.set(f"rate  {snap['rate']:7.1f} Hz   samples {snap['count']}")
        losttext.set(f"lost  {snap['lost']}" if not link.is_board else "")
        vertext.set(f"version {snap['version']}" if snap["version"] else "")
        st = snap["status"]
        if st:
            boardtext.set(f"board: {st['state']}, last command {st['lastcommand']}, commands {st['commands']}, errors {st['errors']}")
        errtext.set(snap["error"])
        draw(snap["samples"], now)
        root.after(100, poll)
    poll()

    def on_close():
        worker.close()
        root.destroy()
    root.protocol("WM_DELETE_WINDOW", on_close)
    try:
        root.mainloop()
    except KeyboardInterrupt:
        pass


def main(argv=None):
    ap = argparse.ArgumentParser(description="PX3Q panel: through the amcmj1 (tether) or on the CAN (can, as master or --listen)")
    ap.add_argument("--backend", choices=("tether", "can"), default="tether")
    ap.add_argument("--board", default="10.0.1.99", help="tether: the IP of the board")
    ap.add_argument("--board-port", type=int, default=6666, help="tether: the rpc port of TETHER")
    ap.add_argument("--listen", action="store_true", help="can: never transmit, only decode the stream on the bus")
    ap.add_argument("--interface", default="vector", help="can: python-can interface: vector, virtual, socketcan, pcan ...")
    ap.add_argument("--channel", default="0", help="can: vector: the channel")
    ap.add_argument("--app-name", default="none", help="can: vector: application name in Vector Hardware Config; 'none' = global index")
    ap.add_argument("--bitrate", type=int, default=1000000)
    ap.add_argument("--id", type=lambda s: int(s, 0), default=0x7F, help="can: the device id of the PX3Q, default 0x7F")
    ap.add_argument("--rate", type=int, default=1000, help="can: the rate of the stream in Hz, default 1000")
    a = ap.parse_args(argv)
    if a.backend == "tether":
        try:
            link = paxlink.BoardLink(a.board, a.board_port)
        except (ConnectionError, OSError) as e:
            print(f"cannot use the board: {e}", file=sys.stderr)
            return 1
        try:
            run_gui(link)
        finally:
            link.close()
        return 0
    try:
        import can
    except ImportError:
        print("python-can is needed for the can backend: pip install python-can", file=sys.stderr)
        return 1
    try:
        paxlink.check_cfg(a.id, a.rate)
    except ValueError as e:
        print(e, file=sys.stderr)
        return 1
    kw = {"interface": a.interface, "bitrate": a.bitrate}
    if a.interface == "vector":
        kw.update(channel=int(a.channel), app_name=None if a.app_name.lower() == "none" else a.app_name, fd=False)
    else:
        kw["channel"] = a.channel
    try:
        bus = can.Bus(**kw)
    except Exception as e:                      # noqa
        print(f"cannot open the bus {kw}: {e}", file=sys.stderr)
        return 1
    link = paxlink.CanLink(bus, a.id, a.rate, listen=a.listen, describe=f"CAN · {a.interface} ch {a.channel}")
    try:
        run_gui(link)
    finally:
        link.close()
        bus.shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
