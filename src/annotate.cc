#include "src/annotate.h"

#include <algorithm>
#include <memory>
#include <vector>

#include "src/merge.h"
#include "src/path.h"

namespace protoblame {

namespace gp = google::protobuf;
using FD = gp::FieldDescriptor;

std::vector<const gp::Message*> SortedMapEntries(const gp::Message& m,
                                                 const FD* field) {
  const gp::Reflection* r = m.GetReflection();
  std::vector<const gp::Message*> entries;
  int n = r->FieldSize(m, field);
  for (int i = 0; i < n; ++i) entries.push_back(&r->GetRepeatedMessage(m, field, i));
  const FD* key = field->message_type()->map_key();
  std::stable_sort(entries.begin(), entries.end(),
                   [key](const gp::Message* a, const gp::Message* b) {
                     const gp::Reflection* ra = a->GetReflection();
                     const gp::Reflection* rb = b->GetReflection();
                     switch (key->cpp_type()) {
                       case FD::CPPTYPE_INT32:
                         return ra->GetInt32(*a, key) < rb->GetInt32(*b, key);
                       case FD::CPPTYPE_INT64:
                         return ra->GetInt64(*a, key) < rb->GetInt64(*b, key);
                       case FD::CPPTYPE_UINT32:
                         return ra->GetUInt32(*a, key) < rb->GetUInt32(*b, key);
                       case FD::CPPTYPE_UINT64:
                         return ra->GetUInt64(*a, key) < rb->GetUInt64(*b, key);
                       case FD::CPPTYPE_BOOL:
                         return ra->GetBool(*a, key) < rb->GetBool(*b, key);
                       case FD::CPPTYPE_STRING:
                         return ra->GetString(*a, key) < rb->GetString(*b, key);
                       default:
                         return false;
                     }
                   });
  return entries;
}

namespace {

class Printer {
 public:
  Printer(const ProvenanceIndex* index, gp::MessageFactory* factory)
      : index_(index), factory_(factory) {}

  void PrintMessage(const gp::Message& m, const std::string& path, int indent) {
    const gp::Reflection* r = m.GetReflection();
    std::vector<const FD*> fields;
    r->ListFields(m, &fields);
    for (const FD* f : fields) {
      std::string name = FieldName(f);
      std::string fpath = PathAppendField(path, f);
      if (f->is_map()) {
        const FD* key_f = f->message_type()->map_key();
        const FD* val_f = f->message_type()->map_value();
        for (const gp::Message* e : SortedMapEntries(m, f)) {
          std::string epath = PathAppendMapKey(fpath, *e);
          Line(indent, name + " {");
          Line(indent + 1, "key: " + FieldValueText(*e, key_f, -1));
          if (val_f->cpp_type() == FD::CPPTYPE_MESSAGE) {
            PrintSub("value",
                     e->GetReflection()->GetMessage(*e, val_f, factory_), epath,
                     indent + 1);
          } else {
            Line(indent + 1,
                 "value: " + FieldValueText(*e, val_f, -1) + Note(epath));
          }
          Line(indent, "}");
        }
        continue;
      }
      if (f->is_repeated()) {
        int n = r->FieldSize(m, f);
        for (int i = 0; i < n; ++i) {
          std::string epath = PathAppendIndex(fpath, i);
          if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
            PrintSub(name, r->GetRepeatedMessage(m, f, i), epath, indent);
          } else {
            Line(indent, name + ": " + FieldValueText(m, f, i) + Note(epath));
          }
        }
        continue;
      }
      if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
        PrintSub(name, r->GetMessage(m, f, factory_), fpath, indent);
      } else {
        Line(indent, name + ": " + FieldValueText(m, f, -1) + Note(fpath));
      }
    }
  }

  std::string out;

 private:
  static std::string FieldName(const FD* f) {
    if (f->is_extension()) return "[" + std::string(f->full_name()) + "]";
    if (f->type() == FD::TYPE_GROUP) return std::string(f->message_type()->name());
    return std::string(f->name());
  }

  void PrintSub(const std::string& name, const gp::Message& m,
                const std::string& path, int indent) {
    if (IsAnyType(m.GetDescriptor())) {
      if (PrintExpandedAny(name, m, path, indent)) return;
      if (index_ != nullptr && index_->Find(PathAppendField(
                                   path, m.GetDescriptor()->FindFieldByNumber(1))) ==
                                   nullptr) {
        PrintRawAny(name, m, path, indent);
        return;
      }
    }
    std::vector<const FD*> fields;
    m.GetReflection()->ListFields(m, &fields);
    if (fields.empty()) {
      Line(indent, name + " {}" + Note(path));
      return;
    }
    Line(indent, name + " {");
    PrintMessage(m, path, indent + 1);
    Line(indent, "}");
  }

