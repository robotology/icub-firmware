"""
The pieces shared by the bench panels (emul/cubemars/cubemars_panel.py, emul/paxini/px3q_panel.py), w/ tkinter:

  Tooltip   a tooltip on a widget after 500 ms of hover; on a ttk.Notebook one text per tab
  Worker    a thread that runs the calls to a link one at a time: the window never waits for the network or the CAN.
            the outcome goes to a queue that the window reads w/ its timer, so no thread but the main one touches tkinter
  Dial      an angle on a dial (mod 360), w/ an optional target marker, the multi-turn value and a grey "no feedback" look
  Plot      a rolling plot of the last seconds on a canvas: one or more series, an autoscaled y axis

Dial and Plot are drawn only by the timer of the window: they keep no thread and take plain numbers.
"""

import math
import queue
import threading


class Tooltip:
    """a tooltip on a widget, after 500 ms of hover. for a ttk.Notebook, tabtips maps the index of a tab to its text"""

    def __init__(self, widget, text=None, tabtips=None):
        self.w, self.text, self.tabtips = widget, text, tabtips
        self.tip = None
        self.after = None
        self.shown = None
        widget.bind("<Enter>", self._enter, add="+")
        widget.bind("<Leave>", self._leave, add="+")
        widget.bind("<ButtonPress>", self._leave, add="+")
        if tabtips is not None:
            widget.bind("<Motion>", self._motion, add="+")

    def _text_at(self, x, y):
        if self.tabtips is None:
            return self.text
        try:
            if self.w.identify(x, y) == "":
                return None
            return self.tabtips.get(self.w.index(f"@{x},{y}"))
        except Exception:                           # noqa: tk.TclError
            return None

    def _enter(self, ev):
        self._schedule(ev.x, ev.y)

    def _motion(self, ev):
        text = self._text_at(ev.x, ev.y)
        if text != self.shown:
            self._leave()
            if text:
                self._schedule(ev.x, ev.y)

    def _schedule(self, x, y):
        if self.after is None:
            self.after = self.w.after(500, lambda: self._show(x, y))

    def _show(self, x, y):
        import tkinter as tk
        self.after = None
        text = self._text_at(x, y)
        if not text:
            return
        self.shown = text
        self.tip = tk.Toplevel(self.w)
        self.tip.wm_overrideredirect(True)
        self.tip.wm_geometry(f"+{self.w.winfo_rootx() + x + 12}+{self.w.winfo_rooty() + y + 18}")
        tk.Label(self.tip, text=text, justify="left", background="#ffffe8", relief="solid", borderwidth=1,
                 font=("Segoe UI", 9), padx=6, pady=4).pack()

    def _leave(self, _ev=None):
        if self.after is not None:
            self.w.after_cancel(self.after)
            self.after = None
        if self.tip is not None:
            self.tip.destroy()
            self.tip = None
        self.shown = None


class Worker:
    """runs the calls to the link in its own thread, one at a time: the window never waits for the network or the CAN.
    the outcome of each call goes to a queue that the window reads w/ its timer"""

    def __init__(self):
        self.q = queue.SimpleQueue()
        self.results = queue.SimpleQueue()
        self.thread = threading.Thread(target=self._loop, daemon=True)
        self.thread.start()

    def submit(self, what, fn, *args):
        self.q.put((what, fn, args))

    def _loop(self):
        while True:
            what, fn, args = self.q.get()
            if fn is None:
                return
            try:
                fn(*args)
                self.results.put((True, f"{what}: ok"))
            except (ValueError, OSError) as e:
                self.results.put((False, f"{what}: {e}"))
            except Exception as e:                  # noqa: the LinkError of the links, and a bug must not kill the worker
                name = type(e).__name__
                self.results.put((False, f"{what}: {e}" if name == "LinkError" else f"{what}: {name}: {e}"))

    def close(self):
        self.q.put((None, None, None))


class Dial:
    """an angle on a dial. update(deg, target, stale, note): deg is multi-turn (shown mod 360 by the needle, in full below),
    target is a second marker in deg (or None), stale greys the needle (the value is old: no feedback), note is a small text.
    deg None: no value yet"""

    GRID, DIM, NEEDLE, TARGET, STALE = "#c8c8c8", "#6b7280", "#0284c7", "#d97706", "#9ca3af"

    def __init__(self, parent, size=220, title="position"):
        import tkinter as tk
        self.size, self.title = size, title
        self.cv = tk.Canvas(parent, width=size, height=size + 44, background="white", highlightthickness=1,
                            highlightbackground="#ccc")
        self.update(None)

    def widget(self):
        return self.cv

    def update(self, deg, target=None, stale=False, note=""):
        cv, size = self.cv, self.size
        cv.delete("all")
        cx, cy, r = size / 2, size / 2 + 6, size / 2 - 26
        cv.create_text(8, 10, text=self.title, anchor="w", fill=self.DIM, font=("Segoe UI", 8, "bold"))
        cv.create_oval(cx - r, cy - r, cx + r, cy + r, outline=self.GRID, width=2)
        for k in range(36):
            a = math.radians(k * 10)
            r1 = r - (10 if k % 9 == 0 else 6 if k % 3 == 0 else 3)
            cv.create_line(cx + r1 * math.sin(a), cy - r1 * math.cos(a), cx + r * math.sin(a), cy - r * math.cos(a), fill=self.GRID)
        for k, lbl in ((0, "0"), (9, "90"), (18, "180"), (27, "270")):
            a = math.radians(k * 10)
            cv.create_text(cx + (r + 12) * math.sin(a), cy - (r + 12) * math.cos(a), text=lbl, fill=self.DIM, font=("Segoe UI", 8))
        if target is not None and math.isfinite(target):
            ta = math.radians(target)
            cv.create_line(cx + (r - 16) * math.sin(ta), cy - (r - 16) * math.cos(ta), cx + (r + 2) * math.sin(ta),
                           cy - (r + 2) * math.cos(ta), fill=self.TARGET, width=4)
        if deg is None:
            cv.create_text(cx, cy, text="no feedback", fill=self.STALE, font=("Segoe UI", 10, "bold"))
            cv.create_text(cx, size + 22, text="—", fill=self.STALE, font=("Consolas", 14, "bold"))
        else:
            color = self.STALE if stale else self.NEEDLE
            a = math.radians(deg)
            cv.create_line(cx, cy, cx + (r - 8) * math.sin(a), cy - (r - 8) * math.cos(a), fill=color, width=5, capstyle="round")
            cv.create_oval(cx - 5, cy - 5, cx + 5, cy + 5, fill=color, outline="")
            if stale:
                cv.create_text(cx, cy + r / 2, text="no feedback", fill=self.STALE, font=("Segoe UI", 9, "bold"))
            cv.create_text(cx, size + 14, text=f"{deg:+.1f} deg", fill=color, font=("Consolas", 14, "bold"))
            cv.create_text(cx, size + 34, text=f"{deg / 360.0:+.3f} turns" + (f"   {note}" if note else ""), fill=self.DIM,
                           font=("Segoe UI", 8))


