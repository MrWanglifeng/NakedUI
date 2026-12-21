// NakedUI - 控件基类
#pragma once

#include "application.h"
#include "nakedui/graphics/canvas.h"
#include "event.h"
#include "nakedui/graphics/geometry.h"
#include "guard.h"
#include "signal.h"
#include "nakedui/theme/theme.h"
#include "visual_paint.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nui {

class Layout;
class Window;

// 控件树节点：父子所有权 + 保留模式绘制 + 事件冒泡
//
// 继承 Trackable：控件是最典型的"回调比对象活得久"的场景（定时器、任务队列、
// 跨线程渲染回投），继承之后就自动有 guard()，外部 connect/post 直接传它。
class Widget : public Trackable {
public:
    Widget();
    explicit Widget(Widget* parent);
    virtual ~Widget();

    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;

    // ---- 控件树 ----
    Widget* parent() const { return parent_; }
    const std::vector<Widget*>& children() const { return children_; }
    // 接管所有权
    void addChild(Widget* child);
    // 释放所有权（调用方负责 delete）
    void releaseChild(Widget* child);
    void setParent(Widget* parent);

    // 命中测试：localPos 为当前控件坐标系（虚函数：滚动视图要按视口裁剪）
    virtual Widget* childAt(const Point& localPos) const;
    // 指针移动旁听：窗口在每次移动时沿"窗口 → 目标控件"这条链逐个回调，
    // 不管事件最后被谁吃掉。滚动视图靠它判定"光标是否压在滚动条边缘带上" ——
    // 边缘带常常压在格内容（按钮/勾选）上面，走正常派发会被它们截走。
    virtual void observePointerMove(const Point& localPos) { (void)localPos; }
    Window* window() const;
    bool isWindow() const { return isWindow_; }

    // 动画登记表：setAnimated(true) 的控件挂在这里。
    // Window::frameTick 只扫这张表，不再每帧深度遍历整棵控件树——
    // 后者是 O(可见树全量)，和"有几个控件在动"无关，是 Ribbon/Dock 这种
    // 上千节点界面的真正瓶颈。表里的指针由 setAnimated/析构维护，保证不悬空。
    static const std::vector<Widget*>& animatedWidgets();

    // 子控件坐标系相对本控件的平移（滚动视图用；默认不动）。
    // 只影响"画到哪、点到哪、脏区在哪"，不改子控件的 geometry，
    // 所以滚动一帧只是改一个整数，不触发任何重排。
    virtual Point childOffset() const { return Point(0, 0); }
    // 面板实际铺底颜色：分割器据此让两侧把手背景分别贴合相邻面板。
    // 默认透明 = 调用方（如 Splitter）沿用自身把手样式。
    virtual Color backgroundColor() const { return Color(0, 0, 0, 0); }

    // ---- 几何 ----
    const Rect& geometry() const { return geo_; }
    virtual void setGeometry(const Rect& r);
    void move(int x, int y);
    virtual void resize(int w, int h);
    // 控件自身坐标系矩形 (0,0,w,h)
    Rect rect() const { return Rect(0, 0, geo_.w, geo_.h); }
    int x() const { return geo_.x; }
    int y() const { return geo_.y; }
    int width() const { return geo_.w; }
    int height() const { return geo_.h; }
    Point mapToGlobal(const Point& local) const;
    Point mapFromGlobal(const Point& global) const;
    Rect globalRect() const;
    // 相对窗口客户区的矩形（不含窗口在屏幕上的位置）
    Rect windowRect() const;
    // 浮层用：只建立父链与所有权，不进入 children_，不参与父布局
    void adoptTransient(Widget* child);
    void releaseTransient(Widget* child);

    // ---- 状态 ----
    bool isVisible() const { return visible_; }
    virtual void setVisible(bool on);
    bool isEnabled() const;
    virtual void setEnabled(bool on);
    bool hasFocus() const;
    void setFocus();
    virtual bool acceptsFocus() const { return false; }

