#include "src/analyze.h"

#include "gtest/gtest.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

using testing_util::MakeTempDir;
using testing_util::WriteFile;

class AnalyzeTest : public ::testing::Test {
 protected:
  void SetUp() override { schema_ = testing_util::LoadRobotSchema(); }
  Analysis Run(const std::vector<std::string>& texts) {
    std::string dir = MakeTempDir(
        ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::vector<std::string> files;
    for (size_t i = 0; i < texts.size(); ++i) {
      files.push_back(
          WriteFile(dir, "l" + std::to_string(i) + ".pb.txt", texts[i]));
    }
    std::vector<Diagnostic> diags;
    EXPECT_TRUE(res_.Resolve(schema_.get(), "demo.Robot", files, &diags));
    return Analyze(res_);
  }
  std::unique_ptr<SchemaLoader> schema_;
  Resolution res_;
};

TEST_F(AnalyzeTest, ShadowedAndRedundantOverrides) {
  Analysis a = Run(
      {"version: 1 name: \"a\"", "version: 2", "version: 3", "name: \"a\""});
  ASSERT_EQ(a.shadowed.size(), 1u);
  EXPECT_EQ(a.shadowed[0].write->layer, 1);
  EXPECT_EQ(a.shadowed[0].next->layer, 2);
  ASSERT_EQ(a.redundant.size(), 1u);
  EXPECT_EQ(a.redundant[0].path, "name");
  // Layer 1's version is replaced and its name redundantly re-set by layer
  // 4, so it is dead too.
  EXPECT_TRUE(a.layers[0].dead());
  EXPECT_TRUE(a.layers[1].dead());
  EXPECT_FALSE(a.layers[2].dead());
  EXPECT_EQ(a.dead_layers, 2);
  EXPECT_EQ((a.override_edges.at({2, 1})), 1);
}

TEST_F(AnalyzeTest, ClearedWritesAreNotShadowedOverrides) {
  Analysis a = Run({"planner { manual { joystick_scale: 1 } }",
                    "planner { auto { horizon: 1 } }"});
  EXPECT_TRUE(a.shadowed.empty());
  EXPECT_EQ(a.layers[0].cleared, 1);
  EXPECT_TRUE(a.layers[0].dead());
}

TEST_F(AnalyzeTest, AppendsAreNeverOverrides) {
  Analysis a = Run({"planner { tags: \"a\" }", "planner { tags: \"a\" }"});
  EXPECT_TRUE(a.redundant.empty());
  EXPECT_EQ(a.dead_layers, 0);
}

TEST_F(AnalyzeTest, EmptyLayerIsNotDead) {
  Analysis a = Run({"name: \"x\"", "# nothing here\n"});
  EXPECT_TRUE(a.layers[1].empty());
  EXPECT_EQ(a.dead_layers, 0);
  EXPECT_EQ(a.empty_layers, 1);
}

}  // namespace
}  // namespace protoblame
