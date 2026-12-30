# MILA

MILA is an offline Linux command-line tool written in C++23 that checks batches of single-file C++ submissions for lexical similarity.It produces matching line ranges, source snippets and coverage metrics so a reviewer knows where to look.It does not prove plagiarism or claim semantic equivalence.

Everything runs locally with no network access,no web UI,no database and no Docker.Submitted files are analyzed as text only and are never compiled into executables or executed.

## License

MIT License. See [LICENSE](LICENSE) (`Copyright (c) 2026 Prashant Kumar`).

## Requirements

Tested on Ubuntu 26.04.1 LTS (x86_64) with:

- `g++` 15.2.0 (C++23)
- CMake 4.2.3 and GNU Make
- `libclang-21-dev` (Clang 21.1.8, providing `clang-c/Index.h` and `libclang.so`)
- `libgtest-dev` (GoogleTest 1.17.0; optional if configured with `-DBUILD_TESTING=OFF`)
- Python 3 and `/usr/bin/time` (only for `benchmarks/run_benchmarks.py`)

```bash
sudo apt-get install build-essential cmake libclang-21-dev libgtest-dev
```

## Build and test

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

To build the Release binary and standalone benchmark tool:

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
  --threads 4
```

Options:

- `--current DIR` (required): directory of current `.cpp` submissions (scanned non-recursively).
- `--output DIR` (required): must be absent or an empty directory. Symlinks and non-empty directories are rejected so prior results are never overwritten.
- `--historical DIR` (optional): compares current vs current and current vs historical, never historical vs historical (`N*(N-1)/2 + N*H` pairs).
- `--starter FILE` (optional, repeatable): instructor-provided starter code. Verified k-grams matching any starter file are excluded from both reported regions and the comparable-token denominator.
- `--normalization local|consistent|structural` (default: `local`):
  - `local`: hashes identifiers as `ID` so copied functions match even when moved or preceded by unrelated code, then verifies a region-local 1-to-1 identifier bijection when extending each match.
  - `consistent`: numbers distinct identifiers globally per file (`VAR_1`, `VAR_2`, ...). Higher precision at small `k`, but misses copied functions shifted by earlier helper code.
  - `structural`: replaces every identifier with `ID` without checking bijection. Highest recall, slightly looser on short matches (for example `a = b + c` matches `x = x + x`).
- `--mode exact|approximate` (default: `exact`):
  - `exact`: verified maximal contiguous k-gram matches.
  - `approximate`: seeds with shorter verified anchors (`max(4, k/2)` for `k >= 6`), chains collinear non-overlapping anchors separated by at most `--max-gap` tokens in both files, and accepts either a single anchor of length `>= k` or a chain whose total verified tokens reach `>= k`. Coverage counts verified anchor tokens only, never bridged gap tokens.
- `--max-gap G` (default: `6`): maximum gap in tokens per side when chaining anchors in `approximate` mode.
- `--kgram-size K` (default: `10`, must be `>= 1`): minimum contiguous or chained verified token length.
- `--threshold T` (default: `0.0`, finite in `[0, 1]`): reports pairs with at least one accepted region and `similarity >= T`. The CLI default `0.0` shows all matching pairs and is not a calibrated plagiarism cutoff.
- `--threads N` (optional): `0` or omitted picks `min(hardware_concurrency, 8)`. Use `--threads 1` for sequential execution.

Reports are written to a hidden sibling temp directory and renamed into place atomically when the run succeeds:

```text
results/assignment/
├── summary.txt      # deterministic counts, settings, top 10 pairs, and review caveats
├── comparisons.csv  # RFC 4180 CSV with formula injection neutralized
├── errors.txt       # created only when files were skipped or emitted warnings
└── matches/
    └── <safe_a>__<safe_b>__<fnv1a64>.txt  # line/col ranges, metrics, starter counts, snippets
```

`comparisons.csv` columns:

```text
submission_a,path_a,submission_b,path_b,comparison_type,matching_regions,longest_region_tokens,approx_chains,gap_tokens,coverage_a,coverage_b,similarity
```

Wall-clock timings(`preprocess_ms`, `compare_ms`, `total_ms`) are printed to `stdout` instead of `summary.txt`, so generated report files stay byte-for-byte identical across thread counts.

### Tokenize individual files

```bash
./build/mila tokenize path/to/file_a.cpp [path/to/file_b.cpp ...]
```

Prints `<path>:<line>:<column> <kind> <escaped_spelling>` to `stdout` and diagnostics to `stderr`.

### Evaluate on a labelled dataset

```bash
./build/mila evaluate \
  --dataset testdata/evaluation \
  --split test \
  --normalization local \
  --mode exact \
  --kgram-size 15 \
  --threshold 0.45
