#!/bin/sh
# 编 fd 的全套产物：
#   out/lib/libx_fd.<ext>     导出层（能力本体：找文件）
#   out/lua/fd.so             Lua 入口
#   out/shell/fd.so           bash + zsh 入口
#   out/sqlite/fd.so          sqlite 扩展
#
# 用法：sh build.sh [目标三元组]
#   例：sh build.sh aarch64-macos
set -eu

HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
VDIR="$HERE/1.0.0-dev"
OUT="$VDIR/out"
TARGET="${1:-aarch64-macos}"

case "$TARGET" in
    *darwin*|*macos*) EXT="dylib"; ZT="aarch64-macos" ;;
    *windows*)       EXT="dll";  ZT="x86_64-windows-gnu" ;;
    *)               EXT="so";   ZT="x86_64-linux-gnu" ;;
esac
[ -n "${2:-}" ] && ZT="$2"

LUA_INC="${LUA_INC:-/opt/homebrew/opt/lua/include/lua}"

mkdir -p "$OUT/lib" "$OUT/lua" "$OUT/shell" "$OUT/sqlite" "$OUT/node" "$OUT/python" "$OUT/duckdb"

echo "== 导出层 =="
( cd "$VDIR/core" && cargo build --release )
LIB="$VDIR/core/target/release/libxpkg_fd.$EXT"
[ -f "$LIB" ] || LIB="$VDIR/core/target/release/libxpkg_fd.dylib"
cp "$LIB" "$OUT/lib/libx_fd.$EXT"

UNDEF=""
case "$ZT" in *darwin*|*macos*) UNDEF="-undefined dynamic_lookup" ;; esac

echo "== lua =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$LUA_INC" \
    -o "$OUT/lua/fd.so" "$VDIR/targets/lua_fd.c"

echo "== shell =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF \
    -o "$OUT/shell/fd.so" "$VDIR/targets/shell_fd.c"

echo "== node =="
if [ -n "${NODE_INC:-}" ] && [ -d "${NODE_INC}" ]; then
    zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$NODE_INC" -DNAPI_VERSION=8 \
        -o "$OUT/node/fd.node" "$VDIR/targets/node_fd.c"
else
    echo "   跳过（要 NODE_INC：node 的头）"
fi

echo "== python =="
PY_INC="${PY_INC:-$(python3 -c 'import sysconfig;print(sysconfig.get_paths()["include"])' 2>/dev/null || true)}"
if [ -n "$PY_INC" ] && [ -d "$PY_INC" ]; then
    zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$PY_INC" \
        -o "$OUT/python/fd.so" "$VDIR/targets/python_fd.c"
else
    echo "   跳过（没找到 python 的头）"
fi

echo "== duckdb =="
mkdir -p "$OUT/duckdb"
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$HERE/deps" \
    -o "$OUT/duckdb/fd.duckdb_extension" "$VDIR/targets/duckdb_fd.c"
# duckdb 要 **512 字节元数据尾**（不然它直接拒载）
META="${META:-$HOME/.x-repo/github.com/x-cmd-pkgbuild/xpkg/tools/add_meta.sh}"
case "$ZT" in
    *darwin*|*macos*) DUCK_PLATFORM="osx_arm64" ;;
    x86_64-linux-gnu) DUCK_PLATFORM="linux_amd64" ;;
    aarch64-linux-gnu) DUCK_PLATFORM="linux_arm64" ;;
    *) DUCK_PLATFORM="" ;;
esac
if [ -n "$DUCK_PLATFORM" ] && [ -f "$META" ]; then
    sh "$META" "$OUT/duckdb/fd.duckdb_extension" "$DUCK_PLATFORM" "${DUCK_VER:-v1.5.6}" "${PKGVER:-1.0.0-dev}" C_STRUCT
fi

echo "== sqlite =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$HERE/deps" \
    -o "$OUT/sqlite/fd.so" "$VDIR/targets/sqlite_fd.c"

find "$OUT" -type f | sort
