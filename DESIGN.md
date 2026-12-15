# protoblame — design

Status: phase 0 design, written before implementation; the note below
lists what changed once the code existed.


> **As built (differences from this plan).** `LayerLoader` became `LayerStack`
> and `PathBuilder` became the `PathAppend*` functions in `src/path.h`.
> `options.proto` is not served from a source-tree overlay: its compiled
> descriptor (and the well-known types) is linked into the binary and found
> first through a `MergedDescriptorDatabase`. The provenance index is an
> `absl::btree_map` with interned file paths (see README, Results). CI also
> runs clang-tidy and the Apollo corpus report. The optional MCP server is
> `protoblame mcp` (`src/mcp.{h,cc}`): JSON-RPC 2.0 over stdio that runs CLI
> commands in-process with `--json`.

## 1. Problem

Large systems (robotics stacks, ad servers, ML pipelines) keep configuration as
Protocol Buffer text format (`.pb.txt` / `.textproto`) and compose it in
layers: a base file, then site, vehicle, environment and experiment overlays,
merged in order with `Message::MergeFrom`. Once merged, the question "why is
`planning.max_speed` 12.5, and who set it?" has no answer: `MergeFrom` keeps
values and drops where they came from.

protoblame answers it. For every field of the merged config it records the
file, line and column of the write that won, and the chain of earlier writes
that it overrode or cleared. On top of that index it builds `resolve
--annotate`, `blame`, a semantic `diff`, schema-driven `validate`, and layer
analyses (`graph`, `lint`).

## 2. Scope

In scope, in order:

1. Runtime descriptor pool from `.proto` files (no codegen for user schemas);
   located parsing with `TextFormat::Parser` + `ParseInfoTree`;
   `resolve --annotate` printing the merged config with `# <- file:line` on
   every leaf.
2. Provenance index and `blame <field.path>`.
3. Semantic diff of two resolved stacks with `util::MessageDifferencer`
   (custom comparator, `TreatAsMap`, `TreatAsSet`), provenance on both sides.
4. Validation from custom options declared in the user's `.proto`, reported as
   `file:line:col: error: ...`; deterministic, golden-tested output.
5. Include graph and override graph as DOT/JSON; dead layers, shadowed
   overrides, include cycles.
6. Optional: MCP stdio server.

Out of scope: editing configs, binary-format layers, proto1 groups beyond what
reflection gives for free, JSON-format layers.

## 3. Key decision: reimplement merge, use MergeFrom as the oracle

`MergeFrom` cannot be instrumented. protoblame therefore re-implements merge
as a reflection-driven walk over `DynamicMessage` that writes the destination
message *and* the provenance index in one pass. Correctness is pinned by a
differential test: for every test stack, the engine's merged message must be
`MessageDifferencer::Equals` to the result of chaining `MergeFrom` over the
same parsed layers.

Merge semantics, mirroring `MergeFrom`:

| Field kind | Semantics | Provenance effect |
|---|---|---|
| singular scalar / enum / string / bytes | later present value replaces | new event appended to the path's history |
| singular message | recursive merge | per-leaf; an empty `x {}` records a presence leaf |
| repeated (non-map) | append | each element gets its own path `f[i]` (index in the merged result) |
| map | per-key replace (entry value is *replaced*, not merged) | old leaves under `m["k"]` that the new entry does not set become *cleared* |
| oneof | setting member B clears member A | every leaf under A becomes *cleared*, with the clearing location |
| `google.protobuf.Any` | replaced as a unit (MergeFrom merges `type_url`/`value` bytes) | leaves inside the expanded `[type_url] { ... }` are tracked when the inner type is in the pool |
| extensions | as their underlying kind | path segment `(full.ext.name)` |

proto3 implicit-presence fields set to their default value are not "present"
after parsing, so — exactly like `MergeFrom` — they do not override.

## 4. Canonical field paths

One grammar is used everywhere (blame queries, diff output, diagnostics, JSON):

```
path     := segment ( '.' segment | index )*
segment  := field_name | '(' extension_full_name ')' | '[' any_type_url ']'
index    := '[' uint ']'              repeated element, index in merged result
          | '[' map_key ']'            map entry: "string" (C-escaped), int, true/false
```

Examples: `planning.speed_limit`, `lanes[3].width`, `gains["lat"].kp`,
`ext.(acme.priority)`, `payload.[type.googleapis.com/acme.Plan].steps[0]`.
Paths are built only by `PathBuilder`, so the provenance index, the diff
reporter and the validator cannot disagree about spelling.

## 5. Architecture

```
          .proto files                  layer files (*.pb.txt, #include "x")
              |                                     |
     SchemaLoader (compiler::Importer,     LayerLoader (include DAG, cycle check,
     embedded protoblame/options.proto)    TextFormat::Parser + ParseInfoTree)
              |                                     |
              +---------- DescriptorPool -----------+
                                 |
                 MergeEngine (reflection walk over DynamicMessage)
                     |                         |
               merged Message          ProvenanceIndex
                     |                 (path -> history of Events)
     +---------------+---------+----------+-----------+
     |               |         |          |           |
 Annotator        Blame      Differ    Validator   Analyzer
 (resolve)                (Message-    (custom     (graphs, dead layers,
                          Differencer)  options)    shadowed overrides)
     +---------------+---------+----------+-----------+
                                 |
                      CLI (protoblame <cmd>)   [MCP server, optional]
```

