#include "../src/wayback.h"
#include "grassbend.h"
#include "g3/assets.h"
#include "g3/animation.h"
#include "g3/items.h"
#include "grounding.h"
#include "exitfield.h"
#include "walkview.h"
#include "g3/pak.h"
#include "bodywall.h"
#include "combat/types.h"
#include "g3/fleepoints.h"
#include "g3/weather.h"
#include "g3/rules.h"
#include "g3/guires.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
template<class T>
void append(std::vector<uint8_t>& out, T value) {
  const auto* p = reinterpret_cast<const uint8_t*>(&value);
  out.insert(out.end(),p,p+sizeof(value));
  }

void property(std::vector<uint8_t>& out, uint16_t name, uint16_t type, const std::vector<uint8_t>& value) {
  append(out,name);
  append(out,type);
  append(out,uint16_t(0x1e));
  append(out,uint32_t(value.size()));
  out.insert(out.end(),value.begin(),value.end());
  }

std::vector<uint8_t> creature(int aiProperties) {
  const std::vector<std::string> strings = {
    "", "", "", "OrcGuard", "WorkingPoints", "points", "RoutineNames", "names",
    "Start", "Town", "CurrentTask", "bCString", "ZS_Guard",
    "GuardStatus", "gEGuardStatus", "Type", "gENPCType", "gCNPC_PS",
    "eCVisualAnimation_PS", "G3_Orc_Body_Warrior.fxa",
    "PoliticalAlignment", "bTPropertyContainer<enum gEPoliticalAlignment>",
    "Species", "bTPropertyContainer<enum gESpecies>",
    "AIMode", "bTPropertyContainer<enum gEAIMode>",
    "PartyLeaderEntity", "eCEntityProxy", "Waiting", "bool",
    "CurrentState", "ZS_SwitchTask", "Enclave", "bCPropertyID"
    };
  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  append(data,uint16_t(3));
  float matrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 1000,0,1000,1};
  for(int i=0;i<2;++i)
    for(float f:matrix) append(data,f);

  std::vector<uint8_t> points;
  append(points,uint8_t(1));
  append(points,uint32_t(2));
  for(int i=0;i<2;++i) {
    for(int j=0;j<16;++j) append(points,uint8_t(1+i));
    append(points,uint32_t(0));
    }
  property(data,4,5,points);
  std::vector<uint8_t> names;
  append(names,uint8_t(1)); append(names,uint32_t(2));
  append(names,uint16_t(8)); append(names,uint16_t(9));
  property(data,6,7,names);
  std::vector<uint8_t> task;
  append(task,uint16_t(12));
  property(data,10,11,task);
  std::vector<uint8_t> status;
  append(status,uint16_t(1)); append(status,uint32_t(2));
  property(data,13,14,status);
  std::vector<uint8_t> type;
  append(type,uint16_t(1)); append(type,uint32_t(1));
  property(data,15,16,type);
  append(data,uint16_t(17));
  append(data,uint16_t(18));
  append(data,uint16_t(19));
  if(aiProperties) {
    append(data,uint16_t(0x1e)); append(data,uint32_t(7));
    std::vector<uint8_t> value;
    append(value,uint16_t(1)); append(value,uint32_t(0));
    property(data,20,21,value);
    value.clear(); append(value,uint16_t(1)); append(value,uint32_t(5));
    property(data,22,23,value);
    value.clear(); append(value,uint16_t(1)); append(value,uint32_t(0));
    property(data,24,25,value);
    if(aiProperties==1) property(data,26,27,{1,0,0});
    else {
      value.assign(23,0);
      value[0] = 1; value[2] = 1; value[3] = 2;
      property(data,26,27,value);
      }
    property(data,28,29,{0});
    value.clear(); append(value,uint16_t(31));
    property(data,30,11,value);
    value.assign(20,0); value[0] = 1;
    property(data,32,33,value);
    }

  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef));
  append(data,uint8_t(1));
  append(data,uint32_t(strings.size()));
  for(const auto& s:strings) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  return data;
  }

std::vector<uint8_t> interaction(bool hasUseFunc, uint16_t useFunc, bool used, bool anchored = false, int flags = -1) {
  const std::vector<std::string> strings = {
    "", "", "", "UseType", "bTPropertyContainer<enum gEUseType>",
    "UseFunc", "bCString", "BS_Smith", "UsedByPlayer", "bool", "AnchorPoint", "eCEntityProxy"
    };
  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  float matrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 1000,0,1000,1};
  if(flags>=0) {      // (Fix 1676) the header of eCEntity, version 0x53: bit 0 Enabled, 1 RenderingEnabled, 2 the special depth pass
    append(data,uint16_t(0x53)); append(data,uint16_t(1));
    for(int i=0; i<20; ++i) append(data,uint8_t(i+1));
    append(data,uint8_t(flags&1)); append(data,uint8_t((flags>>1)&1));
    for(int i=0; i<5; ++i) append(data,uint8_t(1));
    append(data,1.f); append(data,uint16_t(3)); append(data,uint8_t(7)); append(data,uint8_t(0));
    append(data,uint8_t((flags>>2)&1)); append(data,uint8_t(0)); append(data,uint16_t(0));
    }
  for(int i=0;i<2;++i)
    for(float f:matrix) append(data,f);
  append(data,uint16_t(0x1e)); append(data,uint32_t((hasUseFunc ? 3 : 2) + int(anchored)));
  std::vector<uint8_t> value;
  append(value,uint16_t(1)); append(value,uint32_t(64));
  property(data,3,4,value);
  if(hasUseFunc) {
    value.clear(); append(value,useFunc);
    property(data,5,6,value);
    }
  property(data,8,9,{uint8_t(used)});
  if(anchored) {
    value.assign(23,0);
    value[0] = 1; value[2] = 1;
    for(int i=0; i<16; ++i) value[size_t(3+i)] = uint8_t(i+1);
    property(data,10,11,value);
    }
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(strings.size()));
  for(const auto& s:strings) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  return data;
  }

std::vector<uint8_t> waterZone() {
  const std::vector<std::string> strings = {
    "", "", "", "ResourceFileName", "bCMeshResourceString", "StaticLightingType",
    "RadiusOffset", "bCVector", "SquareRadius", "float", "FaceNormal", "CoveringPoint",
    "bTValArray<class bCVector>", "MinX", "MinZ", "MaxX", "MaxZ", "G3_Object_Oceanmesh_01.xcmsh"
    };
  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  append(data,uint16_t(3));
  float matrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 1000,0,2000,1};
  for(int i=0;i<2;++i)
    for(float f:matrix) append(data,f);
  append(data,uint16_t(0x1e));
  append(data,uint32_t(10));
  std::vector<uint8_t> value;
  append(value,uint16_t(17));
  property(data,3,4,value);
  value.clear(); append(value,uint32_t(0));
  property(data,5,9,value);
  value.clear(); append(value,3.f); append(value,4.f); append(value,5.f);
  property(data,6,7,value);
  value.clear(); append(value,2500.f);
  property(data,8,9,value);
  value.clear(); append(value,0.f); append(value,1.f); append(value,0.f);
  property(data,10,7,value);
  value.assign(53,0);
  property(data,11,12,value);
  for(uint16_t i=13;i<=16;++i) {
    value.clear(); append(value,float(i));
    property(data,i,9,value);
    }
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(strings.size()));
  for(const auto& s:strings) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  return data;
  }

