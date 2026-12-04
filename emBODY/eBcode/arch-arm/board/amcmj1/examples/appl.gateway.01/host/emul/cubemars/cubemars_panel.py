#!/usr/bin/env python3
"""
Command panel of the CubeMars AK70-9, real or emulated (cubemars_emulator.py). Two backends, the same window:

    cubemars_panel.py --backend tether --board 10.0.1.99      through the amcmj1: TETHER rpc only (cubelink.BoardLink)
    cubemars_panel.py --backend can --interface vector --channel 0 --app-name none     a CAN master, no board (cubelink.CanLink)
    cubemars_panel.py --backend can --listen ...              never transmits: it watches the motor driven by someone else

The window (all values in degrees, deg/s, deg/s2, N*m, A):
  - top: the backend, the state, ENABLE / DISABLE (tether only) and STOP
  - the state of the motor: pos, vel, current, temperature, error (tether: IDcubeSTATE at 20 Hz; can: the status frames)
  - a dial w/ the position of the motor (and the target of the last position command) and the plots of the last 10 s of
    position, velocity, current. They show the feedback of the motor, whatever it is (emulator or real AK70-9): grey and
    "no feedback" if nothing came in the last STALE_S seconds
  - can --listen: no commands and no config; the last command to the motor seen on the bus (e.g. from the amcmj1)
  - Servo: velocity, position (w/ speed and acceleration), current, zero here
  - MIT: Kp, Kd, position, velocity, torque ff, Send, three presets. Kp and Kd per degree: N*m/deg, N*m*s/deg
  - config (closed): tether: canid, repeatms, watchdogms, INIT and the limits of the board (LIMITS); can: the soft limits of
    the panel, feedback config and permanent origin (they write the flash of the motor: they ask first)
  - the ranges next to each field: board (IDcubeLIMITS), fw (fixed in amc.gtw), manual (the AK manual), panel (soft limits)
  - a tooltip on every button, field, tab and on the backend
The last setpoint is kept alive (tether 20 Hz, can 50 Hz) until STOP or another command: there is no repeat box.
The calls to the link run in a worker thread, the window reads the link w/ a timer: the link never calls the GUI (no deadlock).
"""

import argparse
import math
import os
import queue
import sys
import time

import cubemars_emulator as ce
import cubelink

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "shared"))
from panelkit import Dial, Plot, Tooltip, Worker     # noqa: E402

DEG = 180.0 / math.pi                   # rad -> deg
ERPM_PER_DEGS = 126.0 / 6.0             # deg/s at the output -> ERPM (14 pole pairs, reduction 9): ERPM = 21 * deg/s
PLOT_SECONDS = 10.0                     # the window of the plots
STALE_S = 0.5                           # no feedback for longer: the dial goes grey

# the servo ranges of amc.gtw (cube::valid(ServoCmd)) and of the manual: the same
SERVO_RANGES = {
    "velocity": (-100000.0 / ERPM_PER_DEGS, 100000.0 / ERPM_PER_DEGS),     # deg/s
    "position": (-36000.0, 36000.0),                                        # deg
    "speed": (-327680.0 / ERPM_PER_DEGS, 327670.0 / ERPM_PER_DEGS),        # deg/s of the position-velocity
    "accel": (0.0, 327670.0 / ERPM_PER_DEGS),                               # deg/s2
    "current": (-60.0, 60.0),                                               # A
}

