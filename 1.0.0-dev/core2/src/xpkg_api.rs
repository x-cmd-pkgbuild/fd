//! fd 的**能力 C API**（作为上游模块树里的一个模块 ⇒ 能用上游的内部函数） —— 把「找文件」这个能力暴露成 C 函数。
//!
//! **形状 = 上游 API 的直通**：fd 的引擎是 `ignore` crate（`WalkBuilder`），
//! 这里不发明新形状、不写 CLI parser —— 只是把 `WalkBuilder` 的那些开关
//! 变成一串 `fd_set_*`，把走查变成 `fd_find`。
//!
//! **约定**（见 mneme#9）：
//!   - 命名 `<cap>_<verb>`；
//!   - 字符串参数用 `(const char* p, size_t n)`（UTF-8，**不要求 NUL 结尾**）；
//!   - 产出字节的函数**两段式**：`out == NULL` ⇒ 只问需要多少字节；
//!   - 多值输出 = **NUL 分隔**的字节流（路径列表）；
//!   - 错误一律**负码**；**绝不 exit**；
//!   - **panic 不许穿边界** ⇒ `catch_unwind` + `panic = "unwind"`（见 Cargo.toml）。

use ignore::types::TypesBuilder;
use ignore::WalkBuilder;
use regex::Regex;
use std::ffi::c_void;
use std::panic::{catch_unwind, AssertUnwindSafe};

/// 出错码（跨边界的错误一律负数）
pub const ERR_ARG: i32 = -1;
pub const ERR_REGEX: i32 = -2;

/// 我们的句柄：存 `WalkBuilder` 的那些开关（上游的类型是 `WalkBuilder` 自己）
struct Options {
    types: Option<ignore::types::Types>,
    extensions: Vec<String>,
    ignore_case: bool,
    hidden: bool,
    follow_links: bool,
    max_depth: Option<usize>,
    git_ignore: bool,
    git_global: bool,
    git_exclude: bool,
    parents: bool,
}

impl Default for Options {
    fn default() -> Self {
        Options {
            types: None,
            extensions: Vec::new(),
            ignore_case: false,
            hidden: true,
            follow_links: false,
            max_depth: None,
            git_ignore: true,
            git_global: true,
            git_exclude: true,
            parents: true,
        }
    }
}

/// 把 (ptr, len) 看成字节串（不要求 NUL 结尾；ptr 为空 ⇒ 空串）
unsafe fn bytes<'a>(p: *const u8, n: usize) -> &'a [u8] {
    if p.is_null() || n == 0 {
        &[]
    } else {
        std::slice::from_raw_parts(p, n)
    }
}

/// 取句柄（空指针 ⇒ None）
unsafe fn opt<'a>(h: *mut c_void) -> Option<&'a mut Options> {
    if h.is_null() {
        None
    } else {
        Some(&mut *(h as *mut Options))
    }
}

/// 两段式写出：`out == NULL` ⇒ 只问长度；否则写入至多 `cap` 字节并返回实写长度
unsafe fn emit(buf: &[u8], out: *mut u8, cap: usize) -> i64 {
    if out.is_null() {
        return buf.len() as i64;
    }
    let n = buf.len().min(cap);
    std::ptr::copy_nonoverlapping(buf.as_ptr(), out, n);
    n as i64
}

// ——————————————————————————————————————————————————————————————
// 生命周期
// ——————————————————————————————————————————————————————————————

/// 新建一个查找器（句柄）
#[unsafe(no_mangle)]
pub extern "C" fn fd_new() -> *mut c_void {
    match catch_unwind(|| Box::into_raw(Box::new(Options::default())) as *mut c_void) {
        Ok(p) => p,
        Err(_) => std::ptr::null_mut(),
    }
}

/// 释放查找器
#[unsafe(no_mangle)]
pub extern "C" fn fd_free(h: *mut c_void) {
    if h.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
        drop(Box::from_raw(h as *mut Options));
    }));
}

// ——————————————————————————————————————————————————————————————
// 开关（一一对应上游 WalkBuilder 的同名方法）
// ——————————————————————————————————————————————————————————————

/// 类型过滤：`"f"` 文件、`"d"` 目录、`"l"` 符号链接、`"x"` 可执行、`"e"` 其它
#[unsafe(no_mangle)]
pub extern "C" fn fd_set_types(h: *mut c_void, types: *const u8, n: usize) -> i32 {
    let r = catch_unwind(AssertUnwindSafe(|| unsafe {
        let o = match opt(h) {
            Some(o) => o,
            None => return ERR_ARG,
        };
        let s = String::from_utf8_lossy(bytes(types, n)).to_string();
        let mut tb = TypesBuilder::new();
        let mut any = false;
        for part in s.split(|c: char| c == ',' || c.is_whitespace()) {
            let part = part.trim();
            if part.is_empty() {
                continue;
            }
            match part {
                "f" => { tb.add("f", "files"); }
                "d" => { tb.add("d", "dirs"); }
                "l" => { tb.add("l", "symlinks"); }
                "x" => { tb.add("x", "executables"); }
                "e" => { tb.add("e", "others"); }
                _ => return ERR_ARG,
            }
            any = true;
        }
        if !any {
            o.types = None;
        } else {
            match tb.build() {
                Ok(t) => o.types = Some(t),
                Err(_) => return ERR_ARG,
            }
        }
        0
    }));
    r.unwrap_or(ERR_ARG)
}

