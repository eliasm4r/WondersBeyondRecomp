"""Builds PokePark 2 Switch or PokePark Switch 2 from your own disc image, European or American.

Started by switch/build-linux.sh, switch/build-macos.command and, on Windows, the Nintendo Switch tab of the setup (installer/switch.py). Those install Python and devkitPro's package manager;
everything after that is here and is the same on all three: install what is missing, check it, read the disc, build, explain.
"""
import argparse
import hashlib
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "installer"))
sys.path.insert(0, str(ROOT / "recompiler"))
import game  # noqa: E402
import ready_shaders  # noqa: E402
import training  # noqa: E402
from steps import TOOLS as INSTALLER_TOOLS  # noqa: E402  (the pinned downloads of the PC version's setup)

WINDOWS = sys.platform in ("cygwin", "msys")
MAC = sys.platform == "darwin"
LINUX = sys.platform.startswith("linux")
DEVKITPRO = Path("/opt/devkitpro")
TOOLCHAIN = ROOT / "toolchain"
LOG = ROOT / "logs" / "switch-build.log"
# The versions of the game this source is for. Each has its own data, translated code and build folder, so that both can be built side by side.
VERSIONS = {
    "eur": {"name": "European", "id": "S2LP01", "gigabytes": 1.5, "counts": ROOT / "switch" / "training.bin"},
    "usa": {"name": "American", "id": "S2LE01", "gigabytes": 0.9, "counts": ROOT / "switch" / "training-usa.bin"},
}
COUNTS = VERSIONS["eur"]["counts"]  # Both are for the same compiler.
OTHER_DISCS = {"S2LJ01": "the Japanese version of PokePark 2",
               "R8AP01": "the first PokePark", "R8AE01": "the first PokePark", "R8AJ01": "the first PokePark"}
OLDEST_CMAKE = (3, 20)
OUNCE_SERVER = "https://pkg.ouncebrew.org"
OUNCE_KEY = "DFEAE7FA965D1E6C0D41D4D75DB9FDBFA4A4DE29"
NODTOOL_INTEL_MAC = {"url": "https://github.com/encounter/nod/releases/download/v1.4.4/nodtool-macos-x86_64",
                     "sha256": "d1869db4fd4d8c1aa6506bb3a2e2226413ec18889f7967bed7c94d4e4a637285"}
# Set by build-immutable.sh, which runs all of this in a container: the folders the container shares with the real system.
SHARED = [Path(folder) for folder in os.environ.get("WP_CONTAINER_FOLDERS", "").split(":") if folder]
REAL_SYSTEM = Path("/run/host")  # the rest of the real system as the container sees it, only for reading
# File systems that cannot hold a build folder, or only a very slow one: shared folders and memory cards.
UNFIT_FOR_BUILDING = {"vboxsf", "9p", "drvfs", "cifs", "smb3", "nfs", "nfs4", "vfat", "exfat"}

# What a build needs from devkitPro: name, file, consoles, package.
PARTS = [
    ("Compiler (devkitA64)", "devkitA64/bin/aarch64-none-elf-g++", (1, 2), "devkitA64"),
    ("CMake files for the Switch", "cmake/Switch.cmake", (1, 2), "switch-cmake"),
    ("NRO tool", "tools/bin/elf2nro", (1, 2), "switch-tools"),
    ("Title and version tool", "tools/bin/nacptool", (1, 2), "switch-tools"),
    ("Switch 1 graphics (Mesa)", "portlibs/switch/lib/libEGL.a", (1, 2), "switch-mesa"),
    ("Switch 1 library (libnx)", "libnx/lib/libnx.a", (1,), "libnx"),
    ("Switch 1 graphics (deko3d)", "libnx/lib/libdeko3d.a", (1,), "deko3d"),
    ("Switch 2 library (libounce)", "libounce/cmake/Switch2.cmake", (2,), "libounce"),
    ("Switch 2 graphics (OunceVK)", "portlibs/switch2/lib/libouncevk.a", (2,), "ouncevk"),
]
OUNCE_PACKAGES = {"libounce", "ouncevk"}

CONSOLES = {
    1: {"name": "PokePark 2 Switch", "console": "Switch 1", "toolchain": "cmake/Switch.cmake",
        "options": ["-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -g1 -fno-omit-frame-pointer"]},
    2: {"name": "PokePark Switch 2", "console": "Switch 2", "toolchain": "libounce/cmake/Switch2.cmake",
        "options": ["-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -g0"]},
}


