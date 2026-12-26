/* fd 的 **node 入口**（每个 target 一份文件）
 *
 *   const fd = require("fd");
 *   fd.find({ pattern: "\\.rs$", path: "." });   -- 数组
 *   fd.findCount({ pattern: "\\.rs$", path: "." });
 *
 * napi_* 全部运行时 dlsym（宿主提供 ⇒ 直接调用会变成未定义符号）。
 * 入口符号固定 `napi_register_module_v1` ⇒ node 用 process.dlopen(module, path) 加载。
 */
#ifndef NO_NODE
/* dladdr/Dl_info 在 Linux 上要 _GNU_SOURCE（macOS 默认有） */
#define _GNU_SOURCE

#include <node_api.h>

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int layer_ready(void) {
    if (g_lib) return 0;
    const char *env = getenv("XPKG_LIB_DIR");
    if (env && *env) {
        char buf[4096];
        snprintf(buf, sizeof buf, "%s", env);
        for (char *p = buf; p && *p;) {
            char *sep = strchr(p, ':');
            if (sep) *sep = 0;
            if (*p) {
                void *h = try_open(p);
                if (h) { g_lib = h; break; }
            }
            p = sep ? sep + 1 : NULL;
        }
    }
    if (!g_lib) {
        Dl_info info;
        if (dladdr((void *)&layer_ready, &info) && info.dli_fname) {
            char dir[4096];
            snprintf(dir, sizeof dir, "%s", info.dli_fname);
            char *slash = strrchr(dir, '/');
            if (slash) {
                *slash = 0;
                g_lib = try_open(dir);
                if (!g_lib) {
                    char up[4096];
                    snprintf(up, sizeof up, "%s/../lib", dir);
                    g_lib = try_open(up);
                }
            }
        }
    }
    if (!g_lib) return -1;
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
    if (!p_new || !p_free || !p_find) return -1;
    return 0;
}

static napi_value (*p_create_array)(napi_env, napi_value *);
static napi_value (*p_create_buffer_copy)(napi_env, size_t, void *, void **, napi_value *);
static napi_value (*p_create_function)(napi_env, const char *, size_t, napi_callback, void *, napi_value *);
static napi_value (*p_create_string_utf8)(napi_env, const char *, size_t, napi_value *);
static napi_value (*p_get_named_property)(napi_env, napi_value, const char *, napi_value *);
static napi_value (*p_get_value_string_utf8)(napi_env, napi_value, char *, size_t, size_t *);
static napi_value (*p_get_cb_info)(napi_env, napi_callback_info, size_t *, napi_value *, napi_value *, napi_value *);
static napi_value (*p_set_named_property)(napi_env, napi_value, const char *, napi_value);
static napi_value (*p_set_element)(napi_env, napi_value, uint32_t, napi_value);
static napi_value (*p_throw_error)(napi_env, const char *, const char *);
static napi_value (*p_typeof)(napi_env, napi_value, napi_valuetype *);
static napi_value (*p_get_value_int32)(napi_env, napi_value, int32_t *);
static napi_value (*p_get_value_bool)(napi_env, napi_value, bool *);

/* 选项表里的一个字符串 */
static bool opt_str(napi_env env, napi_value opts, const char *key,
                    char *buf, size_t cap, size_t *len) {
    napi_value v = NULL;
    if (!opts) return false;
    if (p_get_named_property(env, opts, key, &v) != napi_ok || v == NULL) return false;
    napi_valuetype t;
    if (p_typeof(env, v, &t) != napi_ok || t != napi_string) return false;
    size_t n = 0;
    if (p_get_value_string_utf8(env, v, NULL, 0, &n) != napi_ok) return false;
    if (n + 1 > cap) return false;
    if (p_get_value_string_utf8(env, v, buf, cap, &n) != napi_ok) return false;
    /* **用 strlen 定长度** —— napi 报的长度有时把结尾的 NUL 算进去 */
    *len = strlen(buf);
    return true;
}

static bool opt_bool(napi_env env, napi_value opts, const char *key, bool def) {
    napi_value v = NULL;
    if (!opts) return def;
    if (p_get_named_property(env, opts, key, &v) != napi_ok || v == NULL) return def;
    napi_valuetype t;
    if (p_typeof(env, v, &t) != napi_ok || t != napi_boolean) return def;
    bool b = def;
    p_get_value_bool(env, v, &b);
    return b;
}

static int opt_int(napi_env env, napi_value opts, const char *key, int def) {
    napi_value v = NULL;
    if (!opts) return def;
    if (p_get_named_property(env, opts, key, &v) != napi_ok || v == NULL) return def;
    napi_valuetype t = 99;
    if (p_typeof(env, v, &t) != napi_ok || t != napi_number) return def;
    int32_t i = def;
    p_get_value_int32(env, v, &i);
    return i;
}

