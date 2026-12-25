// XrShadersXrlc.cpp
// shaders_xrlc.xr: the shaders of the SDK's level compilers (xrLC, xrDO, xrAI). The file has no
// header, just records of a fixed size: char Name[128], UInt32 flags, then three floats.

#include "StdAfx.h"

#include <math.h>
#include <string.h>

#include "CpuArch.h"

#include "Archive/IArchive.h"

#include "XrChunks.h"
#include "XrFormat.h"

namespace NArchive {
namespace NXr {

static const size_t kRecordSize = 144;
static const size_t kNameSize = 128;

static const CFlagName kFlags[] =
{
  { 1 << 0, "collision" },
  { 1 << 1, "rendering" },
  { 1 << 2, "optimize_uv" },
  { 1 << 3, "light_vertex" },
  { 1 << 4, "light_cast_shadow" },
  { 1 << 5, "light_sharp" }
};

static const char * const kSection = "shader_xrlc";

// The length of the name, or 0 if it's empty, unterminated or has control characters.
static size_t GetNameLength(const Byte *p)
{
  size_t len = 0;
  while (len < kNameSize && p[len] != 0)
  {
    if (p[len] < 0x20 || p[len] == 0x7F)
      return 0;
    len++;
  }
  return len < kNameSize ? len : 0;
}

static bool IsPlausibleFloat(const Byte *p)
{
  float f;
  memcpy(&f, p, sizeof(f));
  return isfinite(f) && fabsf(f) <= 1e6f;
}

/*
  Without a header, only the values tell these files from others: a name, flags that fit in the
  low byte (the files use bits 0 to 6), and moderate numbers.
*/
static bool IsPlausibleRecord(const Byte *p)
{
  return GetNameLength(p) != 0
      && GetUi32(p + kNameSize) <= 0xFF
      && IsPlausibleFloat(p + kNameSize + 4)
      && IsPlausibleFloat(p + kNameSize + 8)
      && IsPlausibleFloat(p + kNameSize + 12);
}

// The part of a record that the buffer holds, if the buffer ends inside it.
static bool IsPlausibleRecordStart(const Byte *p, size_t size)
{
  size_t i = 0;
  for (; i < size && i < kNameSize && p[i] != 0; i++)
    if (p[i] < 0x20 || p[i] == 0x7F)
      return false;
  if (i == 0 || (i == kNameSize))
    return false;
  return size < kNameSize + 4 || GetUi32(p + kNameSize) <= 0xFF;
}

static UInt32 CheckStart(const Byte *p, size_t size)
{
  if (size == 0)
    return k_IsArc_Res_NO;
  size_t pos = 0;
  for (; size - pos >= kRecordSize; pos += kRecordSize)
    if (!IsPlausibleRecord(p + pos))
      return k_IsArc_Res_NO;
  if (pos == size)
    return k_IsArc_Res_YES;
  return IsPlausibleRecordStart(p + pos, size - pos) ? k_IsArc_Res_NEED_MORE : k_IsArc_Res_NO;
}

static bool Split(const Byte *p, size_t size, CObjectVector<CByteBuffer> &records)
{
  records.Clear();
  if (CheckStart(p, size) != k_IsArc_Res_YES)
    return false;
  for (size_t pos = 0; pos < size; pos += kRecordSize)
    records.AddNew().CopyFrom(p + pos, kRecordSize);
  return true;
}

static void Join(const CObjectVector<CByteBuffer> &records, CByteBuffer &file)
{
  CByteWriter writer;
  FOR_VECTOR (i, records)
    writer.WriteBytes(records[i], records[i].Size());
  writer.CopyTo(file);
}

static bool GetName(const Byte *record, size_t size, AString &name)
{
  if (size != kRecordSize)
    return false;
  const size_t len = GetNameLength(record);
  if (len == 0)
    return false;
  name.SetFrom((const char *)record, (unsigned)len);
  return true;
}

static void AddFloatAt(CTextWriter &text, const char *key, const Byte *p)
{
  float f;
  memcpy(&f, p, sizeof(f));
  text.AddFloat(key, f);
}

static bool ToText(const Byte *record, size_t size, CTextWriter &text)
{
  AString name;
  if (!GetName(record, size, name))
    return false;
  text.AddSection(kSection);
  text.AddKey("flags", FormatFlags(GetUi32(record + kNameSize), kFlags, Z7_ARRAY_SIZE(kFlags)));
  AddFloatAt(text, "vert_translucency", record + kNameSize + 4);
  AddFloatAt(text, "vert_ambient", record + kNameSize + 8);
  AddFloatAt(text, "lm_density", record + kNameSize + 12);

  // Many records have leftovers of longer names after the name's zero. The compilers don't read
  // them, but they are kept, so the file stays the same.
  size_t end = kNameSize;
  while (end > name.Len() + 1 && record[end - 1] == 0)
    end--;
  if (end > name.Len() + 1)
    text.AddKey("name_padding", FormatHexBytes(record + name.Len() + 1, end - name.Len() - 1));
  return true;
}

static bool FromText(const AString &name, const CText &text, CByteBuffer &record, AString &error)
{
  static const char * const kSections[] = { kSection };
  if (!text.CheckSections(kSections, 1, error))
    return false;
  if (name.Len() >= kNameSize)
  {
    error = "the name is longer than 127 characters";
    return false;
  }

  CSectionReader reader(*text.FindSection(kSection), error);
  UInt32 flags;
  float translucency, ambient, density;
  AString paddingText;
  bool paddingDefined;
  if (!reader.GetFlags("flags", kFlags, Z7_ARRAY_SIZE(kFlags), flags)
      || !reader.GetFloat("vert_translucency", translucency)
      || !reader.GetFloat("vert_ambient", ambient)
      || !reader.GetFloat("lm_density", density)
      || !reader.GetOptString("name_padding", paddingText, paddingDefined)
      || !reader.Finish())
    return false;

  CByteBuffer padding;
  if (paddingDefined && !ParseHexBytes(paddingText, padding))
  {
    error = "name_padding must be hex bytes";
    return false;
  }
  if (name.Len() + 1 + padding.Size() > kNameSize)
  {
    error = "name_padding doesn't fit after the name";
    return false;
  }

  Byte nameField[kNameSize];
  memset(nameField, 0, sizeof(nameField));
  memcpy(nameField, name.Ptr(), name.Len());
  if (padding.Size() != 0) // an empty buffer is a null pointer, which memcpy() mustn't get
    memcpy(nameField + name.Len() + 1, padding, padding.Size());

  CByteWriter writer;
  writer.WriteBytes(nameField, sizeof(nameField));
  writer.WriteUInt32(flags);
  writer.WriteFloat(translucency);
  writer.WriteFloat(ambient);
  writer.WriteFloat(density);
  writer.CopyTo(record);
  // Files are recognized by plausible records only, so others wouldn't open again.
  if (!IsPlausibleRecord(record))
  {
    error = "the numbers must be finite and at most 1e6, and the flags at most 0xFF";
    return false;
  }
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

extern const CFormat k_Format_ShadersXrlc;
const CFormat k_Format_ShadersXrlc =
{
  "shaders_xrlc", kMainSections, kLtxExtensions, kNameSize - 1,
  CheckStart, Open, Build
};

} // namespace NXr
} // namespace NArchive
