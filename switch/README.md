# Switch port diagnostics

The Switch 1 build is now called **PokePark 2 Switch**: `pokeparks1-<version>-<eur or usa>-deko3d.nro`. Names, versions and tags are explained in
[`README-Switch2.md`](README-Switch2.md#versions). The file and folder names further down are those of the time.

`pokeparks1-0.1-prerelease.nro` (25 December 2026) has everything shared that was added for `play3` to `play10`, among it faster
loading. It has not run on a console. The current build is **1.1**: the source now builds the European and the American version of the
game ([`docs/AMERICAN-VERSION.md`](../docs/AMERICAN-VERSION.md)). The European one draws and plays as 1.0, which is
[0.8-prerelease](#08-prerelease-the-drawing-thread) with a new number.

For the separate experimental Switch 2 build, see
[`README-Switch2.md`](README-Switch2.md).

## 0.8-prerelease: the drawing thread

`pokeparks1-0.8-prerelease-deko3d.nro`, deko3d only. The aim is a steady 60 fps at the console's normal clocks, and no more short hitches. It ran
on a console for 15 minutes without a crash, see [below](#measured-with-08-on-the-console), with a faster processor. According to the user it
also runs at 60 fps at the console's normal clocks; there is no log of that run.

### What 0.7 showed on the console

Five minutes in handheld mode with a save loaded, no crash. The general shader, which stopped the graphics chip before 0.6, drew over 500
batches. After a minute something outside the game raised the processor from 1020 to 1581 MHz and, 14 seconds later, the graphics chip from 460.8
to 768 MHz.

| Fd0102 | Lowest | Average |
| --- | --- | --- |
| 0.4 (OpenGL), normal clocks | 12.0 | 33.1 |
| 0.7, normal clocks, 25 s | 49.9 | 56.5 |
| 0.7, faster processor, 14 s | 58.9 | 59.8 |
| 0.7, both faster, 195 s | 18.4 | 59.4 |

* At normal clocks the drawing thread was the limit, with 14 to 16 ms per picture. The game thread was busy for 75% of the time.
* About ten times, two pictures in a row took 40 to 70 ms. The drawing thread then unpacked up to 220 known model parts again.
* One stretch of 1.4 seconds ran at 15 fps with both threads mostly idle. That is the order in which two of the game's alarms arrive, see "Frame
  pacing" in `docs/NOTES.md`. It is left as it is for now, on both consoles.

### What is new

* **No unpacking for a color nobody sees.** A model part is kept in video memory as long as nothing it is made from changes. The registers of the
  second color channel counted as such, although hardly any model shows that channel: when another model left a new color there, nearly
  everything in the picture was unpacked again. Now only the channels count that the pixels read. The `models` lines of the log now give the
  reasons.
* **Up to four versions of a part.** When the game goes back to an earlier look, that version is still there.
* **Unpacking in columns** (`vertex_columns.h`). Where a value comes from and how it is stored is decided once for a draw and no longer for every
  vertex. 68 to 168 instructions per vertex instead of 533 to 549.
* **Fewer submissions.** Handing one over costs the processor about 0.04 ms, and 0.7 made 17 for a picture in Fd0102. After the first small one,
  192 draws go together instead of 48.
* Display lists remember which kept part they belong to, constants are compared four at a time, and matrices are copied once.
* **The counts of how often code runs are used for the first time.** The files the console writes lack two numbers, and without them the
  compiler ignores all counts and does not say so. So `switch/training.bin` did nothing in 0.4 to 0.7; what helped there were other
  optimizations that the same option switches on. `tools/training.py` now adds the numbers, new counts cause a new build of what uses them, and
  the drawing thread's code is counted too.

### Measured with 0.8 on the console

27 December 2026, 905 s in handheld mode. Something outside the game kept the processor at 1581 instead of 1020 MHz from the first second to the
last. The graphics chip ran at the 460.8 MHz the game asks for, the memory at 1331 MHz.

| | Seconds | Average | At least 59 fps | Drawing thread | Game thread |
| --- | --- | --- | --- | --- | --- |
| Fd0101 | 635 | 59.0 | 587 s | 42% | 71% |
| Fd0102 | 125 | 59.5 | 121 s | 39% | 69% |
| Fd0601 | 116 | 59.1 | 111 s | 33% | 54% |

* The hitches of 0.7 are gone: only 21 model parts in 15 minutes were unpacked again for another look. In 0.7 it was up to 220 at a time, about
  ten times in five minutes. So the hidden color was the reason on the console too.
* The drawing thread needs 31 instead of 45 microseconds for a draw batch in Fd0102 at the same clocks (0.7: 12 s, 0.8: 123 s).
* 5.0 submissions for a picture on average instead of 13.7.
* Four moments of 1.4 s at 15 fps (201, 399, 483 and 657 s), see "Frame pacing" in `docs/NOTES.md`.
* 101 shaders were built during play, which causes most of the single slow pictures that are left. The worst was 0.85 s on entering Fd0601.
* The graphics chip needs 12.1 ms for a picture (median), about 13.5 ms in Fd0601.
* A menu in Fd0601 with about 470 batches, open for 8 s: 59.9 fps. The pause menu in Fd0101 was not opened.

There is no log of normal clocks or of the pause menu in Fd0101.

### What was measured without a console

| | 0.7 | 0.8 |
| --- | --- | --- |
| Drawing thread in the emulator, share of the time | 24.9% | 19.2% |
| Game thread in the emulator, share of the time | 69% | 65% |
| Submissions for a picture in the emulator (first cave) | 6 | 3 |
| The game's own code, one recorded picture, on a model of the console's processor | 1.57 ms | 1.45 ms |

The emulator stops at 60 fps: 59.8 on average, 57.2 at the lowest.

### What was tested without a console

* 200,000 random vertex formats unpacked in columns and value by value, on a PC and with the code for the console: no difference
  (`tests/vertex_columns_test.cpp`).
* `WP_CHECK_KEPT=1`: 237,322 times a kept part was unpacked again and compared, no difference.
* The game's code against 0.6, as for 0.7: the same 27,547 of 28,031 recorded calls end the same, and in 220,000 made-up calls the same nine
  functions differ with the same values as when built like 0.7.
* The Switch 2 has the same shared changes in [its own 0.8](README-Switch2.md#08-prerelease).

## 0.7-prerelease: the game's own code, translated anew

`pokeparks1-0.7-prerelease-deko3d.nro`, deko3d only. The aim was 45 fps everywhere. What it did on the console is under
[0.8](#what-07-showed-on-the-console).

### What is new

The game thread is the limit in the open world, and most of its time is the game's own code, spread over hundreds of functions. So this
version changes how all of them are translated (`recompiler/lift.py`, `-DWP_LIFT=OFF` for the old way).

* **Real functions.** 17,781 of 18,352 functions take their arguments as parameters, return their result, and keep the Wii's registers in the
  processor's registers. Saving and restoring them on the Wii's stack is gone. Functions with hooks, variable arguments or their own idea of
  the calling rules stay as they were.
* **Memory.** The address of the game's memory stays in one register (x28) for as long as the game's thread runs, and an object's address is
  worked out once for all its fields. Fixed addresses need no check. `poll_interrupts` stops with a message if that register was changed.
* **Floating point.** Values are turned from the Wii's byte order in the floating point registers, copies are not converted at all, and packed
  small numbers (animations) have code of their own.
* 2,017 of 6,936 looks for interrupts are gone: loops that end by themselves and call nothing do not need them.
* The native matrix functions are called directly from 466 places.
* The sound queue uses its memory again.
* The counts for the arrangement of the code (`switch/training.bin`) are new.

### What was measured without a console

| Per picture | 0.6 | 0.7 |
| --- | --- | --- |
| Instructions of the game's own code, one recorded picture (Fd0101 is heavier) | 4.05 million | 1.93 million |
| The same, time on a model of the console's processor | 3.7 ms | 1.6 ms |

In the emulator the game thread works 7.2 ms per picture instead of 10.1 ms in 0.5, on a PC. Run in handheld mode for three minutes: 59.8 fps
on average, 56.8 at the lowest.

**Whether that makes 45 fps can only be seen on the console.** The estimate: the game always runs 60 steps a second, and only drawing grows with
the frame rate. In Fd0101 the game thread of 0.4 (OpenGL) needed about 11.7 ms for a step and 9.3 ms for a picture. For 45 fps it has to become
at least 11% faster, better 20%, and for 60 fps at least 21%, better 29%. In the emulator the whole thread needs 28% less than in 0.5.

### What was tested without a console

* The console's own code of 0.6 and 0.7 side by side in a processor emulator, with 28,031 recorded calls of 2,463 functions. 27,547 end with the
  same memory, results and graphics commands, 472 stop at the same place in both because the check has no console around it. Twelve calls of one
  function (`802f0110`) differ, only in registers the old code left on a second Wii stack.
* 220,000 calls with made-up values, for nearly every function: 14 functions differ, none by a mistake of the translation. Eight pass on a "not a
  number" with other bits. Three read something nobody set (`801ae3a0`, `802f34f0`, and `802f3780`, which calls it), two return what
  their last call left in the register and set no result of their own (`802b54c0`, `8038c960`), and one belongs to the Wii's debugger
  (`80411dfc`).
* A build on the way to this one crashed after 15 seconds without a picture, because the thread that reports this does not have the register with
  the memory's address. Only the translated code uses the register now, and the report appears in the emulator without a crash.
* The picture in the emulator is the one of 0.6. Only the way from the start into the first cave was played.

A thread that loses its host stack can no longer continue from the Wii's; it stops with a message instead. That was never seen in a log.

## 0.6-prerelease: the cause of the deko3d crash

`pokeparks1-0.6-prerelease-deko3d.nro`, deko3d only. The repair was confirmed on a console with 0.7.

### What 0.5 showed on the console

It stopped while a save loaded, like 0.4: `kind 31, address 0x0608bff000 is not there, reading`. So the early depth rejection and the
caches, the suspects of 0.5, were not the cause.

### The cause

While a shader is still being built, its batches are drawn with one general shader. It learns from a constant (`run_row`) where its values
stand in a list. The renderer names the program such constants are for with `ActiveShaderProgram`, and that function was empty in
`gl_deko.cpp` since 0.2. The constant never arrived, the shader read far outside the list, and the graphics chip stopped. The menus and the
first cave have all their shaders from the start, which is why only a loaded save showed it.

`gl_deko.cpp` now remembers the program and sets the constants there.

### What was tested without a console

The emulator, handheld, with `WP_GENERIC_SHADER=1`, which draws everything with the general shader: a black scene in 0.5, the right picture
in 0.6. A normal run of three minutes looks like 0.5 and is as fast. The emulator ignores wrong addresses, so only a console can show that
the crash is gone.

## 0.5-prerelease: the deko3d crash

`pokeparks1-0.5-prerelease-deko3d.nro`, deko3d only. The console showed that it does not repair the crash, see 0.6.

### What 0.4 showed on the console

* OpenGL: five minutes without a crash. In the first area (Fd0101) 28.3 fps instead of the 21.6 of 0.3, and the game thread needs 34.1 ms per
  picture instead of 43.8.
* deko3d: the menus ran at 60 fps, then it stopped 1.2 s after a save began to load: `kind 31, address 0x0608c0f000 is not there, reading`.

### What is new

The cause is not proven. These are the likely ones, all in `gl_deko.cpp`:

* The graphics chip's early depth rejection (zcull) is off again. `WP_DEKO_ZCULL=1` in `environment.txt` turns it on.
* The chip's caches are cleared at the start of every submission, because the processor writes shaders, descriptions and data past them.
* Memory of dropped pictures is kept for reuse, up to 32 MB, instead of being given back at once.
* If it still happens, the log says which memory the address belonged to and what lies next to it.

### What was tested without a console

Five minutes and three minutes in the emulator, from the menus into the first cave, without a crash. The emulator did not show the crash of 0.4 either,
and these runs loaded no save and used no shaders of an earlier session.

## 0.4-prerelease: the game's own code

`pokeparks1-0.4-prerelease-deko3d.nro` and `pokeparks1-0.4-prerelease-opengl.nro`. What they did on
the console is under [0.5](#what-04-showed-on-the-console). The deko3d build is the one to work on for 60 fps.

### What 0.3 showed on the console

Both ran for almost ten minutes without a crash, handheld, 1020 MHz, mostly in the open world. The ways walked were not the same.

| | OpenGL | deko3d |
| --- | --- | --- |
| Median | 22 fps | 27 fps |
| Seconds at 45 fps or more | 18% | 30% |
| Seconds below 30 fps | 70% | 55% |
| Drawing thread per picture, below 26 fps | 22.6 ms | 14.6 ms |
| Game thread per picture, below 26 fps | 48.7 ms | 46.0 ms |
| Graphics chip per picture, 35 to 50 fps | 12.3 ms | 15.3 ms |

* The game thread is full, with the same functions at the top in both. Its time is spread over 361 pages of 4 KB of translated code.
* Even without that, OpenGL's drawing thread would need too long for 60 fps.
* The times of the graphics chip are only comparable at the same speed: in slow pictures it also waits for commands, and that is counted.
  deko3d needs more of it than OpenGL for the same pictures.

### What is new

* **The game's code is arranged by use**, which had no effect before 0.8 (`WP_TRAINING`, `tools/training.py`, `switch/training.bin`). A build that counts every branch ran
  for five minutes in the emulator, through the intro into the first cave, and the compiler puts together what runs and moves away what does
  not. The functions it saw take 90% of the time the game's own code needs in the slow stretches of the open world (recordings of 0.3). A
  function that has changed since is compiled without the counts, and `-DWP_TRAINING=OFF` leaves them out altogether.
* Calls through pointers that nearly always reach the same function compare the pointer and call it directly
  (`game/analysis/direct_calls.csv`, from the recordings of 0.3). For the others the table is an eighth of its size.
* The save and restore helpers of the game's compiler handle two registers at a time.
* Graphics commands go to their buffer in the translated code itself, not through a call for every value (`wp/memory.h`, `gx.cpp`).
* Mixer and reverb work on several values at once, with the same result to the bit (`hle_audio.cpp`, `game/reverb.cpp`).
* Asking the time and looking for finished work cost less, and an interrupt keeps 1.3 KB of registers instead of 4.8 KB.
* deko3d: the graphics chip's early depth rejection (zcull) is on. `WP_DEKO_ZCULL=0` in `environment.txt` turns it off. (Off again in 0.5.)

To count again: build with `-DWP_TRAINING=collect` and a profile name, play, and run
`python3 tools/training.py pack logs/training-<name>.bin <build folder>`; `tools/carry_version.py ... counts` then makes
`switch/training-usa.bin` from it. The program writes the counts every 20 seconds.

### Still open

* In the emulator, 0.3 stopped a few times while it loaded the area after the intro (`ARCInitHandle: bad archive format`, or without a message):
  the game looks for a file in an archive that is not complete or damaged. Never seen on a console. Slow reads alone do not cause it (eight runs on
  a PC with reads delayed by up to 250 ms). `WP_DUMP_HANG=sdmc:/switch/WBrecomp/hang.bin` keeps the game's memory when it happens.

## 0.3-prerelease: less work for the processor

Again two files, `pokeparks1-0.3-prerelease-opengl.nro` and `pokeparks1-0.3-prerelease-deko3d.nro`.

### What 0.2 showed on the console

* OpenGL: 60 fps in the menus, 33 to 37 fps in Fd0601. The thread that draws needed about 26 ms for a picture there, the graphics chip about
  14 ms. At 60 fps a picture may take 16.7 ms. So the processor was the limit, and a lower resolution would not have helped.
* The picture is drawn at 1x, which is the Wii's own 640x456.
* deko3d: crashed at launch. The renderer sent a command by hand (method `0x142C`) that the Switch's graphics chip does not have. It is gone.
  Of 14 million recorded commands, every other one is known to deko3d or to NVIDIA's published list.

### What is new in both

* **Memory is no longer compared for every picture** (`wp/written.h`, `game/cache.cpp`). The Wii's graphics chip reads past the processor's
  cache, so the game has to announce what it has written. Models and textures nobody announced a change for are taken as they are. Each is still
  read once in 32 pictures, and one that turns out to change unannounced is compared every time from then on.
* Unchanged display lists are drawn in one step instead of being taken apart again (`draw_shape` in `gx.cpp`).
* Writing a value to a graphics register that is there already no longer counts as a change.
* OpenGL makes missing shaders at once, for up to half a second per picture, instead of one in two pictures. An area can stop for a moment when
  it is seen for the first time, and then runs normally instead of being slow for minutes.
* The game looks for finished work of the other threads every 50 microseconds instead of every few.
* If the graphics chip stops, the deko3d build writes the reason to the log.
* **A freeze is repaired** that 0.2 and all earlier builds can have as well. The game marks the end of every picture for the graphics chip and
  keeps a list of the marks on the way, with room for two. When one arrived while the game was still busy with the one before, this program lost
  it; after another delay the list ran over, and the game wrote over its own memory. Marks are no longer lost (`gx.cpp`), and the game waits
  when the list is full (`game/draw_sync.cpp`). Traced from a freeze in the emulator, and repeated on a PC with delays made on purpose: two of three runs
  overflowed before, none of six after.

The Switch 2 keeps its old behaviour for the first and the fifth point.

### Switches for a comparison

In `switch/WBrecomp/environment.txt`, one per line, only for builds with diagnostics:

| | |
| --- | --- |
| `WP_WATCH_WRITES=0` | compares all memory for every picture, as 0.2 did; `2` compares it too and reports what was missed |
| `WP_READ_LISTS=1` | takes every display list apart, as 0.2 did |
| `WP_POLL_OFTEN=1` | looks for finished work as often as 0.2 did |
| `WP_GENERIC_SHADER=1` | the general shaders |

## 0.2-prerelease: towards 60 fps

Two test builds of the same source, both with measuring. What is below was counted or compared on a PC before they ran on a console.

| File | Draws with |
| --- | --- |
| `pokeparks1-0.2-prerelease-opengl.nro` | OpenGL (Mesa), as before |
| `pokeparks1-0.2-prerelease-deko3d.nro` | deko3d, devkitPro's own graphics library, which asks less of the processor |

Both can lie next to each other in `switch/WBrecomp` and use the same saves and settings.

### What is new in both

* **Shaders for exactly one material** (`fast_source.cpp`). The old ones calculated as the Wii does, in whole numbers and with
  every rounding step. The new ones calculate with fractions, round only where the Wii's rounding decides something, and leave out
  everything a material does not use. Vertices got the same: one shader for each kind of vertex instead of one for all.
  Instructions counted with the console's shader compiler, on the PC:

  | | before | now |
  | --- | --- | --- |
  | 73 pixel shaders of the game, together | 16,395 | 3,428 |
  | vertex shader | 9,775 | 34 to 580 |

  Colours can differ by 1 of 255, rarely by up to 5. On the PC, 65.8 million changed pixels were drawn with both: 77% were identical
  and about 99% at most 1 apart.
* Plain copies of the picture, and the last step to the screen, no longer go through the shader for filters and colour settings.
* 60 pictures per second instead of 30 (`video.fps`, changed once at the first start; later changes stay).
* From the Switch 2: compiler settings, a shorter waiting loop, smoother loading.
* 153 materials and kinds of vertices are known from the start (`switch/shader_keys.bin`), so their shaders are made at launch and not in
  the first scene that needs them. New ones are added to `game/programs_gl.bin` or `game/programs_deko.bin`.

### How the deko3d build works

`gl_deko.cpp` stands in for OpenGL: it has the about 90 functions that `gx_render_gl.cpp` calls, made for this one renderer. So both builds share
the whole renderer, and a difference between them comes from the layer below it.

* Shaders are built by `uam` (`third_party/uam`) on a thread of its own, while the general shader draws. The results are kept in
  `game/shaders_deko.bin`. 130 are in the program already (`switch/deko_shaders.bin`). After a change to the generator or to `uam`,
  run a build once, copy the file from the SD card over that one, and raise the number in `kShaderFile` if old files must not be used any more.
* deko3d 0.5.0 uses the colour's factor for alpha when blending; the values are sent past it.
* `-DWP_DEKO_CHECKS=ON` links the library that checks every call and writes mistakes to the log.
* The graphics chip's early depth rejection (zcull) is off, as in the deko3d port this was learned from. It was on in 0.4 only.

### Measuring

Build with `-DWP_SWITCH_RENDERER=opengl` or `deko3d` and `-DWP_SWITCH_DIAGNOSTICS=ON -DWP_SWITCH_PERF_DIAGNOSTICS=ON -DWP_SWITCH_PROFILE_NAME=0.2-opengl`
(or `0.2-deko3d`). The logs are `logs/pokepark2-0.2-opengl.log` and `logs/pokepark2-0.2-deko3d.log`, each with a `samples-` file.

Lines `NAME=value` in `switch/WBrecomp/environment.txt` set the switches that are environment variables on a PC, for example `WP_GENERIC_SHADER=1`
for the general shaders. The file is only read by builds with diagnostics.

### What was tested without a console

* On a PC, old and new shaders side by side with the game's own scenes (above).
* The deko3d NRO in the emulator Ryubing 1.4.0, from the start through the title, the menus and the intro into the cave Fd0801. Every
  shader was built, nothing was drawn with the general one, and deko3d's checking library had no complaint up to the intro. Its pictures
  were compared with those of the PC version where both stood at the same moment: the menus were the same to within 1 of 255 in every
  pixel, and in the cave 98 to 99% of the pixels were at most 1 apart; the rest are figures that had moved.
* The OpenGL NRO on the same way. The emulator hands back only the left quarter of a picture that this driver reads back; that quarter was
  99.95% within 1 of 255 of the PC version at the one moment in the cave that matched, and a throwaway build that reads back differently
  showed complete and correct pictures up to the intro.
* An emulator says nothing about speed, and it hides mistakes that only the real graphics chip punishes, such as caches that are not
  emptied.

## Experimental game boot build

`build/dist/WondersBeyondRecomp-Switch-boot.nro` is an experimental,
**untested** boot build. It uses the existing OpenGL ES renderer through
libnx/EGL. Controller input, audio output, cloud sync and Discord integration
are disabled. It is not a playable release.

On the Switch SD card, arrange the NRO and your own extracted game files as:

```text
sdmc:/switch/WBrecomp/
  WondersBeyondRecomp-Switch-boot.nro
  game/extracted/
    sys/main.dol
    sys/boot.bin
    sys/bi2.bin
    sys/fst.bin
    files/...
```

The extracted game folder already exists at `game/extracted` in this
workspace. Copy it as a directory, retaining all subdirectories; do not
distribute the game data or the resulting game-derived executable.
Launch the NRO through the Homebrew Menu with full application memory
available. Applet-mode memory is unlikely to be sufficient: the engine
allocates around 320 MiB for guest memory in addition to its stacks and GPU
resources.

The first run creates writable settings, virtual NAND, and logs inside
`sdmc:/switch/WBrecomp`. If it does not boot, collect
`sdmc:/switch/WBrecomp/logs/pokepark2.log` if present. A crash before logging
starts may not produce a log. Avoid replacing existing saves when setting up
the test.

Build on the Linux filesystem (the VirtualBox shared folder does not support
all required filesystem operations):

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITA64="$DEVKITPRO/devkitA64"
cmake -S . -B /home/opencode/WBrecomp-switch-build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DWP_CODE_OPT=-O1
cmake --build /home/opencode/WBrecomp-switch-build --target pokepark2_nro --parallel 3
```

The generated NRO is at
`/home/opencode/WBrecomp-switch-build/WondersBeyondRecomp.nro`.
The copy in `build/dist` is updated manually, not by that build command.

## Switch 1 crash diagnostic

The current boot-diagnostic build is
`build/dist/WondersBeyondRecomp-Switch-diagnostic-v6.nro`. Place it alongside the
boot NRO in `sdmc:/switch/WBrecomp/` and use the same `game/extracted` layout
above. It reached the title screen on Switch 1 hardware, but has no working
controls or sound.
Keep existing virtual NAND and settings backed up before testing.

The first diagnostic's crash dump showed a fault at `wp::FastClock::now()` on
the ARM virtual-counter read before normal boot logging began. Version 2 uses
the libnx physical system counter instead. Its binary was inspected to confirm
that this function now reads `cntpct_el0`. The original diagnostic NRO and ELF
are retained for its logs. The v2 hardware test progressed into `main` and terminated between log setup
and game-thread startup. The old CPU exception dump was unchanged, so it is
not evidence of the v2 failure. Version 3 adds milestones around logger
creation and records the exception directly without re-entering the logger.
The v3 hardware log reported `system_error`, generic code 88, at logger thread
startup. The exact v3 binary's `pthread_detach` returns ENOSYS: it has no
libnx detach hook. The v4 hardware test got past thread detach and ran game
logic into the title scene, but the user reported a black screen. The v5
hardware log confirmed EGL dimensions of 0x0, native dimensions of 1280x720,
successful fallback and a successful swap. The user still saw a black screen,
so that was not the only problem. Version 6 briefly presents a solid magenta
test screen, then takes occasional sparse GPU readbacks of the guest EFB,
copied frame and window backbuffer. Readbacks synchronize the GPU and consume GL errors, so timings are
not representative; nine sampled points cannot prove a whole image is black.
Memory figures distinguish process usage from allocator statistics; neither
allocator `free` nor process used alone describes the entire available heap.

The hook queues detached pthreads for one process-lifetime reaper, which joins
finished threads and releases their stacks. It relies on the installed
libnx/newlib ABI in which `pthread_t` points to a structure beginning with
`Thread`. The Switch 2 build uses it too. A host model tested with ASan/UBSan
checks that finished workers are reaped even when another worker is still
running. It does not validate Horizon behavior or complete shutdown. For tests,
close the software through HOME before relaunching instead of chainloading
another program while workers might still be alive.

Related projects report the same issue:
[libnx](https://github.com/switchbrew/libnx/blob/master/nx/source/runtime/newlib.c)
leaves the hook unsupported;
[SwitchWakerHD](https://github.com/centollOS/SwitchWakerHD/blob/main/docs/switch-port.md)
uses a no-op hook, and
[NFSMW NX](https://github.com/StevensND/nfsmw-nx/blob/main/docs/porting-another-game.md)
keeps threads rather than detaching them.
[rpynx hardware reports](https://github.com/nixentric/rpynx/blob/main/tests/hardware/results/2026-10-19-run9.md)
describe mapped-stack problems after uncollected threads and testing a cleanup
approach. These reports are guidance, not proof that this adapter works here.

It appends boot milestones and process memory figures to
`sdmc:/switch/WBrecomp-boot-diagnostic.log` and attempts to append CPU exception
registers or a C/C++ signal number to
`sdmc:/switch/WBrecomp-crash-diagnostic.log`. The diagnostic also writes C++
termination details to that crash file rather than using the normal boot-log
lock. The normal engine log, if
initialized, is `sdmc:/switch/WBrecomp/logs/pokepark2.log`. The two diagnostic
files are appended across runs, so include the latest run's entries when
reporting a failure. The exception dump is best effort: a failure before `main`, a
filesystem failure or a crash while I/O is locked can prevent a report.

The matching debug ELF for version 6 is
`build/dist/WondersBeyondRecomp-Switch-diagnostic-v6.elf`; it stays on the
computer and is **not** needed on the SD card. Preserve it with the NRO because
the crash offsets are meaningful only for this exact build.

## Switch 1 shader A/B experiment

The separately built `build/dist/WondersBeyondRecomp-Switch-shader-warm.nro`
and `WondersBeyondRecomp-Switch-shader-generic.nro` reached the title sequence
in Switch 1 tests. Their matching `.elf` files are for crash analysis and
stay on the computer. The warm build uses the existing variant warm-up and
an isolated `game/programs_gl_shader_experiment.bin` cache. The generic build
skips variant creation and uses the existing generic TEV shaders. Both retain
v6's magenta probe and GPU readbacks. Neither enables controls or audio.

1. Back up `sdmc:/switch/WBrecomp/game/programs_gl.bin`, settings, saves and
   the previous `logs/pokepark2.log`. Copy both test NROs into
   `sdmc:/switch/WBrecomp/`; use the same existing game files and full
   application memory as v6.
2. For the warm test, make a **copy** of
   `sdmc:/switch/WBrecomp/game/programs_gl.bin` named
   `sdmc:/switch/WBrecomp/game/programs_gl_shader_experiment.bin`. If the
   original is absent, note that: the warm test will start with an empty cache
   and is not a comparison of the previously observed 12-variant warm-up.
   Do not move or delete the original.
3. Launch the warm build and note the time from launch to the title screen,
   visible glitches, and clock/handheld-or-docked settings. Let the title and
   attract sequence run for about three minutes. Close through HOME.
4. **Copy/rename `logs/pokepark2.log` immediately** as a warm-run log before
   launching the generic build: the engine truncates it at the next launch.
   Run the generic build under the same conditions for the same duration,
   noting the same observations; save its log separately too.
5. For repeat warm runs, restore the same initial experiment cache copy first,
   since the warm build may append newly encountered variants. Record test
   order and console conditions; caches inside the driver, background activity
   and temperature may also affect results. Send both logs and any title-screen
   photos. The boot/crash diagnostic logs are appended and can also help if a
   run fails.

Log lines beginning `shader experiment:` identify the mode, program-binary
entry points and format count, shader API call durations, and guest framebuffer
copy intervals. The prime measurement is a zero-scissor draw **submission**, not
GPU completion; compilation and link calls can be asynchronous. Copy intervals
are not displayed-frame times, and logging/readbacks change timing. A difference
is evidence for further investigation, not a standalone FPS benchmark.

To reproduce either build, configure the diagnostic build below with
`-DWP_SWITCH_SHADER_EXPERIMENT=WARM` or `GENERIC`, build, and save the NRO and
ELF before switching modes. Set the option back to `OFF` for normal builds.

## Switch 1 performance profile A/B

`build/dist/WondersBeyondRecomp-Switch-profile-no-probes.nro` and
`WondersBeyondRecomp-Switch-profile-probes.nro` are hardware-untested
diagnostics. Both use the generic shader path, retain crash diagnostics,
and instrument the same timing paths. The probes build additionally retains
v6's two-second magenta screen and sparse synchronous readbacks; the no-probes
build omits those probes, not the game's normal rendering or writebacks.
Matching ELF files are for crash analysis and stay on the computer.

Copy both NROs to `sdmc:/switch/WBrecomp/`, use full application memory,
and run each for roughly three minutes under the same clocks and
handheld/docked conditions. Back up settings, saves and existing logs first.
After each run, exit through HOME and immediately copy/rename
`logs/pokepark2.log` before launching the next NRO: it is truncated at launch.
Record which log belongs to which build and note screen appearance, clock
settings and any obvious stalls. Neither build has controls or sound.

The `threads` and `frame` lines use Horizon's per-thread tick query, if
available; failures explicitly say the CPU times are unavailable. The
`profile` lines aggregate CPU-side wall time and counts for frame fences,
mapped-buffer fences, writeback-fence calls and presentation swaps. These
durations do not directly measure GPU execution time and need not be additive.
The first timing window can span initialization, and reports occur only when a
visible guest copy is processed. Swap counts are calls, not proven unique
displayed frames. GPU readbacks, logging and measurement overhead affect the
comparison; compare matching scenes after startup rather than only timestamps.

Reproduce by adding `-DWP_SWITCH_SHADER_EXPERIMENT=GENERIC
-DWP_SWITCH_PERF_DIAGNOSTICS=ON` to the diagnostic configure command below.
Build once with `-DWP_SWITCH_PERF_PROBES=OFF`, save the NRO and ELF, then build
again with `-DWP_SWITCH_PERF_PROBES=ON`. Turn both performance options and the
shader experiment back off for normal diagnostic builds.

Hardware result: both builds ran the title movie at about 7.3 guest frames a
second, so the visual probes do not matter. The game thread used about 88% of a
core, the graphics thread about 7%, and frame, ring and writeback fences almost
nothing. The whole window after the title is the Mobiclip movie
`DmCh0000_01.mo`, decoded by the translated game code; it should run at 30 fps.
It says little about 3D scenes.

## Switch 1 sampling profile

`build/dist/WondersBeyondRecomp-Switch-sampler-o1.nro` and `-o2.nro` differ
only in the optimization of the translated game code (`WP_CODE_OPT`). Both are
hardware-untested. A third thread briefly pauses the game and graphics threads
about every 4 ms and records their call stacks, and the system CPU boost
(`appletSetCpuBoostMode`) switches off and on every 30 seconds. Boost also
lowers the GPU clock to its minimum. Sampling adds overhead; compare the two
builds with each other, not with earlier logs.

Each build writes its own `logs/pokepark2-o1.log` / `-o2.log` and
`logs/samples-o1.bin` / `-o2.bin`, so nothing needs renaming between runs. Read
the samples with the matching ELF:

```sh
python3 tools/switch_profile.py samples-o1.bin build/dist/WondersBeyondRecomp-Switch-sampler-o1.elf
```

To reproduce, add `-DWP_SWITCH_SHADER_EXPERIMENT=GENERIC
-DWP_SWITCH_PERF_DIAGNOSTICS=ON -DWP_SWITCH_PROFILE_NAME=o1 -DWP_CODE_OPT=-O1`
(or `o2` and `-O2`) to the configure command below.
and `-DWP_SWITCH_PROFILE_BOOST=ON`, which is now off by default.

Hardware result: the GPU is the limit. The graphics thread spent 82% of its time
in `nvFenceWait`, waiting for the GPU to finish an earlier image. CPU boost raised
the CPU from 1026 to 1789 MHz and the rate still fell from about 8 to 2.2 fps,
because boost lowers the GPU clock. Do not use boost while drawing.

## Switch 1 straight-line shaders

`src/gpu/tev_source.cpp` writes each TEV variant as straight-line code. The
older variants kept the loop over the stages, so they were no faster than the
generic shader. Fragment code size from `uam`, which shares the driver's
compiler: generic 2520 instructions, older variants 2232, straight-line 114 (one
stage) to 258 (four stages) without fog, dither or alpha test. In software GLES,
2000 random configurations matched the generic shader exactly with nearest
filtering; with mipmaps about 2% differed, from the choice of mip level.

The Switch build also stops redrawing an unchanged picture at every retrace.

`build/dist/WondersBeyondRecomp-Switch-straight-shaders.nro` has both changes,
`-O2` game code, sampling and GPU timers, and no boost. It is hardware-untested.
It writes `logs/pokepark2-straight.log` and `logs/samples-straight.bin`. Lines
starting `GPU window=` split GPU time into draws, copies and presents. Configure
it with `-DWP_SWITCH_PERF_DIAGNOSTICS=ON -DWP_SWITCH_PROFILE_NAME=straight
-DWP_CODE_OPT=-O2`.


```sh
cmake -S . -B /home/opencode/WBrecomp-switch-diag-build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG -g1 -fno-omit-frame-pointer" \
  -DWP_CODE_OPT=-O1 -DWP_SWITCH_DIAGNOSTICS=ON
cmake --build /home/opencode/WBrecomp-switch-diag-build --target pokepark2_nro --parallel 3
```

## Standalone diagnostics

## Fiber test

This is a standalone libnx homebrew test of the existing ARM64 guest-thread
fiber switch, linked directly from the engine.
It switches between the main thread and a child fiber twice, checking the
active fiber, control flow and a value on the child stack.

With devkitPro's Switch development tools installed:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITA64="$DEVKITPRO/devkitA64"
make -C switch
```

Copy `switch/fiber-test.nro` to a homebrew-enabled Switch and launch it from
the Homebrew Menu. It should display `PASS`; press + to exit. The user reported
`PASS` on hardware; the particular hardware and system configuration were not
specified.

## Graphics test

`make -C switch graphics-test.nro` builds a separate Mesa/EGL OpenGL ES
diagnostic. Launch `switch/graphics-test.nro` from the Homebrew Menu.

The test creates an ES context, checks the function names used by the engine,
tests an RGBA8/depth32F framebuffer with a pixel readback, and compiles/links
the actual upstream TEV and present shaders using the engine's ES 3.2 shader
conversion. The function lists and shader sources are extracted from the current
`gx_render_gl.cpp` when the diagnostic builds. Optional accelerated run-path
functions are reported but are not required for the overall result. It also
tests releasing the EGL context, using it on a worker thread, and transferring
it back to the main thread.

It displays green for success or red for a failed check for about two seconds,
then shows the report in the console. Press + to exit. The detailed results,
including shader errors, are saved to `sdmc:/switch/WBrecomp-graphics-test.txt`
if the SD card is writable. If initialization fails before drawing, the
console report should still appear.

This checks the GPU and shader foundations only. It uses EGL directly, not the
game's SDL3 windowing path, and does not test actual game rendering,
performance, lifecycle changes, or every shader variant. A cross-build does
not establish that the diagnostic works on hardware.

The user reported `PASS` on the original diagnostic: ES 3.2, all 72 required
and nine optional function addresses, the framebuffer, and the three tested
game shaders passed. Since that test, the diagnostic was changed to use the
shared `engine/src/platform/switch_egl_window.cpp` helper and to test
cross-thread context transfer. The revised diagnostic has not yet been
reported as tested on hardware.

The OpenGL renderer source can also be cross-compiled separately with
`make -C switch renderer-check`. Its Switch branches use EGL function lookup
and platform video hooks rather than SDL3.

## Switch 1 faster translated code

Hardware result of the straight-line shaders, two runs: median 14.3 fps in the
title movie (about 8 before), GPU busy about 20%, graphics thread hardly ever
waiting for the GPU. The game thread is now the limit: movie decoding is 55% of
its time and sound 15%.

`build/dist/WondersBeyondRecomp-Switch-fast-cpu.nro` changes three things on
Switch 1 only.

* `WP_FAST_GUEST` (on by default for Switch 1): `recompiler/localize.py` rewrites
  1,708 translated functions that call nothing so that guest registers live in
  locals, and guest memory accesses are always inlined.
* Movies are read ahead in 128 KB blocks. The game asks for 16 KB at a time and
  over a quarter of those reads took longer than the 4 ms it waits.
* The settings file is no longer reopened twice a second.

On a PC, six pictures captured from the title movie decoded in 27% less time
with identical memory and registers afterwards. It writes
`logs/pokepark2-fastcpu.log` and `logs/samples-fastcpu.bin`; configure as for the
straight-line build with `-DWP_SWITCH_PROFILE_NAME=fastcpu`.

Hardware result: the title movie shows 23.8 fps (median), from 14.3; 30 in its
light scenes, 16 to 18 in its heavy ones. All but 26 of 3,814 movie reads came
from memory.

## Switch 1 movie pictures and sound

In that run the movie itself kept time: one pass took 104.6 s against 103.3 s at
30 pictures a second. The game decodes one picture per main loop but leaves out
the drawing after a loop that ran more than two logic steps (docs/NOTES.md,
"Frame pacing"), so a loop slightly over 33 ms shows half the pictures. Heavy
scenes took about 34 ms a loop with half the drawing left out, an estimated 38 ms
with all of it. The next build cuts the rest of that loop:

* The smoothing filter that also copies each picture into textures (7.6 ms a
  picture) is native vector code, `game/movie_filter.cpp`, put in place of three
  translated functions by `game/analysis/native_functions.csv`.
* While an interrupt runs (the sound mixer, every 3 ms) the game no longer looks at
  the clock at every check point (1.9 ms a loop). `leave_interrupt` looks once
  instead, so a timer that came due is still taken at once.
* `localize.py` also handles floating point code, such as the sound's reverb
  (2.4 ms a loop), and leaves out rounding that changes nothing.
* Multiply-add is one instruction on ARM instead of a call. The translated code is
  built with `-ffp-contract=off`: the compiler was free to fuse a multiplication
  and an addition the game makes separately, which rounds differently.

Hardware result of `build/dist/WondersBeyondRecomp-Switch-pictures.nro` (274 s): after the
first 45 s the title movie has a median of 30.0 fps and 219 of 227 seconds are at 28 or
better, against 23.8 fps before. The game thread is idle about 10 ms of each 33 ms loop.
What is left are seven pauses of 0.14 to 0.3 s and about 60 gaps of 40 to 77 ms between
pictures. The pauses were the log: once a second the graphics thread looked for
`/proc/self/statm`, which does not exist here, and the SD card sometimes took that long to
say so. The cause of the shorter gaps is not known.

PC checks before that run:
the three native functions match the translated ones in 120,000 random cases and on
three captured pictures; 1,873 of the 1,912 rewritten functions were compared on
random inputs and differ only in which "not a number" value they pass on; and the
title movie drew 28 to 30 pictures a second in three timed runs.

It writes `logs/pokepark2-pictures.log` and `logs/samples-pictures.bin`; configure
with `-DWP_SWITCH_PROFILE_NAME=pictures`.

Next candidates: profile-guided optimization, about 14% less decoding time in a PC
test (it needs a training run on the console, since the profile must come from the
same compiler version), and drawing after every loop outside movies, so that areas
slower than 30 fps do not drop to half.

## Switch 1 controllers

Hardware result of `build/dist/WondersBeyondRecomp-Switch-controls.nro`: the attached
Joy-Con worked, the menus ran at 60 fps and the save was read, but the game crashed while
loading the first area; see "Crash while loading an area" below. It added:

* Controllers through libnx (`engine/src/input/gamepad_switch.cpp`): attached Joy-Con,
  a Joy-Con pair and the Pro Controller, and a single Joy-Con held sideways. Player 1 is
  the attached Joy-Con and controller 1 together; players 2 to 4 are controllers 2 to 4.
  The turned order of a single Joy-Con is the one devkitPro's SDL uses.
* Prompts that name controller buttons from the start, since there is no keyboard.
* Switch defaults, which replace the PC ones in an existing `settings.ini` once:
  A = 2 (jump, talk, confirm), B and Y = 1 (dash, Thunderbolt, back), X and R = A,
  ZR = B, ZL = shake (Iron Tail), + and - as on the Wii Remote, L and - = HOME.
* No more lookup of `/proc/self/statm` (see above).
* Save backups: `fs::copy` also sets permissions, which libnx's SD card driver refuses, so
  every backup stopped at its first file. The Switch build copies the contents only.
* A `rename()` that replaces an existing file (`engine/src/platform/switch_rename.cpp`).
  The Switch refuses, so settings, and anything else written this way, could be stored
  once and not again. The old file is moved aside until the new one is in place.

PC checks: 93 cases in `tests/switch_gamepad_test.cpp` against a model of libnx's pad API,
and the whole game driven by a simulated Pro Controller: the title shows "Please Press A"
with the A button drawn, and A leads past the title.

Not included: motion controls, rumble, touch and sound output. The prompts for a single
Joy-Con still name the buttons of a full controller.

It writes `logs/pokepark2-controls.log` and `logs/samples-controls.bin`; configure with
`-DWP_SWITCH_PROFILE_NAME=controls`.

## Crash while loading an area

`WondersBeyondRecomp-Switch-controls.nro` stopped at guest address 0x911f5820 in
`picture_here` (`game/prompts.cpp`), 0.2 s after scene 0 began. While the file system fills
a buffer, the Switch kernel takes its pages away from the whole program (Atmosphere's
`KPageTableBase::SetupForIpcClient`: not mapped for a buffer that is written, read-only for
one that is read). Disc files were read straight into guest memory on a thread of their
own, and the prompt code looked at a freed picture in that memory at the same moment.

`tests/switch_page_rule/full_game.cpp` applies the same rule to the PC build with
`mprotect`: the old code crashes there at the same address. `wp/guest_file.h` now passes
all disc and save data through a private buffer, and the same runs load the area.

The save backup took 8 s at the start with a 15 MB save (two photos of 7.4 MB). It now
copies 1 MB at a time, and the Switch builds only make it at the start: after a save the
game would stand still, and it cannot write a file that another thread is reading.

Hardware result of `build/dist/WondersBeyondRecomp-Switch-loadfix.nro`: no crash, the
backup took 2.6 s, but the loading screen of the first area never ended (60 fps for the
150 s logged). 12 opens of `/tmp/Pokemon/Data.dan` had failed: the game opens this file for
writing up to nine times at once, and the Switch neither opens nor looks up a file that is
open for writing. `nand.cpp` now shares one host file between all handles of a file on the
Switch, each with its own position. `tests/switch_shared_file_test.cpp` checks this with
the same rule on the PC, where the old code fails.

Hardware result of `build/dist/WondersBeyondRecomp-Switch-loadfix2.nro` (648 s played):
the areas load, and moving, cutscenes, pausing, saving and going back to the title work.
No crash and no failed open of a game file. Median 28 to 31 fps in Fd0701, where the
graphics thread mostly waits for the GPU, and 30 to 31 fps in Fd0801, where the game thread
uses 96% of its core. 123 pixel shaders were built at about 0.8 s each (102 s in all): two
stalls of about 23 s and 30 of the 34 seconds below 24 fps. In the samples 48% of the
shader compiler's time is the machine code of the vertex shader, which this Mesa makes
again for every program it is linked into.

Changes after that run:
- `gx_render_gl.cpp` keeps the vertex shader in a program of its own on the Switch and
  joins it to each pixel shader with a program pipeline. If the driver refuses, it goes
  back to whole programs and says so in the log. `tests/switch_shared_stage_test.cpp` runs
  this code on a PC build of the same Mesa version (20.1.0-rc3, software rasteriser): the
  123 pixel shaders of that session draw the same pictures both ways, and building one
  takes 5.5 ms instead of 55 ms. That PC time leaves out the console's machine code step.
- `video.fps` is 30 by default on the Switch 1. The first start changes the 60 that earlier
  builds wrote to the settings file once; a 60 set after that stays.

`build/dist/WondersBeyondRecomp-Switch-smooth.nro` has these changes. The player reports
that it runs with no visible graphics errors, but that movement and the pauses feel the
same as before. Its log (781 s): a pixel shader takes 49 ms (median) instead of about 800,
215 took 13.1 s in all, 123 of them 6.6 s before the title, and the longest pause was 4.5 s
instead of 23 s. Fd0801 mostly holds 30 fps. The new area Fd0101 does not: 16 to 22 fps,
8 to 12 for 20 s, and a steady 16 for the last 400 s. The game thread is at 99% there with
0 to 3% guest idle, and the graphics thread waits for commands 40 to 66% of the time, so
the limit is the CPU time of the game thread. Its samples have no single hot spot.

### Sound

`audio.cpp` plays the sound through `audout`: four blocks of 10 ms at 48 kHz, filled by a
thread of priority 0x2B, above the game and graphics threads. When the game delivers sound
too late, the queue in front of it grows from 60 to at most 120 ms. If the console refuses
the output, the game goes on without sound and the log says why. The `output` lines of the
log give the fill of the queue and the gaps every second. `tests/switch_audio_test.cpp`
checks this against a model of `audout` that plays in real time, and the whole game was
recorded through the same model on the PC from the title into the park.

`build/dist/WondersBeyondRecomp-Switch-sound.nro` ran for 600 s on hardware. The log shows
nine short gaps: four while the title loads, one during the title, two
while Fd0101 loads, and two during play (at 90 s and at the end of a battle at 306 s), each
after a frame of 100 to 200 ms. The queue target reached its limit of 120 ms after 90 s. No
sound was dropped for being late, and the console refused nothing. The speed was the same as
without sound: Fd0801 30 fps, Fd0101 15 to 22 fps. Preparing the 215 known shaders at launch took 12.9 s,
twice as long as with 123; this grows with every new area.

The samples explain the two gaps during play. The achievement progress was written on the
game thread each time it changed, and the card needed 52 to 116 ms for it, seven times in the
600 s. The mixer makes up for pauses of up to 60 ms only; after a longer one the queue stayed
short for 20 to 30 s, since the output corrects its speed by at most 0.5%, and the next pause
emptied it. Two changes, both only on the console:

* `achievements.cpp` writes the file on a thread of its own; `finish_writing` waits for it when
  the program ends.
* `hle_audio.cpp` mixes a third faster while less than 3/4 of the wanted sound is waiting. A
  simulation with the pauses of this log fills the queue again within half a second.

The other gaps come from loading and remain.

### Game thread speed, first step

In the busy area Fd0101 the game thread needs about 42 ms per loop; 33 ms is the target. The
samples of the `smooth` build led to these changes, none of which should change what the game does:

* Graphics commands (`gx::push`): the three registers that decide where a value goes are
  compared with their last raw values instead of being decoded for every value, values
  collect in a small buffer first, and emptied buffers are used again. Old and new gave the same
  bytes, memory and registers for 6 million random writes.
* Locked cache: the game's matrix functions work in it, and each access went through the
  checks for device registers first. It now comes before them.
* Single precision: `localize.py` now uses one fused instruction for multiply-adds, and plain
  single precision for paired singles, wherever all inputs are known to be single
  precision. `tests/single_precision_test.cpp` compares 320 million values: all the same, except
  that results below the normal range can differ in the last bit.
* Reverb: `game/reverb.cpp` replaces `f_802b95d0`, 4.1% of the samples.
  `tests/switch_reverb_test.cpp` found 2,969 random blocks identical.
* Calls through pointers: two functions share each place of the lookup table, so pairs no
  longer push each other out. Searching again was 38% of the time of `wp::call`.
* The button prompts are no longer put together again in every step.

`build/dist/WondersBeyondRecomp-Switch-speed2.nro` has these and the two sound changes above,
and ran for 198 s on hardware. `speed1` is the same without the sound changes and was never run.

* At the same place in Fd0101 (camera target -150 40 -106): 22.9 fps, 15.3 with the `sound` build.
  The rest of that area: 15 to 20 fps, with drops to 13.
* In Fd0801 the game thread worked 17 to 20 ms per frame, 26 ms before.
* Sound: five short gaps, all while the title loads, and none during play. No achievement was saved on
  the game thread. The user finds sound and picture in sync.

### Game thread speed, second step: compiled code

The compiled game is 40 MB, and the samples of `speed2` fall on 1,842 different pages of 4 KB.
An access to guest memory took about ten instructions, and there are 348,000 of them:

* `g_memory` was looked up through the global offset table and read again for every access. For
  the translated code it is now a constant with hidden visibility, so it stays in a register.
* The check for device registers is one bit test (0x40000000) instead of a comparison with a constant.
  Uncached memory takes the slow way too, which handles it.
* `localize.py` leaves out the check for the 38% of accesses relative to r1, r2 or r13, and sends
  writes to the graphics pipe straight there. Paired singles are read and written as one.
* Slow paths are marked cold and go to a section of their own
  (`-freorder-blocks-and-partition`), and the 1,668 functions in `game/analysis/hot_functions.txt`,
  taken from the samples, are placed together.
* The table of functions called through pointers has 8,192 places instead of 2,048; searching
  still took 1.2% of the time.

The busy part of `f_800362e0`, as an example, shrank from 12,096 to 7,044 bytes.
The program code went from 40.4 to 34.9 MB. Old and new memory accesses did the same in 40 million
random cases.

`build/dist/WondersBeyondRecomp-Switch-speed3.nro` has these and ran for 210 s on hardware:

* At the busy place in Fd0101 (camera target about -300 4 115): 27.5 to 28.8 fps, 17 to 18 with
  `speed2`. Work per frame there: 29 ms on the game thread (57 before) and 28 ms on the graphics
  thread.
* The slowest 20 s of the area (camera target -6 24 40): 19.9 fps.
* No sound gap in the log, and the user heard none.

### Game thread speed, third step: comparisons

The guest keeps the result of every comparison in the condition register. The translated code did the
same in memory: it put the three relations and a flag together, stored them, and took one bit out again.

* Over all 18,402 functions, a comparison result is only read by the function that made it, except for
  field 1, which tells functions with a variable number of arguments about floating point ones, and
  nine places that save or restore the whole register. `localize.py` now keeps the results in local
  variables, and stops if a function ever breaks that rule.
* Writes of single bytes no longer make the compiler read the guest registers again.

Test: the translated functions before and after, compiled for the PC with stand-ins for memory and
calls, did the same in 551,610 runs on random values. The only differences were five functions that save the
register, whose code is the same; the test starts them with different contents. Of 30 functions
broken on purpose it found 23. The program lost another 3 MB.

`build/dist/WondersBeyondRecomp-Switch-speed4.nro` has these and ran for 405 s on hardware without
errors or sound gaps: 27 to 29 fps in Fd0101 and 18 to 26 fps in the area after it (Fd0601).

### Graphics thread speed

From the samples of `speed3` in Fd0101, as shares of the time the thread was busy:

* Waiting for the buffer of matrix rows, 6.4%: one image used more than half of it. It is four times
  larger now.
* Shader constants, 5.5%: written into a buffer that stays mapped instead of a new one for each batch.
* Checking textures and models for changes, 12.7%: `hash_bytes` uses the processor's CRC instruction.
* `engine/src/gpu/gl_known_state.h` leaves out OpenGL calls that change nothing, and the vertex inputs are only
  pointed somewhere else when the format changes. `tests/gl_known_state_test.cpp` found no difference in
  20 million random calls.

`build/dist/WondersBeyondRecomp-Switch-speed5.nro` is `speed4` with these and ran for 209 s on hardware
in Fd0601 without errors or sound gaps. It is **not measurably faster there**: comparing 145 seconds with
images of nearly the same vertex and batch counts as in the `speed4` run, the time per image is the
same on average (1.0 ms less for the 15 of them that were also near the same place). The graphics
thread's own work got shorter, but the graphics chip is what the image waits for.

**Correction:** an earlier version of this text said the graphics chip needs 23 ms per image. That was
wrong. The driver hands out ticks of 625/384 ns as if they were nanoseconds, and the sum of
the kinds always covers the whole time, idle or not (61.4% of every window in all three logs).

### The graphics chip is the limit in Fd0601

In `speed5` the graphics thread waited there for the chip for more than a third of its time: 8 to 11 ms per
image for the fence of an older image, and more for a free display buffer. The game thread was
idle for more than half of its time. The images have 400,000 to 430,000 vertex indices, 230,000
to 270,000 in Fd0101.

The console's shader compiler (Mesa 20.1.0-rc3 `nv50_ir`, built for the PC) says:

* The shared vertex program is 2,038 instructions long and reads all its settings with texture
  fetches, for every vertex.
* The 320 pixel shaders of the played sessions have a median of about 300 instructions.

A program in handheld use gets 307 MHz for the graphics chip unless it asks for another of the
system's configurations for games, up to 460.8 MHz. The port never asked. Whether the console
really ran at 307 MHz in these runs is not measured yet. 0x92220008 leaves the memory clock at the
handheld default of 1331 MHz, 0x92220007 would raise that to 1600 MHz too.

`speed6` measures instead of guessing. Every few seconds the log lists what each batch and copy of one
image cost (`cost` lines: kind, key, indices, draws, scissor, state, vertex setup, lights, microseconds), and
`clocks` lines give the clocks. Textures that have not changed for a second are checked once per
image instead of up to 24 times. `speed6-fastgpu` is the same program and asks for 460.8 MHz in
handheld use (`-DWP_SWITCH_GPU_CONFIGURATION=0x92220008u`).

Both ran on hardware. `speed6` (140 s) confirms 307.2 MHz without a request and held about 23 to 24 fps in
Fd0601. `speed6-fastgpu` (100 s) confirms 460.8 MHz and held 29.3 to 30 fps in the same area, and the player noticed
no slowdown.

## Last Switch 1 build

`build/dist/WondersBeyondRecomp-Switch-final2.nro` is `speed6-fastgpu` without the measuring:

* The graphics clock request is now the default of every Switch 1 build (`WP_SWITCH_GPU_CONFIGURATION`, `OFF`
  for the system's own clock) and no longer needs the profiler.
* The profiler, sampler and GPU timers are off and the log is `logs/pokepark2.log` again. The boot and crash
  logs stay on, without the coloured test picture (that now needs `WP_SWITCH_PERF_PROBES`).
* The options menu opens with + and - together, and the frame rate counter can be switched on in it. Neither was
  connected on the Switch before.

`WondersBeyondRecomp-Switch-final.nro` is the same without a font for the counter, which stays invisible in it.

The build itself, the menu and the counter are **hardware-untested**; the rest is what ran in `speed6-fastgpu`.

## Remaining port work

The game itself still needs substantial work:

* Test the boot build on hardware, especially memory usage, the 64 MiB game
  thread stack, renderer and EGL context transfer.
* Implement suspend/resume and safe shutdown.
* Verify game rendering, performance, storage and save behavior; this source
  archive does not include game data or generated code.
* Reintroduce and test network features if needed.

The diagnostic intentionally does not alter the desktop build or claim that
any of these remaining features work.

## Engine limitations

The Switch build exposes libnx's POSIX declarations during compilation, but
does not establish IPv6 or network runtime support. Host stack tracing and the
per-thread CPU-time counter are disabled, and the port uses libnx's
`setjmp`/`longjmp` names. These fallbacks have only been cross-compiled and
have not been tested in the game on hardware.

## Networking options

The most direct option is libnx BSD sockets. `presence.cpp` already uses IPv4
UDP for gameplay and STUN; `relay.cpp` uses TCP. Initialize the socket service
before networking, manage it through shutdown, and test those paths on a
Switch. Restrict the relay resolver to IPv4 on this platform. The
[Switchbrew sockets documentation](https://www.switchbrew.org/wiki/Sockets_services#Socket)
lists only AF_INET and AF_ROUTE as registered socket domains. Although libnx
exposes IPv6 definitions, they do not establish working IPv6 sockets.

For HTTP/HTTPS services, the installed Switch portlibs include libcurl, and
devkitPro includes a `network/curl` example. The upstream non-Windows,
non-Android cloud implementation launches a `curl` executable via a shell,
so it needs a native implementation or must be disabled on Switch. Preserve
certificate verification when adding HTTPS support.

Discord and achievement IPC use Unix-domain sockets, which are not a suitable
Switch BSD socket target; those integrations need Switch-specific handling or
should be disabled. A custom relay or an alternative transport is possible,
but adapting the existing IPv4 protocol first should preserve compatibility
with the upstream server and clients. None of these options has yet been
integrated or verified on hardware.