    void setCursor(CursorShape c) { cursor_ = c; }
    CursorShape cursor() const { return cursor_; }

    // 悬停提示：非空时窗口在悬停延迟到点后弹气泡（继承给子控件，子控件自己的优先）
    void setToolTip(std::string tip) { toolTip_ = std::move(tip); }
    const std::string& toolTip() const { return toolTip_; }

    // ---- 尺寸策略 ----
    virtual Size sizeHint() const;
    virtual Size minimumSizeHint() const;
    // 给定宽度下想要多高。换行文本必须按真实宽度量，否则 320 宽量的高度放到 300 宽里
    // 会少算一行、和下一块字叠在一起。返回 -1 表示"与宽度无关"（默认）。
    virtual int heightForWidth(int width) const { (void)width; return -1; }
    Size minimumSize() const;
    void setMinimumSize(const Size& s);
    void setFixedSize(const Size& s);
    // 布局口径的期望尺寸：setFixedSize() 定死的尺寸压过一切；否则取
    // max(sizeHint(), minimumSize())。容器（Layout / Ribbon 列宽）都该用它，
    // 而不是自己手写 max(hint, min) —— 手写就会漏掉"显式定死"这一层。
    Size preferredSize() const;
    // 调用方是否已明确指定过尺寸。子类覆盖 sizeHint() 时应该先看这个：
    // 显式尺寸压过内容尺寸，否则一张 400×240 的图会向布局要 240 高，把整行撑变形。
    bool hasExplicitSize() const { return hasExplicitMin_; }
    Size explicitSize() const { return explicitMin_; }
    // 是否被 setFixedSize() 定死（宽度高度都不许再由内容撑开/压扁）
    bool hasFixedSize() const { return hasFixed_; }
    Size fixedSize() const { return fixed_; }
    void adjustSize();
    // 尺寸需求变了（如文字改变）：请父布局重新排一次
    void updateGeometry();

    // ---- 绘制 ----
    void update();               // 请求重绘整个控件
    void update(const Rect& r);  // 局部重绘（客户区坐标归到 tile）
    virtual void paintTree(Canvas& c);
    // 带视口裁剪的绘制：cull 是本控件坐标系里的可见区（空 = 不裁）。
    // 与 cull 不相交的子控件整棵子树都不录指令——这就是滚动视图的性能来源。
    virtual void paintTreeCulled(Canvas& c, const Rect& cull);
    virtual void paint(Canvas& c) { (void)c; }

    // ---- 动画 ----
    // 打开后窗口每帧回调 animate()，帧率跟随显示器刷新率
    void setAnimated(bool on);
    virtual bool isAnimated() const { return animated_; }
    void setMotionEnabled(bool on) { motionEnabled_ = on; }
    bool motionEnabled() const;
    void setAccessibleLabel(std::string label) { accessibleLabel_ = std::move(label); }
    const std::string& accessibleLabel() const { return accessibleLabel_; }
    // 稳定状态键，供 Android 重建和宿主快照使用。空键不参与保存。
    void setStateId(std::string id) { stateId_ = std::move(id); }
    const std::string& stateId() const { return stateId_; }
    // 全库正在动画态的控件数。调度层靠它判断"要不要进帧驱动"，
    // 也用它省掉"已经没人动还每轮消息都走一遍树"的浪费。
    static int animatedCount();

    // ---- 图层缓存 ----
    // 打开后，本控件（含子树）的内容被光栅化到一张离屏位图里缓存；
    // 只要内容哈希没变，之后每帧只做一次带 alpha 的 blit。
    // 收益场景：整块平移（滚动、拖拽）、内容不变却要反复重绘的卡片。
    // 代价：w×h×4 字节显存/内存，且必须整块在视口内才会启用（部分可见时走普通路径）。
    void setLayered(bool on);
    bool isLayered() const { return layered_; }
    int layerId() const { return layerId_; }

