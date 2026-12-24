// the menu of one knob: which of the loaded script's parameters it turns, in its groups
#pragma once

#include <windows.h>

#include <cwchar>
#include <string>

#include "knob_params.h"

static inline std::wstring sn_menu_text(const std::string &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    for (size_t at = 0; (at = w.find(L'&', at)) != std::wstring::npos; at += 2) w.insert(at, 1, L'&');
    return w;
}

// at the mouse. the parameter picked, 0 to take the knob's away, -1 for no change
static inline int sn_knob_menu(HWND window, int k, const sn_params &p, bool running, const wchar_t *head = NULL) {
    const UINT kNone = 100000;
    HMENU menu = CreatePopupMenu(), group = NULL;
    std::string in;
    wchar_t title[32];
    swprintf(title, 32, L"Knob %d  (CC %d)", k + 1, k + 1);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, head ? head : title);
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    for (size_t i = 0; i < p.list.size(); i++) {
        const sn_param &q = p.list[i];
        if (q.group != in) {
            in = q.group;
            group = in.empty() ? NULL : CreatePopupMenu();
            if (group) AppendMenuW(menu, MF_POPUP, (UINT_PTR)group, sn_menu_text(in).c_str());
        }
        std::wstring text = sn_menu_text(q.name);
        if (q.knob && q.knob != k + 1) text += L"\tknob " + std::to_wstring(q.knob);
        AppendMenuW(group ? group : menu, MF_STRING | (q.knob == k + 1 ? MF_CHECKED : 0), i + 1, text.c_str());
    }
    if (p.list.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    running ? L"No script with parameters is loaded" : L"Noodles is not running");
    }
    if (!p.knob[k].empty()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, kNone, L"Remove");
    }
    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(window);
    const UINT picked =
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0, window, NULL);
    DestroyMenu(menu); // the groups with it
    if (picked == kNone) return 0;
    if (picked && picked <= p.list.size()) return p.list[picked - 1].index;
    return -1;
}
