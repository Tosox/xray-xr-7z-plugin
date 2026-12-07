// XrGameMtl.cpp
// gamemtl.xr: the game materials (physics, flags) and the material pairs that say what happens
// when two materials meet (sounds, particles, marks). Chunk 0x1000 holds the version (UInt16 1),
// 0x1001 the next free material and pair IDs, 0x1002 the materials and 0x1003 the pairs, each a
// list of chunks 0, 1, 2, ... Pairs refer to materials and to their parent pair by ID.
//
// Materials are shown under their names; a pair as pairs\<material>\<material>, by the names of
// its two materials. The pair's own ID and its parent's are keys in its text.

#include "StdAfx.h"

#include <string.h>

#include <set>
#include <string>

#include "CpuArch.h"

#include "Archive/IArchive.h"

#include "XrChunks.h"
#include "XrFormat.h"

namespace NArchive {
namespace NXr {

namespace NChunk
{
  const UInt32 kVersion = 0x1000;
  const UInt32 kAutoInc = 0x1001;
  const UInt32 kMaterials = 0x1002;
  const UInt32 kPairs = 0x1003;
}

namespace NMtlChunk
{
  const UInt32 kMain = 0x1000;
  const UInt32 kFlags = 0x1001;
  const UInt32 kPhysics = 0x1002;
  const UInt32 kFactors = 0x1003;
  const UInt32 kFlotation = 0x1004;
  const UInt32 kDesc = 0x1005;
  const UInt32 kInjurious = 0x1006;
  const UInt32 kDensity = 0x1007;
  const UInt32 kFactorsMp = 0x1008;
}

namespace NPairChunk
{
  const UInt32 kPair = 0x1000;
  const UInt32 kBreaking = 0x1002;
  const UInt32 kStep = 0x1003;
  const UInt32 kCollide = 0x1005;
}

static const UInt16 kVersion = 1;
static const UInt32 kNoneId = 0xFFFFFFFF;

static const char * const kMaterialSection = "game_material";
static const char * const kPairSection = "material_pair";
static const char * const kPairsPrefix = "pairs\\";
static const unsigned kPairsPrefixLen = 6;

static const CFlagName kMaterialFlags[] =
{
  { 1u << 0, "breakable" },
  { 1u << 1, "obsolete_shootable" },
  { 1u << 2, "bounceable" },
  { 1u << 3, "skidmark" },
  { 1u << 4, "bloodmark" },
  { 1u << 5, "climbable" },
  { 1u << 6, "obsolete_walk_on" },
  { 1u << 7, "passable" },
  { 1u << 8, "dynamic" },
  { 1u << 9, "liquid" },
  { 1u << 10, "suppress_shadows" },
  { 1u << 11, "suppress_wallmarks" },
  { 1u << 12, "actor_obstacle" },
  { 1u << 13, "no_ricoshet" },
  { 1u << 28, "injurious" },
  { 1u << 29, "shootable" },
  { 1u << 30, "transparent" },
  { 1u << 31, "slow_down" }
};

// Which properties a pair sets itself instead of taking them from its parent.
static const CFlagName kPairProps[] =
{
  { 0xFFFFFFFF, "all" },
  { 1 << 1, "breaking_sounds" },
  { 1 << 2, "step_sounds" },
  { 1 << 4, "collide_sounds" },
  { 1 << 5, "collide_particles" },
  { 1 << 6, "collide_marks" }
};

static const char * const kPhysicsKeys[] = { "friction", "damping", "spring", "bounce_start_velocity", "bouncing" };
static const char * const kFactorsKeys[] =
    { "shoot_factor", "bounce_damage_factor", "vis_transparency_factor", "snd_occlusion_factor" };

// The single-float chunks that follow the factors, in file order; each one is optional.
static const unsigned kNumOptional = 4;
static const UInt32 kOptionalChunks[kNumOptional] =
    { NMtlChunk::kFactorsMp, NMtlChunk::kFlotation, NMtlChunk::kInjurious, NMtlChunk::kDensity };
static const char * const kOptionalKeys[kNumOptional] =
    { "shoot_factor_mp", "flotation_factor", "injurious_speed", "density_factor" };

static bool IsPairName(const AString &name)
{
  return name.IsPrefixedBy_Ascii_NoCase(kPairsPrefix);
}

// --- Binary form ------------------------------------------------------------------------

struct CMaterial
{
  UInt32 Id;
  bool IdDefined;
  AString Name;
  bool DescDefined;
  AString Desc;
  UInt32 Flags;
  float Physics[5];
  float Factors[4];
  bool OptionalDefined[kNumOptional];
  float Optional[kNumOptional];

