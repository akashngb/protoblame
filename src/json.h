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
  enum Type { kNull, kBool, kInt, kString, kArray, kObject };

  Json() = default;
  static Json Object() { return Json(kObject); }
  static Json Array() { return Json(kArray); }
  Json(bool b) : type_(kBool), bool_(b) {}                        // NOLINT
  Json(int v) : type_(kInt), int_(v) {}                           // NOLINT
  Json(int64_t v) : type_(kInt), int_(v) {}                       // NOLINT
  Json(size_t v) : type_(kInt), int_(static_cast<int64_t>(v)) {}  // NOLINT
  Json(const char* s) : type_(kString), str_(s) {}                // NOLINT
  Json(std::string s) : type_(kString), str_(std::move(s)) {}     // NOLINT

  // Object: appends a key (insertion order is preserved).
  Json& Set(const std::string& key, Json value);
  // Array: appends an element.
  Json& Push(Json value);

  Type type() const { return type_; }
  size_t size() const { return items_.size(); }

  // Two-space indented serialisation with a trailing newline at top level.
  std::string Dump() const;

 private:
  explicit Json(Type t) : type_(t) {}
  void DumpTo(std::string* out, int indent) const;

  Type type_ = kNull;
  bool bool_ = false;
  int64_t int_ = 0;
  std::string str_;
  std::vector<std::pair<std::string, Json>> items_;  // keys unused for arrays
};

std::string JsonEscape(const std::string& s);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_JSON_H_