class Problem(Exception):
    """Something the person has to know about; ends the script with this text."""


def title(number, text):
    print(f"\n== Step {number} of 6: {text} ==\n", flush=True)


def note(text):
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with open(LOG, "a", encoding="utf-8", errors="replace") as file:
        file.write(text.rstrip("\n") + "\n")


def ask(question):
    try:
        return input(question + " ").strip()
    except EOFError:
        raise Problem("The script needs an answer here, but there is no keyboard to read from.")


def agree(question, options, default=True):
    if options.yes:
        return default
    while True:
        answer = ask(f"{question} [{'Y/n' if default else 'y/N'}]").lower()
        if not answer:
            return default
        if answer in ("y", "yes"):
            return True
        if answer in ("n", "no"):
            return False


def agree_to_install(question, options):
    # For the container it was asked once, before the container was made.
    return bool(SHARED) or agree(question, options)


def run(command, what, line_seen=None, **more):
    """Runs a program quietly. Its output goes to the log; the last lines are shown when it fails."""
    command = [str(part) for part in command]
    note("\n> " + shlex.join(command))
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace",
                               **{"cwd": ROOT, "env": environment(), **more})
    lines = []
    try:
        for line in process.stdout:
            note(line)
            if line.strip():
                lines.append(line.rstrip())
            if line_seen:
                line_seen(line)
        code = process.wait()
    except KeyboardInterrupt:
        process.terminate()
        process.wait()
        raise
    if code != 0:
        problems = [line for line in lines if re.search(r"\berror\b|fatal", line, re.IGNORECASE)][:6]
        shown = problems or lines[-12:]
        raise Problem(f"{what} did not work (code {code}).\n\n" + "\n".join("  " + line[:300] for line in shown) + f"\n\nEverything is in {shown_path(LOG)}")
    return "\n".join(lines)


