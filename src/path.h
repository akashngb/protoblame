// Canonical field paths shared by every protoblame component.
//
//   path     := segment ( '.' segment | index )*
//   segment  := field_name | '(' extension_full_name ')' | '[' any_type_url ']'
//   index    := '[' uint ']' | '[' map_key ']'
//
// Map keys are written as text-format literals: "C-escaped string", integers,
// or true/false. Any type URLs always contain a '/'.
#ifndef PROTOBLAME_SRC_PATH_H_
#define PROTOBLAME_SRC_PATH_H_

#include <string>
#include <vector>

#include "google/protobuf/descriptor.h"
#include "google/protobuf/message.h"

namespace protoblame {

// Appends a field (or extension) segment.
std::string PathAppendField(const std::string& base,
                            const google::protobuf::FieldDescriptor* field);
// Appends a repeated-element index.
std::string PathAppendIndex(const std::string& base, int index);
// Appends the key of a map entry message.
std::string PathAppendMapKey(const std::string& base,
                             const google::protobuf::Message& entry);
// Formats a map key field of `entry` as a path literal.
std::string MapKeyLiteral(const google::protobuf::Message& entry);
// Appends the expanded-Any segment.
std::string PathAppendAny(const std::string& base, const std::string& type_url);

// True if `path` equals `prefix` or lies underneath it.
bool PathHasPrefix(const std::string& path, const std::string& prefix);

struct PathSegment {
  enum Kind { kField, kExtension, kAny, kIndex, kKey };
  Kind kind = kField;
  std::string text;  // field name, extension name, type URL, or key literal
  int index = -1;    // for kIndex
};

// Splits a path into segments. Returns false and sets *error on bad syntax.
bool ParsePath(const std::string& path, std::vector<PathSegment>* segments,
               std::string* error);

// Checks that `path` names fields that exist in `root` (and its nested
// types). Returns an empty string on success, otherwise a message.
std::string CheckPathAgainstSchema(const std::string& path,
                                   const google::protobuf::Descriptor* root);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_PATH_H_
