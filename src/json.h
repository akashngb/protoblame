// A tiny ordered JSON value with deterministic serialisation.
#ifndef PROTOBLAME_SRC_JSON_H_
#define PROTOBLAME_SRC_JSON_H_

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace protoblame {

class Json {
 public:
  enum Type { kNull, kBool, kInt, kDouble, kString, kArray, kObject };

  Json() = default;
  static Json Object() { return Json(kObject); }
  static Json Array() { return Json(kArray); }
  Json(bool b) : type_(kBool), bool_(b) {}                        // NOLINT
  Json(int v) : type_(kInt), int_(v) {}                           // NOLINT
  Json(int64_t v) : type_(kInt), int_(v) {}                       // NOLINT
  Json(size_t v) : type_(kInt), int_(static_cast<int64_t>(v)) {}  // NOLINT
  Json(double v) : type_(kDouble), double_(v) {}                  // NOLINT
  Json(const char* s) : type_(kString), str_(s) {}                // NOLINT
  Json(std::string s) : type_(kString), str_(std::move(s)) {}     // NOLINT

  // Object: appends a key (insertion order is preserved).
  Json& Set(const std::string& key, Json value);
  // Array: appends an element.
  Json& Push(Json value);

  Type type() const { return type_; }
  size_t size() const { return items_.size(); }
  bool is_null() const { return type_ == kNull; }
  bool is_string() const { return type_ == kString; }
  bool is_number() const { return type_ == kInt || type_ == kDouble; }

  bool bool_value() const { return bool_; }
  int64_t int_value() const {
    return type_ == kDouble ? static_cast<int64_t>(double_) : int_;
  }
  double double_value() const {
    return type_ == kInt ? static_cast<double>(int_) : double_;
  }
  const std::string& str() const { return str_; }
  // Array element or object value by position.
  const Json& at(size_t i) const { return items_[i].second; }
  const std::string& key_at(size_t i) const { return items_[i].first; }
  // Object lookup (first matching key), or nullptr.
  const Json* Find(const std::string& key) const;

  // Two-space indented serialisation with a trailing newline at top level.
  std::string Dump() const;
  // Single-line serialisation without a trailing newline.
  std::string DumpCompact() const;

  // Parses one JSON value (RFC 8259) that fills all of `text` but for
  // whitespace. On failure returns false and sets *error.
  static bool Parse(const std::string& text, Json* out, std::string* error);

 private:
  explicit Json(Type t) : type_(t) {}
  // indent < 0 means compact.
  void DumpTo(std::string* out, int indent) const;

  Type type_ = kNull;
  bool bool_ = false;
  int64_t int_ = 0;
  double double_ = 0;
  std::string str_;
  std::vector<std::pair<std::string, Json>> items_;  // keys unused for arrays
};

std::string JsonEscape(const std::string& s);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_JSON_H_
