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

mkdir -p "$OUT/lib" "$OUT/lua" "$OUT/shell" "$OUT/sqlite"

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

echo "== sqlite =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$HERE/deps" \
    -o "$OUT/sqlite/fd.so" "$VDIR/targets/sqlite_fd.c"

find "$OUT" -type f | sort
