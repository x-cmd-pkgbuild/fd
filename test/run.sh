#!/bin/sh
# 逐 target 跑测试（每个 target 一份测试 ⇒ 跑一遍就知道哪个 target 坏了）
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
VDIR="$(dirname "$HERE")"
cd "$VDIR"

echo "== lua =="
( cd "$VDIR" && LUA_CPATH="$VDIR/out/lua/?.so;;" lua test/lua_fd.lua )

echo "== shell =="
sh test/shell_fd.sh

echo "== zsh =="
sh test/zsh_fd.sh

echo "== node =="
if command -v node >/dev/null 2>&1 && [ -f "$VDIR/out/node/fd.node" ]; then
    node test/node_fd.js "$VDIR/out/node/fd.node" "$VDIR/test/fixture"
else
    echo "skip（没有 node 或没编 node target）"
fi

echo "== python =="
if [ -f "$VDIR/out/python/fd.so" ]; then
    PYTHONPATH="$VDIR/out/python" python3 test/python_fd.py "$VDIR/test/fixture"
else
    echo "skip（没编 python target）"
fi

echo "== duckdb =="
DUCK="${DUCKDB:-duckdb}"
if command -v "$DUCK" >/dev/null 2>&1 && [ -f "$VDIR/out/duckdb/fd.duckdb_extension" ]; then
    "$DUCK" -unsigned -c "LOAD '$VDIR/out/duckdb/fd.duckdb_extension'; SELECT fd_find('', '');" >/dev/null && echo "ok   duckdb: 扩展载得进去"
else
    echo "skip（没有 duckdb CLI）"
fi

echo "== sqlite =="
python3 - "$VDIR" <<'PY'
import sqlite3, sys, os
root = sys.argv[1]
db = sqlite3.connect(':memory:')
db.enable_load_extension(True)
db.load_extension(os.path.join(root, 'out', 'sqlite', 'fd.so'))
got = db.execute(r"select fd_find('\.rs$', 'test/fixture')").fetchone()[0]
assert got == '["test/fixture/sub/b.rs"]', got
print("ok   fd_find")
n = db.execute(r"select fd_find_count('\.rs$', 'test/fixture')").fetchone()[0]
assert n == 1, n
print("ok   fd_find_count")
empty = db.execute(r"select fd_find('\.nothing$', 'test/fixture')").fetchone()[0]
assert empty == '[]', empty
print("ok   空结果")
print("all sqlite tests passed")
PY
