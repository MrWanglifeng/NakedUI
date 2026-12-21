#include "platform/win32/dcomp_presenter.h"
// DComp 引入的 rpcndr.h 将 small 定义为 char，和主题字段名冲突。
#ifdef small
#undef small
#endif
#include "platform/win32/screen_target.h"
#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/data/string.h"
#include "nakedui/core/window.h"
#include "platform/platform.h"
#include "platform/platform_window.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"
#include "win32_uia.h"

#include <windows.h>
#include <windowsx.h>
#include <imm.h>
#include <ole2.h>       // OleInitialize / OleUninitialize（OLE 拖放的前置）
#include <shellapi.h>   // DragAcceptFiles / DragQueryFileW（WM_DROPFILES 降级路径）

// MinGW 的 winuser.h 在 WINVER 低于 Windows 8 时隐藏此标志。
// 仅补齐样式常量，实际启用 Acrylic 仍由运行时系统版本决定。
#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif

#include "win32_drop_target.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <functional>
#include <fstream>
#include <mutex>
#include <memory>
#include <string>
#include <unordered_map>

namespace nui {
namespace detail {

// 每屏 DPI（96 = 1.0）。GetDpiForMonitor 由 shcore 提供，而库不为它多链一个导入库
// （不同 machine 的 SDK 不一定带 shcore.lib），所以运行时解析；解析不到就退化成
// 调用方给的 fallback（一般是"窗口当前的缩放"）。声明在前，实现见文件后段。
float dpiScaleForMonitor(HMONITOR mon, float fallback);
bool isOwnWindow(HWND h);

namespace {

constexpr const wchar_t* kWindowClass = L"NakedUI.WindowClass";
constexpr const wchar_t* kMessageClass = L"NakedUI.MessageClass";

// Windows 11 22H2（build 22621）起才有稳定的 DWMWA_SYSTEMBACKDROP_TYPE +
// 非分层 DirectComposition 透明合成组合。用 RtlGetVersion 读取真实版本号，
// 不受应用程序 manifest 里的兼容性版本影响。
bool supportsWin11NativeAcrylic() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    static const bool supported = [] {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return false;
        void* proc = reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (!proc) return false;
        const auto getVersion = reinterpret_cast<RtlGetVersionFn>(proc);
        OSVERSIONINFOW info{};
        info.dwOSVersionInfoSize = sizeof(info);
        if (getVersion(&info) != 0) return false;
        return info.dwMajorVersion > 10 ||
               (info.dwMajorVersion == 10 && info.dwBuildNumber >= 22621);
    }();
    return supported;
}

// 定时器：**不用 SetTimer/WM_TIMER**。WM_TIMER 是队列里优先级最低的合成消息，
// 只有在消息队列真正为空时才会被 GetMessage/PeekMessage 生成；而「每帧 InvalidateRect
// 重绘」的动画循环几乎永远让队列里躺着一个 WM_PAINT，结果是定时器被无限期饿死
// （实测 1.5 秒内一次都没到）。这里改成自己记截止时间、在消息泵里显式兑现。
struct TimerEntry {
    std::function<void()> fn;
    double dueMs = 0.0;  // 一次性定时器：到期即摘除，续期靠回调自己 startTimer
};
std::unordered_map<UINT_PTR, TimerEntry> g_timers;
UINT_PTR g_nextTimerId = 1;
HWND g_messageWindow = nullptr;
bool g_quitting = false;
// Only WM_QUIT supplies an exit code. A posted callback may call quit()
// when the last message in the outer pump is an unrelated input event.
int g_exitCode = 0;
bool g_initialized = false;
double g_primaryScale = 1.0;
std::once_flag g_presentTraceOnce;
std::unique_ptr<std::ofstream> g_presentTrace;

std::ofstream* presentTraceStream() {
    std::call_once(g_presentTraceOnce, [] {
        std::array<char, 32768> path{};
        const DWORD n = GetEnvironmentVariableA("NAKEDUI_PRESENT_TRACE", path.data(),
                                                static_cast<DWORD>(path.size()));
        if (n && n < path.size()) {
            auto stream = std::make_unique<std::ofstream>(path.data(), std::ios::app);
            if (*stream) g_presentTrace = std::move(stream);
        }
    });
    return g_presentTrace.get();
}
// 字体引擎二选一：默认 GDI，环境变量 NAKEDUI_FONT_ENGINE=ttf 切到自研 TTF 引擎。
// 两个引擎都留在树里，随时可以切回去做 A/B 对比。
std::unique_ptr<FontEngine> g_fontEngine;
std::function<bool(double)> g_animTick;
bool g_animating = false;
// UI 线程 id：跨线程 post 要往这条线程的队列里 PostMessage 踢一脚。
// 平台初始化时记录（那一定是主线程），不靠"第一次用到时现取"——工作线程先跑时取到的就是错的。
DWORD g_uiThreadId = 0;

double qpcNowMs() {
    static const double period = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart > 0 ? 1000.0 / static_cast<double>(f.QuadPart) : 1.0;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * period;
}

// 默认走自研 TTF 引擎；NAKEDUI_FONT_ENGINE=gdi（或 win32/gdi32）时回退平台 GDI 引擎。
// GDI 引擎仍留在树里：出问题时设一个环境变量就能切回去做 A/B 对比。
bool useTtfFontEngine() {
    char buf[32] = {0};
    const DWORD n = GetEnvironmentVariableA("NAKEDUI_FONT_ENGINE", buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0 || n >= sizeof(buf)) return true;  // 未设置：默认 TTF
    std::string v(buf, n);
    for (char& c : v) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return !(v == "gdi" || v == "win32" || v == "gdi32");
}

int modifiersNow() {
    int m = NoModifier;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= ShiftModifier;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= ControlModifier;
    if (GetKeyState(VK_MENU) & 0x8000) m |= AltModifier;
    return m;
}

int buttonsNow() {
    int b = NoButton;
    if (GetKeyState(VK_LBUTTON) & 0x8000) b |= LeftButton;
    if (GetKeyState(VK_RBUTTON) & 0x8000) b |= RightButton;
    if (GetKeyState(VK_MBUTTON) & 0x8000) b |= MiddleButton;
    return b;
}

HCURSOR cursorFor(CursorShape shape) {
    LPCWSTR id = IDC_ARROW;
    switch (shape) {
    case CursorShape::Arrow:
        id = IDC_ARROW;
        break;
    case CursorShape::IBeam:
        id = IDC_IBEAM;
        break;
    case CursorShape::Hand:
        id = IDC_HAND;
        break;
    case CursorShape::SizeWE:
        id = IDC_SIZEWE;
        break;
    case CursorShape::SizeNS:
        id = IDC_SIZENS;
        break;
    case CursorShape::SizeAll:
        id = IDC_SIZEALL;
        break;
    case CursorShape::SizeNWSE:
        id = IDC_SIZENWSE;
        break;
    }
    return LoadCursorW(nullptr, id);
}

using SetDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
using GetDpiForSystemFn = UINT(WINAPI*)();

GetDpiForWindowFn resolveGetDpiForWindow() {
    static GetDpiForWindowFn fn = reinterpret_cast<GetDpiForWindowFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    return fn;
}

GetDpiForSystemFn resolveGetDpiForSystem() {
    static GetDpiForSystemFn fn = reinterpret_cast<GetDpiForSystemFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem")));
    return fn;
}

LRESULT CALLBACK messageWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// 离最近一个定时器到期还有多久；没有定时器就返回 INFINITE（空闲时用）
DWORD nextTimerWaitMs() {
    if (g_timers.empty()) return INFINITE;
    double earliest = 0.0;
    bool first = true;
    for (const auto& kv : g_timers) {
        if (first || kv.second.dueMs < earliest) {
            earliest = kv.second.dueMs;
            first = false;
        }
    }
    const double d = earliest - qpcNowMs();
    if (d <= 0.0) return 0;
    if (d > 3600000.0) return 3600000;
    return static_cast<DWORD>(d + 0.999);  // 向上取整，避免提前醒来空转
}

// 兑现所有到期定时器。
// 一次性语义：条目先摘掉再回调。回调想继续就用 startTimer 重新挂一条——
// 这是唯一正确的续期方式。曾经的做法是"回调前把 dueMs 往后推、条目留在表里"，
// 结果 LineEdit 的光标闪烁（回调里 blinkTimer_=0 后再 startTimer）会把旧条目
// 忘在表里：每 530 ms 翻一倍，十几拍后上千条定时器同帧全到期，主线程直接卡死。
void fireDueTimers() {
    if (g_timers.empty()) return;
    const double now = qpcNowMs();
    std::vector<UINT_PTR> due;
    due.reserve(g_timers.size());
    for (const auto& kv : g_timers) {
        if (kv.second.dueMs <= now) due.push_back(kv.first);
    }
    for (UINT_PTR id : due) {
        const auto it = g_timers.find(id);
        if (it == g_timers.end()) continue;  // 前一个回调顺手停掉了它
        std::function<void()> fn = std::move(it->second.fn);
        g_timers.erase(it);                  // 先摘后调：回调里想续期必须自己 startTimer
        fn();
    }
}

class Win32WindowImpl : public WindowImpl {
public:
    explicit Win32WindowImpl(Window* owner);
    ~Win32WindowImpl() override;

    void setTitle(const std::string& title) override;
    void setIcon(const ImageRef& icon) override;
    void show() override;
    void hide() override;
    void close() override;
    void setClientSize(const Size& size) override;
    void setFrame(const Rect& frame) override;
    void centerOnScreen() override;
    void invalidate() override;
    void invalidateRect(const Rect& clientRect) override;
    void* nativeHandle() const override { return hwnd_; }

    bool startFileDrag(const std::vector<std::string>& utf8Paths, unsigned allowedEffects,
                       unsigned* resultEffect) override {
        return win32drop::beginFileDrag(hwnd_, utf8Paths, allowedEffects, resultEffect);
    }
    Window* owner() const { return owner_; }   // 跨窗口拖放：HWND → Window*
    double scaleFactor() const override { return scale_; }
    void setScaleFactor(float scale) override {
        if (scale > 0.f && std::fabs(scale - static_cast<float>(scale_)) > 1e-3f) {
            scale_ = scale;
            shadowNeedsPaint_ = true;
        }
    }
    Point screenPosition() const override;
    Rect frameGeometry() const override;
    bool isMinimized() const override { return hwnd_ && IsIconic(hwnd_) != FALSE; }

    // ---- 无边框 ----
    void setFrameless(bool on) override;
    bool isFrameless() const override { return frameless_; }
    void setFrameBorder(WindowFrameBorder border) override;
    bool hasNativeFrameBorder() const override { return nativeBorderApplied_; }
    void applyDwmChrome();
    // 不变式自愈：无边框窗口的客户区必须与窗口矩形完全重合。任何原因（DWM 过渡、
    // 切换虚拟桌面、系统重算非客户区）把它缩进一圈，内容就会整体偏移、四角被窗口圆角
    // 裁掉，随后的坐标换算也全部失准。每次激活与大小时异步校一次，代价是一次 GetClientRect。
    void ensureClientMatchesWindow();
    void startSystemMove() override;
    void toggleMaximize() override;
    bool isMaximized() const override { return hwnd_ && IsZoomed(hwnd_) != FALSE; }
    int windowCornerRadius() const override {
        // Windows 11 的 DWM 圆角约 8 个逻辑像素；最大化/贴边时系统会把圆角压成直角。
        // 只有 DWMWA_WINDOW_CORNER_PREFERENCE 真正生效时才认为系统圆角存在，
        // 避免在 Win10 上把方角窗口误当圆角。
        if (popupWindow_ || !nativeRoundCorner_ || !hwnd_ || IsZoomed(hwnd_)) return 0;
        return 8;
    }
    void minimize() override;
    void setResizable(bool on) override;
    void setMaximizable(bool on) override;
    void setTitleBarDoubleClickEnabled(bool on) override;
    void setAcrylicBackdrop(bool on, float opacity) override;
    bool nativeAcrylicActive() const override;
    void setBackdropBlur(bool on, float radiusDp, float tintOpacity) override;
    ImageRef backdropImage() const override { return backdropImage_; }
    Rect backdropScreenRect() const override { return backdropScreenRect_; }
    void setCaptionButtonRects(const Rect& minimize, const Rect& maximize, const Rect& close) override {
        capMin_ = minimize;
        capMax_ = maximize;
        capClose_ = close;
    }
    void setCaptionBarRect(const Rect& bar) override { capBar_ = bar; }
    void setCaptionInteractiveRects(const std::vector<Rect>& rects) override {
        if (capInteractive_ == rects) return;  // paint 里每次都会重报，别每次都动 vector
        capInteractive_ = rects;
    }
    // 实测结论：DefWindowProc 不会因为 NCHITTEST 报了 HTZOOM / HTREDUCE / HTCLOSE
    // 就替我们点按钮（WS_POPUP 窗口没有系统标题栏，它没有那套 NC 按钮状态机）。
    // 这三个值只服务于 Windows 11 Snap Layouts 的悬停探测。
    // 所以点击动作由内核里的 TitleBar 自己做，这里只负责把消息翻译过去。
    bool systemHandlesCaptionButtons() const override { return false; }

    // ---- 抬头窗（拖拽跟手物） ----
    // 置顶 + 不激活 + 点击穿透 + 整体 alpha。用 WS_EX_LAYERED + LWA_ALPHA 做整体不透明度：
    // 逐像素 alpha 需要在 UpdateLayeredWindow 里自备预乘位图，这里没必要。
    void setHeadsUp(float alpha) override;
    void setNoActivate(bool on) override;
    void setModalOwner(WindowImpl* owner) override;
    void setInputEnabled(bool on) override;
    void configurePopup(WindowImpl* owner, bool activate) override;
    void configurePopupShadow(bool enabled, int paddingPx, int radiusDp) override;
    void dismissFromShadow();
    // 整体不透明度（0..1）：拖拽时把跟手真窗压暗，好让底下的落点箭头透上来。
    // 走 WS_EX_LAYERED + LWA_ALPHA，逐像素 alpha 用不着 —— 这里只是把整扇窗压淡。
    void setOpacity(float alpha) override;

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

private:
    void paintWith(HDC dc, bool externalPrint = false);
    void presentLayered();
    // 外投影伴生分层窗：只画卡片外圈阴影，不参与命中/内容布局。
    void ensureShadowWindow();
    void destroyShadowWindow();
    void positionShadowWindow();
    void updateShadowLayer();
    Color frameThemeColor() const;
    // 焦点在"要输入法的控件"上就打开 IME，离开了就把上下文摘掉（否则打字会被输入法吞走）
    void syncIme();
    // 换屏检测：比对 MonitorFromWindow。force=true 时无条件上报（启动时用）。
    void notifyMonitorChanged(bool force);
    // 固定窗口/禁止最大化时同步 GWL_STYLE 并刷新非客户区
    void applyWindowCapabilities();
    // 应用 Acrylic 背景与整体透明度
    void applyAcrylic();
    void applyWindowOpacity();
    void applyAccentBlur();
    // Win11 原生 Acrylic：非分层窗口 + DirectComposition 透明呈现
    bool enableNativeAcrylic();
    void disableNativeAcrylic(bool removeNorideredir);
    bool presentNativeAcrylic();
    bool ensureNativeAcrylicPresenter();
    // WS_EX_NOREDIRECTIONBITMAP 只能在创建窗口时指定，运行期 SetWindowLongPtr 会返回
    // ERROR_INVALID_PARAMETER；切换 Acrylic 模式时按需重建 HWND 并保留样式/位置/标题/图标。
    bool recreateWindowForAcrylic(bool noRedirection);
    // 抓取窗口背后的桌面 → 降采样 → 三次盒式模糊，生成高斯模糊底图
    void captureBackdrop();
    void refreshBackdropIfOutside();
    static constexpr UINT_PTR kBackdropTimerId = 0x4E5A;

    Window* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    std::wstring title_ = L"NakedUI";
    std::unique_ptr<Win32Automation> automation_;
    double scale_ = 1.0;
    // 上一次"确定归属"的显示器：换屏判定只比这个句柄（拖动窗口时
    // WM_WINDOWPOSCHANGED 每帧都来，不能每次都枚举显示器）
    HMONITOR lastMonitor_ = nullptr;
    win32::ScreenTarget target_;
    Renderer renderer_;
    DisplayList list_;  // 跨帧复用，避免每帧重新分配指令数组
    bool trackingLeave_ = false;
    // 本窗口是否真的调过 OleInitialize 并成功（成功后析构要配对 OleUninitialize）
    bool oleInitialized_ = false;
    bool ncTracking_ = false;   // 非客户区（最大化按钮）的 TME_NONCLIENT 已在等离开通知
    wchar_t pendingHighSurrogate_ = 0;
    HIMC savedIme_ = nullptr;
    bool imeDetached_ = false;
    // 关键：用**标准窗口样式**建窗，不是 WS_POPUP。
    //
    // 早期版本用 WS_POPUP 让客户区天生铺满，代价是系统不再把它当"可最大化的普通窗口"对待：
    // 没有最大化/还原/最小化的 DWM 过渡动画，没有窗口阴影，任务栏预览与 Alt+Tab 的观感也不同。
    // 这几条都是 WS_POPUP 的既定行为，改参数是绕不过去的。
    //
    // 现在的做法与 qwindowkit 一致：保留 WS_OVERLAPPEDWINDOW（含 WS_CAPTION），
    // 只在 WM_NCCALCSIZE 里把客户区顶边拉回原始值——等于整块吃掉系统标题栏，
    // 但左右下三边的可缩放边框、阴影、阴影过渡、Snap、动画全部原样保留。
    static constexpr DWORD kInitialStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;

