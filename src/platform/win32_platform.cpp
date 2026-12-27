module;

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <imm.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

module cgui;

namespace cgui {

namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT kMsgRunForeground = WM_APP + 0x101;
constexpr UINT_PTR kWindowTimerId = 0x47505549u;
constexpr wchar_t kWindowClassName[] = L"CGUI_WINDOW_CLASS";
constexpr wchar_t kCpuClassName[] = L"CGUI_CPU_SURFACE";
constexpr wchar_t kMessageClassName[] = L"CGUI_MSG_CLASS";

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), needed);
    return result;
}

std::string wide_to_utf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), needed, nullptr, nullptr);
    return result;
}

Modifiers current_modifiers() noexcept {
    Modifiers m;
    m.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    m.control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    m.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    m.platform = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);
    return m;
}

std::string vk_to_key_name(UINT vk) {
    switch (vk) {
        case VK_BACK: return "backspace";
        case VK_TAB: return "tab";
        case VK_RETURN: return "enter";
        case VK_ESCAPE: return "escape";
        case VK_SPACE: return "space";
        case VK_PRIOR: return "pageup";
        case VK_NEXT: return "pagedown";
        case VK_END: return "end";
        case VK_HOME: return "home";
        case VK_LEFT: return "left";
        case VK_UP: return "up";
        case VK_RIGHT: return "right";
        case VK_DOWN: return "down";
        case VK_DELETE: return "delete";
        case VK_INSERT: return "insert";
        case VK_OEM_PLUS:
        case VK_ADD: return "=";
        case VK_OEM_MINUS:
        case VK_SUBTRACT: return "-";
        default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return "f" + std::to_string(vk - VK_F1 + 1);
    }
    if (vk >= 'A' && vk <= 'Z') {
        return std::string(1, static_cast<char>('a' + (vk - 'A')));
    }
    if (vk >= '0' && vk <= '9') {
        return std::string(1, static_cast<char>(vk));
    }
    return {};
}

HCURSOR load_cursor_for_style(CursorStyle style) noexcept {
    LPCWSTR id = IDC_ARROW;
    switch (style) {
        case CursorStyle::Arrow: id = IDC_ARROW; break;
        case CursorStyle::IBeam: id = IDC_IBEAM; break;
        case CursorStyle::PointingHand: id = IDC_HAND; break;
        case CursorStyle::ResizeLeftRight: id = IDC_SIZEWE; break;
        case CursorStyle::ResizeUpDown: id = IDC_SIZENS; break;
        case CursorStyle::ResizeNwSe: id = IDC_SIZENWSE; break;
        case CursorStyle::ResizeNeSw: id = IDC_SIZENESW; break;
        case CursorStyle::Move: id = IDC_SIZEALL; break;
        case CursorStyle::NotAllowed: id = IDC_NO; break;
    }
    return LoadCursorW(nullptr, id);
}

void win32_write_clipboard(HWND owner, std::string_view text) {
    if (!OpenClipboard(owner)) {
        return;
    }
    EmptyClipboard();
    const std::wstring wide = utf8_to_wide(text);
    const std::size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hmem) {
        void* ptr = GlobalLock(hmem);
        if (ptr) {
            std::memcpy(ptr, wide.c_str(), bytes);
            GlobalUnlock(hmem);
            SetClipboardData(CF_UNICODETEXT, hmem);
        } else {
            GlobalFree(hmem);
        }
    }
    CloseClipboard();
}

std::optional<std::string> win32_read_clipboard(HWND owner) {
    if (!OpenClipboard(owner)) {
        return std::nullopt;
    }
    std::optional<std::string> result;
    HANDLE hdata = GetClipboardData(CF_UNICODETEXT);
    if (hdata) {
        const auto* ptr = static_cast<const wchar_t*>(GlobalLock(hdata));
        if (ptr) {
            result = wide_to_utf8(ptr);
            GlobalUnlock(hdata);
        }
    }
    CloseClipboard();
    return result;
}

