// XrSenvironment.cpp
// senvironment.xr: the EAX sound environments that levels refer to by name. Chunks 0, 1, 2, ...
// each hold one environment: UInt32 version, the name, then the reverb parameters. All known
// files use version 4; records of other versions are shown as they are.

#include "StdAfx.h"

#include <string.h>

#include "CpuArch.h"

#include "Archive/IArchive.h"

#include "XrChunks.h"
#include "XrFormat.h"

namespace NArchive {
namespace NXr {

static const UInt32 kVersion = 4;
static const UInt32 kMaxVersion = 5; // the extended records of IX-Ray and Anomaly
static const size_t kMaxRecordSize = 1 << 12;

static const char * const kSection = "sound_environment";

// The floats of a version 4 record, in file order; then UInt32 eax_environment.
static const char * const kFloatKeys[] =
{
  "room",
  "room_hf",
  "room_rolloff_factor",
  "decay_time",
  "decay_hf_ratio",
  "reflections",
  "reflections_delay",
  "reverb",
  "reverb_delay",
  "environment_size",
  "environment_diffusion",
  "air_absorption_hf"
};

static const size_t kNumFloats = Z7_ARRAY_SIZE(kFloatKeys);

static bool GetName(const Byte *record, size_t size, AString &name)
{
  CByteReader reader(record, size);
  UInt32 version;
  if (!reader.ReadUInt32(version) || version == 0 || version > kMaxVersion || !reader.ReadStringZ(name))
    return false;
  if (name.IsEmpty())
    return false;
  for (unsigned i = 0; i < name.Len(); i++)
    if ((Byte)name[i] < 0x20 || (Byte)name[i] == 0x7F)
      return false;
  return true;
}

static UInt32 CheckStart(const Byte *p, size_t size)
{
  size_t pos = 0;
  UInt32 index = 0;
  while (pos < size)
  {
    if (size - pos < kChunkHeaderSize)
      return k_IsArc_Res_NEED_MORE;
    const UInt32 id = GetUi32(p + pos);
    const UInt32 chunkSize = GetUi32(p + pos + 4);
    if (id != index || chunkSize < 6 || chunkSize > kMaxRecordSize)
      return k_IsArc_Res_NO;
    pos += kChunkHeaderSize;
    if (chunkSize > size - pos)
    {
      // The first record is checked even if the buffer ends inside it.
      if (index == 0 && size - pos >= 4)
      {
        const UInt32 version = GetUi32(p + pos);
        if (version == 0 || version > kMaxVersion)
          return k_IsArc_Res_NO;
      }
      return k_IsArc_Res_NEED_MORE;
    }
    AString name;
    if (!GetName(p + pos, chunkSize, name))
      return k_IsArc_Res_NO;
    pos += chunkSize;
    index++;
  }
  return index != 0 ? k_IsArc_Res_YES : k_IsArc_Res_NO;
}

static bool Split(const Byte *p, size_t size, CObjectVector<CByteBuffer> &records)
{
  records.Clear();
  CRecordVector<CChunk> chunks;
  if (CheckStart(p, size) != k_IsArc_Res_YES || !ReadChunks(p, size, chunks) || !IsNumberedList(chunks))
    return false;
  FOR_VECTOR (i, chunks)
    records.AddNew().CopyFrom(p + chunks[i].Offset, chunks[i].Size);
  return true;
}

static void Join(const CObjectVector<CByteBuffer> &records, CByteBuffer &file)
{
  CByteWriter writer;
  FOR_VECTOR (i, records)
    writer.WriteChunk(i, records[i], records[i].Size());
  writer.CopyTo(file);
}

static bool ToText(const Byte *record, size_t size, CTextWriter &text)
{
  CByteReader reader(record, size);
  UInt32 version;
  AString name;
  if (!reader.ReadUInt32(version) || version != kVersion || !reader.ReadStringZ(name))
    return false;
  text.AddSection(kSection);
  for (size_t i = 0; i < kNumFloats; i++)
  {
    float f;
    if (!reader.ReadFloat(f))
      return false;
    text.AddFloat(kFloatKeys[i], f);
  }
  UInt32 environment;
  if (!reader.ReadUInt32(environment) || !reader.IsAtEnd())
    return false;
  text.AddUInt32("eax_environment", environment);
  return true;
}

static bool FromText(const AString &name, const CText &text, CByteBuffer &record, AString &error)
{
  static const char * const kSections[] = { kSection };
  if (!text.CheckSections(kSections, 1, error))
    return false;

  CSectionReader reader(*text.FindSection(kSection), error);
  CByteWriter writer;
  writer.WriteUInt32(kVersion);
  writer.WriteStringZ(name);
  for (size_t i = 0; i < kNumFloats; i++)
  {
    float f;
    if (!reader.GetFloat(kFloatKeys[i], f))
      return false;
    writer.WriteFloat(f);
  }
  UInt32 environment;
  if (!reader.GetUInt32("eax_environment", environment) || !reader.Finish())
    return false;
  writer.WriteUInt32(environment);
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

extern const CFormat k_Format_Senvironment;
const CFormat k_Format_Senvironment =
{
  "senvironment", kMainSections, kLtxExtensions, 0,
  CheckStart, Open, Build
};

} // namespace NXr
} // namespace NArchive