    // ---- 视觉原料 ----
    // 组透明度：本控件连同整棵子树先离屏合成，再整体乘 alpha 叠上去。
    // 和"把每个颜色乘 alpha"不同，子树内部重叠处不会互相透出（真组透明）。
    // 代价：alpha<1 时该控件区域内每个 tile 多一次离屏 + 一次合成；
    // 且会**跳过图层缓存**（离屏结果本身就带透明度，缓存会双重衰减）。
    void setOpacity(float a);
    float opacity() const { return opacity_; }

    // 派生表面透明度：本控件及其子树的“表面底色”按所在 Acrylic 窗口的着色强度（0..1）
    // 自动派生 alpha，文字、描边、图标保持不透明；非 Acrylic 窗口或 k=1 时不生效。
    // 用于透明窗体/透明侧栏内部，避免里面控件仍是实心色块。
    void setDerivedSurfaceOpacity(bool on);
    bool derivedSurfaceOpacity() const { return derivedSurfaceOpacity_; }
    // 自身或任一祖先声明了派生表面透明度：弹出面板据此判断“父部件是否透明”，
    // 命中才派生，否则按普通不透明弹层绘制。
    bool inDerivedSurfaceOpacityTree() const;

    // 外部装饰：在「本控件 + 全部子控件」都画完之后追加一次，坐标系是本控件局部坐标。
    // 任何控件都能挂，不需要继承 —— 选中框、错误红框、序号徽标都走这里。
    // 注意到装饰层拿不到 hover 状态：它是"静态叠加"，要响应悬停请用控件自己的 Style。
    void setDecorPaint(const VisualPaint& p);
    const VisualPaint& decorPaint() const { return decor_; }

    // 焦点环是否可见（focus-visible 语义）：鼠标点出来的焦点不该画环，键盘导航出来的才画。
    // 这个库还没有 Tab 导航，所以鼠标路径统一置 false；将来加导航时在那边置 true。
    void setFocusVisible(bool on) {
        if (focusVisible_ == on) return;
        focusVisible_ = on;
        update();
    }
    bool focusVisible() const { return focusVisible_; }

    // 圆角裁剪：子控件内容不溢出圆角（卡片里放列表、头像叠加这类场景）。
    // 0 表示不裁。半径按逻辑像素，跟随 DPI。
    void setClipRadius(int r);
    int clipRadius() const { return clipRadius_; }

    // 子控件裁剪区（本地坐标，空 = 不裁）：只影响子控件，不影响自己画的背景。
    // 用途：滚动带（CommandGroup 的翻页、滚动视图内容区）里"半露"的子控件要按视口裁一刀，
    // 否则它会画到两端箭头上、也能接住视口外的鼠标。
    void setChildrenClip(const Rect& r);
    const Rect& childrenClip() const { return childrenClip_; }

