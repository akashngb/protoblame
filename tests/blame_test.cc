#include "src/blame.h"

#include "gtest/gtest.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

TEST(NaturalPathLessTest, NumericIndicesCompareAsNumbers) {
  EXPECT_TRUE(NaturalPathLess("a[2]", "a[10]"));
  EXPECT_FALSE(NaturalPathLess("a[10]", "a[2]"));
  EXPECT_TRUE(NaturalPathLess("a[2].x", "a[2].y"));
  EXPECT_TRUE(NaturalPathLess("a", "a.b"));
  EXPECT_FALSE(NaturalPathLess("a", "a"));
  // Digits outside brackets compare as text.
  EXPECT_TRUE(NaturalPathLess("f10", "f2"));
}

class BlameTest : public ::testing::Test {
 protected:
  void SetUp() override {
    schema_ = testing_util::LoadRobotSchema();
    std::vector<Diagnostic> diags;
    ASSERT_TRUE(res_.Resolve(schema_.get(), "", {"testdata/basic/prod.pb.txt"},
                             &diags));
  }
  std::unique_ptr<SchemaLoader> schema_;
  Resolution res_;
};

TEST_F(BlameTest, LeafShowsChainNewestFirst) {
  BlameOutput out = Blame(res_, "planner.max_speed");
  EXPECT_EQ(out.status, BlameStatus::kFound);
  EXPECT_NE(out.text.find("15\n"), std::string::npos);
  size_t site = out.text.find("site.pb.txt");
  size_t base = out.text.find("base.pb.txt");
  ASSERT_NE(site, std::string::npos);
  EXPECT_LT(site, base);
}

TEST_F(BlameTest, StatusCodes) {
  EXPECT_EQ(Blame(res_, "planner.lanes[9]").status, BlameStatus::kNotSet);
  EXPECT_EQ(Blame(res_, "planner.nope").status, BlameStatus::kBadPath);
  EXPECT_EQ(Blame(res_, "planner.manual.joystick_scale").status,
            BlameStatus::kFound);
}

TEST_F(BlameTest, FieldsListsEveryLeafOnce) {
  BlameOutput out = ListFields(res_);
  size_t lines = 0;
  for (char c : out.text) lines += c == '\n';
  EXPECT_EQ(lines, res_.index().live().size());
}

}  // namespace
}  // namespace protoblame