  // Prints "name { [type_url] { ... } }" when the Any's contents were
  // tracked in expanded form.
  bool PrintExpandedAny(const std::string& name, const gp::Message& any,
                        const std::string& path, int indent) {
    if (index_ == nullptr) return false;
    const gp::Reflection* r = any.GetReflection();
    const gp::Descriptor* d = any.GetDescriptor();
    std::string type_url = r->GetString(any, d->FindFieldByNumber(1));
    size_t slash = type_url.rfind('/');
    if (slash == std::string::npos) return false;
    const gp::Descriptor* inner_d =
        d->file()->pool()->FindMessageTypeByName(type_url.substr(slash + 1));
    if (inner_d == nullptr) return false;
    std::string inner_path = PathAppendAny(path, type_url);
    if (index_->Subtree(inner_path).empty()) return false;
    std::unique_ptr<gp::Message> inner(factory_->GetPrototype(inner_d)->New());
    if (!inner->ParsePartialFromString(r->GetString(any, d->FindFieldByNumber(2)))) {
      return false;
    }
    // MergeFrom can leave bytes that no tracked write produced (a later
    // layer set type_url with an empty value). Expand only when every leaf
    // is attributed; otherwise print the raw form.
    if (!AllLeavesAttributed(*inner, inner_path)) return false;
    Line(indent, name + " {");
    PrintSub("[" + type_url + "]", *inner, inner_path, indent + 1);
    Line(indent, "}");
    return true;
  }

  bool AllLeavesAttributed(const gp::Message& m, const std::string& path) {
    const gp::Reflection* r = m.GetReflection();
    if (!r->GetUnknownFields(m).empty()) return false;
    std::vector<const FD*> fields;
    r->ListFields(m, &fields);
    if (fields.empty()) return index_->Find(path) != nullptr;
    for (const FD* f : fields) {
      std::string fpath = PathAppendField(path, f);
      if (f->is_map()) {
        const FD* val_f = f->message_type()->map_value();
        for (const gp::Message* e : SortedMapEntries(m, f)) {
          std::string epath = PathAppendMapKey(fpath, *e);
          if (val_f->cpp_type() == FD::CPPTYPE_MESSAGE) {
            if (!AllLeavesAttributed(
                    e->GetReflection()->GetMessage(*e, val_f, factory_), epath)) {
              return false;
            }
          } else if (index_->Find(epath) == nullptr) {
            return false;
          }
        }
      } else if (f->is_repeated()) {
        for (int i = 0; i < r->FieldSize(m, f); ++i) {
          std::string epath = PathAppendIndex(fpath, i);
          if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
            if (!AllLeavesAttributed(r->GetRepeatedMessage(m, f, i), epath)) {
              return false;
            }
          } else if (index_->Find(epath) == nullptr) {
            return false;
          }
        }
      } else if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
        const gp::Message& sub = r->GetMessage(m, f, factory_);
        if (IsAnyType(sub.GetDescriptor())) {
          if (index_->Subtree(fpath).empty()) return false;
        } else if (!AllLeavesAttributed(sub, fpath)) {
          return false;
        }
      } else if (index_->Find(fpath) == nullptr) {
        return false;
      }
    }
    return true;
  }

  // Raw "type_url / value" form, attributed to the latest write anywhere
  // under the Any.
  void PrintRawAny(const std::string& name, const gp::Message& any,
                   const std::string& path, int indent) {
    const Event* latest = nullptr;
    for (const auto& [p, rec] : index_->Subtree(path)) {
      const Event& e = rec->winner();
      if (latest == nullptr || e.layer > latest->layer ||
          (e.layer == latest->layer && latest->loc < e.loc)) {
        latest = &e;
      }
    }
    std::string note =
        latest ? "  # <- " + latest->loc.ToShortString() : std::string();
    std::vector<const FD*> fields;
    any.GetReflection()->ListFields(any, &fields);
    if (fields.empty()) {
      Line(indent, name + " {}" + note);
      return;
    }
    Line(indent, name + " {");
    for (const FD* f : fields) {
      Line(indent + 1, std::string(f->name()) + ": " +
                           FieldValueText(any, f, -1) + note);
    }
    Line(indent, "}");
  }

  std::string Note(const std::string& path) const {
    if (index_ == nullptr) return "";
    const Record* rec = index_->Find(path);
    if (rec == nullptr || rec->history.empty()) return "";
    return "  # <- " + rec->winner().loc.ToShortString();
  }

  void Line(int indent, const std::string& text) {
    out.append(static_cast<size_t>(indent) * 2, ' ');
    out += text;
    out.push_back('\n');
  }

  const ProvenanceIndex* index_;
  gp::MessageFactory* factory_;
};

}  // namespace

std::string PrintConfig(const gp::Message& message, const ProvenanceIndex* index,
                        gp::MessageFactory* factory) {
  Printer p(index, factory);
  p.PrintMessage(message, "", 0);
  return p.out;
}

}  // namespace protoblame
