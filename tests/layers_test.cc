#include "src/layers.h"

#include "gtest/gtest.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

using testing_util::MakeTempDir;
using testing_util::WriteFile;

std::vector<std::string> OrderNames(const LayerStack& s,
                                    const std::string& dir) {
  std::vector<std::string> out;
  for (int f : s.order())
    out.push_back(s.files()[f].path.substr(dir.size() + 1));
  return out;
}

TEST(LayerStackTest, IncludesComeBeforeIncluderAndDiamondsDedupe) {
  std::string dir = MakeTempDir("diamond");
  WriteFile(dir, "base.pb.txt", "name: \"x\"\n");
  WriteFile(dir, "left.pb.txt", "#include \"base.pb.txt\"\n");
  WriteFile(dir, "sub/right.pb.txt", "#include \"../base.pb.txt\"\n");
  std::string top =
      WriteFile(dir, "top.pb.txt",
                "#include \"left.pb.txt\"\n#include \"sub/right.pb.txt\"\n");
  LayerStack s;
  std::vector<Diagnostic> diags;
  ASSERT_TRUE(s.Read({top}, &diags));
  EXPECT_TRUE(diags.empty());
  EXPECT_EQ(OrderNames(s, dir),
            (std::vector<std::string>{"base.pb.txt", "left.pb.txt",
                                      "sub/right.pb.txt", "top.pb.txt"}));
}

TEST(LayerStackTest, ReportsIncludeCycleWithChain) {
  std::string dir = MakeTempDir("cycle");
  std::string a = WriteFile(dir, "a.pb.txt", "#include \"b.pb.txt\"\n");
  WriteFile(dir, "b.pb.txt", "\n#include \"a.pb.txt\"\n");
  LayerStack s;
  std::vector<Diagnostic> diags;
  EXPECT_FALSE(s.Read({a}, &diags));
  ASSERT_EQ(diags.size(), 1u);
  EXPECT_EQ(diags[0].loc.line, 2);
  EXPECT_EQ(diags[0].message, "include cycle: " + dir + "/a.pb.txt -> " + dir +
                                  "/b.pb.txt -> " + dir + "/a.pb.txt");
  ASSERT_EQ(s.cycles().size(), 1u);
  // Both files are still placed so analyses can proceed.
  EXPECT_EQ(s.order().size(), 2u);
}

TEST(LayerStackTest, MissingIncludeIsAnError) {
  std::string dir = MakeTempDir("missing");
  std::string a = WriteFile(dir, "a.pb.txt", "  #include \"nope.pb.txt\"\n");
  LayerStack s;
  std::vector<Diagnostic> diags;
  EXPECT_FALSE(s.Read({a}, &diags));
  ASSERT_EQ(diags.size(), 1u);
  EXPECT_EQ(diags[0].loc.line, 1);
  EXPECT_EQ(diags[0].loc.col, 3);
}

TEST(LayerStackTest, ParseErrorsHaveLocations) {
  auto schema = testing_util::LoadRobotSchema();
  std::string dir = MakeTempDir("parse");
  std::string a =
      WriteFile(dir, "a.pb.txt", "name: \"x\"\nplanner { bogus: 1 }\n");
  LayerStack s;
  std::vector<Diagnostic> diags;
  ASSERT_TRUE(s.Read({a}, &diags));
  EXPECT_FALSE(
      s.Parse(schema->FindMessage("demo.Robot"), schema->factory(), &diags));
  ASSERT_FALSE(diags.empty());
  EXPECT_EQ(diags[0].loc.line, 2);
  EXPECT_EQ(diags[0].loc.col, 16);  // reported after the identifier
}

TEST(LayerStackTest, ListSyntaxGetsOneLocationPerElement) {
  auto schema = testing_util::LoadRobotSchema();
  std::string dir = MakeTempDir("list");
  std::string a = WriteFile(dir, "a.pb.txt",
                            "planner {\n"
                            "  tags: [\"x\",\n"
                            "         \"y\", \"z\"]\n"
                            "  tags: \"w\"\n"
                            "  lanes: [{ id: \"a\" }, { id: \"b\" }]\n"
                            "}\n");
  LayerStack s;
  std::vector<Diagnostic> diags;
  ASSERT_TRUE(s.Read({a}, &diags));
  ASSERT_TRUE(
      s.Parse(schema->FindMessage("demo.Robot"), schema->factory(), &diags));
  const auto& layer = s.layers()[0];
  const auto* planner_f =
      layer.message->GetDescriptor()->FindFieldByName("planner");
  const auto* tree = layer.tree->GetTreeForNested(planner_f, -1);
  const auto* planner_d = planner_f->message_type();
  auto tags = ElementLocations(tree, planner_d->FindFieldByName("tags"), 4,
                               s.files()[0]);
  ASSERT_EQ(tags.size(), 4u);
  EXPECT_EQ(tags[0].ToString(), a + ":2:10");
  EXPECT_EQ(tags[1].ToString(), a + ":3:10");
  EXPECT_EQ(tags[2].ToString(), a + ":3:15");
  EXPECT_EQ(tags[3].ToString(), a + ":4:3");
  auto lanes = ElementLocations(tree, planner_d->FindFieldByName("lanes"), 2,
                                s.files()[0]);
  EXPECT_EQ(lanes[0].ToString(), a + ":5:11");
  EXPECT_EQ(lanes[1].ToString(), a + ":5:24");
}

TEST(LayerStackTest, ProtoMessageHeader) {
  std::string dir = MakeTempDir("header");
  std::string a = WriteFile(dir, "a.pb.txt", "# proto-message: demo.Robot\n");
  LayerStack s;
  std::vector<Diagnostic> diags;
  ASSERT_TRUE(s.Read({a}, &diags));
  EXPECT_EQ(s.files()[0].proto_message, "demo.Robot");
}

}  // namespace
}  // namespace protoblame
