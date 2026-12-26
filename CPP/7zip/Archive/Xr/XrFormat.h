// XrFormat.h
// The kinds of .xr files, their entries, and how entries become text and back.

#ifndef ZIP7_INC_XR_FORMAT_H
#define ZIP7_INC_XR_FORMAT_H

#ifndef _WIN32
#include <errno.h>
#endif

#include "Common/MyBuffer.h"
#include "Common/MyString.h"
#include "Common/MyTypes.h"
#include "Common/MyVector.h"

#include "XrText.h"

namespace NArchive {
namespace NXr {

#ifndef _WIN32
// 7-Zip's errors on Linux are errno values. These are the closest ones to those Windows errors
// that 7-Zip doesn't translate itself.
#define ERROR_FILE_TOO_LARGE          EFBIG
#define ERROR_FILENAME_EXCED_RANGE    ENAMETOOLONG
#define ERROR_INVALID_DATA            EBADMSG
#define ERROR_INVALID_NAME            EINVAL
#define ERROR_NOT_SUPPORTED           EOPNOTSUPP
#define ERROR_NO_UNICODE_TRANSLATION  EILSEQ
#define ERROR_UNSUPPORTED_TYPE        EMEDIUMTYPE
#endif

// Update errors that 7-Zip shows with a message naming the problem.
const HRESULT k_hres_BadName = HRESULT_FROM_WIN32(ERROR_INVALID_NAME);              // empty name or part
const HRESULT k_hres_NotInCodePage = HRESULT_FROM_WIN32(ERROR_NO_UNICODE_TRANSLATION);
const HRESULT k_hres_NameInUse = HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
const HRESULT k_hres_NameTooLong = HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
const HRESULT k_hres_TooLarge = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
const HRESULT k_hres_BadText = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);              // text that doesn't compile
const HRESULT k_hres_WrongType = HRESULT_FROM_WIN32(ERROR_UNSUPPORTED_TYPE);        // a file that doesn't belong
const HRESULT k_hres_RawRename = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);           // renaming a .bin entry

enum EKind
{
  kKind_ShadersXrlc,
  kKind_Senvironment,
  kKind_Lanims,
  kKind_GameMtl,
  kKind_Shaders,
  kKind_Particles,
  kNumKinds
};

extern const char * const kTextExtension; // ".ltx", of most kinds' text
extern const char * const kRawExtension;  // ".bin", for records without a text form
extern const char * const kLtxExtensions[]; // { kTextExtension, NULL }

// An entry of an opened file. Its record is its bytes in the file: a chunk's payload, or a
// fixed-size record. 7-Zip shows its name as the path, and its text as the contents.
struct CEntry
{
  AString Name;       // CP1251 (Cp1251.h), like the games' text files, with '\' separators
  AString Extension;  // of its text: ".ltx", or ".pe" and ".pg" for particles
  CByteBuffer Record;
  CByteBuffer Text;   // empty for raw entries
  // Shown with the record's bytes as <name>.bin, or <name>.pe.bin and so on for kinds whose
  // text extension says what the entry is.
  bool Raw;

  CEntry(): Extension(kTextExtension), Raw(false) {}

  const CByteBuffer &GetData() const { return Raw ? Record : Text; }
  UString GetPath() const;
};

// An entry of the file being written, in file order.
struct CNewEntry
{
  AString Name;
  AString Extension;  // of its text, as CEntry::Extension, also for raw entries
  bool Kept;          // Record holds the entry's bytes from the opened file, written as they are
  bool Raw;           // Record holds bytes from a .bin file
  CByteBuffer Record;
  CByteBuffer Text;   // otherwise: text to compile
  // For text: the record it replaces (an edited or renamed entry), or empty. Kinds whose
  // records have unused bytes take them from here, so that unchanged values stay the same.
  CByteBuffer Template;

  CNewEntry(): Extension(kTextExtension), Kept(false), Raw(false) {}
};

// Why Build() failed: the entry at fault (or -1) and a message such as "line 3: ...".
struct CBuildError
{
  int Index;
  AString Message;

  CBuildError(): Index(-1) {}
  HRESULT Set(unsigned index, const AString &message, HRESULT res = k_hres_BadText)
  {
    Index = (int)index;
    Message = message;
    return res;
  }
};

struct CFormat
{
  const char *Name;                  // shown in 7-Zip
  const char * const *Sections;      // the main sections of its text files, NULL-terminated
  const char * const *Extensions;    // of its text files, NULL-terminated
  unsigned MaxNameLen;               // in bytes; 0 if names have no limit

  // The quick check on the start of a file, for IsArc: a k_IsArc_Res_ value.
  UInt32 (*CheckStart)(const Byte *p, size_t size);
  // Reads a whole file. Fails unless Build() would write the same bytes from the entries.
  bool (*Open)(const Byte *p, size_t size, CObjectVector<CEntry> &entries);
  // Writes (entries). (oldFile) is the file being updated, or NULL for a new one.
  HRESULT (*Build)(const CObjectVector<CNewEntry> &entries, const CByteBuffer *oldFile, CByteBuffer &file,
      CBuildError &error);
};

const CFormat &GetFormat(EKind kind);

// For IsArc: the best result of the kinds' CheckStart().
UInt32 CheckFileStart(const Byte *p, size_t size);

// Recognizes a whole file and reads its entries.
bool OpenFile(const Byte *p, size_t size, EKind &kind, CObjectVector<CEntry> &entries);

// The kind whose main section is the first section of (text), or false.
bool FindKindOfText(const Byte *text, size_t size, EKind &kind);

/*
  Parses the bytes of a text file. Text in CP1251 is read as it is; text with a UTF-8 BOM (as
  Notepad can save it) is converted to CP1251 first, and fails on characters CP1251 lacks.
*/
bool ParseTextFile(const Byte *p, size_t size, CText &text, AString &error);

/*
  Converts a path from an update callback to an entry name, the extension of its text (".ltx",
  ".pe" or ".pg", lowercase), and whether it's raw (".bin", ".pe.bin", ".pg.bin"): CP1251, '\'
  separators, no leading or trailing separators. Fails with k_hres_BadName for an empty name or
  part, k_hres_NotInCodePage for characters CP1251 lacks (also those Windows would silently
  replace), and k_hres_WrongType for other extensions.
*/
HRESULT PathToEntryName(const UString &path, AString &name, AString &extension, bool &raw);

// Whether (format) has text files with (extension).
bool HasExtension(const CFormat &format, const AString &extension);

// --- Kinds whose entries are independent records -----------------------------------------

struct CRecordFormat
{
  // Splits a whole file into records; fails unless Join() would write the same bytes.
  bool (*Split)(const Byte *p, size_t size, CObjectVector<CByteBuffer> &records);
  void (*Join)(const CObjectVector<CByteBuffer> &records, CByteBuffer &file);
  bool (*GetName)(const Byte *record, size_t size, AString &name);
  // Fails for records that have no text form; they are shown as they are.
  bool (*ToText)(const Byte *record, size_t size, CTextWriter &text);
  bool (*FromText)(const AString &name, const CText &text, CByteBuffer &record, AString &error);
};

bool OpenRecords(const CRecordFormat &format, const Byte *p, size_t size, CObjectVector<CEntry> &entries);
HRESULT BuildRecords(const CRecordFormat &format, const CObjectVector<CNewEntry> &entries, CByteBuffer &file,
    CBuildError &error);

} // namespace NXr
} // namespace NArchive

#endif