    bool popupWindow_ = false;
    bool popupActivate_ = true;
    // 独立顶层弹窗的外投影层：卡片窗尺寸 = 内容尺寸，投影画在这扇位于卡片下方
    // 的伴生分层窗里；它不可激活、不进入内容布局，点击阴影会收起弹窗。
    HWND shadowHwnd_ = nullptr;
    win32::ScreenTarget shadowTarget_;
    DisplayList shadowList_;
    bool popupShadowEnabled_ = false;
    int popupShadowPad_ = 0;
    int popupShadowRadiusDp_ = 0;
    bool shadowNeedsPaint_ = true;
    float shadowLastReveal_ = -1.f;
    bool frameless_ = true;
    bool resizable_ = true;
    bool maximizable_ = true;
    bool titleBarDoubleClick_ = true;
    bool acrylic_ = false;
    bool modalInputBlocked_ = false;
    bool restoreNativeInput_ = true;
    bool nativeModalOwned_ = false;
    float acrylicOpacity_ = 0.88f;
    float windowOpacity_ = 1.f;
    int lastLayeredAlpha_ = -1;
    bool nativeBackdropApplied_ = false;
    bool acrylicNative_ = false;
    bool suppressDestroyQuit_ = false;
    std::unique_ptr<win32::DcompPresenter> acrylicPresenter_;
    bool backdropBlur_ = false;
    float backdropRadiusDp_ = 28.f;
    float backdropTintOpacity_ = 0.60f;
    ImageRef backdropImage_;
    Rect backdropScreenRect_;
    Point lastBackdropOrigin_{INT_MIN, INT_MIN};
    size_t lastBackdropHash_ = 0;
    bool backdropRefreshPending_ = false;
    WindowFrameBorder frameBorder_ = WindowFrameBorder::Client;
    bool nativeBorderApplied_ = false;
    bool nativeRoundCorner_ = false;
    Color lastFrameColor_{};
    // 自绘标题栏的三个系统按钮（客户区坐标），NCHITTEST 用
    Rect capMin_;
    Rect capMax_;
    Rect capClose_;
    // 整条标题栏（客户区坐标）。标题栏里点在这块、又不在按钮或插槽控件上 → HTCAPTION，
    // 系统拖动/双击最大化/贴边吸附都回来了。
    Rect capBar_;
    // 标题栏插槽里的可交互控件（客户区坐标）→ HTCLIENT。
    // 这些矩形必须从 caption 区里挖出来，否则子控件的鼠标消息全被 HTCAPTION 吃掉。
    std::vector<Rect> capInteractive_;

    // 窗口图标缓存（setIcon 生成，析构/重复设置时销毁）
    HICON bigIcon_ = nullptr;
    HICON smallIcon_ = nullptr;
};

constexpr const wchar_t* kPopupShadowClass = L"NakedUI.PopupShadow";

LRESULT CALLBACK popupShadowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* impl = reinterpret_cast<Win32WindowImpl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        if (impl) impl->dismissFromShadow();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ensurePopupShadowClass() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = 0;
    wc.lpfnWndProc = popupShadowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kPopupShadowClass;
    RegisterClassExW(&wc);
    registered = true;
}

void ensureWindowClass() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = Win32WindowImpl::wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);
    registered = true;
}

Win32WindowImpl::Win32WindowImpl(Window* owner) : owner_(owner) {
    ensureWindowClass();
    const std::wstring title = L"NakedUI";
    hwnd_ = CreateWindowExW(0, kWindowClass, title.c_str(), kInitialStyle, CW_USEDEFAULT,
                            CW_USEDEFAULT, 900, 600, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (hwnd_) {
        // 接受"从资源管理器拖文件进来"：不设这个，WM_DROPFILES 根本不会来。
        // 这条在 OLE 拖放可用时是冗余的，但必须留着 —— 它是 RegisterDragDrop 失败时
        // 唯一的兜底（没有悬停反馈，至少文件还能拖进来）。
        DragAcceptFiles(hwnd_, TRUE);

        // OLE 拖放的前置：线程必须是 STA。已经有 OLE 时 OleInitialize 返回 S_FALSE，
        // 这种情况**同样**要配对 OleUninitialize（引用计数），所以用 SUCCEEDED 判。
        // 失败（线程已被别人初始化成 MTA）就不注册，退化成 WM_DROPFILES。
        const HRESULT hrOle = ::OleInitialize(nullptr);
        if (SUCCEEDED(hrOle)) {
            oleInitialized_ = true;
            win32drop::install(hwnd_, owner_);  // 失败也不影响其它功能
        }

        const GetDpiForWindowFn getDpi = resolveGetDpiForWindow();
        const UINT dpi = getDpi ? getDpi(hwnd_) : GetDeviceCaps(GetDC(hwnd_), LOGPIXELSX);
        scale_ = static_cast<double>(dpi) / 96.0;
        // 创建完立刻定窗口外观：不能等 setFrameless(true)，那是 no-op（默认就是无边框）
        applyDwmChrome();
    }
}

Win32WindowImpl::~Win32WindowImpl() {
    automation_.reset();
    destroyShadowWindow();
    if (hwnd_) {
        // 顺序：先吊销拖放目标，再销毁窗口。反过来的话 RegisterDragDrop 持有的
        // 那个引用会挂在已销毁的窗口上，进程退出时容易崩在 COM 的清理里。
        win32drop::uninstall(hwnd_);
    }
    if (hwnd_ && IsWindow(hwnd_)) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
    if (bigIcon_) DestroyIcon(bigIcon_);
    if (smallIcon_) DestroyIcon(smallIcon_);
    bigIcon_ = nullptr;
    smallIcon_ = nullptr;
    if (oleInitialized_) {
        ::OleUninitialize();
        oleInitialized_ = false;
    }
}

void Win32WindowImpl::setTitle(const std::string& title) {
    title_ = toWide(title);
    if (hwnd_) SetWindowTextW(hwnd_, title_.c_str());
}

// 预乘 BGRA(0xAARRGGBB) → 直通 BGRA(0xAARRGGBB)。HICON 的 32bpp 色图要直通值。
static uint32_t unpremulBgra(uint32_t p) {
    const uint32_t a = (p >> 24) & 0xffu;
    if (a == 0) return 0;
    if (a == 255) return p;
    const uint32_t r = (p >> 16) & 0xffu;
    const uint32_t g = (p >> 8) & 0xffu;
    const uint32_t b = p & 0xffu;
    const auto straight = [a](uint32_t c) -> uint32_t {
        return std::min(255u, (c * 255u + a / 2u) / a);
    };
    return (a << 24) | (straight(r) << 16) | (straight(g) << 8) | straight(b);
}

// 把 ImageRef 缩放到 px×px（物理像素，Box 采样）并生成 HICON。失败返回 nullptr。
static HICON makeIconFromImage(const ImageRef& img, int px) {
    if (!img || px <= 0) return nullptr;
    const Bitmap scaled = Bitmap::fromImage(img).scaled(px, px, ImageQuality::Box);
    if (!scaled.valid()) return nullptr;

    // 32 位 top-down DIB，填直通 BGRA
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = px;
    bmi.bmiHeader.biHeight = -px;   // 负数 = top-down，直接按行顺序填
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hbmColor = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmColor) return nullptr;
    auto* dst = static_cast<uint32_t*>(bits);
    const uint32_t* src = scaled.pixels();
    const size_t count = static_cast<size_t>(px) * px;
    for (size_t i = 0; i < count; ++i) dst[i] = unpremulBgra(src[i]);

    // 单色 AND 掩码：全 0（视为不透明），实际透明度交给 32bpp 的 alpha 通道
    std::vector<BYTE> maskBuf((count + 7u) / 8u, 0);
    HBITMAP hbmMask = CreateBitmap(px, px, 1, 1, maskBuf.data());

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hbmMask;
    ii.hbmColor = hbmColor;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(hbmColor);
    if (hbmMask) DeleteObject(hbmMask);
    return icon;
}

void Win32WindowImpl::setIcon(const ImageRef& icon) {
    if (!hwnd_) return;
    // 当前 DPI 下的大/小图标目标尺寸（物理像素）
    UINT dpi = 96;
    if (const GetDpiForWindowFn getDpi = resolveGetDpiForWindow()) dpi = getDpi(hwnd_);
    int bigPx = GetSystemMetrics(SM_CXICON);
    int smallPx = GetSystemMetrics(SM_CXSMICON);
    if (dpi != 96) {
        bigPx = static_cast<int>(std::lround(bigPx * dpi / 96.0));
        smallPx = static_cast<int>(std::lround(smallPx * dpi / 96.0));
    }

    HICON newBig = nullptr;
    HICON newSmall = nullptr;
    if (icon) {
        newBig = makeIconFromImage(icon, bigPx);
        newSmall = makeIconFromImage(icon, smallPx);
        if (newBig) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(newBig));
        if (newSmall) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(newSmall));
    } else {
        // 清除：传 0 让窗口回到系统默认图标
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, 0);
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, 0);
    }

    if (bigIcon_) DestroyIcon(bigIcon_);
    if (smallIcon_) DestroyIcon(smallIcon_);
    bigIcon_ = newBig;
    smallIcon_ = newSmall;
}


void Win32WindowImpl::show() {
    if (!hwnd_) return;
    if (popupWindow_) {
        // 分层弹窗先在隐藏状态抓背景并完整画一帧（透明底 + 模糊底图 + 内容），
        // 再用 UpdateLayeredWindow 上屏；这样首帧就是完整毛玻璃面板，不会闪白/闪黑。
        if (backdropBlur_) captureBackdrop();
        positionShadowWindow();
        paintWith(nullptr, false);
        if (shadowHwnd_) ShowWindow(shadowHwnd_, SW_SHOWNOACTIVATE);
        ShowWindow(hwnd_, popupActivate_ ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE);
        // 阴影层永远紧贴在卡片窗正下方，不能盖住卡片内容。
        if (shadowHwnd_) {
            SetWindowPos(shadowHwnd_, hwnd_, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (popupActivate_) {
            SetForegroundWindow(hwnd_);
            SetFocus(hwnd_);
        }
        return;
    }
    // 上屏前先把样式与 DWM 外观"重申"一遍：窗口第一次显示时系统会用自己的默认值
    // 初始化非客户区与窗口外观（圆角 ROUND、可见边框 1px、caption 位），
    // 构造期设过的东西会被盖掉。幂等调用，重复执行没有副作用。
    if (acrylic_ && supportsWin11NativeAcrylic() && !nativeAcrylicActive()) {
        if (enableNativeAcrylic()) {
            applyDwmChrome();
            applyWindowOpacity();
            applyAccentBlur();
        }
    }
    setFrameless(frameless_);
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    applyDwmChrome();
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (backdropBlur_) captureBackdrop();
    UpdateWindow(hwnd_);
}

void Win32WindowImpl::hide() {
    if (shadowHwnd_) ShowWindow(shadowHwnd_, SW_HIDE);
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

void Win32WindowImpl::close() {
    if (hwnd_) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

void Win32WindowImpl::setClientSize(const Size& size) {
    if (!hwnd_ || size.w <= 0 || size.h <= 0) return;
    int w = size.w;
    int h = size.h;
    // 无边框窗口在 WM_NCCALCSIZE 里把客户区铺满整个窗口矩形，客户区尺寸就等于窗口尺寸；
    // 此时再调 AdjustWindowRectEx 会把 WS_CAPTION / 边框厚度重复加一遍（原生 Acrylic 保留
    // WS_CAPTION 后会凭空多出标题栏高度）。
    if (!frameless_) {
        RECT rc{0, 0, size.w, size.h};
        AdjustWindowRectEx(&rc, static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE)), FALSE,
                           static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE)));
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
    }
    SetWindowPos(hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Win32WindowImpl::setFrame(const Rect& frame) {
    if (!hwnd_) return;
    SetWindowPos(hwnd_, nullptr, frame.x, frame.y, frame.w, frame.h, SWP_NOZORDER | SWP_NOACTIVATE);
    if (popupWindow_ && shadowHwnd_) positionShadowWindow();
}

void Win32WindowImpl::setHeadsUp(float alpha) {
    if (!hwnd_) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (alpha < 0.f) {
        ex &= ~static_cast<LONG_PTR>(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        return;
    }
    ex |= WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    // WS_EX_NOACTIVATE 只保证点击不激活；首次上屏还是会抢一次前台，
    // 所以下面 show 之后由调用方用 SWP_NOACTIVATE 摆位（见 Win32WindowImpl::show）。
    const float a = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);
    SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(a * 255.f + 0.5f), LWA_ALPHA);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void Win32WindowImpl::setModalOwner(WindowImpl* owner) {
    if (!hwnd_) return;
    nativeModalOwned_ = owner != nullptr;
    SetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT,
                      reinterpret_cast<LONG_PTR>(owner ? owner->nativeHandle() : nullptr));
    if (owner) {
        const LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_MINIMIZEBOX | WS_MAXIMIZEBOX));
    }
}

void Win32WindowImpl::configurePopup(WindowImpl* owner, bool activate) {
    if (!hwnd_) return;
    popupWindow_ = true;
    popupActivate_ = activate;
    // 弹窗先在默认位置建窗，初始 DPI 通常来自主屏；这里直接对齐 owner 所在屏的缩放，
    // 避免主副屏 DPI 不同时按主屏 scale 计算内容与定位。
    if (owner) {
        const double ownerScale = owner->scaleFactor();
        if (ownerScale > 0.0) scale_ = ownerScale;
    }
    // 独立顶层弹窗：没有系统标题栏/缩放边框，不出现在任务栏/Alt+Tab；
    // owner HWND 保证它始终压在所属主窗口之上，并随 owner 一起最小化/销毁。
    LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    style &= ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                                    WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER | WS_DLGFRAME);
    style |= WS_POPUP | WS_CLIPCHILDREN;
    SetWindowLongPtrW(hwnd_, GWL_STYLE, style);

    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED | WS_EX_TOOLWINDOW;
    ex &= ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
    if (activate) ex &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
    else ex |= WS_EX_NOACTIVATE;
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    SetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT,
                      reinterpret_cast<LONG_PTR>(owner ? owner->nativeHandle() : nullptr));
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // 去掉 Win11 给顶层窗补画的系统外边框/圆角：弹窗的圆角、描边、投影全由自绘层负责。
    applyDwmChrome();
}

void Win32WindowImpl::configurePopupShadow(bool enabled, int paddingPx, int radiusDp) {
    if (!popupWindow_ || !hwnd_) return;
    const int pad = std::max(0, paddingPx);
    const int radius = std::max(0, radiusDp);
    const bool on = enabled && pad > 0;
    const bool changed = on != popupShadowEnabled_ || pad != popupShadowPad_ || radius != popupShadowRadiusDp_;
    popupShadowEnabled_ = on;
    popupShadowPad_ = pad;
    popupShadowRadiusDp_ = radius;
    if (changed) shadowNeedsPaint_ = true;
    if (on) {
        if (!shadowHwnd_) ensureShadowWindow();
        if (shadowHwnd_) positionShadowWindow();
    } else {
        destroyShadowWindow();
    }
}

void Win32WindowImpl::ensureShadowWindow() {
    if (!hwnd_ || popupShadowPad_ <= 0) return;
    if (shadowHwnd_ && IsWindow(shadowHwnd_)) return;
    ensurePopupShadowClass();
    const HWND ownerHwnd = reinterpret_cast<HWND>(GetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT));
    shadowHwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kPopupShadowClass, L"",
                                  WS_POPUP, CW_USEDEFAULT, CW_USEDEFAULT, 1, 1, ownerHwnd, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    if (shadowHwnd_) {
        SetWindowLongPtrW(shadowHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    }
    shadowNeedsPaint_ = true;
}

void Win32WindowImpl::destroyShadowWindow() {
    if (shadowHwnd_ && IsWindow(shadowHwnd_)) {
        SetWindowLongPtrW(shadowHwnd_, GWLP_USERDATA, 0);
        DestroyWindow(shadowHwnd_);
    }
    shadowHwnd_ = nullptr;
    shadowNeedsPaint_ = true;
}

