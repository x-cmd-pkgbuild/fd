# fd —— 能力样例文档

> 这份文档是 **AI 的参考**：想知道 fd 这个能力能干什么、怎么调，看这里。
> 契约 = **导出层导出的函数签名本身**（见下），不需要另找「参数表」。

## 能力：找文件

fd 的引擎是 [`ignore`](https://docs.rs/ignore) crate 的 `WalkBuilder`；
这里**不发明新形状、不写 CLI parser** —— 只是把 `WalkBuilder` 的开关变成一串
`fd_set_*`，把走查变成 `fd_find`。

## 导出层（`libx_fd.<ext>`）

| 符号 | 签名 | 说明 |
|---|---|---|
| `fd_new` | `void* fd_new(void)` | 新建查找器（句柄） |
| `fd_free` | `void fd_free(void* h)` | 释放 |
| `fd_set_types` | `int32_t fd_set_types(void* h, const char* types, size_t n)` | 类型过滤：`f` 文件 / `d` 目录 / `l` 符号链接 / `x` 可执行 / `e` 其它（逗号分隔） |
| `fd_set_extensions` | `int32_t fd_set_extensions(void* h, const char* exts, size_t n)` | 扩展名过滤（逗号分隔，如 `"rs,toml"`） |
| `fd_set_ignore_case` | `int32_t fd_set_ignore_case(void* h, int32_t v)` | 忽略大小写 |
| `fd_set_hidden` | `int32_t fd_set_hidden(void* h, int32_t v)` | 隐藏文件（默认 1 = 含） |
| `fd_set_follow_links` | `int32_t fd_set_follow_links(void* h, int32_t v)` | 跟随符号链接 |
| `fd_set_git_ignore` / `fd_set_git_global` / `fd_set_git_exclude` / `fd_set_parents` | `int32_t f(void* h, int32_t v)` | gitignore 相关开关 |
| `fd_set_max_depth` | `int32_t fd_set_max_depth(void* h, int32_t v)` | 最大深度（`-1` = 不限） |
| `fd_find` | `int64_t fd_find(void* h, const char* pattern, size_t plen, const char* path, size_t pathlen, uint8_t* out, size_t cap)` | 查找 |

**约定**（全部能力通用，见 mneme#9）：

- 字符串参数是 `(ptr, len)`（UTF-8，**不要求 NUL 结尾**）；
- `fd_find` **两段式**：`out == NULL` ⇒ 只问需要多少字节（返回 > 0）；否则写入至多 `cap` 字节并返回实写长度；
- 多值输出 = **NUL 分隔**的字节流（路径列表，每条一个 NUL）；
- 错误一律**负码**（`-1` 参数错、`-2` 正则不合法）；**绝不 exit**；**panic 不穿边界**；
- 内存：输出缓冲**由调用方分配**。

`pattern` 是**正则**，按**文件名**匹配（与 fd 的默认行为一致）。

## 各 target 的样子

### Lua（`require("fd")`）

```lua
local fd = require("fd")

fd.find{ pattern = "\\.rs$", path = "." }        --> { "./a.rs", "./b.rs" }
fd.find{ pattern = ".", path = ".", type = "f" }   --> 只要文件
fd.find{ pattern = ".", path = ".", ext = "rs" }   --> 只要 .rs
fd.find{ pattern = ".", path = ".", hidden = false }
fd.find{ pattern = ".", path = ".", max_depth = 2 }
fd.find{ pattern = ".", path = ".", ignore_case = true }
fd.find_raw{ pattern = "\\.rs$", path = "." }      --> NUL 分隔的原始串
```

### shell（bash）

```sh
enable -f fd.so fd_find
fd_find '\.rs$' .
fd_find -t f -e rs -i '\.rs$' .
fd_find --no-hidden --max-depth 2 '\.rs$' .
```

### sqlite（`.load fd.so`）

```sql
.load ./fd.so
SELECT fd_find('\.rs$', '.');        --> ["a.rs","b.rs"]   （JSON 数组）
SELECT fd_find_count('\.rs$', '.');  --> 2
```

函数名**带能力前缀**（sqlite 的函数名在连接的全局命名空间里）。

## 怎么找导出层

`XPKG_LIB_DIR`（冒号分隔的目录列表）→ 自己旁边 → 自己上一层 `lib/`。
