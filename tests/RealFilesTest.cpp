// Opt-in tests against the games' .xr files, which are copyrighted and can't be kept in the
// repository. Set XR_TEST_FILES to a semicolon-separated list of .xr files or folders, which
// are searched for *.xr, e.g.
//   XR_TEST_FILES=C:\Games\SoC\unpacked;C:\Software\X-Ray CoP SDK\editors\gamedata

#include <stdio.h>
#include <stdlib.h>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "Common/MyCom.h"
#include "Common/StringConvert.h"
#include "Common/Wildcard.h"
#include "Windows/FileFind.h"
#include "7zip/Common/FileStreams.h"
#include "7zip/Common/StreamUtils.h"

#include "XrHandler.h"

#include "TestCallbacks.h"
#include "TestData.h"

using namespace NArchive;
using namespace NArchive::NXr;
using namespace NXrTest;

namespace {

void AddXrFiles(const FString &path, std::vector<FString> &files)
{
  NWindows::NFile::NFind::CFileInfo info;
  if (!info.Find(path))
    return;
  if (!info.IsDir())
  {
    files.push_back(path);
    return;
  }
  NWindows::NFile::NFind::CEnumerator enumerator;
  enumerator.SetDirPrefix(path + FTEXT("\\"));
  NWindows::NFile::NFind::CFileInfo child;
  while (enumerator.Next(child))
  {
    const FString childPath = path + FTEXT("\\") + child.Name;
    if (child.IsDir())
      AddXrFiles(childPath, files);
    else if (child.Name.Len() > 3 && StringsAreEqualNoCase_Ascii(child.Name.RightPtr(3), ".xr"))
      files.push_back(childPath);
  }
}

std::vector<FString> GetTestFiles()
{
  std::vector<FString> files;
  // Read as UTF-16: getenv() would give the ANSI code page and lose characters such as the
  // Cyrillic in some game folders.
  const wchar_t *list = _wgetenv(L"XR_TEST_FILES");
  if (!list)
    return files;
  const UString s(list);
  int start = 0;
  for (;;)
  {
    const int end = s.Find(L';', (unsigned)start);
    UString path = s.Mid((unsigned)start, (unsigned)((end < 0 ? (int)s.Len() : end) - start));
    path.Trim();
    if (!path.IsEmpty())
      AddXrFiles(us2fs(path), files);
    if (end < 0)
      break;
    start = end + 1;
  }
  return files;
}

CBytes ReadFile(const FString &path)
{
  CInFileStream *spec = new CInFileStream;
  CMyComPtr<IInStream> stream = spec;
  UInt64 size = 0;
  if (!spec->Open(path) || !spec->GetLength(size))
    return CBytes();
  CBytes bytes((size_t)size);
  size_t processed = bytes.size();
  if (ReadStream(stream, bytes.data(), &processed) != S_OK)
    processed = 0;
  bytes.resize(processed);
  return bytes;
}

std::string Utf8(const FString &path)
{
  return std::string(UnicodeStringToMultiByte(fs2us(path), CP_UTF8).Ptr());
}

// shortcut: the kinds the rewrite reads so far; remove when all six are done (phase 4).
bool IsSupportedKindName(const FString &path)
{
  UString name = fs2us(path);
  name.MakeLower_Ascii();
  return name.Find(L"lanims") >= 0 || name.Find(L"senvironment") >= 0 || name.Find(L"shaders_xrlc") >= 0
      || name.Find(L"gamemtl") >= 0 || name.Find(L"shaders.xr") >= 0;
}

class RealFiles : public testing::Test
{
protected:
  void SetUp() override
  {
    for (const FString &path : GetTestFiles())
      if (IsSupportedKindName(path))
        Files.push_back(path);
    if (Files.empty())
      GTEST_SKIP() << "XR_TEST_FILES is not set or has no files of the kinds read so far";
  }

