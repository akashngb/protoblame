// Field-level blame over a resolved stack.
#ifndef PROTOBLAME_SRC_BLAME_H_
#define PROTOBLAME_SRC_BLAME_H_

#include <string>
#include <vector>

#include "src/json.h"
#include "src/provenance.h"
#include "src/resolve.h"

namespace protoblame {

// Exit-code style status of a blame query.
enum class BlameStatus { kFound = 0, kNotSet = 1, kBadPath = 2 };

struct BlameOutput {
  BlameStatus status = BlameStatus::kFound;
  std::string text;  // human-readable report
  Json json;         // machine-readable report
};

// Blames `path`: a leaf shows its winning write and the writes it
// overrode; a message, repeated or map path lists every leaf beneath it;
// a removed value shows what cleared it.
BlameOutput Blame(const Resolution& res, const std::string& path);

// Every leaf of the merged config with its winning write.
BlameOutput ListFields(const Resolution& res);

// Orders paths segment-wise with numeric indices compared as numbers.
bool NaturalPathLess(const std::string& a, const std::string& b);

Json EventToJson(const Event& e);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_BLAME_H_
