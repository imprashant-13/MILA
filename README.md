# MILA

MILA is an offline Linux CLI tool written in C++23 for checking batches of single-file C++ submissions for lexical similarity. It prints matching line ranges, source snippets, coverage, and containment metrics so a human reviewer knows which pairs to inspect first. It does not prove plagiarism or claim semantic equivalence.

Everything runs locally with no network access, no web UI, no database, and no Docker. Submitted files are parsed as text only and are never compiled into binaries or executed.

## Requirements

Tested on Ubuntu 26.04.1 LTS (x86_64) with:

- `g++` 15.2.0 (C++23)
- CMake 4.2.3 and GNU Make
- `libclang-21-dev` (Clang 21.1.8, providing `clang-c/Index.h` and `libclang.so`)
- `libgtest-dev` (GoogleTest 1.17.0; optional if building with `-DBUILD_TESTING=OFF`)
- Python 3 and `/usr/bin/time` (optional, for `benchmarks/run_benchmarks.py`)

```bash
sudo apt-get install build-essential cmake libclang-21-dev libgtest-dev
```

CMake looks for a matching `(include, lib)` pair from the same `/usr/lib/llvm-<major>` prefix (newest major version first). You can override it with `-DMILA_LLVM_VERSION=<N>` or pass `-DMILA_LIBCLANG_INCLUDE_DIR=... -DMILA_LIBCLANG_LIBRARY=...` directly.

## Build and test

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

To build Release binaries along with the two standalone benchmark executables:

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

- `--current DIR` (required): folder of current `.cpp` submissions (scanned non-recursively).
- `--output DIR` (required): must not exist yet or must be empty. Symlinks and non-empty directories are rejected so earlier runs are never clobbered.
- `--historical DIR` (optional): compares current vs current and current vs historical, never historical vs historical (`N*(N-1)/2 + N*H` pairs).
- `--starter FILE` (optional, repeatable): instructor-provided starter code. Duplicate paths are ignored, and exact-verified starter k-grams are excluded from both matched regions and the comparable-token count.
- `--normalization local|consistent|structural` (default: `local`):
  - `local`: hashes identifiers as `ID` so copied functions still match when moved or preceded by unrelated code, then checks a region-local 1-to-1 identifier mapping while extending each match.
  - `consistent`: numbers distinct identifiers globally per file (`VAR_1`, `VAR_2`, ...). Stricter at small `k`, but misses copied functions shifted by earlier helper code.
  - `structural`: replaces every identifier with `ID` with no bijection check. Highest recall, noisier on short snippets.
- `--mode exact|approximate` (default: `exact`):
  - `exact`: maximal contiguous k-gram matches.
  - `approximate`: finds shorter verified anchors (`max(4, k/2)` for `k >= 6`), chains collinear non-overlapping anchors separated by at most `--max-gap` tokens in both files, and keeps anchors or chains with at least `k` verified tokens. Bridged gap tokens never count toward coverage.
- `--max-gap G` (default: `6`): max gap in tokens per side for `approximate` mode (warns if passed explicitly in `exact` mode).
- `--kgram-size K` (default: `10`, must be `>= 1`): minimum contiguous or chained verified token length.
- `--threshold T` (default: `0.0` for `analyze`, `0.25` for `evaluate`; finite in `[0, 1]`): reports pairs with at least one match and `similarity >= T`. The `analyze` default `0.0` keeps every matching pair and is not a calibrated cutoff.
- `--containment-threshold T` (optional, finite in `[0, 1]`): also reports pairs where `max(coverage_a, coverage_b) >= T`, which helps surface small copied functions inside much larger programs.
- `--threads N` (optional): `0` or omitted picks `min(hardware_concurrency, 8)`, capped to the number of submissions. Use `--threads 1` for sequential runs.

Reports are written to a hidden sibling temp directory and renamed into place atomically when the run finishes:

```text
results/assignment/
├── summary.txt      # counts, settings, top 10 pairs, and review note
├── comparisons.csv  # RFC 4180 CSV with spreadsheet formula neutralization
├── errors.txt       # written when files were skipped or produced warnings
└── matches/
    └── <safe_a>__<safe_b>__<fnv1a64>.txt  # line/col ranges, metrics, starter counts, snippets
```

`comparisons.csv` columns:

```text
submission_a,path_a,submission_b,path_b,comparison_type,matching_regions,longest_region_tokens,approx_chains,gap_tokens,coverage_a,coverage_b,similarity,containment_a,containment_b,max_containment
```

Timing lines (`preprocess_ms`, `compare_ms`, `total_ms`) go to `stdout` instead of `summary.txt`, so report files stay byte-for-byte identical across thread counts.

### Tokenize individual files

```bash
./build/mila tokenize [--] path/to/file_a.cpp [path/to/file_b.cpp ...]
```

