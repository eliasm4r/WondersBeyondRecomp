#pragma once

#include <cstdint>

// Where the American version of the game (S2LE01) has what this project's own code uses: all that differs between the versions.
// Made from game/eur/addresses.h by tools/carry_version.py; do not change it by hand.
namespace wp::game::address {

// achievements.cpp
constexpr uint32_t kSpeciesSlots = 0x80413100;
constexpr uint32_t kSpeciesGroups = 0x804123d8;

// attractions.cpp
constexpr uint32_t kSceneManagerGet = 0x80074ae0;
constexpr uint32_t kEndScene = 0x80206d30;
constexpr uint32_t kAddSceneParameter = 0x80206dc0;
constexpr uint32_t kAttractionIdName = 0x804530c4;
constexpr uint32_t kMovieName = 0x804afa08;
constexpr uint32_t kHudLayoutReturn = 0x801431c8;
constexpr uint32_t kChallengeName = 0x804530b8;
constexpr uint32_t kPlayerNumName = 0x804530d4;
constexpr uint32_t kOsGetTime = 0x802970a0;
constexpr uint32_t kMultiName = 0x804afa88;
constexpr uint32_t kSingleName = 0x804afa80;
constexpr uint32_t kLobbyAttractionName = 0x8045320c;
constexpr uint32_t kLobbySkipName = 0x80453248;
constexpr uint32_t kLobbyHeroName = 0x80453258;

// game.cpp
constexpr uint32_t kSaveReady = 0x80131420;
constexpr uint32_t kStartScene = 0x801313e0;
constexpr uint32_t kSceneFinished = 0x801312d0;
constexpr uint32_t kParkPrepareState = 0x804ba89c;
constexpr uint32_t kInputAlarm = 0x804B9B58;
constexpr uint32_t kFrameAlarm = 0x804B9BC8;
constexpr uint32_t kPauseWorld = 0x8002d690;
constexpr uint32_t kResumeWorld = 0x8002d6b0;
constexpr uint32_t kFollowMissing = 0x800c6750;
constexpr uint32_t kFollowPosition = 0x800c5dc0;
constexpr uint32_t kFollowRelease = 0x800c6500;
constexpr uint32_t kFieldCollision = 0x80076ee0;
constexpr uint32_t kCollisionSegment = 0x8012dd80;
constexpr uint32_t kCollisionPoint = 0x8012fea0;
constexpr uint32_t kMoviePlayer = 0x804cedd8;
constexpr uint32_t kVoices = 0x804b11b0;
constexpr uint32_t kVoiceCount = 0x804b11bc;
constexpr uint32_t kResumeCallback = 0x802b6740;
constexpr uint32_t kActionPressed = 0x800f1a28;

// matrix.cpp
constexpr uint32_t kMatrixUnit = 0x804afe08;
constexpr uint32_t kMatrixZero = 0xffffac24;
constexpr uint32_t kMatrixOne = 0xffffac20;
constexpr uint32_t kLightWritten = 0xffffac80;

// modifiers.cpp
constexpr uint32_t kGlobalManagerGet = 0x80074c60;
constexpr uint32_t kPlayerTable = 0x8044b314;
constexpr uint32_t kCameraManager = 0x80074d40;
constexpr uint32_t kSoundIsPlaying = 0x800be690;

// puppets.cpp
constexpr uint32_t kCreate = 0x800d1690;
constexpr uint32_t kLoadModel = 0x800fd070;
constexpr uint32_t kSetKind = 0x800feda0;
constexpr uint32_t kSpawnParameters = 0x800ca810;
constexpr uint32_t kSetup = 0x800fc260;
constexpr uint32_t kAccessor = 0x800c5b30;
constexpr uint32_t kMakeHandle = 0x800d56e0;
constexpr uint32_t kFreeHandle = 0x800c6500;
constexpr uint32_t kPlayMotion = 0x800c6c90;
constexpr uint32_t kUnregister = 0x800d8080;
constexpr uint32_t kDestroy = 0x800d3d70;
constexpr uint32_t kPokemonTable = 0x8044eeb8;
constexpr uint32_t kSceneManager = 0x804ba518;
constexpr uint32_t kModelNames = 0x800fcf30;
constexpr uint32_t kResources = 0x80072750;
constexpr uint32_t kCopyText = 0x80405c94;
constexpr uint32_t kFindOnDisc = 0x802ab5e0;
constexpr uint32_t kShotStart = 0x8009d960;
constexpr uint32_t kFindObject = 0x800d4c70;
constexpr uint32_t kEffectManager = 0x80076a30;
constexpr uint32_t kBeamSet = 0x8005dc20;
constexpr uint32_t kBeamMove = 0x8005dc90;
constexpr uint32_t kBeamStop = 0x8005de30;
constexpr uint32_t kEffectManagerObject = 0x804c6204;
constexpr uint32_t kArrayNew = 0x803fec40;
constexpr uint32_t kBeamMake = 0x80063d60;
constexpr uint32_t kBeamUnmake = 0x80063da0;
constexpr uint32_t kGroupMatches = 0x800625c0;
constexpr uint32_t kDestroyReturnFirst = 0x800c35d0;
constexpr uint32_t kDestroyReturnSecond = 0x800c35f0;

// reverb.cpp
constexpr uint32_t kReverbZero = 0xFFFFADD4;
constexpr uint32_t kReverbOne = 0xFFFFADD8;
constexpr uint32_t kLateScale = 0xFFFFADDC;
constexpr uint32_t kCrosstalkScale = 0xFFFFADE0;

// coop_menu.cpp
constexpr uint32_t kPageVtable = 0x80457b04;
constexpr uint32_t kStartFile = 0x80184020;
constexpr uint32_t kListInput = 0x801575e0;
constexpr uint32_t kListOpen = 0x80157fa0;
constexpr uint32_t kLoaderStart = 0x80184240;
constexpr uint32_t kLoaderStep = 0x801842b0;
constexpr uint32_t kFileMenuOpenReturn = 0x801571ec;
constexpr uint32_t kConfirmMaskOffset = 0x6aa8;
constexpr uint32_t kBackMaskOffset = 0x6aa4;

// coop_steps.cpp
constexpr uint32_t kDispatch = 0x80050bf0;

// coop_world.cpp
constexpr uint32_t kObjectTables = 0x800767a0;
constexpr uint32_t kNumberOf = 0x800b4190;
constexpr uint32_t kHitTaken = 0x8009c850;
constexpr uint32_t kFirstChallengeTable = 0x804357e8;
constexpr uint32_t kPastChallengeTables = 0x8043f7e0;
constexpr uint32_t kHitCode = 0x8009d070;
constexpr uint32_t kHitCodeEnd = 0x8009d140;

// puppets.cpp
constexpr uint32_t kLoadFile = 0x800169f0;
constexpr uint32_t kFileReady = 0x80017290;
constexpr uint32_t kReleaseFile = 0x80017a30;
constexpr uint32_t kAllocate = 0x8000dc00;

// modifiers.cpp
constexpr uint32_t kPlayMode = 0x804ba900;
constexpr uint32_t kEffectPlaced = 0x800a10e0;
constexpr uint32_t kWaterWallReturn = 0x800dfe70;
constexpr uint32_t kMotionStart = 0x800912e0;

// attractions.cpp
constexpr uint32_t kExitEndSceneReturn = 0x80203d14;
constexpr uint32_t kSelectAnswer = 0x8016ff90;
constexpr uint32_t kWindowInput = 0x8016f0c0;
constexpr uint32_t kFindSceneParameter = 0x80207000;
constexpr uint32_t kRandState = 0x804b03e0;
constexpr uint32_t kSceneSetupRand = 0x801338a0;
constexpr uint32_t kInputManager = 0x80072600;
constexpr uint32_t kInputStart = 0x802d2860;
constexpr uint32_t kRemoteManager = 0x80076920;
constexpr uint32_t kRemoteAdd = 0x80065f60;
constexpr uint32_t kLoopBegin = 0x8002cce0;
constexpr uint32_t kLoopEnd = 0x8002d1b4;
constexpr uint32_t kLoopMode = 0x804abd88;
constexpr uint32_t kLoopPhase = 0x804abd80;

}
