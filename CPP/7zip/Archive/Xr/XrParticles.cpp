// XrParticles.cpp
// particles.xr: particle effects and the groups that combine them. Chunk 1 holds the version
// (UInt16 1), chunk 3 the effects and chunk 4 the groups, each as chunks 0, 1, 2, ...
//
// Effects are shown as <name>.pe and groups as <name>.pg, in the format in which the SDK's
// Particle Editor exports them and Anomaly's and OGSR's engines load loose particles. Floats
// are written exactly, and the names of the editor's parameters are added as comments.
//
// An effect stores its actions twice: as the editor's parameters, which the text shows, and
// compiled into the action list that the games run. The SDK left some bytes of that list
// uninitialized, so when an effect's actions are unchanged, its old list is kept as it is;
// otherwise the plugin compiles them, as the SDK does (XrParticleActions.cpp).

#include "StdAfx.h"

#include <string.h>

#include "CpuArch.h"

#include "Archive/IArchive.h"

#include "XrChunks.h"
#include "XrFormat.h"
#include "XrParticleActions.h"

namespace NArchive {
namespace NXr {

namespace NChunk
{
  const UInt32 kVersion = 1;
  const UInt32 kEffects = 3;
  const UInt32 kGroups = 4;
}

namespace NEffectChunk
{
  const UInt32 kVersion = 1;
  const UInt32 kName = 2;
  const UInt32 kEffectData = 3;
  const UInt32 kActionList = 4;
  const UInt32 kFlags = 5;
  const UInt32 kFrame = 6;
  const UInt32 kSprite = 7;
  const UInt32 kTimeLimit = 8;
  const UInt32 kCollision = 0x21;
  const UInt32 kVelocityScale = 0x22;
  const UInt32 kOwner = 0x23;
  const UInt32 kEditorData = 0x24;
  const UInt32 kAlignToPath = 0x25;
}

namespace NGroupChunk
{
  const UInt32 kVersion = 1;
  const UInt32 kName = 2;
  const UInt32 kFlags = 3;
  const UInt32 kEffects = 4;
  const UInt32 kTimeLimit = 5;
  const UInt32 kOwner = 6;
}

// Effect flags that decide which chunks and sections there are.
static const UInt32 kSprite = 1 << 0;
static const UInt32 kFramed = 1 << 10;
static const UInt32 kTimeLimit = 1 << 14;
static const UInt32 kAlignToPath = 1 << 15;
static const UInt32 kCollision = 1 << 16;
static const UInt32 kVelocityScale = 1 << 18;

static const CFlagName kEffectFlags[] =
{
  { 1 << 0, "sprite" },
  { 1 << 10, "framed" },
  { 1 << 11, "animated" },
  { 1 << 12, "random_frame" },
  { 1 << 13, "random_playback" },
  { 1 << 14, "time_limit" },
  { 1 << 15, "align_to_path" },
  { 1 << 16, "collision" },
  { 1 << 17, "collision_del" },
  { 1 << 18, "velocity_scale" },
  { 1 << 19, "collision_dyn" },
  { 1 << 20, "world_align" },
  { 1 << 21, "face_align" },
  { 1 << 22, "culling" },
  { 1 << 23, "cull_ccw" }
};

static const CFlagName kGroupEffectFlags[] =
{
  { 1 << 0, "deffered_stop" },
  { 1 << 1, "on_play_child" },
  { 1 << 2, "enabled" },
  { 1 << 4, "on_play_child_rewind" },
  { 1 << 5, "on_birth_child" },
  { 1 << 6, "on_dead_child" }
};

static const char * const kEffectSection = "_effect";
static const char * const kGroupSection = "_group";
static const char * const kOwnerSection = "_owner";
static const char * const kEffectExtension = ".pe";
static const char * const kGroupExtension = ".pg";

// Who made an entry in the editor and when: SoC-era files have it.
struct COwner
{
  AString CreatedBy;
  UInt32 CreatedTime;
  AString ModifiedBy;
  UInt32 ModifiedTime;
};

static bool ReadOwner(const Byte *p, size_t size, COwner &o)
{
  CByteReader reader(p, size);
  return reader.ReadStringZ(o.CreatedBy) && reader.ReadStringZ(o.ModifiedBy) && reader.ReadUInt32(o.CreatedTime)
      && reader.ReadUInt32(o.ModifiedTime) && reader.IsAtEnd();
}

static void WriteOwner(const COwner &o, UInt32 id, CByteWriter &writer)
{
  CByteWriter chunk;
  chunk.WriteStringZ(o.CreatedBy);
  chunk.WriteStringZ(o.ModifiedBy);
  chunk.WriteUInt32(o.CreatedTime);
  chunk.WriteUInt32(o.ModifiedTime);
  writer.WriteChunk(id, chunk);
}

static void OwnerToText(const COwner &o, CTextWriter &text)
{
  text.AddSection(kOwnerSection);
  text.AddKey("created_by", o.CreatedBy);
  text.AddUInt32("created_time", o.CreatedTime);
  text.AddKey("modified_by", o.ModifiedBy);
  text.AddUInt32("modified_time", o.ModifiedTime);
}

static bool OwnerFromText(const CTextSection &section, COwner &o, AString &error)
{
  CSectionReader reader(section, error);
  return reader.GetString("created_by", o.CreatedBy) && reader.GetUInt32("created_time", o.CreatedTime)
      && reader.GetString("modified_by", o.ModifiedBy) && reader.GetUInt32("modified_time", o.ModifiedTime)
      && reader.Finish();
}

static bool ReadFloats(const Byte *p, size_t size, float *values, unsigned num)
{
  CByteReader reader(p, size);
  for (unsigned i = 0; i < num; i++)
    if (!reader.ReadFloat(values[i]))
      return false;
  return reader.IsAtEnd();
}

static void WriteFloatsChunk(CByteWriter &writer, UInt32 id, const float *values, unsigned num)
{
  CByteWriter chunk;
  for (unsigned i = 0; i < num; i++)
    chunk.WriteFloat(values[i]);
  writer.WriteChunk(id, chunk);
}

static AString FormatFloats(const float *values, unsigned num)
{
  AString s;
  for (unsigned i = 0; i < num; i++)
  {
    if (i != 0)
      s += ", ";
    s += FormatFloat(values[i]);
  }
  return s;
}

static bool ParseFloats(const AString &s, float *values, unsigned num)
{
  unsigned n = 0;
  int start = 0;
  for (;;)
  {
    const int comma = s.Find(',', (unsigned)start);
    AString part = s.Mid((unsigned)start, (unsigned)((comma < 0 ? (int)s.Len() : comma) - start));
    part.Trim();
    if (n == num || !ParseFloat(part, values[n]))
      return false;
    n++;
    if (comma < 0)
      return n == num;
    start = comma + 1;
  }
}

static bool GetFloats(CSectionReader &reader, const char *key, float *values, unsigned num, AString &error)
{
  AString s;
  if (!reader.GetString(key, s))
    return false;
  if (ParseFloats(s, values, num))
    return true;
  error = key;
  error += num == 2 ? " must be two numbers: x, y" : " must be three numbers: x, y, z";
  return false;
}

static AString FormatInt32(Int32 v)
{
  AString s;
  if (v < 0)
    s += '-';
  s.Add_UInt32(v < 0 ? 0u - (UInt32)v : (UInt32)v);
  return s;
}

static bool GetInt32(CSectionReader &reader, const char *key, Int32 &value, AString &error)
{
  AString s;
  if (!reader.GetString(key, s))
    return false;
  if (ParseInt32(s, value))
    return true;
  error = key;
  error += " must be a whole number";
  return false;
}

// The sections of a text must be (required), the optional owner, and those of actions.
static bool CheckSectionsOf(const CText &text, const AStringVector &required, bool actions, AString &error)
{
  FOR_VECTOR (i, text.Sections)
  {
    const AString &name = text.Sections[i].Name;
    bool known = name.IsEqualTo_Ascii_NoCase(kOwnerSection) || (actions && IsActionSection(name));
    FOR_VECTOR (k, required)
      if (name.IsEqualTo_Ascii_NoCase(required[k]))
        known = true;
    if (!known)
    {
      SetLineError(error, text.Sections[i].Line, actions
          ? "unknown section, or one that the effect's flags don't use"
          : "unknown section");
      return false;
    }
  }
  FOR_VECTOR (k, required)
  {
    if (!text.FindSection(required[k]))
    {
      error = "missing section [";
      error += required[k];
      error += ']';
      return false;
    }
  }
  return true;
}

// --- Effects ----------------------------------------------------------------------------

struct CEffect
{
  UInt16 Version;
  AString Name;
  UInt32 MaxParticles;
  UInt32 Flags;
  AString Shader;
  AString Texture;
  float FrameFloats[4]; // tex_size x, y, reserved x, y
  Int32 FrameDimX;
  Int32 FrameCount;
  float FrameSpeed;
  float TimeLimit;
  float Collision[3];
  float VelocityScale[3];
  float AlignToPath[3];
  bool HasOwner;
  bool OwnerEarly;      // the owner chunk follows the name, not the other chunks
  COwner Owner;
  CObjectVector<CParticleAction> Actions;
  CByteBuffer ActionList;  // as read
  CByteBuffer EditorData;  // as read
};

static bool GetEffectName(const Byte *record, size_t size, AString &name)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks) || chunks.Size() < 2 || chunks[1].Id != NEffectChunk::kName)
    return false;
  CByteReader reader(record + chunks[1].Offset, chunks[1].Size);
  return reader.ReadStringZ(name) && reader.IsAtEnd() && !name.IsEmpty();
}

