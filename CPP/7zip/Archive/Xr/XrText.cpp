// XrText.cpp

#include "StdAfx.h"

#include <charconv>
#include <string.h>

#include "XrText.h"

namespace NArchive {
namespace NXr {

static const char kHexDigits[] = "0123456789ABCDEF";

static AString FormatHex32(UInt32 value)
{
  AString s("0x");
  for (int shift = 28; shift >= 0; shift -= 4)
    s += kHexDigits[(value >> shift) & 0xF];
  return s;
}

static int HexDigitValue(char c)
{
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static bool IsHexPrefixed(const AString &s)
{
  return s.Len() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
}

static bool ParseHex32(const char *p, UInt32 &value)
{
  value = 0;
  unsigned numDigits = 0;
  for (; *p; p++, numDigits++)
  {
    const int d = HexDigitValue(*p);
    if (d < 0 || numDigits == 8)
      return false;
    value = (value << 4) | (UInt32)d;
  }
  return numDigits != 0;
}

AString FormatFloat(float value)
{
  UInt32 bits;
  memcpy(&bits, &value, sizeof(bits));
  if ((bits & 0x7F800000) == 0x7F800000)
    return FormatHex32(bits);
  char buf[64];
  const std::to_chars_result res = std::to_chars(buf, buf + sizeof(buf), value);
  AString s;
  s.SetFrom(buf, (unsigned)(res.ptr - buf));
  return s;
}

bool ParseFloat(const AString &s, float &value)
{
  if (IsHexPrefixed(s))
  {
    UInt32 bits;
    if (!ParseHex32(s.Ptr(2), bits))
      return false;
    memcpy(&value, &bits, sizeof(value));
    return true;
  }
  const char *end = s.Ptr() + s.Len();
  const std::from_chars_result res = std::from_chars(s.Ptr(), end, value);
  return res.ec == std::errc() && res.ptr == end;
}

bool ParseUInt32(const AString &s, UInt32 &value)
{
  if (IsHexPrefixed(s))
    return ParseHex32(s.Ptr(2), value);
  if (s.IsEmpty())
    return false;
  UInt64 v = 0;
  for (unsigned i = 0; i < s.Len(); i++)
  {
    if (s[i] < '0' || s[i] > '9')
      return false;
    v = v * 10 + (unsigned)(s[i] - '0');
    if (v > 0xFFFFFFFF)
      return false;
  }
  value = (UInt32)v;
  return true;
}

bool ParseInt32(const AString &s, Int32 &value)
{
  const bool negative = !s.IsEmpty() && s[0] == '-';
  UInt32 magnitude;
  if (!ParseUInt32(AString(s.Ptr(negative ? 1 : 0)), magnitude) || IsHexPrefixed(AString(s.Ptr(negative ? 1 : 0))))
    return false;
  if (negative ? magnitude > 0x80000000u : magnitude > 0x7FFFFFFFu)
    return false;
  value = negative ? (Int32)(0u - magnitude) : (Int32)magnitude;
  return true;
}

AString FormatFlags(UInt32 flags, const CFlagName *names, unsigned numNames)
{
  AString s;
  for (unsigned i = 0; i < numNames; i++)
  {
    if ((flags & names[i].Mask) != names[i].Mask)
      continue;
    if (!s.IsEmpty())
      s += ", ";
    s += names[i].Name;
    flags &= ~names[i].Mask;
  }
  if (flags != 0)
  {
    if (!s.IsEmpty())
      s += ", ";
    s += FormatHex32(flags);
  }
  return s;
}

static bool IsSpace(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// AString::Trim() keeps '\r', which ends every line of a file with Windows line ends.
static void Trim(AString &s)
{
  while (!s.IsEmpty() && IsSpace(s.Back()))
    s.DeleteBack();
  unsigned start = 0;
  while (start < s.Len() && IsSpace(s[start]))
    start++;
  s.DeleteFrontal(start);
}

bool ParseFlags(const AString &s, const CFlagName *names, unsigned numNames, UInt32 &flags)
{
  flags = 0;
  int start = 0;
  for (;;)
  {
    const int comma = s.Find(',', (unsigned)start);
    AString token = s.Mid((unsigned)start, (unsigned)((comma < 0 ? (int)s.Len() : comma) - start));
    Trim(token);
    if (!token.IsEmpty())
    {
      unsigned i;
      for (i = 0; i < numNames; i++)
        if (token.IsEqualTo_Ascii_NoCase(names[i].Name))
          break;
      UInt32 bits;
      if (i < numNames)
        bits = names[i].Mask;
      else if (!ParseUInt32(token, bits))
        return false;
      flags |= bits;
    }
    if (comma < 0)
      return true;
    start = comma + 1;
  }
}

AString FormatHexBytes(const Byte *p, size_t size)
{
  AString s;
  for (size_t i = 0; i < size; i++)
  {
    s += kHexDigits[p[i] >> 4];
    s += kHexDigits[p[i] & 0xF];
  }
  return s;
}

bool ParseHexBytes(const AString &s, CByteBuffer &bytes)
{
  if (s.Len() % 2 != 0)
    return false;
  bytes.Alloc(s.Len() / 2);
  for (unsigned i = 0; i < s.Len(); i += 2)
  {
    const int hi = HexDigitValue(s[i]);
    const int lo = HexDigitValue(s[i + 1]);
    if (hi < 0 || lo < 0)
      return false;
    bytes[i / 2] = (Byte)((hi << 4) | lo);
  }
  return true;
}

void CTextWriter::AddSection(const char *name)
{
  if (!_s.IsEmpty())
    _s += "\r\n";
  _s += '[';
  _s += name;
  _s += "]\r\n";
}

// Values that the reader would trim or cut at a comment are written in quotes.
static bool NeedsQuotes(const AString &value)
{
  if (value.IsEmpty())
    return false;
  return IsSpace(value[0]) || IsSpace(value.Back()) || value[0] == '"' || value.Find(';') >= 0;
}

void CTextWriter::AddKey(const AString &key, const AString &value, const char *comment)
{
  _s += key;
  _s += " =";
  if (!value.IsEmpty())
  {
    _s += ' ';
    const bool quote = NeedsQuotes(value);
    if (quote)
      _s += '"';
    _s += value;
    if (quote)
      _s += '"';
  }
  if (comment && *comment)
  {
    _s += " ; ";
    _s += comment;
  }
  _s += "\r\n";
}

void CTextWriter::AddUInt32(const char *key, UInt32 value)
{
  AString s;
  s.Add_UInt32(value);
  AddKey(key, s);
}

void CTextWriter::CopyTo(CByteBuffer &text) const
{
  text.CopyFrom((const Byte *)_s.Ptr(), _s.Len());
}

void SetLineError(AString &error, unsigned line, const char *message)
{
  error = "line ";
  error.Add_UInt32(line);
  error += ": ";
  error += message;
}

bool CText::Parse(const Byte *p, size_t size, AString &error)
{
  Sections.Clear();
  if (size >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
  {
    p += 3;
    size -= 3;
  }
  if (memchr(p, 0, size))
  {
    error = "the file contains zero bytes, so it isn't text";
    return false;
  }

  unsigned lineNumber = 0;
  size_t pos = 0;
  while (pos < size)
  {
    lineNumber++;
    const Byte *nl = (const Byte *)memchr(p + pos, '\n', size - pos);
    const size_t end = nl ? (size_t)(nl - p) : size;
    AString line;
    line.SetFrom_Chars_SizeT((const char *)p + pos, end - pos);
    pos = end + 1;

    // A value in double quotes is taken as it is, up to the last quote of the line.
    bool quoted = false;
    AString quotedValue;
    const int firstEq = line.Find('=');
    const int firstSemicolon = line.Find(';');
    if (firstEq >= 0 && (firstSemicolon < 0 || firstEq < firstSemicolon))
    {
      unsigned v = (unsigned)firstEq + 1;
      while (v < line.Len() && (line[v] == ' ' || line[v] == '\t'))
        v++;
      const int lastQuote = line.ReverseFind('"');
      if (v < line.Len() && line[v] == '"' && lastQuote > (int)v)
      {
        AString rest(line.Ptr((unsigned)lastQuote + 1));
        Trim(rest);
        if (!rest.IsEmpty() && rest[0] != ';')
        {
          SetLineError(error, lineNumber, "text after the closing quote");
          return false;
        }
        quoted = true;
        quotedValue = line.Mid(v + 1, (unsigned)lastQuote - v - 1);
        line.DeleteFrom((unsigned)firstEq + 1);
      }
    }
    if (!quoted)
    {
      const int comment = line.Find(';');
      if (comment >= 0)
        line.DeleteFrom((unsigned)comment);
    }
    Trim(line);
    if (line.IsEmpty())
      continue;

    if (line[0] == '[')
    {
      if (line.Back() != ']')
      {
        SetLineError(error, lineNumber, "a section name must end with ]");
        return false;
      }
      AString name = line.Mid(1, line.Len() - 2);
      Trim(name);
      if (name.IsEmpty())
      {
        SetLineError(error, lineNumber, "empty section name");
        return false;
      }
      if (FindSection(name))
      {
        SetLineError(error, lineNumber, "this section is already in the file");
        return false;
      }
      CTextSection &section = Sections.AddNew();
      section.Name = name;
      section.Line = lineNumber;
      continue;
    }

    const int eq = line.Find('=');
    if (eq <= 0)
    {
      SetLineError(error, lineNumber, eq < 0 ? "expected key = value" : "missing key before =");
      return false;
    }
    if (Sections.IsEmpty())
    {
      SetLineError(error, lineNumber, "a key before the first [section]");
      return false;
    }
    CTextPair &pair = Sections.Back().Pairs.AddNew();
    pair.Key = line.Left((unsigned)eq);
    pair.Value = line.Ptr((unsigned)eq + 1);
    pair.Line = lineNumber;
    Trim(pair.Key);
    Trim(pair.Value);
    if (quoted)
      pair.Value = quotedValue;
  }
  return true;
}

const CTextSection *CText::FindSection(const char *name) const
{
  FOR_VECTOR (i, Sections)
    if (Sections[i].Name.IsEqualTo_Ascii_NoCase(name))
      return &Sections[i];
  return NULL;
}

bool CText::CheckSections(const char * const *names, unsigned numNames, AString &error) const
{
  FOR_VECTOR (i, Sections)
  {
    unsigned k;
    for (k = 0; k < numNames; k++)
      if (Sections[i].Name.IsEqualTo_Ascii_NoCase(names[k]))
        break;
    if (k == numNames)
    {
      SetLineError(error, Sections[i].Line, "unknown section");
      return false;
    }
  }
  for (unsigned k = 0; k < numNames; k++)
  {
    if (!FindSection(names[k]))
    {
      error = "missing section [";
      error += names[k];
      error += ']';
      return false;
    }
  }
  return true;
}

CSectionReader::CSectionReader(const CTextSection &section, AString &error):
    _section(section),
    _error(error)
{
  FOR_VECTOR (i, section.Pairs)
    _used.Add(false);
}

bool CSectionReader::Fail(const CTextPair &pair, const char *message)
{
  SetLineError(_error, pair.Line, message);
  return false;
}

// The index of the key's only pair, -1 if it's missing (error set), or -2 if it's repeated.
int CSectionReader::Find(const char *key)
{
  int found = -1;
  FOR_VECTOR (i, _section.Pairs)
  {
    if (!_section.Pairs[i].Key.IsEqualTo_Ascii_NoCase(key))
      continue;
    if (found >= 0)
    {
      Fail(_section.Pairs[i], "this key is already in the section");
      return -2;
    }
    found = (int)i;
  }
  if (found >= 0)
    _used[(unsigned)found] = true;
  return found;
}

bool CSectionReader::GetOptString(const char *key, AString &value, bool &defined)
{
  const int i = Find(key);
  defined = (i >= 0);
  if (i == -2)
    return false;
  if (defined)
    value = _section.Pairs[(unsigned)i].Value;
  return true;
}

bool CSectionReader::GetString(const char *key, AString &value)
{
  bool defined;
  if (!GetOptString(key, value, defined))
    return false;
  if (!defined)
  {
    SetLineError(_error, _section.Line, "missing key ");
    _error += key;
    _error += " in [";
    _error += _section.Name;
    _error += ']';
    return false;
  }
  return true;
}

bool CSectionReader::GetUInt32(const char *key, UInt32 &value)
{
  AString s;
  if (!GetString(key, s))
    return false;
  if (!ParseUInt32(s, value))
    return Fail(_section.Pairs[(unsigned)Find(key)], "expected a whole number from 0 to 4294967295");
  return true;
}

bool CSectionReader::GetFloat(const char *key, float &value)
{
  AString s;
  if (!GetString(key, s))
    return false;
  if (!ParseFloat(s, value))
    return Fail(_section.Pairs[(unsigned)Find(key)], "expected a number");
  return true;
}

bool CSectionReader::GetFlags(const char *key, const CFlagName *names, unsigned numNames, UInt32 &value)
{
  AString s;
  if (!GetString(key, s))
    return false;
  if (!ParseFlags(s, names, numNames, value))
    return Fail(_section.Pairs[(unsigned)Find(key)], "unknown flag");
  return true;
}

bool CSectionReader::Finish()
{
  FOR_VECTOR (i, _used)
    if (!_used[i])
      return Fail(_section.Pairs[i], "unknown key");
  return true;
}

} // namespace NXr
} // namespace NArchive
