#include "src/diff.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "absl/strings/str_cat.h"
#include "google/protobuf/text_format.h"
#include "google/protobuf/util/field_comparator.h"
#include "google/protobuf/util/message_differencer.h"
#include "protoblame/options.pb.h"
#include "src/blame.h"
#include "src/merge.h"
#include "src/path.h"

namespace protoblame {

namespace gp = google::protobuf;
using gp::util::MessageDifferencer;
using FD = gp::FieldDescriptor;

namespace {

const FieldRules* RulesOf(const FD* f) {
  if (!f->options().HasExtension(protoblame::field)) return nullptr;
  return &f->options().GetExtension(protoblame::field);
}

// Float/double comparison with a per-field absolute tolerance taken from
// (protoblame.field).float_tolerance, else the global margin.
class ToleranceComparator : public gp::util::SimpleFieldComparator {
 public:
  explicit ToleranceComparator(double margin) : margin_(margin) {}

  ComparisonResult Compare(const gp::Message& m1, const gp::Message& m2,
                           const FD* field, int index1, int index2,
                           const gp::util::FieldContext* ctx) override {
    if (field->cpp_type() == FD::CPPTYPE_DOUBLE ||
        field->cpp_type() == FD::CPPTYPE_FLOAT) {
      double tol = margin_;
      if (const FieldRules* r = RulesOf(field)) {
        if (r->has_float_tolerance()) tol = r->float_tolerance();
      }
      if (tol > 0) {
        double a = Get(m1, field, index1);
        double b = Get(m2, field, index2);
        if (std::isnan(a) || std::isnan(b)) {
          return std::isnan(a) && std::isnan(b) ? SAME : DIFFERENT;
        }
        return std::fabs(a - b) <= tol ? SAME : DIFFERENT;
      }
    }
    return SimpleCompare(m1, m2, field, index1, index2, ctx);
  }