void Win32WindowImpl::positionShadowWindow() {
    if (!shadowHwnd_ || !hwnd_ || popupShadowPad_ <= 0) return;
    const Rect frame = frameGeometry();
    if (frame.w <= 0 || frame.h <= 0) return;
    const int pad = popupShadowPad_;
    // 始终插在卡片窗正下方；两者同属 owner 主窗，不会盖住卡片。
    SetWindowPos(shadowHwnd_, hwnd_, frame.x - pad, frame.y - pad, frame.w + pad * 2, frame.h + pad * 2,
                 SWP_NOACTIVATE);
}

void Win32WindowImpl::dismissFromShadow() {
    if (!owner_ || !owner_->isPopup()) return;
    owner_->frameClose();
}

// 把投影图层中"卡片圆角轮廓内部"清成透明：投影只留在卡片外圈，
// 圆角缺口处不会透出一块实心暗色。factor 为清除强度（1=全清）。
static void clearRoundedCardArea(void* bits, int width, int height, int x0, int y0, int cw, int ch,
                                 float radiusPx, float revealScale = 1.f, float originX = 0.f,
                                 float originY = 0.f) {
    if (!bits || width <= 0 || height <= 0 || cw <= 0 || ch <= 0) return;
    auto* pixels = static_cast<uint32_t*>(bits);
    const float hw = static_cast<float>(cw) * 0.5f;
    const float hh = static_cast<float>(ch) * 0.5f;
    const float r = std::clamp(radiusPx, 0.f, std::min(hw, hh));
    const float cx = static_cast<float>(x0) + hw;
    const float cy = static_cast<float>(y0) + hh;
    const float inv = revealScale > 1e-4f ? 1.f / revealScale : 1.f;
    const int xBegin = std::max(0, x0 - 1);
    const int yBegin = std::max(0, y0 - 1);
    const int xEnd = std::min(width, x0 + cw + 1);
    const int yEnd = std::min(height, y0 + ch + 1);
    for (int y = yBegin; y < yEnd; ++y) {
        const float sy = static_cast<float>(y) + 0.5f;
        const float py = originY + (sy - originY) * inv;
        for (int x = xBegin; x < xEnd; ++x) {
            const float sx = static_cast<float>(x) + 0.5f;
            const float px = originX + (sx - originX) * inv;
            const float qx = std::fabs(px - cx) - (hw - r);
            const float qy = std::fabs(py - cy) - (hh - r);
            const float ox = std::max(qx, 0.f);
            const float oy = std::max(qy, 0.f);
            const float dist = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
            // dist < 0 在卡片内部：完全清掉；边缘留 0.5px 抗锯齿过渡。
            const float inside = std::clamp(0.5f - dist * revealScale, 0.f, 1.f);
            if (inside <= 0.f) continue;
            const float keep = 1.f - inside;
            uint32_t& p = pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            const uint32_t a = (p >> 24) & 0xffu;
            const uint32_t rr = (p >> 16) & 0xffu;
            const uint32_t gg = (p >> 8) & 0xffu;
            const uint32_t bb = p & 0xffu;
            const auto scale = [keep](uint32_t c) { return static_cast<uint32_t>(c * keep + 0.5f); };
            p = (scale(a) << 24) | (scale(rr) << 16) | (scale(gg) << 8) | scale(bb);
        }
    }
}

void Win32WindowImpl::updateShadowLayer() {
    if (!shadowHwnd_ || !popupShadowEnabled_ || !popupShadowPad_ || !owner_) return;
    const Rect frame = frameGeometry();
    const int pad = popupShadowPad_;
    const int sw = frame.w + pad * 2;
    const int sh = frame.h + pad * 2;
    if (sw <= 0 || sh <= 0) return;
    const bool sizeChanged = shadowTarget_.width() != sw || shadowTarget_.height() != sh;
    if (sizeChanged) {
        shadowTarget_.ensure(sw, sh);
        shadowNeedsPaint_ = true;
    }
    const float reveal = std::clamp(owner_->popupReveal(), 0.f, 1.f);
    const bool revealChanged = std::fabs(reveal - shadowLastReveal_) > 1e-4f;
    if (!shadowTarget_.valid() || (!shadowNeedsPaint_ && !sizeChanged && !revealChanged)) return;

    shadowTarget_.clear(0);
    shadowList_.clear();
    DisplayListCanvas shadowCanvas(shadowList_, Rect(0, 0, sw, sh), static_cast<float>(scale_));
    owner_->framePaintPopupShadow(shadowCanvas, Size(sw, sh));
    Surface shadowSurface = shadowTarget_.surface();
    renderer_.render(shadowSurface, shadowList_);
    // 与卡片层同一口径：缩放分级 + 上浮都取自 detail::revealTransform，
    // 这里只把 dp 换成设备像素（阴影层 canvas 就是像素坐标）。
    const Point origin = owner_->popupRevealOrigin();
    const float sc = static_cast<float>(scale_);
    const detail::RevealTransform rt = detail::revealTransform(
        reveal, static_cast<int>(static_cast<float>(std::max(frame.w, frame.h)) / std::max(0.01f, sc)),
        Rect(0, 0, frame.w, frame.h), origin);
    clearRoundedCardArea(shadowTarget_.bits(), sw, sh, pad, pad, frame.w, frame.h,
                         static_cast<float>(popupShadowRadiusDp_) * sc, rt.scale,
                         static_cast<float>(pad + origin.x) + rt.liftX * sc,
                         static_cast<float>(pad + origin.y) + rt.liftY * sc);

    HDC mem = shadowTarget_.memoryDc();
    HDC screen = GetDC(nullptr);
    if (mem && screen) {
        POINT pos{frame.x - pad, frame.y - pad};
        SIZE size{sw, sh};
        POINT src{0, 0};
        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;
        UpdateLayeredWindow(shadowHwnd_, screen, &pos, &size, mem, &src, 0, &blend, ULW_ALPHA);
    }
    if (screen) ReleaseDC(nullptr, screen);
    shadowNeedsPaint_ = false;
    shadowLastReveal_ = reveal;
}

void Win32WindowImpl::setInputEnabled(bool on) {
    if (!hwnd_ || modalInputBlocked_ == !on) return;
    modalInputBlocked_ = !on;
    if (!on) {
        restoreNativeInput_ = IsWindowEnabled(hwnd_) != FALSE;
        EnableWindow(hwnd_, FALSE);
    } else if (restoreNativeInput_) {
        EnableWindow(hwnd_, TRUE);
    }
}

void Win32WindowImpl::setNoActivate(bool on) {
    if (!hwnd_) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (on) {
        ex |= WS_EX_NOACTIVATE;
    } else {
        ex &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
    }
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void Win32WindowImpl::setOpacity(float alpha) {
    if (!std::isfinite(alpha)) return;
    windowOpacity_ = std::clamp(alpha, 0.f, 1.f);
    applyWindowOpacity();
}

void Win32WindowImpl::applyWindowOpacity() {
    if (!hwnd_) return;
    // 原生 Acrylic 不能用 WS_EX_LAYERED 整窗 alpha（会触发 WCA 回退并让文字一起变透明）；
    // 背景透明度由像素 alpha + DComp 合成负责。只有显式 setOpacity（拖拽跟手等）才分层。
    const bool nativeAcrylic = nativeAcrylicActive();
    // 原生 Acrylic 下任何 WS_EX_LAYERED 都会让系统材质与透明合成失效，因此忽略
    // setOpacity 的整窗 alpha（消失/拖拽跟手请用像素透明度或动画），保证文字不透明；
    // 关闭原生 Acrylic 后 applyWindowOpacity 会恢复用户设定的 windowOpacity_。
    const float a = nativeAcrylic ? 1.f : windowOpacity_ * (acrylic_ ? acrylicOpacity_ : 1.f);
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (a >= 0.999f) {
        // 回到不透明：把 LAYERED 摘掉，交给 DWM 正常合成（圆角/阴影不受影响）
        if (ex & WS_EX_LAYERED) {
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        lastLayeredAlpha_ = -1;
        return;
    }
    if (!(ex & WS_EX_LAYERED)) {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        lastLayeredAlpha_ = -1;
    }
    const int alpha = static_cast<int>(a * 255.f + 0.5f);
    if (lastLayeredAlpha_ != alpha &&
        SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha), LWA_ALPHA)) lastLayeredAlpha_ = alpha;
}

