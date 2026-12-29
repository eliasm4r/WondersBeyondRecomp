# Switch 2 build

The current build is **1.1**: the source now builds the European and the American version of the game
([`docs/AMERICAN-VERSION.md`](../docs/AMERICAN-VERSION.md)). The European one draws and plays as 1.0, which is 0.8-prerelease with a new
number, see [below](#08-prerelease). It has the same number as the Switch 1 build with the same shared
code; there is no 0.3 to 0.7 for the Switch 2.

**0.2-prerelease** (27 December 2026, `build/dist/pokeparks2-0.2-prerelease.nro`) has the shared changes of the Switch 1 versions 0.2 to 0.5: graphics
commands, threads, interrupts, mixer and reverb ([`README.md`](README.md)). There is no console run of it; 0.8 has the same changes and has run.

**PokéPark Switch 2**, version 0.1-prerelease: `build/dist/pokeparks2-0.1-prerelease.nro`. It is `play10` with a new name, icon and version
number (see [Versions](#versions)). It carries everything the Switch 1 port gained over to the Switch 2
and draws with Vulkan at 1080p. The first hardware test is below; `play7` ran for about 12 minutes handheld and docked without a fault; `play8` ran for 109 s docked, slow at first (see there); `play9` ran for 16 minutes docked and handheld without a fault; `play10` works according to the user, without a log. Everything below marked "expected" comes from
the code and from other ports' notes, not from a measurement.

`play1` showed no frame rate counter on the console: its font was looked for among the system's fonts, and the console has
none that a program can open. `play2` uses the game's own font there (`canvas.cpp`).

## 0.8-prerelease

`build/dist/pokeparks2-0.8-prerelease.nro` (27 December 2026). It ran on a console in handheld mode for 12 minutes 39 seconds without a crash,
see [below](#measured-with-08-on-the-console). **Docked mode has not been tested yet**; keep 0.1 on the card to go back.

### From the Switch 1 without further work

* The game's own code translated anew (0.7): about half the instructions.
* Models are unpacked in columns, a color that no pixel reads no longer makes the game unpack them again, and up to four versions of a
  model part are kept (0.8).

[`README.md`](README.md) describes both. They are shared code.

### New for the Switch 2

* **Memory is no longer compared for every picture** (`wp/written.h`), as on the Switch 1 since 0.3: models and textures are only read again
  when the game has announced a change there, and once in 32 pictures in any case. The Vulkan renderer now keeps in mind the state of each
  texture's memory, and it announces the copies of the picture it writes to memory itself. Without that, textures made from them stay as they
  were. `WP_WATCH_WRITES=0` turns it off, `2` compares everything and logs what was missed.
* **The game's code and the shared drawing code are arranged by use**, with the counts of the Switch 1 (`switch/training.bin`). The
  counting program itself is for the Switch 1 only. The Vulkan renderer has no counts.
* **The memory of old model versions is used again.** Until now every new version took a new place, and when the 64 MB were full, all models
  were dropped and unpacked again. A place is written over when no picture has used it for 8 pictures; the graphics card is at most 3 behind.
* The log has a new line for each second: textures checked and read, memory used for models, places used again.

### Measured with 0.8 on the console

27 December 2026, 759 s, handheld at scale 2 throughout, nearly all of it in Fd0102.

| Fd0102, 713 s | Average | Lowest or highest |
| --- | --- | --- |
| Frames a second | 59.6, at least 59 in 702 s | 15.0 |
| The same without loading and the 15 fps moments, 697 s | 59.9 | 58.9 |
| Graphics card per picture | 11.2 ms | 15.0 ms |
| Game thread busy | 57% | 79% |
| Drawing thread busy | 32% | 44% |

* No crash and no error from the graphics card. The checks made once in 32 pictures found no model and no texture that had changed
  unannounced.
* Three moments of about 1.4 s at 15 fps (230, 371 and 670 s) with both threads mostly idle, see "Frame pacing" in `docs/NOTES.md`. They are
  left as they are for now.
* First visit to Fd0301: 34 to 40 fps for about two seconds, while 18 shaders for the picture were still being built.
* A menu, probably the pause menu, was open for 7 s with about 30 passes: about 59 fps, but 16.2 ms of the 16.7 ms a picture may take.
* Memory for models: 12.7 of 64 MB. No place had to be used again, so that change has not been put to use on a console.
* Sound: four gaps in the first 4.5 s, none after.
* There is no older log from the same area, so how much faster 0.8 is than 0.1 is not known.

Not tested: docked mode, the pause menu there (about 48 fps with `play6`), and more than one change of area.

### What was measured without a console

There is no emulator for this program. The Vulkan renderer ran on a PC with an AMD graphics chip instead, through the intro into the first
cave.

| | Before | 0.8 |
| --- | --- | --- |
| Textures read in a second | 200 MB | 6 MB |
| Models compared in a second | 88 MB | 4 MB |
| Drawing thread, share of the time | 12.2% | 5.8% |
| The game's own code, one recorded picture, built for this console, on a model of the Switch 1's processor | 1.55 ms | 1.43 ms |

"Before" is today's code with the change in question turned off, not 0.2.

### What was tested without a console

* The game's code as built for this console, against 0.6 of the Switch 1: the same results as those of the Switch 1's 0.8, 27,547 recorded
  calls the same and the same twelve and nine known differences.
* Unpacking built for this console: 200,000 random vertex formats, no difference.
* `WP_WATCH_WRITES=2` for 170 s: nothing had changed unannounced. The same with every copy of the picture read back from memory. Without the
  new announcement that second run does find outdated textures.
* `WP_CHECK_KEPT=1`: 294,378 kept model parts compared, no difference.
* Models made to change every 12 pictures: 33,457 places used again, none that the graphics card still needed, and the contents right each
  time everything was compared. The same at 120 Hz with in-between pictures. A version that writes over places too early is found out.
* 24 pictures of the old and the new way next to each other: they differ in the time and the camera's position, as two runs of the same
  program do. The three that differed most were looked at, nothing was missing or outdated.

## On the SD card

Copy the whole `switch/WBrecomp` folder of the Switch 1 card, with the saves in it, and add the new NRO:

```text
switch/WBrecomp/
  pokeparks2-<version>.nro
  game/extracted/...
  (settings, virtual NAND and logs from the Switch 1, if there are any)
```

Start it with the full memory, not from the album applet (hold R on a game). The NRO contains translated code from
your game and is only for your own use; do not distribute it or the extracted game files.

## Settings of the first start

Once, on the first start, whatever the copied settings file says:

| Setting | Value | Meaning |
| --- | --- | --- |
| `video.fps` | 240 | limited to the screen's refresh rate |
| `video.scale` | 0 (automatic) | drawn 1920 wide docked and 1280 wide handheld (the Switch 1 draws 640); it only depends on the dock |
| `overlay.show`, `overlay.level`, `overlay.corner` | 1, `minimal`, `top_right` | frame rate counter |

The options menu opens with + and - together. It only shows what does something on the console: the frame rate is always the
best one for the screen, the picture scale ends at the size of the screen, and online play and cloud saves are left out
because they do not work here yet. If the game is not smooth, set the picture scale to 2.

**Frame rate.** The game itself computes 60 images per second and cannot do more. Above that the Vulkan renderer draws
images in between, expected up to 120 on the built-in screen. A TV gets 60 Hz, so 60 there. The counter counts both
kinds. If the graphics thread cannot keep up, the in-between images pause by themselves for a few seconds.

**Output.** 1920x1080 handheld and docked.

## Logs

* `switch/WBrecomp/logs/pokepark2.log`: `video` lines (Vulkan, swapchain, refresh rate, docking), `output` (sound), `input`, `fps`, `replay` (in-between images), `threads`.
* `sdmc:/switch/WBrecomp-boot-diagnostic.log` and `sdmc:/switch/WBrecomp-crash-diagnostic.log`, both appended to.

The kernel ends the program without a crash log on an invalid memory access, so the boot log may be the only trace.

## Build

The usual way is the build script, see [BUILD.md](BUILD.md). It uses the ready-made shaders in
`engine/src/gpu/vk_shaders/ready.tar.xz`. After a change to the shaders, build by hand as below, then pack them again:
`python3 tools/ready_shaders.py <build folder>/engine/vk_shaders`. The script refuses shaders that do not match the source.

By hand, on this project's development computer. Build on the Linux filesystem, not the VirtualBox shared folder:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITA64="$DEVKITPRO/devkitA64"
cmake -S . -B /home/opencode/wonders-beyond-SW-switch2-build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/libounce/cmake/Switch2.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG -g0" -DWP_CODE_OPT=-O2 \
  -DWP_SWITCH_DIAGNOSTICS=ON \
  -DWP_GLSLC=/home/opencode/WBrecomp-android-toolchain/android-ndk-r30/shader-tools/linux-x86_64/glslc
cmake --build /home/opencode/wonders-beyond-SW-switch2-build --target pokepark2_nro --parallel 5
```

Set `TMPDIR` to a folder on the main disk if `/tmp` is small. `-DWP_GAME_VERSION=usa` builds the American version.
The output is `pokeparks2-<version>-<eur or usa>.nro` in the build folder; the copy
in `build/dist` is made by hand.

## Versions

The titles, file names and the version of both consoles are set in the main `CMakeLists.txt` (`WP_SWITCH_TITLE`, `WP_SWITCH_FILE`,
`WP_SWITCH_VERSION`);
the titles have plain letters only, because devkitPro's tool gets them as an argument and others get lost on the way on Windows;
the icon is `switch/icon.jpg`, made from `switch/icon.png` (256x256, baseline JPEG).

- Every build that is handed out gets the next number: 0.1-prerelease, 0.2-prerelease, ... 0.8-prerelease, then 1.0 (27 December 2026, the
  first release) and 1.1 (both versions of the game).
- The European and the American program of a version have the same number and the same title; `eur` or `usa` is in the file name.
- From 0.8 on both consoles have the same number. If only one of them gets a build, the other one skips that number. Before that each
  console counted for itself, so 0.2 is not the same on both.
- Each one is tagged in Git: `switch-2-v0.1-prerelease`, `switch-1-v0.1-prerelease`. From 1.0 on one tag, `v1.0`, stands for both consoles.
- The first line of `pokepark2.log` names the version. The options menu shows it too (Advanced).
- Based on WondersBeyondRecomp 0.8.1-alpha. Builds up to `play10` carried that number.
- The folder on the SD card is still `switch/WBrecomp`, for both versions of the game.

## Port notes

* **Renderer.** `gx_render_vk.cpp`, the renderer of the Android build, on a `VK_NN_vi_surface` of the default
  window. `gx_render_select.cpp` falls back to OpenGL ES when Vulkan does not start. OunceVK's `libEGL` holds Vulkan, OpenGL and
  EGL; linking `libvulkan` too would add a second driver.
* **Presentation** is always FIFO: the other mode, mailbox, can end the program. `nwindowSetFrameRates(window, 0, 0, true)`
  asks for the screen's 120 Hz and variable refresh.
* **Docking.** The picture belongs to one screen. `switch_display.cpp` notices the change on the main thread, and
  the graphics thread moves the picture between two images.
* **Shaders.** 109 pipelines the game is known to need are in the NRO (`android/pipelines_seed_vk.bin`) and are prepared in the background
  at the start; new ones are added to `pipelines_vk.bin` next to the settings. A separate thread writes these files.
* **Stacks.** The console gives a thread 128 KB unless told otherwise. The threads that can compile shaders get 4 to 8 MB.
* **From the Switch 1:** translated code with registers in locals (`WP_FAST_GUEST`), sound output through `audout`, reading
  movies ahead, controls, saves, and the settings file is not reread while playing.
* **Not carried over:** the graphics clock request; Switch 1 performance configurations must not be used on a Switch 2.
* The loader allows only the system calls 0x01-0x29, 0x2C, 0x2D, 0x32-0x36 and 0x80; others end the program.

## First hardware test (24 December 2026) and `play3`

Measured from the logs of two sessions, picture scale 3 (1920 wide):

| | Docked, 60 Hz | Handheld, 120 Hz |
| --- | --- | --- |
| Frames a second in the park | 60 | 36-43, down to 21 in one area |
| Graphics card time per picture | 13-16 ms | 23-25 ms, up to 41 |
| Sound | no gaps after the first 5 s | no gaps |

- Handheld the graphics card is the limit; both main threads have room. The in-between images were paused almost all the time.
- When a frame ran late, all 19-35 effect copies of a frame were written back to RAM: 66 ms or more each time, up to 600 ms a second.
  It also held one area at 44 frames docked.

`play3`: automatic scale (3 docked, dropping to 2 when it cannot hold 60; 2 handheld), effect copies the game makes all the time
stay on the graphics card, models are in memory the graphics card caches, and in-between images only start when the measured cost leaves room.
A settings file with scale 3 is moved to automatic once.

`play3` measured on the console (25 December 2026, handheld only, one 7.5 minute session, an area with about 260,000 vertices a picture):

| Scale | Frames a second | Graphics card time per picture |
| --- | --- | --- |
| 1 (640 wide) | 60, with in-between images up to 120 | about 4 ms |
| 2 (1280 wide, automatic) | 60 in 302 of 308 seconds; the other 6 follow a settings change | 10-11 ms, 15 ms with a menu open |
| 3 (1920 wide) | 32-54 | about 21 ms |
| 6 | 9-17 | 60-110 ms |

- Sound: one gap of one buffer after the start, at scale 6. Effect copies written back to RAM: practically none left.
- In-between images ran at scale 1 for about 8 of 19 seconds. They were stopped by the graphics thread (80-92% awake; sending the
  commands again takes 4-6 ms a frame), then paused for 8 s. The graphics card had room. At scale 2 two pictures take 20 ms, so they never start.
- Cost of the EFB passes: about 0.8 ms fixed + 1.6 ms x scale squared. Moving more vertex data to card memory would gain little.
- Not covered: docked, and the area around (105, 14, -431) that ran at 21-25 in `play2`.

## `play4`

The same as `play3`, plus a tip at the start ("Press + and - together for the settings", from 8 to 23 s, until the menu has been
opened once; `system.menu_found`) and a log line `options menu opened`. The menu code was run on a PC with the console's button code:
it opens whichever of + and - comes first. The user confirmed on the console that the menu can be opened (25 December 2026).

## `play5`

The same as `play4`, and + with - no longer reaches the game: until `play4` the game heard whichever came first and opened its pause
menu behind the options. Each of the two now waits up to 120 ms for the other (`hide_menu_press` in `gamepad_switch.cpp`), so pausing
with + comes up to 120 ms later. Every press lasts at least 80 ms for the game. Tested on a PC with simulated presses only.

## `play6`

`play5` that also measures during play (`-DWP_SWITCH2_SAMPLER=ON`; turn it OFF for a build without measuring). While a picture has
more than 60,000 vertices, a third thread notes about 250 times a second where the game thread is, and half as often the graphics
thread. It writes `logs/samples.bin` (about 1 MB a minute, at most 20 MB; the previous file is kept as `samples.bin.previous`).
Read it with `python3 tools/switch_profile.py samples.bin build/dist/WondersBeyondRecomp-Switch2-play6.elf`. If the loader does not
allow pausing threads, the log says so and the game runs as usual. `idle` lines tell how late the console wakes the game thread.

Why: in the area of the `play3` test the game thread needs about 12 ms (up to 14) of the 16.7 ms a frame has, against 5 ms in the
earlier park area. The graphics card needs 10 ms in play and 15-16 ms with the pause menu open.

### Measured with `play6` (749 s, handheld and docked)

| | Frames a second | Graphics card time per picture | Game thread work per frame |
|---|---|---|---|
| Handheld, scale 2, 150 s of play | 59.9, never below 59 | 10.9 ms, at most 11.5 | 13.6 ms, at most 15.5 |
| Docked, scale 3, 465 s of play | 59.5 on average, 27 s below 59 (area changes, one 15 fps moment, single late frames) | 12.8 ms, at most 19.4 | 10.9 ms, at most 16.0 |
| Docked, scale 3, game paused, 8 s | about 48 | 20.2 ms | 8.5 ms |

Sound: no gap after the first four seconds. Trying scale 4 in the menu made the automatic scale drop to 2 although it was not in use.

## `play7`

- Automatic scale: 3 docked, 2 handheld, nothing else. A saved 3 goes back to automatic once (`video.switch2_defaults` = 3).
- `game/matrix.cpp`: ten matrix functions of the game with vector instructions. They and the slow memory path they used took about 13%
  of the game thread's work. `tests/switch_matrix_test.cpp`: 3.9 million random calls leave the same memory and send the same bytes.
  No caller reads a register they no longer change (546 calls followed).
- Drawing commands: matrices go to the graphics pipe in one piece, small batches are handed over together (after 200 microseconds or
  16 KB), and the graphics thread is only woken when it is asleep.
- `-fno-semantic-interposition -fvisibility=hidden` for the engine: without them no function visible outside its file is inlined.
- The game thread sleeps until 40 microseconds before it is needed, not 250: of 262,856 sleeps none ended over 15 microseconds late.
- 496 functions of this area added to `game/analysis/hot_functions.txt`. The measuring of `play6` is off.
- Next, if needed: the paused game draws about 30 passes a frame instead of 18, which costs the 20 ms above.

### Measured with `play7` (25 December 2026, handheld and docked)

Handheld at scale 2: 59 frames a second or more in 483 of 515 seconds of play. Graphics card 11.7 ms per picture in play, 17.1 ms while
paused (38 copies of the picture instead of 23). Docked at scale 3: 12.6 ms and 20.8 ms. Game thread work about 10% below `play6`. Sound
clean apart from tiny gaps in the first 4.5 s. The user: "Everything is working beautifully." Open: about 20 pictures in a row at
15 frames a second with the console half idle, which look like the game's own slow motion; and one stop of 6.7 s while docked.

## `play8`

- Texture reads (`tev.frag`, `sample_plain`): where a material reads a texture at evenly running coordinates, the graphics card now finds
  the mipmap level itself instead of being handed the gradients. Expected to be cheaper, since the card can take four pixels at once.
- Copies of the picture that change nothing or pick one channel use a short form of `copy.frag` (`plain_copy`).
- The finished picture is no longer blurred up and down (the game does that for televisions of its time). `video.copy_filter` is set to 0
  once (`video.switch2_defaults` = 4); the menu entry "Anti-flicker filter" brings it back (from `play10` on; before that no page of the menu listed it). That entry used to take the blur out of the
  glow effects as well, on every platform; now it only touches the finished picture.
- Bringing the picture to 1920x1080: handheld with a sharper curve (Catmull-Rom, five reads; `video.sharp=0` turns it off), docked with
  four reads above each other instead of sixteen, which also stops the blur to the sides.
- Loading (`game/archive.cpp`): behind a loading screen the game reads and unpacks its area file piece after piece for up to 8 ms per
  picture. Until now it took one piece of 60 KB per picture and waited, about 2 s of the 3.4 s of an area change. The unpacking itself is
  native; `tests/switch_archive_test.cpp`: 1.66 million pieces of the game's files, damaged files and random data, no difference.
- Reads that reach a few bytes into the next file no longer open it (`disc.cpp`): 60 to 130 ms per area change in the `play7` log.
- The pipe the game writes its drawing commands to (`gather_pipe_burst`): about 8% of the game thread's work, now without calls.
- Prepared shaders of `play7` stay valid (`keep_older_records`), but the driver has to build them again at the first start.

Tested on a PC only, with the same Vulkan renderer on a software driver: 17 pictures from the title to the opening scene, every texture
read done both ways, no value more than 2 of 255 apart (a control run shows that the test covers the whole screen); the presented
1920x1080 picture against an independent calculation, handheld and docked, at most 1.1 of 255 apart; loading an area with the new steps.

### Measured with `play8` (25 December 2026, 109 s docked, first start)

The first 30 seconds in the park ran at about 15 frames a second. The user took it for a much higher resolution, but the scale was 3 as
before. The new texture reads made all 739 prepared shaders invalid, and the console rebuilds about 6 to 7 a second. They were rebuilt in
the order of the list, so the ones on the screen waited behind hundreds of others while the general shader drew in their place: 68 ms per
picture instead of 11. Scales 6 to 1 in the log are the user trying the menu; it ended on Auto.

With its shaders ready, against `play7` in the same area (Fd0601, docked, scale 3, about 16 passes):

| | `play7` (24 s) | `play8` (29 s) |
|---|---|---|
| Graphics card per picture | 14.3 ms | 11.0 ms |
| of that the scene / the copies / the screen | 10.6 / 2.7 / 0.9 ms | 8.7 / 1.9 / 0.4 ms |
| Area file, 87 pieces | 1.50 s | 0.92 s, while shaders were being rebuilt |

Handheld, the pause menu and longer play: see `play9`.

## `play9`

`play8` with one change: a shader the current picture needs goes to the front of the queue (`hurry_job` in `gx_render_vk.cpp`). On a PC
with an empty cache and shader building slowed down, draws with the general shader fell from 30,957 to 3,224 over the same 150 s.
The log line `pixel shader variants ready` now also says how many are waiting for the picture. The shaders themselves are those of `play8`,
so what `play8` has already built and saved is used.

### Measured with `play9` (25 December 2026, 967 s: 695 s docked, then handheld)

672 of the 743 prepared shaders were ready after 6 s, and none was missing for a picture after that. Play started at 60 frames a second.

| Graphics card per picture | `play7` | `play9` |
|---|---|---|
| Docked, scale 3, in play | 13.8 ms (36 s) | 10.1 ms (293 s) |
| Handheld, scale 2, in play | 11.5 ms (444 s) | 9.4 ms (240 s) |
| Handheld, about 31 passes (pause menu) | 16.9 ms, at most 17.2 | 15.8 ms, at most 16.3 |

Different places, so only roughly comparable. Handheld: at least 59 frames a second in 267 of 270 s. Area file Fd0101 0.84 s instead of
1.96 to 2.00 s; Fd0601 0.64 to 1.27 s instead of 1.50 s. Sound: four gaps in the first 4.1 s, none after.

Still there: pictures of 67 ms one after the other at 393 s (21) and 460 s (31), with the graphics thread waiting for the game, as in `play7`.

## `play10`

`play9` with "Anti-flicker filter" on the Screen page of the options (off on the Switch 2 unless changed, A switches it, applies at once).
Same shaders, so nothing is rebuilt. What the filter costs on the console is not measured; docked it should be at most about 0.8 ms per
picture, the whole difference in copies between `play7` and `play8`.
