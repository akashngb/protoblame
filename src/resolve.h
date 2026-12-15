// End-to-end resolution of a layer stack: read, parse, merge, index.
#ifndef PROTOBLAME_SRC_RESOLVE_H_
#define PROTOBLAME_SRC_RESOLVE_H_

#include <memory>
#include <string>
#include <vector>

#include "google/protobuf/message.h"
#include "src/diagnostic.h"
#include "src/layers.h"
#include "src/provenance.h"
#include "src/schema.h"

namespace protoblame {

class Resolution {
 public:
  // Reads the stack rooted at `layer_files`, parses each layer as `type`
  // (or, if empty, the first "# proto-message:" header, root files first), and
  // merges them. Returns false if any error was reported; merged() is still
  // available when every layer parsed (e.g. with only include-cycle errors).
  bool Resolve(SchemaLoader* schema, const std::string& type,
               const std::vector<std::string>& layer_files,
               std::vector<Diagnostic>* diags);

  const google::protobuf::Descriptor* type() const { return type_; }
  const LayerStack& stack() const { return stack_; }
  const google::protobuf::Message* merged() const { return merged_.get(); }
  const ProvenanceIndex& index() const { return index_; }
  int num_layers() const { return static_cast<int>(stack_.layers().size()); }
  // Display path of layer number `layer`.
  const std::string& layer_path(int layer) const;

 private:
  const google::protobuf::Descriptor* type_ = nullptr;
  LayerStack stack_;
  std::unique_ptr<google::protobuf::Message> merged_;
  ProvenanceIndex index_;
};

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_RESOLVE_H_
