/* force-included into every matron/crone translation unit on Windows (MinGW). */
#pragma once

// winsock before anything that pulls in windows.h, and without its macros that collide
// with names in matron (a struct member called "interface")
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#undef interface

#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#ifndef PTHREAD_STACK_MIN
#define PTHREAD_STACK_MIN 65536
#endif

/* the SysV queue links events.cc uses; MinGW's search.h lacks them */
struct norns_qlink {
    struct norns_qlink *next, *prev;
};
static inline void insque(void *elem, void *after) {
    struct norns_qlink *e = (struct norns_qlink *)elem, *a = (struct norns_qlink *)after;
    if (!a) {
        e->next = e->prev = NULL;
        return;
    }
    e->next = a->next;
    e->prev = a;
    if (a->next) a->next->prev = e;
    a->next = e;
}
static inline void remque(void *elem) {
    struct norns_qlink *e = (struct norns_qlink *)elem;
    if (e->next) e->next->prev = e->prev;
    if (e->prev) e->prev->next = e->next;
}

/* matron includes the lua headers from C++ without extern "C"; MSYS2's lua is built as C */
#ifdef __cplusplus
extern "C" {
#endif
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#ifdef __cplusplus
}
#endif
