# protoblame

Field-level provenance and semantic diff for layered Protocol Buffer configs, in C++17.

Large systems often build one config from a stack of textproto files: a base,
then a site override, then a vehicle or experiment override. When the final
value of `planner.max_speed` is wrong, the questions are *which file set it*,
*what did it override*, and *does this layer change anything at all*.
protoblame answers those questions for every field:

```console
$ protoblame blame -I testdata/basic --proto robot.proto testdata/basic/prod.pb.txt --field planner.max_speed
planner.max_speed = 15
  set at      testdata/basic/prod.pb.txt:4:3  (layer 3)
  overrides:
    12  testdata/basic/site.pb.txt:3:3  (layer 2)
    10  testdata/basic/base.pb.txt:5:3  (layer 1)
```

**What it does**

| Command | Output |
|---|---|
| `resolve --annotate` | the merged config as valid textproto, every leaf tagged `# <- file:line` |
| `blame --field PATH` | the winning write, the full override chain, and why a field was cleared |
| `fields` | every leaf path in the merged config with its winning source |
| `diff` | semantic diff of two stacks (`MessageDifferencer`, schema-driven map/set/tolerance rules), with source locations on both sides |
| `validate` | constraints declared as custom options in the `.proto`, reported as `file:line:col: error: ...` |
| `lint` | dead layers, shadowed overrides, redundant overrides, include cycles |
| `graph` | include graph and override graph, as DOT or JSON |
| `mcp` | a Model Context Protocol server over stdio with four tools, `blame_field`, `diff_configs`, `validate` and `list_fields`, so an AI assistant can query configs |

Every command also has `--json`, and all output is byte-identical across runs.

## Why it is hard

`Message::MergeFrom` is how protobuf layers configs, and it throws away where
each value came from. protoblame therefore **re-implements merge** as a
reflection-driven walk over `DynamicMessage` that writes the merged message
and a provenance index in one pass, while keeping `MergeFrom`'s exact
semantics:

- **Locations.** `TextFormat::Parser` with a `ParseInfoTree` gives
  `line:col` per field. List syntax (`tags: ["a", "b"]`) records one location
  for the whole list, so each element is located by re-tokenizing with
  `io::Tokenizer`. Expanded `Any` values (`[type.googleapis.com/x.Y] {...}`)
  keep their locations in a nested tree.
- **Canonical paths.** The same path for the same field everywhere (blame,
  diff, validate, lint, JSON): `lanes[3].width`, `gains["lat"].kp`,
  `(pkg.ext)`, `plugin.[type.googleapis.com/demo.Camera].fps`. Repeated
  indices are positions in the *merged* result, not in the layer.
- **Semantics that destroy history.** Setting oneof member B clears member A.
  A map entry *replaces* the earlier entry with the same key instead of merging
  with it. An `Any` is replaced as a unit. Each of these turns earlier leaves
  into *cleared* records that carry the reason and the location of the
  clearing write:

  ```console
  $ protoblame blame ... --field 'planner.gains["lat"]'
  planner.gains["lat"]: 1 field set
    planner.gains["lat"].kp = 1.5  testdata/basic/site.pb.txt:5:30  (layer 2), overrides 1
  cleared:
    planner.gains["lat"].ki  testdata/basic/site.pb.txt:5:3  (layer 2): map entry "lat" replaced
  ```
- **No generated code.** The schema is built at runtime from `.proto` files
  (`compiler::SourceTreeDescriptorDatabase`), so protoblame works on any
  config without recompiling.
- **Proven equal to `MergeFrom`.** A differential test generates 300 random
  layer stacks over a schema with scalars, enums, nested messages, repeated
  fields, maps, a oneof, `Any` and extensions. For each one it checks that
  the engine's merged message equals the `MergeFrom` chain, that the
  annotated output parses back to the same message, and that every printed
  leaf is attributed.

## Quick start

