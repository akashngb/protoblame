Pre-optimization run of `scripts/run_benchmark.sh` at commit 1850059 (before 679ba4b). Reproduce: `git checkout 1850059 && scripts/run_benchmark.sh`.

Machine: Intel(R) Xeon(R) Processor @ 2.30GHz, 4 cores, gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0; `-c opt`; median of 5 repetitions.

| Benchmark | Layers | Leaf fields | Writes | Median time | Std dev |
|---|---:|---:|---:|---:|---:|
| `BM_Resolve/1` | 1 | 10000 | 10000 | 8.60 ms | 0.06 ms |
| `BM_Resolve/5` | 5 | 10000 | 12000 | 11.46 ms | 0.07 ms |
| `BM_Resolve/10` | 10 | 10000 | 14500 | 14.35 ms | 1.05 ms |
| `BM_Resolve/20` | 20 | 10000 | 19500 | 22.59 ms | 0.32 ms |
| `BM_Resolve/40` | 40 | 10000 | 29500 | 39.06 ms | 1.73 ms |
| `BM_ParseLayers/20` |  |  |  | 8.28 ms | 0.73 ms |
| `BM_MergeWithProvenance/20` |  |  |  | 18.26 ms | 0.52 ms |
| `BM_MergeFromBaseline/20` |  |  |  | 1.14 ms | 0.02 ms |
| `BM_Analyze/20` |  |  |  | 2.02 ms | 0.16 ms |
