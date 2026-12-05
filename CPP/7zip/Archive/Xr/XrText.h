// XrText.h
// The text form of .xr entries: INI-like files in the style of the games' own .ltx configs.

#ifndef ZIP7_INC_XR_TEXT_H
#define ZIP7_INC_XR_TEXT_H

#include "Common/MyBuffer.h"
#include "Common/MyString.h"
#include "Common/MyTypes.h"
#include "Common/MyVector.h"

namespace NArchive {
namespace NXr {

/*
  Floats are written in the shortest form that reads back to the same bits, so text converts
  back to the exact bytes. Infinities and NaNs are written as their bits in hex (0x7FC00000);
  ParseFloat() accepts that form for any value.
*/
AString FormatFloat(float value);
bool ParseFloat(const AString &s, float &value);

// Decimal, or hex with 0x.
bool ParseUInt32(const AString &s, UInt32 &value);
// Decimal with an optional minus sign.
bool ParseInt32(const AString &s, Int32 &value);

struct CFlagName
{
  UInt32 Mask;
  const char *Name;
};

// "name, name, 0x40": the named bits in table order, then any others as one hex number.
AString FormatFlags(UInt32 flags, const CFlagName *names, unsigned numNames);
bool ParseFlags(const AString &s, const CFlagName *names, unsigned numNames, UInt32 &flags);

AString FormatHexBytes(const Byte *p, size_t size);
bool ParseHexBytes(const AString &s, CByteBuffer &bytes);

class CTextWriter
{
  AString _s;

public:
  void AddSection(const char *name);
  // Values with spaces at either end, a ';' or a leading '"' are written in quotes.
  void AddKey(const AString &key, const AString &value, const char *comment = NULL);
  void AddKey(const char *key, const AString &value, const char *comment = NULL)
  {
    AddKey(AString(key), value, comment);
  }
  void AddFloat(const char *key, float value) { AddKey(key, FormatFloat(value)); }
  void AddUInt32(const char *key, UInt32 value);
  void CopyTo(CByteBuffer &text) const;
};

struct CTextPair
{
  AString Key;
  AString Value;
  unsigned Line;
};

struct CTextSection
{
  AString Name;
  unsigned Line;
  CObjectVector<CTextPair> Pairs;
};

/*
  A parsed text file. Lines are "[section]" or "key = value"; ';' starts a comment; keys and
  values are trimmed. A value in double quotes is taken as it is, spaces and ';' included, up to
  the last quote of the line. Keys may repeat (lists use that); sections may not. A UTF-8 BOM is
  skipped.
*/
class CText
{
public:
  CObjectVector<CTextSection> Sections;

  bool Parse(const Byte *p, size_t size, AString &error);
  const CTextSection *FindSection(const char *name) const;

  // Fails on a section that isn't in (names), or a missing one of them.
  bool CheckSections(const char * const *names, unsigned numNames, AString &error) const;
};

// Reads the keys of one section, each exactly once; Finish() fails on keys that weren't read.
class CSectionReader
{
  const CTextSection &_section;
  CBoolVector _used;
  AString &_error;

  int Find(const char *key);
  bool Fail(const CTextPair &pair, const char *message);

public:
  CSectionReader(const CTextSection &section, AString &error);

  bool GetString(const char *key, AString &value);
  bool GetOptString(const char *key, AString &value, bool &defined);
  bool GetUInt32(const char *key, UInt32 &value);
  bool GetFloat(const char *key, float &value);
  bool GetFlags(const char *key, const CFlagName *names, unsigned numNames, UInt32 &value);
  bool Finish();
};

// "line 12: message"
void SetLineError(AString &error, unsigned line, const char *message);

} // namespace NXr
} // namespace NArchive

#endif