  CMaterial(): Id(0), IdDefined(true), DescDefined(false), Flags(0)
  {
    for (unsigned i = 0; i < kNumOptional; i++)
      OptionalDefined[i] = false;
  }
};

struct CPair
{
  UInt32 Material0;
  UInt32 Material1;
  UInt32 Id;
  bool IdDefined;
  UInt32 Parent;
  UInt32 OwnProps;
  AString BreakingSounds;
  AString StepSounds;
  AString CollideSounds;
  AString CollideParticles;
  AString CollideMarks;

  CPair(): Material0(0), Material1(0), Id(0), IdDefined(true), Parent(kNoneId), OwnProps(0) {}
};

static bool ReadFloats(const Byte *p, size_t size, float *values, unsigned num)
{
  CByteReader reader(p, size);
  for (unsigned i = 0; i < num; i++)
    if (!reader.ReadFloat(values[i]))
      return false;
  return reader.IsAtEnd();
}

static bool ReadWholeStringZ(const Byte *p, size_t size, AString &s)
{
  CByteReader reader(p, size);
  return reader.ReadStringZ(s) && reader.IsAtEnd();
}

// The flags of a material's record, whatever its layout.
static bool ReadMaterialFlags(const Byte *record, size_t size, UInt32 &flags)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks))
    return false;
  FOR_VECTOR (i, chunks)
    if (chunks[i].Id == NMtlChunk::kFlags && chunks[i].Size == 4)
    {
      flags = GetUi32(record + chunks[i].Offset);
      return true;
    }
  return false;
}

// The ID and name in the main chunk, which comes first.
static bool ReadMaterialMain(const Byte *record, size_t size, UInt32 &id, AString &name)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks) || chunks.IsEmpty() || chunks[0].Id != NMtlChunk::kMain)
    return false;
  CByteReader reader(record + chunks[0].Offset, chunks[0].Size);
  return reader.ReadUInt32(id) && reader.ReadStringZ(name) && reader.IsAtEnd() && !name.IsEmpty();
}

// Only the layout the games use: the chunks in this order, the optional ones may be missing.
static bool ParseMaterial(const Byte *record, size_t size, CMaterial &m)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks) || !ReadMaterialMain(record, size, m.Id, m.Name))
    return false;
  unsigned k = 1;
  m.DescDefined = (k < chunks.Size() && chunks[k].Id == NMtlChunk::kDesc);
  if (m.DescDefined)
  {
    if (!ReadWholeStringZ(record + chunks[k].Offset, chunks[k].Size, m.Desc))
      return false;
    k++;
  }
  if (k + 3 > chunks.Size()
      || chunks[k].Id != NMtlChunk::kFlags || chunks[k].Size != 4
      || chunks[k + 1].Id != NMtlChunk::kPhysics || !ReadFloats(record + chunks[k + 1].Offset, chunks[k + 1].Size, m.Physics, 5)
      || chunks[k + 2].Id != NMtlChunk::kFactors || !ReadFloats(record + chunks[k + 2].Offset, chunks[k + 2].Size, m.Factors, 4))
    return false;
  m.Flags = GetUi32(record + chunks[k].Offset);
  k += 3;
  for (unsigned i = 0; i < kNumOptional; i++)
  {
    m.OptionalDefined[i] = (k < chunks.Size() && chunks[k].Id == kOptionalChunks[i]);
    if (m.OptionalDefined[i])
    {
      if (!ReadFloats(record + chunks[k].Offset, chunks[k].Size, &m.Optional[i], 1))
        return false;
      k++;
    }
  }
  return k == chunks.Size();
}

static void WriteFloats(CByteWriter &writer, const float *values, unsigned num)
{
  for (unsigned i = 0; i < num; i++)
    writer.WriteFloat(values[i]);
}

static void WriteMaterial(const CMaterial &m, CByteBuffer &record)
{
  CByteWriter writer;
  {
    CByteWriter main;
    main.WriteUInt32(m.Id);
    main.WriteStringZ(m.Name);
    writer.WriteChunk(NMtlChunk::kMain, main);
  }
  if (m.DescDefined)
  {
    CByteWriter desc;
    desc.WriteStringZ(m.Desc);
    writer.WriteChunk(NMtlChunk::kDesc, desc);
  }
  CByteWriter flags, physics, factors;
  flags.WriteUInt32(m.Flags);
  WriteFloats(physics, m.Physics, 5);
  WriteFloats(factors, m.Factors, 4);
  writer.WriteChunk(NMtlChunk::kFlags, flags);
  writer.WriteChunk(NMtlChunk::kPhysics, physics);
  writer.WriteChunk(NMtlChunk::kFactors, factors);
  for (unsigned i = 0; i < kNumOptional; i++)
  {
    if (!m.OptionalDefined[i])
      continue;
    CByteWriter value;
    value.WriteFloat(m.Optional[i]);
    writer.WriteChunk(kOptionalChunks[i], value);
  }
  writer.CopyTo(record);
}

