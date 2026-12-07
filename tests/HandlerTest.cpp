// The handler as 7-Zip drives it: listing, extraction and updates.

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "Common/MyCom.h"
#include "Windows/PropVariant.h"

#include "XrHandler.h"

#include "TestCallbacks.h"
#include "TestData.h"

using namespace NArchive;
using namespace NArchive::NXr;
using namespace NXrTest;

namespace {

const std::string kForestText =
    "[sound_environment]\r\nroom = 1\r\nroom_hf = 1.25\r\nroom_rolloff_factor = 1.5\r\n"
    "decay_time = 1.75\r\ndecay_hf_ratio = 2\r\nreflections = 2.25\r\nreflections_delay = 2.5\r\n"
    "reverb = 2.75\r\nreverb_delay = 3\r\nenvironment_size = 3.25\r\nenvironment_diffusion = 3.5\r\n"
    "air_absorption_hf = 3.75\r\neax_environment = 7\r\n";

CBytes SampleSenvFile()
{
  return SenvFile({ SenvRecord("forest", 1, 7), SenvRecord("cave\\deep", 2, 8), SenvRecord("house", 3, 9) });
}

class Handler : public testing::Test
{
protected:
  CBytes File;
  CHandler *Spec = nullptr;
  CMyComPtr<IInArchive> Arc;

  void OpenBytes(const CBytes &file)
  {
    File = file;
    Spec = new CHandler;
    Arc = Spec;
    ASSERT_EQ(Arc->Open(MakeInStream(File), nullptr, nullptr), S_OK);
  }

  void NewHandler()
  {
    Spec = new CHandler;
    Arc = Spec;
  }

  UInt32 NumItems()
  {
    UInt32 n = 0;
    Arc->GetNumberOfItems(&n);
    return n;
  }

  std::wstring Path(UInt32 index) { return std::wstring(GetStringProp(Arc, index, kpidPath).Ptr()); }

  CExtractResults ExtractAll()
  {
    CExtractCallback *spec = new CExtractCallback;
    CMyComPtr<IArchiveExtractCallback> callback = spec;
    EXPECT_EQ(Arc->Extract(nullptr, (UInt32)(Int32)-1, 0, callback), S_OK);
    return spec->Results;
  }

  std::vector<CUpdateEntry> KeepAll()
  {
    std::vector<CUpdateEntry> entries;
    for (UInt32 i = 0; i < NumItems(); i++)
      entries.push_back(Keep((Int32)i));
    return entries;
  }