void Win32WindowImpl::centerOnScreen() {
    if (!hwnd_) return;
    RECT rc{};
    GetWindowRect(hwnd_, &rc);
    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    const int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2;
    const int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h) / 2;
    SetWindowPos(hwnd_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Win32WindowImpl::invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Win32WindowImpl::setFrameBorder(WindowFrameBorder border) {
    frameBorder_ = border;
    applyDwmChrome();
}

Color Win32WindowImpl::frameThemeColor() const {
    // 系统边框（DWMWA_BORDER_COLOR）永远取窗口描边色：客户区自绘边框已让到窗口边缘，
    // 若这里仍用窗口底色，最外圈就会被系统涂成底色，看起来像"边框没到边缘、外面还有一圈"。
    return owner_->theme().windowFrame;
}

// 初始化、显示和激活窗口时都重申 DWM 外观。
void Win32WindowImpl::applyDwmChrome() {
    if (!hwnd_) return;

    // 动态取函数指针：不链接 dwmapi.lib，Win10 上也不会因为缺符号起不来。
    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static DwmSetWindowAttributeFn setAttr = []() -> DwmSetWindowAttributeFn {
        HMODULE lib = LoadLibraryW(L"dwmapi.dll");
        if (!lib) return nullptr;
        // 先转 void* 再转函数指针：避免 -Wcast-function-type 警告
        void* proc = reinterpret_cast<void*>(GetProcAddress(lib, "DwmSetWindowAttribute"));
        return reinterpret_cast<DwmSetWindowAttributeFn>(proc);
    }();
    if (!setAttr) return;

    // 圆角：保留 Win11 原生圆角。客户区虽然铺满了整个窗口，但 DWM 圆角只作用在
    // 窗口外轮廓上，被切掉的是窗口四角那几个像素 —— 那正是 Windows 原生窗口该有的样子。
    // 标题栏和 body 同属一个客户区，一起被裁，不会再出现"标题栏直角、下方面板圆角"的错位。
    const DWORD kCornerPreference = 33;   // DWMWA_WINDOW_CORNER_PREFERENCE
    const int roundCorner = 2;            // DWMWCP_ROUND
    const int noRoundCorner = 1;          // DWMWCP_DONOTROUND
    nativeRoundCorner_ = false;
    if (popupWindow_) {
        // 独立弹窗自带透明圆角/阴影层，不让 DWM 再按窗口矩形补一圈系统圆角与外框。
        setAttr(hwnd_, kCornerPreference, &noRoundCorner, sizeof(noRoundCorner));
        const DWORD kNcRenderingPolicy = 2;  // DWMWA_NCRENDERING_POLICY
        const int ncDisabled = 1;            // DWMNCRP_DISABLED
        setAttr(hwnd_, kNcRenderingPolicy, &ncDisabled, sizeof(ncDisabled));
    } else {
        nativeRoundCorner_ =
            SUCCEEDED(setAttr(hwnd_, kCornerPreference, &roundCorner, sizeof(roundCorner)));
    }

    const DWORD kBorderColor = 34;        // DWMWA_BORDER_COLOR
    DWORD borderColor = 0xFFFFFFFE;       // DWMWA_COLOR_NONE
    if (!popupWindow_ && frameBorder_ != WindowFrameBorder::None && owner_) {
        lastFrameColor_ = frameThemeColor();
        borderColor = RGB(lastFrameColor_.r, lastFrameColor_.g, lastFrameColor_.b);
    }
    const HRESULT borderResult = setAttr(hwnd_, kBorderColor, &borderColor, sizeof(borderColor));
    // Client 边框也交给系统最外圈绘制：只有系统属性不可用（老系统）时才回退到窗口自绘。
    nativeBorderApplied_ = frameBorder_ != WindowFrameBorder::None && SUCCEEDED(borderResult);
    if (popupWindow_) return;  // 弹窗不需要系统 Acrylic/材质，毛玻璃由逐像素底图自己画

    if (acrylic_ || nativeBackdropApplied_) {
        // Windows 11 Acrylic：DWMWA_SYSTEMBACKDROP_TYPE = DWMSBT_TRANSIENTWINDOW (3)
        const DWORD kSystemBackdropType = 38;
        const DWORD kUseImmersiveDarkMode = 20;
        const int acrylicBackdrop = acrylic_ ? 3 : 1; // TRANSIENTWINDOW / NONE
        BOOL darkMode = TRUE;
        if (owner_) {
            const Color bg = owner_->theme().windowBackground;
            const int luma = (bg.r * 77 + bg.g * 150 + bg.b * 29) / 256;
            darkMode = luma < 128 ? TRUE : FALSE;
        }
        setAttr(hwnd_, kUseImmersiveDarkMode, &darkMode, sizeof(darkMode));
        const HRESULT backdropResult = setAttr(hwnd_, kSystemBackdropType, &acrylicBackdrop, sizeof(acrylicBackdrop));
        nativeBackdropApplied_ = acrylic_ && SUCCEEDED(backdropResult);
        if (SUCCEEDED(backdropResult)) {
            // 让系统背景材质铺到整个客户区（否则只在标题栏/边框后面）
            using DwmExtendFrameFn = HRESULT(WINAPI*)(HWND, const RECT*);
            static DwmExtendFrameFn extend = []() -> DwmExtendFrameFn {
                HMODULE lib = LoadLibraryW(L"dwmapi.dll");
                if (!lib) return nullptr;
                void* proc = reinterpret_cast<void*>(GetProcAddress(lib, "DwmExtendFrameIntoClientArea"));
                return reinterpret_cast<DwmExtendFrameFn>(proc);
            }();
            if (extend) {
                const RECT margins = acrylic_ ? RECT{-1, -1, -1, -1} : RECT{0, 0, 0, 0};
                extend(hwnd_, &margins);
            }
        }
    }
}

void Win32WindowImpl::ensureClientMatchesWindow() {
    if (!hwnd_ || !frameless_ || IsIconic(hwnd_)) return;
    // 客户区现在应当与窗口矩形完全一致（NCCALCSIZE 全放行，不再扣边框）。
    // 一旦不一致，说明客户区没跟着样式变过来 —— 内容会被裁掉一圈或缩在角落里。
    // 最大化时窗口矩形被系统外扩到屏幕外、客户区等于工作区，两者本来就不等，跳过。
    if (IsZoomed(hwnd_)) return;
    RECT wr{}, cr{};
    if (!GetWindowRect(hwnd_, &wr) || !GetClientRect(hwnd_, &cr)) return;
    const int ww = wr.right - wr.left;
    const int wh = wr.bottom - wr.top;
    if (ww <= 0 || wh <= 0) return;
    if (cr.right == ww && cr.bottom == wh) return;
    SetWindowPos(hwnd_, nullptr, 0, 0, ww, wh,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (owner_) owner_->invalidateAll();
}

// ---------------------------------------------------------------- 无边框窗口
//
// 做法是"客户区铺满 + 只把四周窄边报成边框"：
//   1. 样式换成 WS_POPUP|WS_THICKFRAME（THICKFRAME 必须留，系统的缩放/吸附/最大化过渡全靠它）
//   2. WM_NCCALCSIZE 返回 0，让客户区覆盖整个窗口 → 没有系统标题栏
//   3. WM_NCHITTEST 只把四周 6dp 报成 HTLEFT/HTTOP…，其余一律 HTCLIENT
//      → 自绘标题栏仍然收得到鼠标事件，拖动由我们主动调 startSystemMove()
// 这三步组合的好处：Aero Snap、贴边、双击最大化、高 DPI 缩放全都不用自己实现。
void Win32WindowImpl::setFrameless(bool on) {
    if (!hwnd_) return;
    frameless_ = on;
    if (popupWindow_) return;  // 弹窗固定 WS_POPUP，不能被普通窗口样式覆盖

    const LONG_PTR oldStyle = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    LONG_PTR style = oldStyle;
    if (on) {
        // 标准样式，只靠 WM_NCCALCSIZE 吃掉标题栏。不换成 WS_POPUP：那样会失去
        // 最大化/最小化动画、窗口阴影与吸附过渡（都是系统按样式决定的）。
        style |= WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    } else {
        style |= WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    }
    // 原生 Acrylic 期间保留 WS_CAPTION（DWM 靠它识别标准窗口框架并播放最小化/最大化动画），
    // 只去掉触发系统自绘标题栏按钮的 WS_SYSMENU；WS_MINIMIZEBOX 必须保留，Windows 任务栏
    // “再次点击活动窗口按钮最小化”依赖它，单独保留不会画出系统按钮。
    // WS_MAXIMIZEBOX 单独保留同样不会画出系统按钮，却能让 WM_NCHITTEST 返回 HTMAXBUTTON
    // 的按钮正常唤起 Win11 Snap Layouts 浮层。
    if (acrylicNative_) style &= ~static_cast<LONG_PTR>(WS_SYSMENU);
    // 固定窗口：去掉可拖拽边框与最大化盒；setFrameless 在 show() 会重新执行，所以每次都要按当前能力裁剪
    if (!resizable_) style &= ~WS_THICKFRAME;
    if (!resizable_ || !maximizable_) style &= ~WS_MAXIMIZEBOX;
    if (nativeModalOwned_) style &= ~WS_MINIMIZEBOX;

    if (style != oldStyle) {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style);
        // 样式变了但窗口矩形没变：让非客户区重算，并保持客户区尺寸不变
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        SetWindowPos(hwnd_, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    applyDwmChrome();

    // 强制整窗重画：只 InvalidateRect 的话，DWM 可能沿用旧帧的某些区域
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (owner_) owner_->invalidateAll();
    RedrawWindow(hwnd_, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_FRAME | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void Win32WindowImpl::startSystemMove() {
    if (!hwnd_) return;
    // 必须先把我们的捕获放掉，否则系统拖动循环拿不到鼠标
    ReleaseCapture();
    // 交给系统：自带吸附/贴边/多屏处理，比手工 SetWindowPos 稳得多
    SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
}

void Win32WindowImpl::toggleMaximize() {
    if (!hwnd_) return;
    if (!resizable_ || !maximizable_) return;
    ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
}

void Win32WindowImpl::minimize() {
    if (hwnd_) ShowWindow(hwnd_, SW_MINIMIZE);
}

void Win32WindowImpl::applyWindowCapabilities() {
    if (!hwnd_ || popupWindow_) return;
    LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    if (resizable_) style |= WS_THICKFRAME;
    else style &= ~WS_THICKFRAME;
    if (resizable_ && maximizable_) style |= WS_MAXIMIZEBOX;
    else style &= ~WS_MAXIMIZEBOX;
    // 原生 Acrylic 窗口保留 WS_CAPTION 与 WS_MINIMIZEBOX，仅隐藏触发系统标题栏按钮的 WS_SYSMENU；
    // WS_MINIMIZEBOX 不能去掉，否则任务栏再次点击当前窗口按钮不会最小化。
    // 可最大化时保留 WS_MAXIMIZEBOX，以便自绘最大化按钮仍能唤起系统 Snap Layouts 浮层。
    if (acrylicNative_) style &= ~static_cast<LONG_PTR>(WS_SYSMENU);
    SetWindowLongPtrW(hwnd_, GWL_STYLE, style);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void Win32WindowImpl::setResizable(bool on) {
    if (resizable_ == on) return;
    resizable_ = on;
    applyWindowCapabilities();
}

void Win32WindowImpl::setMaximizable(bool on) {
    if (maximizable_ == on) return;
    maximizable_ = on;
    applyWindowCapabilities();
}

void Win32WindowImpl::setTitleBarDoubleClickEnabled(bool on) {
    titleBarDoubleClick_ = on;
}

bool Win32WindowImpl::recreateWindowForAcrylic(bool noRedirection) {
    if (!hwnd_ || popupWindow_ || !IsWindow(hwnd_)) return false;
    const LONG_PTR currentEx = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    const bool hasNoRedir = (currentEx & static_cast<LONG_PTR>(WS_EX_NOREDIRECTIONBITMAP)) != 0;
    if (hasNoRedir == noRedirection) return true;

    HWND oldHwnd = hwnd_;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    GetWindowPlacement(oldHwnd, &wp);
    const bool wasVisible = IsWindowVisible(oldHwnd) != FALSE;
    const bool wasMaximized = IsZoomed(oldHwnd) != FALSE;
    RECT rc{};
    GetWindowRect(oldHwnd, &rc);
    if (wasMaximized || wp.showCmd == SW_SHOWMAXIMIZED) rc = wp.rcNormalPosition;
    const int width = std::max(1, static_cast<int>(rc.right - rc.left));
    const int height = std::max(1, static_cast<int>(rc.bottom - rc.top));

    const LONG_PTR oldStyle = GetWindowLongPtrW(oldHwnd, GWL_STYLE);
    DWORD style = static_cast<DWORD>(oldStyle & ~static_cast<LONG_PTR>(WS_VISIBLE));
    LONG_PTR ex = currentEx;
    ex &= ~(static_cast<LONG_PTR>(WS_EX_LAYERED) | static_cast<LONG_PTR>(WS_EX_NOREDIRECTIONBITMAP));
    if (noRedirection) {
        ex |= static_cast<LONG_PTR>(WS_EX_NOREDIRECTIONBITMAP);
        // DirectComposition 透明表面会让系统非客户区的标题栏按钮透过半透明自绘标题栏露出“重影”。
        // 保留 WS_CAPTION 与 WS_MINIMIZEBOX 以维持标准窗口框架、最小化/最大化系统动画及
        // 任务栏“再次点击活动窗口按钮最小化”；只去掉 WS_SYSMENU，避免系统自绘标题栏按钮重影。
        // WS_MAXIMIZEBOX 单独保留不会重影且能保留 Win11 Snap Layouts。
        // 自绘标题栏按钮仍然通过 ShowWindow(SW_MINIMIZE / SW_MAXIMIZE) 驱动窗口。
        style |= static_cast<DWORD>(WS_CAPTION);
        style &= ~static_cast<DWORD>(WS_SYSMENU);
        if (!nativeModalOwned_) style |= static_cast<DWORD>(WS_MINIMIZEBOX);
        else style &= ~static_cast<DWORD>(WS_MINIMIZEBOX);
        if (resizable_ && maximizable_) style |= static_cast<DWORD>(WS_MAXIMIZEBOX);
        else style &= ~static_cast<DWORD>(WS_MAXIMIZEBOX);
    } else {
        style |= static_cast<DWORD>(WS_CAPTION | WS_SYSMENU);
        if (!nativeModalOwned_) style |= static_cast<DWORD>(WS_MINIMIZEBOX);
        if (resizable_ && maximizable_) style |= static_cast<DWORD>(WS_MAXIMIZEBOX);
    }

    HWND ownerHwnd = GetWindow(oldHwnd, GW_OWNER);
    const bool wasForeground = GetForegroundWindow() == oldHwnd;

    // 旧窗口先解绑拖放与 UIA，避免销毁时把新建窗口的状态一起带走。
    win32drop::uninstall(oldHwnd);
    automation_.reset();
    SetWindowLongPtrW(oldHwnd, GWLP_USERDATA, 0);
    hwnd_ = nullptr;

    HWND fresh = CreateWindowExW(static_cast<DWORD>(ex), kWindowClass, title_.c_str(), style, rc.left, rc.top,
                                 width, height, ownerHwnd, nullptr, GetModuleHandleW(nullptr), this);
    if (!fresh) {
        hwnd_ = oldHwnd;
        SetWindowLongPtrW(oldHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        win32drop::install(oldHwnd, owner_);
        return false;
    }
    hwnd_ = fresh;

    // 旧窗口销毁期间抑制 PostQuitMessage，否则应用消息循环会被提前退出。
    suppressDestroyQuit_ = true;
    DestroyWindow(oldHwnd);
    suppressDestroyQuit_ = false;

    DragAcceptFiles(hwnd_, TRUE);
    win32drop::install(hwnd_, owner_);
    if (bigIcon_) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon_));
    if (smallIcon_) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon_));

    const GetDpiForWindowFn getDpi = resolveGetDpiForWindow();
    if (getDpi) {
        const UINT dpi = getDpi(hwnd_);
        if (dpi > 0) scale_ = static_cast<double>(dpi) / 96.0;
    }
    lastMonitor_ = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    savedIme_ = nullptr;
    imeDetached_ = false;
    lastLayeredAlpha_ = -1;

    if (wasVisible) {
        ShowWindow(hwnd_, wasMaximized ? SW_SHOWMAXIMIZED : SW_SHOWNA);
        if (wasForeground) SetForegroundWindow(hwnd_);
    }
    return true;
}

bool Win32WindowImpl::ensureNativeAcrylicPresenter() {
    if (acrylicPresenter_ && acrylicPresenter_->valid()) return true;
    auto presenter = std::make_unique<win32::DcompPresenter>();
    if (!presenter->initialize(hwnd_)) return false;
    acrylicPresenter_ = std::move(presenter);
    return true;
}

bool Win32WindowImpl::enableNativeAcrylic() {
    if (!hwnd_ || popupWindow_ || !supportsWin11NativeAcrylic()) return false;
    // 非分层窗口 + DComp 透明交换链：透明像素由 DWM 的 Acrylic 材质填充。
    // WS_EX_NOREDIRECTIONBITMAP 必须建窗时带，运行期切不了，所以先按需重建 HWND。
    if (!recreateWindowForAcrylic(true)) return false;
    if (!ensureNativeAcrylicPresenter()) {
        recreateWindowForAcrylic(false);
        return false;
    }
    lastLayeredAlpha_ = -1;
    acrylicNative_ = true;
    return true;
}

void Win32WindowImpl::disableNativeAcrylic(bool removeNorideredir) {
    acrylicNative_ = false;
    acrylicPresenter_.reset();
    if (removeNorideredir) recreateWindowForAcrylic(false);
}

bool Win32WindowImpl::nativeAcrylicActive() const {
    return acrylic_ && !popupWindow_ && acrylicNative_ && acrylicPresenter_ && acrylicPresenter_->valid();
}

bool Win32WindowImpl::presentNativeAcrylic() {
    if (!nativeAcrylicActive()) return false;
    Surface surface = target_.surface();
    if (acrylicPresenter_->present(surface)) return true;
    // 设备丢失/交换链失效：重建一次；仍失败就退回旧路径，至少不让窗口黑屏。
    acrylicPresenter_.reset();
    if (ensureNativeAcrylicPresenter()) {
        surface = target_.surface();
        if (acrylicPresenter_->present(surface)) return true;
    }
    disableNativeAcrylic(true);
    applyDwmChrome();
    applyWindowOpacity();
    applyAccentBlur();
    if (owner_) owner_->invalidateAll();
    InvalidateRect(hwnd_, nullptr, FALSE);
    return false;
}

void Win32WindowImpl::setAcrylicBackdrop(bool on, float opacity) {
    if (!std::isfinite(opacity)) return;
    const float alpha = std::clamp(opacity, 0.25f, 1.f);
    if (acrylic_ == on && acrylicOpacity_ == alpha) return;
    const bool wasNative = acrylicNative_;
    acrylic_ = on;
    acrylicOpacity_ = alpha;

    if (on && !popupWindow_ && supportsWin11NativeAcrylic() && enableNativeAcrylic()) {
        applyDwmChrome();
        applyWindowOpacity();
        applyAccentBlur();
        if (owner_) owner_->invalidateAll();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (wasNative) disableNativeAcrylic(true);
    applyAcrylic();
    if (owner_) owner_->invalidateAll();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Win32WindowImpl::applyAcrylic() {
    if (!hwnd_) return;
    applyWindowOpacity();
    applyDwmChrome();
    applyAccentBlur();
}

// Win10/11 通用的背景模糊（SetWindowCompositionAttribute）：与 WS_EX_LAYERED 整窗 alpha
// 配合，即使系统不支持 DWMWA_SYSTEMBACKDROP_TYPE 也能得到毛玻璃效果。
void Win32WindowImpl::setBackdropBlur(bool on, float radiusDp, float tintOpacity) {
    if (!hwnd_) return;
    backdropBlur_ = on;
    backdropRadiusDp_ = radiusDp;
    backdropTintOpacity_ = tintOpacity;
    if (on) {
        // 捕获窗口及周围的缓存区域，300ms 刷新一次桌面变化。
        if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
            SetTimer(hwnd_, kBackdropTimerId, 300, nullptr);
            captureBackdrop();
        }
    } else {
        KillTimer(hwnd_, kBackdropTimerId);
        backdropImage_.reset();
        lastBackdropHash_ = 0;
        if (owner_) owner_->invalidateAll();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Win32WindowImpl::captureBackdrop() {
    if (!hwnd_ || !backdropBlur_ || IsIconic(hwnd_)) return;
    if (!popupWindow_ && !IsWindowVisible(hwnd_)) return;
    const Rect desktop(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                       GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
    RECT client{};
    GetClientRect(hwnd_, &client);
    const Point origin = screenPosition();
    // 在窗体四周保留卷积采样与短距离移动的余量。
    const int padding = static_cast<int>(std::ceil(std::max(96.f, backdropRadiusDp_ * 3.f) * scale_));
    const Rect capture = Rect(origin.x, origin.y, client.right, client.bottom)
        .adjusted(-padding, -padding, -padding, -padding).intersected(desktop);
    const int vx = capture.x;
    const int vy = capture.y;
    const int vw = capture.w;
    const int vh = capture.h;
    if (vw < 8 || vh < 8) return;
    constexpr int kDown = 8;
    const int sw = (vw + kDown - 1) / kDown;
    const int sh = (vh + kDown - 1) / kDown;

    HDC screen = GetDC(nullptr);
    if (!screen) return;
    HDC mem = CreateCompatibleDC(screen);
    if (!mem) {
        ReleaseDC(nullptr, screen);
        return;
    }
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = vw;
    bmi.bmiHeader.biHeight = -vh;  // 自上而下
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(mem, dib);

    // 抓屏瞬间把本窗口从捕获流里排除，抓完立刻恢复，避免影响用户截屏
    using SetAffinityFn = BOOL(WINAPI*)(HWND, DWORD);
    static SetAffinityFn setAffinity = []() -> SetAffinityFn {
        HMODULE lib = LoadLibraryW(L"user32.dll");
        if (!lib) return nullptr;
        void* proc = reinterpret_cast<void*>(GetProcAddress(lib, "SetWindowDisplayAffinity"));
        return reinterpret_cast<SetAffinityFn>(proc);
    }();
    DWORD savedAffinity = 0;
    const bool canRestore = GetWindowDisplayAffinity(hwnd_, &savedAffinity) != FALSE;
    const bool layered = (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    const bool hidden = !IsWindowVisible(hwnd_);
    // 隐藏的弹窗还没上屏，本身不会出现在 BitBlt 结果里，不需要（也不能）临时排除捕获。
    const bool excluded = hidden ? true
                                 : (canRestore || !layered) && setAffinity &&
                                       (savedAffinity == 0x00000011u ||
                                        setAffinity(hwnd_, 0x00000011u /* WDA_EXCLUDEFROMCAPTURE */));
    const BOOL copied = excluded && BitBlt(mem, 0, 0, vw, vh, screen, vx, vy, SRCCOPY);
    if (!hidden && excluded && savedAffinity != 0x00000011u) setAffinity(hwnd_, savedAffinity);

    SelectObject(mem, oldBmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    if (!copied) {
        DeleteObject(dib);
        return;
    }

    const uint32_t* src = static_cast<const uint32_t*>(bits);
    std::vector<uint32_t> small(static_cast<size_t>(sw) * sh);
    for (int sy = 0; sy < sh; ++sy) {
        const int y0 = sy * kDown;
        const int y1 = std::min(vh, y0 + kDown);
        for (int sx = 0; sx < sw; ++sx) {
            const int x0 = sx * kDown;
            const int x1 = std::min(vw, x0 + kDown);
            unsigned red = 0, green = 0, blue = 0;
            for (int y = y0; y < y1; ++y) {
                const uint32_t* row = src + static_cast<size_t>(y) * vw;
                for (int x = x0; x < x1; ++x) {
                    const uint32_t pixel = row[x];
                    red += (pixel >> 16) & 255u;
                    green += (pixel >> 8) & 255u;
                    blue += pixel & 255u;
                }
            }
            const auto count = static_cast<unsigned>((y1 - y0) * (x1 - x0));
            small[static_cast<size_t>(sy) * sw + sx] =
                0xFF000000u | ((red / count) << 16) | ((green / count) << 8) | (blue / count);
        }
    }
    DeleteObject(dib);

    // 三次盒式模糊近似高斯
    const int radius = std::clamp(
        static_cast<int>(std::lround(backdropRadiusDp_ * scale_ / kDown)), 1, 32);
    // 静态桌面只比较采样结果。模糊半径或抓取区域变化时重新计算。
    size_t hash = static_cast<size_t>(1469598103934665603ull);
    for (uint32_t pixel : small) hash = (hash ^ pixel) * static_cast<size_t>(1099511628211ull);
    hash = (hash ^ static_cast<size_t>(radius)) * static_cast<size_t>(1099511628211ull);
    if (hash == lastBackdropHash_ && backdropImage_ && backdropScreenRect_ == capture) return;

    std::vector<uint32_t> tmp(small.size());
    auto boxPassH = [&](const std::vector<uint32_t>& in, std::vector<uint32_t>& out, int r) {
        for (int y = 0; y < sh; ++y) {
            const uint32_t* row = in.data() + static_cast<size_t>(y) * sw;
            uint32_t* dst = out.data() + static_cast<size_t>(y) * sw;
            int sumR = 0, sumG = 0, sumB = 0, cnt = 0;
            for (int x = 0; x <= std::min(sw - 1, r); ++x) {
                const uint32_t p = row[x];
                sumB += p & 0xFF; sumG += (p >> 8) & 0xFF; sumR += (p >> 16) & 0xFF;
                ++cnt;
            }
            for (int x = 0; x < sw; ++x) {
                dst[x] = 0xFF000000u | (static_cast<uint32_t>(sumR / cnt) << 16) |
                         (static_cast<uint32_t>(sumG / cnt) << 8) | static_cast<uint32_t>(sumB / cnt);
                const int add = x + r + 1;
                if (add < sw) {
                    const uint32_t p = row[add];
                    sumB += p & 0xFF; sumG += (p >> 8) & 0xFF; sumR += (p >> 16) & 0xFF;
                    ++cnt;
                }
                const int rem = x - r;
                if (rem >= 0) {
                    const uint32_t p = row[rem];
                    sumB -= p & 0xFF; sumG -= (p >> 8) & 0xFF; sumR -= (p >> 16) & 0xFF;
                    --cnt;
                }
            }
        }
    };
    auto boxPassV = [&](const std::vector<uint32_t>& in, std::vector<uint32_t>& out, int r) {
        for (int x = 0; x < sw; ++x) {
            int sumR = 0, sumG = 0, sumB = 0, cnt = 0;
            for (int y = 0; y <= std::min(sh - 1, r); ++y) {
                const uint32_t p = in[static_cast<size_t>(y) * sw + x];
                sumB += p & 0xFF; sumG += (p >> 8) & 0xFF; sumR += (p >> 16) & 0xFF;
                ++cnt;
            }
            for (int y = 0; y < sh; ++y) {
                out[static_cast<size_t>(y) * sw + x] =
                    0xFF000000u | (static_cast<uint32_t>(sumR / cnt) << 16) |
                    (static_cast<uint32_t>(sumG / cnt) << 8) | static_cast<uint32_t>(sumB / cnt);
                const int add = y + r + 1;
                if (add < sh) {
                    const uint32_t p = in[static_cast<size_t>(add) * sw + x];
                    sumB += p & 0xFF; sumG += (p >> 8) & 0xFF; sumR += (p >> 16) & 0xFF;
                    ++cnt;
                }
                const int rem = y - r;
                if (rem >= 0) {
                    const uint32_t p = in[static_cast<size_t>(rem) * sw + x];
                    sumB -= p & 0xFF; sumG -= (p >> 8) & 0xFF; sumR -= (p >> 16) & 0xFF;
                    --cnt;
                }
            }
        }
    };
    for (int pass = 0; pass < 3; ++pass) {
        boxPassH(small, tmp, radius);
        boxPassV(tmp, small, radius);
    }

    lastBackdropHash_ = hash;

    auto img = std::make_shared<ImageData>();
    img->width = sw;
    img->height = sh;
    img->pixels = std::move(small);
    backdropImage_ = std::move(img);
    backdropScreenRect_ = capture;
    lastBackdropOrigin_ = origin;
    if (owner_) {
        owner_->invalidateAll();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Win32WindowImpl::refreshBackdropIfOutside() {
    if (!backdropBlur_ || backdropRefreshPending_ || !IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return;
    RECT client{};
    GetClientRect(hwnd_, &client);
    const Point origin = screenPosition();
    const Rect desktop(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                       GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
    const Rect visible = Rect(origin.x, origin.y, client.right, client.bottom).intersected(desktop);
    if (!visible.isEmpty() && (!backdropImage_ || !backdropScreenRect_.contains(visible))) {
        backdropRefreshPending_ = PostMessageW(hwnd_, WM_APP + 13, 0, 0) != FALSE;
    }
}

void Win32WindowImpl::applyAccentBlur() {
    if (!hwnd_) return;
    using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, void*);
    static SetWindowCompositionAttributeFn setComposition = []() -> SetWindowCompositionAttributeFn {
        HMODULE lib = LoadLibraryW(L"user32.dll");
        if (!lib) return nullptr;
        void* proc = reinterpret_cast<void*>(GetProcAddress(lib, "SetWindowCompositionAttribute"));
        return reinterpret_cast<SetWindowCompositionAttributeFn>(proc);
    }();
    if (!setComposition) return;
    struct AccentPolicy {
        int AccentState;
        int AccentFlags;
        DWORD GradientColor;
        int AnimationId;
    };
    struct WcaData {
        DWORD Attribute;
        void* Data;
        SIZE_T SizeOfData;
    };
    AccentPolicy policy{};
    const bool layered = (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    // Win11 原生材质优先；旧系统或整窗 alpha 使用 Accent 退回路径。
    // 原生 Acrylic 已由 DWM 材质负责，必须把 Accent 置 0，避免叠加两层模糊。
    policy.AccentState =
        acrylic_ && !nativeAcrylicActive() && (!nativeBackdropApplied_ || layered) ? 4 : 0;
    policy.AccentFlags = 2;          // draw all borders
    policy.GradientColor = 0x9914110F;  // AABBGGRR：深色底（主题 0x0F1114），alpha 0x99
    WcaData data{19 /*WCA_ACCENT_POLICY*/, &policy, sizeof(policy)};
    setComposition(hwnd_, &data);
}

void Win32WindowImpl::invalidateRect(const Rect& r) {
    if (!hwnd_ || r.isEmpty()) return;
    RECT rc{r.left(), r.top(), r.right(), r.bottom()};
    InvalidateRect(hwnd_, &rc, FALSE);
}

Rect Win32WindowImpl::frameGeometry() const {
    RECT bounds{};
    if (!hwnd_ || !GetWindowRect(hwnd_, &bounds)) return {};
    return Rect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
}

Point Win32WindowImpl::screenPosition() const {
    if (!hwnd_) return Point(0, 0);
    POINT pt{0, 0};
    ClientToScreen(hwnd_, &pt);
    return Point(pt.x, pt.y);
}

void Win32WindowImpl::paintWith(HDC dc, bool externalPrint) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right;
    const int h = rc.bottom;
    if (w <= 0 || h <= 0) return;

    const bool resized = (target_.width() != w || target_.height() != h);
    target_.ensure(w, h);
    if (!target_.valid()) return;

    // 主题换了要重设 DWM 边框色，否则窗口边缘会留一圈上一套主题的颜色
    if (frameBorder_ != WindowFrameBorder::None && owner_) {
        const Color color = frameThemeColor();
        if (color != lastFrameColor_) applyDwmChrome();
    }

    // 上屏缓冲被重建过（尺寸变化）→ 里面全是垃圾，必须整窗重画
    if (resized) owner_->invalidateAll();

    // 帧协议：先由窗口定下本帧脏区（tile 对齐），再记录指令、只光栅化这些区域
    const bool full = owner_->beginFrame(Size(w, h));
    const std::vector<Rect>& regions = owner_->frameDirtyRects();
    const bool nativeAcrylic = nativeAcrylicActive();

    Surface surface = target_.surface();
    list_.clear();
    DisplayListCanvas canvas(list_, Rect(0, 0, w, h), static_cast<float>(scale_));
    auto* trace = externalPrint ? nullptr : presentTraceStream();
    LARGE_INTEGER before{};
    if (trace) QueryPerformanceCounter(&before);
    owner_->framePaint(canvas, Size(w, h));
    if (popupWindow_) {
        // 分层弹窗每帧整块重画并透明清底：圆角/阴影/面板缩小后不能残留上一帧像素。
        // 弹窗尺寸小（普通 200~500 px），整帧光栅 + UpdateLayeredWindow 成本可控。
        target_.clear(0);
        renderer_.render(surface, list_);
        presentLayered();
        // 外投影面积与位置只由卡片框决定：放在卡片之后画/上屏，
        // UpdateLayeredWindow 只提交伴生阴影窗，不影响卡片窗尺寸。
        updateShadowLayer();
    } else {
        // Acrylic 透明背景：重绘区域必须从透明底重新合成，否则半透明底色会在
        // 旧像素上反复叠加，alpha 越来越不透明。
        if (nativeAcrylic) {
            if (full) {
                target_.clear(0);
            } else if (!regions.empty()) {
                target_.clearRects(regions, 0);
            }
        }
        renderer_.render(surface, list_, regions);
        if (nativeAcrylic && !externalPrint && presentNativeAcrylic()) {
            // 已提交到 DirectComposition 交换链，不用再 BitBlt 到窗口 DC。
        } else if (full) {
            target_.present(dc, w, h);
        } else {
            target_.present(dc, regions);
        }
    }
    if (trace) {
        LARGE_INTEGER after{};
        QueryPerformanceCounter(&after);
        const auto write = [&](const Rect& r) {
            *trace << before.QuadPart << ',' << after.QuadPart << ','
                   << reinterpret_cast<std::uintptr_t>(hwnd_) << ','
                   << r.x << ',' << r.y << ',' << r.w << ',' << r.h << '\n';
        };
        if (full) write(Rect(0, 0, w, h));
        else for (const auto& r : regions) write(r);
        trace->flush();
    }
    owner_->endFrame();
    syncIme();
}

void Win32WindowImpl::presentLayered() {
    if (!hwnd_ || !popupWindow_ || !target_.valid()) return;
    HDC mem = target_.memoryDc();
    HDC screen = GetDC(nullptr);
    if (!mem || !screen) {
        if (screen) ReleaseDC(nullptr, screen);
        return;
    }
    POINT pos{0, 0};
    ClientToScreen(hwnd_, &pos);
    SIZE size{target_.width(), target_.height()};
    POINT src{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd_, screen, &pos, &size, mem, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

// 换屏检测。只比 HMONITOR 句柄：拖动窗口时 WM_WINDOWPOSCHANGED 每帧都来，
// 所以这里必须"一次判定一条比较"，绝不能顺手枚举显示器或查询 DPI。
// 真正的 DPI 变化由 WM_DPICHANGED 负责，本函数只管"窗口跑到另一块屏上了"。
void Win32WindowImpl::notifyMonitorChanged(bool force) {
    if (!hwnd_) return;
    const HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    if (!mon) return;
    if (!force && mon == lastMonitor_) return;
    lastMonitor_ = mon;

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return;

    const RECT& r = mi.rcMonitor;
    const float scale = dpiScaleForMonitor(mon, static_cast<float>(scale_));

    const int index = platformScreenIndexAtPoint(r.left + (r.right - r.left) / 2,
                                                 r.top + (r.bottom - r.top) / 2);
    const Rect screenRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    owner_->frameScreenChanged(index, screenRect, scale, owner_->frameGeometry());
}

void Win32WindowImpl::syncIme() {
    if (!hwnd_) return;
    // 只有"输入法光标矩形非空"的控件才需要 IME。
    // 焦点落在按钮/列表上时把输入法上下文摘掉，
    // 否则中文输入法会先吃掉按键（发一串 WM_IME_*），控件根本收不到字符。
    const bool want = !owner_->imeCaretRect().isEmpty();
    if (want == !imeDetached_) return;
    if (!want) {
        savedIme_ = ImmAssociateContext(hwnd_, nullptr);
        imeDetached_ = true;
    } else {
        ImmAssociateContext(hwnd_, savedIme_);
        savedIme_ = nullptr;
        imeDetached_ = false;
    }
}

LRESULT CALLBACK Win32WindowImpl::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Win32WindowImpl* self = reinterpret_cast<Win32WindowImpl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<Win32WindowImpl*>(cs->lpCreateParams);
        if (!self) return FALSE;
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }

    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);


    switch (msg) {
    case WM_GETOBJECT:
        if (Win32Automation::handlesObject(lp)) {
            if (!self->automation_) self->automation_ = std::make_unique<Win32Automation>(hwnd, *self->owner_);
            return self->automation_->provider(wp, lp);
        }
        break;

    case kAutomationDispatch:
        if (self->automation_) self->automation_->dispatch(wp);
        return 0;

    case kAutomationNotify:
        if (self->automation_) self->automation_->notify();
        return 0;

    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (self->automation_) self->automation_->focusChanged();
        break;

    case WM_ERASEBKGND:
        return 1;

    // 无边框：整块吃掉系统非客户区，客户区 = 整个窗口矩形。
    //
    // 与 qwindowkit 的做法一致，但比 v1.11 更彻底：
    //   v1.11 先让 DefWindowProc 算一遍再加回顶边，结果左右下三边仍被扣掉了
    //   frameBorderThickness（实测 inset L9 T1 R9 B8），于是客户区比窗口小一圈，
    //   右下各露出 9px 非客户区色带 —— 那就是"切窗口后一圈白边"和
    //   "最大化后与屏幕边缘留一条缝"的直接原因，也让 body 比标题栏窄 9px，
    //   形成标题栏下方那道台阶。
    //
    // 现在的做法：不调 DefWindowProc，直接让客户区铺满窗口矩形。
    // 阴影、阴影过渡、最大化/最小化动画、Snap、DWM 圆角全部与客户区大小无关
    // （它们由 WS_OVERLAPPEDWINDOW + DWM 提供），所以一条都不会丢。
    //
    // 最大化时必须重算：系统把最大化窗口的矩形外扩了一个 frame 宽度到屏幕外，
    // 直接铺满会让内容超出工作区。这里直接对齐显示器工作区（屏幕坐标），
    // 于是最大化后正好占满可用区域、不盖住任务栏、也不留缝。
    case WM_NCCALCSIZE: {
        if (!self->frameless_) break;
        if (!wp) {
            // wParam == FALSE：lParam 是一个 RECT，必须返回 0
            return 0;
        }
        auto* params = reinterpret_cast<LPNCCALCSIZE_PARAMS>(lp);
        if (IsZoomed(hwnd)) {
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                params->rgrc[0] = mi.rcWork;
            }
        }
        // 非最大化：保持系统传入的窗口矩形不动，客户区 100% 铺满。
        return 0;
    }

    // 只负责三件事：把自绘标题栏上的三个系统按钮报成真实角色（Windows 11 的
    // Snap Layouts 只在 NCHITTEST 返回 HTMAXBUTTON 时才会弹出贴靠浮窗）；
    // 标题栏的空白处报 HTCAPTION（系统自带的拖动/双击最大化/贴边就都回来了）；
    // 其余一律交给 DefWindowProc —— 左右下的可缩放边框现在由系统自己维护，
    // 我们再手算一遍只会和真实的非客户区打架。
    case WM_NCHITTEST: {
        if (self->popupWindow_) return HTCLIENT;
        if (!self->frameless_) break;

        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);

        const auto hitRect = [&](const Rect& r) {
            return !r.isEmpty() && pt.x >= r.x && pt.x < r.right() && pt.y >= r.y && pt.y < r.bottom();
        };
        // 三个窗口按钮报 HTCLIENT —— 它们和标题栏插槽里的控件是同一类东西。
        //
        // 以前这里报 HTREDUCE/HTZOOM/HTCLOSE，鼠标在按钮上走的是 WM_NC* 非客户区路径。
        // 那条路径上系统不替本窗口执行动作（动作仍由内核 TitleBar 做），代价却是：
        // 我们得把 NC 消息手工翻译成 framePointer、手工 SetCapture、手工申请
        // TME_NONCLIENT 的离开通知、还得单独处理 NC 侧被系统"双击化"的第二次按下。
        // 每个环节都多一次往返，表现就是标题栏按钮永远比客户区按钮慢半拍；
        // 更糟的是每加一个新的标题栏按钮都要把这套翻译再补一遍。
        //
        // 统一报 HTCLIENT 后，窗口按钮与普通控件共用同一条
        // WM_MOUSEMOVE / WM_LBUTTONDOWN / WM_LBUTTONUP 路径，悬停、按下、连点、
        // 重绘时序天然一致，以后不需要再为任何按钮单独修一次。
        //
        // 唯一代价：Windows 11 的 Snap Layouts 悬停浮窗依赖 HTMAXBUTTON，这里不再触发。
        // 需要的话在 TitleBar 内自己做悬停浮层（位置和外观反而完全可控）。
        // 最大化按钮单独报 HTMAXBUTTON：这是 Windows 11 Snap Layouts 悬停浮窗
        // 唯一的开关（系统只认这一个 hit code）。按下仍然由自己处理（见
        // WM_NCLBUTTONDOWN 分支），悬停也靠转发 WM_NCMOUSEMOVE 回到客户区绘制路径，
        // 所以不会退回"按钮慢半拍"的老问题。最小化与关闭继续报 HTCLIENT。
        if (hitRect(self->capMax_)) {
            return (self->resizable_ && self->maximizable_) ? HTMAXBUTTON : HTCLIENT;
        }
        if (hitRect(self->capMin_) || hitRect(self->capClose_)) return HTCLIENT;

        // 插槽里的控件是普通客户区控件，必须报 HTCLIENT 抢在 HTCAPTION 前面。
        // 顺序不能反：HTCAPTION 的判定在后面，一旦先命中，插槽里的按钮就永远收不到鼠标。
        for (const Rect& r : self->capInteractive_) {
            if (hitRect(r)) return HTCLIENT;
        }

        // 可缩放边框必须自己报。
        // v1.12 之前客户区比窗口小一圈、留着系统的非客户区，DefWindowProc 的 NCHITTEST
        // 能算出 HTLEFT/HTTOP 这些值；现在客户区铺满整个窗口，非客户区是零，
        // 它只会一路返回 HTCLIENT —— 窗口就再也拖不动大小了（实测确认）。
        // 宽度取 SM_CXSIZEFRAME + SM_CXPADDEDBORDER，和系统原生窗口的手感一致。
        // 放在按钮/插槽之后：三个窗口按钮贴着右上角，不能让缩放区把它们吃掉。
        if (self->resizable_ && !IsZoomed(hwnd)) {
            const int fw = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            const int fh = GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            RECT crc{};
            GetClientRect(hwnd, &crc);
            const bool onLeft = pt.x < fw;
            const bool onRight = pt.x >= crc.right - fw;
            const bool onTop = pt.y < fh;
            const bool onBottom = pt.y >= crc.bottom - fh;
            if (onTop && onLeft) return HTTOPLEFT;
            if (onTop && onRight) return HTTOPRIGHT;
            if (onBottom && onLeft) return HTBOTTOMLEFT;
            if (onBottom && onRight) return HTBOTTOMRIGHT;
            if (onLeft) return HTLEFT;
            if (onRight) return HTRIGHT;
            if (onTop) return HTTOP;
            if (onBottom) return HTBOTTOM;
        }

        // 标题栏空白区：交给系统的 caption 拖动，双击最大化、贴边吸附都原生可用。
        // 用整条标题栏矩形判定；拿不到时退回按钮高度（兼容没调 setCaptionBarRect 的旧布局）。
        if (!self->capBar_.isEmpty()) {
            if (hitRect(self->capBar_)) return HTCAPTION;
        } else if (!self->capMin_.isEmpty() && pt.y >= 0 && pt.y < self->capMin_.bottom()) {
            // 旧布局没有标题栏矩形才走整条顶部兜底；一旦报了 capBar_，就必须严格限定在
            // 标题栏自己的矩形内。否则多列布局（手风琴边栏 + 右侧标题栏）里，整个窗口顶部
            // 这一条都会被当成 HTCAPTION，压在左侧手风琴头部的折叠键上就点不动了。
            return HTCAPTION;
        }

        return HTCLIENT;
    }

    // 这里**故意不处理**任何 WM_NC* 鼠标消息。
    //
    // v1.13 及以前，标题栏三个窗口按钮在 NCHITTEST 里报 HTREDUCE/HTZOOM/HTCLOSE，
    // 于是鼠标落在按钮上走的是非客户区路径，需要在下面手工翻译成 framePointer、
    // 手工 SetCapture、手工申请 TME_NONCLIENT、还得额外处理被系统"双击化"的第二下。
    // 这带来两个长期问题：一是每个环节都比客户区多一次往返，按钮永远慢半拍；
    // 二是每新增一个标题栏按钮就得把整套翻译再补一遍。
    //
    // 现在按钮一律报 HTCLIENT（见上面的 NCHITTEST），鼠标消息全部走客户区
    // WM_MOUSEMOVE / WM_LBUTTONDOWN / WM_LBUTTONUP，与普通控件同一条路径：
    // 悬停、按下、连点、重绘时序天然一致，也不会再有"某个按钮要单独修"的情况。
    // 非客户区现在只剩标题栏空白（HTCAPTION）和四周缩放边，都由系统自己处理。
    //
    // 但"由系统自己处理"有个副作用：最顶上一段标题栏和四周缩放边走的是
    // WM_NCLBUTTONDOWN，根本不经过 Window::framePointer，于是浮层（下拉菜单、
    // 组面板）的"点外部就收起"在这里失效 —— 点标题栏时菜单会一直挂着。
    // 所以这两类非客户区按下要在这里补一刀：先收浮层，再照旧交给系统拖动/缩放。
    case WM_NCLBUTTONDOWN: {
        if (self->owner_) self->owner_->dismissAllPopups();
        if (self->owner_) self->owner_->dismissAllOverlays();
        // 最大化按钮现在报 HTMAXBUTTON（为了 Snap 浮窗），按下就走到了非客户区。
        // 动作仍归自己：交给 DefWindowProc 会由内核再最大化一次，和自绘标题栏
        // 的按钮逻辑各干一遍（表现为图标状态与时序都对不上）。
        if ((wp & 0xFFFF) == HTMAXBUTTON) {
            if (self->resizable_ && self->maximizable_ && self->owner_)
                self->owner_->toggleMaximize();
            return 0;
        }
        break;   // 其余非客户区：拖动、缩放、双击最大化交给系统
    }
    case WM_NCLBUTTONDBLCLK: {
        if (self->owner_) self->owner_->dismissAllPopups();
        if (self->owner_) self->owner_->dismissAllOverlays();
        // 固定窗口 / 禁止最大化 / 明确禁用标题栏双击：吞掉双击，避免 DefWindowProc 最大化或还原。
        if (!self->resizable_ || !self->maximizable_ || !self->titleBarDoubleClick_) return 0;
        break;   // 交给 DefWindowProc：双击最大化
    }
    case WM_NCRBUTTONDOWN:
    case WM_NCMBUTTONDOWN: {
        if (self->owner_) self->owner_->dismissAllPopups();
        if (self->owner_) self->owner_->dismissAllOverlays();
        break;   // 交给 DefWindowProc：拖动、缩放全在那边
    }

    // 最大化按钮变成非客户区后，客户区的 WM_MOUSEMOVE 在它上面就不再来了，
    // 自绘的悬停高亮会卡在"上一次的位置"。这里把非客户区坐标换算回客户区，
    // 补发一条 Move，绘制逻辑仍然只有 framePointer 这一条路径。
    case WM_NCMOUSEMOVE: {
        if (!self->ncTracking_) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE | TME_NONCLIENT;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            self->ncTracking_ = true;
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        if (self->owner_) {
            self->owner_->framePointer(PointerAction::Move, Point(pt.x, pt.y), MouseButton::None, buttonsNow(), 0,
                                       modifiersNow());
        }
        break;   // 系统那边还要维护按钮的非客户区状态，不能吞掉
    }

    case WM_NCMOUSELEAVE: {
        self->ncTracking_ = false;
        if (self->owner_) self->owner_->framePointerLeave();
        break;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        // 系统给的待更新区（露窗、移动）也当作脏区，能省则省
        if (ps.rcPaint.right > ps.rcPaint.left && ps.rcPaint.bottom > ps.rcPaint.top) {
            self->owner_->markDirtyClientRect(Rect::fromLTRB(ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right,
                                                             ps.rcPaint.bottom));
        }
        self->paintWith(dc, false);
        EndPaint(hwnd, &ps);
        return 0;
    }

    // WM_PRINT / WM_PRINTCLIENT 是"把窗口画到别人的 DC 上"（PrintWindow、截图工具、
    // 辅助功能、GPU 合成预览）。这里必须整窗重画：增量脏区只覆盖最近变化的 tile，
    // 画到外部 DC 上会留下上一次的旧像素（截出来的图会"慢一拍"）。
    case WM_PRINTCLIENT: {
        if (!wp) return 0;
        self->owner_->invalidateAll();
        self->paintWith(reinterpret_cast<HDC>(wp), true);
        return 0;
    }

    // 切换激活状态时，DefWindowProc 会重画一遍非客户区（标题栏/边框）。
    // 把 lParam 传 -1 就是"别重画"——这是 MSDN 里 WM_NCACTIVATE 的 lParam 条款，
    // 也是 qwindowkit 的做法。之前没处理这条消息，于是每次 Alt+Tab 回来系统都重刷一圈
    // 浅色边框，看起来就是"切换窗口后仍有白边"。
    case WM_NCACTIVATE:
        return DefWindowProcW(hwnd, WM_NCACTIVATE, wp, -1);

    case WM_ACTIVATE: {
        if (self->owner_) self->owner_->frameActivation(LOWORD(wp) != WA_INACTIVE);
        if (self->popupWindow_) {
            if (LOWORD(wp) == WA_INACTIVE) {
                // 焦点切到弹窗家族之外（其他应用窗口等）时收起整组弹窗；
                // 父弹窗切给子菜单 / 切回 owner 主窗不算外部失活。
                const HWND nextHwnd = reinterpret_cast<HWND>(lp);
                Window* nextWin = nullptr;
                if (nextHwnd && isOwnWindow(nextHwnd)) {
                    auto* nextImpl = reinterpret_cast<Win32WindowImpl*>(
                        GetWindowLongPtrW(nextHwnd, GWLP_USERDATA));
                    if (nextImpl) nextWin = nextImpl->owner();
                }
                Window* family = self->owner_ ? self->owner_->popupFamilyRoot() : nullptr;
                if (self->owner_ && family && (!nextWin || nextWin->popupFamilyRoot() != family)) {
                    self->owner_->dismissAllPopups();
                }
            }
            break;
        }
        // 从别的窗口切回来时 DWM 会把窗口重新套上默认外观（那圈浅色边框就是这么来的）。
        // 每次激活都重新声明一次，代价是一次属性写入，比"偶发白边"划算得多。
        if (self->frameless_ && LOWORD(wp) != WA_INACTIVE) {
            self->applyDwmChrome();
            // 激活是"白边/内容偏移"最常出现的时机：DWM 重套外观时会连带重算非客户区。
            // 异步校一次，避免在激活消息里同步改窗口尺寸。
            PostMessageW(hwnd, WM_APP + 9, 0, 0);
        }
        break;  // 继续交给 DefWindowProc
    }

    case WM_APP + 9: {
        self->ensureClientMatchesWindow();
        return 0;
    }

    case WM_SIZE: {
        const int w = LOWORD(lp);
        const int h = HIWORD(lp);
        if (!self->popupWindow_ && self->owner_) self->owner_->dismissAllPopups();
        if (self->backdropBlur_ && !self->popupWindow_) {
            if (wp == SIZE_MINIMIZED) KillTimer(hwnd, kBackdropTimerId);
            else if (IsWindowVisible(hwnd)) SetTimer(hwnd, kBackdropTimerId, 300, nullptr);
        }
        if (wp != SIZE_MINIMIZED && w > 0 && h > 0) {
            self->owner_->frameResize(Size(w, h));
            InvalidateRect(hwnd, nullptr, FALSE);
            if (self->frameless_) PostMessageW(hwnd, WM_APP + 9, 0, 0);
        }
        return 0;
    }

    case WM_TIMER: {
        if (wp == self->kBackdropTimerId && self->backdropBlur_) {
            self->captureBackdrop();
            return 0;
        }
        break;
    }

    case WM_APP + 13: {
        self->backdropRefreshPending_ = false;
        if (self->backdropBlur_) self->captureBackdrop();
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!self->trackingLeave_) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            self->trackingLeave_ = true;
        }
        self->owner_->framePointer(PointerAction::Move, Point(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)), MouseButton::None,
                                   buttonsNow(), 0, modifiersNow());
        return 0;
    }

    case WM_MOUSELEAVE: {
        self->trackingLeave_ = false;
        self->owner_->framePointerLeave();
        return 0;
    }

    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
        SetFocus(hwnd);
        SetCapture(hwnd);
        const MouseButton button = (msg == WM_LBUTTONDOWN)   ? MouseButton::Left
                                   : (msg == WM_RBUTTONDOWN) ? MouseButton::Right
                                                             : MouseButton::Middle;
        if (self->automation_) self->automation_->focusChanged();
        self->owner_->framePointer(PointerAction::Press, Point(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)), button, buttonsNow(),
                                   0, modifiersNow());
        return 0;
    }

    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        const MouseButton button = (msg == WM_LBUTTONUP)   ? MouseButton::Left
                                   : (msg == WM_RBUTTONUP) ? MouseButton::Right
                                                           : MouseButton::Middle;
        self->owner_->framePointer(PointerAction::Release, Point(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)), button,
                                   buttonsNow(), 0, modifiersNow());
        ReleaseCapture();
        return 0;
    }

    case WM_CAPTURECHANGED: {
        self->owner_->setMouseGrab(nullptr);
        return 0;
    }

    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDBLCLK: {
        // 和 WM_LBUTTONDOWN 一样抢捕获：这有可能被内核退化成一次按下，
        // 若不捕获，按着鼠标移出窗口后抬起就收不到，mouseGrab_ 会一直挂着。
        if (msg == WM_LBUTTONDBLCLK) SetCapture(hwnd);
        const MouseButton button = (msg == WM_LBUTTONDBLCLK) ? MouseButton::Left : MouseButton::Right;
        if (self->automation_) self->automation_->focusChanged();
        self->owner_->framePointer(PointerAction::DoubleClick, Point(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)), button,
                                   buttonsNow(), 0, modifiersNow());
        return 0;
    }

    case WM_MOUSEWHEEL: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        self->owner_->framePointer(PointerAction::Wheel, Point(pt.x, pt.y), MouseButton::None, buttonsNow(),
                                   GET_WHEEL_DELTA_WPARAM(wp), modifiersNow());
        return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (self->automation_) self->automation_->focusChanged();
        self->owner_->frameKeyPress(static_cast<int>(wp), modifiersNow());
        return 0;
    }

    case WM_CHAR: {
        const wchar_t ch = static_cast<wchar_t>(wp);
        if (ch < 0x20 && ch != L'\t') return 0;
        if (ch >= 0xD800 && ch <= 0xDBFF) {
            self->pendingHighSurrogate_ = ch;
            return 0;
        }
        std::wstring w;
        if (self->pendingHighSurrogate_) {
            w.push_back(self->pendingHighSurrogate_);
            w.push_back(ch);
            self->pendingHighSurrogate_ = 0;
        } else {
            w.push_back(ch);
        }
        if (self->automation_) self->automation_->focusChanged();
        self->owner_->frameCharInput(toUtf8(w));
        return 0;
    }

    // ---- 输入法 ----
    // 内核只认 owner_->frameComposition(preedit, commit)；
    // 这里负责把 IMM32 的组合串搬过来，并把候选窗摆到插入光标下面。
    case WM_IME_STARTCOMPOSITION: {
        HIMC himc = ImmGetContext(hwnd);
        if (himc) {
            const Rect caret = self->owner_->imeCaretRect();
            if (!caret.isEmpty()) {
                COMPOSITIONFORM cf{};
                cf.dwStyle = CFS_POINT;
                cf.ptCurrentPos.x = caret.x;
                cf.ptCurrentPos.y = caret.y + caret.h;
                ImmSetCompositionWindow(himc, &cf);
            }
            ImmReleaseContext(hwnd, himc);
        }
        return 0;
    }

    case WM_IME_COMPOSITION: {
        HIMC himc = ImmGetContext(hwnd);
        if (!himc) return 0;

        std::string committed;
        std::string preedit;

        if ((lp & GCS_RESULTSTR) != 0) {
            const int bytes = ImmGetCompositionStringW(himc, GCS_RESULTSTR, nullptr, 0);
            if (bytes > 0) {
                std::wstring w(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                ImmGetCompositionStringW(himc, GCS_RESULTSTR, w.data(), bytes);
                committed = toUtf8(w);
            }
        }
        if ((lp & GCS_COMPSTR) != 0) {
            const int bytes = ImmGetCompositionStringW(himc, GCS_COMPSTR, nullptr, 0);
            if (bytes > 0) {
                std::wstring w(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                ImmGetCompositionStringW(himc, GCS_COMPSTR, w.data(), bytes);
                preedit = toUtf8(w);
            }
        }

        // 组合串内的光标（UTF-16 码元，相对 preedit 起点）。
        // IMM32 把它放在 GCS_CURSORPOS 返回值的低 16 位；拿不到就交给内核按"串尾"处理。
        int cursorUtf16 = -1;
        if ((lp & GCS_CURSORPOS) != 0 && !preedit.empty()) {
            const LONG pos = ImmGetCompositionStringW(himc, GCS_CURSORPOS, nullptr, 0);
            if (pos >= 0) cursorUtf16 = static_cast<int>(static_cast<DWORD>(pos) & 0xFFFFu);
        }

        // 先把内核状态更新掉，再按更新后的插入符摆窗：
        // 组合串内的光标可能被 IME 放在串中间，摆窗必须用"应用之后"的位置，
        // 否则组合框/候选窗总是慢一步（跟着上一次的光标跑）。
        if (!committed.empty()) self->owner_->frameComposition(committed, true);
        self->owner_->frameComposition(preedit, false, cursorUtf16);

        const Rect caret = self->owner_->imeCaretRect();
        if (!caret.isEmpty()) {
            COMPOSITIONFORM cf{};
            cf.dwStyle = CFS_POINT;
            cf.ptCurrentPos.x = caret.x;
            cf.ptCurrentPos.y = caret.y + caret.h;
            ImmSetCompositionWindow(himc, &cf);

            CANDIDATEFORM cand{};
            cand.dwIndex = 0;
            cand.dwStyle = CFS_CANDIDATEPOS;
            cand.ptCurrentPos.x = caret.x;
            cand.ptCurrentPos.y = caret.y + caret.h + 2;
            ImmSetCandidateWindow(himc, &cand);
        }
        ImmReleaseContext(hwnd, himc);
        return 0;
    }

    case WM_IME_ENDCOMPOSITION: {
        self->owner_->frameComposition(std::string(), false);
        return 0;
    }

    case WM_IME_SETCONTEXT: {
        // 组合串由我们自己画（控件里的预输入框），别让系统再画一遍；
        // 候选窗留给系统（CANDIDATEPOS 已经摆到光标下面）。
        lp &= ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            SetCursor(cursorFor(self->owner_->frameCursorAt(Point(pt.x, pt.y))));
            return TRUE;
        }
        break;
    }

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        const Size logical = self->owner_->minimumWindowSize();
        const int minW = std::max(1, static_cast<int>(logical.w * self->scale_));
        const int minH = std::max(1, static_cast<int>(logical.h * self->scale_));
        if (self->frameless_) {
            // 无边框客户区与窗口矩形一致，最小跟踪尺寸不需要再叠加标题栏/边框。
            mmi->ptMinTrackSize.x = minW;
            mmi->ptMinTrackSize.y = minH;
        } else {
            RECT rc{0, 0, minW, minH};
            AdjustWindowRectEx(&rc, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE,
                               static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
            mmi->ptMinTrackSize.x = rc.right - rc.left;
            mmi->ptMinTrackSize.y = rc.bottom - rc.top;
        }

        // 无边框：最大化必须正好落在工作区（否则会盖住/露出任务栏）
        if (self->frameless_) {
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
                mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
                mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
                mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
            }
        }
        return 0;
    }

    case WM_DPICHANGED: {
        self->scale_ = static_cast<double>(HIWORD(wp)) / 96.0;
        Rect suggested;
        auto* rc = reinterpret_cast<RECT*>(lp);
        if (rc) {
            suggested = Rect(rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top);
            SetWindowPos(hwnd, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // 换屏通常伴随 DPI 变化：先把"现在是哪块屏"记下来，免得后面那条
        // WINDOWPOSCHANGED 又报一次换屏（同一件事通知两遍，宿主会重建两遍位图）
        self->notifyMonitorChanged(false);
        self->owner_->frameDpiChanged(static_cast<float>(self->scale_), suggested);
        if (self->popupWindow_) {
            // 弹窗跟着系统建议矩形缩放后，内容几何与阴影伴生窗也要按新 DPI 同步。
            self->shadowNeedsPaint_ = true;
            self->positionShadowWindow();
        }
        return 0;
    }

    // 显示器热插拔 / 分辨率变化：不改变窗口尺寸，但要告诉控件"现在在哪块屏、多大"
    case WM_DISPLAYCHANGE: {
        self->notifyMonitorChanged(false);
        break;   // 继续交给 DefWindowProc（系统要重排桌面）
    }

    // 拖动/跨屏移动：只做一次 HMONITOR 比较，别的什么都不干
    case WM_WINDOWPOSCHANGED: {
        const auto* winPos = reinterpret_cast<const WINDOWPOS*>(lp);
        if (!self->popupWindow_ && self->owner_ && winPos &&
            (winPos->flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE)) {
            self->owner_->dismissAllPopups();
        }
        self->notifyMonitorChanged(false);
        self->refreshBackdropIfOutside();
        // 底图按屏幕坐标对齐：窗口移动时用同一份缓存重新采样。
        if (self->backdropBlur_ && self->owner_ && self->backdropImage_) {
            const Point org = self->screenPosition();
            if (org.x != self->lastBackdropOrigin_.x || org.y != self->lastBackdropOrigin_.y) {
                self->lastBackdropOrigin_ = org;
                self->owner_->invalidateAll();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        break;
    }

    case WM_CLOSE: {
        self->owner_->frameClose();
        return 0;
    }

    // 首次上屏：把"当前在哪块屏"记下来（lastMonitor_ 是空的，这一下必然上报一次），
    // 之后才谈得上"换了屏"
    case WM_SHOWWINDOW: {
        if (!self->popupWindow_ && !wp && self->owner_) self->owner_->dismissAllPopups();
        if (self->backdropBlur_ && !self->popupWindow_) {
            if (wp && !IsIconic(hwnd)) SetTimer(hwnd, kBackdropTimerId, 300, nullptr);
            else KillTimer(hwnd, kBackdropTimerId);
        }
        if (wp) self->notifyMonitorChanged(false);
        break;
    }

    // 「从资源管理器拖文件进来」。Shell 只在鼠标松开时才发这一条，
    // 所以这里没有 dragEnter/dragOver 的悬停反馈（那要 IDropTarget，另一档）。
    case WM_DROPFILES: {
        const HDROP drop = reinterpret_cast<HDROP>(wp);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
        std::vector<std::string> files;
        files.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            if (len == 0) continue;
            std::wstring buf(len, L'\0');
            const UINT got = DragQueryFileW(drop, i, buf.data(), len + 1);
            buf.resize(got);
            files.push_back(toUtf8(buf));
        }
        POINT pt{};
        DragQueryPoint(drop, &pt);   // 客户区坐标
        DragFinish(drop);
        if (!files.empty()) self->owner_->dropFiles(files, Point(pt.x, pt.y));
        return 0;
    }

    case WM_DESTROY: {
        self->automation_.reset();
        if (!self->popupWindow_ && !self->suppressDestroyQuit_) PostQuitMessage(0);
        return 0;
    }

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

// 每屏 DPI（96 = 1.0）。GetDpiForMonitor 由 shcore 提供，而库不为它多链一个导入库
// （不同 machine 的 SDK 不一定带 shcore.lib），所以运行时解析；解析不到就退化成
// 调用方给的 fallback（一般是"窗口当前的缩放"）。
float dpiScaleForMonitor(HMONITOR mon, float fallback) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn getDpi = []() -> Fn {
        HMODULE mod = LoadLibraryW(L"shcore.dll");
        if (!mod) return nullptr;
        // FARPROC → 具体签名必须过 void*：直接重解释会触发 -Wcast-function-type（本库零告警）
        return reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(mod, "GetDpiForMonitor")));
    }();
    if (getDpi) {
        UINT dx = 96, dy = 96;
        // 0 = MDT_EFFECTIVE_DPI：和窗口实际渲染用的那个一致
        if (SUCCEEDED(getDpi(mon, 0, &dx, &dy)) && dx > 0) return static_cast<float>(dx) / 96.f;
    }
    return fallback;
}

// ------------------------------------------------------------ WindowImpl 工厂

WindowImpl* createWindowImpl(Window* owner) { return new Win32WindowImpl(owner); }

// -------------------------------------------------------------- 平台服务实现

bool platformInit() {
    if (g_initialized) return true;

    // 先记 UI 线程：后面所有跨线程唤醒都往这条线程 PostMessage
    g_uiThreadId = GetCurrentThreadId();

    // 按监视器 DPI 感知（Win10 1703+），失败则退回系统 DPI 感知
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        auto setCtx =
            reinterpret_cast<SetDpiAwarenessContextFn>(reinterpret_cast<void*>(GetProcAddress(user32,
                                                                                             "SetProcessDpiAwarenessContext")));
        if (!setCtx || !setCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            SetProcessDPIAware();
        }
    }

    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = messageWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kMessageClass;
        RegisterClassExW(&wc);
        g_messageWindow = CreateWindowExW(0, kMessageClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                          GetModuleHandleW(nullptr), nullptr);
    }

    if (const GetDpiForSystemFn getDpi = resolveGetDpiForSystem()) {
        g_primaryScale = static_cast<double>(getDpi()) / 96.0;
    } else {
        HDC dc = GetDC(nullptr);
        g_primaryScale = static_cast<double>(GetDeviceCaps(dc, LOGPIXELSX)) / 96.0;
        ReleaseDC(nullptr, dc);
    }

    // 字体引擎：内核只拿轮廓，栅格化由内核自己完成
    if (!g_fontEngine) {
        if (useTtfFontEngine()) {
            g_fontEngine = std::make_unique<TtfFontEngine>(&win32::resolveFontFiles);
        } else {
            g_fontEngine = std::make_unique<win32::Win32FontEngine>();
        }
        setFontEngine(g_fontEngine.get());
    }

    g_initialized = true;
    return true;
}