Requirements: Linux or macOS, a C++17 compiler and
[Bazelisk](https://github.com/bazelbuild/bazelisk). The Bazel version is
pinned in `.bazelversion`, and dependencies come from the Bazel Central
Registry through `MODULE.bazel`.

```sh
bazel build //:protoblame
bazel test //...                      # unit, differential and golden tests
alias protoblame=$PWD/bazel-bin/cli/protoblame
```

A layer file is ordinary textproto. Two optional comment lines control it:
`# proto-message: pkg.Type` names the root type, and `#include "base.pb.txt"`
pulls in a base layer that merges first.

```sh
cd testdata/basic   # base.pb.txt <- site.pb.txt <- prod.pb.txt (via #include)
protoblame resolve --annotate --proto robot.proto prod.pb.txt
protoblame blame   --proto robot.proto prod.pb.txt --field planner.max_speed
protoblame fields  --proto robot.proto prod.pb.txt
protoblame diff    --proto robot.proto --left prod.pb.txt --right candidate.pb.txt
protoblame lint    --proto robot.proto ../lint/site.pb.txt
protoblame graph   --kind override --format dot --proto robot.proto prod.pb.txt | dot -Tsvg > o.svg
```

`resolve --annotate` (abridged):

```text
name: "rover"  # <- testdata/basic/base.pb.txt:2
planner {
  max_speed: 15  # <- testdata/basic/prod.pb.txt:4
  mode: MODE_FAST  # <- testdata/basic/prod.pb.txt:5
  gains {
    key: "lat"
    value {
      kp: 1.5  # <- testdata/basic/site.pb.txt:5
    }
  }
  auto {
    planner: "lattice"  # <- testdata/basic/prod.pb.txt:6
```

Validation rules and diff hints live in the schema, as custom options from
`protoblame/options.proto`:

```proto
import "protoblame/options.proto";
message Planner {
  double max_speed = 1 [(protoblame.field) = { min: 0 max: 30 }];
  repeated Lane lanes = 3 [(protoblame.field).diff_key = "id"];
}
```

```text
testdata/validate/bad.pb.txt:4:3: error: 'planner.max_speed' is 45, above the maximum 30
testdata/basic/robot.proto:35:3: note: constraint declared on demo.Planner.max_speed
testdata/basic/site.pb.txt:3:3: note: overrides 12 from layer 2
```

`lint` on a four-layer stack:

```text
testdata/lint/experiment.pb.txt:3:3: warning: shadowed override: 'planner.max_speed' = 14 is itself overridden by 15 (layer 4, testdata/lint/site.pb.txt:3:3)
testdata/lint/region.pb.txt:1:1: warning: layer 2 (testdata/lint/region.pb.txt) is dead: its only write does not reach the merged config (1 overridden, 0 cleared)
4 layers, 1 dead, 2 shadowed overrides, 2 redundant overrides, 0 include cycles
```

**MCP server.** `protoblame mcp` speaks JSON-RPC 2.0, one message per line,
on stdin and stdout. It implements `initialize`, `ping`, `tools/list` and
`tools/call`. Each tool call runs the matching CLI command in-process with
`--json` and returns its output as text. `isError` is set only when the inputs
could not be processed (exit status 2). To register it with an MCP client:

```json
{"mcpServers": {"protoblame": {"command": "/path/to/protoblame", "args": ["mcp"]}}}
```

```console
$ echo '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"blame_field","arguments":{"proto_path":["testdata/basic"],"protos":["robot.proto"],"layers":["testdata/basic/prod.pb.txt"],"field":"planner.max_speed"}}}' | protoblame mcp
{"jsonrpc":"2.0","id":1,"result":{"content":[{"type":"text","text":"{\n  \"path\": \"planner.max_speed\",\n  \"status\": \"set\", ..."}],"isError":false}}
```

Exit status: 0 = ok, 1 = findings (diff differences, validation errors, lint
warnings, or a blamed field that is not set), 2 = usage or input errors.

## Architecture

```
          .proto files                       layer files (*.pb.txt, #include "x")
              |                                          |
   SchemaLoader (src/schema)                 LayerStack (src/layers)
   runtime DescriptorPool,                   include DAG + cycle check,
   DynamicMessageFactory                     TextFormat::Parser + ParseInfoTree
              |                                          |
              +-------------------+----------------------+
                                  |
                    MergeEngine (src/merge): reflection walk,
                    MergeFrom semantics, one pass writes both
                       |                          |
                merged Message         ProvenanceIndex (src/provenance)
                       |               path -> [set/append/clear events]
     +------------+----------+-------------+-------------+--------------+
     |            |          |             |             |              |
  annotate     blame       diff         validate      analyze         json
  (resolve)   (fields)  (Message-      (custom       (lint, include/
                        Differencer)    options)      override graphs)
     +------------+----------+-------------+-------------+--------------+
                                  |
              cli/main.cc  (protoblame <command>)  <-  src/mcp (MCP stdio server,
                                                    runs CLI commands in-process)
```

All of `src/` is one library, `//src:protoblame_lib`, in namespace
`protoblame`. [DESIGN.md](DESIGN.md) covers the merge-semantics table, the
path grammar, the definitions of each lint finding, and the test and
measurement plans.

**Lint definitions.** An *override* is a write that replaces an earlier,
uncleared write to the same path. A *shadowed override* is an override that a
later layer overrides again, so its change never reaches the result. A
*redundant override* writes the value that was already there. A *dead layer*
is a layer with at least one write where none of its writes survive into the
merged config.

## Results

Every number below is produced by a script in this repository. Each one is
listed with the command that reproduces it.

### Resolve performance: synthetic stack, 10,000 fields, 20 layers

`scripts/run_benchmark.sh` builds `bench/resolve_benchmark.cc` with
`-c opt` and runs google/benchmark (5 repetitions, median). It writes
`results/benchmark.{json,md}`.

The synthetic schema has 100 groups of 100 scalar fields each. Layer 1 sets
all 10,000 fields; every later layer sets a seeded random 500 of them.
`BM_Resolve/N` is the end-to-end time for N layers: read files, parse with
locations, merge with provenance.

Machine: Intel(R) Xeon(R) Processor @ 2.30GHz, 4 cores, gcc 13.3.0 (Ubuntu 24.04); `-c opt`; median of 5 repetitions.

| Benchmark | Layers | Leaf fields | Writes | Median time | Std dev |
|---|---:|---:|---:|---:|---:|
| `BM_Resolve/1` | 1 | 10000 | 10000 | 6.62 ms | 0.06 ms |
| `BM_Resolve/5` | 5 | 10000 | 12000 | 8.72 ms | 0.04 ms |
| `BM_Resolve/10` | 10 | 10000 | 14500 | 11.77 ms | 0.09 ms |
| **`BM_Resolve/20`** | **20** | **10000** | **19500** | **17.63 ms** | 0.12 ms |
| `BM_Resolve/40` | 40 | 10000 | 29500 | 28.88 ms | 0.26 ms |
| `BM_ParseLayers/20` (text parsing only) | 20 | | | 8.65 ms | 0.08 ms |
| `BM_MergeWithProvenance/20` (merge only) | 20 | | | 8.82 ms | 0.25 ms |
| `BM_MergeFromBaseline/20` (plain `MergeFrom`, no provenance) | 20 | | | 1.13 ms | 0.01 ms |
| `BM_Analyze/20` (lint analysis) | 20 | | | 1.51 ms | 0.03 ms |

Read honestly: a merge that tracks provenance costs about 8x a plain
`MergeFrom` of the same parsed layers. End to end, resolve is still about
18 ms for 20 layers, about half of it text parsing.

**Profiling.** gprof showed that most merge time went to string-keyed map
operations, `TextFormat` value printing and copies of file-path strings. Commit `679ba4b`
switched the provenance index to `absl::btree_map`, added a fast path for
formatting scalar values (pinned byte-for-byte to `TextFormat` by a unit
test), and interned file paths. Both runs below used the same machine and
script, `git checkout <commit> && scripts/run_benchmark.sh`; the earlier run
is saved in `results/benchmark_1850059.md`.

| | before (`1850059`) | after (`38dd5da`) |
|---|---:|---:|
| `BM_MergeWithProvenance/20` | 18.26 ms | 8.82 ms |
| `BM_Resolve/20` | 22.59 ms | 17.63 ms |
| `BM_Resolve/40` | 39.06 ms | 28.88 ms |

### Real corpus: Baidu Apollo

`scripts/corpus_report.sh` writes `results/corpus.{json,md}`. CI checks that
running it reproduces the committed files.

The corpus is 41 real layer stacks from [Apollo](https://github.com/ApolloAuto/apollo)
at commit `706a47a9`. The configs and their `.proto` schemas are vendored
unmodified under `corpus/apollo/src` (Apache 2.0, see `corpus/apollo/`), and
`scripts/fetch_apollo.sh` re-fetches them. In each stack, layer 1 is a
module's default config and layer 2 is the per-vehicle file in
`modules/calibration/data/<vehicle>/` that replaces it on that vehicle.

| Config family | Stacks | Resolved | Parse errors | Overridden writes | Dead layers | Shadowed overrides | Redundant overrides |
|---|---:|---:|---:|---:|---:|---:|---:|
| vehicle_param | 5 | 5 | 0 | 98 | 4 | 0 | 32 |
| sensor_meta | 5 | 5 | 0 | 0 | 0 | 0 | 0 |
| static_transform | 3 | 3 | 0 | 0 | 0 | 0 | 0 |
| camera | 13 | 13 | 0 | 364 | 11 | 0 | 360 |
| video | 5 | 5 | 0 | 130 | 5 | 0 | 115 |
| velodyne | 9 | 8 | 1 | 99 | 8 | 0 | 94 |
| radar | 1 | 1 | 0 | 27 | 1 | 0 | 27 |
| **total** | **41** | **40** | **1** | **718** | **29** | **0** | **628** |

What this shows:

- **29 of the 40 default layers are dead.** On those vehicles, the calibration
  file overrides every field the default sets.
- **628 of the 718 overrides are redundant.** They rewrite the value the
  default already had. Most of the per-vehicle files are full copies of the
  default, not deltas.
- **One stack does not resolve.** `mkz_example/velodyne_conf/velodyne64_conf.pb.txt`
  sets `compensator_channel_name`, a field that no longer exists in
  `apollo.drivers.velodyne.Config` at this commit. That is a stale config, and
  protoblame reports it with the exact location (golden test
  `apollo_error_stale_field`).
- **Shadowed overrides: 0.** Apollo layers at most two files (default, then
  vehicle), and shadowing needs at least three. The detector is covered by
  unit and golden tests on `testdata/lint`.
- **`sensor_meta` and `static_transform`: 0 overrides.** These configs are
  repeated messages, and under `MergeFrom` repeated fields append rather than
  override.

### Tests

Run `bazel test //...` for 11 Bazel test targets: 9 GoogleTest binaries
(50 test cases, including the 300-stack differential test against
`MergeFrom`), a golden test of 36 CLI cases, and an end-to-end MCP session
test. Each golden case compares stdout, stderr
and exit code byte-for-byte, and runs twice to check that both runs are
identical. CI (`.github/workflows/ci.yml`) runs:

- the build and the tests
- clang-format and clang-tidy (warnings are errors)
- the corpus report

## Limitations

- **Scope.** The tool handles text-format layers only. It does not read
  binary or JSON layers. A layer's includes are `#include` comments; there is
  no other import mechanism.
- **Merge semantics match `MergeFrom`, including the surprising parts.**
  - Repeated fields append, so in a stack that reorders a list,
    `lanes[3]` means the merged list's element 3.
  - proto3 implicit-presence fields that are set to their default value do
    not override, because after parsing they are not present.
  - There is no "replace this list" or "delete this field" directive.
- **`diff` and `Any`.** Diff paths into an `Any` assume the
  `type.googleapis.com/` prefix.
- **Paths.** A oneof name is not a valid path, so query the member field
  instead. Groups (proto2) are only minimally handled.
- **Validation rules.** Numeric `min`/`max`, `required`, `pattern` (full-match
  `std::regex`), `in`, and `min_items`/`max_items`. There are no
  cross-field rules.
- **Benchmark.** It measures one synthetic shape (wide, flat, scalar-only).
  Deeply nested or map-heavy configs were not benchmarked.
- **MCP server.** It offers tools only: no resources, no prompts, and no
  `listChanged` notifications. Its requests are handled one at a time, and
  paths are resolved against the server's working directory.

## Layout

```
src/            library: schema, layers, merge, provenance, annotate, blame,
                diff, validate, analyze, path, json, diagnostic, mcp
cli/            protoblame binary
protoblame/     options.proto (validation and diff custom options)
tests/          GoogleTest unit tests, golden_test.sh + tests/golden/*.{cmd,golden},
                mcp_session_test.sh + tests/mcp/
testdata/       small hand-written schema and layer stacks
bench/          google/benchmark resolve benchmark
corpus/apollo/  vendored Apollo configs + protos, stacks.txt, LICENSE
scripts/        run_benchmark.sh, corpus_report.sh, fetch_apollo.sh,
                update_goldens.sh, check_format.sh, clang_tidy.sh
results/        outputs of the scripts above, as committed
```
