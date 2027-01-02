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
constexpr uint32_t kWait = 0x804af8b8;
constexpr uint32_t kRun = 0x804ada48;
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

// reverb.cpp
constexpr uint32_t kReverbZero = 0xFFFFADCC;
constexpr uint32_t kReverbOne = 0xFFFFADD0;
constexpr uint32_t kLateScale = 0xFFFFADD4;
constexpr uint32_t kCrosstalkScale = 0xFFFFADD8;

}
