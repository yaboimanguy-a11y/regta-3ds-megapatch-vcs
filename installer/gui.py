"""The REGTA Installer wizard: a plain, double-clickable way to prepare
game data for re3/revc/relcs (and reVCS, if its converter is bundled with
this build) without opening a terminal.

Five screens: pick a game, pick the original game folder, pick the SD
card's /3ds folder, review, then watch progress. Every screen that can
fail shows the problem in plain language and lets the user try again
instead of crashing out.
"""

import queue
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from .core import vcs_pipeline
from .core.games import GAMES, ORDER
from .core.pipeline import InstallError, Progress, check, install
from .core.validate import sd_3ds_folder

APP_TITLE = "REGTA Installer"


class QueueProgress(Progress):
    """Forwards pipeline callbacks from the worker thread to the GUI
    thread via a queue (Tkinter isn't safe to touch from other threads)."""

    def __init__(self, event_queue: queue.Queue):
        self.queue = event_queue

    def stage(self, name):
        self.queue.put(("stage", name))

    def file_done(self, relative_path):
        self.queue.put(("file", relative_path))

    def log(self, message):
        self.queue.put(("log", message))


class InstallerApp(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title(APP_TITLE)
        self.geometry("640x420")
        self.minsize(560, 380)

        self.selected_game = tk.StringVar(value=ORDER[0])
        self.source_dir = tk.StringVar()
        self.sd_3ds_dir = tk.StringVar()
        self.lcs_source_dir = tk.StringVar()  # only used for reVCS
        self.vcs_iso_path = tk.StringVar()  # only used for reVCS
        self.is_revcs = tk.BooleanVar(value=False)

        self.container = ttk.Frame(self, padding=16)
        self.container.pack(fill="both", expand=True)
        self.show_welcome()

    # ---- screen helpers ----

    def _clear(self):
        for widget in self.container.winfo_children():
            widget.destroy()

    def _nav(self, back=None, next_label="Next", next_command=None, next_enabled=True):
        bar = ttk.Frame(self.container)
        bar.pack(side="bottom", fill="x", pady=(16, 0))
        if back is not None:
            ttk.Button(bar, text="Back", command=back).pack(side="left")
        if next_command is not None:
            button = ttk.Button(bar, text=next_label, command=next_command)
            button.pack(side="right")
            if not next_enabled:
                button.state(["disabled"])
            return button
        return None

    # ---- screen 1: welcome / game choice ----

    def show_welcome(self):
        self._clear()
        ttk.Label(self.container, text=APP_TITLE, font=("TkDefaultFont", 16, "bold")).pack(anchor="w")
        ttk.Label(
            self.container,
            text="Prepares your own game data for the SD card. Nothing is "
                 "downloaded, and your original game files are never changed.",
            wraplength=560, justify="left",
        ).pack(anchor="w", pady=(4, 16))

        ttk.Label(self.container, text="Which game?").pack(anchor="w")
        choices = ttk.Frame(self.container)
        choices.pack(anchor="w", pady=(4, 0))
        for game_id in ORDER:
            ttk.Radiobutton(choices, text=GAMES[game_id].label, value=game_id,
                             variable=self.selected_game, command=self._sync_revcs).pack(anchor="w")
        if vcs_pipeline.available():
            ttk.Radiobutton(choices, text="Grand Theft Auto: Vice City Stories (reVCS, work in progress)",
                             value="revcs", variable=self.selected_game,
                             command=self._sync_revcs).pack(anchor="w")

        self._nav(next_command=self.show_source)

    def _sync_revcs(self):
        self.is_revcs.set(self.selected_game.get() == "revcs")

    # ---- screen 2: original game folder(s) ----

    def show_source(self):
        self._clear()
        if self.is_revcs.get():
            self._show_revcs_source()
            return

        game = GAMES[self.selected_game.get()]
        ttk.Label(self.container, text=f"{game.label}: original game data",
                  font=("TkDefaultFont", 13, "bold")).pack(anchor="w")
        ttk.Label(
            self.container,
            text="Choose the folder with your own game data (a PC install, "
                 "or your converted PS2 data for LCS). It won't be modified.",
            wraplength=560, justify="left",
        ).pack(anchor="w", pady=(4, 16))
        self._folder_picker(self.source_dir, "Choose folder…")
        self._nav(back=self.show_welcome, next_command=lambda: self._validate_and_continue(self.show_sd))

    def _show_revcs_source(self):
        ttk.Label(self.container, text="Vice City Stories: original data",
                  font=("TkDefaultFont", 13, "bold")).pack(anchor="w")
        ttk.Label(
            self.container,
            text="reVCS still borrows some engine files from Liberty City "
                 "Stories, so this needs both your LCS data and your VCS "
                 "disc image. Both stay on your computer, untouched.",
            wraplength=560, justify="left",
        ).pack(anchor="w", pady=(4, 12))

        ttk.Label(self.container, text="Your converted/PS2 LCS data folder:").pack(anchor="w")
        self._folder_picker(self.lcs_source_dir, "Choose folder…")
        ttk.Label(self.container, text="Your Vice City Stories PS2 disc image, US release (.iso):").pack(anchor="w", pady=(12, 0))
        self._file_picker(self.vcs_iso_path, "Choose .iso…", filetypes=[("Disc image", "*.iso")])

        self._nav(back=self.show_welcome, next_command=self.show_sd)

    def _folder_picker(self, variable, button_text):
        row = ttk.Frame(self.container)
        row.pack(fill="x", pady=(0, 4))
        ttk.Entry(row, textvariable=variable).pack(side="left", fill="x", expand=True)
        ttk.Button(row, text=button_text,
                   command=lambda: variable.set(filedialog.askdirectory() or variable.get())
                   ).pack(side="left", padx=(8, 0))

    def _file_picker(self, variable, button_text, filetypes):
        row = ttk.Frame(self.container)
        row.pack(fill="x", pady=(0, 4))
        ttk.Entry(row, textvariable=variable).pack(side="left", fill="x", expand=True)
        ttk.Button(row, text=button_text,
                   command=lambda: variable.set(filedialog.askopenfilename(filetypes=filetypes) or variable.get())
                   ).pack(side="left", padx=(8, 0))

    def _validate_and_continue(self, next_screen):
        source = self.source_dir.get().strip()
        if not source:
            messagebox.showerror(APP_TITLE, "Choose your original game folder first.")
            return
        next_screen()

    # ---- screen 3: SD card /3ds folder ----

    def show_sd(self):
        self._clear()
        ttk.Label(self.container, text="SD card", font=("TkDefaultFont", 13, "bold")).pack(anchor="w")
        ttk.Label(
            self.container,
            text="Choose the 3ds folder on your SD card. If you pick the "
                 "card itself, a 3ds folder is created for you.",
            wraplength=560, justify="left",
        ).pack(anchor="w", pady=(4, 16))
        self._folder_picker(self.sd_3ds_dir, "Choose folder…")

        def continue_():
            chosen = self.sd_3ds_dir.get().strip()
            if not chosen:
                messagebox.showerror(APP_TITLE, "Choose your SD card's folder first.")
                return
            folders = {game.runtime_dir for game in GAMES.values()} | {"revcs"}
            self.sd_3ds_dir.set(sd_3ds_folder(chosen, folders))
            self.show_review()

        self._nav(back=self.show_source, next_command=continue_)

    # ---- screen 4: review ----

    def show_review(self):
        self._clear()
        ttk.Label(self.container, text="Ready to prepare your data",
                  font=("TkDefaultFont", 13, "bold")).pack(anchor="w")

        lines = []
        if self.is_revcs.get():
            lines.append(f"Game: Grand Theft Auto: Vice City Stories (reVCS)")
            lines.append(f"LCS data: {self.lcs_source_dir.get()}")
            lines.append(f"VCS disc image: {self.vcs_iso_path.get()}")
        else:
            game = GAMES[self.selected_game.get()]
            lines.append(f"Game: {game.label}")
            lines.append(f"Original data: {self.source_dir.get()}")
        lines.append(f"SD card folder: {self.sd_3ds_dir.get()}")

        for line in lines:
            ttk.Label(self.container, text=line, wraplength=560, justify="left").pack(anchor="w", pady=2)

        ttk.Label(
            self.container,
            text="This only reads your original data; it never changes it.",
            wraplength=560, justify="left",
        ).pack(anchor="w", pady=(12, 0))

        self._nav(back=self.show_sd, next_label="Start", next_command=self.run_install)

    # ---- screen 5: progress ----

    def run_install(self):
        if not self.is_revcs.get():
            _target, problems = check(self.selected_game.get(), self.source_dir.get(), self.sd_3ds_dir.get())
            if problems:
                self.show_error("\n".join(problems))
                return
        self._clear()
        ttk.Label(self.container, text="Preparing your data…",
                  font=("TkDefaultFont", 13, "bold")).pack(anchor="w")
        self.stage_label = ttk.Label(self.container, text="Starting…")
        self.stage_label.pack(anchor="w", pady=(8, 4))
        self.progress_bar = ttk.Progressbar(self.container, mode="indeterminate")
        self.progress_bar.pack(fill="x", pady=(0, 8))
        self.progress_bar.start(80)
        self.log_box = tk.Text(self.container, height=10, state="disabled")
        self.log_box.pack(fill="both", expand=True)

        self.event_queue = queue.Queue()
        progress = QueueProgress(self.event_queue)
        thread = threading.Thread(target=self._worker, args=(progress,), daemon=True)
        thread.start()
        self.after(100, self._poll_queue)

    def _worker(self, progress):
        try:
            if self.is_revcs.get():
                target = vcs_pipeline.run(self.lcs_source_dir.get(), self.vcs_iso_path.get(),
                                           self.sd_3ds_dir.get(), progress)
            else:
                target = install(self.selected_game.get(), self.source_dir.get(),
                                  self.sd_3ds_dir.get(), progress)
            self.event_queue.put(("success", target))
        except InstallError as error:
            self.event_queue.put(("error", str(error)))
        except Exception as error:  # noqa: BLE001 — surface anything unexpected, not just InstallError
            self.event_queue.put(("error", f"Something unexpected went wrong: {error}"))

    def _poll_queue(self):
        try:
            while True:
                kind, payload = self.event_queue.get_nowait()
                if kind == "stage":
                    self.stage_label.config(text=payload)
                elif kind in ("file", "log"):
                    self._append_log(payload)
                elif kind == "success":
                    self.progress_bar.stop()
                    self.show_done(payload)
                    return
                elif kind == "error":
                    self.progress_bar.stop()
                    self.show_error(payload)
                    return
        except queue.Empty:
            pass
        self.after(100, self._poll_queue)

    def _append_log(self, line):
        self.log_box.config(state="normal")
        self.log_box.insert("end", line + "\n")
        self.log_box.see("end")
        self.log_box.config(state="disabled")

    # ---- screen 6: done / error ----

    def show_done(self, target):
        self._clear()
        ttk.Label(self.container, text="All set", font=("TkDefaultFont", 16, "bold")).pack(anchor="w")
        ttk.Label(
            self.container,
            text=f"Your game data is ready at:\n{target}\n\n"
                 "Copy the matching .3dsx or .cia onto your SD card (or "
                 "device) if you haven't already, then launch the game.",
            wraplength=560, justify="left",
        ).pack(anchor="w", pady=(8, 0))
        self._nav(next_label="Close", next_command=self.destroy)

    def show_error(self, message):
        self._clear()
        ttk.Label(self.container, text="Something needs attention",
                  font=("TkDefaultFont", 16, "bold")).pack(anchor="w")
        ttk.Label(self.container, text=message, wraplength=560, justify="left").pack(anchor="w", pady=(8, 0))
        self._nav(next_label="Try again", next_command=self.show_source)


def main():
    app = InstallerApp()
    app.mainloop()


if __name__ == "__main__":
    main()
