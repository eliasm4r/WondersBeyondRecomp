# The American version (S2LE01)

Since 1.1 one source builds the European (S2LP01) and the American (S2LE01) version of the game, for both consoles. It is chosen with
`-DWP_GAME_VERSION=eur` or `usa`; the build scripts look at the disc image and choose by themselves.

| | European | American |
| --- | --- | --- |
| Lists for the recompiler | `game/analysis` | `game/usa/analysis` |
| Name, disc and settings of the recompiler | `game/game.toml` | `game/usa/game.toml` |
| Addresses in this project's own code | `game/eur/addresses.h` | `game/usa/addresses.h` |
| Counts of often used code | `switch/training.bin` | `switch/training-usa.bin` |
| Game data on the PC | `game/extracted` | `game/extracted-usa`, or `game/extracted` |
| Translated code | `build/pokepark2` | `build/pokepark2-usa` |
| Program | `pokeparks2-1.1-eur.nro` | `pokeparks2-1.1-usa.nro` |

The PC setup takes both discs and chooses by itself. The Android version is only made for the European game.

## On the console

Both programs work in `switch/WBrecomp`. Their translated code belongs to one version of the game and would crash with the data of the other,
so each looks for the data of its own disc, in `game/extracted` and then in `game/extracted-eur` or `game/extracted-usa`. If there is none, it
says what it found instead of starting.

| | European | American |
| --- | --- | --- |
| Saves, and what the game keeps in the console's memory | `game/nand` | `game/usa/nand` |
| Backups of the saves | `game/backups` | `game/usa/backups` |
| Play time, dates of the achievements | `game/stats.ini`, `game/achievements.txt` | the same in `game/usa` |
| Settings, prepared shaders, logs | shared | shared |

The game keeps copies of files from the disc in `nand/tmp`, and these are not the same in both versions. That is why the whole `nand` is kept
apart and not only the saves, which already have folders of their own in there.

## How close the two programs are

Both `main.dol` files were taken apart with decomp-toolkit 1.8.4, the version the European function list was made with (it gives exactly that
list again: 18,275 functions, same addresses and sizes). `tools/carry_version.py <dtk> <European main.dol> <American main.dol> report` shows
every difference.

* The American program has 18,270 functions. **99.2 % of the instructions are the same**, with all constants and offsets; only the
  addresses they refer to differ.
* The identical functions refer to 19,608 addresses. Each has exactly one counterpart, without a contradiction.
* Wonderpark, a project for the American version, named 260 of our 371 system functions on its own; all of them are where this comparison puts them.

| European addresses | American address |
| --- | --- |
| 0x80004000 - 0x8002C5B0 | the same |
| 0x8002C670 - 0x8007C8C0 | 0x50 higher |
| 0x8007C8E0 - 0x80134110 | 0x40 higher |
| 0x80134210 - 0x8014CC10 | 0x80 lower |
| 0x8014D390 - 0x8017D570 | 0x50 lower |
| 0x8017D7E0 - 0x80181370 | 0xA0 lower |
| 0x801813D0 - 0x801C3A7C | 0xC0 lower |
| 0x801C3CF0 - 0x801C6180 | 0x330 lower |
| 0x801C6BE0 - 0x801C6EEC | 0x8D0 lower |
| 0x801C6F8C - 0x801DA080 and 0x801DB4E0 - 0x80210880 | 0x970 lower |
| 0x80210954 - 0x80412A58 | 0x920 lower |

Between these parts lie the functions that differ. Data moves by other amounts, 0x818 to 0xB24 lower, and what lies behind register 2 is 8 bytes
further from it.

### What is really different

* **Language.** The European game picks one of five languages in many places (0x8007C8C0, 0x80134110, 0x80134190, 0x8017D570, 0x80181370);
  the American one has its text in English only. Its strap screen and HOME menu also come in French and Spanish.
* **A text buffer** of 0x400 bytes lies inside an object in the European game and on the stack in the American one (0x80140CB0, 0x80171C10,
  0x80171F40). The object is 0x11C instead of 0x51C bytes long. None of our code uses it.
* **A number is limited** to 999,999 in the American game (0x8014CC10).
* 0x801C3A80 to 0x801C3CEC, 0x801C6180 to 0x801C6EF0 and 0x801DA080 to 0x801DB4DC are written differently. Not looked into; none of our code is there.

### The discs

| | European | American |
| --- | --- | --- |
| `main.dol` | 4,918,016 bytes | 4,915,616 bytes |
| Files | 1,358 | 1,022 |
| Text | 5 languages | English |
| File names | with a language (`ResidentMessage_En.dac`) | without (`ResidentMessage.dac`) |

974 files have the same name on both, and 965 of these are the same byte for byte. The pictures of the buttons that the program replaces are the same.

## What was needed

* 66 addresses in `addresses.h`, among them 7 distances from register 2; the lists; and three settings of the recompiler in `game.toml`.
* `engine/src/ios/disc.cpp`: the file with the names of the areas is found without a language in its name.
* `engine/src/ios/nand.cpp`: the console announces English, French or Spanish, as an American one does. The area code and the 60 Hz video
  mode were chosen by the disc already.
* `switch/training-usa.bin`: the counts of often used code of the European version, under the names the functions have here. 32,328 of
  32,708 could be kept.

### Counts and the folder of the source

The compiler finds the counts of a function that only its own file can call by a label with the full path of that file. Up to 1.0, 769
functions of the drawing code and the hooks had none when the source was in another folder than the one the counts were made in, without a
message. Since 1.1 `tools/training.py` keeps their names and makes the labels for the folder at hand. On Windows the compiler sees another
name for the folder than the build tools; the build script hands it over, but that has not been checked on a Windows PC. This is about speed
only; how much was not measured.

## After a change

A new address in the shared code (`game/*.cpp`) goes into `game/eur/addresses.h` if it is not the same in both versions. Then, with
[decomp-toolkit](https://github.com/encounter/decomp-toolkit) 1.8.4:

1. `python3 tools/carry_version.py <dtk> <European main.dol> <American main.dol> carry` makes `game/usa` again. It stops at an address it cannot
   prove, and names every address in the shared code that is not the same in both versions.
2. With new counts: build the localized code of both, then `... counts` (see the tool).

## Credit

[Wonderpark](https://github.com/Dvrkie13/Wonderpark) (GPL-3, commit `0aaa56d`) was used to check the addresses. No code or list was taken from it.
