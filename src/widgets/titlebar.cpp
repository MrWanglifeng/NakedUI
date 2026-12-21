// NakedUI - 自绘标题栏
#include <cmath>
#include "nakedui/widgets/titlebar.h"
#include "nakedui/widgets/titlebarbutton.h"

#include "nakedui/graphics/icon.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/image.h"
#include "nakedui/widgets/label.h"
#include "motion_util.h"

#include <algorithm>
#include <utility>

namespace nui {

namespace {
// 标题栏插槽里的纯信息展示控件（文本标签、静态图片）：不接收点击，也不应该把
// HTCAPTION 区挖掉，否则按住它们拖不动窗口。按钮、下拉框等交互控件仍按 HTCLIENT 处理。
bool isTitleInfoWidget(const Widget* w) {
    return dynamic_cast<const Label*>(w) != nullptr || dynamic_cast<const Image*>(w) != nullptr;
}
}  // namespace

TitleBar::TitleBar(const std::string& title, Widget* parent) : Widget(parent), title_(title) {
    // 高度锁死、宽度交给布局拉伸（竖排布局的交叉轴会铺满）
    setMinimumSize(Size(0, barHeight()));
}

void TitleBar::setTitle(const std::string& title) {
    if (title_ == title) return;
    title_ = title;
    update();
    updateGeometry();
}

void TitleBar::setMinimizeVisible(bool on) {
    if (showMinimize_ == on) return;
    showMinimize_ = on;
    update();
    updateGeometry();
    syncCaptionRects();
}

void TitleBar::setMaximizeVisible(bool on) {
    if (showMaximize_ == on) return;
    showMaximize_ = on;
    update();
    updateGeometry();
    syncCaptionRects();
}

void TitleBar::setCloseVisible(bool on) {
    if (showClose_ == on) return;
    showClose_ = on;
    update();
    updateGeometry();
    syncCaptionRects();
}

// 默认比正文控件矮一档：系统标题栏本来就该紧凑。
    // 34dp 在 125% DPI 下是 42px —— 30dp(38px) 偏紧，图标和文字贴着上下沿；
    // 再高就逼近正文控件高度（controlHeight 也是 34dp 量级），失去标题栏的层次。
int TitleBar::barHeight() const { return dp(barHeightDp_ > 0 ? barHeightDp_ : 34); }

// 窗口按钮：宽比高**明显大**一档（46dp 宽 / 标题带 34~44dp 高）。
// 早期 38dp 配 34dp 的带子，两者几乎正方 —— 三颗并排看着像三个方格子，
// 和 Windows / Office 那种"宽扁按钮"不是一回事。
int TitleBar::buttonWidth() const { return dp(buttonWidthDp_ > 0 ? buttonWidthDp_ : 46); }

void TitleBar::setBarHeight(int logicalPx) {
    if (barHeightDp_ == logicalPx) return;
    barHeightDp_ = logicalPx;
    setMinimumSize(Size(0, barHeight()));
    layoutSlots();
    updateGeometry();
    update();
}

void TitleBar::setButtonWidth(int logicalPx) {
    if (buttonWidthDp_ == logicalPx) return;
    buttonWidthDp_ = logicalPx;
    layoutSlots();
    updateGeometry();
    update();
}

void TitleBar::setGlyphSize(int logicalPx) {
    if (glyphSizeDp_ == logicalPx) return;
    glyphSizeDp_ = logicalPx;
    update();
}

void TitleBar::setGlyphStroke(float px) {
    if (glyphStrokePx_ == px) return;
    glyphStrokePx_ = px;
    update();
}

void TitleBar::setTitleCentered(bool on) {
    if (titleCentered_ == on) return;
    titleCentered_ = on;
    update();
}

void TitleBar::resetMetrics() {
    barHeightDp_ = 0;
    buttonWidthDp_ = 0;
    glyphSizeDp_ = 0;
    glyphStrokePx_ = 0.f;
    setMinimumSize(Size(0, barHeight()));
    layoutSlots();
    updateGeometry();
    update();
}

int TitleBar::slotHeight() const {
    // 插槽控件不能高过标题栏本身：标题栏一矮，塞进去的按钮也得跟着收
    return std::max(dp(18), std::min(dp(theme().controlHeight), barHeight() - dp(4)));
}

Size TitleBar::sizeHint() const {
    // 标题栏横向铺满：宽度只给个下限，由布局拉伸。
    // 插槽按内容算宽，这样"标题栏里加了东西"会自然把最小宽度顶上去。
    int slot = 0;
    for (Widget* w : leading_) {
        if (w && w->isVisible()) slot += w->sizeHint().w + dp(8);
    }
    for (Widget* w : trailing_) {
        if (w && w->isVisible()) slot += w->sizeHint().w + dp(8);
    }
    int buttons = 0;
    if (showMinimize_) buttons += buttonWidth();
    if (showMaximize_) buttons += buttonWidth();
    if (showClose_) buttons += buttonWidth();
    return Size(dp(160) + slot + buttons, barHeight());
}

Size TitleBar::minimumSizeHint() const {
    int buttons = 0;
    if (showMinimize_) buttons += buttonWidth();
    if (showMaximize_) buttons += buttonWidth();
    if (showClose_) buttons += buttonWidth();
    return Size(dp(60) + buttons, barHeight());
}

void TitleBar::layoutSlots() {
    const int h = height();
    if (h <= 0) return;
    const int sh = slotHeight();
    const int top = std::max(0, (h - sh) / 2);
    const int gap = dp(8);
    // 插槽控件**不再被拉到整条槽高**：以前一律 setGeometry(..., sh)，于是 26dp 的主题
    // 下拉、24dp 的工具条全被撑成 43，视觉上就贴死在标题带上下边上。现在按控件自己的
    // sizeHint 高取小、垂直居中，槽高只当上限（这是库侧口径，宿主无需各自补救）。
    auto slotBox = [&](Widget* w) {
        const int want = w->sizeHint().h;
        const int hh = want > 0 ? std::min(sh, want) : sh;
        return std::pair<int, int>(std::max(0, (h - hh) / 2), hh);
    };

    // trailing 从右往左贴着窗口按钮排（按添加顺序从右到左，第一个加的最靠右）
    // 基准是**最左边那个按钮**的 x：按钮三个是 最小化/最大化/关闭 自左向右排，
    // 拿关闭的 x 当基准会把插槽塞到最大化和关闭中间去。
    int right = width();
    if (!buttonRect(Btn::Minimize).isEmpty()) right = buttonRect(Btn::Minimize).x;
    else if (!buttonRect(Btn::Maximize).isEmpty()) right = buttonRect(Btn::Maximize).x;
    else if (!buttonRect(Btn::Close).isEmpty()) right = buttonRect(Btn::Close).x;
    right -= dp(4);
    for (auto it = trailing_.rbegin(); it != trailing_.rend(); ++it) {
        Widget* w = *it;
        if (!w) continue;
        if (!w->isVisible()) {
            w->setGeometry(Rect(right, top, 0, sh));
            continue;
        }
        // 按内容取宽，但给标题留出 dp(80)：窗口极窄时先压插槽、别把标题挤成零宽
        const int avail = std::max(0, right - dp(80) - dp(14));
        const int ww = std::min(w->sizeHint().w, avail);
        const auto box = slotBox(w);
        right -= ww;
        w->setGeometry(Rect(right, box.first, ww, box.second));
        right -= gap;
    }

    // leading 从左内边距往后排
    int x = dp(14);
    for (Widget* w : leading_) {
        if (!w) continue;
        if (!w->isVisible()) {
            w->setGeometry(Rect(x, top, 0, sh));
            continue;
        }
        const int avail = std::max(0, right - dp(40) - x);
        const int ww = std::min(w->sizeHint().w, avail);
        const auto box = slotBox(w);
        w->setGeometry(Rect(x, box.first, ww, box.second));
        x += ww + gap;
    }

    // 插槽几何一变，平台层的"这块是客户区（能收鼠标）"就必须跟着变。
    // 以前只在 notifyStyleChanged 里报一次：宿主在构造之后再 addTrailingWidget(
    // 联系我们 / 关于 / 搜索…)，那份矩形表就停在旧内容上，新部件落进 HTCAPTION
    // 区 —— 表现就是"标题栏里这几颗按钮点了毫无反应，但同一个控件的 QAT 好使"。
    // 放在 layoutSlots 末尾是唯一不漏的位置：增、删、DPI 重排、内容伸缩都经过这里。
    syncCaptionRects();
}

Rect TitleBar::titleRect() const {
    int left = dp(14);
    for (Widget* w : leading_) {
        if (w && w->isVisible() && w->width() > 0) left = std::max(left, w->geometry().right() + dp(8));
    }
    int right = width() - dp(8);
    for (Widget* w : trailing_) {
        if (w && w->isVisible() && w->width() > 0) right = std::min(right, w->geometry().x - dp(8));
    }
    if (!buttonRect(Btn::Minimize).isEmpty()) right = std::min(right, buttonRect(Btn::Minimize).x);
    else if (!buttonRect(Btn::Maximize).isEmpty()) right = std::min(right, buttonRect(Btn::Maximize).x);
    else if (!buttonRect(Btn::Close).isEmpty()) right = std::min(right, buttonRect(Btn::Close).x);
    return Rect(left, 0, std::max(0, right - left), height());
}

void TitleBar::addLeadingWidget(Widget* w) {
    if (!w) return;
    if (w->parent() != this) addChild(w);
    leading_.push_back(w);
    layoutSlots();
    updateGeometry();
    update();
}

void TitleBar::addTrailingWidget(Widget* w, int index) {
    if (!w) return;
    if (w->parent() != this) addChild(w);
    const int n = static_cast<int>(trailing_.size());
    if (index < 0 || index > n) trailing_.push_back(w);
    else trailing_.insert(trailing_.begin() + index, w);
    layoutSlots();
    updateGeometry();
    update();
}

void TitleBar::removeSlotWidget(Widget* w) {
    if (!w) return;
    bool found = false;
    if (auto it = std::find(leading_.begin(), leading_.end(), w); it != leading_.end()) {
        leading_.erase(it);
        found = true;
    }
    if (auto it = std::find(trailing_.begin(), trailing_.end(), w); it != trailing_.end()) {
        trailing_.erase(it);
        found = true;
    }
    if (!found) return;
    // 只断开所有权，不 delete：调用方可能还要复用这个控件
    if (w->parent() == this) releaseChild(w);
    layoutSlots();
    updateGeometry();
    update();
}

void TitleBar::setIcon(const ImageRef& img) {
    if (!img) {
        clearIcon();
        return;
    }
    icon_ = img;
    if (!iconWidget_) {
        iconWidget_ = new Image(img, this);
        iconWidget_->setFit(ImageFit::Contain);
        iconWidget_->setFixedSize(Size(dp(20), dp(20)));
        leading_.insert(leading_.begin(), iconWidget_);
        layoutSlots();
    } else {
        iconWidget_->setImage(img);
    }
    updateGeometry();
    update();
}

void TitleBar::clearIcon() {
    if (iconWidget_) {
        if (auto it = std::find(leading_.begin(), leading_.end(), iconWidget_);
            it != leading_.end()) {
            leading_.erase(it);
        }
        if (iconWidget_->parent() == this) releaseChild(iconWidget_);
        delete iconWidget_;
        iconWidget_ = nullptr;
        layoutSlots();
    }
    icon_ = nullptr;
    updateGeometry();
    update();
}

TitleBarButton* TitleBar::addTextButton(IconId icon, const std::string& text,
                                       const std::string& tip, bool leading) {
    auto* b = new TitleBarButton(icon, text, tip, this);
    b->setHeight(26);
    if (leading) addLeadingWidget(b);
    else addTrailingWidget(b);
    return b;
}

TitleBarButton* TitleBar::addIconButton(IconId icon, const std::string& tip, bool leading) {
    auto* b = new TitleBarButton(icon, std::string(), tip, this);
    b->setHeight(26);
    b->setTextVisible(false);
    if (leading) addLeadingWidget(b);
    else addTrailingWidget(b);
    return b;
}

Rect TitleBar::buttonRect(Btn b) const {
    const int bw = buttonWidth();
    const int h = height();
    // 从右往左：关闭、最大化、最小化
    int right = width();
    if (b == Btn::Close) return showClose_ ? Rect(right - bw, 0, bw, h) : Rect();
    if (showClose_) right -= bw;
    if (b == Btn::Maximize) return showMaximize_ ? Rect(right - bw, 0, bw, h) : Rect();
    if (showMaximize_) right -= bw;
    if (b == Btn::Minimize) return showMinimize_ ? Rect(right - bw, 0, bw, h) : Rect();
    return Rect();
}

TitleBar::Btn TitleBar::hitTest(const Point& p) const {
    if (buttonRect(Btn::Close).contains(p)) return Btn::Close;
    if (buttonRect(Btn::Maximize).contains(p)) return Btn::Maximize;
    if (buttonRect(Btn::Minimize).contains(p)) return Btn::Minimize;
    return Btn::None;
}

void TitleBar::syncCaptionRects() {
    Window* win = window();
    if (!win) return;
    // 平台层要的是"窗口客户区坐标"：控件在窗口内的偏移 + 按钮在控件内的偏移
    const Rect self = windowRect();
    auto at = [&self](const Rect& r) {
        if (r.isEmpty()) return Rect();
        return Rect(self.x + r.x, self.y + r.y, r.w, r.h);
    };
    win->setCaptionButtonRects(at(buttonRect(Btn::Minimize)), at(buttonRect(Btn::Maximize)),
                               at(buttonRect(Btn::Close)));

    // 标题栏整体报 HTCAPTION（可拖动），插槽控件单独报 HTCLIENT（能收鼠标）。
    // 两者缺一：要么插槽里的按钮点不动，要么整条标题栏不能拖窗口。
    win->setCaptionBarRect(at(rect()));

    interactiveScratch_.clear();
    for (Widget* w : leading_) {
        if (w && w->isVisible() && w->width() > 0 && !isTitleInfoWidget(w))
            interactiveScratch_.push_back(at(w->geometry()));
    }
    for (Widget* w : trailing_) {
        if (w && w->isVisible() && w->width() > 0 && !isTitleInfoWidget(w))
            interactiveScratch_.push_back(at(w->geometry()));
    }
    // 图标控件也属于展示信息，从交互区挖掉后按住它同样能拖动标题栏。
    win->setCaptionInteractiveRects(interactiveScratch_);
}

void TitleBar::perform(Btn b) {
    Window* win = window();
    if (!win) return;
    switch (b) {
        case Btn::Minimize: win->minimize(); break;
        case Btn::Maximize: win->toggleMaximize(); break;
        case Btn::Close: win->close(); break;
        case Btn::None: break;
    }
}

bool TitleBar::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Btn b = hitTest(e.pos());
    if (b != Btn::None) {
        pressed_ = b;
        hover_ = b;
        update(buttonRect(b));
        return true;
    }
    // 空白区/标题区：交给系统拖动循环（吸附、贴边最大化、多屏都在里面）
    pressed_ = Btn::None;
    // 插槽区域不能拖窗口。插槽里的普通控件如果没接受这次按下（禁用、或点击落在
    // 控件边缘的空白里），事件会冒泡到这里；此时开始拖动 = 用户点一下控件、窗口跟着跑。
    const auto inSlot = [&](const std::vector<Widget*>& ws) {
        for (Widget* w : ws) {
            if (w && w->isVisible() && !isTitleInfoWidget(w) && w->geometry().contains(e.pos()))
                return true;
        }
        return false;
    };
    if (inSlot(leading_) || inSlot(trailing_)) return false;

