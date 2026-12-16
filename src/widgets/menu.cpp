#include "nakedui/widgets/menu.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/visual.h"

#include "nakedui/graphics/icon.h"
#include "nakedui/core/window.h"

#include <algorithm>

namespace nui {

namespace {
constexpr int kMinWidth = 150;
// 图标列宽（dp）：16 的图标 + 4 的列间距。整列常显，缺图标的行留空位 ——
// 一行有图标、一行没有时不腾格子的话，文字会一高一低地左右错开。
constexpr int kIconColumn = 20;
constexpr int kIconGlyph = 16;

bool hasIconColumn(const std::vector<MenuItem>& items) {
    for (const MenuItem& it : items)
        if (!it.separator && it.icon != IconId::None) return true;
    return false;
}
} // namespace

Menu::Menu(std::vector<MenuItem> items, Widget* parent) : Widget(parent), items_(std::move(items)) {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (itemEnabled(static_cast<int>(i))) {
            selected_ = static_cast<int>(i);
            break;
        }
    }
}

// ---------------------------------------------------------------- 几何

void Menu::setStyle(const MenuStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    rowHeightPx_ = 0;  // 行高可能变了，重算
    updateGeometry();
    update();
}

void Menu::notifyStyleChanged() {
    styleDirty_ = true;
    rowHeightPx_ = 0;  // 密度变了，行高缓存作废
    Widget::notifyStyleChanged();
}

const MenuStyle& Menu::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveMenu(theme());
    }
    return style_;
}

int Menu::rowHeight() const {
    if (rowHeightPx_ > 0) return rowHeightPx_;
    const float s = scaleFactor();
    rowHeightPx_ = static_cast<int>(style().rowHeight * s);
    return rowHeightPx_;
}

Size Menu::sizeHint() const {
    const float s = scaleFactor();
    const MenuStyle& st = style();
    int w = dp(kMinWidth);

    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = st.fontPt;

    // 勾选列 + 滚动条占位都要算进宽里：以前只算 padX，勾选列的 16dp 是"白送"的，
    // 长标签在开勾选列后直接被挤到右边界外。滚动条出现时再额外留 10dp。
    bool anyCheckedW = checkable_;
    for (const MenuItem& it : items_)
        if (!it.separator && it.checked && it.showCheck) anyCheckedW = true;
    const int checkW = anyCheckedW ? dp(16) : 0;
    const int iconW = hasIconColumn(items_) ? dp(kIconColumn) : 0;

    for (const MenuItem& it : items_) {
        if (it.separator) continue;
        const Size m = measureTextStandalone(it.label, f, s);
        const int extra = it.submenu.empty() ? dp(st.padX + 12) : dp(st.padX + st.arrowRoom + 10);
        w = std::max(w, m.w + extra + checkW + iconW);
    }
    w = std::max(w, dp(80));

    int h = dp(6);
    for (const MenuItem& it : items_) h += it.separator ? dp(9) : rowHeight();
    h += dp(6);
    return Size(w, h);
}

Rect Menu::rowRect(int index) const {
    int y = dp(6);
    for (int i = 0; i < index && i < static_cast<int>(items_.size()); ++i) {
        y += items_[static_cast<size_t>(i)].separator ? dp(9) : rowHeight();
    }
    if (index < 0 || index >= static_cast<int>(items_.size())) return Rect(0, y, width(), 0);
    const bool sep = items_[static_cast<size_t>(index)].separator;
    return Rect(0, y, width(), sep ? dp(9) : rowHeight());
}

int Menu::indexAt(const Point& localPos) const {
    int y = dp(6) - scrollY_;
    for (size_t i = 0; i < items_.size(); ++i) {
        const int h = items_[i].separator ? dp(9) : rowHeight();
        if (localPos.y >= y && localPos.y < y + h) return static_cast<int>(i);
        y += h;
    }
    return -1;
}

// 项多到撑不下窗口高度时菜单自己滚：maxScroll() = 内容高 - 可视高
int Menu::maxScroll() const {
    const int content = sizeHint().h;
    return std::max(0, content - height());
}

void Menu::ensureRowVisible(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    const Rect row = rowRect(index);
    const int top = scrollY_;
    const int bottom = scrollY_ + height();
    if (row.y < top + dp(4)) {
        scrollY_ = std::max(0, row.y - dp(6));
    } else if (row.y + row.h > bottom - dp(4)) {
        scrollY_ = std::min(maxScroll(), row.y + row.h - height() + dp(6));
    }
    scrollY_ = std::max(0, std::min(scrollY_, maxScroll()));
    update();
}

