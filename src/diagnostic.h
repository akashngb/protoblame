// Compiler-style diagnostics with stable ordering.
#ifndef PROTOBLAME_SRC_DIAGNOSTIC_H_
#define PROTOBLAME_SRC_DIAGNOSTIC_H_

#include <string>
#include <vector>

namespace protoblame {

// A position in a source file. Lines and columns are 1-based; line == 0
// means "unknown position".
struct SourceLoc {
  std::string file;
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
