#include "src/validate.h"

#include "gtest/gtest.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

class ValidateTest : public ::testing::Test {
 protected:
  void SetUp() override { schema_ = testing_util::LoadRobotSchema(); }
  ValidateResult Run(const std::string& file) {
    std::vector<Diagnostic> diags;
    EXPECT_TRUE(res_.Resolve(schema_.get(), "", {file}, &diags));
    return Validate(res_, schema_.get());
  }
  std::unique_ptr<SchemaLoader> schema_;
  Resolution res_;
};

TEST_F(ValidateTest, CleanStackHasNoDiagnostics) {
  ValidateResult r = Run("testdata/basic/prod.pb.txt");
  EXPECT_EQ(r.errors, 0);
  EXPECT_TRUE(r.diags.empty());
}

TEST_F(ValidateTest, ViolationsPointAtTheWinningWrite) {
  ValidateResult r = Run("testdata/validate/bad.pb.txt");
  ASSERT_EQ(r.errors, 5);
  // Sorted by location; the first is the name pattern on line 2.
  EXPECT_EQ(r.diags[0].loc.ToString(), "testdata/validate/bad.pb.txt:2:1");
  ASSERT_EQ(r.diags[0].notes.size(), 2u);
  EXPECT_EQ(r.diags[0].notes[0].loc.ToString(),
            "testdata/basic/robot.proto:49:3");
  EXPECT_EQ(r.diags[0].notes[1].loc.ToString(),
            "testdata/basic/base.pb.txt:2:1");
  EXPECT_EQ(r.diags[1].message,
            "'planner.max_speed' is 45, above the maximum 30");
}

TEST_F(ValidateTest, OutputIsDeterministic) {
  std::string first = Run("testdata/validate/bad.pb.txt").json.Dump();
  Resolution again;
  std::vector<Diagnostic> diags;
  ASSERT_TRUE(again.Resolve(schema_.get(), "", {"testdata/validate/bad.pb.txt"},
                            &diags));
  EXPECT_EQ(first, Validate(again, schema_.get()).json.Dump());
}

TEST_F(ValidateTest, MissingRequiredFieldAnchorsAtParentWrite) {
  ValidateResult r = Run("testdata/validate/noname.pb.txt");
  ASSERT_EQ(r.errors, 1);
  EXPECT_EQ(r.diags[0].message, "required field 'name' is not set");
  EXPECT_EQ(r.diags[0].loc.ToString(), "testdata/validate/noname.pb.txt:3:3");
}

}  // namespace
}  // namespace protoblame
