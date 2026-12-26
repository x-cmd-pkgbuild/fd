#!/usr/bin/env python3
"""xpkg 工厂的清单：造了什么（每个产物 + sha256）。

CLI 那条线用 make_artifacts.py；xpkg 这条线的产物是**每个 target 一份**
（同一份源码 ⇒ 不同平台的 .so），所以要记的是「哪个 target 的哪个文件」。

产出两份：
- `manifest.yml`   人看的：版本 / target / 变体 / 每个产物的 sha256
- `artifacts.json` 机器看的：与 CLI 那条线**同一个格式** ⇒ 中转层扫到就能汇总

用法：
  make_xpkg_manifest.py --name fd --version 10.5.2 \\
      --target aarch64-macos --variant full \\
      --out-dir out/full \\
      --manifest manifest.yml --artifacts artifacts.json
"""

import argparse
import hashlib
import json
import os
import pathlib
import sys

# build.sh 的 target 名 → x-cmd 的 tree 标识
TARGET_TREE = {
    "aarch64-macos": "darwin.arm64.any",
    "x86_64-macos": "darwin.x64.any",
    "aarch64-linux-gnu": "linux.arm64.any",
    "x86_64-linux-gnu": "linux.x64.any",
    "aarch64-windows-gnu": "win.arm64.any",
    "x86_64-windows-gnu": "win.x64.any",
}


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--target", required=True, help="aarch64-macos / x86_64-linux-gnu / …")
    ap.add_argument("--variant", default="full", help="变体：full（能力）/ slim（只有 CLI）")
    ap.add_argument("--out-dir", required=True, help="产物目录（out/<variant>）")
    ap.add_argument("--manifest", default="manifest.yml")
    ap.add_argument("--artifacts", default="artifacts.json")
    ap.add_argument("--repo", default=None, help="owner/repo（写进 artifacts.json 的下载前缀）")
    ap.add_argument("--tag", default=None, help="release tag（默认 <name>-<version>）")
    ap.add_argument("--asset-prefix", default="",
                    help="release 里的资产名前缀（release 里同名会互相覆盖 ⇒ 必须唯一）")
    ap.add_argument("--publish-list", default=None,
                    help="写一份「资产名 → 本地文件」的清单（上传照它走，命名只有这一处）")
    args = ap.parse_args()

    tree = TARGET_TREE.get(args.target, args.target)
    out_dir = pathlib.Path(args.out_dir)
    if not out_dir.is_dir():
        sys.exit(f"产物目录不存在：{out_dir}")

    assets = []
    publish = []
    for p in sorted(out_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = str(p.relative_to(out_dir))
        # release 里的资产名要唯一（同名会互相覆盖）⇒ 带 target 与变体前缀
        asset_name = rel.replace("/", "__")
        if args.asset_prefix:
            asset_name = f"{args.asset_prefix}__{asset_name}"
        assets.append({
            "file": asset_name,      # release 里的资产名
            "path": rel,            # 产物在包内的相对路径（宿主按它放）
            "format": "xpkg",
            "arch": tree,
            "tree": tree,
            "sha256": sha256_file(p),
            "size": p.stat().st_size,
        })
        publish.append(f"{asset_name}\t{p}")

    if not assets:
        sys.exit(f"{out_dir} 里没有产物")

    # 清单（人看的）
    lines = [
        f"# {args.name} 的能力包清单（由 tools/make_xpkg_manifest.py 生成）",
        "",
        f"name: {args.name}",
        f"version: {args.version}",
        f"target: {args.target}",
        f"tree: {tree}",
        f"variant: {args.variant}",
        "",
        "assets:",
    ]
    for a in assets:
        lines.append(f"  {a['path']}:")
        lines.append(f"    sha256: {a['sha256']}")
        lines.append(f"    size: {a['size']}")
    pathlib.Path(args.manifest).write_text("\n".join(lines) + "\n")

    # artifacts.json（与 CLI 那条线同一格式 ⇒ 中转层扫到就能汇总）
    tag = args.tag or f"{args.name}-{args.version}"
    doc = {
        "name": args.name,
        "version": args.version,
        "tag": tag,
        "variant": args.variant,
        "target": args.target,
        "tree": tree,
        "assets": assets,
    }
    if args.repo:
        base = f"https://github.com/{args.repo}/releases/download/{tag}/"
        for a in doc["assets"]:
            a["download"] = base + a["file"]
    pathlib.Path(args.artifacts).write_text(json.dumps(doc, indent=2, ensure_ascii=False) + "\n")
    if args.publish_list:
        pathlib.Path(args.publish_list).write_text("\n".join(publish) + "\n")

    print(f"清单 → {args.manifest}（{len(assets)} 个产物）")
    print(f"产物记录 → {args.artifacts}")
    for a in assets:
        print(f"  {tree:<18} {a['path']:<28} → {a['file']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