bool Menu::wheelEvent(MouseEvent& e) {
    const int maxS = maxScroll();
    if (maxS <= 0) return false;
    // 滚轮方向必须跟 ScrollView 一致：Win32 的 wheelDelta 正值 = 滚轮向上，
    // 也就是内容往下露（scrollY_ 减小）。之前这里是加号，方向整个是反的。
    // notches 先夹到 ±3：外部塞进来的 wheelDelta 不一定是 ±120 的倍数，
    // 直接乘行高会整数溢出（一屏只该滚几行，夹住也不影响手感）。
    const int notches = std::max(-3, std::min(3, e.wheelDelta() / 120 == 0 ? (e.wheelDelta() > 0 ? 1 : -1)
                                                                          : e.wheelDelta() / 120));
    scrollY_ = std::max(0, std::min(maxS, scrollY_ - notches * rowHeight()));
    update();
    e.accept();
    return true;
}

bool Menu::itemEnabled(int index) const {
    if (index < 0 || index >= static_cast<int>(items_.size())) return false;
    const MenuItem& it = items_[static_cast<size_t>(index)];
    return !it.separator && it.enabled;
}

// ---------------------------------------------------------------- 弹出

Menu* Menu::popup(Widget* anchor, std::vector<MenuItem> items, Placement pref) {
    if (!anchor) return nullptr;
    return popupAt(anchor, anchor->windowRect(), std::move(items), pref);
}

Menu* Menu::popupAt(Widget* owner, const Rect& anchorRect, std::vector<MenuItem> items, Placement pref) {
    if (!owner || !owner->window()) return nullptr;
    Window* w = owner->window();

    auto* m = new Menu(std::move(items), nullptr);
    m->anchor_ = owner;
    m->prevFocus_ = w->focusWidget();

    const Size want0 = m->sizeHint();
    // 项多到比窗口还高就截到窗口高度，靠菜单自己的滚动看剩下的
    Size want = want0;
    // 最大高度：窗口再高也不让长菜单一路铺到屏幕底 —— 超过 320dp 就截断，
    // 剩下的靠菜单自己的滚动看（右侧会画一条细滚动条）
    const int maxH = std::max(m->dp(80), std::min(w->height() - m->dp(12), m->dp(320)));
    if (want.h > maxH) want.h = maxH;
    const PlacementResult pr = placeOverlay(anchorRect, want, Size(w->width(), w->height()), pref);
    m->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));

    w->addOverlay(m, Window::OverlayPolicy::DismissOnOutsideClick);  // 浮层拿焦点
    return m;
}

Menu* Menu::childMenu() const {
    Window* w = window();
    if (!w) return nullptr;
    for (Widget* ov : w->overlays()) {
        if (auto* m = dynamic_cast<Menu*>(ov)) {
            if (m->parentMenu_ == const_cast<Menu*>(this)) return m;
        }
    }
    return nullptr;
}

void Menu::openSubmenu(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    const MenuItem& it = items_[static_cast<size_t>(index)];
    if (it.submenu.empty() || !itemEnabled(index)) return;
    if (openSub_ == index && childMenu()) return;

    closeSubmenu();

    Window* w = window();
    if (!w) return;

    auto* child = new Menu(it.submenu, nullptr);
    child->parentMenu_ = this;
    child->anchor_ = this;

    const Size want = child->sizeHint();
    // 子菜单挂在"本行"的窗口矩形右侧；右侧放不下 placeOverlay 会翻到左侧
    const Rect row = rowRect(index);
    const Rect wr = windowRect();
    const Rect rowInWindow(wr.x, wr.y + row.y - scrollY_, wr.w, std::max(row.h, 1));
    Size wantC = want;
    const int maxH = std::max(dp(40), w->height() - dp(12));
    if (wantC.h > maxH) wantC.h = maxH;
    const PlacementResult pr =
        placeOverlay(rowInWindow, wantC, Size(w->width(), w->height()), Placement::Right, 0, 8);
    child->setGeometry(Rect(pr.pos.x, pr.pos.y, wantC.w, wantC.h));

    w->addOverlay(child, Window::OverlayPolicy::DismissOnOutsideClick);
    openSub_ = index;
    update();
}

