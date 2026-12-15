// protoblame command-line interface.
#include <cstdio>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "src/analyze.h"
#include "src/annotate.h"
#include "src/blame.h"
#include "src/diagnostic.h"
#include "src/diff.h"
#include "src/mcp.h"
#include "src/resolve.h"
#include "src/schema.h"
#include "src/validate.h"

namespace protoblame {
namespace {

constexpr char kUsage[] =
    R"(usage: protoblame <command> [flags] LAYER...

Commands:
  resolve   print the merged config (--annotate adds "# <- file:line")
  blame     show who set a field and what it overrode (--field PATH)
  fields    list every leaf path with its winning source
  diff      semantic diff of two stacks (--left LAYER... --right LAYER...)
  validate  check constraints declared with (protoblame.field) options
  lint      dead layers, shadowed and redundant overrides, include cycles
  graph     include or override graph (--kind include|override,
            --format dot|json)
  mcp       serve blame_field, diff_configs, validate and list_fields as
            Model Context Protocol tools over stdio (JSON-RPC, one message
            per line)

Common flags:
  -I DIR, --proto_path DIR   root for .proto imports (repeatable)
  --proto FILE               schema file to load (repeatable)
  --type NAME                root message type (default: "# proto-message:"
                             header of the first layer)
  --json                     machine-readable output (blame, fields, diff,
                             validate, lint)

Layers are merged in order; "#include "path"" lines inside a layer pull in
base layers first. Exit status: 0 ok, 1 findings (diff/validate/lint),
2 usage or input errors.
)";

struct Args {
  std::string command;
  std::vector<std::string> include;
  std::vector<std::string> protos;
  std::string type;
  std::vector<std::string> layers;
  std::vector<std::string> left;
  std::vector<std::string> right;
  std::map<std::string, std::vector<std::string>> flags;  // other --k v
  bool annotate = false;
  bool json = false;
};

bool TakeValue(int argc, char** argv, int* i, const std::string& arg,
               const std::string& name, std::string* value) {
  if (arg == name) {
    if (*i + 1 >= argc) return false;
    *value = argv[++*i];
    return true;
  }
  if (arg.rfind(name + "=", 0) == 0) {
    *value = arg.substr(name.size() + 1);
    return true;
  }
  return false;
}

bool ParseArgs(int argc, char** argv, Args* a, std::string* error) {
  if (argc < 2) {
    *error = "missing command";
    return false;
  }
  a->command = argv[1];
  std::vector<std::string>* positional = &a->layers;
  static const char* kValueFlags[] = {"--field",        "--kind",
                                      "--format",       "--float_margin",
                                      "--treat_as_map", "--treat_as_set"};
  for (int i = 2; i < argc; ++i) {
    std::string arg = argv[i];
    std::string v;
    if (arg.rfind("-I", 0) == 0 && arg.size() > 2 && arg[2] != '=') {
      a->include.push_back(arg.substr(2));
    } else if (TakeValue(argc, argv, &i, arg, "-I", &v) ||
               TakeValue(argc, argv, &i, arg, "--proto_path", &v)) {
      a->include.push_back(v);
    } else if (TakeValue(argc, argv, &i, arg, "--proto", &v)) {
      a->protos.push_back(v);
    } else if (TakeValue(argc, argv, &i, arg, "--type", &v)) {
      a->type = v;
    } else if (arg == "--annotate") {
      a->annotate = true;
    } else if (arg == "--json") {
      a->json = true;
    } else if (arg == "--left") {
      positional = &a->left;
    } else if (arg == "--right") {
      positional = &a->right;
    } else if (arg.rfind("--", 0) == 0) {
      bool known = false;
      for (const char* f : kValueFlags) {
        if (TakeValue(argc, argv, &i, arg, f, &v)) {
          a->flags[f].push_back(v);
          known = true;
          break;
        }
      }
      if (!known) {
        *error = "unknown flag " + arg;
        return false;
      }
    } else {
      positional->push_back(arg);
    }
  }
  if (a->include.empty()) a->include.push_back(".");
  return true;
}

void PrintDiags(std::vector<Diagnostic>* diags) {
  for (const Diagnostic& d : *diags) std::cerr << FormatDiagnostic(d);
  diags->clear();
}

int RunResolve(const Args& a, SchemaLoader* schema) {
  Resolution res;
  std::vector<Diagnostic> diags;
  bool ok = res.Resolve(schema, a.type, a.layers, &diags);
  PrintDiags(&diags);
  if (!ok) return 2;
  std::cout << PrintConfig(*res.merged(), a.annotate ? &res.index() : nullptr,
                           schema->factory());
  return 0;
}

std::string Flag(const Args& a, const std::string& name) {
  auto it = a.flags.find(name);
  return it == a.flags.end() || it->second.empty() ? "" : it->second.back();
}

int RunBlame(const Args& a, SchemaLoader* schema) {
  std::string field = Flag(a, "--field");
  if (field.empty()) {
    std::cerr << "protoblame: blame needs --field PATH\n";
    return 2;
  }
  Resolution res;
  std::vector<Diagnostic> diags;
  bool ok = res.Resolve(schema, a.type, a.layers, &diags);
  PrintDiags(&diags);
  if (!ok) return 2;
  BlameOutput out = Blame(res, field);
  if (a.json) {
    std::cout << out.json.Dump();
  } else if (out.status == BlameStatus::kBadPath) {
    std::cerr << "protoblame: " << out.text;
  } else {
    std::cout << out.text;
  }
  return static_cast<int>(out.status);
}

int RunFields(const Args& a, SchemaLoader* schema) {
  Resolution res;
  std::vector<Diagnostic> diags;
  bool ok = res.Resolve(schema, a.type, a.layers, &diags);
  PrintDiags(&diags);
  if (!ok) return 2;
  BlameOutput out = ListFields(res);
  std::cout << (a.json ? out.json.Dump() : out.text);
  return 0;
}

int RunDiff(const Args& a, SchemaLoader* schema) {
  if (a.left.empty() || a.right.empty()) {
    std::cerr << "protoblame: diff needs --left LAYER... --right LAYER...\n";
    return 2;
  }
  DiffOptions opts;
  std::string margin = Flag(a, "--float_margin");
  if (!margin.empty()) {
    try {
      opts.float_margin = std::stod(margin);
    } catch (...) {
      std::cerr << "protoblame: bad --float_margin\n";
      return 2;
    }
  }
  auto it = a.flags.find("--treat_as_map");
  if (it != a.flags.end()) {
    for (const std::string& v : it->second) {
      size_t eq = v.find('=');
      if (eq == std::string::npos) {
        std::cerr << "protoblame: --treat_as_map expects FIELD=KEY\n";
        return 2;
      }
      opts.treat_as_map.emplace_back(v.substr(0, eq), v.substr(eq + 1));
    }
  }
  it = a.flags.find("--treat_as_set");
  if (it != a.flags.end()) opts.treat_as_set = it->second;

  Resolution left, right;
  std::vector<Diagnostic> diags;
  bool ok = left.Resolve(schema, a.type, a.left, &diags);
  ok = right.Resolve(schema, a.type, a.right, &diags) && ok;
  PrintDiags(&diags);
  if (!ok) return 2;
  if (left.type() != right.type()) {
    std::cerr << "protoblame: left and right resolve to different types\n";
    return 2;
  }
  DiffResult result = Diff(left, right, opts);
  PrintDiags(&result.diags);
  if (!result.ok) return 2;
  std::cout << (a.json ? result.json.Dump() : result.text);
  return result.entries.empty() ? 0 : 1;
}

int RunValidate(const Args& a, SchemaLoader* schema) {
  Resolution res;
  std::vector<Diagnostic> diags;
  bool ok = res.Resolve(schema, a.type, a.layers, &diags);
  PrintDiags(&diags);
  if (!ok) return 2;
  ValidateResult result = Validate(res, schema);
  if (a.json) {
    std::cout << result.json.Dump();
  } else {
    for (const Diagnostic& d : result.diags) std::cout << FormatDiagnostic(d);
    std::cout << result.errors << (result.errors == 1 ? " error" : " errors")
              << "\n";
  }
  return result.errors > 0 ? 1 : 0;
}

// Lint and graph still run when the only errors are include cycles: the
// cycle edge is skipped and the rest of the stack merges.
bool ResolveForAnalysis(const Args& a, SchemaLoader* schema, Resolution* res) {
  std::vector<Diagnostic> diags;
  res->Resolve(schema, a.type, a.layers, &diags);
  std::vector<Diagnostic> other;
  for (Diagnostic& d : diags) {
    if (d.message.rfind("include cycle:", 0) != 0)
      other.push_back(std::move(d));
  }
  PrintDiags(&other);
  return res->merged() != nullptr;
}

int RunLint(const Args& a, SchemaLoader* schema) {
  Resolution res;
  if (!ResolveForAnalysis(a, schema, &res)) return 2;
  Analysis analysis = Analyze(res);
  std::vector<Diagnostic> findings = LintDiagnostics(res, analysis);
  if (a.json) {
    std::cout << LintJson(res, analysis).Dump();
  } else {
    for (const Diagnostic& d : findings) std::cout << FormatDiagnostic(d);
    std::cout << LintSummary(res, analysis);
  }
  return findings.empty() ? 0 : 1;
}

int RunGraph(const Args& a, SchemaLoader* schema) {
  std::string kind = Flag(a, "--kind");
  std::string format = Flag(a, "--format");
  if (kind.empty()) kind = "override";
  if (format.empty()) format = "dot";
  if ((kind != "include" && kind != "override") ||
      (format != "dot" && format != "json")) {
    std::cerr << "protoblame: graph needs --kind include|override and "
                 "--format dot|json\n";
    return 2;
  }
  Resolution res;
  if (kind == "include") {
    std::vector<Diagnostic> diags;
    res.Resolve(schema, a.type, a.layers, &diags);
    std::vector<Diagnostic> other;
    for (Diagnostic& d : diags) {
      if (d.message.rfind("include cycle:", 0) != 0)
        other.push_back(std::move(d));
    }
    PrintDiags(&other);
    std::cout << (format == "dot" ? IncludeGraphDot(res.stack())
                                  : IncludeGraphJson(res.stack()).Dump());
    return 0;
  }
  if (!ResolveForAnalysis(a, schema, &res)) return 2;
  Analysis analysis = Analyze(res);
  std::cout << (format == "dot" ? OverrideGraphDot(res, analysis)
                                : OverrideGraphJson(res, analysis).Dump());
  return 0;
}

int Main(int argc, char** argv);

// Redirects std::cout and std::cerr into strings for its lifetime.
class CaptureOutput {
 public:
  CaptureOutput()
      : old_out_(std::cout.rdbuf(out_.rdbuf())),
        old_err_(std::cerr.rdbuf(err_.rdbuf())) {}
  ~CaptureOutput() {
    std::cout.rdbuf(old_out_);
    std::cerr.rdbuf(old_err_);
  }
  CaptureOutput(const CaptureOutput&) = delete;
  CaptureOutput& operator=(const CaptureOutput&) = delete;
  std::string out() const { return out_.str(); }
  std::string err() const { return err_.str(); }

