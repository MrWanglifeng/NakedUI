// NakedUI - 顶层窗口
#pragma once

#include "widget.h"
#include "touch.h"
#include "dirty.h"
#include "nakedui/graphics/image.h"
#include "nakedui/theme/style.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nui {

namespace detail {
class WindowImpl;
enum class WindowFrameBorder { Client, Native, None };

// ---- 弹层出场口径（窗内浮层 / 顶层弹窗 / Win32 伴生阴影层共用这一份实现）----
// 为什么分级而不是一个全局 0.85：缩放产生的是"位移"，边缘相对锚点的位移 ≈ (1-scale)×尺寸。
// 240dp 菜单缩到 0.85 是 36dp，600dp 的 Ribbon 溢出面板就是 90dp——那不是浮现，是从远处飞过来；
// 而且我们的管线按 scale 变换几何后光栅化，字形要重采样，缩得越小文字越糊。
// 所以按尺寸分级，以"边缘位移 ≤ 25dp"为准：

// 一次算出场的缩放 + 上浮，全部是逻辑 dp（DPI 换算留给调用方：窗口用 dp()，Win32 阴影层用像素比）。
// scale：< 260dp → 0.90（菜单/下拉，位移 24dp）；260–420dp → 0.94（日期面板，≤ 25dp）；
//        > 420dp → 0.97（大面板，≤ 18dp）；reveal = 1 时恒为 1。
// liftX/liftY：方向 = 从 origin 指向卡片中心，长度 = kRevealLiftDp × (1 - reveal)。
// 真要回到全局 0.85，只改这一个函数（所有弹层与阴影层同步生效）。
struct RevealTransform {
    float scale = 1.f;
    float liftX = 0.f;
    float liftY = 0.f;
};
RevealTransform revealTransform(float reveal, int sizeDp, const Rect& card, const Point& origin);

constexpr int kRevealLiftDp = 8;

// ---- 弹层进出场时长（window.cpp 里统一取这两档）----
// 浮层的"由小变大 + 上浮"需要一段时间才看得出来：180ms 在大面板上等于一闪。
// 进场 300、退场 220；theme().motionEnterMs / motionExitMs 只能把它调得更慢，不会更快。
constexpr int kOverlayOpenMs = 300;
constexpr int kOverlayCloseMs = 220;
int overlayOpenMs(int themeMs);
int overlayCloseMs(int themeMs);
}  // namespace detail

enum class PointerAction {
    Press,
    Release,
    Move,
    DoubleClick,
    Wheel,
};

class Window : public Widget {
public:
    explicit Window(const std::string& title = std::string());
    ~Window() override;

    // ---- 独立顶层弹出窗口（框架内部，宿主请用 PopupWindow）----
    // 与窗口内浮层链并存：这里把窗口变成 WS_POPUP + owner 的逐像素透明分层弹窗，
    // 可越过 owner 客户区边界显示；不参与主窗口树布局。
    void configureAsPopup(Window* owner, bool activate, bool shadow, bool backdropBlur, int radiusDp);
    // 独立弹窗在落到目标显示器前对齐该屏 DPI（内容按新 scale 重新求尺寸、阴影层同步重建）。
    void setPopupScaleFactor(float scale);
    bool isPopup() const { return popupMode_; }
    Window* popupOwner() const { return popupOwner_; }
    Window* popupParentWindow() const { return popupParent_; }
    void setPopupParentWindow(Window* parent) { popupParent_ = parent; }
    Window* popupFamilyRoot() const;
    const std::vector<Window*>& popupWindows() const { return popupWindows_; }
    void dismissAllPopups();
    // 顶层弹窗弹出后是否拦截 owner 主窗的下一次按下（用于“点外部关闭并吞掉首击”）。
    // Toast / Notification 这类纯提示层、以及已进入关闭动画的弹窗应设为 false，
    // 否则会在不可见/退场期间持续吞掉主窗点击，表现为按钮“过一会儿才能点”。
    void setPopupBlocksOwnerInput(bool on) { popupBlocksOwnerInput_ = on; }
    bool popupBlocksOwnerInput() const { return popupBlocksOwnerInput_; }
    // 滚动等使锚点控件位置变化后，通知所有顶层弹窗与窗口内浮层按新锚点重新贴合。
    // resized 非空时即使锚点没移动，也为该浮层重算尺寸。
    void refreshTrackedPopups(Widget* resized = nullptr);
    // 窗口内浮层（overlay）跟随锚点控件：anchorLocal 是锚点控件本地坐标中的锚点矩形，
    // 滚动/布局使锚点在窗口客户区中的位置变化时，用新的客户区矩形调用 reposition。
    void trackOverlayAnchor(Widget* overlay, Widget* anchor, const Rect& anchorLocal,
                            std::function<void(const Rect&)> reposition);
    void untrackOverlayAnchor(Widget* overlay);
    void setPopupContent(Widget* content);
    // 卡片矩形永远铺满弹窗自身，阴影由独立的分层伴生窗承担，不再占用内容/窗口矩形。
    void setPopupPadding(int px) { popupPadding_ = px; }
    void setPopupRadiusDp(int radiusDp);
    void setPopupShadowEnabled(bool on);
    void setPopupBackdropEnabled(bool on) { popupBackdrop_ = on; }
    int popupShadowPadding() const;
    // 顶层弹窗的打开缩放动画（0.90 → 1，围绕触发边展开）与阴影伴生层同步。
    void startPopupReveal();
    // 独立弹窗关闭缩放动画（1 → 0.90），结束后回调 onFinished 做真正的隐藏/销毁。
    void startPopupHide(std::function<void()> onFinished);
    void setPopupRevealOrigin(const Point& p) { popupRevealOrigin_ = p; }
    float popupReveal() const { return popupReveal_; }
    Point popupRevealOrigin() const { return popupRevealOrigin_; }

