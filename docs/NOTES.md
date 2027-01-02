# Technical notes

Every change that alters runtime behavior is recorded here with what was verified and how.

## Game analysis (S2LP01)

- `main.dol` holds all the code; the disc has no REL modules.
- Function list: 18,275 functions from decomp-toolkit 1.8.4 (`dtk dol config` + `dtk dol split`), converted to `game/analysis/dol_functions.csv`. The lifter discovers 41 more entries (18,316 translated, 1,035,189 instructions).
- System functions not named by dtk, identified by hand from their position in `OSContext.c` / `OSMemory.c` and their instructions:
  - `OSGetCurrentContext` 0x8028f2d0, `OSSaveContext` 0x8028f2e0 (`stmw r13, 0x34(r3)`), `OSSwitchFiber` 0x8028f450, `OSSwitchFiberEx` 0x8028f480.
  - `OSRealModeCall` 0x80294740: `clrlwi r3,r3,2; mtsrr0; mfmsr; rlwinm; mtsrr1; rfi`, the SDK's `RealMode`.
  - `OSSelectThread` is dtk's `SelectThread` (0x80296860).
- The game has no `setjmp`/`longjmp`. 0x80401488 restores registers and jumps to a handler: it is the CodeWarrior C++ exception runtime, not a coroutine switch.
- AX DSP microcode: 0x2000 bytes at DOL offset 0x47baa0 (0x8047f9a0), checksum `bc128f9d`. The 0x80-byte block at 0x8046d988 is `DSPInitCode`, used by `__OSInitAudioSystem`.
- Middleware found in the strings: NW4R (G3D, EF, LYT), CRI ADX2 / Atom (`.acb`/`.awb`), Mobiclip (`.mo`), the developer's own `nsNile` engine.
- Frame rate: the game renders at a steady 30 fps (release build, 45 s run, about 6,000 vertices per frame).

## GX: PE token interrupt (`GXSetDrawSync`)

- Symptom: after three EFB copies and no draw, the main thread spun forever at 0x80031eb8, waiting for `+0x34` of the frame object to become -1.
- Cause: the frame code queues a request and calls `GXSetDrawSync` (0x802a6b70, BP 0x48 then 0x47). The token interrupt handler (0x802a6eb0) calls the game's callback 0x8002d960, which runs the queued requests up to the token's id; one of them (0x80031bd0) clears `+0x34`. The engine only raised the draw-done interrupt, so the token interrupt never came.
- Change (`engine/src/gpu/gx.cpp`, `engine/src/core/interrupts.cpp`): BP 0x47 and 0x48 store the token; 0x48 also marks the token interrupt pending. When enabled in the PE control register, the poll delivers OS interrupt 18 (`PI_PE_TOKEN`) with the token in `PE_TOKEN` (0xCC00100E); writing the control register with bit 2 clears it.
- Ordering: the GPU thread processes a token before a later draw-done, so the poll takes the draw-done flag first and delivers the token before it. Delivering draw-done first let the game run its queue on draw-done and the late token found the queue empty (call to 0x30310000, the disc id at address 0). The pending flag is consumed before the token value is read, so a token that arrives in between is never reported with an older value.
- Verified: 12 runs of 40-50 s with no crash or hang; the token sequence logged on 3 runs has no repeat and no gap; the game draws (about 6,000 vertices per frame).

- Two tokens close together (2026-12-26): the value and the pending flag were two variables. A game thread that polled between the GPU thread's two writes was given token N+1 for N, then N+1 again, and the second call found the queue empty (call to address 0; seen once on 3DS while a zone loaded). They are now one atomic value, delivered once, and the handler's acknowledge no longer erases a token that came during the callback. Checked on PC with a 6 ms pause between the two writes: the old code dies within 3 s, twice out of twice; the new one goes round 12 zones with no repeat and no gap. `test_draw_tokens` covers the acknowledge.
- glibc blocks at the end of a program while a thread still waits on a global condition variable. The game leaves with `_Exit`, so it is not concerned; `runtime_tests` starts the graphics thread since the draw token test and leaves the same way.

## IOS: `/dev/fs` ReadDir forms

- Symptom: a host write fault in `wp::ios::update()`, at guest physical offset 0x15333332.
- Cause: `ReadDir` (ioctlv 4) has a count-only form (1 input, 1 output) and a listing form (2 inputs, 2 outputs). The engine always used the listing layout, so in the count-only form it read the count address past the vector array.
- Change (`engine/src/ios/ios.cpp`): the output count selects the form; in the listing form the count is clamped to the maximum, as IOS reports the entries it copied.
- Verified: `test_read_directory_forms` in `tests/engine/runtime_tests.cpp` covers both forms and checks that nothing past the vectors is written.

## Recompiler: jump tables

- A base built by `lis` far from its `addi` (0x8037eb00 sets `r27` at the start and uses it 660 instructions later) was not found because the constant search looked back only 256 instructions. Jump table bases are now searched back to the start of the function.
- Tables without a bound may contain null entries (0x8042c5e0: six handlers, two zeros, two more handlers). Null entries are skipped instead of ending the table; the table still ends at the first non-null word that is not code.
- `tools/classify_jumps.py`: of the 384 indirect jumps left, 382 load a function pointer, one is `__ptmf_scall` and one jumps to an argument; none is an undetected switch.

## Boot straight to the title

- `nsNile::nsSequence::SequencerBoot` (update 0x801314b0, state at +4) plays Strap (scene 1, the Wii Remote strap notice), then CheckData (scene 3) only when the save is not ready, then Hold (scene 2, how to hold the Wii Remote), then returns 2 for the title. Scene table: 0x80469cc8, 0x68 bytes per scene.
- Strap and Hold cannot be skipped: Strap starts loading the save and the common data, and skipping Hold crashed the sound thread right after the title started (`DVDConvertPathToEntrynum` called with 7 as the path).
- Change: the update is replaced (`SequencerBootUpdate` in `hle_functions.csv`, handler in `game/game.cpp`). It runs the same scenes, but while Strap and Hold run the engine keeps the screen black (`gx::set_screen_hidden`, no copy to the shown frame) and player 1 taps A (`input::set_auto_confirm`). CheckData is left visible, as it can ask about the save.
- Verified: headless runs at 1x; frames are black until the title, which appears with its intro; no crash in 40 s.
- Faster: once `nsDelhi::nsApp::ParkPrepare` (object 0x804bb1e8, state at +0x34, 2 when done; 0x804ba8c8 on the
  USA disc) has loaded the park's data, the hidden Strap and Hold run 4 times faster: the input alarm (0x804ba4d8),
  which paces the loop's logic steps, gets a quarter of its period through the game's own setter (0x8000efa0, which
  cancels and restarts the OSAlarm when the period at +0x40 differs from the one at +0x38), and the frame alarm
  follows it as usual. The title restores the period. Title reached at 2.9-3.3 s instead of 4.95-5.3 s (5 runs
  each, hidden window). `WP_BOOT_SPEEDUP=0` turns it off.
- What was tried: leaving Strap for Hold as soon as ParkPrepare is done, as PokePark-2-Wiicompiled does from
  `SceneManager::RunBegin`, never finished here: the scene manager (0x80074a90) waits in state 7 until slot 3 of
  the manager at 0x804ba2c0 is free (`0x800181c0`), and Strap holds that slot until its own end. Speeding Strap up
  from the very start ended it before the park data was loaded in one run of three at 8 times, and 8 times after
  the data was ready gave 2.7-5.7 s: with a 2 ms input period the loop often stayed at 60 steps a second.
  Speeding up the video interrupt as well changed nothing.

## Update check

At start (not in headless runs), a thread asks `https://api.github.com/repos/<releases_repository>/releases/latest`
with WinHTTP (10 s timeouts), reads `tag_name` (only letters, digits, dots and dashes, at most 40) and compares its
first three numbers with `WP_VERSION` (`CMakeLists.txt`, `0.2.0-alpha`; a suffix such as `-alpha` is ignored). It is a plain variable, since a
cached one kept the old number when a player updated in the same build folder.
Options > Advanced shows the version and the result on the "Version" row; when a newer release exists, confirming
the row opens the release page in the browser. Nothing is downloaded or installed. "Check for updates"
(`system.check_updates`, on by default) turns it off; turning it back on checks at once. `WP_UPDATE_VERSION=0.0.5`
checks as if this build were that version. `releases_repository` is in the game's `Description`
(`eliasm4r/WondersBeyondRecomp`). Other systems than Windows do not check yet and only show the version.
`WP_VERSION` must be raised with each release, or every build would offer the newer release as an update. The old
local tags up to `v0.1.19-alpha` come from before the public history and are not the release numbers.

## IOS reply speed

- Most of the boot time was the game copying data to `/tmp/Pokemon/*.dan` on the NAND, with replies delayed like the real NAND (about 5 ms per 16 KB cluster written).
- Change (`engine/src/ios/ipc.cpp`): reply delays are divided by 100; replies keep their order.
- Verified: the title shows 5.3-5.4 s after start instead of 15.4 s (3 runs).

## Removed Wii Party features

- Mii loading, the controls hint window, the sideways grip per minigame and the instruction-screen watch are gone, with their settings (`input.auto_grip`, `input.controls_hint`, `system.skip_notices`) and launcher pages. The grip is now a single per-game value (`sideways_grip` in `game::Description`).

## D3D11: freed texture bound by a draw

- Symptom: crash in the graphics driver (NVIDIA `nvwgf2umx.dll`, and in WARP too) about 1.5 s after the Reshiram and Zekrom scene, when the player first controls Pikachu.
- Found with the Direct3D debug layer (`WP_D3D_DEBUG=1`, Windows optional feature "Graphics Tools"): `PSSetShaderResources` in `flush_pending` received a view that was already released.
- Cause: `draw` looks up the texture of each map in turn. A later lookup that hits the same cache entry with other parameters recreates it and releases the view an earlier map had just returned. The texture cache key also mixed its fields with XOR (address << 20 against height << 32), so different textures could share an entry.
- Change (`engine/src/gpu/gx_render.cpp`, `engine/src/gpu/gx_render_common.cpp`): draws hold their own reference on each view until the batch is replaced; the key (`gx::texture_key`) puts each field in its own bits (address 24, width and height 10 each, format 4, mip levels 4, palette 12).
- Verified: `test_texture_keys`; with the debug layer, which stops on any invalid call, 3 runs of 200 s through the scene into gameplay; one run of 5 minutes on the NVIDIA driver. One run of 200 s crashed once in `save_context` from the decrementer, at 131 s; it did not happen again in 4 more runs and is not explained yet.
- Crash reports now list the host frames of the crashing thread (module+offset) and stderr is unbuffered, so a redirected report is complete.

## EFB copies to a null buffer

Some of the game's render targets are created without memory (their buffer pointer stays 0, see 0x80070fc0), yet
the game still copies the screen into them every frame (GXCopyTex from 0x80071204). Dolphin keeps EFB copies on the
GPU by default, so nothing happens there. Writing them back to RAM overwrote the OS globals, and a full-screen copy
reached the interrupt table at 0x80003040: the next interrupt jumped to texture data and the game crashed at the
start of gameplay. Copies whose destination is below 0x80004000 now stay texture-only.

## Frame pacing: 15 fps phases

The game does not pace itself on vsync. Two periodic OSAlarms run from the same instant: a 60 Hz one samples the
inputs (0x8002c9c0) and a 30 Hz one wakes the main loop (0x8002d1d4). Each loop runs one logic step per queued input
sample and expects two; with three it skips the next render (0x8002cfd0).

Both alarms are due together every other tick. On the console the second decrementer exception fires before the
woken thread runs any further. Here it was delivered at the next poll, about a thousand poll sites later, so the
loop sometimes read one sample, then three, and the skip kept itself going: 15 fps for tens of seconds after any
hitch. In that mode the game also copied to null buffers (see above). A decrementer due within 100 us is now
delivered at the very next poll site, even when interrupts were masked at the first try.

## EFB copy read-backs

Draw done and tokens wait for pending copies to reach RAM, like the console. Not waiting was tried and reverted:
a late write can land in memory the game has already reused. Dolphin needs RAM copies for this game only for the
snapshot feature. All pending copies share one staging atlas, so a frame costs two GPU synchronisations instead of
about forty. 
## EFB clears

The game clears the picture (640x456, not the whole 640x528 EFB, so `ClearRenderTargetView` cannot be used) about
four times a frame, usually color and depth. The clear wrote its depth from the pixel shader (`SV_Depth`), which on
the RTX 4070 cost about 0.24 ms per clear at 6x and left the depth buffer uncompressed for the draws after it. The
clear's vertex shader now puts the depth in the triangle's z (constant over the screen, so the same value is
stored) and the pixel shader writes only the color. Measured with temporary GPU timestamps, 240 fps at 6x on the
first beach: the GPU went from 80% busy to 66%; an in-between image took 3.4 ms of GPU time before. The other large
costs there are the game's full picture copies (0.07 to 0.3 ms each at 6x) and its full screen blurred layers
(about 0.14 ms each).

## Specialised pixel shaders

The generic pixel shader interprets the TEV stages for every pixel. At 6x that took about 8 ms of GPU time per frame
in the first cave, and with the read-back wait the game could not hold 30 fps (24 fps measured). Each TEV
configuration now gets its own variant of the same source, with the stages, swap tables and indirect setup turned
into constants so the compiler folds the interpreter away (about 30 ms to compile, on a worker thread; the generic
shader draws until the variant is ready). Same scene at 6x: 30 fps. `WP_GENERIC_SHADER=1` turns the variants off.
The OpenGL renderer still uses the generic shader only.

## Shader cache

Every compiled Direct3D shader is kept in `game/shaders.bin`, keyed by a hash of its source, entry point and
profile; variants also store their TEV key. At start the file is read, the generic shaders come from it instead of
the compiler, and every variant seen before is queued to the variant workers, which then only hand the stored
bytecode to the driver. Headless, 150 s from boot into the heavy zone: 114 shaders compiled for 10.7 s of processor
time on the first run, none on the second (all 114 from the file in the first second, 1 MB). The header holds a
hash of all shader sources, so a build that changes any of them starts a new file. A record cut short by a crash
is dropped and the file truncated after the last whole record. `WP_SHADER_CACHE=0` turns the cache off. Direct3D
bytecode does not depend on the graphics card, so a filled file could ship with the setup.

## Scene changes

Measured headless at 60 fps from boot into the user's save spot (`switch.txt`), on the RTX 4070 / Ryzen 7 5800X, with
a temporary sampler that took the stacks of the game and GPU threads every 0.5 ms and kept those of every frame
over 33 ms. The 30 fps of the title and menus (frames of 33-34 ms) are the game's own and not counted.

- Entering the zone stalled 417-454 ms in one frame, 58 % of it in three guest functions that look up a resource
  by name or number in a table of `{16-bit length, name, 32-bit offset, 4 bytes}` entries, walking it from the start
  and calling the game's `strcmp` on every entry: `0x80233a10` and `0x80233ca0` (by name, two copies) and `0x80233ad0`
  (by number), the PAL places of PokePark 2 Wiicompiled's `fn_80195F70`, `fn_80196200`, `fn_80196030` (USA + 0x920).
  The zone's scripts make about a million lookups as they start. `game/lookup.cpp` (hooks `FindResourceByName`,
  `FindResourceByNameOther`, `FindResourceByNumber`) answers them natively, as Wiicompiled's `hle_lookup.c` (CC0):
  tables of more than 16 entries get a hash index over a copy of their bytes, compared again with the table at the
  first lookup of each retrace; a name found is checked in the live table, a name not found is trusted while the
  count and the first and last 64 bytes are unchanged, otherwise the table is walked and indexed again.
  `WP_NATIVE_LOOKUP=0` runs the game's walk, `=2` runs both and logs any difference: 983,040 lookups, 0 differ.
  The stall went from 417-454 ms to 93-103 ms (what is left is the scripts themselves, spread over many functions).
- The next frame took 175-180 ms on the GPU thread, 85 % of it in `decode_texture`: CMPR textures decoded the
  whole 4x4 block again for every pixel, and every format went through a switch per pixel. The decoder now picks
  the format once, decodes each CMPR sub-block once and each palette once per texture (unit test
  `test_texture_decoder_matches_reference` against a per-pixel reference, every format, odd sizes). That frame
  became two of 48 and 56 ms: the first is texture creation in the driver, the second a wait for a copy read back
  from the GPU (`complete_write_backs`).
