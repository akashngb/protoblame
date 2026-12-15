#include "src/analyze.h"

#include <algorithm>
#include <tuple>

#include "src/blame.h"

namespace protoblame {

namespace {

void Visit(const std::string& path, const Record& rec, bool live, Analysis* a) {
  const auto& h = rec.history;
  for (size_t k = 0; k < h.size(); ++k) {
    const Event& e = h[k];
    if (e.kind == EventKind::kCleared) continue;
    LayerStats& s = a->layers[e.layer];
    ++s.writes;
    bool last = k + 1 == h.size();
    if (last) {
      if (live) ++s.surviving;
    } else if (h[k + 1].kind == EventKind::kCleared) {
      ++s.cleared;
    } else {
      ++s.overridden;
    }
    bool is_override = k > 0 && h[k - 1].kind != EventKind::kCleared;
    if (!is_override) continue;
    const Event& prev = h[k - 1];
    if (prev.layer != e.layer) ++a->override_edges[{e.layer, prev.layer}];
    if (prev.value == e.value) {
      a->redundant.push_back({path, &e, &prev, nullptr});
    }
    if (!last && h[k + 1].kind != EventKind::kCleared) {
      a->shadowed.push_back({path, &e, &prev, &h[k + 1]});
    }
  }
}

std::string LayerName(const Resolution& res, int layer) {
  return "layer " + std::to_string(layer + 1) + " (" + res.layer_path(layer) +
         ")";
}

std::string At(const Event& e) {
  return "layer " + std::to_string(e.layer + 1) + ", " + e.loc.ToString();
}

Json FindingJson(const OverrideFinding& f) {
  Json j = Json::Object();
  j.Set("path", f.path);
  j.Set("write", EventToJson(*f.write));
  j.Set("overrides", EventToJson(*f.previous));
  if (f.next != nullptr) j.Set("overridden_by", EventToJson(*f.next));
  return j;
}

std::string DotEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') out.push_back('\\');
    out.push_back(c);
  }
  return out;
}

bool FindingLess(const OverrideFinding& a, const OverrideFinding& b) {
  return std::tie(a.write->loc.file, a.write->loc.line, a.write->loc.col,
                  a.path) < std::tie(b.write->loc.file, b.write->loc.line,
                                     b.write->loc.col, b.path);
}

}  // namespace

Analysis Analyze(const Resolution& res) {
  Analysis a;
  a.layers.resize(static_cast<size_t>(res.num_layers()));
  for (const auto& [path, rec] : res.index().live()) Visit(path, rec, true, &a);
  for (const auto& [path, rec] : res.index().cleared()) {
    Visit(path, rec, false, &a);
  }
  std::stable_sort(a.shadowed.begin(), a.shadowed.end(), FindingLess);
  std::stable_sort(a.redundant.begin(), a.redundant.end(), FindingLess);
  for (const LayerStats& s : a.layers) {
    a.dead_layers += s.dead();
    a.empty_layers += s.empty();
  }
  return a;
}