    void setTitle(const std::string& title);

    // 窗口图标：转发到平台层（Win32 走 WM_SETICON，影响任务栏/标题栏/Alt+Tab）。
    // 空 ImageRef 表示清除，回到系统默认。
    void setIcon(const ImageRef& icon);
    ImageRef icon() const { return icon_; }

    // 用户关窗（Alt+F4 / 系统菜单 / close()）都会发一次，先发信号再真正销毁。
    // 浮窗靠它把自己的区域停回主容器，不用每帧轮询 isShown()。
    Signal<> aboutToClose;
    Signal<> overlaysChanged;
    // 换屏 / 缩放变化：事件已经投递给整棵树了，这两条信号是给宿主（App 层）接的。
    // 参数：(屏序号, 屏矩形, 缩放) / (旧缩放, 新缩放)
    Signal<int, Rect, float> screenChanged;
    Signal<float, float> dpiChanged;

    void show();
    void hide();
    // 提到最前并给焦点（浮窗被拖放落到、或程序主动切前后台时用）
    void raiseToFront();
    void setVisible(bool on) override;
    void close();
    bool isShown() const { return shown_; }
    bool isBlockedByModalWindow() const { return modalChild_ != nullptr; }
    Window* modalChildWindow() const { return modalChild_; }

    void resize(int w, int h) override;
    void setGeometry(const Rect& r) override;
    void centerOnScreen();
    Point screenOrigin() const;
    Rect frameGeometry() const;  // global coordinates in physical pixels
    void setMinimumWindowSize(const Size& logicalSize) { minimumWindowSize_ = logicalSize; }
    Size minimumWindowSize() const { return minimumWindowSize_; }

    // ---- 固定窗口 / 禁用标题栏双击 ----
    // setResizable(false)：去掉四周可拖拽边框，窗口尺寸固定（程序内部 resize() 仍可用）。
    // setMaximizable(false)：禁止最大化（按钮、双击标题栏、系统菜单/快捷方式）。
    // setTitleBarDoubleClickEnabled(false)：只禁用标题栏双击，不影响拖动。
    void setResizable(bool on);
    bool isResizable() const { return resizable_; }
    void setMaximizable(bool on);
    bool isMaximizable() const { return maximizable_; }
    void setTitleBarDoubleClickEnabled(bool on);
    bool isTitleBarDoubleClickEnabled() const { return titleBarDoubleClick_; }

