/* fd 的 **Lua 入口**（每个 target 一份文件）
 *
 * 形状：Lua 侧拿到的是**选项表**，内部摆成导出层的 builder 调用
 *   local fd = require("fd")
 *   local paths = fd.find{ pattern = "\\.rs$", path = ".", type = "f", ext = "rs" }
 *
 * 导出层（`libx_fd.<ext>`）在**运行时** dlopen —— 本文件不链接它。
 *
 * 约定见 mneme#9：字符串按 (ptr,len) 传；产出两段式；多值 = NUL 分隔；
 * 错误 = 负码（这里转成 Lua error）。
 */
/* dladdr/Dl_info 在 Linux 上要 _GNU_SOURCE（macOS 默认有） */
#define _GNU_SOURCE

#include <lua.h>
#include <lauxlib.h>

#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ——— 导出层的符号 ——— */
typedef void *(*fn_new)(void);
typedef void (*fn_free)(void *);
typedef int32_t (*fn_set_types)(void *, const char *, size_t);
typedef int32_t (*fn_set_extensions)(void *, const char *, size_t);
typedef int32_t (*fn_set_flag)(void *, int32_t);
typedef int32_t (*fn_set_max_depth)(void *, int32_t);
typedef int64_t (*fn_find)(void *, const char *, size_t, const char *, size_t,
                           uint8_t *, size_t);

static void *g_lib;
static fn_new p_new;
static fn_free p_free;
static fn_set_types p_set_types;
static fn_set_extensions p_set_extensions;
static fn_set_flag p_set_ignore_case, p_set_hidden, p_set_follow_links;
static fn_set_flag p_set_git_ignore, p_set_git_global, p_set_git_exclude, p_set_parents;
static fn_set_max_depth p_set_max_depth;
static fn_find p_find;

/* ——— 找导出层 ———
 * 顺序：XPKG_LIB_DIR（冒号分隔的目录列表）→ 自己旁边 → 自己上一层/lib
 */
static const char *lib_ext(void) {
#if defined(__APPLE__)
    return "dylib";
#elif defined(_WIN32)
    return "dll";
#else
    return "so";
#endif
}

static void *try_open(const char *dir) {
    char cand[4096];
    snprintf(cand, sizeof cand, "%s/libx_fd.%s", dir, lib_ext());
    return dlopen(cand, RTLD_NOW | RTLD_LOCAL);
}

static void *open_layer(void) {
    const char *env = getenv("XPKG_LIB_DIR");
    if (env && *env) {
        char buf[4096];
        snprintf(buf, sizeof buf, "%s", env);
        for (char *p = buf; p && *p;) {
            char *sep = strchr(p, ':');
            if (sep) *sep = 0;
            if (*p) {
                void *h = try_open(p);
                if (h) return h;
            }
            p = sep ? sep + 1 : NULL;
        }
    }
    /* 自己旁边 / 自己上一层 lib */
    Dl_info info;
    if (dladdr((void *)&open_layer, &info) && info.dli_fname) {
        char dir[4096];
        snprintf(dir, sizeof dir, "%s", info.dli_fname);
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = 0;
            void *h = try_open(dir);
            if (h) return h;
            char up[4096];
            snprintf(up, sizeof up, "%s/../lib", dir);
            h = try_open(up);
            if (h) return h;
        }
    }
    return NULL;
}

static int layer_ready(void) {
    if (g_lib) return 0;
    g_lib = open_layer();
    return g_lib ? 0 : -1;
}

/* ——— 选项表 → builder ——— */

/* 取表里的一个字符串选项（缺省 ⇒ NULL） */
static int opt_str(lua_State *L, const char *key, const char **out, size_t *len) {
    lua_getfield(L, 1, key);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        *out = NULL;
        *len = 0;
        return 0;
    }
    size_t n = 0;
    const char *s = lua_tolstring(L, -1, &n);
    if (!s) {
        lua_pop(L, 1);
        return -1;
    }
    *out = s;
    *len = n;
    return 0; /* 字符串留在栈上（保持活着） */
}

/* 取表里的一个布尔选项（缺省 ⇒ def） */
static int opt_bool(lua_State *L, const char *key, int def) {
    lua_getfield(L, 1, key);
    int v = lua_isnil(L, -1) ? def : lua_toboolean(L, -1);
    lua_pop(L, 1);
    return v;
}

