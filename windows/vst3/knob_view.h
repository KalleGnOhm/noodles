/*
 * The plugin's window: the 16 knobs and the safety buffer, drawn with GDI+ in the look of the
 * norns window. Drag a knob up or down (Shift: finer) or use the wheel over it; click the
 * buffer to change it (right-click: back). What is turned goes to the host, which hands it to
 * process(), where the CC is sent.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <ole2.h>

#include <functional>

#include "public.sdk/source/common/pluginview.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"

#include "bridge_protocol.h"
#include "remote_view.h"

// takes files dragged onto the plugin's window
class FileDrop : public IDropTarget {
  public:
    explicit FileDrop(std::function<void(const wchar_t *)> take) : take_(std::move(take)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (iid == IID_IUnknown || iid == IID_IDropTarget) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = InterlockedDecrement(&refs_);
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL, DWORD *effect) override {
        FORMATETC files = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        files_ = data->QueryGetData(&files) == S_OK;
        *effect = files_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD *effect) override {
        *effect = files_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL, DWORD *effect) override {
        FORMATETC files = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM got = {};
        *effect = DROPEFFECT_NONE;
        if (data->GetData(&files, &got) != S_OK) return S_OK;
        const HDROP list = (HDROP)got.hGlobal;
        const UINT n = DragQueryFileW(list, 0xffffffff, NULL, 0);
        for (UINT i = 0; i < n; i++) {
            wchar_t path[1024];
            if (DragQueryFileW(list, i, path, 1024)) take_(path);
        }
        ReleaseStgMedium(&got);
        *effect = DROPEFFECT_COPY;
        return S_OK;
    }

  private:
    std::function<void(const wchar_t *)> take_;
    LONG refs_ = 1;
    bool files_ = false;
};

class KnobView : public Steinberg::CPluginView, public Steinberg::IPlugViewContentScaleSupport {
  public:
    KnobView(Steinberg::Vst::EditController *controller, Steinberg::Vst::ParamID buffer,
             Steinberg::Vst::ParamID first)
        : controller_(controller), buffer_(buffer), first_(first) {
        controller_->addRef();
        UINT dpi = GetDpiForSystem();
        resize(dpi ? dpi / 96.f : 1.f);
    }
    ~KnobView() override {
        close();
        controller_->release();
    }

    Steinberg::tresult PLUGIN_API isPlatformTypeSupported(Steinberg::FIDString type) override {
        return strcmp(type, Steinberg::kPlatformTypeHWND) == 0 ? Steinberg::kResultTrue : Steinberg::kResultFalse;
    }

    void attachedToParent() override {
        WNDCLASSA wc = {};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = &KnobView::proc;
        wc.hInstance = module();
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = kClass;
        RegisterClassA(&wc);
        window_ = CreateWindowExA(0, kClass, "", WS_CHILD | WS_VISIBLE, 0, 0, rect.getWidth(), rect.getHeight(),
                                  (HWND)systemWindow, NULL, wc.hInstance, this);
        if (window_) {
            SetTimer(window_, 1, 16, NULL); // follows automation and the norns screen
            RemoteView::launch();
            ole_ = SUCCEEDED(OleInitialize(NULL));
            drop_ = new FileDrop([this](const wchar_t *path) {
                remote_.drop(path);
                InvalidateRect(window_, NULL, FALSE);
            });
            RegisterDragDrop(window_, drop_);
        }
    }

    void removedFromParent() override { close(); }

    Steinberg::tresult PLUGIN_API setContentScaleFactor(ScaleFactor factor) override {
        if (factor <= 0) {
            return Steinberg::kResultFalse;
        }
        resize(factor);
        if (window_) {
            SetWindowPos(window_, NULL, 0, 0, rect.getWidth(), rect.getHeight(), SWP_NOMOVE | SWP_NOZORDER);
            InvalidateRect(window_, NULL, FALSE);
        }
        if (plugFrame) {
            plugFrame->resizeView(this, &rect);
        }
        return Steinberg::kResultTrue;
    }

    OBJ_METHODS(KnobView, Steinberg::CPluginView)
    DEFINE_INTERFACES
    DEF_INTERFACE(Steinberg::IPlugViewContentScaleSupport)
    END_DEFINE_INTERFACES(Steinberg::CPluginView)
    REFCOUNT_METHODS(Steinberg::CPluginView)

  private:
    static constexpr const char *kClass = "VerdandiKnobView";
    static constexpr int kKnobs = RemoteView::kKnobs, kRadius = RemoteView::kRadius;
    // the picture is laid out at the norns window's size and shown at this much of it
    static constexpr float kShown = 0.78f;

    static HINSTANCE module() {
        HMODULE m = NULL;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&KnobView::proc, &m);
        return m;
    }

    void resize(float scale) {
        scale_ = scale;
        rect = Steinberg::ViewRect(0, 0, (Steinberg::int32)(RemoteView::kWidth * kShown * scale),
                                   (Steinberg::int32)(remote_.height() * kShown * scale));
        remote_.scale(kShown * scale);
    }

    void close() {
        if (window_) {
            letGo();
            remote_.release();
            remote_.releaseKeys();
            RevokeDragDrop(window_);
            if (drop_) drop_->Release();
            drop_ = NULL;
            if (ole_) OleUninitialize();
            ole_ = false;
            DestroyWindow(window_);
            window_ = NULL;
            UnregisterClassA(kClass, module()); // fails while another view is open, as it should
        }
    }

    // show or hide the knobs: the host is asked for the other height
    void toggle() {
        remote_.open = !remote_.open;
        Steinberg::ViewRect was = rect;
        resize(scale_);
        if (plugFrame && plugFrame->resizeView(this, &rect) != Steinberg::kResultTrue) {
            remote_.open = !remote_.open; // the host keeps its size
            rect = was;
            return;
        }
        SetWindowPos(window_, NULL, 0, 0, rect.getWidth(), rect.getHeight(), SWP_NOMOVE | SWP_NOZORDER);
        InvalidateRect(window_, NULL, FALSE);
    }

    int knobAt(float x, float y) const {
        if (!remote_.open) return -1;
        for (int k = 0; k < kKnobs; k++) {
            float dx = x - RemoteView::knobX(k), dy = y - RemoteView::knobY(k);
            if (dx * dx + dy * dy <= (kRadius + 6.f) * (kRadius + 6.f)) {
                return k;
            }
        }
        return -1;
    }

    static std::wstring wide(const std::string &s) {
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
        std::wstring w(n > 0 ? n - 1 : 0, L'\0');
        if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
        for (size_t at = 0; (at = w.find(L'&', at)) != std::wstring::npos; at += 2) w.insert(at, 1, L'&');
        return w;
    }

    // right click on a knob: which of the script's parameters it turns, in its groups
    void knobMenu(int k) {
        const UINT kNone = 100000;
        letGo();
        sn_params p;
        const bool running = remote_.askParams(p);
        HMENU menu = CreatePopupMenu(), group = NULL;
        std::string in;
        wchar_t title[32];
        swprintf(title, 32, L"Knob %d  (CC %d)", k + 1, k + 1);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, title);
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        for (size_t i = 0; i < p.list.size(); i++) {
            const sn_param &q = p.list[i];
            if (q.group != in) {
                in = q.group;
                group = in.empty() ? NULL : CreatePopupMenu();
                if (group) AppendMenuW(menu, MF_POPUP, (UINT_PTR)group, wide(in).c_str());
            }
            std::wstring text = wide(q.name);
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
        const UINT picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0,
                                           window_, NULL);
        DestroyMenu(menu); // the groups with it
        if (picked == kNone) remote_.assign(k, 0);
        else if (picked && picked <= p.list.size()) remote_.assign(k, p.list[picked - 1].index);
    }

    double value(int k) const { return controller_->getParamNormalized(first_ + k); }

    void set(Steinberg::Vst::ParamID id, double v) {
        controller_->setParamNormalized(id, v);
        controller_->performEdit(id, v);
        InvalidateRect(window_, NULL, FALSE);
    }

    // a knob moves in the 16384 steps of a high resolution CC
    void turn(int k, double v) {
        v = std::floor((v < 0 ? 0 : v > 1 ? 1 : v) * 16383 + 0.5) / 16383;
        if (v != value(k)) {
            set(first_ + k, v);
        }
    }

    void letGo() {
        if (dragging_ >= 0) {
            int k = dragging_;
            dragging_ = -1;
            controller_->endEdit(first_ + k);
            ReleaseCapture();
        }
    }

    void stepBuffer(int by) {
        int i = (int)lrint(controller_->getParamNormalized(buffer_) * (NB_N_MARGINS - 1));
        i = (i + by + NB_N_MARGINS) % NB_N_MARGINS;
        controller_->beginEdit(buffer_);
        set(buffer_, (double)i / (NB_N_MARGINS - 1));
        controller_->endEdit(buffer_);
    }

    double sum() const {
        double s = controller_->getParamNormalized(buffer_) * 1000;
        for (int k = 0; k < kKnobs; k++) {
            s = s * 1.01 + value(k);
        }
        return s;
    }

    void paint(HDC dc) {
        const int w = rect.getWidth(), h = rect.getHeight();
        cairo_surface_t *back = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
        cairo_t *cr = cairo_create(back);
        const unsigned margins[NB_N_MARGINS] = NB_MARGINS;
        int i = (int)lrint(controller_->getParamNormalized(buffer_) * (NB_N_MARGINS - 1));
        double knobs[kKnobs];
        for (int k = 0; k < kKnobs; k++) knobs[k] = value(k);
        remote_.paint(cr, knobs, margins[i < 0 ? 0 : i >= NB_N_MARGINS ? NB_N_MARGINS - 1 : i]);
        cairo_destroy(cr);
        cairo_surface_flush(back);
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h; // top down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        StretchDIBits(dc, 0, 0, w, h, 0, 0, w, h, cairo_image_surface_get_data(back), &info, DIB_RGB_COLORS, SRCCOPY);
        cairo_surface_destroy(back);
        drawn_ = sum();
    }

    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        const float px = (float)GET_X_LPARAM(lp), py = (float)GET_Y_LPARAM(lp), k_ = kShown * scale_;
        const float x = px / k_, y = py / k_;
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            paint(BeginPaint(window_, &ps));
            EndPaint(window_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS; // arrows, Enter and Esc too
        case WM_KEYDOWN:
        case WM_KEYUP:
            // Ctrl and Alt shortcuts stay the host's
            if (!(GetKeyState(VK_CONTROL) & 0x8000) &&
                remote_.key((int)wp, msg == WM_KEYDOWN, (lp >> 30) & 1, GetKeyState(VK_SHIFT) & 0x8000)) {
                return 0;
            }
            break;
        case WM_KILLFOCUS:
            remote_.releaseKeys();
            break;
        case WM_TIMER:
            if (sum() != drawn_ || remote_.changed()) {
                InvalidateRect(window_, NULL, FALSE);
            }
            return 0;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN: {
            SetFocus(window_); // for the computer keys
            if (remote_.onArrow(px, py)) {
                toggle();
                return 0;
            }
            if (remote_.down(px, py, msg == WM_LBUTTONDBLCLK)) {
                SetCapture(window_);
                InvalidateRect(window_, NULL, FALSE);
                return 0;
            }
            int k = knobAt(x, y);
            if (k >= 0) {
                letGo();
                dragging_ = k;
                lastY_ = y;
                at_ = value(k);
                SetCapture(window_);
                controller_->beginEdit(first_ + k);
            } else if (remote_.onBuffer(px, py)) {
                stepBuffer(1);
            }
            return 0;
        }
        case WM_RBUTTONDOWN:
            if (knobAt(x, y) >= 0) {
                knobMenu(knobAt(x, y));
                return 0;
            }
            if (remote_.onBuffer(px, py)) {
                stepBuffer(-1);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (remote_.holding()) {
                remote_.move(px, py);
                InvalidateRect(window_, NULL, FALSE);
            }
            if (dragging_ >= 0) {
                at_ += (lastY_ - y) / ((wp & MK_SHIFT) ? 1600.0 : 160.0);
                at_ = at_ < 0 ? 0 : at_ > 1 ? 1 : at_;
                lastY_ = y;
                turn(dragging_, at_);
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            remote_.release();
            if (msg == WM_LBUTTONUP && GetCapture() == window_) ReleaseCapture();
            InvalidateRect(window_, NULL, FALSE);
            letGo();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(window_, &p);
            if (remote_.wheel((float)p.x, (float)p.y, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1)) {
                InvalidateRect(window_, NULL, FALSE);
                return 0;
            }
            int k = knobAt(p.x / (kShown * scale_), p.y / (kShown * scale_));
            if (k < 0) {
                break;
            }
            int notches = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1;
            controller_->beginEdit(first_ + k);
            turn(k, value(k) + notches * ((GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) ? 0.125 : 4) / 127.0);
            controller_->endEdit(first_ + k);
            return 0;
        }
        }
        return DefWindowProcA(window_, msg, wp, lp);
    }

    static LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrA(window, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTA *)lp)->lpCreateParams);
        }
        auto *self = (KnobView *)GetWindowLongPtrA(window, GWLP_USERDATA);
        if (self && !self->window_) {
            self->window_ = window;
        }
        return self ? self->message(msg, wp, lp) : DefWindowProcA(window, msg, wp, lp);
    }

    Steinberg::Vst::EditController *controller_;
    const Steinberg::Vst::ParamID buffer_, first_;
    HWND window_ = NULL;
    FileDrop *drop_ = NULL;
    bool ole_ = false;
    float scale_ = 1.f, lastY_ = 0;
    double at_ = 0, drawn_ = -1;
    int dragging_ = -1;
    RemoteView remote_;
};
