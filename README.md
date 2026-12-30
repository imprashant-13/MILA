# MILA

MILA is an offline Linux command-line tool written in C++23 that checks batches of single-file C++ submissions for lexical similarity.It produces matching line ranges,source snippets,coverage and containment metrics so a reviewer knows where to look.It does not prove plagiarism or claim semantic equivalence.

Everything runs locally with no network access,no web UI,no database and no Docker.Submitted files are analyzed as text only and are never compiled into executables or executed.

## License

MIT License. See [LICENSE](LICENSE) (`Copyright (c) 2026 Prashant Kumar`).

## Requirements

Tested on Ubuntu 26.04.1 LTS (x86_64) with:

- `g++` 15.2.0 (C++23)
- CMake 4.2.3 and GNU Make
- `libclang-21-dev` (Clang 21.1.8, providing `clang-c/Index.h` and `libclang.so`)
- `libgtest-dev` (GoogleTest 1.17.0; optional with `-DBUILD_TESTING=OFF`)
- Python 3 and `/usr/bin/time` (optional, for `benchmarks/run_benchmarks.py`)

```bash
sudo apt-get install build-essential cmake libclang-21-dev libgtest-dev
```

CMake discovers a matching `(include, lib)` pair from the same `/usr/lib/llvm-<major>` prefix (sorted numerically descending) and supports `-DMILA_LLVM_VERSION=<N>` or explicit `-DMILA_LIBCLANG_INCLUDE_DIR=... -DMILA_LIBCLANG_LIBRARY=...` overrides.

## Build and test

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

To build Release binaries including the two standalone benchmark executables:

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DBUILD_BENCHMARKS=ON
cmake --build build-release -j"$(nproc)"
```

## Usage

### Analyze a batch of submissions

```bash
./build/mila analyze \
  --current ./assignment/current \
  --historical ./assignment/historical \
  --starter ./assignment/starter.cpp \
  --output ./results/assignment \
  --normalization local \
  --mode exact \
  --kgram-size 15 \
  --threshold 0.45 \
  --containment-threshold 0.60 \
  --threads 4
```

Options for `analyze`:

- `--current DIR` (required): directory of current `.cpp` submissions (scanned non-recursively).
- `--output DIR` (required): must be absent or an empty directory. Symlinks and non-empty directories are rejected so prior results are never overwritten.
- `--historical DIR` (optional): compares current vs current and current vs historical, never historical vs historical (`N*(N-1)/2 + N*H` pairs).
- `--starter FILE` (optional, repeatable): instructor-provided starter code. Duplicate paths are deduplicated, and verified starter k-grams are excluded from both matched regions and the comparable-token denominator.
- `--normalization local|consistent|structural` (default: `local`):
  - `local`: hashes identifiers as `ID` so copied functions match even when moved or preceded by unrelated code, then verifies a region-local 1-to-1 identifier bijection when extending each match (using a stack fast path before falling back to reusable maps).
  - `consistent`: numbers distinct identifiers globally per file (`VAR_1`, `VAR_2`, ...). Higher precision at small `k`, but misses copied functions shifted by earlier helper code.
  - `structural`: replaces every identifier with `ID` without checking bijection. Highest recall, looser on short matches.
- `--mode exact|approximate` (default: `exact`):
  - `exact`: verified maximal contiguous k-gram matches.
  - `approximate`: seeds with shorter verified anchors (`max(4, k/2)` for `k >= 6`), chains collinear non-overlapping anchors separated by at most `--max-gap` tokens in both files using a bounded `(max_gap + 1)^2` predecessor lookup, and accepts anchors of length `>= k` or chains totaling `>= k` verified tokens. Coverage counts verified anchor tokens only, never bridged gap tokens.
- `--max-gap G` (default: `6`): maximum gap in tokens per side when chaining anchors in `approximate` mode (warns if specified explicitly with `--mode exact`).
- `--kgram-size K` (default: `10`, must be `>= 1`): minimum contiguous or chained verified token length.
- `--threshold T` (default: `0.0` for `analyze`, `0.25` for `evaluate`; finite in `[0, 1]`): reports pairs with at least one accepted region and `similarity >= T`. The `analyze` default `0.0` shows all matching pairs and is not a calibrated plagiarism cutoff.
- `--containment-threshold T` (optional, finite in `[0, 1]`): also reports pairs where `max(coverage_a, coverage_b) >= T`, which helps catch small copied functions embedded in much larger programs.
- `--threads N` (optional): `0` or omitted picks `min(hardware_concurrency, 8)`. Use `--threads 1` for sequential execution.

Reports are written to a hidden sibling temp directory and renamed into place atomically when the run succeeds:

```text
results/assignment/
├── summary.txt      # deterministic counts, settings, top 10 pairs, and review caveats
├── comparisons.csv  # RFC 4180 CSV with formula injection neutralized
├── errors.txt       # created when files were skipped or emitted non-fatal warnings
└── matches/
    └── <safe_a>__<safe_b>__<fnv1a64>.txt  # line/col ranges, metrics, starter counts, snippets