TIPS = {
    "backend_tether": "Tether: the panel talks to the amcmj1 w/ the rpc of TETHER (UDP 6666) and the board drives the CAN.\n"
                      "The commands socket (5001) is not used: it stays to the Speedgoat, and the board refuses the\n"
                      "setpoints of the panel while the Speedgoat sends command frames.",
    "backend_can": "CAN: the panel is the CAN master, no board in between. Only one master per motor:\n"
                   "the CubeMars of the amcmj1 must not be enabled.",
    "backend_listen": "CAN, listen only: the panel never transmits. It decodes the status frames of the motor and the\n"
                      "commands that another master (e.g. the amcmj1) sends to it. Nothing to command here.",
    "dial": "The position of the motor, from its feedback (tether: IDcubeSTATE of the board; can: the status frames 0x29).\n"
            "The needle is the position mod 360, below the full value. The orange mark is the target of the last\n"
            "position command (servo position, MIT w/ Kp > 0). Grey: no feedback in the last 0.5 s.\n"
            "The status frame carries ±3200 deg: beyond it 'saturated' (the 0x2A frame has the full position).",
    "plots": "The last 10 s of the feedback of the motor: position, velocity, current.",
    "buscmd": "The last command to the motor seen on the bus, decoded, and how many so far.",
    "ENABLE": "OPcubeENABLE: init w/ the config if needed, then start.",
    "DISABLE": "OPcubeDISABLE: the board sends the disable packet (packet 15) and stops forwarding setpoints.",
    "STOP": "Stops the motor now and the keepalive of the panel.\nTether: OPcubeSTOP. CAN: the MIT of rest and the disable packet.",
    "tab_servo": "Servo mode of the AK: the motor runs its own loops (velocity, position, current) and you give only the setpoint.\n"
                 "Simple and safe for bench tests. Each command is one CAN packet (3 velocity, 6 position w/ speed and accel, 1 current).",
    "tab_mit_tether": "MIT (force control) mode: the motor applies τ = Kp·(pos − p) + Kd·(vel − v) + τff, w/ the values you send.\n"
                      "Kp = 0 and Kd > 0: velocity loop. Kp > 0: spring toward pos. Kp = Kd = 0: torque only.\n"
                      "It is what the Speedgoat uses in operation. One CAN packet 8 per command, kept alive until STOP.\n"
                      "The board refuses values beyond IDcubeLIMITS.",
    "tab_mit_can": "MIT (force control) mode: the motor applies τ = Kp·(pos − p) + Kd·(vel − v) + τff, w/ the values you send.\n"
                   "Kp = 0 and Kd > 0: velocity loop. Kp > 0: spring toward pos. Kp = Kd = 0: torque only.\n"
                   "No board: the panel applies its own soft limits (config).",
    "send_servo": "Sends this setpoint. Kept alive until STOP or another command.",
    "zero": "Origin at the present position, temporary: lost at power off (packet 5, value 0).",
    "send_mit": "Reads the five fields and sends one MIT. Kept alive until STOP or another command.",
    "Kp": "Stiffness: torque per degree of position error, τ += Kp·(pos − p). 0 = no position loop.\nStep on CAN 0.00213 N·m/deg.",
    "Kd": "Damping: torque per deg/s of velocity error, τ += Kd·(vel − v). With Kp = 0 it is a velocity loop.\nStep on CAN 2.13e-5 N·m·s/deg.",
    "pos": "Target position of the MIT, used only if Kp > 0. Step on CAN 0.022 deg.",
    "vel": "Target velocity of the MIT, used only if Kd > 0. Step on CAN 0.84 deg/s.",
    "torque": "Feed-forward torque, always added. Step on CAN 0.0156 N·m: 0 becomes −0.008 N·m.",
    "src_board": "From IDcubeLIMITS: the board refuses the MIT beyond these values. Change them w/ LIMITS, motor disabled.",
    "src_fw": "Fixed in the firmware of amc.gtw (cube::valid(ServoCmd)): the same of the AK manual.",
    "src_manual": "The ranges of the AK manual: the panel refuses the values beyond them.",
    "src_panel": "The soft limits of the panel (config): the defaults are the ones of the board.",
    "hold": "Kp 0.349 N·m/deg (20 N·m/rad), Kd 0.026 N·m·s/deg, at the present position. Only within ±720 deg.",
    "go0": "Kp 0.349 N·m/deg (20 N·m/rad), Kd 0.026 N·m·s/deg, toward 0 deg.",
    "spin": "Kp 0, Kd 0.0349 N·m·s/deg (2 N·m·s/rad), velocity 360 deg/s: one turn per second.",
    "INIT": "OPcubeINIT: the configuration of the driver. Only when the motor is not running.",
    "LIMITS": "OPcubeLIMITS: the limits the board applies to the MIT. Only when the motor is not enabled.",
    "softlimits": "The soft limits of the panel for the MIT (CAN backend).",
    "feedback": "Packet 16: it writes the flash of the motor. It asks for a confirmation.",
    "origin_perm": "Packet 5, value 1: a permanent origin, written in the flash of the motor. It asks for a confirmation.",
    "log": "Shows the commands sent by the panel.",
}


