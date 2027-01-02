# Third-Party Notices and Provenance Tracking

The original code of this project is licensed under the **GNU General Public License, version 3 or later (GPL-3.0-or-later)**. 

> [!WARNING]
> **Asset Protection & Intellectual Property Boundaries:** The project's license does not apply to, nor does it grant any rights over, Nintendo's proprietary game data or binaries.

---

## Current Status
This document establishes a rigorous provenance tracking system for all external components adapted or integrated into this repository. It serves as a continuous engineering log of reviewed components and pending audits.

---

## Base Project (GPL-3.0-or-later)

This repository started as a fork of [Wii Party Recomp](https://github.com/arelkair/wiiparty-recomp) by arelkair, whose recompiler and Wii runtime it keeps and extends.

---

## Ingested Third-Party Components (GPL-2.0-or-later)

All components adapted from the **Dolphin Emulator** originate from a source snapshot of **version 2606** (stored locally under the untracked path `reference/dolphin-source/`). 

### 1. GX Lighting Pipeline
- **Repository Files:** `engine/src/gpu/gx_lighting.cpp` | `engine/include/wp/gx_lighting.h`.
- **Upstream Origin:** `Source/Core/VideoBackends/Software/TransformUnit.cpp` (Register mapping references `VideoCommon/XFMemory.h`).
- **Copyright:** Copyright 2009 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later` (Fully compatible with GPL-3.0-or-later).
- **Engineering Changes (2026-09-22):** 
  - Rewritten to read from this project's flat XF register array instead of packed structs.
  - Shifted internal operations to standalone RGBA bytes instead of ABGR layouts.
  - Stripped out upstream panic alert handlers and fixed divide-by-zero edge cases on null normal lengths.

### 2. Emulated Bluetooth Controller
- **Repository Files:** `engine/src/input/bluetooth.cpp` | `engine/include/wp/bluetooth.h`.
- **Upstream Origin:** `Source/Core/Core/IOS/USB/Bluetooth/BTEmu.cpp`, `IOS/USB/USBV0.cpp` (USB V0 layout), and `BTBase.h` (buffer constants).
- **Copyright:** Copyright 2008 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **IP Isolation Note:** Downstream files `hci.h` and `l2cap.h` were **not** copied due to licensing mixtures (FreeBSD/NetBSD BSD-licensed code). All HCI opcodes and event structures were clean-room written from the official Bluetooth specification.
- **Engineering Changes (2026-09-23):** 
  - Adapted connection mechanics and L2CAP signaling from `WiimoteDevice.cpp`.
  - Refactored around this runtime's asynchronous IOS request architecture (`ios::take_completion`).
  - Replaced packed structs with native byte vectors and eliminated save-state overhead.

### 3. Emulated Wii Remote State Machine
- **Repository Files:** `engine/src/input/wiimote.cpp` | `engine/include/wp/wiimote.h`.
- **Upstream Origin:** `Source/Core/Core/HW/WiimoteEmu/EmuSubroutines.cpp`, `WiimoteEmu.cpp`, and `Camera.cpp`.
- **Copyright:** Copyright 2010/2019 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **IP Isolation Note:** Upstream motion simulation (`Dynamics.cpp`), extensions, MotionPlus and cryptography layers were completely omitted.
- **Engineering Changes (2026-09-23):** 
  - Implemented a clean-room custom mapping math from PC pointer to dual IR coordinates, calibrated directly against native KPAD reports.
  - Linked reporting events back into the Bluetooth interface via lightweight callbacks.
  - Added the speaker stream decoder (2026-10-10) after `Source/Core/Core/HW/WiimoteEmu/Speaker.cpp`: 4-bit Yamaha ADPCM (two 16-entry lookup tables and the predictor/step update, which upstream marks as based on the ffmpeg project's decoder, copyright 2001-2003 its authors) and signed 8-bit PCM, with the register layout, sample-rate formula and volume scaling of the upstream file. Output goes to this project's own mixer (`engine/src/audio/audio.cpp`).

### 4. DSP Hardware Core & Free Interpreter ROMs
- **Repository Files:** Full tree under `third_party/dolphin/` (Maintains upstream structural isolation).
- **Upstream Origin:** `Source/Core/Core/DSP/` core infrastructure, interpreter modules, and standalone data blobs.
- **Copyright:** Copyright 2004-2018 Dolphin Emulator Project / Duddie & Tratax.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **Ingested Assets:** Includes `dsp_rom.bin` and `dsp_coef.bin` (Version 0.4 free alternative ROMs created by Dolphin contributors). Embedded as clean native C++ resources into `game/res/pokepark2.rc`. Contains zero Nintendo code.
- **Engineering Changes:** 
  - Completely purged the upstream DSP JIT engine; forced exclusive lockstep execution of the interpreter directly on the main CPU thread.
  - Patched signed integer overflows (undefined behavior at `-O2` optimization flags) in `GetMultiplyProduct` inside `DSPInterpreter.cpp`.
  - Bound compilation dependencies through a dedicated local shim layer (`third_party/dolphin_shim/`), preventing external library leakage.

---

### 5. Gekko Floating-Point Estimates and Single-Precision Rounding
- **Repository Files:** `engine/include/wp/cpu.h` (`reciprocal_estimate`, `reciprocal_sqrt_estimate`, `force25`, `madd_single` and their tables).
- **Upstream Origin:** `Source/Core/Common/FloatUtils.cpp` (`ApproximateReciprocal`, `ApproximateReciprocalSquareRoot`, `fres_expected`, `frsqrte_expected`) and `Source/Core/Core/PowerPC/Interpreter/Interpreter_FPUtils.h` (`Force25Bit`, the single-precision branch of `NI_madd_msub`), current master as of 2026-09-29.
- **Copyright:** Copyright 2018 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **Engineering Changes (2026-09-29):** Rewritten as inline functions over `wp::fpr_bits`; FPSCR exception flags and the flush-to-zero option are not modelled; the estimate tables are unchanged.

### 6. EXI Bus, IPL Device and SRAM
- **Repository Files:** `engine/src/core/exi.cpp` | `engine/include/wp/exi.h`.
- **Upstream Origin:** `Source/Core/Core/HW/EXI/EXI_Channel.cpp`, `Source/Core/Core/HW/EXI/EXI_DeviceIPL.cpp` and `Source/Core/Core/HW/Sram.cpp`, current master as of 2026-09-30.
- **Copyright:** Copyright 2008 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **Engineering Changes (2026-09-30):** Rewritten as a single file for 32-bit register access: three channels with immediate and DMA transfers, only the IPL device (SRAM, real-time clock, UART and the Wii RTC flags); no memory cards, BBA or other devices; SRAM is kept in `sram.bin` beside the NAND folder.

### 7. Serial Interface (SI)
- **Repository Files:** `engine/src/input/si.cpp` | `engine/include/wp/si.h`.
- **Upstream Origin:** `Source/Core/Core/HW/SI/SI.cpp`, current master as of 2026-09-30.
- **Copyright:** Copyright 2008 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **Engineering Changes (2026-09-30):** Register layout and status bits kept; transfers complete at once with no device on any port; no GameCube controller, GBA or keyboard devices.

### 8. Hollywood GPIO Registers
- **Repository Files:** `engine/src/core/hollywood.cpp` | `engine/include/wp/hollywood.h`.
- **Upstream Origin:** `Source/Core/Core/HW/WII_IPC.cpp` and `Source/Core/Core/HW/WII_IPC.h` (the GPIO pin layout, the pins the PowerPC may access, the direction register reset value, the disc-slot input and the three constant registers), current master as of 2026-10-06.
- **Copyright:** Copyright 2008 Dolphin Emulator Project.
- **License Compliance:** `SPDX-License-Identifier: GPL-2.0-or-later`.
- **Engineering Changes (2026-10-06):** Rewritten as a small module over three 32-bit registers (`0xCD8000C0` output, `0xCD8000C4` direction, `0xCD8000C8` input) and the constants at `0xCD800180`, `0xCD8001CC` and `0xCD8001D0`; the disc is always inside, there is no eject, sensor bar or video encoder behaviour.

## Vendored Permissive Components

### stb_truetype
- **Repository Files:** `third_party/stb/stb_truetype.h`, unmodified.
- **Usage Area:** text of the F1 options menu, the title bar and the performance overlay (`engine/src/platform/canvas.cpp`).
- **Upstream Origin:** https://github.com/nothings/stb, version 1.26, commit `2c980bb59875b0d32144a71867fbdebb2f77cd20` (retrieved 2026-09-29).
- **Copyright:** Copyright (c) 2017 Sean Barrett.
- **License:** dual licensed, **MIT License** or public domain (Unlicense), at the user's choice; the MIT terms are used here, which are compatible with GPL-3.0-or-later. The license text is at the end of the file.

### uam (deko3d shader compiler)
- **Repository Files:** the tree under `third_party/uam/`; the changes to it are listed in `third_party/uam/PATCHES.md`. `CMakeLists.txt` was rewritten here, and the command line tool and the meson files at the top were left out.
- **Usage Area:** builds shaders on the console in the Switch 1 build with deko3d (`engine/src/gpu/gl_deko.cpp`). Other builds do not contain it.
- **Upstream Origin:** https://github.com/devkitPro/uam, version 1.1.0, commit `5a5afc2`, taken as a library with patches from https://github.com/centollOS/SwitchWakerHD (retrieved 2026-12-26).
- **Copyright:** Copyright (C) 2018-2020 fincs; Mesa: Copyright (C) 1999-2007 Brian Paul and the authors named in each file.
- **License:** **zlib License** for uam's own files and **MIT License** for `mesa-imported/` (both compatible with GPL-3.0-or-later). The texts are in `third_party/uam/LICENSE`.

### Nunito font
- **Repository Files:** `third_party/fonts/nunito/Nunito-ExtraBold.ttf`, `third_party/fonts/nunito/Nunito-Black.ttf`, unmodified, and `third_party/fonts/nunito/OFL.txt`.
- **Usage Area:** text of the F1 options menu, embedded in the executable (`engine/src/platform/embedded_fonts.cpp`).
- **Upstream Origin:** https://github.com/googlefonts/nunito, static instances `fonts/TTF/Nunito-ExtraBold.ttf` and `fonts/TTF/Nunito-Black.ttf` at commit `4be812cf4761b3ddc3b0ae894ef40ea21dcf6ff3`, the last revision that shipped static instances (retrieved 2026-11-11).
- **Copyright:** Copyright 2014 The Nunito Project Authors (Vernon Adams, Cyreal, Jacques Le Bailly).
- **License:** **SIL Open Font License, Version 1.1**; the font may be bundled and embedded with any software, the license text travels with it in `OFL.txt`.

## Externally Linked Libraries (Permissive Licenses)

These dependencies are dynamically linked during runtime or retrieved through automated build scripts; no code is hosted directly inside the repository.

### nod (nodtool)
- **Usage Area:** reads the player's disc image on Android and unpacks it into the app's storage (`android/java/io/github/eliasm4r/wondersbeyondrecomp/SetupActivity.java`); the setup on computers runs the same tool.
- **Version:** 1.4.4, the release binaries `nodtool-linux-aarch64` and `nodtool-linux-x86_64`, downloaded and checked by SHA-256 in `tools/build_apk.py` and packed into the APK as `libnodtool.so`.
- **Upstream Origin:** https://github.com/encounter/nod
- **License:** **MIT License** or **Apache License 2.0**, at the user's choice (compatible with GPL-3.0-or-later).
- **Copyright:** Copyright (c) Luke Street.

### MoltenVK
- **Usage Area:** Vulkan on top of Metal, which draws the better graphics on a Mac; downloaded by the setup (`installer/steps.py`) and placed beside the game.
- **Version:** 1.4.2, the release package `MoltenVK-macos.tar`, checked by SHA-256.
- **Upstream Origin:** https://github.com/KhronosGroup/MoltenVK
- **License:** **Apache License 2.0** (compatible with GPL-3.0-or-later).
- **Copyright:** Copyright (c) The Brenwill Workshop Ltd.

### deko3d
- **Usage Area:** graphics library of the Switch 1 build with deko3d, linked statically (`engine/src/gpu/gl_deko.cpp`). Where its version 0.5.0 mixes up blend factors and lays out some image heights wrongly, the program works around it; the second fault was found by SwitchWakerHD, and `fix_tile_size()` follows `ImageTileSizeFix()` of https://github.com/MintCarasique/libultraship-nx (commit `90af8e5`, **MIT License**, Copyright (c) 2022 kenix3), whose deko3d renderer also was the example for how to use the library.
- **Version:** 0.5.0, from devkitPro's package `deko3d`.
- **Upstream Origin:** https://github.com/devkitPro/deko3d
- **License:** **zlib License** (compatible with GPL-3.0-or-later).
- **Copyright:** Copyright (C) 2018-2020 fincs.

### libnx
- **Usage Area:** system library of the Switch 1 build, linked statically.
- **Upstream Origin:** https://github.com/switchbrew/libnx, from devkitPro's package `libnx`.
- **License:** **ISC License** (compatible with GPL-3.0-or-later).
- **Copyright:** Copyright 2017-2018 libnx Authors.

### libounce
- **Usage Area:** system library of the Switch 2 build, linked statically. It is based on libnx and contains mimalloc.
- **Upstream Origin:** https://github.com/ouncebrew, from its package `libounce`.
- **License:** **ISC License** for libounce and libnx, **MIT License** for mimalloc (all compatible with GPL-3.0-or-later). The texts come with the package, in `libounce/licenses`.
- **Copyright:** Copyright (c) 2026 libounce contributors; Copyright 2017-2018 libnx Authors; mimalloc: Copyright (c) 2018-2025 Microsoft Corporation, Daan Leijen.

### OunceVK
- **Usage Area:** Vulkan driver of the Switch 2 build, linked statically. It is NVK, Mesa's driver for NVIDIA graphics chips, made for the Switch 2.
- **Upstream Origin:** https://github.com/ouncebrew, from its package `ouncevk`; Mesa: https://mesa3d.org.
- **License:** **MIT License** and those of Mesa's parts. The texts come with the package, in `portlibs/switch2/share/licenses/ouncevk`.

### Mesa for the Switch 1
- **Usage Area:** OpenGL driver of the Switch 1 build with `--renderer opengl`, linked statically. The normal build with deko3d does not contain it.
- **Upstream Origin:** devkitPro's packages `switch-mesa` and `switch-libdrm_nouveau`; Mesa: https://mesa3d.org.
- **License:** **MIT License** and those of Mesa's parts.

### SDL3 Development Package
- **Usage Area:** Hardware gamepad mappings (Sticks, gyroscope, accelerometer processing) inside `engine/src/input/gamepad.cpp`; outside Windows also the window, OpenGL context, keyboard, mouse, audio output and PNG loading (`video_sdl.cpp`, `gx_render_gl.cpp`, `audio.cpp`, `custom_textures.cpp`), linked to the SDL3 installed on the system.
- **Version:** 3.4.16 (Retrieved by `tools/fetch_sdl.py` into build tree).
- **License:** **zlib License** (Fully compatible with GPL-3.0-or-later).
- **Copyright:** Copyright (C) 1997-2026 Sam Lantinga.

---

## Ingestion Pipeline Requirements
Before any external file or code snippet is introduced into this repository, the following five criteria must be strictly fulfilled and appended to this registry:

1. **Granular Path Mapping:** Specify the exact files reused, their upstream repository paths, and the precise commit hash or version snapshot.
2. **Copyright Maintenance:** Retain all original author credits and copyright lines entirely untouched within the source file headers.
3. **Licensing Isolation:** Record the exact license governing each specific file.
4. **Dependency Auditing:** Perform a deep-dependency check ensuring zero licensing incompatibilities exist with GPL-3.0-or-later.
5. **Structural Isolation:** Place all ingested code within dedicated directories, keeping them architecturally apart from the core project code.

> [!IMPORTANT]
> If a file's provenance, author origin, or license conditions are ambiguous or unverified, **the code must not be copied**.

---

## Prohibited Material
The following materials are strictly prohibited from entering this repository under any circumstances:
- Code originating from `InputEvelution/wp` without signed, verifiable owner authorization.
- Development leaks, proprietary platform SDK components, or unverified source code.
- Original PokePark 2 game resources (`main.dol`, `.rel` modules, ISO dumps, textures, models, audio).

*Note: The local paths `game/disc/`, `game/extracted/`, and `reference/` must remain permanently enforced in `.gitignore` [3].*