class Win32Window final : public PlatformWindow {
public:
    Win32Window(HINSTANCE hinst, const WindowOptions& options, const wchar_t* class_name)
        : PlatformWindow(options.renderer),
          borderless_(options.borderless),
          resizable_(options.resizable),
          min_size_(options.min_size) {
        if (!options.app_user_model_id.empty()) {
            const std::wstring app_id = utf8_to_wide(options.app_user_model_id);
            SetCurrentProcessExplicitAppUserModelID(app_id.c_str());
        }
        DWORD style = WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
        if (borderless_) {
            style |= WS_POPUP | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
            if (resizable_) {
                style |= WS_THICKFRAME;
            }
        } else {
            style |= WS_OVERLAPPEDWINDOW;
            if (!resizable_) {
                style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
            }
        }

        const float initial_scale = query_primary_scale();
        ui_scale_ = std::clamp(options.ui_scale, 0.5f, 3.0f);
        const float effective_scale = initial_scale * ui_scale_;
        dpi_scale_ = initial_scale;
        scale_factor_ = effective_scale;
        int w = static_cast<int>(std::lround(options.size.width.value * effective_scale));
        int h = static_cast<int>(std::lround(options.size.height.value * effective_scale));

        if (!borderless_) {
            RECT rc{0, 0, w, h};
            AdjustWindowRectExForDpi(&rc, style, FALSE, 0, static_cast<UINT>(std::lround(effective_scale * 96.0f)));
            w = rc.right - rc.left;
            h = rc.bottom - rc.top;
        }

        int x = CW_USEDEFAULT;
        int y = CW_USEDEFAULT;
        {
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
            if (GetMonitorInfoW(mon, &mi)) {
                const int work_w = std::max(320, static_cast<int>(mi.rcWork.right - mi.rcWork.left));
                const int work_h = std::max(240, static_cast<int>(mi.rcWork.bottom - mi.rcWork.top));
                w = std::min(w, work_w);
                h = std::min(h, work_h);
                if (options.center) {
                    x = mi.rcWork.left + std::max(0, (work_w - w) / 2);
                    y = mi.rcWork.top + std::max(0, (work_h - h) / 2);
                }
            }
        }

        const std::wstring title_w = utf8_to_wide(options.title);
        hwnd_ = CreateWindowExW(
            WS_EX_APPWINDOW,
            class_name,
            title_w.c_str(),
            style,
            x,
            y,
            w,
            h,
            nullptr,
            nullptr,
            hinst,
            this);

        if (hwnd_) {
            if (options.icon_resource_id > 0) {
                HICON big_icon = static_cast<HICON>(LoadImageW(
                    hinst, MAKEINTRESOURCEW(options.icon_resource_id), IMAGE_ICON,
                    GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR | LR_SHARED));
                HICON small_icon = static_cast<HICON>(LoadImageW(
                    hinst, MAKEINTRESOURCEW(options.icon_resource_id), IMAGE_ICON,
                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED));
                if (big_icon) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big_icon));
                if (small_icon) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small_icon));
            }
            update_metrics();
            if (borderless_) {
                const MARGINS margins{0, 0, 1, 0};
                DwmExtendFrameIntoClientArea(hwnd_, &margins);
                SetWindowPos(
                    hwnd_, nullptr, 0, 0, 0, 0,
                    SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (options.visible) {
                focused_ = true;
                ShowWindow(hwnd_, SW_SHOW);
                UpdateWindow(hwnd_);
            }
        }
    }

    ~Win32Window() override {
        if (hwnd_) {
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }

    void* native_handle() const noexcept override { return hwnd_; }

    Size<Pixels> content_size() const noexcept override { return content_size_; }

    Size<DevicePixels> drawable_size() const noexcept override { return drawable_size_; }

    float scale_factor() const noexcept override { return scale_factor_; }

    bool is_maximized() const noexcept override {
        return hwnd_ != nullptr && IsZoomed(hwnd_) != FALSE;
    }

    bool is_focused() const noexcept override { return focused_; }
    bool is_in_live_resize() const noexcept override { return in_sizemove_; }

    void set_title(std::string_view title) override {
        if (hwnd_) {
            const std::wstring w = utf8_to_wide(title);
            SetWindowTextW(hwnd_, w.c_str());
        }
    }

    void set_cursor(CursorStyle style) override {
        cursor_style_ = style;
        SetCursor(load_cursor_for_style(style));
    }

    void set_ime_cursor_bounds(Bounds<Pixels> bounds) override {
        ime_bounds_ = bounds;
        if (!hwnd_) {
            return;
        }
        if (HIMC himc = ImmGetContext(hwnd_)) {
            const LONG x = static_cast<LONG>(std::lround(bounds.left().value * scale_factor_));
            const LONG y = static_cast<LONG>(std::lround(bounds.bottom().value * scale_factor_));
            COMPOSITIONFORM cf{};
            cf.dwStyle = CFS_POINT;
            cf.ptCurrentPos = POINT{x, y};
            ImmSetCompositionWindow(himc, &cf);

            CANDIDATEFORM cand{};
            cand.dwIndex = 0;
            cand.dwStyle = CFS_EXCLUDE;
            cand.ptCurrentPos = POINT{x, y};
            cand.rcArea = RECT{
                x,
                static_cast<LONG>(std::lround(bounds.top().value * scale_factor_)),
                static_cast<LONG>(std::lround(bounds.right().value * scale_factor_)),
                y};
            ImmSetCandidateWindow(himc, &cand);
            ImmReleaseContext(hwnd_, himc);
        }
    }

    void set_callbacks(WindowCallbacks callbacks) override { callbacks_ = std::move(callbacks); }

    void set_clipboard_text(std::string_view text) override { win32_write_clipboard(hwnd_, text); }
    std::optional<std::string> clipboard_text() const override { return win32_read_clipboard(hwnd_); }

    void set_ui_scale(float scale) override {
        const float clamped = std::clamp(scale, 0.5f, 3.0f);
        if (std::abs(clamped - ui_scale_) < 0.0005f) return;
        if (!hwnd_) {
            ui_scale_ = clamped;
            return;
        }
        // Zoom semantics match OS DPI scaling: keep the logical content viewport size stable
        // and resize the window proportionally so layouts never reflow/clip when the user
        // changes UI Scale.
        const Size<Pixels> logical_before = content_size_;
        const bool maximized = IsZoomed(hwnd_) != FALSE;
        ui_scale_ = clamped;
        if (!maximized && logical_before.width.value > 1.0f && logical_before.height.value > 1.0f) {
            update_metrics();
            int client_w = static_cast<int>(std::lround(logical_before.width.value * scale_factor_));
            int client_h = static_cast<int>(std::lround(logical_before.height.value * scale_factor_));
            int win_w = client_w;
            int win_h = client_h;
            if (!borderless_) {
                RECT rc{0, 0, client_w, client_h};
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
                const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
                AdjustWindowRectExForDpi(&rc, style, FALSE, ex_style,
                                         static_cast<UINT>(std::lround(scale_factor_ * 96.0f)));
                win_w = rc.right - rc.left;
                win_h = rc.bottom - rc.top;
            }
            HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            RECT cur_rc{};
            GetWindowRect(hwnd_, &cur_rc);
            int nx = cur_rc.left;
            int ny = cur_rc.top;
            UINT swp_flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
            if (GetMonitorInfoW(mon, &mi)) {
                const int work_w = std::max(320, static_cast<int>(mi.rcWork.right - mi.rcWork.left));
                const int work_h = std::max(240, static_cast<int>(mi.rcWork.bottom - mi.rcWork.top));
                win_w = std::min(win_w, work_w);
                win_h = std::min(win_h, work_h);
                if (nx + win_w > mi.rcWork.right) nx = std::max<int>(mi.rcWork.left, mi.rcWork.right - win_w);
                if (ny + win_h > mi.rcWork.bottom) ny = std::max<int>(mi.rcWork.top, mi.rcWork.bottom - win_h);
                if (nx < mi.rcWork.left) nx = mi.rcWork.left;
                if (ny < mi.rcWork.top) ny = mi.rcWork.top;
                if (nx != cur_rc.left || ny != cur_rc.top) {
                    swp_flags &= ~SWP_NOMOVE;
                }
            }
            SetWindowPos(hwnd_, nullptr, nx, ny, win_w, win_h, swp_flags);
        }
        update_metrics();
        if (callbacks_.on_resize) {
            callbacks_.on_resize(content_size_, scale_factor_);
        }
    }

    void request_frame() override {
        if (!hwnd_) return;
        if (cpu_surface_) RedrawWindow(cpu_surface_, nullptr, nullptr, RDW_INTERNALPAINT);
        else InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void reset_cpu_surface() override {
        if (cpu_surface_) {
            DestroyWindow(cpu_surface_);
            cpu_surface_ = nullptr;
            cpu_size_ = {};
            cpu_exposed_ = true;
        }
    }

    void present_cpu_frame(BgraFrame frame) override {
        if (!hwnd_ || IsIconic(hwnd_)) return;
        const int width = frame.size.width.value;
        const int height = frame.size.height.value;
        if (width <= 0 || height <= 0 || !frame.pixels) return;
        const bool full = cpu_exposed_ || frame.size != cpu_size_ || !frame.damage;
        const auto area = full ? Bounds<DevicePixels>{{}, frame.size} : *frame.damage;
        if (area.is_empty()) return;
        const int left = std::clamp(area.left().value, 0, width);
        const int top = std::clamp(area.top().value, 0, height);
        const int right = std::clamp(area.right().value, left, width);
        const int bottom = std::clamp(area.bottom().value, top, height);
        const int copy_width = right - left;
        const int copy_height = bottom - top;
        if (copy_width <= 0 || copy_height <= 0) return;
        const int stride_pixels = static_cast<int>(frame.stride / 4u);
        if (stride_pixels < width) return;
        if (!cpu_surface_) {
            cpu_surface_ = CreateWindowExW(WS_EX_NOPARENTNOTIFY, kCpuClassName, L"", WS_CHILD | WS_DISABLED | WS_VISIBLE,
                                           0, 0, width, height, hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!cpu_surface_) throw std::runtime_error("cgui: cannot create CPU presentation surface");
        } else if (frame.size != cpu_size_) {
            SetWindowPos(cpu_surface_, nullptr, 0, 0, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
        }
        cpu_size_ = frame.size;
        // Win32 StretchDIBits measures ySrc from the bottom of the DIB even when biHeight < 0,
        // which vertically mirrored partial damage blits. Pass a top-down sub-DIB starting at row
        // `top` with height `copy_height` and ySrc = 0 so partial updates always blit the exact rows.
        BITMAPINFO bitmap{};
        bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth = stride_pixels;
        bitmap.bmiHeader.biHeight = -copy_height;
        bitmap.bmiHeader.biPlanes = 1;
        bitmap.bmiHeader.biBitCount = 32;
        bitmap.bmiHeader.biCompression = BI_RGB;
        HDC dc = GetDC(cpu_surface_);
        if (!dc) {
            cpu_exposed_ = true;
            return;
        }
        const auto* src_bits = frame.pixels + static_cast<std::size_t>(top) * frame.stride;
        SetDIBitsToDevice(dc, left, top, static_cast<DWORD>(copy_width), static_cast<DWORD>(copy_height),
                          left, 0, 0, static_cast<UINT>(copy_height), src_bits, &bitmap, DIB_RGB_COLORS);
        cpu_exposed_ = false;
        ReleaseDC(cpu_surface_, dc);
    }

    static LRESULT CALLBACK cpu_wnd_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_PAINT) {
            const bool exposed = GetUpdateRect(hwnd, nullptr, FALSE) != FALSE;
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            auto* window = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(GetParent(hwnd), GWLP_USERDATA));
            if (window && !window->minimized_ && window->callbacks_.on_request_frame) {
                window->cpu_exposed_ |= exposed;
                window->callbacks_.on_request_frame();
            }
            return 0;
        }
        return DefWindowProcW(hwnd, message, wp, lp);
    }

    void schedule_timer(std::uint32_t delay_ms) override {
        if (!hwnd_) return;
        if (!delay_ms) {
            KillTimer(hwnd_, kWindowTimerId);
            timer_due_ = 0;
            return;
        }
        const auto due = GetTickCount64() + delay_ms;
        if (timer_due_ == due) return;
        if (SetTimer(hwnd_, kWindowTimerId, delay_ms, nullptr)) timer_due_ = due;
    }

    void activate() override {
        if (hwnd_) {
            if (IsIconic(hwnd_)) {
                ShowWindow(hwnd_, SW_RESTORE);
            }
            SetForegroundWindow(hwnd_);
        }
    }

    void minimize() override {
        if (hwnd_) {
            ShowWindow(hwnd_, SW_MINIMIZE);
        }
    }

    void toggle_maximize() override {
        if (hwnd_) {
            ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
        }
    }

    void close() override {
        if (hwnd_) {
            SendMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
            auto* self = static_cast<Win32Window*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->hwnd_ = hwnd;
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (!self) {
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        return self->handle_message(hwnd, msg, wp, lp);
    }

private:
    static float query_primary_scale() noexcept {
        HDC dc = GetDC(nullptr);
        const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) {
            ReleaseDC(nullptr, dc);
        }
        return dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
    }

    void update_metrics() noexcept {
        if (!hwnd_) {
            return;
        }
        const UINT dpi = GetDpiForWindow(hwnd_);
        dpi_scale_ = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
        scale_factor_ = dpi_scale_ * ui_scale_;

        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const int w = std::max<int>(0, rc.right - rc.left);
        const int h = std::max<int>(0, rc.bottom - rc.top);
        drawable_size_ = Size<DevicePixels>{DevicePixels{w}, DevicePixels{h}};
        content_size_ = Size<Pixels>{
            px(static_cast<float>(w) / scale_factor_),
            px(static_cast<float>(h) / scale_factor_)};
    }

    Point<Pixels> to_logical_point(LPARAM lp) const noexcept {
        const float x = static_cast<float>(GET_X_LPARAM(lp));
        const float y = static_cast<float>(GET_Y_LPARAM(lp));
        return Point<Pixels>{px(x / scale_factor_), px(y / scale_factor_)};
    }

    LRESULT handle_nchittest(HWND hwnd, LPARAM lp) const {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT win_rc{};
        GetWindowRect(hwnd, &win_rc);

        if (resizable_ && !IsZoomed(hwnd)) {
            const int border = static_cast<int>(std::lround(6.0f * scale_factor_));
            const bool left = pt.x < win_rc.left + border;
            const bool right = pt.x >= win_rc.right - border;
            const bool top = pt.y < win_rc.top + border;
            const bool bottom = pt.y >= win_rc.bottom - border;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
        }

        POINT client_pt = pt;
        ScreenToClient(hwnd, &client_pt);
        const Point<Pixels> logical{
            px(static_cast<float>(client_pt.x) / scale_factor_),
            px(static_cast<float>(client_pt.y) / scale_factor_)};

        if (callbacks_.on_hit_test) {
            switch (callbacks_.on_hit_test(logical)) {
                case HitTestArea::Caption: return HTCAPTION;
                case HitTestArea::MinimizeButton: return HTCLIENT;
                case HitTestArea::MaximizeButton: return HTCLIENT;
                case HitTestArea::CloseButton: return HTCLIENT;
                case HitTestArea::Client: return HTCLIENT;
            }
        }
        return HTCLIENT;
    }

    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_NCCALCSIZE: {
                if (borderless_ && wp == TRUE) {
                    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                    if (IsZoomed(hwnd)) {
                        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                        MONITORINFO mi{};
                        mi.cbSize = sizeof(mi);
                        if (GetMonitorInfoW(mon, &mi)) {
                            params->rgrc[0] = mi.rcWork;
                        }
                    }
                    return 0;
                }
                break;
            }
            case WM_GETMINMAXINFO: {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                LONG min_w = static_cast<LONG>(std::lround(min_size_.width.value * scale_factor_));
                LONG min_h = static_cast<LONG>(std::lround(min_size_.height.value * scale_factor_));

                HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) {
                    const LONG work_w = mi.rcWork.right - mi.rcWork.left;
                    const LONG work_h = mi.rcWork.bottom - mi.rcWork.top;
                    mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
                    mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
                    mmi->ptMaxSize.x = work_w;
                    mmi->ptMaxSize.y = work_h;
                    min_w = std::min(min_w, work_w);
                    min_h = std::min(min_h, work_h);
                }
                mmi->ptMinTrackSize.x = min_w;
                mmi->ptMinTrackSize.y = min_h;
                return 0;
            }
            case WM_NCACTIVATE: {
                if (borderless_) {
                    // Passing -1 suppresses DefWindowProc's classic WS_THICKFRAME border paint
                    // during Alt+Tab / window deactivation while preserving activation state.
                    return IsIconic(hwnd) ? DefWindowProcW(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, -1);
                }
                break;
            }
            case WM_NCPAINT: {
                if (borderless_) {
                    return 0;
                }
                break;
            }
            case WM_NCHITTEST: {
                if (borderless_) {
                    return handle_nchittest(hwnd, lp);
                }
                break;
            }
            case WM_ERASEBKGND:
                return 1;
            case WM_DPICHANGED: {
                const auto* suggested = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(
                    hwnd,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
                update_metrics();
                if (callbacks_.on_resize) {
                    callbacks_.on_resize(content_size_, scale_factor_);
                }
                return 0;
            }
            case WM_ENTERSIZEMOVE: {
                in_sizemove_ = true;
                break;
            }
            case WM_EXITSIZEMOVE: {
                in_sizemove_ = false;
                request_frame();
                break;
            }
            case WM_SIZE: {
                update_metrics();
                const bool was_minimized = minimized_;
                minimized_ = wp == SIZE_MINIMIZED;
                if (!minimized_ && callbacks_.on_resize) {
                    callbacks_.on_resize(content_size_, scale_factor_);
                    if (was_minimized) {
                        cpu_exposed_ = true;
                        request_frame();
                    }
                }
                return 0;
            }
            case WM_TIMER: {
                if (wp == kWindowTimerId) {
                    if (!timer_due_) return 0;
                    KillTimer(hwnd, kWindowTimerId);
                    timer_due_ = 0;
                    if (callbacks_.on_timer) {
                        callbacks_.on_timer();
                    }
                    return 0;
                }
                break;
            }
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                BeginPaint(hwnd, &ps);
                EndPaint(hwnd, &ps);
                if (!minimized_ && !cpu_surface_ && callbacks_.on_request_frame) {
                    callbacks_.on_request_frame();
                }
                return 0;
            }
            case WM_SETCURSOR: {
                if (LOWORD(lp) == HTCLIENT) {
                    SetCursor(load_cursor_for_style(cursor_style_));
                    return TRUE;
                }
                break;
            }
            case WM_ACTIVATE: {
                const bool active = LOWORD(wp) != WA_INACTIVE;
                if (focused_ != active) {
                    focused_ = active;
                    if (callbacks_.on_active_changed) {
                        callbacks_.on_active_changed(active);
                    }
                }
                break;
            }
            case WM_SETFOCUS:
                if (!focused_) {
                    focused_ = true;
                    if (callbacks_.on_active_changed) {
                        callbacks_.on_active_changed(true);
                    }
                }
                return 0;
            case WM_KILLFOCUS:
                if (focused_) {
                    focused_ = false;
                    if (callbacks_.on_active_changed) {
                        callbacks_.on_active_changed(false);
                    }
                }
                return 0;
            case WM_MOUSELEAVE: {
                tracking_mouse_ = false;
                if (GetCapture() != hwnd && callbacks_.on_mouse_move) {
                    callbacks_.on_mouse_move(MouseMoveEvent{{px(-1e6f), px(-1e6f)}, current_modifiers()});
                }
                return 0;
            }
            case WM_MOUSEMOVE: {
                if (!tracking_mouse_) {
                    TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                    tracking_mouse_ = TrackMouseEvent(&tracking) != FALSE;
                }
                if (callbacks_.on_mouse_move) {
                    callbacks_.on_mouse_move(MouseMoveEvent{to_logical_point(lp), current_modifiers()});
                }
                return 0;
            }
            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN:
            case WM_LBUTTONDBLCLK: {
                SetCapture(hwnd);
                if (callbacks_.on_mouse_down) {
                    MouseButton btn = MouseButton::Left;
                    std::uint32_t clicks = 1;
                    if (msg == WM_RBUTTONDOWN) btn = MouseButton::Right;
                    else if (msg == WM_MBUTTONDOWN) btn = MouseButton::Middle;
                    else if (msg == WM_LBUTTONDBLCLK) clicks = 2;
                    callbacks_.on_mouse_down(MouseDownEvent{btn, to_logical_point(lp), current_modifiers(), clicks});
                }
                return 0;
            }
            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
            case WM_MBUTTONUP: {
                if (GetCapture() == hwnd) {
                    ReleaseCapture();
                }
                if (callbacks_.on_mouse_up) {
                    MouseButton btn = MouseButton::Left;
                    if (msg == WM_RBUTTONUP) btn = MouseButton::Right;
                    else if (msg == WM_MBUTTONUP) btn = MouseButton::Middle;
                    callbacks_.on_mouse_up(MouseUpEvent{btn, to_logical_point(lp), current_modifiers()});
                }
                return 0;
            }
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL: {
                if (callbacks_.on_scroll_wheel) {
                    POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                    ScreenToClient(hwnd, &pt);
                    const Point<Pixels> pos{
                        px(static_cast<float>(pt.x) / scale_factor_),
                        px(static_cast<float>(pt.y) / scale_factor_)};
                    const float lines = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / static_cast<float>(WHEEL_DELTA);
                    const float step = lines * 48.0f;
                    const Point<Pixels> delta = (msg == WM_MOUSEWHEEL)
                                                    ? Point<Pixels>{px(0.0f), px(step)}
                                                    : Point<Pixels>{px(-step), px(0.0f)};
                    callbacks_.on_scroll_wheel(ScrollWheelEvent{pos, delta, current_modifiers()});
                }
                return 0;
            }
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN: {
                if (msg == WM_SYSKEYDOWN && wp == VK_F4) break;
                if (callbacks_.on_key_down) {
                    KeyDownEvent ev;
                    ev.key_code = static_cast<std::uint32_t>(wp);
                    ev.key = vk_to_key_name(static_cast<UINT>(wp));
                    ev.modifiers = current_modifiers();
                    ev.is_repeat = (lp & (1LL << 30)) != 0;
                    callbacks_.on_key_down(ev);
                }
                return 0;
            }
            case WM_KEYUP:
            case WM_SYSKEYUP: {
                if (callbacks_.on_key_up) {
                    KeyUpEvent ev;
                    ev.key_code = static_cast<std::uint32_t>(wp);
                    ev.key = vk_to_key_name(static_cast<UINT>(wp));
                    ev.modifiers = current_modifiers();
                    callbacks_.on_key_up(ev);
                }
                return 0;
            }
            case WM_CHAR: {
                if (callbacks_.on_key_down && wp >= 32 && wp != 127) {
                    const auto character = static_cast<wchar_t>(wp);
                    if (IS_HIGH_SURROGATE(character)) {
                        pending_surrogate_ = character;
                        return 0;
                    }
                    const wchar_t units[]{pending_surrogate_, character};
                    pending_surrogate_ = 0;
                    const bool pair = IS_SURROGATE_PAIR(units[0], units[1]);
                    KeyDownEvent ev;
                    ev.text = wide_to_utf8(std::wstring_view{units + (pair ? 0 : 1), pair ? 2u : 1u});
                    ev.key = ev.text;
                    ev.key_code = static_cast<std::uint32_t>(wp);
                    ev.modifiers = current_modifiers();
                    callbacks_.on_key_down(ev);
                }
                return 0;
            }
            case WM_IME_STARTCOMPOSITION: {
                set_ime_cursor_bounds(ime_bounds_);
                break;
            }
            case WM_IME_COMPOSITION: {
                if (HIMC himc = ImmGetContext(hwnd)) {
                    auto read_ime_str = [&](DWORD index) -> std::string {
                        const LONG bytes = ImmGetCompositionStringW(himc, index, nullptr, 0);
                        if (bytes <= 0) {
                            return {};
                        }
                        std::wstring buf(static_cast<std::size_t>(bytes) / sizeof(wchar_t), L'\0');
                        ImmGetCompositionStringW(himc, index, buf.data(), static_cast<DWORD>(bytes));
                        return wide_to_utf8(buf);
                    };
                    if ((lp & GCS_RESULTSTR) != 0 && callbacks_.on_ime) {
                        callbacks_.on_ime(ImeEvent{ImeEventKind::CompositionCommit, read_ime_str(GCS_RESULTSTR)});
                    }
                    if ((lp & GCS_COMPSTR) != 0 && callbacks_.on_ime) {
                        callbacks_.on_ime(ImeEvent{ImeEventKind::CompositionUpdate, read_ime_str(GCS_COMPSTR)});
                    }
                    ImmReleaseContext(hwnd, himc);
                    if ((lp & GCS_RESULTSTR) != 0) {
                        return 0;
                    }
                }
                break;
            }
            case WM_IME_ENDCOMPOSITION: {
                if (callbacks_.on_ime) {
                    callbacks_.on_ime(ImeEvent{ImeEventKind::CompositionEnd, {}});
                }
                break;
            }
            case WM_COPYDATA: {
                const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
                if (cds && callbacks_.on_copy_data) {
                    if (callbacks_.on_copy_data(
                            static_cast<std::uintptr_t>(cds->dwData),
                            cds->lpData,
                            static_cast<std::size_t>(cds->cbData))) {
                        return TRUE;
                    }
                }
                break;
            }
            case WM_CLOSE: {
                if (callbacks_.on_should_close && !callbacks_.on_should_close()) {
                    return 0;
                }
                DestroyWindow(hwnd);
                return 0;
            }
            case WM_DESTROY: {
                hwnd_ = nullptr;
                if (callbacks_.on_close) {
                    callbacks_.on_close();
                }
                return 0;
            }
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND hwnd_ = nullptr;
    HWND cpu_surface_ = nullptr;
    Size<DevicePixels> cpu_size_{};
    bool cpu_exposed_ = true;
    ULONGLONG timer_due_ = 0;
    wchar_t pending_surrogate_ = 0;
    bool tracking_mouse_ = false;
    bool minimized_ = false;
    bool in_sizemove_ = false;
    bool borderless_ = true;
    bool resizable_ = true;
    bool focused_ = false;
    float dpi_scale_ = 1.0f;
    float ui_scale_ = 1.0f;
    float scale_factor_ = 1.0f;
    Size<Pixels> min_size_{px(320.0f), px(240.0f)};
    Size<Pixels> content_size_{};
    Size<DevicePixels> drawable_size_{};
    CursorStyle cursor_style_ = CursorStyle::Arrow;
    Bounds<Pixels> ime_bounds_{};
    WindowCallbacks callbacks_{};
};

