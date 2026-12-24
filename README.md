# fd —— 把「找文件」接成各宿主能直接调的能力

> fd 自己**没有 lib target** ⇒ 它的语义面在**它依赖的 `ignore` crate** 里
> ⇒ 导出层直接依赖 `ignore`（**不改上游一行**）。

**版本 = 上游版本**（本包 **10.5.2**）⇒ 版本不另维护：由 submodule 的 pin 推导
（`git describe --tags upstream/`）。上游源码在 `upstream/`，是
**submodule → [`x-cmd-sourcecode/fd`](https://github.com/x-cmd-sourcecode/fd)**（我们的镜像，
防上游跑路）。

## 能力

按正则（按文件名匹配）找文件，带类型 / 扩展名 / 隐藏 / 深度等开关。
一次调用 ≈ **1–100 ms** 那一档 ⇒ 值得在进程内做（省掉起进程）。

## 变体

| 变体 | 内容 |
|---|---|
| `slim` | **只有上游 CLI**（`out/bin/fd`）⇒ 我们的 overhead = 0 |
| 无标签（全量） | CLI + 导出层 + 各 target 入口 |

```sh
sh build.sh aarch64-macos          # 全量
sh build.sh aarch64-macos slim     # 只要 CLI
```

## filetree

```
fd/
├── README.md
├── build.sh               ← 编全套产物（含上游 CLI）
├── deps/                  ← sqlite / duckdb 的头
├── upstream/              ← **上游源码**（submodule → x-cmd-sourcecode/fd @ v10.5.2）
├── core/                  ← **导出层**（Rust crate：依赖 ignore）
│   ├── Cargo.toml
│   └── src/lib.rs         ← 一份文件：fd_new / fd_set_* / fd_find
├── targets/               ← **每个 target 一份文件**
│   ├── lua_fd.c           ← require("fd")
│   ├── shell_fd.c         ← bash + zsh 内建（同一份）
│   ├── sqlite_fd.c        ← .load fd.so
│   ├── duckdb_fd.c        ← fd.duckdb_extension
│   ├── node_fd.c          ← require("fd")（node）
│   └── python_fd.c        ← import fd
├── test/                  ← **每个 target 一份测试**
│   ├── fixture/
│   ├── lua_fd.lua · shell_fd.sh · sqlite_fd.sql
│   └── run.sh
├── bench/                 ← **进程内 vs CLI** 的时间对照
│   ├── bench.lua · bench.sh
└── docs/fd.md             ← 样例文档（AI 的参考）
```

构建产物（`out/`，不入仓；**按变体分目录**）：

```
out/slim/bin/fd             上游 CLI（slim 变体只有它）
out/full/
├── bin/fd                  上游 CLI
├── lib/libx_fd.dylib       导出层（能力本体）
├── lua/fd.so · shell/fd.so · sqlite/fd.so
└── node/fd.node · python/fd.so · duckdb/fd.duckdb_extension
```

## 跑通的例子（本机 macOS 实测）

### bash

```sh
enable -f fd.so fd_find
fd_find '\.rs$' .            # → ./sub/b.rs
fd_find -t f -e rs '\.rs$' .
fd_find --no-hidden --max-depth 2 '\.rs$' .
```

### zsh（同一份 shell 入口）

```zsh
module_path=(/path/to/lib/shell)     # zsh 只认**裸名** ⇒ 路径走 module_path
zmodload fd
fd_find '\.rs$' .
```

### Lua

```lua
local fd = require("fd")
local paths = fd.find{ pattern = "\\.rs$", path = "." }   -- → { "./sub/b.rs" }
local files = fd.find{ pattern = ".", path = ".", type = "f" }
local only_rs = fd.find{ pattern = ".", path = ".", ext = "rs" }
local deep = fd.find{ pattern = ".", path = ".", max_depth = 2 }
local hidden = fd.find{ pattern = ".", path = ".", hidden = false }
local ci = fd.find{ pattern = "\\.RS$", path = ".", ignore_case = true }
local raw = fd.find_raw{ pattern = "\\.rs$", path = "." }   -- NUL 分隔的原始串
```

### node

```js
const fd = require("fd");            // process.dlopen 加载 fd.node
const paths = fd.find({ pattern: "\\.rs$", path: "." });   // → ["./sub/b.rs"]
```

### python

```python
import fd
fd.find(r"\.rs$", ".")          # → ['./sub/b.rs']
fd.find_count(r"\.rs$", ".")    # → 1
```

### sqlite

```sql
.load ./fd.so
SELECT fd_find('\.rs$', '.');         -- → ["…/sub/b.rs"]（JSON 数组）
SELECT fd_find_count('\.rs$', '.');   -- → 条数
```

函数名**带能力前缀**（sqlite 的函数名在连接的全局命名空间里）。

### duckdb

```sql
LOAD '/path/fd.duckdb_extension';    -- 要 -unsigned
SELECT fd_find('\.rs$', '.');
```

实测：`fd_find('\.rs$', 'fd/test/fixture')` ⇒ `["fd/test/fixture/sub/b.rs"]`。
（duckdb 的扩展**入口符号由文件名推导** ⇒ 文件名要叫 `fd.duckdb_extension`；还要 **512 字节元数据尾**。）

## 契约（导出层导出的函数）

```c
void*  fd_new(void);
void   fd_free(void* h);
int32_t fd_set_types(void* h, const char* types, size_t n);       /* "f","d","l","x","e" */
int32_t fd_set_extensions(void* h, const char* exts, size_t n);   /* "rs,toml" */
int32_t fd_set_ignore_case(void* h, int32_t v);
int32_t fd_set_hidden(void* h, int32_t v);
int32_t fd_set_follow_links(void* h, int32_t v);
int32_t fd_set_max_depth(void* h, int32_t v);
int64_t fd_find(void* h, const char* pattern, size_t plen,
                const char* path, size_t pathlen,
                uint8_t* out, size_t cap);   /* 两段式；多值 = NUL 分隔 */
```

- 字符串按 `(ptr, len)` 传；
- **两段式**：`out == NULL` ⇒ 只问需要多少字节；否则写入至多 `cap` 字节，返回实写长度；
- 多值输出 = **NUL 分隔**；错误一律**负码**；**绝不 exit**；
- 输出缓冲**由调用方分配**。

## 性能：进程内 vs CLI（本机 macOS 实测）

扫本仓（20 次）：

| | 每次 |
|---|---|
| **进程内**（Lua → 导出层） | **6.5 ms** |
| **CLI**（上游自己的 `fd` 二进制） | **15.0 ms** |

⇒ 进程内 **2.3×**；CLI 那 8.5 ms 是**起进程 + 动态链接 + 退出**的固定开销。
工作量越小，倍数越大（rg 那档是 21×，resvg 是 60×）。

```sh
sh bench/bench.sh /path/to/fd 20 "$PWD"
```

## 编与测

```sh
sh build.sh                 # 编上游 CLI + 导出层 + 六个 target
sh test/run.sh                 # 逐 target 跑
```