  std::vector<FString> Files;
};

TEST_F(RealFiles, OpenWithEveryEntryAsText)
{
  for (const FString &path : Files)
  {
    SCOPED_TRACE(Utf8(path));
    const CBytes file = ReadFile(path);
    CMyComPtr<IInArchive> handler = CreateHandler();
    ASSERT_EQ(handler->Open(MakeInStream(file), nullptr, nullptr), S_OK);
    UInt32 numItems = 0;
    handler->GetNumberOfItems(&numItems);
    unsigned numRaw = 0;
    for (UInt32 i = 0; i < numItems; i++)
    {
      const UString itemPath = GetStringProp(handler, i, kpidPath);
      if (itemPath.Len() > 4 && StringsAreEqualNoCase_Ascii(itemPath.RightPtr(4), ".bin"))
      {
        numRaw++;
        ADD_FAILURE() << "raw entry " << Utf8(us2fs(itemPath));
      }
    }
    printf("  %-13ls %5u entries %u raw  %s\n", GetArcStringProp(handler, kpidUserDefined).Ptr(), numItems, numRaw,
        Utf8(path).c_str());
  }
}

TEST_F(RealFiles, UnchangedUpdateWritesTheSameBytes)
{
  for (const FString &path : Files)
  {
    SCOPED_TRACE(Utf8(path));
    const CBytes file = ReadFile(path);
    CMyComPtr<IInArchive> handler = CreateHandler();
    ASSERT_EQ(handler->Open(MakeInStream(file), nullptr, nullptr), S_OK);
    UInt32 numItems = 0;
    handler->GetNumberOfItems(&numItems);
    std::vector<CUpdateEntry> entries;
    for (UInt32 i = 0; i < numItems; i++)
      entries.push_back(Keep((Int32)i));
    CBytes out;
    ASSERT_EQ(RunUpdate(handler, entries, out), S_OK);
    EXPECT_TRUE(out == file);
  }
}

struct CTexts
{
  std::vector<std::wstring> Paths;
  std::vector<CBytes> Data;
};

CTexts ExtractAll(IInArchive *handler)
{
  CTexts texts;
  UInt32 numItems = 0;
  handler->GetNumberOfItems(&numItems);
  CExtractCallback *spec = new CExtractCallback;
  CMyComPtr<IArchiveExtractCallback> callback = spec;
  EXPECT_EQ(handler->Extract(nullptr, (UInt32)(Int32)-1, 0, callback), S_OK);
  for (UInt32 i = 0; i < numItems; i++)
  {
    texts.Paths.push_back(std::wstring(GetStringProp(handler, i, kpidPath).Ptr()));
    texts.Data.push_back(spec->Results.Data.at(i));
  }
  return texts;
}

// Every extracted text, packed into a new file in the same order, shows the same text again: the
// text holds everything that matters. For all kinds but shaders, whose leftover bytes come only
// from the entries that texts replace, the bytes are the original ones too.
TEST_F(RealFiles, NewFileFromTheTextIsTheSame)
{
  for (const FString &path : Files)
  {
    SCOPED_TRACE(Utf8(path));
    const CBytes file = ReadFile(path);
    CMyComPtr<IInArchive> handler = CreateHandler();
    ASSERT_EQ(handler->Open(MakeInStream(file), nullptr, nullptr), S_OK);
    const CTexts texts = ExtractAll(handler);

    std::vector<CUpdateEntry> entries;
    for (size_t i = 0; i < texts.Paths.size(); i++)
      entries.push_back(NewFile(texts.Paths[i], texts.Data[i]));
    CBytes out;
    ASSERT_EQ(RunUpdate(CreateHandler(), entries, out), S_OK);
    if (GetArcStringProp(handler, kpidUserDefined) != L"shaders")
      EXPECT_TRUE(out == file);

    CMyComPtr<IInArchive> reopened = CreateHandler();
    ASSERT_EQ(reopened->Open(MakeInStream(out), nullptr, nullptr), S_OK);
    const CTexts again = ExtractAll(reopened);
    EXPECT_TRUE(again.Paths == texts.Paths);
    EXPECT_TRUE(again.Data == texts.Data);
  }
}

// Saving every entry's own text over it, as an editor would, gives the original bytes.
TEST_F(RealFiles, SavingEachTextOverItsEntryKeepsTheBytes)
{
  for (const FString &path : Files)
  {
    SCOPED_TRACE(Utf8(path));
    const CBytes file = ReadFile(path);
    CMyComPtr<IInArchive> handler = CreateHandler();
    ASSERT_EQ(handler->Open(MakeInStream(file), nullptr, nullptr), S_OK);
    const CTexts texts = ExtractAll(handler);
    std::vector<CUpdateEntry> entries;
    for (size_t i = 0; i < texts.Paths.size(); i++)
      entries.push_back(Replace((Int32)i, texts.Paths[i], texts.Data[i]));
    CBytes out;
    ASSERT_EQ(RunUpdate(handler, entries, out), S_OK);
    EXPECT_TRUE(out == file);
  }
}

} // namespace