std::vector<Diagnostic> LintDiagnostics(const Resolution& res,
                                        const Analysis& a) {
  std::vector<Diagnostic> out;
  for (size_t i = 0; i < a.layers.size(); ++i) {
    const LayerStats& s = a.layers[i];
    if (!s.dead()) continue;
    Diagnostic d;
    d.severity = Severity::kWarning;
    d.loc = {res.layer_path(static_cast<int>(i)), 1, 1};
    std::string what =
        s.writes == 1
            ? "its only write does not reach"
            : "none of its " + std::to_string(s.writes) + " writes reach";
    d.message = LayerName(res, static_cast<int>(i)) + " is dead: " + what +
                " the merged config (" + std::to_string(s.overridden) +
                " overridden, " + std::to_string(s.cleared) + " cleared)";
    out.push_back(std::move(d));
  }
  for (const OverrideFinding& f : a.shadowed) {
    Diagnostic d;
    d.severity = Severity::kWarning;
    d.loc = f.write->loc;
    d.message = "shadowed override: '" + f.path + "' = " + f.write->value +
                " is itself overridden by " + f.next->value + " (" +
                At(*f.next) + ")";
    d.notes.push_back(
        {Severity::kNote,
         f.previous->loc,
         "the value it overrides, " + f.previous->value + ", is set here",
         {}});
    out.push_back(std::move(d));
  }
  for (const OverrideFinding& f : a.redundant) {
    Diagnostic d;
    d.severity = Severity::kWarning;
    d.loc = f.write->loc;
    d.message = "redundant override: '" + f.path + "' is already " +
                f.write->value + " (" + At(*f.previous) + ")";
    out.push_back(std::move(d));
  }
  const LayerStack& stack = res.stack();
  for (const auto& cycle : stack.cycles()) {
    std::string chain;
    for (size_t i = 0; i < cycle.size(); ++i) {
      if (i) chain += " -> ";
      chain += stack.files()[cycle[i]].path;
    }
    SourceLoc loc{stack.files()[cycle[cycle.size() - 2]].path, 0, 0};
    for (const IncludeDirective& inc :
         stack.files()[cycle[cycle.size() - 2]].includes) {
      if (inc.cycle) loc = inc.loc;
    }
    out.push_back({Severity::kError, loc, "include cycle: " + chain, {}});
  }
  SortDiagnostics(&out);
  return out;
}

std::string LintSummary(const Resolution& res, const Analysis& a) {
  auto plural = [](size_t n, const std::string& word) {
    return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
  };
  return plural(static_cast<size_t>(res.num_layers()), "layer") + ", " +
         std::to_string(a.dead_layers) + " dead, " +
         plural(a.shadowed.size(), "shadowed override") + ", " +
         plural(a.redundant.size(), "redundant override") + ", " +
         plural(res.stack().cycles().size(), "include cycle") + "\n";
}

Json LintJson(const Resolution& res, const Analysis& a) {
  Json layers = Json::Array();
  for (size_t i = 0; i < a.layers.size(); ++i) {
    const LayerStats& s = a.layers[i];
    Json j = Json::Object();
    j.Set("layer", static_cast<int>(i) + 1);
    j.Set("file", res.layer_path(static_cast<int>(i)));
    j.Set("writes", s.writes);
    j.Set("surviving", s.surviving);
    j.Set("overridden", s.overridden);
    j.Set("cleared", s.cleared);
    j.Set("dead", s.dead());
    j.Set("empty", s.empty());
    layers.Push(std::move(j));
  }
  Json shadowed = Json::Array();
  for (const auto& f : a.shadowed) shadowed.Push(FindingJson(f));
  Json redundant = Json::Array();
  for (const auto& f : a.redundant) redundant.Push(FindingJson(f));
  Json cycles = Json::Array();
  for (const auto& cycle : res.stack().cycles()) {
    Json c = Json::Array();
    for (int f : cycle) c.Push(res.stack().files()[f].path);
    cycles.Push(std::move(c));
  }
  Json summary = Json::Object();
  summary.Set("layers", res.num_layers());
  summary.Set("dead_layers", a.dead_layers);
  summary.Set("empty_layers", a.empty_layers);
  summary.Set("shadowed_overrides", a.shadowed.size());
  summary.Set("redundant_overrides", a.redundant.size());
  summary.Set("include_cycles", res.stack().cycles().size());
  Json out = Json::Object();
  out.Set("summary", std::move(summary));
  out.Set("layers", std::move(layers));
  out.Set("shadowed_overrides", std::move(shadowed));
  out.Set("redundant_overrides", std::move(redundant));
  out.Set("include_cycles", std::move(cycles));
  return out;
}

