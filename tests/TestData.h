// Builds .xr files for tests from the format descriptions, independently of the plugin's writer.

#ifndef XR_TESTS_TEST_DATA_H
#define XR_TESTS_TEST_DATA_H

#include <string.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "Common/MyBuffer.h"
#include "Common/MyCom.h"
#include "Common/MyTypes.h"
#include "7zip/Common/StreamObjects.h"

namespace NXrTest {

typedef std::vector<Byte> CBytes;

inline CBytes ToBytes(const CByteBuffer &buffer)
{
  const Byte *data = buffer;
  return CBytes(data, data + buffer.Size());
}

inline CBytes ToBytes(const std::string &s)
{
  return CBytes(s.begin(), s.end());
}

inline std::string ToString(const CBytes &bytes)
{
  return std::string(bytes.begin(), bytes.end());
}

inline void PutU16(CBytes &out, UInt16 v)
{
  out.push_back((Byte)v);
  out.push_back((Byte)(v >> 8));
}

inline void PutU32(CBytes &out, UInt32 v)
{
  for (int i = 0; i < 4; i++)
    out.push_back((Byte)(v >> (8 * i)));
}

inline void PutF32(CBytes &out, float f)
{
  UInt32 bits;
  memcpy(&bits, &f, sizeof(bits));
  PutU32(out, bits);
}

inline void PutStringZ(CBytes &out, const std::string &s)
{
  out.insert(out.end(), s.begin(), s.end());
  out.push_back(0);
}

inline void PutChunk(CBytes &out, UInt32 id, const CBytes &payload)
{
  PutU32(out, id);
  PutU32(out, (UInt32)payload.size());
  out.insert(out.end(), payload.begin(), payload.end());
}

inline CBytes NumberedChunks(const std::vector<CBytes> &records)
{
  CBytes out;
  for (size_t i = 0; i < records.size(); i++)
    PutChunk(out, (UInt32)i, records[i]);
  return out;
}

// --- shaders_xrlc.xr: char name[128], UInt32 flags, float translucency, ambient, lm_density

inline CBytes XrlcRecord(const std::string &name, UInt32 flags, float translucency, float ambient, float density,
    const CBytes &padding = {})
{
  CBytes out(128, 0);
  memcpy(out.data(), name.data(), name.size());
  std::copy(padding.begin(), padding.end(), out.begin() + name.size() + 1);
  PutU32(out, flags);
  PutF32(out, translucency);
  PutF32(out, ambient);
  PutF32(out, density);
  return out;
}

inline CBytes XrlcFile(const std::vector<CBytes> &records)
{
  CBytes out;
  for (const CBytes &r : records)
    out.insert(out.end(), r.begin(), r.end());
  return out;
}

// --- senvironment.xr: chunks 0..n of UInt32 version, name, 12 floats, UInt32 EAX environment

inline CBytes SenvRecord(const std::string &name, float first, UInt32 environment, UInt32 version = 4)
{
  CBytes out;
  PutU32(out, version);
  PutStringZ(out, name);
  for (int i = 0; i < 12; i++)
    PutF32(out, first + (float)i * 0.25f);
  PutU32(out, environment);
  return out;
}

inline CBytes SenvFile(const std::vector<CBytes> &records)
{
  return NumberedChunks(records);
}

// --- lanims.xr: chunk 0 = UInt16 1, chunk 1 = items 0..n, each with chunk 1 (name, fps, frame
// count) and chunk 2 (count, then frame and color pairs)

typedef std::vector<std::pair<UInt32, UInt32> > CKeys;

inline CBytes LanimRecord(const std::string &name, float fps, UInt32 frameCount, const CKeys &keys)
{
  CBytes common;
  PutStringZ(common, name);
  PutF32(common, fps);
  PutU32(common, frameCount);
  CBytes keyData;
  PutU32(keyData, (UInt32)keys.size());
  for (const auto &key : keys)
  {
    PutU32(keyData, key.first);
    PutU32(keyData, key.second);
  }
  CBytes out;
  PutChunk(out, 1, common);
  PutChunk(out, 2, keyData);
  return out;
}

inline CBytes LanimsFile(const std::vector<CBytes> &records, UInt16 version = 1)
{
  CBytes versionData;
  PutU16(versionData, version);
  CBytes out;
  PutChunk(out, 0, versionData);
  PutChunk(out, 1, NumberedChunks(records));
  return out;
}

// --- gamemtl.xr: chunk 0x1000 = UInt16 1, 0x1001 = next material and pair IDs, 0x1002 =
// materials 0..n, 0x1003 = pairs 0..n

struct CTestMaterial
{
  UInt32 Id = 0;
  std::string Name;
  bool HasDesc = true;
  std::string Desc;
  UInt32 Flags = 0;
  float Physics[5] = { 1, 2, 3, 4, 5 };
  float Factors[4] = { 0.5f, 1, 0, 0.25f };
  // shoot_factor_mp (0x1008), flotation (0x1004), injurious (0x1006), density (0x1007)
  bool HasOptional[4] = { true, true, true, true };
  float Optional[4] = { 0.75f, 1, 0, 100 };
};

inline CBytes MaterialRecord(const CTestMaterial &m)
{
  static const UInt32 kOptionalIds[4] = { 0x1008, 0x1004, 0x1006, 0x1007 };
  CBytes main;
  PutU32(main, m.Id);
  PutStringZ(main, m.Name);
  CBytes out;
  PutChunk(out, 0x1000, main);
  if (m.HasDesc)
  {
    CBytes desc;
    PutStringZ(desc, m.Desc);
    PutChunk(out, 0x1005, desc);
  }
  CBytes flags, physics, factors;
  PutU32(flags, m.Flags);
  for (float f : m.Physics)
    PutF32(physics, f);
  for (float f : m.Factors)
    PutF32(factors, f);
  PutChunk(out, 0x1001, flags);
  PutChunk(out, 0x1002, physics);
  PutChunk(out, 0x1003, factors);
  for (int i = 0; i < 4; i++)
  {
    if (!m.HasOptional[i])
      continue;
    CBytes value;
    PutF32(value, m.Optional[i]);
    PutChunk(out, kOptionalIds[i], value);
  }
  return out;
}

inline CTestMaterial TestMaterial(UInt32 id, const std::string &name)
{
  CTestMaterial m;
  m.Id = id;
  m.Name = name;
  return m;
}

struct CTestPair
{
  UInt32 Material0 = 0;
  UInt32 Material1 = 0;
  UInt32 Id = 0;
  UInt32 Parent = 0xFFFFFFFF;
  UInt32 OwnProps = 0xFFFFFFFF;
  std::string Breaking, Step, CollideSounds, CollideParticles, CollideMarks;
};

inline CBytes PairRecord(const CTestPair &p)
{
  CBytes main, breaking, step, collide;
  PutU32(main, p.Material0);
  PutU32(main, p.Material1);
  PutU32(main, p.Id);
  PutU32(main, p.Parent);
  PutU32(main, p.OwnProps);
  PutStringZ(breaking, p.Breaking);
  PutStringZ(step, p.Step);
  PutStringZ(collide, p.CollideSounds);
  PutStringZ(collide, p.CollideParticles);
  PutStringZ(collide, p.CollideMarks);
  CBytes out;
  PutChunk(out, 0x1000, main);
  PutChunk(out, 0x1002, breaking);
  PutChunk(out, 0x1003, step);
  PutChunk(out, 0x1005, collide);
  return out;
}

inline CTestPair TestPair(UInt32 id, UInt32 material0, UInt32 material1, UInt32 parent = 0xFFFFFFFF)
{
  CTestPair p;
  p.Id = id;
  p.Material0 = material0;
  p.Material1 = material1;
  p.Parent = parent;
  return p;
}

inline CBytes GameMtlFile(const std::vector<CTestMaterial> &materials, const std::vector<CTestPair> &pairs,
    UInt32 nextMaterialId, UInt32 nextPairId)
{
  CBytes version, autoInc;
  PutU16(version, 1);
  PutU32(autoInc, nextMaterialId);
  PutU32(autoInc, nextPairId);
  std::vector<CBytes> materialRecords, pairRecords;
  for (const CTestMaterial &m : materials)
    materialRecords.push_back(MaterialRecord(m));
  for (const CTestPair &p : pairs)
    pairRecords.push_back(PairRecord(p));
  CBytes out;
  PutChunk(out, 0x1000, version);
  PutChunk(out, 0x1001, autoInc);
  PutChunk(out, 0x1002, NumberedChunks(materialRecords));
  PutChunk(out, 0x1003, NumberedChunks(pairRecords));
  return out;
}

// --- shaders.xr: chunk 0 = constants (name, 4 waveforms), 1 = matrices (name, mode, tcm, 5
// waveforms), 2 = blenders 0..n, 3 = UInt32 count and the blender names

inline void PutWave(CBytes &out, UInt32 function, float a0, float a1, float a2, float a3)
{
  PutU32(out, function);
  PutF32(out, a0);
  PutF32(out, a1);
  PutF32(out, a2);
  PutF32(out, a3);
}

inline CBytes ConstantRecord(const std::string &name)
{
  CBytes out;
  PutStringZ(out, name);
  PutWave(out, 1, 0.5f, 0.25f, 0, 2);
  for (int i = 0; i < 3; i++)
    PutWave(out, 0, 0, 1, 0, 1);
  return out;
}

inline CBytes MatrixRecord(const std::string &name, UInt32 mode, UInt32 tcm)
{
  CBytes out;
  PutStringZ(out, name);
  PutU32(out, mode);
  PutU32(out, tcm);
  for (int i = 0; i < 5; i++)
    PutWave(out, 0, (float)i, 1, 0, 1);
  return out;
}

// A fixed-size string: (s), its zero, then (leftover), then zeros.
inline void PutFixedString(CBytes &out, size_t size, const std::string &s, const std::string &leftover = "")
{
  CBytes field(size, 0);
  memcpy(field.data(), s.data(), s.size());
  memcpy(field.data() + s.size() + 1, leftover.data(), leftover.size());
  out.insert(out.end(), field.begin(), field.end());
}

// A blender header, then the properties of IBlender::Save(), a float and a token.
inline CBytes BlenderRecord(const std::string &cls, const std::string &name, const std::string &leftover = "",
    const std::string &texture = "$base0", const std::string &textureLeftover = "")
{
  CBytes out;
  std::string c = cls;
  c.resize(8, ' ');
  for (int i = 7; i >= 0; i--)
    out.push_back((Byte)c[(size_t)i]);
  PutFixedString(out, 128, name, leftover);
  PutFixedString(out, 32, "ALEXMX", leftover);
  PutU32(out, 1017657547);
  PutU16(out, 1);
  out.push_back(leftover.empty() ? 0 : 0xCD);
  out.push_back(leftover.empty() ? 0 : 0xCD);

  auto prop = [&out](UInt32 type, const std::string &propName) {
    PutU32(out, type);
    PutStringZ(out, propName);
  };
  prop(0, "General");
  prop(4, "Priority");
  PutU32(out, 1);
  PutU32(out, 0);
  PutU32(out, 3);
  prop(6, "Strict sorting");
  PutU32(out, 0);
  prop(0, "Base Texture");
  prop(3, "Name");
  PutFixedString(out, 64, texture, textureLeftover);
  prop(1, "Transform");
  PutFixedString(out, 64, "$null");
  prop(5, "Ref");
  PutF32(out, -0.5f);
  PutF32(out, -1);
  PutF32(out, 1);
  prop(7, "Blending");
  PutU32(out, 1);
  PutU32(out, 3);
  const char *items[3] = { "SET", "BLEND", "ADD" };
  for (UInt32 i = 0; i < 3; i++)
  {
    PutU32(out, i);
    PutFixedString(out, 64, items[i], textureLeftover);
  }
  return out;
}

inline CBytes ShadersFile(const std::vector<CBytes> &constants, const std::vector<CBytes> &matrices,
    const std::vector<CBytes> &blenders, const std::vector<std::string> &blenderNames)
{
  CBytes c, m, names;
  for (const CBytes &r : constants)
    c.insert(c.end(), r.begin(), r.end());
  for (const CBytes &r : matrices)
    m.insert(m.end(), r.begin(), r.end());
  PutU32(names, (UInt32)blenderNames.size());
  for (const std::string &n : blenderNames)
    PutStringZ(names, n);
  CBytes out;
  PutChunk(out, 0, c);
  PutChunk(out, 1, m);
  PutChunk(out, 2, NumberedChunks(blenders));
  PutChunk(out, 3, names);
  return out;
}

// --- particles.xr: chunk 1 = UInt16 1, 3 = effects 0..n, 4 = groups 0..n

// Editor actions: Kill Old (age limit, kill less than), then Move.
inline CBytes KillOldAndMoveActions(float ageLimit, UInt32 killOldFlags = 1)
{
  CBytes out;
  PutU32(out, 2);
  PutU32(out, 10);
  PutU32(out, 1);
  PutStringZ(out, "killold");
  PutU32(out, killOldFlags);
  PutF32(out, ageLimit);
  out.push_back(0);
  PutU32(out, 12);
  PutU32(out, 1);
  PutStringZ(out, "move");
  PutU32(out, 1);
  return out;
}

// Their compiled list, as the SDK writes it: count, then type, flags, type and the values.
inline CBytes KillOldAndMoveList(float ageLimit)
{
  CBytes out;
  PutU32(out, 2);
  PutU32(out, 10);
  PutU32(out, 0);
  PutU32(out, 10);
  PutF32(out, ageLimit);
  PutU32(out, 0);
  PutU32(out, 12);
  PutU32(out, 0);
  PutU32(out, 12);
  return out;
}

struct CTestOwner
{
  bool Defined = false;
  bool Early = false;
};

// An effect with a sprite: version, name, max particles, list, flags, sprite, owner, editor data.
inline CBytes EffectRecord(const std::string &name, const CBytes &editorData, const CBytes &actionList,
    CTestOwner owner = CTestOwner())
{
  CBytes version, nameData, maxParticles, flags, sprite, ownerData;
  PutU16(version, 1);
  PutStringZ(nameData, name);
  PutU32(maxParticles, 100);
  PutU32(flags, 1);
  PutStringZ(sprite, "particles\\alpha_add");
  PutStringZ(sprite, "pfx\\pfx_smoke");
  PutStringZ(ownerData, "\\\\ALEXMX\\AlexMX");
  PutStringZ(ownerData, "\\\\YURIY\\Yuriy");
  PutU32(ownerData, 1000);
  PutU32(ownerData, 2000);
  CBytes out;
  PutChunk(out, 1, version);
  PutChunk(out, 2, nameData);
  if (owner.Defined && owner.Early)
    PutChunk(out, 0x23, ownerData);
  PutChunk(out, 3, maxParticles);
  PutChunk(out, 4, actionList);
  PutChunk(out, 5, flags);
  PutChunk(out, 7, sprite);
  if (owner.Defined && !owner.Early)
    PutChunk(out, 0x23, ownerData);
  PutChunk(out, 0x24, editorData);
  return out;
}

inline CBytes GroupRecord(const std::string &name, const std::string &effect)
{
  CBytes version, nameData, flags, effects, timeLimit;
  PutU16(version, 3);
  PutStringZ(nameData, name);
  PutU32(flags, 0);
  PutU32(effects, 1);
  PutStringZ(effects, effect);
  PutStringZ(effects, "");
  PutStringZ(effects, "");
  PutStringZ(effects, "");
  PutF32(effects, 0);
  PutF32(effects, 1.5f);
  PutU32(effects, 4);
  PutF32(timeLimit, 0);
  CBytes out;
  PutChunk(out, 1, version);
  PutChunk(out, 2, nameData);
  PutChunk(out, 3, flags);
  PutChunk(out, 4, effects);
  PutChunk(out, 5, timeLimit);
  return out;
}

inline CBytes ParticlesFile(const std::vector<CBytes> &effects, const std::vector<CBytes> &groups)
{
  CBytes version;
  PutU16(version, 1);
  CBytes out;
  PutChunk(out, 1, version);
  PutChunk(out, 3, NumberedChunks(effects));
  PutChunk(out, 4, NumberedChunks(groups));
  return out;
}

// An IInStream over a byte vector that must outlive it.
inline CMyComPtr<IInStream> MakeInStream(const CBytes &bytes)
{
  CBufInStream *spec = new CBufInStream;
  CMyComPtr<IInStream> stream = spec;
  spec->Init(bytes.data(), bytes.size());
  return stream;
}

} // namespace NXrTest

#endif
