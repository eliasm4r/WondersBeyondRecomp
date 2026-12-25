# Building PokéPark Switch and PokéPark Switch 2

You build the program yourself, from your own disc image of the **European** version (`S2LP01`; `.iso`, `.rvz` or `.wbfs`).
One script does everything; it asks before it installs anything.

| System | Start this in the project's folder |
| --- | --- |
| Linux | `bash build-linux.sh` in a terminal |
| macOS | `bash build-macos.command` in Terminal, or double-click it |
| Windows | double-click `build-windows.bat` |

If macOS refuses the double-click, use the Terminal line.

You need a 64-bit computer, an internet connection the first time and about 6 GB of free space. Your console has to be able to
run homebrew already.

## What the script does

1. **Installs what is missing.** devkitPro's package manager and compiler, CMake, Ninja, a disc reader (nodtool) and, if yours is
   older than 3.11, Python. For the Switch 2 also `libounce` and `ouncevk` from the [ouncebrew](https://pkg.ouncebrew.org) project.
2. **Checks all of it** and prints a list. Without the Switch 2 packages it can still build for the Switch 1.
3. **Asks for your disc image**, checks it and extracts the game data to `game/extracted`.
4. **Translates the game's code.** This stays on your computer.
5. **Asks for the console**, Switch 1 or Switch 2, and for the folder of the finished program.
6. **Builds**, then tells you where the program and the game data are and where both go on the SD card.

Start it again at any time: what is finished is kept, and an update or a build for the other console only does what is new.

devkitPro is installed for the whole computer (`/opt/devkitpro`, on Windows `C:\devkitPro`). CMake, Ninja, nodtool and Python stay in
the project's `toolchain` folder; on Windows, Python, CMake and Ninja are added to devkitPro's own Unix environment instead.

On Linux without `apt` (Fedora, Arch and others) set up devkitPro's package manager once
[as described there](https://devkitpro.org/wiki/devkitPro_pacman); the script does the rest.

## On the SD card

```text
switch/WBrecomp/
  pokeparks2-<version>.nro     (Switch 1: pokeparks1-<version>.nro)
  game/extracted/sys
  game/extracted/files
```

Start it from the Homebrew Menu with full memory: hold R while starting any game. For a newer build only the `.nro` is
replaced. Saves and settings are in the same folder and stay.

The program and the game data contain parts of your copy of the game. Please do not share them.

## Options

The script asks for everything it needs. To skip the questions:

```sh
bash build-linux.sh --disc "game.rvz" --console 2 --output ~/switch --yes
```

`--check` only shows what is installed, `--jobs 1` helps on a computer with little memory, `--work` puts the build files somewhere
else, and `--help` lists the options.

## If something fails

The last lines on the screen say what went wrong. The full record is in `logs/switch-build.log`; send that file with a report.

## What has been tested

| System | State |
| --- | --- |
| Linux | Complete, on a fresh Ubuntu 24.04 (Intel/AMD), from installing to the finished program |
| macOS | **Not run on a Mac.** The start script ran under macOS's old bash with stand-ins for Apple's programs; the downloads were checked |
| Windows | **Not run on Windows.** The start script ran in PowerShell 7 with a stand-in for devkitPro's environment |

With the same compiler version the script's Switch 2 program is byte for byte the one built by hand. devkitPro always installs its
newest compiler, so yours can differ from the one the consoles were tested with (16.1.0).