    // ---- 毛玻璃（Windows 11 Acrylic）----
    // 打开后窗口使用系统 Acrylic 背景材质。Windows 11 22H2+ 走非分层窗口 +
    // DirectComposition 透明合成；旧系统自动退化为整体半透明路径，不会失败。
    // opacity 表示表面着色强度（0.25..1，越小越透出系统材质）。
    void setAcrylicBackdrop(bool on, float opacity = 0.88f);
    // 平台确认当前窗口正在使用原生 Acrylic（Win11 + 透明合成呈现器可用）。
    // 控件绘制半透明表面时用它判断是否进入“透出背景”的着色模式。
    bool acrylicBackdropActive() const;
    float acrylicBackdropOpacity() const { return acrylicOpacity_; }
    // 把主题里的不透明表面色转换成 Acrylic 表面色：保留 RGB，alpha 按窗口着色强度与
    // 控件层级系数折算；非 Acrylic 窗口原样返回。
    Color acrylicTint(const Color& base, float factor = 1.f) const;

    // ---- 表面透明度派生（总开关）----
    // 打开（默认）后，凡是用了原生 Acrylic 的窗口（即“透明窗体”），整窗控件表面自动按
    // 窗口着色强度派生 alpha，不需要逐个控件再调 Widget::setDerivedSurfaceOpacity()；
    // 文字、描边、图标、进度/开关/滑杆这类指示器本来就不吃派生，保持原样。
    // 关掉则整窗一律按实色绘制（含弹层的背景压暗层）。
    // 普通（非 Acrylic）窗体：本开关不会让它们变透明——派生强度 k 由 Acrylic 提供，
    // 没有材质时 k=1，等于未开启；要在普通窗体上使用半透明表面，必须显式调用
    // Widget::setDerivedSurfaceOpacity(true) 并由宿主自己给出半透明底色。
    void setSurfaceDerivationEnabled(bool on);
    bool surfaceDerivationEnabled() const { return surfaceDerivation_; }
    // 普通窗体显式指定派生强度：默认 <0 = 只跟随 Acrylic（没有材质就不派生）。
    // 给 >=0 的值后，即使窗口没有 Acrylic，也会按该强度（夹到 0.25..1）派生表面 alpha，
    // 用于"抓屏模糊 / 自绘半透明底"这类没有系统材质的窗体。
    void setSurfaceDeriveOpacity(float k);
    float surfaceDeriveOpacity() const { return surfaceDeriveOverride_; }

    // ---- 高斯模糊毛玻璃背景 ----
    // 抓取窗口背后的桌面，降采样后用三次盒式模糊近似高斯，再以 tintOpacity 的深色底
    // 压暗作为窗口背景。配合半透明主题表面即可得到真正的“毛玻璃”效果。
    void setBackdropBlur(bool on, float radiusDp = 28.f, float tintOpacity = 0.60f);

    void* nativeHandle() const;
    float scaleFactor() const override;
    const std::string& title() const { return title_; }

    // ---- 无边框窗口 + 自定义标题栏 ----
    // 打开后客户区 = 整个窗口，系统标题栏消失；缩放/吸附/最大化过渡仍由系统完成。
    // 拖动标题栏请调 startDrag()（内部走系统的拖动循环，自带 Aero Snap 与贴边最大化）。
    void setFrameless(bool on);
    bool isFrameless() const { return frameless_; }

    // 抬头窗：置顶、不抢焦点、点击穿透、整体半透明。给"跟手的拖拽预览"这类
    // 临时浮窗用 —— 它必须能跨出主窗边界跟光标走，又不能吃鼠标或抢激活。
    // alpha < 0 关掉。平台不支持时是空操作（视觉上退化成普通窗口）。
    void setHeadsUp(float alpha);
    bool isHeadsUp() const { return headsUpAlpha_ >= 0.f; }
    // 只加"点击不激活"（不动外观）：拖拽中的真浮窗用它，
    // 窗口本身还是普通窗口（DWM 圆角/阴影/上屏动画都在），但不会把鼠标捕获抢走。
    void setNoActivate(bool on);
    bool isNoActivate() const { return noActivate_; }
    // 整窗不透明度（0..1）。拖拽时把跟手浮窗压淡，好让落点箭头透上来。
    void setOpacity(float alpha);
    float opacity() const { return opacity_; }
    void startDrag();
    void toggleMaximize();
    bool isMaximized() const;
    // 原生窗体当前的实际圆角（逻辑 dp）。Win11 普通状态 8dp、最大化 0dp、Win10/弹窗 0dp；
    // 铺满客户区的自绘窗体据此让自己的圆角与系统外轮廓一致。
    int cornerRadius() const;
    void minimize();
    // TitleBar 用它把三个系统按钮的位置交给平台层（客户区坐标）：
    // 平台层在 WM_NCHITTEST 里报 RTREDUCE/HTZOOM/HTCLOSE，
    // Windows 11 的 Snap Layouts 浮窗才会在悬停最大化按钮时弹出。
    void setCaptionButtonRects(const Rect& minimize, const Rect& maximize, const Rect& close);
    // 标题栏整条矩形 + 插槽里可交互控件矩形（客户区坐标）。
    // 平台层把前者报 HTCAPTION（可拖动），后者报 HTCLIENT（能收鼠标）。
    void setCaptionBarRect(const Rect& bar);
    void setCaptionInteractiveRects(const std::vector<Rect>& rects);
    // 三个标题栏按钮是否已由平台层接管（点一下系统就处理）。TitleBar 用它决定要不要自己动手。
    bool captionButtonsBySystem() const;

