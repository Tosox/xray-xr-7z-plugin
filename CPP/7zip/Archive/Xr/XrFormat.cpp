// XrFormat.cpp

#include "StdAfx.h"

#include <string.h>

#include "Common/StringConvert.h"

#include "Archive/Common/ItemNameUtils.h"
#include "Archive/IArchive.h"

#include "XrFormat.h"

namespace NArchive {
namespace NXr {

// Defined with the code of each kind (XrShadersXrlc.cpp, ...).
extern const CFormat k_Format_ShadersXrlc;
extern const CFormat k_Format_Senvironment;
extern const CFormat k_Format_Lanims;
extern const CFormat k_Format_GameMtl;
extern const CFormat k_Format_Shaders;
extern const CFormat k_Format_Particles;

static const CFormat * const kFormats[kNumKinds] =
{
  &k_Format_ShadersXrlc,
  &k_Format_Senvironment,
  &k_Format_Lanims,
  &k_Format_GameMtl,
  &k_Format_Shaders,
  &k_Format_Particles
};

const CFormat &GetFormat(EKind kind)
{
  return *kFormats[kind];
}

const char * const kTextExtension = ".ltx";
const char * const kRawExtension = ".bin";
const char * const kLtxExtensions[] = { ".ltx", NULL };

UString CEntry::GetPath() const
{
  AString name = Name;
  if (!Raw || Extension != kTextExtension)
    name += Extension;
  if (Raw)
    name += kRawExtension;
  UString path = MultiByteToUnicodeString(name, kNameCodePage);
  path.Replace(L'\\', L'/');
  return NItemName::GetOsPath(path);
}

UInt32 CheckFileStart(const Byte *p, size_t size)
{
  UInt32 result = k_IsArc_Res_NO;
  for (unsigned i = 0; i < kNumKinds; i++)
  {
    const UInt32 res = kFormats[i]->CheckStart(p, size);
    if (res == k_IsArc_Res_YES)
      return res;
    if (res == k_IsArc_Res_NEED_MORE)
      result = res;
  }
  return result;
}

bool OpenFile(const Byte *p, size_t size, EKind &kind, CObjectVector<CEntry> &entries)
{
  for (unsigned i = 0; i < kNumKinds; i++)
  {
    if (kFormats[i]->CheckStart(p, size) == k_IsArc_Res_YES && kFormats[i]->Open(p, size, entries))
    {
      kind = (EKind)i;
      return true;
    }
  }
  entries.Clear();
  return false;
}

bool ParseTextFile(const Byte *p, size_t size, CText &text, AString &error)
{
  if (size < 3 || p[0] != 0xEF || p[1] != 0xBB || p[2] != 0xBF)
    return text.Parse(p, size, error);
  AString utf8;
  utf8.SetFrom_Chars_SizeT((const char *)p + 3, size - 3);
  if (utf8.Len() != size - 3)
  {
    error = "the file contains zero bytes, so it isn't text";
    return false;
  }
  const UString unicode = MultiByteToUnicodeString(utf8, CP_UTF8);
  bool defaultCharUsed = false;
  const AString cp1251 = UnicodeStringToMultiByte(unicode, kNameCodePage, '_', defaultCharUsed);
  if (defaultCharUsed || MultiByteToUnicodeString(cp1251, kNameCodePage) != unicode)
  {
    error = "the file has characters that the game's code page (Windows-1251) can't store";
    return false;
  }
  return text.Parse((const Byte *)cp1251.Ptr(), cp1251.Len(), error);
}

bool FindKindOfText(const Byte *text, size_t size, EKind &kind)
{
  CText parsed;
  AString error;
  if (!ParseTextFile(text, size, parsed, error) || parsed.Sections.IsEmpty())
    return false;
  for (unsigned i = 0; i < kNumKinds; i++)
  {
    for (const char * const *s = kFormats[i]->Sections; *s; s++)
    {
      if (parsed.Sections[0].Name.IsEqualTo_Ascii_NoCase(*s))
      {
        kind = (EKind)i;
        return true;
      }
    }
  }
  return false;
}

static bool IsSeparator(wchar_t c)
{
  return c == L'\\' || c == L'/';
}

// The extensions of entries, raw ones first, so that the longest one matches.
static const char * const kPathExtensions[][2] =
{
  // path ending, text extension
  { ".pe.bin", ".pe" },
  { ".pg.bin", ".pg" },
  { ".bin", ".ltx" },
  { ".ltx", ".ltx" },
  { ".pe", ".pe" },
  { ".pg", ".pg" }
};

static bool EndsWithNoCase(const UString &s, const char *end)
{
  const unsigned len = MyStringLen(end);
  return s.Len() >= len && StringsAreEqualNoCase_Ascii(s.RightPtr(len), end);
}

HRESULT PathToEntryName(const UString &path, AString &name, AString &extension, bool &raw)
{
  UString s = path;
  s.Replace(L'/', L'\\');
  while (!s.IsEmpty() && IsSeparator(s.Back()))
    s.DeleteBack();
  unsigned start = 0;
  while (start < s.Len() && IsSeparator(s[start]))
    start++;
  s.DeleteFrontal(start);

  unsigned i;
  for (i = 0; i < Z7_ARRAY_SIZE(kPathExtensions); i++)
    if (EndsWithNoCase(s, kPathExtensions[i][0]))
      break;
  if (i == Z7_ARRAY_SIZE(kPathExtensions))
    return k_hres_WrongType;
  extension = kPathExtensions[i][1];
  raw = (i < 3);
  s.DeleteFrom(s.Len() - MyStringLen(kPathExtensions[i][0]));

  // "." and ".." parts would be kept in the name and turn into other paths when extracted
  UString wrapped = L"\\";
  wrapped += s;
  wrapped += L'\\';
  if (s.IsEmpty() || s.Back() == L'\\' || s.Find(L"\\\\") >= 0 || wrapped.Find(L"\\.\\") >= 0 || wrapped.Find(L"\\..\\") >= 0)
    return k_hres_BadName;

  bool defaultCharUsed = false;
  name = UnicodeStringToMultiByte(s, kNameCodePage, '_', defaultCharUsed);
  // The round trip also catches Windows' "best fit" replacements, which change ü to u without
  // reporting it: a name must be stored exactly as given, or the game won't find it.
  if (defaultCharUsed || MultiByteToUnicodeString(name, kNameCodePage) != s)
    return k_hres_NotInCodePage;
  return S_OK;
}

bool HasExtension(const CFormat &format, const AString &extension)
{
  for (const char * const *e = format.Extensions; *e; e++)
    if (extension == *e)
      return true;
  return false;
}

// --- Kinds whose entries are independent records -----------------------------------------

static bool CompileRecord(const CRecordFormat &format, const AString &name, const Byte *text, size_t size,
    CByteBuffer &record, AString &error)
{
  CText parsed;
  return ParseTextFile(text, size, parsed, error) && format.FromText(name, parsed, record, error);
}

bool OpenRecords(const CRecordFormat &format, const Byte *p, size_t size, CObjectVector<CEntry> &entries)
{
  entries.Clear();
  CObjectVector<CByteBuffer> records;
  if (!format.Split(p, size, records))
    return false;
  FOR_VECTOR (k, records)
  {
    CEntry &entry = entries.AddNew();
    entry.Record = records[k];
    if (!format.GetName(entry.Record, entry.Record.Size(), entry.Name) || entry.Name.IsEmpty())
    {
      // Shouldn't happen, as Split() checks the records; keep the bytes under a made-up name.
      entry.Name = "~";
      entry.Name.Add_UInt32(k);
      entry.Raw = true;
      continue;
    }
    // Only text that compiles back to the same bytes is shown; anything else would lose data.
    CTextWriter writer;
    CByteBuffer compiled;
    AString error;
    entry.Raw = !format.ToText(entry.Record, entry.Record.Size(), writer);
    if (!entry.Raw)
    {
      writer.CopyTo(entry.Text);
      entry.Raw = !CompileRecord(format, entry.Name, entry.Text, entry.Text.Size(), compiled, error)
          || !(compiled == entry.Record);
    }
    if (entry.Raw)
      entry.Text.Free();
  }
  return true;
}

HRESULT BuildRecords(const CRecordFormat &format, const CObjectVector<CNewEntry> &entries, CByteBuffer &file,
    CBuildError &error)
{
  CObjectVector<CByteBuffer> records;
  FOR_VECTOR (i, entries)
  {
    const CNewEntry &entry = entries[i];
    CByteBuffer &record = records.AddNew();
    if (entry.Kept)
    {
      record = entry.Record;
      continue;
    }
    if (entry.Raw)
    {
      // Written as given; the name inside must be the file's.
      AString name;
      if (!format.GetName(entry.Record, entry.Record.Size(), name))
        return error.Set(i, AString("not an entry of this kind of file"));
      if (name != entry.Name)
        return error.Set(i, AString("the name inside differs from the file name"), k_hres_BadName);
      record = entry.Record;
      continue;
    }
    AString message;
    if (!CompileRecord(format, entry.Name, entry.Text, entry.Text.Size(), record, message))
      return error.Set(i, message);
  }
  format.Join(records, file);
  // Kinds without a header are recognized only by their records: an empty file wouldn't open again.
  if (file.Size() == 0)
  {
    error.Message = "the file would have no entries left, and an empty file can't be opened again";
    return k_hres_BadText;
  }
  return S_OK;
}

} // namespace NXr
} // namespace NArchive