Library (`src/`, namespace `protoblame`):

- `schema.{h,cc}` — `SchemaLoader`: `-I` roots, `.proto` files → `DescriptorPool`
  via `compiler::Importer`; a `SourceTree` overlay serves the embedded
  `protoblame/options.proto` so user schemas can import it without a copy on
  disk. Errors become diagnostics with file:line:col.
- `layers.{h,cc}` — `LayerLoader`: expands `#include "rel/path"` lines
  (textproto comments, so files stay valid textproto) into a post-order layer
  list (includes before the includer, first occurrence wins in a diamond),
  detects cycles, parses each layer into a `DynamicMessage` with a
  `ParseInfoTree`.
- `path.{h,cc}` — `PathBuilder` and `ParsePath`.
- `provenance.{h,cc}` — `Event {layer, file, line, col, value, kind}`,
  `Record {history}`, `ProvenanceIndex` (ordered map path → record, plus
  cleared records). Prefix operations implement oneof/map/Any clearing.
- `merge.{h,cc}` — `MergeEngine::MergeLayer(src, tree, layer, dst)`.
- `annotate.{h,cc}` — printer producing valid textproto with `# <- file:line`
  comments (re-parsing the output yields the merged message; tested).
- `blame.{h,cc}`, `diff.{h,cc}`, `validate.{h,cc}`, `analyze.{h,cc}`.
- `diagnostic.{h,cc}` — `Diagnostic {severity, loc, message, notes}`,
  stable sort, compiler-style formatting.
- `json.{h,cc}` — minimal deterministic JSON writer (sorted, fixed formatting).
- `cli/main.cc` — subcommands.

Determinism rules: no iteration over unordered containers in output paths;
ordered maps keyed by path; map entries printed sorted by key; floats printed
with protobuf's shortest round-trip formatting; file paths printed exactly as
given on the command line (relative), never absolutised.

## 6. Interfaces

CLI (common flags: `-I DIR` repeatable, `--proto FILE` repeatable,
`--type pkg.Msg`):

```
protoblame resolve  [--annotate] LAYER...
protoblame blame    [--json] LAYER... --field PATH
protoblame diff     [--json] [--float_margin X] [--treat_as_map PATH=KEY]
                    [--treat_as_set PATH] --left LAYER... --right LAYER...
protoblame validate [--json] LAYER...                  exit 1 on errors
protoblame graph    --kind include|override --format dot|json LAYER...
protoblame lint     [--json] LAYER...                 dead/shadowed/redundant/cycles
protoblame fields   LAYER...                          every leaf path + winner
```

Custom options (`protoblame/options.proto`, embedded in the binary):

```proto
extend google.protobuf.FieldOptions { FieldRules field = 50731; }
message FieldRules {
  optional double min = 1; optional double max = 2;
  optional bool required = 3; optional string pattern = 4;
  optional uint32 min_items = 5; optional uint32 max_items = 6;
  repeated string in = 7;                 // allowed values (string form)
  optional double float_tolerance = 10;   // diff comparator
  optional string diff_key = 11;          // diff TreatAsMap key
  optional bool diff_as_set = 12;         // diff TreatAsSet
}
```

## 7. Layer analyses (definitions)

For a path p with writes w1..wn in layer order:

- **override**: a write that replaces an earlier effective value.
- **shadowed override**: a write that is itself an override *and* is later
  overridden — an intermediate layer whose change never reaches the result.
- **redundant override**: an override whose value equals the value it
  replaced (a no-op write).
- **dead layer**: a layer none of whose writes are in the final config (all
  shadowed, cleared, or it writes nothing).
- **include cycle**: a cycle in the `#include` graph, reported with the
  include chain.

## 8. Test plan

- Unit tests (GoogleTest) per module: path round-trips; schema loading errors
  with locations; include expansion order, diamonds, cycles; merge semantics
  per row of the table in §3, including oneof clearing, map replacement, Any,
  extensions, proto3 defaults.
- **Differential test**: engine output vs `MergeFrom` chain, over every
  testdata stack and a seeded random stack generator.
- **Round-trip test**: annotated output re-parses to the merged message.
- **Golden tests**: CLI invocations over `testdata/` whose stdout, stderr and
  exit code are compared byte-for-byte with checked-in `.golden` files; each
  case also runs twice and compares the runs (determinism).
- CI (GitHub Actions): build, unit + golden tests, clang-format check.

## 9. Measurement plan

- **Resolve throughput**: google/benchmark over a synthetic schema and stack
  generated in-process: 10,000 leaf fields, 20 layers (the base sets every
  field, each of 19 overlays sets a seeded 5% subset). Report end-to-end
  resolve (parse + merge + index), merge-only, and a plain `MergeFrom` baseline
  so the cost of provenance is visible. Report CPU, cores, compiler, flags.
- **Real corpus**: Baidu Apollo `modules/*/conf/*.pb.txt` (Apache 2.0) with the
  `.proto` files they need, pinned to one commit, fetched by
  `scripts/fetch_apollo.sh` and vendored under `corpus/apollo/` with the
  license. Stacks are defined in `corpus/apollo/stacks.txt`; a script runs
  `lint --json` on each and tabulates dead layers and shadowed/redundant
  overrides. Every README number names the command that produced it.
