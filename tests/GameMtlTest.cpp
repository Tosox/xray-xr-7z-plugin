// gamemtl.xr: materials and the pairs that refer to them, through the handler.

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

// default (1), materials\earth (2), creatures\human (5, dynamic); pairs, as the SDK wants them for
// every material with a dynamic one: earth x human (10), human x default (11), human x human (12),
// and a second one for earth, human x earth (13, parent 10).
const UInt32 kDynamic = 0x100;

std::vector<CTestMaterial> SampleMaterials()
{
  CTestMaterial earth = TestMaterial(2, "materials\\earth");
  earth.Desc = "\xC7\xE5\xEC\xEB\xFF ";  // "Земля " in CP1251, with the trailing space of real files
  earth.Flags = 0x40000002;
  CTestMaterial human = TestMaterial(5, "creatures\\human");
  human.Flags = kDynamic;
  human.HasOptional[0] = false;
  human.HasOptional[3] = false;
  return { TestMaterial(1, "default"), earth, human };
}

std::vector<CTestPair> SamplePairs()
{
  CTestPair a = TestPair(10, 2, 5);
  a.Step = "material\\human\\step\\earth_1,material\\human\\step\\earth_2";
  a.CollideParticles = "hit_fx\\hit_earth";
  CTestPair b = TestPair(13, 5, 2, 10);
  b.OwnProps = 0x14;
  b.CollideMarks = "wm\\wm_blood";
  return { a, TestPair(11, 5, 1), TestPair(12, 5, 5), b };
}

CBytes SampleFile()
{
  return GameMtlFile(SampleMaterials(), SamplePairs(), 6, 14);
}

