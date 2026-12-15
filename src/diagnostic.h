// Compiler-style diagnostics with stable ordering.
#ifndef PROTOBLAME_SRC_DIAGNOSTIC_H_
#define PROTOBLAME_SRC_DIAGNOSTIC_H_

#include <string>
#include <vector>

namespace protoblame {

// An interned file path. Copying is a pointer copy, so the millions of
// SourceLocs recorded during a merge do not each allocate a path string.
class FilePath {
 public:
  FilePath();
  FilePath(const std::string& path);  // NOLINT: implicit by design
  FilePath(const char* path);         // NOLINT: implicit by design

  const std::string& str() const { return *path_; }
  operator const std::string&() const { return *path_; }  // NOLINT
  bool empty() const { return path_->empty(); }

 private:
  const std::string* path_;
};

inline bool operator==(const FilePath& a, const FilePath& b) {
  return &a.str() == &b.str();  // interned: equal strings share storage
}
inline bool operator!=(const FilePath& a, const FilePath& b) {
  return !(a == b);
}
inline bool operator<(const FilePath& a, const FilePath& b) {
  return a.str() < b.str();
}

// A position in a source file. Lines and columns are 1-based; line == 0
// means "unknown position".
struct SourceLoc {
  FilePath file;
  int line = 0;
  int col = 0;

  bool valid() const { return line > 0; }
  // "file:line:col", or "file" when the position is unknown.
  std::string ToString() const;
  // "file:line".
  std::string ToShortString() const;
};

bool operator<(const SourceLoc& a, const SourceLoc& b);
bool operator==(const SourceLoc& a, const SourceLoc& b);

enum class Severity { kError, kWarning, kNote };

struct Diagnostic {
  Severity severity = Severity::kError;
  SourceLoc loc;
  std::string message;
  // Follow-up notes printed after the diagnostic, in order.
  std::vector<Diagnostic> notes;
};

const char* SeverityName(Severity s);

// "file:line:col: error: message" followed by one line per note.
std::string FormatDiagnostic(const Diagnostic& d);

// Sorts by (file, line, col, severity, message). Stable for equal keys.
void SortDiagnostics(std::vector<Diagnostic>* diags);

bool HasErrors(const std::vector<Diagnostic>& diags);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_DIAGNOSTIC_H_
