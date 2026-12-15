// Layer analyses over the provenance index, and graph exports.
//
// Definitions (for writes to one path, in merge order):
//   override            a write that replaces an earlier value at that path
//   shadowed override   an override that a later write replaces in turn: the
//                       intermediate layer's change never reaches the result
//   redundant override  an override whose value equals the value it replaced
//   dead layer          a layer with writes, none of which survive
//   empty layer         a layer with no writes (e.g. only #include lines)
#ifndef PROTOBLAME_SRC_ANALYZE_H_
#define PROTOBLAME_SRC_ANALYZE_H_

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "src/diagnostic.h"
#include "src/json.h"
#include "src/resolve.h"

namespace protoblame {

struct LayerStats {
  int writes = 0;      // leaf writes made by the layer
  int surviving = 0;   // writes present in the merged config
  int overridden = 0;  // writes replaced by a later write
  int cleared = 0;     // writes removed by a oneof switch / map or Any replace
  bool dead() const { return writes > 0 && surviving == 0; }
  bool empty() const { return writes == 0; }
};

struct OverrideFinding {
  std::string path;
  const Event* write = nullptr;     // the override in question
  const Event* previous = nullptr;  // the value it replaced
  const Event* next = nullptr;      // the write that replaced it (shadowed)
};

struct Analysis {
  std::vector<LayerStats> layers;  // by layer number
  std::vector<OverrideFinding> shadowed;
  std::vector<OverrideFinding> redundant;
  // (overriding layer, overridden layer) -> number of overrides
  std::map<std::pair<int, int>, int> override_edges;
  int dead_layers = 0;
  int empty_layers = 0;
};

Analysis Analyze(const Resolution& res);

// Findings as sorted warnings (dead layers, shadowed and redundant
// overrides) plus include-cycle errors.
std::vector<Diagnostic> LintDiagnostics(const Resolution& res,
                                        const Analysis& a);
Json LintJson(const Resolution& res, const Analysis& a);
std::string LintSummary(const Resolution& res, const Analysis& a);

std::string IncludeGraphDot(const LayerStack& stack);
Json IncludeGraphJson(const LayerStack& stack);
std::string OverrideGraphDot(const Resolution& res, const Analysis& a);
Json OverrideGraphJson(const Resolution& res, const Analysis& a);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_ANALYZE_H_
