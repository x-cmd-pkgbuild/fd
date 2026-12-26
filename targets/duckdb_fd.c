/* fd 的 **duckdb 入口**（每个 target 一份文件）
 *
 *   LOAD '/path/fd.duckdb_extension';   -- 要 -unsigned
 *   SELECT fd_find('\.rs$', '.');        -- JSON 数组
 *   SELECT fd_find_count('\.rs$', '.');  -- 条数
 *
 * duckdb 的扩展用**稳定的 C ABI**（duckdb_extension.h）：扩展**不链 libduckdb**，
 * 所有 duckdb_* 调用都走宿主交给我们的 api 结构体。
 * **入口符号由文件名推导** ⇒ 文件名要叫 `fd.duckdb_extension` ⇒ 符号 `fd_init_c_api`。
 *
 * 导出层（`libx_fd.<ext>`）在**运行时** dlopen —— 本文件不链接它。
 */
/* dladdr/Dl_info 在 Linux 上要 _GNU_SOURCE（macOS 默认有） */
#define _GNU_SOURCE

#include "duckdb_extension.h"
DUCKDB_EXTENSION_GLOBAL

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *(*fn_new)(void);
typedef void (*fn_free)(void *);
typedef int64_t (*fn_find)(void *, const char *, size_t, const char *, size_t,
                           uint8_t *, size_t);

static void *g_lib;
static fn_new p_new;
static fn_free p_free;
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
    p_find = (fn_find)dlsym(g_lib, "fd_find");
    if (!p_new || !p_free || !p_find) return -1;
    return 0;
}


/* 原样追加（结构字符用它） */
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
            case '"': esc = "\""; break;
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
static void duck_fd_find(duckdb_function_info info, duckdb_data_chunk input,
                         duckdb_vector output) {
    (void)info;
    if (layer_ready() != 0) return;
    idx_t n = duckdb_data_chunk_get_size(input);
    if (n == 0) return;
    duckdb_vector pv = duckdb_data_chunk_get_vector(input, 0);
    duckdb_vector qv = duckdb_data_chunk_get_vector(input, 1);
    duckdb_string_t *ps = (duckdb_string_t *)duckdb_vector_get_data(pv);
    duckdb_string_t *qs = (duckdb_string_t *)duckdb_vector_get_data(qv);
    uint64_t *pvalid = duckdb_vector_get_validity(pv);
    uint64_t *qvalid = duckdb_vector_get_validity(qv);
    for (idx_t row = 0; row < n; row++) {
        if (pvalid && !duckdb_validity_row_is_valid(pvalid, row)) continue;
        if (qvalid && !duckdb_validity_row_is_valid(qvalid, row)) continue;
        const char *pattern = duckdb_string_t_data(&ps[row]);
        const char *path = duckdb_string_t_data(&qs[row]);
        void *h = p_new();
        if (!h) continue;
        int64_t need = p_find(h, pattern, strlen(pattern), path, strlen(path), NULL, 0);
        if (need < 0) { p_free(h); continue; }
        uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
        if (!buf) { p_free(h); continue; }
        int64_t got = p_find(h, pattern, strlen(pattern), path, strlen(path), buf, (size_t)need);
        p_free(h);
        if (got < 0) { free(buf); continue; }
        /* NUL 分隔 ⇒ JSON 数组 */
        char *out = NULL; size_t len = 0, cap = 0;
        json_raw(&out, &len, &cap, "[", 1);
        size_t start = 0; int first = 1;
        for (size_t i = 0; i < (size_t)got; i++) {
            if (buf[i] == 0) {
                if (!first) json_raw(&out, &len, &cap, ",", 1);
                first = 0;
                json_raw(&out, &len, &cap, "\"", 1);
                json_escape(&out, &len, &cap, (const char *)buf + start, i - start);
                json_raw(&out, &len, &cap, "\"", 1);
                start = i + 1;
            }
        }
        json_raw(&out, &len, &cap, "]", 1);
        free(buf);
        duckdb_vector_assign_string_element_len(output, row, out ? out : "[]", (idx_t)len);
        free(out);
    }
}