  HRESULT Update(const std::vector<CUpdateEntry> &entries, CBytes &out) { return RunUpdate(Arc, entries, out); }
};

TEST_F(Handler, ListsEntriesAsTextFiles)
{
  OpenBytes(SampleSenvFile());
  ASSERT_EQ(NumItems(), 3u);
  EXPECT_EQ(Path(0), L"forest.ltx");
  EXPECT_EQ(Path(1), L"cave\\deep.ltx");
  EXPECT_EQ(GetUInt64Prop(Arc, 0, kpidSize), kForestText.size());
  EXPECT_EQ(GetUInt64Prop(Arc, 0, kpidPackSize), SenvRecord("forest", 1, 7).size());
  NWindows::NCOM::CPropVariant prop;
  Arc->GetArchiveProperty(kpidPhySize, &prop);
  EXPECT_EQ(prop.uhVal.QuadPart, File.size());
}

TEST_F(Handler, ShowsTheKind)
{
  OpenBytes(SampleSenvFile());
  EXPECT_EQ(GetArcStringProp(Arc, kpidUserDefined), L"senvironment");
}

TEST_F(Handler, ExtractsTheText)
{
  OpenBytes(SampleSenvFile());
  const CExtractResults results = ExtractAll();
  EXPECT_EQ(ToString(results.Data.at(0)), kForestText);
  for (const auto &r : results.Results)
    EXPECT_EQ(r.second, NExtract::NOperationResult::kOK);
  EXPECT_EQ(results.Total, results.LastCompleted);
}

TEST_F(Handler, RefusesOtherFiles)
{
  NewHandler();
  const CBytes ltx = ToBytes(std::string("[section]\r\nkey = value\r\n"));
  EXPECT_EQ(Arc->Open(MakeInStream(ltx), nullptr, nullptr), S_FALSE);
  const CBytes empty;
  EXPECT_EQ(Arc->Open(MakeInStream(empty), nullptr, nullptr), S_FALSE);
}

TEST_F(Handler, UnchangedUpdateWritesTheSameBytes)
{
  OpenBytes(SampleSenvFile());
  CBytes out;
  ASSERT_EQ(Update(KeepAll(), out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(Handler, ReplacingWithTheSameTextWritesTheSameBytes)
{
  OpenBytes(SampleSenvFile());
  const CExtractResults results = ExtractAll();
  std::vector<CUpdateEntry> entries;
  for (UInt32 i = 0; i < NumItems(); i++)
    entries.push_back(Replace((Int32)i, Path(i), results.Data.at(i)));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(Handler, EditedTextIsCompiled)
{
  OpenBytes(SampleSenvFile());
  std::string text = kForestText;
  text.replace(text.find("eax_environment = 7"), 19, "eax_environment = 26 ; edited");
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[0] = Replace(0, L"forest.ltx", ToBytes(text));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, SenvFile({ SenvRecord("forest", 1, 26), SenvRecord("cave\\deep", 2, 8), SenvRecord("house", 3, 9) }));
}

TEST_F(Handler, RenameChangesTheNameInside)
{
  OpenBytes(SampleSenvFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[1] = Rename(1, L"cave/shallow.ltx");
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, SenvFile({ SenvRecord("forest", 1, 7), SenvRecord("cave\\shallow", 2, 8), SenvRecord("house", 3, 9) }));
}

TEST_F(Handler, DeletingRenumbersTheChunks)
{
  OpenBytes(SampleSenvFile());
  CBytes out;
  ASSERT_EQ(Update({ Keep(0), Keep(2) }, out), S_OK);
  EXPECT_EQ(out, SenvFile({ SenvRecord("forest", 1, 7), SenvRecord("house", 3, 9) }));
}

// senvironment.xr and shaders_xrlc.xr have no header: without entries they'd be empty files that
// nothing recognizes, so the last entry can't be deleted.
TEST_F(Handler, KeepsTheLastEntryOfFilesWithoutHeader)
{
  CBytes out;
  OpenBytes(SampleSenvFile());
  EXPECT_EQ(Update({}, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "the file would have no entries left, and an empty file can't be opened again");
  OpenBytes(XrlcFile({ XrlcRecord("default", 1, 0, 0, 1) }));
  EXPECT_EQ(Update({}, out), k_hres_BadText);
}

TEST_F(Handler, AddedFilesGoAtTheEnd)
{
  OpenBytes(SampleSenvFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewDir(L"swamp"));
  entries.push_back(NewFile(L"swamp/open.ltx", ToBytes(kForestText)));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, SenvFile({ SenvRecord("forest", 1, 7), SenvRecord("cave\\deep", 2, 8), SenvRecord("house", 3, 9),
      SenvRecord("swamp\\open", 1, 7) }));
}

TEST_F(Handler, KeepsTheFileOrderWhen7ZipSortsByName)
{
  OpenBytes(SampleSenvFile());
  std::string text = kForestText;
  text.replace(text.find("eax_environment = 7"), 19, "eax_environment = 26");
  CBytes out;
  ASSERT_EQ(Update({ Keep(1), NewFile(L"bog.ltx", ToBytes(kForestText)), Replace(0, L"forest.ltx", ToBytes(text)),
      Keep(2), NewFile(L"arena.ltx", ToBytes(kForestText)) }, out), S_OK);
  EXPECT_EQ(out, SenvFile({ SenvRecord("forest", 1, 26), SenvRecord("cave\\deep", 2, 8), SenvRecord("house", 3, 9),
      SenvRecord("bog", 1, 7), SenvRecord("arena", 1, 7) }));
}

TEST_F(Handler, NewFileTakesTheKindOfItsText)
{
  NewHandler();
  const std::string lanim = "[light_animation]\nfps = 15\nframe_count = 30\n[keys]\n0 = 16, 32, 48, 255\n";
  CBytes out;
  ASSERT_EQ(Update({ NewFile(L"light/blink.ltx", ToBytes(lanim)) }, out), S_OK);
  EXPECT_EQ(out, LanimsFile({ LanimRecord("light\\blink", 15, 30, { { 0, 0xFF102030 } }) }));
}

TEST_F(Handler, NewFileNeedsAText)
{
  NewHandler();
  CBytes out;
  EXPECT_EQ(Update({}, out), k_hres_WrongType);
  EXPECT_EQ(Update({ NewFile(L"a.bin", SenvRecord("a", 1, 0)) }, out), k_hres_WrongType);
  EXPECT_EQ(Update({ NewFile(L"a.ltx", ToBytes(std::string("[weapon]\n"))) }, out), k_hres_WrongType);
}

TEST_F(Handler, RawEntriesAreKeptAndCanBeAdded)
{
  OpenBytes(SenvFile({ SenvRecord("old", 1, 0, 3) }));
  ASSERT_EQ(NumItems(), 1u);
  EXPECT_EQ(Path(0), L"old.bin");
  EXPECT_EQ(ExtractAll().Data.at(0), SenvRecord("old", 1, 0, 3));

  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"older.bin", SenvRecord("older", 1, 0, 2)));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, SenvFile({ SenvRecord("old", 1, 0, 3), SenvRecord("older", 1, 0, 2) }));

  // The name inside must match, and can't be changed.
  EXPECT_EQ(Update({ NewFile(L"other.bin", SenvRecord("older", 1, 0, 2)) }, out), k_hres_BadName);
  EXPECT_EQ(Update({ Rename(0, L"new.bin") }, out), k_hres_RawRename);
  EXPECT_EQ(Update({ Rename(0, L"old.ltx") }, out), k_hres_WrongType);
  EXPECT_EQ(Update({ NewFile(L"junk.bin", { 1, 2, 3 }) }, out), k_hres_BadText);
}

TEST_F(Handler, TextErrorsNameTheFileAndLine)
{
  OpenBytes(SampleSenvFile());
  std::string text = kForestText;
  text.replace(text.find("room = 1"), 8, "room = loud");
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[0] = Replace(0, L"forest.ltx", ToBytes(text));
  CBytes out;
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "forest.ltx: line 2: expected a number");
}