// Only the layout the SDK writes: the chunks in its order, those of the flags present.
static bool ParseEffect(const Byte *record, size_t size, CEffect &e)
{
  CRecordVector<CChunk> c;
  if (!ReadChunks(record, size, c) || !GetEffectName(record, size, e.Name) || c[0].Id != NEffectChunk::kVersion
      || c[0].Size != 2)
    return false;
  e.Version = GetUi16(record + c[0].Offset);
  unsigned k = 2;
  e.HasOwner = e.OwnerEarly = (k < c.Size() && c[k].Id == NEffectChunk::kOwner);
  if (e.OwnerEarly)
  {
    if (!ReadOwner(record + c[k].Offset, c[k].Size, e.Owner))
      return false;
    k++;
  }
  if (k + 3 > c.Size() || c[k].Id != NEffectChunk::kEffectData || c[k].Size != 4
      || c[k + 1].Id != NEffectChunk::kActionList || c[k + 2].Id != NEffectChunk::kFlags || c[k + 2].Size != 4)
    return false;
  e.MaxParticles = GetUi32(record + c[k].Offset);
  e.ActionList.CopyFrom(record + c[k + 1].Offset, c[k + 1].Size);
  e.Flags = GetUi32(record + c[k + 2].Offset);
  k += 3;

  // Each optional chunk is there if and only if its flag is set.
  struct
  {
    UInt32 Flag;
    UInt32 Id;
  } const optional[] =
  {
    { kSprite, NEffectChunk::kSprite },
    { kFramed, NEffectChunk::kFrame },
    { kTimeLimit, NEffectChunk::kTimeLimit },
    { kCollision, NEffectChunk::kCollision },
    { kVelocityScale, NEffectChunk::kVelocityScale },
    { kAlignToPath, NEffectChunk::kAlignToPath }
  };
  for (unsigned i = 0; i < Z7_ARRAY_SIZE(optional); i++)
  {
    if (!(e.Flags & optional[i].Flag))
      continue;
    if (k >= c.Size() || c[k].Id != optional[i].Id)
      return false;
    const Byte *p = record + c[k].Offset;
    const size_t n = c[k].Size;
    bool ok = true;
    switch (optional[i].Id)
    {
      case NEffectChunk::kSprite:
      {
        CByteReader reader(p, n);
        ok = reader.ReadStringZ(e.Shader) && reader.ReadStringZ(e.Texture) && reader.IsAtEnd();
        break;
      }
      case NEffectChunk::kFrame:
        ok = (n == 28);
        if (ok)
        {
          memcpy(e.FrameFloats, p, 16);
          e.FrameDimX = (Int32)GetUi32(p + 16);
          e.FrameCount = (Int32)GetUi32(p + 20);
          memcpy(&e.FrameSpeed, p + 24, 4);
        }
        break;
      case NEffectChunk::kTimeLimit:     ok = ReadFloats(p, n, &e.TimeLimit, 1); break;
      case NEffectChunk::kCollision:     ok = ReadFloats(p, n, e.Collision, 3); break;
      case NEffectChunk::kVelocityScale: ok = ReadFloats(p, n, e.VelocityScale, 3); break;
      default:                           ok = ReadFloats(p, n, e.AlignToPath, 3); break;
    }
    if (!ok)
      return false;
    k++;
  }
  if (!e.HasOwner && k < c.Size() && c[k].Id == NEffectChunk::kOwner)
  {
    if (!ReadOwner(record + c[k].Offset, c[k].Size, e.Owner))
      return false;
    e.HasOwner = true;
    k++;
  }
  if (k + 1 != c.Size() || c[k].Id != NEffectChunk::kEditorData)
    return false;
  e.EditorData.CopyFrom(record + c[k].Offset, c[k].Size);
  return ReadEditorActions(e.EditorData, e.EditorData.Size(), e.Actions);
}

