#ifndef PROTOBLAME_TESTS_TEST_UTIL_H_
#define PROTOBLAME_TESTS_TEST_UTIL_H_

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "src/schema.h"

namespace protoblame {
namespace testing_util {

// A fresh directory under TEST_TMPDIR for writing layer files.
inline std::string MakeTempDir(const std::string& name) {
  const char* base = std::getenv("TEST_TMPDIR");
  std::filesystem::path dir =
      std::filesystem::path(base ? base : "/tmp") / ("pb_" + name);
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir.generic_string();
}

inline std::string WriteFile(const std::string& dir, const std::string& name,
                             const std::string& content) {
  std::filesystem::path p = std::filesystem::path(dir) / name;
  std::filesystem::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << content;
  return p.generic_string();
}

// Loads testdata/basic/robot.proto (schema with maps, oneof, Any, extension).
inline std::unique_ptr<SchemaLoader> LoadRobotSchema() {
  auto schema = std::make_unique<SchemaLoader>(
      std::vector<std::string>{"testdata/basic"});
  std::vector<Diagnostic> diags;
  bool ok = schema->Load({"robot.proto"}, &diags);
  for (const auto& d : diags) ADD_FAILURE() << FormatDiagnostic(d);
  EXPECT_TRUE(ok);
  return schema;
}

}  // namespace testing_util
}  // namespace protoblame

#endif  // PROTOBLAME_TESTS_TEST_UTIL_H_
