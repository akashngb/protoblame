// Prints a merged config as text format, optionally annotating every leaf
// with "# <- file:line" of the write that produced it.
#ifndef PROTOBLAME_SRC_ANNOTATE_H_
#define PROTOBLAME_SRC_ANNOTATE_H_

#include <string>

#include "google/protobuf/message.h"
#include "src/provenance.h"

namespace protoblame {

// Output is valid text format: re-parsing it yields `message`. Fields are in
// field-number order and map entries are sorted by key, so the output is
// deterministic. `factory` is used to unpack expanded Any values.
std::string PrintConfig(const google::protobuf::Message& message,
                        const ProvenanceIndex* index,
                        google::protobuf::MessageFactory* factory);

// Returns the entries of map field `field` of `m` sorted by key.
std::vector<const google::protobuf::Message*> SortedMapEntries(
    const google::protobuf::Message& m,
    const google::protobuf::FieldDescriptor* field);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_ANNOTATE_H_
