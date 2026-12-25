// The kinds of .xr files: recognition, text form, and exact conversion back.

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "Archive/IArchive.h"

#include "Common/StringConvert.h"

#include "Cp1251.h"
#include "XrFormat.h"

#include "TestData.h"

using namespace NArchive;
using namespace NArchive::NXr;
using namespace NXrTest;

namespace {

TEST(Cp1251, ConvertsEveryByteAndBack)
{
  AString bytes;
  for (unsigned c = 1; c < 0x100; c++)
    bytes.Add_Char((char)(Byte)c);
  const UString unicode = Cp1251ToUnicode(bytes);
  ASSERT_EQ(unicode.Len(), bytes.Len());
#ifdef _WIN32
  EXPECT_EQ(unicode, MultiByteToUnicodeString(bytes, 1251));
#endif
  AString back;
  ASSERT_TRUE(UnicodeToCp1251(unicode, back));
  EXPECT_EQ(back, bytes);
}

struct COpened
{
  bool Ok = false;
  EKind Kind = kNumKinds;
  CObjectVector<CEntry> Entries;
};

COpened Open(const CBytes &file)
{
  COpened result;
  result.Ok = OpenFile(file.data(), file.size(), result.Kind, result.Entries);
  return result;
}

std::string TextOf(const CEntry &entry)
{
  return ToString(ToBytes(entry.Text));
}

// Builds a new file of (kind) with one entry compiled from (text), and returns that entry's bytes.
CBytes Compile(EKind kind, const std::string &name, const std::string &text, AString *error = nullptr)
{
  CObjectVector<CNewEntry> entries;
  CNewEntry &entry = entries.AddNew();
  entry.Name = name.c_str();
  entry.Text.CopyFrom((const Byte *)text.data(), text.size());
  CByteBuffer file;
  CBuildError e;
  if (GetFormat(kind).Build(entries, nullptr, file, e) != S_OK)
  {
    if (error)
      *error = e.Message;
    return CBytes();
  }
  const COpened opened = Open(ToBytes(file));
  return opened.Ok && opened.Entries.Size() == 1 ? ToBytes(opened.Entries[0].Record) : CBytes{ 0xFF };
}

// Writes the file again from its unchanged entries.
CBytes Join(EKind kind, const COpened &opened)
{
  CObjectVector<CNewEntry> entries;
  FOR_VECTOR (i, opened.Entries)
  {
    CNewEntry &entry = entries.AddNew();
    entry.Name = opened.Entries[i].Name;
    entry.Kept = true;
    entry.Record = opened.Entries[i].Record;
  }
  CByteBuffer file;
  CBuildError error;
  EXPECT_EQ(GetFormat(kind).Build(entries, nullptr, file, error), S_OK);
  return ToBytes(file);
}

// --- shaders_xrlc.xr

TEST(ShadersXrlc, TextForm)
{
  const CBytes file = XrlcFile({ XrlcRecord("flora\\leaf", 0x1E, 0.6f, 0.25f, 1.0f, { '0', 0, 'x' }) });
  const COpened opened = Open(file);
  ASSERT_TRUE(opened.Ok);
  EXPECT_EQ(opened.Kind, kKind_ShadersXrlc);
  ASSERT_EQ(opened.Entries.Size(), 1u);
  const CEntry &entry = opened.Entries[0];
  EXPECT_STREQ(entry.Name, "flora\\leaf");
  EXPECT_FALSE(entry.Raw);
  EXPECT_EQ(TextOf(entry),
      "[shader_xrlc]\r\n"
      "flags = rendering, optimize_uv, light_vertex, light_cast_shadow\r\n"
      "vert_translucency = 0.6\r\n"
      "vert_ambient = 0.25\r\n"
      "lm_density = 1\r\n"
      "name_padding = 300078\r\n");
  EXPECT_EQ(Join(kKind_ShadersXrlc, opened), file);
}

TEST(ShadersXrlc, CompilesNewTextAndKeepsUnknownFlags)
{
  const CBytes record = Compile(kKind_ShadersXrlc, "default",
      "[shader_xrlc]\nflags = collision, 0x40\nvert_translucency = 0.5\nvert_ambient = 0\nlm_density = 2\n");
  EXPECT_EQ(record, XrlcRecord("default", 0x41, 0.5f, 0.0f, 2.0f));
}

TEST(ShadersXrlc, NamesAndPaddingMustFit)
{
  AString error;
  EXPECT_TRUE(Compile(kKind_ShadersXrlc, std::string(128, 'a'),
      "[shader_xrlc]\nflags =\nvert_translucency = 0\nvert_ambient = 0\nlm_density = 1\n", &error).empty());
  EXPECT_STREQ(error, "the name is longer than 127 characters");
  EXPECT_TRUE(Compile(kKind_ShadersXrlc, std::string(120, 'a'),
      "[shader_xrlc]\nflags =\nvert_translucency = 0\nvert_ambient = 0\nlm_density = 1\nname_padding = 0102030405060708\n",
      &error).empty());
  EXPECT_STREQ(error, "name_padding doesn't fit after the name");
}

TEST(ShadersXrlc, RefusesValuesThatWouldntOpenAgain)
{
  for (const char *values : { "flags = 0x100\nvert_translucency = 0\nvert_ambient = 0\nlm_density = 1\n",
           "flags =\nvert_translucency = nan\nvert_ambient = 0\nlm_density = 1\n",
           "flags =\nvert_translucency = 0\nvert_ambient = 0x7F800000\nlm_density = 1\n",
           "flags =\nvert_translucency = 0\nvert_ambient = 0\nlm_density = 2e6\n" })
  {
    AString error;
    EXPECT_TRUE(Compile(kKind_ShadersXrlc, "a", std::string("[shader_xrlc]\n") + values, &error).empty()) << values;
    EXPECT_STREQ(error, "the numbers must be finite and at most 1e6, and the flags at most 0xFF");
  }
}

TEST(ShadersXrlc, RecognizedOnlyByPlausibleRecords)
{
  const CBytes good = XrlcFile({ XrlcRecord("a", 1, 0, 0, 1), XrlcRecord("b", 0x3F, 1, 1, 0.5f) });
  EXPECT_EQ(CheckFileStart(good.data(), good.size()), (UInt32)k_IsArc_Res_YES);
  EXPECT_EQ(CheckFileStart(good.data(), 200), (UInt32)k_IsArc_Res_NEED_MORE);

  CBytes badFlags = good;
  badFlags[128 + 1] = 1; // flags 0x101
  EXPECT_EQ(CheckFileStart(badFlags.data(), badFlags.size()), (UInt32)k_IsArc_Res_NO);

  const CBytes badFloat = XrlcFile({ XrlcRecord("a", 1, 1e30f, 0, 1) });
  EXPECT_EQ(CheckFileStart(badFloat.data(), badFloat.size()), (UInt32)k_IsArc_Res_NO);

  CBytes noName = good;
  noName[0] = 0;
  EXPECT_EQ(CheckFileStart(noName.data(), noName.size()), (UInt32)k_IsArc_Res_NO);

  CBytes controlChar = good;
  controlChar[0] = '\t';
  EXPECT_EQ(CheckFileStart(controlChar.data(), controlChar.size()), (UInt32)k_IsArc_Res_NO);

  CBytes partial = good;
  partial.pop_back();
  EXPECT_FALSE(Open(partial).Ok);
}

// --- senvironment.xr

TEST(Senvironment, TextForm)
{
  const CBytes file = SenvFile({ SenvRecord("forest", -1000, 15), SenvRecord("cave", 2, 8) });
  const COpened opened = Open(file);
  ASSERT_TRUE(opened.Ok);
  EXPECT_EQ(opened.Kind, kKind_Senvironment);
  ASSERT_EQ(opened.Entries.Size(), 2u);
  EXPECT_STREQ(opened.Entries[1].Name, "cave");
  EXPECT_EQ(TextOf(opened.Entries[0]),
      "[sound_environment]\r\n"
      "room = -1000\r\n"
      "room_hf = -999.75\r\n"
      "room_rolloff_factor = -999.5\r\n"
      "decay_time = -999.25\r\n"
      "decay_hf_ratio = -999\r\n"
      "reflections = -998.75\r\n"
      "reflections_delay = -998.5\r\n"
      "reverb = -998.25\r\n"
      "reverb_delay = -998\r\n"
      "environment_size = -997.75\r\n"
      "environment_diffusion = -997.5\r\n"
      "air_absorption_hf = -997.25\r\n"
      "eax_environment = 15\r\n");
  EXPECT_EQ(Join(kKind_Senvironment, opened), file);
}

TEST(Senvironment, OtherVersionsAreShownRaw)
{
  const CBytes file = SenvFile({ SenvRecord("old", 1, 0, 3), SenvRecord("new", 1, 0) });
  const COpened opened = Open(file);
  ASSERT_TRUE(opened.Ok);
  EXPECT_TRUE(opened.Entries[0].Raw);
  EXPECT_STREQ(opened.Entries[0].Name, "old");
  EXPECT_FALSE(opened.Entries[1].Raw);
  EXPECT_EQ(Join(kKind_Senvironment, opened), file);
}

TEST(Senvironment, ChunksMustBeNumbered)
{
  CBytes file;
  PutChunk(file, 0, SenvRecord("a", 1, 0));
  PutChunk(file, 2, SenvRecord("b", 1, 0));
  EXPECT_EQ(CheckFileStart(file.data(), file.size()), (UInt32)k_IsArc_Res_NO);
  EXPECT_FALSE(Open(file).Ok);

  const CBytes good = SenvFile({ SenvRecord("a", 1, 0) });
  EXPECT_EQ(CheckFileStart(good.data(), 20), (UInt32)k_IsArc_Res_NEED_MORE);
  CBytes badVersion = good;
  badVersion[8] = 9;
  EXPECT_EQ(CheckFileStart(badVersion.data(), badVersion.size()), (UInt32)k_IsArc_Res_NO);
}

// --- lanims.xr

TEST(Lanims, TextForm)
{
  const CBytes file = LanimsFile({
      LanimRecord("light\\blink", 15, 30, { { 0, 0xFF102030 }, { 15, 0x80FFFFFF } }),
      LanimRecord("empty", 1, 0, {}) });
  const COpened opened = Open(file);
  ASSERT_TRUE(opened.Ok);
  EXPECT_EQ(opened.Kind, kKind_Lanims);
  ASSERT_EQ(opened.Entries.Size(), 2u);
  EXPECT_STREQ(opened.Entries[0].Name, "light\\blink");
  EXPECT_EQ(TextOf(opened.Entries[0]),
      "[light_animation]\r\n"
      "fps = 15\r\n"
      "frame_count = 30\r\n"
      "\r\n"
      "[keys]\r\n"
      "0 = 16, 32, 48, 255\r\n"
      "15 = 255, 255, 255, 128\r\n");
  EXPECT_EQ(TextOf(opened.Entries[1]), "[light_animation]\r\nfps = 1\r\nframe_count = 0\r\n\r\n[keys]\r\n");
  EXPECT_EQ(Join(kKind_Lanims, opened), file);
}

TEST(Lanims, KeysKeepTheirOrder)
{
  const CBytes record = LanimRecord("a", 10, 5, { { 9, 1 }, { 2, 2 }, { 2, 3 } });
  const COpened opened = Open(LanimsFile({ record }));
  ASSERT_TRUE(opened.Ok);
  EXPECT_FALSE(opened.Entries[0].Raw);
  EXPECT_EQ(ToBytes(opened.Entries[0].Record), record);
}

TEST(Lanims, BadColorsAreReported)
{
  AString error;
  EXPECT_TRUE(Compile(kKind_Lanims, "a", "[light_animation]\nfps = 1\nframe_count = 1\n[keys]\n0 = 1, 2, 3\n", &error).empty());
  EXPECT_STREQ(error, "line 5: expected red, green, blue, alpha, each from 0 to 255");
  EXPECT_TRUE(Compile(kKind_Lanims, "a", "[light_animation]\nfps = 1\nframe_count = 1\n[keys]\nx = 1, 2, 3, 4\n", &error).empty());
  EXPECT_STREQ(error, "line 5: expected a frame number before =");
  EXPECT_TRUE(Compile(kKind_Lanims, "a", "[light_animation]\nfps = 1\nframe_count = 1\n", &error).empty());
  EXPECT_STREQ(error, "missing section [keys]");
}

TEST(Lanims, UnusualRecordsAreShownRaw)
{
  // An extra chunk that the plugin doesn't know.
  CBytes record = LanimRecord("odd", 1, 1, {});
  PutChunk(record, 3, { 1, 2, 3 });
  const CBytes file = LanimsFile({ record });
  const COpened opened = Open(file);
  ASSERT_TRUE(opened.Ok);
  EXPECT_TRUE(opened.Entries[0].Raw);
  EXPECT_STREQ(opened.Entries[0].Name, "odd");
  EXPECT_EQ(Join(kKind_Lanims, opened), file);
}

TEST(Lanims, OnlyVersion1FilesOpen)
{
  const CBytes version0 = LanimsFile({ LanimRecord("a", 1, 1, {}) }, 0);
  EXPECT_EQ(CheckFileStart(version0.data(), version0.size()), (UInt32)k_IsArc_Res_NO);

  CBytes trailing = LanimsFile({ LanimRecord("a", 1, 1, {}) });
  trailing.push_back(0);
  EXPECT_FALSE(Open(trailing).Ok);

  const CBytes empty = LanimsFile({});
  const COpened opened = Open(empty);
  ASSERT_TRUE(opened.Ok);
  EXPECT_EQ(opened.Entries.Size(), 0u);
}

// --- all kinds

TEST(Kinds, TextTellsTheKind)
{
  EKind kind;
  const std::string lanim = "; comment\n[light_animation]\n";
  EXPECT_TRUE(FindKindOfText((const Byte *)lanim.data(), lanim.size(), kind));
  EXPECT_EQ(kind, kKind_Lanims);
  const std::string other = "[weapon]\n";
  EXPECT_FALSE(FindKindOfText((const Byte *)other.data(), other.size(), kind));
}

TEST(Kinds, TextOfAnotherKindDoesNotCompile)
{
  AString error;
  EXPECT_TRUE(Compile(kKind_Senvironment, "a", "[light_animation]\nfps = 1\n", &error).empty());
  EXPECT_STREQ(error, "line 1: unknown section");
}

TEST(Kinds, OtherFilesAreNotRecognized)
{
  const std::string ltx = "[section]\r\nkey = value\r\n";
  EXPECT_EQ(CheckFileStart((const Byte *)ltx.data(), ltx.size()), (UInt32)k_IsArc_Res_NO);
  const CBytes zeros(1000, 0);
  EXPECT_EQ(CheckFileStart(zeros.data(), zeros.size()), (UInt32)k_IsArc_Res_NO);
  EXPECT_FALSE(Open(zeros).Ok);
}

TEST(PathNames, ExtensionDecidesTheForm)
{
  AString name, ext;
  bool raw = true;
  EXPECT_EQ(PathToEntryName(UString(L"flora/leaf.LTX"), name, ext, raw), S_OK);
  EXPECT_STREQ(name, "flora\\leaf");
  EXPECT_STREQ(ext, ".ltx");
  EXPECT_FALSE(raw);
  EXPECT_EQ(PathToEntryName(UString(L"\\a.b.bin"), name, ext, raw), S_OK);
  EXPECT_STREQ(name, "a.b");
  EXPECT_STREQ(ext, ".ltx");
  EXPECT_TRUE(raw);
  EXPECT_EQ(PathToEntryName(UString(L"fx\\smoke.Pe.bin"), name, ext, raw), S_OK);
  EXPECT_STREQ(name, "fx\\smoke");
  EXPECT_STREQ(ext, ".pe");
  EXPECT_TRUE(raw);
  EXPECT_EQ(PathToEntryName(UString(L"fx\\smoke.pg"), name, ext, raw), S_OK);
  EXPECT_STREQ(ext, ".pg");
  EXPECT_FALSE(raw);
  EXPECT_EQ(PathToEntryName(UString(L"\x043B\x0435\x0441.ltx"), name, ext, raw), S_OK);
  EXPECT_STREQ(name, "\xEB\xE5\xF1");

  EXPECT_EQ(PathToEntryName(UString(L"a.txt"), name, ext, raw), k_hres_WrongType);
  EXPECT_EQ(PathToEntryName(UString(L"folder.ltx\\a"), name, ext, raw), k_hres_WrongType);
  EXPECT_EQ(PathToEntryName(UString(L".ltx"), name, ext, raw), k_hres_BadName);
  EXPECT_EQ(PathToEntryName(UString(L"a\\\\b.ltx"), name, ext, raw), k_hres_BadName);
  EXPECT_EQ(PathToEntryName(UString(L"materials\\..\\creatures\\earth.ltx"), name, ext, raw), k_hres_BadName);
  EXPECT_EQ(PathToEntryName(UString(L".\\earth.ltx"), name, ext, raw), k_hres_BadName);
  EXPECT_EQ(PathToEntryName(UString(L"a\\..ltx"), name, ext, raw), k_hres_BadName);
  EXPECT_EQ(PathToEntryName(UString(L"a..b\\.hidden.ltx"), name, ext, raw), S_OK);
  EXPECT_EQ(PathToEntryName(UString(L"\x00FC.ltx"), name, ext, raw), k_hres_NotInCodePage);
}

} // namespace
