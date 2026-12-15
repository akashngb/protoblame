#include "src/path.h"

#include "absl/strings/escaping.h"
#include "google/protobuf/descriptor.pb.h"

namespace protoblame {

namespace gp = google::protobuf;

std::string PathAppendField(const std::string& base,
                            const gp::FieldDescriptor* field) {
  std::string out = base;
  if (!out.empty()) out.push_back('.');
  if (field->is_extension()) {
    out.push_back('(');
    out.append(std::string(field->full_name()));
    out.push_back(')');
  } else {
    out.append(std::string(field->name()));
  }
  return out;
}

std::string PathAppendIndex(const std::string& base, int index) {
  return base + "[" + std::to_string(index) + "]";
}

std::string MapKeyLiteral(const gp::Message& entry) {
  const gp::Descriptor* d = entry.GetDescriptor();
  const gp::FieldDescriptor* key = d->map_key();
  const gp::Reflection* r = entry.GetReflection();
  switch (key->cpp_type()) {
    case gp::FieldDescriptor::CPPTYPE_STRING:
      return "\"" + absl::CEscape(r->GetString(entry, key)) + "\"";
    case gp::FieldDescriptor::CPPTYPE_INT32:
      return std::to_string(r->GetInt32(entry, key));
    case gp::FieldDescriptor::CPPTYPE_INT64:
      return std::to_string(r->GetInt64(entry, key));
    case gp::FieldDescriptor::CPPTYPE_UINT32:
      return std::to_string(r->GetUInt32(entry, key));
    case gp::FieldDescriptor::CPPTYPE_UINT64:
      return std::to_string(r->GetUInt64(entry, key));
    case gp::FieldDescriptor::CPPTYPE_BOOL:
      return r->GetBool(entry, key) ? "true" : "false";
    default:
      return "?";
  }
}

std::string PathAppendMapKey(const std::string& base,
                             const gp::Message& entry) {
  return base + "[" + MapKeyLiteral(entry) + "]";
}

std::string PathAppendAny(const std::string& base,
                          const std::string& type_url) {
  std::string out = base;
  if (!out.empty()) out.push_back('.');
  return out + "[" + type_url + "]";
}

bool PathHasPrefix(const std::string& path, const std::string& prefix) {
  if (prefix.empty()) return true;
  if (path.size() < prefix.size()) return false;
  if (path.compare(0, prefix.size(), prefix) != 0) return false;
  if (path.size() == prefix.size()) return true;
  char c = path[prefix.size()];
  return c == '.' || c == '[';
}

namespace {

bool IsIdentChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}

// Reads a bracketed literal starting at path[*pos] == '['. Handles quoted
// strings containing ']' and escapes.
bool ReadBracket(const std::string& path, size_t* pos, std::string* out,
                 std::string* error) {
  size_t i = *pos + 1;
  std::string text;
  if (i < path.size() && path[i] == '"') {
    text.push_back('"');
    ++i;
    while (i < path.size() && path[i] != '"') {
      if (path[i] == '\\' && i + 1 < path.size()) {
        text.push_back(path[i++]);
      }
      text.push_back(path[i++]);
    }
    if (i >= path.size()) {
      *error = "unterminated string in map key";
      return false;
    }
    text.push_back('"');
    ++i;
  } else {
    while (i < path.size() && path[i] != ']') text.push_back(path[i++]);
  }
  if (i >= path.size() || path[i] != ']') {
    *error = "expected ']'";
    return false;
  }
  if (text.empty()) {
    *error = "empty []";
    return false;
  }
  *out = text;
  *pos = i + 1;
  return true;
}

}  // namespace