```

Accepts the same `--normalization`, `--mode`, `--max-gap`, `--starter`, `--kgram-size`, and `--threshold` flags as `analyze`. Reads `labels.csv` (`submission_a,submission_b,label,relationship,split,family`), caches preprocessed files and prints confusion matrix counts(`TP`, `FP`, `TN`, `FN`) precision,recall,F1(zero denominators return `0`) and per-relationship hits.

Exit codes: `0` success, `1` runtime/file error, `2` invalid CLI arguments.

## How it works

- **Tokenization (`src/tokenizer/clang_tokenizer.cpp`):** Reads each file once, enforces a 64 MiB cap (and libclang's `unsigned` offset limit), validates UTF-8 and rejects NUL bytes, and passes that buffer via `CXUnsavedFile` to `clang_parseTranslationUnit2` (`-std=c++23 -x c++`). Only the main-file byte range is tokenized, so included headers never leak into the token stream, and `CXToken_Comment` tokens are filtered out. Missing `#include` headers (verified against `#include` / `#include_next` lines), non-lexical parse/semantic diagnostics, and diagnostics inside headers are recorded as warnings; lexical/preprocessor errors, main-file `#error`, and libclang's `"missing terminating ... character"` warning fail tokenization.
- **Rolling hash and verification (`src/pipeline.cpp`):** Hashes each `(kind, normalized)` token with FNV-1a 64-bit (kind byte, little-endian 64-bit length, raw bytes) plus SplitMix64 finalization, then rolls windows modulo `2^64` with odd base `0x9e3779b185ebca87`. Every candidate hit is verified against actual normalized tokens (plus a region-local 1-to-1 bijection in `local` mode), so hash collisions cannot produce fake matches. Coverage uses boolean masks so overlapping regions never double-count tokens, and similarity is `2 * coverage_A * coverage_B / (coverage_A + coverage_B)` (`0` when both are zero).
- **Bounded pairwise scheduling (`src/analyzer.cpp`):** Instead of queueing one future/task per pair (`O(N^2)` memory), workers steal row indices via `std::atomic<std::size_t>` and launch at most `min(threads, submissions)` futures. Each worker keeps only pairs passing `--threshold` plus a local top-10 list for `summary.txt`.
- **Differential testing (`tests/unit/differential_test.cpp`):** Fixed-seed randomized tests compare `compare_fingerprinted` directly against the independent non-hash `compare_baseline` across all three normalization modes, repeated-token sequences, overlapping matches, unrelated files, small edits, and starter masks.
- **CSV safety (`src/analyzer.cpp`):** `csv_escape()` applies RFC 4180 quoting and prefixes values starting with `=`, `+`, `-`, `@`, `\t`, or `\r` with `'` to prevent spreadsheet formula injection.

## Evaluation results

`testdata/evaluation/` contains 39 labelled pairs across 8 disjoint problem families so derived variants never cross the split boundary:

- `dev` split (20 pairs, 9 positive / 11 negative): `dijkstra`, `matrix`, `quicksort`, `stack_calc`
- `test` split (19 pairs, held out, 9 positive / 10 negative): `knapsack`, `bfs`, `merge_sort`, `trie`
- Starter files: `dev/matrix/mat_starter.cpp`, `test/knapsack/ks_starter.cpp`

### `dev` split (tuning done strictly on `dev`)

At `k = 10, threshold = 0.25, mode = exact` (no starter exclusion):

| Normalization | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `consistent` (global `VAR_i`) | 7 | 1 | 10 | 2 | 0.875 | 0.778 | 0.824 |
| `structural` (`ID` only) | 9 | 7 | 4 | 0 | 0.563 | 1.000 | 0.720 |
| `local` (`ID` + bijection) | 9 | 7 | 4 | 0 | 0.563 | 1.000 | 0.720 |

At `k = 10, t = 0.25`, `local` and `structural` hit 7 false positives because common C++ idioms (such as `std::vector<int>(static_cast<size_t>(ID))` and index loops) share short 10-token spans. Sweeping `k` and `threshold` on `dev` (240 configs) resolved those collisions:

| Config (`dev`, 20 pairs) | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `local`, `exact`, `k=15, t=0.45` | 9 | 1 | 10 | 0 | 0.900 | 1.000 | 0.947 |
| `local`, `approximate` (`max-gap=6`), `k=15, t=0.50` | 9 | 1 | 10 | 0 | 0.900 | 1.000 | 0.947 |
| `local`, `exact`, `k=15, t=0.45` + `mat_starter.cpp` | 8 | 0 | 11 | 1 | 1.000 | 0.889 | 0.941 |

Excluding `mat_starter.cpp` removed the `mat_boilerplate_only.cpp` false positive (0 FP), while pushing `mat_embedded.cpp` below `t = 0.45` because once `Matrix` was excluded, the copied `multiply()` function covered less than 45% of the larger histogram program.

### Held-out `test` split (evaluated once, never tuned on)

| Config (`test`, 19 pairs) | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Old baseline (`consistent`, `exact`, `k=10, t=0.25`) | 5 | 0 | 10 | 4 | 1.000 | 0.556 | 0.714 |
| `dev` winner (`local`, `exact`, `k=15, t=0.45`) | 9 | 0 | 10 | 0 | 1.000 | 1.000 | 1.000 |
| `dev` approx (`local`, `approximate`, `max-gap=6`, `k=15, t=0.50`) | 9 | 0 | 10 | 0 | 1.000 | 1.000 | 1.000 |
| `dev` winner + `ks_starter.cpp` | 9 | 0 | 10 | 0 | 1.000 | 1.000 | 1.000 |

