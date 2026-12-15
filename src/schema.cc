#include "src/schema.h"

#include <filesystem>
#include <utility>

#include "absl/strings/string_view.h"
#include "google/protobuf/any.pb.h"
#include "google/protobuf/api.pb.h"
#include "google/protobuf/duration.pb.h"
#include "google/protobuf/empty.pb.h"
#include "google/protobuf/field_mask.pb.h"
#include "google/protobuf/source_context.pb.h"
#include "google/protobuf/struct.pb.h"
#include "google/protobuf/timestamp.pb.h"
#include "google/protobuf/type.pb.h"
#include "google/protobuf/wrappers.pb.h"
#include "protoblame/options.pb.h"

namespace protoblame {

namespace gp = google::protobuf;

class SchemaLoader::ErrorCollector
    : public gp::compiler::MultiFileErrorCollector {
 public:
  explicit ErrorCollector(SchemaLoader* owner) : owner_(owner) {}
  void RecordError(absl::string_view filename, int line, int column,
                   absl::string_view message) override {
    Add(Severity::kError, filename, line, column, message);
  }
  void RecordWarning(absl::string_view filename, int line, int column,
                     absl::string_view message) override {
    Add(Severity::kWarning, filename, line, column, message);
  }
  std::vector<Diagnostic>* sink = nullptr;

 private:
  void Add(Severity sev, absl::string_view filename, int line, int column,
           absl::string_view message) {
    if (sink == nullptr) return;
    Diagnostic d;
    d.severity = sev;
    d.loc.file = owner_->DisplayName(std::string(filename));
    if (line >= 0) {
      d.loc.line = line + 1;
      d.loc.col = column + 1;
    }
    d.message = std::string(message);
    sink->push_back(std::move(d));
  }
  SchemaLoader* owner_;
};

SchemaLoader::SchemaLoader(std::vector<std::string> include_roots)
    : roots_(std::move(include_roots)) {
  // Force-link the generated descriptors of the well-known types and of
  // protoblame/options.proto so that the builtin database can serve them;
  // static linking drops generated files nobody references.
  (void)protoblame::FieldRules::descriptor();
  (void)gp::Any::descriptor();
  (void)gp::Api::descriptor();
  (void)gp::Duration::descriptor();
  (void)gp::Empty::descriptor();
  (void)gp::FieldMask::descriptor();
  (void)gp::SourceContext::descriptor();
  (void)gp::Struct::descriptor();
  (void)gp::Timestamp::descriptor();
  (void)gp::Type::descriptor();
  (void)gp::DoubleValue::descriptor();
  for (const std::string& root : roots_) {
    source_tree_.MapPath("", root);
  }
  errors_ = std::make_unique<ErrorCollector>(this);
  source_db_ = std::make_unique<gp::compiler::SourceTreeDescriptorDatabase>(
      &source_tree_);
  source_db_->RecordErrorsTo(errors_.get());
  builtin_db_ = std::make_unique<gp::DescriptorPoolDatabase>(
      *gp::DescriptorPool::generated_pool());
  // Builtin files first: they are fixed, and probing the source tree for
  // them would report spurious "File not found" errors.
  merged_db_ = std::make_unique<gp::MergedDescriptorDatabase>(builtin_db_.get(),
                                                              source_db_.get());
  pool_ = std::make_unique<gp::DescriptorPool>(
      merged_db_.get(), source_db_->GetValidationErrorCollector());
  factory_ = std::make_unique<gp::DynamicMessageFactory>(pool_.get());
  factory_->SetDelegateToGeneratedFactory(false);
}

SchemaLoader::~SchemaLoader() = default;

std::string SchemaLoader::DisplayName(const std::string& virtual_name) const {
  // Report files as they exist on disk, relative to the working directory,
  // so that diagnostics are clickable. Falls back to the virtual name.
  std::string disk;
  if (const_cast<gp::compiler::DiskSourceTree&>(source_tree_)
          .VirtualFileToDiskFile(virtual_name, &disk)) {
    if (disk.rfind("./", 0) == 0) disk = disk.substr(2);
    return disk;
  }
  return virtual_name;
}

bool SchemaLoader::Load(const std::vector<std::string>& proto_files,
                        std::vector<Diagnostic>* diags) {
  errors_->sink = diags;
  bool ok = true;
  for (const std::string& file : proto_files) {
    std::string virtual_file = file;
    std::string shadowing;
    if (std::filesystem::exists(file)) {
      std::string mapped;
      auto r = source_tree_.DiskFileToVirtualFile(file, &mapped, &shadowing);
      if (r == gp::compiler::DiskSourceTree::SUCCESS) {
        virtual_file = mapped;
      } else if (r == gp::compiler::DiskSourceTree::SHADOWED) {
        diags->push_back({Severity::kError,
                          {file},
                          "input is shadowed in the -I path by \"" + shadowing +
                              "\"; reorder -I roots or pass the virtual path",
                          {}});
        ok = false;
        continue;
      }
    }
    size_t before = diags->size();
    if (pool_->FindFileByName(virtual_file) == nullptr) {
      bool reported = false;
      for (size_t i = before; i < diags->size(); ++i) {
        if ((*diags)[i].severity == Severity::kError) reported = true;
      }
      if (!reported) {
        diags->push_back(
            {Severity::kError,
             {file},
             "cannot load schema file (not found under any -I root)",
             {}});
      }
      ok = false;
    }
  }
  errors_->sink = nullptr;
  return ok;
}

const gp::Descriptor* SchemaLoader::FindMessage(const std::string& name) const {
  return pool_->FindMessageTypeByName(name);
}

SourceLoc SchemaLoader::FieldLocation(const gp::FieldDescriptor* field) const {
  SourceLoc loc;
  loc.file = DisplayName(std::string(field->file()->name()));
  gp::SourceLocation sl;
  if (field->GetSourceLocation(&sl)) {
    loc.line = sl.start_line + 1;
    loc.col = sl.start_column + 1;
  }
  return loc;
}

}  // namespace protoblame
