#include "src/layers.h"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "google/protobuf/io/tokenizer.h"
#include "google/protobuf/io/zero_copy_stream_impl_lite.h"

namespace protoblame {

namespace gp = google::protobuf;
namespace fs = std::filesystem;

namespace {

std::string NormalisePath(const std::string& p) {
  std::string out = fs::path(p).lexically_normal().generic_string();
  if (out.rfind("./", 0) == 0) out = out.substr(2);
  return out;
}

void ScanHeader(LayerFile* f) {
  std::istringstream in(f->text);
  std::string line;
  int lineno = 0;
  while (std::getline(in, line)) {
    ++lineno;
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || line[i] != '#') continue;
    if (line.compare(i, 8, "#include") == 0) {
      size_t q1 = line.find('"', i + 8);
      size_t q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
      if (q1 == std::string::npos || q2 == std::string::npos) continue;
      IncludeDirective inc;
      inc.target = line.substr(q1 + 1, q2 - q1 - 1);
      fs::path base = fs::path(f->path).parent_path();
      inc.resolved = NormalisePath((base / inc.target).generic_string());
      inc.loc = {f->path, lineno, static_cast<int>(i) + 1};
      f->includes.push_back(inc);
      continue;
    }
    const std::string kHeader = "proto-message:";
    size_t h = line.find(kHeader, i);
    if (h != std::string::npos && f->proto_message.empty()) {
      size_t s = line.find_first_not_of(" \t", h + kHeader.size());
      if (s != std::string::npos) {
        size_t e = line.find_first_of(" \t\r", s);
        f->proto_message = line.substr(s, e == std::string::npos ? e : e - s);
      }
    }
  }
}

class CollectErrors : public gp::io::ErrorCollector {
 public:
  CollectErrors(const std::string& file, std::vector<Diagnostic>* diags)
      : file_(file), diags_(diags) {}
  void RecordError(int line, gp::io::ColumnNumber column,
                   absl::string_view message) override {
    Add(Severity::kError, line, column, message);
  }
  void RecordWarning(int line, gp::io::ColumnNumber column,
                     absl::string_view message) override {
    Add(Severity::kWarning, line, column, message);
  }
  int errors = 0;

 private:
  void Add(Severity s, int line, int column, absl::string_view message) {
    if (s == Severity::kError) ++errors;
    Diagnostic d;
    d.severity = s;
    d.loc.file = file_;
    if (line >= 0) {
      d.loc.line = line + 1;
      d.loc.col = column + 1;
    }
    d.message = std::string(message);
    diags_->push_back(std::move(d));
  }
  std::string file_;
  std::vector<Diagnostic>* diags_;
};

}  // namespace

size_t LayerFile::Offset(int line, int col) const {
  if (line < 0 || line >= static_cast<int>(line_starts.size())) {
    return text.size();
  }
  size_t i = line_starts[line];
  int c = 0;
  while (i < text.size() && text[i] != '\n' && c < col) {
    if (text[i] == '\t') {
      c += 8 - c % 8;
    } else {
      ++c;
    }
    ++i;
  }
  return i;
}

int LayerStack::AddFile(const std::string& path) {
  std::string norm = NormalisePath(path);
  for (size_t i = 0; i < files_.size(); ++i) {
    if (files_[i].path == norm) return static_cast<int>(i);
  }
  LayerFile f;
  f.path = norm;
  f.ref = FilePath(norm);
  std::ifstream in(norm, std::ios::binary);
  if (in) {
    std::ostringstream ss;
    ss << in.rdbuf();
    f.text = ss.str();
    f.loaded = true;
  }
  f.line_starts.push_back(0);
  for (size_t i = 0; i < f.text.size(); ++i) {
    if (f.text[i] == '\n') f.line_starts.push_back(i + 1);
  }
  ScanHeader(&f);
  files_.push_back(std::move(f));
  state_.push_back(0);
  return static_cast<int>(files_.size() - 1);
}

void LayerStack::Visit(int file, std::vector<int>* stack,
                       std::vector<Diagnostic>* diags) {
  state_[file] = 1;
  stack->push_back(file);
  // Index loop: AddFile may grow files_ and invalidate references.
  for (size_t k = 0; k < files_[file].includes.size(); ++k) {
    std::string resolved = files_[file].includes[k].resolved;
    int to = AddFile(resolved);
    IncludeDirective& inc = files_[file].includes[k];
    inc.to_file = to;
    if (!files_[to].loaded) {
      diags->push_back({Severity::kError,
                        inc.loc,
                        "cannot read included file \"" + inc.target + "\"",
                        {}});
      state_[to] = 2;
      continue;
    }
    if (state_[to] == 1) {
      inc.cycle = true;
      std::vector<int> cycle;
      bool in = false;
      for (int s : *stack) {
        if (s == to) in = true;
        if (in) cycle.push_back(s);
      }
      cycle.push_back(to);
      std::string chain;
      for (size_t i = 0; i < cycle.size(); ++i) {
        if (i) chain += " -> ";
        chain += files_[cycle[i]].path;
      }
      diags->push_back(
          {Severity::kError, inc.loc, "include cycle: " + chain, {}});
      cycles_.push_back(cycle);
      continue;
    }
    if (state_[to] == 0) Visit(to, stack, diags);
  }
  stack->pop_back();
  state_[file] = 2;
  order_.push_back(file);
}

