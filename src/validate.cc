#include "src/validate.h"

#include <memory>
#include <regex>
#include <string>

#include "absl/strings/str_cat.h"
#include "protoblame/options.pb.h"
#include "src/annotate.h"
#include "src/blame.h"
#include "src/merge.h"
#include "src/path.h"

namespace protoblame {

namespace gp = google::protobuf;
using FD = gp::FieldDescriptor;

namespace {

bool IsNumeric(const FD* f) {
  switch (f->cpp_type()) {
    case FD::CPPTYPE_INT32:
    case FD::CPPTYPE_INT64:
    case FD::CPPTYPE_UINT32:
    case FD::CPPTYPE_UINT64:
    case FD::CPPTYPE_FLOAT:
    case FD::CPPTYPE_DOUBLE:
      return true;
    default:
      return false;
  }
}

double NumericValue(const gp::Message& m, const FD* f, int i) {
  const gp::Reflection* r = m.GetReflection();
  bool rep = f->is_repeated();
  switch (f->cpp_type()) {
    case FD::CPPTYPE_INT32:
      return rep ? r->GetRepeatedInt32(m, f, i) : r->GetInt32(m, f);
    case FD::CPPTYPE_INT64:
      return static_cast<double>(rep ? r->GetRepeatedInt64(m, f, i)
                                     : r->GetInt64(m, f));
    case FD::CPPTYPE_UINT32:
      return rep ? r->GetRepeatedUInt32(m, f, i) : r->GetUInt32(m, f);
    case FD::CPPTYPE_UINT64:
      return static_cast<double>(rep ? r->GetRepeatedUInt64(m, f, i)
                                     : r->GetUInt64(m, f));
    case FD::CPPTYPE_FLOAT:
      return rep ? r->GetRepeatedFloat(m, f, i) : r->GetFloat(m, f);
    case FD::CPPTYPE_DOUBLE:
      return rep ? r->GetRepeatedDouble(m, f, i) : r->GetDouble(m, f);
    default:
      return 0;
  }
}

// The value as written in an `in` list: enum names, raw strings, numbers.
std::string PlainValue(const gp::Message& m, const FD* f, int i) {
  const gp::Reflection* r = m.GetReflection();
  if (f->cpp_type() == FD::CPPTYPE_STRING) {
    return f->is_repeated() ? r->GetRepeatedString(m, f, i)
                            : r->GetString(m, f);
  }
  return FieldValueText(m, f, f->is_repeated() ? i : -1);
}

class Validator {
 public:
  Validator(const Resolution& res, SchemaLoader* schema)
      : res_(res), schema_(schema) {}

  void Run() { Walk(*res_.merged(), ""); }

  std::vector<Diagnostic> diags;

 private:
  // Where a value at `path` was written, or (for something missing) where
  // its parent was last written. Falls back to the top layer.
  SourceLoc Anchor(const std::string& path, const Event** winner) const {
    *winner = nullptr;
    if (const Record* r = res_.index().Find(path)) {
      *winner = &r->winner();
      return r->winner().loc;
    }
    const Event* best = nullptr;
    for (const auto& [p, rec] : res_.index().Subtree(path)) {
      const Event& e = rec->winner();
      if (best == nullptr || e.layer > best->layer ||
          (e.layer == best->layer && best->loc < e.loc)) {
        best = &e;
      }
    }
    if (best != nullptr) return best->loc;
    int top = res_.num_layers() - 1;
    return SourceLoc{top >= 0 ? res_.layer_path(top) : "", 1, 1};
  }

  void Report(const std::string& anchor_path, const FD* f,
              const std::string& message) {
    const Event* winner = nullptr;
    Diagnostic d;
    d.severity = Severity::kError;
    d.loc = Anchor(anchor_path, &winner);
    d.message = message;
    SourceLoc decl = schema_->FieldLocation(f);
    d.notes.push_back({Severity::kNote,
                       decl,
                       "constraint declared on " + std::string(f->full_name()),
                       {}});
    if (winner != nullptr) {
      const Record* r = res_.index().Find(anchor_path);
      // The most recent earlier write, if the bad value overrode one.
      for (size_t i = r->history.size() - 1; i-- > 0;) {
        const Event& e = r->history[i];
        if (e.kind == EventKind::kCleared) continue;
        d.notes.push_back({Severity::kNote,
                           e.loc,
                           "overrides " + e.value + " from layer " +
                               std::to_string(e.layer + 1),
                           {}});
        break;
      }
    }
    diags.push_back(std::move(d));
  }

  void CheckValue(const gp::Message& m, const FD* f, int i,
                  const FieldRules& rules, const std::string& vpath) {
    if (IsNumeric(f) && (rules.has_min() || rules.has_max())) {
      double v = NumericValue(m, f, i);
      std::string text = FieldValueText(m, f, f->is_repeated() ? i : -1);
      if (rules.has_min() && v < rules.min()) {
        Report(vpath, f,
               "'" + vpath + "' is " + text + ", below the minimum " +
                   absl::StrCat(rules.min()));
      }
      if (rules.has_max() && v > rules.max()) {
        Report(vpath, f,
               "'" + vpath + "' is " + text + ", above the maximum " +
                   absl::StrCat(rules.max()));
      }
    }
    if (f->cpp_type() == FD::CPPTYPE_STRING && rules.has_pattern()) {
      std::string v = PlainValue(m, f, i);
      bool match = false;
      try {
        match = std::regex_match(v, std::regex(rules.pattern()));
      } catch (const std::regex_error&) {
        Report(vpath, f,
               "invalid pattern \"" + rules.pattern() + "\" in schema");
        return;
      }
      if (!match) {
        Report(vpath, f,
               "'" + vpath + "' is " +
                   FieldValueText(m, f, f->is_repeated() ? i : -1) +
                   ", which does not match the pattern \"" + rules.pattern() +
                   "\"");
      }
    }
    if (rules.in_size() > 0) {
      std::string v = PlainValue(m, f, i);
      bool found = false;
      std::string allowed;
      for (const std::string& a : rules.in()) {
        if (a == v) found = true;
        if (!allowed.empty()) allowed += ", ";
        allowed += a;
      }
      if (!found) {
        Report(vpath, f,
               "'" + vpath + "' is " +
                   FieldValueText(m, f, f->is_repeated() ? i : -1) +
                   ", not one of: " + allowed);
      }
    }
  }