class GameMtl : public testing::Test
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

  int Find(const std::wstring &path)
  {
    for (UInt32 i = 0; i < NumItems(); i++)
      if (Path(i) == path)
        return (int)i;
    return -1;
  }

  std::string Text(const std::wstring &path)
  {
    CExtractCallback *spec = new CExtractCallback;
    CMyComPtr<IArchiveExtractCallback> callback = spec;
    const int index = Find(path);
    EXPECT_GE(index, 0);
    const UInt32 indices[1] = { (UInt32)index };
    EXPECT_EQ(Arc->Extract(indices, 1, 0, callback), S_OK);
    return ToString(spec->Results.Data.at((UInt32)index));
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

TEST_F(GameMtl, MaterialsUnderTheirNamesAndPairsByTheirMaterials)
{
  OpenBytes(SampleFile());
  ASSERT_EQ(NumItems(), 7u);
  EXPECT_EQ(Path(0), L"default.ltx");
  EXPECT_EQ(Path(1), L"materials\\earth.ltx");
  EXPECT_EQ(Path(2), L"creatures\\human.ltx");
  EXPECT_EQ(Path(3), L"pairs\\materials\\earth\\creatures\\human.ltx");
  EXPECT_EQ(Path(4), L"pairs\\creatures\\human\\default.ltx");
  EXPECT_EQ(Path(5), L"pairs\\creatures\\human\\creatures\\human.ltx");
  EXPECT_EQ(Path(6), L"pairs\\creatures\\human\\materials\\earth.ltx");
  EXPECT_EQ(GetArcStringProp(Arc, kpidUserDefined), L"gamemtl");
}

TEST_F(GameMtl, MaterialText)
{
  OpenBytes(SampleFile());
  EXPECT_EQ(Text(L"materials\\earth.ltx"),
      "[game_material]\r\n"
      "id = 2\r\n"
      "description = \"\xC7\xE5\xEC\xEB\xFF \"\r\n"
      "flags = obsolete_shootable, transparent\r\n"
      "friction = 1\r\ndamping = 2\r\nspring = 3\r\nbounce_start_velocity = 4\r\nbouncing = 5\r\n"
      "shoot_factor = 0.5\r\nbounce_damage_factor = 1\r\nvis_transparency_factor = 0\r\nsnd_occlusion_factor = 0.25\r\n"
      "shoot_factor_mp = 0.75\r\nflotation_factor = 1\r\ninjurious_speed = 0\r\ndensity_factor = 100\r\n");
  // Optional chunks that a material lacks have no keys.
  const std::string human = Text(L"creatures\\human.ltx");
  EXPECT_EQ(human.find("shoot_factor_mp"), std::string::npos);
  EXPECT_EQ(human.find("density_factor"), std::string::npos);
  EXPECT_NE(human.find("flotation_factor = 1"), std::string::npos);
}

TEST_F(GameMtl, PairText)
{
  OpenBytes(SampleFile());
  EXPECT_EQ(Text(L"pairs\\materials\\earth\\creatures\\human.ltx"),
      "[material_pair]\r\n"
      "id = 10\r\n"
      "parent = none\r\n"
      "own_props = all\r\n"
      "breaking_sounds =\r\n"
      "step_sounds = material\\human\\step\\earth_1,material\\human\\step\\earth_2\r\n"
      "collide_sounds =\r\ncollide_particles = hit_fx\\hit_earth\r\ncollide_marks =\r\n");
  EXPECT_EQ(Text(L"pairs\\creatures\\human\\materials\\earth.ltx"),
      "[material_pair]\r\n"
      "id = 13\r\n"
      "parent = 10 ; materials\\earth, creatures\\human\r\n"
      "own_props = step_sounds, collide_sounds\r\n"
      "breaking_sounds =\r\nstep_sounds =\r\ncollide_sounds =\r\ncollide_particles =\r\n"
      "collide_marks = wm\\wm_blood\r\n");
}

TEST_F(GameMtl, UnchangedAndRetypedFilesAreTheSame)
{
  OpenBytes(SampleFile());
  CBytes out;
  ASSERT_EQ(Update(KeepAll(), out), S_OK);
  EXPECT_EQ(out, File);

  std::vector<CUpdateEntry> entries;
  for (UInt32 i = 0; i < NumItems(); i++)
    entries.push_back(NewFile(Path(i), ToBytes(Text(Path(i)))));
  ASSERT_EQ(RunUpdate(CreateHandler(), entries, out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(GameMtl, DuplicatePairsGetTheirId)
{
  OpenBytes(GameMtlFile(SampleMaterials(), { TestPair(10, 5, 5), TestPair(17, 5, 5), TestPair(11, 5, 1), TestPair(12, 2, 5) },
      6, 18));
  EXPECT_EQ(Path(3), L"pairs\\creatures\\human\\creatures\\human.ltx");
  EXPECT_EQ(Path(4), L"pairs\\creatures\\human\\creatures\\human #17.ltx");
  CBytes out;
  ASSERT_EQ(Update(KeepAll(), out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(GameMtl, RenamingAMaterialRenamesItsPairs)
{
  OpenBytes(SampleFile());
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[1] = Rename(1, L"materials\\soil.ltx");
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  std::vector<CTestMaterial> materials = SampleMaterials();
  materials[1].Name = "materials\\soil";
  EXPECT_EQ(out, GameMtlFile(materials, SamplePairs(), 6, 14));

  OpenBytes(out);
  EXPECT_EQ(Path(3), L"pairs\\materials\\soil\\creatures\\human.ltx");
}

TEST_F(GameMtl, NewEntriesWithoutIdGetTheNextOnes)
{
  OpenBytes(SampleFile());
  std::string material = Text(L"default.ltx");
  material.erase(material.find("id = 1\r\n"), 8);
  std::string pair = Text(L"pairs\\materials\\earth\\creatures\\human.ltx");
  pair.erase(pair.find("id = 10\r\n"), 9);
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"objects/bush.ltx", ToBytes(material)));
  entries.push_back(NewFile(L"pairs/objects/bush/creatures/human.ltx", ToBytes(pair)));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);

  std::vector<CTestMaterial> materials = SampleMaterials();
  CTestMaterial bush = materials[0];
  bush.Id = 6;
  bush.Name = "objects\\bush";
  materials.push_back(bush);
  std::vector<CTestPair> pairs = SamplePairs();
  CTestPair bushPair = pairs[0];
  bushPair.Id = 14;
  bushPair.Material0 = 6;
  bushPair.Material1 = 5;
  pairs.push_back(bushPair);
  EXPECT_EQ(out, GameMtlFile(materials, pairs, 7, 15));
}

TEST_F(GameMtl, CountersNeverGoDown)
{
  // Deleting the pair with the highest ID keeps its ID used up.
  OpenBytes(SampleFile());
  CBytes out;
  ASSERT_EQ(Update({ Keep(0), Keep(1), Keep(2), Keep(3), Keep(4), Keep(5) }, out), S_OK);
  std::vector<CTestPair> pairs = SamplePairs();
  pairs.pop_back();
  EXPECT_EQ(out, GameMtlFile(SampleMaterials(), pairs, 6, 14));
}

// The SDK's rule for pairs: every two materials of which one is dynamic have one, two that
// aren't have none.

TEST_F(GameMtl, DeletingAMaterialDeletesItsPairs)
{
  OpenBytes(SampleFile());
  CBytes out;
  ASSERT_EQ(Update({ Keep(0), Keep(1), Keep(3), Keep(4), Keep(5), Keep(6) }, out), S_OK);
  const std::vector<CTestMaterial> materials = SampleMaterials();
  EXPECT_EQ(out, GameMtlFile({ materials[0], materials[1] }, {}, 6, 14));
}

TEST_F(GameMtl, DeletingAParentPassesItsValuesOn)
{
  // Pair 13 takes what it doesn't set itself from 10: deleting 10 copies that into 13, as the SDK
  // does. Earth and human still have a pair: 13.
  OpenBytes(SampleFile());
  CBytes out;
  ASSERT_EQ(Update({ Keep(0), Keep(1), Keep(2), Keep(4), Keep(5), Keep(6) }, out), S_OK);
  std::vector<CTestPair> pairs = SamplePairs();
  CTestPair b = TestPair(13, 5, 2);
  b.CollideParticles = pairs[0].CollideParticles;  // inherited; the step and collide sounds were its own
  EXPECT_EQ(out, GameMtlFile(SampleMaterials(), { pairs[1], pairs[2], b }, 6, 14));
}

TEST_F(GameMtl, DeletingANeededPairIsRefused)
{
  OpenBytes(SampleFile());
  CBytes out;
  EXPECT_EQ(Update({ Keep(0), Keep(1), Keep(2), Keep(3), Keep(5), Keep(6) }, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "the pair pairs\\default\\creatures\\human can't be deleted while both its materials are "
      "in the file: one of them is dynamic");
}

TEST_F(GameMtl, PairsOfTwoStaticMaterialsAreRefused)
{
  OpenBytes(SampleFile());
  std::string pair = Text(L"pairs\\creatures\\human\\default.ltx");
  pair.erase(pair.find("id = 11\r\n"), 9);
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"pairs/default/materials/earth.ltx", ToBytes(pair)));
  CBytes out;
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "pairs\\default\\materials\\earth.ltx: neither material of the pair is dynamic; the SDK "
      "allows pairs only with a dynamic material");
}

TEST_F(GameMtl, NewDynamicMaterialGetsItsPairs)
{
  OpenBytes(SampleFile());
  std::string dog = Text(L"creatures\\human.ltx");
  dog.erase(dog.find("id = 5\r\n"), 8);
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"creatures/dog.ltx", ToBytes(dog)));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);

  // Empty pairs with every material, the earlier material first, as the SDK creates them.
  std::vector<CTestMaterial> materials = SampleMaterials();
  CTestMaterial dogMaterial = materials[2];
  dogMaterial.Id = 6;
  dogMaterial.Name = "creatures\\dog";
  materials.push_back(dogMaterial);
  std::vector<CTestPair> pairs = SamplePairs();
  pairs.push_back(TestPair(14, 1, 6));
  pairs.push_back(TestPair(15, 2, 6));
  pairs.push_back(TestPair(16, 5, 6));
  pairs.push_back(TestPair(17, 6, 6));
  EXPECT_EQ(out, GameMtlFile(materials, pairs, 7, 18));
}