bool LayerStack::Read(const std::vector<std::string>& roots,
                      std::vector<Diagnostic>* diags) {
  size_t before = diags->size();
  for (const std::string& root : roots) {
    int f = AddFile(root);
    if (!files_[f].loaded) {
      diags->push_back(
          {Severity::kError, {files_[f].path}, "cannot read layer file", {}});
      state_[f] = 2;
      continue;
    }
    if (state_[f] != 0) continue;  // already placed via an include
    std::vector<int> stack;
    Visit(f, &stack, diags);
  }
  for (size_t i = before; i < diags->size(); ++i) {
    if ((*diags)[i].severity == Severity::kError) return false;
  }
  return true;
}

bool LayerStack::Parse(const gp::Descriptor* type, gp::MessageFactory* factory,
                       std::vector<Diagnostic>* diags) {
  bool ok = true;
  layers_.clear();
  const gp::Message* proto = factory->GetPrototype(type);
  for (int fi : order_) {
    Layer layer;
    layer.file = fi;
    layer.message.reset(proto->New());
    layer.tree = std::make_unique<gp::TextFormat::ParseInfoTree>();
    CollectErrors errors(files_[fi].path, diags);
    gp::TextFormat::Parser parser;
    parser.RecordErrorsTo(&errors);
    parser.WriteLocationsTo(layer.tree.get());
    parser.AllowPartialMessage(true);
    if (!parser.ParseFromString(files_[fi].text, layer.message.get()) ||
        errors.errors > 0) {
      ok = false;
    }
    layers_.push_back(std::move(layer));
  }
  return ok;
}

namespace {

SourceLoc MakeLoc(const LayerFile& file, gp::TextFormat::ParseLocation p) {
  SourceLoc loc;
  loc.file = file.ref;
  if (p.line >= 0) {
    loc.line = p.line + 1;
    loc.col = p.column + 1;
  }
  return loc;
}

// Splits one recorded field occurrence into element start positions.
void SplitOccurrence(const LayerFile& file,
                     const gp::TextFormat::ParseLocationRange& range,
                     std::vector<SourceLoc>* out) {
  size_t line_begin = file.line_starts[range.start.line];
  size_t end = file.Offset(range.end.line, range.end.column);
  std::string chunk = file.text.substr(line_begin, end - line_begin);
  gp::io::ArrayInputStream stream(chunk.data(), static_cast<int>(chunk.size()));
  gp::io::Tokenizer tok(&stream, nullptr);
  tok.set_comment_style(gp::io::Tokenizer::SH_COMMENT_STYLE);
  // Skip tokens before the field start, then the field name (an identifier
  // or a bracketed extension name) and an optional ':'.
  bool started = false;
  int phase = 0;  // 0 = name, 1 = inside [ext name], 2 = after name
  int depth = 0;
  bool expect_element = false;
  bool is_list = false;
  while (tok.Next()) {
    const gp::io::Tokenizer::Token& t = tok.current();
    int line = range.start.line + t.line;
    if (!started) {
      if (line < range.start.line ||
          (line == range.start.line && t.column < range.start.column)) {
        continue;
      }
      started = true;
    }
    if (!is_list) {
      if (phase == 0) {
        phase = t.text == "[" ? 1 : 2;
        continue;
      }
      if (phase == 1) {
        if (t.text == "]") phase = 2;
        continue;
      }
      if (t.text == ":") continue;
      if (t.text == "[") {
        is_list = true;
        expect_element = true;
        continue;
      }
      break;  // single value
    }
    if (depth == 0 && t.text == "]") break;
    if (expect_element) {
      out->push_back(MakeLoc(file, {line, t.column}));
      expect_element = false;
    }
    if (t.text == "{" || t.text == "<" || t.text == "[") ++depth;
    if (t.text == "}" || t.text == ">" || t.text == "]") --depth;
    if (depth == 0 && t.text == ",") expect_element = true;
  }
  if (!is_list) out->push_back(MakeLoc(file, range.start));
}

}  // namespace

std::vector<SourceLoc> ElementLocations(
    const gp::TextFormat::ParseInfoTree* tree, const gp::FieldDescriptor* field,
    int count, const LayerFile& file) {
  std::vector<gp::TextFormat::ParseLocationRange> ranges;
  if (tree != nullptr) {
    for (int i = 0;; ++i) {
      gp::TextFormat::ParseLocationRange r = tree->GetLocationRange(field, i);
      if (r.start.line < 0) break;
      ranges.push_back(r);
    }
  }
  std::vector<SourceLoc> out;
  if (static_cast<int>(ranges.size()) == count) {
    for (const auto& r : ranges) out.push_back(MakeLoc(file, r.start));
    return out;
  }
  for (const auto& r : ranges) SplitOccurrence(file, r, &out);
  out.resize(count, SourceLoc{file.ref, 0, 0});
  return out;
}

SourceLoc FieldLoc(const gp::TextFormat::ParseInfoTree* tree,
                   const gp::FieldDescriptor* field, const LayerFile& file) {
  if (tree == nullptr) return SourceLoc{file.ref, 0, 0};
  return MakeLoc(file, tree->GetLocation(field, -1));
}

}  // namespace protoblame
