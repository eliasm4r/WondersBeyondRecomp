#pragma once

#include <cstdint>

// Where the European version of the game (S2LP01) has what this project's own code uses: all that differs between the versions.
// game/usa/addresses.h has the same names; tools/carry_version.py makes it from this file. An address that is the same in both versions can
// stay where it is used.
namespace wp::game::address {

// achievements.cpp
constexpr uint32_t kSpeciesSlots = 0x80413a20;
constexpr uint32_t kSpeciesGroups = 0x80412cf8;

// attractions.cpp
constexpr uint32_t kSceneManagerGet = 0x80074a90;
constexpr uint32_t kEndScene = 0x802076a0;
constexpr uint32_t kAddSceneParameter = 0x80207730;
constexpr uint32_t kAttractionIdName = 0x8045394c;
constexpr uint32_t kMovieName = 0x804b0360;
constexpr uint32_t kHudLayoutReturn = 0x80143248;
constexpr uint32_t kChallengeName = 0x80453940;
constexpr uint32_t kPlayerNumName = 0x8045395c;
constexpr uint32_t kOsGetTime = 0x802979c0;
constexpr uint32_t kMultiName = 0x804b03e0;
constexpr uint32_t kSingleName = 0x804b03d8;
constexpr uint32_t kLobbyAttractionName = 0x80453a94;
constexpr uint32_t kLobbySkipName = 0x80453ad0;
constexpr uint32_t kLobbyHeroName = 0x80453ae0;

// game.cpp
constexpr uint32_t kSaveReady = 0x801313e0;
constexpr uint32_t kStartScene = 0x801313a0;
constexpr uint32_t kSceneFinished = 0x80131290;
constexpr uint32_t kParkPrepareState = 0x804bb21c;
constexpr uint32_t kInputAlarm = 0x804BA4D8;
constexpr uint32_t kFrameAlarm = 0x804BA548;
constexpr uint32_t kPauseWorld = 0x8002d640;
constexpr uint32_t kResumeWorld = 0x8002d660;
constexpr uint32_t kFollowMissing = 0x800c6710;
constexpr uint32_t kFollowPosition = 0x800c5d80;
constexpr uint32_t kFollowRelease = 0x800c64c0;
constexpr uint32_t kFieldCollision = 0x80076e90;
constexpr uint32_t kCollisionSegment = 0x8012dd40;
constexpr uint32_t kCollisionPoint = 0x8012fe60;
constexpr uint32_t kMoviePlayer = 0x804cf758;
constexpr uint32_t kVoices = 0x804b1b10;
constexpr uint32_t kVoiceCount = 0x804b1b1c;
constexpr uint32_t kResumeCallback = 0x802b7060;
constexpr uint32_t kActionPressed = 0x800f19e8;

// matrix.cpp
constexpr uint32_t kMatrixUnit = 0x804b0768;
constexpr uint32_t kMatrixZero = 0xffffac1c;
constexpr uint32_t kMatrixOne = 0xffffac18;
constexpr uint32_t kLightWritten = 0xffffac78;

// modifiers.cpp
constexpr uint32_t kGlobalManagerGet = 0x80074c10;
constexpr uint32_t kPlayerTable = 0x8044bb9c;
constexpr uint32_t kCameraManager = 0x80074cf0;
constexpr uint32_t kSoundIsPlaying = 0x800be650;

// puppets.cpp
constexpr uint32_t kCreate = 0x800d1650;
constexpr uint32_t kLoadModel = 0x800fd030;
constexpr uint32_t kSetKind = 0x800fed60;
constexpr uint32_t kSpawnParameters = 0x800ca7d0;
constexpr uint32_t kSetup = 0x800fc220;
constexpr uint32_t kAccessor = 0x800c5af0;
constexpr uint32_t kMakeHandle = 0x800d56a0;
constexpr uint32_t kFreeHandle = 0x800c64c0;
constexpr uint32_t kPlayMotion = 0x800c6c50;
constexpr uint32_t kUnregister = 0x800d8040;
constexpr uint32_t kDestroy = 0x800d3d30;
constexpr uint32_t kPokemonTable = 0x8044f740;
constexpr uint32_t kSceneManager = 0x804bae98;
constexpr uint32_t kModelNames = 0x800fcef0;
constexpr uint32_t kResources = 0x80072700;
constexpr uint32_t kCopyText = 0x804065b4;
constexpr uint32_t kFindOnDisc = 0x802abf00;
constexpr uint32_t kShotStart = 0x8009d920;
constexpr uint32_t kFindObject = 0x800d4c30;
constexpr uint32_t kEffectManager = 0x800769e0;
constexpr uint32_t kBeamSet = 0x8005dbd0;
constexpr uint32_t kBeamMove = 0x8005dc40;
constexpr uint32_t kBeamStop = 0x8005dde0;
constexpr uint32_t kEffectManagerObject = 0x804c6b84;
constexpr uint32_t kArrayNew = 0x803ff560;
constexpr uint32_t kBeamMake = 0x80063d10;
constexpr uint32_t kBeamUnmake = 0x80063d50;
constexpr uint32_t kGroupMatches = 0x80062570;
constexpr uint32_t kDestroyReturnFirst = 0x800c3590;
constexpr uint32_t kDestroyReturnSecond = 0x800c35b0;

// reverb.cpp
constexpr uint32_t kReverbZero = 0xFFFFADCC;
constexpr uint32_t kReverbOne = 0xFFFFADD0;
constexpr uint32_t kLateScale = 0xFFFFADD4;
constexpr uint32_t kCrosstalkScale = 0xFFFFADD8;

// coop_menu.cpp
constexpr uint32_t kPageVtable = 0x80458614;
constexpr uint32_t kStartFile = 0x801840e0;
constexpr uint32_t kListInput = 0x80157630;
constexpr uint32_t kListOpen = 0x80157ff0;
constexpr uint32_t kLoaderStart = 0x80184300;
constexpr uint32_t kLoaderStep = 0x80184370;
constexpr uint32_t kFileMenuOpenReturn = 0x8015723c;
constexpr uint32_t kConfirmMaskOffset = 0x6ab0;
constexpr uint32_t kBackMaskOffset = 0x6aac;

// coop_steps.cpp
constexpr uint32_t kDispatch = 0x80050ba0;

// coop_world.cpp
constexpr uint32_t kObjectTables = 0x80076750;
constexpr uint32_t kNumberOf = 0x800b4150;
constexpr uint32_t kHitTaken = 0x8009c810;
constexpr uint32_t kFirstChallengeTable = 0x80436000;
constexpr uint32_t kPastChallengeTables = 0x80440000;
constexpr uint32_t kHitCode = 0x8009d030;
constexpr uint32_t kHitCodeEnd = 0x8009d100;

// puppets.cpp
constexpr uint32_t kLoadFile = 0x800169f0;
constexpr uint32_t kFileReady = 0x80017290;
constexpr uint32_t kReleaseFile = 0x80017a30;
constexpr uint32_t kAllocate = 0x8000dc00;

// modifiers.cpp
constexpr uint32_t kPlayMode = 0x804bb280;
constexpr uint32_t kEffectPlaced = 0x800a10a0;
constexpr uint32_t kWaterWallReturn = 0x800dfe30;
constexpr uint32_t kMotionStart = 0x800912a0;

// attractions.cpp
constexpr uint32_t kExitEndSceneReturn = 0x80204684;
constexpr uint32_t kSelectAnswer = 0x8016ffe0;
constexpr uint32_t kWindowInput = 0x8016f110;
constexpr uint32_t kFindSceneParameter = 0x80207970;
constexpr uint32_t kRandState = 0x804b0d40;
constexpr uint32_t kSceneSetupRand = 0x80133860;
constexpr uint32_t kInputManager = 0x800725b0;
constexpr uint32_t kInputStart = 0x802d3180;
constexpr uint32_t kRemoteManager = 0x800768d0;
constexpr uint32_t kRemoteAdd = 0x80065f10;
constexpr uint32_t kLoopBegin = 0x8002cc90;
constexpr uint32_t kLoopEnd = 0x8002d164;
constexpr uint32_t kLoopMode = 0x804ac6e8;
constexpr uint32_t kLoopPhase = 0x804ac6e0;

}