std::vector<uint8_t> anchoredEntity() {
  const std::vector<std::string> strings = {"", "", "", "RoutinePoint", "AnchorPoint", "eCEntityProxy"};
  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  append(data,uint16_t(0x31));
  append(data,uint16_t(1));
  for(int i=0; i<16; ++i) append(data,uint8_t(i+1));
  append(data,uint32_t(0));
  append(data,uint32_t(0));
  append(data,uint16_t(3));
  float matrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 1000,0,1000,1};
  for(int i=0; i<2; ++i)
    for(float f:matrix) append(data,f);
  append(data,uint16_t(0x1e)); append(data,uint32_t(1));
  std::vector<uint8_t> anchor(23,0);
  anchor[0] = 1; anchor[2] = 1;
  for(int i=0; i<16; ++i) anchor[size_t(3+i)] = uint8_t(i+1);
  property(data,4,5,anchor);
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(strings.size()));
  for(const auto& s:strings) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  return data;
  }

std::vector<uint8_t> ammoTemplate(uint32_t use) {
  const std::vector<std::string> strings = {
    "UseType","gEUseType","ResourceFileName","bCString","ammunition.xcmsh","GoldValue","long"
    };
  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  append(data,uint16_t(0x1e)); append(data,uint32_t(3));
  std::vector<uint8_t> useType, mesh, value;
  append(useType,uint16_t(1)); append(useType,use);
  append(mesh,uint16_t(4)); append(value,uint32_t(1));
  property(data,0,1,useType); property(data,2,3,mesh); property(data,5,6,value);
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(strings.size()));
  for(const auto& str:strings) {
    append(data,uint16_t(str.size()));
    data.insert(data.end(),str.begin(),str.end());
    }
  return data;
  }

std::vector<uint8_t> hero() {
  // (Fix 1803) as the world files hold it: gCInventorySlot objects, each a property block with Amount, Template, Item (the entity
  // of a worn part) and Slot (gESlot); and the TreasureSets of the gCInventory_PS
  const std::vector<std::string> strings = {"", "", "", "PC_Hero", "Amount", "int", "Template", "eCTemplateEntityProxy",
                                            "Item", "eCEntityProxy", "Slot", "bTPropertyContainer<enum gESlot>",
                                            "TreasureSet1", "TreasureSet2", "bCString", "TS_Plunder_Orc_Boss"};
  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  append(data,uint16_t(3));
  float matrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 1000,0,1000,1};
  for(int i=0;i<2;++i)
    for(float f:matrix) append(data,f);
  auto proxy = [](uint8_t first) {
    std::vector<uint8_t> v = {1,0,1};
    for(int i=0;i<16;++i) v.push_back(uint8_t(first+i));
    v.resize(23,0);
    return v;
    };
  auto slotValue = [](uint32_t slot) { std::vector<uint8_t> v; append(v,uint16_t(1)); append(v,slot); return v; };
  // a property block: 0x1E and the number of its properties
  auto block = [&](uint32_t count) { append(data,uint16_t(0x1e)); append(data,count); };
  {
    std::vector<uint8_t> set;
    append(set,uint16_t(15));
    block(2);
    property(data,12,14,set);
    property(data,13,14,{0,0});
  }
  // a stack of 4 in the bag, then the head in its slot (16), whose Item names an entity
  std::vector<uint8_t> amount;
  append(amount,int32_t(4));
  block(4);
  property(data,4,5,amount);
  property(data,6,7,proxy(1));
  property(data,8,9,{1,0,0});
  property(data,10,11,slotValue(0));
  block(3);
  property(data,6,7,proxy(0x21));
  property(data,8,9,proxy(0x41));
  property(data,10,11,slotValue(16));
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(strings.size()));
  for(const auto& s:strings) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  return data;
  }
}


// Fix 1222-1224: GetNearestFleePoint (Game.dll 0x10123120) on the grid against walking the list as the game does, the
// rules of the choice on a made-up layout, and the speed of _AI_Goto_Ext's sprint (SetSpeedByMode 0x100e9390)
bool fleePointsCheck() {
  g3::FleePointIndex ix;
  // self at the origin, the attacker 500 cm west of it
  const float sx = 0, sz = 0, ax = -500, az = 0;
  auto pt = [](float x, float z, int net) { g3::FleePointIndex::Point p; p.x = x; p.z = z; p.net = net; return p; };
  ix.add(pt(800,0,1));        // 0: too near (< 1000 cm)
  ix.add(pt(3000,0,1));       // 1: behind self (east), 3000 cm
  ix.add(pt(0,1500,1));       // 2: beside, dot = 500*500 > 0 -> behind too, 1500 cm: the nearest behind
  ix.add(pt(1200,0,2));       // 3: another net
  ix.add(pt(-1500,200,1));    // 4: nearer the attacker
  ix.build();
  auto r = ix.nearest(sx,sz,1,true,ax,az,1000.f);
  if(r.index!=2 || !r.behind) { std::fprintf(stderr,"flee point: the nearest behind was not taken (%d)\n",r.index); return false; }
  // A raider whose route is blocked can try the next point without crossing to a different nav network.
  const int blocked[] = {2};
  if(ix.nearest(sx,sz,1,true,ax,az,1000.f,blocked).index!=1) {
    std::fprintf(stderr,"flee point: did not fall back from the blocked point to the next point in its network\n");
    return false;
    }
  if(ix.nearest(sx,sz,1,true,ax,az,1000.f,blocked,2500.f).index!=-1) {
    std::fprintf(stderr,"flee point: selected a distant goal outside the local retreat range\n");
    return false;
    }
  if(ix.nearest(sx,sz,-1,true,ax,az,1000.f).index!=-1) { std::fprintf(stderr,"flee point: taken without a zone of its own\n"); return false; }
  // a point "not behind" (dot <= 0) is always nearer the attacker: |p-s|^2 = |p-a|^2 - 2 u.(p-a) + |u|^2 with
  // u = s-a, so the game's second choice never comes with an attacker - points only on the attacker's side: none
  g3::FleePointIndex rest;
  rest.add(pt(5000,0,1)); rest.add(pt(4500,1200,1));
  rest.build();
  auto r2 = rest.nearest(0,0,1,true,4000,0,1000.f);
  if(r2.index!=-1) { std::fprintf(stderr,"flee point: a point nearer the attacker was taken (%d)\n",r2.index); return false; }
  // Fix 1686: the orcs of freed Ardea run from nobody (ContinueRoutine empties the current target): without an attacker the
  // nearest point at 1000 cm or more - at the points around Ardea (the log of the game) they run to and fro between the two
  // east of it, as the PC's log has them, and never come to a stop
  g3::FleePointIndex ardea;
  ardea.add(pt(92537,-5895,1)); ardea.add(pt(85070,-9745,1)); ardea.add(pt(96640,-7578,1)); ardea.add(pt(96909,-15336,1)); ardea.add(pt(84732,-16644,1));
  ardea.build();
  int at = ardea.nearest(87400,-4100,1,false,0,0,1000.f).index;
  for(int leg=0; leg<6; ++leg) {
    const int want = leg%2==0 ? 0 : 2;
    if(at!=want) { std::fprintf(stderr,"flee point: the orcs of Ardea at leg %d run to %d, not %d\n",leg,at,want); return false; }
    at = ardea.nearest(at==0 ? 92537.f : 96640.f,at==0 ? -5895.f : -7578.f,1,false,0,0,1000.f).index;
    }
  // the grid gives what the list gives, over a large world (spread like the map: 100 km)
  g3::FleePointIndex big;
  uint32_t seed = 12345;
  auto rnd = [&]() { seed = seed*1664525u+1013904223u; return float(seed>>8)/float(1u<<24); };
  for(int i=0; i<600; ++i) big.add(pt(rnd()*200000.f-100000.f,rnd()*200000.f-100000.f,int(rnd()*3.f)));
  big.build();
  for(int t=0; t<400; ++t) {
    const float x = rnd()*200000.f-100000.f, z = rnd()*200000.f-100000.f;
    const float a1 = x+(rnd()-0.5f)*4000.f, a2 = z+(rnd()-0.5f)*4000.f;
    const int net = int(rnd()*3.f);
    const auto g = big.nearest(x,z,net,true,a1,a2,1000.f), l = big.nearestLinear(x,z,net,true,a1,a2,1000.f);
    if(g.index!=l.index || g.behind!=l.behind) { std::fprintf(stderr,"flee point: grid %d and list %d differ (case %d)\n",g.index,l.index,t); return false; }
    }
  // sprint: ForwardSpeedMax x FastModifier; run: ForwardSpeedMax; fallbacks when the template names none
  if(std::fabs(g3::gotoSpeed(3,400.f,0.375f,1.5f,450.f,1.4f)-600.f)>0.01f || std::fabs(g3::gotoSpeed(2,400.f,0.f,0.f,450.f,1.4f)-400.f)>0.01f ||
     std::fabs(g3::gotoSpeed(3,0.f,0.f,0.f,450.f,1.4f)-630.f)>0.01f) {
    std::fprintf(stderr,"flee: _AI_Goto_Ext speeds by SetSpeedByMode wrong\n"); return false;
    }
  return true;
  }

