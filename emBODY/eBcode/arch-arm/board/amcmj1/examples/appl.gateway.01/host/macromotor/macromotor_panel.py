#!/usr/bin/env python3
"""
Bench panel of the macromotor of the amcmj1 (amc.mot on the CM7, driven by amc.gtw on the CM4), through TETHER rpc only:

    macromotor_panel.py --board 10.0.1.99                 the board
    macromotor_panel.py --board 127.0.0.1 --board-port 16666     test/host/tether_pcgateway (amc.gtw on the PC, emulated motor)

The window (motorlink.MotorLink does the talking):
  - top: the link, the readiness of the macromotor, STOP (no more setpoints, control mode idle)
  - configuration: current limits and motor config (OPmotorSETUP), current and velocity PIDs (OPmotorPIDS), each w/ send and
    read (IDmotorSETUP / IDmotorPIDS compared w/ the fields: equal or different). The defaults come from
    [devices.motor_macro.config] of host/speedgoat/sgact_panel.toml (--spec, or load), the same config of the Speedgoat
  - readiness: unconfigured / calibrating (w/ the calibration in progress and its time) / ready / failed
  - control: START sends the control mode chosen (OPmotorMODE) and then OPmotorTARGET at 50 Hz w/ the value of the field or
    of the slider (it can change while it runs); STOP -> idle. The watchdog of amc.gtw goes back to idle after 100 ms w/out a
    setpoint: so the mode and the setpoints go together, and if the panel dies the motor stops. "send OPmotorMODE" sends
    the mode alone (e.g. to see why it is refused)
  - feedback: IDmotorSTATE (current, velocity, position, pwm, control mode, counter, the bits of faults), IDmotorSTATUS
  - plots of the last 10 s: velocity (and the setpoint), position, current and pwm
  - log: the requests and their outcome
The calls to the link run in a worker thread, the window reads the link w/ a timer: the link never calls the GUI.
"""

import argparse
import os
import queue
import sys
import time

import motorlink as ml

_SHARED = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "shared")
sys.path.insert(0, _SHARED)
from panelkit import Plot, Tooltip, Worker     # noqa: E402

PLOT_SECONDS = 10.0
STALE_S = 0.5                                   # no new state for longer: the feedback is old

# used if sgact_panel.toml is not found: the values of that file (flags 0x09: qenc + index)
FALLBACK = {"curkp": 0.31, "curki": 200.0, "curkd": 0.0, "velkp": 0.0001, "velki": 0.0007, "velkd": 0.0,
            "nominal": 5.0, "peak": 6.0, "overload": 8.0, "flags": 0x09, "poles": 20, "entlr": 0, "rotencres": -3760, "rotindexoff": 338}

# the order of sgact_spec.MMCFG_NAMES -> the names of MOTORpids / MOTORsetup
MMCFG_TO_FIELDS = ("curkp", "curki", "curkd", "velkp", "velki", "velkd", "nominal", "peak", "overload", "flags", "poles", "entlr",
                   "rotencres", "rotindexoff")

TIPS = {
    "link": "TETHER rpc (UDP 6666) only: the commands socket (5001) and the rpc of the gateway (5002) stay to the Speedgoat.\n"
            "amc.gtw refuses this bench while the Speedgoat sends command frames.",
    "STOP": "No more setpoints, then OPmotorMODE idle.",
    "send_setup": "OPmotorSETUP: current limits and motor config. Only in idle.\nWith qenc, amc.mot then calibrates the quad "
                  "encoder (offset search if the index offset is -1, else index homing).",
    "read_setup": "ask<IDmotorSETUP>: what amc.gtw gave to amc.mot, compared with the fields.",
    "send_pids": "OPmotorPIDS: the current and the velocity PID. Only in idle.",
    "read_pids": "ask<IDmotorPIDS>: what amc.gtw gave to amc.mot, compared with the fields.",
    "send_all": "OPmotorSETUP, then OPmotorPIDS.",
    "load": "The config of the motor_macro from sgact_panel.toml: the same that the Speedgoat gives at its init.",
    "send_mode": "OPmotorMODE alone: refused while the macromotor is not ready (pids and setup, then the calibration of the qenc).\n"
                 "A control mode other than idle w/out setpoints goes back to idle after 100 ms (watchdog): use START to run.",
    "START": "OPmotorMODE w/ the control mode chosen, then OPmotorTARGET at 50 Hz w/ the value of the field (or of the slider),\n"
             "which can change while it runs. Enabled when the macromotor is ready.",
    "STOPidle": "No more setpoints, then OPmotorMODE idle.",
    "faults": "IDmotorSTATE.faults. Bits 0-7 from amc.mot, 8-15 set by amc.gtw.",
    "readiness": "From IDmotorSTATE: configured, and the bits 9-14 of faults.",
    "log": "The requests of the panel and their outcome (IDmotorREPLY).",
}