// A busy window can enqueue a new WM_PAINT during every paint. A modal close is
// posted to the dispatch queue, so draining Win32 until empty can block it forever.
static void pumpMessageBatch() {
    const double deadline = qpcNowMs() + 4.0;
    MSG msg{};
    for (int count = 0; count < 64 && !g_quitting && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++count) {
        if (msg.message == WM_QUIT) {
            g_exitCode = static_cast<int>(msg.wParam);
            g_quitting = true;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (qpcNowMs() >= deadline) break;
    }
}

// The outer loop owns shutdown. Nested waits must still run timers, dispatch and animations.
void runModalUntil(const std::function<bool()>& done) {
    double last = qpcNowMs();
    while (!g_quitting && (!done || !done())) {

        // 空闲（没有动画）：睡到「下一条消息到来」或「最近一个定时器到期」。
        // 有动画时按帧走，不再额外睡——每帧都会顺手兑现到期的定时器。
        if (!g_animating && !dispatchPending()) {
            MsgWaitForMultipleObjectsEx(0, nullptr, nextTimerWaitMs(), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }

        pumpMessageBatch();
        if (g_quitting) break;
        fireDueTimers();
        // 跨线程投递的任务：本轮消息泵处理完再跑，等价 Qt 的 posted event 批处理
        dispatchDrain();

        // 每轮消息泵后推进一次动画：没有动画时这次树遍历极廉价，
        // 有动画时返回 true 让主循环切换到「帧驱动」模式。
        if (g_animTick) {
            const double now = qpcNowMs();
            double dt = now - last;
            last = now;
            // 长空闲 / 卡顿后的时间步保护：超过 200ms 视为空闲回 16ms；100~200ms 的启动/卡顿帧也压到 33ms，
            // 否则一个 tick 就能把 90~150ms 的短动画直接推到终态，看起来就是"有时动画没播"。
            if (!(dt > 0.0) || dt > 200.0) dt = 16.0;
            else if (dt > 33.0) dt = 33.0;
            g_animating = g_animTick(dt);
        }
        if (g_animating) platformWaitForFrame();
    }
}

int platformExec() {
    g_animating = false;
    runModalUntil({});
    g_animating = false;
    g_quitting = false;
    const int code = g_exitCode;
    g_exitCode = 0;
    return code;
}

void platformQuit() {
    g_quitting = true;
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

int platformStartTimer(int intervalMs, std::function<void()> fn) {
    const UINT_PTR id = g_nextTimerId++;
    TimerEntry e;
    e.fn = std::move(fn);
    e.dueMs = qpcNowMs() + static_cast<double>(std::max(1, intervalMs));
    g_timers[id] = std::move(e);
    // 空闲时若正睡在 MsgWait 里，没有消息就没人来叫醒它——补一条空消息把泵踢醒
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
    return static_cast<int>(id);
}

void platformStopTimer(int id) {
    if (id <= 0) return;
    g_timers.erase(static_cast<UINT_PTR>(id));
}

// 跨线程唤醒：内核的队列里刚塞了任务，主线程可能正睡在 MsgWait 里等消息。
// 一条 WM_NULL 就够——它不携带内容，只是把 MsgWaitForMultipleObjectsEx 提前叫醒。
void platformWake() {
    const DWORD tid = g_uiThreadId;
    if (tid != 0) PostThreadMessageW(tid, WM_NULL, 0, 0);
}

void platformProcessEvents() {
    static thread_local bool inside = false;
    if (inside) return;   // 任务里再调：已经在泵里，不重入
    inside = true;

    pumpMessageBatch();
    fireDueTimers();
    dispatchDrain();      // 任务可能又 post 了新任务，这一轮一并跑掉

    inside = false;
}

double platformScaleFactor() { return g_primaryScale; }

// ---------------- 显示器枚举 ----------------
//
// 两个坑：
//   1. 每屏 DPI 只有 shcore 的 GetDpiForMonitor 给得准，而库不额外链 shcore.lib
//      （用户的工具链里不一定有 SDK 的 shcore.lib）。这里运行时 LoadLibrary 取它，
//      取不到就退化成"窗口所在屏拿 GetDpiForWindow，其余屏按主屏的 scale"。
//   2. EnumDisplayMonitors 的回调只给 HMONITOR；序号要在同一次枚举里按
//      "主屏恒为 0，其余按虚拟桌面左上到右下"排序，否则两块屏的序号在两次调用间会漂。
namespace {

struct MonitorEnumCtx {
    std::vector<std::pair<HMONITOR, RECT>>* out;
};

BOOL CALLBACK collectMonitor(HMONITOR mon, HDC, LPRECT, LPARAM data) {
    auto* ctx = reinterpret_cast<MonitorEnumCtx*>(data);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        ctx->out->emplace_back(mon, mi.rcMonitor);
    }
    return TRUE;
}

float monitorScale(HMONITOR mon) { return dpiScaleForMonitor(mon, static_cast<float>(g_primaryScale)); }

// 主屏排 0，其余按 (top,left) 排序 —— 与 Windows 显示设置里的排列一致
std::vector<std::pair<HMONITOR, RECT>> allMonitors() {
    std::vector<std::pair<HMONITOR, RECT>> list;
    MonitorEnumCtx ctx{&list};
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&ctx));
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        const bool pa = (a.second.left == 0 && a.second.top == 0);
        const bool pb = (b.second.left == 0 && b.second.top == 0);
        if (pa != pb) return pa;   // 主屏优先
        if (a.second.top != b.second.top) return a.second.top < b.second.top;
        return a.second.left < b.second.left;
    });
    return list;
}

} // namespace