- At 120 fps with the hidden window (`WP_HEADLESS=window`), the frame after the scripts created 178 textures of
  12 million texels in all: 14-15 ms decoding and 20-22 ms in `CreateTexture2D` (51-55 ms in all). CMPR is the
  Wii's form of BC1 (DXT1): 8x8 tiles of four 4x4 blocks, big-endian colours, the first texel in the high bits of
  each index byte. `cmpr_to_bc1` reorders the blocks, swaps the colours and reverses the 2-bit indices, and CMPR
  textures whose width and height are multiples of 4 are made `DXGI_FORMAT_BC1_UNORM` (8 times fewer bytes than
  RGBA8) unless textures are being dumped. That frame: decoding 2.8 ms, creation 10.1 ms, 28 ms in all.
  `test_cmpr_to_bc1_matches_decoder` decodes the blocks with the BC1 rules and compares them with the CMPR decoder
  (same formulas, so equal). Picture, frame 900 of `still.txt` at 60 fps: 0.04 % of the pixels differ by more than 8
  between BC1 and RGBA8, against 8.5 % between two RGBA8 runs (the game's own timing). `WP_BC1=0` keeps RGBA8.
- Zone arrival at 120 fps with the hidden window, two runs each, frames over 25 ms: with `WP_NATIVE_LOOKUP=0
  WP_BC1=0` (the new decoder still on) 380 + 50 and 372 + 50 ms; now 93 + 27 and 94 + 28 ms. Before the decoder
  change the second frame was 175-180 ms.
- Plain headless runs (`WP_HEADLESS=1`) present nothing, so the driver sends queued work to the GPU only when a
  copy is read back: they showed a 56-86 ms wait in `complete_write_backs` after the texture frame and at the start
  of an attraction that does not happen with the window. Measure frame times with `WP_HEADLESS=window`.
- Entering an attraction's lobby (scene 5) takes 80-91 ms in one frame, half of it with every guest thread waiting;
  the screen is black then. Starting the attraction (scene 4) is under 40 ms, except Power Bash on the `attractions`
  branch, where redrawing the bomb button took about 20 ms of a 60 ms frame.
- The pause menu showed no frame over 40 ms.
- What is left in the 93 ms frame is the zone's scripts (the callers of the lookups, `0x80234240` and below),
  spread over many guest functions, and about 15 % of waiting. Each poll of the interrupts read `steady_clock`
  (a slow `gettimeofday` in this MinGW) for the module list and copied a whole gamepad snapshot under a mutex
  after a `call_once`; the module watch now reads `FastClock` and `gamepad::connected` an atomic flag per slot
  (guest idle about 2 points higher in the heavy zone at 120 fps, 52-53 % -> 53-56 %).

## 60 fps

The main loop is paced by two periodic alarms in the timer manager at 0x804BA4D8 (0x70 bytes each): input at
59.94 Hz and frames at 29.97 Hz. It runs one logic step per input sample and skips the next render when it had
more steps than `frame period / input period`. `video.fps=60` (`WP_FPS`) writes the input period into the frame
alarm's pending period (0x804BA588), the same change as Dolphin's 60 fps code; the loop applies it by itself.
Three more things were needed:

- The game picks its render mode from `VIGetTvFormat`. Boot wrote PAL (1) to 0x800000CC even with `pal60=1`, so the
  game ran a 50 Hz mode and could not present more than 50 frames. A PAL console set to 60 Hz announces EURGB60 (5).
- Buffers copied again every frame (bloom and similar, about 39 copies per frame in the first cave) stay on the
  GPU. Reading them back to RAM held that scene at 42 fps. A buffer that was not copied in the last two frames is
  still written, so a one-off copy such as a snapshot reaches RAM. The photo (640x350, RGBA8) is taken into
  `0x8148DBA0`, a buffer an effect also fills every frame (640x456 halved, another format): a copy only counts as
  copied again when it has the size and format of the one before at that address. Without that the photo never
  reached RAM and the game saved stale memory, black with pink streaks, at 60 fps as well as 120.
- Movies (`Movie/*.mo`) advance one picture per rendered frame. While such a file is being read the frame alarm
  keeps the 30 fps period.

Measured in the first cave, D3D11: 59.9 to 60.0 fps at 3x and 6x.

## 144, 165 and 240 fps

`video.fps` also takes 144, 165 and 240. The game still runs 60 real frames; the rest are in-between images, at
most three a frame (`kMaxImages`), which is exactly 240. The output rate is the setting capped at the screen's
refresh rate (`pacing::capped_rate`, `output_rate`), and in-between images are made when that rate is 85 or more:
240 on a 144 Hz screen gives 144, 120 on a 90 Hz screen now gives 90 instead of plain 60. The options show
"240 > 144 (144 Hz)" when the cap applies. `plan_frame` rounds the images per real frame to whole numbers for
120 and 240, to halves for 90, and to 0.05 otherwise (2.4 at 144, 2.75 at 165), the phase carrying over between
frames as at 90. Unit tests: 600 frames at 144 give 1,440 images with 120 real frames shown, at 165 1,650.
Measured with the hidden window on the user's 240 Hz screen, `switch.txt` at the save spot: 143.9-144.8 fps,
164.8-164.9 fps and 239.8 fps, every frame with its images, 1.9, 2.0 and 2.2-2.3 ms per real frame for the images
(1.1 ms at 120), GPU thread 37-44 % busy.

The user got 210-216 fps at 240 in dialogues, and `pause.txt` with the hidden window gave the same. Every real
frame had its three images (`replay` line: 60 frames, 60 with images, 0 late), but about 27 images a second were
dropped by `service_deferred`, which shows only the newest of more than two images already due. The GPU thread
looks at the queue of images between parsing commands, and when it has nothing to parse it waited on its condition
variable for 1 ms: that wait lasted up to 11 ms, about 75 times a second (MinGW's timed wait is not precise), so in
light scenes, where few commands wake it, the images piled up. The wait is now a high-resolution waitable timer up
to the next image's time (0.1 to 1 ms), as PokePark 2 Wiicompiled's `wait_until` (`gx_frames.c`, which shows its
images from a thread of their own). Same scene: 239.6-239.8 fps, images 2.8 to 5.5 ms apart instead of 0.1 to 14;
144 fps 6 to 8 ms apart, 120 fps 7.6 to 9 ms, 60 fps unchanged.

- Look-alikes (user report: in a minigame the red circle under the Pokémon jumped slightly to the right at 240 fps;
  no capture, not reproduced headless): `pair_runs` gave each model the nearest unpaired one of the last frame,
  however far. When a copy appears or another leaves, a circle was paired with its neighbour and blended halfway
  between them on the images in between. Like the rival recompilation's `same_object` (`gx_frames.c`), a pair is now
  only kept when the model moved at most a tenth of its distance from the eye (after the camera's own motion, when
  known), and only for keys drawn more than once, the only ambiguous case; refused ones are drawn where they are.
  The `runs` log line counts them ("look-alikes too far to pair"): 0 a second walking at 240 fps, 0 to 3 while
  dashing (`run.txt`, `dash.txt`).
- Teleports (the same report, found with the user's F9 capture): it was Power Bash. The target's disc and its red,
  orange and white rings are single models parked at x = -50 in view space (off screen, left) and moved to x = 0
  under the target in one frame, then back; with one copy only, the pair was never checked and they slid in and out
  on the images in between. A model drawn once is now refused too when it moved more than 0.75 of its distance from
  the eye (`kTeleportStep`); the rings jump 0.8 to 1.3, Pikachu's fastest strikes up to about 0.7. Logged as
  "teleports" on the `runs` line: 2 to 18 a second in Power Bash, 0 in the park (`dash.txt`).
- `WP_RECENT_AT=s1,s2,...` saves the bug recorder's images (as F9 does) at those seconds after start, for headless
  runs (with `WP_BUG_RECORDER=1`).

## Presenting without waiting for the display

At x6 and 240 fps the user's log (fullscreen, 240 Hz screen) showed 178-183 fps in the save spot, while a hidden
window run of the same scene (same 21 million vertices and 29,000-38,000 indirect draws a second) held 239.8 fps. GPU
timestamps in the hidden run: replays 415-446 ms a second, copies 56, recorder 25, the rest presenting and idle.
The swapchain was flip-discard with 2 buffers and no tearing flag, so `Present(0, 0)` still went through the
compositor's queue and could block the GPU thread on a real screen. It now has 3 buffers and, when
`IDXGIFactory5::CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING)` says so, `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`
and `DXGI_PRESENT_ALLOW_TEARING` when vsync is off (PokePark 2 Wiicompiled: "presenting never waits for the
display"). Fullscreen is a borderless window, which tearing needs. The log says which way it presents.

## 45 and 90 fps

- 45 fps (`video.fps=45`): the frame alarm gets 4/3 of the input period. The main loop skips a render when a frame
  ran more logic steps than `frame period / input period` (0x8002cfd0, an integer division), which is 1 here while
  every third frame runs two steps, so the game fell back to 30 fps. Once the timer manager has armed the alarm at
  4/3 (0x8000efa0), its period at +0x38 and its pending period at +0x40 are both set to twice the input period plus
  one tick: the check then allows two steps, the alarm keeps firing at 4/3, and nothing re-arms it since both fields
  agree. The skip check is the only reader of +0x38 that uses the result (0x8000f1e0); any other setting writes
  another pending period, which re-arms the alarm. The logic still runs 60 steps a second, so things move one, one,
  then two steps between images.
- 90 fps (`video.fps=90`, Direct3D 11, a screen of 85 Hz or more): the 120 fps interpolation with images every 2/3
  of a game frame. For a game at 60 fps the images fall 2/3 of the way to a frame, then 1/3 of the way to the next
  one followed by that frame: every other game frame is not shown. `pacing::plan_frame` carries the place of the
  next image from one frame to the next. It starts again on a shown frame whenever the images per frame are a whole
  number (120 fps, or 90 fps with 30 fps content), and after a frame that got fewer images than planned.
- Headless at 3x in the first zone: 45.0 fps at 45. At 90 every game frame got its image, and the game's own rate
  matched 120 fps in runs made one after the other.

## Boot hang in `__AI_SRC_INIT`

0x802b5290 times the audio sample counter with interrupts masked and retries until the measure is plausible. The
quick polls added for prompt alarm delivery skipped `audio::update()` for 4096 polls at a time whenever an alarm was
overdue during that function, so the counter never moved in time and about one boot in three hung on a black screen.
The quick-poll allowance is now renewed only by a poll that finds interrupts unmasked.

## Tiny draws in the open zones

The first open zone sends close to a million draws a second, nearly all under 16 vertices (grass, foliage), and
most of them change only a matrix in between. Recomputing the pixel-shader constants, textures and samplers for
each one held the GPU thread at about 52 fps whatever the resolution. `render::draw` now keeps a serial of the BP,
konst and XF control register writes (`register_serial`): when it, the texture epoch and the scale are unchanged
since the previous draw, the vertices join the pending batch directly. Splitting the vertex work of one draw
between threads gained nothing, since the draws are too small. Measured: 59.9 to 60.0 fps at 3x and 6x.

## Pointer, shake and options menu

- The mouse and the gamepad no longer aim all the time: the pointer follows the mouse while Ctrl is held
  (`keys.pointer`) and the right stick while L3 is held (`pad.pointer`), both remappable.
- A sharp jolt of a gamepad with a motion sensor (more than 0.9 g away from rest) holds the Wii Remote shake for
  250 ms.
- Shakes, swings and the Power Bash bursts follow the game's own input clock, not the real one: the hook on
  `KPADRead` (`0x802EB490`, called once per input alarm tick and channel by the pad poll `0x800333B0`) counts the
  game's reads, and the emulated remote's motion time is that count in 60ths of a second, eased forward over the
  measured gap between reads (never past the next read). When the game lags, its 60 Hz input alarm loses ticks, so it
  reads the remote fewer times a second and slows down. The motion used to keep the real clock, so each read saw a
  bigger slice of the wave and shakes were lost. Measured with 40 ms of extra work per frame at 30 fps (shake held,
  sign changes of the newest acceleration per 100 reads, empty reads counted): before 18.3 without lag and 10.6 with
  it; now 20.0 and 19.8, the exact 6 Hz rate.
- Friendship portals: the score is the team's power times the number of shakes, both computed by the zone's script
  (`evFdXXXX.fsb`), not by the executable. The time is 900 game steps (15 s) whatever the frame rate. A shake is four
  hits in order of the gesture scripts `PdPtC` (y above 0.1 g), `PdPtD` (y below -1.1 g) twice, then `PdPtC`
  (`scPark.fsb`, run by `PadPatternRecog`, commands at `0x80034EA0`): one per period of our wave. A player with every
  friend was stuck at 47,700 at the beach, which fits a team power of 530 times the 90 shakes a 6 Hz wave gives, so the
  50,000 of the "Portal Pros" trophy were out of reach. The wave is now 7.5 Hz: counted with the game's own recogniser over 900
  steps, 89 to 92 shakes before, 112 and 113 after, the same at 30 and 60 fps.
- F1 opens the options menu (see "Options menu, play time and performance overlay"). F10 no longer does anything.
- The title screen and cutscenes are pre-rendered 30 fps movies, so they stay at 30 fps (see "60 fps").
- Discord shows the game when `system.discord` is on and `discord_application` in the game description holds an
  Application ID; it talks to the local client over its IPC pipe and retries every 15 s.

## Cheats

- Taken from the rival recompilation's `hle_modifiers.c` (CC0), its USA addresses matched to PAL by the sizes of the
  25 functions around each (one match each): `GlobalManager::Get` `0x80074C10`, `KineticEnergyControl` movement update
  `0x800A9300` (hooked), the chase action's step `FieldAIActionChallengeChase::virt0x14` `0x801E1B80` (hooked).
- Berries (`cheats.berries`, `cheats.prices`): the save data (`GlobalManager::Get()` +0x48) keeps them at +0x1474
  (305 in the test save, as the game shows). In the park, each frame's change is scaled by the gain or the price
  percentage and written back, at most 99999.
- Chase speed (`cheats.chase_speed`): the accessor a chase step is given counts as chased for 4 movement updates;
  for those its energy's target speeds (+0x28, +0x2C), top speed (+0x30, unless negative) and rates (+0x38, +0x3C)
  are scaled for the update and put back after.
- The player (table `0x8044BB9C`, Pikachu at `0x80B3EEE4` in the park; the team's other playable has the same table)
  does not go through the movement update: its body (+0x9C) keeps the position at +0x8, already moved for the frame
  when the game hands it to its set-position step (`0x800C3FC0`, hooked; found with `WP_WATCH` on that position in a
  `WP_TRACE_CALLS` build). The non-player callers of that step keep their own tables.
- Running speed and jump height (`cheats.run_speed`, `cheats.jump`): the step from the position left by the previous
  call is scaled (sideways by the speed, upward by the jump; falling is left alone) and handed on through a copy on the
  stack, so the game's collision still applies. Steps over 3 units (warps, scene changes) are not scaled. Headless:
  walking 0.32 to 0.70 a frame at 200 %, jumps 7.56 to 15.1 units at 200 %, landing back on the same ground height.
- Damage (`cheats.damage_dealt`, `cheats.damage_taken`): `LifeModuleImpl` subtracts f1 from its +0x8 (`0x800B01C0`,
  hooked, matched from the rival's USA address like the others). The player's life is its accessor's (+0xC, table
  `0x8044B0D8`) +0x60, as in the rival; any other life losing points was hit by the player. Not seen in a battle in
  headless runs (none in the test scripts): each scaled hit is logged under `cheats` to check it.
- Hard mode (`game.hard_mode`): in the park scene only (not attractions or their lobby), damage to the player is
  multiplied by 1.5 and damage to any other life divided by 1.5, and a Pokémon whose life was hit in the last 1800
  park frames, or that is being chased, has its movement energy scaled by 1.25 like the chase cheat. A non-player
  Pokémon's accessor (table `0x8044F330`) keeps its `LifeModuleImpl` (table `0x80445E40`) at +0x64, the player's at
  +0x60 (found by scanning the movement update's r4). While it is on, every cheat reads as 100 % and does not lock
  achievements. Headless: attacking in the plaza hit a breakable object (life 5, 5 became 3.33); no real battle was
  reached, so the speed-up was not seen.
- Fly camera (`keys.fly_camera`, F6): in the field camera hook, after the game's own update, the eye starts where the
  game's is and turns with the mouse (pitch within 1.5 rad); move keys go along the look, Space and C up and down, 20
  units a second (4 times with Shift; Pikachu is about 4 tall). The game's eye and target are put back before its next
  update, as for the orbit camera, so its own camera keeps following Pikachu. While flying and the hook runs (the
  300 ms driving window) game input reads nothing. Space and C, not E and Q, so it is the same on AZERTY.
- Flying down along the look went under the cliffs and the sea (surface near y -75 by the ice beach, where the eye
  sees the sky's lower half mirrored, then grey): each step now probes the ground from the step's length above the eye,
  so a floor crossed in that step lifts the eye back on it (walls stay open), and the eye stays above y -70.
- User report: the fly camera "teleported" when an obstacle stood between it and the Pokémon, and when flown far.
  The eye and target written by the hook are not what the picture uses: `0x80019B20` (hooked as `CameraView`, called
  later through `0x8001A090` with the target at +0x28 and the eye at +0x0C) builds the view from them and keeps the
  final eye at +0xCC, the final target at +0xD8 and the view matrix at +0x48. When the camera follows someone (+0xB8,
  -1 for nobody) it casts the field collision from the followed position to the eye and, if met (+0xE8 set to 1), puts
  the eye at the point met. Flying backward out of the town, the final eye stayed on the hill's edge at 384, 49, 308
  while the target went on to 567, 92, 376, so the view turned around and seemed frozen on a tree. While flying,
  `CameraView` on the flown camera now runs with +0xB8 set to -1 and put back after: the final eye follows the fly
  eye through the hill and past it (headless run, 22 seconds backward from Pikachu in the town).
- A change of camera object while flying only starts the flight over from the game's eye when the game's target moved
  more than 40 units (a new place), not on every change. The fly and orbit steps use one game frame (1 / 59.94 s)
  instead of the real time between updates, which came 11 to 25 ms apart and made the turn vary by -35 to +45 %.
- On a gamepad it is only turned on from the keyboard key or the Cheats tab's button, as the user asked; the sticks,
  triggers and RB are read straight from player 1's pad, since the game's input is blocked.
- R3 put the pad's pointer back to the centre and showed it even when not aiming, so pressing it quickly flashed the
  aiming cursor; it now only recentres while aiming.

## Options menu, play time and performance overlay

- Auto internal resolution (`video.scale=0`, the default): `scale_for_screen` takes the monitor's display mode (real pixels: the game is not DPI aware, so `rcMonitor` would be shrunk by Windows scaling) (the
  primary one at start, then the window's), fits a 16:9 picture in it and returns `ceil(1.25 * size / logical size)`
  across (640) and down (456), the larger of the two, 1 to 6: 4 at 1080p, 3 at 720p, 5 at 1440p, 6 above. A first
  version measured the picture's box in the window every frame: at start, while the window went fullscreen and the
  canvas margins settled, it moved 3, 2, 1, 4, 6, 5, 6, 4, 1, 4 within three seconds, rebuilding the targets each
  time. At 3x on a 1080p 16:9 screen the picture is drawn 1920 wide for 1920 pixels, so `pixel_smooth` (16 taps over
  each screen pixel) has nothing to average across and edges stay jagged; the user saw the difference with 4x (1.33
  across, 1.69 down) but none between 4x and 5x, hence 1.25. In the menu Auto takes the place of the scale it picks
  (Native, 2x, 3x, Auto (4x), 5x, 6x), as the user asked. OpenGL uses 4x for Auto.

- The F1 menu is drawn on the CPU into one image (`options_render_stb.cpp`, on the shared canvas of `canvas.cpp`) that
  the renderer shows over the game. Its size follows the window height: `unit = clamp(height / 40, 14, 40)`, the panel
  is 60 units wide, and its orange edge, `max(3, unit * 3 / 5)` pixels, is the outline polygon drawn once offset in
  orange and once in place in the panel colour. Tabs sit in a column on the left, skewed by 12 degrees; rows on the
  right, then a help line and the key hints.
- The key hints follow `input::gamepad_in_use()`: on a gamepad they name the buttons of `gamepad::shown_family()`
  (confirm is East and close South on Switch, as `gamepad::menu_buttons` reads them; PlayStation cross and circle are
  drawn as shapes), and "select" is added only on rows that need a press (key, button and action rows).
- Palette: panel `#F8F8F6`, orange `#F27D0C`, ink `#3B3531`, selected row `#FFEBD2`, red marker `#E2343B`.
- Font: Nunito ExtraBold and Black (SIL Open Font License, `third_party/fonts/nunito`), embedded in the executable with
  `.incbin` so the menu looks the same everywhere. The performance overlay uses Consolas, or DejaVu Sans Mono.
- Tabs: Screen, Game, Sound, Controls, Language, Advanced. The Controls tab's first row switches between keyboard and
  gamepad bindings and is back on the keyboard each time the menu opens. Each row's help text is `help.<key>` in
  `ui_text.cpp` (see "Controls" for the key and button rows).
- Play time: counted while the game runs, saved as `play_time=<seconds>` in `game/stats.ini` every minute
  and on exit (written to a temporary file, then renamed), shown in the Game tab.
- Gamepads keep working while the window is in the background; the keyboard and the mouse count only while it has the
  focus.
- Performance overlay (F2, `keys.overlay`, or the Advanced tab): levels minimal, standard and full, in any corner, a
  margin of 1.4 % of the window width away from the edges. F2 does nothing while the menu waits for a key. Screenshots
  read the game frame, so neither the overlay nor the menu shows in them.
  - The GPU thread publishes the figures once a second from its statistics block in `gx.cpp`. CPU, GPU and RAM come
    from a sampler thread that runs only while the overlay is on: the GPU counters can take tens of milliseconds to
    read, which would hold a frame back on the GPU thread.
  - CPU %: the whole system (GetSystemTimes). Game: the share of the second a game thread was running (100 minus the
    guest idle share; the host thread's own time is useless, it spins while the game idles and read near 100 at a
    steady 60 fps). GPU thr.: the share of the second the GPU thread was not asleep on an empty queue, so time blocked
    in the driver counts. Either one near 100 is the limit. There is no real-frame-rate line any more.
  - GPU %: the busiest adapter's 3D engine (PDH `GPU Engine(*engtype_3D)`), the figure Task Manager shows. GPU ms: this
    process's share of that engine times the shown frame time. A timestamp pair around a frame would also count the
    idle gaps between the game's command bursts.
  - VRAM: this process's local video memory (IDXGIAdapter3, Direct3D 11 only). RAM: the process's working set.
  - Late/s: real frames shown with no image interpolated before them, at 120 fps.
  - Temperatures are left out: Windows has no common way to read them without a vendor library or a driver.
  - On Linux and macOS the system figures show a dash.

## Controls

- What each Wii Remote button does, held sideways (always the case in PokÃ©Park 2), from the tutorial texts in
  `Message/EU_English/Fd0801.msbt`, `Fd0101`, `Fd0102` and `Fd0302`. Their button icons are MSBT tags of group 2:
  2.0 the + Control Pad (move), 2.1 call or switch a partner, 2.2 turn the view to where Pikachu faces, 2.4 open the
  PokÃ©Park Pad, 2.5 take a Photo, 2.6 the 1 button (tap: Dash; hold then let go: Thunderbolt), 2.7 the 2 button (jump,
  talk, pick up, confirm). Shaking the Wii Remote uses Iron Tail, and Shake Sprint during Chase. Checked in game
  with the keyboard: + opens the Pad and âˆ’ takes a Photo.
- Default keys (US positions, moved to the local layout by `local_defaults`): 2 = Space, Enter; 1 = left click,
  Backspace; shake = right click; A = E; B = C; + = Tab; âˆ’ = P; HOME = H; tilts = J, L, I, K; swing = wheel, T, G;
  pointer = Ctrl. The number row is left free: on AZERTY its keys write `&` and `Ã©` and cannot be reached while
  playing.
- `upgrade_bindings` runs once at start. It first moves US letters to the local layout (`unlocalized`), then, while
  `input.bindings_version` is below 2, gives the new default to every action whose stored keys are exactly its old
  default (US or local letters), unless one of the new keys is held by an action that keeps its keys: one the player
  changed, or one held back this way, repeated until nothing changes (with E on another action, A keeps Enter, Space
  and left click, so 1 and 2 keep their old keys too). Then it stores version 2, so a player who later puts an old
  default back keeps it. `pad.*=auto` becomes the real default.
- The mouse aims only while the pointer key is held, so it never points by accident. While it is held, a mouse button
  bound to 1 sends A: on a Wii, A clicks what the Wii Remote points at, and 1 would go back.
- Gamepad bindings (`padmap`): each action holds combos, a combo being a bit mask of `Physical` buttons that must all
  be held. Text form: combos separated by `,`, buttons of a combo by `+`, in `Physical` order; `none` is no button;
  `auto`, an empty value or only unknown names give the default. Defaults depend on the grip:

  | action | sideways | upright |
  |---|---|---|
  | a | north, right_shoulder | south, right_shoulder |
  | b | right_trigger | east, right_trigger |
  | one | east, west | west |
  | two | south | north |
  | plus / minus / home | start / back / guide | same |
  | shake | left_trigger | same |
  | swing up / down | left_shoulder+dpad_up / left_shoulder+dpad_down | same |
  | tilts | left_shoulder+right_stick_left / right / up / down | same |
  | pointer | left_stick | same |

  A combo that is a strict subset of another combo held at the same time does nothing, so LB + D-pad up swings
  without also pressing what the D-pad alone is bound to. The defaults are explicit button lists, so a rebinding
  now works in the sideways grip too (the old code dropped every custom A/B/1/2/+/âˆ’/HOME button when sideways).
  Giving a button to an action in the menu removes it, as a single-button combo, from the other actions.
- The gamepad pointer exists only while the pointer combo is held, and starts from the centre of the screen.
- Button names (`control_names`): the gamepad worker records the family of each pad from `SDL_GetGamepadType`
  (Xbox One/Series, Xbox 360, PS3, PS4, PS5, Switch Pro and Joy-Con; anything else counts as Xbox) and publishes the
  family of the last pad whose buttons went from released to pressed, or of the first one connected. Without a pad,
  or before the worker runs (tests), names are Xbox ones. Switch face buttons are named by position: the bottom one
  is B. D-pad and right stick directions, PlayStation shapes and Switch stick presses are translated labels.
- Key names: mouse buttons, the wheel and keys that write no character are `key.<name>` labels; the numpad is
  `key.numpad` and the symbol; other keys show the character this keyboard layout writes (`MapVirtualKeyW`,
  `MAPVK_VK_TO_CHAR`), so `&` on AZERTY. An empty binding shows an em dash. `settings.ini` keeps the English names.
- Help lines: a key row shows `help.keys.<action>`; a gamepad row shows the same text, except motions
  (`pad.motion_help`) and the pointer (`help.pad.pointer`). The row being captured shows how to capture instead
  (`help.keys`, `help.pad.capture`): the help area holds two lines, too few for both.

## Installer

- `tools/make_setup.py` makes `build/dist/WondersBeyondRecomp-Setup-Windows.zip`: Python 3.12.10 from its NuGet package and
  the Tcl/Tk part of the python.org installer (both checked against a SHA-256), the scripts of `installer/`,
  `installer/sources.zip` and `Setup.exe`. `sources.zip` holds the files
  `git ls-files` lists for the engine, the recompiler, `game`, `third_party`, `tests` and
  `tools/fetch_sdl.py`. Nothing of the disc is tracked, so nothing of it is in the zip.
- Why a zip and scripts: Smart App Control refuses an unsigned installer executable, and nothing of ours is signed.
  Every program in the zip but the launcher is signed by the Python Software Foundation; `make_setup.py` stops if one is not, which is
  why pip, Tix and the nmake helper are left out.
- `python/Setup (if blocked).exe` is `pythonw.exe` under another name, which keeps its signature, in the folder of Python so that the root of the zip only shows `Setup.exe`.
  Its `._pth` file gives it its module folders and turns `site` on, and `site` imports `installer/sitecustomize.py`, which
  opens the window when the program is not named `python*`. Its icon in the file explorer is therefore the one of
  Python; the window and the taskbar show the game icon.
- `Setup.exe` is `installer/launcher.c`, built by `make_setup.py` with the game icon: it only starts
  `Setup (if blocked).exe`. It is the one program in the zip without a signature, so Smart App Control may refuse it
  on a PC that has it on; the signed program beside it is the way in there.
- Install steps (`installer/steps.py`): unpack the sources, download the tools that are missing (nodtool, CMake, Ninja,
  MinGW, each checked against a SHA-256), verify and extract the disc, check that it is `S2LP01` or `S2LE01`
  (which sets `WP_GAME_VERSION` for the recompiler and CMake),
  `tools/fetch_sdl.py`, `recompiler/recomp.py`, `recompiler/dsp/recomp_dsp.py`, configure, build, copy the game and its
  DLLs to the install folder, add the shortcuts. Any other disc is refused after extraction and its files removed. The
  bundled Python runs the scripts, so none is downloaded.
- A disc image that Redump does not list is accepted: WBFS and other trimmed copies never match, and nodtool marks
  that line with the same cross as a real checksum error. Only a cross on another line refuses the image.
- The MinGW package is a self-extracting 7z archive. `tar.exe` of Windows unpacks it, so that unsigned program is
  not run where Smart App Control could refuse it. The `tar.exe` of Windows 10 and of older Windows 11 builds has no
  LZMA ("LZMA codec is unsupported", a Reddit report on v0.3.1): when `tar.exe` fails on an `.exe` archive, the setup
  starts that archive with `-y -o<folder>` instead, which unpacks it silently (tested with a failing `tar.exe`).
  Windows 11 22H2 has Smart App Control but not yet the LZMA `tar.exe` (23H2): with Smart App Control on, the
  fallback can be refused there, and updating Windows is the way out.
- The game reads its files relative to the working folder, so the executable is copied to the install folder itself
  and the shortcuts set that folder: a double click on it works too.
- The window (`installer/setup.py`, tkinter) only installs: disc, folder, shortcut, progress, in English. The log is `logs/install.log` in the install folder.
- The default folder is `%LOCALAPPDATA%\WondersBeyondRecomp`, or the system drive when that path has accented
  letters. Paths with them are refused, MinGW and Ninja being unreliable there.
- No resource compiler: `windres.exe` of the downloaded MinGW is refused by Smart App Control. `engine/cmake/icon.cmake`
  reads the `.ico` at configure time and writes a source file whose assembly lays out the `.rsrc` section (icon group
  1 and its images), which the linker takes as the resources of the executable.
- The previous installer (`launcher/`, a single executable with settings pages, with `tools/make_appimage.py` and
  `tools/make_offline_pack.py`) was removed on 2026-11-12; it is in the history up to commit 547ea1e.

## RecompLauncher

- `recomplauncher.json` (repository root) is copied by `make_setup.py` to the top of the setup zip. RecompLauncher
  unpacks the release into its own folder, so the setup bundle is also the install folder there.
- Setup step (`prepare`): `python/pythonw.exe installer/setup.py --prepare --game=<disc>` runs the same
  `steps.Install` as the window, into the bundle's folder, with no shortcut (`menu=False`), and prints
  `progress <0 to 1> <step>` lines; it exits with 0 once the game is built, else 1 after printing the
  log path and the reason, plus `wrong-input game <reason>` when the disc is damaged or another version. `pythonw` opens no console window and its output still reaches the launcher through the pipe. The script
  path comes first: `Setup (if blocked).exe --prepare` would read `--prepare` as an option of Python itself.
- The launcher runs `prepare` again after every update. It answers `progress 1 Already built` when the build matches
  `installer/sources.zip`. `done` and `keeps_copy` in the manifest let the launcher rebuild from `game/extracted`
  without asking for the disc image again; it leaves out the argument that holds `{game}`, hence the single `--game={game}`.
- The launcher sets `RECOMPLAUNCHER=1` and brings the updates itself, so the game does not look for one there.
- `WP_VERSION` and `WP_BUILD` are given only to the files that use them: as definitions of the whole engine, each new
  version compiled all of it again.
- Only the sources that changed are written again, so Ninja keeps the other objects: the same small update took
  2 min 56 s before and 19 s now. `game/extracting` exists while the disc is being read, so an extraction cut
  short (launcher closed, power cut) is started again instead of being taken for a complete one.
- Start: `python/pythonw.exe installer/setup.py --start` with `WP_ROOT` set to the install folder. It starts
  `pokepark2.exe` (any further arguments passed on), waits for it and returns its exit code, so the launcher sees
  the game's run; the game makes `WP_ROOT` the working folder before reading anything (`main.cpp`), since every path
  it uses is relative. `AllowSetForegroundWindow` lets the game's window come to the front.
- Updates: an update unpacks the new release over the folder, which replaces `installer/sources.zip`, but the game
  is built on the player's computer and the launcher's documentation does not say that it runs the setup step again.
  Each build (setup window, `--prepare` or the step below) ends by writing the SHA-256 of `sources.zip` to
  `build/sources.sha256`. `--start` compares it with the `sources.zip` in place: when they differ (or the file is
  missing, as for a build made by v0.2.0 or older) and the disc files are already extracted, a small window
  ("Update", same look as the setup) runs the same steps as the setup without the disc image, then starts the game.
  Cancelled: exit code 3; failed: the error and the log path, then, if the old `pokepark2.exe` is still there (it is
  only replaced at the very end), an offer to start it for now, else exit code 4. `exit_codes` in the manifest gives
  the launcher a message for 3 and 4 (the game itself only returns 0 or 1).
- Tested on a folder unpacked from the setup zip like the launcher does: `--prepare` from the disc image 2 min 43 s,
  then `--start` with the same sources starts the game at once (0.2 s, no window); after a change to `sources.zip`,
  `--start` rebuilt (about one minute, the tools and disc files already there), wrote the new digest and started the
  rebuilt game. The window was checked with a fake build.
- Players who installed v0.2.0 through the launcher get the new manifest with the update, so their first start
  after it rebuilds once, unless the launcher already ran the setup step.
- Settings: the launcher edits `game/settings.ini` key by key (`video/scale`). The game now writes each section once:
  `system.idle_sleep` and `video.custom_textures` sat apart in the option list and made a second `[system]` and
  `[video]`. Reading is unchanged.
- `dumps`: CRC32 a9bf13d3 is the Redump entry "PokePark 2 - Wonders Beyond (Europe) (En,Fr,De,Es,It)" as nodtool
  1.4.4 matched it on the user's disc (redump.org did not answer); the size is left out, not checked against Redump.
- The launcher's frame rate choices go up to 240 and its picture shape choice sets `video.aspect` as well as
  `system.widescreen` (16:9, 16:10, 21:9, 32:9, Fit window, 4:3).
- A folder built in one place and then moved (a friend built the v0.2.0 zip in Downloads, then put it in
  `C:/Recomp Library`) stopped the setup at the configure step: CMake refuses a `build/out` whose cache names another
  source folder. `configure` now reads `CMAKE_HOME_DIRECTORY` in `build/out/CMakeCache.txt` (`built_elsewhere`), and
  when it is another folder, notes it in `install.log`, deletes `build/out` and configures again. Tested by moving an
  installed folder and running `--prepare` in the new place: 94 s, game rebuilt.

## Color settings

- Screen tab: brightness, contrast and gamma from 50 to 150 %, saturation from 0 to 200 %, in steps of 5, 100 % being
  the original picture (`video.brightness`, `video.contrast`, `video.saturation`, `video.gamma`). "Original colors"
  (`video.colors_reset`) puts the four back to 100. Values outside the ranges in a hand-edited file are clamped.
- The present shaders (`adjusted` in `kPresentShaderSource` for Direct3D 11, `kPresentFragment` for OpenGL) apply,
  in this order: contrast around mid grey, brightness as a factor, saturation toward the Rec. 709 luma, a clamp to
  0..1, then `pow(c, 1 / gamma)`. Direct3D 11 reads the four values from a 16-byte constant buffer on slot b0, which
  every game draw batch binds again for its own constants. With smoothing on, the step runs after the 4x4 average.
- The F1 menu and the F2 overlay are drawn after that pass, so they keep their colors.
- F9 reads the game frame before presentation, so `color::apply` runs the same steps on the CPU before the PNG is
  written. The headless frame dumps used by the tests stay unadjusted.

## Free camera

- The view in the field comes from a camera of the class whose vtable is at `0x80435278`; its update (slot 7,
  `0x80024EE0`) writes the eye at +0x0C, a copy at +0x18 (from the base update `0x80019B00`) and the target at +0x28.
  `CameraDolly` (`0x80434210`) also runs but does not drive the picture. Pikachu's moves follow the shown eye, so
  turning it is enough for walking toward the screen's direction.
- The update reads its previous eye back, so the eye written by the free camera is swapped for the game's own one
  before each call; without that the game camera spins.
- `hook_functions.csv` (address, name) makes the recompiler rename the original body to `f_hooked_<address>` and emit
  a wrapper calling `game::hook(name)` with the original. `FieldCameraUpdate` runs the original, then
  `free_camera::Orbit` keeps its own yaw and a pitch offset over the game's distance and elevation (elevation kept
  between -0.2 and 1.3 rad). It starts from the game's view, and starts over when the camera object changes, after
  half a second without updates or when the target jumps more than 40 units. Wii B eases it back to the game's yaw.
- Mouse: raw input on Windows, relative mode with SDL. The cursor is held at the window's center while the free camera
  drives the view and the window has focus, the F1 menu is closed and neither Ctrl (`keys.pointer`) nor the mouse
  motion key is held. 0.0016 rad per count at 100 % (0.004 was found too fast); the stick turns 2.6 rad/s sideways and 1.6 rad/s up and down at
  100 %, with a 0.2 dead zone. Settings: `camera.free`, `camera.mouse_speed`, `camera.stick_speed` (10 to 300 %),
  `camera.invert_y`.
- `audio.volume` goes from 0 to 300 % and the output is multiplied by a 300th of it: 100 % is a third of the game's
  own level, which was found too loud, and 300 % is that level, so no value can clip.
- The game aims about 4.1 units above Pikachu, but its target trails him by up to 8 units; seen from another angle that
  lag puts him off center. The free camera asks for the followed position the same way the update does (`0x8001A610`
  for the handle, `0x800C6710` for "none", `0x800C5D80` for the position, `0x800C64C0` to release it, called from the
  hook on a scratch frame below the stack pointer) and aims 4.1 units above it, only the height being eased. Its eye
  and target are swapped back for the game's own before each update.
- The eye stays 1.5 units above the ground. The game's camera has a vertical probe, `0x800277B0` (point, reach
  above in f1, reach below in f2, true when the field collision is met); the point met is then read from the
  collision manager (`0x80076E90` returns it, `0x8012FE60` returns the point). The hook probes from 3 units above
  the higher of eye and target down to the clearance below the eye. The collision only covers where one can walk:
  past its edge (toward the sea on the beach) the height of the followed character's feet stands in for the ground,
  or the slope from those feet to the last ground found on the way to the eye (three samples) when that is higher.
  The same collision is then asked along the segment from the target to the eye (`0x8012DD40`: manager, start,
  start again, extent, 1, 0, 0, 0): what it meets brings the eye 1 unit in front of it, never closer than 2 units,
  and the eye eases back out afterwards. Scenery drawn without collision can still be entered.
  While the player pushes down the orbit's pitch stops at the ground (`Orbit::rest_on`), so pushing up answers at
  once.
- The lowest height allowed for the eye is eased (16 per second upward, 8 downward) instead of applied at once. The
  probe under the eye meets rocks, ledges and wall tops from one frame to the next: with a low camera turning near
  them, the eye jumped up to 5 units up or down in a single frame (83 jumps over 0.4 unit in a 2.5 minute walk on
  the beach with the camera spinning 0.45 rad under the game's pitch; 36 after, the largest 1.5, each one a step of
  the easing). On a slope the eased height trails by speed / 16, under the 1.5 clearance up to about 20 units a second.
  The test used two temporary switches (a camera log line, a forced spin) that are not kept.
- Not seen yet in game: scenes that move this same camera themselves would be overridden too.

## Attractions

Each of the four attractions gets its own controls, chosen by `game/attractions.cpp` and applied by the engine
(`wp/attraction.h`, `engine/src/input/wiimote.cpp`, `input.cpp`). The approach and the dance tables come from
PokePark-2-Wiicompiled (CC0, USA disc), mapped to PAL by function size patterns.

- PAL addresses: `SceneManager::Get` `0x80074A90`, `EndScene` `0x802076A0`, `AddSceneParameter` `0x80207730` (hooked),
  the scene picker `0x80210F80` (hooked, r3 = scene), `SceneManager` run begin `0x802073E0` (hooked), the dance frames
  `0x801B8230` and `0x801B8910` (hooked, r3 = the dance), the dance judgement `0x801B9950` (hooked) and the
  `"AttractionId"` string `0x8045394C`. Scenes: 0 park, 4 attraction, 5 lobby. `AttractionId` 0 to 3 = Cake
  Contraption, Dance Inferno, Power Bash, Flight of Fancy. The mode is set in scene 4 only.
- `WP_ATTRACTION=n[,seconds]` (1 to 4) adds the parameter and ends the park scene once the park has run that long,
  which opens the attraction's lobby. `WP_DANCE_AUTO=1` plays the dance's moves by itself (tests).
- Cake Contraption: the mouse aims without the pointer key and its buttons stay as bound; on a pad, the left stick
  aims (the right stick and the gyroscope do not, the player found them awkward there), and 2 or B (pad south, RT)
  also press A. The pad takes the aim while the left stick is pushed past 0.2, or once its pointer has moved 0.03 (of
  the half screen) since the cursor last moved; the mouse takes it back as soon as the cursor moves.
  The pad's motion sensors are not passed on there: the game ignores the pointer unless the remote lies flat toward
  the screen, so the remote is kept level whatever way the pad is held.
- Power Bash: targets come up in front of Pikachu and a shake strikes them (PERFECT or GOOD by timing); bombs marked
  A must be dropped with A instead, striking one stuns Pikachu, and a strike is ignored while Pikachu recovers. Each
  press of `keys.shake_left`, `keys.shake_right` (Q/E, LB/RB) or `keys.shake` gives a 120 ms back-and-forth shake
  (four 30 ms bursts of 2.5 g on all three axes, alternating): a single 30 ms burst was often lost (24 strikes against
  33 for presses every 350 ms). While the pad is being shaken (`kMotionShake`, set by a jolt and held 250 ms) the
  same shake goes on without a break, from the first jolt; the pad's raw motion and the generic shake wave are not
  passed on there, since the game recognised a real shake late. 2 (Space, pad south) is A, the bomb.
- The A drawn by the bombs is `AtAButton00.tpl` (CI8 57x56, layout `MnAtBomAButton`, in the same `MenuAttraction`
  archive). While Power Bash runs (checked from the `SceneManager` run begin hook), the 33x33 middle of its disc is
  repainted row by row with the disc's colour near its edge, then the bomb key is drawn in the letter's colour: the
  key's name, a PlayStation shape, or a space bar symbol for Space (used on the dance icons too).
- The archives holding the dance icons and the bomb button are found by searching guest RAM for the file name,
  4 MB a frame (MEM2 then MEM1, then again a second later if absent). Searching all 88 MB at once took a 58-59 ms
  frame when Power Bash started, again every second until the archive was loaded; with the chunks no frame there
  goes over 40 ms, and the button is found about 0.4 s later, long before the first bomb.
  The shake actions are left out of the key conflict check (`keymap::attraction_only`).
- Flight of Fancy: the remote is held sideways; the movement keys or the left stick steer up to 90 degrees and climb
  or dive up to 50, eased by 0.15 a report; the pad's own motion is ignored there, as in Cake Contraption.
- Dance Inferno: the remote is held upright and each move has a key: the screen directions, A (kick) and 2 (poses).
  The chart's cue row is at chart + `0xBCC` (a word a slot, the move then `0x1F` for each further beat, `0` between,
  `0xFF` for none), the tick at +`0x1F4C` / +`0x1F50` and the slot length at +`0x1F54`. A press near a cue swings once
  if it is that cue's key, and held, swings again on each further beat of the move. A, 2 and the d-pad are hidden from
  the game while the song plays.
- Poses: the judgement (`0x801B9950`: r4 player, r5 cues, r6 swung, r7 still, r8 tick) counts a pose's swing only in
  the first half of its slot (before the icon reaches the diamond, about 0.25 s early), then wants the remote still
  before +`0x1F38` ticks (10) for GREAT. A swing up to half a slot late is counted at +`0x5294` (+4 per player) by the
  hook, and when it came within the moves' window (+`0x1F34`, 8 ticks) the still window is widened for that slot, so a
  pose pressed on the icon scores GREAT (all ten poses of the first part, on time or 6 ticks late).
- The bound key is drawn in the lower right corner of each move icon (`At01UIDanceIcon00-07.tpl`, CI8 160x160 in the
  `MenuAttraction` U8 archive, found in MEM2 or MEM1 by name at most once a second): a white rounded box edged in the
  icon's darkest colour, with an arrow, a PlayStation shape or the key's name (the box widens up to 104 texels for long
  names), mapped to the nearest palette colours. The icons are restored from a copy and redrawn when the labels change.
  The labels follow the last device used (`input::gamepad_in_use`: a pad button or a stick past half sets it, a key or
  mouse button clears it).

## Indirect maps left unbound

`render::draw` bound only the maps named by TEV stage orders. A map read only by an indirect stage, such as the
normal map of the dash shockwave (64x64 IA8), stayed unbound and sampled as zero, the largest offset: the ring
showed the scene shifted by 128 texels. `used_maps` now adds the maps of the indirect stages (BP 0x27).


## Frame interpolation (120 fps) â€” work in progress

Status on 2026-11-10, not committed yet. 60 fps is fine. 120 fps works in the title menu but not fully in game.

### Design (D3D11 only, `engine/src/gpu/gx_render.cpp`)

- Each frame's commands (batches, EFB copies, clears) are recorded. At the XFB copy the frame is matched to the
  previous one and replayed `between` times with lerped clip positions (MOVED vertex stream) into
  `interpolated[kMaxBetween=3]`. `between = max(1, round(g_period*120)-1)`, so 30 fps content gets 3 images.
- Matching: first an exact key (draw key ^ array base or display-list address, `DrawSource.exact`, set in `gx.cpp`
  only for indexed draws or inside display lists), trusted with no distance check; then the loose key, rejected
  if a vertex moves more than 0.5 NDC. Camera cut when `moved_too_far > 8 && moved_too_far*3 > matches`.
- EFB copy targets get "twins": replays draw into a copy of the target taken at its first copy in the frame, so the
  real texture (shadows, bloom) is not overwritten. `note_copy_target`, `prune_twins` every 600 frames.
- EFB snapshot: `g_efb_after` is saved after the real XFB copy and restored after the replays; replays start from
  `g_efb_before` (previous frame end). Replays need `g_efb_before_valid`.
- Present queue: show the oldest due image, skip only when 3+ are due, chain new images after the last queued one.
  `g_slot = clamp(g_period/(n+1), 2 ms, 25 ms)`. The GPU thread polls `render::service_presents()` with
  `sleep_for(1ms)`: on MinGW `condition_variable::wait_for(1ms)` lasts 15.6 ms, which held the title at 95 fps.
- Adaptive skip: interpolation only when `gx::gpu_backlog() < 256 KB`. Not validated: the measured backlog was
  0 KB in loaded runs, so this metric may be the wrong one.

- Replays after the signal (2026-11-10, built, not tested in game yet): the frame copy only stores its arguments
  (`g_frame_end`); `render::finish_frame()` draws the replays once the draw-done or token that follows has been
  raised, or when the GPU queue runs empty, and at the latest before the next draw, copy or present. The clear that
  comes with the frame copy is held back and run after the replays. The game no longer waits for the replays, and the
  backlog test now runs when the game has had time to queue the next frame.

- User test of the above: pause menu noise still there, then every texture flickers after leaving the menu. Their
  log shows the process growing from about 1 GB at 60 fps to 7â€“10.8 GB at 120 (scale 6), falling back 10â€“20 s after
  recording stops (the twin prune), and hundreds of EFB write-backs a second at 120 against none at 60.
- Twins only where needed (2026-11-10, built, not tested in game yet): a twin (two textures and 1 + `between`
  full copies per frame) is now made only for a target the frame sampled before its first copy into it. Other
  targets are filled before they are read, so replays copy straight into the game's texture, which then holds the
  last replay's image until the next frame fills it again. To check in the next log: the "memory" lines at 120.

- User test of the twin change: memory is fixed (1.6â€“2.3 GB at 120 instead of 7â€“10.8 GB) but the pause menu, shadows
  and footprints are as before. The log still has 50â€“230 write-backs a second at 120 once the player moves (GPU
  thread 85â€“92% busy) and none at 60 (80% busy): the game copies to addresses it did not use in the last two frames.
- Hypothesis: the game frees a frame's buffers on its token interrupt and takes the next frame's on its frame alarm.
  When the GPU thread reaches the token after the alarm, the game takes fresh buffers, every non-recurring copy is
  written back with a GPU wait, the thread gets later still, and in the pause menu the heap runs out.
- Timers wait for the token (2026-11-10, built, not run at all yet, changes timing at 60 fps too): `push` notes the
  token of each BP 0x48 the game writes (`g_token_sent`), the GPU thread the one it reached (`g_token_done`);
  `gx::frame_owed()` makes `poll_interrupts` hold the decrementer while they differ or the interrupt is not delivered
  yet, 100 ms at most. A frame whose token made the timers wait gets no replays. The "memory" log line counts the
  holds. Pass criteria: boots, 0 write-backs a second in the zones at 120, few holds at 60.

- User test of the timer hold (scale 6, first open zone): 60 fps fine (0â€“3 holds a second, far characters pop in
  and flicker, not known whether that is new). At 120 the write-backs are gone (0â€“36 a second, the pause menu looked
  fine) but only 75 fps is shown: 15â€“25 holds a second and one frame in four gets its image. Shadows (the one under
  Pikachu) and footprints still look wrong in the images, so that part is the interpolation itself, not the buffers.
- After that (built 18:44, not run): the late flag is tied to the token (`g_held_token`) so one hold skips one
  frame's images, not several; a "replay" log line gives frames, frames with images, late frames, ms per frame spent
  on images and draws per frame.
- Next ideas. Cost: the replays do three full EFB colour+depth copies per frame (save after, load before, load
  after), 250 MB per frame at 6x; drawing replays into a second EFB would need none when the frame starts with a
  full clear. Shadows and footprints: draws sent inline through the FIFO are paired by order under the plain key, so
  a new footprint shifts every pairing, and an unmatched decal stays at the new frame's place on ground drawn at the
  halfway place (depth mismatch). To see it, dump an interpolated image in a headless run.

- User test of 18:48: still 75 fps. "replay" lines in the zone: 60 frames, 18 with images, 22 late, 0.6â€“0.7 ms per
  frame for the images (about 2.2 ms per replay); 19,800 draws per frame, 15,030 exact, 57 by order, 4,740 unpaired
  (most likely culled draws, which never pair), 0â€“10 unpaired inline. In the title menu, with almost no load, 20 of
  60 frames were "late" too: most holds are the one poll between the token and its interrupt, not a late thread, and
  each late frame also cost the next one its images (no saved EFB).
- Built 19:08, not run: a frame is late only when the timers waited over 1 ms for a token the thread had not
  reached (the "memory" line counts both kinds of hold); a late frame still saves its EFB; replays draw batches with
  depth test on and depth write off with a rasterizer depth bias (-64, slope -2), a guess at the blinking shadow.
- User description: the shadow under Pikachu blinks and the footprints tremble, only above 60 fps.
- Built 19:20 (not noted at the time): draws of a mesh drawn many times follow their camera's motion (`find_cameras`,
  `kByCamera`), fitted from the pairs whose key is drawn once in both frames. User test: 90 fps at most, shadow,
  footprints, far PokÃ©mon and the sea still blink.

- 2026-11-10 evening, found with headless image dumps (see "Image dumps" below):
  - The decal depth bias (-64, slope -2) was the sea's blue flicker: the sea and the wet sand layers (depth test on,
    write off) passed over the sand on every interpolated image, a bluer image twice per frame. With the bias off, an
    unmoved replay matches the real frame exactly (0.00 mean difference). Removed.
  - Ghost footprints and the darker shadow: each frame first draws the footprints and shadows from above into a
    ground decal texture (draws 0â€“29, projections `c36825a9`/`0fe8fbc9`, no fitted motion), then copies it. The
    footprints are one mesh drawn many times, paired by order, and the order shifts when one is added: each slid
    toward its neighbour, ghost footprints on the images in between. A pair that is not sure under a projection with
    no known motion now stays put (counted as "rejected" in the replay line).
  - Depth agreement: the camera fit is very good on the scenery (screen 1e-5, depth 2e-7 of z/w), but 2e-7 is already
    a few 24-bit depth steps, so a footprint following the camera and ground lerped by its pair disagreed. Now every
    pair under a known camera that does not move in the world (`moves_in_world`: limits 5e-4 screen, 1e-6 depth,
    points on screen only) follows the camera exactly like the multi-drawn meshes, and a thing that moves is
    interpolated in the world: its previous place seen by this frame's camera (`g_forward`, the inverse fit), lerped,
    then the camera's motion. Lerping clip positions directly put a moving decal off the ground whenever the camera
    turned, since the error is t(1-t)Â·Î”MÂ·Î”P.
  - Result on the beach run: blinking pixels per image (outside the range of their two real neighbours by more
    than 12) 0.53â€“0.60 % before, 0.29 % after; the remaining ones are the electric aura, Pikachu's legs and the
    water line on them. Far PokÃ©mon and cliffs measured stable.
  - Not changed: copy targets written by the replays keep the last replay's content (a non-twin target the next
    frame samples before copying would show it). Restoring them changed nothing measurable once the bias was gone.
  - Performance (headless, scale 6, beach): game at 56â€“57 fps with 120 on against 60 with 60, GPU thread 80 % against
    63 %, images 2.9â€“3.4 ms per frame. Measuring further was stopped: the user was playing another game at the time,
    and a run at the same settings fell to 30 fps.
- User test 21:12 of that build: no texture blinks any more, 94â€“98 fps shown. Its "replay" lines: 54â€“57 frames,
  8â€“16 late (a late frame gets no image, hence under 120), 1.8â€“2.2 ms per frame for the images, of which pairing
  1.5â€“1.9 ms, positions 0.1, commands 0.2; GPU thread 90 % busy. Far PokÃ©mon still vanish and come back at a
  distance; the 18:xx test above saw far characters pop in at 60 fps too, so it is likely not the interpolation.
- Pairing is now split over helper threads (`parallel_for`, up to 3 helpers when the CPU has more than 4 cores): the
  close-enough checks of `match_by` run after the key pass over all candidates at once (same result: the trusted pass
  never used them to choose, the loose pass only rejects), and the per-draw choice (camera, partner, moving in the
  world) runs per draw. Headless with another game running: pairing 2.0 â†’ 1.1 ms. Running the pairing on its own
  thread from the frame copy on gained nothing: the token right after the copy calls `finish_frame` at once, so the
  GPU thread waited the whole time. Blink rate unchanged (0.26â€“0.30 %, one run 0.54 % with Pikachu in the water).
- The "replay" log line now splits the image time: pairing, positions (filling the moved buffer), commands.
- Far PokÃ©mon that vanish depending on the camera angle (the pink one on the islet off the beach): the same on a
  real Wii and on Dolphin (tested by the user), so it is the game's own behaviour. Checked on the way: the renderer
  only drops back faces (never a whole model), the game reads no PE pixel counters and makes no depth copies; it
  stops sending the model itself.
- User report: a thin grey/blue line on the ground for an instant. Found in dumps as a straight blue line on wet
  sand in one image, during a camera turn. Cause: the scene under the main projection moves as two groups when the
  camera follows Pikachu (near ground and far scenery, likely drawn with another view), the fit took the larger
  one, and up to 7,000 draws of the other counted as moving; the ones close enough to the first motion did not.
  Neighbouring pieces were then placed by two formulas (camera path, world lerp) and the sea showed between them.
  Changes: `fit_motion` has two more rounds whose limit follows the kept pairs' error (static error now about 1e-6
  instead of 1e-3); the pairs the first motion leaves out get a second motion under the same projection
  (`CameraMotion::second`), used by a draw that moves under the first but not under the second; standing still is
  within 2e-3 of the screen and 2e-5 of the depth range (`kStillScreen`); samples are three points a draw for
  the first 2,048 points, then one, up to 8,192, so the far scenery is sampled too. Whole script: at most about
  700 draws a frame count as moving (was up to 7,000); a second motion is used in about 12 % of the frames. Beach
  blink rate unchanged (0.25â€“0.35 %). Pairing about 2 ms headless with another game running.
