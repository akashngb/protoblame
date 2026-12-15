#include "src/resolve.h"

#include "src/merge.h"

namespace protoblame {

bool Resolution::Resolve(SchemaLoader* schema, const std::string& type,
                         const std::vector<std::string>& layer_files,
                         std::vector<Diagnostic>* diags) {
  bool ok = stack_.Read(layer_files, diags);
  std::string type_name = type;
  if (type_name.empty() && !stack_.order().empty()) {
    type_name = stack_.files()[stack_.order().front()].proto_message;
  }
  if (type_name.empty()) {
    diags->push_back({Severity::kError, {},
                      "no message type: pass --type or add a "
                      "\"# proto-message: pkg.Msg\" header to the first layer",
                      {}});
    return false;
  }
  type_ = schema->FindMessage(type_name);
  if (type_ == nullptr) {
    diags->push_back({Severity::kError, {},
                      "message type \"" + type_name +
                          "\" not found in the loaded schema",
                      {}});
    return false;
  }
  if (!stack_.Parse(type_, schema->factory(), diags)) return false;
  merged_.reset(schema->factory()->GetPrototype(type_)->New());
  MergeEngine engine(schema->factory(), &index_);
  const auto& layers = stack_.layers();
  for (size_t i = 0; i < layers.size(); ++i) {
    engine.MergeLayer(static_cast<int>(i), *layers[i].message,
                      layers[i].tree.get(), stack_.file_of(layers[i]),
                      merged_.get());
  }
  return ok;
}

const std::string& Resolution::layer_path(int layer) const {
  return stack_.file_of(stack_.layers()[layer]).path;
}

}  // namespace protoblame
