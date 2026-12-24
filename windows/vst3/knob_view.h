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
#include "knob_menu.h"
#include "popout.h"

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
        for (Popout &p : popout_) {
            p.panels.send = [this](int kind, int n, int value) { remote_.tell(kind, n, value); };
            p.ask = [this](sn_params &out) { return remote_.askParams(out); };
            p.assign = [this](int slot, int param) { remote_.assignXY(slot, param); };
            p.closed = [this] { lights(); };
        }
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
            for (Popout &p : popout_) p.close();
            lights();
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

    int knobAt(float x, float y) const { return remote_.open ? knob_strip::knobAt(x, y) : -1; }

    // right click on a knob: which of the script's parameters it turns
    void knobMenu(int k) {
        letGo();
        sn_params p;
        const bool running = remote_.askParams(p);
        const int picked = sn_knob_menu(window_, k, p, running);
        if (picked >= 0) remote_.assign(k, picked);
    }

    // the knobs go where a mod's controller turned them
    void followMod() {
        HANDLE map = OpenFileMappingA(FILE_MAP_READ, FALSE, SN_FOLLOW_NAME);
        if (!map) return;
        if (const void *p = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(sn_follow_t))) {
            follower_.each(*(const sn_follow_t *)p, [&](int k, int v) {
                if (k >= kKnobs || k == dragging_) return;
                controller_->beginEdit(first_ + k);
                set(first_ + k, v / 16383.0);
                controller_->endEdit(first_ + k);
            });
            UnmapViewOfFile(p);
        }
        CloseHandle(map);
    }

    // the buttons follow the windows
    void lights() {
        for (int i = 0; i < 3; i++) remote_.popped[i + 1] = popout_[i].isOpen();
        remote_.redrawAll();
        if (window_) InvalidateRect(window_, NULL, FALSE);
    }

    // a button: its window comes or goes. each on its own, so all three can be open
    void popOut(int which) {
        Popout &p = popout_[which - 1];
        if (p.isOpen()) p.close();
        else p.open(window_, which, scale_);
        lights();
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
            followMod();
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
                if (remote_.wanted != Panels::NONE) {
                    const int which = remote_.wanted;
                    remote_.wanted = Panels::NONE;
                    popOut(which);
                    return 0;
                }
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
    sn_follower follower_;
    Popout popout_[3]; // grid, arc, X/Y
};