- 2026-11-11, bug recorder captures from the user (`_between` images only): thin lines of background along polygon
  edges of Pikachu and Piplup standing, and of the ground while the camera turns. Same family as above: the still or
  moving choice was per draw, so a vertex shared by a still draw (camera path, on the graphics card) and a moving
  draw (world lerp) got two positions, up to (1 - t) Â· 2e-3 of the screen apart. The choice is now per vertex inside
  a moving draw (`stillness`), under the first motion then the second.
- Second round the same evening (captures 22:16 and 22:19): lighter on the models, still long lines on the ground of
  the candy zone while the camera moves. Three per-draw choices were left: a draw of more than 8 positions was judged
  on 8 of them, a draw still under the second motion followed it as a whole, and a point off screen followed the
  camera in a still draw but was lerped in a moving one. Now `moves_in_world` tests every position, the second motion
  is only chosen per vertex, and an untested point follows the first motion everywhere: a paired vertex under a known
  camera gets the same place whatever draw it is in. Headless beach run: no crash, pairing 1.8 ms and positions
  0.3 ms as before. Not confirmed in game; a pair next to an unpaired draw can still differ.
- Shadow wobble during a jump (capture 22:13, measured on the images): on the images in between, Pikachu's shadow is
  about 0.5 pixel (at 960 wide) behind the middle of its two real places, near or just past the previous frame's
  place, so it steps back and forth. The shadow goes through the ground decal texture, whose draws stay put
  ("rejected"). Cause not found yet; look at what the twin of the decal target holds during a replay.
