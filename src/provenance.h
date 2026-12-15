// The provenance index: for every leaf path, the ordered history of writes.
#ifndef PROTOBLAME_SRC_PROVENANCE_H_
#define PROTOBLAME_SRC_PROVENANCE_H_

#include <map>
#include <string>
#include <vector>

#include "src/diagnostic.h"

namespace protoblame {

enum class EventKind {
  kSet,       // singular value written (replaces any previous value)
  kAppend,    // repeated element appended
  kPresence,  // empty message written ("x {}"), makes the field present
  kCleared,   // value removed: oneof switch, map entry or Any replacement
};

const char* EventKindName(EventKind k);

struct Event {
  int layer = -1;     // position in the merge order
  SourceLoc loc;      // where the write (or the clearing write) is
  EventKind kind = EventKind::kSet;
  std::string value;  // text-format value; empty for kCleared
  std::string reason; // for kCleared: why
};

struct Record {
  std::vector<Event> history;  // in merge order

  const Event& winner() const { return history.back(); }
  bool cleared() const {
    return !history.empty() && history.back().kind == EventKind::kCleared;
  }
};

// Ordered map of canonical path -> history. Live records describe fields in
// the merged config; cleared records describe values that were removed.
class ProvenanceIndex {
 public:
  void Write(const std::string& path, Event e);

  // Removes and returns every live record at or under `prefix`.
  std::map<std::string, Record> TakeSubtree(const std::string& prefix);
  // Re-attaches records taken by TakeSubtree after a replacement: histories
  // of paths that were rewritten are prepended; the rest are moved to the
  // cleared set with `clear` appended.
  void Reconcile(std::map<std::string, Record> taken, const Event& clear);
  // Moves every live record at or under `prefix` to the cleared set.
  void ClearSubtree(const std::string& prefix, const Event& clear);

  const Record* Find(const std::string& path) const;
  // Live records at or under `prefix`, in path order.
  std::vector<std::pair<std::string, const Record*>> Subtree(
      const std::string& prefix) const;
  // Cleared records at or under `prefix`, in path order.
  std::vector<std::pair<std::string, const Record*>> ClearedSubtree(
      const std::string& prefix) const;

  const std::map<std::string, Record>& live() const { return live_; }
  const std::multimap<std::string, Record>& cleared() const { return cleared_; }

 private:
  std::map<std::string, Record> live_;
  std::multimap<std::string, Record> cleared_;
};

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_PROVENANCE_H_