// The IDs in the pair chunk, which comes first.
static bool ReadPairIds(const Byte *record, size_t size, CPair &pair)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks) || chunks.IsEmpty() || chunks[0].Id != NPairChunk::kPair)
    return false;
  CByteReader reader(record + chunks[0].Offset, chunks[0].Size);
  return reader.ReadUInt32(pair.Material0) && reader.ReadUInt32(pair.Material1) && reader.ReadUInt32(pair.Id)
      && reader.ReadUInt32(pair.Parent) && reader.ReadUInt32(pair.OwnProps) && reader.IsAtEnd();
}

static bool ParsePair(const Byte *record, size_t size, CPair &pair)
{
  CRecordVector<CChunk> chunks;
  if (!ReadPairIds(record, size, pair) || !ReadChunks(record, size, chunks) || chunks.Size() != 4
      || chunks[1].Id != NPairChunk::kBreaking || chunks[2].Id != NPairChunk::kStep || chunks[3].Id != NPairChunk::kCollide
      || !ReadWholeStringZ(record + chunks[1].Offset, chunks[1].Size, pair.BreakingSounds)
      || !ReadWholeStringZ(record + chunks[2].Offset, chunks[2].Size, pair.StepSounds))
    return false;
  CByteReader collide(record + chunks[3].Offset, chunks[3].Size);
  return collide.ReadStringZ(pair.CollideSounds) && collide.ReadStringZ(pair.CollideParticles)
      && collide.ReadStringZ(pair.CollideMarks) && collide.IsAtEnd();
}

static void WriteStringChunk(CByteWriter &writer, UInt32 id, const AString &s)
{
  CByteWriter chunk;
  chunk.WriteStringZ(s);
  writer.WriteChunk(id, chunk);
}

static void WritePair(const CPair &pair, CByteBuffer &record)
{
  CByteWriter main;
  main.WriteUInt32(pair.Material0);
  main.WriteUInt32(pair.Material1);
  main.WriteUInt32(pair.Id);
  main.WriteUInt32(pair.Parent);
  main.WriteUInt32(pair.OwnProps);
  CByteWriter collide;
  collide.WriteStringZ(pair.CollideSounds);
  collide.WriteStringZ(pair.CollideParticles);
  collide.WriteStringZ(pair.CollideMarks);
  CByteWriter writer;
  writer.WriteChunk(NPairChunk::kPair, main);
  WriteStringChunk(writer, NPairChunk::kBreaking, pair.BreakingSounds);
  WriteStringChunk(writer, NPairChunk::kStep, pair.StepSounds);
  writer.WriteChunk(NPairChunk::kCollide, collide);
  writer.CopyTo(record);
}

// The top-level chunks. Their exact layout: version, counters, materials, pairs.
struct CTop
{
  UInt32 NextMaterialId;
  UInt32 NextPairId;
  CRecordVector<CChunk> Materials; // offsets from the start of the file
  CRecordVector<CChunk> Pairs;
};

static const Byte kFileStart[] = { 0x00, 0x10, 0, 0, 2, 0, 0, 0, (Byte)kVersion, 0, 0x01, 0x10, 0, 0, 8, 0, 0, 0 };
static const size_t kHeaderSize = sizeof(kFileStart) + 8;

static UInt32 CheckStart(const Byte *p, size_t size)
{
  const size_t n = size < sizeof(kFileStart) ? size : sizeof(kFileStart);
  if (n == 0 || memcmp(p, kFileStart, n) != 0)
    return k_IsArc_Res_NO;
  size_t pos = kHeaderSize;
  for (UInt32 id = NChunk::kMaterials; id <= NChunk::kPairs; id++)
  {
    if (size < pos + kChunkHeaderSize)
      return k_IsArc_Res_NEED_MORE;
    if (GetUi32(p + pos) != id)
      return k_IsArc_Res_NO;
    const size_t chunkSize = GetUi32(p + pos + 4);
    pos += kChunkHeaderSize;
    if (chunkSize > size - pos)
      return k_IsArc_Res_NEED_MORE;
    pos += chunkSize;
  }
  return pos == size ? k_IsArc_Res_YES : k_IsArc_Res_NO;
}

static bool ReadList(const Byte *p, const CChunk &list, CRecordVector<CChunk> &items)
{
  if (!ReadChunks(p + list.Offset, list.Size, items) || !IsNumberedList(items))
    return false;
  FOR_VECTOR (i, items)
    items[i].Offset += list.Offset;
  return true;
}

static bool ReadTop(const Byte *p, size_t size, CTop &top)
{
  CRecordVector<CChunk> chunks;
  if (CheckStart(p, size) != k_IsArc_Res_YES || !ReadChunks(p, size, chunks) || chunks.Size() != 4)
    return false;
  top.NextMaterialId = GetUi32(p + chunks[1].Offset);
  top.NextPairId = GetUi32(p + chunks[1].Offset + 4);
  return ReadList(p, chunks[2], top.Materials) && ReadList(p, chunks[3], top.Pairs);
}

