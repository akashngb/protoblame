// Validation of a merged config against constraints declared in the schema
// with (protoblame.field) options, reported as compiler-style diagnostics.
#ifndef PROTOBLAME_SRC_VALIDATE_H_
#define PROTOBLAME_SRC_VALIDATE_H_

#include <vector>

#include "src/diagnostic.h"
#include "src/json.h"
#include "src/resolve.h"
#include "src/schema.h"

namespace protoblame {

struct ValidateResult {
  std::vector<Diagnostic> diags;  // sorted by location
  int errors = 0;
  Json json;
};

// Checks required (both the option and proto2 `required`), min/max,
// pattern, in, min_items/max_items. Each violation is reported at the
// file:line:col of the write that produced the offending value, with notes
// pointing at the constraint's declaration and at the value it overrode.
ValidateResult Validate(const Resolution& res, SchemaLoader* schema);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_VALIDATE_H_
