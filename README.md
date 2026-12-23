# fd —— 把「找文件」接成各宿主能直接调的能力

> fd 自己**没有 lib target** ⇒ 它的语义面在**它依赖的 `ignore` crate** 里
> ⇒ 导出层直接依赖 `ignore`（**不改上游一行**）。

## 能力

按正则（按文件名匹配）找文件，带类型 / 扩展名 / 隐藏 / 深度等开关。

## filetree

```
fd/
├── README.md
├── build.sh               ← 编全套产物
├── deps/                  ← sqlite 的头
└── 1.0.0-dev/
    ├── core/              ← **导出层**（Rust crate：依赖 ignore）
    │   ├── Cargo.toml
    │   └── src/lib.rs     ← 一份文件：fd_new / fd_set_* / fd_find
    ├── targets/           ← **每个 target 一份文件**
    │   ├── lua_fd.c       ← require("fd")
    │   ├── shell_fd.c     ← bash + zsh 内建
    │   └── sqlite_fd.c    ← .load fd.so
    ├── test/              ← **每个 target 一份测试**
    │   ├── fixture/
    │   ├── lua_fd.lua
    │   ├── shell_fd.sh
    │   ├── sqlite_fd.sql
    │   └── run.sh
    └── docs/fd.md         ← 样例文档（AI 的参考）
```

## 跑通的例子（本机 macOS 实测）

### shell（bash）

```sh
enable -f fd.so fd_find
fd_find '\.rs$' .            # → ./sub/b.rs
fd_find -t f -e rs '\.rs$' .
```

### Lua

```lua
local fd = require("fd")
local paths = fd.find{ pattern = "\\.rs$", path = "." }   -- → { "./sub/b.rs" }
local files = fd.find{ pattern = ".", path = ".", type = "f" }
local only_rs = fd.find{ pattern = ".", path = ".", ext = "rs" }
```

### sqlite

```sql
.load ./fd.so
SELECT fd_find('\.rs$', '.');         -- → ["…/sub/b.rs"]（JSON 数组）
SELECT fd_find_count('\.rs$', '.');   -- → 条数
```

函数名**带能力前缀**（sqlite 的函数名在连接的全局命名空间里）。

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

## 编与测

```sh
sh build.sh                 # 编导出层 + 三个 target
sh 1.0.0-dev/test/run.sh    # 逐 target 跑
```