- Far castle of the candy zone trembling (capture 22:47, then `still.txt` dumps from the user's save, frame 2400):
  the glow quads on the castle windows and gate lose the depth test against the wall in triangle-shaped patches.
  The castle sits at z/w 0.99994-0.99999, where the whole tower spans about 50 depth steps and the glows are less
  than a step in front of the wall. `project` built the depth as z * z_scale + w * z_offset, two terms near
  16,777,215 * w that cancel: about one step of noise per vertex, new at every camera move, so it trembles at 30 fps
  too (user test) and any recomputed position on an image in between flips it (forced t = 1: 0 blinking pixels).
  Tried on the images in between only and dropped: depth rebuilt as z_b / w_b * w' (no change, 1.5 ulp is enough);
  z and w copied from the real frame (fixed, but bends the near ground decals while the camera turns); the copy
  limited to far points (the user then saw Pikachu's ear and mouth deformed on the loading screen, not reproduced).
  Fix: reversed depth on Direct3D. `project` outputs w * (range - z_offset) - z * z_scale, which has no
  cancellation (GX clip z is 0 at the far plane), so far depth keeps its float precision; the depth functions are
  mirrored in `depth_for`, the buffer clears to 0, the clear value, the fog and the depth copies read 1 - depth.
  The OpenGL renderer keeps the old depth. Castle blinking on the images in between over 87 images: 746 pixels lit
  3 times or more before, 17 after; moving run: no image over 500 bad pixels; unit tests pass.
- Shadow under the Pokémon trembling above 60 fps (fine at 30, user test). The shadows are quads drawn from above
  into the ground's decal texture, several with the same mesh under a projection with no known motion, so they
  stayed put on the images in between: the shadow sat at the real frame's place while Pikachu was halfway
  (`shadow_track.py` on a `run.txt` dump: shadow minus feet 11 px on the images in between against 3 px on the real
  frames, a sawtooth inside every frame). `follow_decals` now handles each such group (same projection, 2 to 24
  quads, w = 1): the shift most quads agree on is the decal camera's own motion (the still shadows all slide by it),
  a quad that lands on some earlier quad plus that shift stands still and stays put, also when the order changed
  (the ghost footprints), any other quad goes from its earlier place plus the shift to its new place
  (`g_decal_shift`). After: 5 px against 6 px, no sawtooth.
- `fit_motion` gave up when a late refinement round (limit down to 1e-4) kept under 60 % of the points, about one
  moving frame in seven in the candy zone: that frame had no main camera, every draw was lerped on the screen and
  787 repeated meshes stayed put. A late round that runs short now keeps the previous round's fit.
- Loading screens with the running Pikachu showed him torn apart on the in-between image (user's captures of
  2026-11-12, `139_between` on). Most samples there are the flat background at one depth, so clip z and w are both
  constant and their columns cannot be told apart. The fit's small pull toward zero split the motion between them
  (w row `10393 z + 0.65 w`), right for the background and wrong at any other depth: Pikachu counted as moved and
  went through an inverse with elements near 1e7. `fit_motion` now fits the difference from no motion, so a
  direction the samples do not settle stays the identity.
- `WP_PROFILE_CPU=<file>` (Windows) samples the game thread the same way, six exe frames per sample. Heavy zone of the
  user's save at 60 fps (2026-11-14): asleep in `gx::wait_for_interrupt` 43 %, translated code 22 %, quantized loads
  and stores, `madd_single` and `wp::call` about 11 %, clock reads 8 % (`steady_clock::now` is `gettimeofday` in
  this MinGW: `audio::update` 3.2 %, `time_base` from `decrementer_imminent` 2.3 %, DSP 1.2 %, all from
  `poll_interrupts`), DSP 4.7 %, FIFO push 4.5 %.
- `wp::FastClock` (`fast_clock.cpp`) reads the performance counter, and after one second of it, where the TSC is
  invariant, the TSC scaled by the rate measured over that second, carrying on from that reading (as PokePark 2
  Wiicompiled's `ppc_timebase`). Used by the time base, audio, DSP, interrupts, log and Wii Remote timers.
  `load_quantized` / `store_quantized` are forced inline with only the plain float case (GQR type bit 2 clear),
  the scaled integer types going to `load_dequantized` / `store_requantized`.
- Measured, heavy zone, two runs each: game thread busy 58.7/59.2 % -> 49.9/50.4 % at 60 fps, guest idle
  48.7/51.5 -> 58.3/57.5 %; at 120 fps no clear change (55.4/59.5 -> 56.5/56.8 %), no in-between image lost.
- Tried and dropped: guest registers kept in C locals per function (Wiicompiled's `regcache.py`): no measurable
  change, +19 s compile, +13 MB exe. Game code at `-O2`: 2 to 3 points at most, compile 51 s -> 2 min 24.
- `WP_PROFILE_GPU=<file>` (Windows) samples the GPU thread every millisecond after a warm-up and writes, every five
  seconds, how often each call chain (three return addresses inside the exe) was seen. First zone at 120 fps, scale
  4: flat. `draw_primitive` 43 % by itself and 70 % with what it calls (17,000 draws of about 9 vertices a frame,
  about 550 ns a draw), pairing and replay of the interpolation about 20 %, vertex copies about 12 %, `texture_hash`
  5.5 %. In the user's slow seconds the GPU thread is near 80 % and the guest idle near 55 %: the GPU thread is the
  limit, and no single cheap fix shows.
- The candy zone sends about 33,000 draws a frame (18,000 on the beach): the GPU thread limit explains the lower
  rate there.
- Second profile, in the heavy spot of the user's save (21,900 draws a frame, 120 fps, scale 3): the draws already
  reach Direct3D grouped (about 200 batches a frame), but 20 % of the GPU thread's time was spent waiting in
  `ntdll` under `run_copy`. The game copies the frame buffer about 50 times a real frame, and each update of the
  copy's constant buffer blocked about 0.1 ms in the NVIDIA driver, with `UpdateSubresource` and with
  `Map(WRITE_DISCARD)` alike. Why is not known. The scene uses 16 distinct sets of constants, so `run_copy` now keeps
  one immutable buffer per set and only binds it: 38 to 40 real frames a second became 48 to 53, an in-between image
  5.8 ms became 2.8 ms (its commands 4.2 ms became 0.2 ms), and the GPU thread went from 70 % to 93 % busy with no
  wait left. `hash_bytes` runs four multiply chains side by side (`texture_hash` was 5.7 % of the thread). The
  profile is flat again: `draw_primitive` 44 % by itself, 74 % with what it calls.
- With the images in between on, the same spot gives the user 53 to 57 real frames a second (110 at the 120 setting,
  80 at the 90 setting) against a steady 60 without them: the GPU thread is 76 to 86 % busy at 60 and the pairing
  adds about 2 ms a frame (exact keys 0.8, loose keys 0.26, camera fits 0.6, still or moving 0.35).
- Tried and dropped: matching the draws on four threads, split by key hash (same pairs, per-thread tables and
  result lists, helpers kept spinning between jobs). The four parts together took 3.4 ms against 1.06 ms on one
  thread and the wall time did not move: the draw and position arrays were just written by the GPU thread and each
  helper has to pull them over from that core. Camera fits per camera in parallel gained nothing either, one camera
  holds nearly all samples.
- Line profile of `draw_primitive` (48 % of the thread by itself): the two largest lines are the position transform
  and the vertex clear at 7 % each of the exe time, everything else is under 2 % a line. The next real gain is
  running the vertex work of several draws at once.
- One run in four of that series showed 31 frames a second with the in-between commands at 8.8 ms and the GPU
  thread 56 % busy, while a headless browser and a recorder of other programs were using the PC: taken as outside
  load, not proven.
- That slow mode was not outside load. It came back in about four runs of ten (31 to 45 real frames a second,
  commands 3 to 9 ms, GPU thread about 50 % busy), a whole run being either fast or slow, and its profile had 43 % of
  the GPU thread waiting in `ntdll` under `set_batch_state`: the same driver wait as for the copies, on the
  `Map(WRITE_DISCARD)` of the per-batch constant buffer. `constant_buffer` (gx_render.cpp) now keeps immutable
  buffers keyed by their bytes for the batches and the copies alike (4096 at most, then all released). The six
  runs made afterwards were all fast. Cost: about 150 new sets of constants a frame, so about 9,000 `CreateBuffer` a second,
  about 1.3 ms a frame. Not tried: a few dynamic buffers used in turn. The OpenGL path was not touched.
  Tried on 2026-12-05 and dropped: one 4 MB dynamic buffer written one set after another (`Map(WRITE_NO_OVERWRITE)`,
  `DISCARD` only on wrap, bound with `PSSetConstantBuffers1` offsets). In the plaza at 240 fps it halved the time on
  constants (26 -> 12-20 ms a second), but three runs of five fell to 30-55 real frames a second with the GPU thread
  only 33-42 % busy and longer in-between commands (4.6-5.7 -> 6.5-6.9 ms), while all five runs of the cache held 60.
- Draws on several threads (gx.cpp). Measured first: 21,000 to 22,000 draws a frame, 97 % of them with no BP, CP or
  XF write since the draw before, 82 % in runs of 32 draws or more, 59 % in runs of 128 or more, about 45 top-level
  parses a frame. `draw_primitive` therefore only queues the draw (`g_run`). `flush_run` runs at every state write
  (`load_bp`, `load_cp`, `write_xf`), at 512 draws and at the end of each top-level parse: it does the per-draw
  setup once, builds the vertices and triangles of each draw (`build_draw`, which only reads the state) into its own
  `DrawOutput`, then hands them to `render::draw` in the original order. Runs of 16 draws or more are built by the
  GPU thread and up to three helpers, which take four draws at a time by a compare-and-swap on one packed word
  (generation, count, next index). Helpers spin 4000 times between runs before sleeping on a condition variable; a
  sleeping helper costs a run about 50 µs, more than the run itself. Machines of four cores or fewer, draw logging
  and captures stay on one thread.
- Result in the heavy spot (120 fps setting, scale 3, headless): 48 to 53 real frames a second with the GPU thread
  93 % busy became 60 with an image in between every frame and the thread 70 to 86 % busy; about 50 % busy at the
  60 setting. `WP_SERIAL_DRAWS=1` starts no helper. `WP_CHECK_DRAWS=1` builds every helper-built draw again on the
  GPU thread and compares the bytes: 35.6 million draws, none differed.
- In play the user still saw 100 to 110 at the 120 setting and 80 at 90, with the game itself at 60. The headless
  runs had hidden it: without a window nothing is presented. `WP_HEADLESS=window` (hidden window, images presented)
  reproduces it: timers held 50 times a second, 5 to 14 images in between dropped a second. Two causes.
  The GPU thread slept a full millisecond whenever its queue was empty and an image was waiting to be shown, so
  every burst of commands started up to 1 ms late; it now waits on the queue for 1 ms at most and wakes when work
  comes (holds 50 a second became 6). And a frame counted as late once the timers had waited 1 ms for a token, which
  dropped the next image in between; a trace showed those holds follow a game frame that ended 1 to 2 ms later than
  usual, the thread catching up by itself within 2 to 4 ms, and the dropped image upset the pacing enough to cause
  the next hold. The limit is now 4 ms. Same spot, hidden window: 119.9 images a second with 60 of 60 in between at
  the 120 setting (scale 3, and scale 6 with the bug recorder), 88 to 90 at the 90 setting, 60 at 60.
- Known limits: the helpers keep up to three cores busy during heavy frames, and a helper the system takes off its
  core in the middle of four draws holds the GPU thread until it comes back. Not measured in the candy zone or in
  real play.
- Tried and dropped: a camera per drawing pass (projection plus copies so far): the main scene is one pass, and the
  decal pass cameras lost their fit.
- A run crashed once in the game's render-target code (0x80070fc0) after 175 s, with the images taking 8 ms on a
  loaded PC: the heap exhaustion seen before when the game's loop slows down, not tied to these changes.

### Image dumps (headless)

- `WP_DUMP_SEQUENCE=<first frame>,<frames>` saves each frame's interpolated images then the real frame to
  `captures/seq/<frame>_<n>.png` / `_f.png`, and makes images for every frame, late or not. Use
  `WP_SCRIPT_CLOCK=frames` with `run.txt`: frame 2400 is on the beach with Pikachu.
- The other debugging switches used to find the bugs above (`WP_REPLAY_SEGMENTS`, `WP_REPLAY_STILL`,
  `WP_REPLAY_MODE`, `WP_REPLAY_ONLY_CAMERA`, `WP_REPLAY_RESTORE`, `WP_LOG_DRAWS_AT`, `WP_LOG_BIG_DRAWS`, `WP_LOG_FIT`)
  were removed once they were fixed.
- Blink rate: a pixel of an image blinks when it leaves the range of its two real neighbours by more than 12 in luma;
  sum over 40 frames of the beach run gives a map where artifacts show as shapes lit again and again. Runs differ
  from one another (game timing): compare rates over a few runs, not one.

### Open bugs at 120 fps (all fine at 60)

1. Photo screen noise once (`Texturebug.png` at the repo root, local only).
2. Shadows and footprints still flicker in game (user report), far textures tremble and some turn black for an
   instant (user report, only above 60 fps). Not reproduced in the dumps of `run.txt`; the bug recorder below is
   there to get the images from the user.
3. In game the rate does not hold 120 (GPU thread 85â€“95% busy at 6x).

Solved on 2026-11-11, see "Temporary heap and late draw tokens": the pause menu noise, the black bars after leaving
the pause menu and the crash in the texture-object init `f_80070fc0`.

### Test method

- Scripts in `build/test-scripts/` (ignored): `run.sh <tag> <runs> <timeout> <script> [ENV=..]` copies the current
  NAND, `settings.ini` and `stats.ini`, runs headless and muted with save backups off, retries while Windows Smart App
  Control blocks a fresh exe (rc=126, "An Application Control policy has blocked this file"; rebuilding with
  different bytes gets past it), kills leftovers, puts the copies back and checks them. `hl.sh` is `run.sh` with
  `pause.txt` (opens the pause at ~105 s), `cam.sh` with the frame clock. `run.txt` moves 32â€“54 s, `empty.txt` stays
  on the title. With the frame clock a script time T acts about 250 frames before frame T * 60 / 1000 of
  `WP_DUMP_SEQUENCE` (A at 40000 shows at frame 2144). Moving in the field needs the sideways flag held
  (`30000,200000,800000`). In that run the save has no partner: A only makes Pikachu wave.
- Never restore a save copy taken earlier: on 2026-11-11 a stale copy overwrote a save of the day (recovered from the
  game's own backup).
- `WP_HEADLESS=window` keeps the window, hidden: the real present path runs (interpolated images, bug recorder,
  realistic GPU thread load). `build/test-scripts/press.py <virtual key>` posts a key to it. Headless runs no longer
  count play time.
- A program argument after the data folder is a timeout in seconds: the run ends with the guest thread report.
- Rules from the user: headless only (no window), ask before a test series, never build or run while
  `pokepark2.exe` runs, runs muted, never commit official images or the untracked files at the root.

## Temporary heap and late draw tokens

- The game draws with temporary buffers taken from six heaps of one pool (`0x804b6538`, 0x3C bytes per heap, free list
  at +0x0C, next block at +8, allocation `0x8000DF50` â†’ `0x8037D4A0`). Heap 4 holds 4 MB: a frame in the first zone
  takes 1.6 MB of it, a pause menu frame 3.5 MB.
- Buffers are not freed at once: `0x8000E0B0` puts the pointer in a list of 40 entries (pool +0x1F0 entries, +0x1F4
  links, +0x1F8 free slot, +0x1FC pending head), `0x8000E1C0` tags the untagged entries with the id of the draw token
  the frame sends, and the token callback (`0x80031BD0` â†’ `0x8000E270`) frees the entries of that id. A zone frame
  queues 19 frees, a pause menu frame 34. When the list is full the original code drops the free: the memory is lost
  for good.
- With the GPU thread a frame late (stalled 250 ms on purpose in the pause menu): 68 frees for 40 entries, about
  1.4 MB of heap 4 lost per incident, then allocations return 0 (184 in one run). That was the pause menu noise, the
  black bars and, once the heap was gone, the crash in the zone.
- Fix (`game/game.cpp`, hooks `DeferredFree`, `ReleaseDeferredFrees`, `TempPoolAlloc`): a free that finds
  the list full is kept aside and queued again after the next release; an allocation that does not fit while frees are
  pending waits for the GPU thread to reach the last token sent (`gx::wait_for_token`, 500 ms at most) and polls the
  interrupts so the token callback frees the buffers, then runs. Same stall with the fix: 0 failed allocations, heap 4
  back to its 4 MB after each release, four waits of about 190 ms logged as `memory`.
- Crash in `largest_free` (seen on a friend's Ryzen + RX 9070 XT at 283 s, then once here in an OpenGL run under
  load, both from the call at 0x80070fc0 into heap 4): the walk read a free block link outside guest memory
  (`mmio::read32` of an address near 0xFFFFFFFF). The game's allocator (0x8037D4A0) stops at the first block that
  fits, so it never reaches that part of the list there; our walk goes to the end. It now stops at any link that is
  not an aligned address inside guest memory and logs the first such link once (`memory ... links to`). Our hooks had
  not acted before either crash (no wait, no full free list). Whether that link is a real corruption is unknown: if
  the game later crashes inside 0x8037D4A0, the log line gives the heap, the block and the value.
- It was a real corruption, and the cause of the crash in 0x8037D4A0 that followed it (2 runs in 8 at 240 fps from
  `switch.txt`, at 20 to 61 s, and once in `pause.txt`; every time block 0x814f9950 of heap 4 linking to
  0xFFFFFFFF). A hardware write breakpoint on 0x814f9958 (`WP_WATCH` in a debug build, Dr0 set on every thread, a
  vectored handler mapping the host return addresses to guest functions) caught the allocator itself writing
  0xFFFFFFFF there: it fills the alignment gap of the block it hands out with 0xFFFFFFFF, and that block was still
  in the free list. The release of the frees waiting for a token (0x8000E270, which calls the heap's free
  0x8037D280) runs in the token interrupt, and our interrupts arrive at `WP_POLL` points, which include the loops of
  0x8037D4A0: a release could land while the allocator walked or split the list. `TempPoolAlloc` (0x8000DF50) and
  the pool's free (0x8000DF70) call the heap without disabling interrupts, unlike `DeferredFree` (0x8000E0B0,
  `OSDisableInterrupts`). Both now run with external interrupts masked in the MSR (`without_interrupts`, hook
  `TempPoolFree` added); a pending interrupt is taken at the next poll after they return.
- Looked at and ruled out for the gray lines between polygons of moving models: the game changing vertex arrays or
  indexed matrices while the GPU thread still draws from them (0 changes before the frame end over 600,000 samples a
  second, even with the thread stalled 150 ms), and face culling in single precision (wrong for 10,000 to 17,000
  triangles a second, all under 0.03 pixel of area; now computed in double precision by `gx::facing_area`).

## Picture shape (16:10, 21:9, 32:9)

- `video.aspect` (Screen tab, live): `16:9` (default), `16:10`, `21:9` (taken as 64:27, 2560x1080), `32:9` or `auto`
  (the window's shape, kept between 4:3 and 32:9). Only with the game's 16:9 mode (`system.widescreen`); Direct3D 11
  only, the OpenGL renderer keeps 16:9. Idea and draw sorting from the rival PP2 recomp (`gx_canvas`, `canvas_kind`).
- The EFB grows into a canvas with margins: `wanted_canvas` gives them in EFB pixels (21:9: 107 a side, 854x456;
  16:10: 25 above and below, 640x506), `apply_scale` makes the target again when they change, and logs
  `picture WxH at scale N`.
- Each run of draws is sorted in `gx.cpp` (`canvas_kind`, `fit_canvas`), from the projection and, for runs of up to
  64 vertices, their place on the picture: the world (perspective with a far plane past 2000) is moved by the margins
  and its clip space shrunk, so it stays where it was and more shows around it; a draw over the whole picture (a fade,
  a flat quad of the world) is stretched over the canvas; everything else (2D, the HUD's layouts drawn on the plane
  z -579.4 with their own 45 degree camera) stays in the 16:9 middle, its scissor cut to it. Only the projection's
  four viewport terms change, so the processor and GPU vertex paths and the in-between images need nothing more.
- Frames with no world are shown at 16:9: the title is a THP video (three I8 maps, 640x448 and 320x224), and
  stretched it widened the logo by a third; the menus' background was stretched while the strip at its bottom was
  not. `set_canvas_kind` notes whether a frame drew the world; after 8 frames the other way the frame copy takes the
  whole canvas or only the picture, and stretched draws stay in the picture while the world is away. `present_view`
  fits the whole canvas's shape in the window and shows the picture-only images in its middle at 16:9, with black
  sides: showing each image at its own shape made the window jump between 21:9 and 16:9 at each change in the title
  and the menus (user report).
- The minimap goes to the right edge (user report: it stayed inside the 16:9 middle). The HUD (0x80142F40) draws
  its layouts through 0x8013CB40 (hooked as `LayoutDraw`, r3 = the layout, its name at +0x0C), returning to
  0x80143248; its layouts are MnFdMap, MnFdContinue, MnFdMessage, MnFdMessageSys, MnFdBattleWindow,
  MnFdYesNoButton, MnFdList, MnFdListQuiz, MnFdFpsCamera, MnEvFrame, MnEvFurifuri*, MnFdSukettoCutIn and
  MnFdKeyGuide. Around MnFdMap the hook puts `gx::mark_right_anchor` in the FIFO, a write to CP register 0xF0 (the
  GPU has none; PokePark-2-Wiicompiled marks its minimap the same way), so the order with the draws holds on the GPU
  thread. Those draws, when they would stay in the picture of a frame with the world, get the kind `kRightEdge`:
  moved right by the side margin, the scissor of the whole canvas.
- The dash's speed effect (user report: misplaced when sprinting) is a 600 triangle ring in front of the camera,
  textured with a copy of the whole picture through coordinates made from the positions (texgen source 0). It does
  not cover the picture, so it stayed in the middle while its copy holds the whole canvas: a shrunk ghost of the
  scene with hard edges at the 16:9 borders. A draw that would stay in the picture of a frame with the world and
  whose TEV stages map such a copy by position (`render::canvas_copy`, the copies that took the margins) is
  stretched instead, so it lines up with the screen. The bloom passes after it were already right: their small
  steps stay in the picture and the full screen quads that add them up are stretched (GX capture at 27 s while
  dashing in Cove Town, kinds written in the capture).
- A dash also starts with speed lines (user report: cut at the 16:9 borders): quads of 4 vertices at z -64 with a
  camera of their own, shaped like the picture but with a far plane at 1000, so not taken for the world. In a frame
  with the world, a perspective draw that stayed in the picture is drawn like the world when its camera has the
  picture's shape (`screen_camera`: x scale over y scale 9/16, viewport over the picture, not the HUD's 45 degree
  camera): same place, no longer cut (GX capture at 21.15 s of `dash.txt`).
- 2D and HUD draws as wide as the picture but not as tall (the zone name's band, the photo shutter's bars, the band
  of "Would you like to save Photo data?") get the kind `kWide` (user report: the photo screen stopped at the 16:9
  borders): stretched across the canvas's width only, their scissor the canvas's width and the picture's height.
  With the margins' height too, 16:10 showed HUD lines and shutter bars that stay off screen at 16:9. Checked at
  16:10, 21:9 and 32:9 with `dash.txt` and `photo1.txt`.
- Copies of the whole picture take the margins; others, and what is written back to memory (photos), are the
  picture's part. Clears too. Range fog moves its center by the side margin.
- A copy of the whole picture takes the margins only when something since the last clear was drawn across the canvas
  (`g_kinds_since_clear`, any kind but `kInPicture`). The ground shadow texture (copy `901507a0`, format 8, 640x456) is
  drawn only in the picture; taking the margins squeezed it toward the middle, so on phones (2.17:1, 71 pixels a side)
  shadows sat off their objects (cousin report 2026-11-19, found with `WP_ASPECT=2608:1200` on Direct3D 11).
- The game picks what to draw with a frustum made for 16:9 (`FrustumForCamera` 0x8001A390, same address as the US
  game, builds it with 0x8027DCD0: fovy in degrees, aspect, near, far). `CullingFrustum` widens it for cameras that
  see past 2000 by the canvas's shape: 21:9 at 240 fps x3 drew 21.9 million vertices a second instead of 21.3, still
  at 239.8 fps.

## Photos as PNG

- The Pad camera copies the picture into RAM as 640x350 RGBA8 (EFB copy format 6), and the game stores it as a JPEG of up to 100 KB in a slot of `data/Pic0` or `Pic1` (one file per save slot, slots 0x19000 bytes apart) once "Save Photo data?" is answered yes.
- `copy_to_texture` reads back the copy's internal-resolution texture for every one-off copy of that size and format (`keep_photo`, the picture's part only, so wide shapes give the same framing as the game's photo) and hands it to `screenshot::photo_taken`.
- The PNG is written only when the game writes bytes that differ from the file's into a `Pic` file within two minutes of the copy (`changes` in nand.cpp, compared only while a photo waits). Answering no writes nothing to `Pic`, so no PNG; a photo is written once. Checked with `photo1.txt` (yes: 1920x1050 PNG at 3x) and the same script without its left press (no: no file). Colour settings are applied like on screenshots.
- The album and the Pad's main page decode the JPEG into a 640x350 RGBA8 texture (not a copy). Its hash cannot be known when the photo is saved, so each saved PNG gets a line in `game/photos.txt`: its path and a 16x9 grid of average colours taken before the colour settings. When a 640x350 RGBA8 texture is made from memory, its grid is compared with every line, and the closest PNG under a mean difference of 6 (out of 255) that still exists is drawn instead (`photo_matching`, `custom_texture` now also takes a file path). Checked: the Pad's page showed the PNG of the photo just taken (log `photo shown from`).
- The Pad's main page shows a random saved photo; old photos saved while the photo copy never reached memory (before the fix in "60 fps") are black with pink streaks in the save itself, which is not a rendering bug.
- Option `game.save_photos` (`WP_SAVE_PHOTOS`), Game tab, on by default, covers both. Only the Direct3D renderer keeps and shows the photos.

## Text speed

- `game.text_speed` (Game tab, live): `1` (the game's), `2`, `3`, or `0` for a whole page at once. Idea from the rival
  PP2 recomp (`hle_modifiers.c`). The dialogue writer's step (`MenuMessagePuncherImpl`, 0x801485A0 here, 0x80148520
  in the US game: the functions around it sit 0x80 later in this release) returns 1 while it writes; its caller keeps
  that state at +0x0C. `DialogueWriterStep` calls it again while both stay 1, up to the speed, or 4000 times for a
  page at once; the pauses for the player are other states and are left alone. Reading the first sign of the beach:
  58 steps for a page at 1, 29 at 2, 1 at once.
- Each step plays the speaker's voice blip (sound id at +0xC4, -1 for none, played from 0x80148904), so a page at
  once played dozens of them in one frame, heard as a high squeal (user report). The extra steps run with the id set
  to -1 and the id is put back after them (or the one a step set, if a step changed it). Logged on the intro
  (Reshiram and Zekrom, id 0xCF): one blip a page.

## Skipping videos

- `game.skip_movies` (Game tab, live, on by default): holding A or + for a second ends a video scene (the Mobiclip
  `Movie/*.mo` files, played by `nsNile::nsScene::SceneSpecializerMovie`, vtable 0x80468DF8). Its update
  (0x8020A9A0, hooked as `MovieSceneUpdate`, r3 = the scene) returns 1 when the scene is over; the movie player is
  at 0x804CF758 (returned by 0x80077A70), its state byte at +0x35 is 2 when ready, 3 while playing and 5 at the
  end (set by 0x801873D0 after the last frame). Writing 5 while it plays makes the scene end the usual way: the file
  stops streaming at once and the game goes on as after the last frame (tested with DmCh1110_01, skipped 8 seconds
  in, back to the park with no hang).
- The hold counts in real time from a press made during the scene, so a button held from the scene before does not
  skip it. The buttons come from `input::held`, the device without the test and blocking side effects of `sample`.
- While held, `wp::hint` draws a small box with "Hold to skip" and a gauge in the bottom right corner (both
  renderers, above the game and the statistics, below the options menu); the image is made again only when the
  gauge moves by a 32nd.
- User report: a video still could not be skipped. It was `DmCh0000_00` (78 seconds, started from the park after a
  message), and no `MovieSceneUpdate` ran during it: some videos are played by the movie player without the movie
  scene, as is the boot video `DmCh0000_01`. While held, the scene skip saw a loading screen (no HUD layout drawn) and
  left it alone. Now, each `SceneManagerRunBegin`, when the player's state is 3 and no `MovieSceneUpdate` ran for
  250 ms, the same hold (A or +, real time, gauge and veil) writes 5 into the state; the scene skip is not offered
  meanwhile, and the veil lifts once the state is neither 3 nor 5 (or after 4 seconds, as before). Headless: + held
  from 3 s, the boot video ended at 4.4 s and the title screen came up as usual.
- Tests: `WP_MOVIE=n` with `WP_ATTRACTION=1,8` gives the scene parameter `Movie` instead of `AttractionId`, which
  starts movie `n` of the table at 0x80468C28 from the park (2 is DmCh1110_01).

## Skipping story scenes

- The story's scenes in the park (the Reshiram and Zekrom intro of a new game, Pikachu's run to the cave) are event
  scripts, not videos: no scene change, the game stays in scene 0. No flag for "a script holds the player" was found
  (`nsNile::nsEvent::EventManager`, vtable 0x80439304, its message handler 0x8004E5F0 was never called during the
  intro; two `EventScript`s, vtable 0x80439628, are built once by a pool).
- What tells them apart is the HUD. `LayoutDraw` (0x8013CB40) is called for every layout each frame, shown or not;
  it returns at once when the byte at +0x2C is 0. Visible HUD layouts logged per half second: the Reshiram and Zekrom
  intro hides MnFdMap from start to end; Pikachu's run shows MnEvFrame (the black bars) with MnFdMap; free play shows
  MnFdMap alone; reading a sign keeps MnFdMap. So a story scene is the park scene with MnEvFrame shown, or with
  MnFdMap hidden for over 60 steps, and no question (MnFdYesNoButton, MnFdList, MnFdListQuiz) nor battle window
  (MnFdBattleWindow) shown. In free play + opens the PokePark Pad, which stops the scene manager: no hint there (the
  user saw "Hold to fast-forward" when opening the Pad with the earlier fast-forward, usable anywhere).
- `skip_scene` (from `SceneManagerRunBegin`): + held for a second in such a scene starts a skip, which ends with that
  scene, so each one is skipped on its own (user wish: stop right after the Reshiram and Zekrom scene, Pikachu's run
  is another): a scene started without the minimap ends when MnFdMap shows again, one started with the bars when
  MnEvFrame is gone for 10 steps; also on a question or a battle window (the player answers, + held again goes on),
  off the park scene, or after 3 minutes.
- Loading screens ("Loading..." with the player's Pokémon, scene 0 from 15.4 to 19.3 s in `dash.txt`) hide the
  minimap too, so they passed for story scenes and + skipped them (user report). During one, no HUD layout goes
  through `LayoutDraw` from the HUD caller (only `poi`, from 0x801440E0), while in a story scene the hidden ones still
  do. So a scene also needs a HUD layout drawn in the last 250 ms, and a skip ends past that. Real time, not steps: a
  skip runs about 16 steps per drawn frame, and a 4 step limit ended the intro's skip after one step.
- During a skip the picture is hidden (`gx::set_screen_hidden`), draws and copies are dropped
  (`gx::set_drawing_skipped`, the FIFO is still read), the sound is silenced (`audio::set_silenced`), the input alarm
  gets a sixteenth of its period through the game's setter (0x8000efa0, as the boot speed-up) and the emulated
  retrace runs 4 times faster (`set_retrace_speed`). The game does at most 10 logic steps per retrace: with the
  alarm alone, 16 times faster gave 480 steps a second and 64 times 600; with the retrace too, 960. Drawing dropped
  took the intro from 14 to 10.5 seconds, the retrace to 5.5; 32 times (retrace 8) gave 5.2 seconds, the rest being
  waits in real time, so 16 stays. 64 times once left a bubble unconfirmed.
- Pages: the message window's update (0x801482B0, hooked as `MessageUpdate`, r3 = the window; the writer step's
  caller) waits in state 3 (+0x0C) at the end of a page until bit 0x04 of +0x3A is set, then goes on. That bit is set
  while skipping. Closing the window is done by the script reading the controller, so while a window waited (state
  3, or 0 once written) within the last two steps, `input::set_auto_confirm` taps A and 2 (2 is what the sideways
  Wii Remote confirms with; the auto confirm takes its buttons).
- Tested from a new game (slot 2): + held 3 s from 20.5 s skipped the intro from the fire to the first frame of
  Pikachu's run (22.1 to 27.4 s, about 50 s of scene); + held again at 30 s skipped the run up to Piplup's "I've
  been waiting, Pikachu!", left to the player; 2 pressed then went on to the tutorial box and free play. + held 4 s in
  Cove Town opened the Pad, no skip.

## Skip transitions

- User report: the skip gauge was not smooth and the picture cut abruptly. The gauge was an image remade by the game
  thread in 32 steps, at the game's own rate. `hint::hold` and `hint::busy` now keep a start time and `hint::take`,
  called at each presented image, works out the step (240 steps for the hold, a sliding bar looping every 1.2 s while
  skipping), so both move at the display rate. The hold is 0.8 s instead of 1 s.
- Since the GPU thread now redraws the box too, `hint::refresh` publishes a drawn image only if the wanted box is still
  the same once it is drawn (user report: "Skipping the scene" stayed after the skip: the game thread hid it while the
  GPU thread was drawing a moved bar, which then showed the box again with nothing left to hide it).
- `gx::set_veil(level, seconds, delay)` fades the presented picture to black: `present_view` (and the OpenGL present)
  multiply brightness and saturation by `1 - level`, eased with a smoothstep. While the veil is on or moving,
  `present_frame` shows the last frame again even without a new one, so the frozen picture fades during a skip. Holding
  dims it to 0.35 over the hold, a skip fades it to black in 0.35 s, the end of a story scene skip fades back in over
  0.6 s; a skipped video fades in again when its scene is over (0.35 s later), or after 4 s at most.
- Faster skips were tried and dropped: the scene runs about 940 game steps a second, which is the input alarm at 16
  times; 32 times (retrace 8) took 19 s for the intro instead of 5.5, 64 times hung. Running the audio DMA and the DSP
  4 times faster did not help (the script does not wait on sounds). A real skip would need the event script
  interpreter (vtable 0x80439628) to finish its waits at once.
- Switch builds with controllers (`gamepad_switch.cpp`) read libnx's pad API on the caller's thread, at most every
  4 ms. Their defaults differ (`kSwitchDefaults`): one = south, west; two = east; home = back+left_shoulder, as a
  program cannot read HOME. `input.bindings_version` 3 marks a settings file whose PC defaults were replaced.
  `current_mapping` is kept until `settings::revision` changes, since the prompts ask for it several times a frame.

## Lost graphics device (Direct3D 11)

- When the driver hangs or is reset, every Direct3D object is dead and `GetDeviceRemovedReason` fails. `recover_device`,
  called once per picture from `copy_to_framebuffer`, then drops the recorded frame, releases every object, creates a new
  device (20 tries, 250 ms apart, while the driver restarts) and requeues every specialised shader.
- Kept models come back by themselves: `reset_kept` changes the generation, so `draw_kept` refuses the old ones.
  EFB copies that lived only on the graphics card are lost until the game draws them again.
- `WP_D3D_LOSE=300` runs the same path every 300 pictures on a healthy card. It cannot imitate the failed calls between the
  real loss and the next picture.

## Button icons

- `Coverage::text` draws at 4 times the size, measures the ink and moves its middle to the middle of the box: the line height
  of the font put capitals up to 1.5 pixels too high on a 30-pixel key.

- `game/prompts.cpp`, `game.button_icons` (Game tab, live, on by default). Idea from the rival PP2 recomp
  (`hle_prompts.c`); its icons are Icons8 pictures, so ours are drawn by code (distance fields: rings, keycaps,
  lines, the PlayStation shapes, a mouse, a stick, plus key names in the Heavy font).
- Text: the game writes a button with an MSBT tag that draws a glyph of its font, U+E041 to U+E048 (+ Control Pad,
  A, B, HOME, +, -, 1, 2). `ResFontBase::SetResourceBuffer` (0x80277E30 here, 0x80277510 in the US game, r4 = the
  font, already RFNU) is hooked as `FontResource`; the font's TGLP gives the I4 sheets (the main font: 40x47 cells,
  baseline 38, three a row, the buttons from glyph 195, 35 columns drawn), CMAP the glyphs and CWDH their width.
  Each button glyph is kept and redrawn as a square icon up to the baseline in 16 grey levels.
- Pictures: `TPLBind` (0x8031EBC0 here, 0x8031E2A0 in the US game) is hooked as `TextureBind`. Two CI8 / RGB5A3
  textures show the 2 button: the action bubble (`ActionWin.tpl`, 110x71, 80 colours) and the title's "Press"
  (`StartButtonTwo.tpl`, 290x34, 64 colours). Their words change with the language, so the disc is found in the
  picture: the bubble's by its opaque greys darker than 160 (54, 23, radius 10 in all five languages), the title's
  as the rightmost opaque column, a disc as tall as the picture (English 258, French 238). The disc is wiped and the
  icon drawn in the bubble's ring grey, or for the title white with a one pixel grey edge like its words, each pixel
  mapped to the nearest palette colour. A keycap's corners reach 13.9 pixels from the bubble's disc center, past the
  wiped circle (11.5): those pixels are drawn over the bubble's own colour, so Space's outline is no longer cut at
  the corners (user report; checked in the dumped `ActionWin` texture).
- Which icon: the keyboard's first key for the action (`input::bindings`), or with a pad (`input::gamepad_in_use`)
  the first combo of `padmap::current_mapping` in the family shown (`gamepad::shown_family`). Move is the arrow keys
  (four arrows), other keys as four small keycaps, or the left stick on a pad. Both are read again each frame from
  `SceneManager` run begin, so changes in the options menu show at once; the drawing is redone only when the
  description of the eight icons changes. A real Wii Remote (`real_wiimote::present`) keeps the game's glyphs.
- The menus' button bar (`MnFdKeyGuide` in `MenuCommon.dac`, also on the attraction screens): `KeyButtonB`, `One`,
  `Two`, `Plus`, `Minus` (32x32 CI8, 32 colours) and `KeyButtonMove` (16 colours) are the same in all five
  languages, so they are told apart by an FNV-1a hash of their 1024 index bytes; the `Waku` frames and `HomeBan` are
  left alone. Each is redrawn whole: a white disc with a one pixel rim in the palette's darkest colour, the icon
  inside at 1.5 times the radius. Checked on the attraction's Pokémon choice (`WP_ATTRACTION=1,5`).
- The A over the partner's portrait above the health gauge is `HpGaugeParts10.tpl` (`MnFdHpGauge` in `MenuField.dac`, 54x54 CI8, 32
  colours, the same in all languages): only the inside of its disc (radius 21) is redrawn, its rim and shadow stay.
- Not redrawn: `FukidashiMini`, whose spot is not mapped.
- Tests: `SED_SETTINGS` in `run.sh` changes the settings for one run; `two=F,Enter` showed F on the title.

## HD textures

- The texture pack support follows Dolphin's names (`tex1_WxH[_m]_<xxh64>[_<tlut>|_$]_<format>.png`, `_mipN` for
  levels, `_arb` accepted): `video.dump_textures` writes each texture the game uses to `game/textures/dump`, and
  `video.custom_textures` loads any PNG of that name found under `game/textures/load` (subfolders too, read at start).
  A replacement can be any size; without its own `_mipN` files the mipmaps are generated.
- Dumping wrote each PNG on the emulation thread, and the title video gives a new 320x224 and 640x448 intensity
  texture each frame: the user's dump held 8223 of them (4.5 GB) and some 50 real textures, the title ran at 100 fps
  and the game froze at launch. The PNGs are now written by one thread of `custom_textures::dump`, shared by both
  renderers, and an intensity (I4, I8) size seen over 16 times is not dumped, as `tools/hd_textures.py` skips it.