    // 焦点 / 鼠标捕获（框架内部）
    void setFocusWidget(Widget* w);
    // 焦点目标已更新，旧控件尚未做失焦归一化，复合编辑器可在此校验原始输入。
    Signal<Widget*> focusChanging;
    Widget* focusWidget() const { return focus_; }
    uint64_t focusGeneration() const { return focusGeneration_; }
    void setMouseGrab(Widget* w) {
        if (w == mouseGrab_) return;
        Widget* previous = mouseGrab_;
        mouseGrab_ = w;
        if (previous) previous->mouseCaptureLostEvent();
    }
    Widget* mouseGrab() const { return mouseGrab_; }
    // 控件析构时调：把指向它（含后代）的裸指针一律摘掉。
    // 不摘就是下一帧的 UAF —— 删掉一个有焦点/有鼠标抓取的控件（表格编辑框正是）
    // 之后，任何一次按键或移动都会走到已释放的对象上。
    void forgetWidget(const Widget* w);

    // 请某块区域重画（**客户区坐标**，不是屏幕坐标）
    void requestRepaint(const Rect& clientRect);

    // ---- 浮层样式（Tooltip / Dialog / Toast 共用一份）----
    // 挂在窗口上而不是各控件上：这三类浮层都是"窗口级"的，一块窗口盖一次皮就够。
    // 单个浮层仍然可以自己 setStyle 覆盖（Dialog / Tooltip 都有）。
    void setOverlayStyle(const OverlayStyle& s);
    void clearOverlayStyle();
    bool hasOverlayStyle() const { return hasOverlayStyle_; }
    const OverlayStyle& overlayStyle() const;  // 未设过 → 按主题算一份并缓存

    // 视图族（TreeView/TableView）公共段：窗口级备用外观，控件自己的 setStyle 仍然最优先
    void setItemViewStyle(const ItemViewStyle& s);
    void clearItemViewStyle();
    bool hasItemViewStyle() const { return hasItemViewStyle_; }
    const ItemViewStyle& itemViewStyle() const;  // 未设过 → 按主题算一份并缓存
    void notifyStyleChanged() override;        // 主题一换就把上面的缓存作废

    // ---- 主题切换的"穿过底色"淡入 ----
    // 0–90ms 把整窗蒙到当前主题底色，90–180ms 再撤掉。膜色每帧现取 theme().windowBackground，
    // 所以"中点整窗一片新底色"——换色的断点被藏在一块纯色里，视觉上就是
    // "内容淡出到底色、再从新底色里淡回来"。不持有旧帧位图，也不逐字段 tween 主题 token
    // （样式解析只在创建控件/换主题时发生，绝不进帧循环）。
    // Application::setTheme / setThemeDensity 会对所有窗口调用；动画总闸门关着时直接不播。
    void beginThemeFade();
    bool themeFading() const { return themeFade01_ > 0.f && themeFade01_ < 0.999f; }

    // ---- 弹出面板承载形态 ----
    // Overlay：沿用窗口内浮层链（默认，坐标限定在 owner 客户区内）。
    // TopLevel：弹出面板改用独立顶层 PopupWindow，可越过 owner 窗口边界显示。
    // 通过 Window 的开关统一切换，各面板自己按此选择承载方式。
    enum class PopupPanelMode {
        Overlay,
        TopLevel,
    };
    void setPopupPanelMode(PopupPanelMode mode) { popupPanelMode_ = mode; }
    PopupPanelMode popupPanelMode() const { return popupPanelMode_; }
    bool usesTopLevelPopups() const { return popupPanelMode_ == PopupPanelMode::TopLevel; }

