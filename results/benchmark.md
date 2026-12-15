Machine: Intel(R) Xeon(R) Processor @ 2.30GHz, 4 cores, gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0; `-c opt`; median of 5 repetitions.

| Benchmark | Layers | Leaf fields | Writes | Median time | Std dev |
|---|---:|---:|---:|---:|---:|
| `BM_Resolve/1` | 1 | 10000 | 10000 | 6.62 ms | 0.06 ms |
| `BM_Resolve/5` | 5 | 10000 | 12000 | 8.72 ms | 0.04 ms |
| `BM_Resolve/10` | 10 | 10000 | 14500 | 11.77 ms | 0.09 ms |
| `BM_Resolve/20` | 20 | 10000 | 19500 | 17.63 ms | 0.12 ms |
| `BM_Resolve/40` | 40 | 10000 | 29500 | 28.88 ms | 0.26 ms |
| `BM_ParseLayers/20` | — | — | — | 8.65 ms | 0.08 ms |
| `BM_MergeWithProvenance/20` | — | — | — | 8.82 ms | 0.25 ms |
| `BM_MergeFromBaseline/20` | — | — | — | 1.13 ms | 0.01 ms |
| `BM_Analyze/20` | — | — | — | 1.51 ms | 0.03 ms |

Rows without counters time one phase of the same 20-layer stack as `BM_Resolve/20`: text parsing, the provenance merge, plain `Message::MergeFrom` of the same parsed layers (baseline, no provenance), and lint analysis.
