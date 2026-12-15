#include "src/merge.h"

#include <cmath>
#include <memory>
#include <unordered_map>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "google/protobuf/io/strtod.h"
#include "src/path.h"

namespace protoblame {

namespace gp = google::protobuf;
using FD = gp::FieldDescriptor;

bool IsAnyType(const gp::Descriptor* d) {
  return d != nullptr && d->full_name() == "google.protobuf.Any";
}

void CopySingularScalar(const gp::Message& src, gp::Message* dst, const FD* f) {
  const gp::Reflection* s = src.GetReflection();
  const gp::Reflection* d = dst->GetReflection();
  switch (f->cpp_type()) {
    case FD::CPPTYPE_INT32:
      d->SetInt32(dst, f, s->GetInt32(src, f));
      break;
    case FD::CPPTYPE_INT64:
      d->SetInt64(dst, f, s->GetInt64(src, f));
      break;
    case FD::CPPTYPE_UINT32:
      d->SetUInt32(dst, f, s->GetUInt32(src, f));
      break;
    case FD::CPPTYPE_UINT64:
      d->SetUInt64(dst, f, s->GetUInt64(src, f));
      break;
    case FD::CPPTYPE_FLOAT:
      d->SetFloat(dst, f, s->GetFloat(src, f));
      break;
    case FD::CPPTYPE_DOUBLE:
      d->SetDouble(dst, f, s->GetDouble(src, f));
      break;
    case FD::CPPTYPE_BOOL:
      d->SetBool(dst, f, s->GetBool(src, f));
      break;
    case FD::CPPTYPE_ENUM:
      d->SetEnumValue(dst, f, s->GetEnumValue(src, f));
      break;
    case FD::CPPTYPE_STRING:
      d->SetString(dst, f, s->GetString(src, f));
      break;
    case FD::CPPTYPE_MESSAGE:
      break;
  }
}

void AppendRepeatedScalar(const gp::Message& src, int i, gp::Message* dst,
                          const FD* f) {
  const gp::Reflection* s = src.GetReflection();
  const gp::Reflection* d = dst->GetReflection();
  switch (f->cpp_type()) {
    case FD::CPPTYPE_INT32:
      d->AddInt32(dst, f, s->GetRepeatedInt32(src, f, i));
      break;
    case FD::CPPTYPE_INT64:
      d->AddInt64(dst, f, s->GetRepeatedInt64(src, f, i));
      break;
    case FD::CPPTYPE_UINT32:
      d->AddUInt32(dst, f, s->GetRepeatedUInt32(src, f, i));
      break;
    case FD::CPPTYPE_UINT64:
      d->AddUInt64(dst, f, s->GetRepeatedUInt64(src, f, i));
      break;
    case FD::CPPTYPE_FLOAT:
      d->AddFloat(dst, f, s->GetRepeatedFloat(src, f, i));
      break;
    case FD::CPPTYPE_DOUBLE:
      d->AddDouble(dst, f, s->GetRepeatedDouble(src, f, i));
      break;
    case FD::CPPTYPE_BOOL:
      d->AddBool(dst, f, s->GetRepeatedBool(src, f, i));
      break;
    case FD::CPPTYPE_ENUM:
      d->AddEnumValue(dst, f, s->GetRepeatedEnumValue(src, f, i));
      break;
    case FD::CPPTYPE_STRING:
      d->AddString(dst, f, s->GetRepeatedString(src, f, i));
      break;
    case FD::CPPTYPE_MESSAGE:
      break;
  }
}

std::string FieldValueText(const gp::Message& m, const FD* f, int index) {
  // Byte-identical to TextFormat::PrintFieldValueToString for scalars (see
  // FastFieldValuePrinter), without constructing a Printer per value; the
  // equivalence is unit-tested. Messages fall back to TextFormat.
  const gp::Reflection* r = m.GetReflection();
  bool rep = index >= 0;
  switch (f->cpp_type()) {
    case FD::CPPTYPE_INT32:
      return absl::StrCat(rep ? r->GetRepeatedInt32(m, f, index)
                              : r->GetInt32(m, f));
    case FD::CPPTYPE_INT64:
      return absl::StrCat(rep ? r->GetRepeatedInt64(m, f, index)
                              : r->GetInt64(m, f));
    case FD::CPPTYPE_UINT32:
      return absl::StrCat(rep ? r->GetRepeatedUInt32(m, f, index)
                              : r->GetUInt32(m, f));
    case FD::CPPTYPE_UINT64:
      return absl::StrCat(rep ? r->GetRepeatedUInt64(m, f, index)
                              : r->GetUInt64(m, f));
    case FD::CPPTYPE_FLOAT: {
      float v = rep ? r->GetRepeatedFloat(m, f, index) : r->GetFloat(m, f);
      return std::isnan(v) ? "nan" : gp::io::SimpleFtoa(v);
    }
    case FD::CPPTYPE_DOUBLE: {
      double v = rep ? r->GetRepeatedDouble(m, f, index) : r->GetDouble(m, f);
      return std::isnan(v) ? "nan" : gp::io::SimpleDtoa(v);
    }
    case FD::CPPTYPE_BOOL:
      return (rep ? r->GetRepeatedBool(m, f, index) : r->GetBool(m, f))
                 ? "true"
                 : "false";
    case FD::CPPTYPE_ENUM: {
      int v =
          rep ? r->GetRepeatedEnumValue(m, f, index) : r->GetEnumValue(m, f);
      const gp::EnumValueDescriptor* ev = f->enum_type()->FindValueByNumber(v);
      return ev != nullptr ? std::string(ev->name()) : absl::StrCat(v);
    }
    case FD::CPPTYPE_STRING: {
      std::string scratch;
      const std::string& v =
          rep ? r->GetRepeatedStringReference(m, f, index, &scratch)
              : r->GetStringReference(m, f, &scratch);
      return absl::StrCat("\"", absl::CEscape(v), "\"");
    }
    case FD::CPPTYPE_MESSAGE:
      break;
  }
  std::string out;
  gp::TextFormat::PrintFieldValueToString(m, f, index, &out);
  return out;
}

void DedupeMapKeys(gp::Message* m) {
  const gp::Reflection* r = m->GetReflection();
  std::vector<const FD*> fields;
  r->ListFields(*m, &fields);
  for (const FD* f : fields) {
    if (f->cpp_type() != FD::CPPTYPE_MESSAGE) continue;
    if (f->is_map()) {
      int n = r->FieldSize(*m, f);
      std::unordered_map<std::string, int> last;
      for (int i = 0; i < n; ++i) {
        last[MapKeyLiteral(r->GetRepeatedMessage(*m, f, i))] = i;
      }
      std::vector<int> drop;
      for (int i = 0; i < n; ++i) {
        if (last[MapKeyLiteral(r->GetRepeatedMessage(*m, f, i))] != i) {
          drop.push_back(i);
        }
      }
      for (auto it = drop.rbegin(); it != drop.rend(); ++it) {
        int size = r->FieldSize(*m, f);
        if (*it != size - 1) r->SwapElements(m, f, *it, size - 1);
        r->RemoveLast(m, f);
      }
    }
    if (f->is_repeated()) {
      for (int i = 0; i < r->FieldSize(*m, f); ++i) {
        DedupeMapKeys(r->MutableRepeatedMessage(m, f, i));
      }
    } else {
      DedupeMapKeys(r->MutableMessage(m, f));
    }
  }
}

void MergeEngine::MergeLayer(int layer, const gp::Message& src,
                             const Tree* tree, const LayerFile& file,
                             gp::Message* dst) {
  Ctx ctx{layer, &file};
  MergeMessage(ctx, src, tree, dst, "");
}

void MergeEngine::MergeSubmessage(const Ctx& ctx, const gp::Message& src,
                                  const Tree* tree, gp::Message* dst,
                                  const std::string& path, const SourceLoc& loc,
                                  EventKind empty_kind) {
  std::vector<const FD*> fields;
  src.GetReflection()->ListFields(src, &fields);
  if (IsAnyType(src.GetDescriptor()) && !fields.empty()) {
    if (MergeExpandedAny(ctx, src, tree, dst, path, loc)) return;
    // Raw "type_url: ... value: ..." form: the Any's fields are leaves, and
    // any previously expanded contents are replaced.
    RecordMap taken = index_->TakeSubtree(path);
    MergeMessage(ctx, src, tree, dst, path);
    index_->Reconcile(std::move(taken),
                      Event{ctx.layer, loc, EventKind::kCleared, "",
                            "Any '" + path + "' replaced"});
    return;
  }
  if (fields.empty()) {
    index_->Write(path, Event{ctx.layer, loc, empty_kind, "{}", ""});
    return;
  }
  MergeMessage(ctx, src, tree, dst, path);
}

bool MergeEngine::MergeExpandedAny(const Ctx& ctx, const gp::Message& src,
                                   const Tree* tree, gp::Message* dst,
                                   const std::string& path,
                                   const SourceLoc& loc) {
  // The parser records the "[type_url] { ... }" entry under a null field,
  // and the inner fields' locations directly in the Any's tree.
  if (tree == nullptr || tree->GetLocation(nullptr, -1).line < 0) return false;
  const gp::Descriptor* any = src.GetDescriptor();
  const FD* type_url_f = any->FindFieldByNumber(1);
  const FD* value_f = any->FindFieldByNumber(2);
  const gp::Reflection* r = src.GetReflection();
  std::string type_url = r->GetString(src, type_url_f);
  size_t slash = type_url.rfind('/');
  if (slash == std::string::npos) return false;
  const gp::Descriptor* inner_d =
      any->file()->pool()->FindMessageTypeByName(type_url.substr(slash + 1));
  if (inner_d == nullptr) return false;
  std::unique_ptr<gp::Message> inner_src(
      factory_->GetPrototype(inner_d)->New());
  if (!inner_src->ParsePartialFromString(r->GetString(src, value_f))) {
    return false;
  }
  std::unique_ptr<gp::Message> inner_dst(
      factory_->GetPrototype(inner_d)->New());

  // MergeFrom replaces both Any fields, so the old contents are cleared.
  RecordMap taken = index_->TakeSubtree(path);
  // Like MergeFrom, copy only fields present in src: Any is proto3, so an
  // empty `value` (an empty inner message) leaves the old bytes in place.
  if (r->HasField(src, type_url_f)) CopySingularScalar(src, dst, type_url_f);
  if (r->HasField(src, value_f)) CopySingularScalar(src, dst, value_f);

  std::string inner_path = PathAppendAny(path, type_url);
  std::vector<const FD*> fields;
  inner_src->GetReflection()->ListFields(*inner_src, &fields);
  if (fields.empty()) {
    index_->Write(inner_path,
                  Event{ctx.layer, loc, EventKind::kPresence, "{}", ""});
  } else {
    MergeMessage(ctx, *inner_src, tree, inner_dst.get(), inner_path);
  }
  index_->Reconcile(std::move(taken), Event{ctx.layer, loc, EventKind::kCleared,
                                            "", "Any '" + path + "' replaced"});
  return true;
}

void MergeEngine::MergeMap(const Ctx& ctx, const gp::Message& src,
                           const FD* field, const Tree* tree, gp::Message* dst,
                           const std::string& path) {
  const gp::Reflection* sr = src.GetReflection();
  const gp::Reflection* dr = dst->GetReflection();
  const gp::Descriptor* entry_d = field->message_type();
  const FD* key_f = entry_d->map_key();
  const FD* val_f = entry_d->map_value();
  int n = sr->FieldSize(src, field);
  std::vector<SourceLoc> locs = ElementLocations(tree, field, n, *ctx.file);

  std::unordered_map<std::string, int> existing;
  int dn = dr->FieldSize(*dst, field);
  for (int j = 0; j < dn; ++j) {
    existing[MapKeyLiteral(dr->GetRepeatedMessage(*dst, field, j))] = j;
  }

  for (int i = 0; i < n; ++i) {
    const gp::Message& se = sr->GetRepeatedMessage(src, field, i);
    std::string key = MapKeyLiteral(se);
    std::string epath = path;
    epath.append("[").append(key).append("]");
    const Tree* etree = tree ? tree->GetTreeForNested(field, i) : nullptr;
    gp::Message* de;
    bool existed = false;
    auto it = existing.find(key);
    if (it != existing.end()) {
      de = dr->MutableRepeatedMessage(dst, field, it->second);
      existed = true;
    } else {
      de = dr->AddMessage(dst, field, factory_);
      CopySingularScalar(se, de, key_f);
      existing[key] = dr->FieldSize(*dst, field) - 1;
    }
    const gp::Reflection* er = de->GetReflection();
    if (val_f->cpp_type() == FD::CPPTYPE_MESSAGE) {
      // Map assignment replaces the whole value message.
      RecordMap taken;
      if (existed) taken = index_->TakeSubtree(epath);
      er->ClearField(de, val_f);
      const gp::Message& sv =
          se.GetReflection()->GetMessage(se, val_f, factory_);
      const Tree* vtree = etree ? etree->GetTreeForNested(val_f, -1) : nullptr;
      gp::Message* dv = er->MutableMessage(de, val_f, factory_);
      MergeSubmessage(ctx, sv, vtree, dv, epath, locs[i], EventKind::kPresence);
      if (existed) {
        index_->Reconcile(std::move(taken),
                          Event{ctx.layer, locs[i], EventKind::kCleared, "",
                                "map entry " + key + " replaced"});
      }
    } else {
      CopySingularScalar(se, de, val_f);
      SourceLoc loc = locs[i];
      if (etree != nullptr) {
        SourceLoc vloc = FieldLoc(etree, val_f, *ctx.file);
        if (vloc.valid()) loc = vloc;
      }
      index_->Write(epath, Event{ctx.layer, loc, EventKind::kSet,
                                 FieldValueText(se, val_f, -1), ""});
    }
  }
}

void MergeEngine::MergeMessage(const Ctx& ctx, const gp::Message& src,
                               const Tree* tree, gp::Message* dst,
                               const std::string& path) {
  const gp::Reflection* sr = src.GetReflection();
  const gp::Reflection* dr = dst->GetReflection();
  std::vector<const FD*> fields;
  sr->ListFields(src, &fields);
  for (const FD* f : fields) {
    std::string fpath = PathAppendField(path, f);
    if (const gp::OneofDescriptor* oneof = f->real_containing_oneof()) {
      const FD* current = dr->GetOneofFieldDescriptor(*dst, oneof);
      if (current != nullptr && current != f) {
        SourceLoc loc = FieldLoc(tree, f, *ctx.file);
        index_->ClearSubtree(
            PathAppendField(path, current),
            Event{ctx.layer, loc, EventKind::kCleared, "",
                  "oneof '" + std::string(oneof->name()) + "' switched to '" +
                      std::string(f->name()) + "'"});
        dr->ClearField(dst, current);
      }
    }
    if (f->is_map()) {
      MergeMap(ctx, src, f, tree, dst, fpath);
      continue;
    }
    if (f->is_repeated()) {
      int n = sr->FieldSize(src, f);
      int base = dr->FieldSize(*dst, f);
      std::vector<SourceLoc> locs = ElementLocations(tree, f, n, *ctx.file);
      for (int i = 0; i < n; ++i) {
        std::string epath = PathAppendIndex(fpath, base + i);
        if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
          gp::Message* de = dr->AddMessage(dst, f, factory_);
          const Tree* etree = tree ? tree->GetTreeForNested(f, i) : nullptr;
          MergeSubmessage(ctx, sr->GetRepeatedMessage(src, f, i), etree, de,
                          epath, locs[i], EventKind::kAppend);
        } else {
          AppendRepeatedScalar(src, i, dst, f);
          index_->Write(epath, Event{ctx.layer, locs[i], EventKind::kAppend,
                                     FieldValueText(src, f, i), ""});
        }
      }
      continue;
    }
    SourceLoc loc = FieldLoc(tree, f, *ctx.file);
    if (f->cpp_type() == FD::CPPTYPE_MESSAGE) {
      const Tree* stree = tree ? tree->GetTreeForNested(f, -1) : nullptr;
      MergeSubmessage(ctx, sr->GetMessage(src, f, factory_), stree,
                      dr->MutableMessage(dst, f, factory_), fpath, loc,
                      EventKind::kPresence);
      continue;
    }
    CopySingularScalar(src, dst, f);
    index_->Write(fpath, Event{ctx.layer, loc, EventKind::kSet,
                               FieldValueText(src, f, -1), ""});
  }
}

}  // namespace protoblame
