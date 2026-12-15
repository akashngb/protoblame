// Resolve throughput on a synthetic layered config.
//
// Schema: message Root has 100 Group fields; each Group has 100 scalar
// fields cycling double/int64/string/bool, so a fully set config has 10,000
// leaf fields. Layer 1 sets every field; each later layer sets a seeded,
// distinct 5% subset (500 fields). The headline case is 20 layers.
//
// Benchmarks:
//   BM_Resolve             read + parse (with ParseInfoTree) + merge + index
//   BM_ParseLayers         parse only
//   BM_MergeWithProvenance protoblame's merge over pre-parsed layers
//   BM_MergeFromBaseline   Message::MergeFrom over the same layers
//   BM_Analyze             lint analysis over a resolved stack
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "benchmark/benchmark.h"
#include "src/analyze.h"
#include "src/merge.h"
#include "src/resolve.h"
#include "src/schema.h"

namespace protoblame {
namespace {

constexpr int kGroups = 100;
constexpr int kFieldsPerGroup = 100;
constexpr int kOverlayFields = 500;

std::string Value(int field, uint32_t salt) {
  switch (field % 4) {
    case 0:
      return std::to_string((salt % 1000) / 8.0);
    case 1:
      return std::to_string(static_cast<int64_t>(salt % 100000) - 50000);
    case 2:
      return "\"v" + std::to_string(salt % 997) + "\"";
    default:
      return salt % 2 ? "true" : "false";
  }
}

struct Corpus {
  std::string dir;
  std::vector<std::string> layers;  // file paths, merge order
  std::unique_ptr<SchemaLoader> schema;
};

std::string WriteSchema(const std::string& dir) {
  std::ostringstream p;
  p << "syntax = \"proto2\";\npackage synth;\nmessage Group {\n";
  const char* types[] = {"double", "int64", "string", "bool"};
  for (int f = 0; f < kFieldsPerGroup; ++f) {
    p << "  optional " << types[f % 4] << " f" << f << " = " << f + 1 << ";\n";
  }
  p << "}\nmessage Root {\n";
  for (int g = 0; g < kGroups; ++g) {
    p << "  optional Group g" << g << " = " << g + 1 << ";\n";
  }
  p << "}\n";
  std::ofstream(dir + "/synth.proto") << p.str();
  return "synth.proto";
}

std::string LayerText(int layer, int total_fields) {
  std::mt19937 rng(1000 + layer);
  std::set<int> chosen;
  if (layer == 0) {
    for (int i = 0; i < total_fields; ++i) chosen.insert(i);
  } else {
    std::uniform_int_distribution<int> pick(0, total_fields - 1);
    while (static_cast<int>(chosen.size()) < kOverlayFields) {
      chosen.insert(pick(rng));
    }
  }
  std::ostringstream t;
  int current_group = -1;
  for (int id : chosen) {
    int g = id / kFieldsPerGroup;
    int f = id % kFieldsPerGroup;
    if (g != current_group) {
      if (current_group >= 0) t << "}\n";
      t << "g" << g << " {\n";
      current_group = g;
    }
    t << "  f" << f << ": " << Value(f, rng()) << "\n";
  }
  if (current_group >= 0) t << "}\n";
  return t.str();
}

Corpus& GetCorpus(int num_layers) {
  static std::map<int, std::unique_ptr<Corpus>> cache;
  auto& slot = cache[num_layers];
  if (slot) return *slot;
  slot = std::make_unique<Corpus>();
  Corpus& c = *slot;
  c.dir = (std::filesystem::temp_directory_path() /
           ("protoblame_bench_" + std::to_string(num_layers)))
              .string();
  std::filesystem::create_directories(c.dir);
  std::string proto = WriteSchema(c.dir);
  for (int l = 0; l < num_layers; ++l) {
    std::string path = c.dir + "/layer" + std::to_string(l) + ".pb.txt";
    std::ofstream(path) << LayerText(l, kGroups * kFieldsPerGroup);
    c.layers.push_back(path);
  }
  c.schema = std::make_unique<SchemaLoader>(std::vector<std::string>{c.dir});
  std::vector<Diagnostic> diags;
  if (!c.schema->Load({proto}, &diags)) {
    for (const auto& d : diags)
      fprintf(stderr, "%s", FormatDiagnostic(d).c_str());
    abort();
  }
  return c;
}

void SetCounters(benchmark::State& state, const Resolution& res) {
  size_t writes = 0;
  for (const auto& [p, rec] : res.index().live()) writes += rec.history.size();
  state.counters["layers"] = res.num_layers();
  state.counters["leaf_fields"] =
      static_cast<double>(res.index().live().size());
  state.counters["writes"] = static_cast<double>(writes);
}

void BM_Resolve(benchmark::State& state) {
  Corpus& c = GetCorpus(static_cast<int>(state.range(0)));
  for (auto _ : state) {
    Resolution res;
    std::vector<Diagnostic> diags;
    if (!res.Resolve(c.schema.get(), "synth.Root", c.layers, &diags)) abort();
    benchmark::DoNotOptimize(res.merged());
  }
  Resolution res;
  std::vector<Diagnostic> diags;
  res.Resolve(c.schema.get(), "synth.Root", c.layers, &diags);
  SetCounters(state, res);
}
BENCHMARK(BM_Resolve)
    ->Arg(1)
    ->Arg(5)
    ->Arg(10)
    ->Arg(20)
    ->Arg(40)
    ->Unit(benchmark::kMillisecond);

void BM_ParseLayers(benchmark::State& state) {
  Corpus& c = GetCorpus(static_cast<int>(state.range(0)));
  const auto* type = c.schema->FindMessage("synth.Root");
  for (auto _ : state) {
    LayerStack stack;
    std::vector<Diagnostic> diags;
    stack.Read(c.layers, &diags);
    if (!stack.Parse(type, c.schema->factory(), &diags)) abort();
    benchmark::DoNotOptimize(stack.layers().data());
  }
}
BENCHMARK(BM_ParseLayers)->Arg(20)->Unit(benchmark::kMillisecond);

struct Parsed {
  LayerStack stack;
};

Parsed& GetParsed(int num_layers) {
  static std::map<int, std::unique_ptr<Parsed>> cache;
  auto& slot = cache[num_layers];
  if (slot) return *slot;
  Corpus& c = GetCorpus(num_layers);
  slot = std::make_unique<Parsed>();
  std::vector<Diagnostic> diags;
  slot->stack.Read(c.layers, &diags);
  if (!slot->stack.Parse(c.schema->FindMessage("synth.Root"),
                         c.schema->factory(), &diags)) {
    abort();
  }
  return *slot;
}

void BM_MergeWithProvenance(benchmark::State& state) {
  int n = static_cast<int>(state.range(0));
  Corpus& c = GetCorpus(n);
  Parsed& p = GetParsed(n);
  const auto* proto =
      c.schema->factory()->GetPrototype(c.schema->FindMessage("synth.Root"));
  for (auto _ : state) {
    std::unique_ptr<google::protobuf::Message> dst(proto->New());
    ProvenanceIndex index;
    MergeEngine engine(c.schema->factory(), &index);
    const auto& layers = p.stack.layers();
    for (size_t i = 0; i < layers.size(); ++i) {
      engine.MergeLayer(static_cast<int>(i), *layers[i].message,
                        layers[i].tree.get(), p.stack.file_of(layers[i]),
                        dst.get());
    }
    benchmark::DoNotOptimize(dst.get());
    benchmark::DoNotOptimize(&index);
  }
}
BENCHMARK(BM_MergeWithProvenance)->Arg(20)->Unit(benchmark::kMillisecond);

void BM_MergeFromBaseline(benchmark::State& state) {
  int n = static_cast<int>(state.range(0));
  Corpus& c = GetCorpus(n);
  Parsed& p = GetParsed(n);
  const auto* proto =
      c.schema->factory()->GetPrototype(c.schema->FindMessage("synth.Root"));
  for (auto _ : state) {
    std::unique_ptr<google::protobuf::Message> dst(proto->New());
    for (const Layer& l : p.stack.layers()) dst->MergeFrom(*l.message);
    benchmark::DoNotOptimize(dst.get());
  }
}
BENCHMARK(BM_MergeFromBaseline)->Arg(20)->Unit(benchmark::kMillisecond);

void BM_Analyze(benchmark::State& state) {
  Corpus& c = GetCorpus(static_cast<int>(state.range(0)));
  Resolution res;
  std::vector<Diagnostic> diags;
  if (!res.Resolve(c.schema.get(), "synth.Root", c.layers, &diags)) abort();
  for (auto _ : state) {
    Analysis a = Analyze(res);
    benchmark::DoNotOptimize(a.shadowed.data());
  }
}
BENCHMARK(BM_Analyze)->Arg(20)->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace protoblame

BENCHMARK_MAIN();
