// particles.xr: effects as .pe and groups as .pg, and the compiled action lists, through the handler.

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

const std::string kEffectText =
    "[_effect]\r\n"
    "version = 1\r\n"
    "max_particles = 100\r\n"
    "flags = 1 ; sprite\r\n"
    "action_count = 2\r\n"
    "\r\n"
    "[sprite]\r\n"
    "shader = particles\\alpha_add\r\n"
    "texture = pfx\\pfx_smoke\r\n"
    "\r\n"
    "[action_0000]\r\n"
    "action_name = killold\r\n"
    "action_type = 10 ; Kill Old\r\n"
    "version = 1\r\n"
    "flags = 1 ; enabled\r\n"
    "flt_0000 = 5 ; Age Limit\r\n"
    "bool_0000 = off ; Kill Less Than\r\n"
    "\r\n"
    "[action_0001]\r\n"
    "action_name = move\r\n"
    "action_type = 12 ; Move\r\n"
    "version = 1\r\n"
    "flags = 1 ; enabled\r\n";

const std::string kGroupText =
    "[_group]\r\n"
    "version = 3\r\n"
    "flags = 0\r\n"
    "effects_count = 1\r\n"
    "timelimit = 0\r\n"
    "\r\n"
    "[effect_0000]\r\n"
    "effect_name = fx\\smoke\r\n"
    "on_play_child =\r\n"
    "on_birth_child =\r\n"
    "on_death_child =\r\n"
    "time0 = 0\r\n"
    "time1 = 1.5\r\n"
    "flags = 4 ; enabled\r\n";

CBytes SampleEffect(float ageLimit = 5, CTestOwner owner = CTestOwner())
{
  return EffectRecord("fx\\smoke", KillOldAndMoveActions(ageLimit), KillOldAndMoveList(ageLimit), owner);
}

CBytes SampleFile()
{
  return ParticlesFile({ SampleEffect() }, { GroupRecord("fx\\smoke", "fx\\smoke") });
}

std::string Replaced(std::string text, const std::string &from, const std::string &to)
{
  const size_t pos = text.find(from);
  EXPECT_NE(pos, std::string::npos) << from;
  if (pos != std::string::npos)
    text.replace(pos, from.size(), to);
  return text;
}

class Particles : public testing::Test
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

  std::string Text(UInt32 index)
  {
    CExtractCallback *spec = new CExtractCallback;
    CMyComPtr<IArchiveExtractCallback> callback = spec;
    const UInt32 indices[1] = { index };
    EXPECT_EQ(Arc->Extract(indices, 1, 0, callback), S_OK);
    return ToString(spec->Results.Data.at(index));
  }

  HRESULT Update(const std::vector<CUpdateEntry> &entries, CBytes &out) { return RunUpdate(Arc, entries, out); }
};

TEST_F(Particles, EffectsAndGroupsWithTheirOwnExtensions)
{
  OpenBytes(SampleFile());
  ASSERT_EQ(NumItems(), 2u);
  EXPECT_EQ(Path(0), L"fx\\smoke.pe");
  EXPECT_EQ(Path(1), L"fx\\smoke.pg");
  EXPECT_EQ(GetArcStringProp(Arc, kpidUserDefined), L"particles");
}

TEST_F(Particles, TextInTheEnginesFormat)
{
  OpenBytes(SampleFile());
  EXPECT_EQ(Text(0), kEffectText);
  EXPECT_EQ(Text(1), kGroupText);
}