static bool npcWallCheck() {
  using V = combat::Vec3;
  auto wall = [](V from, V step, float radius, float lo, float hi) {
    movement::WallHit<V> hit;
    movement::sweepWallTriangle(from,step,radius,50.f,195.f,V{0,lo,0},V{0,hi,0},V{0,lo,300},hit);
    movement::sweepWallTriangle(from,step,radius,50.f,195.f,V{0,hi,300},V{0,lo,300},V{0,hi,0},hit);
    return hit;
    };
  // An orc clips the wall here even though the centre of its step stays over 35 cm away.
  const auto face = wall({70,0,150},{-15,0,10},62.f,0.f,250.f);
  if(!face.blocked || std::fabs(face.time-8.f/15.f)>0.001f || face.normal.x<0.99f) return false;
  // The centre misses the jamb; the body's edge still hits it. A centred NPC with clearance can pass.
  if(!wall({90,0,-30},{-180,0,0},42.f,0.f,250.f).blocked ||
      wall({90,0,-55},{-180,0,0},42.f,0.f,250.f).blocked) return false;
  // Follow the wall or move out of an existing overlap, but never push farther into it.
  if(wall({50,0,150},{0,0,25},62.f,0.f,250.f).blocked ||
     wall({50,0,150},{20,0,0},62.f,0.f,250.f).blocked ||
     !wall({50,0,150},{-20,0,0},62.f,0.f,250.f).blocked) return false;
  // A recovery point must have room for the entire body even when no step is requested.
  if(!wall({50,0,150},{},62.f,0.f,250.f).blocked ||
      wall({65,0,150},{},62.f,0.f,250.f).blocked) return false;
  // The slab sees a beam at shoulder height, but leaves a step and the lintel above the body to ground/ceiling logic.
  return wall({90,0,150},{-180,0,0},62.f,145.f,180.f).blocked &&
         !wall({90,0,150},{-180,0,0},62.f,0.f,40.f).blocked &&
         !wall({90,0,150},{-180,0,0},62.f,205.f,250.f).blocked;
  }

// Fix 1642: the signs of the map of the journal are controls of a view of g3.gui.res, found by their numbers whatever the
// attribute is called, or by the names of the places
// (Fix 1648) the grass under the one walking: pressed under him, springing back behind him, still again later
static bool grassBendCheck() {
  grassbend::Field f;
  grassbend::Spot out[grassbend::kMax];
  std::vector<grassbend::Body> b{{0u,0,0,0,75.f,0,0}};
  f.update(0.016f,b);
  if(f.fill(b,out,grassbend::kMax)!=1 || out[0].s!=1.f) return false;      // standing: one spot, himself
  for(int i=0; i<60; ++i) { b[0].x += 7.5f; b[0].vx = 450.f; f.update(1.f/60.f,b); }
  const int n = f.fill(b,out,grassbend::kMax);
  if(n<4 || n>grassbend::kMax || out[0].x!=b[0].x || out[0].dx<0.99f) return false;
  bool back = false;
  for(int i=1; i<n; ++i) { if(out[i].x>=b[0].x || std::fabs(out[i].s)>1.f) return false; if(out[i].s<0.f) back = true; }
  if(!back) return false;                                                    // some swing the other way already
  b[0].vx = 0.f;
  for(int i=0; i<150; ++i) f.update(1.f/60.f,b);
  if(f.fill(b,out,grassbend::kMax)>2) return false;                          // the trail closed (the last step still held)
  b[0].x += 5000.f; f.update(1.f/60.f,b);                                    // put elsewhere: no trail across the land
  return f.fill(b,out,grassbend::kMax)==1;
  }

static bool guiResCheck() {
  auto load = [](const std::string& t) { return g3::loadGuiWindows(std::vector<uint8_t>(t.begin(),t.end())); };
  const std::string head = "<?xml version=\"1.0\"?>\n<!-- <window> --><resources><dialogs>\n"
    "<window ResName=\"OTHER\" Nr=\"1\" GUI.Window.Placement=\"0,0,10,10\"><window Nr=\"20402\" GUI.Window.Placement=\"1,1,2,2\"/></window>\n";
  const std::string tail = "</dialogs></resources>";
  auto all = load(head + "<window ResName=\"VIEW\" Nr=\"30041\" GUI.Window.Placement=\"0,0,442,392\">"
    "<window Nr=\"20402\" GUI.Window.Placement=\"10,20,34,44\" GUI.Window.Name=\"a & b > c\"/>"
    "<group><window Nr='0x4fc4' GUI.Window.Placement=\"100,200,124,224\"></window></group>"
    "<window Nr=\"20403\"/></window>" + tail);
  auto c = g3::findGuiControls(all,{0x4fb2,0x4fb3,0x4fc4},2);
  if(c.found!=2 || c.idAttr!="Nr" || *all[size_t(c.dialog)].attr("ResName")!="VIEW" || c.window[1]!=-1) return false;
  const auto& r = all[size_t(c.window[2])].rect;
  if(r[0]!=100 || r[1]!=200 || r[2]!=124 || r[3]!=224) return false;
  if(g3::findGuiControls(all,{0x4fb2,0x4fb3,0x4fc4},3).found!=0) return false;       // too few: nothing
  auto named = load("<dialogs><window ResName=\"IDD_W\" GUI.Window.Placement=\"0,0,442,392\">"
    "<window ResName=\"IDC_W_REDDOCK\" GUI.Window.Placement=\"5,6,7,8\"/>"
    "<window GUI.Button.Bitmap=\"G3_HUD_Icon_Location_Okara.tga\" GUI.Window.Placement=\"9,6,17,8\"/></window></dialogs>");
  auto n = g3::findGuiControlsByWord(named,{{"icon_location_okara","_okara"},{"_reddock"},{"_lago"}},2);
  return n.found==2 && named[size_t(n.window[0])].rect[0]==9 && named[size_t(n.window[1])].rect[0]==5 && n.window[2]==-1 &&
         load("<dialogs><window A=\"1").size()<=2 && load("").empty();              // a cut file ends quietly
  }