int platformScreenCount() {
    const auto list = allMonitors();
    return list.empty() ? 1 : static_cast<int>(list.size());
}

Rect platformScreenRect(int index) {
    const auto list = allMonitors();
    if (index < 0 || index >= static_cast<int>(list.size())) return Rect();
    const RECT& r = list[static_cast<size_t>(index)].second;
    return Rect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

Rect platformScreenWorkRect(int index) {
    const auto list = allMonitors();
    if (index < 0 || index >= static_cast<int>(list.size())) return Rect();
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(list[static_cast<size_t>(index)].first, &mi)) return Rect();
    const RECT& r = mi.rcWork;
    return Rect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

Rect platformScreenWorkRectAtPoint(int x, int y) {
    const int index = platformScreenIndexAtPoint(x, y);
    Rect work = platformScreenWorkRect(index);
    if (work.isEmpty()) work = platformScreenRect(index);
    return work;
}

float platformScreenScale(int index) {
    const auto list = allMonitors();
    if (index < 0 || index >= static_cast<int>(list.size())) {
        return static_cast<float>(g_primaryScale > 0 ? g_primaryScale : 1.0);
    }
    return monitorScale(list[static_cast<size_t>(index)].first);
}

int platformScreenIndexAtPoint(int x, int y) {
    const auto list = allMonitors();
    POINT pt{x, y};
    for (size_t i = 0; i < list.size(); ++i) {
        const RECT& r = list[i].second;
        if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom) return static_cast<int>(i);
    }
    // 落在屏外（多屏拼接的空缺里）：按"离哪块最近"归到那块，绝不返回越界序号
    int best = 0;
    long long bestDist = -1;
    for (size_t i = 0; i < list.size(); ++i) {
        const RECT& r = list[i].second;
        const long long dx = pt.x < r.left ? r.left - pt.x : (pt.x >= r.right ? pt.x - r.right + 1 : 0);
        const long long dy = pt.y < r.top ? r.top - pt.y : (pt.y >= r.bottom ? pt.y - r.bottom + 1 : 0);
        const long long d = dx * dx + dy * dy;
        if (bestDist < 0 || d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}


// 跨窗口拖放：指针（物理像素）落在哪个本库窗口上。WindowFromPoint 只返回最深的
// 那个 HWND，本库不用子 HWND，所以一般一步命中；再往上走一遍 GetParent 兜底。
//
// 绝不能直接把 GWLP_USERDATA 当 Win32WindowImpl* 用：窗口一旦出了本进程（桌面、
// 别的程序、系统控件），那块 USERDATA 是别人的私货，强转后调 owner() 立刻 0xC0000005。
// 页签拖到主窗口外面松手就崩，根因就是这里——所以先验"是不是自家的窗"。
bool isOwnWindow(HWND h) {
    if (!h) return false;
    wchar_t cls[64] = {};
    if (GetClassNameW(h, cls, 64) <= 0) return false;
    if (std::wcscmp(cls, kWindowClass) != 0) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}
Window* platformWindowAtPoint(int x, int y) {
    POINT pt{x, y};
    for (HWND cur = WindowFromPoint(pt); cur; cur = GetParent(cur)) {
        if (!isOwnWindow(cur)) continue;
        auto* impl = reinterpret_cast<Win32WindowImpl*>(GetWindowLongPtrW(cur, GWLP_USERDATA));
        if (impl) return impl->owner();
    }
    return nullptr;
}

// 找指针底下"除某扇窗之外"的本库窗口：拖拽跟手窗就压在指针底下（它不是点击穿透的，
// 是一扇正常窗口），WindowFromPoint 只会返回它，所以这里按 z 序从上往下一路枚举，
// 碰到自己那扇就跳过。只认本库窗口，别的程序一律不算落点。
Window* platformWindowAtPointBesides(int x, int y, void* excludeHandle) {
    const HWND exclude = static_cast<HWND>(excludeHandle);
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == exclude) continue;
        if (!IsWindowVisible(h)) continue;
        if (!isOwnWindow(h)) continue;
        RECT r{};
        if (!GetWindowRect(h, &r)) continue;
        if (x < r.left || x >= r.right || y < r.top || y >= r.bottom) continue;
        auto* impl = reinterpret_cast<Win32WindowImpl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (impl) return impl->owner();
    }
    return nullptr;
}