static void WriteEffect(const CEffect &e, CByteBuffer &record)
{
  CByteWriter w;
  CByteWriter version, name, maxParticles, flags;
  version.WriteUInt16(e.Version);
  name.WriteStringZ(e.Name);
  maxParticles.WriteUInt32(e.MaxParticles);
  flags.WriteUInt32(e.Flags);
  w.WriteChunk(NEffectChunk::kVersion, version);
  w.WriteChunk(NEffectChunk::kName, name);
  if (e.HasOwner && e.OwnerEarly)
    WriteOwner(e.Owner, NEffectChunk::kOwner, w);
  w.WriteChunk(NEffectChunk::kEffectData, maxParticles);
  w.WriteChunk(NEffectChunk::kActionList, e.ActionList, e.ActionList.Size());
  w.WriteChunk(NEffectChunk::kFlags, flags);
  if (e.Flags & kSprite)
  {
    CByteWriter sprite;
    sprite.WriteStringZ(e.Shader);
    sprite.WriteStringZ(e.Texture);
    w.WriteChunk(NEffectChunk::kSprite, sprite);
  }
  if (e.Flags & kFramed)
  {
    CByteWriter frame;
    for (unsigned i = 0; i < 4; i++)
      frame.WriteFloat(e.FrameFloats[i]);
    frame.WriteUInt32((UInt32)e.FrameDimX);
    frame.WriteUInt32((UInt32)e.FrameCount);
    frame.WriteFloat(e.FrameSpeed);
    w.WriteChunk(NEffectChunk::kFrame, frame);
  }
  if (e.Flags & kTimeLimit)
    WriteFloatsChunk(w, NEffectChunk::kTimeLimit, &e.TimeLimit, 1);
  if (e.Flags & kCollision)
    WriteFloatsChunk(w, NEffectChunk::kCollision, e.Collision, 3);
  if (e.Flags & kVelocityScale)
    WriteFloatsChunk(w, NEffectChunk::kVelocityScale, e.VelocityScale, 3);
  if (e.Flags & kAlignToPath)
    WriteFloatsChunk(w, NEffectChunk::kAlignToPath, e.AlignToPath, 3);
  if (e.HasOwner && !e.OwnerEarly)
    WriteOwner(e.Owner, NEffectChunk::kOwner, w);
  w.WriteChunk(NEffectChunk::kEditorData, e.EditorData, e.EditorData.Size());
  w.CopyTo(record);
}

