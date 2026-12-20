#include "nakedui/widgets/statusbar.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/toolbar.h"
#include "nakedui/theme/style.h"

#include <algorithm>
#include <utility>

namespace nui {

StatusBar::StatusBar(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

void StatusBar::addWidget(Widget* w, int) {
    if (!w) return;
    if (w->parent() != this) w->setParent(this);
    // 重新挂回来的部件必须是可见的：宿主"摘下来再按新顺序挂一遍"是最常用的重排手法，
    // 这边只摘不删，可见性归宿主，不该被上一次摘除留下的 false 把部件永久藏起来。
    w->setVisible(true);
    // 状态栏槽位里的按钮统一使用幽灵样式：状态栏是辅助信息带，不应出现实心色块抢视线。
    if (auto* button = dynamic_cast<Button*>(w)) button->setVariant(ButtonVariant::Ghost);
    left_.push_back(w);
    relayoutSlots();
}

void StatusBar::addPermanentWidget(Widget* w, int) {
    if (!w) return;
    if (w->parent() != this) w->setParent(this);
    w->setVisible(true);
    if (auto* button = dynamic_cast<Button*>(w)) button->setVariant(ButtonVariant::Ghost);
    right_.push_back(w);
    relayoutSlots();
}

void StatusBar::removeWidget(Widget* w) {
    if (!w) return;
    // 只从槽位列表里摘掉（不设 visible=false）：摘完再挂回去是合法用法，
    // 这里若顺手把部件藏了，重挂之后就再也不显形 —— 症状是"排完序少了几个按钮"。
    auto it = std::find(left_.begin(), left_.end(), w);
    if (it != left_.end()) {
        left_.erase(it);
        relayoutSlots();
        return;
    }
    it = std::find(right_.begin(), right_.end(), w);
    if (it != right_.end()) {
        right_.erase(it);
        relayoutSlots();
    }
}

// 状态栏图标簇：把"六步样板"收进库里。
// 口径与 H 版 StatusBarButton 一致：方块 buttonSide、图标 buttonIcon、四边各让
// (side-icon)/2，图标因此严格居中。
//
// 关键坑（以前应用侧踩过）：方块边长必须**逐像素等于** Toolbar 自己算的条目宽
//   itemW = dp(icon) + 2*dp((side - icon) / 2)
// 直接 setFixedSize(dp(28), dp(28)) 在 125% 下会差 1px，条目落出条外被裁掉，
// 看着就是"按钮少了一枚"。所以这里一律按工具条自己的公式算，并且跟着样式重算
// （syncClusterGeometry 在 setStyle / notifyStyleChanged 里都会再跑一次）。
Toolbar* StatusBar::addIconCluster(bool leading) {
    auto* t = new Toolbar(Toolbar::Orientation::Horizontal, this);
    t->setButtonStyle(Toolbar::ButtonStyle::IconOnly);
    t->setOverflowEnabled(false);
    clusters_.emplace_back(t, 1);
    if (leading) addWidget(t, 0);   // 左侧常驻（侧栏开关那一类）
    else addPermanentWidget(t);     // 右侧常驻
    syncClusterGeometry();
    return t;
}

Toolbar* StatusBar::addIconButton(IconId icon, const std::string& tip) {
    Toolbar* t = addIconCluster();
    t->addToggle(1, std::string(), icon, tip);
    return t;
}

// 簇内格子数变了（宿主又 addButton 一枚）时，宽度也要跟着变：这里按最后一次
// 看到的内容宽重新对一遍，避免"加了第二枚按钮却还只有一个方块宽"。
void StatusBar::syncClusterGeometry() {
    const StatusBarStyle& s = style();
    const int sideDp = std::max(16, s.buttonSide);
    const int iconDp = std::max(8, s.buttonIcon);
    const int padDp = std::max(0, (sideDp - iconDp) / 2);
    const int sidePx = dp(iconDp) + 2 * dp(padDp);

    ToolbarStyle ts = resolveToolbar(theme());
    ts.bg = Color(0, 0, 0, 0);
    ts.border = Color(0, 0, 0, 0);
    ts.borderWidth = 0;
    ts.padX = 0;
    ts.gap = 0;
    ts.btnPadX = padDp;
    ts.height = sideDp;
    ts.iconSize = iconDp;

    for (auto& [bar, items] : clusters_) {
        if (!bar) continue;
        int n = items;
        // 宿主后来加的条目也算进来（宽 = 边长 × 枚数）
        if (bar->count() > n) n = bar->count();
        bar->setIconSize(iconDp);
        bar->setItemHeight(sideDp);
        bar->setStyle(ts);
        bar->setFixedSize(Size(sidePx * std::max(1, n), sidePx));
    }
}

void StatusBar::showMessage(std::string text) {
    if (message_ == text) return;
    message_ = std::move(text);
    for (Widget* w : left_) w->setVisible(message_.empty());
    relayoutSlots();
    update();
}

void StatusBar::clearMessage() { showMessage(std::string()); }

Widget* StatusBar::leftSlot(int index) const {
    if (index < 0 || index >= static_cast<int>(left_.size())) return nullptr;
    return left_[static_cast<size_t>(index)];
}

Widget* StatusBar::rightSlot(int index) const {
    if (index < 0 || index >= static_cast<int>(right_.size())) return nullptr;
    return right_[static_cast<size_t>(index)];
}

void StatusBar::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = resolveStatusBar(theme());
    styleDirty_ = false;
}

const StatusBarStyle& StatusBar::style() const {
    ensureStyle();
    return style_;
}

void StatusBar::setStyle(const StatusBarStyle& s) {
    style_ = s;
    styleDirty_ = false;
    hasStyle_ = true;
    syncClusterGeometry();   // 方块边长/图标跟着样式走（换主题、改档位都要重算）
    relayoutSlots();
    update();
}

void StatusBar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    relayoutSlots();
    update();
}

