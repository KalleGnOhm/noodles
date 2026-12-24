#include <winsock2.h>
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "../../../../windows/vst3/remote_protocol.h"
#include "remote_win.h"

static sn_screen_t *screen;
static sn_grid_t *grid;
static sn_arc_t *arc;
static sn_follow_t *follow;
static void (*on_control)(int kind, int n, int value);

static DWORD WINAPI listen_thread(LPVOID arg) {
    SOCKET s = (SOCKET)arg;
    for (;;) {
        sn_control_t c;
        int got = recv(s, (char *)&c, sizeof(c), 0);
        if (got == (int)sizeof(c) && c.kind >= SN_KEY && c.kind <= SN_XY_DEPTH && c.kind != SN_FOLLOWED) {
            if ((c.kind == SN_KEY || c.kind == SN_ENC || c.kind == SN_NUDGE) && (c.n < 1 || c.n > 3)) continue;
            on_control(c.kind, c.n, c.value);
        }
    }
    return 0;
}

void remote_init(void (*control)(int kind, int n, int value)) {
    on_control = control;
    CreateMutexA(NULL, FALSE, SN_RUNNING_NAME); // until this process ends
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(sn_screen_t), SN_SCREEN_NAME);
    if (map) screen = (sn_screen_t *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(sn_screen_t));

    HANDLE gmap = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(sn_grid_t), SN_GRID_NAME);
    if (gmap) grid = (sn_grid_t *)MapViewOfFile(gmap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(sn_grid_t));

    HANDLE amap = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(sn_arc_t), SN_ARC_NAME);
    if (amap) arc = (sn_arc_t *)MapViewOfFile(amap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(sn_arc_t));

    HANDLE fmap = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(sn_follow_t), SN_FOLLOW_NAME);
    if (fmap) follow = (sn_follow_t *)MapViewOfFile(fmap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(sn_follow_t));

    HANDLE hmap = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                     SN_HOME_CHARS * sizeof(wchar_t), SN_HOME_NAME);
    const wchar_t *home = _wgetenv(L"HOME");
    if (hmap && home) {
        wchar_t *to = (wchar_t *)MapViewOfFile(hmap, FILE_MAP_ALL_ACCESS, 0, 0, SN_HOME_CHARS * sizeof(wchar_t));
        if (to) wcsncpy(to, home, SN_HOME_CHARS - 1);
    }

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(SN_REMOTE_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s == INVALID_SOCKET || bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "remote: the plugin's knobs cannot reach norns (port %d in use)\n", SN_REMOTE_PORT);
        return;
    }
    CloseHandle(CreateThread(NULL, 0, listen_thread, (LPVOID)s, 0, NULL));
}

void remote_state(const void *state, int size, int style) {
    if (!screen || size > (int)sizeof(screen->state)) return;
    if (screen->style == style && !memcmp(screen->state, state, size)) return;
    screen->style = style;
    memcpy(screen->state, state, size);
    screen->frame++;
}

void remote_frame(const unsigned char *data, int stride) {
    if (!screen) return;
    for (int y = 0; y < 64; y++) memcpy(screen->pixels[y], data + y * stride, sizeof(screen->pixels[y]));
    screen->frame++;
}

void remote_grid(int cols, int rows, const unsigned char *level, int intensity) {
    if (!grid) return;
    grid->cols = cols;
    grid->rows = rows;
    grid->intensity = intensity;
    if (level) memcpy(grid->level, level, sizeof(grid->level));
    else memset(grid->level, 0, sizeof(grid->level));
    grid->frame++;
}

void remote_follow(int i, int value) {
    if (!follow || i < 0 || i >= SN_FOLLOWS) return;
    follow->value[i] = (uint16_t)value;
    follow->seq[i]++;
}

void remote_arc(const unsigned char *level, int intensity, const double *turns) {
    if (!arc) return;
    arc->plugged = level != NULL;
    arc->intensity = intensity;
    if (level) memcpy(arc->level, level, sizeof(arc->level));
    else memset(arc->level, 0, sizeof(arc->level));
    for (int n = 0; turns && n < 4; n++) arc->turn[n] = (float)turns[n];
    arc->frame++;
}