def run_gui(link, devid):
    import tkinter as tk
    from tkinter import ttk, messagebox

    board = getattr(link, "is_board", False)
    listen = getattr(link, "listen", False)
    worker = Worker()
    root = tk.Tk()
    root.title(f"CubeMars panel - id 0x{devid:02X}")
    root.minsize(860, 0)
    mono = ("Consolas", 10)

    status = tk.StringVar(value="ready")

    def do(what, fn, *args):
        status.set(f"{what} ...")
        worker.submit(what, fn, *args)

    def number(var, name):
        try:
            return float(var.get())
        except ValueError:
            raise ValueError(f"{name}: not a number") from None

    def inrange(name, v, lo, hi):
        if not lo <= v <= hi:
            raise ValueError(f"{name} {v:g} out of [{lo:g}, {hi:g}]")
        return v

    # ---- top: the backend, the state, the buttons
    top = ttk.Frame(root, padding=(10, 8))
    top.pack(fill="x")
    ttk.Label(top, text="CubeMars panel", font=("Segoe UI", 11, "bold")).pack(side="left")
    chip = ttk.Label(top, text=link.describe() + f" · id 0x{devid:02X}", padding=(8, 2), relief="groove")
    chip.pack(side="left", padx=10)
    Tooltip(chip, TIPS["backend_tether"] if board else TIPS["backend_listen"] if listen else TIPS["backend_can"])
    statechip = tk.StringVar(value="")
    ttk.Label(top, textvariable=statechip, padding=(6, 2)).pack(side="left")
    if not listen:
        stopbtn = tk.Button(top, text="STOP", bg="#c2410c", fg="white", activebackground="#9a3412",
                            font=("Segoe UI", 10, "bold"), width=8, command=lambda: do("STOP", link.stop))
        stopbtn.pack(side="right")
        Tooltip(stopbtn, TIPS["STOP"])
    if board:
        b = ttk.Button(top, text="DISABLE", command=lambda: do("DISABLE", link.disable))
        b.pack(side="right", padx=4)
        Tooltip(b, TIPS["DISABLE"])
        b = ttk.Button(top, text="ENABLE", command=lambda: do("ENABLE", link.enable))
        b.pack(side="right", padx=4)
        Tooltip(b, TIPS["ENABLE"])

    # ---- the state of the motor
    motortext = tk.StringVar(value="no state yet")
    boardtext = tk.StringVar(value="")
    sf = ttk.Frame(root, padding=(10, 2))
    sf.pack(fill="x")
    ttk.Label(sf, textvariable=motortext, font=mono).pack(anchor="w")
    ttk.Label(sf, textvariable=boardtext, font=mono, foreground="#555").pack(anchor="w")
    warntext = tk.StringVar(value="")
    ttk.Label(sf, textvariable=warntext, foreground="#b45309").pack(anchor="w")
    bustext = tk.StringVar(value="")
    if listen:
        lb = ttk.Label(sf, textvariable=bustext, font=mono, foreground="#1d4ed8")
        lb.pack(anchor="w")
        Tooltip(lb, TIPS["buscmd"])

    # ---- the dial and the plots: the feedback of the motor
    vw = ttk.Frame(root, padding=(10, 4))
    vw.pack(fill="x")
    dial = Dial(vw, size=200)
    dial.widget().pack(side="left", anchor="n")
    Tooltip(dial.widget(), TIPS["dial"])
    pf = ttk.Frame(vw)
    pf.pack(side="left", padx=(10, 0), anchor="n")
    plots = (Plot(pf, 620, 80, PLOT_SECONDS, [("position", "#0284c7")], "deg", symmetric=False, minspan=10.0),
             Plot(pf, 620, 80, PLOT_SECONDS, [("velocity", "#16a34a")], "deg/s", minspan=10.0),
             Plot(pf, 620, 80, PLOT_SECONDS, [("current", "#9333ea")], "A", minspan=0.1))
    for pl in plots:
        pl.widget().pack(pady=(0, 2))
        Tooltip(pl.widget(), TIPS["plots"])

    if listen:
        run_loop(root, link, worker, status, dial, plots, motortext, boardtext, warntext, statechip, bustext, board, listen,
                 None, None)
        return

    # ---- the tabs
    nb = ttk.Notebook(root)
    nb.pack(fill="x", padx=10, pady=6)
    Tooltip(nb, tabtips={0: TIPS["tab_servo"], 1: TIPS["tab_mit_tether"] if board else TIPS["tab_mit_can"]})

    srcname = "fw" if board else "manual"

    def source(parent, kind):
        lbl = ttk.Label(parent, text=kind, foreground="#1d4ed8" if kind == "board" else "#9a3412", font=("Segoe UI", 8, "bold"))
        Tooltip(lbl, TIPS[f"src_{kind}"])
        return lbl

    def field(parent, row, col, default, width=9, tip=None):
        v = tk.StringVar(value=default)
        e = ttk.Entry(parent, textvariable=v, width=width, justify="right")
        e.grid(row=row, column=col, padx=3, pady=4)
        if tip:
            Tooltip(e, tip)
        return v

    # Servo
    sv = ttk.Frame(nb, padding=12)
    nb.add(sv, text="Servo")
    ttk.Label(sv, text="velocity", width=12).grid(row=0, column=0, sticky="w")
    vel = field(sv, 0, 1, "90")
    ttk.Label(sv, text="deg/s").grid(row=0, column=2, sticky="w")
    lo, hi = SERVO_RANGES["velocity"]
    ttk.Label(sv, text=f"±{hi:.0f}", font=mono).grid(row=0, column=7, sticky="e", padx=4)
    source(sv, srcname).grid(row=0, column=8)

    def send_velocity():
        try:
            v = inrange("velocity", number(vel, "velocity"), lo, hi)
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        do(f"velocity {v:g} deg/s", link.servo, "velocity", v * ERPM_PER_DEGS)
    b = ttk.Button(sv, text="Send", width=8, command=send_velocity)
    b.grid(row=0, column=9, padx=6)
    Tooltip(b, TIPS["send_servo"])

    ttk.Label(sv, text="position", width=12).grid(row=1, column=0, sticky="w")
    pos = field(sv, 1, 1, "180")
    ttk.Label(sv, text="deg").grid(row=1, column=2, sticky="w")
    spd = field(sv, 1, 3, "90", width=7)
    ttk.Label(sv, text="deg/s").grid(row=1, column=4, sticky="w")
    acc = field(sv, 1, 5, "360", width=7)
    ttk.Label(sv, text="deg/s²").grid(row=1, column=6, sticky="w")
    ttk.Label(sv, text="±36000", font=mono).grid(row=1, column=7, sticky="e", padx=4)
    source(sv, srcname).grid(row=1, column=8)

    def send_position():
        try:
            p = inrange("position", number(pos, "position"), *SERVO_RANGES["position"])
            s = inrange("speed", number(spd, "speed"), *SERVO_RANGES["speed"])
            a = inrange("acceleration", number(acc, "acceleration"), *SERVO_RANGES["accel"])
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        do(f"position {p:g} deg", link.servo, "posvel", p, s * ERPM_PER_DEGS, a * ERPM_PER_DEGS)
    b = ttk.Button(sv, text="Send", width=8, command=send_position)
    b.grid(row=1, column=9, padx=6)
    Tooltip(b, TIPS["send_servo"])

    ttk.Label(sv, text="current", width=12).grid(row=2, column=0, sticky="w")
    cur = field(sv, 2, 1, "0.5")
    ttk.Label(sv, text="A").grid(row=2, column=2, sticky="w")
    ttk.Label(sv, text="±60", font=mono).grid(row=2, column=7, sticky="e", padx=4)
    source(sv, srcname).grid(row=2, column=8)

    def send_current():
        try:
            c = inrange("current", number(cur, "current"), *SERVO_RANGES["current"])
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        do(f"current {c:g} A", link.servo, "current", c)
    b = ttk.Button(sv, text="Send", width=8, command=send_current)
    b.grid(row=2, column=9, padx=6)
    Tooltip(b, TIPS["send_servo"])

    b = ttk.Button(sv, text="Zero here", command=lambda: do("zero here (temporary)", link.origin, False))
    b.grid(row=3, column=0, columnspan=2, sticky="w", pady=(10, 0))
    Tooltip(b, TIPS["zero"])
    ttk.Label(sv, text="origin, temporary (lost at power off)", foreground="#555").grid(row=3, column=2, columnspan=6, sticky="w", pady=(10, 0))
    sv.columnconfigure(7, weight=1)

    # MIT, in degrees
    mt = ttk.Frame(nb, padding=12)
    nb.add(mt, text="MIT")
    ttk.Label(mt, text="τ = Kp·(pos − p) + Kd·(vel − v) + τff", foreground="#555").grid(row=0, column=0, columnspan=6, sticky="w")
    mitrows = [("Kp", "kp", "N·m/deg", "0.000"), ("Kd", "kd", "N·m·s/deg", "0.0349"), ("position", "pos", "deg", "0.0"),
               ("velocity", "vel", "deg/s", "360.0"), ("torque ff", "torque", "N·m", "0.00")]
    mitvars, mitranges = {}, {}
    msrc = "board" if board else "panel"
    for i, (label, key, unit, default) in enumerate(mitrows, start=1):
        lbl = ttk.Label(mt, text=label, width=12)
        lbl.grid(row=i, column=0, sticky="w")
        Tooltip(lbl, TIPS[key if key != "kp" and key != "kd" else ("Kp" if key == "kp" else "Kd")])
        mitvars[key] = field(mt, i, 1, default, width=10, tip=TIPS["Kp" if key == "kp" else "Kd" if key == "kd" else key])
        ttk.Label(mt, text=unit, width=10).grid(row=i, column=2, sticky="w")
        mitranges[key] = tk.StringVar(value="")
        ttk.Label(mt, textvariable=mitranges[key], font=mono).grid(row=i, column=3, sticky="e", padx=4)
        source(mt, msrc).grid(row=i, column=4)
    mt.columnconfigure(3, weight=1)

    # the limits in degrees, from the link (rad)
    def limits_deg():
        lim = link.limits()
        return {"kp": lim["kp"] / DEG, "kd": lim["kd"] / DEG, "pos": lim["pos"] * DEG, "vel": lim["vel"] * DEG, "torque": lim["torque"]}

    def show_ranges():
        ld = limits_deg()
        mitranges["kp"].set(f"0 … {ld['kp']:.4g}")
        mitranges["kd"].set(f"0 … {ld['kd']:.3g}")
        mitranges["pos"].set(f"±{ld['pos']:.0f}")
        mitranges["vel"].set(f"±{ld['vel']:.0f}")
        mitranges["torque"].set(f"±{ld['torque']:.3g}")

    def send_mit():
        try:
            v = {k: number(mitvars[k], k) for k in mitvars}
            ld = limits_deg()
            inrange("Kp", v["kp"], 0.0, ld["kp"])
            inrange("Kd", v["kd"], 0.0, ld["kd"])
            inrange("position", v["pos"], -ld["pos"], ld["pos"])
            inrange("velocity", v["vel"], -ld["vel"], ld["vel"])
            inrange("torque", v["torque"], -ld["torque"], ld["torque"])
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        do("MIT", link.mit, v["kp"] * DEG, v["kd"] * DEG, v["pos"] / DEG, v["vel"] / DEG, v["torque"])

    def preset(kp, kd, p, v, t):
        for key, x in zip(("kp", "kd", "pos", "vel", "torque"), (kp, kd, p, v, t)):
            mitvars[key].set(f"{x:.5g}")
        status.set("preset written in the fields: press Send")

    def hold_here():
        snap = link.snapshot()
        m = snap["motor"]
        if m is None:
            status.set("hold here: no state of the motor yet, the position is unknown")
            return
        p = m[1] * DEG
        if abs(p) > ce.PMAX * DEG:
            status.set(f"hold here: the motor is at {p:.0f} deg, beyond ±720: zero it first (Servo tab)")
            return
        preset(20.0 / DEG, 1.5 / DEG, p, 0.0, 0.0)

    bar = ttk.Frame(mt)
    bar.grid(row=7, column=0, columnspan=6, sticky="w", pady=(10, 0))
    b = ttk.Button(bar, text="Send", width=10, command=send_mit)
    b.pack(side="left")
    Tooltip(b, TIPS["send_mit"])
    ttk.Label(bar, text="   presets:").pack(side="left")
    for text, fn, tip in (("Hold here", hold_here, "hold"), ("Go to 0 deg", lambda: preset(20.0 / DEG, 1.5 / DEG, 0, 0, 0), "go0"),
                          ("Spin 360 deg/s", lambda: preset(0.0, 2.0 / DEG, 0, 360.0, 0), "spin")):
        b = ttk.Button(bar, text=text, command=fn)
        b.pack(side="left", padx=3)
        Tooltip(b, TIPS[tip])
    ttk.Label(mt, text=("Send reads the five fields: nothing moves while you type. The panel keeps the last MIT alive (20 Hz) "
                        "and the board sends it on CAN every repeatms." if board else
                        "Send reads the five fields: nothing moves while you type. The panel sends the last MIT on CAN at 50 Hz "
                        "until STOP."), foreground="#555", wraplength=780).grid(row=8, column=0, columnspan=6, sticky="w", pady=(8, 0))

    # ---- config, closed
    cfgopen = tk.BooleanVar(value=False)
    cfgbtn = ttk.Button(root, text="▸ config")
    cfgbtn.pack(anchor="w", padx=10)
    cfg = ttk.Frame(root, padding=(14, 4))

    def toggle():
        cfgopen.set(not cfgopen.get())
        cfgbtn.configure(text="▾ config" if cfgopen.get() else "▸ config")
        if cfgopen.get():
            cfg.pack(fill="x", padx=10, after=cfgbtn)
        else:
            cfg.pack_forget()
    cfgbtn.configure(command=toggle)

    limvars = {}
    ttk.Label(cfg, text="MIT limits", width=12).grid(row=1, column=0, sticky="w")
    for i, (key, unit) in enumerate((("kp", "N·m/deg"), ("kd", "N·m·s/deg"), ("pos", "deg"), ("vel", "deg/s"), ("torque", "N·m"))):
        ttk.Label(cfg, text=f"{key} [{unit}]").grid(row=0, column=1 + i, sticky="w", padx=3)
        limvars[key] = field(cfg, 1, 1 + i, "", width=10)

    def fill_limits():
        ld = limits_deg()
        for k, v in ld.items():
            limvars[k].set(f"{v:.5g}")

    def apply_limits():
        try:
            v = {k: number(limvars[k], k) for k in limvars}
        except ValueError as e:
            status.set(f"NOT sent: {e}")
            return
        do("limits", link.setlimits, v["kp"] * DEG, v["kd"] * DEG, v["pos"] / DEG, v["vel"] / DEG, v["torque"])

    if board:
        ttk.Label(cfg, text="driver", width=12).grid(row=2, column=0, sticky="w", pady=(8, 0))
        canid = field(cfg, 2, 1, hex(devid), width=10)
        repms = field(cfg, 2, 2, "10", width=10)
        wdms = field(cfg, 2, 3, "100", width=10)
        ttk.Label(cfg, text="canid · repeatms · watchdogms", foreground="#555").grid(row=3, column=1, columnspan=3, sticky="w")

        def do_init():
            try:
                args = (int(canid.get(), 0), int(repms.get(), 0), int(wdms.get(), 0))
            except ValueError:
                status.set("NOT sent: canid, repeatms, watchdogms must be integers")
                return
            do("INIT", link.init, *args)
        b = ttk.Button(cfg, text="INIT", command=do_init)
        b.grid(row=2, column=5, padx=6, pady=(8, 0))
        Tooltip(b, TIPS["INIT"])
        b = ttk.Button(cfg, text="LIMITS", command=apply_limits)
        b.grid(row=1, column=6, padx=6)
        Tooltip(b, TIPS["LIMITS"])
    else:
        b = ttk.Button(cfg, text="Apply", command=apply_limits)
        b.grid(row=1, column=6, padx=6)
        Tooltip(b, TIPS["softlimits"])
        pos32, single = tk.BooleanVar(value=False), tk.BooleanVar(value=False)
        ttk.Label(cfg, text="feedback", width=12).grid(row=2, column=0, sticky="w", pady=(8, 0))
        ttk.Checkbutton(cfg, text="add 0x2A (int32 position)", variable=pos32).grid(row=2, column=1, columnspan=2, sticky="w", pady=(8, 0))
        ttk.Checkbutton(cfg, text="single turn", variable=single).grid(row=2, column=3, sticky="w", pady=(8, 0))

        def send_feedback():
            if messagebox.askyesno("feedback config", "Packet 16 writes the flash of the motor. Send it?"):
                do("feedback config", link.feedbackcfg, pos32.get(), single.get())
        b = ttk.Button(cfg, text="Send…", command=send_feedback)
        b.grid(row=2, column=6, padx=6, pady=(8, 0))
        Tooltip(b, TIPS["feedback"])

        def origin_permanent():
            if messagebox.askyesno("permanent origin", "The origin at the present position, written in the flash of the motor. Send it?"):
                do("origin permanent", link.origin, True)
        ttk.Label(cfg, text="origin", width=12).grid(row=3, column=0, sticky="w", pady=(8, 0))
        b = ttk.Button(cfg, text="Zero permanent…", command=origin_permanent)
        b.grid(row=3, column=6, padx=6, pady=(8, 0))
        Tooltip(b, TIPS["origin_perm"])
        ttk.Label(cfg, text="feedback config and permanent origin write the flash of the motor", foreground="#9a3412").grid(
            row=4, column=1, columnspan=6, sticky="w")

    # ---- status line and log
    low = ttk.Frame(root, padding=(10, 6))
    low.pack(fill="x", side="bottom")
    logon = tk.BooleanVar(value=False)
    logbox = tk.Text(root, height=6, state="disabled", font=mono)
    cb = ttk.Checkbutton(low, text="log", variable=logon)
    cb.pack(side="left")
    Tooltip(cb, TIPS["log"])
    ttk.Label(low, textvariable=status).pack(side="left", padx=12)

    def on_log():
        link.lognow = logon.get()
        if logon.get():
            logbox.pack(fill="x", padx=10, pady=(0, 6), side="bottom", before=low)
        else:
            logbox.pack_forget()
    logon.trace_add("write", lambda *_a: on_log())

    run_loop(root, link, worker, status, dial, plots, motortext, boardtext, warntext, statechip, bustext, board, listen,
             (logon, logbox), (show_ranges, fill_limits))