/* fd_find_count(pattern, path) → 条数 */
static void duck_fd_find_count(duckdb_function_info info, duckdb_data_chunk input,
                               duckdb_vector output) {
    (void)info;
    if (layer_ready() != 0) return;
    idx_t n = duckdb_data_chunk_get_size(input);
    if (n == 0) return;
    duckdb_vector pv = duckdb_data_chunk_get_vector(input, 0);
    duckdb_vector qv = duckdb_data_chunk_get_vector(input, 1);
    duckdb_string_t *ps = (duckdb_string_t *)duckdb_vector_get_data(pv);
    duckdb_string_t *qs = (duckdb_string_t *)duckdb_vector_get_data(qv);
    uint64_t *pvalid = duckdb_vector_get_validity(pv);
    uint64_t *qvalid = duckdb_vector_get_validity(qv);
    for (idx_t row = 0; row < n; row++) {
        if (pvalid && !duckdb_validity_row_is_valid(pvalid, row)) continue;
        if (qvalid && !duckdb_validity_row_is_valid(qvalid, row)) continue;
        const char *pattern = duckdb_string_t_data(&ps[row]);
        const char *path = duckdb_string_t_data(&qs[row]);
        void *h = p_new();
        if (!h) continue;
        int64_t need = p_find(h, pattern, strlen(pattern), path, strlen(path), NULL, 0);
        if (need < 0) { p_free(h); continue; }
        uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
        int64_t got = p_find(h, pattern, strlen(pattern), path, strlen(path), buf, (size_t)need);
        p_free(h);
        if (got < 0) { free(buf); continue; }
        int count = 0;
        for (size_t i = 0; i < (size_t)got; i++) if (buf[i] == 0) count++;
        free(buf);
        char num[32];
        snprintf(num, sizeof num, "%d", count);
        duckdb_vector_assign_string_element_len(output, row, num, (idx_t)strlen(num));
    }
}

/* 注册： */
bool fd_init_c_api(duckdb_extension_info info, struct duckdb_extension_access *access) {
    duckdb_ext_api_v1 *res =
        (duckdb_ext_api_v1 *)access->get_api(info, DUCKDB_EXTENSION_API_VERSION_STRING);
    if (!res) return false;
    duckdb_ext_api = *res;

    duckdb_database *db = access->get_database(info);
    duckdb_connection conn;
    if (duckdb_connect(*db, &conn) == DuckDBError) {
        access->set_error(info, "connect failed");
        return false;
    }
    if (layer_ready() != 0) {
        access->set_error(info, "fd: 找不到导出层（libx_fd）");
        duckdb_disconnect(&conn);
        return false;
    }

    {
        duckdb_scalar_function fn = duckdb_create_scalar_function();
        duckdb_scalar_function_set_name(fn, "fd_find");
        duckdb_logical_type rt = duckdb_create_logical_type(DUCKDB_TYPE_VARCHAR);
        duckdb_scalar_function_set_return_type(fn, rt);
        for (int i = 0; i < 2; i++) {
            duckdb_logical_type at = duckdb_create_logical_type(DUCKDB_TYPE_VARCHAR);
            duckdb_scalar_function_add_parameter(fn, at);
            duckdb_destroy_logical_type(&at);
        }
        duckdb_destroy_logical_type(&rt);
        duckdb_scalar_function_set_function(fn, duck_fd_find);
        if (duckdb_register_scalar_function(conn, fn) != DuckDBSuccess) {
            access->set_error(info, "register failed");
            duckdb_destroy_scalar_function(&fn);
            duckdb_disconnect(&conn);
            return false;
        }
        duckdb_destroy_scalar_function(&fn);
    }
    {
        duckdb_scalar_function fn = duckdb_create_scalar_function();
        duckdb_scalar_function_set_name(fn, "fd_find_count");
        duckdb_logical_type rt = duckdb_create_logical_type(DUCKDB_TYPE_VARCHAR);
        duckdb_scalar_function_set_return_type(fn, rt);
        for (int i = 0; i < 2; i++) {
            duckdb_logical_type at = duckdb_create_logical_type(DUCKDB_TYPE_VARCHAR);
            duckdb_scalar_function_add_parameter(fn, at);
            duckdb_destroy_logical_type(&at);
        }
        duckdb_destroy_logical_type(&rt);
        duckdb_scalar_function_set_function(fn, duck_fd_find_count);
        if (duckdb_register_scalar_function(conn, fn) != DuckDBSuccess) {
            access->set_error(info, "register failed");
            duckdb_destroy_scalar_function(&fn);
            duckdb_disconnect(&conn);
            return false;
        }
        duckdb_destroy_scalar_function(&fn);
    }

    duckdb_disconnect(&conn);
    return true;
}