static int opt_int(lua_State *L, const char *key, int def) {
    lua_getfield(L, 1, key);
    int v = lua_isnil(L, -1) ? def : (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    return v;
}

/* ——— fd.find{...} → 路径表 ——— */
static int l_find(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);

    void *h = p_new();
    if (!h) return luaL_error(L, "fd: 句柄建不起来");

    const char *pattern = NULL, *path = NULL, *types = NULL, *exts = NULL;
    size_t plen = 0, pathlen = 0, tlen = 0, elen = 0;
    if (opt_str(L, "pattern", &pattern, &plen) != 0 ||
        opt_str(L, "path", &path, &pathlen) != 0 ||
        opt_str(L, "type", &types, &tlen) != 0 ||
        opt_str(L, "ext", &exts, &elen) != 0) {
        p_free(h);
        return luaL_error(L, "fd: 选项必须是字符串");
    }
    if (types) p_set_types(h, types, tlen);
    if (exts) p_set_extensions(h, exts, elen);
    p_set_ignore_case(h, opt_bool(L, "ignore_case", 0));
    p_set_hidden(h, opt_bool(L, "hidden", 1));
    p_set_follow_links(h, opt_bool(L, "follow_links", 0));
    p_set_git_ignore(h, opt_bool(L, "git_ignore", 1));
    p_set_git_global(h, opt_bool(L, "git_global", 1));
    p_set_git_exclude(h, opt_bool(L, "git_exclude", 1));
    p_set_parents(h, opt_bool(L, "parents", 1));
    p_set_max_depth(h, opt_int(L, "max_depth", -1));

    /* pattern 缺省 ⇒ 匹配一切 */
    const char *pat = pattern ? pattern : "";
    size_t patlen = pattern ? plen : 0;

    int64_t need = p_find(h, pat, patlen, path, pathlen, NULL, 0);
    if (need < 0) {
        p_free(h);
        return luaL_error(L, "fd: 查找失败（码 %d）", (int)need);
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    if (!buf) {
        p_free(h);
        return luaL_error(L, "fd: 内存不够");
    }
    int64_t got = p_find(h, pat, patlen, path, pathlen, buf, (size_t)need);
    p_free(h);
    if (got < 0) {
        free(buf);
        return luaL_error(L, "fd: 查找失败（码 %d）", (int)got);
    }

    /* NUL 分隔 → 表 */
    lua_newtable(L);
    int n = 0;
    size_t start = 0;
    for (size_t i = 0; i < (size_t)got; i++) {
        if (buf[i] == 0) {
            lua_pushlstring(L, (const char *)buf + start, i - start);
            lua_rawseti(L, -2, ++n);
            start = i + 1;
        }
    }
    free(buf);
    return 1;
}

/* ——— fd.find_raw{...} → NUL 分隔的原始串（要 blob 的场合） ——— */
static int l_find_raw(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    void *h = p_new();
    const char *pattern = NULL, *path = NULL;
    size_t plen = 0, pathlen = 0;
    opt_str(L, "pattern", &pattern, &plen);
    opt_str(L, "path", &path, &pathlen);
    const char *pat = pattern ? pattern : "";
    size_t patlen = pattern ? plen : 0;
    int64_t need = p_find(h, pat, patlen, path, pathlen, NULL, 0);
    if (need < 0) {
        p_free(h);
        return luaL_error(L, "fd: 查找失败（码 %d）", (int)need);
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    int64_t got = p_find(h, pat, patlen, path, pathlen, buf, (size_t)need);
    p_free(h);
    if (got < 0) {
        free(buf);
        return luaL_error(L, "fd: 查找失败（码 %d）", (int)got);
    }
    lua_pushlstring(L, (const char *)buf, (size_t)got);
    free(buf);
    return 1;
}

/* ——— 模块入口 ——— */
static const luaL_Reg funcs[] = {
    {"find", l_find},
    {"find_raw", l_find_raw},
    {NULL, NULL},
};

int luaopen_fd(lua_State *L) {
    if (layer_ready() != 0) {
        return luaL_error(L, "fd: 找不到导出层（libx_fd.%s）—— 设 XPKG_LIB_DIR", lib_ext());
    }
    p_new = (fn_new)dlsym(g_lib, "fd_new");
    p_free = (fn_free)dlsym(g_lib, "fd_free");
    p_set_types = (fn_set_types)dlsym(g_lib, "fd_set_types");
    p_set_extensions = (fn_set_extensions)dlsym(g_lib, "fd_set_extensions");
    p_set_ignore_case = (fn_set_flag)dlsym(g_lib, "fd_set_ignore_case");
    p_set_hidden = (fn_set_flag)dlsym(g_lib, "fd_set_hidden");
    p_set_follow_links = (fn_set_flag)dlsym(g_lib, "fd_set_follow_links");
    p_set_git_ignore = (fn_set_flag)dlsym(g_lib, "fd_set_git_ignore");
    p_set_git_global = (fn_set_flag)dlsym(g_lib, "fd_set_git_global");
    p_set_git_exclude = (fn_set_flag)dlsym(g_lib, "fd_set_git_exclude");
    p_set_parents = (fn_set_flag)dlsym(g_lib, "fd_set_parents");
    p_set_max_depth = (fn_set_max_depth)dlsym(g_lib, "fd_set_max_depth");
    p_find = (fn_find)dlsym(g_lib, "fd_find");
    if (!p_new || !p_free || !p_find || !p_set_types || !p_set_extensions) {
        return luaL_error(L, "fd: 导出层缺符号");
    }
    luaL_newlib(L, funcs);
    return 1;
}