static void EffectToText(const CEffect &e, CTextWriter &text)
{
  text.AddSection(kEffectSection);
  text.AddUInt32("version", e.Version);
  text.AddUInt32("max_particles", e.MaxParticles);
  AString flags;
  flags.Add_UInt32(e.Flags);
  text.AddKey("flags", flags, FormatFlags(e.Flags, kEffectFlags, Z7_ARRAY_SIZE(kEffectFlags)));
  text.AddUInt32("action_count", e.Actions.Size());
  if (e.Flags & kSprite)
  {
    text.AddSection("sprite");
    text.AddKey("shader", e.Shader);
    text.AddKey("texture", e.Texture);
  }
  if (e.Flags & kFramed)
  {
    text.AddSection("frame");
    text.AddKey("tex_size", FormatFloats(e.FrameFloats, 2));
    text.AddKey("reserved", FormatFloats(e.FrameFloats + 2, 2));
    text.AddKey("dim_x", FormatInt32(e.FrameDimX));
    text.AddKey("frame_count", FormatInt32(e.FrameCount));
    text.AddFloat("speed", e.FrameSpeed);
  }
  if (e.Flags & kTimeLimit)
  {
    text.AddSection("timelimit");
    text.AddFloat("value", e.TimeLimit);
  }
  if (e.Flags & kCollision)
  {
    text.AddSection("collision");
    text.AddFloat("one_minus_friction", e.Collision[0]);
    text.AddFloat("collide_resilence", e.Collision[1]);
    text.AddFloat("collide_sqr_cutoff", e.Collision[2]);
  }
  if (e.Flags & kVelocityScale)
  {
    text.AddSection("velocity_scale");
    text.AddKey("value", FormatFloats(e.VelocityScale, 3));
  }
  if (e.Flags & kAlignToPath)
  {
    text.AddSection("align_to_path");
    text.AddKey("default_rotation", FormatFloats(e.AlignToPath, 3));
  }
  if (e.HasOwner)
    OwnerToText(e.Owner, text);
  FOR_VECTOR (i, e.Actions)
    ActionToText(e.Actions[i], i, text);
}

