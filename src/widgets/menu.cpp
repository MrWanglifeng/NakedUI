#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/popup_window.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/visual.h"

#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/core/window.h"
#include "motion_util.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
constexpr int kMinWidth = 150;
// 图标列宽（dp）：16 的图标 + 4 的列间距。整列常显，缺图标的行留空位 ——
// 一行有图标、一行没有时不腾格子的话，文字会一高一低地左右错开。
constexpr int kIconColumn = 20;
constexpr int kIconGlyph = 16;
constexpr int kScrollArrowH = 22;

bool hasIconColumn(const std::vector<MenuItem>& items) {
    for (const MenuItem& it : items)
        if (!it.separator && it.icon != IconId::None) return true;
    return false;
}

Renderer& menuTextRenderer() {
    static Renderer renderer;
    return renderer;
}
} // namespace

ImageRef Menu::textImage(size_t index, const std::string& label, const Color& color, int w, int h, float scale,
                         const FontSpec& font) {
    if (index >= textCache_.size()) textCache_.resize(items_.size());
    TextCacheEntry& e = textCache_[index];
    const bool same = e.image && e.label == label && e.w == w && e.h == h &&
                      std::fabs(e.scale - scale) < 1e-3f && e.color.r == color.r && e.color.g == color.g &&
                      e.color.b == color.b && e.color.a == color.a && e.font == font;
    if (same) return e.image;
    e.label = label;
    e.w = w;
    e.h = h;
    e.scale = scale;
    e.color = color;
    e.font = font;
    e.image.reset();
    if (w <= 0 || h <= 0 || label.empty()) return nullptr;

    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
    Surface surface = Surface::fromBuffer(img->pixels.data(), w, h, w, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas canvas(list, surface.clip, scale);
    canvas.setFont(font);
    canvas.drawText(Rect(0, 0, w, h), label, Color(color.r, color.g, color.b, 255),
                    AlignLeft | AlignVCenter);
    menuTextRenderer().render(surface, list);
    e.image = img;
    return e.image;
}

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
    int y = scrollInset() + dp(6);
    for (int i = 0; i < index && i < static_cast<int>(items_.size()); ++i) {
        y += items_[static_cast<size_t>(i)].separator ? dp(9) : rowHeight();
    }
    if (index < 0 || index >= static_cast<int>(items_.size())) return Rect(0, y, width(), 0);
    const bool sep = items_[static_cast<size_t>(index)].separator;
    return Rect(0, y, width(), sep ? dp(9) : rowHeight());
}

int Menu::indexAt(const Point& localPos) const {
    int y = scrollInset() + dp(6) - scrollY_;
    for (size_t i = 0; i < items_.size(); ++i) {
        const int h = items_[i].separator ? dp(9) : rowHeight();
        if (localPos.y >= y && localPos.y < y + h) return static_cast<int>(i);
        y += h;
    }
    return -1;
}

bool Menu::overflowing() const { return sizeHint().h > height(); }

int Menu::scrollInset() const { return overflowing() ? dp(kScrollArrowH) : 0; }

// 项多到撑不下时：内容高 + 上下两条箭头带 - 可视高
int Menu::maxScroll() const {
    if (!overflowing()) return 0;
    return std::max(0, sizeHint().h + scrollInset() * 2 - height());
}

Rect Menu::scrollArrowRect(bool up) const {
    if (maxScroll() <= 0) return Rect();
    const Rect r = rect();
    const int band = scrollInset();
    return up ? Rect(0, 0, r.w, band) : Rect(0, r.h - band, r.w, band);
}