    // 顶层焦点光晕（PipeUI GlowEffect 语义）：输入类控件返回自身轮廓与光晕颜色/强度，
    // Window 在最外层绘制通道统一画在控件之外的柔光，再把控件本体重绘盖住内部。
    // rect 为控件本地坐标，radius 为逻辑圆角（与控件自己绘制时收到的值一致）。
    // radius 与 Canvas 圆角同为逻辑 dp；Window 绘制顶层光晕时统一交给 Canvas 换算一次。
    struct FocusGlowSpec {
        Rect rect;
        int radius = 0;
        Color color;
        float strength = 1.f;
    };
    virtual bool focusGlow(FocusGlowSpec& out) const {
        (void)out;
        return false;
    }
    // 浮层阴影：控件矩形之外还有多少像素是需要画的（设备像素）。
    // Window::paintOverlays 默认把浮层裁到自身矩形，阴影会被整圈切掉 ——
    // 直边看不见阴影，只有圆角缺口那一小块（矩形内、又没被背景覆盖）
    // 把多层 alpha 全叠上，看起来就是角上的"黑三角"。
    // 有外投影的浮层（菜单）覆盖这个值，裁剪框会被放大这么多。
    virtual int shadowExtent() const { return 0; }
    // 窗口给弹出浮层自动画外投影时登记的外扩量（设备像素）。与控件自己声明的
    // shadowExtent 取较大者，用于脏区/裁剪，保证阴影动画和收起时不残留。
    int paintedShadowExtent() const { return shadowExtent() > overlayShadowPad_ ? shadowExtent() : overlayShadowPad_; }
    // 控件实际需要向自身矩形外绘制/重绘/裁剪让出的像素：浮层阴影 + 一体式 hover/pressed 光晕。
    int paintOverflowExtent() const;
    int paintGlowPadding() const;
    // 供 Window 为浮层/弹窗根控件补画自身光晕（普通子控件由父级绘制树统一调用）。
    void paintOwnGlow(Canvas& canvas);
    void setOverlayShadowPad(int px) { overlayShadowPad_ = px > 0 ? px : 0; }
    int overlayShadowPad() const { return overlayShadowPad_; }
    // 作为浮层时：底板是否走"高斯模糊背景"（窗口把已模糊的整屏底图裁到本浮层下，
    // 再叠一层深色蒙版；浮层自己的背景应使用半透明 popupSurface 让模糊透出来）。
    virtual bool usesBackdropBlur() const { return false; }
    // 作为浮层时的圆角半径（逻辑 dp，0 = 直角；Canvas 内部统一换算一次）。窗口对浮层的模糊底图、
    // 蒙版和整棵内容树都按这个圆角做掩膜裁剪，否则圆角面板的四个角外会漏出方形底图/蒙版。
    virtual int overlayCornerRadius() const { return 0; }
    // 浮层打开动画：由 Window::addOverlay 统一启动，进度 0..1（1 = 静止）。
    // 缩放原点 overlayOrigin 是窗口客户区坐标（通常就是触发弹层的鼠标点击点）。
    virtual bool overlayAnimatesOpen() const { return true; }
    float overlayReveal() const { return overlayReveal_; }
    void setOverlayReveal(float v) { overlayReveal_ = v; }
    float& overlayRevealRef() { return overlayReveal_; }
    const Point& overlayOrigin() const { return overlayOrigin_; }
    void setOverlayOrigin(const Point& p) { overlayOrigin_ = p; }
    // 作为 InputTransparent 浮层时，允许个别区域（如 Toast 卡片 / 关闭按钮）参与命中测试：
    // local 是相对本浮层左上角的坐标，返回 true 则该处照常派发给本浮层（并拦住下面的控件），
    // 其余位置仍然整层穿透。默认 false = 纯展示、整层不吃鼠标。
    virtual bool overlayPointerHit(const Point& local) const {
        (void)local;
        return false;
    }
    // 作为浮层时：是否要压在模态遮罩之上。默认 false（和模态同层，按加入顺序画）。
    // 只有"纯提示、不参与交互"的浮层会打开它 —— 现在只有 Toast 宿主。
    // 意义：对话框开着时弹的提示仍然看得见，而输入照样全落在对话框上。
    virtual bool overlayAboveModal() const { return false; }
    // 返回 true 表示还要下一帧
    virtual bool animate(double dtMs) {
        (void)dtMs;
        return false;
    }

    // ---- 样式 ----
    // 作用域主题覆盖：设在本控件上，整棵子树解析样式时都用它（"侧栏用浅色"这类场景）。
    // 优先级：控件显式 Style > 最近的 themeOverride > Application 全局主题。
    void setThemeOverride(const Theme& t);
    void clearThemeOverride();
    bool hasThemeOverride() const { return themeOverride_ != nullptr; }

    // 换主题/换覆盖时由 Application 或 setThemeOverride 向下调用。
    // 控件在这里清掉已解析的 Style 缓存，帧循环里不再重算。
    virtual void notifyStyleChanged();

