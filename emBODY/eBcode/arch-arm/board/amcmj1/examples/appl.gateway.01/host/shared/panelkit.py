"""
The pieces shared by the bench panels (emul/cubemars/cubemars_panel.py, emul/paxini/px3q_panel.py), w/ tkinter:

  Tooltip   a tooltip on a widget after 500 ms of hover; on a ttk.Notebook one text per tab
  Worker    a thread that runs the calls to a link one at a time: the window never waits for the network or the CAN.
            the outcome goes to a queue that the window reads w/ its timer, so no thread but the main one touches tkinter
"""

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