TEST_F(GameMtl, ErrorsInPairs)
{
  OpenBytes(SampleFile());
  const std::string pair = Text(L"pairs\\materials\\earth\\creatures\\human.ltx");
  CBytes out;

  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"pairs/materials/earth/objects/tree.ltx", ToBytes(pair)));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "pairs\\materials\\earth\\objects\\tree.ltx: a pair is named pairs\\<material>\\<material>, "
      "with the names of two materials of the file");

  std::string text = pair;
  text.replace(text.find("parent = none"), 13, "parent = 99");
  text.replace(text.find("id = 10"), 7, "id = 20");
  entries = KeepAll();
  entries.push_back(NewFile(L"pairs/default/default.ltx", ToBytes(text)));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "pairs\\default\\default.ltx: the parent pair 99 isn't in the file");

  entries = KeepAll();
  entries.push_back(NewFile(L"pairs/default/default.ltx", ToBytes(pair)));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "pairs\\default\\default.ltx: pair id 10 is already in use");

  text = pair;
  text.replace(text.find("parent = none"), 13, "parent = nobody");
  entries = KeepAll();
  entries[3] = Replace(3, Path(3), ToBytes(text));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "pairs\\materials\\earth\\creatures\\human.ltx: line 3: expected a whole number from 0 to "
      "4294967295 or none");
}

