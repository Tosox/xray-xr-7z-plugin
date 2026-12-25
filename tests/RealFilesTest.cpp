// Opt-in tests against the games' .xr files, which are copyrighted and can't be kept in the
// repository. Set XR_TEST_FILES to a semicolon-separated list of .xr files or folders, which
// are searched for *.xr, e.g.
//   XR_TEST_FILES=C:\Games\SoC\unpacked;C:\Software\X-Ray CoP SDK\editors\gamedata

#include <stdio.h>
#include <stdlib.h>

#include <filesystem>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "CpuArch.h"

#include "Common/MyCom.h"
#include "Common/StringConvert.h"
#include "Common/Wildcard.h"
#include "7zip/Common/FileStreams.h"
#include "7zip/Common/StreamUtils.h"

#include "XrChunks.h"
#include "XrHandler.h"
#include "XrParticleActions.h"

#include "TestCallbacks.h"
#include "TestData.h"

using namespace NArchive;
using namespace NArchive::NXr;
using namespace NXrTest;

namespace {

void AddXrFiles(const FString &path, std::vector<FString> &files)
{
  namespace fs = std::filesystem;
  if (!fs::is_directory(path.Ptr()))
  {
    if (fs::exists(path.Ptr()))
      files.push_back(path);
    return;
  }
  for (const fs::directory_entry &entry : fs::recursive_directory_iterator(path.Ptr()))
  {
    const FString file(entry.path().c_str());
    if (entry.is_regular_file() && file.Len() > 3 && StringsAreEqualNoCase_Ascii(file.RightPtr(3), ".xr"))
      files.push_back(file);
  }
}

std::vector<FString> GetTestFiles()
{
  std::vector<FString> files;
#ifdef _WIN32
  // Read as UTF-16: getenv() would give the ANSI code page and lose characters such as the
  // Cyrillic in some game folders.
  const wchar_t *list = _wgetenv(L"XR_TEST_FILES");
  if (!list)
    return files;
  const UString s(list);
#else
  const char *list = getenv("XR_TEST_FILES");
  if (!list)
    return files;
  const UString s = MultiByteToUnicodeString(list, CP_UTF8);
#endif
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

class RealFiles : public testing::Test
{
protected:
  void SetUp() override
  {
    Files = GetTestFiles();
    if (Files.empty())
      GTEST_SKIP() << "XR_TEST_FILES is not set or has no .xr files";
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
// text holds everything that matters. The bytes are the original ones too, except in shaders and
// particles, whose bytes that the SDK left uninitialized come only from the entries that texts
// replace.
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
    const UString kind = GetArcStringProp(handler, kpidUserDefined);
    if (kind != L"shaders" && kind != L"particles")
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

// The size of each runtime action after its header (type, flags, type), as the SDK of Call of
// Pripyat saves it; only for finding the types in a stored list.
size_t RuntimeActionSize(UInt32 type)
{
  const size_t d = 68; // pDomain
  switch (type)
  {
    case 0: case 1: return d + 12;
    case 3: case 18: return 4;
    case 4: return 20;
    case 5: return 32;
    case 6: case 7: case 8: case 11: return 12;
    case 9: return 12 + d + 12;
    case 10: case 22: return 8;
    case 12: return 0;
    case 13: return 32;
    case 14: case 24: case 31: return 24;
    case 15: case 16: case 17: return d;
    case 19: case 20: return 4 + d;
    case 21: return 5 * d + 32;
    case 23: case 30: return 28;
    case 25: case 27: return 16;
    case 29: return 36;
  }
  return (size_t)0 - 1;
}

// The action types of a stored list, or an empty list if it can't be read.
std::vector<UInt32> StoredTypes(const Byte *p, size_t size)
{
  std::vector<UInt32> types;
  size_t pos = 4;
  while (pos + 12 <= size)
  {
    const UInt32 type = GetUi32(p + pos);
    const size_t n = RuntimeActionSize(type);
    if (n > size - pos - 12)
      return std::vector<UInt32>();
    types.push_back(type);
    pos += 12 + n;
  }
  return pos == size ? types : std::vector<UInt32>();
}

/*
  The plugin's compiler gives the action lists of the games' effects: every byte that the SDK
  defines is the same, for all effects whose actions are of the current version (1) and whose
  list holds those actions. The SDK left the unused fields of domains and, in older versions, bit 0
  of the flags uninitialized; they are masked out.

  Some effects were changed after their list was compiled (by mod tools, or by older SDKs whose
  version 0 actions don't always fit their list); the plugin keeps their stored list as long as
  their actions don't change, so they are only counted.
*/
TEST_F(RealFiles, CompiledActionsMatchTheGames)
{
  unsigned numSame = 0, numOtherList = 0;
  for (const FString &path : Files)
  {
    UString name = fs2us(path);
    name.MakeLower_Ascii();
    if (name.Find(L"particles") < 0)
      continue;
    SCOPED_TRACE(Utf8(path));
    const CBytes file = ReadFile(path);
    CRecordVector<CChunk> top, effects, chunks;
    ASSERT_TRUE(ReadChunks(file.data(), file.size(), top));
    ASSERT_EQ(top.Size(), 3u);
    ASSERT_TRUE(ReadChunks(file.data() + top[1].Offset, top[1].Size, effects));
    unsigned fileSame = 0, fileOther = 0;
    FOR_VECTOR (i, effects)
    {
      const Byte *effect = file.data() + top[1].Offset + effects[i].Offset;
      ASSERT_TRUE(ReadChunks(effect, effects[i].Size, chunks));
      const CChunk *list = nullptr, *editor = nullptr;
      FOR_VECTOR (k, chunks)
      {
        if (chunks[k].Id == 4)
          list = &chunks[k];
        if (chunks[k].Id == 0x24)
          editor = &chunks[k];
      }
      ASSERT_TRUE(list && editor);
      CObjectVector<CParticleAction> actions;
      ASSERT_TRUE(ReadEditorActions(effect + editor->Offset, editor->Size, actions));
      CByteWriter compiled;
      CByteBuffer mask;
      CompileActions(actions, compiled, &mask);
      bool same = (compiled.GetSize() == list->Size);
      size_t firstDiff = 0;
      for (size_t b = 0; same && b < compiled.GetSize(); b++)
        if (((compiled.GetData()[b] ^ effect[list->Offset + b]) & mask[b]) != 0)
        {
          same = false;
          firstDiff = b;
        }
      if (same)
      {
        fileSame++;
        continue;
      }
      fileOther++;

      bool current = true;
      std::vector<UInt32> types;
      FOR_VECTOR (k, actions)
      {
        current = current && actions[k].Version == 1;
        if (actions[k].Flags & 1)
          types.push_back(actions[k].Type == 26 || actions[k].Type == 28 ? actions[k].Type - 1 : actions[k].Type);
      }
      if (current && StoredTypes(effect + list->Offset, list->Size) == types)
        ADD_FAILURE() << "effect " << i << ": the compiled list differs at byte " << firstDiff;
    }
    printf("  %5u compiled the same, %4u with another list  %s\n", fileSame, fileOther, Utf8(path).c_str());
    numSame += fileSame;
    numOtherList += fileOther;
  }
  printf("  %u effects compiled the same, %u have another list\n", numSame, numOtherList);
}

} // namespace
