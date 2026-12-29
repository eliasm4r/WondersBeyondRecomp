import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import steps

AVAILABLE = sys.platform == "win32"
NEEDED_GIGABYTES = 7
MSYS = {"name": "MSYS2 2026-12-16",
        "url": "https://github.com/msys2/msys2-installer/releases/download/2026-12-16/msys2-base-x86_64-20261216.tar.xz",
        "sha256": "4fc0648206189b7a97146dcd52ab305e26f64475910d7933f2e905d3d5c2b702", "file": "msys2-base-x86_64-20261216.tar.xz",
        "folder": "msys2", "kind": "tar", "path": "msys2/msys64/usr/bin", "megabytes": 50}


def card_folder(root, console):
    return Path(root) / f"Switch {console} SD card"


def link_or_copy(source, target):
    try:
        os.link(source, target)
    except OSError:
        shutil.copyfile(source, target)
    return target


class SwitchBuild(steps.Install):
    def __init__(self, root, disc, bundle, console, texts, report):
        super().__init__(root, disc, bundle, False, texts, report, menu=False)
        self.console = console
        self.launch = str(card_folder(root, console))
        self.msys = self.tools / "msys2" / "msys64"

    def cancel(self):
        super().cancel()
        command = "Get-Process | Where-Object { $_.Path -and $_.Path.StartsWith($env:WP_MSYS) } | Stop-Process -Force"
        subprocess.run(["powershell", "-NoProfile", "-Command", command], env={**os.environ, "WP_MSYS": str(self.msys) + "\\"},
                       creationflags=steps.HIDDEN, capture_output=True)

    def plan(self):
        t = self.texts
        nodtool = next(tool for tool in steps.TOOLS if tool["folder"] == "nodtool")
        plan = [(t["step_sources"], 1, self.copy_sources)]
        for tool in (nodtool, MSYS):
            if not self.tool_ready(tool):
                plan.append((t["step_download"].format(name=tool["name"]), max(1, tool["megabytes"] // 10), lambda move, tool=tool: self.download(tool, move)))
                plan.append((t["step_unpack"].format(name=tool["name"]), max(1, tool["megabytes"] // 10), lambda move, tool=tool: self.unpack(tool)))
        if not steps.game_extracted(self.root):
            plan.append((t["step_verify"], 4, self.verify_disc))
            plan.append((t["step_extract"], 4, self.extract_disc))
        plan.append((t["step_verify"], 0.2, self.identify_disc))
        plan.append((t["step_switch_tools"], 20, self.install_tools))
        plan.append((t["step_build"], 60, self.build))
        plan.append((t["step_card"], 4, self.fill_card))
        return plan

    def shell(self, command, line_seen=None):
        windows = os.environ.get("SystemRoot", "C:\\Windows")
        temporary = str(self.msys / "tmp")
        (self.msys / "home" / "builder").mkdir(parents=True, exist_ok=True)
        self.environment = {
            "SYSTEMROOT": windows, "WINDIR": windows, "COMSPEC": windows + "\\System32\\cmd.exe", "TEMP": temporary, "TMP": temporary, "USERNAME": "builder",
            "HOME": "/home/builder", "MSYSTEM": "MSYS", "CHERE_INVOKING": "1", "LC_ALL": "C.UTF-8", "DEVKITPRO": "/opt/devkitpro",
            "DEVKITA64": "/opt/devkitpro/devkitA64", "PATH": f"{self.msys}\\usr\\bin;{windows}\\System32"}
        return self.run([str(self.msys / "usr" / "bin" / "bash.exe"), "--login", "-c", command], line_seen)

    def install_tools(self, move):
        stamp = self.tools / "msys2" / f".switch{self.console}"
        script = self.root / "tools" / "switch_tools.sh"
        wanted = script.read_text(encoding="utf-8")
        if stamp.is_file() and stamp.read_text(encoding="utf-8") == wanted:
            return
        commands = ["update", "update", "packages"] + (["switch2"] if self.console == 2 else [])
        for index, command in enumerate(commands):
            self.shell(f"bash tools/switch_tools.sh {command}")
            move((index + 1) / len(commands))
        stamp.write_text(wanted, encoding="utf-8")

    def build(self, move):
        def line_seen(line):
            match = re.match(r"Building: (\d+) %", line)
            if match:
                move(int(match.group(1)) / 100)

        finished = self.root / "build" / "finished" / f"switch{self.console}-{self.version}"
        shutil.rmtree(finished, ignore_errors=True)
        self.shell(f"/usr/bin/python3 tools/switch_build.py --yes --game {self.version} --console {self.console} --jobs {steps.compile_jobs()} "
                   f"--output build/finished/{finished.name}", line_seen)
        self.program_file = next(finished.glob("*.nro"))

    def identify_disc(self, move):
        super().identify_disc(move)
        self.version = self.environment["WP_GAME_VERSION"]

    def fill_card(self, move):
        folder = card_folder(self.root, self.console) / "switch" / "WBrecomp"
        data = folder / "game" / "extracted"
        shutil.rmtree(data, ignore_errors=True)
        data.parent.mkdir(parents=True, exist_ok=True)
        for old in folder.glob("*.nro"):
            old.unlink()
        shutil.copyfile(self.program_file, folder / self.program_file.name)
        shutil.copytree(self.root / "game" / "extracted", data, copy_function=link_or_copy)
        shutil.rmtree(self.root / "downloads", ignore_errors=True)