    // ---- 动画 ----
    // 由 anim::Animation::attach 维护；动画期间控件跳过图层缓存
    void beginAnimating();
    void endAnimating();
    bool isAnimating() const { return animCount_ > 0; }

    // ---- 事件 ----
    // 统一入口：eventFilter（本控件挂的，任意一个返回 true 就吃下）→ event() → 具体虚函数。
    // 返回 true 表示"这件事到此为止"（Qt 的 sendEvent 语义：accepted 也算处理）。
    bool sendEvent(Event& e);
    // 沿父链逐个问"有没有过滤器要拦"——窗口在派发给最深的子控件之前先跑这一趟，
    // 换屏/DPI 通知、全局拖放高亮这类跨控件逻辑就挂在这里。
    bool filteredBy(Event& e);
    // 过滤器不取所有权；重复装同一枚直接忽略。
    void installEventFilter(EventFilter* f);
    void removeEventFilter(EventFilter* f);
    bool hasEventFilter() const { return !filters_.empty(); }

    virtual bool mousePressEvent(MouseEvent&) { return false; }
    virtual bool mouseReleaseEvent(MouseEvent&) { return false; }
    virtual bool mouseMoveEvent(MouseEvent&) { return false; }
    virtual bool mouseDoubleClickEvent(MouseEvent&) { return false; }
    virtual bool wheelEvent(MouseEvent&) { return false; }
    virtual bool keyPressEvent(KeyEvent&) { return false; }
    virtual bool keyReleaseEvent(KeyEvent&) { return false; }
    virtual bool charInputEvent(KeyEvent&) { return false; }
    // 输入法：preedit 是"还没上屏的候选串"（UTF-8，空串表示清空），commit 是已确认文本。
    // 内核不认识 IME，只认这个回调；平台层负责把系统输入法的组合串翻译过来。
    virtual void compositionEvent(const std::string& preedit, bool commit) {
        (void)preedit;
        (void)commit;
    }
    // 组合串内部的插入位置（UTF-16 码元，相对 preedit 起点）。IMM32 的
    // GCS_CURSORPOS 就是按 UTF-16 给的：用户可以在候选串中间移动光标，
    // 候选窗与 preedit 内的竖线都得跟着走。默认什么都不做。
    virtual void compositionCursorEvent(int utf16Offset) { (void)utf16Offset; }
    virtual bool isComposing() const { return false; }
    virtual bool isTextInput() const { return false; }
    // 输入法候选窗该贴在哪儿：返回**窗口客户区坐标**里的插入光标矩形；
    // 空矩形表示本控件不要输入法。
    virtual Rect inputMethodRect() const { return Rect(); }
    // 窗口要强行关掉这个浮层之前的回调（Esc / 点外部 / 关整条浮层链）：
    // 用它把焦点还回去、或者级联关掉自己开的子浮层。
    virtual void overlayClosing() {}
    virtual void overlayClosed() {}
    virtual void enterEvent() {}
    virtual void leaveEvent() {}
    // 系统抢走鼠标捕获时可能收不到 Release，控件应取消拖动及定时器。
    virtual void mouseCaptureLostEvent() {}
    virtual void focusInEvent() {}
    virtual void focusOutEvent() {}
    virtual void resizeEvent(const Size& oldSize) { (void)oldSize; }
    // 文件拖入：Enter 返回 true 才算"这个控件接收拖放"，之后它才会收到 Over / Leave / Drop。
    // 默认全拒 —— 不接受拖放的控件不该被迫实现这三个。
    //
    // Over 里要做的事只有一件：按落点更新 dropEffect（决定光标是"复制"还是"移动"）。
    // 这里**每几毫秒就会调一次**，别在里面重排布局或读磁盘。
    virtual bool dragEnterEvent(DropEvent&) { return false; }
    virtual bool dragOverEvent(DropEvent&) { return false; }
    virtual void dragLeaveEvent(DropEvent&) {}
    // 松手放下（DropEvent 带文件列表与落点）
    virtual bool dropEvent(DropEvent&) { return false; }
    // 窗口换了显示器 / 换 DPI：默认什么都不做，只有需要重算像素量的控件（图层缓存、
    // 图片缩放、字形图集）才覆盖。返回后窗口会重排 + 全量重绘。
    virtual void screenChangeEvent(ScreenChangeEvent&) {}
    virtual void dpiChangeEvent(DpiChangeEvent&) {}