All three `embedded_function` / `renamed_embedded` positives on `test` moved from `0/3` (`consistent`) to `3/3` (`local`). 19 synthetic pairs is still a small controlled benchmark, so treat these numbers as proof that the normalization fix handles the tested transformations, not as real-world classroom accuracy.

## Benchmarks

Reproduce separate tokenization and pairwise-comparison benchmarks with:

```bash
./build-release/mila_bench testdata/evaluation
```

For end-to-end CLI scaling (also checking `comparisons.csv` byte-for-byte against `--threads 1`):

```bash
python3 benchmarks/run_benchmarks.py \
  --binary ./build-release/mila \
  --current 24 --historical 8 --kgram-size 10 --repeats 3 --threads 1 2 4 8
```

Measured on **AMD Ryzen 5 3550H (4 cores / 8 threads)**, **13 GiB RAM**, **Ubuntu 26.04.1 LTS**, **`g++` 15.2.0**, **Clang 21.1.8**, Release build (`./build-release/mila_bench`).

### Tokenization only (`testdata/evaluation`, 39 `.cpp` files, 15,900 tokens)

| Threads | Tokenize (ms) | Files/s | Peak RSS (MiB) |
|---:|---:|---:|---:|
| 1 | 63289.9 | 0.6 | 441.3 |
| 2 | 34013.0 | 1.1 | 441.3 |
| 4 | 22204.4 | 1.8 | 441.3 |
| 8 | 14383.7 | 2.7 | 699.1 |

### Pure pairwise comparison only (~220 tokens/file, `k=10`, `local`)

| Workload | Mode | Threads | Compare (ms) | Pairs/s | Matches | Peak RSS (MiB) |
|---|---|---:|---:|---:|---:|---:|
| 100 current + 30 hist (7,950 pairs) | `exact` | 1 | 276.8 | 28717.7 | 85 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `exact` | 2 | 155.7 | 51073.0 | 85 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `exact` | 4 | 104.1 | 76373.7 | 85 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `exact` | 8 | 82.9 | 95929.2 | 85 | 441.3 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 1 | 1140.8 | 26209.0 | 332 | 441.3 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 2 | 514.4 | 58121.1 | 332 | 441.3 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 4 | 330.2 | 90548.6 | 332 | 441.3 |
| 200 current + 50 hist (29,900 pairs) | `exact` | 8 | 244.9 | 122108.5 | 332 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 1 | 396.2 | 20064.4 | 134 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 2 | 220.6 | 36044.4 | 134 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 4 | 141.6 | 56135.0 | 134 | 441.3 |
| 100 current + 30 hist (7,950 pairs) | `approximate` | 8 | 88.3 | 90059.1 | 134 | 441.3 |

`Peak RSS` is `getrusage(RUSAGE_SELF)` high-water mark. Because `mila_bench` links `libclang`, its baseline `ru_maxrss` includes the mapped Clang/LLVM runtime in addition to the corpus. Tokenization dominates end-to-end runtime (tens of seconds for 39 files including standard headers), while pairwise comparison scales to ~122k pairs/s on 8 threads.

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
  unit/                7 GoogleTest unit and differential test suites
  integration/         CLI subprocess tests (including 1/2/4/8 thread determinism)
testdata/
  milestone1/          Tokenizer fixtures (CRLF, empty, header isolation, bad UTF-8)
  evaluation/          39-pair disjoint dev/test dataset and starter files
benchmarks/
  mila_bench.cpp       Separate tokenization and pairwise-comparison benchmark
  run_benchmarks.py    End-to-end CLI benchmark and determinism verifier
```

## Known limitations

- **Lexical only:** Does not detect semantic equivalence, algorithmically equivalent rewrites, or heavy structural refactoring.
- **Asymmetric copies:** Harmonic-mean coverage penalizes a small copied helper inside a much larger file (seen on `mat_embedded.cpp` once `mat_starter.cpp` was excluded).
- **Non-collinear reordering:** `local` finds moved functions individually, but `approximate` chaining only links fragments in the same relative order.
- **Edited starter code:** `--starter` masks exact verified starter k-grams, so minor edits inside starter code stop matching the mask on the edited lines.
- **Idiom noise at low `k`/`t`:** At `k <= 10` and low thresholds, `local` and `structural` flag common C++ idioms; use higher values such as `--kgram-size 15 --threshold 0.45` when reviewing batches.
- **Single-file submissions only:** Multi-file C++ projects are out of scope.
- **`libclang` parse overhead:** Parsing a full translation unit per file is the main runtime bottleneck when submissions include standard library headers.
- **Input limits:** Files over 64 MiB or containing NUL / invalid UTF-8 bytes are rejected.
- **Sanitizer gap:** No ASan/TSan run was executed because system `libclang` is uninstrumented.
