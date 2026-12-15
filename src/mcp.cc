#include "src/mcp.h"

#include <istream>
#include <ostream>

namespace protoblame {
namespace {

constexpr char kLatestProtocol[] = "2025-06-18";
constexpr const char* kKnownProtocols[] = {"2024-11-05", "2025-03-26",
                                           "2025-06-18"};

// JSON-RPC error codes.
constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;

Json StringArray(const char* description) {
  Json items = Json::Object();
  items.Set("type", "string");
  Json schema = Json::Object();
  schema.Set("type", "array");
  schema.Set("items", std::move(items));
  schema.Set("description", description);
  return schema;
}

Json StringProp(const char* description) {
  Json schema = Json::Object();
  schema.Set("type", "string");
  schema.Set("description", description);
  return schema;
}

// Properties shared by every tool: the schema and the root type.
void AddSchemaProps(Json* props) {
  props->Set("protos",
             StringArray(".proto files that define the config schema, "
                         "relative to a proto_path root"));
  props->Set("proto_path", StringArray("import roots for .proto files "
                                       "(default: the current directory)"));
  props->Set("type", StringProp("root message type, e.g. pkg.Config "
                                "(default: the '# proto-message:' header "
                                "of the first layer)"));
}

Json Tool(const char* name, const char* description, Json props,
          const std::vector<const char*>& required) {
  Json req = Json::Array();
  for (const char* r : required) req.Push(r);
  Json schema = Json::Object();
  schema.Set("type", "object");
  schema.Set("properties", std::move(props));
  schema.Set("required", std::move(req));
  Json tool = Json::Object();
  tool.Set("name", name);
  tool.Set("description", description);
  tool.Set("inputSchema", std::move(schema));
  return tool;
}

Json Response(const Json& id, Json result) {
  Json r = Json::Object();
  r.Set("jsonrpc", "2.0");
  r.Set("id", id);
  r.Set("result", std::move(result));
  return r;
}

Json ErrorResponse(const Json& id, int code, const std::string& message) {
  Json err = Json::Object();
  err.Set("code", code);
  err.Set("message", message);
  Json r = Json::Object();
  r.Set("jsonrpc", "2.0");
  r.Set("id", id);
  r.Set("error", std::move(err));
  return r;
}

bool GetStrings(const Json& args, const char* key, bool required,
                std::vector<std::string>* out, std::string* error) {
  const Json* v = args.Find(key);
  if (v == nullptr || v->is_null()) {
    if (required) *error = std::string("missing argument '") + key + "'";
    return !required;
  }
  if (v->type() != Json::kArray) {
    *error = std::string("argument '") + key + "' must be an array of strings";
    return false;
  }
  for (size_t i = 0; i < v->size(); ++i) {
    if (!v->at(i).is_string()) {
      *error =
          std::string("argument '") + key + "' must be an array of strings";
      return false;
    }
    out->push_back(v->at(i).str());
  }
  if (required && out->empty()) {
    *error = std::string("argument '") + key + "' must not be empty";
    return false;
  }
  return true;
}

bool GetString(const Json& args, const char* key, bool required,
               std::string* out, std::string* error) {
  const Json* v = args.Find(key);
  if (v == nullptr || v->is_null()) {
    if (required) *error = std::string("missing argument '") + key + "'";
    return !required;
  }
  if (!v->is_string()) {
    *error = std::string("argument '") + key + "' must be a string";
    return false;
  }
  *out = v->str();
  return true;
}

// Layer paths are positional arguments; one that starts with '-' would be
// read as a flag.
bool CheckLayerPaths(const std::vector<std::string>& paths,
                     std::string* error) {
  for (const std::string& p : paths) {
    if (!p.empty() && p[0] == '-') {
      *error = "layer paths must not start with '-': " + p;
      return false;
    }
  }
  return true;
}

}  // namespace

Json McpServer::ToolList() {
  Json tools = Json::Array();

  Json blame = Json::Object();
  AddSchemaProps(&blame);
  blame.Set("layers", StringArray("layer files, lowest priority first"));
  blame.Set("field", StringProp("canonical field path, e.g. "
                                "planner.lanes[0].width or "
                                "gains[\"lat\"].kp"));
  tools.Push(Tool("blame_field",
                  "Show which file:line:col set a field in the merged "
                  "config, every earlier write it overrode, and why it was "
                  "cleared if it is not set.",
                  std::move(blame), {"protos", "layers", "field"}));

  Json diff = Json::Object();
  AddSchemaProps(&diff);
  diff.Set("left", StringArray("layer files of the left stack"));
  diff.Set("right", StringArray("layer files of the right stack"));
  Json margin = Json::Object();
  margin.Set("type", "number");
  margin.Set("description",
             "absolute tolerance for float and double comparisons");
  diff.Set("float_margin", std::move(margin));
  diff.Set("treat_as_map",
           StringArray("FIELD=KEY: compare repeated message FIELD as a map "
                       "keyed by its KEY field"));
  diff.Set("treat_as_set",
           StringArray("compare repeated FIELD as an unordered set"));
  tools.Push(Tool("diff_configs",
                  "Semantic diff of two resolved layer stacks, with the "
                  "source location of each differing value on both sides.",
                  std::move(diff), {"protos", "left", "right"}));

  Json validate = Json::Object();
  AddSchemaProps(&validate);
  validate.Set("layers", StringArray("layer files, lowest priority first"));
  tools.Push(Tool("validate",
                  "Check the merged config against (protoblame.field) "
                  "constraints declared in the .proto files; each error "
                  "points at the write that caused it.",
                  std::move(validate), {"protos", "layers"}));

  Json fields = Json::Object();
  AddSchemaProps(&fields);
  fields.Set("layers", StringArray("layer files, lowest priority first"));
  tools.Push(Tool("list_fields",
                  "List every leaf field path in the merged config with its "
                  "value and the file:line:col that set it.",
                  std::move(fields), {"protos", "layers"}));

  Json result = Json::Object();
  result.Set("tools", std::move(tools));
  return result;
}

bool McpServer::ToolArgs(const std::string& tool, const Json& a,
                         std::vector<std::string>* args, std::string* error) {
  if (a.type() != Json::kObject) {
    *error = "arguments must be an object";
    return false;
  }
  std::string command;
  if (tool == "blame_field") {
    command = "blame";
  } else if (tool == "diff_configs") {
    command = "diff";
  } else if (tool == "validate") {
    command = "validate";
  } else if (tool == "list_fields") {
    command = "fields";
  } else {
    *error = "unknown tool '" + tool + "'";
    return false;
  }
  std::vector<std::string> protos, roots;
  std::string type;
  if (!GetStrings(a, "protos", true, &protos, error) ||
      !GetStrings(a, "proto_path", false, &roots, error) ||
      !GetString(a, "type", false, &type, error)) {
    return false;
  }
  args->push_back(command);
  args->push_back("--json");
  for (const std::string& r : roots) args->push_back("--proto_path=" + r);
  for (const std::string& p : protos) args->push_back("--proto=" + p);
  if (!type.empty()) args->push_back("--type=" + type);

  if (command == "diff") {
    std::vector<std::string> left, right, as_map, as_set;
    if (!GetStrings(a, "left", true, &left, error) ||
        !GetStrings(a, "right", true, &right, error) ||
        !GetStrings(a, "treat_as_map", false, &as_map, error) ||
        !GetStrings(a, "treat_as_set", false, &as_set, error)) {
      return false;
    }
    const Json* margin = a.Find("float_margin");
    if (margin != nullptr && !margin->is_null()) {
      if (!margin->is_number()) {
        *error = "argument 'float_margin' must be a number";
        return false;
      }
      std::string text = Json(margin->double_value()).DumpCompact();
      args->push_back("--float_margin=" + text);
    }
    for (const std::string& m : as_map) args->push_back("--treat_as_map=" + m);
    for (const std::string& s : as_set) args->push_back("--treat_as_set=" + s);
    if (!CheckLayerPaths(left, error) || !CheckLayerPaths(right, error)) {
      return false;
    }
    args->push_back("--left");
    for (const std::string& l : left) args->push_back(l);
    args->push_back("--right");
    for (const std::string& r : right) args->push_back(r);
  } else {
    std::vector<std::string> layers;
    if (!GetStrings(a, "layers", true, &layers, error) ||
        !CheckLayerPaths(layers, error)) {
      return false;
    }
    if (command == "blame") {
      std::string field;
      if (!GetString(a, "field", true, &field, error)) return false;
      args->push_back("--field=" + field);
    }
    for (const std::string& l : layers) args->push_back(l);
  }
  return true;
}

Json McpServer::CallTool(const Json& params, bool* invalid,
                         std::string* error) {
  *invalid = false;
  std::string name;
  if (params.type() != Json::kObject ||
      !GetString(params, "name", true, &name, error)) {
    *invalid = true;
    if (error->empty()) *error = "params must be an object";
    return Json();
  }
  const Json* arguments = params.Find("arguments");
  Json empty = Json::Object();
  std::vector<std::string> args;
  if (!ToolArgs(name, arguments ? *arguments : empty, &args, error)) {
    *invalid = true;
    return Json();
  }
  std::string out, err;
  int status = runner_(args, &out, &err);
  std::string text = out;
  if (!err.empty()) text += (text.empty() ? "" : "\n") + err;
  Json content = Json::Array();
  Json item = Json::Object();
  item.Set("type", "text");
  item.Set("text", text);
  content.Push(std::move(item));
  Json result = Json::Object();
  result.Set("content", std::move(content));
  // Exit 1 means "findings" (differences, validation errors, unset field):
  // a successful call. Exit 2 means the inputs could not be processed.
  result.Set("isError", status >= 2);
  return result;
}

std::optional<std::string> McpServer::HandleLine(const std::string& line) {
  Json msg;
  std::string error;
  if (!Json::Parse(line, &msg, &error)) {
    return ErrorResponse(Json(), kParseError, "parse error: " + error)
        .DumpCompact();
  }
  if (msg.type() != Json::kObject) {
    return ErrorResponse(Json(), kInvalidRequest, "expected a JSON object")
        .DumpCompact();
  }
  const Json* id = msg.Find("id");
  const Json* method = msg.Find("method");
  if (method == nullptr || !method->is_string()) {
    // A response from the client (we send no requests) or garbage.
    if (id == nullptr) return std::nullopt;
    return ErrorResponse(*id, kInvalidRequest, "missing method").DumpCompact();
  }
  // Notifications (no id) never get a response.
  if (id == nullptr) return std::nullopt;

  const std::string& m = method->str();
  const Json* params = msg.Find("params");
  Json no_params = Json::Object();
  const Json& p = params ? *params : no_params;

  if (m == "initialize") {
    std::string version = kLatestProtocol;
    const Json* requested = p.Find("protocolVersion");
    if (requested != nullptr && requested->is_string()) {
      for (const char* known : kKnownProtocols) {
        if (requested->str() == known) version = known;
      }
    }
    Json tools = Json::Object();
    tools.Set("listChanged", false);
    Json caps = Json::Object();
    caps.Set("tools", std::move(tools));
    Json info = Json::Object();
    info.Set("name", "protoblame");
    info.Set("version", "0.1.0");
    Json result = Json::Object();
    result.Set("protocolVersion", version);
    result.Set("capabilities", std::move(caps));
    result.Set("serverInfo", std::move(info));
    return Response(*id, std::move(result)).DumpCompact();
  }
  if (m == "ping") return Response(*id, Json::Object()).DumpCompact();
  if (m == "tools/list") return Response(*id, ToolList()).DumpCompact();
  if (m == "tools/call") {
    bool invalid = false;
    Json result = CallTool(p, &invalid, &error);
    if (invalid) {
      return ErrorResponse(*id, kInvalidParams, error).DumpCompact();
    }
    return Response(*id, std::move(result)).DumpCompact();
  }
  return ErrorResponse(*id, kMethodNotFound, "method not found: " + m)
      .DumpCompact();
}

void McpServer::Serve(std::istream& in, std::ostream& out) {
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t") == std::string::npos) continue;
    std::optional<std::string> response = HandleLine(line);
    if (response) out << *response << "\n" << std::flush;
  }
}

}  // namespace protoblame
