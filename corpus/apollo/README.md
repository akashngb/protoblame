# Apollo demo corpus

Real configuration files and their `.proto` schemas from
[Baidu Apollo](https://github.com/ApolloAuto/apollo) at commit
`706a47a971c1a8d6f671fe86c0bb58c4a35d014e`, vendored under `src/` with their
original paths. Apollo is licensed under the Apache License 2.0; its license is
copied to [`LICENSE`](LICENSE). No file under `src/` has been modified.

- `stacks.txt` pairs each module default config (layer 1) with the
  per-vehicle file under `modules/calibration/data/<vehicle>/` that replaces it
  on that vehicle (layer 2). There are 41 stacks across 7 config families.
- `scripts/fetch_apollo.sh` re-downloads the configs and every `.proto` they
  import (transitively) from `raw.githubusercontent.com` at the pinned commit.
- `scripts/corpus_report.sh` runs `protoblame lint` on each stack and writes
  `results/corpus.{json,md}`.