/// 扩展名过滤（逗号分隔，如 `"rs,toml"`）
#[unsafe(no_mangle)]
pub extern "C" fn fd_set_extensions(h: *mut c_void, exts: *const u8, n: usize) -> i32 {
    let r = catch_unwind(AssertUnwindSafe(|| unsafe {
        let o = match opt(h) {
            Some(o) => o,
            None => return ERR_ARG,
        };
        let s = String::from_utf8_lossy(bytes(exts, n)).to_string();
        o.extensions = s
            .split(|c: char| c == ',' || c.is_whitespace())
            .map(|p| p.trim().trim_start_matches('.').to_string())
            .filter(|p| !p.is_empty())
            .collect();
        0
    }));
    r.unwrap_or(ERR_ARG)
}

macro_rules! set_flag {
    ($name:ident, $field:ident) => {
        #[unsafe(no_mangle)]
        pub extern "C" fn $name(h: *mut c_void, v: i32) -> i32 {
            let r = catch_unwind(AssertUnwindSafe(|| unsafe {
                match opt(h) {
                    Some(o) => {
                        o.$field = v != 0;
                        0
                    }
                    None => ERR_ARG,
                }
            }));
            r.unwrap_or(ERR_ARG)
        }
    };
}

set_flag!(fd_set_ignore_case, ignore_case);
set_flag!(fd_set_hidden, hidden);
set_flag!(fd_set_follow_links, follow_links);
set_flag!(fd_set_git_ignore, git_ignore);
set_flag!(fd_set_git_global, git_global);
set_flag!(fd_set_git_exclude, git_exclude);
set_flag!(fd_set_parents, parents);

/// 最大深度（`-1` ⇒ 不限）
#[unsafe(no_mangle)]
pub extern "C" fn fd_set_max_depth(h: *mut c_void, v: i32) -> i32 {
    let r = catch_unwind(AssertUnwindSafe(|| unsafe {
        match opt(h) {
            Some(o) => {
                o.max_depth = if v < 0 { None } else { Some(v as usize) };
                0
            }
            None => ERR_ARG,
        }
    }));
    r.unwrap_or(ERR_ARG)
}

// ——————————————————————————————————————————————————————————————
// 查找
// ——————————————————————————————————————————————————————————————

/// 在 `path` 下找名字匹配 `pattern`（**正则**，按文件名匹配）的条目。
///
/// 输出：**NUL 分隔**的路径列表（每条一个路径，末尾也有 NUL）。
/// 两段式：`out == NULL` ⇒ 只问需要多少字节。
#[unsafe(no_mangle)]
pub extern "C" fn fd_find(
    h: *mut c_void,
    pattern: *const u8,
    plen: usize,
    path: *const u8,
    pathlen: usize,
    out: *mut u8,
    cap: usize,
) -> i64 {
    let r = catch_unwind(AssertUnwindSafe(|| unsafe {
        let o = match opt(h) {
            Some(o) => o,
            None => return ERR_ARG as i64,
        };
        let pat = String::from_utf8_lossy(bytes(pattern, plen)).to_string();
        let root = String::from_utf8_lossy(bytes(path, pathlen)).to_string();
        let root = if root.trim().is_empty() { ".".to_string() } else { root };

        let re = match Regex::new(&pat) {
            Ok(re) => re,
            Err(_) => return ERR_REGEX as i64,
        };

        let mut wb = WalkBuilder::new(&root);
        wb.hidden(o.hidden)
            .ignore(o.ignore_case)
            .follow_links(o.follow_links)
            .git_ignore(o.git_ignore)
            .git_global(o.git_global)
            .git_exclude(o.git_exclude)
            .parents(o.parents);
        if let Some(d) = o.max_depth {
            wb.max_depth(Some(d));
        }
        if let Some(t) = &o.types {
            wb.types(t.clone());
        }
        let mut buf: Vec<u8> = Vec::new();
        for entry in wb.build().flatten() {
            let name = entry.file_name().to_string_lossy();
            if !re.is_match(&name) {
                continue;
            }
            // 扩展名过滤（上游用 gitignore 的白名单语义，这里直接按后缀判 —— 更直白）
            if !o.extensions.is_empty() {
                let hit = o.extensions.iter().any(|e| {
                    name.len() > e.len() + 1
                        && name[name.len() - e.len() - 1..].eq_ignore_ascii_case(&format!(".{}", e))
                });
                if !hit {
                    continue;
                }
            }
            buf.extend_from_slice(entry.path().to_string_lossy().as_bytes());
            buf.push(0);
        }
        emit(&buf, out, cap)
    }));
    r.unwrap_or(ERR_ARG as i64)
}