void Menu::closeSubmenu() {
    Menu* child = childMenu();
    if (child && window()) window()->closeOverlay(child);
    openSub_ = -1;
    update();
}

void Menu::dismissChain() {
    Window* w = window();
    if (!w) return;
    // 从根往下收集整条链，然后从最上层往根部逐层关（每层都能收尾）
    Menu* root = this;
    while (root->parentMenu_) root = root->parentMenu_;

    std::vector<Menu*> chain;
    for (Menu* m = root; m; m = m->childMenu()) chain.push_back(m);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (w->hasOverlay(*it)) w->closeOverlay(*it);
    }
}

void Menu::overlayClosing() {
    // 关菜单时顺手把气泡收掉：不然从菜单项上带出来的提示会一直挂在界面上
    if (Window* w = window()) w->hideToolTip();
    // 先把子菜单关掉，再把焦点还回去
    Menu* child = childMenu();
    if (child && window()) {
        window()->closeOverlay(child);
        openSub_ = -1;
    }
    if (anchor_ && anchor_->window() == window()) {
        anchor_->setFocus();
    } else if (prevFocus_ && prevFocus_->window() == window()) {
        prevFocus_->setFocus();
    }
}

// ---------------------------------------------------------------- 激活

void Menu::activate(int index) {
    if (!itemEnabled(index)) return;
    const MenuItem& it = items_[static_cast<size_t>(index)];
    if (!it.submenu.empty()) {
        openSubmenu(index);
        return;
    }
    const int id = it.id;
    // 勾选清单（自定义快速访问栏）：翻自己的勾、发信号，但**不关菜单** ——
    // 一次只勾一项就得重新打开，连续加几项能点死人。关菜单交给点外面 / Esc。
    if (keepOpenOnCheck_ && it.showCheck && checkable_) {
        items_[static_cast<size_t>(index)].checked = !it.checked;
        update();
        triggered.emit(id);
        return;
    }
    // 先关整条链，再发信号：槽里可能又开了新菜单
    Window* w = window();
    dismissChain();
    triggered.emit(id);
    (void)w;
}

// ---------------------------------------------------------------- 勾选列 / 滚动条

void Menu::setCheckable(bool on) {
    if (checkable_ == on) return;
    checkable_ = on;  // 每行都摆勾选框：自定义快速访问栏这种"清单"需要看到哪些没勾
    update();
}

// 滚动条的绘制只有 3dp 宽（细），但命中区要宽得多——3dp 的滑块鼠标根本抓不住。
// 所以"看得见的轨道/滑块"和"抓得住的击区"分成两套几何：这里给击区。
Rect Menu::scrollTrackRect() const {
    if (maxScroll() <= 0) return Rect();
    const Rect r = rect();
    const int hitW = dp(12);
    return Rect(r.right() - hitW - dp(2), dp(6), hitW, std::max(dp(16), r.h - dp(14)));
}

Rect Menu::scrollThumbRect() const {
    const Rect tr = scrollTrackRect();
    if (tr.isEmpty()) return Rect();
    const int maxS = maxScroll();
    const int content = sizeHint().h;
    int thumbH = tr.h * rect().h / std::max(1, content);
    thumbH = std::max(dp(24), std::min(thumbH, tr.h));
    const int thumbY = tr.y + (tr.h - thumbH) * scrollY_ / std::max(1, maxS);
    // 平时细（4dp），鼠标压到滚动条上 / 正在拖的时候加宽到 8dp —— 和表格一个口径：
    // 画得细不挡内容，抓得住靠击区 + 悬停加宽。
    const int w = (hoverScroll_ || draggingThumb_) ? dp(8) : dp(4);
    return Rect(tr.x + (tr.w - w) / 2, thumbY, w, thumbH);
}

// 滑块顶放到 thumbY 时对应的 scrollY_（拖拽/点轨道都走这一条换算）
int Menu::scrollFromThumbY(int thumbY) const {
    const Rect tr = scrollTrackRect();
    if (tr.isEmpty()) return 0;
    const int th = scrollThumbRect().h;
    const int span = tr.h - th;
    if (span <= 0) return 0;
    const int y = std::max(tr.y, std::min(tr.y + span, thumbY));
    return maxScroll() * (y - tr.y) / span;
}

// ---------------------------------------------------------------- 事件