 private:
  static double Get(const gp::Message& m, const FD* f, int i) {
    const gp::Reflection* r = m.GetReflection();
    if (f->cpp_type() == FD::CPPTYPE_FLOAT) {
      return f->is_repeated() ? r->GetRepeatedFloat(m, f, i)
                              : r->GetFloat(m, f);
    }
    return f->is_repeated() ? r->GetRepeatedDouble(m, f, i)
                            : r->GetDouble(m, f);
  }
  double margin_;
};

// Builds the canonical path for one side of a reported difference.
std::string SidePath(const std::vector<MessageDifferencer::SpecificField>& fp,
                     bool right) {
  std::string p;
  int any_level = 0;
  for (const auto& sf : fp) {
    if (sf.field == nullptr) {
      p += (p.empty() ? "" : ".") + std::string("<unknown ") +
           std::to_string(sf.unknown_field_number) + ">";
      continue;
    }
    if (sf.unpacked_any > any_level) {
      const gp::Message* m = right ? sf.message2 : sf.message1;
      if (m == nullptr) m = right ? sf.message1 : sf.message2;
      p = PathAppendAny(p, "type.googleapis.com/" +
                               std::string(m->GetDescriptor()->full_name()));
      any_level = sf.unpacked_any;
    }
    const gp::Descriptor* container = sf.field->containing_type();
    if (container->options().map_entry()) continue;  // key/value of an entry
    p = PathAppendField(p, sf.field);
    if (sf.field->is_map()) {
      const gp::Message* e = right ? sf.map_entry2 : sf.map_entry1;
      if (e == nullptr) e = right ? sf.map_entry1 : sf.map_entry2;
      if (e != nullptr) p = PathAppendMapKey(p, *e);
    } else if (sf.field->is_repeated()) {
      int idx = right ? sf.new_index : sf.index;
      if (idx < 0) idx = right ? sf.index : sf.new_index;
      if (idx >= 0) p = PathAppendIndex(p, idx);
    }
  }
  return p;
}

std::string SingleLine(const gp::Message& m) {
  gp::TextFormat::Printer printer;
  printer.SetSingleLineMode(true);
  printer.SetExpandAny(true);
  std::string s;
  printer.PrintToString(m, &s);
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s.empty() ? "{}" : "{ " + s + " }";
}

std::string ValueText(const MessageDifferencer::SpecificField& sf, bool right) {
  const gp::Message* m = right ? sf.message2 : sf.message1;
  if (sf.field == nullptr || m == nullptr) return "";
  const FD* f = sf.field;
  if (f->is_map()) {
    const gp::Message* e = right ? sf.map_entry2 : sf.map_entry1;
    if (e == nullptr) return "";
    const FD* v = f->message_type()->map_value();
    if (v->cpp_type() == FD::CPPTYPE_MESSAGE) {
      return SingleLine(e->GetReflection()->GetMessage(*e, v));
    }
    return FieldValueText(*e, v, -1);
  }
  int idx = -1;
  if (f->is_repeated()) {
    idx = right ? sf.new_index : sf.index;
    if (idx < 0) idx = right ? sf.index : sf.new_index;
    if (idx < 0 || idx >= m->GetReflection()->FieldSize(*m, f)) return "";
  }
  if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
    const gp::Reflection* r = m->GetReflection();
    return SingleLine(idx >= 0 ? r->GetRepeatedMessage(*m, f, idx)
                               : r->GetMessage(*m, f));
  }
  return FieldValueText(*m, f, idx);
}

class Collector : public MessageDifferencer::Reporter {
 public:
  void ReportAdded(
      const gp::Message&, const gp::Message&,
      const std::vector<MessageDifferencer::SpecificField>& fp) override {
    DiffEntry e;
    e.kind = DiffEntry::kAdded;
    e.right_path = SidePath(fp, true);
    e.right_value = ValueText(fp.back(), true);
    entries.push_back(std::move(e));
  }
  void ReportDeleted(
      const gp::Message&, const gp::Message&,
      const std::vector<MessageDifferencer::SpecificField>& fp) override {
    DiffEntry e;
    e.kind = DiffEntry::kDeleted;
    e.left_path = SidePath(fp, false);
    e.left_value = ValueText(fp.back(), false);
    entries.push_back(std::move(e));
  }
  void ReportModified(
      const gp::Message&, const gp::Message&,
      const std::vector<MessageDifferencer::SpecificField>& fp) override {
    // Ancestors of a changed leaf are reported as modified too; the leaf
    // entries already describe the change (StreamReporter does the same).
    const FD* last = fp.back().field;
    if (last != nullptr && last->cpp_type() == FD::CPPTYPE_MESSAGE) return;
    DiffEntry e;
    e.kind = DiffEntry::kModified;
    e.left_path = SidePath(fp, false);
    e.right_path = SidePath(fp, true);
    e.left_value = ValueText(fp.back(), false);
    e.right_value = ValueText(fp.back(), true);
    entries.push_back(std::move(e));
  }
  std::vector<DiffEntry> entries;
};

// The write responsible for `path`: the leaf record, or the latest write
// anywhere beneath it.
const Event* SourceOf(const Resolution& res, const std::string& path) {
  if (path.empty()) return nullptr;
  if (const Record* r = res.index().Find(path)) return &r->winner();
  const Event* best = nullptr;
  for (const auto& [p, rec] : res.index().Subtree(path)) {
    const Event& e = rec->winner();
    if (best == nullptr || e.layer > best->layer ||
        (e.layer == best->layer && best->loc < e.loc)) {
      best = &e;
    }
  }
  return best;
}

void CollectRepeatedFields(const gp::Descriptor* d,
                           std::set<const gp::Descriptor*>* seen,
                           std::vector<const FD*>* out) {
  if (!seen->insert(d).second) return;
  for (int i = 0; i < d->field_count(); ++i) {
    const FD* f = d->field(i);
    if (f->is_repeated() && !f->is_map()) out->push_back(f);
    if (f->message_type() != nullptr) {
      CollectRepeatedFields(f->message_type(), seen, out);
    }
  }
}

std::string SourceText(const Event* e) {
  if (e == nullptr) return "(no source)";
  return e->loc.ToString() + " (layer " + std::to_string(e->layer + 1) + ")";
}

}  // namespace