 private:
  std::ostringstream out_, err_;
  std::streambuf* old_out_;
  std::streambuf* old_err_;
};

// Runs one CLI command in-process for the MCP server.
int RunCaptured(const std::vector<std::string>& args, std::string* out,
                std::string* err) {
  std::vector<std::string> storage;
  storage.reserve(args.size() + 1);
  storage.emplace_back("protoblame");
  storage.insert(storage.end(), args.begin(), args.end());
  std::vector<char*> argv;
  argv.reserve(storage.size() + 1);
  for (std::string& s : storage) argv.push_back(s.data());
  argv.push_back(nullptr);
  CaptureOutput capture;
  int status = Main(static_cast<int>(storage.size()), argv.data());
  std::cout.flush();
  *out = capture.out();
  *err = capture.err();
  return status;
}

int RunMcp() {
  McpServer server(RunCaptured);
  server.Serve(std::cin, std::cout);
  return 0;
}

int Main(int argc, char** argv) {
  Args a;
  std::string error;
  if (argc >= 2 &&
      (std::string(argv[1]) == "--help" || std::string(argv[1]) == "help")) {
    std::cout << kUsage;
    return 0;
  }
  if (argc == 2 && std::string(argv[1]) == "mcp") return RunMcp();
  if (!ParseArgs(argc, argv, &a, &error)) {
    std::cerr << "protoblame: " << error << "\n\n" << kUsage;
    return 2;
  }
  SchemaLoader schema(a.include);
  std::vector<Diagnostic> diags;
  if (a.protos.empty()) {
    std::cerr << "protoblame: at least one --proto is required\n";
    return 2;
  }
  if (!schema.Load(a.protos, &diags)) {
    PrintDiags(&diags);
    return 2;
  }
  PrintDiags(&diags);
  if (a.command == "resolve") return RunResolve(a, &schema);
  if (a.command == "blame") return RunBlame(a, &schema);
  if (a.command == "fields") return RunFields(a, &schema);
  if (a.command == "diff") return RunDiff(a, &schema);
  if (a.command == "validate") return RunValidate(a, &schema);
  if (a.command == "lint") return RunLint(a, &schema);
  if (a.command == "graph") return RunGraph(a, &schema);
  std::cerr << "protoblame: unknown command \"" << a.command << "\"\n\n"
            << kUsage;
  return 2;
}

}  // namespace
}  // namespace protoblame

int main(int argc, char** argv) { return protoblame::Main(argc, argv); }
