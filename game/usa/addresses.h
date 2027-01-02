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
constexpr uint32_t kWait = 0x804aef60;
constexpr uint32_t kRun = 0x804ad0e8;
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

// reverb.cpp
constexpr uint32_t kReverbZero = 0xFFFFADD4;
constexpr uint32_t kReverbOne = 0xFFFFADD8;
constexpr uint32_t kLateScale = 0xFFFFADDC;
constexpr uint32_t kCrosstalkScale = 0xFFFFADE0;

}