TEST_F(Particles, UnchangedActionsKeepTheirStoredList)
{
  // Bit 0 of the flags, which older SDKs left set, can't come from the text.
  CBytes list = KillOldAndMoveList(5);
  list[8] = 1;
  OpenBytes(ParticlesFile({ EffectRecord("fx\\smoke", KillOldAndMoveActions(5), list) }, {}));
  CBytes out;
  ASSERT_EQ(Update({ Replace(0, Path(0), ToBytes(Text(0))) }, out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(Particles, ChangedActionsAreCompiled)
{
  OpenBytes(SampleFile());
  CBytes out;
  ASSERT_EQ(Update({ Replace(0, Path(0), ToBytes(Replaced(kEffectText, "flt_0000 = 5", "flt_0000 = 7.5"))), Keep(1) },
      out), S_OK);
  EXPECT_EQ(out, ParticlesFile({ SampleEffect(7.5f) }, { GroupRecord("fx\\smoke", "fx\\smoke") }));
}

TEST_F(Particles, DisabledActionsAreNotCompiled)
{
  NewHandler();
  CBytes out;
  ASSERT_EQ(Update({ NewFile(L"fx/smoke.pe", ToBytes(Replaced(kEffectText, "flags = 1 ; enabled\r\nflt", "flags = 0\r\nflt"))) },
      out), S_OK);
  CBytes list;
  PutU32(list, 1);
  PutU32(list, 12);
  PutU32(list, 0);
  PutU32(list, 12);
  EXPECT_EQ(out, ParticlesFile({ EffectRecord("fx\\smoke", KillOldAndMoveActions(5, 0), list) }, {}));
}

TEST_F(Particles, NewEffectsAndGroupsFromText)
{
  NewHandler();
  CBytes out;
  ASSERT_EQ(Update({ NewFile(L"fx/smoke.pe", ToBytes(kEffectText)), NewFile(L"fx/smoke.pg", ToBytes(kGroupText)) }, out),
      S_OK);
  EXPECT_EQ(out, SampleFile());
}

TEST_F(Particles, DomainsAreCompiledAsTheSdkDoes)
{
  // A cone along z: p2 = end - apex, its unit axis gives u and v, radius2Sqr = 1 / |p2|^2.
  const std::string text =
      "[_effect]\nversion = 1\nmax_particles = 10\nflags = 0\naction_count = 1\n"
      "[action_0000]\naction_name = randomvelocity\naction_type = 17\nversion = 1\nflags = 1\nbool_0000 = on\n"
      "[domain_action_0000_0000]\ntype = 7\nv0 = 0, 0, 0\nv1 = 0, 0, 2\nv2 = 1, 3, 0\n";
  NewHandler();
  CBytes out;
  ASSERT_EQ(Update({ NewFile(L"cone.pe", ToBytes(text)) }, out), S_OK);
  OpenBytes(out);

  CBytes expected;
  PutU32(expected, 1);
  PutU32(expected, 17);
  PutU32(expected, 2); // allow rotate
  PutU32(expected, 17);
  PutU32(expected, 7);
  for (float f : { 0.f, 0.f, 0.f, 0.f, 0.f, 2.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 3.f, 1.f, 9.f, 0.25f })
    PutF32(expected, f);
  // The list is the effect's fourth chunk.
  const CBytes record = CBytes(out.begin() + 8 + 2 + 8 + 8 + 8, out.end());
  const std::string recordText(record.begin(), record.end());
  const std::string expectedText(expected.begin(), expected.end());
  EXPECT_NE(recordText.find(expectedText), std::string::npos);
}

TEST_F(Particles, OwnerKeepsItsPlace)
{
  CTestOwner early;
  early.Defined = early.Early = true;
  OpenBytes(ParticlesFile({ SampleEffect(5, early) }, {}));
  const std::string text = Text(0);
  EXPECT_NE(text.find("[_owner]\r\ncreated_by = \\\\ALEXMX\\AlexMX\r\ncreated_time = 1000\r\n"
                      "modified_by = \\\\YURIY\\Yuriy\r\nmodified_time = 2000\r\n"), std::string::npos);
  CBytes out;
  ASSERT_EQ(Update({ Replace(0, Path(0), ToBytes(text)) }, out), S_OK);
  EXPECT_EQ(out, File);

  // A new effect gets it where the SDK writes it, before the editor data.
  NewHandler();
  CTestOwner late;
  late.Defined = true;
  ASSERT_EQ(Update({ NewFile(L"fx/smoke.pe", ToBytes(text)) }, out), S_OK);
  EXPECT_EQ(out, ParticlesFile({ SampleEffect(5, late) }, {}));
}

TEST_F(Particles, ErrorsInEffects)
{
  OpenBytes(SampleFile());
  struct
  {
    std::string From, To, Error;
  } cases[] = {
    { "action_type = 10", "action_type = 99", "[action_0000]: unknown action_type" },
    { "action_count = 2", "action_count = 3", "[action_0002]: missing; action_count says there are more actions" },
    { "action_count = 2", "action_count = 1", "line 19: a section of an action beyond action_count" },
    { "[sprite]", "[frame]", "line 7: unknown section, or one that the effect's flags don't use" },
    { "flt_0000 = 5", "flt_0000 = five", "line 16: expected a number" },
    { "bool_0000 = off", "bool_0000 = maybe", "[action_0000]: a bool_ value must be on or off" },
  };
  for (const auto &c : cases)
  {
    CBytes out;
    EXPECT_EQ(Update({ Replace(0, Path(0), ToBytes(Replaced(kEffectText, c.From, c.To))), Keep(1) }, out), k_hres_BadText)
        << c.To;
    EXPECT_EQ(std::string(Spec->LastError.Ptr()), "fx\\smoke.pe: " + c.Error);
  }
}

TEST_F(Particles, EffectTextIsNoGroupAndBack)
{
  OpenBytes(SampleFile());
  CBytes out;
  EXPECT_EQ(Update({ Keep(0), Replace(1, Path(1), ToBytes(kEffectText)) }, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "fx\\smoke.pg: missing section [_group]");
  // A text file of another kind of .xr file doesn't belong at all.
  EXPECT_EQ(Update({ Keep(0), NewFile(L"x.ltx", ToBytes(std::string("[light_animation]\n"))) }, out), k_hres_WrongType);
}

TEST(ParticlesFormat, RecognizedByItsChunks)
{
  const CBytes file = SampleFile();
  EXPECT_EQ(CheckFileStart(file.data(), file.size()), (UInt32)k_IsArc_Res_YES);
  EXPECT_EQ(CheckFileStart(file.data(), 40), (UInt32)k_IsArc_Res_NEED_MORE);
  CBytes trailing = file;
  trailing.push_back(0);
  EXPECT_EQ(CheckFileStart(trailing.data(), trailing.size()), (UInt32)k_IsArc_Res_NO);
}

} // namespace