- `tools/hd_textures.py` (also in the setup's sources) makes the larger copies: it downloads Real-ESRGAN ncnn Vulkan
  0.2.5.0 (BSD-3-Clause, checked by SHA-256) into `toolchain/realesrgan` on first use, picks the dumped textures
  without mipmaps (the menus, the map, the HUD and the 2D pictures; the 3D world's textures have mipmaps and are left
  out unless `--all`), at least 8 pixels a side, that have no copy in `load` yet (`--again` redoes them), enlarges
  them 4x (or 2x with `--scale 2`) with `realesr-animevideov3` (`--model general` uses `realesrgan-x4plus`, 4x only)
  and writes them to `game/textures/load/hd`. The textures stay on the player's computer; the game's own pictures
  are never distributed.
- The first model, `realesrgan-x4plus-anime`, smeared the minimap's one pixel lines and checkered squares into blots
  (user report: the HD map was badly made; the Cove Town map is a C4 160x160); `realesr-animevideov3` keeps them and
  draws the menus, the font and the 2D pictures about as well. The 16 pixel minimum left out the title's copyright
  line (IA4 554x15).
- Video frames are left out: the movies are decoded into I8 textures (formats 0 and 1) of one size, a new name per
  picture (576 of them, 320x224 and 640x448, after the title and the intro). A size and intensity format seen more
  than 16 times counts as video.
- Real-ESRGAN ncnn cuts each picture into tiles (200 pixels on the RTX 4070, chosen from the video memory) and loses
  the graphics card (`vkQueueSubmit failed -4`, VK_ERROR_DEVICE_LOST, `nvlddmkm` event 153, the screen flickers) when
  a tile is under about 12 pixels on a side: a 10x10 or 128x8 texture, or a 201 pixel wide one whose last tile is 1
  pixel. Every picture after it in the same run comes out wrong, mostly black with a few rows of noise rather than
  blank (85 to 90% of a run of 1000). Found by running single pictures, game closed: 8 and 10 pixel sides fail, 12,
  14, 16, 17 pass, 201x56 fails while 200x56 and 199x56 pass. Not the ncnn version (upscayl-bin 20251207 fails the
  same), not the game running, not alpha. `-t 128` failed for the same reason with other sizes. The tool now passes
  `-t 200` and pads every side with copies of its edge pixels so that `side % 200` is 0 or at least 16, then crops
  the output: the 978 textures that failed went through in one run of 4.4 s with no error.
- Opaque textures are given as RGB (the tool reads and writes PNG with `zlib`, the setup's Python has no Pillow),
  fully transparent ones are left out, and an output that is entirely zero is redone alone. The game reads RGB PNG
  files through WIC.
- Gray formats (I4, I8, IA4, IA8): the game decodes I4 and I8 as (v, v, v, v). Real-ESRGAN sharpened the colour but
  not the alpha (the sparkles under the title logo became hard white dots) and drew colour noise on one pixel line
  patterns. They are now given as gray, the output is turned back to gray (the mean of R, G and B) with alpha equal
  to it for I4 and I8, and one that drifts from the original (mean error over 12, or over 28 on the pixels that show)
  keeps its original look. That leaves out the 256x256 I4 sparkle animation frames, which every model redraws as
  sharp crosses or moves.
- Use: turn on "Dump textures", visit the menus and places wanted, quit, run `python tools/hd_textures.py` from the
  game's folder, turn on "Custom textures" and start the game again.
- Tested: a dump of the title, menus, intro and Cove Town (1453 files) gave 130 textures in 6.5 s, none blank; in the
  game at 3x the title logo, the save menus, the action bubble and the minimap are sharp and Oshawott is unchanged.

### "Make every texture HD" (Options > Advanced)

- `gx::disc_textures::export_flat` reads every texture without mipmaps from the game's files (LZ11, U8, TPL, BRRES,
  RFNT) into `game/textures/disc` under the names the game gives them (2784 textures; 246 of 255 names known from
  dumps match). `hd_textures::start` runs on its own thread: it exports, then runs `tools/hd_textures.py --source
  game/textures/disc --model <m>` with the setup's Python (`python/python.exe`) or the system's, in a job object that
  kills it when the game closes, and reads its output for the progress.
- After each run of the tool, `check` compares every file of `load/hd` with its original (`hd_textures::matches`:
  the larger picture averaged back to the original size, colour error weighted by alpha at most 30 and at most 2% of
  the pixels off by more than 64), deletes the wrong ones and runs the tool again on what is missing, one round per
  model: `realesr-animevideov3`, `realesrgan-x4plus`, `realesrgan-x4plus-anime`. What none of them drew right is
  written to `load/hd/kept.txt` and left out of later runs (user report: three more rounds for the same 40 on each
  press); deleting the folder starts over. The other models
  rescued 22 of 62 textures the first one drew wrong. About 40 never pass (sparkle frames, one pixel lines, colour
  ramps) and keep their original look; a plain enlargement of them would look the same in the game.
- Each copy that passes is then kept within its original's colours (`hd_textures::keep_in_range`): every channel of
  a larger pixel is held between the lowest and highest value of the 3x3 original pixels around it. Real-ESRGAN
  turned faint dots of the title logo's black band (24 of 255 under the letters of WONDERS BEYOND, C8 378x66) into
  white dots, and drew halos past the edges; the box-average check above cannot see either. Edges stay sharp, since
  both sides of an edge are in the 3x3 range. A copy with more than 10% of its visible pixels moved by over 64 is
  wrong and made again: that caught two noise pictures left by the old graphics card resets, which averaged back to
  their dark originals. The corrected copies are written with WIC's PNG encoder (`custom_textures::write_png`;
  `video::save_png_rgba` does not compress), on half the processor threads (at most 8): 2712 of 2726 copies changed,
  12 s, and the folder went from about 950 MB to 590 MB.
- The minimap (Cove Town: C4 160x160 `tex1_160x160_debc1fed1fbb8e68_aae87f63a6f2b704_8`) does use its HD copy (tinted
  red in a test run, the minimap turned red), but it is drawn at about 2.3 screen pixels per texel at 3x, and its
  outline has one texel steps in the original drawing that every model keeps, so it looks only a little sharper.
  `realesrgan-x4plus` and `realesrgan-x4plus-anime` smooth the steps no better and blur the small squares.
- The menu row shows the step and counts, the help line and a box in the corner of the screen (`hint::note`, below a
  skip hint) show the step out of 4, how many are done, empty and redone, wrong and made again, the time left, and the
  error on failure. The box stays 30 s after the end.
- On the user's RTX 4070: the full job takes under 2 minutes, `game/textures/load/hd` holds 2726 textures, about
  600 MB. The work folders (`disc`, `enlarging`) are removed at the end; closing the game mid-way leaves them until the
  next run.

## Bug recorder and hang report

- `video.bug_recorder` (Advanced tab, off by default, Direct3D 11): every image shown, real or interpolated, is copied
  to a ring of textures, halved until it is at most 1400 pixels wide, 360 images (three seconds at 120 fps) or 1 GB at most. The screenshot key
  then also saves the ring to `screenshots/<name>_recent/NNN.png` or `NNN_between.png` (interpolated), oldest first.
- A watchdog in `main.cpp` writes a `hang` line to the log when the game has drawn no frame for 15 seconds outside the
  options menu, followed by every guest thread (state, priority, saved pc and lr, the queue and mutex it waits on, its
  call chain read from the stack back chain) and the IPC state and trace.
- Without `WP_LOG_FILE` and outside headless runs the game logs to `logs/pokepark2.log` under the working directory
  (the install folder), after renaming the last one to `pokepark2.previous.log` (`use_default_log` in `main.cpp`). Its
  first lines give the processor, the logical processor count, mains or battery, and the Direct3D adapter with its
  driver version. The `threads` line ends with "without work": the share of the second the graphics thread slept on
  an empty queue. 100 minus busy minus without work is time it was blocked, in the driver or elsewhere.
- Direct3D 11 takes the first adapter of `EnumAdapterByGpuPreference(HIGH_PERFORMANCE)` and falls back to the default
  adapter; the exe also exports `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance` for the OpenGL path.
  Before, a laptop with two graphics cards ran the game on the integrated one (friend's Ryzen 5 5600H + RX 6500M,
  2026-11-12).
- Headless runs do not measure the input path: the input script returns before the keyboard, mouse and controller
  are read. In real play `update_wiimote` (`bluetooth.cpp`) called `input::wakes_remote` on every poll, a full sample
  with about 21 `GetAsyncKeyState` calls and one `GetCursorPos`, each a kernel call of about 0.5 us. Emulated in a
  headless run it cost 500 ms of kernel time a second on the game thread in menus and took the guest idle share from
  47 to 28 % in the main zone. The wake check now runs only while the remote is disconnected, and
  `send_completed_packets` no longer builds its event when nothing completed (5 % of the game thread).
- The `batches` log line splits the Direct3D time of each second: state, constants, vertex copy with its megabytes,
  draw calls. On the RX 6500M laptop the copy ran at 2.4-2.7 GB/s whatever the batch count, the buffer size or the
  map mode, against 15-20 on an RTX 4070; the likely cause is its four-lane link on a PCIe 3.0 machine. When a second
  with at least 128 MB of vertices runs under 6 GB/s (`WP_TRIM_BELOW` changes the limit, 1000 forces it),
  `draw_trimmed` (`gx_render.cpp`) takes over for frames that are not recorded: it finds the highest texture
  coordinate with a non-zero bit in the batch, packs the vertices up to it in ordinary memory, copies that in one
  piece and draws with a stride of 48 + 12 per coordinate; the coordinates left out come from a 16-byte zero buffer
  bound with stride 0 (`trimmed_layouts`), so the vertex shader gets the same bits as before. Never write vertex by
  vertex into the mapped buffer: that ran at 0.7 GB/s on NVIDIA. Recorded frames (in-between images) keep the full
  vertices. Cards other than NVIDIA also rewrite one dynamic constant buffer per size (`g_nvidia`,
  `WP_MAP_CONSTANTS=1` forces it), since creating immutable ones cost 40 us each there.
- Option `video.gpu_vertices` (`WP_GPU_VERTICES=0` or the settings file to switch it off, on by default, no menu entry) moves the transform unit to the
  graphics card for frames that are not recorded. `flush_run` (`gx.cpp`) then calls `pack_run` instead of building
  screen vertices: each draw is decoded into compact vertices (position, two colours, then the normal, 12 bytes of
  matrix numbers and the texture inputs only when the run needs them, 20 to 108 bytes) with 16-bit indices, and the
  run's XF state goes into rows of four floats (`begin_packed_run`): projection and viewport, position matrix, seven
  rows per texture coordinate and, when lighting is on, 40 rows with the channel controls, material and ambient
  colours, normal matrix and the eight lights. Runs with matrix numbers in the vertices share a copy of XF words
  0-0x107 and 0x400-0x467 that is sent again only after one of them is written (`g_palette_serial`). The renderer
  (`begin_run`, `draw_runs` in `gx_render.cpp`) appends vertices, indices and rows to three buffers and issues one
  `DrawIndexedInstanced` per run; the start instance reads the run's first row number from a fixed buffer of
  0, 1, 2..., and `vertex_run` loads the rows from a `Buffer<float4>`. Appending to a buffer that shaders read needs
  `MapNoOverwriteOnDynamicBufferSRV`; without it, or when the shader fails to compile, the log says "vertices stay
  on the processor". The state must be per run and never per draw: the main zone has about 21,000 draws of 7
  vertices in 600 runs a frame. Culling uses two rasterizer states (GX cull 1 is `CULL_BACK`, 2 is `CULL_FRONT`).
  Lines, points, draw logging, captures and recorded frames (in-between images, unless `video.gpu_between`) keep the processor path, and every
  pass of a multi-pass draw must take the same path or depth-equal tests fail. Shader lighting follows
  `gx_lighting.cpp` step for step, including the integer `modulate`; `WP_CPU_LIGHTS=1` leaves lighting on the
  processor for comparison. Main zone at 60 fps on an RTX 4070: GPU thread busy 57 to 29 %, vertices copied 1370 to
  390 MB a second, same frame rate. Two headless runs of the same mode differ on about 2 % of the pixels (characters
  do not move the same way), the two modes on 0.3 %, so image dumps cannot prove more than "no visible difference".
- Option `video.keep_models` (`WP_KEEP_MODELS`, on by default, no menu entry, needs `video.gpu_vertices`) keeps the
  packed vertices and indices of runs that come entirely from display lists in two fixed buffers of video memory
  (64 MB and 16 MB, `keep_run` / `draw_kept` in `gx_render.cpp`), after the display-list cache of the PokéPark 1
  recompilation. On a Ryzen 5 5600H laptop with a Radeon RX 6500M the four options together hold 60 fps in the heavy zone, where the processor path gave 25 to 42. `pack_run` looks the
  run up in `g_kept` by its first and last draw address, draw, vertex and index counts, vertex format, VCD and VAT
  (`find_kept`). `kept_content` hashes everything else the packed bytes depend on: the list bytes with their draw
  headers, the range of each indexed array the list reads (`scan_ranges` walks the indices once per list content),
  the array addresses and strides, the material colours when a vertex takes them, and the default matrix numbers.
  The second time a run shows the same hash it is stored after decoding (and hashed again, in case the game wrote
  meanwhile); from then on a matching hash draws it from the kept buffers without decoding or copying. A run whose
  hash changes four times in a row, whose arrays lie outside memory or whose array ranges exceed 64 bytes per
  vertex (hashing would cost more than decoding) is left alone for 64 frames. A changed run is stored again in its
  old place, after flushing pending draws that still read it. When the buffers are full or 32,768 lists are known,
  everything is forgotten (`forget_kept`, `reset_kept` bumps a generation). Runs under 32 vertices, immediate draws
  and runs lit on the processor are never kept. The log line `models` gives the runs drawn from video memory,
  decoded and stored each second and the KB hashed. `WP_CHECK_KEPT=1` decodes every kept run anyway and counts those
  whose bytes differ from the stored copy ("verified", "differ"): it must report 0.