bool ParsePath(const std::string& path, std::vector<PathSegment>* segments,
               std::string* error) {
  segments->clear();
  size_t i = 0;
  bool expect_segment = true;
  if (path.empty()) {
    *error = "empty path";
    return false;
  }
  while (i < path.size()) {
    char c = path[i];
    if (expect_segment) {
      PathSegment seg;
      if (c == '(') {
        size_t end = path.find(')', i);
        if (end == std::string::npos || end == i + 1) {
          *error = "bad extension segment at offset " + std::to_string(i);
          return false;
        }
        seg.kind = PathSegment::kExtension;
        seg.text = path.substr(i + 1, end - i - 1);
        i = end + 1;
      } else if (c == '[') {
        std::string text;
        if (!ReadBracket(path, &i, &text, error)) return false;
        if (text.find('/') == std::string::npos) {
          *error =
              "expected a field name, extension or Any type URL at offset " +
              std::to_string(i);
          return false;
        }
        seg.kind = PathSegment::kAny;
        seg.text = text;
      } else if (IsIdentChar(c)) {
        size_t start = i;
        while (i < path.size() && IsIdentChar(path[i])) ++i;
        seg.kind = PathSegment::kField;
        seg.text = path.substr(start, i - start);
      } else {
        *error = std::string("unexpected '") + c + "' at offset " +
                 std::to_string(i);
        return false;
      }
      segments->push_back(seg);
      expect_segment = false;
      continue;
    }
    if (c == '.') {
      ++i;
      expect_segment = true;
      if (i >= path.size()) {
        *error = "path ends with '.'";
        return false;
      }
      continue;
    }
    if (c == '[') {
      std::string text;
      if (!ReadBracket(path, &i, &text, error)) return false;
      PathSegment seg;
      bool all_digits = !text.empty();
      for (char d : text) all_digits = all_digits && (d >= '0' && d <= '9');
      if (text.find('/') != std::string::npos) {
        // Allow "any_field[type.googleapis.com/x]" as a shorthand.
        seg.kind = PathSegment::kAny;
        seg.text = text;
      } else if (all_digits) {
        seg.kind = PathSegment::kIndex;
        seg.text = text;
        seg.index = std::stoi(text);
      } else {
        seg.kind = PathSegment::kKey;
        seg.text = text;
      }
      segments->push_back(seg);
      continue;
    }
    *error =
        std::string("unexpected '") + c + "' at offset " + std::to_string(i);
    return false;
  }
  return true;
}

std::string CheckPathAgainstSchema(const std::string& path,
                                   const gp::Descriptor* root) {
  std::vector<PathSegment> segs;
  std::string error;
  if (!ParsePath(path, &segs, &error)) return "invalid path: " + error;
  const gp::Descriptor* msg = root;
  const gp::FieldDescriptor* last = nullptr;
  for (const PathSegment& seg : segs) {
    switch (seg.kind) {
      case PathSegment::kField:
      case PathSegment::kExtension: {
        if (msg == nullptr) {
          return "'" + seg.text + "' is below a non-message field";
        }
        const gp::FieldDescriptor* f = nullptr;
        if (seg.kind == PathSegment::kField) {
          f = msg->FindFieldByName(seg.text);
        } else {
          f = msg->file()->pool()->FindExtensionByName(seg.text);
          if (f != nullptr && f->containing_type() != msg) f = nullptr;
        }
        if (f == nullptr) {
          return "no field '" + seg.text + "' in message " +
                 std::string(msg->full_name());
        }
        last = f;
        msg = f->message_type();
        if (f->is_map()) msg = nullptr;  // needs a key first
        break;
      }
      case PathSegment::kIndex:
      case PathSegment::kKey:
        if (last == nullptr || !last->is_repeated()) {
          return "'[" + seg.text + "]' applied to a non-repeated field";
        }
        if (last->is_map()) {
          const gp::FieldDescriptor* v = last->message_type()->map_value();
          msg = v->message_type();
        } else if (seg.kind == PathSegment::kKey) {
          return "'[" + seg.text + "]' is not an index of repeated field '" +
                 std::string(last->name()) + "'";
        }
        last = nullptr;
        break;
      case PathSegment::kAny: {
        if (msg == nullptr || msg->full_name() != "google.protobuf.Any") {
          return "'[" + seg.text + "]' applied to a non-Any field";
        }
        size_t slash = seg.text.rfind('/');
        const gp::Descriptor* inner =
            root->file()->pool()->FindMessageTypeByName(
                seg.text.substr(slash + 1));
        if (inner == nullptr) return "unknown Any type '" + seg.text + "'";
        msg = inner;
        last = nullptr;
        break;
      }
    }
  }
  return "";
}

}  // namespace protoblame