void Menu::ensureRowVisible(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    const Rect row = rowRect(index);
    const int inset = scrollInset();
    const int top = scrollY_ + inset;
    const int bottom = scrollY_ + height() - inset;
    if (row.y < top + dp(4)) {
        scrollY_ = std::max(0, row.y - inset - dp(6));
    } else if (row.y + row.h > bottom - dp(4)) {
        scrollY_ = std::min(maxScroll(), row.y + row.h - height() + inset + dp(6));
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
    if (w->usesTopLevelPopups()) return popupTopLevelAt(owner, anchorRect, std::move(items), pref);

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

Menu* Menu::popupTopLevel(Widget* anchor, std::vector<MenuItem> items, Placement pref) {
    if (!anchor) return nullptr;
    return popupTopLevelAt(anchor, anchor->windowRect(), std::move(items), pref);
}

Menu* Menu::popupTopLevelAt(Widget* owner, const Rect& anchorRect, std::vector<MenuItem> items, Placement pref) {
    if (!owner || !owner->window()) return nullptr;
    Window* w = owner->window();

    auto* menu = new Menu(std::move(items), nullptr);
    menu->anchor_ = owner;
    menu->prevFocus_ = w->focusWidget();

    // 弹窗自己负责外投影与毛玻璃底；Menu 卡片画在中间，投影落在透明留白区。
    auto* host = new PopupWindow(w, nullptr, true, true, true);
    host->setContent(menu);
    menu->popupHost_ = host;

    const Rect ownerWr = owner->windowRect();
    const Rect anchorLocal(anchorRect.x - ownerWr.x, anchorRect.y - ownerWr.y, anchorRect.w, anchorRect.h);
    // 菜单跟随触发控件：锚点所在滚动区域滚动时，菜单按新屏幕位置重新贴合。
    host->followAnchorWidget(owner, anchorLocal, pref, 4, 8, 320);

    Widget* prev = menu->prevFocus_;
    const Guard anchorGuard = owner->guard();
    const Guard prevGuard = prev ? prev->guard() : Guard();
    host->dismissed.connect(menu->guard(), [menu, owner, prev, anchorGuard, prevGuard]() {
        if (anchorGuard.alive()) owner->setFocus();
        else if (prevGuard.alive() && prev) prev->setFocus();
        menu->closed.emit();
    });

    host->show();
    return menu;
}

Menu* Menu::childMenu() const {
    if (topChild_) return topChild_;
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

    if (popupHost_) {
        Window* rootOwner = popupHost_->ownerWindow();
        if (!rootOwner) return;
        auto* child = new Menu(it.submenu, nullptr);
        child->parentMenu_ = this;
        child->anchor_ = this;
        auto* childHost = new PopupWindow(rootOwner, nullptr, true, true, true);
        childHost->setParentPopup(popupHost_);
        childHost->setContent(child);
        child->popupHost_ = childHost;

        const Rect row = rowRect(index);
        const Point rowTopLeft = mapToGlobal(Point(0, row.y - scrollY_));
        const Rect rowGlobal(rowTopLeft.x, rowTopLeft.y, width(), std::max(row.h, 1));
        childHost->placeAnchored(rowGlobal, Placement::Right, 0, 8, 0);

        const Guard parentGuard = guard();
        childHost->dismissed.connect(child->guard(), [this, parentGuard, child]() {
            if (!parentGuard.alive()) return;
            if (topChild_ == child) topChild_ = nullptr;
            if (openSub_ >= 0) {
                openSub_ = -1;
                update();
            }
        });
        childHost->show();
        topChild_ = child;
        openSub_ = index;
        update();
        return;
    }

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
    if (popupHost_) {
        if (topChild_) {
            Menu* child = topChild_;
            topChild_ = nullptr;
            if (PopupWindow* h = child->popupHost_) h->dismiss();
        }
        openSub_ = -1;
        update();
        return;
    }
    Menu* child = childMenu();
    if (child && window()) window()->closeOverlay(child);
    openSub_ = -1;
    update();
}

void Menu::dismissChain() {
    if (popupHost_) {
        Menu* root = this;
        while (root->parentMenu_) root = root->parentMenu_;
        if (root->popupHost_) root->popupHost_->dismiss();
        return;
    }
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

void Menu::overlayClosed() {
    closed.emit();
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

// ---------------------------------------------------------------- 事件

bool Menu::mouseMoveEvent(MouseEvent& e) {
    int arrow = -1;
    if (maxScroll() > 0) {
        if (scrollArrowRect(true).contains(e.pos())) arrow = 0;
        else if (scrollArrowRect(false).contains(e.pos())) arrow = 1;
    }
    if (arrow != hoverArrow_) {
        hoverArrow_ = arrow;
        update();
    }
    if (arrow >= 0) {
        if (hovered_ >= 0) {
            hovered_ = -1;
            detail::animate01(this, hover01_, false, style().hover);
        }
        e.accept();
        return true;
    }
    const int i = indexAt(e.pos());
    if (i != hovered_) {
        hovered_ = i;
        if (i >= 0) {
            lastHovered_ = i;
            detail::fadeIn01(this, hover01_, style().hover);
        } else {
            detail::animate01(this, hover01_, false, style().hover);
        }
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
    // 上下箭头按钮：内容放不下时显示，点一下滚一行；鼠标滚轮仍然可用。
    if (maxScroll() > 0) {
        if (scrollArrowRect(true).contains(e.pos())) {
            if (scrollY_ > 0) {
                scrollY_ = std::max(0, scrollY_ - rowHeight());
                update();
            }
            e.accept();
            return true;
        }
        if (scrollArrowRect(false).contains(e.pos())) {
            if (scrollY_ < maxScroll()) {
                scrollY_ = std::min(maxScroll(), scrollY_ + rowHeight());
                update();
            }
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
    if (hovered_ >= 0) detail::animate01(this, hover01_, false, style().hover);
    hovered_ = -1;
    hoverArrow_ = -1;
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
        if (par && popupHost_) {
            popupHost_->dismiss();
            par->setFocus();
            par->closeSubmenu();
            par->update();
            e.accept();
            return true;
        }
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

bool Menu::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    int idx = -1;
    bool pressed = false;
    if (pressedItem_ >= 0) {
        idx = pressedItem_;
        pressed = true;
    } else if (hovered_ >= 0) {
        idx = hovered_;
    } else if (hover01_ > 0.001f) {
        idx = lastHovered_;
    }
    if (idx < 0 || idx >= static_cast<int>(items_.size())) return false;
    const MenuItem& it = items_[static_cast<size_t>(idx)];
    if (it.separator || !it.enabled) return false;
    const float strength = std::max(hover01_ * 0.45f, pressed ? 0.85f : 0.f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const MenuStyle& st = style();
    const Rect row = rowRect(idx).translated(0, -scrollY_);
    const Rect r = rect();
    const Rect target = Rect(dp(4), row.y + 1, std::max(0, r.w - dp(8)), std::max(1, row.h - 2));
    if (target.isEmpty()) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(target, 5, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    (void)st;
    return true;
}

void Menu::paint(Canvas& c) {
    const Theme& t = theme();
    const MenuStyle& st = style();
    const Rect r = rect();
    // Canvas 圆角是逻辑 dp，统一交给画布换算一次；不能再 dp 后重复放大。
    const int radius = std::max(0, st.radius);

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
    // 项多时的滚动：上下各留一条箭头带，内容裁在中间区域滚动，不再画滚动条。
    const int inset = scrollInset();
    c.save();
    if (inset > 0) {
        c.clipRect(Rect(r.x + dp(1), r.y + inset, std::max(0, r.w - dp(2)),
                        std::max(0, r.h - inset * 2)));
    } else {
        c.clipRoundRect(Rect(r.x + dp(1), r.y + dp(1), std::max(0, r.w - dp(2)), std::max(0, r.h - dp(2))),
                        radius);
    }
    if (scrollY_ > 0) c.translate(0, -scrollY_);

    for (size_t i = 0; i < items_.size(); ++i) {
        const MenuItem& it = items_[i];
        const Rect row = rowRect(static_cast<int>(i));
        if (row.bottom() > scrollY_ + r.h + dp(8) || row.y + row.h < scrollY_ - dp(8)) continue;

        if (it.separator) {
            c.fillRect(Rect(dp(8), row.y + row.h / 2, std::max(0, r.w - dp(16)), 1), st.separator);
            continue;
        }

        const bool en = it.enabled;
        const bool hi = static_cast<int>(i) == selected_ || static_cast<int>(i) == hovered_;

        if (hi && en) {
            const bool isHover = static_cast<int>(i) == hovered_;
            const bool isSel = static_cast<int>(i) == selected_;
            const Color bg = isHover && !isSel
                                 ? detail::mix01(Color(st.itemHover.r, st.itemHover.g, st.itemHover.b, 0),
                                                 st.itemHover, hover01_)
                                 : (isHover ? detail::mix01(st.itemHover, st.itemHover, hover01_) : st.itemHover);
            const Rect rowBg = Rect(dp(4), row.y + 1, std::max(0, r.w - dp(8)), row.h - 2);
            const SurfaceGeometry g = makeSurfaceGeometry(rowBg, 5, 0, false, c.scaleFactor());
            paintSurfaceFill(c, g, bg);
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

        const int textW = std::max(0, r.w - textX - dp(st.arrowRoom));
        const Color textCol = en ? st.text : st.textDisabled;
        const ImageRef img = textImage(i, it.label, textCol, textW, row.h, c.scaleFactor(), f);
        if (img && textW > 0 && row.h > 0) {
            const float alpha = static_cast<float>(textCol.a) / 255.f;
            c.drawImage(img, Rect(0, 0, img->width, img->height), Rect(textX, row.y, textW, row.h), alpha,
                        ImageQuality::Bilinear);
        }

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

    // 溢出时只在上下两端显示滚动箭头（内容放得下时不显示）。
    if (inset > 0) {
        const int glyphPx = dp(12);
        for (int side = 0; side < 2; ++side) {
            const bool up = side == 0;
            const Rect band = scrollArrowRect(up);
            if (band.isEmpty()) continue;
            c.fillRect(band, st.background);
            const bool can = up ? scrollY_ > 0 : scrollY_ < maxScroll();
            if (hoverArrow_ == side && can) {
                c.fillRoundRect(band.adjusted(dp(3), dp(2), dp(3), dp(2)), 4, st.itemHover);
            }
            const Color fg = can ? st.arrow : st.textDisabled;
            const PathRef glyph = iconGeometry(up ? IconId::ChevronUp : IconId::ChevronDown, glyphPx, 1.8f);
            if (glyph) {
                const Rect ib = glyph->bounds;
                const float cy = static_cast<float>(band.y) + static_cast<float>(band.h) / 2.f;
                const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) / 2.f;
                c.fillPath(glyph, Point(cx - static_cast<float>(ib.w) / 2.f - ib.x,
                                        cy - static_cast<float>(ib.h) / 2.f - ib.y),
                           fg);
            } else {
                const Point ctr(band.x + band.w / 2, band.y + band.h / 2);
                const int s = dp(4);
                if (up) {
                    c.drawLine(Point(ctr.x - s, ctr.y + s / 2), Point(ctr.x, ctr.y - s / 2), fg, std::max(1, dp(1)));
                    c.drawLine(Point(ctr.x, ctr.y - s / 2), Point(ctr.x + s, ctr.y + s / 2), fg, std::max(1, dp(1)));
                } else {
                    c.drawLine(Point(ctr.x - s, ctr.y - s / 2), Point(ctr.x, ctr.y + s / 2), fg, std::max(1, dp(1)));
                    c.drawLine(Point(ctr.x, ctr.y + s / 2), Point(ctr.x + s, ctr.y - s / 2), fg, std::max(1, dp(1)));
                }
            }
        }
    }
}

} // namespace nui
