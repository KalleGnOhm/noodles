// the plugin's grid, arc and X/Y pad as windows of their own, as Noodles has them. they are
// owned by the DAW's window, so they stay over it, and go when the plugin's window does
#pragma once

#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>

#include <cairo.h>

#include <cwchar>
#include <functional>

#include "knob_menu.h"
#include "panels.h"

class Popout {
  public:
    Panels panels;
    std::function<void(int slot, int param)> assign; // an X/Y slot was given a parameter
    std::function<bool(sn_params &)> ask;            // the parameter list, fresh from norns
    std::function<void()> closed;                    // the user closed the window

    bool isOpen() const { return window_ != NULL; }

    // where: 0 left of the plugin's window, 1 below it, 2 right of it
    void open(HWND view, int which, float scale) {
        if (window_) return;
        HWND owner = GetAncestor(view, GA_ROOT);
        static const wchar_t *const title[] = {L"", L"Noodles grid", L"Noodles arc", L"Noodles XY"};
        int uw = 420, uh = 560;
        if (which == Panels::GRID) vgrid_skin_units(16, 8, &uw, &uh);
        if (which == Panels::ARC) varc_skin_units(VARC_RINGS, &uw, &uh);

        WNDCLASSW wc = {};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = &Popout::proc;
        wc.hInstance = module();
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = kClass;
        RegisterClassW(&wc); // once; later calls change nothing

        RECT r = {0, 0, (LONG)(uw * scale), (LONG)(uh * scale)}, at = {};
        const DWORD style = WS_OVERLAPPEDWINDOW;
        AdjustWindowRectEx(&r, style, FALSE, 0);
        int w = r.right - r.left, h = r.bottom - r.top;
        GetWindowRect(view, &at);
        int x = which == Panels::XY ? at.left - w : which == Panels::GRID ? at.right : (at.left + at.right - w) / 2;
        int y = which == Panels::ARC ? at.bottom : at.top;
        MONITORINFO m = {sizeof(m)};
        if (GetMonitorInfoW(MonitorFromWindow(view, MONITOR_DEFAULTTONEAREST), &m)) {
            const RECT &a = m.rcWork;
            if (x + w > a.right) x = a.right - w;
            if (x < a.left) x = a.left;
            if (y + h > a.bottom) y = a.bottom - h;
            if (y < a.top) y = a.top;
        }
        paramsAt_ = ~0ull;
        panels.show(which);
        window_ = CreateWindowExW(0, kClass, title[which], style, x, y, w, h, owner, NULL, wc.hInstance, this);
        if (!window_) return;
        SetTimer(window_, 1, 16, NULL);
        ShowWindow(window_, SW_SHOWNOACTIVATE);
    }

    void close() {
        if (!window_) return;
        panels.release();
        HWND w = window_;
        window_ = NULL;
        DestroyWindow(w);
        UnregisterClassW(kClass, module()); // fails while another of them is open, as it should
    }

    ~Popout() { close(); }

  private:
    static constexpr const wchar_t *kClass = L"NoodlesPopout";

    static HINSTANCE module() {
        HMODULE m = NULL;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&Popout::proc, &m);
        return m;
    }

    // the slots' names follow norns
    void followNames() {
        if (panels.which != Panels::XY || GetTickCount() - looked_ < 300) return;
        looked_ = GetTickCount();
        const std::wstring home = sn_home();
        const uint64_t at = sn_params::written(home);
        if (at == paramsAt_) return;
        sn_params now;
        if (at && !now.read(home)) return; // being written: next time
        paramsAt_ = at;
        panels.names(now);
    }

    void slotMenu(int slot) {
        sn_params p;
        const bool running = ask && ask(p);
        // the knob menu, with this slot in the place of knob 1
        p.knob[0] = p.xy[slot];
        for (sn_param &q : p.list) q.knob = q.index == p.xy_index[slot] ? 1 : 0;
        wchar_t head[32];
        swprintf(head, 32, L"%c, slot %d", slot < 3 ? L'X' : L'Y', slot % 3 + 1);
        const int picked = sn_knob_menu(window_, 0, p, running, head);
        if (picked >= 0 && assign) assign(slot, picked);
    }

    void redraw() { InvalidateRect(window_, NULL, FALSE); }

    void paint(HDC dc) {
        RECT r;
        GetClientRect(window_, &r);
        if (r.right <= 0 || r.bottom <= 0) return;
        cairo_surface_t *back = cairo_image_surface_create(CAIRO_FORMAT_RGB24, r.right, r.bottom);
        cairo_t *cr = cairo_create(back);
        panels.paint(cr, r.right, r.bottom);
        cairo_destroy(cr);
        cairo_surface_flush(back);
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = r.right;
        info.bmiHeader.biHeight = -r.bottom; // top down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        StretchDIBits(dc, 0, 0, r.right, r.bottom, 0, 0, r.right, r.bottom, cairo_image_surface_get_data(back), &info,
                      DIB_RGB_COLORS, SRCCOPY);
        cairo_surface_destroy(back);
    }

    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        const float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            paint(BeginPaint(window_, &ps));
            EndPaint(window_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            redraw();
            return 0;
        case WM_TIMER:
            followNames();
            if (panels.changed()) redraw();
            return 0;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONDOWN: {
            const bool right = msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK;
            int menu = -1;
            panels.down(x, y, right, msg == WM_LBUTTONDBLCLK, &menu);
            redraw();
            if (menu >= 0) slotMenu(menu);
            else if (panels.holding()) SetCapture(window_);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (panels.holding()) {
                panels.move(x, y, wp & MK_SHIFT);
                redraw();
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_CAPTURECHANGED:
            panels.up();
            if (msg != WM_CAPTURECHANGED && GetCapture() == window_) ReleaseCapture();
            redraw();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(window_, &p);
            if (panels.wheel((float)p.x, (float)p.y, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1)) redraw();
            return 0;
        }
        case WM_CLOSE:
            close();
            if (closed) closed();
            return 0;
        }
        return DefWindowProcW(window_, msg, wp, lp);
    }

    static LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
        }
        auto *self = (Popout *)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (self && msg == WM_NCCREATE) self->window_ = window;
        // a window on its way out has been let go of already
        return self && self->window_ == window ? self->message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
    }

    HWND window_ = NULL;
    uint64_t paramsAt_ = ~0ull;
    DWORD looked_ = 0;
};