```

`comparisons.csv` columns:

```text
submission_a,path_a,submission_b,path_b,comparison_type,matching_regions,longest_region_tokens,approx_chains,gap_tokens,coverage_a,coverage_b,similarity,containment_a,containment_b,max_containment
```

Wall-clock timings (`preprocess_ms`, `compare_ms`, `total_ms`) are printed to `stdout` instead of `summary.txt`, so generated report files stay byte-for-byte identical across thread counts.

### Tokenize individual files

```bash
./build/mila tokenize [--] path/to/file_a.cpp [path/to/file_b.cpp ...]
```

Prints `<path>:<line>:<column> <kind> <escaped_spelling>` to `stdout` and diagnostics to `stderr`. Pass `--` before filenames starting with `-`.

### Evaluate on a labelled dataset

```bash
./build/mila evaluate \
  --dataset testdata/evaluation \
  --split test \
  --normalization local \
  --mode exact \
  --kgram-size 15 \
  --threshold 0.45 \
  --containment-threshold 0.60
```

Defaults: `--split test` (`dev|test|all`), `--normalization local`, `--mode exact`, `--kgram-size 10`, `--max-gap 6`, `--threshold 0.25`. Validates UTF-8 BOM, strict `0`/`1` labels, non-empty columns, valid split names, and empty files; reports errored pairs cleanly without skewing `pairs_evaluated`.

Exit codes: `0` success (or `-h`/`--help`), `1` runtime/file error, `2` invalid CLI arguments.

## How it works

- **Tokenization (`src/tokenizer/clang_tokenizer.cpp`):** Reads each file once, enforces a 64 MiB cap (and libclang's `unsigned` offset limit), validates UTF-8 and rejects NUL bytes, and passes that buffer via `CXUnsavedFile` to `clang_parseTranslationUnit2` (`-std=c++23 -x c++`). Only the main-file byte range is tokenized, so included headers never leak into the token stream, and `CXToken_Comment` tokens are filtered out. Missing headers on `#include`/`#include_next` lines and non-fatal warnings are forwarded to `errors.txt` without incrementing `skipped_or_failed`, while lexical/preprocessor errors (including unterminated strings/comments) and `#error` directives fail the file.
- **Rolling hash, suppression, and containment (`src/pipeline.cpp`):** Uses FNV-1a 64-bit (kind byte, little-endian length, raw bytes) + SplitMix64 finalization and polynomial rolling hashes modulo `2^64` with odd base `0x9e3779b185ebca87`. Always indexes the smaller fingerprint vector, reuses a scratch `IdBijection` (stack array fast path for up to 32 distinct identifiers), exits early once both files reach full non-starter coverage, and caps pathological hot buckets (`65536` attempts per bucket, reported via `hot_kgrams_skipped`). Strict 4D containment suppression drops nested redundant regions while preserving genuine duplicate copies. Similarity is `2 * coverage_a * coverage_b / (coverage_a + coverage_b)` (`0` when both are zero); containment metrics expose `coverage_a`, `coverage_b`, and `max(coverage_a, coverage_b)`.
- **Bounded pairwise scheduling (`src/analyzer.cpp`):** Workers steal row indices via `std::atomic<std::size_t>` and launch at most `min(threads, submissions)` futures (`O(threads)` scheduling overhead rather than `O(N^2)`), keeping only pairs passing the reporting threshold plus a local top-10 list. In `approximate` mode, anchor fingerprints are precomputed once per submission.
- **CSV safety (`src/analyzer.cpp`):** `csv_escape()` applies RFC 4180 quoting and prefixes values starting with `=`, `+`, `-`, `@`, `\t`, or `\r` with `'` to prevent spreadsheet formula injection.

## Evaluation results

`testdata/evaluation/` contains **53 labelled pairs** across **12 disjoint problem families** so derived variants never cross the split boundary:

- `dev` split (27 pairs, 13 positive / 14 negative): `dijkstra`, `matrix`, `quicksort`, `stack_calc`, `union_find`, `stl_freq`
- `test` split (26 pairs, held out, 13 positive / 13 negative): `knapsack`, `bfs`, `merge_sort`, `trie`, `binary_search`, `stl_window`
- Starter files: `dev/matrix/mat_starter.cpp`, `test/knapsack/ks_starter.cpp`

Hard cases added include asymmetric copies embedded in ~3.5x larger host programs, non-collinear reordered functions, inserted logging and dead `if (false)` blocks, slightly edited starter code (both copy and independent), independent textbook implementations, and short programs sharing heavy STL boilerplate.

### `dev` split (27 pairs)

| Config | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `consistent`, `exact`, `k=10, t=0.25` | 10 | 3 | 11 | 3 | 0.769 | 0.769 | 0.769 |
| `local`, `exact`, `k=15, t=0.45` | 12 | 3 | 11 | 1 | 0.800 | 0.923 | 0.857 |
| `local`, `approximate`, `k=15, t=0.45` | 12 | 4 | 10 | 1 | 0.750 | 0.923 | 0.828 |
| `local`, `exact`, `k=15, t=0.45, c=0.60` | 13 | 3 | 11 | 0 | 0.812 | 1.000 | 0.897 |
| `local`, `exact`, `k=15, t=0.45, c=0.60` + `mat_starter.cpp` | 12 | 1 | 13 | 1 | 0.923 | 0.923 | 0.923 |
| `local`, `approximate`, `k=15, t=0.45, c=0.60` + `mat_starter.cpp` | 12 | 2 | 12 | 1 | 0.857 | 0.923 | 0.889 |

What the `dev` errors actually were:
- Without `--containment-threshold`, `dijk_large_host.cpp` was the lone FN (`sim=0.398`, `maxC=0.634`); enabling `c=0.60` caught it immediately (`R=1.000`).
- Without `--starter`, `mat_boilerplate_only.cpp` (`sim=0.724`) and `mat_edited_starter_indep.cpp` (`sim=0.698`) were false positives; adding `mat_starter.cpp` eliminated both.
- The remaining `dev` FP is `stl_boilerplate` (`freq_word_count.cpp` vs `freq_top_k_nums.cpp`, `sim=0.672, maxC=0.758`), and the remaining FN with starter exclusion is `mat_embedded.cpp` (`sim=0.165, maxC=0.406`).

### Held-out `test` split (26 pairs, never tuned on)

| Config | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Old baseline (`consistent`, `exact`, `k=10, t=0.25`) | 7 | 2 | 11 | 6 | 0.778 | 0.538 | 0.636 |
| `local`, `exact`, `k=15, t=0.45` | 13 | 0 | 13 | 0 | 1.000 | 1.000 | 1.000 |
| `local`, `approximate`, `k=15, t=0.45` | 13 | 3 | 10 | 0 | 0.812 | 1.000 | 0.897 |
| `local`, `exact`, `k=15, t=0.45, c=0.60` | 13 | 0 | 13 | 0 | 1.000 | 1.000 | 1.000 |
| `local`, `exact`, `k=15, t=0.45, c=0.60` + `ks_starter.cpp` | 13 | 0 | 13 | 0 | 1.000 | 1.000 | 1.000 |
| `local`, `approximate`, `k=15, t=0.45, c=0.60` + `ks_starter.cpp` | 13 | 0 | 13 | 0 | 1.000 | 1.000 | 1.000 |

Note: synthetic pairs remain smaller and cleaner than real coursework. Treat these metrics as regression evidence on controlled transformations, not as expected real-world accuracy.

## Benchmarks

`mila_pipeline` has no `libclang` dependency, so compare benchmarks run in a pure C++ process with zero mapped Clang/LLVM libraries. Both benchmark binaries fork a fresh child process per row and collect `wait4()` `ru_maxrss`, preventing memory high-water marks from bleeding across rows.

```bash
./build-release/mila_bench
./build-release/mila_tokenize_bench testdata/evaluation
python3 benchmarks/run_benchmarks.py --binary ./build-release/mila --current 24 --historical 8 --kgram-size 10 --repeats 3 --threads 1 2 4 8
```

Measured on **AMD Ryzen 5 3550H (4 cores / 8 threads)**, **13 GiB RAM**, **Ubuntu 26.04.1 LTS**, **`g++` 15.2.0**, **Clang 21.1.8**, Release build.

### Pure pairwise comparison (`mila_bench`, no `libclang`, ~220 tokens/file, `k=10`, `local`)

Note: in `approximate` mode, `mila_bench` builds anchor fingerprints inside each pair comparison; `mila analyze` precomputes them once per submission.

