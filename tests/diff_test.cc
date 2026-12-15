#include "src/diff.h"

#include "gtest/gtest.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

using testing_util::MakeTempDir;
using testing_util::WriteFile;

class DiffTest : public ::testing::Test {
 protected:
  void SetUp() override { schema_ = testing_util::LoadRobotSchema(); }

  DiffResult Run(const std::string& left_text, const std::string& right_text,
                 const DiffOptions& opts = DiffOptions()) {
    std::string dir = MakeTempDir(
        ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::vector<Diagnostic> diags;
    left_ = std::make_unique<Resolution>();
    right_ = std::make_unique<Resolution>();
    EXPECT_TRUE(left_->Resolve(schema_.get(), "demo.Robot",
                               {WriteFile(dir, "l.pb.txt", left_text)},
                               &diags));
    EXPECT_TRUE(right_->Resolve(schema_.get(), "demo.Robot",
                                {WriteFile(dir, "r.pb.txt", right_text)},
                                &diags));
    return Diff(*left_, *right_, opts);
  }

  static std::vector<std::string> Paths(const DiffResult& r) {
    std::vector<std::string> out;
    for (const DiffEntry& e : r.entries) {
      const char* k = e.kind == DiffEntry::kAdded     ? "+"
                      : e.kind == DiffEntry::kDeleted ? "-"
                                                      : "~";
      out.push_back(std::string(k) + e.left_path + "|" + e.right_path);
    }
    return out;
  }

  std::unique_ptr<SchemaLoader> schema_;
  std::unique_ptr<Resolution> left_, right_;
};

TEST_F(DiffTest, IdenticalConfigsHaveNoDifferences) {
  DiffResult r = Run("planner { max_speed: 1 }", "planner { max_speed: 1 }");
  EXPECT_TRUE(r.ok);
  EXPECT_TRUE(r.entries.empty());
}

TEST_F(DiffTest, DiffKeyMatchesLanesById) {
  DiffResult r =
      Run("planner { lanes { id: \"a\" width: 3 } lanes { id: \"b\" } }",
          "planner { lanes { id: \"b\" } lanes { id: \"a\" width: 4 } }");
  EXPECT_EQ(Paths(r), (std::vector<std::string>{
                          "~planner.lanes[0].width|planner.lanes[1].width"}));
  ASSERT_NE(r.entries[0].left_source, nullptr);
  EXPECT_EQ(r.entries[0].left_source->loc.col, 27);
}

TEST_F(DiffTest, DiffAsSetIgnoresOrder) {
  DiffResult r = Run("planner { tags: [\"a\", \"b\"] }",
                     "planner { tags: [\"b\", \"a\"] }");
  EXPECT_TRUE(r.entries.empty());
}

TEST_F(DiffTest, FieldToleranceAndGlobalMargin) {
  // kp has float_tolerance 0.01 in the schema; max_speed has none.
  DiffResult r = Run(
      "planner { gains { key: \"x\" value { kp: 1 } } max_speed: 1 }",
      "planner { gains { key: \"x\" value { kp: 1.005 } } max_speed: 1.05 }");
  EXPECT_EQ(Paths(r),
            (std::vector<std::string>{"~planner.max_speed|planner.max_speed"}));
  DiffOptions loose;
  loose.float_margin = 0.1;
  r = Run("planner { max_speed: 1 }", "planner { max_speed: 1.05 }", loose);
  EXPECT_TRUE(r.entries.empty());
}

TEST_F(DiffTest, MapValuesAndExtensions) {
  DiffResult r =
      Run("planner { limits { key: \"a\" value: 1 } } [demo.priority]: 1",
          "planner { limits { key: \"a\" value: 2 } limits { key: \"b\" value: "
          "1 } }");
  EXPECT_EQ(Paths(r), (std::vector<std::string>{
                          "~planner.limits[\"a\"]|planner.limits[\"a\"]",
                          "+|planner.limits[\"b\"]", "-(demo.priority)|"}));
}

TEST_F(DiffTest, CommandLineRules) {
  DiffOptions opts;
  opts.treat_as_set.push_back("demo.Planner.lanes");
  DiffResult r =
      Run("planner { lanes { id: \"a\" } lanes { id: \"b\" } }",
          "planner { lanes { id: \"b\" } lanes { id: \"a\" } }", opts);
  EXPECT_TRUE(r.entries.empty());
  DiffOptions bad;
  bad.treat_as_map.emplace_back("demo.Planner.lanes", "nope");
  r = Run("", "", bad);
  EXPECT_FALSE(r.ok);
  ASSERT_EQ(r.diags.size(), 1u);
}

}  // namespace
}  // namespace protoblame
