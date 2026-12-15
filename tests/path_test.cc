#include "src/path.h"

#include "gtest/gtest.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

TEST(PathTest, HasPrefixRespectsSegmentBoundaries) {
  EXPECT_TRUE(PathHasPrefix("a.b", "a"));
  EXPECT_TRUE(PathHasPrefix("a[3].b", "a"));
  EXPECT_TRUE(PathHasPrefix("a[3].b", "a[3]"));
  EXPECT_TRUE(PathHasPrefix("a", "a"));
  EXPECT_FALSE(PathHasPrefix("ab", "a"));
  EXPECT_FALSE(PathHasPrefix("a[30]", "a[3"));
  EXPECT_TRUE(PathHasPrefix("anything", ""));
}

TEST(PathTest, ParsesAllSegmentKinds) {
  std::vector<PathSegment> segs;
  std::string err;
  ASSERT_TRUE(
      ParsePath("planner.gains[\"la]t\"].kp.(demo.priority).plugin."
                "[type.googleapis.com/demo.Camera].fps.lanes[2]",
                &segs, &err))
      << err;
  ASSERT_EQ(segs.size(), 10u);
  EXPECT_EQ(segs[0].kind, PathSegment::kField);
  EXPECT_EQ(segs[1].kind, PathSegment::kField);
  EXPECT_EQ(segs[2].kind, PathSegment::kKey);
  EXPECT_EQ(segs[2].text, "\"la]t\"");
  EXPECT_EQ(segs[3].text, "kp");
  EXPECT_EQ(segs[4].kind, PathSegment::kExtension);
  EXPECT_EQ(segs[4].text, "demo.priority");
  EXPECT_EQ(segs[6].kind, PathSegment::kAny);
  EXPECT_EQ(segs[9].kind, PathSegment::kIndex);
  EXPECT_EQ(segs[9].index, 2);
}

TEST(PathTest, RejectsMalformedPaths) {
  std::vector<PathSegment> segs;
  std::string err;
  EXPECT_FALSE(ParsePath("", &segs, &err));
  EXPECT_FALSE(ParsePath("a.", &segs, &err));
  EXPECT_FALSE(ParsePath("a..b", &segs, &err));
  EXPECT_FALSE(ParsePath("a[", &segs, &err));
  EXPECT_FALSE(ParsePath("a[\"x]", &segs, &err));
  EXPECT_FALSE(ParsePath("a b", &segs, &err));
}

TEST(PathTest, ChecksPathsAgainstSchema) {
  auto schema = testing_util::LoadRobotSchema();
  const auto* robot = schema->FindMessage("demo.Robot");
  ASSERT_NE(robot, nullptr);
  EXPECT_EQ(CheckPathAgainstSchema("planner.max_speed", robot), "");
  EXPECT_EQ(CheckPathAgainstSchema("planner.gains[\"lat\"].kp", robot), "");
  EXPECT_EQ(CheckPathAgainstSchema("planner.lanes[0].width", robot), "");
  EXPECT_EQ(CheckPathAgainstSchema("(demo.priority)", robot), "");
  EXPECT_EQ(CheckPathAgainstSchema(
                "planner.plugin.[type.googleapis.com/demo.Camera].fps", robot),
            "");
  EXPECT_EQ(CheckPathAgainstSchema("planner.speed", robot),
            "no field 'speed' in message demo.Planner");
  EXPECT_NE(CheckPathAgainstSchema("name.x", robot), "");
  EXPECT_NE(CheckPathAgainstSchema("planner.lanes[\"a\"]", robot), "");
}

}  // namespace
}  // namespace protoblame
