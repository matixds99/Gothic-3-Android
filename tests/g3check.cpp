// Command line check of the readers of the game formats (desktop only).
//   g3check pak  file.pak      list the archive
//   g3check mesh file.xcmsh    submeshes, vertices, triangles
//   g3check mat  file.xshmat   diffuse texture and alpha cutoff
//   g3check img  file.ximg     size, format, mip levels
//   g3check node file.node     placed objects
//   g3check lod  file.xlmsh    meshes of the levels of detail
//   g3check npc  file.lrentdat people: entity name, body, head, hair, beard
//   g3check info file.bin [owner]  dialogues (compiledinfos_*.bin), those of one person with their lines
#include "g3/items.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "g3/assets.h"
#include "g3/mesh.h"
#include "g3/pak.h"
#include "g3/infos.h"

static std::vector<uint8_t> readFile(const char* f) {
  std::ifstream in(f,std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in),{});
  }

int main(int argc, char** argv) {
  if(argc<3) {
    std::printf("usage: g3check pak|mesh|mat|img|node|npc|recipe file...\n");
    return 1;
    }
  std::string mode = argv[1];
  int errors = 0;
  for(int i=2; i<argc; ++i) {
    try {
      if(mode=="pak") {
        g3::Pak pak(argv[i]);
        std::printf("%s: %zu files\n",argv[i],pak.entries().size());
        size_t n = 0;
        for(auto& e:pak.entries()) {
          if(n++<5) {
            auto d = pak.read(e);
            std::printf("  %10zu %s\n",d.size(),e.path.c_str());
            }
          }
        }
      else if(mode=="mesh") {
        auto m = g3::loadMesh(readFile(argv[i]));
        std::printf("%s:",argv[i]);
        for(auto& s:m.subMeshes)
          std::printf(" [%s %zu v %zu t]",s.material.c_str(),s.vertices.size(),s.indices.size()/3);
        if(!m.note.empty()) std::printf(" (%s)",m.note.c_str());
        std::printf("\n");
        }
      else if(mode=="mat") {
        auto m = g3::loadMaterial(readFile(argv[i]));
        std::printf("%s: diffuse=%s diffuse2=%s normal=%s%s cutoff=%.2f uvScale=%.4f\n",argv[i],m.diffuse.c_str(),m.diffuse2.c_str(),
                    m.normal.c_str(),m.normalAmbiguous ? " (ambiguous)" : "",m.alphaCutoff,m.uvScale);
        if(!m.graph.empty()) std::printf("  graph %d layers:%s\n",m.layers,m.graph.c_str());
        if(m.warp.on) {       // (Fix 1704) the magic barrier
          const auto& w = m.warp;
          std::printf("  warp: %s at ( %s ch %d, %s ch %d ), glow %s, lit %d\n",w.picture.c_str(),w.at[0].image.c_str(),w.chan[0],w.at[1].image.c_str(),
                      w.chan[1],w.glow.c_str(),int(m.lit));
          for(auto& t:w.at)
            std::printf("  [%s] m %.3f %.3f %.3f %.3f osc amp %.3f rate %.3f phase %.3f spin %.5f round %.2f %.2f\n",t.image.c_str(),t.m[0],t.m[1],t.m[2],t.m[3],
                        t.oscAmp[0],t.oscRate[0],t.oscPhase[0],t.spin,t.spinAt[0],t.spinAt[1]);
          }
        if(m.water.on) {
          const auto& w = m.water;
          std::printf("  water:%s\n  fresnel %.3f shore %.1f depth %.2f half lives %.3f %.3f %.3f reflection %.2f diffuse %.2f a %.2f specular %.2f power %.2f distortion %d EnableSpecular %d blend %u\n",
                      w.note.c_str(),w.fresnel,w.shoreFading,w.depthScale,w.halfLife[0],w.halfLife[1],w.halfLife[2],w.reflection[0],w.diffuse[0],w.diffuse[3],
                      w.specular[0],w.specularPower,int(w.distortion),int(m.enableSpecular),m.blendMode);
          for(auto& t:w.tex)
            std::printf("  [%s] uv%d m %.3f %.3f %.3f %.3f off %.3f %.3f scroll %.3f %.3f osc amp %.3f %.3f rate %.3f %.3f phase %.3f %.3f factor %.0f %.0f\n",t.image.c_str(),t.uvSet,
                        t.m[0],t.m[1],t.m[2],t.m[3],t.off[0],t.off[1],t.scroll[0],t.scroll[1],t.oscAmp[0],t.oscAmp[1],t.oscRate[0],t.oscRate[1],t.oscPhase[0],t.oscPhase[1],
                        t.oscFactor[0],t.oscFactor[1]);
          }
        }
      else if(mode=="img") {
        g3::Image img;
        bool ok = g3::loadImage(readFile(argv[i]),img);
        std::printf("%s: %s %ux%u %s %u mips, dds %zu bytes\n",argv[i],ok ? "ok" : "FAIL",img.width,img.height,img.fourcc,img.mips,img.dds.size());
        errors += ok ? 0 : 1;
        }
      else if(mode=="lod") {
        auto l = g3::loadLodList(readFile(argv[i]));
        std::printf("%s:",argv[i]);
        for(auto& s:l)
          std::printf(" %s",s.c_str());
        std::printf("\n");
        }
      else if(mode=="info") {
        auto all = g3::loadInfos(readFile(argv[i]));
        std::printf("%s: %zu dialogues\n",argv[i],all.size());
        const std::string who = i+1<argc ? argv[i+1] : "";
        for(auto& in:all) {
          if(in.owner!=who) continue;
          std::printf("  %s type %u cond %u quest %s parent %s permanent %d near [%s] second [%s] folder [%s] knows %zu not %zu\n",in.name.c_str(),in.type,in.cond,
                      in.quest.c_str(),in.parent.c_str(),int(in.permanent),in.nearEntity.c_str(),in.secondNpc.c_str(),in.folder.c_str(),in.knows.size(),in.knowsNot.size());
          for(auto& l:in.lines)
            std::printf("    %s %s %s %s %s %s\n",l.command.c_str(),l.entity1.c_str(),l.entity2.c_str(),l.id1.c_str(),
                        l.id2.c_str(),l.text.c_str());
          }
        break;
        }
      else if(mode=="npc") {
        auto ps = g3::loadNpcEntities(readFile(argv[i]));
        std::printf("%s: %zu people\n",argv[i],ps.size());
        for(auto& e:ps)
          std::printf("  %-28s [%s] %s %s %s %s at %.0f %.0f %.0f\n",e.name.c_str(),e.kind.c_str(),e.body.c_str(),e.head.c_str(),
                      e.hair.c_str(),e.beard.c_str(),e.m[12],e.m[13],e.m[14]);
        }
      else if(mode=="node") {
        auto objs = g3::loadSectorObjects(readFile(argv[i]));
        size_t veg = 0;
        for(auto& o:objs) veg += o.vegetation ? 1 : 0;
        std::printf("%s: %zu objects (%zu vegetation)\n",argv[i],objs.size(),veg);
        for(size_t k=0; k<objs.size() && k<3; ++k)
          std::printf("  %s at %.1f %.1f %.1f\n",objs[k].mesh.c_str(),objs[k].m[12],objs[k].m[13],objs[k].m[14]);
        }
      else if(mode=="recipe") {
        g3::RecipeTemplate r;
        if(!g3::loadRecipeTemplate(readFile(argv[i]),argv[i],r)) {
          std::printf("%s: not a recipe template\n",argv[i]);
          ++errors;
          continue;
          }
        std::printf("%s: %s craft=%d result=%s x%d skill=%s attrib=%s:%d\n",argv[i],r.name.c_str(),r.craft,
                    r.result.c_str(),r.resultAmount,r.reqSkill.c_str(),r.reqAttrib.c_str(),r.reqAttribValue);
        for(const auto& ingredient:r.ingredients)
          if(!ingredient.guid.empty())
            std::printf("  %s x%d\n",ingredient.guid.c_str(),ingredient.amount);
        }
      }
    catch(const std::exception& e) {
      std::printf("%s: ERROR %s\n",argv[i],e.what());
      ++errors;
      }
    }
  return errors==0 ? 0 : 2;
  }