def environment():
    values = dict(os.environ)
    values.update(DEVKITPRO=str(DEVKITPRO), DEVKITA64=str(DEVKITPRO / "devkitA64"), PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1")
    return values


def program(path):
    """The file itself, or with .exe behind it on Windows."""
    path = Path(path)
    if WINDOWS and not path.suffix == ".exe" and path.with_name(path.name + ".exe").is_file():
        return path.with_name(path.name + ".exe")
    return path


def windows_path(path):
    return subprocess.run(["cygpath", "-w", str(path)], capture_output=True, text=True, check=True).stdout.strip()


def shown_path(path):
    return windows_path(path) if WINDOWS else str(path)


def typed_path(text):
    """A path as people type it or drop it into the window: with quotes, backslashes before spaces, or a ~."""
    text = text.strip()
    if WINDOWS:
        text = text.strip("\"'")
        return Path(subprocess.run(["cygpath", "-u", text], capture_output=True, text=True).stdout.strip() or text).expanduser()
    plain = Path(text).expanduser()
    if os.path.exists(plain):
        return plain
    try:
        parts = shlex.split(text)
    except ValueError:
        parts = []
    return Path(parts[0]).expanduser() if len(parts) == 1 else plain


def typed_disc(text):
    path = typed_path(text)
    real = REAL_SYSTEM / str(path).lstrip("/")
    return real if SHARED and path.is_absolute() and not os.path.exists(path) and os.path.exists(real) else path


def lost_in_container(folder):
    """Whether a folder would be in the container only, where nobody finds it."""
    return bool(SHARED) and not any(folder.resolve().is_relative_to(shared) for shared in SHARED)


def sha256(path):
    value = hashlib.sha256()
    with open(path, "rb") as file:
        while block := file.read(1 << 20):
            value.update(block)
    return value.hexdigest()


def check_folder():
    folder = shown_path(ROOT)
    wrong = sorted(set(re.findall(r"['\"`*?\[\]$;&|<>]", folder)))
    if wrong:
        raise Problem(f"The build tools cannot work in a folder with {' '.join(wrong)} in its name:\n  {folder}\nMove the project to another folder, for example "
                      + ("C:\\wonders-beyond-SW" if WINDOWS else "~/wonders-beyond-SW") + ".")
    if WINDOWS and len(folder) > 100:
        raise Problem(f"The project's folder is too deep for Windows:\n  {folder}\nMove it somewhere shorter, for example C:\\wonders-beyond-SW.")


# Step 1

def small_tools():
    """CMake, Ninja and the disc reader. On Windows CMake and Ninja have to be the ones of devkitPro's own environment."""
    tools = {tool["folder"]: dict(tool) for tool in INSTALLER_TOOLS if tool["folder"] in ("nodtool", "cmake", "ninja")}
    if WINDOWS:
        tools = {"nodtool": tools["nodtool"]}
    if MAC and platform.machine() == "x86_64":
        tools["nodtool"].update(NODTOOL_INTEL_MAC)
    return tools


def tool(name):
    tools = small_tools()
    if name not in tools:
        return Path(shutil.which(name) or name)
    return program(TOOLCHAIN / tools[name]["path"] / name)


def nodtool():
    return program(TOOLCHAIN / "nodtool" / "nodtool")


def tool_installed(name, details):
    stamp = TOOLCHAIN / details["folder"] / ".ready"
    return stamp.is_file() and stamp.read_text().strip() == details["sha256"] and tool(name).is_file()


def download(url, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    result = subprocess.run(["curl", "--fail", "--location", "--retry", "3", "--progress-bar", "--output", str(target), url])
    if result.returncode != 0:
        target.unlink(missing_ok=True)
        raise Problem(f"The download did not work: {url}\nCheck the internet connection and start the script again.")


def install_tool(name, details):
    print(f"Downloading {details['name']} ({details['megabytes']} MB)")
    archive = TOOLCHAIN / "downloads" / details["file"]
    download(details["url"], archive)
    if sha256(archive) != details["sha256"]:
        archive.unlink()
        raise Problem(f"{details['name']} did not arrive as expected (wrong checksum), so it was deleted. Start the script again.")
    folder = TOOLCHAIN / details["folder"]
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    if details["kind"] == "tar":
        run(["tar", "-xf", archive, "-C", folder], f"Unpacking {details['name']}")
    elif details["kind"] == "zip":
        with zipfile.ZipFile(archive) as content:
            content.extractall(folder)
    else:
        shutil.copyfile(archive, folder / details["file"])
    if details["kind"] != "tar":
        for file in folder.iterdir():
            file.chmod(0o755)
    (folder / ".ready").write_text(details["sha256"])
    archive.unlink()


def missing_parts():
    return [part for part in PARTS if not program(DEVKITPRO / part[1]).is_file()]


def compiler_version():
    """For example 16.2.0, or None when there is no compiler or it does not run."""
    return version_of([program(DEVKITPRO / PARTS[0][1]), "-dumpfullversion"])


def compiler_fit(version):
    """Below 0 for a compiler that is too old for the counts of often used code, above 0 for one that is too new. Without them
    the program works, but is slower."""
    return int(version.split(".")[0]) - training.compiler_of(COUNTS)


class PackageManager:
    """devkitPro's pacman: dkp-pacman on macOS and most Linux systems, the system's own on Arch and in MSYS2."""

    def __init__(self):
        dkp = shutil.which("dkp-pacman")
        self.command = dkp or shutil.which("pacman")
        self.keys = shutil.which("dkp-pacman-key") if dkp else shutil.which("pacman-key")
        self.settings = Path("/opt/devkitpro/pacman/etc/pacman.conf" if dkp else "/etc/pacman.conf")
        self.root = [] if WINDOWS or os.geteuid() == 0 else ["sudo"]

    def as_root(self, command, what, **more):
        if subprocess.run(self.root + command, **more).returncode != 0:
            raise Problem(f"{what} did not work. The lines above say why.")

    def add_ounce(self):
        if re.search(r"^\[ounce\]", self.settings.read_text(encoding="utf-8", errors="replace"), re.MULTILINE):
            return
        key = TOOLCHAIN / "downloads" / "ounce.gpg"
        download(OUNCE_SERVER + "/ounce.gpg", key)
        self.as_root([self.keys, "--add", str(key)], "Adding the key of the Switch 2 packages")
        # Only signs the key with exactly this fingerprint, and fails when the download held another one.
        self.as_root([self.keys, "--lsign-key", OUNCE_KEY], "Trusting the key of the Switch 2 packages")
        self.as_root(["tee", "-a", str(self.settings)], "Adding the source of the Switch 2 packages", text=True,
                     input=f"\n[ounce]\nServer = {OUNCE_SERVER}\n", stdout=subprocess.DEVNULL)
        key.unlink()

    def install(self, packages):
        self.as_root([self.command, "-Sy", "--needed", "--noconfirm"] + sorted(packages), "Installing the packages")


def install_missing(options):
    tools = {name: details for name, details in small_tools().items() if not tool_installed(name, details)}
    if tools:
        print("These are downloaded into the project's own toolchain folder:")
        for details in tools.values():
            print(f"  {details['name']}")
        if not agree_to_install("Download them now?", options):
            raise Problem("Nothing was downloaded. The build needs these tools.")
        for name, details in tools.items():
            install_tool(name, details)
    packages = {part[3] for part in missing_parts()}
    version = compiler_version()
    if version and compiler_fit(version) < 0:
        print(f"\nYour devkitPro has the compiler {version}. This version of the game is made for {training.compiler_of(COUNTS)}: with an older one the\n"
              "program is slower. An update changes devkitPro for everything else you build with it, too.")
        if agree_to_install("Update devkitPro's compiler and Switch libraries?", options):
            packages = {part[3] for part in PARTS}
    ounce = packages & OUNCE_PACKAGES
    common = packages - OUNCE_PACKAGES
    if packages:
        manager = PackageManager()
        if not manager.command or not manager.keys:
            raise Problem("devkitPro's package manager is missing. See https://devkitpro.org/wiki/Getting_Started")
        if common:
            print(f"\nThese come from devkitPro and are installed in {shown_path(DEVKITPRO)}:\n  " + ", ".join(sorted(common)))
            if manager.root and not SHARED:
                print("Your computer asks for your password for this.")
            if not agree_to_install("Install them now?", options):
                raise Problem("Nothing was installed. The build needs these packages.")
            manager.install(common)
        if ounce:
            print(f"\nThe Switch 2 needs two more packages ({', '.join(sorted(ounce))}). They do not come from devkitPro but from the\n"
                  f"ouncebrew project ({OUNCE_SERVER}), which is added to devkitPro's package manager as a second source.\n"
                  "Without them you can only build for the Switch 1.")
            if agree_to_install("Add this source and install them?", options):
                manager.add_ounce()
                manager.install(ounce)
    if not tools and not packages:
        print("Everything is installed already.")


# Step 2

def version_of(command):
    """The first line a program says about its version, or None when it does not run."""
    try:
        result = subprocess.run([str(part) for part in command], capture_output=True, text=True, errors="replace", timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return None
    lines = (result.stdout or result.stderr).strip().splitlines()
    return lines[0] if result.returncode == 0 and lines else None


def check_dependencies():
    """Prints every part with its state and returns the consoles that can be built for."""
    ready = {1, 2}
    missing = []

    def row(name, state, good, consoles=(1, 2)):
        print(f"  {'ok     ' if good else 'MISSING'}  {name}{': ' + state if state else ''}")
        if not good:
            missing.append(name)
            ready.difference_update(consoles)

    row("Python", platform.python_version(), sys.version_info >= (3, 11))
    cmake = version_of([tool("cmake"), "--version"])
    numbers = tuple(int(number) for number in re.findall(r"\d+", cmake or "")[:2])
    row("CMake", (cmake or "does not run").replace("cmake version ", ""), numbers >= OLDEST_CMAKE)
    ninja = version_of([tool("ninja"), "--version"])
    row("Ninja", ninja or "does not run", ninja is not None)
    reader = version_of([nodtool(), "--version"])
    row("Disc reader", reader or "does not run", reader is not None)
    absent = missing_parts()
    for part in PARTS:
        name, file, consoles, _ = part
        good = part not in absent
        state = ""
        if good and "g++" in file:
            state = version_of([program(DEVKITPRO / file), "--version"])
            good = state is not None
            state = (state or "does not run").replace("aarch64-none-elf-g++ ", "").replace("aarch64-none-elf-g++.exe ", "")
            if good and compiler_fit(compiler_version()):
                state += f" (made for {training.compiler_of(COUNTS)}, so the program will be slower)"
        row(name, state, good, consoles)
    print()
    if not ready:
        raise Problem("The build cannot start without: " + ", ".join(missing) + ".\nStart the script again to install them.")
    if len(ready) == 1:
        print(f"Only {CONSOLES[min(ready)]['console']} can be built for until the missing parts are installed.")
    else:
        print("Everything is there, for both consoles.")
    return ready


def check_space(folder, gigabytes):
    while not folder.exists():
        folder = folder.parent
    free = shutil.disk_usage(folder).free / (1 << 30)
    if free < gigabytes:
        raise Problem(f"There is too little free space in {shown_path(folder)}: {free:.1f} GB, but this step needs about {gigabytes} GB.")


# Step 3

def places(version):
    """The folders and settings of a version of the game (recompiler/game.py). Asked anew each time, because its data may have just arrived."""
    return game.Game(game.DEFAULT_GAME, version)


def versions_there():
    """The versions whose game data is extracted already."""
    return [version for version, details in VERSIONS.items() if game.id_of_folder(places(version).extracted) == details["id"]]


def disc_argument(disc):
    return windows_path(disc) if WINDOWS else disc


def look_at(disc, wanted=None):
    """Returns (version of the game, None) for a disc image that can be used, or (None, what is wrong with it)."""
    if os.path.isdir(disc):
        return None, "That is a folder. The disc image is a single file."
    if not os.path.isfile(disc):
        return None, f"There is no file at {disc}" + ("\nIf it is there, copy it into your home folder. The container cannot see every place." if SHARED else "")
    try:
        details = run([nodtool(), "--no-color", "info", disc_argument(disc)], "Reading the disc image", env=disc_environment())
    except Problem:
        return None, "That file is not a Wii disc image the script can read."
    found = re.search(r"^Game ID: (\w+)", details, re.MULTILINE)
    found = found.group(1) if found else "unknown"
    version = next((version for version, about in VERSIONS.items() if about["id"] == found), None)
    if not version:
        return None, (f"That is {OTHER_DISCS.get(found, 'another game')} ({found}). Only the European ({VERSIONS['eur']['id']}) and the American "
                      f"version ({VERSIONS['usa']['id']}) of PokePark 2 work.")
    if wanted and version != wanted:
        return None, f"That is the {VERSIONS[version]['name']} version ({found}), but --game {wanted} asks for the {VERSIONS[wanted]['name']} one."
    return version, None


def disc_environment():
    # The disc reader is a Windows program there and gets finished Windows paths; MSYS2 must not touch them again.
    return {**environment(), "MSYS2_ARG_CONV_EXCL": "*"}


def ask_for_disc(options):
    """Returns the disc image and the version of the game on it."""
    if options.disc:
        disc = typed_disc(options.disc)
        version, problem = look_at(disc, options.game)
        if problem:
            raise Problem(problem)
        return disc, version
    kinds = [VERSIONS[options.game]] if options.game else VERSIONS.values()
    print("The game is made from your own disc image: .iso, .rvz or .wbfs. "
          + ("The " + " and the ".join(f"{about['name']} ({about['id']})" for about in kinds) + (" version both work." if len(kinds) > 1 else " version is needed.")))
    while True:
        answer = ask("Type its path or drop the file into this window, then press Enter:\n>")
        if not answer:
            continue
        disc = typed_disc(answer)
        version, problem = look_at(disc, options.game)
        if not problem:
            return disc, version
        print(problem + "\n")


def ask_for_data(options):
    """Which game data to use again, or None for another disc image."""
    there = [version for version in versions_there() if options.game in (None, version)]
    if options.disc or not there:
        return None
    if len(there) == 1:
        version = there[0]
        print(f"The game data of the {VERSIONS[version]['name']} version is already there: {shown_path(places(version).extracted)}")
        return version if agree("Use it?", options) else None
    if options.yes:
        raise Problem("The game data of both versions is there. Say which one to build with --game eur or --game usa.")
    print("The game data of both versions is already there:")
    for number, version in enumerate(there, 1):
        print(f"  {number}  {VERSIONS[version]['name']} version: {shown_path(places(version).extracted)}")
    while True:
        answer = ask(f"Which one do you want to build? Type {' or '.join(str(number) for number in range(1, len(there) + 1))}, or press Enter to use another disc image:")
        if not answer:
            return None
        if answer in [str(number) for number in range(1, len(there) + 1)]:
            return there[int(answer) - 1]


def extract(options):
    """Makes sure that the game data is there and returns the version of the game."""
    version = ask_for_data(options)
    if version:
        return version
    disc, version = ask_for_disc(options)
    details = VERSIONS[version]
    target = places(version).own_extracted
    check_space(ROOT, 2)
    print(f"\n{details['name']} version found. Checking the disc image, which can take a few minutes...", flush=True)
    checked = run([nodtool(), "--no-color", "verify", disc_argument(disc)], "Checking the disc image", env=disc_environment())
    if any("\u274c" in line and not line.startswith("Redump:") for line in checked.splitlines()):
        raise Problem("The disc image is damaged. Make a new one from your disc.")
    print("Extracting the game data...", flush=True)
    part = target.with_name("extracted.part")
    shutil.rmtree(part, ignore_errors=True)
    try:
        run([nodtool(), "--no-color", "extract", disc_argument(disc), "game/extracted.part"], "Extracting the game data", env=disc_environment())
        if game.id_of_folder(part) != details["id"]:
            raise Problem("The extracted game data is not complete. Start the script again.")
        make_room(target, version)
        part.rename(target)
    finally:
        shutil.rmtree(part, ignore_errors=True)
    print(f"The game data is in {shown_path(target)}")
    return version


def make_room(target, version):
    """Removes old data of the same version. Data of another one in the same place moves to its own folder."""
    found = game.id_of_folder(target)
    for other, details in VERSIONS.items():
        own = places(other).own_extracted
        if other != version and details["id"] == found and own != target and not own.exists():
            target.rename(own)
            return
    shutil.rmtree(target, ignore_errors=True)


# Step 4

def translation_state(version):
    value = hashlib.sha256()
    own = places(version)
    files = [own.dol, own.analysis.parent / "game.toml"]
    files += sorted((ROOT / "recompiler").rglob("*.py")) + sorted(own.analysis.glob("*.csv"))
    for file in files:
        value.update(file.name.encode() + sha256(file).encode())
    return value.hexdigest()


def translate(version):
    generated = places(version).dol_code.parent
    stamp = generated / "made-from.sha256"
    state = translation_state(version)
    if stamp.is_file() and stamp.read_text().strip() == state and any((generated / "dol").glob("*.cpp")):
        print("The game's code is translated already.")
        return
    stamp.unlink(missing_ok=True)
    print("Translating the game's code...", flush=True)
    which = {**environment(), "WP_GAME_VERSION": version}
    run([sys.executable, "recompiler/recomp.py"], "Translating the game's code", env=which)
    print("Translating the sound program...", flush=True)
    run([sys.executable, "recompiler/dsp/recomp_dsp.py"], "Translating the sound program", env=which)
    stamp.write_text(state)


# Step 5

def ask_for_console(options, ready):
    if options.console:
        if options.console not in ready:
            raise Problem(f"The parts for the {CONSOLES[options.console]['console']} are not installed.")
        return options.console
    if len(ready) == 1:
        only = min(ready)
        if not agree(f"Build for the {CONSOLES[only]['console']}?", options):
            raise Problem("Nothing was built.")
        return only
    while True:
        answer = ask("Which console do you want to build for? Type 1 for Switch 1 or 2 for Switch 2:")
        if answer in ("1", "2"):
            return int(answer)


def ask_for_output(options):
    standard = ROOT / "build" / "finished"
    while True:
        answer = options.output or ("" if options.yes else ask(f"\nFolder for the finished program [{shown_path(standard)}]:"))
        folder = typed_path(answer) if answer else standard
        folder = folder if folder.is_absolute() else Path.cwd() / folder
        if lost_in_container(folder):
            problem = "The container only writes in your home folder. Choose a folder there; the program can be copied anywhere afterwards."
            if options.output:
                raise Problem(problem)
            print(problem)
            continue
        try:
            folder.mkdir(parents=True, exist_ok=True)
            probe = folder / ".wonders-beyond-test"
            probe.write_text("")
            probe.unlink()
            return folder
        except OSError as error:
            if options.output:
                raise Problem(f"The folder cannot be used: {error}")
            print(f"That folder cannot be used: {error}")


# Step 6

def file_system(path):
    """The kind of file system a folder is on, or "" where that is not known."""
    try:
        mounts = [line.split() for line in Path("/proc/mounts").read_text().splitlines()] if LINUX else []
    except OSError:
        return ""
    best = ("", "")
    for _, place, kind, *_ in mounts:
        place = place.replace("\\040", " ")
        if (str(path) + "/").startswith(place.rstrip("/") + "/") and len(place) >= len(best[0]):
            best = (place, kind)
    return best[1]


def work_folder(options, console, version):
    # The European version keeps the folder it had when it was the only one.
    name = f"switch{console}" + ("" if version == "eur" else f"-{version}")
    if options.work:
        folder = typed_path(options.work).resolve()
        if lost_in_container(folder):
            raise Problem("The folder for --work has to be in your home folder, because the container only writes there.")
        return folder / name
    if file_system(ROOT) in UNFIT_FOR_BUILDING:
        folder = Path.home().resolve() / "wonders-beyond-SW-build" / name
        print(f"This project is on a shared folder or memory card, so the build itself runs in {folder}")
        return folder
    return ROOT / "build" / name


def jobs(options):
    if options.jobs:
        return options.jobs
    cores = os.cpu_count() or 1
    try:
        if MAC:
            megabytes = int(subprocess.run(["sysctl", "-n", "hw.memsize"], capture_output=True, text=True).stdout) >> 20
        else:
            megabytes = int(re.search(r"MemTotal:\s+(\d+)", Path("/proc/meminfo").read_text()).group(1)) >> 10
    except (OSError, ValueError, AttributeError):
        return cores
    return max(1, min(cores, (megabytes - 1536) // 1024))


def build(options, console, version):
    details = CONSOLES[console]
    folder = work_folder(options, console, version)
    check_space(folder, 1)
    cache = folder / "CMakeCache.txt"
    if cache.is_file():
        made_for = re.search(r"^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$", cache.read_text(encoding="utf-8", errors="replace"), re.MULTILINE)
        made_with = [re.search(r'^set\(CMAKE_CXX_COMPILER_VERSION "(.*)"\)$', file.read_text(encoding="utf-8", errors="replace"), re.MULTILINE)
                     for file in folder.glob("CMakeFiles/*/CMakeCXXCompiler.cmake")]
        if not made_for or Path(made_for.group(1)).resolve() != ROOT or [found and found.group(1) for found in made_with] != [compiler_version()]:
            shutil.rmtree(folder)
        else:
            cache.unlink()  # It keeps the settings of an earlier version of the source. What is compiled already stays.
    print(f"Preparing the build of the {VERSIONS[version]['name']} version for the {details['console']}...", flush=True)
    settings = list(details["options"])
    if console == 1:
        settings.append(f"-DWP_SWITCH_RENDERER={options.renderer}")
    if console == 2:
        shaders = folder / "ready-shaders"
        if not ready_shaders.unpack(shaders):
            raise Problem("The ready-made shaders do not belong to this version of the source. Get a complete, fresh copy of the project.")
        settings.append(f"-DWP_VK_PREBUILT={shaders}")
    prepared = run([tool("cmake"), "-S", ROOT, "-B", folder, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={tool('ninja')}", f"-DPython3_EXECUTABLE={sys.executable}",
         f"-DCMAKE_TOOLCHAIN_FILE={DEVKITPRO / details['toolchain']}", "-DCMAKE_BUILD_TYPE=Release", "-DWP_CODE_OPT=-O2", "-DWP_SWITCH_DIAGNOSTICS=ON",
         f"-DWP_GAME_VERSION={version}", "-DWP_TRAINING=use", f"-DWP_TRAINING_PREFIX={shown_path(folder)}",
         f"-DWP_TRAINING_SOURCE={shown_path(ROOT)}".replace("\\", "/")] + settings, "Preparing the build")
    for old in folder.glob("pokeparks*.nro"):
        old.unlink()
    shown = [-1]

    def progress(line):
        match = re.match(r"\[(\d+)/(\d+)\]", line)
        if not match:
            return
        percent = 100 * int(match.group(1)) // int(match.group(2))
        if percent != shown[0]:
            shown[0] = percent
            if sys.stdout.isatty():
                print(f"\rBuilding: {percent} %  ", end="", flush=True)
            elif percent % 10 == 0:
                print(f"Building: {percent} %", flush=True)

    print("Building the program. This is the long part, usually several minutes.", flush=True)
    try:
        built = run([tool("cmake"), "--build", folder, "--target", "pokepark2_nro", "--parallel", jobs(options)], "Building the program", progress)
    except Problem as problem:
        raise Problem(f"{problem}\n\nIf it says \"Killed\" or \"out of memory\", start the script again with --jobs 1. What is built already is kept.")
    finally:
        if sys.stdout.isatty():
            print()
    finished = list(folder.glob(f"pokeparks{console}-*.nro"))
    if len(finished) != 1:
        raise Problem(f"The finished program is not where it should be, in {shown_path(folder)}")
    if "Building without the counts" in prepared or "does not start with profile prefix" in built:
        print(f"\nThe program is finished, but it will be SLOWER than it should be. The compiler here is {compiler_version()}, and it could not use the\n"
              f"list of often used code, which is made for {training.compiler_of(COUNTS)}. Look for a newer version of this project, or report it with the file\n"
              f"{shown_path(LOG)}")
    return finished[0]


def hand_over(options, program_file, folder):
    target = folder / program_file.name
    if target.exists() and sha256(target) != sha256(program_file):
        if not agree(f"{shown_path(target)} is there already, from an earlier build. Replace it?", options, default=False):
            number = 2
            while target.exists():
                target = folder / f"{program_file.stem}-{number}{program_file.suffix}"
                number += 1
    shutil.copyfile(program_file, target)
    return target


def explain(console, target, version):
    details = CONSOLES[console]
    about = VERSIONS[version]
    data = places(version).extracted
    print(f"""
== {details['name']} is ready, {about['name']} version ==

Program:    {shown_path(target)}
Game data:  {shown_path(data)}

What to do now:

1. On the SD card of your {details['console']}, make this folder:
     switch/WBrecomp/game
2. Copy the program into:
     switch/WBrecomp
3. Copy the whole folder "{data.name}" (about {about['gigabytes']} GB) into:
     switch/WBrecomp/game

   The card should then look like this:

     switch/WBrecomp/{target.name}
     switch/WBrecomp/game/{data.name}/sys
     switch/WBrecomp/game/{data.name}/files

4. Start the Homebrew Menu with full memory (hold R while starting any game) and choose {details['name']}.

For a newer build only step 2 is needed. Saves and settings stay in switch/WBrecomp; if you played on the other
console, copy its whole WBrecomp folder instead. The European and the American version can be on the same card; each has its
own saves.

The program and the game data contain parts of your copy of the game. They are for you only; please do not share them.""")


def main():
    parser = argparse.ArgumentParser(description="Builds PokePark 2 Switch or PokePark Switch 2 from your own disc image, European or American. Without options it asks.")
    parser.add_argument("--disc", help="the disc image (.iso, .rvz or .wbfs)")
    parser.add_argument("--game", choices=tuple(VERSIONS), help="eur for the European version, usa for the American one (normally the disc image decides)")
    parser.add_argument("--console", type=int, choices=(1, 2), help="1 for Switch 1, 2 for Switch 2")
    parser.add_argument("--renderer", choices=("opengl", "deko3d"), default="deko3d", help="what draws the pictures on the Switch 1 (normally deko3d, which is faster)")
    parser.add_argument("--output", help="folder for the finished program")
    parser.add_argument("--work", help="folder for the build itself (needs about 1 GB)")
    parser.add_argument("--jobs", type=int, help="how many files to compile at once")
    parser.add_argument("--yes", action="store_true", help="install without asking, and use the standard answers")
    parser.add_argument("--check", action="store_true", help="only check what is installed")
    options = parser.parse_args()
    if not (WINDOWS or MAC or LINUX):
        raise Problem("On Windows, use the Nintendo Switch tab of the setup.")
    check_folder()
    note(f"\n===== {platform.platform()}, Python {platform.python_version()}, {' '.join(sys.argv[1:])}")
    if options.check:
        check_dependencies()
        return
    title(1, "installing what is missing")
    install_missing(options)
    title(2, "checking what the build needs")
    ready = check_dependencies()
    title(3, "the game data")
    version = extract(options)
    title(4, "translating the game")
    translate(version)
    title(5, "what to build")
    console = ask_for_console(options, ready)
    folder = ask_for_output(options)
    title(6, f"building the {VERSIONS[version]['name']} version for the {CONSOLES[console]['console']}")
    target = hand_over(options, build(options, console, version), folder)
    explain(console, target, version)


if __name__ == "__main__":
    try:
        main()
    except Problem as problem:
        print(f"\n{problem}")
        sys.exit(1)
    except KeyboardInterrupt:
        print("\nStopped. Start the script again to go on; what is finished is kept.")
        sys.exit(130)