static bool EffectFromText(const CText &text, CEffect &e, AString &error)
{
  const CTextSection *main = text.FindSection(kEffectSection);
  if (!main)
  {
    error = "missing section [_effect]";
    return false;
  }
  UInt32 version, numActions;
  {
    CSectionReader reader(*main, error);
    if (!reader.GetUInt32("version", version) || !reader.GetUInt32("max_particles", e.MaxParticles)
        || !reader.GetFlags("flags", kEffectFlags, Z7_ARRAY_SIZE(kEffectFlags), e.Flags)
        || !reader.GetUInt32("action_count", numActions) || !reader.Finish())
      return false;
  }
  if (version > 0xFFFF)
  {
    error = "version must be from 0 to 65535";
    return false;
  }
  e.Version = (UInt16)version;

  AStringVector required;
  required.Add(AString(kEffectSection));
  if (e.Flags & kSprite)         required.Add(AString("sprite"));
  if (e.Flags & kFramed)         required.Add(AString("frame"));
  if (e.Flags & kTimeLimit)      required.Add(AString("timelimit"));
  if (e.Flags & kCollision)      required.Add(AString("collision"));
  if (e.Flags & kVelocityScale)  required.Add(AString("velocity_scale"));
  if (e.Flags & kAlignToPath)    required.Add(AString("align_to_path"));
  if (!CheckSectionsOf(text, required, true, error))
    return false;

  if (e.Flags & kSprite)
  {
    CSectionReader reader(*text.FindSection("sprite"), error);
    if (!reader.GetString("shader", e.Shader) || !reader.GetString("texture", e.Texture) || !reader.Finish())
      return false;
  }
  if (e.Flags & kFramed)
  {
    CSectionReader reader(*text.FindSection("frame"), error);
    if (!GetFloats(reader, "tex_size", e.FrameFloats, 2, error) || !GetFloats(reader, "reserved", e.FrameFloats + 2, 2, error)
        || !GetInt32(reader, "dim_x", e.FrameDimX, error) || !GetInt32(reader, "frame_count", e.FrameCount, error)
        || !reader.GetFloat("speed", e.FrameSpeed) || !reader.Finish())
      return false;
  }
  if (e.Flags & kTimeLimit)
  {
    CSectionReader reader(*text.FindSection("timelimit"), error);
    if (!reader.GetFloat("value", e.TimeLimit) || !reader.Finish())
      return false;
  }
  if (e.Flags & kCollision)
  {
    CSectionReader reader(*text.FindSection("collision"), error);
    if (!reader.GetFloat("one_minus_friction", e.Collision[0]) || !reader.GetFloat("collide_resilence", e.Collision[1])
        || !reader.GetFloat("collide_sqr_cutoff", e.Collision[2]) || !reader.Finish())
      return false;
  }
  if (e.Flags & kVelocityScale)
  {
    CSectionReader reader(*text.FindSection("velocity_scale"), error);
    if (!GetFloats(reader, "value", e.VelocityScale, 3, error) || !reader.Finish())
      return false;
  }
  if (e.Flags & kAlignToPath)
  {
    CSectionReader reader(*text.FindSection("align_to_path"), error);
    if (!GetFloats(reader, "default_rotation", e.AlignToPath, 3, error) || !reader.Finish())
      return false;
  }
  const CTextSection *owner = text.FindSection(kOwnerSection);
  e.HasOwner = (owner != NULL);
  if (owner && !OwnerFromText(*owner, e.Owner, error))
    return false;

  e.Actions.Clear();
  for (UInt32 i = 0; i < numActions; i++)
    if (!ActionFromText(text, i, e.Actions.AddNew(), error))
      return false;
  // Sections of actions beyond action_count would be lost.
  FOR_VECTOR (i, text.Sections)
  {
    const AString &name = text.Sections[i].Name;
    if (!IsActionSection(name))
      continue;
    const char *digits = name.Ptr(name.IsPrefixedBy_Ascii_NoCase("action_") ? 7 : 14);
    UInt32 index = 0;
    for (unsigned d = 0; d < 4 && digits[d] >= '0' && digits[d] <= '9'; d++)
      index = index * 10 + (UInt32)(digits[d] - '0');
    if (index >= numActions)
    {
      SetLineError(error, text.Sections[i].Line, "a section of an action beyond action_count");
      return false;
    }
  }
  return true;
}

/*
  Builds an effect from its text. (templ) is the effect the text replaces, or empty: its owner
  chunk keeps its place, and its action list is kept if the actions are the same.
*/
static bool CompileEffect(const AString &name, const CText &text, const CByteBuffer &templ, CByteBuffer &record,
    AString &error)
{
  CEffect e;
  e.Name = name;
  if (!EffectFromText(text, e, error))
    return false;
  CByteWriter editorData;
  WriteEditorActions(e.Actions, editorData);
  editorData.CopyTo(e.EditorData);

  CEffect t;
  const bool useTemplate = ParseEffect(templ, templ.Size(), t);
  e.OwnerEarly = useTemplate && t.HasOwner && t.OwnerEarly;
  if (useTemplate && t.EditorData == e.EditorData)
    e.ActionList = t.ActionList;
  else
  {
    CByteWriter compiled;
    CompileActions(e.Actions, compiled);
    compiled.CopyTo(e.ActionList);
  }
  WriteEffect(e, record);
  return true;
}

