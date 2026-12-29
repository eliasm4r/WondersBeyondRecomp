<div align="center">

# Changelog

Every change to WondersBeyondRecomp, newest first.

**[Latest release](https://github.com/eliasm4r/WondersBeyondRecomp/releases/latest)** · **[All releases](https://github.com/eliasm4r/WondersBeyondRecomp/releases)** · **[README](README.md)**

</div>

<br>

## v0.9.0-alpha · 2026-12-29

### Added
- **American version** (`S2LE01`) on Windows, Linux and macOS, by [InoriAizawa](https://github.com/InoriAizawa/Wonders-Beyond-Switch). The setup takes the disc image of either version and recognizes it by itself. European and American players can meet online, and each version keeps its own saves.
- **Nintendo Switch and Switch 2**, for consoles that run homebrew, by [InoriAizawa](https://github.com/InoriAizawa/Wonders-Beyond-Switch). The **Nintendo Switch** tab of the Windows setup builds the program from your disc image and makes the folder to copy onto the SD card.

### Improved
- **Lighter on the processor** on Windows and Linux: the game's own code runs through the faster code translator [InoriAizawa](https://github.com/InoriAizawa/Wonders-Beyond-Switch) wrote for the Switch port. It needs about 40% less processor time: in the same place in the park, the game thread went from 51% to 28% busy on Linux.

<br>

## v0.8.4-alpha · 2026-12-28

### Fixed
- **Friendship portals**: holding the shake button now shakes faster, so 50,000 Friendship Power can be reached at the Seasong Beach portal with every friend. Before, 47,700 was the most the game could count there.

<br>

## v0.8.3-alpha · 2026-12-26

### Added
- **Brazilian Portuguese** for the options menu, the achievements and the Android setup. The game's own text stays in the languages of the disc.

### Fixed
- **Crash when two images follow each other too closely**, seen while a zone loads: the graphics thread could announce the same image twice, and the game then stopped.
- **Online multiplayer**: other players are no longer all removed and loaded again each time you move after a long scene or menu, which could crash the game when one of them was still loading.
- **Graphics driver crashes on Windows**: when Windows resets the graphics card, the game starts Direct3D again and goes on instead of staying frozen.
- **Button icons**: the letters and symbols now sit in the middle of their key or button.

## v0.8.2-alpha · 2026-12-22

### Improved
- **Lighter on the CPU again**: the game now sleeps while it waits instead of keeping the processor busy. On our test PC, in the park, the game thread went from 55% to 34% busy at 30 fps, and from about 62% to 51% at 60 fps, with the same frame rate.
- **Faster updates**: from the next update on, only what changed is built again. A small update took 19 seconds instead of about 3 minutes in our test.
- **RecompLauncher**: updates no longer ask for your disc image, a damaged or wrong disc is reported clearly, and the launcher shows the game's own Discord status instead of its own (thanks to [Xarishark](https://github.com/Xarishark)). The game no longer looks for updates itself when RecompLauncher starts it, since the launcher does it.

### Fixed
- **Interrupted installs**: an install closed or cut off while it read the disc could count as finished, with game files missing. It now reads the disc again.
- **Interrupted downloads**: when the connection drops while the setup downloads a tool, it tries again instead of stopping.
- **Game files that fail to open once** (an antivirus scan, for example) are opened again instead of being read as empty until the game is closed.

## v0.8.1-alpha · 2026-12-19

### Improved
- **Lighter on the CPU**: the game's sound is now mixed natively on Windows and Linux too, as on Android and macOS, which frees about a tenth of the game thread. Slower PCs keep a steadier frame rate.

### Fixed
- **Shaking the Wii Remote when the game lags** (Power Bash and the other attractions where you shake): shakes now follow the game's own input reads instead of the real clock, so a slow PC no longer loses shakes and gets lower scores.

## v0.8.0-alpha · 2026-12-13

### Added
- **Hard mode** (F1 → Game, off by default): in park battles, chases and boss fights, Pokémon are 25% faster, take 1.5 times as many hits and deal 1.5 times the damage. Attractions are unchanged. Cheats do nothing while it is on, so achievements stay open.

### Improved
- **No more freezes and sound cuts on slow disks**: the game reads its files on a separate thread and keeps them open, so a slow drive or an antivirus scan no longer stops the game for a moment.
- **240 fps in busy places**: the images drawn between frames cost about 40% less in scenes with many Pokémon, and they no longer hold the screen while they are drawn, so motion stays even.
- **Smoother frame rate on NVIDIA cards** (beach and other busy scenes), and Windows no longer slows the game down to save power.

### Fixed
- **Button icons on the menus' button bar** (attraction screens and other menus): they now show your keys or controller buttons instead of the Wii Remote's.
- **Free camera**: choosing your Pokémon no longer turns the park camera behind the screen.
- **Online**: other players no longer dip into the ground for a moment.
- **Setup**: downloads no longer fail on PCs where Python cannot check the site certificates.

## v0.7.0-alpha · 2026-12-05

### Added
- **Chat in online multiplayer**: a chat box at the bottom left with the last 8 messages. Press **T** to write a message (up to 100 characters), or use the small button next to the field for 10 quick messages, shown to each player in their own language. Controllers open the quick messages with a right stick click, touch screens with the Chat button.

### Improved
- **Fountain water above 60 fps**: the ripple rings keep their shape and stay on the water in the images drawn between frames.

### Fixed
- **Other players jumping away for a moment**: a lone position far from the ones around it is now dropped, and the game no longer sends another player's copy as your own when the camera stops following your hero.
- **A player who comes back after a crash** no longer shows twice for a few seconds.
- **Online on Linux, macOS and Android**: a dead connection to the relay is now noticed within seconds and reopened, instead of freezing the other players.
- **Controllers not found** after the game had been started once through Steam.
- **The game window** now opens in front of the other windows on Windows.
- **The title screen demo video** is no longer cut by the option that skips videos.
- **Other players hidden in some story scenes**: they are now kept shown while your hero is not being moved, as in scenes that cut between camera shots.

## v0.6.2-alpha · 2026-12-02

### Fixed
- **Choppy sound**: the sound output was opened twice, and the two outputs took turns emptying the same buffer, so the sound cut out several times a second and the game felt slow. Most visible on Steam Deck and Linux; also a small speedup on every system.

## v0.6.1-alpha · 2026-12-02

### Changed
- **Linux and Steam Deck**: the game now draws with **Vulkan** when your system has it, so the in-between images work there too: 60 fps and more instead of 30. Without Vulkan it keeps using OpenGL.
- **Sound on Steam Deck and Linux**: no more choppy audio that cut out several times a second and made the game feel slow.
- **RecompLauncher on Linux and macOS**: installing and updating the game now work there too. Before, an update showed the new version but kept playing the old one.

## v0.6.0-alpha · 2026-12-01

### Added
- **Achievements**: 50 achievements in the new **Achievements** tab of the F1 menu, as a list with a trophy for each one, colored by difficulty: bronze, silver, gold and diamond. Unlocked ones show their date, the others their progress.
- A **banner** slides in when you unlock an achievement, in the color of its tier.
- Achievements are read from your save, so a game started before this version keeps everything it has already done.
- **RecompLauncher**: the game sends its achievements to RecompLauncher, ready for when the launcher turns them on.

### Changed
- **Cheats** now ask first: using one stops new achievements for the save you're playing. Your other saves keep theirs. Cheats can only be turned on once a save is loaded.
- **Android**: much smoother on recent phones. The game uses every fast core, reads the screen back from cached memory on Mali graphics chips, and stops drawing in-between pictures while the phone is too busy.
- The game starts even when it is launched from its build folder.
- Fixed five menu texts in Spanish and German that showed broken letters.

### Known issues
- Above 60 fps, water ripples at the fountain can still jump for a moment in the images drawn between frames.

## v0.5.0-alpha · 2026-11-29

### Added
- **Online multiplayer** for up to 4 players: open the new **Multiplayer** tab of the F1 menu, host a room and share its code, or type a friend's code to join. Everyone plays their own save.
- **See the other players** in the same area as animated heroes, with their jumps, attacks (Thunderbolt and the other heroes' attacks), sounds and effects, and a marker on the map.
- **Names above the players**, in a color each player picks from a row of colors, never shared with another player. The names and the other players' volume can be turned off or down in the menu.
- A **free relay** for networks that block direct connections, and clear messages in the Multiplayer tab when a connection fails or a player has another version.
- Menu in **German, Italian and Dutch**, and the game's own area names in the game's language.
- An anonymous **player count**: every 5 minutes the game sends a random number made at launch, its system and its version. Nothing else, and no address is kept.

### Changed
- The game no longer shows the "communication interrupted" screen after 5 minutes without touching the controls.
- Sound no longer crackles for several seconds when the audio queue runs nearly dry.
- Images drawn between frames above 60 fps: two identical characters no longer swap parts, speech bubble letters no longer mix, shadows no longer jump or vanish when the camera turns, and fast camera turns keep the full frame rate.

### Known issues
- Above 60 fps, water ripples at the fountain can still jump for a moment in the images drawn between frames.

## v0.4.2-alpha · 2026-11-23

### Added
- **Save sync between your devices**: create a code in the new **Saves** tab of the F1 menu, type it on your other devices, and the game gets your latest progress at launch and sends it after each save. No account, no password, no email.
- **You choose when two saves differ**: the game shows the play time of each and asks which one to keep. The other stays in the backups.
- Saves are encrypted on your device before they are sent. Photos stay on each device.

### Changed
- Growing water splashes vanish less often from the in-between pictures above 60 fps.

## v0.4.1-alpha · 2026-11-23

### Added
- **Stronger opponents**: the Damage taken cheat now goes up to 1000%, with 150, 200, 300, 500 and 1000%.

### Changed
- The README lists every supported system.

## v0.4.0-alpha · 2026-11-23

> **Android, Linux, Steam Deck and macOS.** The game now runs on phones with touch controls, on Linux and the Steam Deck, and on Apple Silicon Macs. [Download it here.](https://github.com/eliasm4r/WondersBeyondRecomp/releases/tag/v0.4.0-alpha)

### Added
- **macOS** (Apple Silicon): `Setup.command` installs the game from your disc image and makes an app with the game icon. The game draws with Metal.
- **Linux and Steam Deck**: `Setup.sh` installs the game from your disc image like the Windows setup, with nothing to install on the system first (it brings its own compiler). It adds the game to the applications menu; on the Steam Deck, "Add to Steam" on it puts the game in gaming mode, where it opens on the whole screen.
- **Android** (64-bit phones with OpenGL ES 3.2): the game is built on your computer from your own disc image with `python tools/android_tools.py`, then `python tools/android_tools.py --install` puts it on a phone connected by USB, with the game files (and your saves with `--saves`).
- **Android setup screen**: on first launch the app asks for your disc image with the phone's file picker, wherever it is (Downloads, any folder, an SD card), and unpacks it with a progress bar. ISO, RVZ, WIA, WBFS, GCZ, CISO, TGC and GCM all work; no folder to create and no computer needed for the game files.
- **Vulkan on Android**: phones draw the game with Vulkan, which costs the phone less work than OpenGL ES. It needs Vulkan 1.3, or Vulkan 1.1 on Snapdragon phones; other phones use OpenGL ES on their own.
- **Touch controls** on phones: a stick on the left, the Wii Remote's buttons on the right, + and - at the top, a shake button, and a Menu button for the options. Drag a finger on the right of the screen to turn the camera. They hide while a gamepad is used and come back at the next touch.
- The attractions on a phone: in Cake Contraption a tap aims and shoots (or aim with a finger and press A), in Power Bash A strikes and shaking the phone strikes too, Dance Inferno shows the touch buttons on its moves, and Flight of Fancy steers with the stick.
- A **Touch screen** page in Options > Controls on phones: touch controls on or off, button size and opacity, shaking the phone, camera speed. Tap a row to change it, drag to scroll, tap outside the menu or press Back to close it.
- On phones the game pauses in the background, avoids the screen's notch, vibrates when the Wii Remote would, and uses 2x as its automatic internal resolution.
- **Picture shape** now works with OpenGL and on phones: "Automatic" (the new default on phones) fills the whole screen of a wide phone instead of showing black bars, and 21:9 works too.
- Touch buttons keep their distance from one another on every screen, whatever the button size and the space the phone keeps for its own bars, and in Cake Contraption a tap on the left of the screen aims instead of grabbing the stick.

### Fixed
- **Phones at 120 fps**: the in-between pictures no longer save and restore the whole picture three times per frame, and per-model data no longer waits for the graphics card, so a recent Snapdragon phone holds 120 fps at 3x where it ran at about 100.
- The game always opens in landscape on phones, even when the phone lies flat or auto-rotate is on.
- **Effects above 60 fps**: water splashes and the glow of a charged attack no longer jump across the screen or flash in front of everything in the in-between pictures, including when the attack is released.
- **Shadows on wide screens**: on phones and screens wider than 16:9, shadows no longer sit beside their objects.
- Phones with Vulkan: objects no longer go black, vanish or jump for a frame on phones with older Snapdragon graphics drivers. The game now turns its picture to the screen itself, so Android no longer redraws every frame on the graphics card (which interrupted the game's own drawing), and the game's drawing gets a higher priority on the graphics card.
- A settings file cut short by a crash or a full disk no longer resets every option: settings are written to a temporary file first.
- The setup no longer deletes the extracted game when another program holds its boot file open during an update; it stops with the reason instead.
- Android: unpacking a new disc image keeps the old game files until the new ones are in place, and the updater only reacts to its own install results.
- The Pad shows saved photos in HD with OpenGL and Vulkan too, not only with Direct3D.
- Direct3D: switching the in-between images on or off while playing can no longer draw a frame with broken shapes.
- A damaged or crafted disc image can no longer make the game read outside its files, and the game can no longer delete or move the whole save folder by mistake.
- Phones with Vulkan at 90 Hz and above: busy places no longer drop the game to 30 frames a second. The in-between images never ask for more work when the game slows down, they pause on their own while the graphics card can't keep up, and they no longer make the processor wait for the graphics card to finish everything first.
- In-between images: an object that jumps far from one frame to the next is shown where it is instead of flying across the picture, and colours are only blended with the same object.

## v0.3.2-alpha · 2026-11-16

> **Setup fix for Windows 10.** The setup no longer stops with "LZMA codec is unsupported". [Download it here.](https://github.com/eliasm4r/WondersBeyondRecomp/releases/tag/v0.3.2-alpha)

### Fixed
- The setup no longer stops with "tar.exe: LZMA codec is unsupported" on Windows 10 and older Windows 11 builds: their built-in tar cannot read the compiler's archive, so the setup now lets the archive unpack itself there.

## v0.3.1-alpha · 2026-11-16

> **Cheats and a fly camera.** A Cheats tab (speed, jump, damage, berries, prices), a camera that flies around the map, sharper photos, an automatic resolution, smoother 240 fps and a freeze fixed. [Download it here.](https://github.com/eliasm4r/WondersBeyondRecomp/releases/tag/v0.3.1-alpha)

### Added
- **Cheats** tab in the options menu (and in RecompLauncher), all off by default: berries collected up to 10 times, prices down to free, the Pokémon you chase in the chase games slower or faster, running speed up to 2 times, jumps up to 3 times higher, damage dealt up to 10 times and damage taken down to none.
- **Fly camera** (F6, can be changed in Controls, or from the Cheats tab, which shows its key): detaches the camera to look around the map, through walls but never under the ground or the sea. Keyboard: mouse to look, move keys to fly, Space up, C down, Shift faster. Gamepad: left stick to fly, right stick to look, RT up, LT down, RB faster. The game waits meanwhile; F6 again brings the camera back.
- Photos saved in the game are also written as PNG files, at the internal resolution (1920x1050 at 3x, 3840x2100 at 6x), to a `photos` folder next to the game, named with the date and time. Photos you choose not to save are not written. The Pad and its album then show these photos from the PNG instead of the game's small JPEG, so they look sharp too. Turn both off with Options > Game > Save photos as PNG.
- **Auto internal resolution**, now the default: the game picks, from your screen's resolution, the lowest scale that draws at least 1.25 times the picture's size in fullscreen, across and down, so the smoothing has pixels to spare (4x on a 1080p screen, 3x at 720p, 5x at 1440p, 6x above). It takes that scale's place in the list (Native, 2x, 3x, Auto (4x), 5x, 6x on a 1080p screen) and does not change while you play. Settings saved by an earlier build keep their choice.

### Changed
- The options menu is in a clearer order: the frame-rate limit is with the screen settings, the camera comes first in Controls and the fly camera first in Cheats.
- The options menu's bottom bar follows the device used last: with a gamepad it shows its own buttons (Xbox, PlayStation shapes or Switch) for confirming, changing tab and closing, and it adds "select" (Enter or A) on rows that need it, like key bindings and buttons.

### Fixed
- The game no longer freezes for many seconds after a few F9 bug captures in a row: on a slow disk, a log write could stall every thread of the game. The log is now written from its own thread, and the sound skips what it missed instead of playing it fast.
- Above 60 fps, the pictures in between stay locked to the game's frames (no more short hold every few seconds), running legs no longer jump, and fades, lit colours, scrolling textures, facial expressions and scene changes are smoothed instead of switching at once.
- Above 60 fps, an object drawn several times alike, like the red circles under the Pokémon in a minigame, could be drawn halfway to another copy on the images in between, so it seemed to jump aside for an instant. Two copies are now only blended when they could be the same object moving. In Power Bash, the rings under the target no longer slide in from the side and out again above 60 fps: they appear and leave at once, as at 30 fps.
- Pressing the right stick quickly on a gamepad no longer flashes the aiming cursor: it only recentres it while you aim.
- Loading screens can no longer be skipped as if they were story scenes, and a scene skip now stops when a loading screen starts.
- Every video can now be skipped by holding A or +, including the ones the game plays outside its usual video scenes, like a long story video that starts in the park and the video before the title screen.
- The fly camera no longer jumps or turns around when a wall, a tree or a hill stands between it and your Pokémon, or when it flies past the edge of the map: the game was still pulling the view back in front of the obstacle.
- The mouse and the right stick turn the camera by the same amount on every game frame, so a turn no longer speeds up and slows down from one frame to the next.

## v0.3.0-alpha · 2026-11-15

> **Wider and quicker.** 16:10, 21:9 and 32:9 screens, faster text, skippable cutscenes, your own keys and buttons drawn in the game, every texture in HD with one button, and 240 fps at 6x. [Download it here.](https://github.com/eliasm4r/WondersBeyondRecomp/releases/tag/v0.3.0-alpha)

### Changed
- Skipping a video or a story scene looks smoother: the gauge fills at the screen's frame rate in 0.8 s, the picture dims while you hold, then fades to black, a moving bar shows while the scene is skipped, and the game fades back in instead of cutting.
- With vsync off, pictures are shown without waiting for the screen (tearing allowed, as the other PokePark 2 recompilation does), and three buffers are used instead of two. On a real screen the waits held 240 fps at x6 down to about 180 in the same scene that reached 240 in a hidden window.
- F12 no longer saves a debug capture of the next picture (it froze the game for a moment and filled the captures folder when pressed by mistake); it can now be bound to an action like any other key.
- RecompLauncher: after an update the game is built again from the new version on the first start (a small window shows the progress, about a minute, without the disc image), so the update really takes effect. Saves and settings are kept.
- RecompLauncher: the frame rate setting goes up to 240 and the picture shape setting offers 16:10, 21:9, 32:9 and Fit window.
- RecompLauncher: every option of the game's F1 menu can be set from the launcher too (colors, text speed, cutscene skip, button icons, save backups, sound, camera, gamepads, menu language, overlay, textures, update check), except the key and button bindings.
- Faster on the graphics card at high internal resolutions: the screen clears no longer write depth from the pixel shader. At 6x and 240 fps the GPU load on the first beach went from 80% to 66%.

### Added
- **Make every texture HD** (Options > Advanced): one button reads every menu, map, font and 2D picture from the game's files, even the ones not seen yet (about 2,700), and makes 4x copies with Real-ESRGAN, an AI upscaler running locally on your graphics card (not generative AI: it enlarges the game's own pictures and draws nothing new), in under 2 minutes (about 600 MB). Each copy is compared with the original and made again, with another model if needed, when it came out wrong; the few that no model draws faithfully (sparkles, one pixel lines) keep their original look and are not tried again the next time the button is pressed. Copies never get brighter or darker than the original around each pixel, so no white dots or halos appear (the black band of the title logo). A box in the corner of the screen shows each step while you play: how many are done, redone or wrong, the time left, and what went wrong if it fails. Start the game again when it says done. It's optional: turn off Custom textures to play with the original look.
- HD textures: `tools/hd_textures.py` makes 4x copies of the dumped menu, map and HUD textures with Real-ESRGAN on your graphics card, for the custom textures option.
- Picture shape option (Options > Screen): 16:10, 21:9, 32:9 or the window's own shape. The world fills the wider screen and shows more on the sides; menus and text stay in the middle, the minimap moves to the right edge, the sprint's speed lines and the bands across the screen (zone names, the photo shutter and its question) reach the edges, and screens with no world (title video, menus, loading) keep their 16:9 shape. Objects past the old edges are drawn too, so nothing pops in at the sides.
- Text speed option (Options > Game): dialogue written as in the game, 2 or 3 times faster, or a whole page at once.
- Video scenes can be skipped: hold A or + (Start, Tab) for a second, a small gauge fills in the corner. Story scenes played in the game, like the Reshiram and Zekrom intro, are skipped by holding + for a second; the skip stops at the end of that scene or at a question. Both can be turned off in Options > Game.
- Button icons: the game's texts, the action bubble over Pikachu and the title screen show the keys and buttons set in Controls (keyboard keys, mouse buttons, Xbox, PlayStation or Switch buttons, whichever was used last) instead of the Wii Remote's. They change as soon as a binding or the device does, and the Wii Remote's come back with a real Wii Remote or with Options > Game > Button icons off.

### Fixed
- HD textures: Real-ESRGAN no longer makes the graphics card reset (the screen flickered and many copies came out black or full of noise). Pictures with a side under 12 pixels, or whose last 200 pixel tile was that thin, caused it; they are now padded before and cropped after.
- Options > Advanced > Version: confirming it when a newer version exists now opens the download page, as its help line says. The row ignored it.

## v0.2.0-alpha · 2026-11-14

> **Smoother and faster.** Up to 240 fps, shorter freezes when a zone appears, a faster start, an update check and controls made for the four attractions. [Download it here.](https://github.com/eliasm4r/WondersBeyondRecomp/releases/tag/v0.2.0-alpha)

### Added
- **Shader preloading.** Shaders compiled while playing are saved on the disk and loaded again at the next start, so arriving in a zone no longer makes the processor compile them again (about 10 s of processor time saved over a play session, more on slower processors).
- **144, 165 and 240 fps.** The frame-rate limit goes up to 240 with in-between frames, never above the screen's refresh rate (240 on a 144 Hz screen shows 144).
- **Faster start.** The hidden start-up screens run four times faster once the park data is loaded: the title appears about 2 seconds sooner.
- **Update check.** Options > Advanced shows the version and whether a newer release is out on GitHub; confirming it opens the download page. It can be turned off.
- **Controls for the four attractions.** Each attraction now plays with the keyboard, the mouse or a gamepad, without hunting for the Wii Remote motion keys.
  - **Cake Contraption:** the mouse aims by itself and left click throws. On a gamepad, the left stick aims and A or RT throws; whichever of the mouse and the gamepad moved last aims.
  - **Dance Inferno:** one key per move, drawn on the move's icon (arrows, E for the kick, a space bar for the poses, or the gamepad's buttons and PlayStation shapes when you play with a gamepad). Press it as the icon reaches the diamond, and hold it for moves that last several beats. Poses pressed on time now score GREAT.
  - **Power Bash:** each press of Q or E (LB or RB on a gamepad) strikes, and shaking the gamepad strikes for as long as you shake it, from the first jolt. Space drops the bomb, and the A on the bombs now shows the key or button that drops them (a space bar, or the gamepad's button).
  - **Flight of Fancy:** the movement keys or the left stick tilt gradually (up climbs, down dives), and Space flies faster; tilting the gamepad no longer steers.

### Changed
- **Lighter on the processor.** The game's own thread does about 15 % less work at 60 fps: the clock is read through the processor's counter instead of a slow Windows call, and the paired-single loads and stores of plain floats are compiled into the game code.
- **Smoother zone arrivals.** The longest freeze when a zone starts, about 0.4 s while its scripts looked up their resources one by one, is down to about 0.1 s, and textures decode several times faster, which removes most of the next freeze (0.18 s).
- **Compressed textures.** The game's compressed textures stay compressed on the graphics card (8 times less memory and upload), which halves the stutter when a zone appears.
- **The mouse cursor is hidden over the game by default.** Turn it back on with **Hide the mouse cursor** in the options. Settings saved by an earlier build keep their choice.

### Fixed
- Above 60 fps, the images in between were sometimes shown in bunches and some were dropped, mostly in dialogues and other light scenes: 240 fps fell to about 210 there. They now come at an even pace.
- Above 60 fps, a Pokémon's eyes and mouth slid across its face for a few images when its expression changed, as when it blinks.
- A crash in the game's memory allocator, about once in eight starts at 240 fps: the release of the graphics buffers could land in the middle of an allocation.
- The setup stopped with a CMake error when an installed folder had been moved, for example from Downloads into the RecompLauncher library. It now builds again in the new place.

## v0.1.0-alpha · 2026-11-13

> **First public release.** PokéPark 2: Wonders Beyond on Windows at up to 120 fps, installed by a setup that builds the game from your own disc image in about 5 minutes. [Download it here.](https://github.com/eliasm4r/WondersBeyondRecomp/releases/tag/v0.1.0-alpha)

### Added
- **RecompLauncher support.** RecompLauncher can now install the game from your disc image without the setup window, start it and change its main settings (resolution, frame rate, window, picture shape, V-Sync, smoothing, texture filtering, volume, game language).

### Changed
- **Much faster on laptops and slower processors.** The graphics card now places the vertices, keeps the models that do not change in its own memory and redraws the images in between at 90 and 120 fps, and the game thread rests while the game waits. A Ryzen 5 5600H laptop went from 25 to 42 fps to a **steady 60 fps** in the heaviest zone.
- **Gentler mouse camera.** At 100 % the mouse turns the free camera 2.5 times slower than before. The setting still goes up to 300 %.
- **Quieter default volume.** 100 % is now a third of the game's own level, which was too loud, and the slider goes up to 300 %. If you set the volume in an earlier build, the game now sounds three times quieter: raise it in the **Sound** tab.
- **Setup.** `Setup.exe` carries the game icon, and the window says the install takes about 5 minutes and that the disc image is the ROM file of the game. If Smart App Control refuses `Setup.exe`, start `python/Setup (if blocked).exe`.
- **Pikachu icon** for the game and the setup.
- **Game files in a `game` folder.** The saves, settings and extracted disc now sit in `game` next to the program. Installs from the test builds move them there by themselves on the next start or update.
- **Setup zip renamed** `WondersBeyondRecomp-Setup-Windows.zip`, since a macOS version is on its way.
- Each section of `settings.ini` is now written once.

### Fixed
- At 90 and 120 fps, the shadows of the Pokémon grew and turned for one image whenever the player changed direction.
- A rare crash a few minutes into play, in the check made before the game takes temporary memory.

<br>

---

<div align="center">

## Before the first release

These builds were shared for testing only.

</div>

### 2026-11-12

#### Added
- **A setup for other PCs.** A zip to unpack, with one window that asks for the disc image and a folder, downloads the build tools, builds the game there and adds a shortcut. It refuses any disc other than the European version and works with Smart App Control on.
- **A log file on every start**, `logs/pokepark2.log`, with the one before kept as `logs/pokepark2.previous.log`. It names the processor, the power source, the graphics card and its driver.

#### Changed
- **Higher frame rate in heavy zones.** Up to three helper threads prepare the vertices (processors with more than four cores). In the measured spot at 120 fps the game went from about 50 to its full 60 frames a second.
- **Performance overlay.** "Game" and "GPU thr." now show how much of each second the game and the graphics thread were really busy.

#### Removed
- The previous installer and its AppImage and offline packs; the setup replaces them.

#### Fixed
- Laptops with two graphics cards started the game on the slow one built into the processor.
- With a Wii Remote connected, the game read the keyboard, mouse and controllers tens of thousands of times a second; it now does so at the remote's own rate.
- Graphics cards that receive vertices slowly now get only the data each draw uses. A Radeon RX 6500M laptop went from 25-30 to 30-54 fps in the main zone.
- The free camera jumped up and down near walls, rocks and ledges.
- At 90 and 120 fps the screen trembled and black lines showed when the minimap slid away.
- Photos taken in the game were saved black with pink streaks.
- 90 and 120 fps stayed around 80 and 105 in heavy zones because images in between were dropped when a frame came a little late.
- Some Direct3D 11 sessions ran at half speed from start to end.

### 2026-11-11

#### Added
- **120 fps mode** (Direct3D 11): each frame is recorded and drawn again at evenly spaced times in between, with moving models blended and camera cuts kept sharp.
- **45 and 90 fps limits.** At 45 fps the game logic still runs 60 steps a second.
- **Free camera**, on by default: the mouse or the right stick turns the view around Pikachu, who walks toward the screen's direction. **C** (Wii B) brings the camera back behind him. Separate mouse and stick speeds and an up/down invert.
- **Performance overlay on F2**: frame rate, processor, graphics card and memory, in three levels of detail and any corner.
- **Play time**, counted across sessions and shown in the Game tab.
- **Color settings**: brightness, contrast, saturation and gamma, with an "Original colors" button.
- **Controller button names**: the Controls tab names the buttons of the connected Xbox, PlayStation or Switch controller.
- **A help line** under the options menu describes the selected setting.
- Default keys follow the keyboard layout (`Z Q S D` on AZERTY).
- Holding Ctrl turns a mouse button bound to 1 into A, like pointing with a Wii Remote.
- **Bug recorder** (Advanced tab): the screenshot key saves the last three seconds of images.
- A report of every game thread in the log when the game draws nothing for 15 seconds.

#### Changed
- **The options menu is drawn as the game's dialog bubble**, with six tabs: Screen, Game, Sound, Controls, Language and Advanced.
- **New default keys**: Space jumps and talks, left click dashes, right click shakes, E calls a partner, C turns the view, Tab opens the PokéPark Pad and P takes a photo. Keys you changed yourself stay.
- Keys are shown as written on your keyboard.
- Controllers keep working while the window is in the background.
- Higher frame rate in heavy zones on Direct3D 11: frame buffer copies no longer wait on the graphics driver.

#### Fixed
- Controller buttons given to Wii buttons in the menu were ignored.
- A crash, noise in the pause menu and black bars after leaving it at 90 and 120 fps.
- Endless loading after a long session.
- Flickering shadows, footprints, far scenery and sea at 120 fps.
- Pikachu torn apart on loading screens at 120 fps.
- Thin triangles sometimes vanished.

### 2026-11-10

#### Added
- **60 fps mode**, on by default; movies and cutscenes stay at their native 30 fps.
- **Options menu on F1** in the game's style, usable with keyboard, mouse and controller.
- Vsync, supersampled smoothing, anisotropic filtering, 16:9 or 4:3, rumble, stick deadzone, volume and a French menu.
- A shake of a controller with a motion sensor counts as a Wii Remote shake.
- **Discord Rich Presence**, a window title and a new icon.

#### Changed
- One pixel shader is compiled per texture setup, in the background.
- The first open zone went from about 52 to 60 fps.

#### Fixed
- The dash shockwave showed the scene shifted.
- An occasional black screen at boot.
- Phases running at 15 fps.
- The game was held to 50 fps.

### 2026-11-09

#### Added
- **First playable build**: boots straight to the title screen.

#### Removed
- Features inherited from Wii Party Recomp that do not apply to this game.