class DialogFilters {
public:
    void apply(IFileDialog& dialog, const std::vector<FileDialogFilter>& filters) {
        if (filters.empty()) return;
        strings_.resize(filters.size());
        specs_.resize(filters.size());
        for (std::size_t index = 0; index < filters.size(); ++index) {
            auto& entry = strings_[index];
            entry.name = utf8_to_wide(filters[index].name);
            entry.pattern = utf8_to_wide(filters[index].spec);
            specs_[index] = {entry.name.c_str(), entry.pattern.c_str()};
        }
        dialog.SetFileTypes(static_cast<UINT>(specs_.size()), specs_.data());
    }

private:
    struct Entry {
        std::wstring name;
        std::wstring pattern;
    };
    std::vector<Entry> strings_;
    std::vector<COMDLG_FILTERSPEC> specs_;
};

class Win32Platform final : public Platform {
public:
    Win32Platform() : hinst_(GetModuleHandleW(nullptr)) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        register_classes();
        msg_hwnd_ = CreateWindowExW(
            0, kMessageClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst_, this);
    }

    ~Win32Platform() override {
        if (msg_hwnd_) {
            SetWindowLongPtrW(msg_hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(msg_hwnd_);
            msg_hwnd_ = nullptr;
        }
    }

    std::unique_ptr<PlatformWindow> open_window(const WindowOptions& options) override {
        std::wstring custom_class;
        const wchar_t* cls = kWindowClassName;
        if (!options.window_class_name.empty()) {
            custom_class = utf8_to_wide(options.window_class_name);
            ensure_window_class(custom_class, options.icon_resource_id);
            cls = custom_class.c_str();
        }
        return std::make_unique<Win32Window>(hinst_, options, cls);
    }

    WindowAppearance appearance() const noexcept override {
        DWORD value = 0;
        DWORD size = sizeof(value);
        const auto st = RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme",
            RRF_RT_REG_DWORD,
            nullptr,
            &value,
            &size);
        if (st == ERROR_SUCCESS && value != 0) {
            return WindowAppearance::Light;
        }
        return WindowAppearance::Dark;
    }

    bool animations_enabled() const noexcept override {
        BOOL anim = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0);
        return anim != FALSE;
    }

    void set_clipboard_text(std::string_view text) override { win32_write_clipboard(msg_hwnd_, text); }

    std::optional<std::string> clipboard_text() const override { return win32_read_clipboard(msg_hwnd_); }

    std::vector<std::string> prompt_for_paths(const PathPromptOptions& options) override {
        std::vector<std::string> results;
        const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool should_uninit = SUCCEEDED(co_hr);

        ComPtr<IFileOpenDialog> dlg;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
            DWORD flags = 0;
            dlg->GetOptions(&flags);
            flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
            if (options.directories && !options.files) {
                flags |= FOS_PICKFOLDERS;
            }
            if (options.multiple) {
                flags |= FOS_ALLOWMULTISELECT;
            }
            dlg->SetOptions(flags);

            if (!options.title.empty()) {
                const std::wstring tw = utf8_to_wide(options.title);
                dlg->SetTitle(tw.c_str());
            }
            if (!options.initial_directory.empty()) {
                const std::wstring dir_w = utf8_to_wide(options.initial_directory);
                ComPtr<IShellItem> folder_item;
                if (SUCCEEDED(SHCreateItemFromParsingName(dir_w.c_str(), nullptr, IID_PPV_ARGS(&folder_item))) && folder_item) {
                    dlg->SetFolder(folder_item.Get());
                }
            }
            DialogFilters filters;
            if (!options.directories) filters.apply(*dlg.Get(), options.filters);

            HWND owner = static_cast<HWND>(options.owner_hwnd);
            if (SUCCEEDED(dlg->Show(owner))) {
                ComPtr<IShellItemArray> items;
                if (SUCCEEDED(dlg->GetResults(&items)) && items) {
                    DWORD count = 0;
                    items->GetCount(&count);
                    for (DWORD i = 0; i < count; ++i) {
                        ComPtr<IShellItem> item;
                        if (SUCCEEDED(items->GetItemAt(i, &item)) && item) {
                            PWSTR psz = nullptr;
                            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                                results.push_back(wide_to_utf8(psz));
                                CoTaskMemFree(psz);
                            }
                        }
                    }
                }
            }
        }

        if (should_uninit) {
            CoUninitialize();
        }
        return results;
    }

    std::optional<std::string> prompt_for_new_path(const SavePathPromptOptions& options) override {
        std::optional<std::string> result;
        const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool should_uninit = SUCCEEDED(co_hr);

        ComPtr<IFileSaveDialog> dlg;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
            DWORD flags = 0;
            dlg->GetOptions(&flags);
            flags |= FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST;
            dlg->SetOptions(flags);

            if (!options.title.empty()) {
                const std::wstring tw = utf8_to_wide(options.title);
                dlg->SetTitle(tw.c_str());
            }
            if (!options.default_filename.empty()) {
                const std::wstring fn_w = utf8_to_wide(options.default_filename);
                dlg->SetFileName(fn_w.c_str());
            }
            if (!options.default_extension.empty()) {
                const std::wstring ext_w = utf8_to_wide(options.default_extension);
                dlg->SetDefaultExtension(ext_w.c_str());
            }
            if (!options.initial_directory.empty()) {
                const std::wstring dir_w = utf8_to_wide(options.initial_directory);
                ComPtr<IShellItem> folder_item;
                if (SUCCEEDED(SHCreateItemFromParsingName(dir_w.c_str(), nullptr, IID_PPV_ARGS(&folder_item))) && folder_item) {
                    dlg->SetFolder(folder_item.Get());
                }
            }
            DialogFilters filters;
            filters.apply(*dlg.Get(), options.filters);

            HWND owner = static_cast<HWND>(options.owner_hwnd);
            if (SUCCEEDED(dlg->Show(owner))) {
                ComPtr<IShellItem> item;
                if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                    PWSTR psz = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                        result = wide_to_utf8(psz);
                        CoTaskMemFree(psz);
                    }
                }
            }
        }

        if (should_uninit) {
            CoUninitialize();
        }
        return result;
    }

    void run() override {
        running_ = true;
        MSG msg{};
        while (running_) {
            const BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
            if (ret <= 0) {
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void quit() override {
        running_ = false;
        if (msg_hwnd_) {
            PostMessageW(msg_hwnd_, WM_NULL, 0, 0);
        }
    }

    void post_to_foreground(std::function<void()> task) override {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            foreground_queue_.push_back(std::move(task));
            if (foreground_queue_.size() > 1) return;
        }
        if (msg_hwnd_) {
            PostMessageW(msg_hwnd_, kMsgRunForeground, 0, 0);
        }
    }

private:
    void drain_foreground_tasks() {
        std::deque<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            batch.swap(foreground_queue_);
        }
        for (auto& fn : batch) {
            if (fn) {
                fn();
            }
        }
    }

    static LRESULT CALLBACK msg_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        auto* self = reinterpret_cast<Win32Platform*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && msg == kMsgRunForeground) {
            self->drain_foreground_tasks();
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void ensure_window_class(const std::wstring& class_name, std::uint16_t icon_resource_id) {
        if (registered_custom_classes_.contains(class_name)) {
            return;
        }
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = &Win32Window::wnd_proc;
        wc.hInstance = hinst_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (icon_resource_id > 0) {
            wc.hIcon = static_cast<HICON>(LoadImageW(
                hinst_, MAKEINTRESOURCEW(icon_resource_id), IMAGE_ICON,
                GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR | LR_SHARED));
            wc.hIconSm = static_cast<HICON>(LoadImageW(
                hinst_, MAKEINTRESOURCEW(icon_resource_id), IMAGE_ICON,
                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED));
        }
        wc.lpszClassName = class_name.c_str();
        RegisterClassExW(&wc);
        registered_custom_classes_.insert(class_name);
    }

    void register_classes() const {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = &Win32Window::wnd_proc;
        wc.hInstance = hinst_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWindowClassName;
        RegisterClassExW(&wc);

        WNDCLASSEXW cpu{};
        cpu.cbSize = sizeof(cpu);
        cpu.hInstance = hinst_;
        cpu.lpfnWndProc = Win32Window::cpu_wnd_proc;
        cpu.lpszClassName = kCpuClassName;
        RegisterClassExW(&cpu);

        WNDCLASSEXW mwc{};
        mwc.cbSize = sizeof(mwc);
        mwc.lpfnWndProc = &Win32Platform::msg_wnd_proc;
        mwc.hInstance = hinst_;
        mwc.lpszClassName = kMessageClassName;
        RegisterClassExW(&mwc);
    }

    HINSTANCE hinst_ = nullptr;
    HWND msg_hwnd_ = nullptr;
    bool running_ = false;
    std::mutex queue_mutex_;
    std::deque<std::function<void()>> foreground_queue_;
    std::unordered_set<std::wstring> registered_custom_classes_;
};

} // namespace

std::unique_ptr<Platform> create_platform() {
    return std::make_unique<Win32Platform>();
}

} // namespace cgui
