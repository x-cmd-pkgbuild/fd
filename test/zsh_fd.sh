#!/usr/bin/env zsh
# fd 的 **zsh 测试**（zsh 只认**裸名** ⇒ 路径走 module_path）
VDIR="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
OUT="$VDIR/out/full"
zsh -c "module_path=($OUT/shell); zmodload fd && fd_find '\\.rs$' $VDIR/test/fixture" > /tmp/fd_zsh.out
[ -s /tmp/fd_zsh.out ] || { echo "FAIL zsh 没输出"; exit 1; }
echo "ok   zsh: zmodload fd ⇒ fd_find 有输出"