bool Menu::mouseMoveEvent(MouseEvent& e) {
    // 拖着滑块：鼠标 y 直接换成 scrollY_，不再走 hover/子菜单逻辑
    if (draggingThumb_) {
        scrollY_ = scrollFromThumbY(e.pos().y - dragOffsetY_);
        update();
        e.accept();
        return true;
    }
    // 鼠标压在滚动条击区上时不改悬停行（否则拖的时候整列行都在闪），
    // 但要把滑块加宽 —— 细滑块好看不好抓，跟表格的滚动条一个做法。
    if (maxScroll() > 0 && scrollTrackRect().contains(e.pos())) {
        if (!hoverScroll_) {
            hoverScroll_ = true;
            update();
        }
        e.accept();
        return true;
    }
    if (hoverScroll_) {
        hoverScroll_ = false;
        update();
    }
    const int i = indexAt(e.pos());
    if (i != hovered_) {
        hovered_ = i;
        update();
    }
    if (itemEnabled(i)) {
        if (i != selected_) {
            selected_ = i;
            update();
        }
        // 悬停到带子菜单的项上：直接在右侧展开（离开这一行就换层）
        if (!items_[static_cast<size_t>(i)].submenu.empty()) {
            openSubmenu(i);
        } else {
            closeSubmenu();
        }
    }
    e.accept();
    return true;
}

bool Menu::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    // 滚动条：先判击区再判行，两者重叠时滚动条优先（它在最右，本来就该吃掉这一条）
    if (maxScroll() > 0) {
        const Rect thumb = scrollThumbRect();
        const Rect track = scrollTrackRect();
        if (thumb.contains(e.pos())) {
            draggingThumb_ = true;
            dragOffsetY_ = e.pos().y - thumb.y;
            e.accept();
            return true;
        }
        if (track.contains(e.pos())) {
            // 点在轨道的空白处：滑块中心瞬移到点击点，然后接着可以拖
            draggingThumb_ = true;
            dragOffsetY_ = thumb.h / 2;
            scrollY_ = scrollFromThumbY(e.pos().y - dragOffsetY_);
            update();
            e.accept();
            return true;
        }
    }
    const int i = indexAt(e.pos());
    if (i < 0) {
        e.accept();
        return true;
    }
    if (!itemEnabled(i)) {
        e.accept();
        return true;
    }
    // 叶子项：只记下压住的这一行，激活留到松开 —— 与 Windows/Qt 的菜单一致。
    // 以前在这里直接 activate()，那会在**按下**的派发中途把菜单自己摘掉并挂进
    // pendingDelete_，而 Window 随后把这张待删菜单写成 mouseGrab_，抬起时对着
    // 已释放对象调虚函数，进程直接退出。而且"按下即选"也没法反悔。
    if (items_[static_cast<size_t>(i)].submenu.empty()) {
        pressedItem_ = i;
        update();
    } else {
        openSubmenu(i);
    }
    e.accept();
    return true;
}

bool Menu::mouseReleaseEvent(MouseEvent& e) {
    draggingThumb_ = false;
    // 松开还在同一行才算选中（按下后拖到别处松手 = 取消）
    const int hit = pressedItem_;
    pressedItem_ = -1;
    update();
    if (hit >= 0 && e.button() == MouseButton::Left && indexAt(e.pos()) == hit && itemEnabled(hit)) {
        activate(hit);
    }
    e.accept();
    return true;
}

void Menu::leaveEvent() {
    hovered_ = -1;
    hoverScroll_ = false;
    update();
}

void Menu::reachable(int dir) {
    int n = static_cast<int>(items_.size());
    if (n == 0) return;
    int i = selected_;
    for (int step = 0; step < n; ++step) {
        i += dir;
        if (i < 0) i = n - 1;
        if (i >= n) i = 0;
        if (itemEnabled(i)) {
            selected_ = i;
            break;
        }
    }
    ensureRowVisible(selected_);
    // 键盘换行时，子菜单跟着换：有子菜单就开，没有就关
    const int sel = selected_;
    if (sel >= 0 && sel < n && !items_[static_cast<size_t>(sel)].submenu.empty()) {
        openSubmenu(sel);
    } else {
        closeSubmenu();
    }
    update();
}