Prints `<path>:<line>:<column> <kind> <escaped_spelling>` to `stdout` and diagnostics to `stderr`. Use `--` before filenames starting with `-`.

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

Defaults: `--split test` (`dev|test|all`), `--normalization local`, `--mode exact`, `--kgram-size 10`, `--max-gap 6`, `--threshold 0.25`. Validates UTF-8 BOM, strict `0`/`1` labels, non-empty columns, valid split names, and empty files; errored pairs are listed without skewing `pairs_evaluated`.

Exit codes: `0` success (or `-h`/`--help`), `1` runtime/file error, `2` bad CLI arguments.

## How it works

- **Tokenization (`src/tokenizer/clang_tokenizer.cpp`):** Reads each file once, enforces a 64 MiB cap (and libclang's `unsigned` offset limit), checks UTF-8 and rejects NUL bytes, and hands that buffer to `clang_parseTranslationUnit2` (`-std=c++23 -x c++`) via `CXUnsavedFile` so libclang parses the exact bytes validated. Only the main-file range is tokenized (included headers never leak into the token list) and comments are stripped. Missing headers on `#include`/`#include_next` lines and non-fatal warnings go to `errors.txt` without marking the file failed; lexical/preprocessor errors (such as unterminated strings/comments) and `#error` directives fail it.
- **Hashing, verification, and scoring (`src/pipeline.cpp`):** Token hashes use FNV-1a 64-bit (kind byte, little-endian length, raw bytes) with a SplitMix64 finalizer, combined into polynomial rolling hashes mod `2^64` (odd base `0x9e3779b185ebca87`). Candidate lookup indexes the smaller fingerprint list, stops early once both files reach 100% non-starter coverage, and caps repetitive buckets at `65536` attempts (`hot_kgrams_skipped`). Redundant nested regions are dropped while distinct copies stay. Similarity is `2 * coverage_a * coverage_b / (coverage_a + coverage_b)` (`0` when both are zero).
- **Scheduling (`src/analyzer.cpp`):** Workers pull row indices from a `std::atomic<std::size_t>` counter, launching at most `min(threads, submissions)` futures (`O(threads)` scheduling overhead). Only pairs passing the report threshold plus a per-worker top-10 list are kept. In `approximate` mode, anchor fingerprints are computed once per submission.
- **CSV safety (`src/analyzer.cpp`):** `csv_escape()` applies RFC 4180 quoting and prefixes cells starting with `=`, `+`, `-`, `@`, `\t`, or `\r` with `'` to stop spreadsheet formula injection.

## Evaluation results

`testdata/evaluation/` holds **53 labelled pairs** across **12 disjoint problem families**, keeping derived variants strictly inside one split:

- `dev` split (27 pairs: 13 positive / 14 negative): `dijkstra`, `matrix`, `quicksort`, `stack_calc`, `union_find`, `stl_freq`
- `test` split (26 pairs, held out: 13 positive / 13 negative): `knapsack`, `bfs`, `merge_sort`, `trie`, `binary_search`, `stl_window`
- Starter files: `dev/matrix/mat_starter.cpp`, `test/knapsack/ks_starter.cpp`

It includes exact copies, renamed identifiers, whitespace/comment edits, small edits, functions embedded in ~3.5x larger hosts, reordered functions, inserted logging and dead `if (false)` blocks, edited starter code (both copied and independent), independent solutions, different algorithms, and short programs sharing STL boilerplate.

All 57 unit and integration tests pass, including `Evaluation.DatasetIntegrityAndNoSplitLeakage`, `Evaluation.RejectsInvalidOptionsAndIsolatesFileErrors`, and `Evaluation.ContainmentStarterAndApproximateWorkEndToEnd`.

### `dev` split (27 pairs)

| Config | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `consistent`, `exact`, `k=10, t=0.25` | 10 | 3 | 11 | 3 | 0.769 | 0.769 | 0.769 |
| `local`, `exact`, `k=15, t=0.45` | 12 | 3 | 11 | 1 | 0.800 | 0.923 | 0.857 |
| `local`, `exact`, `k=15, t=0.45, c=0.60` | 13 | 3 | 11 | 0 | 0.812 | 1.000 | 0.897 |
| `local`, `exact`, `k=15, t=0.45, c=0.60` + `mat_starter.cpp` | 12 | 1 | 13 | 1 | 0.923 | 0.923 | 0.923 |
| `local`, `approximate`, `k=15, t=0.45, c=0.60` + `mat_starter.cpp` | 12 | 2 | 12 | 1 | 0.857 | 0.923 | 0.889 |

What those `dev` errors actually were:
- Without `--containment-threshold`, `dijk_large_host.cpp` was the only FN (`sim=0.398`, `maxC=0.634`); turning on `c=0.60` caught it.
- Without `--starter`, `mat_boilerplate_only.cpp` (`sim=0.724`) and `mat_edited_starter_indep.cpp` (`sim=0.698`) were false positives; adding `mat_starter.cpp` cleared both.
- The remaining `dev` FP is `stl_boilerplate` (`freq_word_count.cpp` vs `freq_top_k_nums.cpp`, `sim=0.672, maxC=0.758`), and the remaining FN with starter exclusion is `mat_embedded.cpp` (`sim=0.165, maxC=0.406`).

### Held-out `test` split (26 pairs, never tuned on) and combined `all` (53 pairs)

| Split / Config | TP | FP | TN | FN | Precision | Recall | F1 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `test`: `local`, `exact`, `k=15, t=0.45` | 13 | 0 | 13 | 0 | 1.000 | 1.000 | 1.000 |
| `test`: `local`, `approximate`, `k=15, t=0.45` | 13 | 3 | 10 | 0 | 0.812 | 1.000 | 0.897 |
| `test`: `local`, `approximate`, `k=15, t=0.45, c=0.60` + `ks_starter.cpp` | 13 | 0 | 13 | 0 | 1.000 | 1.000 | 1.000 |
| `all`: `local`, `exact`, `k=15, t=0.45, c=0.60` | 26 | 3 | 24 | 0 | 0.897 | 1.000 | 0.945 |

These synthetic examples are smaller and cleaner than real coursework. Treat the numbers as regression checks on known edits, not as real-world accuracy guarantees.

## Benchmarks

`mila_pipeline` has no `libclang` dependency, so compare benchmarks run in a pure C++ process with no Clang or LLVM libraries mapped. Both benchmark binaries fork a fresh child per row and read `wait4()` `ru_maxrss` so peak RSS does not bleed between rows.

```bash
./build-release/mila_bench
./build-release/mila_tokenize_bench testdata/evaluation
python3 benchmarks/run_benchmarks.py --binary ./build-release/mila --current 24 --historical 8 --kgram-size 10 --repeats 3 --threads 1 2 4 8
```

Measured on **AMD Ryzen 5 3550H (4 cores / 8 threads)**, **13 GiB RAM**, **Ubuntu 26.04.1 LTS**, **`g++` 15.2.0**, **Clang 21.1.8**, Release build.

### Pure pairwise comparison (`mila_bench`, no `libclang`, ~220 tokens/file, `k=10`, `local`)

In `approximate` mode, `mila_bench` builds anchor fingerprints per pair; `mila analyze` precomputes them once per submission.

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
  unit/                8 GoogleTest unit, differential, adversarial, and eval suites
  integration/         CLI subprocess tests (incl. thread determinism)
testdata/
  milestone1/          Tokenizer fixtures (CRLF, empty, header isolation, bad UTF-8)
  evaluation/          53-pair disjoint dev/test dataset and starter files
benchmarks/
  mila_bench.cpp           Pure pairwise-comparison benchmark (no libclang)
  mila_tokenize_bench.cpp  Isolated tokenization benchmark
  run_benchmarks.py        End-to-end CLI scaling and determinism verifier
```

## Known limitations

- **Lexical only:** Cannot detect semantic equivalence, algorithmically equivalent rewrites, or heavy structural changes.
- **Short idiomatic C++ programs:** Boilerplate-heavy short programs (such as `freq_word_count.cpp` vs `freq_top_k_nums.cpp`) can still trigger false positives under `local` normalization.
- **Small copies in much larger hosts:** Even with `--containment-threshold`, a short helper inside a much larger program can drop below the cutoff after starter exclusion (`mat_embedded.cpp` fell to `maxC=0.406` once `mat_starter.cpp` was masked).
- **Non-collinear reordering:** `local` finds moved functions individually, while `approximate` chaining links only fragments in the same relative order.
- **Boundary-overlapping anchors in `approximate` mode:** If an inserted statement sits between identical lines, both adjacent anchors can extend into the same shared delimiter (such as `;`) and overlap by one token. Because `compare_approximate()` requires strictly non-overlapping anchors, that pair is skipped from chaining.
- **Edited starter code:** `--starter` masks exact verified starter k-grams, so edits inside a starter block stop matching on the edited lines.
- **`libclang` parse cost:** Full translation-unit parsing dominates both runtime and memory on real submissions with standard headers (23 s / 645 MiB at 8 threads for 57 files, vs 72 ms / 6.9 MiB for 7,950 pairwise comparisons).
- **Single-file submissions and input limits:** Multi-file projects, files over 64 MiB, and files with NUL or invalid UTF-8 bytes are unsupported or rejected.
- **Hot-bucket cap:** Very repetitive k-grams are capped at `65536` attempts per hash bucket to avoid quadratic blowups; skipped counts show up in `hot_kgrams_skipped`.
- **Sanitizer gap:** ASan/TSan were not run because system `libclang` is uninstrumented.

## License

MIT License. See [LICENSE](LICENSE) (`Copyright (c) 2026 Prashant Kumar`).