    // ---- 浮层链 ----
    // 浮层是窗口级子控件：坐标是客户区坐标，绘制在主控件树之上，命中测试优先。
    // 它们不进 children_，所以不参与布局、也不会被父控件裁剪。
    enum class OverlayPolicy {
        DismissOnOutsideClick,  // 菜单 / 下拉框：点外部或按 Esc 关闭
        Sticky,                 // 常驻浮层：不自动关闭
        InputTransparent,       // Tooltip：只显示，不挡鼠标
        // 模态：铺满客户区的那层对话框。它之下的所有浮层与主控件树都收不到
        // 鼠标与键盘；点外部不关闭（必须显式 closeOverlay），Esc 也不关 ——
        // 关不关、能不能 Esc 关由对话框自己决定（它会在 overlayClosing 里收尾）。
        // Tab 焦点链同时被收进这个浮层内部循环。
        Modal,
    };
    // 接管所有权；同一控件重复加入会被忽略
    void addOverlay(Widget* overlay, OverlayPolicy policy = OverlayPolicy::DismissOnOutsideClick);
    // 释放所有权（调用方负责 delete）
    void removeOverlay(Widget* overlay);
    // 关闭浮层：延迟到本次事件分发结束再 delete，避免在控件自己的事件里自毁
    void closeOverlay(Widget* overlay);
    // 关闭最上层可关闭浮层；返回是否关闭了某个
    bool dismissTopOverlay();
    // 关闭整条浮层链（Esc / 点浮层外部）：从最上层往下逐层关
    void dismissAllOverlays();
    Widget* topOverlay() const;
    // 把已在链上的浮层挪到最上面（不改变它的策略，也不动焦点）。
    // 对话框开着的时候还想把 Toast 显示在遮罩之上，用的就是它 ——
    // 单纯"新加一个浮层"不够：链上的顺序决定绘制顺序，老宿主仍在模态之下。
    void raiseOverlay(Widget* overlay);
    const std::vector<Widget*>& overlays() const { return overlayWidgets_; }
    bool hasOverlay(const Widget* w) const;
    OverlayPolicy overlayPolicy(const Widget* w) const;
    // 当前是否有模态浮层（对话框铺满客户区）。有的话所有输入只喂给它。
    bool hasModalOverlay() const { return topModalIndex() >= 0; }

    // ---- 键盘焦点导航（Tab 链） ----
    // 沿控件树深度优先收集可获得焦点的控件（可见 + 可用 + acceptsFocus），
    // 有模态浮层时链只在模态内部。Tab / Shift+Tab 走它，也可由控件自己调用。
    std::vector<Widget*> focusChain() const;
    // 焦点移到链上的下一个 / 上一个（到头回卷）。返回是否真的移了。
    bool focusNext(bool forward = true);
    // 对某个子树做同样的链式推进（页签条、工具栏这类自成一体的容器用）
    bool focusNextWithin(Widget* root, bool forward = true);

    // ---- Tooltip ----
    // 悬停到带 toolTip() 的控件上，等待 delayMs 后弹出气泡；离开即消失。
    void setToolTipDelay(int delayMs) { toolTipDelayMs_ = delayMs < 0 ? 0 : delayMs; }
    int toolTipDelay() const { return toolTipDelayMs_; }
    // ---- 全局按下通知 ----
    // 给"画在别人身上、却要能被任意一次点击收掉"的临时状态用（Ribbon 的 KeyTip 徽标）。
    // 每次按下不论落在哪个控件上都会回调一次，参数是客户区坐标；返回令牌用于注销。
    int addPressListener(std::function<void(const Point&)> fn);
    // 全局按键前置监听：返回 true = 这次按键被消费掉，不再发给焦点控件。
    // 功能区的 Alt（KeyTip）是窗口级快捷键，不能要求"先点到功能区里"才生效。
    int addKeyListener(std::function<bool(int, int)> fn);
    void removePressListener(int token);
    void removeKeyListener(int token);    void hideToolTip();
    bool isToolTipVisible() const { return tooltip_ != nullptr; }
    // 光标没动但控件挪了（滚动、布局变化）时重新算一次命中：
    // 否则 hover 和气泡会仍挂在滚动前的那一行上。
    // force = true 时即使命中还是同一个控件也补一次 leave/enter——
    // 虚拟列表回收行控件时，同一个控件换了数据，高亮必须重算。
    void refreshHover(bool force = false);
    // 提示文字换了（同一个控件内部换了"行"：工具条条目、列表行、表格格）时重新计时。
    // 窗口只会在命中控件变化时自己排气泡，控件内部换项必须显式叫一次，
    // 否则表现就是"第一个有提示，后面的都不弹"。
    void refreshToolTip();

