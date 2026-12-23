# fd —— 把「找文件」这个能力接进各宿主

> fd 的引擎是 [`ignore`](https://docs.rs/ignore) crate。这里做的只有一件事：
> **把它的语义面暴露成 C 函数，再让各宿主按自己的习惯调它。**
> 不改 fd 的源码，不重写它的 flag 解析。

## filetree

```
fd/
├── README.md              ← 本文件（样例 + filetree）
├── build.sh               ← 编全套产物
├── deps/                  ← sqlite 的头（sqlite3ext.h / sqlite3.h）
├── docs/
│   └── fd.md              ← **能力样例文档**（AI 的参考：导出函数 + 各 target 的用法）
├── export/                ← **导出层**（我们的代码；上游 crate 照用，语义不改）
│   ├── Cargo.toml
│   └── src/lib.rs         ← 一份文件：fd_new / fd_set_* / fd_find
├── targets/               ← **每个 target 一份文件**
│   ├── lua_fd.c           ← Lua 模块（require("fd")）
│   ├── shell_fd.c         ← bash + zsh 内建（enable -f fd.so fd_find）
│   └── sqlite_fd.c        ← sqlite 扩展（.load fd.so）
├── tests/                 ← **每个 target 一份测试**
│   ├── fixture/           ← 测试用的目录树
│   ├── lua_fd.lua
│   ├── shell_fd.sh
│   ├── sqlite_fd.sql
│   └── run.sh             ← 逐 target 跑
└── out/                   ← 编出来的产物（不入库）
    ├── lib/libx_fd.dylib  ← 导出层（能力本体）
    ├── lua/fd.so
    ├── shell/fd.so
    └── sqlite/fd.so
```

## 样例

### Lua

```lua
local fd = require("fd")
local paths = fd.find{ pattern = "\\.rs$", path = "." }
-- → { "./src/lib.rs", "./tests/lua_fd.lua" }
```

### shell（bash）

```sh
enable -f fd.so fd_find
fd_find '\.rs$' .
# → ./src/lib.rs
```

### sqlite

```sql
.load ./fd.so
SELECT fd_find('\.rs$', '.');
-- → ["src/lib.rs","tests/lua_fd.lua"]
```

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

- 字符串参数 `(ptr, len)`（UTF-8，不要求 NUL 结尾）；
- `out == NULL` ⇒ 只问长度；否则写入至多 `cap` 字节，返回实写长度；
- 错误一律**负码**；**绝不 exit**；**panic 不穿边界**（`catch_unwind` + `panic = "unwind"`）；
- 输出缓冲**由调用方分配**（跨边界的 allocator 不打架）。

完整说明见 [docs/fd.md](docs/fd.md)。

## 编与测

```sh
sh build.sh          # 编导出层 + 三个 target
sh tests/run.sh      # 逐 target 跑测试
```
