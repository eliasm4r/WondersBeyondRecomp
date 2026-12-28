<div align="center">

<img src="game/res/pokepark2.png" width="140" alt="WondersBeyondRecomp icon">

# WondersBeyondRecomp

### PokéPark 2: Wonders Beyond, running natively on PC, Mac, Steam Deck and Android

A static recompilation of the Wii game: its code is translated to C++ ahead of time and built into a real native program.<br>
No emulator, up to 240 fps, high resolutions, wide screens, keyboard, mouse and modern controllers.

[![Latest release](https://img.shields.io/github/v/release/eliasm4r/WondersBeyondRecomp?include_prereleases&style=for-the-badge&label=release&color=f08a00)](https://github.com/eliasm4r/WondersBeyondRecomp/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/eliasm4r/WondersBeyondRecomp/total?style=for-the-badge&color=2e7d32)](https://github.com/eliasm4r/WondersBeyondRecomp/releases)
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS%20%7C%20Android-0078d4?style=for-the-badge)](#other-systems)
[![License](https://img.shields.io/badge/license-GPL--3.0-6a3d1b?style=for-the-badge)](LICENSE)
[![Discord](https://img.shields.io/badge/discord-join-5865f2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/QynX7J6JFU)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**[Download](https://github.com/eliasm4r/WondersBeyondRecomp/releases/latest)** ·
**[Install](#install)** ·
**[Controls](#controls)** ·
**[FAQ](#faq)** ·
**[Changelog](CHANGELOG.md)** ·
**[Discord](https://discord.gg/QynX7J6JFU)**

</div>

> [!IMPORTANT]
> **No game files are included.** You need your own copy of PokéPark 2: Wonders Beyond. The setup reads your disc image and builds the game on your PC.
>
> **The European (`S2LP01`) and American (`S2LE01`) versions work** on Windows, Linux and macOS. Android needs the European one. The Japanese version is refused by the setup.

> [!NOTE]
> **Alpha.** The whole game boots, plays and saves, but expect rough edges. Please [report what you find](https://github.com/eliasm4r/WondersBeyondRecomp/issues) or come say hi on [Discord](https://discord.gg/QynX7J6JFU).

<br>

## Highlights

- **Online multiplayer**: up to 4 players with a room code, in the **Multiplayer** tab of F1, with a chat (**T**) and quick messages.
- **50 achievements** with bronze, silver, gold and diamond trophies, in the **Achievements** tab of F1.
- **Up to 240 fps** and **wide screens** up to 32:9.
- **Sharper picture**: up to 6x resolution and every menu, map and font in HD (Real-ESRGAN upscales, optional).
- **Keyboard, mouse and controllers**: Xbox, PlayStation, Switch and real Wii Remotes, with your own buttons shown in the game.
- **Quality of life**: faster text, skippable cutscenes, free camera, cheats, a hard mode and HD photos.
- **Save sync** between your devices with a code, and automatic save backups.
- **Discord Rich Presence**, an update check and an anonymous player count (a random number, the system and the version, nothing else).
- Menu in **English, French, German, Spanish, Italian, Dutch, Galician and Brazilian Portuguese**.

<br>

## Install

1. Download **`WondersBeyondRecomp-Setup-Windows.zip`** from the [latest release](https://github.com/eliasm4r/WondersBeyondRecomp/releases/latest) and unzip it anywhere.
2. Start **`Setup.exe`**.
3. Pick your **disc image**: the ROM file of the **European** (`S2LP01`) or **American** (`S2LE01`) version, `.iso`, `.rvz` or `.wbfs`.
4. Pick an install folder and press **Install**.
5. Wait about **5 minutes** while the setup builds the game, then press **Play**.

The setup downloads the build tools, translates the game code from your disc image, compiles it for your PC and adds a desktop shortcut. You only run it once: every setting lives in the game itself.

> [!TIP]
> **Windows refuses to open `Setup.exe`?** Smart App Control blocks programs that carry no signature. Open the `python` folder and start **`Setup (if blocked).exe`** instead: it is the same setup, run by the signed official Python.

<details>
<summary><b>Updating to a new version</b></summary>
<br>

Download the new setup and point it at the same folder. It sees the game already there, updates it without asking for the disc image again, and keeps your saves and settings.

With **RecompLauncher**, the game is built again by itself on the first start after an update (a small window shows it, about a minute). Every option of the F1 menu can also be set from the launcher, except the key bindings.
</details>

### Requirements

- **System**: Windows 10 or 11, 64-bit
- **Graphics**: a Direct3D 11 graphics card
- **Disk space**: about 4 GB during the install
- **Internet**: needed by the setup to download the build tools
- **Game**: your own disc image of the **European** (`S2LP01`) or **American** (`S2LE01`) version

### Other systems

- **Linux and Steam Deck**: download the Linux zip for your processor, unzip it and start `Setup.sh`. It brings its own compiler. On the Steam Deck, use "Add to Steam" on the new menu entry to play in gaming mode.
- **macOS** (Apple Silicon): download the macOS zip, unzip it and start `Setup.command`. It needs Apple's Command Line Tools and offers to install them.
- **Nintendo Switch and Switch 2** (consoles that run homebrew): open the **Nintendo Switch** tab of the Windows setup. It builds the program from your disc image and makes the folder to copy onto the SD card. On Linux and macOS, follow [the guide](switch/BUILD.md).
- **Android** (64-bit, Vulkan or OpenGL ES 3.2): download **`WondersBeyondRecomp.apk`** from the [latest release](https://github.com/eliasm4r/WondersBeyondRecomp/releases/latest), install it, then pick your disc image in the app. Touch controls are included. You can also build the app yourself with `python tools/android_tools.py`.

<br>

## Controls

The defaults below can all be changed in the **Controls** tab of the options menu (**F1**). Keys follow your keyboard layout, so `W A S D` becomes `Z Q S D` on AZERTY.

<table>
<tr>
<th>Action</th>
<th>Keyboard and mouse</th>
<th>Controller (Xbox names)</th>
</tr>
<tr><td>Move</td><td><kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd> or arrows</td><td>Left stick</td></tr>
<tr><td>Jump, talk, confirm</td><td><kbd>Space</kbd> or <kbd>Enter</kbd></td><td><kbd>A</kbd></td></tr>
<tr><td>Dash, attack (hold for Thunderbolt)</td><td><kbd>Left click</kbd> or <kbd>Backspace</kbd></td><td><kbd>B</kbd> or <kbd>X</kbd></td></tr>
<tr><td>Call a partner</td><td><kbd>E</kbd></td><td><kbd>Y</kbd> or <kbd>RB</kbd></td></tr>
<tr><td>Turn the camera</td><td>Mouse</td><td>Right stick</td></tr>
<tr><td>Camera back behind Pikachu</td><td><kbd>C</kbd></td><td><kbd>RT</kbd></td></tr>
<tr><td>Shake the Wii Remote</td><td><kbd>Right click</kbd></td><td><kbd>LT</kbd>, or jolt a controller with a motion sensor</td></tr>
<tr><td>PokéPark Pad</td><td><kbd>Tab</kbd></td><td><kbd>Start</kbd></td></tr>
<tr><td>Take a photo</td><td><kbd>P</kbd></td><td><kbd>Back</kbd></td></tr>
<tr><td>Aim the Wii Remote pointer</td><td>Hold <kbd>Ctrl</kbd> and move the mouse</td><td>Hold <kbd>L3</kbd> and move the right stick</td></tr>
<tr><td>Swing up and down</td><td>Mouse wheel, <kbd>T</kbd> <kbd>G</kbd></td><td><kbd>LB</kbd> + D-pad</td></tr>
<tr><td>Tilt</td><td><kbd>I</kbd> <kbd>J</kbd> <kbd>K</kbd> <kbd>L</kbd></td><td><kbd>LB</kbd> + right stick</td></tr>
</table>

Hold <kbd>Tab</kbd> (<kbd>Start</kbd> on a controller) for a second to skip a video or fast-forward a story scene. In the attractions, the keys to press are drawn on screen.

| Key | Action |
|---|---|
| <kbd>F1</kbd> | Options menu |
| <kbd>F2</kbd> | Performance overlay |
| <kbd>F9</kbd> | Screenshot |
| <kbd>F11</kbd> | Full screen |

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

The European version (`S2LP01`), sold in Europe and Australia, and the American version (`S2LE01`). The setup recognizes yours by itself and says so if it is another one. The American version is in English only and keeps its own saves. Trimmed `.wbfs` copies are fine.
</details>

<details>
<summary><b>Where are my saves and settings?</b></summary>
<br>

In the install folder, under `game`: `settings.ini` for the settings, `stats.ini` for the play time and `nand` for the saves. Backups of the saves are made automatically.

To share a save between devices, open the **Saves** tab of the F1 menu and create a code, then type it on the other device. Keep the code private: anyone who has it can reach that save, and a lost code cannot be recovered.
</details>

<details>
<summary><b>The game crashed or froze. What do I send?</b></summary>
<br>

The file `logs/pokepark2.log` in the install folder, and `logs/pokepark2.previous.log` if you already started the game again. Open an [issue](https://github.com/eliasm4r/WondersBeyondRecomp/issues) with it and a few words on what you were doing.
</details>

<details>
<summary><b>Is it an emulator?</b></summary>
<br>

No. An emulator reads the game's PowerPC instructions one by one while you play. Here they are translated to C++ once, during the install, and compiled into a normal program for your system. Only the console hardware underneath (graphics, sound, Wii Remotes, storage) is recreated.
</details>

<br>

## Building from source

You need Python 3.11+, CMake 3.20+, Ninja, MinGW-w64 GCC 13+ and [nodtool](https://github.com/encounter/nod). Put your disc image at `game/disc/pokepark2.rvz` (`.iso` and `.wbfs` work too), then:

```bash
nodtool extract game/disc/pokepark2.rvz game/extracted
python tools/fetch_sdl.py
python recompiler/recomp.py
python recompiler/dsp/recomp_dsp.py
cmake -S . -B build/out -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/out --target pokepark2
./build/out/pokepark2
```

Run the tests with `ctest` in `build/out`. Technical notes on every fix so far are in [`docs/NOTES.md`](docs/NOTES.md).

To make the setup zip, run `python tools/make_setup.py`. It writes `build/dist/WondersBeyondRecomp-Setup-Windows.zip`, which holds the official Python with its window toolkit, the scripts of `installer/` and the sources of this repository, and nothing of the game.

<br>

## Credits

- Function list made with **[decomp-toolkit](https://github.com/encounter/decomp-toolkit)**, disc reading by **[nod](https://github.com/encounter/nod)**.
- American version, Switch and Switch 2 port by **[InoriAizawa](https://github.com/InoriAizawa/Wonders-Beyond-Switch)**.
- Memory addresses of the American version found and checked with the help of **[Wonderpark](https://github.com/Dvrkie13/Wonderpark)**.
- Third-party code and libraries are listed in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
- Developed with the help of [Claude](https://claude.com/claude-code), Anthropic's AI assistant.

## Legal

Independent fan project, not affiliated with or endorsed by Nintendo, Creatures Inc., Game Freak or The Pokémon Company. Pokémon and PokéPark are trademarks of their respective owners. You must supply your own legally obtained copy of the game.

Licensed under the [GPL-3.0-or-later](LICENSE).