    // ---- 文件拖入（平台回调） ----
    // 客户区坐标 files 落到某点时：从命中控件开始向上冒泡，第一个返回 true 的吃掉。
    // 有模态浮层时直接拒绝（模态期间不该能拖进新文档）。返回是否被吃掉。
    bool dropFiles(const std::vector<std::string>& files, const Point& clientPos);

    // ---- 拖动过程（平台回调） ----
    // 和 dropFiles 同一套冒泡规则，区别在于：Enter 时问"你接不接受"，第一个接受的
    // 成为本次拖放的目标，之后的 Over / Leave 只发给它 —— 否则每动一像素就要冒泡一次。
    // 返回值是当前 dropEffect（0 = 不接受，平台层会把光标画成禁止符）。
    unsigned dragEnter(const std::vector<std::string>& files, const Point& clientPos, int modifiers,
                       unsigned allowedEffects);
    unsigned dragOver(const std::vector<std::string>& files, const Point& clientPos, int modifiers,
                      unsigned allowedEffects);
    void dragLeave();
    // 本次拖放的当前目标（没有则为 null）。测试与调试用。
    Widget* dropTarget() const { return dropTarget_; }

    // ---- 拖出 ----
    // 把本地文件交给系统拖放（资源管理器、压缩软件、邮件客户端都能接收）。
    // 会阻塞到用户松手为止 —— 这跟资源管理器自己的行为一致，调用点通常是
    // 列表控件的"按下并移动超过阈值"处，不要在 Over 这类高频回调里调。
    // 返回是否真的放置成功（中途取消、按 Esc、没实现拖出的平台都返回 false）。
    bool startFileDrag(const std::vector<std::string>& utf8Paths,
                       unsigned allowedEffects = DropEffectCopy,
                       unsigned* resultEffect = nullptr);

    // ---- 脏区（框架内部） ----
    // 客户区坐标：确保某块区域下一帧重画
    void markDirtyClientRect(const Rect& r);
    // 整窗重画（尺寸变化、上屏缓冲重建时必须调用）
    void invalidateAll();
    bool beginFrame(const Size& clientSize);   // 返回 true 表示本帧需要整窗重画
    const std::vector<Rect>& frameDirtyRects() const { return frameDirty_; }
    void endFrame();
    bool frameNeedsFullRepaint() const { return frameFull_; }

