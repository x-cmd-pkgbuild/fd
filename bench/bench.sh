#!/bin/sh
# fd：**进程内 vs CLI** 的时间对照
#   in-process = 我们的 Lua target 调一次 find
#   CLI        = 上游自己的 fd 二进制跑一次
# 用法：sh bench.sh [上游 CLI 的路径] [N] [要扫的目录]
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
VDIR="$(dirname "$HERE")"
OUT="$VDIR/out/full"
CLI="${1:-/tmp/fd-src/target/release/fd}"
N="${2:-20}"
DIR="${3:-$VDIR}"
cd "$HERE"

echo "== 进程内（Lua → 导出层）=="
N=$N FD_DIR="$DIR" LUA_CPATH="$OUT/lua/?.so;;" lua bench.lua

echo "== CLI（上游自己的二进制）=="
python3 - "$CLI" "$N" "$DIR" <<'PY'
import subprocess, sys, time
cli, n, d = sys.argv[1], int(sys.argv[2]), sys.argv[3]
subprocess.run([cli, "--regex", r"\.rs$", d], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
t0 = time.perf_counter()
for _ in range(n):
    subprocess.run([cli, "--regex", r"\.rs$", d], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
t1 = time.perf_counter()
total = (t1 - t0) * 1000
print("CLI\t%d\t%.3f\t%.3f" % (n, total, total / n))
PY
