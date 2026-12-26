/* fd 的 **sqlite 入口**（每个 target 一份文件）
 *
 *   .load ./fd.so
 *   select fd_find('\.rs$', '.');      -- JSON 数组（字符串）
 *
 * 函数名**带能力前缀**（sqlite 的函数名在连接的全局命名空间里 ⇒ 不带前缀会撞）。
 * 导出层在**运行时** dlopen；本文件不链接它。
 */
/* dladdr/Dl_info 在 Linux 上要 _GNU_SOURCE（macOS 默认有） */
#define _GNU_SOURCE

#include "sqlite3ext.h"
SQLITE_EXTENSION_INIT1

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
typedef int64_t (*fn_find)(void *, const char *, size_t, const char *, size_t,
                           uint8_t *, size_t);

static void *g_lib;
static fn_new p_new;
static fn_free p_free;
static fn_set_types p_set_types;
static fn_set_extensions p_set_extensions;
static fn_set_flag p_set_ignore_case, p_set_hidden;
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
    p_find = (fn_find)dlsym(g_lib, "fd_find");
    if (!p_new || !p_free || !p_find) return -1;
    return 0;
}

/* 原样追加（结构字符用它，别拿转义那套） */
static void json_raw(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    while (*len + n + 1 > *cap) {
        *cap = (*cap ? *cap * 2 : 256);
        *buf = (char *)realloc(*buf, *cap);
    }
    memcpy(*buf + *len, s, n);
    *len += n;
}

/* JSON 字符串转义 */
static void json_escape(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        const char *esc = NULL;
        char tmp[8];
        switch (c) {
            case '"': esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\n': esc = "\\n"; break;
            case '\r': esc = "\\r"; break;
            case '\t': esc = "\\t"; break;
            default:
                if ((unsigned char)c < 0x20) {
                    snprintf(tmp, sizeof tmp, "\\u%04x", (unsigned char)c);
                    esc = tmp;
                }
                break;
        }
        const char *piece = esc ? esc : &c;
        size_t plen = esc ? strlen(esc) : 1;
        while (*len + plen + 1 > *cap) {
            *cap = (*cap ? *cap * 2 : 256);
            *buf = (char *)realloc(*buf, *cap);
        }
        memcpy(*buf + *len, piece, plen);
        *len += plen;
    }
}

/* fd_find(pattern, path) → JSON 数组 */
static void sql_fd_find(sqlite3_context *ctx, int argc, sqlite3_value **argv) {
    if (layer_ready() != 0) {
        sqlite3_result_error(ctx, "fd: 找不到导出层", -1);
        return;
    }
    const char *pattern = (const char *)sqlite3_value_text(argv[0]);
    const char *path = argc > 1 ? (const char *)sqlite3_value_text(argv[1]) : ".";
    if (!pattern) {
        sqlite3_result_error(ctx, "fd_find: pattern 必须是字符串", -1);
        return;
    }
    if (!path) path = ".";

    void *h = p_new();
    if (!h) { sqlite3_result_error(ctx, "fd: 句柄建不起来", -1); return; }

    int64_t need = p_find(h, pattern, strlen(pattern), path, strlen(path), NULL, 0);
    if (need < 0) {
        p_free(h);
        sqlite3_result_error(ctx, "fd: 查找失败", -1);
        return;
    }
    uint8_t *raw = (uint8_t *)malloc((size_t)need + 1);
    if (!raw) { p_free(h); sqlite3_result_error(ctx, "fd: 内存不够", -1); return; }
    int64_t got = p_find(h, pattern, strlen(pattern), path, strlen(path), raw, (size_t)need);
    p_free(h);
    if (got < 0) {
        free(raw);
        sqlite3_result_error(ctx, "fd: 查找失败", -1);
        return;
    }

    /* NUL 分隔 ⇒ JSON 数组 */
    char *out = NULL;
    size_t len = 0, cap = 0;
    json_raw(&out, &len, &cap, "[", 1);
    size_t start = 0;
    int first = 1;
    for (size_t i = 0; i < (size_t)got; i++) {
        if (raw[i] == 0) {
            if (!first) json_raw(&out, &len, &cap, ",", 1);
            first = 0;
            json_raw(&out, &len, &cap, "\"", 1);
            json_escape(&out, &len, &cap, (const char *)raw + start, i - start);
            json_raw(&out, &len, &cap, "\"", 1);
            start = i + 1;
        }
    }
    json_raw(&out, &len, &cap, "]", 1);
    free(raw);
    sqlite3_result_text(ctx, out ? out : "[]", (int)len, SQLITE_TRANSIENT);
    free(out);
}

/* fd_find_count(pattern, path) → 条数 */
static void sql_fd_find_count(sqlite3_context *ctx, int argc, sqlite3_value **argv) {
    if (layer_ready() != 0) {
        sqlite3_result_error(ctx, "fd: 找不到导出层", -1);
        return;
    }
    const char *pattern = (const char *)sqlite3_value_text(argv[0]);
    const char *path = argc > 1 ? (const char *)sqlite3_value_text(argv[1]) : ".";
    if (!pattern) {
        sqlite3_result_error(ctx, "fd_find_count: pattern 必须是字符串", -1);
        return;
    }
    if (!path) path = ".";
    void *h = p_new();
    int64_t need = p_find(h, pattern, strlen(pattern), path, strlen(path), NULL, 0);
    if (need < 0) { p_free(h); sqlite3_result_error(ctx, "fd: 查找失败", -1); return; }
    uint8_t *raw = (uint8_t *)malloc((size_t)need + 1);
    int64_t got = p_find(h, pattern, strlen(pattern), path, strlen(path), raw, (size_t)need);
    p_free(h);
    if (got < 0) { free(raw); sqlite3_result_error(ctx, "fd: 查找失败", -1); return; }
    int count = 0;
    for (size_t i = 0; i < (size_t)got; i++) if (raw[i] == 0) count++;
    free(raw);
    sqlite3_result_int(ctx, count);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int sqlite3_fd_init(sqlite3 *db, char **pzErrMsg, const sqlite3_api_routines *pApi) {
    SQLITE_EXTENSION_INIT2(pApi);
    (void)pzErrMsg;
    if (layer_ready() != 0) {
        if (pzErrMsg) *pzErrMsg = sqlite3_mprintf("fd: 找不到导出层（libx_fd.%s）", lib_ext());
        return SQLITE_ERROR;
    }
    sqlite3_create_function(db, "fd_find", 2, SQLITE_UTF8, NULL, sql_fd_find, NULL, NULL);
    sqlite3_create_function(db, "fd_find_count", 2, SQLITE_UTF8, NULL, sql_fd_find_count, NULL, NULL);
    return SQLITE_OK;
}