    // ---- 后端回调（框架内部） ----
    void framePaint(Canvas& canvas, const Size& clientSize);
    // 独立顶层弹窗的外投影独立成一张透明图层（伴生分层窗），这里只画投影本身。
    // clientSize = 卡片尺寸 + 四周投影留白，卡片位于 (pad, pad)。
    void framePaintPopupShadow(Canvas& canvas, const Size& clientSize) const;
    void frameResize(const Size& clientSize);
    void framePointer(PointerAction action, const Point& pos, MouseButton button, int buttons, int wheelDelta,
                      int modifiers);
    void framePointerLeave();
    // 触摸按下暂不触发鼠标操作，等到明确点按或拖动。滚动返回已消费的像素。
    TouchResponse frameTouch(const TouchEvent& event);
    Point frameTouchScroll(Point delta);
    void frameTouchCancel();
    bool touchActive() const;
    void frameActivation(bool active) { keyboardActive_ = active; }
    bool keyboardActive() const { return keyboardActive_; }
    void frameKeyPress(int key, int modifiers);
    void frameCharInput(const std::string& text);
    // 输入法：preedit 是组合串（空串=清空），commit 是已确认文本。
    // cursorUtf16 是组合串内的光标位置（UTF-16 码元，-1 = 光标在串尾，即"未提供"）。
    void frameComposition(const std::string& preedit, bool commit, int cursorUtf16 = -1);
    // 焦点控件的插入光标位置（客户区坐标），平台拿它摆候选窗；空矩形表示不需要
    Rect imeCaretRect() const;
    void frameClose();
    // 缩放变了（WM_DPICHANGED）：先给整棵树投递 DpiChangeEvent，再走样式失效链。
    // suggested 是系统建议的新窗口矩形（设备像素），空表示平台没给。
    void frameDpiChanged(float scale, const Rect& suggested = Rect());
    // 自检入口：进程内模拟一次 DPI 变更，走的正是 WM_DPICHANGED 那条生产路径。
    // 单显示器机器上没法真的把窗口拖到另一块屏，跨进程 PostMessage(WM_DPICHANGED)
    // 又拿不到真实分支（平台层靠 wParam 取值，只认自己那条消息），所以留这一个
    // "等同于换屏"的口子给自检与回归用。scale 是缩放比（1.0 / 1.5 / 2.0）。
    void simulateDpiChange(float scale, const Rect& suggested = Rect());
    // 换屏了（DPI 可能没变）：整棵树投递 ScreenChangeEvent。宿主自绘位图的控件
    // 在这里决定要不要按新屏的缩放重采样。
    void frameScreenChanged(int screenIndex, const Rect& screenRect, float scale, const Rect& windowRect);
    CursorShape frameCursorAt(const Point& pos);
    // 动画帧驱动：返回 true 表示还需要下一帧
    bool frameTick(double dtMs);
    // 关闭动画时收尾：用几拍大 dt 把进行中的结构性动画一次走完
    void finishAnimations();

protected:
    // 只绑定原生窗口归属，不阻塞主窗口输入。非模态工具窗口由调用方管理生命周期。
    void setDialogOwner(Window& owner);
    virtual bool closeRequested() { return true; }
    // 顶层弹窗跟随的锚点发生变化时由 owner 调用；只有 PopupWindow 实现了具体重定位。
    virtual void refreshPopupAnchor() {}
    void setFrameBorderVisible(bool visible);
    void setFrameBorder(detail::WindowFrameBorder border);

private:
    friend class Dialog;
    void attachModalOwner(Window& owner);
    void detachModalOwner();
    Window* modalOwner_ = nullptr;
    Window* modalChild_ = nullptr;
    Size minimumWindowSize_{360, 260};
    bool resizable_ = true;
    bool maximizable_ = true;
    bool titleBarDoubleClick_ = true;
    bool backdropBlur_ = false;
    float backdropRadiusDp_ = 28.f;
    float backdropTint_ = 0.60f;
    detail::WindowFrameBorder frameBorder_ = detail::WindowFrameBorder::Client;
    Widget* dispatchMouseTo(Widget* target, const Point& windowPos, MouseAction action, MouseButton button, int buttons,
                            int wheelDelta, int modifiers);
    void updateHover(const Point& windowPos);
    void clearHover();
    // 把一条系统事件投递到整棵树（含浮层）：过滤器与 event() 都照常走一遍。
    // 深度优先、父先子后 —— 父控件（如滚动容器）有机会先吃掉或标记。
    void broadcastEvent(Event& e);
    void broadcastEventTo(Widget* w, Event& e);
    // 浮层命中：从最上层往下找
    Widget* overlayAt(const Point& windowPos) const;
    // 最上层模态浮层的下标；没有返回 -1。它之下的一切都不接收输入。
    int topModalIndex() const;
    void collectFocusables(Widget* w, std::vector<Widget*>& out) const;
    void flushPendingOverlayDeletes();
    void notifyPress(const Point& pos);
    void paintOverlays(Canvas& canvas);
    void paintPopupSurface(Canvas& canvas, const Size& clientSize);
    Rect popupCardRect() const;
    void registerPopupWindow(Window* popup);
    void unregisterPopupWindow(Window* popup);
    friend class PopupWindow;

    // 悬停变化后重新安排气泡：取消旧的、起新的延迟计时
    void scheduleToolTip();
    void onToolTipTimer();
    void showToolTip();