bool Menu::keyPressEvent(KeyEvent& e) {
    switch (e.key()) {
    case Key_Down:
        reachable(1);
        e.accept();
        return true;
    case Key_Up:
        reachable(-1);
        e.accept();
        return true;
    case Key_Right:
        if (itemEnabled(selected_) && !items_[static_cast<size_t>(selected_)].submenu.empty()) {
            openSubmenu(selected_);
            if (Menu* child = childMenu()) {
                child->setFocus();
                if (child->selected_ < 0) child->reachable(1);
            }
        }
        e.accept();
        return true;
    case Key_Left: {
        // 回父级：关掉自己，焦点给父菜单
        Menu* par = parentMenu_;
        Window* w = window();
        if (par && w) {
            w->closeOverlay(this);
            par->setFocus();
            par->closeSubmenu();
            par->update();
        }
        e.accept();
        return true;
    }
    case Key_Return:
    case Key_Space:
        if (selected_ >= 0) activate(selected_);
        e.accept();
        return true;
    case Key_Escape:
        dismissChain();
        e.accept();
        return true;
    default:
        break;
    }
    return false;
}

// ---------------------------------------------------------------- 绘制

int Menu::shadowExtent() const {
    // 不做越界绘制，脏区/裁剪都不需要外扩
    return 0;
}

