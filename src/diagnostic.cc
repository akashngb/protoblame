#include "src/diagnostic.h"

#include <algorithm>
#include <tuple>

namespace protoblame {

std::string SourceLoc::ToString() const {
  if (!valid()) return file;
  return file + ":" + std::to_string(line) + ":" + std::to_string(col);
}

std::string SourceLoc::ToShortString() const {
  if (!valid()) return file;
  return file + ":" + std::to_string(line);
}

bool operator<(const SourceLoc& a, const SourceLoc& b) {
  return std::tie(a.file, a.line, a.col) < std::tie(b.file, b.line, b.col);
}

bool operator==(const SourceLoc& a, const SourceLoc& b) {
  return std::tie(a.file, a.line, a.col) == std::tie(b.file, b.line, b.col);
}

const char* SeverityName(Severity s) {
  switch (s) {
    case Severity::kError:
      return "error";
    case Severity::kWarning:
      return "warning";
    case Severity::kNote:
      return "note";
  }
  return "error";
}

namespace {
void FormatOne(const Diagnostic& d, std::string* out) {
  if (!d.loc.file.empty()) {
    out->append(d.loc.ToString());
    out->append(": ");
  }
  out->append(SeverityName(d.severity));
  out->append(": ");
  out->append(d.message);
  out->append("\n");
}
}  // namespace

std::string FormatDiagnostic(const Diagnostic& d) {
  std::string out;
  FormatOne(d, &out);
  for (const Diagnostic& n : d.notes) FormatOne(n, &out);
  return out;
}

void SortDiagnostics(std::vector<Diagnostic>* diags) {
  std::stable_sort(diags->begin(), diags->end(),
                   [](const Diagnostic& a, const Diagnostic& b) {
                     return std::tie(a.loc.file, a.loc.line, a.loc.col,
                                     a.severity, a.message) <
                            std::tie(b.loc.file, b.loc.line, b.loc.col,
                                     b.severity, b.message);
                   });
}

bool HasErrors(const std::vector<Diagnostic>& diags) {
  for (const Diagnostic& d : diags) {
    if (d.severity == Severity::kError) return true;
  }
  return false;
}

}  // namespace protoblame
