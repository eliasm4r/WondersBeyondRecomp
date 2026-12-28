import argparse
import ctypes
import os
import queue
import subprocess
import sys
import threading
import tkinter
import traceback
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

import steps
import switch
from texts import TEXTS

HERE = Path(__file__).resolve().parent
UPDATE_STOPPED = 3
UPDATE_FAILED = 4


def use_tk():
    if sys.platform != "win32":
        return
    for name, folder in (("TCL_LIBRARY", "tcl8.6"), ("TK_LIBRARY", "tk8.6")):
        os.environ[name] = str(HERE.parent / "python" / "tcl" / folder)


def folder_problem(folder, texts):
    if not folder or not Path(folder).is_absolute() or not folder.isascii() or any(sign in folder[2:] for sign in '<>:"|?*%&^!;'):
        return texts["plain_folder"]
    if len(folder) > steps.LONGEST_FOLDER:
        return texts["long_folder"]
    return ""


class Window:
    def __init__(self):
        self.texts = TEXTS
        self.install = None
        self.events = queue.Queue()
        self.executable = ""
        t = self.texts
        use_tk()
        self.root = tkinter.Tk()
        self.root.title(t["window"])
        self.root.resizable(False, False)
        try:
            self.root.iconbitmap(str(HERE / "game.ico"))
        except tkinter.TclError:
            pass
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        frame = ttk.Frame(self.root, padding=16)
        frame.grid(sticky="nsew")
        ttk.Label(frame, text=t["title"], font=("Segoe UI", 13, "bold")).grid(row=0, column=0, columnspan=3, sticky="w")
        self.tabs = ttk.Notebook(frame)
        self.tabs.grid(row=1, column=0, columnspan=3, sticky="we", pady=(10, 14))
        pc = ttk.Frame(self.tabs, padding=10)
        self.tabs.add(pc, text=t["tab_pc"])
        ttk.Label(pc, text=t["intro"].format(size=steps.NEEDED_GIGABYTES), wraplength=520, justify="left").grid(row=0, column=0, sticky="w", pady=(0, 8))
        self.disc = tkinter.StringVar()
        self.folder = tkinter.StringVar(value=steps.default_folder())
        self.shortcut = tkinter.BooleanVar(value=True)
        self.status = tkinter.StringVar()
        ttk.Label(frame, text=t["disc"]).grid(row=2, column=0, columnspan=3, sticky="w")
        self.disc_entry = ttk.Entry(frame, textvariable=self.disc, width=64)
        self.disc_entry.grid(row=3, column=0, columnspan=2, sticky="we", pady=(2, 10))
        self.disc_button = ttk.Button(frame, text=t["browse"], command=self.choose_disc)
        self.disc_button.grid(row=3, column=2, sticky="e", padx=(8, 0), pady=(2, 10))
        ttk.Label(frame, text=t["folder"]).grid(row=4, column=0, columnspan=3, sticky="w")
        self.folder_entry = ttk.Entry(frame, textvariable=self.folder, width=64)
        self.folder_entry.grid(row=5, column=0, columnspan=2, sticky="we", pady=(2, 10))
        self.folder_button = ttk.Button(frame, text=t["browse"], command=self.choose_folder)
        self.folder_button.grid(row=5, column=2, sticky="e", padx=(8, 0), pady=(2, 10))
        self.shortcut_box = ttk.Checkbutton(pc, text=t["shortcut"], variable=self.shortcut)
        self.shortcut_box.grid(row=1, column=0, sticky="w")
        self.console = tkinter.IntVar(value=1)
        self.console_buttons = []
        if switch.AVAILABLE:
            console = ttk.Frame(self.tabs, padding=10)
            self.tabs.add(console, text=t["tab_switch"])
            ttk.Label(console, text=t["switch_intro"].format(size=switch.NEEDED_GIGABYTES), wraplength=520, justify="left").grid(
                row=0, column=0, columnspan=2, sticky="w", pady=(0, 8))
            for number in (1, 2):
                button = ttk.Radiobutton(console, text=t[f"switch_{number}"], variable=self.console, value=number)
                button.grid(row=1, column=number - 1, sticky="w", padx=(0, 16))
                self.console_buttons.append(button)
            console.columnconfigure(1, weight=1)
        self.bar = ttk.Progressbar(frame, maximum=1000)
        self.bar.grid(row=7, column=0, columnspan=3, sticky="we", pady=(16, 4))
        ttk.Label(frame, textvariable=self.status, wraplength=520, justify="left").grid(row=8, column=0, columnspan=3, sticky="w")
        buttons = ttk.Frame(frame)
        buttons.grid(row=9, column=0, columnspan=3, sticky="e", pady=(14, 0))
        self.main_button = ttk.Button(buttons, text=t["install"], command=self.start, default="active")
        self.main_button.grid(row=0, column=0, padx=(0, 8))
        self.close_button = ttk.Button(buttons, text=t["close"], command=self.close)
        self.close_button.grid(row=0, column=1)
        frame.columnconfigure(0, weight=1)
        self.folder.trace_add("write", lambda *change: self.refresh())
        self.console.trace_add("write", lambda *change: self.refresh())
        self.tabs.bind("<<NotebookTabChanged>>", lambda event: self.refresh())
        self.refresh()
        self.root.after(100, self.poll)

    def inputs(self, state):
        for widget in (self.disc_entry, self.disc_button, self.folder_entry, self.folder_button, self.shortcut_box, *self.console_buttons):
            widget.configure(state=state)
        for tab in self.tabs.tabs():
            if tab != self.tabs.select():
                self.tabs.tab(tab, state=state)

    def for_switch(self):
        return self.tabs.index("current") == 1

    def refresh(self):
        if self.install:
            return
        t = self.texts
        self.update = steps.game_extracted(self.folder.get().strip().strip('"'))
        for widget in (self.disc_entry, self.disc_button):
            widget.configure(state="disabled" if self.update else "normal")
        self.bar.configure(value=0)
        if self.for_switch():
            self.main_button.configure(text=t["switch_make"], command=self.start)
            self.status.set(t["switch_extracted"] if self.update else "")
        else:
            self.main_button.configure(text=t["update" if self.update else "install"], command=self.start)
            self.status.set(t["already"] if self.update else "")

    def choose_disc(self):
        t = self.texts
        path = filedialog.askopenfilename(parent=self.root, title=t["disc_title"],
                                          filetypes=[(t["disc_types"], "*.iso *.rvz *.wbfs *.wia *.ciso *.gcz *.nfs"), (t["all_files"], "*.*")])
        if path:
            self.disc.set(str(Path(path)))

    def choose_folder(self):
        path = filedialog.askdirectory(parent=self.root, title=self.texts["folder_title"])
        if not path:
            return
        folder = Path(path)
        if folder.name != steps.FOLDER_NAME and not steps.game_extracted(folder):
            folder = folder / steps.FOLDER_NAME
        self.folder.set(str(folder))

    def refuse(self, message):
        messagebox.showwarning(self.texts["window"], message, parent=self.root)

    def start(self):
        t = self.texts
        folder = self.folder.get().strip().strip('"')
        disc = self.disc.get().strip().strip('"')
        problem = folder_problem(folder, t)
        if problem:
            return self.refuse(problem)
        if not steps.game_extracted(folder):
            if not disc:
                return self.refuse(t["need_disc"])
            if not Path(disc).is_file():
                return self.refuse(t["missing_disc"].format(path=disc))
        free = steps.free_gigabytes(folder)
        for_switch = self.for_switch()
        needed = switch.NEEDED_GIGABYTES if for_switch else steps.NEEDED_GIGABYTES
        ready = switch.card_folder(folder, self.console.get()).is_dir() if for_switch else (Path(folder) / steps.EXECUTABLE).is_file()
        if free < needed and not ready:
            return self.refuse(t["low_space"].format(free=int(free), size=needed))
        self.inputs("disabled")
        self.main_button.configure(state="disabled")
        self.close_button.configure(text=t["cancel"])
        self.bar.configure(value=0)
        report = lambda kind, value: self.events.put((kind, value))
        if for_switch:
            self.install = switch.SwitchBuild(folder, disc, HERE.parent, self.console.get(), t, report)
        else:
            self.install = steps.Install(folder, disc, HERE.parent, self.shortcut.get(), t, report)
        threading.Thread(target=self.install.execute, daemon=True).start()

    def poll(self):
        t = self.texts
        try:
            while True:
                kind, value = self.events.get_nowait()
                if kind == "step":
                    self.status.set(value + "...")
                elif kind == "progress":
                    self.bar.configure(value=int(value * 1000))
                elif kind == "done":
                    self.executable = value
                    self.install = None
                    if self.for_switch():
                        self.inputs("normal")
                        self.refresh()
                        self.bar.configure(value=1000)
                        self.status.set(t["switch_done"])
                        self.main_button.configure(text=t["switch_open"], command=lambda: os.startfile(self.executable), state="normal")
                    else:
                        self.status.set(t["done_update" if self.update else "done_shortcut" if self.shortcut.get() else "done"])
                        self.main_button.configure(text=t["play"], command=self.play, state="normal")
                    self.close_button.configure(text=t["close"])
                else:
                    log = Path(self.install.root) / "logs" / "install.log"
                    self.install = None
                    self.bar.configure(value=0)
                    self.inputs("normal")
                    self.main_button.configure(state="normal")
                    self.close_button.configure(text=t["close"])
                    self.refresh()
                    if kind == "stopped":
                        self.status.set(t["cancelled"])
                    else:
                        self.status.set(t["failed"].format(step=value[0]))
                        messagebox.showerror(t["window"], value[1][:1500] + "\n\n" + t["log"].format(path=log), parent=self.root)
        except queue.Empty:
            pass
        self.root.after(100, self.poll)

    def play(self):
        if steps.MAC:
            subprocess.Popen(["open", self.executable])
        else:
            subprocess.Popen([self.executable], cwd=str(Path(self.executable).parent))
        self.root.destroy()

    def close(self):
        if self.install:
            if messagebox.askyesno(self.texts["window"], self.texts["confirm_cancel"], parent=self.root):
                install = self.install
                if install:
                    threading.Thread(target=install.cancel, daemon=True).start()
            return
        self.root.destroy()


