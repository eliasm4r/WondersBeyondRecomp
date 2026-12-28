# Building PokePark 2 Switch and PokePark Switch 2

These scripts turn your own disc image of PokéPark 2 into a program for your Switch or Switch 2. You need no programming
knowledge: start the script for your system and answer its questions.

| System | Script |
| --- | --- |
| Windows | `build-windows.bat` |
| macOS | `build-macos.command` |
| Linux | `build-linux.sh` |
| Linux with a read-only system: NixOS, Silverblue, Bazzite, SteamOS and others | `build-immutable.sh` |

**Contents:** [What you need](#what-you-need) · [Windows](#windows) · [macOS](#macos) · [Linux](#linux) ·
[Linux with a read-only system](#linux-with-a-read-only-system) · [What the script asks](#what-the-script-asks) ·
[SD card](#putting-it-on-the-sd-card) · [Playing](#playing) · [New version](#building-a-new-version) · [Options](#options) ·
[Problems](#if-something-goes-wrong) · [What gets installed](#what-gets-installed-and-how-to-remove-it) · [What has been tested](#what-has-been-tested)

## What you need

- A disc image of the **European** version, `S2LP01`, or the **American** version, `S2LE01`, as `.iso`, `.rvz` or `.wbfs`. The Japanese
  version does not work.
- A Switch or Switch 2 that already runs homebrew, with about 2 GB free on its SD card.
- A 64-bit computer with about 6 GB of free space, and an internet connection for the first run.
- Some patience. The first run took 38 minutes on our test computer (six processor cores, with another build running beside it).
  A build for the other console after that took 10 minutes.

Unpack the project into a folder with a short, plain name, for example `C:\wonders-beyond-SW` or `wonders-beyond-SW` in your home
folder. Spaces are fine; characters like `'`, `&`, `$` or `[` are not, and the script tells you if it finds one.

## Windows

1. Unpack the whole ZIP first. The script cannot run from inside it.
2. Double-click `build-windows.bat`. If Windows warns about an unknown program, choose **More info**, then **Run anyway**.
3. The first time, the installer of devkitPro opens. devkitPro makes the compiler for the Switch. In the installer:
   - keep **Download and install** on the first page;
   - in the list of parts, leave **Switch Development** ticked and untick the other consoles. **Minimal System** always stays ticked;
   - keep the folder `C:\devkitPro`;
   - let it run to the end and close it.
4. Go back to the black window and answer [the questions](#what-the-script-asks).

## macOS

1. Open **Terminal**. Type `cd` and a space, drop the project's folder into the window and press Enter.
2. Start the script:

   ```sh
   bash build-macos.command
   ```

   Double-clicking the file can work too, but macOS often blocks downloaded scripts that way.
3. The first time, Apple's window for the **Command Line Tools** may open. Click Install, wait until it is done, then press Enter in Terminal.
4. Enter your Mac's password when asked; it installs devkitPro, the compiler for the Switch. Nothing appears while you type it.
5. Answer [the questions](#what-the-script-asks).

It is made for Macs with Apple or Intel processors.

## Linux

1. Open a terminal in the project's folder and start the script:

   ```sh
   bash build-linux.sh
   ```

2. Enter your password when asked; it installs devkitPro, the compiler for the Switch.
3. Answer [the questions](#what-the-script-asks).

On Ubuntu, Debian, Fedora and their relatives the script sets up everything. On Arch and others, set up devkitPro's package manager
once [as described by devkitPro](https://devkitpro.org/wiki/devkitPro_pacman), then start the script.

On Fedora, devkitPro's packages are installed with Fedora's own `pacman` program. It comes with the package sources of Arch Linux; the
script switches those off, because their packages do not belong on Fedora. The original settings stay in `/etc/pacman.conf.original`.

## Linux with a read-only system

On some Linux systems programs cannot be installed the usual way. They are often called immutable or atomic: NixOS (also Ryoku on
NixOS), Fedora Silverblue and Kinoite, Bazzite, SteamOS, openSUSE Aeon and others. For these there is `build-immutable.sh`.

It changes nothing on your system. Everything the build needs goes into a **container**, a small Fedora Linux that runs beside your
system, and the normal Linux script runs in there. It only writes in your home folder.

1. Put the project in your home folder. The disc image can be anywhere.
2. Open a terminal in the project's folder and start the script:

   ```sh
   bash build-immutable.sh
   ```

3. Press Enter when it asks whether to make the container. After that it installs everything without asking again.
4. Answer [the questions](#what-the-script-asks) about the disc image, the console and the folder. The folder for the finished program
   has to be in your home folder.

The script needs Podman or Docker, and most of these systems bring one of them along. If only the administrator may use Docker, the
script asks for your password. If you have neither, it tells you what to do.

## What the script asks

It works in six steps and asks before it installs anything. Where it shows `[Y/n]`, Enter means yes.

1. **Installing what is missing.** It lists what it wants to install and asks. For the Switch 2 it also asks to add a second source,
   the [ouncebrew](https://github.com/ouncebrew) project. Say no only if you want to build for the Switch 1.
2. **Checking.** It prints a list with `ok` or `MISSING` for every part. There is nothing to answer.
3. **The game data.** Type the path of your disc image, or drop the file into the window, and press Enter. You can put in either the
   European or the American version. The script checks which one it is and that it is not damaged, then extracts it. On later runs it
   offers to use the data that is already there. To build the other version, say no and put in the other disc image; once you have
   both, it asks which one to build.
4. **Translating the game.** There is nothing to answer. The translated code stays on your computer.
5. **What to build.** Type `1` for the Switch 1 or `2` for the Switch 2. Then type the folder for the finished program, or press Enter
   for `build/finished` in the project.
6. **Building.** This is the long part; it shows a percentage. At the end you see where the program and the game data are.

You can stop with Ctrl+C at any time. Start the script again to go on; what is finished is kept.

## Putting it on the SD card

1. Make the folder `switch/WBrecomp/game` on the SD card.
2. Copy the program into `switch/WBrecomp`. It is called `pokeparks2-1.1-eur.nro` for the Switch 2 and
   `pokeparks1-1.1-eur-deko3d.nro` for the Switch 1. The American version has `usa` in its name instead of `eur`.
3. Copy the game data from the project's `game` folder into `switch/WBrecomp/game`: the whole folder `extracted` (about 1.5 GB), or
   `extracted-usa` (about 0.9 GB) for the American version.

The card should then look like this:

```text
switch/WBrecomp/
  pokeparks2-1.1-eur.nro
  game/extracted/sys/...
  game/extracted/files/...
```

Both versions can be on the same card. Each finds its own game data and has its own saves; the settings are shared.

Start the Homebrew Menu **with full memory**: hold R while you start any game. Then choose PokePark Switch 2 or PokePark 2 Switch.
From the album the program does not get enough memory.

The program and the game data contain parts of your copy of the game. They are for you only; please do not share them.

## Playing

| Button | What it does |
| --- | --- |
| A | jump, talk, confirm |
| B or Y | dash, Thunderbolt, back |
| ZL | shake (Iron Tail) |
| X or R | A of the Wii Remote |
| ZR | B of the Wii Remote |
| L and - together | the game's HOME menu |
| + and - together | options: picture, sound, buttons, frame rate counter |

Version 1.1 adds the American version of the game. It ran on both consoles without a crash, mostly at 60 frames a second:

| | Switch 1 | Switch 2 |
| --- | --- | --- |
| Handheld | tested, picture of 640x456 | tested, picture of 1280x912 |
| Docked | 0.8 not tested | 0.8 not tested; earlier versions ran, the pause menu at about 48 frames a second |

Known problems:

- Now and then the game runs at 15 frames a second for a second or two.
- The first visit to an area can stutter for some seconds, because the console prepares new shaders. It keeps them for the next time.

Your saves are in `switch/WBrecomp`. The program copies them to `game/backups` there at every start (`game/usa/backups` for the American
version), but keep a copy of your own.

**Something is wrong?** Please report it in the project where you got this source, and not to WondersBeyondRecomp, the PC version it is based
on. Say which console it is, handheld or docked, where in the game you were, and whether the console is overclocked. Add the file
`switch/WBrecomp/logs/pokepark2.log` from the SD card before you start the game again; the next start renames it to
`pokepark2.previous.log`, and the one after that replaces it.

## Building a new version

1. Unpack the new version into a new folder.
2. To save time, move the folders `game/extracted`, `game/extracted-usa` and `toolchain`, as far as you have them, from the old project folder
   to the same places in the new one.
   Windows has less in `toolchain`, but it can be moved too.
3. Start the script again.
4. Copy only the new `.nro` to `switch/WBrecomp`, and delete the old one if you like. Your saves and settings are in that folder and stay.

If you use Git, `git pull` replaces steps 1 and 2.

## Options

Without options the script asks for everything. With options it can run without questions, for example:

```sh
bash build-linux.sh --disc "/path/to/game.rvz" --console 2 --output ~/switch --yes
```

On Windows, open a command prompt in the project's folder:

```bat
build-windows.bat --disc "C:\Games\game.rvz" --console 2 --output C:\switch --yes
```

`build-immutable.sh` takes the same options.

The first run can still need you, even with `--yes`: for devkitPro's installer on Windows, and for your password on macOS and Linux.

| Option | Meaning |
| --- | --- |
| `--disc FILE` | the disc image. It is extracted again even if the game data is already there |
| `--game eur` or `usa` | the European or the American version. Without it the disc image decides, or the script asks if it has the data of both |
| `--console 1` or `2` | Switch 1 or Switch 2 |
| `--renderer deko3d` or `opengl` | only for the Switch 1: what draws the pictures. Without it the script takes `deko3d`, which is faster and was tested on a console. `opengl` has not been tested since version 0.4 |
| `--output FOLDER` | folder for the finished program |
| `--yes` | installs without asking and takes the standard answers. A different file of the same name is kept, the new one gets a number |
| `--check` | only shows what is installed |
| `--jobs NUMBER` | how many files are compiled at once. Less needs less memory |
| `--work FOLDER` | puts the build files (about 1 GB) somewhere else |
| `--help` | lists the options |
| `--remove` | only for `build-immutable.sh`: deletes the container with everything installed in it |

## If something goes wrong

The last lines on the screen say what happened. Starting the script again is safe: it goes on with what is still missing.

| Message or problem | What to do |
| --- | --- |
| A part is `MISSING` | Start the script again and agree to install it |
| `Only Switch 1 can be built for…` | The Switch 2 packages are missing. Start again and agree to add the second source |
| `That is the Japanese version…` | You need the European version, `S2LP01`, or the American version, `S2LE01` |
| `The game data of both versions is there…` | Add `--game eur` or `--game usa` |
| `The disc image is damaged` | Make a new image from your disc |
| `wrong checksum` | The download was incomplete or changed, and was deleted. Start again |
| `The build tools cannot work in a folder with…` | Move the project to a folder with a plain name |
| `Your devkitPro has the compiler…` | Yours is older than the one this version is made for. Agree to the update; without it the program is slower |
| `…it will be SLOWER than it should be` | The program works. Look for a newer version of this project, or report it with `logs/switch-build.log` |
| `Killed` or `out of memory` | Start again with `--jobs 1` |
| `The ready-made shaders do not belong to this version…` | Files of two versions are mixed. Unpack the project into a new, empty folder |
| `This Linux keeps its system read-only…` | Use [`build-immutable.sh`](#linux-with-a-read-only-system) |
| `The container could not be made` or `does not start` | Start `bash build-immutable.sh --remove`, then try again |
| `This program is for the … version of the game` on the console | The game data on the SD card is from the other version. Copy the right one, see [SD card](#putting-it-on-the-sd-card) |
| The game does not start on the console | Compare the SD card with [the picture above](#putting-it-on-the-sd-card), and start with full memory (hold R) |

To report a problem, send the file `logs/switch-build.log` from the project's folder. It contains the names of your folders, which
often include your user name. If the file does not exist yet, send a photo of the window.

## What gets installed, and how to remove it

| What | Where | Size |
| --- | --- | --- |
| devkitPro: compiler and Switch libraries, with `libounce` and `ouncevk` from ouncebrew for the Switch 2 | `/opt/devkitpro`, on Windows `C:\devkitPro` | about 1 GB |
| Disc reader (nodtool), CMake, Ninja, and Python if yours is older than 3.11 | `toolchain` in the project | about 0.6 GB |
| Extracted game data | `game/extracted` in the project, `game/extracted-usa` for the American version | about 1.5 GB, or 0.9 GB for the American version |
| Build files | `build` in the project | about 0.6 GB for each console and version |

On Windows, Python, CMake and Ninja go into devkitPro's folder instead of `toolchain`. On Linux the script may also install `curl`,
`wget`, `tar`, `gzip` and `ca-certificates` from your system. If the project is on a shared folder or a memory card, the build files go to
`wonders-beyond-SW-build` in your home folder.

With `build-immutable.sh`, devkitPro is in the container `pokepark-switch-build` instead, which takes about 2 GB. It stays there for
the next build.

To remove everything, delete the project's folder. Remove devkitPro only if you do not build other homebrew with it:

- **Windows:** in the list of installed apps.
- **macOS:** delete `/opt/devkitpro`.
- **Ubuntu and Debian:** `sudo apt remove devkitpro-pacman`, then delete `/opt/devkitpro`.
- **Fedora:** `sudo pacman -Rns $(pacman -Qq)`, then `sudo dnf remove pacman`. The first command removes everything that was installed with
  `pacman`; on Fedora that is normally only devkitPro.
- **Linux with a read-only system:** `bash build-immutable.sh --remove`, before you delete the project's folder.

## What has been tested

| System | State |
| --- | --- |
| Ubuntu | Complete, on a fresh Ubuntu 24.04 (Intel/AMD), from installing to the finished programs for both consoles and both versions of the game |
| Fedora | Complete, on a fresh Fedora 45 (Intel/AMD), from installing to the finished Switch 2 program |
| Linux with a read-only system | `build-immutable.sh` complete with Podman, from installing to the finished programs for both consoles, but on Ubuntu. **Not run completely on a read-only system yet**; on NixOS with Docker it ran until the first installation in the container, and the problem that stopped it there is fixed |
| macOS | **Not run on a real Mac yet.** The start script ran under macOS's old bash with stand-ins for Apple's programs; the downloads were checked |
| Windows | **Not run on a real Windows PC yet.** The start script ran in PowerShell 7 with a stand-in for devkitPro's environment. devkitPro's compiler for Windows ran under Wine and made the same code as the one for Linux from one of the game's files |

- `.rvz` and `.iso` images were tested, `.wbfs` was not.
- devkitPro always installs its newest compiler, 16.2.0 in the Linux tests. The versions that ran on a console so far were built with
  16.1.0. With the same compiler the script's Switch 2 program is byte for byte the one built by hand.

For building by hand and for changes to the shaders, see [switch/README-Switch2.md](switch/README-Switch2.md#build).