// --- Groups -----------------------------------------------------------------------------

struct CGroupEffect
{
  AString Effect;
  AString OnPlay;
  AString OnBirth;
  AString OnDeath;
  float Time0;
  float Time1;
  UInt32 Flags;
};

struct CGroup
{
  UInt16 Version;
  AString Name;
  UInt32 Flags;
  CObjectVector<CGroupEffect> Effects;
  float TimeLimit;
  bool HasOwner;
  COwner Owner;
};

static bool GetGroupName(const Byte *record, size_t size, AString &name)
{
  return GetEffectName(record, size, name); // the name is chunk 2 in both
}

static bool ParseGroup(const Byte *record, size_t size, CGroup &g)
{
  CRecordVector<CChunk> c;
  if (!ReadChunks(record, size, c) || !GetGroupName(record, size, g.Name) || (c.Size() != 5 && c.Size() != 6)
      || c[0].Id != NGroupChunk::kVersion || c[0].Size != 2 || c[2].Id != NGroupChunk::kFlags || c[2].Size != 4
      || c[3].Id != NGroupChunk::kEffects || c[4].Id != NGroupChunk::kTimeLimit
      || !ReadFloats(record + c[4].Offset, c[4].Size, &g.TimeLimit, 1))
    return false;
  g.Version = GetUi16(record + c[0].Offset);
  g.Flags = GetUi32(record + c[2].Offset);
  g.HasOwner = (c.Size() == 6);
  if (g.HasOwner && (c[5].Id != NGroupChunk::kOwner || !ReadOwner(record + c[5].Offset, c[5].Size, g.Owner)))
    return false;

  CByteReader reader(record + c[3].Offset, c[3].Size);
  UInt32 count;
  if (!reader.ReadUInt32(count))
    return false;
  g.Effects.Clear();
  for (UInt32 i = 0; i < count; i++)
  {
    CGroupEffect &ge = g.Effects.AddNew();
    if (!reader.ReadStringZ(ge.Effect) || !reader.ReadStringZ(ge.OnPlay) || !reader.ReadStringZ(ge.OnBirth)
        || !reader.ReadStringZ(ge.OnDeath) || !reader.ReadFloat(ge.Time0) || !reader.ReadFloat(ge.Time1)
        || !reader.ReadUInt32(ge.Flags))
      return false;
  }
  return reader.IsAtEnd();
}

static void WriteGroup(const CGroup &g, CByteBuffer &record)
{
  CByteWriter version, name, flags, effects, timeLimit;
  version.WriteUInt16(g.Version);
  name.WriteStringZ(g.Name);
  flags.WriteUInt32(g.Flags);
  effects.WriteUInt32(g.Effects.Size());
  FOR_VECTOR (i, g.Effects)
  {
    const CGroupEffect &ge = g.Effects[i];
    effects.WriteStringZ(ge.Effect);
    effects.WriteStringZ(ge.OnPlay);
    effects.WriteStringZ(ge.OnBirth);
    effects.WriteStringZ(ge.OnDeath);
    effects.WriteFloat(ge.Time0);
    effects.WriteFloat(ge.Time1);
    effects.WriteUInt32(ge.Flags);
  }
  timeLimit.WriteFloat(g.TimeLimit);
  CByteWriter w;
  w.WriteChunk(NGroupChunk::kVersion, version);
  w.WriteChunk(NGroupChunk::kName, name);
  w.WriteChunk(NGroupChunk::kFlags, flags);
  w.WriteChunk(NGroupChunk::kEffects, effects);
  w.WriteChunk(NGroupChunk::kTimeLimit, timeLimit);
  if (g.HasOwner)
    WriteOwner(g.Owner, NGroupChunk::kOwner, w);
  w.CopyTo(record);
}

static AString GroupEffectSection(unsigned index)
{
  char s[16];
  s[0] = (char)('0' + index / 1000 % 10);
  s[1] = (char)('0' + index / 100 % 10);
  s[2] = (char)('0' + index / 10 % 10);
  s[3] = (char)('0' + index % 10);
  s[4] = 0;
  AString name("effect_");
  name += s;
  return name;
}

