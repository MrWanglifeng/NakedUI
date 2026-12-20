// NakedUI 内部：窗口后端接口
#pragma once

#include "nakedui/graphics/geometry.h"
#include "nakedui/graphics/image.h"

#include <string>
#include <vector>

namespace nui {

class Window;

namespace detail {

enum class WindowFrameBorder;

class WindowImpl {
public:
    virtual ~WindowImpl() = default;

    virtual void setTitle(const std::string& title) = 0;
    // 窗口图标：默认空实现，不支持的平台（非 Win32）不用改也能编译。
    virtual void setIcon(const ImageRef& icon) { (void)icon; }
    virtual void show() = 0;
    virtual void hide() = 0;
    virtual void close() = 0;
    // 嵌入式宿主拥有消息循环，移除最后一个视图不应使宿主退出。
    virtual bool quitOnLastWindowClosed() const { return true; }
    virtual void setClientSize(const Size& size) = 0;
    virtual void setFrame(const Rect& frame) = 0;
    virtual void centerOnScreen() = 0;
    virtual void invalidate() = 0;
    // 只让这一块（客户区坐标）失效；整窗失效会把 ps.rcPaint 撑成全窗口
    virtual void invalidateRect(const Rect& clientRect) = 0;
    virtual void* nativeHandle() const = 0;
    virtual void setModalOwner(WindowImpl* owner) { (void)owner; }
    virtual void setInputEnabled(bool on) { (void)on; }
    // 把已创建的窗口改造成独立顶层弹窗：
    // WS_POPUP + owner HWND + WS_EX_TOOLWINDOW + WS_EX_LAYERED（逐像素 alpha 上屏）。
    // activate=false 用于输入型下拉等不能抢焦点的场景。
    virtual void configurePopup(WindowImpl* owner, bool activate) { (void)owner; (void)activate; }
    // 独立顶层弹窗的外投影图层：卡片窗自身尺寸 == 内容尺寸，投影画在独立的
    // 分层伴生窗里（位于卡片窗正下方，按 paddingPx 向外扩展）。
    virtual void configurePopupShadow(bool enabled, int paddingPx, int radiusDp) {
        (void)enabled;
        (void)paddingPx;
        (void)radiusDp;
    }
    // 拖出：把本地文件交给系统拖放协议。默认 false —— 没实现的平台明确说
    // "不能拖出"，而不是假装成功让宿主以为文件已经送出去了。
    virtual bool startFileDrag(const std::vector<std::string>& utf8Paths, unsigned allowedEffects,
                               unsigned* resultEffect) {
        (void)utf8Paths;
        (void)allowedEffects;
        if (resultEffect) *resultEffect = 0;
        return false;
    }
    virtual double scaleFactor() const = 0;
    // 独立弹窗在显示/跨屏前把缩放口径对齐到目标显示器（后端绘制缓冲也按同一 scale）。
    virtual void setScaleFactor(float scale) { (void)scale; }
    virtual Point screenPosition() const = 0;
    virtual Rect frameGeometry() const = 0;
    // 最小化时暂停动画，避免白烧 CPU
    virtual bool isMinimized() const = 0;

