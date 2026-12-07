#!/usr/bin/env bash
set -euo pipefail

# Paired interleaved A/B benchmark script for DeepRobotics S10 SDK build speed.
# Compares clean full builds and kp/kd incremental rebuilds using the exact
# upstream command:
#   colcon build --packages-up-to s10_sdk_deploy --cmake-args -DBUILD_PLATFORM=<x86|arm>

BASELINE_REF="aebe93a7db39ecfec01af40ba269b8456b733d94"
TARGET_REF="HEAD"
ROUNDS=5
JOBS=""

ARCH="$(uname -m)"
if [[ "$ARCH" == "aarch64" || "$ARCH" == "arm64" ]]; then
  PLATFORM="arm"
else
  PLATFORM="x86"
fi

usage() {
  cat <<'EOF'
Usage: scripts/benchmark_s10_build.sh [OPTIONS]

Options:
  --baseline <ref>       Git ref/commit for baseline (default: aebe93a7db39ecfec01af40ba269b8456b733d94)
  --target <ref>         Git ref/commit for optimized target (default: HEAD)
  --rounds <N>           Number of paired interleaved rounds (default: 5)
  --platform <x86|arm>   Target BUILD_PLATFORM (default: auto-detected from uname -m)
  --jobs <N>             Parallel build jobs (sets MAKEFLAGS=-jN & CMAKE_BUILD_PARALLEL_LEVEL=N)
  -h, --help             Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --baseline)
      BASELINE_REF="${2:?missing value for --baseline}"
      shift 2
      ;;
    --target)
      TARGET_REF="${2:?missing value for --target}"
      shift 2
      ;;
    --rounds)
      ROUNDS="${2:?missing value for --rounds}"
      shift 2
      ;;
    --platform)
      PLATFORM="${2:?missing value for --platform}"
      shift 2
      ;;
    --jobs)
      JOBS="${2:?missing value for --jobs}"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

if [[ "$PLATFORM" != "x86" && "$PLATFORM" != "arm" ]]; then
  echo "ERROR: --platform must be 'x86' or 'arm' (got '$PLATFORM')" >&2
  exit 2
fi

if ! [[ "$ROUNDS" =~ ^[1-9][0-9]*$ ]]; then
  echo "ERROR: --rounds must be a positive integer (got '$ROUNDS')" >&2
  exit 2
fi