class Rebuild:
    def __init__(self, folder):
        t = TEXTS
        self.folder = folder
        self.events = queue.Queue()
        self.result = UPDATE_STOPPED
        use_tk()
        self.root = tkinter.Tk()
        self.root.title(t["rebuild_window"])
        self.root.resizable(False, False)
        try:
            self.root.iconbitmap(str(HERE / "game.ico"))
        except tkinter.TclError:
            pass
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        frame = ttk.Frame(self.root, padding=16)
        frame.grid(sticky="nsew")
        ttk.Label(frame, text=t["title"], font=("Segoe UI", 13, "bold")).grid(row=0, column=0, sticky="w")
        ttk.Label(frame, text=t["rebuild_intro"], wraplength=460, justify="left").grid(row=1, column=0, sticky="w", pady=(6, 14))
        self.bar = ttk.Progressbar(frame, maximum=1000, length=460)
        self.bar.grid(row=2, column=0, sticky="we", pady=(0, 4))
        self.status = tkinter.StringVar()
        ttk.Label(frame, textvariable=self.status, wraplength=460, justify="left").grid(row=3, column=0, sticky="w")
        self.cancel_button = ttk.Button(frame, text=t["cancel"], command=self.close)
        self.cancel_button.grid(row=4, column=0, sticky="e", pady=(14, 0))
        self.root.attributes("-topmost", True)
        self.root.after(500, lambda: self.root.attributes("-topmost", False))
        self.install = steps.Install(folder, "", HERE.parent, False, t, lambda kind, value: self.events.put((kind, value)), menu=False)
        threading.Thread(target=self.install.execute, daemon=True).start()
        self.root.after(100, self.poll)

    def poll(self):
        t = TEXTS
        try:
            while True:
                kind, value = self.events.get_nowait()
                if kind == "step":
                    self.status.set(value + "...")
                elif kind == "progress":
                    self.bar.configure(value=int(value * 1000))
                elif kind == "done":
                    self.result = 0
                    self.root.destroy()
                    return
                elif kind == "stopped":
                    self.result = UPDATE_STOPPED
                    self.root.destroy()
                    return
                else:
                    log = Path(self.folder) / "logs" / "install.log"
                    message = "\n\n".join([t["rebuild_failed"].format(step=value[0]), value[1][:1200], t["log"].format(path=log)])
                    if (Path(self.folder) / steps.EXECUTABLE).is_file():
                        old = messagebox.askyesno(t["rebuild_window"], message + "\n\n" + t["rebuild_old"], icon="error", parent=self.root)
                        self.result = 0 if old else UPDATE_FAILED
                    else:
                        messagebox.showerror(t["rebuild_window"], message, parent=self.root)
                        self.result = UPDATE_FAILED
                    self.root.destroy()
                    return
        except queue.Empty:
            pass
        self.root.after(100, self.poll)

    def close(self):
        if messagebox.askyesno(TEXTS["rebuild_window"], TEXTS["rebuild_confirm_cancel"], parent=self.root):
            self.cancel_button.configure(state="disabled")
            threading.Thread(target=self.install.cancel, daemon=True).start()


