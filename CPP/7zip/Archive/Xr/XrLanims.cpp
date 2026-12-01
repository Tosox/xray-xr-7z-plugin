// XrLanims.cpp
// lanims.xr: light animations, colors over time for lamps and effects. Chunk 0 holds the version
// (UInt16 1), chunk 1 the list of animations as chunks 0, 1, 2, ... Each animation has chunk 1
// (name, float fps, UInt32 frame count) and chunk 2 (UInt32 count, then frame and color pairs).

#include "StdAfx.h"

#include <string.h>

#include "CpuArch.h"

#include "Archive/IArchive.h"

#include "XrChunks.h"
#include "XrFormat.h"

namespace NArchive {
namespace NXr {

// Version 0 files store colors in another byte order; no game ships one.
static const UInt16 kVersion = 1;

namespace NChunk
{
  const UInt32 kVersion = 0;
  const UInt32 kList = 1;
  const UInt32 kCommon = 1;
  const UInt32 kKeys = 2;
}

static const char * const kSection = "light_animation";
static const char * const kKeysSection = "keys";

static bool GetName(const Byte *record, size_t size, AString &name)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks) || chunks.IsEmpty() || chunks[0].Id != NChunk::kCommon)
    return false;
  CByteReader reader(record + chunks[0].Offset, chunks[0].Size);
  return reader.ReadStringZ(name) && !name.IsEmpty();
}

// The animations in the list chunk, which must be numbered.
static bool ReadList(const Byte *p, size_t size, CRecordVector<CChunk> &items)
{
  if (!ReadChunks(p, size, items) || !IsNumberedList(items))
    return false;
  FOR_VECTOR (i, items)
  {
    AString name;
    if (!GetName(p + items[i].Offset, items[i].Size, name))
      return false;
  }
  return true;
}

static const size_t kHeaderSize = kChunkHeaderSize + 2 + kChunkHeaderSize;

static UInt32 CheckStart(const Byte *p, size_t size)
{
  // The version chunk, then the header of the list chunk.
  static const Byte kVersionChunk[] = { 0, 0, 0, 0, 2, 0, 0, 0, kVersion, 0, NChunk::kList, 0, 0, 0 };
  const size_t n = size < sizeof(kVersionChunk) ? size : sizeof(kVersionChunk);
  if (n == 0 || memcmp(p, kVersionChunk, n) != 0)
    return k_IsArc_Res_NO;
  if (size < kHeaderSize)
    return k_IsArc_Res_NEED_MORE;
  const size_t listSize = GetUi32(p + kHeaderSize - 4);
  if (listSize > size - kHeaderSize)
    return k_IsArc_Res_NEED_MORE;
  if (listSize != size - kHeaderSize)
    return k_IsArc_Res_NO;
  CRecordVector<CChunk> items;
  return ReadList(p + kHeaderSize, listSize, items) ? k_IsArc_Res_YES : k_IsArc_Res_NO;
}

static bool Split(const Byte *p, size_t size, CObjectVector<CByteBuffer> &records)
{
  records.Clear();
  CRecordVector<CChunk> items;
  if (CheckStart(p, size) != k_IsArc_Res_YES || !ReadList(p + kHeaderSize, size - kHeaderSize, items))
    return false;
  FOR_VECTOR (i, items)
    records.AddNew().CopyFrom(p + kHeaderSize + items[i].Offset, items[i].Size);
  return true;
}

static void Join(const CObjectVector<CByteBuffer> &records, CByteBuffer &file)
{
  CByteWriter version;
  version.WriteUInt16(kVersion);
  CByteWriter list;
  FOR_VECTOR (i, records)
    list.WriteChunk(i, records[i], records[i].Size());
  CByteWriter writer;
  writer.WriteChunk(NChunk::kVersion, version);
  writer.WriteChunk(NChunk::kList, list);
  writer.CopyTo(file);
}

// Colors are D3D colors: alpha in the high byte, then red, green and blue.
static AString FormatColor(UInt32 color)
{
  AString s;
  s.Add_UInt32((color >> 16) & 0xFF);
  s += ", ";
  s.Add_UInt32((color >> 8) & 0xFF);
  s += ", ";
  s.Add_UInt32(color & 0xFF);
  s += ", ";
  s.Add_UInt32(color >> 24);
  return s;
}