if [[ -n "$JOBS" ]]; then
  if ! [[ "$JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "ERROR: --jobs must be a positive integer (got '$JOBS')" >&2
    exit 2
  fi
  export MAKEFLAGS="-j${JOBS}"
  export CMAKE_BUILD_PARALLEL_LEVEL="${JOBS}"
fi

if ! command -v colcon >/dev/null 2>&1; then
  echo "ERROR: 'colcon' not found in PATH. Source your ROS 2 setup.bash first." >&2
  exit 1
fi

if ! command -v git >/dev/null 2>&1; then
  echo "ERROR: 'git' not found in PATH." >&2
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(git -C "$SCRIPT_DIR/.." rev-parse --show-toplevel)"

BASE_SHA="$(git -C "$REPO_ROOT" rev-parse --verify "${BASELINE_REF}^{commit}")"
TARGET_SHA="$(git -C "$REPO_ROOT" rev-parse --verify "${TARGET_REF}^{commit}")"

export CCACHE_DISABLE=1

TMP_DIR="$(mktemp -d -t s10_bench_XXXXXX)"
WT_BASE="$TMP_DIR/ws_baseline"
WT_TARGET="$TMP_DIR/ws_target"

cleanup() {
  set +e
  git -C "$REPO_ROOT" worktree remove --force "$WT_BASE" >/dev/null 2>&1
  git -C "$REPO_ROOT" worktree remove --force "$WT_TARGET" >/dev/null 2>&1
  rm -rf "$TMP_DIR"
}
trap cleanup EXIT INT TERM

echo "============================================================"
echo " DeepRobotics S10 SDK Paired A/B Build Benchmark"
echo "  Repo      : $REPO_ROOT"
echo "  Baseline  : $BASELINE_REF ($BASE_SHA)"
echo "  Target    : $TARGET_REF ($TARGET_SHA)"
echo "  Platform  : $PLATFORM (uname -m: $ARCH)"
echo "  ROS_DISTRO: ${ROS_DISTRO:-unknown}"
echo "  Rounds    : $ROUNDS | Jobs: ${JOBS:-default} | CCACHE_DISABLE=$CCACHE_DISABLE"
echo "============================================================"

git -C "$REPO_ROOT" worktree add --detach "$WT_BASE" "$BASE_SHA" >/dev/null 2>&1
git -C "$REPO_ROOT" worktree add --detach "$WT_TARGET" "$TARGET_SHA" >/dev/null 2>&1

python3 - "$WT_BASE" "$WT_TARGET" "$ROUNDS" "$PLATFORM" <<'PY'
from __future__ import annotations

import hashlib
import re
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

wt_base = Path(sys.argv[1])
wt_target = Path(sys.argv[2])
rounds = int(sys.argv[3])
platform = sys.argv[4]

BUILD_CMD = [
    "colcon", "build",
    "--packages-up-to", "s10_sdk_deploy",
    "--event-handlers", "desktop_notification-",
    "--cmake-args", f"-DBUILD_PLATFORM={platform}",
]


def run_build(ws: Path) -> float:
    t0 = time.perf_counter()
    res = subprocess.run(BUILD_CMD, cwd=ws, text=True, capture_output=True)
    dt = time.perf_counter() - t0
    if res.returncode != 0:
        print(f"ERROR: build failed in {ws} (rc={res.returncode})", file=sys.stderr)
        print(res.stdout[-2500:], file=sys.stderr)
        print(res.stderr[-2500:], file=sys.stderr)
        sys.exit(res.returncode)
    return dt


def file_sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def patch_kp_kd(ws: Path) -> tuple[Path, str, str]:
    gains_cpp = ws / "src/S10_sdk_deploy/run_policy/s10_policy_gains.cpp"
    runner_hpp = ws / "src/S10_sdk_deploy/run_policy/s10_policy_runner.hpp"
    target = gains_cpp if gains_cpp.exists() else runner_hpp
    orig = target.read_text(encoding="utf-8")
    if "Vec4f(80, 80, 80, 0.)" in orig and "Vec4f(2, 2, 2, 0.8)" in orig:
        mod = orig.replace("Vec4f(80, 80, 80, 0.)", "Vec4f(81, 80, 80, 0.)", 1)
        mod = mod.replace("Vec4f(2, 2, 2, 0.8)", "Vec4f(2.1, 2, 2, 0.8)", 1)
    elif "80.0f, 80.0f, 80.0f, 0.0f" in orig and "2.0f, 2.0f, 2.0f, 0.8f" in orig:
        mod = orig.replace("80.0f, 80.0f, 80.0f, 0.0f", "81.0f, 80.0f, 80.0f, 0.0f", 1)
        mod = mod.replace("2.0f, 2.0f, 2.0f, 0.8f", "2.1f, 2.0f, 2.0f, 0.8f", 1)
    else:
        raise RuntimeError(f"Could not locate kp/kd gain definition in {target}")
    return target, orig, mod


def collect_rebuilt_objs(ws: Path) -> list[str]:
    objs = []
    seen = set()
    log_dir = ws / "log/latest_build/s10_sdk_deploy"
    for name in ("streams.log", "stdout.log", "stdout_stderr.log", "logger_all.log"):
        lp = log_dir / name
        if lp.exists():
            for ln in lp.read_text(errors="replace").splitlines():
                m = re.search(r"Building CXX object\s+(\S+)", ln)
                if m and m.group(1) not in seen:
                    seen.add(m.group(1))
                    objs.append(m.group(1))
    return objs


def run_one_side(ws: Path, label: str) -> tuple[float, float, list[str]]:
    for d in ("build", "install", "log"):
        p = ws / d
        if p.exists():
            shutil.rmtree(p)

    dt_full = run_build(ws)

    bin_path = ws / "install/s10_sdk_deploy/lib/s10_sdk_deploy/rl_deploy"
    if not bin_path.exists():
        raise RuntimeError(f"Expected binary missing after clean build: {bin_path}")
    sha_before = file_sha256(bin_path)

    edit_file, orig_txt, mod_txt = patch_kp_kd(ws)
    edit_file.write_text(mod_txt, encoding="utf-8")
    try:
        dt_inc = run_build(ws)
    finally:
        edit_file.write_text(orig_txt, encoding="utf-8")

    sha_after = file_sha256(bin_path)
    if sha_before == sha_after:
        raise RuntimeError(f"[{label}] Incremental kp/kd rebuild did NOT update installed rl_deploy binary!")

    rebuilt = collect_rebuilt_objs(ws)
    return dt_full, dt_inc, rebuilt


stats = {
    "base_full": [],
    "base_inc": [],
    "target_full": [],
    "target_inc": [],
}
last_objs = {"base": [], "target": []}

for rnd in range(1, rounds + 1):
    order = [("base", wt_base), ("target", wt_target)] if (rnd % 2 == 1) else [("target", wt_target), ("base", wt_base)]
    for side, ws in order:
        dt_full, dt_inc, objs = run_one_side(ws, f"R{rnd}/{side}")
        stats[f"{side}_full"].append(dt_full)
        stats[f"{side}_inc"].append(dt_inc)
        last_objs[side] = objs
        print(f"R{rnd} {side:6s}: full={dt_full:7.4f}s | inc={dt_inc:6.4f}s | sha_updated=True | objs={objs}", flush=True)


def summarize(vals: list[float]) -> tuple[float, float, float]:
    return statistics.median(vals), min(vals), max(vals)


bf_med, bf_min, bf_max = summarize(stats["base_full"])
tf_med, tf_min, tf_max = summarize(stats["target_full"])
bi_med, bi_min, bi_max = summarize(stats["base_inc"])
ti_med, ti_min, ti_max = summarize(stats["target_inc"])

full_ratio = (tf_med / bf_med) * 100.0
inc_ratio = (ti_med / bi_med) * 100.0
full_ok = full_ratio <= 20.0
inc_ok = inc_ratio <= 10.0

print("\n==================== SUMMARY (Median / Min..Max) ====================")
print(f"Clean Full Build (packages-up-to s10_sdk_deploy):")
print(f"  Baseline : {bf_med:7.4f}s  (min {bf_min:.4f}s .. max {bf_max:.4f}s)")
print(f"  Target   : {tf_med:7.4f}s  (min {tf_min:.4f}s .. max {tf_max:.4f}s)")
print(f"  Ratio    : {full_ratio:6.2f}% of A  ({bf_med/tf_med:.2f}x speedup)  | Bounty <= 20.00%: {'PASS' if full_ok else 'FAIL'}")
print()
print(f"Incremental kp/kd Rebuild:")
print(f"  Baseline : {bi_med:7.4f}s  (min {bi_min:.4f}s .. max {bi_max:.4f}s) | objs={last_objs['base']}")
print(f"  Target   : {ti_med:7.4f}s  (min {ti_min:.4f}s .. max {ti_max:.4f}s) | objs={last_objs['target']}")
print(f"  Ratio    : {inc_ratio:6.2f}% of B  ({bi_med/ti_med:.2f}x speedup)  | Bounty <= 10.00%: {'PASS' if inc_ok else 'FAIL'}")
print("=====================================================================")

if not (full_ok and inc_ok):
    sys.exit(1)
PY
