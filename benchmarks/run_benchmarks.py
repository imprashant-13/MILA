#!/usr/bin/env python3
"""Generate a reproducible synthetic C++23 corpus in /tmp and benchmark MILA."""

import argparse
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path


def make_submission(idx: int, shared_block: str | None) -> str:
  v1 = f"val_{idx}_a"
  v2 = f"acc_{idx}_b"
  v3 = f"item_{idx}_c"
  fn = f"process_{idx}"
  extra = f"""
int helper_{idx}(int limit) {{
  int {v2} = {idx % 17};
  for (int {v3} = 0; {v3} < limit; ++{v3}) {{
    if ({v3} % 3 == 0) {v2} += {v3} * 2;
    else {v2} -= {v3} % 5;
  }}
  return {v2};
}}
"""
  copied = f"\n{shared_block}\n" if shared_block else ""
  return f"""#include <algorithm>
#include <iostream>
#include <vector>

static int {fn}(const std::vector<int>& {v1}) {{
  int {v2} = 0;
  for (size_t i = 0; i < {v1}.size(); ++i) {{
    int {v3} = {v1}[i] + {idx % 11};
    if ({v3} > 10) {{
      {v2} += {v3} - 3;
    }} else {{
      {v2} += {v3} * 2;
    }}
  }}
  return {v2};
}}
{extra}{copied}
int main() {{
  std::vector<int> data_{idx}{{{idx % 7}, {(idx * 3) % 13}, {(idx * 5) % 19}, {(idx * 7) % 23}}};
  int out_{idx} = {fn}(data_{idx}) + helper_{idx}(12);
  std::cout << out_{idx} << '\\n';
  return 0;
}}
"""


SHARED_SNIPPET = """
static int shared_block(const std::vector<int>& xs, int threshold) {
  int best = 0;
  int running = 0;
  for (int x : xs) {
    if (x >= threshold) {
      running += x;
      if (running > best) best = running;
    } else {
      running = 0;
    }
  }
  return best;
}
"""


def generate_corpus(root: Path, n_current: int, n_historical: int) -> tuple[Path, Path]:
  cur = root / "current"
  hist = root / "historical"
  cur.mkdir(parents=True)
  hist.mkdir(parents=True)
  for i in range(n_current):
    block = SHARED_SNIPPET if (i % 10 == 0) else None
    (cur / f"cur_{i:03d}.cpp").write_text(make_submission(i, block))
  for j in range(n_historical):
    block = SHARED_SNIPPET if (j % 8 == 0) else None
    (hist / f"hist_{j:03d}.cpp").write_text(make_submission(1000 + j, block))
  return cur, hist


def parse_metrics(stdout: str, stderr: str) -> dict[str, float]:
  metrics: dict[str, float] = {}
  for key, pattern in [
      ("preprocess_ms", r"preprocess_ms=([0-9.]+)"),
      ("compare_ms", r"compare_ms=([0-9.]+)"),
      ("total_ms", r"total_ms=([0-9.]+)"),
  ]:
    m = re.search(pattern, stdout)
    if not m:
      raise RuntimeError(f"Missing {key} in stdout:\n{stdout}")
    metrics[key] = float(m.group(1))
  rss = re.search(r"Maximum resident set size \(kbytes\):\s*([0-9]+)", stderr)
  if not rss:
    raise RuntimeError(f"Missing peak RSS in /usr/bin/time output:\n{stderr}")
  metrics["peak_rss_mib"] = int(rss.group(1)) / 1024.0
  return metrics


def main() -> int:
  parser = argparse.ArgumentParser()
  parser.add_argument("--binary", required=True, help="Path to Release mila executable")
  parser.add_argument("--current", type=int, default=80)
  parser.add_argument("--historical", type=int, default=25)
  parser.add_argument("--kgram-size", type=int, default=10)
  parser.add_argument("--repeats", type=int, default=3)
  parser.add_argument("--threads", type=int, nargs="+", default=[1, 2, 4, 8])
  args = parser.parse_args()
  if args.current < 1:
    parser.error("--current must be at least 1")
  if args.historical < 0:
    parser.error("--historical must be non-negative")
  if args.kgram_size < 1:
    parser.error("--kgram-size must be at least 1")
  if args.repeats < 1:
    parser.error("--repeats must be at least 1")
  if any(t < 1 for t in args.threads):
    parser.error("all --threads values must be at least 1")
  if 1 not in args.threads:
    parser.error("--threads must include 1 as the sequential baseline")

  binary = str(Path(args.binary).resolve())
  time_bin = shutil.which("time") or "/usr/bin/time"
  if not Path(time_bin).exists():
    print("Error: /usr/bin/time not found", file=sys.stderr)
    return 1

  n_pairs = args.current * (args.current - 1) // 2 + args.current * args.historical
  with tempfile.TemporaryDirectory(prefix="mila_bench_") as tmp:
    root = Path(tmp)
    cur_dir, hist_dir = generate_corpus(root, args.current, args.historical)

    # Warmup run to stabilize OS page cache.
    warm_out = root / "warmup"
    subprocess.run(
        [binary, "analyze", "--current", str(cur_dir), "--historical", str(hist_dir),
         "--output", str(warm_out), "--threads", "1", "--kgram-size", str(args.kgram_size)],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )

    ref_csv: bytes | None = None
    rows = []
    ordered_threads = [1] + [t for t in args.threads if t != 1]
    for t in ordered_threads:
      samples = []
      for r in range(args.repeats):
        out_dir = root / f"out_t{t}_r{r}"
        proc = subprocess.run(
            [time_bin, "-v", binary, "analyze", "--current", str(cur_dir),
             "--historical", str(hist_dir), "--output", str(out_dir),
             "--threads", str(t), "--kgram-size", str(args.kgram_size)],
            check=True, text=True, capture_output=True,
        )
        samples.append(parse_metrics(proc.stdout, proc.stderr))
        csv_bytes = (out_dir / "comparisons.csv").read_bytes()
        if t == 1 and ref_csv is None:
          ref_csv = csv_bytes
        elif csv_bytes != ref_csv:
          raise RuntimeError(f"comparisons.csv mismatch for threads={t}, repeat={r}")
      med = {k: statistics.median(s[k] for s in samples) for k in samples[0]}
      rows.append((t, med))
    rows.sort(key=lambda item: item[0])

    base = dict(rows)[1]
    t1 = base["total_ms"]
    p1 = base["preprocess_ms"]
    c1 = base["compare_ms"]
    print(f"Dataset: current={args.current}, historical={args.historical}, pairs={n_pairs}, k={args.kgram_size}, repeats={args.repeats}")
    print(f"All runs matched --threads 1 comparisons.csv byte-for-byte.")
    print()
    print("| Threads | Preprocess (ms) | Compare (ms) | Total (ms) | Speedup (Total) | Speedup (Preprocess) | Speedup (Compare) | Pairs/s | Peak RSS (MiB) |")
    print("|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
    for t, m in rows:
      print(
          f"| {t} | {m['preprocess_ms']:.1f} | {m['compare_ms']:.1f} | {m['total_ms']:.1f} "
          f"| {t1 / m['total_ms']:.2f}x | {p1 / m['preprocess_ms']:.2f}x | {c1 / m['compare_ms']:.2f}x "
          f"| {n_pairs / (m['total_ms'] / 1000.0):.1f} | {m['peak_rss_mib']:.1f} |"
      )
  return 0


if __name__ == "__main__":
  raise SystemExit(main())
