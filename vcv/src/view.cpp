#include <math.h>
#include "view.h"

#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>

#include <cstring>

#include "drop_sample.h"
#include "knob_params.h"

static bool held(const char *name) {
    HANDLE h = OpenMutexA(SYNCHRONIZE, FALSE, name);
    if (h) CloseHandle(h);
    return h != NULL;
}

bool view_running() { return held(SN_RUNNING_NAME); }

static DWORD asked = 0; // when a module last started the program

bool view_starting() { return held(SN_LAUNCHER_NAME) || (asked && GetTickCount() - asked < 15000); }

void view_launch() {
    if (view_running() || view_starting()) return;
    char path[MAX_PATH];
    DWORD size = sizeof(path);
    if (RegGetValueA(HKEY_CURRENT_USER, SN_REG_KEY, SN_REG_VALUE, RRF_RT_REG_SZ, NULL, path, &size) != 0) return;
    asked = GetTickCount();
    ShellExecuteA(NULL, "open", path, NULL, NULL, SW_SHOWMINNOACTIVE);
}

// norns' dim grays show on its OLED but nearly vanish on a monitor: raise them, keeping black
// black and white white
static const struct Lift {
    uint8_t level[256];
    Lift() {
        for (int i = 0; i < 256; i++) level[i] = (uint8_t)(255 * pow(i / 255.0, 0.6) + 0.5);
    }
    uint8_t operator[](int i) const { return level[i]; }
} lift;

bool view_read(NornsView &v, uint32_t *frame) {
    if (!view_running()) return false;
    // opened for each look, so that nothing of a closed Noodles stays behind
    HANDLE map = OpenFileMappingA(FILE_MAP_READ, FALSE, SN_SCREEN_NAME);
    if (!map) return false;
    const sn_screen_t *s = (const sn_screen_t *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(sn_screen_t));
    if (s && s->frame != *frame) {
        static_assert(sizeof(skin_state_t) <= sizeof(s->state), "state too large");
        *frame = s->frame;
        memcpy(&v.state, s->state, sizeof(v.state));
        v.state.toast = NULL;
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 128; x++) {
                uint32_t p = s->pixels[y][x];
                v.rgba[y][x][0] = lift[(p >> 16) & 255];
                v.rgba[y][x][1] = lift[(p >> 8) & 255];
                v.rgba[y][x][2] = lift[p & 255];
                v.rgba[y][x][3] = 255;
            }
        }
    }
    if (s) UnmapViewOfFile(s);
    CloseHandle(map);
    return s != NULL;
}

void view_send(int kind, int n, int value) {
    static SOCKET sock = INVALID_SOCKET;
    if (sock == INVALID_SOCKET) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        sock = socket(AF_INET, SOCK_DGRAM, 0);
    }
    sn_control_t c = {(uint8_t)kind, (uint8_t)n, (int16_t)value};
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(SN_REMOTE_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(sock, (const char *)&c, sizeof(c), 0, (sockaddr *)&addr, sizeof(addr));
}

bool view_grid(sn_grid_t &g) {
    HANDLE map = view_running() ? OpenFileMappingA(FILE_MAP_READ, FALSE, SN_GRID_NAME) : NULL;
    if (!map) return false;
    const sn_grid_t *s = (const sn_grid_t *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(sn_grid_t));
    if (s) {
        memcpy(&g, s, sizeof(g));
        UnmapViewOfFile(s);
    }
    CloseHandle(map);
    return s != NULL && g.cols > 0;
}

bool view_arc(sn_arc_t &a) {
    HANDLE map = view_running() ? OpenFileMappingA(FILE_MAP_READ, FALSE, SN_ARC_NAME) : NULL;
    if (!map) return false;
    const sn_arc_t *s = (const sn_arc_t *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(sn_arc_t));
    if (s) {
        memcpy(&a, s, sizeof(a));
        UnmapViewOfFile(s);
    }
    CloseHandle(map);
    return s != NULL && a.plugged;
}

bool view_follow(sn_follow_t &f) {
    HANDLE map = view_running() ? OpenFileMappingA(FILE_MAP_READ, FALSE, SN_FOLLOW_NAME) : NULL;
    if (!map) return false;
    const void *p = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(sn_follow_t));
    if (p) {
        memcpy(&f, p, sizeof(f));
        UnmapViewOfFile(p);
    }
    CloseHandle(map);
    return p != NULL;
}

std::string view_drop(const std::string &path) {
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, NULL, 0);
    std::wstring from(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &from[0], n);
    char note[160];
    if (sn_take_drop(sn_home(), from, note, sizeof(note))) view_send(SN_DROPPED, 0, 0);
    return note;
}

bool view_params(int channel, std::vector<ViewParam> &list, std::string names[16]) {
    const std::wstring home = sn_home();
    if (home.empty() || !view_running()) return false;
    const uint64_t before = sn_params::written(home);
    view_send(SN_PARAMS, channel, 0);
    for (int i = 0; i < 50 && sn_params::written(home) == before; i++) Sleep(10);
    Sleep(10); // all of it
    sn_params p;
    p.read(home);
    list.clear();
    for (const sn_param &q : p.list) list.push_back({q.index, q.knob, q.group, q.name});
    for (int k = 0; k < 16; k++) names[k] = p.knob[k];
    return true;
}

bool view_param_names(uint64_t *seen, std::string names[16]) {
    const std::wstring home = sn_home();
    const uint64_t at = sn_params::written(home);
    if (at == *seen) return false;
    sn_params p;
    if (at && !p.read(home)) return false; // being written: next time
    *seen = at;
    for (int k = 0; k < 16; k++) names[k] = p.knob[k];
    return true;
}

bool view_xy(uint64_t *seen, std::string names[6], int index[6], int amount[6]) {
    const std::wstring home = sn_home();
    const uint64_t at = sn_params::written(home);
    if (at == *seen) return false;
    sn_params p;
    if (at && !p.read(home)) return false; // being written: next time
    *seen = at;
    for (int i = 0; i < 6; i++) names[i] = p.xy[i], index[i] = p.xy_index[i], amount[i] = p.xy_amount[i];
    return true;
}

void view_assign(int knob, int param) { view_send(SN_MAP, knob, param); }