    // 空白区/标题区：交给系统拖动循环（吸附、贴边最大化、多屏都在里面）
    if (Window* win = window()) win->startDrag();
    return true;
}

bool TitleBar::mouseReleaseEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Btn was = pressed_;
    pressed_ = Btn::None;
    if (was == Btn::None) return true;
    const Btn now = hitTest(e.pos());
    update(buttonRect(was));
    if (now != was) return true;
    // 平台层已经把这些矩形报成 HT 角色，点一下由系统处理；这里再动手会执行两次
    Window* win = window();
    if (win && win->captionButtonsBySystem()) return true;
    perform(was);
    return true;
}

bool TitleBar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    Btn b = pressed_ != Btn::None ? pressed_ : hover_;
    if (b == Btn::None && hover01_ > 0.001f) b = lastHover_;
    if (b == Btn::None) return false;
    const float strength = std::max(hover01_ * 0.45f, pressed_ != Btn::None ? 0.85f : 0.f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect target = buttonRect(b);
    if (target.isEmpty()) return false;
    out.rect = target;
    // 标题栏按钮的悬停底片是铺满整格的直角纯色块，光晕也必须是直角才与底片贴合。
    out.radius = 0;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

bool TitleBar::mouseMoveEvent(MouseEvent& e) {
    const Btn b = hitTest(e.pos());
    if (b != Btn::None) lastHover_ = b;
    if (b != hover_) {
        const Btn old = hover_;
        hover_ = b;
        if (b != Btn::None) detail::fadeIn01(this, hover01_, style().hover);
        else detail::animate01(this, hover01_, false, style().hover);
        if (old != Btn::None) update(buttonRect(old));
        if (b != Btn::None) update(buttonRect(b));
    }
    return true;
}

bool TitleBar::mouseDoubleClickEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    // **一律不接受**。
    //
    // 这里返回 false 是有严格理由的：插槽里的控件（"设置"之类的普通 Button）挂在
    // TitleBar 下面，鼠标事件是沿 控件 → TitleBar → Window 这条链冒泡的。
    // 以前这里对"非窗口按钮"的位置 return true，看着像"把事件交给平台"，
    // 实际后果是：Button 自己不要双击，冒到 TitleBar 又被吞掉，
    // 内核那条"双击没人要就在同一坐标重放一次 Press"的兜底永远不触发 ——
    // 表现就是连点三次，中间那一次变成 DBLCLK 就此消失（三次只生效两次）。
    //
    // 窗口按钮在前面已经不再走非客户区，标题栏空白处是 HTCAPTION、根本收不到
    // 客户区双击，所以 TitleBar 自己没有任何需要处理的双击，返回 false 才是正确语义。
    return false;
}