def start(arguments):
    folder = HERE.parent
    game = folder / steps.EXECUTABLE
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("WondersBeyondRecomp.Setup")
    except (AttributeError, OSError):
        pass
    if steps.game_extracted(folder) and (folder / steps.SOURCES).is_file() and not steps.built_from_these(folder):
        rebuild = Rebuild(str(folder))
        rebuild.root.mainloop()
        if rebuild.result != 0:
            return rebuild.result
    if not game.is_file():
        return UPDATE_FAILED
    try:
        ctypes.windll.user32.AllowSetForegroundWindow(-1)
    except (AttributeError, OSError):
        pass
    return subprocess.call([str(game)] + arguments, cwd=str(folder))


def prepare(disc):
    t = TEXTS
    folder = str(HERE.parent)
    state = {"step": "", "shown": -1.0, "result": 1}

    def say(line):
        if sys.stdout:
            print(line, flush=True)

    def report(kind, value):
        if kind == "step":
            state["step"] = value
            state["shown"] = -1.0
        elif kind == "progress" and (value - state["shown"] >= 0.005 or state["shown"] < 0 or value >= 1):
            state["shown"] = value
            say(f"progress {value:.3f} {state['step']}")
        elif kind == "done":
            state["result"] = 0
        elif kind == "failed":
            if value[1] == t["disc_damaged"] or value[1].startswith(t["disc_other"].split("{")[0]):
                say("wrong-input game " + value[1])
            say(t["failed"].format(step=value[0]))
            say(t["log"].format(path=Path(folder) / "logs" / "install.log"))
            say(value[1])

    if sys.stdout:
        sys.stdout.reconfigure(encoding="utf-8")
    if steps.game_extracted(folder) and steps.built_from_these(folder):
        say("progress 1 Already built")
        return 0
    problem = folder_problem(folder, t)
    if not problem and not steps.game_extracted(folder) and not Path(disc).is_file():
        problem = t["missing_disc"].format(path=disc)
    free = steps.free_gigabytes(folder)
    if not problem and free < steps.NEEDED_GIGABYTES and not (Path(folder) / steps.EXECUTABLE).is_file():
        problem = t["low_space"].format(free=int(free), size=steps.NEEDED_GIGABYTES)
    if problem:
        say(problem)
        return 1
    steps.Install(folder, disc, HERE.parent, False, t, report, menu=False).execute()
    return state["result"]


def main():
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--prepare", action="store_true")
    parser.add_argument("--game", default="")
    parser.add_argument("--start", action="store_true")
    arguments, rest = parser.parse_known_args()
    if arguments.prepare:
        return prepare(arguments.game)
    if arguments.start:
        return start(rest)
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("WondersBeyondRecomp.Setup")
    except (AttributeError, OSError):
        pass
    try:
        Window().root.mainloop()
    except Exception:
        report = traceback.format_exc()
        try:
            (HERE.parent / "setup-error.txt").write_text(report, encoding="utf-8")
        except OSError:
            pass
        if steps.MAC:
            print(report, file=sys.stderr)
        else:
            ctypes.windll.user32.MessageBoxW(None, report[-1500:], "Setup", 0x10)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
