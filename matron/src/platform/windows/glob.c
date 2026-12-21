/*
 * glob() for Windows: *, ?, {a,b}, ~ and GLOB_MARK, which is what _norns.system_glob
 * (lua's util.scandir) needs. results are sorted, paths use forward slashes.
 */
#include <dirent.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int match(const char *p, const char *s) {
    if (*p == '\0') return *s == '\0';
    if (*p == '*') return match(p + 1, s) || (*s != '\0' && match(p, s + 1));
    if (*s == '\0') return 0;
    return (*p == '?' || *p == *s) && match(p + 1, s + 1);
}

static void add(glob_t *g, const char *path, int flags) {
    struct stat st;
    if (stat(path, &st) != 0) return;
    size_t n = strlen(path);
    char *out = malloc(n + 2);
    memcpy(out, path, n + 1);
    if ((flags & GLOB_MARK) && S_ISDIR(st.st_mode) && n > 0 && path[n - 1] != '/') strcpy(out + n, "/");
    g->gl_pathv = realloc(g->gl_pathv, (g->gl_pathc + 1) * sizeof(char *));
    g->gl_pathv[g->gl_pathc++] = out;
}

// done: the part of the path already resolved; rest: pattern still to match
static void walk(glob_t *g, const char *done, const char *rest, int flags) {
    char part[1024], next[2048];
    const char *slash = strchr(rest, '/');
    size_t len = slash ? (size_t)(slash - rest) : strlen(rest);
    if (len >= sizeof(part)) return;
    memcpy(part, rest, len);
    part[len] = '\0';
    const char *tail = slash ? slash + 1 : NULL;

    if (strpbrk(part, "*?") == NULL) {
        snprintf(next, sizeof(next), "%s%s%s", done, part, slash ? "/" : "");
        if (tail && *tail) walk(g, next, tail, flags);
        else add(g, next, flags);
        return;
    }
    DIR *d = opendir(*done ? done : ".");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' && part[0] != '.') continue;
        if (!match(part, e->d_name)) continue;
        snprintf(next, sizeof(next), "%s%s%s", done, e->d_name, slash ? "/" : "");
        if (tail && *tail) walk(g, next, tail, flags);
        else add(g, next, flags);
    }
    closedir(d);
}

static void expand(glob_t *g, const char *pattern, int flags) {
    const char *open = (flags & GLOB_BRACE) ? strchr(pattern, '{') : NULL;
    const char *close = open ? strchr(open, '}') : NULL;
    if (!close) {
        walk(g, "", pattern, flags);
        return;
    }
    const char *a = open + 1;
    while (a <= close) {
        const char *b = a;
        while (b < close && *b != ',') b++;
        char buf[2048];
        snprintf(buf, sizeof(buf), "%.*s%.*s%s", (int)(open - pattern), pattern, (int)(b - a), a, close + 1);
        expand(g, buf, flags);
        a = b + 1;
    }
}

static int compare(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int glob(const char *pattern, int flags, int (*errfunc)(const char *, int), glob_t *g) {
    (void)errfunc;
    g->gl_pathc = 0;
    g->gl_pathv = NULL;
    char full[2048];
    const char *home = getenv("HOME");
    if ((flags & GLOB_TILDE) && pattern[0] == '~' && home) {
        snprintf(full, sizeof(full), "%s%s", home, pattern + 1);
        pattern = full;
    }
    expand(g, pattern, flags);
    if (g->gl_pathc == 0) return GLOB_NOMATCH;
    qsort(g->gl_pathv, g->gl_pathc, sizeof(char *), compare);
    return 0;
}

void globfree(glob_t *g) {
    for (size_t i = 0; i < g->gl_pathc; i++) free(g->gl_pathv[i]);
    free(g->gl_pathv);
    g->gl_pathv = NULL;
    g->gl_pathc = 0;
}