static void GroupToText(const CGroup &g, CTextWriter &text)
{
  text.AddSection(kGroupSection);
  text.AddUInt32("version", g.Version);
  text.AddUInt32("flags", g.Flags);
  text.AddUInt32("effects_count", g.Effects.Size());
  text.AddFloat("timelimit", g.TimeLimit);
  if (g.HasOwner)
    OwnerToText(g.Owner, text);
  FOR_VECTOR (i, g.Effects)
  {
    const CGroupEffect &ge = g.Effects[i];
    text.AddSection(GroupEffectSection(i));
    text.AddKey("effect_name", ge.Effect);
    text.AddKey("on_play_child", ge.OnPlay);
    text.AddKey("on_birth_child", ge.OnBirth);
    text.AddKey("on_death_child", ge.OnDeath);
    text.AddFloat("time0", ge.Time0);
    text.AddFloat("time1", ge.Time1);
    AString flags;
    flags.Add_UInt32(ge.Flags);
    text.AddKey("flags", flags, FormatFlags(ge.Flags, kGroupEffectFlags, Z7_ARRAY_SIZE(kGroupEffectFlags)));
  }
}

static bool GroupFromText(const AString &name, const CText &text, CGroup &g, AString &error)
{
  const CTextSection *main = text.FindSection(kGroupSection);
  if (!main)
  {
    error = "missing section [_group]";
    return false;
  }
  g.Name = name;
  UInt32 version, count;
  {
    CSectionReader reader(*main, error);
    if (!reader.GetUInt32("version", version) || !reader.GetUInt32("flags", g.Flags)
        || !reader.GetUInt32("effects_count", count) || !reader.GetFloat("timelimit", g.TimeLimit) || !reader.Finish())
      return false;
  }
  if (version > 0xFFFF)
  {
    error = "version must be from 0 to 65535";
    return false;
  }
  g.Version = (UInt16)version;
  if (count > text.Sections.Size())
  {
    error = "effects_count is larger than the number of [effect_NNNN] sections";
    return false;
  }

  AStringVector required;
  required.Add(AString(kGroupSection));
  for (UInt32 i = 0; i < count; i++)
    required.Add(GroupEffectSection(i));
  if (!CheckSectionsOf(text, required, false, error))
    return false;
  const CTextSection *owner = text.FindSection(kOwnerSection);
  g.HasOwner = (owner != NULL);
  if (owner && !OwnerFromText(*owner, g.Owner, error))
    return false;

  g.Effects.Clear();
  for (UInt32 i = 0; i < count; i++)
  {
    CGroupEffect &ge = g.Effects.AddNew();
    CSectionReader reader(*text.FindSection(required[i + 1]), error);
    if (!reader.GetString("effect_name", ge.Effect) || !reader.GetString("on_play_child", ge.OnPlay)
        || !reader.GetString("on_birth_child", ge.OnBirth) || !reader.GetString("on_death_child", ge.OnDeath)
        || !reader.GetFloat("time0", ge.Time0) || !reader.GetFloat("time1", ge.Time1)
        || !reader.GetFlags("flags", kGroupEffectFlags, Z7_ARRAY_SIZE(kGroupEffectFlags), ge.Flags) || !reader.Finish())
      return false;
  }
  return true;
}

// --- The kind ---------------------------------------------------------------------------

static const Byte kFileStart[] = { 1, 0, 0, 0, 2, 0, 0, 0, 1, 0 };

static UInt32 CheckStart(const Byte *p, size_t size)
{
  const size_t n = size < sizeof(kFileStart) ? size : sizeof(kFileStart);
  if (n == 0 || memcmp(p, kFileStart, n) != 0)
    return k_IsArc_Res_NO;
  size_t pos = sizeof(kFileStart);
  for (UInt32 id = NChunk::kEffects; id <= NChunk::kGroups; id++)
  {
    if (size - pos < kChunkHeaderSize)
      return k_IsArc_Res_NEED_MORE;
    if (GetUi32(p + pos) != id)
      return k_IsArc_Res_NO;
    const size_t chunkSize = GetUi32(p + pos + 4);
    pos += kChunkHeaderSize;
    // The first effect or group starts with its version chunk.
    if (chunkSize >= 2 * kChunkHeaderSize && size - pos >= 2 * kChunkHeaderSize
        && (GetUi32(p + pos) != 0 || GetUi32(p + pos + 8) != 1 || GetUi32(p + pos + 12) != 2))
      return k_IsArc_Res_NO;
    if (chunkSize > size - pos)
      return k_IsArc_Res_NEED_MORE;
    pos += chunkSize;
  }
  return pos == size ? k_IsArc_Res_YES : k_IsArc_Res_NO;
}

