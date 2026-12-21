#pragma once
#include <stddef.h>

#define GLOB_MARK 1
#define GLOB_TILDE 2
#define GLOB_BRACE 4
#define GLOB_NOMATCH 3

typedef struct {
    size_t gl_pathc;
    char **gl_pathv;
} glob_t;

#ifdef __cplusplus
extern "C" {
#endif
int glob(const char *pattern, int flags, int (*errfunc)(const char *, int), glob_t *g);
void globfree(glob_t *g);
#ifdef __cplusplus
}
#endif