std::string IncludeGraphDot(const LayerStack& stack) {
  std::string out =
      "digraph includes {\n  rankdir=LR;\n  node [shape=box, "
      "fontname=\"monospace\"];\n";
  std::vector<int> layer_of(stack.files().size(), -1);
  for (size_t i = 0; i < stack.order().size(); ++i) {
    layer_of[stack.order()[i]] = static_cast<int>(i);
  }
  for (size_t i = 0; i < stack.files().size(); ++i) {
    const LayerFile& f = stack.files()[i];
    std::string label = DotEscape(f.path);
    if (layer_of[i] >= 0)
      label += "\\nlayer " + std::to_string(layer_of[i] + 1);
    out += "  f" + std::to_string(i) + " [label=\"" + label + "\"";
    if (!f.loaded) out += ", style=dashed";
    out += "];\n";
  }
  for (size_t i = 0; i < stack.files().size(); ++i) {
    for (const IncludeDirective& inc : stack.files()[i].includes) {
      if (inc.to_file < 0) continue;
      out += "  f" + std::to_string(i) + " -> f" + std::to_string(inc.to_file);
      if (inc.cycle) out += " [color=red, label=\"cycle\"]";
      out += ";\n";
    }
  }
  return out + "}\n";
}

Json IncludeGraphJson(const LayerStack& stack) {
  std::vector<int> layer_of(stack.files().size(), -1);
  for (size_t i = 0; i < stack.order().size(); ++i) {
    layer_of[stack.order()[i]] = static_cast<int>(i);
  }
  Json nodes = Json::Array();
  Json edges = Json::Array();
  for (size_t i = 0; i < stack.files().size(); ++i) {
    const LayerFile& f = stack.files()[i];
    Json n = Json::Object();
    n.Set("id", static_cast<int>(i));
    n.Set("file", f.path);
    n.Set("layer", layer_of[i] >= 0 ? Json(layer_of[i] + 1) : Json());
    n.Set("readable", f.loaded);
    nodes.Push(std::move(n));
    for (const IncludeDirective& inc : f.includes) {
      Json e = Json::Object();
      e.Set("from", static_cast<int>(i));
      e.Set("to", inc.to_file);
      e.Set("line", inc.loc.line);
      e.Set("cycle", inc.cycle);
      edges.Push(std::move(e));
    }
  }
  Json out = Json::Object();
  out.Set("nodes", std::move(nodes));
  out.Set("edges", std::move(edges));
  return out;
}

std::string OverrideGraphDot(const Resolution& res, const Analysis& a) {
  std::string out =
      "digraph overrides {\n  rankdir=LR;\n  node [shape=box, "
      "fontname=\"monospace\"];\n";
  for (size_t i = 0; i < a.layers.size(); ++i) {
    const LayerStats& s = a.layers[i];
    out += "  L" + std::to_string(i + 1) + " [label=\"layer " +
           std::to_string(i + 1) + ": " +
           DotEscape(res.layer_path(static_cast<int>(i))) + "\\n" +
           std::to_string(s.surviving) + "/" + std::to_string(s.writes) +
           " writes survive\"";
    if (s.dead()) out += ", style=filled, fillcolor=lightgray";
    out += "];\n";
  }
  for (const auto& [edge, count] : a.override_edges) {
    out += "  L" + std::to_string(edge.first + 1) + " -> L" +
           std::to_string(edge.second + 1) + " [label=\"overrides " +
           std::to_string(count) + "\"];\n";
  }
  return out + "}\n";
}

Json OverrideGraphJson(const Resolution& res, const Analysis& a) {
  Json nodes = Json::Array();
  for (size_t i = 0; i < a.layers.size(); ++i) {
    Json n = Json::Object();
    n.Set("layer", static_cast<int>(i) + 1);
    n.Set("file", res.layer_path(static_cast<int>(i)));
    n.Set("writes", a.layers[i].writes);
    n.Set("surviving", a.layers[i].surviving);
    n.Set("dead", a.layers[i].dead());
    nodes.Push(std::move(n));
  }
  Json edges = Json::Array();
  for (const auto& [edge, count] : a.override_edges) {
    Json e = Json::Object();
    e.Set("from", edge.first + 1);
    e.Set("to", edge.second + 1);
    e.Set("overrides", count);
    edges.Push(std::move(e));
  }
  Json out = Json::Object();
  out.Set("nodes", std::move(nodes));
  out.Set("edges", std::move(edges));
  return out;
}

}  // namespace protoblame