    // ---- 无边框窗口（自定义标题栏的底座） ----
    // 去掉系统标题栏/边框，客户区 = 整个窗口；仍然保留系统的
    // 拖动、缩放、吸附、最大化过渡，靠的是"客户区铺满 + NCHITTEST 只报边框"这套做法。
    virtual void setFrameless(bool on) = 0;
    virtual bool isFrameless() const = 0;
    virtual void setFrameBorder(WindowFrameBorder border) { (void)border; }
    virtual bool hasNativeFrameBorder() const { return false; }
    // 进入系统拖动循环（自带 Aero Snap、贴边最大化）。必须在鼠标左键按下的过程中调用。
    virtual void startSystemMove() = 0;
    virtual void toggleMaximize() = 0;
    virtual bool isMaximized() const = 0;
    virtual void minimize() = 0;
    // 原生窗口外轮廓的实际圆角（逻辑 dp）。Win11 普通状态是 8dp，最大化后为 0；
    // 自绘的整窗容器（如手风琴窗体）据此对齐自己的圆角与描边。
    virtual int windowCornerRadius() const { return 0; }
    // 固定窗口 / 禁止最大化 / 禁用标题栏双击（默认空实现，Win32 后端实现）
    virtual void setResizable(bool on) { (void)on; }
    virtual void setMaximizable(bool on) { (void)on; }
    virtual void setTitleBarDoubleClickEnabled(bool on) { (void)on; }
    // 毛玻璃背景 + 整体半透明
    virtual void setAcrylicBackdrop(bool on, float opacity) { (void)on; (void)opacity; }
    // 平台是否已启用原生 Acrylic 透明合成（Win11 DWM + DComp）。
    virtual bool nativeAcrylicActive() const { return false; }
    // 高斯模糊背景：抓取窗口背后的桌面，降采样+三次盒式模糊后作为窗口底图
    virtual void setBackdropBlur(bool on, float radiusDp, float tintOpacity) {
        (void)on;
        (void)radiusDp;
        (void)tintOpacity;
    }
    virtual ImageRef backdropImage() const { return nullptr; }
    // 模糊底图覆盖的屏幕矩形（物理像素，虚拟屏幕坐标）
    virtual Rect backdropScreenRect() const { return Rect(); }
    // 自绘标题栏把三个按钮的位置告诉平台层（客户区坐标）。
    // 平台层在 WM_NCHITTEST 里把它们报成 HTREDUCE / HTZOOM / HTCLOSE——
    // Windows 11 的 Snap Layouts（悬停最大化按钮弹出的贴靠布局）只认这个返回值。
    // 传空矩形表示没有这些按钮。
    virtual void setCaptionButtonRects(const Rect& minimize, const Rect& maximize, const Rect& close) = 0;
    // 标题栏整条矩形 + 插槽里可交互控件的矩形（都是客户区坐标）。
    //
    // 标题栏空白处在 NCHITTEST 里报 HTCAPTION，系统拖动/双击最大化/贴边吸附都靠它；
    // 但 HTCAPTION 意味着这块区域走的是非客户区消息，**任何放进去的子控件都收不到鼠标**。
    // 所以插槽里的控件必须单独报 HTCLIENT，把它们的矩形从 caption 区里挖出来。
    //
    // 默认空实现：不需要"非客户区拖动"的平台（Android）完全不用管这两个。
    virtual void setCaptionBarRect(const Rect& bar) { (void)bar; }
    virtual void setCaptionInteractiveRects(const std::vector<Rect>& rects) { (void)rects; }
    // ---- 抬头窗（拖拽跟手物这类临时小窗） ----
    // alpha < 0 关掉这套样式；alpha >= 0 时窗口变成"置顶 + 不抢焦点 + 点击穿透 + 整体不透明度"，
    // 用来让预览块能跨出主窗边界跟着光标走，又不吃鼠标、不抢激活。
    // 默认空实现：不需要这类窗口的后端可以完全不管。
    virtual void setHeadsUp(float alpha) { (void)alpha; }
    // ---- 拖拽中的真浮窗 ----
    // 只加 WS_EX_NOACTIVATE：窗口长得跟普通窗口一样（DWM 圆角/阴影/动画都在），
    // 但点它不抢激活，拖拽期间的鼠标捕获还留在主窗上。默认空实现。
    virtual void setNoActivate(bool on) { (void)on; }
    // 整体不透明度（0..1）。默认什么都不做，各平台自己实现。
    virtual void setOpacity(float alpha) { (void)alpha; }

    // 三个标题栏按钮是不是由系统接管（Windows：报 HT 角色后点一下系统就处理了）。
    // 为 true 时自绘 TitleBar 只更新视觉状态、不再自己调 minimize/close/toggleMaximize，
    // 避免"点一次、动作两次"。
    virtual bool systemHandlesCaptionButtons() const = 0;
};

WindowImpl* createWindowImpl(Window* owner);

} // namespace detail
} // namespace nui
