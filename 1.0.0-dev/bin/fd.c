/* fd 的**薄 CLI**（我们自己写的壳）—— 一个包里**一份上游代码**
 *
 *   fd [-t f|d|l|x|e] [-e exts] [-i] [--hidden|--no-hidden] [-L] pattern [path]
 *
 * 它**直接用我们的导出层**（C ABI）⇒ **不带上游自己的 CLI** ⇒
 * 包里上游的代码**只有一份**（在导出层里）⇒ 比带上游 CLI 小一半。
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 导出层的 ABI（就是契约本身） */
typedef void *(*fn_new)(void);
typedef void (*fn_free)(void *);
typedef int32_t (*fn_set_types)(void *, const char *, size_t);
typedef int32_t (*fn_set_extensions)(void *, const char *, size_t);
typedef int32_t (*fn_set_flag)(void *, int32_t);
typedef int32_t (*fn_set_max_depth)(void *, int32_t);
typedef int64_t (*fn_find)(void *, const char *, size_t, const char *, size_t,
                           uint8_t *, size_t);

int main(int argc, char **argv) {
    const char *types = NULL, *exts = NULL, *pattern = NULL, *path = NULL;
    int ignore_case = 0, hidden = 1, follow = 0, max_depth = -1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-t") && i + 1 < argc) types = argv[++i];
        else if (!strcmp(a, "-e") || !strcmp(a, "--extension")) {
            if (i + 1 < argc) exts = argv[++i];
        }
        else if (!strcmp(a, "-i") || !strcmp(a, "--ignore-case")) ignore_case = 1;
        else if (!strcmp(a, "--regex")) { /* fd 默认就是正则 ⇒ 这个 flag 是空操作 */ }
        else if (!strcmp(a, "--hidden")) hidden = 1;
        else if (!strcmp(a, "--no-hidden")) hidden = 0;
        else if (!strcmp(a, "-L")) follow = 1;
        else if (!strcmp(a, "--max-depth") && i + 1 < argc) max_depth = atoi(argv[++i]);
        else if (!pattern) pattern = a;
        else if (!path) path = a;
        else {
            fprintf(stderr, "用法: fd [-t f|d|l|x|e] [-e exts] [-i] [--hidden|--no-hidden] "
                            "[-L] [--max-depth n] pattern [path]\n");
            return 2;
        }
    }
    if (!pattern) { fprintf(stderr, "缺 pattern\n"); return 2; }

    /* 导出层就住在旁边（lib/）⇒ 按名 dlopen */
    void *lib = dlopen("libx_fd.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libx_fd.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "找不到导出层（libx_fd）—— 它要在 lib/ 里\n"); return 1; }

    fn_new p_new = (fn_new)dlsym(lib, "fd_new");
    fn_free p_free = (fn_free)dlsym(lib, "fd_free");
    fn_set_types p_types = (fn_set_types)dlsym(lib, "fd_set_types");
    fn_set_extensions p_exts = (fn_set_extensions)dlsym(lib, "fd_set_extensions");
    fn_set_flag p_ignore_case = (fn_set_flag)dlsym(lib, "fd_set_ignore_case");
    fn_set_flag p_hidden = (fn_set_flag)dlsym(lib, "fd_set_hidden");
    fn_set_flag p_follow = (fn_set_flag)dlsym(lib, "fd_set_follow_links");
    fn_set_max_depth p_max_depth = (fn_set_max_depth)dlsym(lib, "fd_set_max_depth");
    fn_find p_find = (fn_find)dlsym(lib, "fd_find");
    if (!p_new || !p_free || !p_find) { fprintf(stderr, "导出层缺符号\n"); return 1; }

    void *h = p_new();
    if (!h) return 1;
    if (types && p_types) p_types(h, types, strlen(types));
    if (exts && p_exts) p_exts(h, exts, strlen(exts));
    if (p_ignore_case) p_ignore_case(h, ignore_case);
    if (p_hidden) p_hidden(h, hidden);
    if (p_follow) p_follow(h, follow);
    if (p_max_depth) p_max_depth(h, max_depth);

    const char *pth = path ? path : ".";
    int64_t need = p_find(h, pattern, strlen(pattern), pth, strlen(pth), NULL, 0);
    if (need < 0) { p_free(h); fprintf(stderr, "查找失败（码 %d）\n", (int)need); return 1; }
    uint8_t *buf = (uint8_t *)malloc((size_t)need + 1);
    if (!buf) { p_free(h); return 1; }
    int64_t got = p_find(h, pattern, strlen(pattern), pth, strlen(pth), buf, (size_t)need);
    p_free(h);
    if (got < 0) { free(buf); fprintf(stderr, "查找失败（码 %d）\n", (int)got); return 1; }
    size_t start = 0;
    for (size_t i = 0; i < (size_t)got; i++) {
        if (buf[i] == 0) {
            fwrite(buf + start, 1, i - start, stdout);
            fputc('\n', stdout);
            start = i + 1;
        }
    }
    free(buf);
    return 0;
}