// --- Text form --------------------------------------------------------------------------

static void MaterialToText(const CMaterial &m, CTextWriter &text)
{
  text.AddSection(kMaterialSection);
  text.AddUInt32("id", m.Id);
  if (m.DescDefined)
    text.AddKey("description", m.Desc);
  text.AddKey("flags", FormatFlags(m.Flags, kMaterialFlags, Z7_ARRAY_SIZE(kMaterialFlags)));
  for (unsigned i = 0; i < 5; i++)
    text.AddFloat(kPhysicsKeys[i], m.Physics[i]);
  for (unsigned i = 0; i < 4; i++)
    text.AddFloat(kFactorsKeys[i], m.Factors[i]);
  for (unsigned i = 0; i < kNumOptional; i++)
    if (m.OptionalDefined[i])
      text.AddFloat(kOptionalKeys[i], m.Optional[i]);
}

static bool GetOptionalId(CSectionReader &reader, UInt32 &id, bool &defined)
{
  AString s;
  if (!reader.GetOptString("id", s, defined))
    return false;
  if (defined && !reader.GetUInt32("id", id))
    return false;
  return true;
}

static bool MaterialFromText(const AString &name, const CText &text, CMaterial &m, AString &error)
{
  static const char * const kSections[] = { kMaterialSection };
  if (!text.CheckSections(kSections, 1, error))
    return false;
  CSectionReader reader(*text.FindSection(kMaterialSection), error);
  m.Name = name;
  if (!GetOptionalId(reader, m.Id, m.IdDefined)
      || !reader.GetOptString("description", m.Desc, m.DescDefined)
      || !reader.GetFlags("flags", kMaterialFlags, Z7_ARRAY_SIZE(kMaterialFlags), m.Flags))
    return false;
  for (unsigned i = 0; i < 5; i++)
    if (!reader.GetFloat(kPhysicsKeys[i], m.Physics[i]))
      return false;
  for (unsigned i = 0; i < 4; i++)
    if (!reader.GetFloat(kFactorsKeys[i], m.Factors[i]))
      return false;
  for (unsigned i = 0; i < kNumOptional; i++)
  {
    AString s;
    if (!reader.GetOptString(kOptionalKeys[i], s, m.OptionalDefined[i]))
      return false;
    if (m.OptionalDefined[i] && !reader.GetFloat(kOptionalKeys[i], m.Optional[i]))
      return false;
  }
  return reader.Finish();
}

static void PairToText(const CPair &pair, const AString &parentName, CTextWriter &text)
{
  text.AddSection(kPairSection);
  text.AddUInt32("id", pair.Id);
  if (pair.Parent == kNoneId)
    text.AddKey("parent", AString("none"));
  else
  {
    AString parent;
    parent.Add_UInt32(pair.Parent);
    text.AddKey("parent", parent, parentName.IsEmpty() ? NULL : parentName.Ptr());
  }
  text.AddKey("own_props", FormatFlags(pair.OwnProps, kPairProps, Z7_ARRAY_SIZE(kPairProps)));
  text.AddKey("breaking_sounds", pair.BreakingSounds);
  text.AddKey("step_sounds", pair.StepSounds);
  text.AddKey("collide_sounds", pair.CollideSounds);
  text.AddKey("collide_particles", pair.CollideParticles);
  text.AddKey("collide_marks", pair.CollideMarks);
}

// The pair's text; its materials come from its name.
static bool PairFromText(const CText &text, CPair &pair, AString &error)
{
  static const char * const kSections[] = { kPairSection };
  if (!text.CheckSections(kSections, 1, error))
    return false;
  CSectionReader reader(*text.FindSection(kPairSection), error);
  AString parent;
  if (!GetOptionalId(reader, pair.Id, pair.IdDefined) || !reader.GetString("parent", parent))
    return false;
  if (parent.IsEqualTo_Ascii_NoCase("none"))
    pair.Parent = kNoneId;
  else if (!reader.GetUInt32("parent", pair.Parent))
  {
    error += " or none";
    return false;
  }
  return reader.GetFlags("own_props", kPairProps, Z7_ARRAY_SIZE(kPairProps), pair.OwnProps)
      && reader.GetString("breaking_sounds", pair.BreakingSounds)
      && reader.GetString("step_sounds", pair.StepSounds)
      && reader.GetString("collide_sounds", pair.CollideSounds)
      && reader.GetString("collide_particles", pair.CollideParticles)
      && reader.GetString("collide_marks", pair.CollideMarks)
      && reader.Finish();
}

// --- Names ------------------------------------------------------------------------------