int main() {
  if(!grassBendCheck()) { std::fprintf(stderr,"the grass does not give way as it should (Fix 1648)\n"); return 1; }
  if(!guiResCheck()) { std::fprintf(stderr,"the controls of g3.gui.res were not found\n"); return 1; }
  g3::WeatherStates storm;
  storm.name = "Rainy";
  if(!storm.isRain()) { std::fprintf(stderr,"Myrtana rain must follow the rain setting\n"); return 1; }
  storm.name = "Snowstorm(Nordmar)"; storm.loopSample = "wind_highplaces_01.ogg";
  if(storm.isRain()) { std::fprintf(stderr,"Nordmar snow must stay independent of rain\n"); return 1; }
  storm.name = "Sandstormy(Varant)"; storm.loopSample = "wind_varant_01.ogg";
  if(storm.isRain()) { std::fprintf(stderr,"Varant wind must stay independent of rain\n"); return 1; }

  if(!fleePointsCheck()) return 1;
  if(!npcWallCheck()) {
    std::fprintf(stderr,"NPC wall clearance, doorway or overlap recovery failed\n");
    return 1;
    }
  g3::ItemTemplate arrow, bolt;
  if(!g3::isAmmoTemplatePath("_weapons_bows_world_arrow.tple") ||
     !g3::isAmmoTemplatePath("_weapons_crossbows_world_bolt_sharp.tple") ||
     !g3::loadItemTemplate(ammoTemplate(4),"_Weapons_Bows_World_Arrow.tple",arrow) ||
     !g3::loadItemTemplate(ammoTemplate(7),"_Weapons_Crossbows_World_Bolt_Sharp.tple",bolt) ||
     arrow.name!="Arrow" || arrow.useType!=4 || arrow.mesh!="ammunition.xcmsh" ||
     bolt.name!="Bolt_Sharp" || bolt.useType!=7 ||
     g3::itemTemplateName("_Weapons_Bows_World_It_Bow_Hunting.tple",5)!="It_Bow_Hunting") {
    std::fprintf(stderr,"the ammo templates were not recognized with their script item names\n");
    return 1;
    }
  if(!movement::routineSpotOverlaps(15,0,12,76) || movement::routineSpotOverlaps(15,300,12,76) ||
     movement::routineSpotOverlaps(120,0,0,76)) {
    std::fprintf(stderr,"a shared routine destination must account for the floor and body clearance\n");
    return 1;
    }

  // (Fix 1752) the slave at the fire of Ardea sat 60 cm from Gorn; the points of the fire lie 186 cm and more apart
  if(!movement::seatTaken(60,3,0) || movement::seatTaken(186,0,0) || movement::seatTaken(60,250,0)) {
    std::fprintf(stderr,"a seat of another must be taken, the next point of the same fire must not\n");
    return 1;
    }
  {
    // (Fix 1754) a village 40 x 40 m in a palisade, a gate in the west wall (z 1000-1400) and one in the east wall (z 2600-3000),
    // a heap of hay (steps up to 120 cm) at the south wall below the straight line to the west, the flee points 10 m outside
    using P = movement::ExitField::Point;
    struct Seg { float x0,z0,x1,z1; };
    bool eastShut = false;
    const float lo = 1500.f, hi = 5500.f;
    auto walls = [&]() {
      std::vector<Seg> w = {{lo,lo,hi,lo},{lo,hi,hi,hi},{lo,lo,lo,lo+1000},{lo,lo+1400,lo,hi},{hi,lo,hi,lo+2600},{hi,lo+3000,hi,hi},
                            {lo+800,lo+300,lo+800,lo+3000}};          // and a long house wall inside
      if(eastShut) w.push_back({hi,lo+2600,hi,lo+3000});
      return w;
      };
    auto segDist = [](const P& p, const Seg& s) {
      const float ex = s.x1-s.x0, ez = s.z1-s.z0;
      const float t = std::clamp(((p.x-s.x0)*ex+(p.z-s.z0)*ez)/(ex*ex+ez*ez),0.f,1.f);
      return std::hypot(p.x-s.x0-ex*t,p.z-s.z0-ez*t);
      };
    movement::ExitField::Ground g;
    g.floor = [&](float x, float z, float top, float& y) {
      const float d = std::hypot(x-3500.f,z-5300.f);                  // the heap: 120 cm high, 35 cm up in each 50 cm
      const float h = std::clamp((250.f-d)*0.7f,0.f,120.f);
      if(h>top) return false;
      y = h;
      return true;
      };
    g.free = [&](const P& a, const P& b) {
      for(const auto& w:walls())
        for(int k=0; k<=4; ++k)
          if(segDist({a.x+(b.x-a.x)*float(k)/4.f,0,a.z+(b.z-a.z)*float(k)/4.f},w)<62.f) return false;
      return true;
      };
    const std::array<P,2> gates = {P{500.f,0.f,lo+1200.f},P{6500.f,0.f,lo+2800.f}};
    for(int shut=0; shut<2; ++shut) {
      eastShut = shut==1;
      movement::ExitField f;
      f.build(g,0.f,0.f,140,140,gates);
      // an orc by the south wall, one on the heap, one behind the house wall
      for(const P from:{P{3500.f,0.f,4900.f},P{3500.f,120.f,5300.f},P{1900.f,0.f,2500.f}}) {
        for(int k=0; k<2; ++k) {
          const auto way = f.way(k,from);
          const float length = f.length(k,from);
          if(eastShut && k==1) {
            // the gate shut: none of the village has a way there (but round through the west one, far longer)
            if(length>=0.f && length<5000.f) { std::fprintf(stderr,"exits: a way of %.0f cm through a shut gate\n",length); return 1; }
            continue;
            }
          if(length<0.f || way.empty() || std::hypot(way.back().x-gates[size_t(k)].x,way.back().z-gates[size_t(k)].z)>1.f) {
            std::fprintf(stderr,"exits: no way to the gate %d from %.0f,%.0f\n",k,from.x,from.z);
            return 1;
            }
          // walked in steps of 10 cm it never goes through a wall
          P at = from;
          for(const auto& to:way) {
            const int n = std::max(1,int(std::hypot(to.x-at.x,to.z-at.z)/10.f));
            for(int s=0; s<=n; ++s)
              for(const auto& w:walls())
                if(segDist({at.x+(to.x-at.x)*float(s)/float(n),0,at.z+(to.z-at.z)*float(s)/float(n)},w)<30.f) {
                  std::fprintf(stderr,"exits: the way to the gate %d from %.0f,%.0f goes through a wall\n",k,from.x,from.z);
                  return 1;
                  }
            at = to;
            }
          }
        }
      }
  }

  static_assert(g3::Influence::kMax>=17, "actor skinning must keep all 17 bone influences");
  g3::Influence influence;
  for(int k=0;k<g3::Influence::kMax;++k) {
    influence.bone[k] = uint16_t(k);
    influence.weight[k] = k==16 ? 1.f : 0.f;
    }
  g3::Vertex bind{}; bind.pos[0]=10.f; bind.pos[1]=20.f; bind.pos[2]=30.f;
  std::vector<g3::Affine> matrices(g3::Influence::kMax);
  matrices[16].t[0]=7.f;
  matrices[16].t[1]=-2.f;
  matrices[16].t[2]=3.f;
  std::vector<g3::Vertex> skin;
  g3::skin({bind},{influence},matrices,skin);
  if(skin.size()!=1 || skin[0].pos[0]!=17.f || skin[0].pos[1]!=18.f || skin[0].pos[2]!=33.f) {
    std::fprintf(stderr,"the seventeenth bone influence was not applied to actor skinning\n");
    return 1;
    }
  const auto player = g3::loadNpcEntities(hero(),false);
  if(player.size()!=1 || player[0].name!="PC_Hero" ||
     player[0].inventory!=std::vector<std::pair<std::string,int>>{{"0102030405060708090a0b0c0d0e0f10",4}} ||
     player[0].slots.size()!=1 || player[0].slots[0].slot!=16 || player[0].slots[0].guid!="2122232425262728292a2b2c2d2e2f30" ||
     !player[0].hasTreasure || player[0].treasure!=std::vector<std::string>{"TS_Plunder_Orc_Boss"}) {
    std::fprintf(stderr,"hero starting inventory was not preserved (%zu in the bag, %zu worn, %zu sets)\n",player[0].inventory.size(),
                 player[0].slots.size(),player[0].treasure.size());
    return 1;
    }
  const auto npcs = g3::loadNpcEntities(creature(1));
  if(npcs.size()!=1 || npcs[0].kind!="orc" || npcs[0].task!="ZS_Guard" ||
     npcs[0].routines!=std::vector<std::string>{"Start","Town"} ||
     npcs[0].points[0]!=std::vector<std::string>{"01010101010101010101010101010101",
                                                "02020202020202020202020202020202"} ||
     npcs[0].guardStatus!=2 || npcs[0].npcType!=1) {
    std::fprintf(stderr,"creature lost NPC routine or guard properties\n");
    return 1;
    }
  const auto& npc = npcs[0];
  if(npc.alignment!=0 || npc.species!=5 || npc.aiMode!=0 || !npc.partyLeader ||
     !npc.partyLeader->empty() || npc.partyWaiting!=false || npc.state!="ZS_SwitchTask" ||
     npc.enclave!="01000000000000000000000000000000") {
    std::fprintf(stderr,"creature lost NPC, routine, or party properties\n");
    return 1;
    }
  const auto leader = g3::loadNpcEntities(creature(2));
  if(leader.size()!=1 || leader[0].partyLeader!="02000000000000000000000000000000") {
    std::fprintf(stderr,"party leader GUID was not preserved\n");
    return 1;
    }
  const auto absent = g3::loadNpcEntities(creature(0));
  if(absent.size()!=1 || absent[0].alignment || absent[0].partyLeader ||
     absent[0].partyWaiting || absent[0].state) {
    std::fprintf(stderr,"missing properties must remain distinct from zero or empty values\n");
    return 1;
    }
  const auto stand = g3::loadSectorObjects(interaction(true,7,true));
  const auto empty = g3::loadSectorObjects(interaction(true,0,false));
  const auto missing = g3::loadSectorObjects(interaction(false,0,false));
  if(stand.size()!=1 || stand[0].useType!=64 || stand[0].useFunc!="BS_Smith" || !stand[0].usedByPlayer ||
     empty.size()!=1 || empty[0].useFunc!=std::string() || empty[0].usedByPlayer ||
     missing.size()!=1 || missing[0].useFunc) {
    std::fprintf(stderr,"interaction properties or absent/empty distinction were lost\n");
    return 1;
    }
  // Fix 1676: the flags of the entity (the blue sheets on the beaches: meshes of the special depth pass drawn on the screen)
  const auto seen  = g3::loadSectorObjects(interaction(false,0,false,false,3));
  const auto depth = g3::loadSectorObjects(interaction(false,0,false,false,7));
  const auto off   = g3::loadSectorObjects(interaction(false,0,false,false,1));
  if(seen.size()!=1 || seen[0].depthPass || seen[0].renderOff || seen[0].disabled || depth.size()!=1 || !depth[0].depthPass ||
     off.size()!=1 || !off[0].renderOff || off[0].disabled || off[0].depthPass || stand[0].depthPass || stand[0].renderOff) {
    std::fprintf(stderr,"the flags of eCEntity were not read\n");
    return 1;
    }
  const auto water = g3::loadSectorObjects(waterZone());
  if(water.size()!=1 || water[0].mesh!="G3_Object_Oceanmesh_01.xcmsh" || !water[0].waterZone ||
     water[0].waterRadiusOffset[0]!=3.f || water[0].waterRadiusOffset[1]!=4.f ||
     water[0].waterRadiusOffset[2]!=5.f || water[0].waterSquareRadius!=2500.f) {
    std::fprintf(stderr,"gCWaterZone_PS properties were not preserved\n");
    return 1;
    }
  const std::string expectedAnchor = "0102030405060708090a0b0c0d0e0f10";
  const auto anchoredUsable = g3::findUsables(interaction(false,0,false,true),{64});
  const auto anchoredRoutine = g3::findEntities(anchoredEntity(),{"0102030405060708090a0b0c0d0e0f10"});
  if(anchoredUsable.size()!=1 || anchoredUsable[0].anchorPoint!=expectedAnchor ||
     anchoredRoutine.size()!=1 || !anchoredRoutine[0].second.own ||
     anchoredRoutine[0].second.anchorPoint!=expectedAnchor) {
    std::fprintf(stderr,"routine or interaction AnchorPoint GUID was not preserved\n");
    return 1;
    }
  // Fix 1784: a place of the day is the entity with that ID, not another one that only names it in a property
  {
    const auto own  = g3::findOwnEntities(anchoredEntity(),{expectedAnchor,std::string(32,'0')});
    const auto refs = g3::findEntities(interaction(false,0,false,true),{expectedAnchor});
    const auto none = g3::findOwnEntities(interaction(false,0,false,true),{expectedAnchor});
    if(own.size()!=1 || own[0].second.name!=anchoredRoutine[0].second.name || own[0].second.anchorPoint!=expectedAnchor ||
       own[0].second.m[12]!=1000.f || refs.size()!=1 || refs[0].second.own || !none.empty()) {
      std::fprintf(stderr,"an entity was found by a reference to another one (Fix 1784)\n");
      return 1;
      }
  }
  // Fix 1658, 1659: the ground that takes a footprint, by the names of the game's materials
  for(auto& [m,kind]:std::initializer_list<std::pair<const char*,int>>{
        {"g3_nature_dunes_plainsand_02_d.xshmat",1},{"g3_nature_dunes_wavesand_01_a.xshmat",1},{"g3_desert_plainsand_to_wetsand_01_a.xshmat",1},
        {"g3_nature_trans_wetsand_2_myrtanashore_a.xshmat",1},
        {"g3_nature_ground_snow_01_b.xshmat",2},{"g3_nature_forest_snowground_01_a.xshmat",2},{"g3_nature_snow_path_01_a.xshmat",2},
        {"g3_nature_trans_grass_snow_01_a.xshmat",0},{"g3_object_stone_snow_05.xshmat",0},
        {"g3_nature_ground_grass_01_a.xshmat",0},{"g3_architecture_sandwall_01_a.xshmat",0},{"g3_architecture_sandstone_05_a.xshmat",0},
        {"g3_desert_plainsand_to_rock_01_a.xshmat",0},{"g3_desert_plainsand_to_path_01_a.xshmat",0},
        {"g3_myrtana_dungeon_stone_02_f_2_plainsand_02_a.xshmat",0},{"",0}})
    if(g3::rules::printGround(m)!=kind) { std::fprintf(stderr,"%s: ground %d, not %d\n",m,g3::rules::printGround(m),kind); return 1; }
  // Fix 1837: the sand of the desert by its pictures, and under a foot where it goes over into something else
  {
    using namespace g3::rules;
    if(sandPicture("g3_nature_dunes_plainsand_01_diffuse_01")!=1.f || sandPicture("g3_nature_dunes_wavesand_01_diffuse_01")!=0.5f ||
       sandPicture("g3_nature_dunes_plainsand_02_diffuse_03")!=0.5f || sandPicture("g3_nature_wall_stone_07_diffuse_04")!=0.f ||
       sandPicture("g3_architecture_sandstone_05_diffuse_01")!=0.f || sandPicture("g3_nature_ground_snow_01_diffuse_01")!=0.f ||
       !sandUnderFoot(1.f,0.f,0.1f) || sandUnderFoot(1.f,0.f,0.8f) || !sandUnderFoot(1.f,0.5f,1.f) || !sandUnderFoot(1.f,0.5f,0.f) ||
       sandUnderFoot(0.f,0.5f,0.5f) || sandUnderFoot(0.f,0.f,1.f)) {
      std::fprintf(stderr,"the sand of the desert (Fix 1837)\n");
      return 1;
      }
  }
  // Fix 1657: a swimmer comes to his height without passing it, and faster the farther he is from it
  {
    float y = 0;
    for(int i=0; i<120; ++i) {
      const float was = y;
      y = g3::rules::putToGround(y,-155.f,400.f,400.f,1.f/60.f);
      if(y>was || y<-155.01f) { std::fprintf(stderr,"putToGround went %g -> %g\n",was,y); return 1; }
      }
    if(std::fabs(y+155.f)>1.f) { std::fprintf(stderr,"putToGround stopped at %g\n",y); return 1; }
    }
  // Fix 1726-1728: the stairs of Geldern - boards 46 cm deep 40 cm one over the other, 20 cm of gap between them through which the
  // ground shows (400 or 55 cm lower) -, lower ones too; frames of 22 ms, some of 30, one of 85. The camera and the body go
  // evenly, the hero keeps his place on the screen; standing he is on the board. Fix 1725 lost its ramp in the gaps
  for(float rise:{22.f,40.f})
    for(float tread:{40.f,66.f})
      for(float under:{400.f,55.f})
        for(float speed:{96.f,160.f,400.f,-400.f,600.f}) {
          auto floorOf = [&](float x, float top, float& y) {
            if(x<0) { y = 0; return y<=top; }
            const float k = std::floor(x/tread), board = (k+1)*rise;
            y = x-k*tread>tread-20.f ? board-under : board;
            if(y>top) y = board-under-300.f;
            return true;
            };
          float x = speed<0 ? 1500.f : -150.f, feet = 0;
          if(speed<0) floorOf(x,1e9f,feet);
          walkview::Height    h;
          walkview::FrameTime time;
          h.snap(feet);
          float last = h.cam(), rate = 0, rel = 0, jolt = 0, swing = 0, off = 0, total = 0;
          for(int i=0; i<220; ++i) {
            const float raw = i%61==40 ? 0.085f : i%17==5 ? 0.030f : 0.022f, dt = time.step(raw);
            const bool  walks = i<160;
            const float way = walks ? speed*dt : 0.f, was = feet, ahead = speed>0 ? 1.f : -1.f;
            x += way;
            const auto g = walkview::stairGround(feet,[&](float a, float top, float& y) { return floorOf(x+ahead*a,top,y); });
            float y = 0;
            floorOf(x,feet+65.f,y);
            if(g.holds && y<feet-20.f && g.stand>y+15.f && g.stand<=feet+1.f) y = g.stand;
            if(y>=feet-65.f) feet = y;
            h.step(g.line,false,std::fabs(way),feet-was,feet,walks,dt);
            const float cam = h.cam(), r = (cam-last)/dt;
            if(i>40 && walks) {
              jolt  = std::max(jolt,std::fabs(r-rate)*0.022f);
              swing = std::max(swing,std::fabs((h.body()-cam)-rel));
              off   = std::max(off,std::fabs(h.body()-feet));
              total += cam-last;
              }
            last = cam; rate = r; rel = h.body()-cam;
            }
          if(jolt>1.f || swing>0.05f || off>rise*1.1f || std::fabs(h.body()-feet)>0.1f || std::fabs(total)<std::fabs(speed)*rise/tread*2.f) {
            std::fprintf(stderr,"stairs %g/%g, the ground %g under, %g cm/s: the camera's rise changes by %g cm a frame, hero on the screen %g, feet off %g, standing %g, %g cm in all\n",
                         double(rise),double(tread),double(under),double(speed),double(jolt),double(swing),double(off),double(h.body()-feet),double(total));
            return 1;
            }
          }
  {
    // the edge of a platform, a wall: no slope of it, he stays at his height; a plain slope is itself
    const auto e = walkview::stairGround(0.f,[](float along, float, float& y) { y = along>10.f ? -120.f : along<-20.f ? 300.f : 0.f; return true; });
    const auto s = walkview::stairGround(0.f,[](float along, float, float& y) { y = along*0.5f; return true; });
    if(std::fabs(e.line)>0.01f || std::fabs(e.stand)>0.01f || std::fabs(s.line)>0.01f) {
      std::fprintf(stderr,"stairGround: %g at an edge, %g off a slope\n",double(e.line),double(s.line));
      return 1;
      }
    // Fix 1736: off the end of a platform 3 m high, and a gap of 60 cm in it: nothing holds him; a gap of 20 cm does
    for(float x:{20.f,40.f,90.f,150.f,1000.f}) {
      const auto off = walkview::stairGround(300.f,[x](float along, float top, float& y) { y = x+along<0.f ? 300.f : 0.f; return y<=top; });
      const auto wide = walkview::stairGround(300.f,[](float along, float top, float& y) { y = std::fabs(along)>30.f ? 300.f : 0.f; return y<=top; });
      const auto slit = walkview::stairGround(300.f,[](float along, float top, float& y) { y = std::fabs(along)>10.f ? 300.f : 0.f; return y<=top; });
      if(off.holds || wide.holds || !slit.holds || std::fabs(slit.stand-300.f)>0.1f) {
        std::fprintf(stderr,"stairGround: %g cm past the edge of a platform held %d, a gap of 60 cm %d, of 20 cm %d\n",double(x),off.holds,wide.holds,slit.holds);
        return 1;
        }
      }
    // he jumps down 60 cm: body and camera do not jump
    walkview::Height h; h.snap(60.f);
    float last = 60.f, most = 0;
    for(int i=0; i<90; ++i) {
      h.step(i<10 ? 60.f : 0.f,false,9.f,i==10 ? -60.f : 0.f,i<10 ? 60.f : 0.f,true,0.022f);
      most = std::max(most,std::fabs(h.cam()-last)); last = h.cam();
      }
    if(most>6.f || std::fabs(last)>0.5f) { std::fprintf(stderr,"a step of 60 cm: the camera %g cm in a frame, ends at %g\n",double(most),double(last)); return 1; }
  }
  {
    // he falls 200 cm and lands: the camera does not stop at once, goes at most 25 cm past him and comes back
    walkview::Height h; h.snap(200.f);
    float y = 200.f, v = 0, last = 200.f, rate = 0, jolt = 0, past = 0;
    for(int i=0; i<150; ++i) {
      const float was = y;
      bool air = i>10 && y>0.f;
      if(air) { v -= 2000.f*0.022f; y = std::max(0.f,y+v*0.022f); air = y>0.f; }
      h.step(y,air,3.f,y-was,y,true,0.022f);
      const float r = h.cam()-last;
      jolt = std::max(jolt,std::fabs(r-rate)); past = std::min(past,h.cam()); rate = r; last = h.cam();
      }
    if(jolt>10.f || past<-25.f || std::fabs(last)>0.5f) {
      std::fprintf(stderr,"landing: the camera's fall changes by %g cm a frame, %g cm past him, ends at %g\n",double(jolt),double(-past),double(last));
      return 1;
      }
  }
  {
    // Fix 1737: along a wall at 10 degrees into it, 35 cm between it and his middle; in a corner; in a passage 50 cm wide its middle
    struct V { float x=0, y=0, z=0; V operator+(const V& o) const { return {x+o.x,y+o.y,z+o.z}; } V operator-(const V& o) const { return {x-o.x,y-o.y,z-o.z}; }
               V operator*(float k) const { return {x*k,y*k,z*k}; } };
    std::vector<V> tris;
    auto wall = [&](const V& a, const V& b) { for(const V& v:{a,b,V{b.x,300,b.z},a,V{b.x,300,b.z},V{a.x,300,a.z}}) tris.push_back(v); };
    auto each = [&](auto&& f) { for(size_t i=0; i+2<tris.size(); i+=3) f(tris[i],tris[i+1],tris[i+2]); };
    auto out = [&](const V& p) { return p+movement::outOfWalls(p,75.f,165.f,35.f,each); };
    wall({0,0,-500},{0,0,500});
    tris.push_back({-300,0,-300}); tris.push_back({300,0,-300}); tris.push_back({0,0,300});      // the floor is no wall
    const V a = out({-6,0,10}), far = out({-60,0,10}), high = V{-6,-400,10}+movement::outOfWalls(V{-6,-400,10},-325.f,-235.f,35.f,each);
    wall({-300,0,100},{300,0,100});
    const V c = out({-10,0,85});
    wall({-50,0,-500},{-50,0,0});
    const V mid = out({-8,0,-200});
    if(std::fabs(a.x+35.f)>0.3f || std::fabs(a.z-10.f)>0.01f || far.x!=-60.f || high.x!=-6.f || c.x>-34.5f || c.z>65.5f || std::fabs(mid.x+25.f)>3.f) {
      std::fprintf(stderr,"outOfWalls: wall %g %g, far %g, under it %g, corner %g %g, passage %g\n",double(a.x),double(a.z),double(far.x),double(high.x),double(c.x),double(c.z),double(mid.x));
      return 1;
      }
  }
  {
    // Fix 1763: the hero of the player in the cave of Reddock: slide and fall take turns, he hops in place - led back after 1.5 s;
    // one who walks, falls for real, or is moved by a blow is not
    using V = combat::Vec3;
    const float dt = 1.f/60.f;
    wayback::Caught<V> stuck, walks, falls, hit;
    float after = -1.f;
    bool  wrong = false;
    for(int i=0; i<300; ++i) {
      const float t = float(i)*dt;
      if(stuck.step(V{68113,1076+(i%40)*2.f,-11917},true,i%40<30,dt) && after<0.f) after = t;
      wrong |= walks.step(V{t*300.f,0,0},true,true,dt) || falls.step(V{0,-t*500.f,0},true,true,dt) || hit.step(V{0,0,0},true,false,dt);
      }
    // the newest good place near; caught there again at once: one farther back
    wayback::Places<V> places;
    for(int i=0; i<40; ++i) if(const V p{i*60.f,0,0}; places.wants(p)) places.add(p);
    V to{}, again{}, none{};
    const size_t kept = places.at.size();
    const bool a1 = places.find(V{2400,0,0},600.f,to);
    places.led(to);
    places.since += 5.f;
    const bool a2 = places.find(V{2400,0,0},600.f,again), a3 = places.find(V{9000,0,0},600.f,none);
    if(wrong || after<1.5f || after>2.6f || kept<15 || !a1 || !a2 || a3 || to.x<2200.f || again.x>to.x-299.f) {
      std::fprintf(stderr,"wayback: after %g s, wrongly %d, places %zu, to %g then %g\n",double(after),int(wrong),kept,double(to.x),double(again.x));
      return 1;
      }
    // Fix 1761: a blow along a wall with the whole body: the middle stays as far from it as it was, deeper never
    movement::WallHit<V> h;
    const V tri[6] = {{0,0,-300},{0,300,-300},{0,300,300},{0,0,-300},{0,300,300},{0,0,300}};
    V p{20,0,0};
    for(int i=0; i<60; ++i) {
      V step{-4,0,1};
      h = {};
      for(int k=0; k<6; k+=3) movement::sweepWallTriangle(p,step,33.f,65.f,165.f,tri[k],tri[k+1],tri[k+2],h);
      if(h.blocked) step = step-h.normal*(step.x*h.normal.x+step.z*h.normal.z);
      p = p+step;
      }
    if(p.x<19.9f || p.z<50.f) { std::fprintf(stderr,"a blow along the wall: %g %g\n",double(p.x),double(p.z)); return 1; }
  }
  {
    // Fix 1733: the look through the names gives what a look at each of them gives
    std::vector<std::string> all;
    for(int i=0; i<400; ++i) all.push_back("eff_step_human_"+std::string(i%3 ? "run" : "sprint")+(i%2 ? "_left_" : "_right_")+"stone_"+std::to_string(i)+(i%5 ? ".wav" : ".ogg"));
    all.push_back("a"); all.push_back("stone_1"); all.push_back("zz_stone_12_stone_12");
    std::sort(all.begin(),all.end());
    std::string names = "\n";
    for(auto& s:all) names += s+"\n";
    for(const char* c:{"stone_1","right_stone_12",".ogg","a","eff_step_human_run","zz_stone_12_stone_12","nothing","g","stone_12"}) {
      std::vector<std::string> want, got;
      for(auto& s:all) if(s.find(c)!=std::string::npos) want.push_back(s);
      g3::findInNames(names,c,got);
      if(want!=got) { std::fprintf(stderr,"findInNames %s: %zu names, %zu expected\n",c,got.size(),want.size()); return 1; }
      }
  }
  {
    // Fix 1726: a frame held for 85 ms is not a jump, a slower game goes on at its own time
    walkview::FrameTime t;
    float most = 0, sum = 0;
    for(int i=0; i<200; ++i) { const float d = t.step(i==100 ? 0.085f : 0.022f); if(i>10) most = std::max(most,d); }
    for(int i=0; i<200; ++i) { const float d = t.step(0.050f); if(i>=100) sum += d; }
    if(most>0.026f || std::fabs(sum-5.f)>0.05f) { std::fprintf(stderr,"frame time: %g s at most, 100 frames of 50 ms are %g s\n",double(most),double(sum)); return 1; }
  }
  {
    // Fix 1778: the sill of a door over stairs with open treads: his feet are on the sill in one frame, 64 cm down on the ground
    // under the treads in the next, the ramp in between: he is drawn on the ramp, no blink down and back. A bed 90 cm up: at once
    walkview::Height h; h.snap(0.f);
    float most = 0, last = 0;
    for(int i=0; i<60; ++i) {
      const float feet = i%2 ? -64.f : 0.f, line = -0.5f*float(i);
      h.step(line,false,4.f,i>0 ? (i%2 ? -64.f : 64.f) : 0.f,feet,true,0.02f);
      const float y = walkview::drawnHeight(h.body(),feet,feet);
      if(i>0) most = std::max(most,std::fabs(y-last));
      last = y;
      }
    if(most>6.f) { std::fprintf(stderr,"on the stairs he blinks by %g cm in a frame\n",double(most)); return 1; }
    if(walkview::drawnHeight(last,90.f,0.f)!=90.f) { std::fprintf(stderr,"put into a bed he stays at the old height\n"); return 1; }
  }
  {
    // Fix 1729: steps that take the room behind him every 0.16 s: the distance does not pump; a wall takes it in at once
    walkview::Distance d;
    float most = 0, last = d.step(330.f,330.f,0.022f);
    for(int i=0; i<300; ++i) {
      const float c = d.step(i%7==3 ? 290.f : 330.f,330.f,0.022f);
      if(i>60) most = std::max(most,std::fabs(c-last));
      last = c;
      }
    if(most>0.5f) { std::fprintf(stderr,"camera distance pumps by %g cm a frame\n",double(most)); return 1; }
    // (Fix 1732: before, in one frame - a cut of 2.1 m) before the wall within 0.2 s, no frame over 80 cm
    most = 0;
    for(int i=0; i<9; ++i) { const float c = d.step(120.f,120.f,0.022f); most = std::max(most,std::fabs(c-last)); last = c; }
    if(last>130.f || most>80.f) { std::fprintf(stderr,"a wall behind him: the camera at %g cm after 0.2 s, %g cm in a frame\n",double(last),double(most)); return 1; }
    for(int i=0; i<200; ++i) last = d.step(330.f,330.f,0.022f);
    if(last<320.f) { std::fprintf(stderr,"camera stays at %g cm\n",double(last)); return 1; }
    // a post 10 cm wide 150 cm behind him is let by, a wall there and a post right before a wall are not
    using combat::Vec3;
    auto plane = [](const Vec3& o, const Vec3& v, float z, float halfX, float len, float& t) {
      if(std::fabs(v.z)<1e-5f) return false;
      const float k = (z-o.z)/v.z, x = o.x+v.x*k;
      if(k<0.f || k>len || std::fabs(x)>halfX || k>=t) return false;
      t = k; return true;
      };
    auto past = [&](float wallZ, float postZ) {
      return walkview::pastNarrow({0,165,0},{0,0,1},{1,0,0},{0,1,0},330.f,std::min(wallZ,postZ)-10.f,[&](const Vec3& o, const Vec3& v, float len, float& t) {
        t = 1e9f;
        const bool a = plane(o,v,postZ,5.f,len,t), b = plane(o,v,wallZ,1e6f,len,t);
        return a || b;
        });
      };
    if(past(1e6f,150.f)<329.f || past(150.f,1e6f)>141.f || past(170.f,150.f)>141.f || past(280.f,150.f)<220.f || past(280.f,150.f)>270.f) {
      std::fprintf(stderr,"a post %g, a wall %g, a post before a wall %g, a wall far behind a post %g\n",double(past(1e6f,150.f)),double(past(150.f,1e6f)),
                   double(past(170.f,150.f)),double(past(280.f,150.f)));
      return 1;
      }
  }
  // Fix 1640: a blow at a wall without a material crashed the game (a null name); None and the gaps are "earth"
  for(int m=-1; m<=32; ++m) {
    const char* name = g3::rules::shapeMaterialName(m);
    const bool earth = m<1 || m==5 || (m>=16 && m<=18) || m>21;
    if(name==nullptr || (std::string(name)=="earth")!=earth) {
      std::fprintf(stderr,"shape material %d has a wrong name: %s\n",m,name ? name : "(null)");
      return 1;
      }
    }
  // Fix 1757: the hero moved Diego off his place at the fire - one that stands cannot be pushed (CanBePushedWhileIdle 0), not
  // even while a shove has given him a speed; one on his way can; in a fight as before
  if(movement::pushShare(false,false,0.f)!=0.f || movement::pushShare(false,false,120.f)!=0.f || movement::pushShare(false,true,0.f)!=1.f ||
     movement::pushShare(true,false,0.f)!=0.2f || movement::pushShare(true,false,100.f)!=1.f) {
    std::fprintf(stderr,"pushShare: who can be pushed is wrong\n");
    return 1;
    }
  {
    // (Fix 1666) the shapes of a template: eCCollisionShape::Read - the block, u16 FileVersion, the capsule
    const std::vector<std::string> strings = {"ShapeType","bTPropertyContainer<enum eECollisionShapeType>","Group","bTPropertyContainer<enum eEShapeGroup>"};
    auto en = [](uint32_t v) { std::vector<uint8_t> o; append(o,uint16_t(1)); append(o,v); return o; };
    std::vector<uint8_t> d(14);
    std::memcpy(d.data(),"GENOMFLE",8);
    auto shape = [&](uint32_t type, uint32_t group, const std::vector<float>& v) {
      append(d,uint16_t(0x1e)); append(d,uint32_t(2));
      property(d,0,1,en(type)); property(d,2,3,en(group));
      append(d,uint16_t(74));
      for(float f:v) append(d,f);
      };
    shape(4,7,{200,140, 1,0,0, 0,0,-1, 0,1,0, 0,60,10});
    shape(4,6,{100,40,  1,0,0, 0,0,-1, 0,1,0, 0,60,10});
    shape(3,6,{0,50,0, 30,50,80, 1,0,0, 0,1,0, 0,0,1});
    shape(4,6,{100,40,  1,0,0, 0,0.5f,-1, 0,1,0, 0,60,10});       // no rotation: left out
    const uint32_t table = uint32_t(d.size());
    std::memcpy(d.data()+10,&table,4);
    append(d,uint32_t(0xDEADBEEF)); append(d,uint8_t(1)); append(d,uint32_t(strings.size()));
    for(auto& t:strings) { append(d,uint16_t(t.size())); d.insert(d.end(),t.begin(),t.end()); }
    std::string why;
    const auto sh = g3::templateShapes(d,&why);
    if(sh.size()!=3 || sh[1].group!=6 || sh[1].type!=4 || sh[1].length!=100.f || sh[1].radius!=40.f || sh[1].axis[2]!=-1.f ||
       sh[1].centre[2]!=10.f || sh[2].half[2]!=80.f || sh[2].centre[1]!=50.f || why.find("1 of 4")!=0) {
      std::fprintf(stderr,"template shapes: %zu read (%s)\n",sh.size(),why.c_str());
      return 1;
      }
  }
  {
    // (Fix 1779) the recording of a line: FormatSampleName takes INFO_ out, an id without it is a key as it is
    if(g3::rules::voiceKey("INFO_SKALVERAM350")!="skalveram350" || g3::rules::voiceKey("SKALVERAM351")!="skalveram351") {
      std::fprintf(stderr,"the key of a recording\n");
      return 1;
      }
  }
  {
    // (Fix 1780) a navigation file: a zone is told by its gCNavZone_PS, not by its name; the heights as GetZone takes them.
    // The two floors of a house: the upper 3940..3946, the lower 3557..3583 (the numbers of Uruk's house)
    const std::vector<std::string> strings = {"Nav_Zone","Point","bTValArray<class bCVector>","Radius","float","TopToleranz","BottomToleranz",
                                              "LinkInnerArea","bool","LinkInnerTopArea","LinkInnerBottomArea","Stone"};
    std::vector<uint8_t> d(14);
    std::memcpy(d.data(),"GENOMFLE",8);
    auto fl = [](float v) { std::vector<uint8_t> o; append(o,v); return o; };
    auto entity = [&](uint16_t name, float lo, float hi, float radius, bool zone, uint8_t below) {
      append(d,name);
      for(int k=0; k<2; ++k)
        for(int i=0; i<16; ++i) append(d,i%5==0 ? 1.f : 0.f);
      std::vector<uint8_t> pts = {1};
      append(pts,uint32_t(4));
      for(float v:{0.f,lo,0.f, 1000.f,hi,0.f, 1000.f,lo,1000.f, 0.f,hi,1000.f}) append(pts,v);
      append(d,uint16_t(0x1e)); append(d,uint32_t(zone ? 7 : 1));
      property(d,1,2,pts);
      if(!zone) return;
      property(d,3,4,fl(radius)); property(d,5,4,fl(150)); property(d,6,4,fl(100));
      property(d,7,8,{0}); property(d,9,8,{0}); property(d,10,8,{below});
      };
    entity(0,3940,3946,814,true,0);
    entity(0,3557,3583,798,true,0);
    entity(11,0,10,1,false,0);
    entity(0,5000,5000,500,true,1);
    const uint32_t table = uint32_t(d.size());
    std::memcpy(d.data()+10,&table,4);
    append(d,uint32_t(0xDEADBEEF)); append(d,uint8_t(1)); append(d,uint32_t(strings.size()));
    for(auto& t:strings) { append(d,uint16_t(t.size())); d.insert(d.end(),t.begin(),t.end()); }
    const auto zones = g3::loadNavigation(d);
    if(zones.size()!=3 || zones[1].radius!=798.f || zones[1].topTol!=150.f || !zones[2].linkBottom || zones[0].linkBottom) {
      std::fprintf(stderr,"navigation zones: %zu read\n",zones.size());
      return 1;
      }
    auto at = [&](float y, size_t n) {
      g3::rules::ZonePick pick;
      for(size_t i=0; i<n; ++i)
        if(const auto b = g3::rules::zoneBand(zones[i]); pick.takes(b,y)) pick.take(long(i),b,y);
      return pick.best;
      };
    // the floor of the house is the lower zone, the one above the upper; between and above them none; the zone linked downward
    // (LinkInnerBottomArea) takes the points under it before the others
    if(at(3557,2)!=1 || at(3943,2)!=0 || at(3780,2)!=-1 || at(4200,2)!=-1 || at(3557,3)!=2 || at(5300,3)!=-1) {
      std::fprintf(stderr,"the heights of the zones\n");
      return 1;
      }
  }
  return 0;
  }
