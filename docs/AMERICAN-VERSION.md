# The American version (S2LE01) and Wonderpark

What it would take to let people build from the American disc instead of the European one. Written on 25 December 2026 from
reading code only: nothing was built, and there was no American disc image to check against. Compared with
[Wonderpark](https://github.com/Dvrkie13/Wonderpark) at commit `0aaa56d` (version 0.2.0-beta, 21 November 2026).

## Recommendation

Add the American version to this project as a second game version. Do not move the Switch work into Wonderpark.

The two discs hold almost the same program, and Wonderpark has already worked out much of the American one, so it is most
useful as a map. The work can only be finished with an American disc image.

## Why not port to Wonderpark

| | This project | Wonderpark |
| --- | --- | --- |
| Disc | European, S2LP01 | American, S2LE01 |
| Runs on | Switch 1, Switch 2, Windows, Linux, macOS, Android | Windows |
| Translated code | C++, one function per game function | C (DolRecomp), blocks of 4,096 instructions |
| Processor state | `wp::Cpu` | `CPUState`, other names and layout |
| Drawing | Vulkan, OpenGL ES, Direct3D 11, Metal | OpenGL 3.3 |
| Window, sound, controls | a layer per system | written for Windows, SDL3 for controllers |

Nearly everything done for the Switch sits in the layers that differ: the Vulkan renderer, the threads, registers kept in
locals (`recompiler/localize.py`), the native functions, sound output. There it would have to be written again, and there is
no Switch layer in Wonderpark to start from.

## How close the two programs are

Wonderpark lists 2,502 American functions by name and size. 2,217 of them (89 %) land exactly on a European function of the same
size when 0x920 is added to the address. The rest of the program is shifted too, by a different amount in each part:

| European addresses | American address | Supported by |
| --- | --- | --- |
| 0x80004000 - 0x80024EE0 | the same | 48 known functions |
| 0x8002EA60 - 0x80077260 | 0x50 higher | 52 |
| 0x8007D5D0 - 0x80120B30 | 0x40 higher | 38 |
| around 0x801B8230 | 0xC0 lower | 2 (the dance attraction) |
| 0x80216030 - 0x804129B8 | 0x920 lower | 2,243 |

Between these parts the shift changes at places that are not known yet.

Four functions that both projects found on their own agree with the table:

| Function | European (ours) | American (theirs) |
| --- | --- | --- |
| Camera to the scene | 0x80019B20 | 0x80019B20 |
| Camera that follows the player | 0x80024EE0 | 0x80024EE0 |
| Dance attraction, one frame | 0x801B8230 | 0x801B8170 |
| Texture binding | 0x8031EBC0 | 0x8031E2A0 |

## What depends on the European version

| What | Where | Count | Predicted by the table |
| --- | --- | --- | --- |
| Hooks and native functions | `hook_functions.csv`, `native_functions.csv` | 83 | 67, and 2 more by the dance shift |
| Other code addresses | `game/*.cpp` | 44 | 36 |
| Data addresses | `game/*.cpp` | 17 | none, see below |
| Named system functions | `symbols.csv` | 371 | 369 |
| Busy functions | `hot_functions.txt` | 2,164 | 1,888 |
| Function list | `dol_functions.csv` | 18,275 | made anew from the disc by decomp-toolkit |
| Game ID and one SDK address | `game.toml` | 2 | |
| Save folder | `game/achievements.cpp` | 1 | `53324c45` instead of `53324c50` |
| Disc check | `installer/`, `recomplauncher.json`, `SetupActivity.java` | | |

"Predicted" means a likely address, not a confirmed one. Each has to be compared with the American code. The 14 hooks without a
prediction belong to layout drawing, dialogue, the minimap, chases, targeting, movies, scene changes and the scoring of the dance attraction. They have to be
found by comparing the functions around them.

Data addresses move as well. One example fits: our two frame timers are 0x70 apart, and Wonderpark describes the American ones as two objects
of 112 (0x70) bytes.

**Already there:** the engine reads the region from the disc and sets the American area code and NTSC video by itself
(`boot.cpp`, `nand.cpp`). This has never been tried with the American game.

## Other differences

| | European | American (from Wonderpark's notes) |
| --- | --- | --- |
| `main.dol` | 4,918,016 bytes | 4,915,616 bytes |
| Files on the disc | 1,358 | 1,022 |
| Text | 5 languages, 180 message files | 36 message files, as many as one European language |
| Movies | 32 files | 20 files |
| File names | with a language (`PrepareMessageRes_En.dac`) | without (`PrepareMessageRes.dac`) |

- **Saves** are kept in separate folders, so both versions can sit on one SD card. Whether a save can be taken from one to the other is not known.
- **One NRO serves one version.** It holds the translated code of the disc it was built from. It should refuse the other version's files with a
  clear message instead of crashing.
- **The language setting** has to offer only what the disc has.
- **`game/analysis` and the generated code** need a folder per version, so that both can be kept side by side.

## Steps, if this goes ahead

1. Get an American disc image, revision 0 (the only one Wonderpark knows).
2. Give each version its own `game.toml` and analysis folder; the European build must stay the same byte for byte.
3. Make the American function list and translate the code.
4. Write a tool that carries our addresses over and compares the instructions; list what does not match.
5. Find the remaining hooks and data addresses by hand.
6. Move the addresses in `game/*.cpp` into one table per version.
7. Start on the PC first, then on the Switch: title, park, all four attractions, saving, movies.

Steps 2 to 4 are mostly mechanical. Steps 5 and 7 are the real work, and testing on the console is the largest part.

## Risks

- A wrong address often does not fail at once. It can show up hours into the game, so every address needs the comparison in step 4.
- Structures inside the game could differ in size between the versions. Nothing seen so far suggests it, but it is not checked.
- Two versions double the testing of every later change.

## Licence and credit

Both projects are under the GPL, version 3, so code and address lists may be used with credit. Wonderpark's camera, scene, friend and modifier
code comes from MildRain479/PokePark-2-Wiicompiled (CC0) and names its source; that credit should be kept. An entry in
`THIRD_PARTY_NOTICES.md` is needed as soon as anything is taken over. Nothing has been so far.

## Not part of this, but useful

Wonderpark describes a cause for drops to 15 frames a second (`docs/recomp-status.md`, "the 15 fps drops"): after a long frame the game skips
drawing one frame to catch up, and if the work before drawing takes too long, it stays locked at half speed. Whether the 15 fps moments on
the Switch 2 have the same cause has not been looked into.
