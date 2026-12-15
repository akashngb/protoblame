// Model Context Protocol server over stdio (newline-delimited JSON-RPC 2.0).
//
// Exposes four tools: blame_field, diff_configs, validate and list_fields.
// Each tool call is translated into a protoblame command line (with --json)
// and run through a CommandRunner, so the tools return exactly what the CLI
// prints.
#ifndef PROTOBLAME_SRC_MCP_H_
#define PROTOBLAME_SRC_MCP_H_

#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

#include "src/json.h"

namespace protoblame {

// Runs `protoblame <args...>`, returning the exit status and capturing
// stdout and stderr.
using CommandRunner = std::function<int(const std::vector<std::string>& args,
                                        std::string* out, std::string* err)>;

class McpServer {
 public:
  explicit McpServer(CommandRunner runner) : runner_(std::move(runner)) {}

  // Handles one JSON-RPC message (one line). Returns the response line
  // (without newline), or nothing for notifications.
  std::optional<std::string> HandleLine(const std::string& line);

  // Reads messages from `in` until EOF, writing one response per line.
  void Serve(std::istream& in, std::ostream& out);

  // The tools/list result (exposed for tests).
  static Json ToolList();

  // Converts a tools/call into CLI arguments. Returns false and sets *error
  // for an unknown tool or bad arguments.
  static bool ToolArgs(const std::string& tool, const Json& arguments,
                       std::vector<std::string>* args, std::string* error);

 private:
  Json CallTool(const Json& params, bool* invalid, std::string* error);

  CommandRunner runner_;
};

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_MCP_H_