void StatusBar::notifyStyleChanged() {
    if (!hasStyle_) styleDirty_ = true;
    syncClusterGeometry();
    relayoutSlots();
    update();
}

int StatusBar::fontPt() const { return fontSize_ > 0 ? fontSize_ : style().fontPt; }

int StatusBar::gripExtent() const { return sizeGrip_ ? dp(14) : 0; }

Rect StatusBar::sizeGripRect() const {
    if (!sizeGrip_) return Rect();
    const int e = std::min(gripExtent(), std::min(width(), height()));
    if (e <= 0) return Rect();
    return Rect(width() - e, height() - e, e, e);
}

void StatusBar::setSizeGripEnabled(bool on) {
    if (sizeGrip_ == on) return;
    sizeGrip_ = on;
    relayoutSlots();
    update();
}

bool StatusBar::mouseMoveEvent(MouseEvent& e) {
    setCursor(sizeGripRect().contains(e.pos()) ? CursorShape::SizeNWSE : CursorShape::Arrow);
    return false;
}

void StatusBar::leaveEvent() { setCursor(CursorShape::Arrow); }

void StatusBar::setFontSize(int pointSize) {
    if (pointSize == fontSize_) return;
    fontSize_ = std::max(0, pointSize);
    update();
}

Rect StatusBar::messageRect() const {
    const int pad = dp(style().padX);
    const int limit = width() - pad - gripExtent();
    const int right = right_.empty() ? limit : rightStart_ - dp(style().gap);
    return Rect(pad, 0, std::max(0, std::min(right, limit) - pad), height());
}