void TitleBar::leaveEvent() {
    if (hover_ == Btn::None) return;
    const Btn old = hover_;
    hover_ = Btn::None;
    detail::animate01(this, hover01_, false, style().hover);
    pressed_ = Btn::None;
    update(buttonRect(old));
}

void TitleBar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutSlots();
    syncCaptionRects();
}

void TitleBar::drawGlyph(Canvas& c, Btn b, const Rect& r, const Color& color) {
    // 改用内置矢量图标：同一份几何，颜色由调用方给 —— 悬停反白、主题切换都不需要重做图。
    IconId id = IconId::None;
    switch (b) {
        case Btn::Minimize:
            id = IconId::Minimize;
            break;
        case Btn::Maximize: {
            Window* win = window();
            id = (win && win->isMaximized()) ? IconId::Restore : IconId::Maximize;
            break;
        }
        case Btn::Close:
            id = IconId::Close;
            break;
        case Btn::None:
            return;
    }
    // 线宽以"半像素单位"表示：strokeHalf=3 即 1.5px。
    // 1px 太单薄、2px 又压住笔画，1.5px 正好；而 fillRect 只吃整数 ——
    // 所以 1.5px 用两行实现：主轴 1 行全色 + 相邻 1 行 50% 色，两行都落在整数像素上，
    // 不像抗锯齿那样把一条线摊成三行不同浓度的灰（那才是"看着粗"的真正原因）。
    const int sizePx = std::max(12, (dp(glyphSizeDp_ > 0 ? glyphSizeDp_ : 17) + 1) & ~1);
    const bool customStroke = glyphStrokePx_ > 0.f;
    // 最大化/还原是**闭合方框**，同样格子里它的视觉重量比 — 和 × 大得多，
    // 三个图标并排时会显得"中间那个特别大"。按 0.72 收一档，三者看起来才一样重。
    int glyphPx = sizePx;
    if (id == IconId::Maximize || id == IconId::Restore) {
        // 闭合方框在同样格子里视觉最重，收到 0.62 才和 — / × 等重
        glyphPx = std::max(10, static_cast<int>(std::lround(sizePx * 0.62f)));
    } else if (id == IconId::Close) {
        // × 是开口图形，留白多，放大一档才够分量
        glyphPx = static_cast<int>(std::lround(sizePx * 1.15f));
    }
    // 起点也必须整像素，否则整块几何被平移半个像素又糊掉
    const int x0 = static_cast<int>(std::lround(r.x + (r.w - glyphPx) * 0.5f));
    const int y0 = static_cast<int>(std::lround(r.y + (r.h - glyphPx) * 0.5f));

    // — 和 □ 是纯横竖直边，直接走 fillRect：整数像素、零抗锯齿。
    // 走矢量路径的话，24 格几何缩到 21px 必然落出 3.5 / 10.5 这类半像素坐标，
    // 抗锯齿会把边摊成"两行各 50% 灰"，视觉上又粗又虚。横竖线不需要这种平滑。
    const Color half = color.withAlpha(static_cast<int>(color.a) / 2);
    const auto box = [&](int bx, int by, int bs) {
        if (customStroke) {
            const int t = std::max(1, static_cast<int>(std::lround(glyphStrokePx_)));
            c.fillRect(Rect(bx, by, bs, t), color);
            c.fillRect(Rect(bx, by + bs - t, bs, t), color);
            c.fillRect(Rect(bx, by, t, bs), color);
            c.fillRect(Rect(bx + bs - t, by, t, bs), color);
            return;
        }
        // 外轮廓严格等于 bs：上边向外扩、下左右向内收
        c.fillRect(Rect(bx, by, bs, 1), color);
        c.fillRect(Rect(bx, by + 1, bs, 1), half);
        c.fillRect(Rect(bx, by + bs - 1, bs, 1), color);
        c.fillRect(Rect(bx, by + bs - 2, bs, 1), half);
        c.fillRect(Rect(bx, by, 1, bs), color);
        c.fillRect(Rect(bx + 1, by, 1, bs), half);
        c.fillRect(Rect(bx + bs - 1, by, 1, bs), color);
        c.fillRect(Rect(bx + bs - 2, by, 1, bs), half);
    };

    if (id == IconId::Minimize) {
        const int w = std::max(6, static_cast<int>(std::lround(glyphPx * 0.62f)));
        const int bx = x0 + (glyphPx - w) / 2;
        const int by = y0 + (glyphPx - 2) / 2;
        c.fillRect(Rect(bx, by, w, 1), color);
        c.fillRect(Rect(bx, by + 1, w, 1), half);
        return;
    }
    if (id == IconId::Maximize) {
        box(x0, y0, glyphPx);
        return;
    }
    if (id == IconId::Restore) {
        // 前后两个错位方框：后框只画上边和右边，前框完整，左上右下留出层次
        const int off = 3;
        const int inner = glyphPx - off;
        if (inner >= 8) {
            c.fillRect(Rect(x0 + off, y0, inner, 1), color);
            c.fillRect(Rect(x0 + off, y0 + 1, inner, 1), half);
            c.fillRect(Rect(x0 + glyphPx - 1, y0, 1, inner), color);
            c.fillRect(Rect(x0 + glyphPx - 2, y0, 1, inner), half);
            box(x0, y0 + off, inner);
        } else {
            box(x0, y0, glyphPx);
        }
        return;
    }

    // × 是斜线，抗锯齿必须保留（关掉会出明显阶梯）。
    // 描边比硬边粗半档：抗锯齿会把斜线的有效覆盖率压到 ~75%，
    // 补回来之后三枚图标的视觉重量才一致。
    const float closeStroke = customStroke ? glyphStrokePx_ * 1.35f
                                           : std::max(1.5f, static_cast<float>(sizePx) * 0.09f);
    const PathRef g = iconGeometry(id, glyphPx, closeStroke);
    if (!g) return;
    c.fillPath(g, Point(static_cast<float>(x0), static_cast<float>(y0)), color);
}

