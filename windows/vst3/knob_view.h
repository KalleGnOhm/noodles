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
#include <objidl.h>
#include <windows.h>
#include <windowsx.h>

namespace Gdiplus {
using std::max;
using std::min;
} // namespace Gdiplus
#include <gdiplus.h>

#include "public.sdk/source/common/pluginview.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"

#include "bridge_protocol.h"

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
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&gdiplus_, &input, NULL);
        WNDCLASSA wc = {};
        wc.lpfnWndProc = &KnobView::proc;
        wc.hInstance = module();
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = kClass;
        RegisterClassA(&wc);
        window_ = CreateWindowExA(0, kClass, "", WS_CHILD | WS_VISIBLE, 0, 0, rect.getWidth(), rect.getHeight(),
                                  (HWND)systemWindow, NULL, wc.hInstance, this);
        if (window_) {
            SetTimer(window_, 1, 40, NULL); // follows automation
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
    static constexpr int kKnobs = 16, kWidth = 680, kHeight = 232, kRadius = 24;

    static HINSTANCE module() {
        HMODULE m = NULL;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&KnobView::proc, &m);
        return m;
    }

    void resize(float scale) {
        scale_ = scale;
        rect = Steinberg::ViewRect(0, 0, (Steinberg::int32)(kWidth * scale), (Steinberg::int32)(kHeight * scale));
    }

    void close() {
        if (window_) {
            letGo();
            DestroyWindow(window_);
            window_ = NULL;
            UnregisterClassA(kClass, module()); // fails while another view is open, as it should
            Gdiplus::GdiplusShutdown(gdiplus_);
        }
    }

    // unscaled coordinates of knob k's centre
    static float knobX(int k) { return 46.f + (k % 8) * 84.f; }
    static float knobY(int k) { return 86.f + (k / 8) * 96.f; }

    int knobAt(float x, float y) const {
        for (int k = 0; k < kKnobs; k++) {
            float dx = x - knobX(k), dy = y - knobY(k);
            if (dx * dx + dy * dy <= (kRadius + 6.f) * (kRadius + 6.f)) {
                return k;
            }
        }
        return -1;
    }

    double value(int k) const { return controller_->getParamNormalized(first_ + k); }

    void set(Steinberg::Vst::ParamID id, double v) {
        controller_->setParamNormalized(id, v);
        controller_->performEdit(id, v);
        InvalidateRect(window_, NULL, FALSE);
    }

    // a knob moves in the 128 steps of a CC
    void turn(int k, double v) {
        v = std::floor((v < 0 ? 0 : v > 1 ? 1 : v) * 127 + 0.5) / 127;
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

    bool onBuffer(float x, float y) const { return x >= kWidth - 210 && y <= 34; }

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
        using namespace Gdiplus;
        Bitmap back(rect.getWidth(), rect.getHeight(), PixelFormat32bppPARGB);
        Graphics g(&back);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform(scale_, scale_);

        LinearGradientBrush metal(PointF(0, 0), PointF(0, (REAL)kHeight), Color(255, 214, 217, 220),
                                  Color(255, 188, 192, 196));
        g.FillRectangle(&metal, 0, 0, kWidth, kHeight);

        FontFamily family(L"Segoe UI");
        Font title(&family, 15, FontStyleBold, UnitPixel), small(&family, 12, FontStyleRegular, UnitPixel);
        SolidBrush ink(Color(255, 40, 42, 45)), screen(Color(255, 12, 12, 12)), white(Color(255, 235, 235, 235));
        StringFormat centre;
        centre.SetAlignment(StringAlignmentCenter);
        centre.SetLineAlignment(StringAlignmentCenter);

        g.DrawString(L"SOFTNORNS", -1, &title, PointF(16, 8), &ink);

        const unsigned margins[NB_N_MARGINS] = NB_MARGINS;
        int i = (int)lrint(controller_->getParamNormalized(buffer_) * (NB_N_MARGINS - 1));
        wchar_t text[64];
        swprintf(text, 64, L"SAFETY BUFFER  %u", margins[i < 0 ? 0 : i >= NB_N_MARGINS ? NB_N_MARGINS - 1 : i]);
        RectF box((REAL)kWidth - 196, 6, 180, 22);
        g.FillRectangle(&screen, box);
        g.DrawString(text, -1, &small, box, &centre, &white);

        for (int k = 0; k < kKnobs; k++) {
            float x = knobX(k), y = knobY(k), r = (float)kRadius;
            double v = value(k);

            swprintf(text, 64, L"CC %d", k + 1);
            g.DrawString(text, -1, &small, RectF(x - 40, y - r - 22, 80, 16), &centre, &ink);

            // the scale around the knob, lit up to the value: 270 degrees from bottom left
            Pen track(Color(255, 150, 154, 158), 3), lit(Color(255, 40, 42, 45), 3);
            RectF ring(x - r - 4, y - r - 4, 2 * r + 8, 2 * r + 8);
            g.DrawArc(&track, ring, 135, 270);
            if (v > 0) {
                g.DrawArc(&lit, ring, 135, (REAL)(270 * v));
            }

            LinearGradientBrush cap(PointF(x, y - r), PointF(x, y + r), Color(255, 70, 72, 76),
                                    Color(255, 14, 15, 17));
            g.FillEllipse(&cap, x - r + 2, y - r + 2, 2 * r - 4, 2 * r - 4);
            double a = (135 + 270 * v) * 3.14159265358979 / 180;
            Pen mark(Color(255, 245, 245, 245), 3);
            mark.SetStartCap(LineCapRound);
            mark.SetEndCap(LineCapRound);
            g.DrawLine(&mark, (REAL)(x + cos(a) * r * 0.35), (REAL)(y + sin(a) * r * 0.35),
                       (REAL)(x + cos(a) * r * 0.72), (REAL)(y + sin(a) * r * 0.72));

            swprintf(text, 64, L"%d", (int)lrint(v * 127));
            g.DrawString(text, -1, &small, RectF(x - 40, y + r + 4, 80, 16), &centre, &ink);
        }

        Graphics out(dc);
        out.DrawImage(&back, 0, 0, rect.getWidth(), rect.getHeight());
        drawn_ = sum();
    }

    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        float x = GET_X_LPARAM(lp) / scale_, y = GET_Y_LPARAM(lp) / scale_;
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            paint(BeginPaint(window_, &ps));
            EndPaint(window_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (sum() != drawn_) {
                InvalidateRect(window_, NULL, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            int k = knobAt(x, y);
            if (k >= 0) {
                letGo();
                dragging_ = k;
                lastY_ = y;
                at_ = value(k);
                SetCapture(window_);
                controller_->beginEdit(first_ + k);
            } else if (onBuffer(x, y)) {
                stepBuffer(1);
            }
            return 0;
        }
        case WM_RBUTTONDOWN:
            if (onBuffer(x, y)) {
                stepBuffer(-1);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (dragging_ >= 0) {
                at_ += (lastY_ - y) / ((wp & MK_SHIFT) ? 800.0 : 160.0);
                at_ = at_ < 0 ? 0 : at_ > 1 ? 1 : at_;
                lastY_ = y;
                turn(dragging_, at_);
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            letGo();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(window_, &p);
            int k = knobAt(p.x / scale_, p.y / scale_);
            if (k < 0) {
                break;
            }
            int notches = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1;
            controller_->beginEdit(first_ + k);
            turn(k, value(k) + notches * ((GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) ? 1 : 4) / 127.0);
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
    ULONG_PTR gdiplus_ = 0;
    float scale_ = 1.f, lastY_ = 0;
    double at_ = 0, drawn_ = -1;
    int dragging_ = -1;
};