void StatusBar::relayoutSlots() {
    const int pad = dp(style().padX);
    const int gap = dp(style().gap);
    const int h = height();
    const int rightLimit = std::max(pad, width() - pad - gripExtent());

    // 右侧从右往左排
    int cursor = rightLimit;
    for (int i = static_cast<int>(right_.size()) - 1; i >= 0; --i) {
        Widget* w = right_[static_cast<size_t>(i)];
        // 用 preferredSize()：槽位里常是 setFixedSize 过的工具栏/标签，
        // 只问 sizeHint() 会把"正方形按钮"拉成内容宽。
        const Size sh = w->preferredSize();
        const int ww = std::max(0, std::min(sh.w, std::max(0, rightLimit - pad)));
        const int hh = std::max(0, std::min(sh.h, h));
        cursor -= ww;
        const Rect r(cursor, (h - hh) / 2, ww, hh);
        if (w->geometry() != r) w->setGeometry(r);
        cursor -= gap;
    }
    rightStart_ = std::max(pad, cursor + (right_.empty() ? 0 : gap));

    // 左侧从左往右排（消息非空时整组隐藏，几何照摆 —— clearMessage 后立刻有位）
    int x = pad;
    const bool leftVisible = message_.empty();
    for (Widget* w : left_) {
        const Size sh = w->preferredSize();
        const int ww = std::max(0, std::min(sh.w, std::max(0, width() - pad * 2)));
        const int hh = std::max(0, std::min(sh.h, h));
        const Rect r(x, (h - hh) / 2, ww, hh);
        if (w->geometry() != r) w->setGeometry(r);
        w->setVisible(leftVisible);
        x += ww + gap;
    }
    update();
}

void StatusBar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    relayoutSlots();
}

Size StatusBar::sizeHint() const {
    const int pad = dp(style().padX);
    const int gap = dp(style().gap);
    int w = dp(160) + pad * 2;
    for (size_t i = 0; i < right_.size(); ++i) w += right_[i]->preferredSize().w + (i ? gap : 0);
    return Size(w, std::max(dp(style().height), dp(18)));
}

Size StatusBar::minimumSizeHint() const {
    const int pad = dp(style().padX);
    const int gap = dp(style().gap);
    int w = dp(80) + pad * 2;
    for (size_t i = 0; i < right_.size(); ++i) w += right_[i]->minimumSize().w + (i ? gap : 0);
    return Size(w, std::max(dp(style().height), dp(18)));
}

void StatusBar::paint(Canvas& c) {
    ensureStyle();
    const Rect r = rect();
    if (r.isEmpty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.focused = hasFocus();

    if (style().shape) {
        style().shape.call(c, r, st);
    } else {
        Color bg = style().background;
        if (const Window* w = window(); w && w->acrylicBackdropActive()) {
            bg = w->acrylicTint(bg, 0.60f);
        } else {
            // 落在透明子树内的状态栏只派生表面底色；边框、缩放柄与文字保持原样。
            bg = c.deriveSurfaceFill(bg);
        }
        c.fillRect(r, bg);
        if (style().border.a > 0 && style().borderWidth > 0) {
            const int bw = std::max(1, dp(style().borderWidth));
            c.fillRect(Rect(r.x, r.y, r.w, bw), style().border);
        }
    }

    // 右下角缩放柄：三道斜点，靠角那一行最长，往上收成尖。纯指示，拖动仍由窗口的
    // HTBOTTOMRIGHT 接。
    if (const Rect g = sizeGripRect(); !g.isEmpty()) {
        const int step = std::max(2, dp(4));
        const int dot = std::max(1, dp(2));
        const Color col = style().textDisabled.a > 0 ? style().textDisabled : style().text;
        const int xEnd = g.x + g.w - dp(3) - dot;
        const int yEnd = g.y + g.h - dp(3) - dot;
        for (int row = 0; row < 3; ++row) {
            const int count = 3 - row;
            for (int i = 0; i < count; ++i) {
                c.fillRect(Rect(xEnd - i * step, yEnd - row * step, dot, dot), col);
            }
        }
    }

    if (message_.empty()) return;
    const Rect mr = messageRect();
    if (mr.isEmpty()) return;

    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontPt();
    c.setFont(f);
    c.drawText(mr, message_, isEnabled() ? style().text : style().textDisabled,
               AlignLeft | AlignVCenter | TextEllipsis);
}

} // namespace nui
