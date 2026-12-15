#include "src/json.h"

#include <string>

#include "gtest/gtest.h"

namespace protoblame {
namespace {

Json MustParse(const std::string& text) {
  Json j;
  std::string error;
  EXPECT_TRUE(Json::Parse(text, &j, &error)) << text << ": " << error;
  return j;
}

TEST(JsonTest, ParsesNestedValues) {
  Json j =
      MustParse(R"( {"a": [1, -2, 3.5, true, false, null], "b": {"c": "d"}} )");
  ASSERT_EQ(j.type(), Json::kObject);
  const Json* a = j.Find("a");
  ASSERT_NE(a, nullptr);
  ASSERT_EQ(a->size(), 6u);
  EXPECT_EQ(a->at(0).type(), Json::kInt);
  EXPECT_EQ(a->at(1).int_value(), -2);
  EXPECT_EQ(a->at(2).type(), Json::kDouble);
  EXPECT_DOUBLE_EQ(a->at(2).double_value(), 3.5);
  EXPECT_TRUE(a->at(3).bool_value());
  EXPECT_FALSE(a->at(4).bool_value());
  EXPECT_TRUE(a->at(5).is_null());
  EXPECT_EQ(j.Find("b")->Find("c")->str(), "d");
  EXPECT_EQ(j.Find("missing"), nullptr);
}

TEST(JsonTest, CompactDumpRoundTrips) {
  const std::string text =
      R"({"id":7,"s":"q\"\\\n\t","x":[1.5,-3,{}],"e":[],"n":null})";
  EXPECT_EQ(MustParse(text).DumpCompact(), text);
}

TEST(JsonTest, DecodesUnicodeEscapes) {
  EXPECT_EQ(MustParse(R"("\u00e9\u4e2d\ud83d\ude00\/")").str(),
            "\xc3\xa9\xe4\xb8\xad\xf0\x9f\x98\x80/");
}

TEST(JsonTest, NumbersBeyondInt64BecomeDoubles) {
  Json j = MustParse("123456789012345678901234");
  EXPECT_EQ(j.type(), Json::kDouble);
  EXPECT_EQ(MustParse("1e2").type(), Json::kDouble);
  EXPECT_EQ(MustParse("-0").type(), Json::kInt);
}

TEST(JsonTest, RejectsMalformedInput) {
  for (const char* bad : {"", "{", "[1,]", "{\"a\" 1}", "{\"a\":1,}", "01",
                          "1.", "-", "tru", "\"abc", "\"\\x\"", "\"\\ud800\"",
                          "\"\\udc00\"", "[1] 2", "\"a\nb\"", "{1:2}"}) {
    Json j;
    std::string error;
    EXPECT_FALSE(Json::Parse(bad, &j, &error)) << bad;
    EXPECT_FALSE(error.empty()) << bad;
  }
}

TEST(JsonTest, RejectsDeepNesting) {
  std::string deep(100, '[');
  deep += std::string(100, ']');
  Json j;
  std::string error;
  EXPECT_FALSE(Json::Parse(deep, &j, &error));
  EXPECT_NE(error.find("too deep"), std::string::npos);
}

}  // namespace
}  // namespace protoblame
