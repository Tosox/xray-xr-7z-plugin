// The text building blocks: numbers that convert back exactly, flags, and the INI parser.

#include <float.h>
#include <string.h>

#include <string>

#include <gtest/gtest.h>

#include "XrText.h"

#include "TestData.h"

using namespace NArchive::NXr;
using namespace NXrTest;

namespace {

UInt32 Bits(float f)
{
  UInt32 bits;
  memcpy(&bits, &f, sizeof(bits));
  return bits;
}

float FromBits(UInt32 bits)
{
  float f;
  memcpy(&f, &bits, sizeof(f));
  return f;
}

TEST(Float, ShortestFormReadsBackToTheSameBits)
{
  const float values[] = { 0.0f, -0.0f, 1.0f, 0.5f, 0.1f, 0.6f, 0.776471f, 1e-30f, 3.4e38f, -1000.0f,
      FLT_TRUE_MIN, FLT_MAX, 16777217.0f };
  for (float f : values)
  {
    const AString s = FormatFloat(f);
    float back;
    ASSERT_TRUE(ParseFloat(s, back)) << s.Ptr();
    EXPECT_EQ(Bits(back), Bits(f)) << s.Ptr();
  }
  EXPECT_STREQ(FormatFloat(0.6f), "0.6");
  EXPECT_STREQ(FormatFloat(1.0f), "1");
  EXPECT_STREQ(FormatFloat(-0.0f), "-0");
}

TEST(Float, EveryBitPatternOfAFewRangesSurvives)
{
  for (UInt32 bits = 0x3F800000; bits < 0x3F800000 + 100000; bits += 7)
  {
    float back;
    ASSERT_TRUE(ParseFloat(FormatFloat(FromBits(bits)), back));
    ASSERT_EQ(Bits(back), bits);
  }
}

TEST(Float, InfinitiesAndNaNsAreWrittenAsBits)
{
  for (UInt32 bits : { 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00001u, 0x7F800001u })
  {
    const AString s = FormatFloat(FromBits(bits));
    EXPECT_EQ(s.Ptr()[0], '0') << s.Ptr();
    float back;
    ASSERT_TRUE(ParseFloat(s, back));
    EXPECT_EQ(Bits(back), bits);
  }
  EXPECT_STREQ(FormatFloat(FromBits(0x7FC00000)), "0x7FC00000");
}

TEST(Float, RejectsWhatIsNotANumber)
{
  float f;
  for (const char *s : { "", "abc", "1.5x", "1,5", "0x", "0x123456789", "0xG0000000", " 1" })
    EXPECT_FALSE(ParseFloat(AString(s), f)) << s;
  EXPECT_TRUE(ParseFloat(AString("1e-5"), f));
  EXPECT_TRUE(ParseFloat(AString("-2.5"), f));
  EXPECT_EQ(f, -2.5f);
}

TEST(UInt32Text, DecimalAndHex)
{
  UInt32 v;
  EXPECT_TRUE(ParseUInt32(AString("4294967295"), v));
  EXPECT_EQ(v, 0xFFFFFFFFu);
  EXPECT_TRUE(ParseUInt32(AString("0x1F"), v));
  EXPECT_EQ(v, 31u);
  for (const char *s : { "", "-1", "4294967296", "1.0", "0x", "12a" })
    EXPECT_FALSE(ParseUInt32(AString(s), v)) << s;
}

const CFlagName kTestFlags[] = { { 1, "one" }, { 2, "two" }, { 4, "four" } };

TEST(Flags, NamesThenUnknownBitsInHex)
{
  EXPECT_STREQ(FormatFlags(0, kTestFlags, 3), "");
  EXPECT_STREQ(FormatFlags(5, kTestFlags, 3), "one, four");
  EXPECT_STREQ(FormatFlags(0x43, kTestFlags, 3), "one, two, 0x00000040");

  UInt32 flags;
  EXPECT_TRUE(ParseFlags(AString("FOUR,one , 0x40"), kTestFlags, 3, flags));
  EXPECT_EQ(flags, 0x45u);
  EXPECT_TRUE(ParseFlags(AString(""), kTestFlags, 3, flags));
  EXPECT_EQ(flags, 0u);
  EXPECT_FALSE(ParseFlags(AString("one, five"), kTestFlags, 3, flags));
}

TEST(HexBytes, RoundTrip)
{
  const Byte bytes[] = { 0x00, 0x30, 0xAB, 0xFF };
  EXPECT_STREQ(FormatHexBytes(bytes, sizeof(bytes)), "0030ABFF");
  CByteBuffer back;
  ASSERT_TRUE(ParseHexBytes(AString("0030abff"), back));
  ASSERT_EQ(back.Size(), sizeof(bytes));
  EXPECT_EQ(memcmp(back, bytes, sizeof(bytes)), 0);
  EXPECT_FALSE(ParseHexBytes(AString("003"), back));
  EXPECT_FALSE(ParseHexBytes(AString("0g"), back));
}

bool ParseText(const std::string &s, CText &text, AString &error)
{
  return text.Parse((const Byte *)s.data(), s.size(), error);
}

TEST(TextParser, SectionsKeysAndComments)
{
  CText text;
  AString error;
  ASSERT_TRUE(ParseText("\xEF\xBB\xBF; header comment\r\n[First]\r\n  a = 1 ; why\r\nb=\r\n\r\n[second]\nkey = x y\n",
      text, error)) << error.Ptr();
  ASSERT_EQ(text.Sections.Size(), 2u);
  EXPECT_STREQ(text.Sections[0].Name, "First");
  ASSERT_EQ(text.Sections[0].Pairs.Size(), 2u);
  EXPECT_STREQ(text.Sections[0].Pairs[0].Key, "a");
  EXPECT_STREQ(text.Sections[0].Pairs[0].Value, "1");
  EXPECT_EQ(text.Sections[0].Pairs[0].Line, 3u);
  EXPECT_STREQ(text.Sections[0].Pairs[1].Value, "");
  EXPECT_STREQ(text.Sections[1].Pairs[0].Value, "x y");
  EXPECT_TRUE(text.FindSection("FIRST") != NULL);
}

TEST(TextParser, ErrorsSayTheLine)
{
  struct
  {
    const char *Text;
    const char *Error;
  } cases[] = {
    { "key = 1\n", "line 1: a key before the first [section]" },
    { "[a]\nno equals sign\n", "line 2: expected key = value" },
    { "[a]\n= 1\n", "line 2: missing key before =" },
    { "[a\n", "line 1: a section name must end with ]" },
    { "[a]\n[]\n", "line 2: empty section name" },
    { "[a]\n\n[A]\n", "line 3: this section is already in the file" },
  };
  for (const auto &c : cases)
  {
    CText text;
    AString error;
    EXPECT_FALSE(ParseText(c.Text, text, error)) << c.Text;
    EXPECT_STREQ(error, c.Error);
  }
  CText text;
  AString error;
  EXPECT_FALSE(text.Parse((const Byte *)"[a]\0", 4, error));
}

TEST(SectionReader, EachKeyExactlyOnce)
{
  CText text;
  AString error;
  ASSERT_TRUE(ParseText("[s]\nf = 1.5\nn = 7\nextra = 1\ntwice = 1\ntwice = 2\n", text, error));
  CSectionReader reader(text.Sections[0], error);
  float f;
  UInt32 n;
  AString s;
  EXPECT_TRUE(reader.GetFloat("f", f));
  EXPECT_TRUE(reader.GetUInt32("N", n));
  EXPECT_EQ(n, 7u);
  EXPECT_FALSE(reader.GetString("missing", s));
  EXPECT_STREQ(error, "line 1: missing key missing in [s]");
  EXPECT_FALSE(reader.GetString("twice", s));
  EXPECT_STREQ(error, "line 6: this key is already in the section");
  EXPECT_FALSE(reader.Finish());
  EXPECT_STREQ(error, "line 4: unknown key");
}

TEST(SectionReader, BadValuesSayTheLine)
{
  CText text;
  AString error;
  ASSERT_TRUE(ParseText("[s]\nf = one\nn = -1\n", text, error));
  CSectionReader reader(text.Sections[0], error);
  float f;
  UInt32 n;
  EXPECT_FALSE(reader.GetFloat("f", f));
  EXPECT_STREQ(error, "line 2: expected a number");
  EXPECT_FALSE(reader.GetUInt32("n", n));
  EXPECT_STREQ(error, "line 3: expected a whole number from 0 to 4294967295");
}

TEST(TextWriter, QuotesValuesThatWouldChange)
{
  CTextWriter writer;
  writer.AddSection("s");
  writer.AddKey("plain", AString("a b"));
  writer.AddKey("space", AString("glass "));
  writer.AddKey("semicolon", AString("a;b"));
  writer.AddKey("quote", AString("\"x\" y"));
  writer.AddKey("commented", AString("72"), "a, b");
  CByteBuffer bytes;
  writer.CopyTo(bytes);
  const std::string s = ToString(ToBytes(bytes));
  EXPECT_EQ(s, "[s]\r\nplain = a b\r\nspace = \"glass \"\r\nsemicolon = \"a;b\"\r\nquote = \"\"x\" y\"\r\n"
      "commented = 72 ; a, b\r\n");

  CText text;
  AString error;
  ASSERT_TRUE(text.Parse(bytes, bytes.Size(), error)) << error.Ptr();
  const CObjectVector<CTextPair> &pairs = text.Sections[0].Pairs;
  EXPECT_STREQ(pairs[0].Value, "a b");
  EXPECT_STREQ(pairs[1].Value, "glass ");
  EXPECT_STREQ(pairs[2].Value, "a;b");
  EXPECT_STREQ(pairs[3].Value, "\"x\" y");
  EXPECT_STREQ(pairs[4].Value, "72");
}

TEST(TextParser, QuotedValues)
{
  CText text;
  AString error;
  ASSERT_TRUE(ParseText("[s]\na = \" x \" ; comment\nb = \"\n", text, error)) << error.Ptr();
  EXPECT_STREQ(text.Sections[0].Pairs[0].Value, " x ");
  EXPECT_STREQ(text.Sections[0].Pairs[1].Value, "\"");
  EXPECT_FALSE(ParseText("[s]\na = \"x\" y\n", text, error));
  EXPECT_STREQ(error, "line 2: text after the closing quote");
}

TEST(TextWriter, WindowsLineEndsAndBlankLinesBetweenSections)
{
  CTextWriter writer;
  writer.AddSection("a");
  writer.AddFloat("x", 0.5f);
  writer.AddKey("empty", AString());
  writer.AddSection("b");
  writer.AddUInt32("n", 3);
  CByteBuffer text;
  writer.CopyTo(text);
  EXPECT_EQ(ToString(ToBytes(text)), "[a]\r\nx = 0.5\r\nempty =\r\n\r\n[b]\r\nn = 3\r\n");
}

} // namespace