TEST_F(GameMtl, ErrorsInMaterials)
{
  OpenBytes(SampleFile());
  CBytes out;
  std::vector<CUpdateEntry> entries = KeepAll();
  entries.push_back(NewFile(L"objects/bush.ltx", ToBytes(Text(L"default.ltx"))));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "objects\\bush.ltx: material id 1 is already in use");

  // The text of a pair can't be a material, and the other way round.
  entries = KeepAll();
  entries.push_back(NewFile(L"objects/bush.ltx", ToBytes(Text(L"pairs\\materials\\earth\\creatures\\human.ltx"))));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError, "objects\\bush.ltx: line 1: unknown section");
}

TEST_F(GameMtl, AmbiguousPairNamesAreShownRaw)
{
  // pairs\a\b\c is a + b\c or a\b + c.
  CTestMaterial a = TestMaterial(1, "a");
  a.Flags = kDynamic;
  OpenBytes(GameMtlFile({ a, TestMaterial(2, "a\\b"), TestMaterial(3, "b\\c"), TestMaterial(4, "c") },
      { TestPair(1, 1, 3), TestPair(2, 1, 1), TestPair(3, 1, 2), TestPair(4, 1, 4) }, 5, 5));
  EXPECT_EQ(Path(4), L"pairs\\a\\b\\c.bin");
  CBytes out;
  ASSERT_EQ(Update(KeepAll(), out), S_OK);
  EXPECT_EQ(out, File);
}

TEST_F(GameMtl, Utf8TextIsConvertedToTheGamesCodePage)
{
  OpenBytes(SampleFile());
  std::string text = Text(L"default.ltx");
  text.replace(text.find("description ="), 13, "description = \xD0\x97\xD0\xB5\xD0\xBC\xD0\xBB\xD1\x8F ;");
  std::vector<CUpdateEntry> entries = KeepAll();
  entries[0] = Replace(0, L"default.ltx", ToBytes("\xEF\xBB\xBF" + text));
  CBytes out;
  ASSERT_EQ(Update(entries, out), S_OK);
  std::vector<CTestMaterial> materials = SampleMaterials();
  materials[0].Desc = "\xC7\xE5\xEC\xEB\xFF";
  EXPECT_EQ(out, GameMtlFile(materials, SamplePairs(), 6, 14));

  entries[0] = Replace(0, L"default.ltx", ToBytes("\xEF\xBB\xBF" + text + "\xE2\x9C\x93"));
  EXPECT_EQ(Update(entries, out), k_hres_BadText);
  EXPECT_STREQ(Spec->LastError,
      "default.ltx: the file has characters that the game's code page (Windows-1251) can't store");
}

TEST(GameMtlFormat, RecognizedByItsHeader)
{
  const CBytes file = SampleFile();
  EXPECT_EQ(CheckFileStart(file.data(), file.size()), (UInt32)k_IsArc_Res_YES);
  EXPECT_EQ(CheckFileStart(file.data(), 30), (UInt32)k_IsArc_Res_NEED_MORE);
  CBytes version2 = file;
  version2[8] = 2;
  EXPECT_EQ(CheckFileStart(version2.data(), version2.size()), (UInt32)k_IsArc_Res_NO);
  CBytes trailing = file;
  trailing.push_back(0);
  EXPECT_EQ(CheckFileStart(trailing.data(), trailing.size()), (UInt32)k_IsArc_Res_NO);
}

} // namespace