struct CMaterialName
{
  UInt32 Id;
  AString Name;
  AString Lower;
};

static const CMaterialName *FindMaterialById(const CObjectVector<CMaterialName> &materials, UInt32 id)
{
  FOR_VECTOR (i, materials)
    if (materials[i].Id == id)
      return &materials[i];
  return NULL;
}

static const CMaterialName *FindMaterialByName(const CObjectVector<CMaterialName> &materials, const AString &name)
{
  AString lower = name;
  lower.MakeLower_Ascii();
  FOR_VECTOR (i, materials)
    if (materials[i].Lower == lower)
      return &materials[i];
  return NULL;
}

static void AddMaterialName(CObjectVector<CMaterialName> &materials, UInt32 id, const AString &name)
{
  CMaterialName &m = materials.AddNew();
  m.Id = id;
  m.Name = name;
  m.Lower = name;
  m.Lower.MakeLower_Ascii();
}

static AString MakePairName(const AString &material0, const AString &material1)
{
  AString name(kPairsPrefix);
  name += material0;
  name += '\\';
  name += material1;
  return name;
}

/*
  Finds the two materials in a pair's name: pairs\<material>\<material>, optionally followed by
  " #<number>", which only keeps the names of duplicate pairs apart. As material names contain
  '\' too, every split is tried; exactly one must give two materials.
*/
static bool ResolvePairName(const AString &name, const CObjectVector<CMaterialName> &materials, CPair &pair,
    AString &error)
{
  AString rest(name.Ptr(kPairsPrefixLen));
  const int hash = rest.ReverseFind('#');
  if (hash > 0 && rest[(unsigned)hash - 1] == ' ' && (unsigned)hash + 1 < rest.Len())
  {
    UInt32 number;
    if (ParseUInt32(AString(rest.Ptr((unsigned)hash + 1)), number))
      rest.DeleteFrom((unsigned)hash - 1);
  }
  unsigned numFound = 0;
  for (int pos = rest.Find('\\'); pos >= 0; pos = rest.Find('\\', (unsigned)pos + 1))
  {
    const CMaterialName *m0 = FindMaterialByName(materials, rest.Left((unsigned)pos));
    const CMaterialName *m1 = FindMaterialByName(materials, AString(rest.Ptr((unsigned)pos + 1)));
    if (m0 && m1)
    {
      pair.Material0 = m0->Id;
      pair.Material1 = m1->Id;
      numFound++;
    }
  }
  if (numFound == 1)
    return true;
  error = numFound == 0
      ? "a pair is named pairs\\<material>\\<material>, with the names of two materials of the file"
      : "the name can be read as more than one pair of materials";
  return false;
}

// --- Opening ----------------------------------------------------------------------------

static bool Open(const Byte *p, size_t size, CObjectVector<CEntry> &entries)
{
  entries.Clear();
  CTop top;
  if (!ReadTop(p, size, top))
    return false;

  CObjectVector<CMaterialName> materials;
  FOR_VECTOR (i, top.Materials)
  {
    const CChunk &chunk = top.Materials[i];
    CEntry &entry = entries.AddNew();
    entry.Record.CopyFrom(p + chunk.Offset, chunk.Size);
    UInt32 id;
    // Without its ID and name a material can't be shown or referred to; nor can one whose name
    // would look like a pair's, or that another material's ID or name.
    if (!ReadMaterialMain(entry.Record, entry.Record.Size(), id, entry.Name) || IsPairName(entry.Name)
        || FindMaterialById(materials, id) || FindMaterialByName(materials, entry.Name))
      return false;
    AddMaterialName(materials, id, entry.Name);

    CMaterial m;
    entry.Raw = true;
    if (ParseMaterial(entry.Record, entry.Record.Size(), m))
    {
      CTextWriter writer;
      MaterialToText(m, writer);
      writer.CopyTo(entry.Text);
      // Only text that compiles back to the same bytes is shown.
      CText text;
      CMaterial back;
      AString error;
      CByteBuffer compiled;
      if (ParseTextFile(entry.Text, entry.Text.Size(), text, error) && MaterialFromText(entry.Name, text, back, error)
          && back.IdDefined)
      {
        WriteMaterial(back, compiled);
        entry.Raw = !(compiled == entry.Record);
      }
    }
    if (entry.Raw)
      entry.Text.Free();
  }

  CObjectVector<CPair> pairs;
  FOR_VECTOR (i, top.Pairs)
  {
    const CChunk &chunk = top.Pairs[i];
    CPair &pair = pairs.AddNew();
    if (!ReadPairIds(p + chunk.Offset, chunk.Size, pair))
      return false;
  }

  std::set<std::string> lowerPairNames;
  FOR_VECTOR (i, top.Pairs)
  {
    const CChunk &chunk = top.Pairs[i];
    CEntry &entry = entries.AddNew();
    entry.Record.CopyFrom(p + chunk.Offset, chunk.Size);
    CPair pair = pairs[i];
    const CMaterialName *m0 = FindMaterialById(materials, pair.Material0);
    const CMaterialName *m1 = FindMaterialById(materials, pair.Material1);
    entry.Raw = true;
    if (!m0 || !m1)
    {
      // A pair of unknown materials keeps its bytes under its ID.
      entry.Name = kPairsPrefix;
      entry.Name += '#';
      entry.Name.Add_UInt32(pair.Id);
      continue;
    }
    entry.Name = MakePairName(m0->Name, m1->Name);
    AString lower = entry.Name;
    lower.MakeLower_Ascii();
    if (!lowerPairNames.insert(lower.Ptr()).second)
    {
      entry.Name += " #";
      entry.Name.Add_UInt32(pair.Id);
    }

    if (!ParsePair(entry.Record, entry.Record.Size(), pair))
      continue;
    AString parentName;
    if (pair.Parent != kNoneId)
    {
      FOR_VECTOR (k, pairs)
      {
        if (pairs[k].Id != pair.Parent)
          continue;
        const CMaterialName *p0 = FindMaterialById(materials, pairs[k].Material0);
        const CMaterialName *p1 = FindMaterialById(materials, pairs[k].Material1);
        if (p0 && p1)
        {
          parentName = p0->Name;
          parentName += ", ";
          parentName += p1->Name;
        }
        break;
      }
    }
    CTextWriter writer;
    PairToText(pair, parentName, writer);
    writer.CopyTo(entry.Text);

    CText text;
    CPair back;
    AString error;
    CByteBuffer compiled;
    if (ParseTextFile(entry.Text, entry.Text.Size(), text, error) && PairFromText(text, back, error)
        && back.IdDefined && ResolvePairName(entry.Name, materials, back, error))
    {
      WritePair(back, compiled);
      entry.Raw = !(compiled == entry.Record);
    }
    if (entry.Raw)
      entry.Text.Free();
  }
  return true;
}