TEST_F(Handler, RefusesTextOfAnotherKind)
{
  OpenBytes(SampleSenvFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"a.ltx", ToBytes(std::string("[light_animation]\nfps = 1\nframe_count = 1\n[keys]\n"))));
  CBytes out;
  EXPECT_EQ(Update(entries, out), k_hres_WrongType);
}

TEST_F(Handler, RefusesNamesThatClash)
{
  OpenBytes(SampleSenvFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"FOREST.ltx", ToBytes(kForestText)));
  CBytes out;
  EXPECT_EQ(Update(entries, out), k_hres_NameInUse);

  entries = KeepAll();
  entries[2] = Rename(2, L"Forest.ltx");
  EXPECT_EQ(Update(entries, out), k_hres_NameInUse);
}

TEST_F(Handler, RefusesOtherFileTypesAndBadNames)
{
  OpenBytes(SampleSenvFile());
  CBytes out;
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"readme.txt", ToBytes(std::string("hello"))));
  EXPECT_EQ(Update(entries, out), k_hres_WrongType);

  entries = KeepAll();
  entries.push_back(NewFile(L"\x00FC.ltx", ToBytes(kForestText)));
  EXPECT_EQ(Update(entries, out), k_hres_NotInCodePage);
}

TEST_F(Handler, XrlcNamesHaveALimit)
{
  OpenBytes(XrlcFile({ XrlcRecord("default", 1, 0, 0, 1) }));
  CBytes out;
  const std::wstring longName(128, L'a');
  EXPECT_EQ(Update({ Rename(0, longName + L".ltx") }, out), k_hres_NameTooLong);
  ASSERT_EQ(Update({ Rename(0, longName.substr(1) + L".ltx") }, out), S_OK);
  EXPECT_EQ(out, XrlcFile({ XrlcRecord(std::string(127, 'a'), 1, 0, 0, 1) }));
}

TEST_F(Handler, AcceptsThePropertiesThat7ZipAlwaysSends)
{
  NewHandler();
  EXPECT_EQ(SetProps(Arc, { { L"x", NWindows::NCOM::CPropVariant((UInt32)5) },
      { L"mt", NWindows::NCOM::CPropVariant(L"on") }, { L"memuse", NWindows::NCOM::CPropVariant(L"p50") } }), S_OK);
  EXPECT_EQ(SetProps(Arc, { { L"xr_mode", NWindows::NCOM::CPropVariant(L"bin") } }), E_INVALIDARG);
}

TEST_F(Handler, FileTimesAreNotStored)
{
  NewHandler();
  CMyComPtr<IOutArchive> out;
  Arc->QueryInterface(IID_IOutArchive, (void **)&out);
  UInt32 type = 0;
  ASSERT_EQ(out->GetFileTimeType(&type), S_OK);
  EXPECT_EQ(type, (UInt32)GET_FileTimeType_NotDefined_for_GetFileTimeType);
}

} // namespace