static bool ParseColor(const AString &s, UInt32 &color)
{
  UInt32 parts[4];
  unsigned numParts = 0;
  int start = 0;
  for (;;)
  {
    const int comma = s.Find(',', (unsigned)start);
    AString token = s.Mid((unsigned)start, (unsigned)((comma < 0 ? (int)s.Len() : comma) - start));
    token.Trim();
    if (numParts == 4 || !ParseUInt32(token, parts[numParts]) || parts[numParts] > 0xFF)
      return false;
    numParts++;
    if (comma < 0)
      break;
    start = comma + 1;
  }
  if (numParts != 4)
    return false;
  color = (parts[3] << 24) | (parts[0] << 16) | (parts[1] << 8) | parts[2];
  return true;
}

static bool ToText(const Byte *record, size_t size, CTextWriter &text)
{
  CRecordVector<CChunk> chunks;
  if (!ReadChunks(record, size, chunks) || chunks.Size() != 2
      || chunks[0].Id != NChunk::kCommon || chunks[1].Id != NChunk::kKeys)
    return false;

  CByteReader common(record + chunks[0].Offset, chunks[0].Size);
  AString name;
  float fps;
  UInt32 frameCount;
  if (!common.ReadStringZ(name) || !common.ReadFloat(fps) || !common.ReadUInt32(frameCount) || !common.IsAtEnd())
    return false;
  text.AddSection(kSection);
  text.AddFloat("fps", fps);
  text.AddUInt32("frame_count", frameCount);

  // Keys stay in file order, which is ascending in all but a few animations of the games.
  CByteReader keys(record + chunks[1].Offset, chunks[1].Size);
  UInt32 numKeys;
  if (!keys.ReadUInt32(numKeys) || keys.GetRemaining() != (size_t)numKeys * 8)
    return false;
  text.AddSection(kKeysSection);
  for (UInt32 i = 0; i < numKeys; i++)
  {
    UInt32 frame, color;
    keys.ReadUInt32(frame);
    keys.ReadUInt32(color);
    AString key;
    key.Add_UInt32(frame);
    text.AddKey(key, FormatColor(color));
  }
  return true;
}

static bool FromText(const AString &name, const CText &text, CByteBuffer &record, AString &error)
{
  static const char * const kSections[] = { kSection, kKeysSection };
  if (!text.CheckSections(kSections, Z7_ARRAY_SIZE(kSections), error))
    return false;

  CSectionReader reader(*text.FindSection(kSection), error);
  float fps;
  UInt32 frameCount;
  if (!reader.GetFloat("fps", fps) || !reader.GetUInt32("frame_count", frameCount) || !reader.Finish())
    return false;
  CByteWriter common;
  common.WriteStringZ(name);
  common.WriteFloat(fps);
  common.WriteUInt32(frameCount);

  // Each line is "frame = red, green, blue, alpha".
  const CTextSection &keysSection = *text.FindSection(kKeysSection);
  CByteWriter keys;
  keys.WriteUInt32(keysSection.Pairs.Size());
  FOR_VECTOR (i, keysSection.Pairs)
  {
    const CTextPair &pair = keysSection.Pairs[i];
    UInt32 frame, color;
    if (!ParseUInt32(pair.Key, frame))
    {
      SetLineError(error, pair.Line, "expected a frame number before =");
      return false;
    }
    if (!ParseColor(pair.Value, color))
    {
      SetLineError(error, pair.Line, "expected red, green, blue, alpha, each from 0 to 255");
      return false;
    }
    keys.WriteUInt32(frame);
    keys.WriteUInt32(color);
  }

  CByteWriter writer;
  writer.WriteChunk(NChunk::kCommon, common);
  writer.WriteChunk(NChunk::kKeys, keys);
  writer.CopyTo(record);
  return true;
}

static const CRecordFormat kRecordFormat = { Split, Join, GetName, ToText, FromText };

static bool Open(const Byte *p, size_t size, CObjectVector<CEntry> &entries)
{
  return OpenRecords(kRecordFormat, p, size, entries);
}

static HRESULT Build(const CObjectVector<CNewEntry> &entries, const CByteBuffer * /* oldFile */, CByteBuffer &file,
    CBuildError &error)
{
  return BuildRecords(kRecordFormat, entries, file, error);
}

static const char * const kMainSections[] = { kSection, NULL };

extern const CFormat k_Format_Lanims;
const CFormat k_Format_Lanims =
{
  "lanims", kMainSections, kLtxExtensions, 0,
  CheckStart, Open, Build
};

} // namespace NXr
} // namespace NArchive