// --- Building ---------------------------------------------------------------------------

static UInt32 GetNextId(const CRecordVector<UInt32> &ids, UInt32 oldNext)
{
  UInt32 next = oldNext;
  FOR_VECTOR (i, ids)
    if (ids[i] != kNoneId && ids[i] >= next)
      next = ids[i] + 1;
  return next;
}

static AString IdMessage(const char *start, UInt32 id, const char *end)
{
  AString s(start);
  s.Add_UInt32(id);
  s += end;
  return s;
}

static const UInt32 kDynamicFlag = 1u << 8;
static const UInt32 kAllProps = 0xFFFFFFFF;

typedef std::pair<UInt32, UInt32> CMaterialIds;   // the smaller ID first

static CMaterialIds PairKey(UInt32 id0, UInt32 id1)
{
  return id0 < id1 ? CMaterialIds(id0, id1) : CMaterialIds(id1, id0);
}

// What a pair takes from a deleted parent, as the SDK does: the values it doesn't set itself.
static void TransferFromParent(CPair &pair, const CPair &parent)
{
  if (!(pair.OwnProps & (1u << 1))) pair.BreakingSounds = parent.BreakingSounds;
  if (!(pair.OwnProps & (1u << 2))) pair.StepSounds = parent.StepSounds;
  if (!(pair.OwnProps & (1u << 4))) pair.CollideSounds = parent.CollideSounds;
  if (!(pair.OwnProps & (1u << 5))) pair.CollideParticles = parent.CollideParticles;
  if (!(pair.OwnProps & (1u << 6))) pair.CollideMarks = parent.CollideMarks;
  pair.Parent = kNoneId;
  pair.OwnProps = kAllProps;
}