class Plot:
    """a rolling plot of the last seconds. series: [(label, color)], one per value in the samples.
    draw(samples, now): samples are tuples (t, v1, v2, ...) w/ t in time.time() units. symmetric=True: the y axis is
    [-m, m] (0 in the middle), else [lo, hi] of the data. The axis grows at once and shrinks slowly"""

    def __init__(self, parent, width, height, seconds, series, unit="", symmetric=True, minspan=0.1, pad=44, label=None):
        import tkinter as tk
        self.w, self.h, self.seconds, self.series, self.unit = width, height, seconds, series, unit
        if label is None:                           # the names of the series and the unit; "" = no label (a legend elsewhere)
            label = "   ".join(name for name, _ in series) + (f" [{unit}]" if unit else "")
        self.label = label
        self.symmetric, self.minspan, self.pad = symmetric, minspan, pad
        self.lo, self.hi = -minspan, minspan
        self.cv = tk.Canvas(parent, width=width, height=height, background="white", highlightthickness=1,
                            highlightbackground="#ccc")

    def widget(self):
        return self.cv

    def _scale(self, samples):
        n = len(self.series)
        vals = [s[i] for s in samples for i in range(1, n + 1) if s[i] is not None and math.isfinite(s[i])]
        if not vals:
            return
        if self.symmetric:
            m = max(self.minspan, max(abs(v) for v in vals) * 1.2)
            lo, hi = -m, m
        else:
            vlo, vhi = min(vals), max(vals)
            span = max(self.minspan, vhi - vlo)
            mid = (vlo + vhi) / 2
            lo, hi = mid - span * 0.6, mid + span * 0.6
        # grow at once, shrink slowly
        self.lo = lo if lo < self.lo else self.lo + (lo - self.lo) * 0.02
        self.hi = hi if hi > self.hi else self.hi + (hi - self.hi) * 0.02

    def draw(self, samples, now):
        cv = self.cv
        cv.delete("all")
        if samples:
            self._scale(samples)
        lo, hi = self.lo, self.hi
        x0, x1, y0, y1 = self.pad, self.w - 8, 8, self.h - 18

        def X(t):
            return x0 + (x1 - x0) * (1.0 - (now - t) / self.seconds)

        def Y(v):
            return y1 - (y1 - y0) * (v - lo) / (hi - lo)
        step = (hi - lo) / 4
        dec = max(0, min(6, 1 - math.floor(math.log10(step)))) if step > 0 else 0     # enough digits to tell the ticks apart
        for k in range(5):
            v = lo + step * k
            y = Y(v)
            cv.create_line(x0, y, x1, y, fill="#e6e6e6")
            cv.create_text(x0 - 4, y, text=f"{v:.{dec}f}", anchor="e", fill="#555", font=("Segoe UI", 7))
        if lo < 0.0 < hi:
            cv.create_line(x0, Y(0.0), x1, Y(0.0), fill="#bbbbbb")
        for k in range(0, int(self.seconds) + 1, 2):
            x = X(now - k)
            cv.create_line(x, y1, x, y1 + 3, fill="#999")
            cv.create_text(x, y1 + 10, text=f"-{k} s" if k else "now", fill="#555", font=("Segoe UI", 7))
        if len(samples) >= 2:
            self._traces(samples, X, Y, lo, hi, x1 - x0)
        if self.label:                              # over the traces, on a white box: always readable
            t = cv.create_text(x0 + 6, y0 + 7, text=self.label, anchor="w", fill=self.series[0][1], font=("Segoe UI", 8, "bold"))
            bx = cv.bbox(t)
            r = cv.create_rectangle(bx[0] - 3, bx[1] - 1, bx[2] + 3, bx[3] + 1, fill="white", outline="#e6e6e6")
            cv.tag_lower(r, t)

    def _traces(self, samples, X, Y, lo, hi, width):
        cv = self.cv
        every = max(1, len(samples) // max(1, int(width)))       # at most one point per pixel
        pts = samples[::every]
        for i, (_, color) in enumerate(self.series, start=1):
            coords = []
            for s in pts:
                v = s[i]
                if v is None or not math.isfinite(v):
                    continue
                coords.extend((X(s[0]), Y(max(lo, min(hi, v)))))
            if len(coords) >= 4:
                cv.create_line(*coords, fill=color, width=1.5)