- Option `video.gpu_between` (`WP_GPU_BETWEEN`, on by default, no menu entry, needs `video.gpu_vertices`) lets
  display-list runs go through the vertex shader while a frame is recorded for the in-between images (90 and
  120 fps), after `gx_frames.c` of the PokéPark 1 recompilation. Only runs whose draws all come from display lists take this path (`run_in_lists`
  in `flush_run`); immediate draws, lines and points keep the processor path and its pairing. `draw_runs` records a
  `kRuns` command with the rows of every run (`record_runs`); the vertices stay where they are, in the kept buffers
  or in the 16 MB ring, which `end_record` forces to restart at each recorded frame. A ring that wraps after a run
  was recorded, a kept run rewritten in place and `reset_kept` break the record for that frame (no images in
  between), so the option is best used with `video.keep_models`. `pair_runs` pairs each run with one of the previous
  frame that has the same key (first draw address, draw, vertex and index counts, format, row count, cull, first
  texture): runs with a single candidate vote for the camera motion (`find_run_camera`, 48 samples of current times
  inverse previous position matrix, tolerance 0.02 on rotation and 2 + 2 % on translation, at least 3 votes and a
  third), the others take the nearest of 48 candidates once the previous position is moved by that motion.
  `replay_runs` redraws each run with rows blended between the two frames (`blend_run`, `blend_palette`): projection,
  position, texture and post matrices, normal matrix, light positions and directions, and for skinned runs the
  first 21 matrices and the normal rows of the palette. A matrix whose rotation part changes by more than 0.3 of its
  scale or whose translation moves more than half its length plus 200 is taken from the current frame
  (`matrix_change`), and so is one where a single row changes by more than half of that row's own scale: the game
  draws the shadows of the Pokémon as discs seen from above the player, turns that view by a quarter turn in one
  frame when the player changes direction, and the ground's matrix into that picture has rows of very different
  sizes, so the whole-matrix test let it through and the images in between showed shadows half as large again,
  turned 45 degrees around the player. Post matrices go through the same test (they were blended unconditionally);
  the `runs` log line counts the texture matrices held back this way. A texture matrix of a unit that reads texture
  coordinates is also held back when its translation moves more than 0.05: the game changes a Pokémon's expression
  (eyes, mouth) by moving the coordinates into another part of the face texture, and blending that move slid the eyes
  and mouth across the face on the images in between (user's bug recorder capture, Oshawott). A texture that scrolls
  and wraps from 1 back to 0 is held back the same way instead of running back over the whole texture. A copy of a model that just appeared does not
  take the previous place of another copy that a later copy is nearer to (`later`, `taken` in `pair_runs`). When more than 8 and a third of the paired runs do that, the frame is a cut and gets no
  images. Unpaired runs and runs whose row layout changed are drawn as in the current frame. The camera motion
  found from the matrices is also given to the processor path (`adopt_run_camera`) when the few draws left there
  could not fit it. The log line `runs` gives the runs redrawn, paired and moved too far per frame.
- Option `system.idle_sleep` (`WP_IDLE_SLEEP`, on by default, no menu entry) lets the game thread sleep in
  `poll_interrupts` while the guest runs its idle thread, on the model of PokéPark 1's `hle_wait_for_event`: it
  sleeps until the earliest of the next retrace, the decrementer (`decrementer_wait`), the end of the sound buffer
  being played (`dsp::idle_wait`, which also refuses to sleep while the DSP has work) and the next IPC event
  (`ipc::idle_wait`), 1 ms at most, and is woken at once by the token and finish interrupts of the GPU thread
  (`gx::wait_for_interrupt`, a high-resolution waitable timer on Windows because an ordinary timed wait ends on
  the system tick). The wait ends 250 µs early and the idle loop spins for the rest; waking early only before the
  retrace and the decrementer was measured worse (late sound buffers 4 -> 40, late in-between images 1 -> 28 in
  48 s) for the same processor use. Measured headless in the heavy zone at 120 fps: game thread busy 98 -> 56-59 %,
  same frame rate, no sound block missing, stale or overwritten, mean start of a sound buffer 0.45 -> 0.85 ms
  late. A first version that slept a flat 1 ms without looking at these deadlines crackled. The GPU thread already sleeps on its queue and the draw helpers
  after 4000 pauses, so nothing else spins.
- The NVIDIA constant-buffer cache dropped all 4096 buffers whenever it was full, about twice a second in the main
  zone, so 8000 to 9000 immutable buffers were created each second (53 ms). It now drops only those not used since
  the previous clean-up, and everything only when three quarters were in use.
- The log file is opened in append mode like the redirected stderr. Before, the log wrote at its own position and
  overwrote whatever stderr had added, so the thread report after a `hang` line was lost as soon as another line came.
- The "endless loading after a cutscene" (user's logs of 2026-11-11 14:24 and 2026-11-12 01:02, both stopping after
  `ios open /tmp/Pokemon/Data.dan` while sound goes on) was the IOS descriptor number. The SDK's IPC profiler
  (`IPCiProfInit` 0x802cde40, tables at 0x805264a0) copies the name of every opened device to `0x80527520 + fd * 0x30`
  when the open reply comes back and clears those 0x30 bytes on close. The table holds 128 descriptors, the 96 entries
  of the next table follow, then the PAD variables at 0x80529f20 and, for descriptor 228, the WPAD alarm at 0x80529fe0.
  The engine handed out a new number for every open, so the 228th successful open of a session wrote a path over that
  alarm: its `next` pointer no longer led to the alarms behind it, among them the frame timer of the main loop
  (0x804ba548), and the main thread waited for ever on its message queue. `ios::open` now returns the lowest free
  number, as IOS does. Found from a copy of the hung game's memory taken with gdb (alarm queue head at r13-0x2e08).

## OpenGL renderer (macOS and Linux)

- Configuring with `-DWP_OPENGL=ON` on Windows builds the OpenGL renderer and the SDL window loop instead of
  Direct3D 11, only to test the renderer of the other systems on a Windows PC. Releases for Windows stay Direct3D 11:
  it has every feature and was measured faster.
- The OpenGL renderer has the vertex shader (`kRunSource`, lighting included) and the models kept in video memory.
  It reads the same per-run rows as Direct3D but writes ordinary depth: `(z * scale + w * offset) / 16777215`, where
  the header holds `16777215 - offset` for the reversed depth of Direct3D. `gx::project` likewise picks the reversed
  formula only for `_WIN32 && !WP_OPENGL`; with plain `_WIN32` the Windows OpenGL test build lost every 3D model and
  only the sky and the map were left.
- A hidden or occluded window does not make `SDL_GL_SwapWindow` wait, so nothing limited how many frames the GPU
  thread queued: headless, the driver's private memory grew by about 250 MB a second up to 27 GB. A fence is placed
  at every copy to the frame buffer, and the fence of the frame before is waited for at the first draw of the next
  frame (`wait_for_frame` in `flush_pending`), so at most two frames are queued, as Direct3D's frame latency of two.
  Memory then stays near 1.1 GB and the drawing time fell from 708 to 120 ms a second. Waiting at the copy itself
  held back the draw token that follows it, so the game got its temporary buffers back late, copied into buffers
  that were not the ones of the frame before and had them written back to RAM: three interleaved pairs of runs gave
  12-53 write-backs and 42-221 slow frames for the wait at the copy, none and 5-6 for the wait at the next draw.
- `WP_DUMP_SEQUENCE=first,count` writes the final image of those frames to `captures/seq` (no in-between images).
- Pixel shader variants, as in Direct3D: `variant_key` (now in gx_render_common.cpp, shared) and `variant_fragment`
  turn the TEV stages, swaps and indirect setup into GLSL constants. Without them the heavy zone ran at 54-57 fps at
  scale 3 and 59-60 at scale 1 (the generic shader was the limit on the graphics card); with them 59-60 at scale 3.
  With `GL_KHR_parallel_shader_compile` (or the ARB one) at most four compile in the background at once: starting
  sixty at a zone load froze the NVIDIA driver for 4.5 s. Without it (macOS) one variant compiles per image, 1-3 ms
  each on NVIDIA, about 30 ms for the first ones. The generic shader draws until a variant is ready, and keeps
  drawing those that fail (logged). Dead branches must not index out of bounds once the stages are constants
  (NVIDIA rejects `x[bump - 1u]` with `bump` = 0 even under `bump != 0u`), hence the `max(v, 1u) - 1u` indices.
  `WP_GENERIC_SHADER=1` turns variants off. Log line `video ... pixel shader variants ready` while some are built.
- Measured headless on an RTX 4070, frames 1500-1505 of `still.txt`: 2 % of pixels differ from Direct3D, as between
  two Direct3D runs.

## Linux, Steam Deck and Android

- OpenGL ES 3.2: on Android, or with `WP_GLES=1` elsewhere, the window asks for an ES 3.2 context and every shader
  of the OpenGL renderer is rewritten for it at compile time (`for_context`): `#version 320 es`, high precision
  for floats, integers and samplers, and dual-source blending through `GL_EXT_blend_func_extended`. Without that
  extension `WP_SINGLE_OUTPUT` keeps one colour output. On an NVIDIA desktop, `WP_GLES=1` gives an "OpenGL ES 3.2"
  context, which is how the Android renderer is tested on Windows: same picture, 60 fps.
- Fibers: bionic has no `ucontext`, so `WP_ASM_FIBERS` (on by default on Android) switches stacks with a small
  assembly routine for aarch64 and x86_64 that saves the callee-saved registers, the floating-point control words
  and the return address. The Linux CI builds the whole engine with it and runs the fiber test (1000 switches).
- Stack traces on Android use `_Unwind_Backtrace`, since bionic has no `execinfo.h`.
- Android package (`tools/build_apk.py`): the game is a shared library `libmain.so` loaded by SDL's Java activity
  (`GameActivity` only names the library). The script builds it with the NDK, compiles SDL's Java sources and
  `android/java`, then runs d8, aapt2, zipalign and apksigner itself, with no Gradle. The key is made once in
  `game/android.keystore`, which stays on the player's PC like the rest of `game/`. `tools/android_tools.py`
  downloads the NDK r30, build tools 36.1, the Android 16 platform and Temurin JDK 17 into `toolchain/android`,
  checks each against the digest of Google's repository list or Adoptium's API, then calls `build_apk.py`.
- The game data is not in the package: at start the game moves into the app's external files folder
  (`Android/data/io.github.eliasm4r.wondersbeyondrecomp/files`) and needs `game/extracted` there, copied by USB.
  Without it a message box says where to copy it.
- The activity takes every configuration change itself, as in SDL's own template: with a shorter list, the first
  rotation to landscape restarted the activity and SDL ended the app.
- Touch controls (`touch.cpp`): a floating stick in the left 45 % of the screen and the Wii Remote buttons on the
  right, sized from the screen's height (`input.touch_size`), placed inside the safe area that SDL reports so a
  notch never covers them, drawn over the game at half resolution. They hide when a gamepad or a key is used and
  come back at the next touch. The Menu button and Android's back button open the options menu. `WP_TOUCH=1` turns
  them on elsewhere. Until 2026-11-16 the touch state only reached the scripted input path, so player one ignored
  it: it is now added in `device_sample` next to the gamepad.
- A finger that lands on neither the stick nor a button turns the camera: its movement goes to
  `free_camera::add_mouse`, 1900 counts per screen height at 100 %, scaled so `camera.touch_speed` replaces the mouse
  speed. In Cake Contraption (attraction mode Aim) the same finger is the Wii pointer instead, converted to the
  picture with `video::image_point`; a tap (under 300 ms, under 4 % of the height of travel) also holds A for 150 ms,
  so a tap aims and shoots. In Power Bash (mode Shake) the touch A becomes `kMotionShakeLeft`, one strike per press,
  as the keyboard's strike keys; 2 drops the bomb through the existing Two to A swap.
- Shaking the phone: SDL's accelerometer, in g, shakes the remote for 250 ms whenever the force differs from gravity
  by more than 1.1 g (`input.phone_shake`). Walking or tilting stays far below that.
- While touch is in use the button prompts and the dance badges keep the Wii Remote's own pictures, since the touch
  buttons carry the same names (A, B, 1, 2, + and -).
- Options on phones: the Keyboard page of Controls becomes Touch screen (`input.touch`, size, opacity, phone shake,
  camera), and the rows that mean nothing there are left out (fullscreen, Discord, the bug recorder's key). In the
  menu a finger taps on release, so a drag can scroll the list (one row per 6 % of the height) without changing a
  row; a finger that lands on a slider drags it; a tap outside the menu closes it. The bottom bar then says "Tap a
  row to change it" and "Back: close".
- Background: when Android sends `SDL_EVENT_WILL_ENTER_BACKGROUND` (through an event watch, on the Java thread,
  before the surface is destroyed) the GPU thread is asked to stop; after its next swap it releases the OpenGL
  context and waits, and the event watch waits up to 2 s for that. The game thread then waits for the GPU as usual,
  so the whole game stops. On `SDL_EVENT_DID_ENTER_FOREGROUND` the GPU thread makes the context current again on the
  new surface. Without this the GPU thread kept drawing on a destroyed surface.
- Vibration: with no gamepad in slot 0, the Wii Remote's rumble plays on the phone's vibrator through SDL haptics
  (`input.rumble`).
- On Android stdout and stderr go through a pipe to logcat (tag `WondersBeyond`).
- The automatic internal resolution is 2x on Android instead of 4x: phone GPUs are far slower.
- `tools/android_tools.py --install` also downloads Android's platform tools and, through adb, installs the package,
  copies `game/extracted` (and `game/textures`, and `game/nand` with `--saves`) to the app's folder and starts it.
  Folders adb creates there belong to the shell user with mode `drwxrws---` (group `ext_data_rw`), and the app, which
  sees `Android/data` straight from the lower file system, could not open them: the game said its files were missing
  (Xiaomi, HyperOS 3, Android 16). The script then opens them with `chmod 777` (folders) and `666` (files).
- First run on a phone (Redmi Note 13 Pro 5G class, Snapdragon 7s Gen 2, Adreno 710): 5 fps on the title screen with
  the processor 80 % idle. simpleperf (the package is `profileable`) showed the drawing thread 68 % in the Adreno
  driver's `memcpy` under `upload_run`: each `glMapBufferRange` of the 16 MB vertex ring, even unsynchronized, copied
  the whole buffer and flushed the commands. With `GL_EXT_buffer_storage` the three run rings (vertices, indices,
  rows) are now created once with persistent, coherent mapping and written in place. Each ring is used in two halves:
  entering a half puts a fence after the other one and waits for the fence put when this half was left last time.
  Result: 30 fps on the title screen, drawing 22 ms per second instead of 1050. The limit is then the game's own
  thread (90 % busy, the DSP taking about 40 % of it). Kept models still use `glBufferSubData`: they can be rewritten
  in place while a draw that reads them is still queued.
- Fonts on Android come from `/system/fonts` (Roboto, Noto Sans, Droid Sans Mono).
- On Android and in the Steam Deck's gaming mode (`SteamDeck=1` or a gamescope display) the game opens on the whole
  screen and the title bar is never drawn.
- Linux setup: `Setup.sh` downloads python-build-standalone 3.12 (digest checked), then the same setup as on Windows
  downloads nodtool, CMake, Ninja and Zig 0.17.1. Zig is the compiler (`zig cc` and `zig c++` behind small wrapper
  scripts in `build/zig`), so nothing has to be installed on the system, which matters on SteamOS where the system
  is read-only. SDL3 is built by the CI on Ubuntu 22.04 (old glibc, so it loads on newer systems) and shipped in the
  setup zip under `installer/sdl3`; the game finds `libSDL3.so` next to itself through an `$ORIGIN` run path.
  The number of compile jobs follows the memory (640 MB each above 1.5 GB) so a 16 GB Steam Deck does not swap.
  The setup writes a `.desktop` entry in `~/.local/share/applications` (and on the desktop if asked); on the Steam
  Deck, "Add to Steam" on that entry puts the game in gaming mode.

## Code notes

What the code added for frame interpolation, the timers and the input changes does, kept here since the sources hold no comments (CONTRIBUTING.md). Each entry names the declaration or line it describes.

### `engine/include/wp/gx.h`

- `size_t gpu_backlog();`: Bytes of commands sent by the game and not yet run by the GPU thread.
- `bool frame_owed();`: True while the GPU thread has not reached the last token the game sent: timer interrupts wait for it.
- `bool take_frame_held();`: True once after frame_owed made the timers wait: the GPU thread is late.

### `engine/include/wp/gx_render.h`

- `struct DrawSource`: What frame interpolation needs to place a draw between two frames: the draw's identity across frames, the clip position of each vertex the game sent, and for each emitted vertex the one it came from.
- `uint64_t exact = 0;`: The key plus where the positions come from, so copies of one mesh are told apart; 0 when unknown.
- `uint32_t camera = 0;`: Identifies the projection and viewport: draws sharing them move together when only the camera moves.
- `bool interpolating();`: True while frames are recorded to be interpolated: draws then pass their DrawSource.
- `void finish_frame();`: Draws the interpolated images of the last frame copy; called once the game has its draw-done or token signal.
- `bool service_presents();`: Shows the queued images whose time has come; called often by the GPU thread. True while images still wait.

### `engine/include/wp/gx_state.h`

- `bool fit_motion(const float (*from)[4], const float (*to)[4], size_t count, float matri...`: Fits the matrix that takes each clip-space point `from` to its `to`, leaving out the pairs that do not follow the rest (things that move by themselves). False when too few pairs agree on one motion.

### `engine/include/wp/frame_pacing.h`
- `FramePlan plan_frame(double& next, double period, int rate, uint32_t max_images);`: The interpolated images of the frame just made: their places between the previous frame (0) and this one (1), whether this frame is shown, and the time between images. next carries the place of the next image across frames; 0 starts again on a shown frame.
- `AlarmPeriods frame_alarm(uint64_t input, uint64_t period, uint64_t pending, int fps, bool movie);`: The frame alarm's period and pending period for a frame-rate limit (docs/NOTES.md, "45 and 90 fps").
### `engine/include/wp/perf.h`
- `struct Sample`: The figures the performance overlay shows; -1, 0 or empty when unknown, drawn as a dash.
- `SystemFigures system_figures();`: The last CPU, GPU and RAM figures. The first call starts the sampler thread, which reads them once a second while `overlay.show` is on.
- `double gpu_engine_percent();`: The busiest adapter's 3D engine use, also keeping this process's share for gpu_process_percent. The first call only starts the counters and returns -1.
### `engine/include/wp/perf_overlay.h`
- `void update();`: Called by the window's 16 ms timer: draws the overlay image again when a new sample, level, corner or window height comes, and hides it when `overlay.show` is off.
- `options::Rect corner_rect(int client_width, int client_height, int width, int height, ...`: The overlay's place in the window, shrunk when the window is too small for it.
### `engine/include/wp/input.h`

- `uint32_t keyboard_buttons(const keymap::Bindings& keys, const std::function<bool(int code)>& down, bool aiming);`: The Wii Remote buttons the held keys give; with aiming, a mouse button bound to 1 gives A.
- `void upgrade_bindings();`: Called once at start: US letters to this layout, old default keys to the new ones (once, `input.bindings_version`), `pad.*=auto` to real buttons (see "Controls").

### `engine/include/wp/color.h`

- `inline constexpr Range kRanges[] = {kBrightness, kContrast, kSaturation, kGamma};`: The color settings and their slider ranges, in percent; the menu builds its sliders from them.
- `Adjust current();`: The four settings as factors (100 % is 1), clamped to their ranges.
- `uint32_t apply(uint32_t rgb, const Adjust& adjust);`: The present shaders' color step on one 0x00RRGGBB pixel, for screenshots; the pixel comes back unchanged when every factor is 1.

### `engine/include/wp/control_names.h`

- `std::string pad_button(int physical, padmap::Family family);`: The name printed on that button of that family of controller, in the menu language for translated ones.
- `std::string pad_binding(const padmap::Binding& binding, padmap::Family family);`: Combos joined by ", ", buttons of a combo by " + ", an em dash when empty.
- `std::string key(int code, const std::function<uint32_t(int code)>& character);`: A key as the player sees it; character gives the character the layout writes for a key, 0 if none (tests pass their own layout).
- `std::string key(int code);`: Same, with this computer's layout.
- `std::string keys(const std::vector<int>& codes);`: Keys joined by ", ", an em dash when empty.

### `engine/include/wp/gamepad.h`

- `int held_physical();`: The first physical input (padmap::Physical) held on any gamepad, or -1: what the menu binds to an action.
- `padmap::Family shown_family();`: The family whose button names the menu shows, published by the gamepad worker; Xbox when the worker does not run.

### `engine/include/wp/padmap.h`

- `using Combo = uint32_t;`: One bit per `Physical`; a combo is pressed when all its buttons are held.
- `Binding default_binding(size_t action, bool sideways);`: The default buttons of an action for the game's grip.
- `Binding parse_binding(const std::string& text, size_t action, bool sideways);`: `none` is empty; `auto`, empty text or only unknown names give the default.
- `std::string format_binding(const Binding& binding);`: The text form stored in settings.ini; `none` when empty.
- `std::string without(const std::string& text, int physical, size_t action, bool sideways);`: The binding without the single-button combo of physical, as text.
- `uint32_t buttons(const Pressed& pressed, const Mapping& mapping);`: A held combo that is a strict subset of another held combo is left out.

### `engine/include/wp/keymap.h`

- `std::string localize(const std::string& list, const std::function<int(int letter)>& let...`: The letters of a default binding are positions on a US keyboard, given back as the letters at those positions on another layout: W, A, S, D become Z, Q, S, D on AZERTY. letter maps a US letter to the local one.
- `int local_letter(int us);`: The letter at the US position of us on this computer's layout.
- `std::string local_defaults(size_t index);`: An action's default binding on this computer's keyboard layout.
- `const char* previous_defaults(size_t index);`: The US defaults used before 2026-11-11, or nullptr for an action whose default did not change.
- `std::vector<size_t> outdated(const std::function<std::string(const std::string& key)>& value, const std::function<int(int letter)>& letter);`: The actions still on their old default whose new keys no action keeping its keys holds; no key ends up on two actions that did not share it before.
- `bool mouse(int code);`: Mouse buttons and the wheel.
- `std::vector<size_t> unlocalized(const std::function<std::string(const std::string& key)...`: The actions whose letters differ on this layout, when every one of them still holds the US defaults (a file written before the layout was followed); empty once any of them was changed.

### `engine/src/app/main.cpp`

- `timeBeginPeriod(1);`: Waits of a millisecond, not the default 15.6: frames shown 8 ms apart at 120 fps depend on it.

### `engine/src/gpu/gx.cpp`

- `struct Vertex`: A draw's vertices share one Vertex: only the attributes the layout sends are written, the rest keep the draw's defaults.
- `template <int Bits>`: Each n-bit channel value as the byte the float path rounded it to.
- `void begin_vertex(Vertex& vertex)`: The attributes a draw's layout does not send.
- `for (uint32_t k = 0; k < 2; k++)`: Without lighting each channel is its material, from the vertex or from the register.
- `bool g_recording = false;`: While frames are interpolated, each emitted vertex notes the vertex of the draw it came from.
- `bool g_in_list = false;`: Inside a display list, whose bytes stay at one place in memory from frame to frame.
- `uint64_t draw_key(uint8_t command, uint32_t count, const Layout& layout, const uint8_t*...`: Identifies a draw from one frame to the next: the same mesh sends the same command, layout, texture and, when its positions come from an array, the same indices.
- `bool indexed = layout.position.mode == kIndex8 || layout.position.mode == kIndex16;`: Indexed positions: the array they come from; inline ones: where the display list holds them. Inline positions sent through the FIFO have no lasting place and only the plain key.
- `std::atomic<uint32_t> g_frame_holds{0};`: Times the game's timers waited for a token (frame_owed) since the last report.
- `g_frames += static_cast<int>(render::take_interpolated_frames());`: Interpolated frames count as shown frames, less the game frames left unshown at 90 fps.
- `std::atomic<uint32_t> g_token_sent{0};`: The last token the game sent with an interrupt and the last one the GPU thread reached (frame_owed).
- `static bool bp_next = false;`: GXSetDrawSync writes the BP opcode as a byte, then the register as a word. A vertex byte taken for one only sets a wrong token, which the next real one replaces.
- `bool frame_owed()`: The game frees the buffers of a frame when its token interrupt comes, and takes the next frame's buffers when its frame alarm fires. With the GPU thread a little late the alarm came first: the game took fresh buffers every frame (EFB copies to ever new addresses, each written back to RAM), then ran out of heap in the pause menu. The alarms wait for the token the GPU thread still owes, for 100 ms at most.
- `if (unreached && now - since > std::chrono::milliseconds(1) && !g_frame_late.exchange(t...`: Most holds last one poll, between the token and its interrupt. Only a real wait means the thread is late.
- `bool take_frame_held()`: Asked right after a token: true when the timers waited more than a millisecond for it.
- `while (g_gpu.items.empty())`: While images wait for their time the thread polls every millisecond: a timed condition wait rounds up to the 15.6 ms system tick with MinGW, a sleep does not.

### `engine/src/gpu/gx_render.cpp`

- `constexpr uint32_t kVertexCapacity = 1 << 18;`: Large enough for a whole frame of the open zones, so an interpolated frame can draw the vertices already uploaded.
- `PixelInput vertex_moved(VertexInput input, float4 moved : MOVED)`: An interpolated frame draws the frame's vertices again with the halfway positions beside them; w = -1e30 keeps the vertex and w = -2e30 moves it with camera number x.
- `constexpr size_t kMaxBetween = 3;`: Interpolated images made per real frame at most: 3 lets 30 fps content reach 120.
- `constexpr size_t kMaxCameras = 8;`: Projections per frame whose camera motion is followed (the scene, the menus, a reflection): the shader's array size.
- `struct PendingBatch : BatchState`: The batch being gathered: its vertices are g_triangles from begin on.
- `struct RecordedDraw`: Frame interpolation (docs/NOTES.md, "Frame interpolation"): each frame is recorded as the commands it ran, then run again with every draw matched in the previous frame halfway between its two positions, and shown in between.
- `struct ReplayTarget`: An EFB copy target as the replays see it: they draw into a twin started from what the target held before the frame first copied into it, so the game's own texture keeps the real frame's result. Effects that read last frame's copy, like the pause menu's blurred background, would otherwise run once more per interpolated image.
- `struct RecordedTarget`: A target copied into during the recorded frame, with its texture and view (owned references).
- `bool twin = false;`: The frame sampled the target before copying into it: replays use a twin.
- `[[gnu::used]] const char kBuildSalt[] = "SALT6335";`: Windows Smart App Control sometimes blocks a fresh build; changing these bytes and rebuilding gets past it.
- `size_t g_frame_vertices = 0;`: Vertices of the recorded frame already drawn, which is also where the next batch goes in the vertex buffer.
- `uint32_t g_interpolated_ready = 0;`: Interpolated images of the last real frame waiting to be queued.
- `[[maybe_unused]] static const bool started = []`: Several compilers: entering a zone asks for dozens of variants, drawn by the slow generic shader until ready.
- `uint32_t draw_batch(const BatchState& pending, const ScreenVertex* vertices, size_t total)`: Returns where the vertices start in the vertex buffer, or ~0u when they did not fit in one piece.
- `if (start != g_frame_vertices)`: The interpolated frame draws from the vertex buffer: each batch must sit where the frame's count says.
- `if (g_recording && source && source->key != 0)`: A draw culled whole still counts in the order draws are matched in.
- `void note_copy_target(ID3D11Texture2D* texture, ID3D11ShaderResourceView* view, ID3D11R...`: The recorded frame's first copy into a target. A target the frame sampled before copying into it builds on its own last content (footprints, the pause menu's blur): replays draw into a twin started from what the target held. Any other target is filled again before it is read, so replays copy straight into it. Twins for every target took gigabytes at 6x, and the allocations that then failed broke the shadows and the textures.
- `void prune_twins()`: Twins of targets no longer copied into are let go.
- `constexpr float kMaxStep = 0.5f;`: A vertex that moves more than this between two frames, in screen halves, belongs to another object or a camera cut.
- `uint32_t step = std::max(1u, draw.positions / 8);`: A few vertices are enough to tell another object or a camera cut.
- `struct EfbSnapshot`: The EFB's color and depth at one moment. The game may build on what the last frame left in the EFB (the pause menu does), so each replay starts from the EFB as the real frame found it, and the real frame's EFB is put back after.
- `constexpr uint32_t kByCamera = 0xFFFFFF00u;`: As a match's partner: no draw of the previous frame, the draw follows camera number (partner - kByCamera).
- `constexpr double kStillScreen = 2e-3;`: The projections of the frame whose camera motion was found: `back` takes a clip position of this frame to where the same point of the world was in the previous frame. How far, in units of the screen's half, a point may sit from where its camera's motion puts it and still count as standing still. The fit's own error reaches about 1e-3 during a turn; a mover this slow moves less than a pixel a frame.
- `size_t second = kMaxCameras;`: A second motion found under the same projection (kMaxCameras when none), and whether this one is such a second.
- `double g_time_pairing = 0.0;`: Time the images took since the last "replay" log line: pairing the draws, filling the moved positions, sending the commands again.
- `std::vector<uint8_t> g_world_camera;`: Per draw of the recorded frame paired with the previous one: the camera whose motion it follows (kMaxCameras: none) and whether it moves in the world. A thing that stands still takes the camera's motion alone, as the draws that follow the camera do, so a footprint and the ground under it get the very same depth.
- `double g_forward[kMaxCameras][4][4];`: Per camera: the inverse of its motion, from a clip position of the previous frame to the same point of the world seen by this frame's camera.
- `bool moves_in_world(const RecordedDraw& draw, const RecordedDraw& before, const CameraM...`: True when some vertex of the draw is not where the camera's motion alone takes its pair: the thing moves in the world. The limits are well above the motion fit's error on the scenery (about 1e-5 of the screen, 2e-7 in depth).
- `if (std::isnan(a[0]) || std::isnan(b[0]) || a[3] <= 0.0f || b[3] <= 0.0f || std::fabs(b...`: Points off screen or near the eye are left out: dividing by a w close to 0 blows the fit's error up.
- `Stillness stillness(const std::array<float, 4>& a, const std::array<float, 4>& b, const...`: Whether one vertex stands still in the world under a camera's motion, the test `moves_in_world` runs on a draw's sample points.
- `bool replay_between(const std::vector<std::pair<uint32_t, uint32_t>>& matches, float t,...`: Draws the recorded frame again with each matched draw at time t between the previous frame (0) and this one (1).
- `size_t follow = stillness(*a, *b, g_cameras[camera]) == kStill ? camera`: Inside a draw that moves, a vertex that stands still follows the camera like the still draws do. A vertex shared by a still piece and a moving piece of one model was placed by two formulas, up to half the still limit apart: thin lines of background between the polygons of PokÃ©mon and of the ground on the images in between (user captures of 2026-11-11).
- `float motion[kMaxCameras][4][4];`: Each camera's motion from this frame back to the previous one, taken as far as time t asks.
- `const double (*forward)[4] = g_forward[camera];`: A thing that moves in the world: its previous place seen by this frame's camera, then halfway in the world, then through the camera's motion like the ground under it.
- `static std::vector<std::pair<const RecordedTarget*, ReplayTarget*>> twins;`: The copy targets' twins start from the frame's beginning; draws sampling a target sample its twin.
- `enum PairKind : uint8_t { kNoPair, kCountChanged, kSameCount, kOnly };`: Pairs this frame's draws still unmatched with the previous frame's free draws of the same key, in drawing order. A trusted key keeps its pairs however far they move, only counting them toward a camera cut: a near piece of ground moves a lot on screen, and leaving it at the new frame's place opens cracks with its neighbours. How sure a pair made by drawing order is: the key was drawn once in each frame, as many times in both, or not.
- `template <typename Body>`: Runs body(i) for i in [0, count) on the GPU thread and a few helper threads. The bodies only read shared state and write their own slots.
- `void match_by(uint64_t RecordedDraw::*key, bool trusted, std::vector<uint32_t>& partner...`: Pairs the draws of one key kind. Whether a pair is close enough is checked after, for all candidates at once.
- `struct Slot`: The previous frame's draws by key, in an open-addressing table: each slot holds the next free draw of its key and how many draws of each frame carry the key.
- `uint32_t g_match[6] = {};`: Places every draw found in the previous frame at evenly spaced times between the two frames and runs the frame's commands again for each, into the interpolated images. Returns how many were made. Draws since the last "replay" log line: paired with a key drawn once, paired by order, rejected, unpaired from a list or an array, unpaired inline, following their camera.
- `void find_cameras(const std::vector<uint32_t>& partner, const std::vector<uint8_t>& kind)`: Finds each projection's camera motion from the pairs that cannot be wrong: keys drawn once in both frames.
- `constexpr size_t kMaxSamples = 8192;`: Three points a draw for the first draws, then one: the whole scene stays sampled, far parts included, at a bounded cost.
- `static std::vector<std::array<float, 4>> rest_from;`: The game draws part of the scene with one projection but another view: far scenery placed around the camera moves differently from near ground when the camera follows Pikachu. Fitted as one, that whole part counted as moving, some of its pieces did not, and the two kinds were placed by different formulas: thin lines of sea showed between pieces of ground. The pairs the first motion leaves out get a motion of their own.
- `bool near_camera_path(const RecordedDraw& draw, const RecordedDraw& before, const Camer...`: True when the draw's pair sits about where the camera's motion alone would have put it: the pair is right, and the thing barely moves in the world.
- `std::vector<std::pair<uint32_t, uint32_t>> g_matches;`: The draws of the recorded frame paired with the previous frame's, as (draw, partner) with partner a draw of the previous frame or kByCamera + camera; whether the frame is a camera cut.
- `void pair_frame()`: Pairs the recorded frame with the previous one.
- `static std::vector<uint32_t> partner;`: Exact keys first, so copies of one mesh pair with themselves; then the plain keys for meshes whose arrays move.
- `constexpr uint8_t kNoDraw = 255;`: Per draw: the g_match column it counts in (kNoDraw for none), and its partner or kByCamera + camera when it moves in the images (kUnmatched when it stays at the new frame's place).
- `if (pair && camera < kMaxCameras && kind[d] != kOnly && fixed_on_screen(draw, g_previous...`: A paired draw whose positions are the same in both frames is fixed on the screen and stays with its pair. On the 2D projection the "camera" is fitted from the HUD pieces drawn once; when the minimap slides away (character switch, scene camera) that motion is the slide, and at more than 0.05 of the screen per frame the HUD pieces drawn several times no longer passed `near_camera_path`: they followed the slide by half a step on the image in between, the screen trembled and a black bar kept under the picture rose about 10 rows into view (user capture of 2026-11-12, images 079 to 087). Reasoned from the capture and the code; the switch screen could not be opened in a headless run (the scripted A only makes Pikachu wave there).
- `if (camera < kMaxCameras && !(pair && (kind[d] == kOnly || (kind[d] == kSameCount && ne...`: A mesh drawn many times (grass, trees, water tiles, shadows, footprints) is paired by drawing order, and the order shifts whenever one copy enters or leaves the view: each copy then slid toward its neighbour's old place for one image, which made them blink and tremble. Such a copy follows the camera instead, as a thing that stands still in the world, unless its pair is sure or sits where a slow mover would have been.
- `column[d] = 2;`: A mesh drawn many times under a projection with no known motion, like the footprints and shadows the game draws from above into the ground's decal texture: its order shifts whenever one is added, and each copy slid toward its neighbour's place, ghost footprints on every image in between. It stays put.
- `column[d] = partner[d] == kRejected ? 2 : (draw.exact != 0 ? 3 : 4);`: Left at the new frame's place: rejected for moving too far, or with nothing to pair with.
- `g_camera_cut = moved_too_far > 8 && moved_too_far * 3 > g_matches.size();`: Most draws jumping at once is a camera cut: the frame is shown twice rather than blended with the last scene.
- `bool g_paired = false;`: The pairs in g_matches belong to the recorded frame.
- `int g_display_hz = 0;`: Refresh rate of the window's monitor, 0 until a frame is shown: interpolated frames need 100 Hz or more.
- `void end_record()`: The recorded frame becomes the previous one, and the next frame is recorded when 120 fps is on.
- `g_vertex_cursor = kVertexCapacity;`: The next frame starts at the beginning of the vertex buffer.
- `double g_period = 1.0 / 60.0;`: Time between real frames, averaged: 1/60 in the zones, 1/30 in the title menu.
- `double g_slot = 1.0 / 120.0;`: Time between two shown images.
- `struct FrameEnd`: What a frame copy leaves for finish_frame, with the clear that came with the copy: it belongs to the next frame.
- `const char* const g_dump_sequence = std::getenv("WP_DUMP_SEQUENCE");`: WP_DUMP_SEQUENCE=<first frame>,<frames>: saves each frame's interpolated images then the frame itself, in the order they are shown, to captures/seq. Images are made for every frame, late or not.
- `void finish_frame()`: The interpolated images are drawn here, after the game got its draw-done or token signal, not at the frame copy: the game waits for that signal, and making it wait for the replays too slowed its loop until, in the pause menu and the camera, it took fresh buffers each frame and ran out of heap (garbled backgrounds, then a crash).
- `uint32_t between = static_cast<uint32_t>(std::max(1.0, std::round(g_period * 120.0) - 1...`: Enough images in between to show 120 per second.
- `constexpr size_t kBehindBytes = 256 << 10;`: Much of the next frame already waiting means the GPU thread is behind: no images until it catches up.
- `bool late = gx::take_frame_held();`: The game's timers had to wait for this frame's token: the thread has no time left for images.
- `bool saved = end.copied && g_recording && save_efb(g_efb_after);`: A late frame still keeps its EFB, or the next frame could not have images either.
- `static auto report = started;`: Once a second: how many frames got images, how many were late, and what the images cost this thread.
- `g_efb_before_valid = saved;`: The next frame's replays start from this frame's end only when it was kept and the EFB keeps its size.
- `static auto last = std::chrono::steady_clock::now();`: Pacing report: how evenly frames reach the screen, once a second.
- `struct ShownImage`: Images waiting for their time on screen: copies, so the next frame can be drawn before they are shown.
- `void service_deferred()`: Shows the oldest image whose time has come.
- `size_t skipped = ready > 2 ? ready - 2 : 0;`: Two due at once is a late call: the older goes now and the other at the next call. More are skipped.
- `g_last_shown = now - image.due < std::chrono::duration<double>(g_slot) ? image.due : now;`: Keeps the cadence from the planned time unless the image is late by more than a slot.
- `bool present_frame(void* window_handle, double aspect)`: With 120 fps the interpolated images go out first and the real frame last, evenly spaced over a frame.
- `static uint64_t queued_frame = 0;`: The game presents every retrace; a frame drawn at 30 fps comes twice and is queued once.
- `auto now = std::chrono::steady_clock::now();`: The new images follow the ones still waiting, unless those reach half a frame ahead: then the screen is behind and they are dropped so it catches up.

### `engine/src/gpu/gx_render_common.cpp`

- `double scale[4] = {};`: Each coordinate is scaled to a similar size first: depth is millions of times larger than x and y.
- `constexpr int kRounds = 5;`: Five rounds: all pairs, then only those the last fit placed within the limit, in units of the screen's half. The last two limits follow the error of the kept pairs: in a fast turn a few movers within 0.01 still pulled the fit off by a pixel or more, enough to split pieces of ground that should meet.
- `double limit = kLimits[round];`: The first fit takes the movers in too and is off for everyone by about their share of the error: the limit after it grows with the typical error, so the scenery is kept and the movers left out.
- `double system[4][8] = {};`: Least squares: (sum f f^T) row = sum to_r f, for the four rows at once.
- `double trace = system[0][0] + system[1][1] + system[2][2] + system[3][3];`: A flat scene (a menu: one depth, w = 1) leaves directions with no data: a small weight keeps them solvable.
- `for (int r = 0; r < 4; r++)`: system[j][4 + r] / system[j][j] is the weight of scaled input j in output r.

### `engine/src/gpu/gx_render_gl.cpp`

- `bool interpolating()`: shortcut: frame interpolation is only in the Direct3D 11 renderer, port it when Linux and macOS builds need 120 fps.

### `engine/src/input/gamepad.cpp`

- `constexpr float kMenuStick = 0.6f;`: In the menu the stick counts only along its main axis and pushed well past the dead zone, so moving down a list never slips sideways onto a value.

### `engine/src/input/keymap.cpp`

- `static constexpr UINT kScanCodes[26] = {0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23,...`: Scan codes of the letters on a US keyboard, A to Z.
- `return us;`: shortcut: SDL builds keep the US letters; map them through SDL_GetKeyFromScancode when Linux needs it.

### `engine/src/platform/options.cpp`

- `if (type != Kind::Choice && type != Kind::Slider && !(type == Kind::Toggle && action ==...`: Left and right change values and sliders; an on/off box changes only when it is accepted.
- `std::string label_key = row.kind == Kind::Pad ? "keys." + key.substr(4) : key;`: A gamepad action reuses the label of the keyboard action with the same name.

### `tests/engine/runtime_tests.cpp`

- `const float camera[4][4] = {{0.99f, 0.0f, 0.00000002f, 0.03f}, {0.0f, 1.0f, 0.0f, -0.01...`: A camera that turned and stepped between two frames, as one matrix on clip coordinates with depth in the millions.
- `if (i % 5 == 0)`: One pair in five belongs to something that moves by itself.
- `for (auto& t : to)`: Pairs with nothing in common have no motion to find.
- `from.clear();`: A menu: everything at one depth with w = 1, shifted by a fixed step.
- `auto azerty = [](int letter) { return letter == 'W' ? 'Z' : letter == 'Z' ? 'W' : lette...`: AZERTY: the letters at the US positions of W, A, Q and Z.
- `auto us_file = [](const std::string& key)`: A file holding the US defaults moves to this layout's letters, unless one of them was changed.
- `std::function<std::string(const std::string&)> file_reader(...)`: Reads a settings file kept in a map, as `outdated` reads settings.ini.
- `custom["keys.a"] = "Space";`: A player who put Space on A keeps the old 2 key: the new default of 2 would share Space with A.
- `menu.select(1);`: An on/off box ignores left and right, so a stick drifting sideways never flips it.

## Vulkan on phones (2026-11-16)

Measured on a POCO X6 (Adreno 710) with GPU timestamps around every render pass (the `Vulkan GPU busy` log line):

- The game window must not ask for the renderer's name before it exists: `window_title` calls `api_name`, which waits for
  the window, so the window thread used the plain game name until the window is made (black screen with the FPS display on).
- Android answers `VK_SUBOPTIMAL_KHR` on every present while the compositor rotates an identity swapchain in landscape.
  Rebuilding on it made 25 swapchains a second (13 fps). The swapchain is now pre-rotated (see the next section), and
  `VK_SUBOPTIMAL_KHR` only makes the renderer compare the screen transform with the one the swapchain was made for.
- The TEV pixel shader was the cost (EFB passes 35 ms a frame, 3.7x at 4x the pixels). A phone's GPU keeps arrays indexed
  per pixel in memory, and with specialization constants the stage loop stayed a loop, so the registers, konst colors,
  swap tables and the eight gradients stayed arrays. The shader now keeps them as separate values, unrolls the stages when
  specialized, and takes gradients only for the coordinates a stage reads: 20 to 60 fps in the park, 10 ms of EFB a frame.
  OpenGL ES did not have the problem because its variants are source with literal constants.
- With the old shader, scale 3 made the driver reset the GPU (`VK_ERROR_DEVICE_LOST`).
- Phones cap the refresh rate in the system settings (`peak_refresh_rate`): a 120 Hz screen set to 60 Hz stays at 60 Hz
  whatever mode the game prefers, so in-between images never start.
- `game/env.txt` (one `NAME=value` a line) sets environment variables at start on Android, for tests over adb
  (`WP_RENDERER`, `WP_SCALE`, `WP_FPS`, `WP_INPUT_SCRIPT`).

## Vulkan objects flashing on older Adreno drivers (2026-11-19)

On the POCO X6 (Adreno 710, driver 512.615, Vulkan 1.1.128, forced with `WP_VK_ANY_VERSION=1`), objects (ground,
windows, trees) went black, vanished or jumped for one frame, even standing still at 30 fps. OpenGL ES on the same
phone never did it.

- Ruled out on the phone: the Khronos validation layer with synchronization checks (0 hazards; its only report, a
  descriptor pool used past its size because `reset_submission` never reset the pool at `pool_used`, is fixed: pool 0
  is reset on reuse and each pool counts its sets), a test mode with `vkQueueWaitIdle` after every submit and full
  barriers around every pass (still flashing at 15 fps), in-between images (none drawn), CPU vertices, the generic
  shader and kept models. The Vulkan renderer built for the PC (below) shows no flash in 600 still frames.
  `WP_VK_VALIDATE=1` turns the Khronos validation layer on when its library is packed in the APK (`=2` leaves out the
  synchronization checks); its messages go to the log.
- Cause: the driver loses part of a frame when SurfaceFlinger's GPU work preempts the game. Godot issue #125576
  and its test project (`fredruss/qualcomm-vulkan-driver-bug`) show the same flashes on an Adreno 730 with driver
  512.615.98, only with Vulkan and only while Android composes the screen on the GPU; a high queue priority removed
  them (0 of 2084 frames). Android composes our layer on the GPU at every frame because the swapchain was made in the
  window's orientation (`VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR`) while the panel is portrait: the display hardware
  cannot turn it. OpenGL ES drivers pre-rotate on their own from the transform hint, so they never hit it. Google
  measured that pre-rotation stops SurfaceFlinger's preemption almost entirely and lowers the GPU clock by 40 %.
- Fix: the swapchain is made in the panel's natural orientation with `preTransform = currentTransform`, and the
  screen pass turns everything it draws: `fullscreen.vert` rotates its corners by a specialization constant (quarter
  turns) and `turn_to_screen` maps the viewport and scissor rectangles (Google's pre-rotation formulas). The queue
  asks for `VK_QUEUE_GLOBAL_PRIORITY_HIGH` through `VK_KHR_global_priority` or `VK_EXT_global_priority` and falls
  back to the normal priority when the driver refuses (NVIDIA answers `VK_ERROR_NOT_PERMITTED`). Pending presents are
  drained before the swapchain is destroyed (the present thread could still hold the old one).
- Switches for tests: `WP_VK_PRE_ROTATE=0`, `WP_VK_HIGH_PRIORITY=0`. The log says `picture turned by N quarter turns`
  and `queue priority high|normal`. `adb shell dumpsys SurfaceFlinger` shows whether our layer is composed by the
  display hardware (`DEVICE`) or on the GPU (`CLIENT`).
- `WP_VK_FLASH_METER=1` counts the flashes on the phone itself: every finished frame is shrunk to 64x36 on the GPU and
  read back a few frames later, and a frame counts as a flash when at least 6 cells jump away from both neighbours that
  agree with each other. The log gets one `flash meter` line a second. Standing still in the park it reads 0 on the PC
  for minutes; animated menus and loading screens give false flashes, so compare runs standing still.
- The Vulkan renderer builds for the PC for tests: configure a separate folder with `-DWP_OPENGL=ON
  -DWP_DESKTOP_VULKAN=ON -DWP_GLSLC=<NDK shader-tools glslc> -DWP_VULKAN_INCLUDE=<folder with the NDK's vulkan and
  vk_video headers> -DWP_VULKAN_LIBRARY=C:/Windows/System32/vulkan-1.dll`. `WP_VK_HIDDEN=1` keeps Vulkan in headless
  runs (no window is shown, so nothing is presented) and `WP_DUMP_SEQUENCE=first,count[,step]` saves the frames.
  Buffers fall back to plain host memory when the device-local host-visible heap (256 MB without resizable BAR) is
  full.

## Screen pass savings on phones (2026-11-19)

- A Redmi Pad Pro (same Adreno 710, 1600x2560) with Vulkan forced runs at 21.6 ms of GPU a picture in the park, so it holds 30 fps and
  drops below when effects add work. EFB passes cover 89% of the picture on average (`Vulkan EFB passes draw in` log line), so
  shrinking their render area would gain nothing: the cost is the drawing itself.
- At 30 fps the screen was redrawn at every display refresh (about 2.7 ms of GPU each at 2560 lines). Vulkan now presents a
  repeated frame only when an overlay, the touch controls, the window or the swapchain changed (`WP_VK_REPEAT_PRESENTS=1` brings
  back the old behaviour).
- The touch controls image covers the whole screen but is mostly transparent: both renderers now draw it only in the cells of a
  24x12 grid that hold visible pixels.

## Native AX mixer

- `hle_audio::wanted()` is on everywhere; `WP_DSP_EMULATED` brings back the emulated DSP. It was first on for Android and macOS only, where the interpreted DSP microcode could not keep up and the sound stuttered. On Windows the recompiled microcode still took 10 to 19 % of the game thread on a player's i5-1035G1 (30 fps, game thread 85 to 99 % busy). Park of the user's save at 30 fps, two runs each: game thread busy 65.7/62.4 % with the DSP, 54.8/54.7 % with the native mixer; guest idle 59/68 % -> 70/70 %. Recordings of the same stretch (`WP_DUMP_AUDIO`) have the same loudness and spectrum.
- macOS OpenGL (Apple M5, 4.1 Metal) reports no program binary format, so `programs_gl.bin` keeps only the variant keys there (format 0, no binary). At launch each known key is compiled from source and drawn once with an empty scissor, since Apple builds the Metal pipeline at the first draw: a log from a Mac showed images of 65 ms, one per new variant, for 2-3 s at every scene start.

## Metal renderer (macOS)

- `engine/src/gpu/gx_render_metal.mm` replaces the OpenGL renderer on macOS (`WP_METAL`, on by default; `-DWP_METAL=OFF` keeps OpenGL). Apple's OpenGL 4.1 runs on Metal underneath, cannot compile in the background and keeps no program binaries; a Mac log showed 15 fps for 2-3 s at each scene start and frames slower than the GPU load explains at 3x.
- Same memory layout as the OpenGL renderer: row 0 of every render target is the top of the GX picture. OpenGL got there by negating y; Metal and Direct3D have y up in clip space and row 0 at the top, so the vertex shaders keep y and the full-screen triangle always uses `1 - 2 * corner.y`. Metal's default front face (clockwise) is OpenGL's counter-clockwise seen through that flip, so the GX cull bits map unchanged.
- Depth stays OpenGL's 0 to 1 (clip control) convention, with depth clamping instead of clipping, as `GL_DEPTH_CLAMP`.
- Vertices are read in the vertex shaders from raw buffers (`vertex_id`), so one pipeline serves every model layout. Index offsets are kept even: the index buffer offset stays a multiple of 4 bytes.
- Metal samplers have no LOD bias: the shader multiplies the texture gradients by `2^bias`, which is the same level choice.
- Pixel shader variants and their pipelines are built with the completion-handler calls of Metal; the generic shader draws until they are ready. Every pipeline used (blend word, vertex kind, variant key) is recorded in `pipelines_metal.bin` and rebuilt in the background at the next launch.
- `tests/engine/metal_shaders_test.mm` builds every shader and pipeline on the macOS workflow's Metal device.
- Apple GPUs remove hidden pixels before shading unless the fragment shader can discard. When the alpha test passes for every alpha value, the variant is built with `WP_NO_DISCARD` (an extra key word), so opaque draws keep that removal and early depth.
- When the game clears the whole shown picture with color, alpha and depth on, and no EFB pass is open (the usual clear right after the XFB copy), the next pass starts with Metal clear load actions instead of loading the old tiles and drawing a clear triangle.

## Online puppets: sounds, jump, lightning, map

- A looping sound must be stopped through the sound module's slot 0x64 (0x800be4b0). The manager stop 0x80068210 alone
  leaves the id in the module's list at +0x2c, and the module's update starts the sound again.
- The game rewrites a model's world height every frame, so a puppet jump goes through the model's local matrix height
  (model object +0x28). The base height is world +0x58 minus that local value. The shadow stays on the ground.
- The Thunderbolt beam is effect 0x20010005 with specializer 0. It needs 0x8005dbd0 with two point pointers right after
  its creation, 0x8005dc40 to move it and 0x8005dde0 to stop it. A handle is checked against its pool entry before use.
- The minimap (0x8016d710) places the free IconGolePoint panes from the last slot down, with the zone's MapUIParam
  origin and scale. A slot the game takes for a quest marker is left to the game.
- Punching also tries the 8 ports around each endpoint, and a joiner accepts its host from any port of the same address,
  because some routers change the port for each destination.
- The effect manager has a single Thunderbolt specializer slot (pool at +0x150), and the game does not check for a failed
  allocation. The pool is built once by 0x8005b4e0 with fixed sizes (0x4c4-byte entries, a u16 next list, the count at
  pool + 0xc). Each entry is a standalone object reached through the effect entry, so after that function returns the
  pool is rebuilt with 4 entries. A puppet's beam only takes a slot when another stays free for the local player, and a
  local beam request releases puppet beams (0x8005dde0, flag 1) only when no slot is left. With a single slot, a second
  player's beam was always dropped. Puppet effects also leave 16 free entries in each effect pool for the local game.

## Online relay and field changes

Players whose router blocks direct UDP fall back to a WebSocket relay held by the room's Durable Object. A joiner opens it after two failed join attempts, and the host opens it when a room poll reports a relay user. Each client sends at most one packet per player every 66 ms, because incoming WebSocket messages count against the Workers Free daily limit. Past that limit the relay fails and nothing is billed. The relay is Windows only for now.

Puppets must be removed as soon as the scene manager's changing flag (0x804bae98 + 0x2c) is set. The check runs before the scene manager's own step: one step with the flag set is enough to make removing them crash. If they stay alive, the old field never finishes unloading and the game stays on a black screen. Puppets are shown again every frame because cutscenes can hide them.

## Online sessions: relay, version, leaving, overlays

- The relay is a WebSocket per room. Windows uses WinHTTP over HTTPS. Linux, macOS and Android use one plain socket client on port 80, because they have no shared TLS library here and the packets are the same ones sent in clear over UDP.
- A relay thread reconnects with a growing pause, and treats 10 seconds of silence after traffic as a dead socket. A 404 means the room is gone.
- Packets carry the game version at a fixed offset, so a mismatch can be reported whatever the rest of the layout becomes. Clients refuse a host of another version; a host keeps playing and shows a notice.
- A goodbye packet announces a clean exit. A client that loses the host retries for 30 seconds, and a 404 on the room means the host closed it.
- `WP_ONLINE_RELAY_ONLY` drops direct packets to test the relay path.
- A puppet's own state machine keeps starting `Fall0` and `NorIdle0` on the whole body, which replaced the synced run. `MotionStart` now clears the part mask of those starts (r8 = 0), so only synced motions reach the model.
- Map icons are red in their texture and ignore vertex colors. The tint uses the material's TEV colors: register 1 red at +0x18, register 0 green and blue at +0x12 and +0x14. They must be restored when the game takes the slot back.
- Some fields, such as the lighthouse (1111), do not mount every file of a hero model. The loader then keeps a null reader and calls through it at 0x800158e8. The NPC animation and data files of a hero only exist in the resource pools when the field loaded them. A puppet is only created once each file from 0x800fcef0 is in one of the four pools or on the disc.
- When a field lacks those files, the puppet code requests them itself with 0x800169f0(manager, name, pool 3, async 1, 1, 1, 0, 0, stack +8 = 0, +0xc = 0), the same call the field Pokémon loader makes, and waits for 0x80017290(manager, handle) to return 1. A name that is already requested only gains a reference, and the name is in the lookup before its data is loaded.
- Pool 3 must be empty before the next field loads (0x800181c0, polled by the scene state machine 0x802073e0), so each requested file is released with 0x80017a30(manager, handle, 1, 0) when the scene changes. A file still loading is released on a later pass once it is ready: releasing it early crashed the next field's loader.
- Fields such as 0002 and 0003 keep a list of Pokémon handles for delayed reactions (system at r13 - 0x3618, waiting list + 0x40, active list + 0x48, 0x24-byte nodes with the handle at + 4, node pool + 0x50, free slots + 0x54, free head + 0x5c, count + 0x5e). It drops a handle only when it sees the object in state 4, and calls through the object otherwise. Puppets are destroyed at once, so their handle is unlinked from both lists and its node returned before `kDestroy`.
- Events hide Pokémon through a reason mask at model + 0x81, which the show flag at + 0x82 does not clear. Puppets are not in the list an event restores, so `follow` clears the mask through model slot 0xcc. Slot 0xcc (0x800b3100) takes any of the 8 bits as the reason, so all 8 are cleared.
- The game reads only the newest packet of each player once a frame, and a packet carries at most 16 events. Packets that arrive together (relay batches, network jitter) lost the events of the earlier ones, so attacks and effects were sometimes missing. Each player now keeps the events of earlier packets (up to 64, deduplicated by serial). After half a second without a local player (dialogues, cutscenes), the events held so far are skipped so they do not play all at once.
- Oshawott and Snivy attack with a held 1 button. Their attack has three parts: the charge (`EffectOn`), a flash attached to a joint (effect module slot 0x78, 0x800a10a0) and a projectile. The projectile is a real `Shot` made by the DischargeModule (accessor field + 0x88, getter slot 0xa0) through 0x8009d920(module, id, point, direction, mode). The shot starts its own trail effect, on its own module, so the effect hooks never saw it.
- The flash passes two values on the caller's stack: a byte at r1 + 0xb that attaches it to the model and a word at r1 + 0xc. Both are sent with the event.
- A puppet's DischargeModule only lists its own shot ids in a ring at + 0x74 (data, room + 0x78, first + 0x7c, count + 0x80, 12-byte entries: id, most at once, extra). An unknown id makes 0x8009d920 return -1, so the replay adds the id with room for 4 shots.
- 0x801184b0 starts a shot's effects when the shot's age (state + 0x20) equals the entry's age. A shot made by the replay is updated for the first time at age 1, so its age-0 trail never started. `shot_effect_at` shows age 0 once to shots made in the current or last frame.
- Two identical models close together (two players on the same hero) made the in-between images swap single parts between them: each part took the nearest copy of the last frame, and a tail or a foot can be nearer to the other model's. When a part has the same number of copies (2 to 4) in both frames, `pair_runs` now pairs all copies at once with the assignment of smallest total distance. In a test with a twin running around the player, frames where only some parts crossed went from about 90 a minute to 2; whole-model swaps, which are real changes of draw order, are kept. Position over the network was measured smooth at 60/60, 60/240 and 240/60 fps, so the flicker with different settings came from these images only.
- Tepig's charge goes through `EffectOn` and Pikachu's Thunderbolt through the beam events. In a test with a hero forced at load, no damage was logged on either side when the replayed shots flew.
- Sound replay scales f1, which goes to parameter 0 of the CRI player. That parameter is volume in the usual CRI numbering, but the binary has no names to prove it.

## Synced co-op

- The current hero is the save byte `+0x14a9` (0 Pikachu, 1 Oshawott, 2 Snivy, 3 Tepig). Written before a zone loads, the zone loads that hero even when the story has not unlocked it: Tepig at chapter 3070 walked the first zone without a crash. The game's own switch menu (A, then up or down with the remote held sideways, then 2) only lists unlocked heroes.
- `online.hero` forces it at every zone load while online and keeps the save's hero in `online.saved_hero`, written back at the first zone load once offline. With fewer than four players online the game's A switch menu stays on, so a player can also play the hero nobody plays; a change of the save's hero byte in the park is then stored in `online.hero`, so the next zone load keeps it. Test: A, then `0x8` (left with the remote sideways) and 2 in the menu switched Oshawott to Pikachu, and the other game recreated the puppet with the new hero. Online now starts from the environment before the first zone, so a test run loads the chosen hero at once. Two games (host Tepig, guest Snivy) each showed the other's hero.
- Hosting or joining opens the attraction lobby (scene 5) once the park is playable: the test attraction request with `ExplanationSkip` forced to 1 goes straight to its "Choose your Pokémon" cards. The lobby offers the heroes whose bit is set in the save byte `+0x14a8` (1 Pikachu, 2 Oshawott, 4 Snivy, 8 Tepig): it is set to 0x0f while the lobby is open and put back after. The choice arrives as the `PlayerId` scene parameter (0 to 3) that the lobby gives the attraction; the attraction scene (4) is then swapped for the park (0).
- The park takes its zone from the save bytes `+0x14a6` (area) and `+0x14a7` (zone) at `0x8020b924`, after a call that sets them to 07 01 when coming from the lobby; `FieldDataLoad` (`0x80122480`, r4 area, r5 zone) is hooked to load the zone the player left instead, and forces the online hero before every zone load (the lobby goes straight to the park, with no frame in between).
- Zone exits: answering yes to "Go to ...?" makes the exit script add the `ChangeField` scene parameter, then send command 3 to the script dispatcher `0x802045b0`, which calls `EndScene` (`0x802076a0`, return address `0x80204684`); the park scene then restarts on the new zone. Online, that `EndScene` is held (the screen stays black, the game waits) while another player in the same zone is not also waiting at an exit; then `EndScene` is called from the next frame. Each player sends a waiting flag (bit 2 of the presence flags word, with its kind in bits 3-4: 0 zone exit, 1 story scene, 2 attraction; a wait only counts players waiting for the same kind, so a player in a scene next to an exit does not let the exit go) from taking an exit until the next zone has loaded, so a player who walks through at once still counts for the ones holding. Entering an attraction is held the same way: an `AttractionId` scene parameter added in the park (not by the online hero choice) makes the next `EndScene` wait for every player of the zone within 30 units, with "Waiting for the other players at the attraction (n/m)". A player whose zone reads 0 (still loading) is not counted. Test: `WP_ATTRACTION=1,35` on the host and `1,50` on the guest: the host waited from 61.9 to 80.0 s, then both were in the lobby (scene 5). Two players who say yes at two different exits both leave (each used to wait for the other for ever on a black screen), then whoever left by another exit than the host is brought to the host's zone a few seconds after arriving.
- Shared progress: every 5 seconds in the park (never while the online hero choice has all four heroes unlocked for its lobby) each player sends their whole 0x14c0-byte save in 64-byte pieces (bit 4 of the presence flags word, one piece per packet). Before a zone loads, a save from a later chapter (`+0` u16) replaces the story part (`0x0`-`0x1190`, which leaves berries and the per-hero counters alone); friendship (`0x28`, 8 bytes per species, the higher points win), the collection (`0x1071`), quills (`0x10c0`) and unlocked heroes (`+0x14a8`) are merged either way. A player behind in the story, or in another zone than a more advanced player (or the host when even, until the player has once been in the host's zone, so that a player who goes on alone through an exit is not pulled back), is taken to that zone by restarting the park scene. A player behind in the story is taken there even in the same zone (the zone reloads with the shared story), so a chase or fight won by one player ends for everyone; this waits for a second check 10 seconds later and never happens during a story scene, so two players who play the same scene a moment apart do not reload the slower one. Test: `WP_FAKE_LEAD=seconds,chapter` sends that chapter in the shared save after that many seconds from the first share; guest at 1210 joined the host zone at 46.9 s (1210 -> 3070), then with the host faking 3080 the guest reloaded the same zone at 86.9 s (3070 -> 3080), once.
- Story scenes: online, a player in a story scene (the test of "Skipping story scenes": MnEvFrame shown, or MnFdMap hidden for 60 steps) sends the waiting flag. When a story scene starts while another player of the zone does not send it, `SceneManagerRun` is not called (the game stays on its last image, still shown) until every player of the zone sends it, with "Waiting for the other players to join the scene (n/m)". A scene that starts while the player is already leaving through an exit is never held. A player who starts a scene alone in the zone plays it at once, so the first one never blocks the others. A scene less than 2 seconds after the last one is never held (a question inside a scene hides the scene for a moment). Test: `WP_FAKE_STORY=from,to` (seconds since start) counts as a story scene in that window; with the host at 45-50 and the guest at 60-66, the host waited from 45.6 to 63.6 s. Nobody can go on alone: a wait ends when the others arrive or leave the session (holding + for 1.5 s used to do it, removed 2026-12-22). The note under the count lists the names of the players still awaited. A waiting player's name label gets its wait in brackets ("hosty (at the exit)", in a scene, at the attraction), so the others know where to go; labels are overlays, missing from saved frames, so this was not seen in a test. During a story scene, a player whose hero is less than 3 units from the local hero (scenes move every hero to the same scripted place) and who is also in a scene is shown beside the hero instead: 3.5 units to the side along the camera's ground right axis (right, left, then twice as far for the next ones, by player id order) and 1 unit further from the camera. Two games at the same spot: each showed the other at 19.5 0.3 8.0 during the scene and back at 17.0 0.3 9.0 after. Three games on one PC: a third instance needs its own folder through `WP_ROOT` (a folder with `game/nand`, `game/settings.ini`, `game/game.toml` and junctions to `game/extracted`, `disc`, `textures` and `res`; remove the junctions with `rmdir`, never a recursive delete). Host and second player in a scene at 62 s waited for the third one until 78 s, then the second player showed the host at 13.5 0.3 8.0 and the third at 20.5 0.3 8.0, one on each side. Zone exit with three games on the chapter 1210 save (all through `WP_ROOT`, at Vieux-Port; route at 300 % speed: `0x2` 33-35 s, `0x1` 35-39 s, `0x2` 39-45 s, `0x1` 45-48.5 s, 2 at the "Go" bubble, `0x8` twice, 2), started 8 s apart: the first waited from 55.5 to 72.6 s, the second from 63.6 to 71.6 s, the third went through at once, and all three arrived at Plage du Ressac at 464.0 162.7 -73.0. A player who quits while awaited releases the wait once the connection drops: the host waited at the exit from 55.6 s, the other game was closed at about 71 s, and the host went through at 75.8 s.
- Shared hits catch up: each hit also sends the life left after it (event offset x, current life +0x8 minus the damage). A game applying it takes the larger of the damage and its own life minus that value, so a lost or unmatched hit is made up by the next one and two players hitting at once still add up (both 10, hits of 2 and 3 at once: each ends at 5). Not seen on a real enemy: the plaza objects the attack test hits (`LifeModuleImpl`s 16 bytes apart, words 80445E40 80445E60 0 0) read 0 at +0x8 and +0xC, so for them it changes nothing; the shared hits themselves went through as before (15, 7.5, 10 in the other game).
- Toward attractions played together (research, nothing kept): the title adds the scene parameter `Single` (park) and the multiplayer sequencer reads `AttractionId`, `PlayerNum`, `PlayerId`, `FromMulti`, `ReturnToPark`, `ExplanationSkip`, `PokemonId` (strings at `0x80453940`-`0x80453980`; `Multi` at `0x804B03E0`). Adding `PlayerNum` 2 next to the park's `ExplanationSkip` when entering an attraction gives a "Choose your Pokemon" screen with J1 and J2 cursors, no crash; swapping `Single` for `Multi` at the title goes straight to the Cake Contraption lobby, the same J1/J2 screen with `PlayerNum` 2. A second scripted remote (temporary `WP_INPUT_SCRIPT_2` for channel 1) connects and sends its reports (A seen in mode 0x33), but J2 never reacts: the game picks players' remotes elsewhere, likely in the title's multiplayer menu. The main loop (`0x8002CC90`) disconnects every remote whose byte in the 4-byte table at r13 - `0x36B4` (`0x804B0DAC`, 01 00 00 00 in single play) is 0 while it reads connected (+`0x2C00`), through `0x80034100` (WPADDisconnect, kept off by the recomp); setting the second byte to 1 did not make J2 react either. In headless runs the file menu's "Multiplayer attractions" entry is enabled only on a save with attractions open, and neither the D-pad (sideways or not) nor the pointer moved its cursor, so the real multiplayer flow was not reached. Next step: reach that menu in a window, then compare memory before and after a second remote joins.
- The lobby's cards do not follow the hero bits one by one: with `+0x14a8` set to 0x0e (Pikachu's bit cleared, to keep the heroes others play out of the choice) the lobby showed Pikachu, Oshawott and Snivy, and Tepig was the one missing, so the byte gives a count of heroes in order. Heroes taken by other players can't be greyed out this way.
- Every challenge kind: the game has five (`EventBattle`, `EventChase`, `EventHideSeek`, `EventSurvive`, `EventTreasure`), and only the chase and battle steps were watched. The field HUD has layouts common to all of them: `MnFdStart` (the start banner), `MnFdTime00`/`MnFdTime01` (timers), `MnFdWin`, `MnFdLose`, `MnFdEnd`. While a start or timer layout is shown it counts as a challenge step like the chase and battle steps; a win, lose or end layout ends the challenge at once and no step counts for 300 steps after it (the chase step can go on during the result). Each one logs "challenge layout ... shown" when it shows. Not seen in a real challenge yet; free play with attacks and an exit (two games) showed none of them.
- Challenge won by another player: while a challenge runs, the zone is never left for the others' progress, so a chase won by one player went on for the rest. Now a player of the zone seen sending the challenge wait during this challenge whose shared save then shows a later chapter or a new friend (100 points or more where the local save has less) reloads the zone at once with the shared progress, which ends the chase or fight for everyone. Only progress made during the challenge counts: the first shared save seen from each such player once the challenge runs is kept as its baseline, and the reload needs a later save beyond that baseline as well as beyond the local save (a friend made in the zone before would otherwise reload the next shared challenge at once). With the faked lead sent before a challenge (75-120 s), both games only took the usual zone reload before it and none during it. Test: both games in `WP_FAKE_CHALLENGE=55,110`, the host with `WP_FAKE_LEAD=35,3080`: the guest reloaded at 71.9 s (1210 -> 3080); the host reloaded too, because the faked chapter is only in what it sends.
- Scene skip together: online, holding + for a second in a story scene no longer skips it at once: the player sends a skip flag (bit 5 of the presence flags word, kept while the skip runs) and waits, with "Skip the scene: waiting for the other players to hold + (n/m)", until every player of the zone sends it; then each game starts its own skip. Nobody skips alone, and pre-rendered movies follow the same rule. In a co-op story scene + is kept from the game, so it never opens the PokePark Pad there. `WP_FAKE_STORY` also counts as a scene for the skip. Test: both games in a faked scene from 45 s, the host holding + at 62 s (script time) waited from 73.7 to 86.7 s, the guest held at 72 s and both skipped at once. A challenge only counts steady HUD steps: several chase or battle calls in one step used to fill the 30-step streak at once (a false challenge start right after a held scene).
- Zone of a player: published as soon as the park runs, during movies and from the co-op Pokemon choice on, even if the hero has not moved. It used to wait for the first move, so in a scene right after a load everyone looked alone and could skip alone.
- Held scenes: `SceneManagerRun` is phase 1 of the main loop (0x8002cc90, phase number at 0x804ac6e0, run through 0x80383800, hooked as `LoopPhaseRun`). While a scene is held, phases 4 to 9 (animation, camera, characters) are skipped too. Two games then play the cave scene 0.04 to 0.10 s apart, against 2.0 s before.
- Other players in story scenes: scene actors are separate Pokemon moved by bones. A scene object playing a motion named `Ch####...PokePos` has one node per actor (`PikachuPos`, `PochamaNlPos`) with its exact ground place and heading. The other players' heroes are set beside `Pikachu`'s node, unless the scene already has that hero as an actor. Movies (`/Movie/DmCh*.mo`) are videos and cannot show them. A character that is still loading is never removed: that crashed a three-player scene start (call to address 1 from 0x800b46b0).
- Pokemon choice: once every player is there, the choice runs in the same input lockstep as attractions (poll numbers from 0x40000000, nothing read for the first 90 polls and until every player is ready, button 1 and B left out since leaving has its own path). Sending only the current buttons lost short presses, and one player could start while another stayed on the question. A player who drops out is played by a stand-in that confirms.
- Dialogue bubbles: the text writer's state 3 is only the end of a page that has another one after it. The last page is closed by the bubble itself (0x8016eab0, hooked as `MessageBubbleStep`; the writer is at +0x5C): in state 3 or 5 (+0x0C) it closes once the script sets +0x1A. That flag now waits for the other players like the pages do; before, one-page bubbles were never shared. Test in the cave: the second player read 11 s late, both bubbles closed together; with a second player who never reads, the first stays on the bubble. Pages never wait during an agreed scene skip: each game turns them at its own speed, and four players once blocked each other on a page the fastest had long passed.
- Co-op menu switches: picking the sign makes the file list leave with its own animation, reads the two files again and opens the list again, on the same night sky, with no black and no title screen (`file_list_step`, hook on the list page's step `0x801578b0`). The page (vtable `0x80458860`) has its state at +4 (2 waiting, 4 leaving, 0 gone), its result at +0xC (2 = back) and the title's menu object at +0x10; that object's file loader is at +0x4C: `0x80184300` starts it, `0x80184370` steps it (0 busy, 1 done), and `0x80157ff0` opens the page from the summary at `0x804d2a50`. The page is kept in state 4 while the files are read, so the menu object never sees it close. Back in the co-op list does the same toward the usual files. Only the return from the Pokemon choice still goes through the title, hidden: black veil, sound off, input alarm and retrace sped up like a scene skip (`rush_menus`), 0.9 s. Starting the adventure picks the chosen row and then does what the first row does (page input 0x80156d00, hooked as `FileMenuInput`: 0x801840e0, page state 4), so the cursor no longer climbs to the first row. The Join row is usable as soon as the menu opens. The adventure's Pokemon choice does not draw `MnAmBg` (the Cake attraction's castle; the title's night sky `MnStStartBg` is behind it) nor `MnAmCharaEffect` (sparkles on the Pokemon advised for the attraction, always Oshawott).
- The world shared by the players of a zone (`game/coop_world.cpp`; everyone needs the same version, the packet magic changed). Object numbers are the same in every game. Hits: `DamageModule` Set `0x8009C810` is hooked, the own hero's hit is sent (event kind 11, with the flags in the event's 32-bit `d`: a crate only breaks with `0x08000000`) and put in just before the target's module reads it (`0x8009C580`); a puppet's own hits are dropped. Pokemon: each packet carries up to 4 of them (number, place, heading), and the player nearest to a Pokemon leads it. Challenges: the state is at +8 of the status module (0 countdown, 1 running, 2 won, 3 lost, 4 over, 5 closing), set by `0x800BFD20` (module, state), owner accessor at +0x20 (tables `0x80436000` to `0x80440000` are the challenges). A change from 1 to 2 is sent (event kind 13) and played by the others. `0x80046700` and `0x800467E0` only stop a challenge. A chased Pokemon is 20 % faster per player after the first, 40 % at most (top speed measured 28.0 alone, 33.0 with two).
- Timburr's attack lesson (chapter 590, object `0x10050000`) only accepts Thunderbolt: attack type 8 and `0x20` in the low byte of the hit flags. The charged attacks of the other heroes (types 2, 4 and 0x10) are turned into that for this one target at this chapter. Checked with the three heroes alone, and Snivy with Tepig together.
- Dialogue places: player 1 stays at the game's place, player 2 at the right, 3 at the left, 4 behind (`coop_place`, host first, then by id). A puppet whose body is over 4 units away from the height sent by its player is put back at that height: the body used to fall through the ground for ever after a sudden climb, which drew the player sunk in the ground.
- Fights and chases: in the park, with n players in the zone, damage dealt to any life other than the player's is divided by n (life x n), and a chased Pokemon's movement energy is scaled by 1 + 0.1 (n - 1), on top of the cheats and the hard mode. Each such hit on a `LifeModuleImpl` (table `0x80445e40`) is sent as event kind 11 (life address, damage) and the other players apply it to the life at the same address when it has that table and the same most life (+0xC, sent in the event's f2; the current life is +0x8), so the life goes down by everyone's hits in every game (the addresses match: a plaza object was `0x80c81808` in both games). Event kinds at 13 or more make a packet invalid. Attraction scores: Dance Inferno keeps its score at the dance (r3 of the dance frame `0x801B8230`) + `0x1F68` (13000 at 120 s, then the 69000 shown at the end, in a run of `WP_DANCE_AUTO`; the save is not written after an attraction). The others were found by comparing two memory copies taken during a run (score seen on the saved frames), then the writer from a `WP_TRACE_CALLS` build with `WP_WATCH`: Power Bash `0x801C7800` (its step, hooked as `BashStep`, r3 + `0x2D48`), Flight of Fancy `0x801D37C0` (hooked as `FlightScore`, r3 + `0x7DF4`), Cake Contraption `0x801B1B30` (the points added on a hit, hooked as `CakeScore`, r3 + `0x8D68`); Flight and Cake get the same object in r3. Power Bash and Flight count their shown score up toward the real one, so the value is final once the results show. Headless: the input script also takes the shake bit (`0x10000`) and a pointer (`from,to,buttons,x,y`, 0,0 the centre); Cake with the pointer swept over the targets and A gave 7800, the shown result; Flight logged 1790 and Power Bash 7383 (after picking Stop, `0x1` twice then 2), both as shown. The score goes out when the attraction scene ends, so after "Play again" only the last game counts. Online, leaving an attraction with a known score sends event kind 12 (a = attraction, b = score) once back in the park, and every game that played the same attraction lists the players by score for 15 seconds ("Attraction scores", only with two results or more). During the attraction the score also goes out once a second when it changed (the event is kept outside the park, where the others are sent at zone 0), and the same box shows "Live scores" while two players or more have one; it stays up until the attraction ends. Test with two games and Dance Inferno: the guest logged the host's score each second (1000 up to 17000), then the final 17000 back in the park. Test with two games, `WP_ATTRACTION=2,30`, the host with `WP_DANCE_AUTO`: both logged "joiny scored 0" and "hosty scored 17000". Headless: Oshawott's hit of 5 became 2.5 and the other game logged the same 2.5 on that life. The chase speed is not checked in game (no chase in the test scripts). Toward a barrier on challenges: `nsDelhi::nsEvent::EventChallenge::__ct` (USA `0x80044FA0`, PAL `0x80044F50` by the sizes of the 25 functions around it, the same match that gives the known chase step) runs five times when a zone loads, one per challenge kind, so it does not mark a challenge start. In the field the "2 Talk" bubble is the layout `MnFdActionCommand` (caller `0x801430D0`), and talking opens `MnFdMessage` (caller `0x80143248`), which stays marked shown after the talk. In zone 0302 at chapter 3070, running up the path (`0x2` sideways for 2.3 s at 300 % speed from the start spot) reaches the Snivy on the path, but it is already a friend and only chats: no challenge was reached. Probes on the battle event (USA to PAL by the same match): `EventBattle::virt0x18` (`0x80040D00`) ran 3 times on its object right after the zone loaded, then not once while idle or talking for 50 seconds, so a call after that likely marks a battle running; `EventChallenge::virt0x18` (`0x80046B90`) runs every few steps on the challenge objects, idle or not; `EventBattle::virt0x4_0xC` (`0x8003EE70`) once at load; `EventChallenge::virt0x4_0x10` (`0x80045270`) once per challenge object at load. Challenge barrier (not checked on a real challenge): a challenge counts as running while the chase step (`ChaseStep`) or `EventBattle::virt0x18` (hooked as `BattleStep`) has been called at least every 2 steps for 30 steps, and for 120 steps after the last call (the 3 calls at zone load stay below that, and a Pokémon that only runs away from the player never calls the chase step). When one starts in the park while another player of the zone does not send the challenge wait (kind 3), `SceneManagerRun` is held as for story scenes, with "Waiting for the other players to start the challenge (n/m)", until they do or + is held. Test: `WP_FAKE_CHALLENGE=from,to` counts as challenge steps; host 55-75, guest 70-90: the host waited from 56.1 to 74.0 s.
- The co-op sign on the title shows only while the file list ("Choose a game file") is on screen. The file list layout `MnStStartSave` stays marked shown (+0x2C) in the file's own menu ("File 1": go to the park, multiplayer attractions, options) and in its sub-menus; its byte +0x35D is 4 while it comes in and 6 while it stays, 2 while it leaves and 8 once gone, so bit 4 means on screen. Test: the sign came at 14.9 s on the list, went at 17.2 s when file 1 opened, came back at 22.1 s after going back, went again at 25.2 s.
- Synced co-op save: each file is its own NAND file (`GD0`, `GD1`, their copies `GD0M`, `GD1M`, photos `Pic0`, `Pic1`) in `title/00010000/53324c50/data`. The game reads them at boot, again when the file list opens, and the chosen file when it is picked. While synced co-op is on at the title (latched there, so a player who drops offline in the park keeps writing the co-op files until back at the title), these names go to `data/coop/` instead. A file is 0x14C0 bytes of data, the zlib CRC32 of them (big endian), then 28 bytes left over from memory. A missing file gives "Save file 1 is damaged. Erase it?" (the other button goes back to the Wii Menu), so the co-op folder is first filled with the file the game writes when it creates a new game (header `005A`, play time 0:00, its fixed records), with its CRC. Picking it opens the file's menu like any started file, which the co-op menus need; an all-zero file would go straight into a new game. Test: the user's real files kept their dates while the co-op file 1 went through the new game.
- Hero switch below four players: the game's A menu lists the heroes whose bit is set in `+0x14A8`, read again while the menu is open (with Snivy's bit cleared it showed Pikachu, Oshawott and Tepig). In synced co-op only the host may open it, and only when a hero is free; on A the byte gets the free heroes and the host's own (locked or not), and goes back to the save's value once `0x804BB280` (1 in free play, 8 or 9 from A until the menu has closed) is 1 again. Test with two games (host Oshawott, other Pikachu): the host's left + 2 gave Snivy instead of Pikachu, the other game's A did nothing, and the byte went back to 3 when the menu closed.
- The co-op Pokémon choice has its own backdrop and music. `coop_lobby_backdrop` (`game/coop_menu.cpp`) reuses the `MnAmBg` layer: the layout's root pane is at +0x40 (root > Pos > SRT > Back, Right, Left, Center), a pane's material at +0x28 and the material's pictures at +0x40 (pointer to: data, palette, width/height at +8, format in the top four bits of +0x18). Center (728x450 CMPR) is redrawn as a 256x144 RGBA8 blur of the park from the 64x36 colours in `game/park_backdrop.inc` and stretched to 878x480; the others are hidden. The game dims this layer to 69 %, so the colours are stored brighter. If the layer does not look as expected it is hidden and the night sky shows.
- `0x80067d30` starts a sound by its number (r4), music included: in the common bank 10 is the attraction menu and 15 the Colosseum menu, so `MusicPlay` swaps 10 for 15 at the co-op choice.
- Talking together in synced co-op. The player's action update (`0x800f1090`) picks what is in reach (r30 = kind, 1 for a Pokémon to talk to; r31 = its object number, the same in every game) and asks the pad at `0x800f19e8` whether action is pressed (`0x8009a7b0`, hooked as `PadPressed`). The press is held back until every player of the zone asks for the same Pokémon; pressing again or walking away takes the request back, and nothing has started yet, so nobody can get stuck. In the conversation each player reads at their own pace; only the end of a speech bubble (`0x8016eab0`) waits, by comparing how many bubbles each one has read. A player who is not in that conversation never holds the others.
- The game has no collision between the hero and another player's character. `puppets_push` moves the local hero only, by half of the overlap each step and through the game's own move (walls hold), and other players are drawn where they really are, so both screens agree. In a conversation the game puts every hero on the same spot: there, and only there, the others are drawn beside the hero.
- Trainers (Raichu, Dewott, Servine, Pignite, all in zone 0102) each teach one hero, so talking to them, their test fight and their lessons are for one player: `coop_alone()`. An object's species is the u16 at +0xA (species numbers index the name table at `0x8044DA20`: 5 Servine, 7 Pignite, 9 Dewott, 122 Raichu). While it lasts nothing is published as asking, reading, in a scene or in a challenge, no wait is held, damage is not divided or shared, and it ends 300 steps after the last dialogue or fight. Tested with Raichu and Dewott, the other player free to move meanwhile.
- Pushing at three and four players: only the player with the higher id moves out of the way of the other. When both moved, each saw the other late, so behind, and two players pushed the same way by a third slid 27 units side by side until a wall.
- The drawn position of a hero is sometimes exactly 0, 0, 0 for a frame. It was only refused more than 40 units from the zone's origin; nearer it was sent to the others, who removed the player and showed them again about once a second.
- The game stops characters that take no part in a fight or a scene: `CharacterStop` (`0x800fce80`, vtable +0x5C) puts the state byte +0x18 from 4 (running) to 3 (loaded) and takes the object out of the update lists. Other players used to be recreated after that, up to four times a second for a whole fight. The stop is now ignored for them, except when it comes from the destruction (`0x800c3540`), so nothing stays registered when a zone closes. 24 zone reloads with players shown and attacking: no crash, nobody removed.
- Co-op menus are the game's own. Validating the sign drives the file list with the remote's buttons (up, then 2) into co-op file 1's menu (`MnStStartPlay`, page object vtable `0x80458614`, cursor at page+0x40); its title (`TITLE_00_040`) and its three buttons are replaced. Titles are text: `LMS_GetTextByIndex` (PAL `0x803D7F90`) is hooked and returns our UTF-16 for chosen labels from a 0x4000 block taken off the top of the guest arena (`boot::host_block`). Buttons are images: CI8 TPLs of 253x28 with an IA8 palette, found by scanning memory for the TPL magic; we redraw the texels in the game's heavy font with its outline colour (the texture cache rehashes them), and put the originals back when leaving. Labels follow the console language. The rows are Create a room / Join a room / Name; in a room: the code, the players, and Choose the Pokémon (host), Waiting for the host, or Join the adventure (guest arriving after the host started; it starts the co-op file and the park brings it to the others' zone). A guest shows Looking for the host until the host answers and No room found if nobody does. Back leaves the room, then the game's own back returns to the list (the menu layout keeps drawing in state 6 after it leaves, so the return is seen by the list showing again).
- Shared Pokémon choice: the host's Choose the Pokémon sets the start flag; every game takes the seats (host first, then guests by id, at most four) and drives the menu to Go to the PokePark, where the scene parameter Single becomes Multi with PlayerNum = players and ExplanationSkip = 1, so the game opens its attraction Pokémon choice with the J1-J4 cards. Each game is its own seat and sends its held buttons in the presence packet (`buttons`, after the echo hold); the other seats are emulated remotes fed with those buttons, connected as soon as seats are set. Nobody's buttons reach the game until every player is at the choice. Back is masked there so no game leaves alone. The question becomes Start the adventure?; on yes the PlayerId parameter (one byte per seat, J1 low) gives each game its hero, and the attraction scene is swapped for the park. The save's hero byte (+0x14A8) is set to all four heroes for the choice and restored after. Tests: two and three games reached the park together with their own heroes (Pikachu, Snivy, Oshawott).
- Leaving the shared Pokémon choice like the title does (user report: a new co-op file skipped the intro and left the player stuck in the Reshiram dream, field 0701). Scenes are driven by sequencers (factory `0x80130E60`, holder `0x80072A50`, current one at +0xC, `SetSequencer` `0x801310C0`): title `0x80453D30` (Next `0x80132830`), single `0x80453B38` (Next `0x80131DE0`), multi `0x804539B0` (Next `0x801318F0`, hooked as `SequencerMultiNext`). Each Next runs every frame and returns -1 or the kind of the next sequencer (3 single, 4 multi); the park, lobby and attraction picks come from inside them (`0x801313A0` = PickScene then the manager's changing flag +0x2C). The title's Next, for Single, stamps GlobalManager (`0x804BAFD0`) +0x1E0 with OSGetTime and copies the save's field (+0x14A6, +0x14A7) to +0x1FF/+0x200, its arrival point +0x148C to +0x1F6 and +0x14AA to +0x201, then returns 3; the single Next then picks the park. The multi constructor sets GlobalManager+0x20C to 1, which turns off the start entry selector `0x801331E0` (chapter 90 start entry 14) and the chapter checks `0x801835C0` (90), `0x80183610` (1080), `0x80183660` (6000), `0x801836B0` (1310). The intro also needs SceneManager+0x120 (the scene the park comes from) to be the title (6): with 5 (the lobby) the dream field loads with no script. So when the multi Next picks the attraction after the choice, the pick becomes the park, the lobby list is emptied, the title's GlobalManager stamps are written before it, the Next returns 3 (the game swaps to the single sequencer itself), and SceneManager+0x120 is set to 6 at the next FieldDataLoad. The chosen hero is now forced from chapter 90, the prologue included (Snivy went through the intro and the cave). Tests: a new co-op file alone and with two games played the Reshiram and Zekrom intro (the guest as Snivy), a chapter 3070 co-op file still starts at its saved field. Left over: the lobby's Cake Contraption loading picture shows before the park.
- Attractions played together online run in lockstep. Every remote read (`KPADRead`, `0x802EB490`) is replaced by the inputs all players sent for that read (buttons and pointer, 16 reads per presence packet, played 6 reads late); a seat waits for its player and plays on without them once they leave the session or after 10 s of silence. The games stay identical only if `rand` (`0x8040645C`, state `0x804B0D40`) starts equal: it is consumed a varying number of times while the scene loads, so it is seeded (host id | 1) at the first call in the attraction scene not made by the shared scene setup (`0x80133860`); lockstep starts at the next `SceneManagerRun`. Two to four games stayed identical through 4200 frames in all four attractions (rand checked every 600 frames, screenshots compared).
- Inputs in lockstep are numbered by game step, not by remote read. The game reads the remotes on an alarm into a queue of five entries (input manager `0x800725B0`, head +0x26FC, free list +0x2704) and drops the oldest when a slow frame leaves it full, so on a busy PC two games dropped different reads and played the same inputs one or more steps apart (Flight of Fancy differed from frame 120 with eight games on one PC). `loop_phase_run` now writes the inputs of the step into the queue's head entry at phase 2, the first phase of a step: player 1's menu input is read in phase 3 (`0x80162F40`), before the other players' (`0x800339F0`). Presses between two steps are kept until the next one is sent.
- The Pokémon choice reacts only once its cards are shown (page state 3, `0x80150950`), 80 to 140 steps after it opens and at a different step in each game, so an early press could count in one game and not in another. Each player's inputs carry a ready bit (0x4000) and nothing is given to the game before every player has sent it. Test: eight games on one PC, two rooms of four and then four rooms of two, same end of the choice and same `rand` in the attraction.
- The hero's object is freed when a scene ends (scene manager +0x2C set, then the next scene is created) while `controlled_accessor()` kept it for four seconds after the last move: a shared hit or a held conversation in the 0.1 s before the next zone hides everything would call a method on freed memory. It is cleared as soon as the scene is changing. Test: lone bots changing zone every 5 s crashed about once in 15 changes, then 52 changes and two rooms of four over 17 zones without a crash.
- Held challenges: a player waiting for the others in a challenge or scene must not stop them from reaching it. They can talk alone to catch up, the called message names the challenge, and a player further in the story who only asks to talk no longer delays the catch-up reload (it took 88 s from chapter 530 to 540, now about 2 s).
- Entering from the park: players waiting at the same counter are seated (host first) and the lobby list (scene manager +0x38) gets `AttractionId`, `ExplanationSkip` 1 and `PlayerNum`; the park's `PokemonId` becomes `PlayerNum`. The game's J1-J4 Pokémon choice follows. Seat remotes stay attached for the whole online session: the game stops Bluetooth page scan once play starts, so remotes can only connect at the title. When the lobby asked for scene 5 twice in one step, the second request reused the pooled scene with index 5 and the attraction was then created with the lobby specializer (explanation and choice again); a repeated scene in the same step is dropped. "Quit" after the results asks for the title and is turned into the park; "Play again" and "Choose the Pokémon" stay in lockstep. A player who enters alone publishes a separate waiting state so another game never seats them. Tests: two and three games together, a late player (the first waits at the counter), all four attractions, the three end choices, a player quitting mid-game.
- Pokémon of the zone (`npc_frame` in `game/coop_world.cpp`, `NpcLeads` in `game/coop_rules.cpp`). Each Pokémon has one leader among the players: the first one there, then whoever is clearly closer, touches it or hits it. The lead carries a term number, so two copies that drifted apart can no longer both lead, or both follow. The leader sends its place, heading and whole-body animation (a hash of the name, the flags and a counter); the network thread picks 7 of them per packet, longest unsent first, so a chosen Pokémon always leaves. The others write that place at every step, 0.2 above the ground (a copy moved below the ground fell for ever, 3.4 units per step), and their own animations are held back like those of the players. Without a word from the leader for 1.5 s another player takes over. Before: 4 Pokémon picked at every step while a packet leaves every other step, the leader guessed from places that differed, and only place and heading shared. Measured in zones 0301 and 0302 (chapter 3070): worst median gap 5.0 units and jumps of 120 before, 1.8 (a Raichu at 37 units/s) and 7 after a hit now; four players spread out with 45 ms, jitter and 2 % loss: every median under 0.8, same animation in 99.7 % of the samples. A dash into a Pokémon shows the same knock back (`BrowF0_1`, `Splash1`) everywhere. Objects in state 3 stand at different places: they are loaded but not in this chapter, and never shown.
- Waits before a scene or a challenge skip the players who are already past it (their chapter is ahead or, for a challenge, their save holds a friend ours lacks), and the scene of a zone arrival waits 15 seconds at most: a player who was in the zone before has seen it and cannot start it again. Both used to hold the game for ever. The other waits still last until everyone comes or leaves.
- Shared story steps (`game/coop_steps.cpp`). The event manager (`r13 - 0x3610`) holds lists of script entries (`+0x18 + 4 * list`, 0x30 bytes: name, target, chapter range...). `0x80050BA0` dispatches (manager, list, target, 1, 1, check only, index or -1) and `0x80050F80` starts one entry: it is hooked. Entries named `Chapter` + digit and talks named `Tk...` are shared (event kind 14: name hash, list, index, target), the scripts of a zone's arrival are not. Touch areas (list 1) wait until every player of the zone is within 25 units: the game asks only once on entry, so the step is remembered and asked again. A received step waits for the running script (`+0x248`) and for the received hits: a crate hit during a script was read and ignored, which left it whole for one player.
- During a shared step or a dialogue every player stands around the first player of the dialogue (second right, third left, both a little back, fourth behind). Each game used its own hero's place before, so heroes overlapped. Pokemon places are not followed while a script runs, the script moves them the same way in every game.
- While the game leaves a zone, the object manager is already gone but the frame loop still runs for a few steps. Shared world and shared step code that looked for objects there (`0x800D4C30`) read freed memory and called address 1: this crashed Chapter 1280, 5230 and 5400, which end by walking into another zone. `scene_changing()` now stops all of it, and a step that was still running ends with its zone.
- Where players stand when a step moves the hero: every game moves its own hero in a scene, a little before the first player's new place arrives. Placing the others around the first player with the old place sent them back to where the scene had begun, and the next step waited for them for ever (zone 0601, chapter 1050). Now nobody is placed beside a first player more than 12 units away, and a step carries the place of the player who started it (the event's `offset`): the others, the host too, are brought there. Writing a hero's position is not enough for that: the next step slides it from the old place and stops at the first wall. The game's own way is the collision module (accessor slot `0x4C`, method `0x88`) then the posture (slot `0x40`, method `0x5C`), both with the address of the place. Test: three players, a guest starts chapter 1070 with the two others over 500 units away, everyone ends beside the guest.
- Lists of Pokémon per zone: the save keeps the zone (`+0x14A6`), the arrival point (`+0x148C`) and the number of the Pokémon list (`+0x14AA`, file `Field/FdZZZZ/FdZZZZDpNN.rlb`; zone 0601 has eight, most zones one). They always change together in the game. A player brought to another one's zone now takes the three from that player, or 0 if that save is about another zone. Loading zone 0101 with the number a scene had left in 0601 (chapter 1287 or 3295) crashed the game, its file being missing.
- `PokemonAppear` (`0x8021CB10`: list, handle, delay) is called by scripts with a Pokémon's number looked up at `0x800D4FA0`, which gives -1 when the zone did not load it; the game then called address 0 (chapter 1060 started without the chapters before it). The call is ignored.
- Every story step replayed with two games (132 steps of `Chapter...`, started by the host, then by the guest): same end, same number of bubbles and players together at the end. Chapter 1380 only waits because the test starts it far from its place, alone too.
- Story scenes: the actor that plays a `Ch...Pikachu...` motion is hidden when nobody plays Pikachu, and the first player's hero takes the exact place of `PikachuPos`. The heroes only wait and run, Pikachu's own gestures are not played on another skeleton.
- Waiting for others shows the players' portraits (`IcPikachu.tpl` and the others, read from the game's memory) in the bottom left corner and a bubble over the waiting hero, no text.
- Received co-op data is checked: a hit only applies to breakable objects and drops an effect that is not loaded (effect 0 crashed the game), a save with a chapter above 10999 is ignored. A received step keeps waiting while a script runs or during a solo trainer, and blocks the catch-up reload meanwhile. The host sends one copy to the relay for all relayed players: the server closes a connection above 90 messages per second.
- Questions in dialogues: the bubble object is `CMenuUIPartsMessageWindow` (state `+0x0C`: 5 yes/no, 7 list, 9 quiz; answer `+0x28`: 1 yes, 0 no, -1 cancelled; quiz answer `+0x54`; `+0x1A` confirmed). In a shared dialogue every player answers, then every game applies the answer most players gave (a tie takes the first player's). `0x8016FFE0` moves the yes/no choice. Lists (state 7) stay personal.
- Two players with the same name: a new player only replaces a silent namesake after 3 seconds (0.5 before, which dropped a namesake during a short lag).

## Movie pictures on Switch 1

- After decoding, the movie player smooths each picture and rearranges it into texture tiles, eight rows at a time.
  `game/movie_filter.cpp` does this natively for three guest functions (`game/analysis/native_functions.csv`); each
  returns false for unusual arguments and the translated function runs instead. Only with `WP_FAST_GUEST`.
- The main loop decodes one picture per loop and leaves out the drawing after more than two logic steps ("Frame
  pacing: 15 fps phases"), so a loop slightly over 33 ms halves the pictures shown. Forcing the drawing would slow the
  movie down instead.
- On hardware the title movie went from 23.8 to 30 fps; the numbers are in `switch/README.md`.

## Reverb on Switch 1

- `game/reverb.cpp` does the game's reverb natively, 96 samples of three channels per call, under the same rules as the
  movie functions. It keeps the order of every addition, since float results depend on it.
- It must return false while `g_resume_address` is set: the translated function is then being continued in the middle.

## Switch: file buffers and guest memory

- Never hand guest memory to `fread` or `fwrite` on the Switch: the kernel unmaps the pages of a buffer the file
  system fills, and write-protects those it reads, until the call returns. Any other thread that touches them ends the
  program. `wp/guest_file.h` copies through a private buffer; the story is in `switch/README.md`.

## Windows: jumping back to a saved context

- `wp/threads.h` redefines `setjmp` on Windows x64 so that the jump buffer has no frame. `longjmp` then restores the
  registers directly, as on the other systems, instead of unwinding the stack through the exception tables.
- Unwinding never ended when GCC kept a vector register across the call in `deliver_decrementer`: the game stopped in
  `longjmp` after about 0.6 s without a crash. Whether GCC does that depends on small changes in the function.

## Faster translated code with Clang (Linux and Android)

- `WP_FAST_GUEST` is off by default on macOS and Android: it ran on an emulated Android 14 (x86-64) and on Arm Linux under
  qemu, but not yet on a phone or a Mac. `-DWP_FAST_GUEST=ON` turns it on.
- `recompiler/lift.py` hands registers on as parameters even where the game never set them on that path. GCC passes
  whatever is there. Clang marks parameters `noundef`, takes such a path for one that never runs, and jumps anywhere
  instead: on Linux `80019b20` called `80267a80` for ever, about 32 s into the park. `-ftrivial-auto-var-init=zero` gives
  those registers a value, and `-fno-strict-return` keeps functions that end without a value from running into the next.
- `__builtin_shufflevector` is the only spelling both compilers know; `__builtin_shuffle` is GCC's alone.

## Better graphics: Direct3D 11 and Vulkan

- `gx_effects_shader.h` holds the HLSL of every pass, for both. `cmake/vulkan.cmake` cuts it out and compiles each entry
  for Vulkan, normal and high; `VULKAN` is defined there, and covers the two differences: y points down and the depth is
  not reversed. `gx_effects_world.inc` (camera, sun, what casts, what is water) is shared by both renderers too.
- After a change to a shader, `tools/ready_shaders.py` must pack the archive again: the Switch 2 build refuses an old one.
- Direct3D draws a batch again into the sun, ground and water pictures at once. Vulkan keeps those draws and makes them
  in one pass per picture (`draw_extras`), since each change of picture costs a render pass. The rings they read from
  must not turn around before that: `note_extra` draws them early when one is close to it.
- `finish_world` must run before any copy to a texture, not only before the frame: the game copies the finished world
  and draws the screen from that copy, so effects made later are lost.
- `vkGetPipelineCacheData` waits for the pipelines being compiled. Called by the graphics thread, it froze the game up
  to 3 s; the cache writer thread does it now.
- `WP_VK_VALIDATE=1` turns on the Khronos layer (`VK_LAYER_PATH`), `WP_VK_HIDDEN=1` keeps Vulkan without a window. Add
  `WP_VK_COPY_DEPTH=1`, or the layer reports the depth that plain copies bind without reading it.
- On a Mac the same Vulkan renderer runs on MoltenVK, chosen at the start when the better graphics are on; Metal draws the
  game otherwise. MoltenVK says that the card has no more than the version the program asks for, so it must ask for 1.3.
- `effects_scene_test` draws a small world with plain graphics commands, without a disc. The Linux check runs it on Mesa's
  software Vulkan, the macOS one on Metal; the pictures are kept with each run.
- The automatic setting does not trust how busy the card looks: at 60 fps a strong card slows its clock down until it is
  95% busy. When the pictures hold, it tries one scale more; only when that fails is the setting too heavy.