static HRESULT Build(const CObjectVector<CNewEntry> &entries, const CByteBuffer *oldFile, CByteBuffer &file,
    CBuildError &error)
{
  CTop oldTop;
  oldTop.NextMaterialId = 0;
  oldTop.NextPairId = 0;
  if (oldFile)
    ReadTop(*oldFile, oldFile->Size(), oldTop);

  // Materials first: pairs refer to them.
  CUIntVector materialIndices;   // into (entries)
  CObjectVector<CMaterial> materials;
  CObjectVector<CByteBuffer> materialRecords;
  FOR_VECTOR (i, entries)
  {
    const CNewEntry &entry = entries[i];
    if (IsPairName(entry.Name))
      continue;
    materialIndices.Add(i);
    CMaterial &m = materials.AddNew();
    CByteBuffer &record = materialRecords.AddNew();
    if (entry.Kept || entry.Raw)
    {
      if (!ReadMaterialMain(entry.Record, entry.Record.Size(), m.Id, m.Name))
        return error.Set(i, AString("not a material"));
      if (m.Name != entry.Name)
        return error.Set(i, AString("the name inside differs from the file name"), k_hres_BadName);
      record = entry.Record;
      continue;
    }
    CText text;
    AString message;
    if (!ParseTextFile(entry.Text, entry.Text.Size(), text, message) || !MaterialFromText(entry.Name, text, m, message))
      return error.Set(i, message);
  }

  CRecordVector<UInt32> ids;
  FOR_VECTOR (k, materials)
    if (materials[k].IdDefined)
      ids.Add(materials[k].Id);
  UInt32 nextMaterialId = GetNextId(ids, oldTop.NextMaterialId);
  CObjectVector<CMaterialName> names;
  FOR_VECTOR (k, materials)
  {
    CMaterial &m = materials[k];
    if (!m.IdDefined)
    {
      m.Id = nextMaterialId++;
      m.IdDefined = true;
    }
    if (FindMaterialById(names, m.Id))
      return error.Set(materialIndices[k], IdMessage("material id ", m.Id, " is already in use"));
    AddMaterialName(names, m.Id, m.Name);
    if (materialRecords[k].Size() == 0)
      WriteMaterial(m, materialRecords[k]);
  }

  CUIntVector pairIndices;
  CObjectVector<CPair> pairs;
  CObjectVector<CByteBuffer> pairRecords;
  FOR_VECTOR (i, entries)
  {
    const CNewEntry &entry = entries[i];
    if (!IsPairName(entry.Name))
      continue;
    pairIndices.Add(i);
    CPair &pair = pairs.AddNew();
    CByteBuffer &record = pairRecords.AddNew();
    if (entry.Kept || entry.Raw)
    {
      if (!ReadPairIds(entry.Record, entry.Record.Size(), pair))
        return error.Set(i, AString("not a material pair"));
      record = entry.Record;
      continue;
    }
    CText text;
    AString message;
    if (!ParseTextFile(entry.Text, entry.Text.Size(), text, message) || !PairFromText(text, pair, message)
        || !ResolvePairName(entry.Name, names, pair, message))
      return error.Set(i, message);
  }

  ids.Clear();
  FOR_VECTOR (k, pairs)
    if (pairs[k].IdDefined)
      ids.Add(pairs[k].Id);
  UInt32 nextPairId = GetNextId(ids, oldTop.NextPairId);
  ids.Clear();
  FOR_VECTOR (k, pairs)
  {
    CPair &pair = pairs[k];
    if (!pair.IdDefined)
    {
      pair.Id = nextPairId++;
      pair.IdDefined = true;
    }
    if (ids.FindInSorted(pair.Id) >= 0)
      return error.Set(pairIndices[k], IdMessage("pair id ", pair.Id, " is already in use"));
    ids.AddToUniqueSorted(pair.Id);
  }

  /*
    The SDK's rule (its library editor asserts it): every two materials of which one is dynamic
    have a pair, and two materials that aren't don't. The game's footstep code uses the pair of
    the surface without checking it. Changes are handled as the SDK's editor does: a deleted
    material takes its pairs with it, a missing pair is created empty; deleting a pair that
    still has both its materials is refused.
  */
  CRecordVector<UInt32> oldMaterialIds;
  CObjectVector<CPair> oldPairs;
  CBoolVector oldPairParsed;   // whether its values are known (its IDs always are)
  if (oldFile)
  {
    const Byte *old = *oldFile;
    FOR_VECTOR (k, oldTop.Materials)
    {
      UInt32 id;
      AString name;
      if (ReadMaterialMain(old + oldTop.Materials[k].Offset, oldTop.Materials[k].Size, id, name))
        oldMaterialIds.AddToUniqueSorted(id);
    }
    FOR_VECTOR (k, oldTop.Pairs)
      oldPairParsed.Add(ParsePair(old + oldTop.Pairs[k].Offset, oldTop.Pairs[k].Size, oldPairs.AddNew()));
  }

  // Unchanged pairs of deleted materials go with them.
  for (unsigned k = 0; k < pairs.Size();)
  {
    const CPair &pair = pairs[k];
    const bool missing0 = !FindMaterialById(names, pair.Material0);
    const bool missing1 = !FindMaterialById(names, pair.Material1);
    if ((missing0 || missing1) && entries[pairIndices[k]].Kept
        && (!missing0 || oldMaterialIds.FindInSorted(pair.Material0) >= 0)
        && (!missing1 || oldMaterialIds.FindInSorted(pair.Material1) >= 0))
    {
      pairs.Delete(k);
      pairRecords.Delete(k);
      pairIndices.Delete(k);
      continue;
    }
    k++;
  }
  ids.Clear();
  FOR_VECTOR (k, pairs)
    ids.AddToUniqueSorted(pairs[k].Id);

  FOR_VECTOR (k, pairs)
  {
    CPair &pair = pairs[k];
    if (!FindMaterialById(names, pair.Material0) || !FindMaterialById(names, pair.Material1))
      return error.Set(pairIndices[k], AString("the pair refers to a material that isn't in the file"));
    if (pair.Parent != kNoneId && ids.FindInSorted(pair.Parent) < 0)
    {
      // A parent deleted in this update passes on what the pair took from it.
      int parent = -1;
      FOR_VECTOR (o, oldPairs)
        if (oldPairs[o].Id == pair.Parent && oldPairParsed[o])
          parent = (int)o;
      if (parent < 0)
        return error.Set(pairIndices[k], IdMessage("the parent pair ", pair.Parent, " isn't in the file"));
      if (pairRecords[k].Size() != 0 && !ParsePair(pairRecords[k], pairRecords[k].Size(), pair))
        return error.Set(pairIndices[k], AString("not a material pair"));
      TransferFromParent(pair, oldPairs[(unsigned)parent]);
      pairRecords[k].Free();
    }
  }

  // Which materials are dynamic; materials in a layout the plugin doesn't know are left out.
  CBoolVector known, dynamic;
  FOR_VECTOR (k, materials)
  {
    UInt32 flags = 0;
    const bool ok = ReadMaterialFlags(materialRecords[k], materialRecords[k].Size(), flags);
    known.Add(ok);
    dynamic.Add(ok && (flags & kDynamicFlag) != 0);
  }
  std::set<CMaterialIds> covered;
  FOR_VECTOR (k, pairs)
  {
    const CPair &pair = pairs[k];
    covered.insert(PairKey(pair.Material0, pair.Material1));
    int m0 = -1, m1 = -1;
    FOR_VECTOR (m, materials)
    {
      if (materials[m].Id == pair.Material0) m0 = (int)m;
      if (materials[m].Id == pair.Material1) m1 = (int)m;
    }
    if (known[(unsigned)m0] && known[(unsigned)m1] && !dynamic[(unsigned)m0] && !dynamic[(unsigned)m1])
      return error.Set(pairIndices[k], AString("neither material of the pair is dynamic; the SDK allows pairs only with a dynamic material"));
  }
  std::set<CMaterialIds> oldCovered;
  FOR_VECTOR (o, oldPairs)
    oldCovered.insert(PairKey(oldPairs[o].Material0, oldPairs[o].Material1));

  FOR_VECTOR (k, pairs)
    if (pairRecords[k].Size() == 0)
      WritePair(pairs[k], pairRecords[k]);

  // Missing pairs: refused if deleted, otherwise created empty, the earlier material first.
  FOR_VECTOR (i, materials)
    for (unsigned j = i; j < materials.Size(); j++)
    {
      if (!known[i] || !known[j] || (!dynamic[i] && !dynamic[j]))
        continue;
      const CMaterialIds key = PairKey(materials[i].Id, materials[j].Id);
      if (covered.count(key))
        continue;
      if (oldCovered.count(key) && oldMaterialIds.FindInSorted(materials[i].Id) >= 0
          && oldMaterialIds.FindInSorted(materials[j].Id) >= 0)
      {
        error.Message = "the pair ";
        error.Message += MakePairName(materials[i].Name, materials[j].Name);
        error.Message += " can't be deleted while both its materials are in the file: one of them is dynamic";
        return k_hres_BadText;
      }
      CPair pair;
      pair.Material0 = materials[i].Id;
      pair.Material1 = materials[j].Id;
      pair.Id = nextPairId++;
      pair.OwnProps = kAllProps;
      WritePair(pair, pairRecords.AddNew());
      covered.insert(key);
    }

  CByteWriter version, autoInc, materialList, pairList;
  version.WriteUInt16(kVersion);
  autoInc.WriteUInt32(nextMaterialId);
  autoInc.WriteUInt32(nextPairId);
  FOR_VECTOR (k, materialRecords)
    materialList.WriteChunk(k, materialRecords[k], materialRecords[k].Size());
  FOR_VECTOR (k, pairRecords)
    pairList.WriteChunk(k, pairRecords[k], pairRecords[k].Size());
  CByteWriter writer;
  writer.WriteChunk(NChunk::kVersion, version);
  writer.WriteChunk(NChunk::kAutoInc, autoInc);
  writer.WriteChunk(NChunk::kMaterials, materialList);
  writer.WriteChunk(NChunk::kPairs, pairList);
  writer.CopyTo(file);
  return S_OK;
}

static const char * const kMainSections[] = { kMaterialSection, kPairSection, NULL };

extern const CFormat k_Format_GameMtl;
const CFormat k_Format_GameMtl =
{
  "gamemtl", kMainSections, kLtxExtensions, 0,
  CheckStart, Open, Build
};

} // namespace NXr
} // namespace NArchive
