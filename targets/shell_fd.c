/* fd 的 **shell 入口**（每个 target 一份文件）—— bash + zsh
 *
 *   bash: enable -f fd.so fd_find
 *   zsh : zmodload fd.so
 *
 *   fd_find [-t f|d|l|x|e] [-e exts] [-i] [--hidden|--no-hidden] pattern [path]
 *
 * 输出：每条路径一行（写到 stdout）。
 * 导出层在**运行时** dlopen；本文件不链接它。
 */
/* dladdr/Dl_info 在 Linux 上要 _GNU_SOURCE（macOS 默认有） */
#define _GNU_SOURCE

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

/* ——— 共用的那一趟：argv 进去，路径行出去 ——— */
static int fd_run(char **argv, int argc) {
    if (layer_ready() != 0) {
        fprintf(stderr, "fd_find: 找不到导出层（libx_fd.%s）\n", lib_ext());
        return 1;
    }
    const char *types = NULL, *exts = NULL, *pattern = NULL, *path = NULL;
    int ignore_case = 0, hidden = 1, follow = 0, git_ignore = 1, max_depth = -1;

    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!a) continue;
        if (!strcmp(a, "-t") && i + 1 < argc) { types = argv[++i]; }
        else if (!strcmp(a, "-e") && i + 1 < argc) { exts = argv[++i]; }
        else if (!strcmp(a, "-i")) { ignore_case = 1; }
        else if (!strcmp(a, "--hidden")) { hidden = 1; }
        else if (!strcmp(a, "--no-hidden")) { hidden = 0; }
        else if (!strcmp(a, "-L")) { follow = 1; }
        else if (!strcmp(a, "--no-gitignore")) { git_ignore = 0; }
        else if (!strcmp(a, "--max-depth") && i + 1 < argc) { max_depth = atoi(argv[++i]); }
        else if (!pattern) { pattern = a; }
        else if (!path) { path = a; }
        else {
            fprintf(stderr, "fd_find: 用法: fd_find [-t f|d|l|x|e] [-e exts] [-i] "
                            "[--hidden|--no-hidden] pattern [path]\n");
            return 2;
        }
    }
    if (!pattern) {
        fprintf(stderr, "fd_find: 缺 pattern\n");
        return 2;
    }

    void *h = p_new();
    if (!h) return 1;
    if (types) p_set_types(h, types, strlen(types));
    if (exts) p_set_extensions(h, exts, strlen(exts));
    p_set_ignore_case(h, ignore_case);
    p_set_hidden(h, hidden);
    p_set_follow_links(h, follow);
    p_set_git_ignore(h, git_ignore);
    p_set_max_depth(h, max_depth);

    const char *pat = pattern;
    const char *pth = path ? path : ".";
    int64_t need = p_find(h, pat, strlen(pat), pth, strlen(pth), NULL, 0);
    if (need < 0) {
        p_free(h);
        fprintf(stderr, "fd_find: 查找失败（码 %d）\n", (int)need);
        return 1;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    if (!buf) { p_free(h); return 1; }
    int64_t got = p_find(h, pat, strlen(pat), pth, strlen(pth), buf, (size_t)need);
    p_free(h);
    if (got < 0) {
        free(buf);
        fprintf(stderr, "fd_find: 查找失败（码 %d）\n", (int)got);
        return 1;
    }
    size_t start = 0;
    for (size_t k = 0; k < (size_t)got; k++) {
        if (buf[k] == 0) {
            fwrite(buf + start, 1, k - start, stdout);
            fputc('\n', stdout);
            start = k + 1;
        }
    }
    free(buf);
    /* **必须 flush** —— bash 的重定向在 builtin 返回后才恢复 fd 1 */
    fflush(stdout);
    return 0;
}

/* ============ bash ============ */
#ifndef NO_BASH
typedef struct word_desc {
    char *word;
    int flags;
} WORD_DESC;
typedef struct word_list {
    struct word_list *next;
    WORD_DESC *word;
} WORD_LIST;
typedef int sh_builtin_func_t(WORD_LIST *);

struct builtin_b {
    char *name;
    sh_builtin_func_t *function;
    int flags;
    char *const *long_doc;
    const char *short_doc;
    char *handle;
};

static int fd_fn(WORD_LIST *words) {
    char *argv[64];
    int argc = 0;
    for (WORD_LIST *w = words; w && w->word && argc < 63; w = w->next) {
        argv[argc++] = w->word->word;
    }
    argv[argc] = NULL;
    return fd_run(argv, argc);
}

/* `enable -f <so> <name>` 找的就是 <name>_struct */
__attribute__((visibility("default"))) struct builtin_b fd_find_struct = {
    (char *)"fd_find",
    &fd_fn,
    0x01,
    0,
    (char *)"fd_find —— 在进程内找文件",
    0,
};
__attribute__((visibility("default"))) int fd_find_builtin_load(char *name) {
    (void)name;
    return 1;
}
#endif /* NO_BASH */

/* ============ zsh ============ */
#ifndef NO_ZSH
typedef struct module *Module;
typedef struct options *Options;
typedef struct hashnode {
    void *next;
    char *nam;
    int flags;
} HashNode;
typedef int (*HandlerFunc)(char *, char **, Options, int);

struct zbuiltin {
    HashNode node;
    HandlerFunc handlerfunc;
    int minargs, maxargs, funcid;
    char *optstr, *defopts;
};
typedef struct zbuiltin ZBuiltin;

struct zfeatures {
    ZBuiltin *bn_list;
    int bn_size;
    void *cd_list;
    int cd_size;
    void *mf_list;
    int mf_size;
    void *pd_list;
    int pd_size;
    int n_abstract;
};

/* 弱符号：宿主不提供时是 NULL，不影响 dlopen 成功 */
extern char **featuresarray(Module m, struct zfeatures *f) __attribute__((weak));
extern int handlefeatures(Module m, struct zfeatures *f, int **enables) __attribute__((weak));

static int fd_zbin(char *nam, char **args, Options ops, int func) {
    (void)nam;
    (void)ops;
    (void)func;
    char *argv[64];
    int argc = 0;
    if (args) {
        for (; args[argc] && argc < 63; argc++) argv[argc] = args[argc];
    }
    argv[argc] = NULL;
    return fd_run(argv, argc);
}

static ZBuiltin fd_bt = {
    {NULL, (char *)"fd_find", 0},
    fd_zbin,
    0,
    -1,
    0,
    (char *)"",
    NULL,
};
static struct zfeatures fd_feat = {&fd_bt, 1, NULL, 0, NULL, 0, NULL, 0, 0};

int setup_(Module m) { (void)m; return 0; }
int features_(Module m, char ***features) {
    if (!featuresarray) return 1;
    *features = featuresarray(m, &fd_feat);
    return 0;
}
int enables_(Module m, int **enables) {
    if (!handlefeatures) return 1;
    return handlefeatures(m, &fd_feat, enables);
}
int boot_(Module m) { (void)m; return 0; }
int cleanup_(Module m) {
    if (!handlefeatures) return 0;
    return handlefeatures(m, &fd_feat, NULL);
}
int finish_(Module m) { (void)m; return 0; }
#endif /* NO_ZSH */
