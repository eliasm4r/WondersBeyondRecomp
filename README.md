> [!TIP]
> **New here?** Start with [What you need](#what-you-need). From there this page leads you from your own European or American disc image
> to the game on your SD card, on Windows, macOS or Linux. All options and help with problems are in **[README-BUILD.md](README-BUILD.md)**.
>
> This is a fork of [WondersBeyondRecomp](https://github.com/eliasm4r/WondersBeyondRecomp), the PC version. Its downloads are not for the
> Switch, and its authors do not look after this port: please report problems with the Switch versions here and not there.

<div align="center">

<img src="game/res/pokepark2.png" width="140" alt="WondersBeyondRecomp icon">

# Wonders Beyond Switch - a fork of WondersBeyondRecomp

### PokéPark 2: Wonders Beyond, running natively on the Nintendo Switch and Nintendo Switch 2

A static recompilation of the Wii game: its code is translated to C++ ahead of time and built into a real native program.<br>
No emulator, running at 60 fps natively on Switch 1 and 2, with achievements, up to 3x resolution docked on Switch 2, and native resolution on Switch 1.


**[Download](https://github.com/InoriAizawa/Wonders-Beyond-Switch/releases)** ·
**[Install](#what-you-need)** ·
**[Controls](#playing)** ·
**[FAQ](#faq)** ·
**[Changelog](CHANGELOG.md)**

</div>

> [!IMPORTANT]
> **No game files are included.** You need your own copy of PokéPark 2: Wonders Beyond. The setup reads your disc image and builds the game on your PC.
>
> **Both the European and the American version work** (`S2LP01` and `S2LE01`). The Japanese version is refused by the setup.

> [!NOTE]
> **1.1 Release** The whole game boots, plays and saves, and has been tested for two hours of gameplay on both Switch 1 and Switch 2 handheld. If you experience any issues, please report them in the r/switch2hacks Discord thread under #hack-support. 

<br>

## Highlights

- **50 achievements** with bronze, silver, gold and diamond trophies, in the **Achievements** tab of the options menu (**+** and **-** together).
- **Locked solid 60 fps on Switch 2 and consistent 60 fps on Switch 1, same as the original Wii.**
- **Sharper picture**: up to 3x resolution docked on Switch 2.
- **Quality of life**: faster text, skippable cutscenes, free camera, cheats, a hard mode and HD photos. Enhancements straight from WondersBeyondRecomp.
- Menu in **English, French, German, Spanish, Italian, Dutch and Galician**.

<br>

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

<br>

## FAQ

<details>
<summary><b>Where do I get the game?</b></summary>
<br>

From your own Wii disc of PokéPark 2: Wonders Beyond. CleanRip, run on a modded Wii, turns a disc you own into a disc image. This project does not provide one and does not help to find one.
</details>

<details>
<summary><b>Why does the setup build the game instead of shipping it?</b></summary>
<br>

The finished program is made from the game's code, which belongs to its owners and cannot be shared. So the setup ships only this project's own code and turns your disc image into the game on your PC.
</details>

<details>
<summary><b>Which version of the game works?</b></summary>
<br>

The European version (`S2LP01`), the one sold in Europe and Australia, and the American version (`S2LE01`). You can put either one into the script. The setup checks the disc image and says so if it is another one. Trimmed `.wbfs` copies are fine.
</details>

<details>
<summary><b>Where are my saves and settings?</b></summary>
<br>

On the SD card, in `switch/WBrecomp/game`: `settings.ini` for the settings, `stats.ini` for the play time and `nand` for the saves. Backups of the saves are made automatically, in `backups`. The American version keeps its play time, saves and backups in `switch/WBrecomp/game/usa` instead.

To go on playing on the other console, copy the whole `switch/WBrecomp` folder to its SD card and add the program for that console.
</details>

<details>
<summary><b>The game crashed or froze. What do I send?</b></summary>
<br>

The file `switch/WBrecomp/logs/pokepark2.log` from the SD card, and `pokepark2.previous.log` next to it if you already started the game again. Post it in the r/switch2hacks Discord thread under #hack-support with a few words on what you were doing, which console it is, and whether it was handheld or docked.
</details>

<details>
<summary><b>Is it an emulator?</b></summary>
<br>

No. An emulator reads the game's PowerPC instructions one by one while you play. Here they are translated to C++ once, during the install, and compiled into a normal program for your system. Only the console hardware underneath (graphics, sound, Wii Remotes, storage) is recreated.
</details>

<br>

## Credits

- Function list made with **[decomp-toolkit](https://github.com/encounter/decomp-toolkit)**, disc reading by **[nod](https://github.com/encounter/nod)**.
- Third-party code and libraries are listed in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
- Developed entirely with the help of [Claude](https://claude.com/claude-code), Anthropic's AI assistant.
- Original source code for WondersBeyondRecomp is by **[eliasm4r](https://github.com/eliasm4r)**.

## Legal

Independent fan project, not affiliated with or endorsed by Nintendo, Creatures Inc., Game Freak or The Pokémon Company. Pokémon and PokéPark are trademarks of their respective owners. You must supply your own legally obtained copy of the game.

Licensed under the [GPL-3.0-or-later](LICENSE).