// 拖拽轮询：指针位置与左键状态。脱出成真浮窗之后，新窗压在指针底下、
// 鼠标捕获也可能丢，mouseMove/mouseRelease 未必还落到主窗 —— 只能主动查。
void platformCursorPos(int* x, int* y) {
    POINT pt{0, 0};
    GetCursorPos(&pt);
    if (x) *x = pt.x;
    if (y) *y = pt.y;
}

bool platformLeftButtonDown() {
    return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
}

bool platformScreenColorAt(int x, int y, int* r, int* g, int* b) {
    HDC dc = GetDC(nullptr);
    if (!dc) return false;
    const COLORREF c = GetPixel(dc, x, y);
    ReleaseDC(nullptr, dc);
    if (c == CLR_INVALID) return false;
    if (r) *r = GetRValue(c);
    if (g) *g = GetGValue(c);
    if (b) *b = GetBValue(c);
    return true;
}

// ---------------------------------------------------------------- 截屏拾色
// 与 PipeUI ColorPickerOverlay 同一套交互：点下“拾取”先抓一张整屏快照，铺一层顶层
// 全屏遮罩；鼠标所在处留亮孔 + 白色圆环，旁边跟一张色卡（色块 / HEX / R G B），
// 左键确认，右键或 Esc 取消。取色读的是快照像素，不受遮罩自身覆盖影响。
namespace {

struct ScreenPickerState {
    HWND hwnd = nullptr;
    int vx = 0, vy = 0, w = 0, h = 0;
    float scale = 1.f;
    HDC shotDC = nullptr;
    HDC dimDC = nullptr;
    HDC compDC = nullptr;
    HBITMAP shotBmp = nullptr;
    HBITMAP dimBmp = nullptr;
    HBITMAP compBmp = nullptr;
    HGDIOBJ oldShot = nullptr;
    HGDIOBJ oldDim = nullptr;
    HGDIOBJ oldComp = nullptr;
    void* shotBits = nullptr;
    bool hasHover = false;
    int hoverX = 0, hoverY = 0;
    COLORREF picked = RGB(0, 0, 0);
    bool pickedOk = false;
    bool cancelled = true;
    bool done = false;
};

HBITMAP pickerCreateDib(HDC ref, int w, int h, void** bits, BITMAPINFO& bmi) {
    std::memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(ref, &bmi, DIB_RGB_COLORS, bits, nullptr, 0);
}

void pickerCompose(ScreenPickerState* st) {
    if (!st || !st->compDC || !st->shotDC) return;
    BitBlt(st->compDC, 0, 0, st->w, st->h, st->shotDC, 0, 0, SRCCOPY);
    if (!st->hasHover) return;

    const int s = static_cast<int>(st->scale * 100.f + 0.5f);
    const auto sc = [s](int v) { return (v * s + 50) / 100; };
    const int R = std::max(8, sc(30));

    // 亮孔：先把圆外区域裁出来，再从预暗化好的快照拷进去（避免 AlphaBlend 依赖）
    HRGN full = CreateRectRgn(0, 0, st->w, st->h);
    HRGN hole = CreateEllipticRgn(st->hoverX - R, st->hoverY - R, st->hoverX + R + 1, st->hoverY + R + 1);
    CombineRgn(full, full, hole, RGN_DIFF);
    SelectClipRgn(st->compDC, full);
    BitBlt(st->compDC, 0, 0, st->w, st->h, st->dimDC, 0, 0, SRCCOPY);
    SelectClipRgn(st->compDC, nullptr);
    DeleteObject(full);
    DeleteObject(hole);

    // 白色圆环 + 中心小十字
    HPEN ringPen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HGDIOBJ oldPen = SelectObject(st->compDC, ringPen);
    HGDIOBJ oldBrush = SelectObject(st->compDC, GetStockObject(NULL_BRUSH));
    Ellipse(st->compDC, st->hoverX - R, st->hoverY - R, st->hoverX + R + 1, st->hoverY + R + 1);
    MoveToEx(st->compDC, st->hoverX - sc(5), st->hoverY, nullptr);
    LineTo(st->compDC, st->hoverX + sc(5) + 1, st->hoverY);
    MoveToEx(st->compDC, st->hoverX, st->hoverY - sc(5), nullptr);
    LineTo(st->compDC, st->hoverX, st->hoverY + sc(5) + 1);
    SelectObject(st->compDC, oldBrush);
    SelectObject(st->compDC, oldPen);
    DeleteObject(ringPen);

    // 跟随鼠标的色卡
    const int bw = sc(150);
    const int bh = sc(90);
    int bx = st->hoverX + sc(18);
    if (bx + bw > st->w - 2) bx = st->hoverX - bw - sc(18);
    if (bx < 2) bx = 2;
    int by = st->hoverY - bh - sc(16);
    if (by < 2) by = st->hoverY + sc(20);
    if (by + bh > st->h - 2) by = st->h - bh - 2;
    if (by < 2) by = 2;

    RECT box{bx, by, bx + bw, by + bh};
    HBRUSH bg = CreateSolidBrush(RGB(30, 30, 34));
    FillRect(st->compDC, &box, bg);
    DeleteObject(bg);
    HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(120, 120, 128));
    oldPen = SelectObject(st->compDC, borderPen);
    oldBrush = SelectObject(st->compDC, GetStockObject(NULL_BRUSH));
    Rectangle(st->compDC, box.left, box.top, box.right, box.bottom);
    SelectObject(st->compDC, oldBrush);
    SelectObject(st->compDC, oldPen);
    DeleteObject(borderPen);