def load_defaults(path):
    """the config of the motor_macro of sgact_panel.toml -> (dict of the fields, a text that says where it comes from)"""
    try:
        import sgact_spec
        spec = sgact_spec.load(path)
        values = dict(zip(MMCFG_TO_FIELDS, spec.mmcfg))
        for k in ("flags", "poles", "entlr", "rotencres", "rotindexoff"):
            values[k] = int(values[k])               # the TOML reader gives numbers: these are integers
        return values, os.path.basename(spec.path) if hasattr(spec, "path") else "sgact_panel.toml"
    except Exception as e:                      # noqa: no file, no tomllib, a wrong file: the placeholders
        return dict(FALLBACK), f"built-in defaults ({e})"


def run_gui(link, specpath):
    import tkinter as tk
    from tkinter import ttk

    worker = Worker()
    root = tk.Tk()
    root.title("macromotor panel - amc.gtw / amc.mot")
    root.minsize(1100, 0)
    mono = ("Consolas", 10)
    status = tk.StringVar(value="ready")

    def do(what, fn, *args):
        status.set(f"{what} ...")
        worker.submit(what, fn, *args)

    def number(var, name, integer=False):
        try:
            return int(var.get(), 0) if integer else float(var.get())
        except ValueError:
            raise ValueError(f"{name}: not a{'n integer' if integer else ' number'}") from None

    def field(parent, row, col, default, width=8, tip=None):
        v = tk.StringVar(value=str(default))
        e = ttk.Entry(parent, textvariable=v, width=width, justify="right")
        e.grid(row=row, column=col, padx=3, pady=3)
        if tip:
            Tooltip(e, tip)
        return v

    # ---- top
    top = ttk.Frame(root, padding=(10, 8))
    top.pack(fill="x")
    ttk.Label(top, text="macromotor panel", font=("Segoe UI", 11, "bold")).pack(side="left")
    chip = ttk.Label(top, text=link.describe(), padding=(8, 2), relief="groove")
    chip.pack(side="left", padx=10)
    Tooltip(chip, TIPS["link"])
    readychip = tk.Label(top, text="", padx=10, pady=2, font=("Segoe UI", 10, "bold"))
    readychip.pack(side="left")
    Tooltip(readychip, TIPS["readiness"])
    calibtext = tk.StringVar(value="")
    ttk.Label(top, textvariable=calibtext, font=mono).pack(side="left", padx=8)
    stopbtn = tk.Button(top, text="STOP", bg="#c2410c", fg="white", activebackground="#9a3412", font=("Segoe UI", 10, "bold"),
                        width=8, command=lambda: do("STOP", link.stop))
    stopbtn.pack(side="right")
    Tooltip(stopbtn, TIPS["STOP"])

    body = ttk.Frame(root, padding=(10, 0))
    body.pack(fill="x")
    left = ttk.Frame(body)
    left.pack(side="left", fill="both", anchor="n")
    right = ttk.Frame(body)
    right.pack(side="left", fill="both", expand=True, anchor="n", padx=(10, 0))

    # ---- configuration
    defaults, origin = load_defaults(specpath)
    cfg = ttk.LabelFrame(left, text="configuration", padding=8)
    cfg.pack(fill="x")
    origintext = tk.StringVar(value=f"defaults: {origin}")
    orow = ttk.Frame(cfg)
    orow.grid(row=0, column=0, columnspan=12, sticky="w")
    ttk.Label(orow, textvariable=origintext, foreground="#555").pack(side="left")
    vars_ = {}

    ttk.Label(cfg, text="current limits", width=14).grid(row=1, column=0, sticky="w")
    for i, (k, lbl) in enumerate((("nominal", "nominal"), ("peak", "peak"), ("overload", "overload"))):
        ttk.Label(cfg, text=lbl).grid(row=1, column=1 + 2 * i, sticky="e")
        vars_[k] = field(cfg, 1, 2 + 2 * i, defaults[k])
    ttk.Label(cfg, text="A").grid(row=1, column=7, sticky="w")

    ttk.Label(cfg, text="motor config", width=14).grid(row=2, column=0, sticky="w")
    flagvars = {}
    fl = ttk.Frame(cfg)
    fl.grid(row=2, column=1, columnspan=8, sticky="w")
    for name, bit in ml.FLAGS.items():
        flagvars[name] = tk.BooleanVar(value=bool(int(defaults["flags"]) & bit))
        ttk.Checkbutton(fl, text=name, variable=flagvars[name]).pack(side="left", padx=(0, 6))
    ttk.Label(cfg, text="poles").grid(row=3, column=1, sticky="e")
    vars_["poles"] = field(cfg, 3, 2, defaults["poles"], width=5)
    ttk.Label(cfg, text="entlr").grid(row=3, column=3, sticky="e")
    vars_["entlr"] = field(cfg, 3, 4, defaults["entlr"], width=5)
    ttk.Label(cfg, text="resolution").grid(row=3, column=5, sticky="e")
    vars_["rotencres"] = field(cfg, 3, 6, defaults["rotencres"], width=7)
    ttk.Label(cfg, text="index offset").grid(row=4, column=5, sticky="e")
    vars_["rotindexoff"] = field(cfg, 4, 6, defaults["rotindexoff"], width=7, tip="-1: offset search (once per motor); >= 0: index homing")
    ttk.Label(cfg, text="-1 = offset search", foreground="#555").grid(row=4, column=7, columnspan=3, sticky="w")
    setupres = tk.StringVar(value="--")

    def setup_of_fields():
        s = {k: number(vars_[k], k) for k in ("nominal", "peak", "overload")}
        s.update({k: number(vars_[k], k, integer=True) for k in ("poles", "entlr", "rotencres", "rotindexoff")})
        s["flags"] = sum(bit for name, bit in ml.FLAGS.items() if flagvars[name].get())
        return s

    def pids_of_fields():
        return {k: number(vars_[k], k) for k in ml.PIDS_FIELDS}

    def send_setup():
        try:
            s = setup_of_fields()
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        setupres.set("--")
        do("OPmotorSETUP", link.setsetup, s)

    def read_setup():
        try:
            s = setup_of_fields()
        except ValueError as e:
            status.set(f"NOT read: {e}")
            return

        def job():
            setupres.set("✓ equal" if link.checksetup(s) else "≠ different")
        do("read IDmotorSETUP", job)

    br = ttk.Frame(cfg)
    br.grid(row=5, column=1, columnspan=9, sticky="w", pady=(4, 6))
    b = ttk.Button(br, text="send OPmotorSETUP", command=send_setup)
    b.pack(side="left")
    Tooltip(b, TIPS["send_setup"])
    b = ttk.Button(br, text="read IDmotorSETUP", command=read_setup)
    b.pack(side="left", padx=6)
    Tooltip(b, TIPS["read_setup"])
    ttk.Label(br, textvariable=setupres, width=12).pack(side="left")

    for r, (label, keys) in enumerate((("current PID", ("curkp", "curki", "curkd")), ("velocity PID", ("velkp", "velki", "velkd"))), start=6):
        ttk.Label(cfg, text=label, width=14).grid(row=r, column=0, sticky="w")
        for i, k in enumerate(keys):
            ttk.Label(cfg, text=("kp", "ki", "kd")[i]).grid(row=r, column=1 + 2 * i, sticky="e")
            vars_[k] = field(cfg, r, 2 + 2 * i, defaults[k])
    pidsres = tk.StringVar(value="--")

    def send_pids():
        try:
            p = pids_of_fields()
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        pidsres.set("--")
        do("OPmotorPIDS", link.setpids, p)

    def read_pids():
        try:
            p = pids_of_fields()
        except ValueError as e:
            status.set(f"NOT read: {e}")
            return

        def job():
            pidsres.set("✓ equal" if link.checkpids(p) else "≠ different")
        do("read IDmotorPIDS", job)

    def send_all():
        try:
            s, p = setup_of_fields(), pids_of_fields()
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return

        def job():
            link.setsetup(s)
            link.setpids(p)
        do("OPmotorSETUP + OPmotorPIDS", job)

    def load():
        d, o = load_defaults(specpath)
        for k, v in d.items():
            if k in vars_:
                vars_[k].set(str(v))
        for name, bit in ml.FLAGS.items():
            flagvars[name].set(bool(int(d["flags"]) & bit))
        origintext.set(f"defaults: {o}")
        setupres.set("--")
        pidsres.set("--")

    b = ttk.Button(orow, text="load", command=load)
    b.pack(side="left", padx=8)
    Tooltip(b, TIPS["load"])

    bp = ttk.Frame(cfg)
    bp.grid(row=8, column=1, columnspan=9, sticky="w", pady=(4, 0))
    b = ttk.Button(bp, text="send OPmotorPIDS", command=send_pids)
    b.pack(side="left")
    Tooltip(b, TIPS["send_pids"])
    b = ttk.Button(bp, text="read IDmotorPIDS", command=read_pids)
    b.pack(side="left", padx=6)
    Tooltip(b, TIPS["read_pids"])
    ttk.Label(bp, textvariable=pidsres, width=12).pack(side="left")
    b = ttk.Button(bp, text="send all (setup, pids)", command=send_all)
    b.pack(side="left", padx=(20, 0))
    Tooltip(b, TIPS["send_all"])

    # ---- control
    ctl = ttk.LabelFrame(left, text="control", padding=8)
    ctl.pack(fill="x", pady=(8, 0))
    ttk.Label(ctl, text="control mode", width=14).grid(row=0, column=0, sticky="w")
    modevar = tk.StringVar(value="speedvoltage")
    cb = ttk.Combobox(ctl, textvariable=modevar, values=list(ml.MODES), state="readonly", width=14)
    cb.grid(row=0, column=1, columnspan=2, sticky="w")
    b = ttk.Button(ctl, text="send OPmotorMODE", command=lambda: do(f"OPmotorMODE {modevar.get()}", link.setmode, modevar.get()))
    b.grid(row=0, column=3, padx=6)
    Tooltip(b, TIPS["send_mode"])
    boardmode = tk.StringVar(value="board says: -")
    ttk.Label(ctl, textvariable=boardmode, font=("Segoe UI", 9, "bold")).grid(row=0, column=4, columnspan=3, sticky="e")

    ttk.Label(ctl, text="setpoint", width=14).grid(row=1, column=0, sticky="w")
    valuevar = field(ctl, 1, 1, "90.0", width=10)
    unitvar = tk.StringVar(value="deg/s")
    ttk.Label(ctl, textvariable=unitvar, width=6).grid(row=1, column=2, sticky="w")
    ttk.Label(ctl, text="range ±").grid(row=1, column=3, sticky="e")
    rangevar = field(ctl, 1, 4, "360", width=7)
    slider = tk.Scale(ctl, from_=-360, to=360, orient="horizontal", length=380, showvalue=False, resolution=0.1)
    slider.grid(row=2, column=0, columnspan=7, sticky="we", pady=(2, 4))
    slider.set(90.0)
    guard = {"busy": False}

    def on_slider(v):
        if guard["busy"]:
            return
        valuevar.set(f"{float(v):.4g}")
        link.setvalue(float(v))
    slider.configure(command=on_slider)

    def on_value(*_a):
        try:
            v = float(valuevar.get())
        except ValueError:
            return
        guard["busy"] = True
        slider.set(v)
        guard["busy"] = False
        link.setvalue(v)
    valuevar.trace_add("write", on_value)

    def on_range(*_a):
        try:
            r = abs(float(rangevar.get()))
        except ValueError:
            return
        if r > 0:
            slider.configure(from_=-r, to=r)
    rangevar.trace_add("write", on_range)

    def on_mode(*_a):
        m = modevar.get()
        unitvar.set(ml.MODE_UNITS.get(m, ""))
        rangevar.set({"current": "1", "speedvoltage": "360", "openloop": "50"}.get(m, rangevar.get()))
    modevar.trace_add("write", on_mode)

    def start():
        try:
            v = number(valuevar, "setpoint")
        except ValueError as e:
            status.set(f"NOT started: {e}")
            return
        do(f"START {modevar.get()} {v:g}", link.start, v, modevar.get())

    bar = ttk.Frame(ctl)
    bar.grid(row=3, column=0, columnspan=7, sticky="w")
    startbtn = tk.Button(bar, text="START: mode + setpoints @ 50 Hz", bg="#bbf7d0", activebackground="#86efac", font=("Segoe UI", 9, "bold"),
                         command=start)
    startbtn.pack(side="left")
    Tooltip(startbtn, TIPS["START"])
    b = tk.Button(bar, text="STOP → idle", bg="#fecaca", activebackground="#fca5a5", font=("Segoe UI", 9, "bold"),
                  command=lambda: do("STOP", link.stop))
    b.pack(side="left", padx=8)
    Tooltip(b, TIPS["STOPidle"])
    streamtext = tk.StringVar(value="")
    ttk.Label(bar, textvariable=streamtext, foreground="#555").pack(side="left", padx=6)
    ttk.Label(ctl, text="no setpoint for 100 ms: amc.gtw goes back to idle", foreground="#555").grid(row=4, column=0, columnspan=7, sticky="w")

    # ---- feedback
    fb = ttk.LabelFrame(right, text="feedback  IDmotorSTATE", padding=8)
    fb.pack(fill="x")
    fbtext = tk.StringVar(value="no state yet")
    ttk.Label(fb, textvariable=fbtext, font=mono, justify="left").pack(anchor="w")
    bits = ttk.Frame(fb)
    bits.pack(anchor="w", pady=(6, 0))
    Tooltip(bits, TIPS["faults"])
    bitlabels = {}
    for col, who in enumerate(("amc.mot", "amc.gtw")):
        ttk.Label(bits, text=who, foreground="#555").grid(row=2 * col, column=0, sticky="w")
        row = ttk.Frame(bits)
        row.grid(row=2 * col + 1, column=0, sticky="w")
        for bit, name, src in ml.FAULT_BITS:
            if src == who:
                lb = tk.Label(row, text=f"{bit} {name}", relief="groove", padx=4, font=("Segoe UI", 8))
                lb.pack(side="left", padx=1, pady=1)
                bitlabels[bit] = lb
        if who == "amc.gtw":
            lb = tk.Label(row, text="10-11 calib: none", relief="groove", padx=4, font=("Segoe UI", 8))
            lb.pack(side="left", padx=1, pady=1)
            bitlabels["calib"] = lb
    sttext = tk.StringVar(value="")
    stf = ttk.LabelFrame(right, text="counters  IDmotorSTATUS", padding=8)
    stf.pack(fill="x", pady=(8, 0))
    ttk.Label(stf, textvariable=sttext, font=mono).pack(anchor="w")
    warntext = tk.StringVar(value="")
    ttk.Label(right, textvariable=warntext, foreground="#b45309", wraplength=520).pack(anchor="w", pady=(6, 0))

    # ---- plots
    pf = ttk.LabelFrame(root, text="plots, last 10 s", padding=6)
    pf.pack(fill="x", padx=10, pady=(8, 0))
    plots = (Plot(pf, 390, 140, PLOT_SECONDS, [("velocity", "#1f77b4"), ("setpoint", "#d62728")], "deg/s", minspan=10.0),
             Plot(pf, 390, 140, PLOT_SECONDS, [("position", "#2ca02c")], "deg", symmetric=False, minspan=10.0),
             Plot(pf, 390, 140, PLOT_SECONDS, [("current A", "#9467bd"), ("pwm %", "#8c564b")], "", minspan=0.1))
    for pl in plots:
        pl.widget().pack(side="left", padx=2)

    # ---- status line and log
    low = ttk.Frame(root, padding=(10, 6))
    low.pack(fill="x", side="bottom")
    logon = tk.BooleanVar(value=True)
    link.lognow = True
    logbox = tk.Text(root, height=7, state="disabled", font=mono)
    logbox.pack(fill="x", padx=10, pady=(6, 0), side="bottom", before=low)
    c = ttk.Checkbutton(low, text="log", variable=logon)
    c.pack(side="left")
    Tooltip(c, TIPS["log"])
    ttk.Label(low, textvariable=status).pack(side="left", padx=12)

    def on_log(*_a):
        link.lognow = logon.get()
        if logon.get():
            logbox.pack(fill="x", padx=10, pady=(6, 0), side="bottom", before=low)
        else:
            logbox.pack_forget()
    logon.trace_add("write", on_log)

    colors = {"unconfigured": ("#e5e7eb", "#374151"), "calibrating": ("#fde68a", "#000"), "ready": ("#bbf7d0", "#065f46"),
              "failed": ("#fecaca", "#7f1d1d"), "?": ("#e5e7eb", "#6b7280")}
    calib = {"since": None}

    def poll():
        while True:
            try:
                ok, text = worker.results.get_nowait()
            except queue.Empty:
                break
            status.set(text if ok else f"NOT done: {text}")
        lines = []
        while True:
            try:
                lines.append(link.logq.get_nowait())
            except queue.Empty:
                break
        if lines and logon.get():
            logbox.configure(state="normal")
            logbox.insert("end", "\n".join(lines) + "\n")
            logbox.see("end")
            logbox.configure(state="disabled")
        now = time.time()
        snap = link.snapshot(since=now - PLOT_SECONDS)
        st = snap["state"]
        if st is not None:
            f = int(st["faults"])
            age = now - snap["statetime"]
            mode = ml.MODE_NAMES.get(int(st["controlmode"]), f"0x{int(st['controlmode']):02X}")
            fbtext.set(f"velocity {st['velocity']:+10.2f} deg/s     position {st['position']:+11.3f} deg\n"
                       f"current  {st['current']:+10.3f} A         pwm      {st['pwm']:+8.1f} %\n"
                       f"mode     {mode:<14}      counter  {int(st['counter'])}  ({'stale ' if age > STALE_S else ''}{age * 1000:.0f} ms)\n"
                       f"faults   0x{f:08X}          configured {int(st['configured'])} · emulated {int(st['emulated'])} · "
                       f"gwfault {int(st['gwfault'])}")
            boardmode.set(f"board says: {mode}")
            for bit, lb in bitlabels.items():
                if bit == "calib":
                    c_ = ml.calibration_of(f)
                    lb.configure(text=f"10-11 calib: {c_}", bg="#fde68a" if c_ != "none" else "#f3f4f6")
                    continue
                on = bool(f & (1 << bit))
                lb.configure(bg=("#fca5a5" if bit in (4, 7, 12, 13, 15) else "#fde68a") if on else "#f3f4f6")
            r = ml.readiness_of(st)
            bg, fg = colors[r]
            readychip.configure(text=r, bg=bg, fg=fg)
            if r == "calibrating":
                if calib["since"] is None:
                    calib["since"] = now
                calibtext.set(f"{ml.calibration_of(f)} {now - calib['since']:5.1f} s (timeout 70 s)")
            else:
                calib["since"] = None
                calibtext.set("")
            startbtn.configure(state="normal" if r == "ready" else "disabled")
        else:
            readychip.configure(text="?", bg=colors["?"][0], fg=colors["?"][1])
        s = snap["status"]
        if s is not None:
            sttext.set(f"targets {s['targets']}   rejected {s['rejected']}   watchdogs {s['watchdogs']}   "
                       f"modes {s['modes']}   refused {s['refused']}")
        stream = snap["stream"]
        streamtext.set(f"running: {stream[0]:g} {ml.MODE_UNITS[stream[1]]} · {snap['streamed']} sent" if stream else "stopped")
        warntext.set(snap["warning"] or snap["error"])
        samples = snap["samples"]
        plots[0].draw([(h[0], h[1], h[5]) for h in samples], now)
        plots[1].draw([(h[0], h[2]) for h in samples], now)
        plots[2].draw([(h[0], h[3], h[4]) for h in samples], now)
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
    ap = argparse.ArgumentParser(description="bench panel of the macromotor of the amcmj1, through TETHER rpc")
    ap.add_argument("--board", default="10.0.1.99", help="the IP of the board")
    ap.add_argument("--board-port", type=int, default=6666, help="the rpc port of TETHER")
    ap.add_argument("--spec", default=None, help="sgact_panel.toml for the defaults (default: host/speedgoat/sgact_panel.toml)")
    ap.add_argument("--target-hz", type=float, default=50.0, help="the rate of OPmotorTARGET (default 50, at least 20)")
    ap.add_argument("--poll-hz", type=float, default=50.0, help="the rate of IDmotorSTATE (default 50)")
    a = ap.parse_args(argv)
    if not 20.0 <= a.target_hz <= 200.0:
        ap.error("--target-hz must be in [20, 200]: the watchdog of amc.gtw is 100 ms")
    if not 1.0 <= a.poll_hz <= 100.0:
        ap.error("--poll-hz must be in [1, 100]")
    try:
        link = ml.MotorLink(a.board, a.board_port, target_hz=a.target_hz, poll_hz=a.poll_hz)
    except (ConnectionError, OSError) as e:
        print(f"cannot use the board: {e}", file=sys.stderr)
        return 1
    try:
        run_gui(link, a.spec)
    finally:
        link.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