| Workload | Mode | Threads | Compare (ms) | Pairs/s | Matches | Peak RSS (MiB) |
|---|---|---:|---:|---:|---:|---:|
| 100 current + 30 hist (7,950 pairs) | `exact` | 1 | 315.4 | 25206.7 | 85 | 7.1 |
| 100 current + 30 hist (7,950 pairs) | `exact` | 2 | 159.3 | 49896.6 | 85 | 7.0 |
| 100 current + 30 hist (7,950 pairs) | `exact` | 4 | 90.5 | 87806.7 | 85 | 6.9 |
| 100 current + 30 hist (7,950 pairs) | `exact` | 8 | 71.6 | 110993.3 | 85 | 6.9 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 1 | 1029.2 | 29052.7 | 332 | 9.8 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 2 | 508.8 | 58763.7 | 332 | 9.5 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 4 | 338.4 | 88355.2 | 332 | 9.5 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 8 | 241.9 | 123613.3 | 332 | 9.7 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 1 | 402.6 | 19748.8 | 133 | 7.1 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 2 | 213.8 | 37178.2 | 133 | 7.0 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 4 | 116.3 | 68379.5 | 133 | 7.0 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 8 | 82.6 | 96225.0 | 133 | 6.8 |
| Adversarial `500x int x = 0;` (2,500 tokens each) | `exact` | 1 | 0.22 | - | 1 region | 4.5 |

### Tokenization only (`mila_tokenize_bench`, 57 real `.cpp` files)

| Threads | Tokenize (ms) | Peak RSS (MiB) |
|---:|---:|---:|
| 1 | 88416.7 | 156.6 |
| 2 | 48588.7 | 224.7 |
| 4 | 30841.6 | 365.7 |
| 8 | 22975.6 | 645.4 |

## Project layout

```text
include/mila/
  tokenizer.hpp        Token/diagnostic types and tokenize_file()
  pipeline.hpp         Normalization, rolling hash, starter filter, matchers, scoring
  thread_pool.hpp      Fixed-size C++ stdlib thread pool
  analyzer.hpp         Batch discovery, bounded scheduling, report helpers
  evaluation.hpp       Label CSV loader, confusion matrix, evaluation runner
src/
  tokenizer/clang_tokenizer.cpp
  pipeline.cpp
  analyzer.cpp
  evaluation.cpp
  main.cpp             CLI entry point (tokenize, analyze, evaluate)
tests/
  unit/                8 GoogleTest unit, differential, and adversarial suites
  integration/         CLI subprocess tests (including 1/2/4/8 thread determinism)
testdata/
  milestone1/          Tokenizer fixtures (CRLF, empty, header isolation, bad UTF-8)
  evaluation/          53-pair disjoint dev/test dataset and starter files
benchmarks/
  mila_bench.cpp           Pure pairwise-comparison benchmark (no libclang)
  mila_tokenize_bench.cpp  Isolated tokenization benchmark
  run_benchmarks.py        End-to-end CLI scaling and determinism verifier
```

## Known limitations

- **Lexical only:** Does not detect semantic equivalence, algorithmically equivalent rewrites, or heavy structural refactoring.
- **Short idiomatic C++ programs:** Heavily templated or boilerplate-heavy short programs (like `freq_word_count.cpp` vs `freq_top_k_nums.cpp`) still produce false positives under `local` normalization.
- **Small copies in very large hosts:** Even with `--containment-threshold`, a short helper inside a much larger program with starter code excluded can fall below the cutoff (`mat_embedded.cpp` scored `maxC=0.406` once `mat_starter.cpp` was removed).
- **Non-collinear reordering:** `local` finds moved functions individually, while `approximate` chaining links only fragments appearing in the same relative order.
- **Edited starter code:** `--starter` masks exact verified starter k-grams; edits inside a starter block stop matching the mask on the edited lines.
- **`libclang` parse overhead:** Full translation-unit parsing remains the dominant runtime and memory cost on real submissions with standard headers (23 s / 645 MiB at 8 threads for 57 files, vs 64 ms / 7.0 MiB for 7,950 pairwise comparisons).
- **Single-file submissions and input limits:** Multi-file C++ projects, files over 64 MiB, and files containing NUL / invalid UTF-8 bytes are unsupported/rejected.
- **Hot-bucket cap:** Extremely repetitive k-grams are capped at `65536` attempts per hash bucket to prevent quadratic blowups; skipped counts are recorded in `hot_kgrams_skipped`.
- **Sanitizer gap:** No ASan/TSan run was executed because system `libclang` is uninstrumented.
