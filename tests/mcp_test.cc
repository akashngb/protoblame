#include "src/mcp.h"

#include <sstream>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace protoblame {
namespace {

Json Parse(const std::string& text) {
  Json j;
  std::string error;
  EXPECT_TRUE(Json::Parse(text, &j, &error)) << error;
  return j;
}

TEST(McpTest, ToolListHasTheFourTools) {
  Json list = McpServer::ToolList();
  const Json* tools = list.Find("tools");
  ASSERT_NE(tools, nullptr);
  std::vector<std::string> names;
  for (size_t i = 0; i < tools->size(); ++i) {
    names.push_back(tools->at(i).Find("name")->str());
    EXPECT_EQ(tools->at(i).Find("inputSchema")->Find("type")->str(), "object");
  }
  EXPECT_EQ(names, (std::vector<std::string>{"blame_field", "diff_configs",
                                             "validate", "list_fields"}));
}

TEST(McpTest, ToolArgsBuildCliCommandLines) {
  std::vector<std::string> args;
  std::string error;
  ASSERT_TRUE(McpServer::ToolArgs(
      "blame_field",
      Parse(R"({"protos":["r.proto"],"proto_path":["d"],"type":"x.Y",
                "layers":["a.pb.txt","b.pb.txt"],"field":"f.g"})"),
      &args, &error))
      << error;
  EXPECT_EQ(args, (std::vector<std::string>{
                      "blame", "--json", "--proto_path=d", "--proto=r.proto",
                      "--type=x.Y", "--field=f.g", "a.pb.txt", "b.pb.txt"}));

  args.clear();
  ASSERT_TRUE(McpServer::ToolArgs(
      "diff_configs", Parse(R"({"protos":["r.proto"],"left":["l"],"right":["r"],
                "float_margin":0.25,"treat_as_map":["p.lanes=id"],
                "treat_as_set":["p.tags"]})"),
      &args, &error))
      << error;
  EXPECT_EQ(args, (std::vector<std::string>{
                      "diff", "--json", "--proto=r.proto",
                      "--float_margin=0.25", "--treat_as_map=p.lanes=id",
                      "--treat_as_set=p.tags", "--left", "l", "--right", "r"}));
}

TEST(McpTest, ToolArgsRejectBadArguments) {
  std::vector<std::string> args;
  std::string error;
  EXPECT_FALSE(McpServer::ToolArgs("validate", Parse(R"({"layers":["a"]})"),
                                   &args, &error));
  EXPECT_EQ(error, "missing argument 'protos'");
  EXPECT_FALSE(McpServer::ToolArgs(
      "validate", Parse(R"({"protos":["p"],"layers":"a"})"), &args, &error));
  EXPECT_EQ(error, "argument 'layers' must be an array of strings");
  EXPECT_FALSE(McpServer::ToolArgs(
      "list_fields", Parse(R"({"protos":["p"],"layers":["--json"]})"), &args,
      &error));
  EXPECT_EQ(error, "layer paths must not start with '-': --json");
  EXPECT_FALSE(McpServer::ToolArgs(
      "diff_configs", Parse(R"({"protos":["p"],"left":["a"],"right":["b"],
                "float_margin":"x"})"),
      &args, &error));
  EXPECT_FALSE(McpServer::ToolArgs("resolve", Parse(R"({"protos":["p"]})"),
                                   &args, &error));
  EXPECT_EQ(error, "unknown tool 'resolve'");
}

TEST(McpTest, ProtocolFlow) {
  std::vector<std::vector<std::string>> calls;
  McpServer server([&](const std::vector<std::string>& args, std::string* out,
                       std::string* err) {
    calls.push_back(args);
    *out = "OUT";
    *err = args[0] == "validate" ? "" : "ERR";
    return args[0] == "validate" ? 1 : 2;
  });
  std::istringstream in(
      R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05"}}
{"jsonrpc":"2.0","method":"notifications/initialized"}

{"jsonrpc":"2.0","id":"a","method":"tools/call","params":{"name":"validate","arguments":{"protos":["p"],"layers":["l"]}}}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"list_fields","arguments":{"protos":["p"],"layers":["l"]}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"list_fields"}}
{"jsonrpc":"2.0","id":5,"method":"resources/list"}
[1,2]
)");
  std::ostringstream out;
  server.Serve(in, out);
  EXPECT_EQ(
      out.str(),
      R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2024-11-05","capabilities":{"tools":{"listChanged":false}},"serverInfo":{"name":"protoblame","version":"0.1.0"}}}
{"jsonrpc":"2.0","id":"a","result":{"content":[{"type":"text","text":"OUT"}],"isError":false}}
{"jsonrpc":"2.0","id":3,"result":{"content":[{"type":"text","text":"OUT\nERR"}],"isError":true}}
{"jsonrpc":"2.0","id":4,"error":{"code":-32602,"message":"missing argument 'protos'"}}
{"jsonrpc":"2.0","id":5,"error":{"code":-32601,"message":"method not found: resources/list"}}
{"jsonrpc":"2.0","id":null,"error":{"code":-32600,"message":"expected a JSON object"}}
)");
  ASSERT_EQ(calls.size(), 2u);
  EXPECT_EQ(calls[0],
            (std::vector<std::string>{"validate", "--json", "--proto=p", "l"}));
}

TEST(McpTest, UnknownProtocolVersionGetsLatest) {
  McpServer server([](const std::vector<std::string>&, std::string*,
                      std::string*) { return 0; });
  auto r = server.HandleLine(
      R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"1999-01-01"}})");
  ASSERT_TRUE(r.has_value());
  EXPECT_NE(r->find(R"("protocolVersion":"2025-06-18")"), std::string::npos);
}

}  // namespace
}  // namespace protoblame
