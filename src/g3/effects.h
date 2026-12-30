#pragma once

// The effects of the game (Fix 494): the effect map Library/g3.efm (gCEffectMap of Game.dll) and the particle
// emitters of the templates (eCParticle_PS, Templates/VFX/VFX_Particles/...). Read only; what they mean and how the
// scripts start them: docs/formats.md ("Efekty") and docs/walka.md ("Efekty trafień").

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace g3 {

// gCEffectCommandPlaySound: one of the files at random (by weight)
struct EffectSound {
  std::vector<std::pair<std::string,float>> files;   // name as written in the map (.wav/.ogg), weight
  float volume = 1, minDistance = 0, maxDistance = 0, timeOffset = 0;
  };
struct EffectVoice {
  std::string sample;
  float volume = 1, minDistance = 0, maxDistance = 0, timeOffset = 0;
  };
struct EffectMusicTrigger {
  std::string location, situation, dayTime, variation, transition;
  int mode = 1, time = 1, position = 0, connectIn = 0, connectOut = 0;
  bool stop = false, waitBegin = false;
  float timeOffset = 0;
  };
// gCEffectCommandSpawnEntity: an entity made from a template (eCTemplateEntityProxy: its GUID)
struct EffectSpawn {
  std::string templateGuid;            // hex of the 16 bytes, as g3::templateGuids gives them
  std::string boneName;
  int         coordinateSystem = 0;    // gEEffectLink
  bool        autoKill = false;
  float       offset[6] = {};          // bCRange3 (min xyz, max xyz)
  float       timeOffset = 0;
  };
struct Effect {
  std::vector<EffectSound> sounds;
  std::vector<EffectVoice> voices;
  std::vector<EffectMusicTrigger> musicTriggers;
  std::vector<EffectSpawn> spawns;
  std::vector<std::string> otherCommands;   // the classes not played yet (decals, earthquakes, ...)
  };

// g3.efm: GENOMFLE, u16 version, u32 count, per effect: u16 name, u16 1, u32 commands, per command: 01 00 01 01 00 01,
// u16 class, 01 00 00 53 00 53 00, u32 size, a property block and the data of its class. False on data it does not
// understand (log says where).
bool loadEffectMap(const std::vector<uint8_t>& data, std::unordered_map<std::string,Effect>& out, std::string& log);

// A curve of eCParticle_PS over the life of a particle (0..1): keys of time and 1, 3 or 4 values, linear between
struct ParticleCurve {
  int dims = 0;
  std::vector<float> keys;             // per key: time, dims values
  bool  empty() const { return dims==0 || keys.empty(); }
  float at(float t, int comp) const;
  };

// eCParticle_PS: the properties the port plays (the names of the game, the meaning as in the particle emitters of
// the Unreal engine the class follows property by property - an interpretation, see docs/formats.md)
struct ParticleTemplate {
  std::string name;                    // the file
  int   maxParticles = 0;
  float particlesPerSecond = 0;
  bool  automaticSpawning = false, respawnDead = false;
  float lifetime[2] = {1,1};
  float initialDelay[2] = {}, initialAge[2] = {};
  int   startLocationShape = 0;        // 0 box, 1 sphere
  float startBox[6] = {}, startSphere[2] = {}, startOffset[3] = {};
  int   coordinateSystem = 0;
  float startVelocity[6] = {};         // bCRange3
  float velocityLoss[6] = {};
  float acceleration[3] = {};
  float maxVelocity[3] = {};          // MaxAbsoluteVelocity per axis, 0: no limit (Engine 0x101509f0)
  bool  useVelocityScale = false;
  int   facing = 0;                    // eEFacingDirection: 0 the camera, 1 up along the flight, 4 ProjectionNormal
  float projectionNormal[3] = {0,1,0};
  bool  uniformSize = false;
  float startSize[6] = {1,1,1,1,1,1};
  bool  useSizeScale = false;
  bool  spin = false;
  float startSpin[6] = {}, spinsPerSecond[6] = {};
  std::string texture;                 // .tga name as written (VFX_Blood_01.tga)
  int   drawStyle = 1;                 // eETextureDrawStyle: 1 alpha blended, 6 brightening (added), ...
  int   numU = 0, numV = 0, subStart = 0, subEnd = 0;
  bool  randomSubdivision = false;
  bool  fadeIn = false, fadeOut = false;
  float fadeInEnd = 0, fadeOutStart = 0;
  float faceIn[4] = {}, faceOut[4] = {};   // FaceInFactor, FaceOutFactor (bCFloatAlphaColor, the game's spelling)
  bool  useSubdivisionScale = false;
  // ...ScaleRepeats: the curves played (repeats + 1) times over a life (Engine 0x1014f4e0..0x1014f720)
  float subdivisionRepeats = 0, velocityRepeats = 0, colorRepeats = 0, sizeRepeats = 0;
  float minSquaredVelocity = 0;        // slower after a collision: dead
  float spinDirection = 0.5f;          // a random number below it keeps the spin, else turned the other way
  bool  autoKill = false;
  bool  useColorScale = false;
  bool  depthTest = true;
  bool  useCollision = false, useMaxCollisions = false;
  float maxCollisions[2] = {};
  float damping[6] = {};             // after a collision vel -= vel*DampingFactor (Engine 0x101509f0)
  // the curves after the properties, in the order they are written: subdivision (1), revolution (3), velocity (3),
  // colour (4: r g b a), size (3)
  ParticleCurve subdivisionScale, revolutionScale, velocityScale, colorScale, sizeScale;
  int   curvesRead = 0;
  // (Fix 1459) read for the log, not played yet: BlendBetweenSubdivisions, UseRotationFrom (eERotationFrom),
  // UseRevolution, StretchToEmitter, VelocityDirectionFrom (eEVelocityDirectionFrom)
  bool  blendSubdivisions = false, useRevolution = false, stretchToEmitter = false;
  int   rotationFrom = 0, velocityDirectionFrom = 0;
  };

// The ambient sounds of Library/g3.ams (Game.dll gCAmbientLibrary::Read 0x101ba1d0..): gCAmbientSound records
// (Climate, Environment, DayTime, Sample, Volume, MinDistance, MaxDistance, Weight, Duration), then 24
// gCAmbientEnvironment (MinNumSounds, MaxNumSounds, MinSpawnDelay, MaxSpawnDelay, SpawnProbability) in the order
// climate * 6 + environment (gCAmbientLibrary::GetEnvironment 0x101b9af0).
// eEAmbientClimate: 0 Mediterranean, 1 Arctic, 2 Desert, 3 Cave; eEAmbientEnvironment: 0 Forest, 1 Meadow, 2 Plain,
// 3 Mountain, 4 Coast, 5 Town; eEAmbientDayTime: 0 Morning, 1 Day, 2 Evening, 3 Night (the names in Game.dll).
struct AmbientSound {
  int climate = 0, environment = 0, dayTime = 0;
  std::string sample;
  float volume = 1, minDistance = 0, maxDistance = 0;
  int   weight = 1;
  int   duration = 0;                  // ms (not used by the sequencer)
  };
struct AmbientEnvironment {
  int   minNumSounds = 0, maxNumSounds = 0;
  float minSpawnDelay = 0, maxSpawnDelay = 0, spawnProbability = 0;
  bool  present = false;
  };
struct AmbientLibrary {
  std::vector<AmbientSound> sounds;
  AmbientEnvironment        environments[24];
  };
bool loadAmbientLibrary(const std::vector<uint8_t>& data, AmbientLibrary& out, std::string& log);

// reads the eCParticle_PS of a template (.tple); false when it has none
bool loadParticleTemplate(const std::vector<uint8_t>& data, ParticleTemplate& out, std::string& log);

// (Fix 1633) eCDecal_PS of a template (Engine.dll: the members m_strImageOrMaterial, m_vecSize, m_vecOffset,
// m_eulDirectionOffset, m_bUseEntityDirection, m_bCreateOnDynamicEntities, m_fLifeTime, m_fFadeInTime, m_fFadeOutTime,
// AutoKill): a mark put on the meshes around the entity (eCDecal_PS::CreateDecals 0x100722a0 -> eCDecalAdmin::
// CreateDecals 0x1006f7a0 -> eCDecal::Create 0x1006e710). The property names are those members without m_ and the
// type letters (the way of the other classes) - each one read is in the log
struct DecalTemplate {
  std::string name;
  std::string image;                 // ImageOrMaterial: a picture (.tga) or a material
  float size[3]   = {100.f,100.f,100.f};
  float offset[3] = {};
  float direction[3] = {};           // DirectionOffset: bCEulerAngles (yaw, pitch, roll - the order GUESSED)
  bool  useEntityDirection = false, onDynamic = false, autoKill = false;
  float lifeTime = 0, fadeIn = 0, fadeOut = 0;
  std::string read;                  // the properties found, for the log
  };
bool loadDecalTemplate(const std::vector<uint8_t>& data, DecalTemplate& out, std::string& log);
// (Fix 1633) for the log of a template of neither particles nor a decal: the names of the properties of its blocks
std::string templatePropertyNames(const std::vector<uint8_t>& data, size_t most = 40);

}
