// shaders.xr: blenders, constants and matrices, through the handler.

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "Archive/IArchive.h"

#include "XrHandler.h"

#include "TestCallbacks.h"
#include "TestData.h"

using namespace NArchive;
using namespace NArchive::NXr;
using namespace NXrTest;

namespace {

const std::string kLeftover = "old_name";

CBytes SampleFile()
{
  return ShadersFile({ ConstantRecord("$user$glow") }, { MatrixRecord("0000", 1, 1), MatrixRecord("0001", 3, 0) },
      { BlenderRecord("LmBmmD", "default", kLeftover, "$base0", "tex"), BlenderRecord("S_SET", "effects\\glow") },
      { "default", "effects\\glow" });
}

const std::string kDefaultText =
    "[blender]\r\n"
    "class = LmBmmD\r\n"
    "computer = ALEXMX\r\n"
    "time = 1017657547\r\n"
    "version = 1\r\n"
    "\r\n"
    "[properties]\r\n"
    "marker = General\r\n"
    "integer Priority = 1, 0, 3\r\n"
    "bool Strict sorting = off\r\n"
    "marker = Base Texture\r\n"
    "texture Name = $base0\r\n"
    "matrix Transform = $null\r\n"
    "float Ref = -0.5, -1, 1\r\n"
    "token Blending = 1 ; BLEND\r\n"
    "items = SET, BLEND, ADD\r\n";

class Shaders : public testing::Test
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

  UInt32 NumItems()
  {
    UInt32 n = 0;
    Arc->GetNumberOfItems(&n);
    return n;
  }

  std::wstring Path(UInt32 index) { return std::wstring(GetStringProp(Arc, index, kpidPath).Ptr()); }