void TitleBar::paintTree(Canvas& c) {
    // 插槽里的控件换了文字/图标，只会把父控件的 layoutDirty_ 置位；
    // TitleBar 不走 Layout（它是手排的），得自己在这里重排一次，
    // 否则插槽宽度会一直停在旧值，"按内容伸缩"就是句空话。
    if (layoutDirty_) {
        layoutDirty_ = false;
        layoutSlots();
    }
    Widget::paintTree(c);
}

void TitleBar::setStyle(const TitleBarStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    updateGeometry();
    update();
}

void TitleBar::notifyStyleChanged() {
    styleDirty_ = true;
    // 主题变了 slotHeight() 会变（controlHeight 是主题量），插槽高度要跟着走
    layoutSlots();
    Widget::notifyStyleChanged();
}

const TitleBarStyle& TitleBar::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveTitleBar(theme());
    }
    return style_;
}

void TitleBar::paint(Canvas& c) {
    const TitleBarStyle& s = style();
    const Rect r = rect();

    // 每次绘制都重报一次按钮矩形：布局改尺寸、窗口切换无边框、DPI 变化之后
    // 平台层的 WM_NCHITTEST 必须立刻看到新坐标，否则点按钮会点到隔壁。
    syncCaptionRects();

    c.fillRect(r, [this, &s](const Canvas& canvas) {
        if (const Window* w = window(); w && w->acrylicBackdropActive()) return w->acrylicTint(s.background, 0.52f);
        // 落在透明子树内的标题栏（例如弹层/嵌入式窗体）只派生表面底色，边框与按钮保持原样。
        return canvas.deriveSurfaceFill(s.background);
    }(c));
    // 底部 1px 分隔线，和内容区分开
    c.fillRect(Rect(0, r.h - c.dp(1), r.w, c.dp(1)), s.border);

    // 三个按钮的底色
    for (Btn b : {Btn::Minimize, Btn::Maximize, Btn::Close}) {
        const Rect br = buttonRect(b);
        if (br.isEmpty()) continue;
        const bool active = (pressed_ == b) || (hover_ == b && pressed_ == Btn::None);
        if (active || (pressed_ == Btn::None && lastHover_ == b && hover01_ > 0)) {
            const bool isClose = (b == Btn::Close);
            const Color full = isClose ? (pressed_ == b ? s.closePressed : s.closeHover)
                                       : (pressed_ == b ? s.buttonPressed : s.buttonHover);
            const Color bg = pressed_ == b ? full
                                           : detail::mix01(Color(full.r, full.g, full.b, 0), full, hover01_);
            if (bg.a > 0) c.fillRect(br, bg);
        }
        const auto hot = b == Btn::Close ? Color(255, 255, 255) : s.buttonGlyphActive;
        const float fade = pressed_ == b ? 1.f : lastHover_ == b && pressed_ == Btn::None ? hover01_ : 0.f;
        const Color fg = detail::mix01(s.buttonGlyph, hot, fade);
        drawGlyph(c, b, br, fg);
    }

    // 标题：占 leading 之后、trailing 之前的整段，单行省略
    const Rect tr = titleRect();
    if (tr.w < c.dp(20)) return;

    FontSpec f = c.font();
    f.pointSize = s.fontPt;
    f.bold = true;
    c.setFont(f);
    if (titleCentered_) {
        // 以整条标题栏居中：先量出文字宽，再算"若整条居中该落在哪"，最后夹回插槽空档。
        // 夹回来这一步是必须的 —— 左上角 QAT 宽、右侧系统部件也宽时，纯居中会撞上它们。
        const int tw = measureTextStandalone(title_, f, scaleFactor()).w;
        int x = (width() - tw) / 2;
        x = std::max(x, tr.x);
        x = std::min(x, std::max(tr.x, tr.right() - tw));
        c.drawText(Rect(x, 0, std::max(0, std::min(tw, tr.right() - x)), height()), title_, s.title,
                   AlignLeft | AlignVCenter | TextEllipsis);
        return;
    }
    c.drawText(Rect(tr.x, 0, std::max(0, tr.w - c.dp(4)), height()), title_, s.title,
               AlignLeft | AlignVCenter | TextEllipsis);
}

} // namespace nui