    std::unique_ptr<detail::WindowImpl> impl_;
    std::string title_;
    ImageRef icon_;
    bool shown_ = false;
    bool closing_ = false;
    bool frameless_ = true;   // 本库默认自绘窗口：后端从 CreateWindow 那一刻就用无边框样式
    float headsUpAlpha_ = -1.f;   // <0 = 普通窗口
    bool noActivate_ = false;
    float opacity_ = 1.f;
    float scale_ = 1.0f;
    Widget* focus_ = nullptr;
    uint64_t focusGeneration_ = 1;
    Widget* mouseGrab_ = nullptr;
    struct TouchState;
    std::unique_ptr<TouchState> touch_;
    bool keyboardActive_ = true;
    Widget* hover_ = nullptr;
    std::vector<std::pair<int, std::function<void(const Point&)>>> pressListeners_;
    std::vector<std::pair<int, std::function<bool(int, int)>>> keyListeners_;
    int nextPressToken_ = 1;
    int nextKeyToken_ = 1;

    int toolTipDelayMs_ = 600;
    int toolTipTimer_ = 0;
    Widget* toolTipAnchor_ = nullptr;
    Widget* tooltip_ = nullptr;
    Point lastPointer_;
    // 模态浮层弹出前的焦点：关掉模态时还给它（对话框关完，焦点该回到打开它的按钮上）
    std::vector<std::pair<Widget*, Widget*>> modalFocusHistory_;
    void restoreModalFocus(Widget* overlay, bool wasTopModal);

    std::vector<Widget*> overlayWidgets_;
    std::vector<OverlayPolicy> overlayPolicies_;
    struct OverlayAnchorTracking {
        Widget* overlay = nullptr;
        Guard overlayGuard;
        Widget* anchor = nullptr;
        Guard anchorGuard;
        Rect anchorLocal;
        Rect lastWindowRect;
        std::function<void(const Rect&)> reposition;
    };
    std::vector<OverlayAnchorTracking> overlayAnchors_;
    // 已从浮层链摘除、正在播关闭缩放动画的浮层；动画结束后再释放。
    std::vector<Widget*> closingOverlays_;
    std::vector<Window*> popupWindows_;
    PopupPanelMode popupPanelMode_ = PopupPanelMode::TopLevel;
    bool popupMode_ = false;
    bool popupActivate_ = true;
    bool popupBlocksOwnerInput_ = true;
    bool popupShadow_ = true;
    bool popupBackdrop_ = true;
    bool acrylicBackdrop_ = false;
    float acrylicOpacity_ = 0.88f;
    bool surfaceDerivation_ = true;
    float surfaceDeriveOverride_ = -1.f;
    int popupPadding_ = 0;
    int popupRadiusDp_ = 8;
    float popupReveal_ = 1.f;
    Point popupRevealOrigin_;
    // 主题切换淡入进度（0 = 不蒙、1 = 走完）；蒙皮 alpha 由它取三角波。
    float themeFade01_ = 0.f;
    Window* popupOwner_ = nullptr;
    Window* popupParent_ = nullptr;
    Widget* popupContent_ = nullptr;
    void syncPopupShadowLayer();
    std::vector<Widget*> pendingDelete_;
    int eventDispatchDepth_ = 0;

    // 本次拖放的目标控件：Enter 时定下来，Over / Leave 只发给它。
    // 平台的 DragOver 每几十毫秒来一次，每次都从头冒泡问一遍"你接不接受"没有意义。
    Widget* dropTarget_ = nullptr;
    void leaveDropTarget();

    // 浮层样式：style_ 只在使用方 setOverlayStyle 后有意义；
    // 否则 cachedStyle_ 装按主题算出来的那份（主题一换就作废重算）。
    OverlayStyle overlayStyleData_;
    mutable OverlayStyle overlayCached_;
    bool hasOverlayStyle_ = false;

    // 视图族公共段：未设过时 itemViewStyle() 返回缓存的主题基线；
    // 控件只在 hasItemViewStyle() 为真时才叠加，保证默认像素不变。
    ItemViewStyle itemViewStyleData_;
    mutable ItemViewStyle itemViewCached_;
    mutable bool itemViewCacheDirty_ = true;
    bool hasItemViewStyle_ = false;
    mutable bool overlayCacheDirty_ = true;

    TileGrid dirty_;
    std::vector<Rect> frameDirty_;
    bool frameFull_ = true;
    bool framePendingFull_ = false;
    bool paintedOnce_ = false;
};

} // namespace nui