static bool ReadList(const Byte *p, const CChunk &list, CObjectVector<CByteBuffer> &records)
{
  CRecordVector<CChunk> items;
  if (!ReadChunks(p + list.Offset, list.Size, items) || !IsNumberedList(items))
    return false;
  FOR_VECTOR (i, items)
    records.AddNew().CopyFrom(p + list.Offset + items[i].Offset, items[i].Size);
  return true;
}

static bool ToText(bool isGroup, const CByteBuffer &record, CByteBuffer &text)
{
  CTextWriter writer;
  if (isGroup)
  {
    CGroup g;
    if (!ParseGroup(record, record.Size(), g))
      return false;
    GroupToText(g, writer);
  }
  else
  {
    CEffect e;
    if (!ParseEffect(record, record.Size(), e))
      return false;
    EffectToText(e, writer);
  }
  writer.CopyTo(text);
  return true;
}

static bool FromText(bool isGroup, const AString &name, const CText &text, const CByteBuffer &templ,
    CByteBuffer &record, AString &error)
{
  if (!isGroup)
    return CompileEffect(name, text, templ, record, error);
  CGroup g;
  if (!GroupFromText(name, text, g, error))
    return false;
  WriteGroup(g, record);
  return true;
}

static bool Open(const Byte *p, size_t size, CObjectVector<CEntry> &entries)
{
  entries.Clear();
  CRecordVector<CChunk> top;
  if (CheckStart(p, size) != k_IsArc_Res_YES || !ReadChunks(p, size, top) || top.Size() != 3)
    return false;
  CObjectVector<CByteBuffer> lists[2];
  if (!ReadList(p, top[1], lists[0]) || !ReadList(p, top[2], lists[1]))
    return false;
  for (unsigned g = 0; g < 2; g++)
  {
    FOR_VECTOR (i, lists[g])
    {
      CEntry &entry = entries.AddNew();
      entry.Record = lists[g][i];
      entry.Extension = g ? kGroupExtension : kEffectExtension;
      if (!GetEffectName(entry.Record, entry.Record.Size(), entry.Name))
        return false;
      // Only text that compiles back to the same bytes is shown.
      entry.Raw = !ToText(g != 0, entry.Record, entry.Text);
      if (!entry.Raw)
      {
        CText text;
        AString error;
        CByteBuffer compiled;
        entry.Raw = !ParseTextFile(entry.Text, entry.Text.Size(), text, error)
            || !FromText(g != 0, entry.Name, text, entry.Record, compiled, error) || !(compiled == entry.Record);
      }
      if (entry.Raw)
        entry.Text.Free();
    }
  }
  return true;
}

static HRESULT Build(const CObjectVector<CNewEntry> &entries, const CByteBuffer * /* oldFile */, CByteBuffer &file,
    CBuildError &error)
{
  CByteWriter lists[2];
  unsigned counts[2] = { 0, 0 };
  FOR_VECTOR (i, entries)
  {
    const CNewEntry &entry = entries[i];
    const unsigned g = (entry.Extension == kGroupExtension) ? 1 : 0;
    CByteBuffer record;
    if (entry.Kept || entry.Raw)
    {
      AString inside;
      if (!GetEffectName(entry.Record, entry.Record.Size(), inside))
        return error.Set(i, AString(g ? "not a particle group" : "not a particle effect"));
      if (inside != entry.Name)
        return error.Set(i, AString("the name inside differs from the file name"), k_hres_BadName);
      record = entry.Record;
    }
    else
    {
      CText text;
      AString message;
      if (!ParseTextFile(entry.Text, entry.Text.Size(), text, message)
          || !FromText(g != 0, entry.Name, text, entry.Template, record, message))
        return error.Set(i, message);
    }
    lists[g].WriteChunk(counts[g]++, record, record.Size());
  }

  CByteWriter version;
  version.WriteUInt16(1);
  CByteWriter writer;
  writer.WriteChunk(NChunk::kVersion, version);
  writer.WriteChunk(NChunk::kEffects, lists[0]);
  writer.WriteChunk(NChunk::kGroups, lists[1]);
  writer.CopyTo(file);
  return S_OK;
}

static const char * const kMainSections[] = { kEffectSection, kGroupSection, NULL };
static const char * const kExtensions[] = { kEffectExtension, kGroupExtension, NULL };

extern const CFormat k_Format_Particles;
const CFormat k_Format_Particles =
{
  "particles", kMainSections, kExtensions, 0,
  CheckStart, Open, Build
};

} // namespace NXr
} // namespace NArchive
