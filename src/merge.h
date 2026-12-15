// Provenance-tracking merge: a reflection walk equivalent to
// Message::MergeFrom that also records where every value came from.
#ifndef PROTOBLAME_SRC_MERGE_H_
#define PROTOBLAME_SRC_MERGE_H_

#include <string>

#include "google/protobuf/message.h"
#include "google/protobuf/text_format.h"
#include "src/layers.h"
#include "src/provenance.h"

namespace protoblame {

class MergeEngine {
 public:
  MergeEngine(google::protobuf::MessageFactory* factory, ProvenanceIndex* index)
      : factory_(factory), index_(index) {}

  // Merges `src` (parsed from `file`, with locations in `tree`) into `dst`,
  // recording writes as layer number `layer`.
  void MergeLayer(int layer, const google::protobuf::Message& src,
                  const google::protobuf::TextFormat::ParseInfoTree* tree,
                  const LayerFile& file, google::protobuf::Message* dst);

 private:
  using Tree = google::protobuf::TextFormat::ParseInfoTree;
  struct Ctx {
    int layer;
    const LayerFile* file;
  };

  void MergeMessage(const Ctx& ctx, const google::protobuf::Message& src,
                    const Tree* tree, google::protobuf::Message* dst,
                    const std::string& path);
  // Merges a message value (singular field, repeated element or map value)
  // that is known to be written, recording presence if it is empty.
  void MergeSubmessage(const Ctx& ctx, const google::protobuf::Message& src,
                       const Tree* tree, google::protobuf::Message* dst,
                       const std::string& path, const SourceLoc& loc,
                       EventKind empty_kind);
  bool MergeExpandedAny(const Ctx& ctx, const google::protobuf::Message& src,
                        const Tree* tree, google::protobuf::Message* dst,
                        const std::string& path, const SourceLoc& loc);
  void MergeMap(const Ctx& ctx, const google::protobuf::Message& src,
                const google::protobuf::FieldDescriptor* field,
                const Tree* tree, google::protobuf::Message* dst,
                const std::string& path);

  google::protobuf::MessageFactory* factory_;
  ProvenanceIndex* index_;
};

// Copies a singular scalar field value from src to dst.
void CopySingularScalar(const google::protobuf::Message& src,
                        google::protobuf::Message* dst,
                        const google::protobuf::FieldDescriptor* field);
// Appends element `index` of repeated scalar field from src to dst.
void AppendRepeatedScalar(const google::protobuf::Message& src, int index,
                          google::protobuf::Message* dst,
                          const google::protobuf::FieldDescriptor* field);
// Text-format value of a field (index -1 for singular fields).
std::string FieldValueText(const google::protobuf::Message& m,
                           const google::protobuf::FieldDescriptor* field,
                           int index);
bool IsAnyType(const google::protobuf::Descriptor* d);

// Removes duplicate map keys in place, keeping the last occurrence of each
// key (wire-format semantics), recursively. DynamicMessage keeps duplicates
// from a single text file in its repeated view, and MergeFrom copies them;
// this gives the canonical form used to compare against MergeFrom.
void DedupeMapKeys(google::protobuf::Message* m);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_MERGE_H_
