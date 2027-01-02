// Constants and small helpers shared by world.cpp and the files split out of it (npc_*.cpp, creatures.cpp, chests.cpp,
// enclaves.cpp, battles.cpp) - Fix 1315. Only for those .cpp files, after world.h.
#pragma once
#include "world.h"

namespace {
// the post of Hamlar in Ardea (he stands there, facing the way of the gate)
[[maybe_unused]] const Float3 hamlarPost{89461.f,5153.f,-10869.f};
[[maybe_unused]] constexpr float hamlarPostYaw = -1.621737f;
}

// an entity's ID that is not set (all zeros: bCPropertyID::IsValid false)
[[maybe_unused]] static inline bool nullGuid(const std::string& g) {
  for(char c:g) if(c!='0' && c!='-' && c!='{' && c!='}') return false;
  return true;
  }

// (Fix 1500, ours) the fall of the dying played this many times longer than its motion (a body toppling)
constexpr float kFallSlow = 1.8f;
// (Fix 1503, ours - asked for) the killed thrown as a ragdoll at once, its muscles pulling the body to the pose of its
// fall motion (weaker and weaker to the ground); false: the fall motion first, the ragdoll after it (Fix 1496)
constexpr bool kRagdollMuscles = true;
// (Fix 1522, asked for) a killed NPC falls as the hero dies (CombatSystem::die: the motion of the fall at its own
// pace, then lying): the game's motions only - no slowing (Fix 1500), no throw, no ragdoll (Fixes 1496-1521, off)
constexpr bool kNpcDeathAsHero = true;
