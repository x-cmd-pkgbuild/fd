#!/usr/bin/env bash
# fd 的 **shell 测试**（每个 target 一份测试）
# 用法：sh test/shell_fd.sh
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
VDIR="$(dirname "$HERE")"
OUT="$VDIR/out/full"

enable -f "$OUT/shell/fd.so" fd_find

out=$(fd_find '\.rs$' "$HERE/fixture")
case "$out" in
    *b.rs*) echo "ok   找到 b.rs" ;;
    *) echo "FAIL 没找到 b.rs: $out"; exit 1 ;;
esac

count=$(fd_find '\.rs$' "$HERE/fixture" | wc -l | tr -d ' ')
[ "$count" = "1" ] || { echo "FAIL 条数不对: $count"; exit 1; }
echo "ok   条数 = 1"

out=$(fd_find -e rs '.' "$HERE/fixture")
case "$out" in
    *b.rs*) echo "ok   -e rs 过滤" ;;
    *) echo "FAIL -e rs 过滤不对: $out"; exit 1 ;;
esac

echo "all shell tests passed"