    // ---- 布局 ----
    void setLayout(std::unique_ptr<Layout> layout);
    Layout* layout() const { return layout_.get(); }
    void relayout();

    // ---- 信号 ----
    Signal<> destroyed;

    // 主题
    // 生效主题：沿父链找最近的覆盖，找不到就用 Application 全局主题
    const Theme& theme() const;
    // 设备缩放比（无窗口时按主显示器）
    virtual float scaleFactor() const;
    // 逻辑像素 -> 设备像素（与 Canvas::dp 同一口径，方便在 paint 之外算尺寸）
    int dp(int v) const;

    // 缩放比变了，按比例重算"已经落成设备像素"的量（固定/最小尺寸 + 布局外边距间距）。
    // setFixedSize 之类收的是设备像素，换屏后不会自己变，这里统一补一刀。
    void rebaseForScale(float factor);
    // 这批设备像素是**按哪个缩放比**算出来的。setFixedSize / setMinimumSize 落值时记下，
    // 换屏后拿它和新比例比 —— 不能像以前那样"等第一次 notifyStyleChanged 才记"：
    // 控件在第一次换屏之前根本没被通知过，比例一记就成了新值，这次换屏整个漏掉，
    // 再换回来时又按"新比例"折一次，于是越折越小、回不到原样。
    float pxScale() const { return pxScale_; }
    void setPxScale(float s) { pxScale_ = s; }

protected:
    void scheduleLayout() { layoutDirty_ = true; }
    // Qt 的 event()：把 Event 分派给对应的具体虚函数。子类覆盖它来截获整类事件
    // （例如"所有按键都先走快捷键表"），而不是逐个虚函数重写。
    virtual bool event(Event& e);

    Widget* parent_ = nullptr;
    std::vector<Widget*> children_;
    Rect geo_;
    bool visible_ = true;
    bool enabled_ = true;
    bool isWindow_ = false;
    bool layoutDirty_ = true;
    bool animated_ = false;
    bool motionEnabled_ = true;
    std::string accessibleLabel_;
    std::string stateId_;
    static int s_animatedCount;
    static std::vector<Widget*> s_animWidgets;
    VisualPaint decor_;
    bool focusVisible_ = true;   // 程序性聚焦默认算"用户看得见"，鼠标路径会关掉
    bool layered_ = false;
    float opacity_ = 1.f;
    bool derivedSurfaceOpacity_ = false;
    int clipRadius_ = 0;
    Rect childrenClip_;   // 空 = 不裁子控件
    std::unique_ptr<Theme> themeOverride_;
    int animCount_ = 0;
    mutable int layerId_ = 0;  // 首次用到时才分配，全局唯一
    Size explicitMin_;
    bool hasExplicitMin_ = false;
    Size fixed_;
    bool hasFixed_ = false;
    float pxScale_ = 0.f;   // 上面那批设备像素按哪个缩放比算的（0 = 还没有设备像素量）
    float overlayReveal_ = 1.f;
    Point overlayOrigin_{0, 0};
    int overlayShadowPad_ = 0;
    CursorShape cursor_ = CursorShape::Arrow;
    std::string toolTip_;
    std::unique_ptr<Layout> layout_;
    std::vector<EventFilter*> filters_;   // 不持有所有权
};

} // namespace nui