def run_loop(root, link, worker, status, dial, plots, motortext, boardtext, warntext, statechip, bustext, board, listen,
             log, ranges):
    """the timer of the window: the only place where the state of the link reaches tkinter. log: (the log checkbox var, the
    text box) or None; ranges: (show_ranges, fill_limits) or None (listen: no commands, no config)"""
    limitsfilled = {"done": False}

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
        if lines and log is not None and log[0].get():
            logbox = log[1]
            logbox.configure(state="normal")
            logbox.insert("end", "\n".join(lines) + "\n")
            logbox.see("end")
            logbox.configure(state="disabled")
        now = time.time()
        snap = link.snapshot(since=now - PLOT_SECONDS)
        m = snap["motor"]
        if m is not None:
            t, p, v, c, temp, err, count = m
            age = max(0.0, now - t)
            motortext.set(f"pos {p * DEG:9.1f} deg   vel {v * DEG:8.1f} deg/s   I {c:6.2f} A   T {temp:3d} °C   "
                          f"err {'none' if err == 0 else err}   [{count} states, {age:3.1f} s ago]")
            dial.update(p * DEG, snap["target"], stale=age > STALE_S, note="saturated" if snap["saturated"] else "")
        else:
            dial.update(None, snap["target"])
        samples = snap["samples"]
        for i, pl in enumerate(plots, start=1):
            pl.draw([(h[0], h[i]) for h in samples], now)
        bd = snap["board"]
        if board and bd:
            if "error" in bd:
                boardtext.set(f"board: {bd['error']}")
                statechip.set("no answer")
            else:
                boardtext.set(f"board: {bd['state']}, last command {bd['lastcommand']}, commands {bd['commands']}, "
                              f"errors {bd['errors']}, watchdog stops {bd['watchdogs']}")
                statechip.set(bd["state"])
        elif listen:
            statechip.set(f"listen · {snap['buscount']} commands seen")
            bustext.set(f"on the bus: {snap['buscmd']}" if snap["buscmd"] else "on the bus: no command to the motor yet")
        elif not board:
            statechip.set("keepalive on" if snap["keepalive"] else "idle")
        warntext.set(snap["warning"] or snap["error"])
        if ranges is not None:
            ranges[0]()
            if not limitsfilled["done"]:
                ranges[1]()
                limitsfilled["done"] = True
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
    ap = argparse.ArgumentParser(description="CubeMars command panel: through the amcmj1 (tether) or as a CAN master (can)")
    ap.add_argument("--backend", choices=("tether", "can"), default="tether", help="tether: through the amcmj1; can: a CAN master")
    ap.add_argument("--board", default="10.0.1.99", help="tether: the IP of the board")
    ap.add_argument("--board-port", type=int, default=6666, help="tether: the rpc port of TETHER")
    ap.add_argument("--keepalive-hz", type=float, default=None, help="the last setpoint is written again at this rate "
                                                                       "(default: tether 20, can 50)")
    ap.add_argument("--poll-hz", type=float, default=20.0, help="tether: the rate of IDcubeSTATE for the dial (default 20)")
    ap.add_argument("--listen", action="store_true", help="can: never transmit, only decode the feedback and the commands "
                                                          "on the bus")
    ap.add_argument("--interface", default="vector", help="can: python-can interface: vector, virtual, socketcan, pcan ...")
    ap.add_argument("--channel", default="0", help="can: vector: the channel")
    ap.add_argument("--app-name", default="none", help="can: vector: application name in Vector Hardware Config; 'none' = global index")
    ap.add_argument("--bitrate", type=int, default=1000000)
    ap.add_argument("--id", type=lambda s: int(s, 0), default=ce.DEFAULT_ID, help=f"driver id [0, 255], default 0x{ce.DEFAULT_ID:02X}")
    a = ap.parse_args(argv)
    if not 0 <= a.id <= 0xFF:
        ap.error("--id must be in [0, 255]")
    if a.listen and a.backend != "can":
        ap.error("--listen is for --backend can")
    if not 1.0 <= a.poll_hz <= 100.0:
        ap.error("--poll-hz must be in [1, 100]")
    if a.backend == "tether":
        try:
            link = cubelink.BoardLink(a.board, a.board_port, keepalive_hz=a.keepalive_hz or 20.0, poll_hz=a.poll_hz)
        except (ConnectionError, OSError) as e:
            print(f"cannot use the board: {e}", file=sys.stderr)
            return 1
        try:
            run_gui(link, a.id)
        finally:
            link.close()
        return 0
    try:
        import can
    except ImportError:
        print("python-can is needed for the can backend: pip install python-can", file=sys.stderr)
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
    link = cubelink.CanLink(bus, a.id, keepalive_hz=a.keepalive_hz or 50.0, describe=f"CAN · {a.interface} ch {a.channel}",
                            listen=a.listen)
    try:
        run_gui(link, a.id)
    finally:
        link.close()
        bus.shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
