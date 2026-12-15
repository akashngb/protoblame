#include "src/provenance.h"

#include <utility>

#include "src/path.h"

namespace protoblame {

const char* EventKindName(EventKind k) {
  switch (k) {
    case EventKind::kSet:
      return "set";
    case EventKind::kAppend:
      return "append";
    case EventKind::kPresence:
      return "presence";
    case EventKind::kCleared:
      return "cleared";
  }
  return "set";
}

void ProvenanceIndex::Write(const std::string& path, Event&& e) {
  live_[path].history.push_back(std::move(e));
}

std::map<std::string, Record> ProvenanceIndex::TakeSubtree(
    const std::string& prefix) {
  std::map<std::string, Record> out;
  auto it = live_.lower_bound(prefix);
  while (it != live_.end() &&
         it->first.compare(0, prefix.size(), prefix) == 0) {
    if (PathHasPrefix(it->first, prefix)) {
      out.insert(std::move(*it));
      it = live_.erase(it);
    } else {
      ++it;
    }
  }
  return out;
}

void ProvenanceIndex::Reconcile(std::map<std::string, Record> taken,
                                const Event& clear) {
  for (auto& [path, rec] : taken) {
    auto it = live_.find(path);
    if (it != live_.end()) {
      std::vector<Event> merged = std::move(rec.history);
      for (Event& e : it->second.history) merged.push_back(std::move(e));
      it->second.history = std::move(merged);
    } else {
      rec.history.push_back(clear);
      cleared_.emplace(path, std::move(rec));
    }
  }
}

void ProvenanceIndex::ClearSubtree(const std::string& prefix,
                                   const Event& clear) {
  std::map<std::string, Record> taken = TakeSubtree(prefix);
  for (auto& [path, rec] : taken) {
    rec.history.push_back(clear);
    cleared_.emplace(path, std::move(rec));
  }
}

const Record* ProvenanceIndex::Find(const std::string& path) const {
  auto it = live_.find(path);
  return it == live_.end() ? nullptr : &it->second;
}

std::vector<std::pair<std::string, const Record*>> ProvenanceIndex::Subtree(
    const std::string& prefix) const {
  std::vector<std::pair<std::string, const Record*>> out;
  for (auto it = live_.lower_bound(prefix);
       it != live_.end() && it->first.compare(0, prefix.size(), prefix) == 0;
       ++it) {
    if (PathHasPrefix(it->first, prefix))
      out.emplace_back(it->first, &it->second);
  }
  return out;
}

std::vector<std::pair<std::string, const Record*>>
ProvenanceIndex::ClearedSubtree(const std::string& prefix) const {
  std::vector<std::pair<std::string, const Record*>> out;
  for (auto it = cleared_.lower_bound(prefix);
       it != cleared_.end() && it->first.compare(0, prefix.size(), prefix) == 0;
       ++it) {
    if (PathHasPrefix(it->first, prefix))
      out.emplace_back(it->first, &it->second);
  }
  return out;
}

}  // namespace protoblame