  void Walk(const gp::Message& m, const std::string& path) {
    const gp::Descriptor* d = m.GetDescriptor();
    const gp::Reflection* r = m.GetReflection();
    for (int k = 0; k < d->field_count(); ++k) {
      const FD* f = d->field(k);
      std::string fpath = PathAppendField(path, f);
      const FieldRules* rules =
          f->options().HasExtension(protoblame::field)
              ? &f->options().GetExtension(protoblame::field)
              : nullptr;
      bool present =
          f->is_repeated() ? r->FieldSize(m, f) > 0 : r->HasField(m, f);
      if (!present && (f->is_required() || (rules && rules->required()))) {
        Report(path, f, "required field '" + fpath + "' is not set");
      }
      if (rules != nullptr && f->is_repeated()) {
        int n = r->FieldSize(m, f);
        if (rules->has_min_items() &&
            n < static_cast<int>(rules->min_items())) {
          Report(present ? fpath : path, f,
                 "'" + fpath + "' has " + std::to_string(n) +
                     " elements, fewer than min_items " +
                     std::to_string(rules->min_items()));
        }
        if (rules->has_max_items() &&
            n > static_cast<int>(rules->max_items())) {
          Report(fpath, f,
                 "'" + fpath + "' has " + std::to_string(n) +
                     " elements, more than max_items " +
                     std::to_string(rules->max_items()));
        }
      }
      if (!present) continue;
      if (f->is_map()) {
        const FD* val_f = f->message_type()->map_value();
        for (const gp::Message* e : SortedMapEntries(m, f)) {
          if (val_f->cpp_type() == FD::CPPTYPE_MESSAGE) {
            WalkSub(e->GetReflection()->GetMessage(*e, val_f),
                    PathAppendMapKey(fpath, *e));
          }
        }
        continue;
      }
      if (f->is_repeated()) {
        for (int i = 0; i < r->FieldSize(m, f); ++i) {
          std::string epath = PathAppendIndex(fpath, i);
          if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
            WalkSub(r->GetRepeatedMessage(m, f, i), epath);
          } else if (rules != nullptr) {
            CheckValue(m, f, i, *rules, epath);
          }
        }
        continue;
      }
      if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
        WalkSub(r->GetMessage(m, f), fpath);
      } else if (rules != nullptr) {
        CheckValue(m, f, -1, *rules, fpath);
      }
    }
  }

  void WalkSub(const gp::Message& m, const std::string& path) {
    if (!IsAnyType(m.GetDescriptor())) {
      Walk(m, path);
      return;
    }
    // Validate the payload of an Any whose type is in the schema.
    const gp::Reflection* r = m.GetReflection();
    const gp::Descriptor* d = m.GetDescriptor();
    std::string url = r->GetString(m, d->FindFieldByNumber(1));
    size_t slash = url.rfind('/');
    if (slash == std::string::npos) return;
    const gp::Descriptor* inner_d =
        schema_->pool()->FindMessageTypeByName(url.substr(slash + 1));
    if (inner_d == nullptr) return;
    std::unique_ptr<gp::Message> inner(
        schema_->factory()->GetPrototype(inner_d)->New());
    if (!inner->ParsePartialFromString(
            r->GetString(m, d->FindFieldByNumber(2)))) {
      return;
    }
    Walk(*inner, PathAppendAny(path, url));
  }

  const Resolution& res_;
  SchemaLoader* schema_;
};

Json LocJson(const SourceLoc& l) {
  Json j = Json::Object();
  j.Set("file", l.file.str());
  j.Set("line", l.line);
  j.Set("col", l.col);
  return j;
}

}  // namespace

ValidateResult Validate(const Resolution& res, SchemaLoader* schema) {
  Validator v(res, schema);
  v.Run();
  ValidateResult result;
  result.diags = std::move(v.diags);
  SortDiagnostics(&result.diags);
  Json arr = Json::Array();
  for (const Diagnostic& d : result.diags) {
    if (d.severity == Severity::kError) ++result.errors;
    Json j = LocJson(d.loc);
    j.Set("severity", SeverityName(d.severity));
    j.Set("message", d.message);
    Json notes = Json::Array();
    for (const Diagnostic& n : d.notes) {
      Json nj = LocJson(n.loc);
      nj.Set("message", n.message);
      notes.Push(std::move(nj));
    }
    j.Set("notes", std::move(notes));
    arr.Push(std::move(j));
  }
  result.json = Json::Object();
  result.json.Set("errors", result.errors);
  result.json.Set("diagnostics", std::move(arr));
  return result;
}

}  // namespace protoblame