void Menu::paint(Canvas& c) {
    const Theme& t = theme();
    const MenuStyle& st = style();
    const Rect r = rect();
    const int radius = dp(st.radius);

    // 弹出面板不画"越界外投影"。
    // 外投影画在控件矩形外面，而脏区 / tile 渲染只覆盖控件矩形及其有限外扩，
    // 两者的外扩量一旦对不上，四个方向就是"左上能画、右下被裁"，
    // 圆角缺口处叠出来的正是那两块黑色小三角。深色主题下靠背景层次 + 1px 边框
    // 区分层级已经够用，把投影彻底去掉比继续对外扩量更可靠。
    c.fillRoundRect(r, radius, st.background);
    c.strokeRoundRect(Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1), radius, st.border,
                      visualStroke(c, st.borderWidth));

    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = st.fontPt;
    c.setFont(f);

    // 勾选要占一格：以前勾画在左边距里，跟文字叠在一起（"✓保存"糊成一坨）。
    // 有条目勾选时统一把文字右移一格，视觉上才是"勾选列 + 文字列"。
    // checkable_ 时整列常显（未勾选也要有框），否则只在真有勾选项时才腾出这一格。
    bool anyChecked = checkable_;
    for (const MenuItem& it : items_)
        if (!it.separator && it.checked && it.showCheck) anyChecked = true;
    const int checkW = anyChecked ? dp(16) : 0;
    // 图标列：任意一行带图标就整列让位；没图标的行留空，不画占位图（空着就是占位）。
    const int iconW = hasIconColumn(items_) ? dp(kIconColumn) : 0;
    // 要滚的时候右侧让出一条滚动条通道：行底片、分隔线、文字都收在这条通道左边，
    // 否则滑块会压着文字画（"清单项做窄一点，右侧给滚动条空间"就是这个意思）。
    const bool scrolling = maxScroll() > 0;
    const int sbRoom = scrolling ? dp(14) : 0;

    // 项多时的滚动：整内容按 scrollY_ 上移，并裁到面板内区（圆角以内）。
    c.save();
    c.clipRoundRect(Rect(r.x + dp(1), r.y + dp(1), std::max(0, r.w - dp(2)), std::max(0, r.h - dp(2))), radius);
    if (scrollY_ > 0) c.translate(0, -scrollY_);

    for (size_t i = 0; i < items_.size(); ++i) {
        const MenuItem& it = items_[i];
        const Rect row = rowRect(static_cast<int>(i));
        if (row.bottom() > scrollY_ + r.h + dp(8) || row.y + row.h < scrollY_ - dp(8)) continue;

        if (it.separator) {
            c.fillRect(Rect(dp(8), row.y + row.h / 2, std::max(0, r.w - dp(16) - sbRoom), 1), st.separator);
            continue;
        }

        const bool en = it.enabled;
        const bool hi = static_cast<int>(i) == selected_ || static_cast<int>(i) == hovered_;

        if (hi && en) {
            c.fillRoundRect(Rect(dp(4), row.y + 1, std::max(0, r.w - dp(8) - sbRoom), row.h - 2), dp(5),
                            st.itemHover);
        }

        // 勾选框直接调外观层：paintCheckVisual 就是 CheckBox/RadioButton/表格单元格
        // 共用的那个函数。以前这里手画"方块 + 两段线对号"，跟真 CheckBox 的圆角、
        // 边框、hover 提亮、对号几何全是两套，看起来自然不一样。
        const int textX = dp(st.padX) + checkW + iconW;
        if (it.showCheck && (checkable_ || it.checked)) {
            const CheckStyle cs = resolveCheck(t);
            const int bs = visualDp(c, cs.boxSize);
            const int bx = dp(6);
            const int by = row.y + (row.h - bs) / 2;
            VisualState vs;
            vs.enabled = en;
            vs.hovered = hi && en;
            vs.hover01 = (hi && en) ? 1.f : 0.f;
            paintCheckVisual(c, Rect(bx, by, bs, bs), t, cs, vs, it.checked ? 1.f : 0.f, false,
                             CheckShape::Box, std::string(), Rect(), 0);
        }

        // 行首图标：勾选列右侧那一格，垂直居中。没有图标的行什么都不画 ——
        // 格子已经被 iconW 让出来了，文字位置和带图标的行严格对齐。
        if (iconW > 0 && it.icon != IconId::None) {
            const int px = dp(kIconGlyph);
            const PathRef g = iconPaintGeometry(it.icon, px, std::max(1.f, px / 11.f));
            if (g) {
                // 墨迹居中：字形 ink box 常常偏上/偏下，按方框居中会一高一低
                const Rect ib = g->bounds;
                const float inkCy = ib.y + static_cast<float>(ib.h) / 2.f;
                const float cy = static_cast<float>(row.y) + static_cast<float>(row.h) / 2.f;
                const float ix = static_cast<float>(dp(st.padX) + checkW) +
                                 (static_cast<float>(px) - ib.w) / 2.f;
                c.fillPath(g, Point(ix, cy - inkCy), en ? st.arrow : st.textDisabled);
            }
        }

        c.drawText(Rect(textX, row.y, std::max(0, r.w - textX - dp(st.arrowRoom) - sbRoom), row.h), it.label,
                   en ? st.text : st.textDisabled, AlignLeft | AlignVCenter);

        if (!it.submenu.empty()) {
            // 子菜单箭头跟 ComboBox 的下拉箭头用同一套内置图标几何（只是旋转成向右）。
            // 以前用三段 1dp 短线手拼 "›"，在 1.25 DPI 下每段只占 1.25px、还被抗锯齿抹成灰边，
            // 看起来就是个糊掉的斜点。图标几何是描边转填充，任何尺寸都干净。
            const int gpx = dp(12);
            const int gx = r.w - dp(19);
            const int gy = row.y + (row.h - gpx) / 2;
            // 用 1.8px 描边：chevron 本身是"窄长"形状（8 宽 × 16 高），线一粗两条斜线就在
            // 夹角处糊成实心块，看起来像钩子而不是箭头。格子和线宽要按"线间留白"来配。
            const PathRef chev = iconGeometry(IconId::ChevronRight, gpx, 1.8f);
            if (chev) {
                c.fillPath(chev, Point(gx, gy), en ? st.arrow : st.textDisabled);
            } else {
                const int ax = r.w - dp(18);
                const int ay = row.y + row.h / 2;
                const Color arrowColor = en ? st.arrow : st.textDisabled;
                c.fillRect(Rect(ax, ay - dp(3), dp(1) + 1, std::max(1, dp(2))), arrowColor);
                c.fillRect(Rect(ax + dp(1), ay - dp(1), dp(1) + 1, std::max(1, dp(2))), arrowColor);
                c.fillRect(Rect(ax, ay + dp(1), dp(1) + 1, std::max(1, dp(2))), arrowColor);
            }
        }
    }
    c.restore();

    // 需要滚动时在右侧画一条细滚动条：细轨 + 按比例滑动的滑块。
    // 没有它用户只看得到"一屏"，不知道下面还有（快速访问栏的自定义列表就是这种长列表）。
    // 几何统一走 scrollTrackRect / scrollThumbRect：画出来的位置必须和鼠标命中区一致，
    // 否则"看得见的地方抓不到"。击区比 3dp 的轨道宽得多，见 scrollTrackRect。
    if (maxScroll() > 0) {
        const Rect tr = scrollTrackRect();
        const Rect th = scrollThumbRect();
        const int w = th.w;
        c.fillRoundRect(Rect(th.x, tr.y, w, tr.h), w / 2, withAlpha(st.text, 32));
        c.fillRoundRect(th, w / 2, withAlpha(st.text, draggingThumb_ ? 190 : (hoverScroll_ ? 160 : 120)));
    }
}

} // namespace nui
