#include "src/blame.h"

#include <algorithm>

#include "src/path.h"

namespace protoblame {

namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

std::string LayerTag(int layer) { return "layer " + std::to_string(layer + 1); }

// "file:line:col  (layer N)"
std::string Where(const Event& e) {
  return e.loc.ToString() + "  (" + LayerTag(e.layer) + ")";
}

std::string Verb(EventKind k) {
  switch (k) {
    case EventKind::kAppend:
      return "appended at";
    case EventKind::kPresence:
      return "created at ";
    default:
      return "set at     ";
  }
}

// The writes before `last` that it replaced (newest first).
std::vector<const Event*> Overridden(const Record& rec, size_t last) {
  std::vector<const Event*> out;
  for (size_t i = last; i-- > 0;) {
    if (rec.history[i].kind == EventKind::kCleared) continue;
    out.push_back(&rec.history[i]);
  }
  return out;
}

void SortByPath(std::vector<std::pair<std::string, const Record*>>* v) {
  std::stable_sort(v->begin(), v->end(), [](const auto& a, const auto& b) {
    return NaturalPathLess(a.first, b.first);
  });
}

Json HistoryJson(const Record& rec) {
  Json h = Json::Array();
  for (const Event& e : rec.history) h.Push(EventToJson(e));
  return h;
}

void BlameLeaf(const std::string& path, const Record& rec, BlameOutput* out) {
  const Event& w = rec.winner();
  std::string& t = out->text;
  t += path + " = " + w.value + "\n";
  std::vector<const Event*> prev = Overridden(rec, rec.history.size() - 1);
  t += "  " + Verb(w.kind) + " " + Where(w);
  if (!prev.empty() && prev.front()->value == w.value) {
    t += "  [redundant: same value as the write it overrides]";
  }
  t += "\n";
  if (prev.empty()) {
    t += "  overrides nothing (first write)\n";
  } else {
    t += "  overrides:\n";
    for (const Event* e : prev) {
      t += "    " + e->value + "  " + Where(*e) + "\n";
    }
  }
  out->json.Set("status", "set");
  out->json.Set("value", w.value);
  out->json.Set("winner", EventToJson(w));
  out->json.Set("history", HistoryJson(rec));
}

void BlameCleared(const std::string& path, const Record& rec,
                  BlameOutput* out) {
  const Event& c = rec.winner();
  std::string& t = out->text;
  t += path + " is not in the merged config (cleared)\n";
  t += "  cleared at " + Where(c) + ": " + c.reason + "\n";
  std::vector<const Event*> prev = Overridden(rec, rec.history.size() - 1);
  if (!prev.empty()) {
    t += "  previous writes:\n";
    for (const Event* e : prev) {
      t += "    " + e->value + "  " + Where(*e) + "\n";
    }
  }
  out->json.Set("status", "cleared");
  out->json.Set("cleared_by", EventToJson(c));
  out->json.Set("history", HistoryJson(rec));
}

std::string SummaryLine(const std::string& path, const Record& rec) {
  const Event& w = rec.winner();
  size_t n = Overridden(rec, rec.history.size() - 1).size();
  std::string s = "  " + path + " = " + w.value + "  " + Where(w);
  if (n > 0) s += ", overrides " + std::to_string(n);
  return s + "\n";
}

Json LeafJson(const std::string& path, const Record& rec) {
  Json j = Json::Object();
  j.Set("path", path);
  j.Set("value", rec.winner().value);
  j.Set("winner", EventToJson(rec.winner()));
  j.Set("overrides",
        static_cast<int>(Overridden(rec, rec.history.size() - 1).size()));
  return j;
}

}  // namespace

bool NaturalPathLess(const std::string& a, const std::string& b) {
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (IsDigit(a[i]) && IsDigit(b[j]) && i > 0 && j > 0 && a[i - 1] == '[' &&
        b[j - 1] == '[') {
      size_t ie = i, je = j;
      while (ie < a.size() && IsDigit(a[ie])) ++ie;
      while (je < b.size() && IsDigit(b[je])) ++je;
      if (ie - i != je - j) return ie - i < je - j;
      int c = a.compare(i, ie - i, b, j, je - j);
      if (c != 0) return c < 0;
      i = ie;
      j = je;
      continue;
    }
    if (a[i] != b[j]) return a[i] < b[j];
    ++i;
    ++j;
  }
  return a.size() - i < b.size() - j;
}

Json EventToJson(const Event& e) {
  Json j = Json::Object();
  j.Set("layer", e.layer + 1);
  j.Set("file", e.loc.file.str());
  j.Set("line", e.loc.line);
  j.Set("col", e.loc.col);
  j.Set("kind", EventKindName(e.kind));
  if (e.kind == EventKind::kCleared) {
    j.Set("reason", e.reason);
  } else {
    j.Set("value", e.value);
  }
  return j;
}

BlameOutput Blame(const Resolution& res, const std::string& path) {
  BlameOutput out;
  out.json = Json::Object();
  out.json.Set("path", path);
  std::string err = CheckPathAgainstSchema(path, res.type());
  if (!err.empty()) {
    out.status = BlameStatus::kBadPath;
    out.text = "error: " + err + "\n";
    out.json.Set("status", "error");
    out.json.Set("error", err);
    return out;
  }
  const ProvenanceIndex& idx = res.index();
  if (const Record* rec = idx.Find(path)) {
    BlameLeaf(path, *rec, &out);
    return out;
  }
  auto live = idx.Subtree(path);
  auto cleared = idx.ClearedSubtree(path);
  if (live.empty() && cleared.size() == 1 && cleared[0].first == path) {
    BlameCleared(path, *cleared[0].second, &out);
    return out;
  }
  if (live.empty() && cleared.empty()) {
    out.status = BlameStatus::kNotSet;
    out.text = path + " is not set by any layer\n";
    out.json.Set("status", "unset");
    return out;
  }
  SortByPath(&live);
  SortByPath(&cleared);
  out.text = path + ": " + std::to_string(live.size()) + " field" +
             (live.size() == 1 ? "" : "s") + " set\n";
  Json leaves = Json::Array();
  for (const auto& [p, rec] : live) {
    out.text += SummaryLine(p, *rec);
    leaves.Push(LeafJson(p, *rec));
  }
  Json cleared_json = Json::Array();
  if (!cleared.empty()) {
    out.text += "cleared:\n";
    for (const auto& [p, rec] : cleared) {
      const Event& c = rec->winner();
      out.text += "  " + p + "  " + Where(c) + ": " + c.reason + "\n";
      Json j = Json::Object();
      j.Set("path", p);
      j.Set("cleared_by", EventToJson(c));
      cleared_json.Push(std::move(j));
    }
  }
  out.json.Set("status", "subtree");
  out.json.Set("fields", std::move(leaves));
  out.json.Set("cleared", std::move(cleared_json));
  return out;
}

BlameOutput ListFields(const Resolution& res) {
  BlameOutput out;
  std::vector<std::pair<std::string, const Record*>> all;
  for (const auto& [p, rec] : res.index().live()) all.emplace_back(p, &rec);
  SortByPath(&all);
  Json arr = Json::Array();
  for (const auto& [p, rec] : all) {
    out.text += p + " = " + rec->winner().value + "  " +
                rec->winner().loc.ToString() + "\n";
    arr.Push(LeafJson(p, *rec));
  }
  out.json = Json::Object();
  out.json.Set("fields", std::move(arr));
  return out;
}

}  // namespace protoblame
