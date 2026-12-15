// Builds a DescriptorPool at runtime from .proto files on disk.
#ifndef PROTOBLAME_SRC_SCHEMA_H_
#define PROTOBLAME_SRC_SCHEMA_H_

#include <memory>
#include <string>
#include <vector>

#include "google/protobuf/compiler/importer.h"
#include "google/protobuf/descriptor.h"
#include "google/protobuf/descriptor_database.h"
#include "google/protobuf/dynamic_message.h"
#include "src/diagnostic.h"

namespace protoblame {

// Loads user schemas without code generation. Files are resolved against the
// include roots (like protoc's -I). Well-known types and
// "protoblame/options.proto" are served from the descriptors compiled into
// this binary, so schemas can import them without having them on disk.
class SchemaLoader {
 public:
  explicit SchemaLoader(std::vector<std::string> include_roots);
  ~SchemaLoader();

  SchemaLoader(const SchemaLoader&) = delete;
  SchemaLoader& operator=(const SchemaLoader&) = delete;

  // Loads every file (paths either relative to a root, or on disk under a
  // root). Appends diagnostics; returns false on any error.
  bool Load(const std::vector<std::string>& proto_files,
            std::vector<Diagnostic>* diags);

  const google::protobuf::DescriptorPool* pool() const { return pool_.get(); }
  google::protobuf::MessageFactory* factory() { return factory_.get(); }

  // Looks up a message by full name; nullptr if absent.
  const google::protobuf::Descriptor* FindMessage(
      const std::string& name) const;

  // Returns the source location of a field declaration ("schema.proto:L:C"),
  // or an invalid location if unknown.
  SourceLoc FieldLocation(const google::protobuf::FieldDescriptor* field) const;

 private:
  class ErrorCollector;
  std::string DisplayName(const std::string& virtual_name) const;

  std::vector<std::string> roots_;
  google::protobuf::compiler::DiskSourceTree source_tree_;
  std::unique_ptr<ErrorCollector> errors_;
  std::unique_ptr<google::protobuf::compiler::SourceTreeDescriptorDatabase>
      source_db_;
  std::unique_ptr<google::protobuf::DescriptorPoolDatabase> builtin_db_;
  std::unique_ptr<google::protobuf::MergedDescriptorDatabase> merged_db_;
  std::unique_ptr<google::protobuf::DescriptorPool> pool_;
  std::unique_ptr<google::protobuf::DynamicMessageFactory> factory_;
};

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_SCHEMA_H_
