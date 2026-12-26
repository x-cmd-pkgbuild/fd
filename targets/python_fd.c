/* fd 的 **python 入口**（每个 target 一份文件）
 *
 *   import fd
 *   fd.find("\\.rs$", ".")          -- list[str]
 *   fd.find_count("\\.rs$", ".")    -- int
 *
 * 导出层（`libx_fd.<ext>`）在**运行时** dlopen —— 本文件不链接它。
 */
#define PY_SSIZE_T_CLEAN
/* dladdr/Dl_info 在 Linux 上要 _GNU_SOURCE（macOS 默认有） */
#define _GNU_SOURCE

#include <Python.h>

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

/* find(pattern, path=".") → list[str] */
static PyObject *py_find(PyObject *self, PyObject *args) {
    (void)self;
    const char *pattern = NULL, *path = ".";
    if (!PyArg_ParseTuple(args, "s|s", &pattern, &path)) return NULL;
    if (layer_ready() != 0) {
        PyErr_SetString(PyExc_RuntimeError, "fd: 找不到导出层");
        return NULL;
    }
    void *h = p_new();
    if (!h) return PyErr_NoMemory();
    int64_t need = p_find(h, pattern, strlen(pattern), path, strlen(path), NULL, 0);
    if (need < 0) { p_free(h); PyErr_SetString(PyExc_RuntimeError, "fd: 查找失败"); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    if (!buf) { p_free(h); return PyErr_NoMemory(); }
    int64_t got = p_find(h, pattern, strlen(pattern), path, strlen(path), buf, (size_t)need);
    p_free(h);
    if (got < 0) { free(buf); PyErr_SetString(PyExc_RuntimeError, "fd: 查找失败"); return NULL; }
    PyObject *list = PyList_New(0);
    size_t start = 0;
    for (size_t i = 0; i < (size_t)got; i++) {
        if (buf[i] == 0) {
            PyObject *s = PyUnicode_FromStringAndSize((const char *)buf + start, (Py_ssize_t)(i - start));
            PyList_Append(list, s);
            Py_DECREF(s);
            start = i + 1;
        }
    }
    free(buf);
    return list;
}

/* find_count(pattern, path=".") → int */
static PyObject *py_find_count(PyObject *self, PyObject *args) {
    (void)self;
    const char *pattern = NULL, *path = ".";
    if (!PyArg_ParseTuple(args, "s|s", &pattern, &path)) return NULL;
    if (layer_ready() != 0) {
        PyErr_SetString(PyExc_RuntimeError, "fd: 找不到导出层");
        return NULL;
    }
    void *h = p_new();
    if (!h) return PyErr_NoMemory();
    int64_t need = p_find(h, pattern, strlen(pattern), path, strlen(path), NULL, 0);
    if (need < 0) { p_free(h); PyErr_SetString(PyExc_RuntimeError, "fd: 查找失败"); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    int64_t got = p_find(h, pattern, strlen(pattern), path, strlen(path), buf, (size_t)need);
    p_free(h);
    if (got < 0) { free(buf); PyErr_SetString(PyExc_RuntimeError, "fd: 查找失败"); return NULL; }
    int count = 0;
    for (size_t i = 0; i < (size_t)got; i++) if (buf[i] == 0) count++;
    free(buf);
    return PyLong_FromLong(count);
}

static PyMethodDef methods[] = {
    {"find", py_find, METH_VARARGS, "找文件 → list[str]"},
    {"find_count", py_find_count, METH_VARARGS, "找文件 → 条数"},
    {NULL, NULL, 0, NULL},
};

static struct PyModuleDef module = {
    PyModuleDef_HEAD_INIT, "fd", "fd —— 找文件", -1, methods,
};

PyMODINIT_FUNC PyInit_fd(void) { return PyModule_Create(&module); }