  std::string Text(UInt32 index)
  {
    CExtractCallback *spec = new CExtractCallback;
    CMyComPtr<IArchiveExtractCallback> callback = spec;
    const UInt32 indices[1] = { index };
    EXPECT_EQ(Arc->Extract(indices, 1, 0, callback), S_OK);
    return ToString(spec->Results.Data.at(index));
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

TEST_F(Shaders, EntriesInThreeFolders)
{
  OpenBytes(SampleFile());
  ASSERT_EQ(NumItems(), 5u);
  EXPECT_EQ(Path(0), L"constants\\$user$glow.ltx");
  EXPECT_EQ(Path(1), L"matrices\\0000.ltx");
  EXPECT_EQ(Path(3), L"blenders\\default.ltx");
  EXPECT_EQ(Path(4), L"blenders\\effects\\glow.ltx");
  EXPECT_EQ(GetArcStringProp(Arc, kpidUserDefined), L"shaders");
}

TEST_F(Shaders, BlenderTextLeavesOutLeftovers)
{
  OpenBytes(SampleFile());
  EXPECT_EQ(Text(3), kDefaultText);
}

TEST_F(Shaders, ConstantAndMatrixText)
{
  OpenBytes(SampleFile());
  EXPECT_EQ(Text(0),
      "[constant]\r\n"
      "r = sin, 0.5, 0.25, 0, 2 ; function, offset, amplitude, phase, frequency\r\n"
      "g = constant, 0, 1, 0, 1\r\nb = constant, 0, 1, 0, 1\r\na = constant, 0, 1, 0, 1\r\n");
  EXPECT_EQ(Text(2),
      "[matrix]\r\n"
      "mode = c_refl\r\n"
      "tcm =\r\n"
      "scale_u = constant, 0, 1, 0, 1 ; function, offset, amplitude, phase, frequency\r\n"
      "scale_v = constant, 1, 1, 0, 1\r\nrotate = constant, 2, 1, 0, 1\r\nscroll_u = constant, 3, 1, 0, 1\r\n"
      "scroll_v = constant, 4, 1, 0, 1\r\n");
}

TEST_F(Shaders, SavingTheTextOverItsBlenderKeepsTheLeftovers)
{
  OpenBytes(SampleFile());
  std::vector<CUpdateEntry> entries;
  for (UInt32 i = 0; i < NumItems(); i++)
    entries.push_back(Replace((Int32)i, Path(i), ToBytes(Text(i))));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(Shaders, EditedValuesAreWrittenOverTheLeftovers)
{
  OpenBytes(SampleFile());
  std::string text = kDefaultText;
  text.replace(text.find("$base0"), 6, "$base1");
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[3] = Replace(3, Path(3), ToBytes(text));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, ShadersFile({ ConstantRecord("$user$glow") }, { MatrixRecord("0000", 1, 1), MatrixRecord("0001", 3, 0) },
      { BlenderRecord("LmBmmD", "default", kLeftover, "$base1", "tex"), BlenderRecord("S_SET", "effects\\glow") },
      { "default", "effects\\glow" }));
}

TEST_F(Shaders, NewBlendersHaveNoLeftovers)
{
  OpenBytes(SampleFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"blenders/new.ltx", ToBytes(kDefaultText)));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  EXPECT_EQ(out, ShadersFile({ ConstantRecord("$user$glow") }, { MatrixRecord("0000", 1, 1), MatrixRecord("0001", 3, 0) },
      { BlenderRecord("LmBmmD", "default", kLeftover, "$base0", "tex"), BlenderRecord("S_SET", "effects\\glow"),
        BlenderRecord("LmBmmD", "new") },
      { "default", "effects\\glow", "new" }));
}

TEST_F(Shaders, RenamingKeepsTheOtherBytes)
{
  OpenBytes(SampleFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[3] = Rename(3, L"blenders/plain.ltx");
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  // The shorter name is written over the old one, as the SDK did.
  CBytes renamed = BlenderRecord("LmBmmD", "default", kLeftover, "$base0", "tex");
  memcpy(renamed.data() + 8, "plain", 6);
  EXPECT_EQ(out, ShadersFile({ ConstantRecord("$user$glow") }, { MatrixRecord("0000", 1, 1), MatrixRecord("0001", 3, 0) },
      { renamed, BlenderRecord("S_SET", "effects\\glow") }, { "plain", "effects\\glow" }));
}

TEST_F(Shaders, ErrorsSayTheLine)
{
  OpenBytes(SampleFile());
  struct
  {
    std::string From, To, Error;
  } cases[] = {
    { "bool Strict sorting = off", "boolean Strict sorting = off",
      "line 10: expected marker, items, or a type (matrix, constant, texture, integer, float, bool, token) and a name" },
    { "integer Priority = 1, 0, 3", "integer Priority = 1, 0", "line 9: expected value, minimum, maximum" },
    { "bool Strict sorting = off", "bool Strict sorting = maybe", "line 10: expected on or off" },
    { "texture Name = $base0", "texture Name = " + std::string(64, 'x'), "line 12: longer than 63 characters" },
    { "marker = General", "items = A", "line 8: items must follow a token" },
    { "class = LmBmmD", "class = Lm BmmD", "class must be 1 to 8 characters without spaces" },
  };
  for (const auto &c : cases)
  {
    std::string text = kDefaultText;
    text.replace(text.find(c.From), c.From.size(), c.To);
    std::vector<CUpdateEntry> entries = KeepAll();
    entries[3] = Replace(3, Path(3), ToBytes(text));
    CBytes out;
    EXPECT_EQ(Update(entries, out), k_hres_BadText) << c.To;
    EXPECT_EQ(std::string(Spec->LastError.Ptr()), "blenders\\default.ltx: " + c.Error);
  }
}

TEST_F(Shaders, EntriesBelongInTheirFolders)
{
  OpenBytes(SampleFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"default2.ltx", ToBytes(kDefaultText)));
  CBytes out;
  EXPECT_EQ(Update(entries, out), k_hres_BadName);
  EXPECT_STREQ(Spec->LastError, "default2.ltx: shaders.xr has only blenders\\, constants\\ and matrices\\");
}

TEST(ShadersFormat, RecognizedByItsChunks)
{
  const CBytes file = SampleFile();
  EXPECT_EQ(CheckFileStart(file.data(), file.size()), (UInt32)k_IsArc_Res_YES);
  EXPECT_EQ(CheckFileStart(file.data(), 300), (UInt32)k_IsArc_Res_NEED_MORE);

  CBytes badNames = file;
  badNames.back() = 'x'; // the names chunk no longer matches the blenders
  EKind kind;
  CObjectVector<CEntry> entries;
  EXPECT_FALSE(OpenFile(badNames.data(), badNames.size(), kind, entries));
}

} // namespace