    RECT sw{bx + sc(8), by + sc(8), bx + sc(38), by + bh - sc(8)};
    HBRUSH swBrush = CreateSolidBrush(st->picked);
    FillRect(st->compDC, &sw, swBrush);
    DeleteObject(swBrush);

    HFONT font = CreateFontW(-std::max(9, sc(12)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(st->compDC, font);
    SetBkMode(st->compDC, TRANSPARENT);
    SetTextColor(st->compDC, RGB(255, 255, 255));
    const int tx = bx + sc(48);
    int ty = by + sc(12);
    wchar_t buf[64];
    const unsigned r = GetRValue(st->picked), g = GetGValue(st->picked), b = GetBValue(st->picked);
    wsprintfW(buf, L"#%02X%02X%02X", r, g, b);
    TextOutW(st->compDC, tx, ty, buf, lstrlenW(buf));
    ty += sc(22);
    wsprintfW(buf, L"A:255");
    TextOutW(st->compDC, tx, ty, buf, lstrlenW(buf));
    ty += sc(22);
    wsprintfW(buf, L"R:%u G:%u B:%u", r, g, b);
    TextOutW(st->compDC, tx, ty, buf, lstrlenW(buf));
    SelectObject(st->compDC, oldFont);
    DeleteObject(font);
}

bool pickerSample(ScreenPickerState* st, int x, int y, COLORREF* out) {
    if (!st || !st->shotBits || x < 0 || y < 0 || x >= st->w || y >= st->h) return false;
    const auto* p = static_cast<const unsigned char*>(st->shotBits) + (static_cast<size_t>(y) * st->w + x) * 4;
    *out = RGB(p[2], p[1], p[0]);
    return true;
}

LRESULT CALLBACK screenPickerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ScreenPickerState* st = reinterpret_cast<ScreenPickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<ScreenPickerState*>(cs->lpCreateParams);
            st->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            return 0;
        }
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE: {
            if (!st) break;
            const int x = GET_X_LPARAM(lp);
            const int y = GET_Y_LPARAM(lp);
            st->hoverX = x;
            st->hoverY = y;
            st->hasHover = true;
            pickerSample(st, x, y, &st->picked);
            pickerCompose(st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (!st) break;
            const int x = GET_X_LPARAM(lp);
            const int y = GET_Y_LPARAM(lp);
            COLORREF c = st->picked;
            if (pickerSample(st, x, y, &c)) {
                st->picked = c;
                st->pickedOk = true;
                st->cancelled = false;
            } else {
                st->cancelled = true;
            }
            st->done = true;
            return 0;
        }
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            if (st) {
                st->cancelled = true;
                st->done = true;
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (st && wp == VK_ESCAPE) {
                st->cancelled = true;
                st->done = true;
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) {
                st->cancelled = true;
                st->done = true;
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (st && st->compDC) BitBlt(dc, 0, 0, st->w, st->h, st->compDC, 0, 0, SRCCOPY);
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

bool platformPickScreenColor(int* r, int* g, int* b) {
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) return false;

    ScreenPickerState st;
    st.vx = vx;
    st.vy = vy;
    st.w = vw;
    st.h = vh;

    // 1) 抓取整屏快照 + 生成暗化副本
    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return false;
    BITMAPINFO bmi{};
    st.shotDC = CreateCompatibleDC(screenDC);
    st.shotBmp = pickerCreateDib(screenDC, vw, vh, &st.shotBits, bmi);
    st.dimDC = CreateCompatibleDC(screenDC);
    void* dimBits = nullptr;
    st.dimBmp = pickerCreateDib(screenDC, vw, vh, &dimBits, bmi);
    st.compDC = CreateCompatibleDC(screenDC);
    void* compBits = nullptr;
    st.compBmp = pickerCreateDib(screenDC, vw, vh, &compBits, bmi);
    ReleaseDC(nullptr, screenDC);
    if (!st.shotBmp || !st.dimBmp || !st.compBmp) {
        if (st.shotDC) DeleteDC(st.shotDC);
        if (st.dimDC) DeleteDC(st.dimDC);
        if (st.compDC) DeleteDC(st.compDC);
        if (st.shotBmp) DeleteObject(st.shotBmp);
        if (st.dimBmp) DeleteObject(st.dimBmp);
        if (st.compBmp) DeleteObject(st.compBmp);
        return false;
    }
    st.oldShot = SelectObject(st.shotDC, st.shotBmp);
    st.oldDim = SelectObject(st.dimDC, st.dimBmp);
    st.oldComp = SelectObject(st.compDC, st.compBmp);

    HDC realScreen = GetDC(nullptr);
    BitBlt(st.shotDC, 0, 0, vw, vh, realScreen, vx, vy, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, realScreen);
    BitBlt(st.dimDC, 0, 0, vw, vh, st.shotDC, 0, 0, SRCCOPY);
    if (dimBits) {
        auto* p = static_cast<unsigned char*>(dimBits);
        const size_t n = static_cast<size_t>(vw) * static_cast<size_t>(vh);
        for (size_t i = 0; i < n; ++i) {
            // 暗化到约 78%，亮孔把鼠标附近原亮度露出来
            p[i * 4 + 0] = static_cast<unsigned char>((p[i * 4 + 0] * 200) / 255);
            p[i * 4 + 1] = static_cast<unsigned char>((p[i * 4 + 1] * 200) / 255);
            p[i * 4 + 2] = static_cast<unsigned char>((p[i * 4 + 2] * 200) / 255);
        }
    }
    pickerCompose(&st);

    // 2) 创建顶层全屏遮罩窗口
    const wchar_t* cls = L"NakedUI.ScreenColorPicker";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = screenPickerProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);  // 已注册过会返回 0，忽略即可

    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, L"", WS_POPUP, vx, vy, vw, vh, nullptr,
                                nullptr, GetModuleHandleW(nullptr), &st);
    bool picked = false;
    if (hwnd) {
        if (const GetDpiForWindowFn getDpi = resolveGetDpiForWindow()) {
            const UINT dpi = getDpi(hwnd);
            if (dpi > 0) st.scale = static_cast<float>(dpi) / 96.f;
        }
        ShowWindow(hwnd, SW_SHOW);
        SetWindowPos(hwnd, HWND_TOPMOST, vx, vy, vw, vh, SWP_SHOWWINDOW);
        UpdateWindow(hwnd);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        SetCapture(hwnd);

        MSG msg;
        while (!st.done) {
            const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        ReleaseCapture();
        if (IsWindow(hwnd)) {
            ShowWindow(hwnd, SW_HIDE);
            DestroyWindow(hwnd);
        }
        picked = st.pickedOk && !st.cancelled;
    }

    SelectObject(st.shotDC, st.oldShot);
    SelectObject(st.dimDC, st.oldDim);
    SelectObject(st.compDC, st.oldComp);
    DeleteDC(st.shotDC);
    DeleteDC(st.dimDC);
    DeleteDC(st.compDC);
    DeleteObject(st.shotBmp);
    DeleteObject(st.dimBmp);
    DeleteObject(st.compBmp);
    if (!picked) return false;
    if (r) *r = GetRValue(st.picked);
    if (g) *g = GetGValue(st.picked);
    if (b) *b = GetBValue(st.picked);
    return true;
}

void platformRaiseWindow(void* nativeHandle) {
    auto h = static_cast<HWND>(nativeHandle);
    if (!h) return;
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    BringWindowToTop(h);
    SetForegroundWindow(h);
}

// ---------------------------------------------------------------- 剪贴板
// 内核的文本编辑只认 UTF-8 字符串，这里负责跟 CF_UNICODETEXT 互转。
bool platformReadClipboardText(std::string& out) {
    if (!OpenClipboard(nullptr)) return false;
    bool ok = false;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        const size_t capacity = GlobalSize(h) / sizeof(wchar_t);
        if (const auto* p = static_cast<const wchar_t*>(GlobalLock(h))) {
            const auto* end = std::find(p, p + capacity, L'\0');
            if (end != p + capacity) {
                out = toUtf8(std::wstring(p, end));
                ok = end == p || !out.empty();
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return ok;
}

std::string platformClipboardText() {
    std::string text;
    platformReadClipboardText(text);
    return text;
}

bool platformClipboardSetText(const std::string& text, void* owner) {
    const std::wstring w = toWide(text);
    if ((!text.empty() && w.empty()) || text.find('\0') != std::string::npos) return false;
    HWND window = owner ? static_cast<HWND>(owner) : GetActiveWindow();
    if (!window || !OpenClipboard(window)) return false;
    bool ok = false;
    const size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* dst = GlobalLock(h)) {
            std::memcpy(dst, w.c_str(), bytes);
            GlobalUnlock(h);
            ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, h);
        }
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

double platformRefreshRate() {
    static const double hz = [] {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) {
            return static_cast<double>(dm.dmDisplayFrequency);
        }
        return 60.0;
    }();
    return hz;
}

bool platformWaitForFrame() {
    // 动态取 DwmFlush：不引入 dwmapi 静态依赖，运行时缺 V1 环境也不至于加载失败
    using DwmFlushFn = HRESULT(WINAPI*)();
    static const DwmFlushFn flush = [] () -> DwmFlushFn {
        HMODULE mod = LoadLibraryW(L"dwmapi.dll");
        if (!mod) return nullptr;
        return reinterpret_cast<DwmFlushFn>(reinterpret_cast<void*>(GetProcAddress(mod, "DwmFlush")));
    }();
    if (flush && SUCCEEDED(flush())) return true;
    Sleep(1);  // 拿不到垂直同步就退让 1ms，避免死循环空转
    return false;
}

void platformSetAnimationTick(std::function<bool(double)> fn) { g_animTick = std::move(fn); }

} // namespace detail
} // namespace nui