DiffResult Diff(const Resolution& left, const Resolution& right,
                const DiffOptions& options) {
  DiffResult result;
  MessageDifferencer differ;
  ToleranceComparator comparator(options.float_margin);
  differ.set_field_comparator(&comparator);
  const gp::DescriptorPool* pool = left.type()->file()->pool();

  // Schema hints first, then command-line rules, which override them.
  // MessageDifferencer CHECK-fails if a field gets two rules, so each
  // field's final rule is applied once.
  struct Rule {
    const FD* key = nullptr;  // TreatAsMap when set, else TreatAsSet
  };
  std::map<const FD*, Rule> rules;
  auto field_order = [](const FD* a, const FD* b) {
    return a->full_name() < b->full_name();
  };
  std::set<const gp::Descriptor*> seen;
  std::vector<const FD*> repeated;
  CollectRepeatedFields(left.type(), &seen, &repeated);
  for (const FD* f : repeated) {
    const FieldRules* r = RulesOf(f);
    if (r == nullptr) continue;
    if (r->has_diff_key()) {
      const FD* key = f->message_type()
                          ? f->message_type()->FindFieldByName(r->diff_key())
                          : nullptr;
      if (key == nullptr) {
        result.diags.push_back({Severity::kError,
                                {},
                                "diff_key \"" + r->diff_key() + "\" of " +
                                    std::string(f->full_name()) +
                                    " is not a field of its element type",
                                {}});
        result.ok = false;
        continue;
      }
      rules[f] = Rule{key};
    } else if (r->diff_as_set()) {
      rules[f] = Rule{nullptr};
    }
  }
  for (const auto& [field_name, key_name] : options.treat_as_map) {
    const FD* f = pool->FindFieldByName(field_name);
    const FD* key = (f && f->message_type())
                        ? f->message_type()->FindFieldByName(key_name)
                        : nullptr;
    if (f == nullptr || !f->is_repeated() || f->is_map() || key == nullptr) {
      result.diags.push_back(
          {Severity::kError,
           {},
           absl::StrCat("--treat_as_map ", field_name, "=", key_name,
                        ": need a repeated message field "
                        "and a field of its element type"),
           {}});
      result.ok = false;
      continue;
    }
    rules[f] = Rule{key};
  }
  for (const std::string& field_name : options.treat_as_set) {
    const FD* f = pool->FindFieldByName(field_name);
    if (f == nullptr || !f->is_repeated() || f->is_map()) {
      result.diags.push_back(
          {Severity::kError,
           {},
           "--treat_as_set " + field_name + ": not a repeated (non-map) field",
           {}});
      result.ok = false;
      continue;
    }
    rules[f] = Rule{nullptr};
  }
  std::vector<const FD*> ordered;
  ordered.reserve(rules.size());
  for (const auto& kv : rules) ordered.push_back(kv.first);
  std::sort(ordered.begin(), ordered.end(), field_order);
  for (const FD* f : ordered) {
    if (rules[f].key != nullptr) {
      differ.TreatAsMap(f, rules[f].key);
    } else {
      differ.TreatAsSet(f);
    }
  }
  if (!result.ok) return result;

  Collector collector;
  differ.ReportDifferencesTo(&collector);
  differ.Compare(*left.merged(), *right.merged());
  differ.ReportDifferencesTo(nullptr);
  result.entries = std::move(collector.entries);

  int added = 0, deleted = 0, modified = 0;
  Json arr = Json::Array();
  for (DiffEntry& e : result.entries) {
    e.left_source = SourceOf(left, e.left_path);
    e.right_source = SourceOf(right, e.right_path);
    Json j = Json::Object();
    switch (e.kind) {
      case DiffEntry::kModified: {
        ++modified;
        std::string path = e.left_path == e.right_path
                               ? e.left_path
                               : e.left_path + " -> " + e.right_path;
        result.text +=
            "~ " + path + ": " + e.left_value + " -> " + e.right_value + "\n";
        result.text += "    left:  " + SourceText(e.left_source) + "\n";
        result.text += "    right: " + SourceText(e.right_source) + "\n";
        j.Set("kind", "modified");
        break;
      }
      case DiffEntry::kAdded:
        ++added;
        result.text += "+ " + e.right_path + ": " + e.right_value + "\n";
        result.text += "    right: " + SourceText(e.right_source) + "\n";
        j.Set("kind", "added");
        break;
      case DiffEntry::kDeleted:
        ++deleted;
        result.text += "- " + e.left_path + ": " + e.left_value + "\n";
        result.text += "    left:  " + SourceText(e.left_source) + "\n";
        j.Set("kind", "deleted");
        break;
    }
    if (e.kind != DiffEntry::kAdded) {
      Json side = Json::Object();
      side.Set("path", e.left_path);
      side.Set("value", e.left_value);
      side.Set("source", e.left_source ? EventToJson(*e.left_source) : Json());
      j.Set("left", std::move(side));
    }
    if (e.kind != DiffEntry::kDeleted) {
      Json side = Json::Object();
      side.Set("path", e.right_path);
      side.Set("value", e.right_value);
      side.Set("source",
               e.right_source ? EventToJson(*e.right_source) : Json());
      j.Set("right", std::move(side));
    }
    arr.Push(std::move(j));
  }
  size_t n = result.entries.size();
  result.text += std::to_string(n) + (n == 1 ? " difference" : " differences") +
                 " (" + std::to_string(modified) + " modified, " +
                 std::to_string(added) + " added, " + std::to_string(deleted) +
                 " deleted)\n";
  result.json = Json::Object();
  Json summary = Json::Object();
  summary.Set("modified", modified);
  summary.Set("added", added);
  summary.Set("deleted", deleted);
  result.json.Set("summary", std::move(summary));
  result.json.Set("differences", std::move(arr));
  return result;
}

}  // namespace protoblame
