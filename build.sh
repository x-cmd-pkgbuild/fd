#!/bin/sh
# 编 fd 的全套产物：
#   out/bin/fd                  上游的 CLI（slim 变体只要它）
#   out/lib/libx_fd.<ext>       导出层（能力本体：找文件）
#   out/lua/fd.so               Lua 入口
#   out/shell/fd.so             bash + zsh 入口
#   out/sqlite/fd.so            sqlite 扩展
#   out/node/fd.node            node 入口
#   out/python/fd.so            python 入口
#   out/duckdb/fd.duckdb_extension
#
# 上游源码在 upstream/（submodule → x-cmd-sourcecode/fd）⇒ **版本由 submodule 的 pin 决定**，
# 不另维护版本号：git describe --tags upstream/ ⇒ v10.5.2 ⇒ 10.5.2。
#
# 用法：sh build.sh [目标三元组] [变体]
#   例：sh build.sh aarch64-macos              ← 全量（CLI + 我们的层 + 各 target）
#        sh build.sh aarch64-macos slim         ← 只要上游 CLI
set -eu

HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
TARGET="${1:-aarch64-macos}"
VARIANT="${2:-full}"
OUT="$HERE/out/$VARIANT"

case "$TARGET" in
    *darwin*|*macos*) EXT="dylib"; ZT="aarch64-macos" ;;
    *windows*)       EXT="dll";  ZT="x86_64-windows-gnu" ;;
    *)               EXT="so";   ZT="x86_64-linux-gnu" ;;
esac
[ -n "${3:-}" ] && ZT="$3"

# lua 的头可能分散在多个目录（Debian 的 luaconf.h 会 include
# "lua5.4-deb-multiarch.h"，那个在 multiarch 目录里）⇒ 允许给多个
LUA_INC="${LUA_INC:-/opt/homebrew/opt/lua/include/lua}"
LUA_INCS=""
for d in $(echo "$LUA_INC" | tr ':' ' '); do
    LUA_INCS="$LUA_INCS -I $d"
done

# ---- 版本：来自 submodule 的 pin -------------------------------------------
VER="$(git -C "$HERE/upstream" describe --tags --exact-match 2>/dev/null || true)"
[ -n "$VER" ] || VER="$(git -C "$HERE/upstream" describe --tags 2>/dev/null || echo unknown)"
VER="${VER#v}"

mkdir -p "$OUT/bin" "$OUT/lib"

# ---- 上游的 CLI（slim 变体的全部内容）--------------------------------------
echo "== 上游 CLI =="
( cd "$HERE/upstream" && cargo build --release --bin fd )
cp "$HERE/upstream/target/release/fd" "$OUT/bin/fd"
echo "   $OUT/bin/fd （fd ${VER}）"

if [ "$VARIANT" = "slim" ]; then
    echo "   变体 slim ⇒ 只到 CLI 为止"
    find "$OUT" -type f | sort

# ---- 清单：造了什么（每个产物 + sha256）----
# 与 CLI 那条线同一形状 ⇒ 中转层扫到就能汇总成事实。
python3 "$HERE/tools/make_xpkg_manifest.py" \
    --name "$(basename "$HERE")" \
    --version "$VER" \
    --target "$TARGET" \
    --variant "$VARIANT" \
    --out-dir "$OUT" \
    --manifest "$HERE/manifest.yml" \
    --artifacts "$HERE/artifacts.json" \
    --publish-list "$HERE/publish.list" \
    --asset-prefix "${TARGET}__${VARIANT}" \
    ${FACTORY_REPO:+--repo "$FACTORY_REPO"} \
    ${FACTORY_TAG:+--tag "$FACTORY_TAG"}
    exit 0
fi

mkdir -p "$OUT/lua" "$OUT/shell" "$OUT/sqlite" "$OUT/node" "$OUT/python" "$OUT/duckdb"

echo "== 导出层 =="
( cd "$HERE/core" && cargo build --release )
LIB="$HERE/core/target/release/libxpkg_fd.$EXT"
[ -f "$LIB" ] || LIB="$HERE/core/target/release/libxpkg_fd.dylib"
cp "$LIB" "$OUT/lib/libx_fd.$EXT"

UNDEF=""
case "$ZT" in *darwin*|*macos*) UNDEF="-undefined dynamic_lookup" ;; esac

echo "== lua =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF $LUA_INCS \
    -o "$OUT/lua/fd.so" "$HERE/targets/lua_fd.c"

echo "== shell =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF \
    -o "$OUT/shell/fd.so" "$HERE/targets/shell_fd.c"

echo "== node =="
if [ -n "${NODE_INC:-}" ] && [ -d "${NODE_INC}" ]; then
    zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$NODE_INC" -DNAPI_VERSION=8 \
        -o "$OUT/node/fd.node" "$HERE/targets/node_fd.c"
else
    echo "   跳过（要 NODE_INC：node 的头）"
fi

echo "== python =="
PY_INC="${PY_INC:-$(python3 -c 'import sysconfig;print(sysconfig.get_paths()["include"])' 2>/dev/null || true)}"
# python 的头也分散（pyconfig.h 会 include multiarch 的那个）⇒ 允许多个目录
PY_INCS=""
for d in $(echo "$PY_INC" | tr ':' ' '); do
    [ -d "$d" ] && PY_INCS="$PY_INCS -I $d"
done
if [ -n "$PY_INCS" ]; then
    zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF $PY_INCS \
        -o "$OUT/python/fd.so" "$HERE/targets/python_fd.c"
else
    echo "   跳过（没找到 python 的头）"
fi

echo "== duckdb =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$HERE/deps" \
    -o "$OUT/duckdb/fd.duckdb_extension" "$HERE/targets/duckdb_fd.c"
# duckdb 要 **512 字节元数据尾**（不然它直接拒载）
META="${META:-$HOME/.x-repo/github.com/x-cmd-pkgbuild/xpkg/tools/add_meta.sh}"
case "$ZT" in
    *darwin*|*macos*) DUCK_PLATFORM="osx_arm64" ;;
    x86_64-linux-gnu) DUCK_PLATFORM="linux_amd64" ;;
    aarch64-linux-gnu) DUCK_PLATFORM="linux_arm64" ;;
    *) DUCK_PLATFORM="" ;;
esac
if [ -n "$DUCK_PLATFORM" ] && [ -f "$META" ]; then
    sh "$META" "$OUT/duckdb/fd.duckdb_extension" "$DUCK_PLATFORM" "${DUCK_VER:-v1.5.6}" "$VER" C_STRUCT
fi

echo "== sqlite =="
zig cc -shared -fPIC -O2 -target "$ZT" $UNDEF -I "$HERE/deps" \
    -o "$OUT/sqlite/fd.so" "$HERE/targets/sqlite_fd.c"

find "$OUT" -type f | sort

# ---- 清单：造了什么（每个产物 + sha256）----
# 与 CLI 那条线同一形状 ⇒ 中转层扫到就能汇总成事实。
python3 "$HERE/tools/make_xpkg_manifest.py" \
    --name "$(basename "$HERE")" \
    --version "$VER" \
    --target "$TARGET" \
    --variant "$VARIANT" \
    --out-dir "$OUT" \
    --manifest "$HERE/manifest.yml" \
    --artifacts "$HERE/artifacts.json" \
    --publish-list "$HERE/publish.list" \
    --asset-prefix "${TARGET}__${VARIANT}" \
    ${FACTORY_REPO:+--repo "$FACTORY_REPO"} \
    ${FACTORY_TAG:+--tag "$FACTORY_TAG"}
