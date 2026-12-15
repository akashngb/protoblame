#include "src/json.h"

#include <cstdio>

namespace protoblame {

Json& Json::Set(const std::string& key, Json value) {
  items_.emplace_back(key, std::move(value));
  return *this;
}

Json& Json::Push(Json value) {
  items_.emplace_back(std::string(), std::move(value));
  return *this;
}

std::string JsonEscape(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  out.push_back('"');
  return out;
}

void Json::DumpTo(std::string* out, int indent) const {
  std::string pad(static_cast<size_t>(indent) * 2, ' ');
  std::string inner(static_cast<size_t>(indent + 1) * 2, ' ');
  switch (type_) {
    case kNull:
      *out += "null";
      return;
    case kBool:
      *out += bool_ ? "true" : "false";
      return;
    case kInt:
      *out += std::to_string(int_);
      return;
    case kString:
      *out += JsonEscape(str_);
      return;
    case kArray:
    case kObject: {
      char open = type_ == kArray ? '[' : '{';
      char close = type_ == kArray ? ']' : '}';
      if (items_.empty()) {
        out->push_back(open);
        out->push_back(close);
        return;
      }
      out->push_back(open);
      out->push_back('\n');
      for (size_t i = 0; i < items_.size(); ++i) {
        *out += inner;
        if (type_ == kObject) {
          *out += JsonEscape(items_[i].first);
          *out += ": ";
        }
        items_[i].second.DumpTo(out, indent + 1);
        if (i + 1 < items_.size()) out->push_back(',');
        out->push_back('\n');
      }
      *out += pad;
      out->push_back(close);
      return;
    }
  }
}

std::string Json::Dump() const {
  std::string out;
  DumpTo(&out, 0);
  out.push_back('\n');
  return out;
}

}  // namespace protoblame
