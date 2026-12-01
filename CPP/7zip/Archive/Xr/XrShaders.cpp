// XrShaders.cpp
// shaders.xr: the render shaders. Chunk 0 holds the constants and chunk 1 the matrices, each a
// sequence of name and values; chunk 2 the blenders as chunks 0, 1, 2, ...; chunk 3 the blender
// names again (UInt32 count, then the names), which the SDK's Shader Editor reads.
//
// A blender is a header (class, name, computer, time, version) followed by a list of typed
// properties, each "UInt32 type, name, value". The engine reads the properties of each class in
// a fixed order, so the text keeps them all, in order, with their types.
//
// The SDK wrote names into fixed-size buffers without clearing them first, so most of them have
// leftovers of older names after their zero. The text leaves them out; when a blender's text
// replaces the blender, its old record supplies them again (CNewEntry::Template).

#include "StdAfx.h"

#include <string.h>

#include "CpuArch.h"

#include "Archive/IArchive.h"

#include "XrChunks.h"
#include "XrFormat.h"

namespace NArchive {
namespace NXr {

namespace NChunk
{
  const UInt32 kConstants = 0;
  const UInt32 kMatrices = 1;
  const UInt32 kBlenders = 2;
  const UInt32 kNames = 3;
}

namespace NProp
{
  const UInt32 kMarker = 0;
  const UInt32 kMatrix = 1;
  const UInt32 kConstant = 2;
  const UInt32 kTexture = 3;
  const UInt32 kInteger = 4;
  const UInt32 kFloat = 5;
  const UInt32 kBool = 6;
  const UInt32 kToken = 7;
}

// The property types the blenders use, by type number.
static const char * const kTypeNames[] = { "marker", "matrix", "constant", "texture", "integer", "float", "bool", "token" };
static const unsigned kNumTypes = Z7_ARRAY_SIZE(kTypeNames);

static const size_t kDescSize = 176;     // CBlender_DESC: class, name, computer, time, version, padding
static const size_t kClassSize = 8;
static const size_t kBlenderNameSize = 128;
static const size_t kComputerSize = 32;
static const size_t kString64 = 64;
static const size_t kTokenItemSize = 4 + kString64;
static const size_t kConstantSize = 4 * 20; // four waveforms
static const size_t kMatrixSize = 8 + 5 * 20; // mode, tcm, five waveforms

static const char * const kConstantsPrefix = "constants\\";
static const char * const kMatricesPrefix = "matrices\\";
static const char * const kBlendersPrefix = "blenders\\";

static const char * const kBlenderSection = "blender";
static const char * const kPropertiesSection = "properties";
static const char * const kConstantSection = "constant";
static const char * const kMatrixSection = "matrix";

enum EGroup
{
  kGroup_Constant,
  kGroup_Matrix,
  kGroup_Blender,
  kNumGroups
};

static const char * const kGroupPrefixes[kNumGroups] = { kConstantsPrefix, kMatricesPrefix, kBlendersPrefix };

static bool GetGroup(const AString &name, EGroup &group, AString &shortName)
{
  for (unsigned i = 0; i < kNumGroups; i++)
  {
    if (name.IsPrefixedBy_Ascii_NoCase(kGroupPrefixes[i]))
    {
      group = (EGroup)i;
      shortName = name.Ptr(MyStringLen(kGroupPrefixes[i]));
      return !shortName.IsEmpty();
    }
  }
  return false;
}

// --- Fixed-size strings -----------------------------------------------------------------

static bool ReadFixedString(const Byte *p, size_t size, AString &s)
{
  const Byte *end = (const Byte *)memchr(p, 0, size);
  if (!end)
    return false;
  s.SetFrom((const char *)p, (unsigned)(end - p));
  return true;
}

// Writes over the old contents of the buffer, as the SDK did; bytes after the zero stay.
static bool WriteFixedString(Byte *p, size_t size, const AString &s)
{
  if (s.Len() >= size)
    return false;
  memcpy(p, s.Ptr(), s.Len() + 1);
  return true;
}

// --- Waveforms, constants and matrices --------------------------------------------------

static const char * const kFunctions[] = { "constant", "sin", "triangle", "square", "sawtooth", "inv_sawtooth" };

// "function, offset, amplitude, phase, frequency": y = offset + amplitude * f((time + phase) * frequency)
static AString FormatWave(const Byte *p)
{
  const UInt32 f = GetUi32(p);
  AString s;
  if (f < Z7_ARRAY_SIZE(kFunctions))
    s = kFunctions[f];
  else
    s.Add_UInt32(f);
  for (unsigned i = 0; i < 4; i++)
  {
    float v;
    memcpy(&v, p + 4 + 4 * i, 4);
    s += ", ";
    s += FormatFloat(v);
  }
  return s;
}

static bool SplitList(const AString &s, AStringVector &parts)
{
  parts.Clear();
  int start = 0;
  for (;;)
  {
    const int comma = s.Find(',', (unsigned)start);
    AString part = s.Mid((unsigned)start, (unsigned)((comma < 0 ? (int)s.Len() : comma) - start));
    part.Trim();
    parts.Add(part);
    if (comma < 0)
      return true;
    start = comma + 1;
  }
}

static bool ParseNamedNumber(const AString &s, const char * const *names, unsigned numNames, UInt32 &value)
{
  for (unsigned i = 0; i < numNames; i++)
  {
    if (s.IsEqualTo_Ascii_NoCase(names[i]))
    {
      value = i;
      return true;
    }
  }
  return ParseUInt32(s, value);
}

static bool ParseWave(const AString &s, CByteWriter &writer)
{
  AStringVector parts;
  SplitList(s, parts);
  UInt32 f;
  if (parts.Size() != 5 || !ParseNamedNumber(parts[0], kFunctions, Z7_ARRAY_SIZE(kFunctions), f))
    return false;
  writer.WriteUInt32(f);
  for (unsigned i = 1; i < 5; i++)
  {
    float v;
    if (!ParseFloat(parts[i], v))
      return false;
    writer.WriteFloat(v);
  }
  return true;
}

static const char * const kConstantKeys[] = { "r", "g", "b", "a" };
static const char * const kMatrixWaveKeys[] = { "scale_u", "scale_v", "rotate", "scroll_u", "scroll_v" };
static const char * const kMatrixModes[] = { "programmable", "tcm", "s_refl", "c_refl", "detail" };
static const CFlagName kTcmFlags[] = { { 1 << 0, "scale" }, { 1 << 1, "rotate" }, { 1 << 2, "scroll" } };

static const char * const kWaveHelp = "function, offset, amplitude, phase, frequency";

// A constant or matrix record: its name, then its values.
static bool SplitNamed(const Byte *record, size_t size, size_t dataSize, AString &name)
{
  CByteReader reader(record, size);
  return reader.ReadStringZ(name) && !name.IsEmpty() && reader.GetRemaining() == dataSize;
}

static bool ConstantToText(const Byte *record, size_t size, CTextWriter &text)
{
  AString name;
  if (!SplitNamed(record, size, kConstantSize, name))
    return false;
  const Byte *p = record + name.Len() + 1;
  text.AddSection(kConstantSection);
  for (unsigned i = 0; i < 4; i++)
    text.AddKey(kConstantKeys[i], FormatWave(p + 20 * i), i == 0 ? kWaveHelp : NULL);
  return true;
}

static bool ReadWave(CSectionReader &reader, const char *key, CByteWriter &writer, AString &error)
{
  AString s;
  if (!reader.GetString(key, s))
    return false;
  if (ParseWave(s, writer))
    return true;
  error = key;
  error += " must be: ";
  error += kWaveHelp;
  return false;
}

static bool ConstantFromText(const AString &name, const CText &text, CByteBuffer &record, AString &error)
{
  static const char * const kSections[] = { kConstantSection };
  if (!text.CheckSections(kSections, 1, error))
    return false;
  CSectionReader reader(*text.FindSection(kConstantSection), error);
  CByteWriter writer;
  writer.WriteStringZ(name);
  for (unsigned i = 0; i < 4; i++)
    if (!ReadWave(reader, kConstantKeys[i], writer, error))
      return false;
  if (!reader.Finish())
    return false;
  writer.CopyTo(record);
  return true;
}

static bool MatrixToText(const Byte *record, size_t size, CTextWriter &text)
{
  AString name;
  if (!SplitNamed(record, size, kMatrixSize, name))
    return false;
  const Byte *p = record + name.Len() + 1;
  text.AddSection(kMatrixSection);
  const UInt32 mode = GetUi32(p);
  AString modeText;
  if (mode < Z7_ARRAY_SIZE(kMatrixModes))
    modeText = kMatrixModes[mode];
  else
    modeText.Add_UInt32(mode);
  text.AddKey("mode", modeText);
  text.AddKey("tcm", FormatFlags(GetUi32(p + 4), kTcmFlags, Z7_ARRAY_SIZE(kTcmFlags)));
  for (unsigned i = 0; i < 5; i++)
    text.AddKey(kMatrixWaveKeys[i], FormatWave(p + 8 + 20 * i), i == 0 ? kWaveHelp : NULL);
  return true;
}

static bool MatrixFromText(const AString &name, const CText &text, CByteBuffer &record, AString &error)
{
  static const char * const kSections[] = { kMatrixSection };
  if (!text.CheckSections(kSections, 1, error))
    return false;
  CSectionReader reader(*text.FindSection(kMatrixSection), error);
  AString modeText;
  UInt32 mode, tcm;
  if (!reader.GetString("mode", modeText))
    return false;
  if (!ParseNamedNumber(modeText, kMatrixModes, Z7_ARRAY_SIZE(kMatrixModes), mode))
  {
    error = "mode must be programmable, tcm, s_refl, c_refl, detail or a number";
    return false;
  }
  if (!reader.GetFlags("tcm", kTcmFlags, Z7_ARRAY_SIZE(kTcmFlags), tcm))
    return false;
  CByteWriter writer;
  writer.WriteStringZ(name);
  writer.WriteUInt32(mode);
  writer.WriteUInt32(tcm);
  for (unsigned i = 0; i < 5; i++)
    if (!ReadWave(reader, kMatrixWaveKeys[i], writer, error))
      return false;
  if (!reader.Finish())
    return false;
  writer.CopyTo(record);
  return true;
}

// --- Blenders ---------------------------------------------------------------------------

struct CProperty
{
  UInt32 Type;
  AString Name;
  AString Str;          // matrix, constant, texture: a string64
  Int32 Ints[3];        // integer: value, min, max
  float Floats[3];      // float: value, min, max
  UInt32 Bool;
  UInt32 Selected;      // token
  AStringVector Items;  // token: the items' names; their IDs are 0, 1, 2, ...
  size_t DataOffset;    // of the value in the record, for templates
};

struct CBlender
{
  AString Class;
  AString Name;
  AString Computer;
  UInt32 Time;
  UInt32 Version;
  CObjectVector<CProperty> Props;
};

static bool IsPrintable(const AString &s)
{
  for (unsigned i = 0; i < s.Len(); i++)
    if ((Byte)s[i] < 0x20 || (Byte)s[i] == 0x7F)
      return false;
  return true;
}

// The class is a CLASS_ID: eight characters in a UInt64, so reversed in the file, padded with spaces.
static bool ReadClass(const Byte *p, AString &cls)
{
  char c[kClassSize];
  for (unsigned i = 0; i < kClassSize; i++)
    c[i] = (char)p[kClassSize - 1 - i];
  unsigned len = kClassSize;
  while (len > 0 && c[len - 1] == ' ')
    len--;
  cls.SetFrom(c, len);
  return len != 0 && cls.Find(' ') < 0 && IsPrintable(cls);
}

static bool WriteClass(Byte *p, const AString &cls)
{
  if (cls.IsEmpty() || cls.Len() > kClassSize || cls.Find(' ') >= 0 || !IsPrintable(cls))
    return false;
  for (unsigned i = 0; i < kClassSize; i++)
    p[kClassSize - 1 - i] = (Byte)(i < cls.Len() ? cls[i] : ' ');
  return true;
}

static bool ParseBlender(const Byte *record, size_t size, CBlender &b)
{
  b.Props.Clear();
  if (size < kDescSize || !ReadClass(record, b.Class)
      || !ReadFixedString(record + kClassSize, kBlenderNameSize, b.Name) || b.Name.IsEmpty()
      || !ReadFixedString(record + kClassSize + kBlenderNameSize, kComputerSize, b.Computer))
    return false;
  b.Time = GetUi32(record + 168);
  b.Version = GetUi16(record + 172);

  CByteReader reader(record + kDescSize, size - kDescSize);
  while (!reader.IsAtEnd())
  {
    CProperty &prop = b.Props.AddNew();
    if (!reader.ReadUInt32(prop.Type) || !reader.ReadStringZ(prop.Name))
      return false;
    prop.DataOffset = size - reader.GetRemaining();
    const Byte *p = record + prop.DataOffset;
    size_t dataSize = 0;
    switch (prop.Type)
    {
      case NProp::kMarker:
        break;
      case NProp::kMatrix:
      case NProp::kConstant:
      case NProp::kTexture:
        dataSize = kString64;
        if (reader.GetRemaining() < dataSize || !ReadFixedString(p, kString64, prop.Str))
          return false;
        break;
      case NProp::kInteger:
      case NProp::kFloat:
        dataSize = 12;
        if (reader.GetRemaining() < dataSize)
          return false;
        for (unsigned i = 0; i < 3; i++)
        {
          prop.Ints[i] = (Int32)GetUi32(p + 4 * i);
          memcpy(&prop.Floats[i], p + 4 * i, 4);
        }
        break;
      case NProp::kBool:
        dataSize = 4;
        if (reader.GetRemaining() < dataSize)
          return false;
        prop.Bool = GetUi32(p);
        break;
      case NProp::kToken:
      {
        if (reader.GetRemaining() < 8)
          return false;
        prop.Selected = GetUi32(p);
        const UInt32 count = GetUi32(p + 4);
        if ((reader.GetRemaining() - 8) / kTokenItemSize < count)
          return false;
        dataSize = 8 + (size_t)count * kTokenItemSize;
        for (UInt32 i = 0; i < count; i++)
        {
          const Byte *item = p + 8 + (size_t)i * kTokenItemSize;
          if (GetUi32(item) != i || !ReadFixedString(item + 4, kString64, prop.Items.AddNew()))
            return false;
        }
        break;
      }
      default:
        return false;
    }
    if (!reader.Skip(dataSize))
      return false;
  }
  return true;
}

static AString FormatTriple(const CProperty &prop)
{
  AString s;
  for (unsigned i = 0; i < 3; i++)
  {
    if (i != 0)
      s += ", ";
    if (prop.Type == NProp::kInteger)
    {
      if (prop.Ints[i] < 0)
        s += '-';
      s.Add_UInt32(prop.Ints[i] < 0 ? 0u - (UInt32)prop.Ints[i] : (UInt32)prop.Ints[i]);
    }
    else
      s += FormatFloat(prop.Floats[i]);
  }
  return s;
}

static void BlenderToText(const CBlender &b, CTextWriter &text)
{
  text.AddSection(kBlenderSection);
  text.AddKey("class", b.Class);
  text.AddKey("computer", b.Computer);
  text.AddUInt32("time", b.Time);
  text.AddUInt32("version", b.Version);

  text.AddSection(kPropertiesSection);
  FOR_VECTOR (i, b.Props)
  {
    const CProperty &prop = b.Props[i];
    if (prop.Type == NProp::kMarker)
    {
      text.AddKey("marker", prop.Name);
      continue;
    }
    AString key(kTypeNames[prop.Type]);
    key += ' ';
    key += prop.Name;
    switch (prop.Type)
    {
      case NProp::kInteger:
      case NProp::kFloat:
        text.AddKey(key, FormatTriple(prop));
        break;
      case NProp::kBool:
        if (prop.Bool <= 1)
          text.AddKey(key, AString(prop.Bool ? "on" : "off"));
        else
        {
          AString s;
          s.Add_UInt32(prop.Bool);
          text.AddKey(key, s);
        }
        break;
      case NProp::kToken:
      {
        AString selected;
        selected.Add_UInt32(prop.Selected);
        text.AddKey(key, selected, prop.Selected < prop.Items.Size() ? prop.Items[prop.Selected].Ptr() : NULL);
        AString items;
        FOR_VECTOR (k, prop.Items)
        {
          if (k != 0)
            items += ", ";
          items += prop.Items[k];
        }
        text.AddKey("items", items);
        break;
      }
      default:
        text.AddKey(key, prop.Str);
    }
  }
}

static bool BlenderFromText(const AString &name, const CText &text, CBlender &b, AString &error)
{
  static const char * const kSections[] = { kBlenderSection, kPropertiesSection };
  if (!text.CheckSections(kSections, 2, error))
    return false;
  b.Name = name;
  b.Props.Clear();
  {
    CSectionReader reader(*text.FindSection(kBlenderSection), error);
    if (!reader.GetString("class", b.Class) || !reader.GetString("computer", b.Computer)
        || !reader.GetUInt32("time", b.Time) || !reader.GetUInt32("version", b.Version) || !reader.Finish())
      return false;
    if (b.Version > 0xFFFF)
    {
      error = "version must be from 0 to 65535";
      return false;
    }
  }

  const CTextSection &section = *text.FindSection(kPropertiesSection);
  FOR_VECTOR (i, section.Pairs)
  {
    const CTextPair &pair = section.Pairs[i];
    if (pair.Key.IsEqualTo_Ascii_NoCase("items"))
    {
      if (b.Props.IsEmpty() || b.Props.Back().Type != NProp::kToken || !b.Props.Back().Items.IsEmpty())
      {
        SetLineError(error, pair.Line, "items must follow a token");
        return false;
      }
      if (!pair.Value.IsEmpty())
        SplitList(pair.Value, b.Props.Back().Items);
      continue;
    }

    CProperty &prop = b.Props.AddNew();
    if (pair.Key.IsEqualTo_Ascii_NoCase("marker"))
    {
      prop.Type = NProp::kMarker;
      prop.Name = pair.Value;
      continue;
    }
    const int space = pair.Key.Find(' ');
    const AString typeName = space < 0 ? pair.Key : pair.Key.Left((unsigned)space);
    for (prop.Type = 0; prop.Type < kNumTypes; prop.Type++)
      if (typeName.IsEqualTo_Ascii_NoCase(kTypeNames[prop.Type]))
        break;
    if (prop.Type == NProp::kMarker || prop.Type == kNumTypes)
    {
      SetLineError(error, pair.Line, "expected marker, items, or a type (matrix, constant, texture, integer, float, bool, token) and a name");
      return false;
    }
    if (space >= 0)
      prop.Name = pair.Key.Ptr((unsigned)space + 1);
    prop.Selected = 0;
    prop.Bool = 0;

    bool ok = true;
    switch (prop.Type)
    {
      case NProp::kInteger:
      case NProp::kFloat:
      {
        AStringVector parts;
        SplitList(pair.Value, parts);
        ok = (parts.Size() == 3);
        for (unsigned k = 0; ok && k < 3; k++)
          ok = prop.Type == NProp::kInteger ? ParseInt32(parts[k], prop.Ints[k]) : ParseFloat(parts[k], prop.Floats[k]);
        if (!ok)
        {
          SetLineError(error, pair.Line, "expected value, minimum, maximum");
          return false;
        }
        break;
      }
      case NProp::kBool:
        if (pair.Value.IsEqualTo_Ascii_NoCase("on"))
          prop.Bool = 1;
        else if (!pair.Value.IsEqualTo_Ascii_NoCase("off") && !ParseUInt32(pair.Value, prop.Bool))
          ok = false;
        if (!ok)
        {
          SetLineError(error, pair.Line, "expected on or off");
          return false;
        }
        break;
      case NProp::kToken:
        if (!ParseUInt32(pair.Value, prop.Selected))
        {
          SetLineError(error, pair.Line, "expected the number of the selected item");
          return false;
        }
        break;
      default:
        if (pair.Value.Len() >= kString64)
        {
          SetLineError(error, pair.Line, "longer than 63 characters");
          return false;
        }
        prop.Str = pair.Value;
    }
  }
  return true;
}

// The blender as bytes; values the text doesn't have come from (templ), the record it replaces.
static bool WriteBlender(const CBlender &b, const CByteBuffer &templ, CByteBuffer &record, AString &error)
{
  CBlender t;
  const bool useTemplate = ParseBlender(templ, templ.Size(), t);

  Byte desc[kDescSize];
  memset(desc, 0, sizeof(desc));
  if (useTemplate)
    memcpy(desc, templ, kDescSize);
  if (!WriteClass(desc, b.Class))
  {
    error = "class must be 1 to 8 characters without spaces";
    return false;
  }
  if (!WriteFixedString(desc + kClassSize, kBlenderNameSize, b.Name))
  {
    error = "the name is longer than 127 characters";
    return false;
  }
  if (!WriteFixedString(desc + kClassSize + kBlenderNameSize, kComputerSize, b.Computer))
  {
    error = "computer is longer than 31 characters";
    return false;
  }
  SetUi32(desc + 168, b.Time)
  SetUi16(desc + 172, (UInt16)b.Version)

  CByteWriter writer;
  writer.WriteBytes(desc, sizeof(desc));
  FOR_VECTOR (i, b.Props)
  {
    const CProperty &prop = b.Props[i];
    writer.WriteUInt32(prop.Type);
    writer.WriteStringZ(prop.Name);
    // The same property of the old blender, if it's still there.
    const CProperty *tp = NULL;
    if (useTemplate && i < t.Props.Size() && t.Props[i].Type == prop.Type && t.Props[i].Name == prop.Name)
      tp = &t.Props[i];
    switch (prop.Type)
    {
      case NProp::kMarker:
        break;
      case NProp::kInteger:
        for (unsigned k = 0; k < 3; k++)
          writer.WriteUInt32((UInt32)prop.Ints[k]);
        break;
      case NProp::kFloat:
        for (unsigned k = 0; k < 3; k++)
          writer.WriteFloat(prop.Floats[k]);
        break;
      case NProp::kBool:
        writer.WriteUInt32(prop.Bool);
        break;
      case NProp::kToken:
        writer.WriteUInt32(prop.Selected);
        writer.WriteUInt32(prop.Items.Size());
        FOR_VECTOR (k, prop.Items)
        {
          Byte item[kTokenItemSize];
          memset(item, 0, sizeof(item));
          if (tp && k < tp->Items.Size())
            memcpy(item, (const Byte *)templ + tp->DataOffset + 8 + k * kTokenItemSize, kTokenItemSize);
          SetUi32(item, k)
          if (!WriteFixedString(item + 4, kString64, prop.Items[k]))
          {
            error = "a token item is longer than 63 characters";
            return false;
          }
          writer.WriteBytes(item, sizeof(item));
        }
        break;
      default:
      {
        Byte s[kString64];
        memset(s, 0, sizeof(s));
        if (tp)
          memcpy(s, (const Byte *)templ + tp->DataOffset, kString64);
        WriteFixedString(s, kString64, prop.Str);
        writer.WriteBytes(s, sizeof(s));
      }
    }
  }
  writer.CopyTo(record);
  return true;
}

// --- The kind ---------------------------------------------------------------------------

static bool ToText(EGroup group, const Byte *record, size_t size, CTextWriter &text)
{
  switch (group)
  {
    case kGroup_Constant: return ConstantToText(record, size, text);
    case kGroup_Matrix:   return MatrixToText(record, size, text);
    default: break;
  }
  CBlender b;
  if (!ParseBlender(record, size, b))
    return false;
  BlenderToText(b, text);
  return true;
}

static bool FromText(EGroup group, const AString &shortName, const CText &text, const CByteBuffer &templ,
    CByteBuffer &record, AString &error)
{
  switch (group)
  {
    case kGroup_Constant: return ConstantFromText(shortName, text, record, error);
    case kGroup_Matrix:   return MatrixFromText(shortName, text, record, error);
    default: break;
  }
  CBlender b;
  return BlenderFromText(shortName, text, b, error) && WriteBlender(b, templ, record, error);
}

// The name inside a record, without the group's folder.
static bool GetShortName(EGroup group, const Byte *record, size_t size, AString &name)
{
  switch (group)
  {
    case kGroup_Constant: return SplitNamed(record, size, kConstantSize, name);
    case kGroup_Matrix:   return SplitNamed(record, size, kMatrixSize, name);
    default: break;
  }
  return size >= kDescSize && ReadFixedString(record + kClassSize, kBlenderNameSize, name) && !name.IsEmpty();
}

static bool ReadNamedList(const Byte *p, size_t size, size_t dataSize, CObjectVector<CByteBuffer> &records)
{
  size_t pos = 0;
  while (pos < size)
  {
    const Byte *end = (const Byte *)memchr(p + pos, 0, size - pos);
    if (!end || end == p + pos)
      return false;
    const size_t recordSize = (size_t)(end - (p + pos)) + 1 + dataSize;
    if (recordSize > size - pos)
      return false;
    records.AddNew().CopyFrom(p + pos, recordSize);
    pos += recordSize;
  }
  return true;
}

// A constants or matrices chunk: names that could be typed, each followed by its values.
static bool IsPlausibleNamedList(const Byte *p, size_t size, size_t dataSize)
{
  CObjectVector<CByteBuffer> records;
  if (!ReadNamedList(p, size, dataSize, records))
    return false;
  FOR_VECTOR (i, records)
  {
    AString name;
    if (!SplitNamed(records[i], records[i].Size(), dataSize, name) || !IsPrintable(name))
      return false;
  }
  return true;
}

static void WriteNamesChunk(const AStringVector &names, CByteWriter &writer)
{
  writer.WriteUInt32(names.Size());
  FOR_VECTOR (i, names)
    writer.WriteStringZ(names[i]);
}

static UInt32 CheckStart(const Byte *p, size_t size)
{
  size_t pos = 0;
  for (UInt32 id = NChunk::kConstants; id <= NChunk::kNames; id++)
  {
    if (size - pos < kChunkHeaderSize)
      return size == pos && id == 0 ? k_IsArc_Res_NO : k_IsArc_Res_NEED_MORE;
    if (GetUi32(p + pos) != id)
      return k_IsArc_Res_NO;
    const size_t chunkSize = GetUi32(p + pos + 4);
    pos += kChunkHeaderSize;
    // The first blender's header must hold a class and a name.
    if (id == NChunk::kBlenders && chunkSize != 0)
    {
      if (size - pos < kChunkHeaderSize + kDescSize)
        return k_IsArc_Res_NEED_MORE;
      AString cls, name;
      if (GetUi32(p + pos) != 0 || !ReadClass(p + pos + kChunkHeaderSize, cls)
          || !ReadFixedString(p + pos + kChunkHeaderSize + kClassSize, kBlenderNameSize, name))
        return k_IsArc_Res_NO;
    }
    if (chunkSize > size - pos)
      return k_IsArc_Res_NEED_MORE;
    if ((id == NChunk::kConstants && !IsPlausibleNamedList(p + pos, chunkSize, kConstantSize))
        || (id == NChunk::kMatrices && !IsPlausibleNamedList(p + pos, chunkSize, kMatrixSize)))
      return k_IsArc_Res_NO;
    pos += chunkSize;
  }
  return pos == size ? k_IsArc_Res_YES : k_IsArc_Res_NO;
}

static bool Open(const Byte *p, size_t size, CObjectVector<CEntry> &entries)
{
  entries.Clear();
  CRecordVector<CChunk> top, blenders;
  if (CheckStart(p, size) != k_IsArc_Res_YES || !ReadChunks(p, size, top) || top.Size() != 4)
    return false;
  CObjectVector<CByteBuffer> groups[kNumGroups];
  if (!ReadNamedList(p + top[0].Offset, top[0].Size, kConstantSize, groups[kGroup_Constant])
      || !ReadNamedList(p + top[1].Offset, top[1].Size, kMatrixSize, groups[kGroup_Matrix])
      || !ReadChunks(p + top[2].Offset, top[2].Size, blenders) || !IsNumberedList(blenders))
    return false;
  FOR_VECTOR (i, blenders)
    groups[kGroup_Blender].AddNew().CopyFrom(p + top[2].Offset + blenders[i].Offset, blenders[i].Size);

  AStringVector blenderNames;
  for (unsigned g = 0; g < kNumGroups; g++)
  {
    FOR_VECTOR (i, groups[g])
    {
      CEntry &entry = entries.AddNew();
      entry.Record = groups[g][i];
      AString shortName;
      if (!GetShortName((EGroup)g, entry.Record, entry.Record.Size(), shortName))
        return false;
      if (g == kGroup_Blender)
        blenderNames.Add(shortName);
      entry.Name = kGroupPrefixes[g];
      entry.Name += shortName;

      // Only text that compiles back to the same bytes is shown.
      CTextWriter writer;
      entry.Raw = !ToText((EGroup)g, entry.Record, entry.Record.Size(), writer);
      if (!entry.Raw)
      {
        writer.CopyTo(entry.Text);
        CText text;
        AString error;
        CByteBuffer compiled;
        entry.Raw = !ParseTextFile(entry.Text, entry.Text.Size(), text, error)
            || !FromText((EGroup)g, shortName, text, entry.Record, compiled, error)
            || !(compiled == entry.Record);
      }
      if (entry.Raw)
        entry.Text.Free();
    }
  }

  // The names chunk must be the one that Build() writes.
  CByteWriter names;
  WriteNamesChunk(blenderNames, names);
  return names.GetSize() == top[3].Size && memcmp(names.GetData(), p + top[3].Offset, names.GetSize()) == 0;
}

static HRESULT Build(const CObjectVector<CNewEntry> &entries, const CByteBuffer * /* oldFile */, CByteBuffer &file,
    CBuildError &error)
{
  CByteWriter lists[kNumGroups];
  AStringVector blenderNames;
  FOR_VECTOR (i, entries)
  {
    const CNewEntry &entry = entries[i];
    EGroup group;
    AString shortName;
    if (!GetGroup(entry.Name, group, shortName))
      return error.Set(i, AString("shaders.xr has only blenders\\, constants\\ and matrices\\"), k_hres_BadName);

    CByteBuffer record;
    if (entry.Kept || entry.Raw)
    {
      AString inside;
      if (!GetShortName(group, entry.Record, entry.Record.Size(), inside))
        return error.Set(i, AString("not an entry of this kind of file"));
      if (inside != shortName)
        return error.Set(i, AString("the name inside differs from the file name"), k_hres_BadName);
      record = entry.Record;
    }
    else
    {
      CText text;
      AString message;
      if (!ParseTextFile(entry.Text, entry.Text.Size(), text, message)
          || !FromText(group, shortName, text, entry.Template, record, message))
        return error.Set(i, message);
    }

    if (group == kGroup_Blender)
    {
      lists[group].WriteChunk(blenderNames.Size(), record, record.Size());
      blenderNames.Add(shortName);
    }
    else
      lists[group].WriteBytes(record, record.Size());
  }

  CByteWriter names;
  WriteNamesChunk(blenderNames, names);
  CByteWriter writer;
  writer.WriteChunk(NChunk::kConstants, lists[kGroup_Constant]);
  writer.WriteChunk(NChunk::kMatrices, lists[kGroup_Matrix]);
  writer.WriteChunk(NChunk::kBlenders, lists[kGroup_Blender]);
  writer.WriteChunk(NChunk::kNames, names);
  writer.CopyTo(file);
  return S_OK;
}

static const char * const kMainSections[] = { kBlenderSection, kConstantSection, kMatrixSection, NULL };

extern const CFormat k_Format_Shaders;
const CFormat k_Format_Shaders =
{
  "shaders", kMainSections, kLtxExtensions, 0,
  CheckStart, Open, Build
};

} // namespace NXr
} // namespace NArchive
