// Semantic diff of two resolved stacks, with provenance on both sides.
#ifndef PROTOBLAME_SRC_DIFF_H_
#define PROTOBLAME_SRC_DIFF_H_

#include <string>
#include <utility>
#include <vector>

#include "src/diagnostic.h"
#include "src/json.h"
#include "src/resolve.h"

namespace protoblame {

struct DiffOptions {
  // Absolute tolerance for every float/double field (0 = exact). A field's
  // (protoblame.field).float_tolerance takes precedence.
  double float_margin = 0;
  // Extra TreatAsMap rules: repeated message field full name -> key field.
  std::vector<std::pair<std::string, std::string>> treat_as_map;
  // Extra TreatAsSet rules: repeated field full names.
  std::vector<std::string> treat_as_set;
};

struct DiffEntry {
  enum Kind { kAdded, kDeleted, kModified };
  Kind kind = kModified;
  std::string left_path;   // empty for kAdded
  std::string right_path;  // empty for kDeleted
  std::string left_value;
  std::string right_value;
  const Event* left_source = nullptr;
  const Event* right_source = nullptr;
};

struct DiffResult {
  bool ok = true;  // false if options were invalid (see diags)
  std::vector<Diagnostic> diags;
  std::vector<DiffEntry> entries;
  std::string text;
  Json json;
};

// Compares left.merged() with right.merged(), which must share a descriptor.
// Repeated fields marked (protoblame.field).diff_key are matched by key,
// (protoblame.field).diff_as_set ignore order, and floating-point fields
// honour float_tolerance.
DiffResult Diff(const Resolution& left, const Resolution& right,
                const DiffOptions& options);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_DIFF_H_