/* fd.find(opts) → 路径数组 */
static napi_value node_find(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value argv[1];
    if (p_get_cb_info(env, info, &argc, argv, NULL, NULL) != napi_ok || argc < 1) {
        p_throw_error(env, NULL, "fd.find: 需要一个选项对象");
        return NULL;
    }
    if (layer_ready() != 0) {
        p_throw_error(env, NULL, "fd: 找不到导出层");
        return NULL;
    }
    char pattern[256] = "", path[1024] = ".", types[64] = "", exts[256] = "";
    size_t plen = 0, pathlen = 1;
    opt_str(env, argv[0], "pattern", pattern, sizeof pattern, &plen);
    opt_str(env, argv[0], "path", path, sizeof path, &pathlen);
    size_t tlen = 0, elen = 0;
    opt_str(env, argv[0], "type", types, sizeof types, &tlen);
    opt_str(env, argv[0], "ext", exts, sizeof exts, &elen);

    void *h = p_new();
    if (!h) return NULL;
    if (tlen) p_set_types(h, types, tlen);
    if (elen) p_set_extensions(h, exts, elen);
    p_set_ignore_case(h, opt_bool(env, argv[0], "ignore_case", false));
    p_set_hidden(h, opt_bool(env, argv[0], "hidden", true));
    p_set_follow_links(h, opt_bool(env, argv[0], "follow_links", false));
    p_set_git_ignore(h, opt_bool(env, argv[0], "git_ignore", true));
    p_set_git_global(h, opt_bool(env, argv[0], "git_global", true));
    p_set_git_exclude(h, opt_bool(env, argv[0], "git_exclude", true));
    p_set_parents(h, opt_bool(env, argv[0], "parents", true));
    p_set_max_depth(h, opt_int(env, argv[0], "max_depth", -1));

    int64_t need = p_find(h, pattern, plen, path, pathlen, NULL, 0);
    if (need < 0) {
        p_free(h);
        p_throw_error(env, NULL, "fd: 查找失败");
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    if (!buf) { p_free(h); return NULL; }
    int64_t got = p_find(h, pattern, plen, path, pathlen, buf, (size_t)need);
    p_free(h);
    if (got < 0) {
        free(buf);
        p_throw_error(env, NULL, "fd: 查找失败");
        return NULL;
    }
    napi_value arr;
    p_create_array(env, &arr);
    uint32_t n = 0;
    size_t start = 0;
    for (size_t i = 0; i < (size_t)got; i++) {
        if (buf[i] == 0) {
            napi_value s;
            p_create_string_utf8(env, (const char *)buf + start, i - start, &s);
            p_set_element(env, arr, n++, s);
            start = i + 1;
        }
    }
    free(buf);
    return arr;
}

NAPI_MODULE_INIT() {
    p_create_array = (void *)dlsym(RTLD_DEFAULT, "napi_create_array");
    p_create_buffer_copy = (void *)dlsym(RTLD_DEFAULT, "napi_create_buffer_copy");
    p_create_function = (void *)dlsym(RTLD_DEFAULT, "napi_create_function");
    p_create_string_utf8 = (void *)dlsym(RTLD_DEFAULT, "napi_create_string_utf8");
    p_get_named_property = (void *)dlsym(RTLD_DEFAULT, "napi_get_named_property");
    p_get_value_string_utf8 = (void *)dlsym(RTLD_DEFAULT, "napi_get_value_string_utf8");
    p_get_cb_info = (void *)dlsym(RTLD_DEFAULT, "napi_get_cb_info");
    p_set_named_property = (void *)dlsym(RTLD_DEFAULT, "napi_set_named_property");
    p_set_element = (void *)dlsym(RTLD_DEFAULT, "napi_set_element");
    p_throw_error = (void *)dlsym(RTLD_DEFAULT, "napi_throw_error");
    p_typeof = (void *)dlsym(RTLD_DEFAULT, "napi_typeof");
    p_get_value_int32 = (void *)dlsym(RTLD_DEFAULT, "napi_get_value_int32");
    p_get_value_bool = (void *)dlsym(RTLD_DEFAULT, "napi_get_value_bool");
    if (!p_create_array || !p_create_function || !p_get_cb_info || !p_typeof) return NULL;
    napi_value fn;
    if (p_create_function(env, "find", NAPI_AUTO_LENGTH, node_find, NULL, &fn) != napi_ok)
        return NULL;
    if (p_set_named_property(env, exports, "find", fn) != napi_ok) return NULL;
    return exports;
}
#endif /* NO_NODE */
