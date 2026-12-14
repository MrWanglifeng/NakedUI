#include "nakedui/widgets/tabwidget.h"

#include "nakedui/core/visual.h"

#include <algorithm>

namespace nui {

TabWidget::TabWidget(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

// ------------------------------------------------------------------ 页

int TabWidget::addTab(const std::string& text, Widget* page) { return insertTab(count(), text, page); }

int TabWidget::insertTab(int index, const std::string& text, Widget* page) {
    // 已经在别的容器里的页面不能硬抢：所有权混乱比少一个标签难查得多
    if (page && page->parent() && page->parent() != this) return -1;
    if (index < 0) index = 0;
    if (index > count()) index = count();

    Tab t;
    t.text = text;
    t.page = page;
    t.closable = closableAll_;
    tabs_.insert(tabs_.begin() + index, t);

    if (page) {
        addChild(page);          // 接管所有权（已在 children_ 里时是空操作）
        page->setVisible(false); // 只有当前页可见，先按不可见挂上去
    }
    if (current_ >= index) ++current_;  // 插在当前页左边：当前页跟着往右挪一位

    invalidateTabs();
    const bool autoSelect = (current_ < 0 && count() > 0);
    if (autoSelect) current_ = 0;
    syncPages();
    updateGeometry();
    update();
    if (autoSelect) currentChanged.emit(current_);  // 第一页自动选中，和用户点出来的一样
    return index;
}

Widget* TabWidget::removeTab(int index) {
    if (!validTab(index)) return nullptr;
    const Tab t = tabs_[static_cast<size_t>(index)];
    const int oldCurrent = current_;
    // 判"当前页变了"要看页面本身，不能只看下标：删掉当前页后顶上来的是另一页，
    // 而下标可能原地不动（删第一个 / 删最后一个都是这样）
    Widget* const oldPage = pageAt(oldCurrent);
    tabs_.erase(tabs_.begin() + index);

    if (t.page) {
        // releaseChild 内部会调 Window::forgetWidget：焦点/抓取/悬停的裸指针先摘掉，
        // 否则窗口下一次派发就打到已释放页面里（这条坑在 v1.26 踩过一次）
        releaseChild(t.page);
        t.page->setVisible(false);
    }

    if (tabs_.empty()) {
        current_ = -1;
    } else if (index < current_) {
        --current_;
    } else if (index == current_) {
        current_ = std::min(index, count() - 1);  // 删掉当前页：后一页顶上，末尾则前移
    }

    invalidateTabs();
    hovered_ = -1;
    closeHover_ = false;
    pressedTab_ = -1;
    pressedClose_ = -1;
    syncPages();
    updateGeometry();
    update();
    if (current_ != oldCurrent || pageAt(current_) != oldPage) currentChanged.emit(current_);
    return t.page;
}

void TabWidget::clearTabs() {
    if (tabs_.empty()) return;
    const int oldCurrent = current_;
    for (Tab& t : tabs_) {
        if (!t.page) continue;
        releaseChild(t.page);
        t.page->setVisible(false);
    }
    tabs_.clear();
    current_ = -1;
    hovered_ = -1;
    closeHover_ = false;
    pressedTab_ = -1;
    pressedClose_ = -1;
    invalidateTabs();
    updateGeometry();
    update();
    if (oldCurrent != -1) currentChanged.emit(-1);
}

void TabWidget::setCurrentIndex(int index) {
    if (index != -1 && !validTab(index)) return;  // 越界当没听见，不发信号
    if (index == current_) return;
    current_ = index;
    syncPages();
    update();
    currentChanged.emit(current_);
}

Widget* TabWidget::currentPage() const { return pageAt(current_); }

Widget* TabWidget::pageAt(int index) const {
    const Tab* t = tabOrNull(index);
    return t ? t->page : nullptr;
}

Rect TabWidget::pageRect() const {
    const int barH = tabBarHeight();
    return Rect(0, barH, std::max(0, width()), std::max(0, height() - barH));
}

int TabWidget::tabBarHeight() const { return dp(std::max(1, style().barHeight)); }

void TabWidget::syncPages() {
    for (int i = 0; i < count(); ++i) {
        Tab& t = tabs_[static_cast<size_t>(i)];
        if (!t.page) continue;
        t.page->setGeometry(pageRect());
        t.page->setVisible(i == current_);
    }
}

// ------------------------------------------------------------------ 标签属性

const std::string& TabWidget::tabText(int index) const {
    static const std::string kEmpty;
    const Tab* t = tabOrNull(index);
    return t ? t->text : kEmpty;
}

void TabWidget::setTabText(int index, const std::string& text) {
    Tab* t = validTab(index) ? &tabs_[static_cast<size_t>(index)] : nullptr;
    if (!t || t->text == text) return;
    t->text = text;
    invalidateTabs();     // 文字宽度变了 → 标签宽重算
    updateGeometry();
    update();
}

IconId TabWidget::tabIcon(int index) const {
    const Tab* t = tabOrNull(index);
    return t ? t->icon : IconId::None;
}

void TabWidget::setTabIcon(int index, IconId icon) {
    Tab* t = validTab(index) ? &tabs_[static_cast<size_t>(index)] : nullptr;
    if (!t || t->icon == icon) return;
    t->icon = icon;
    invalidateTabs();     // 图标占宽，要重排
    updateGeometry();
    update();
}

bool TabWidget::isTabEnabled(int index) const {
    const Tab* t = tabOrNull(index);
    return t ? t->enabled : false;
}

void TabWidget::setTabEnabled(int index, bool on) {
    Tab* t = validTab(index) ? &tabs_[static_cast<size_t>(index)] : nullptr;
    if (!t || t->enabled == on) return;
    t->enabled = on;
    if (!on && hovered_ == index) {
        hovered_ = -1;
        closeHover_ = false;
    }
    update();
}

void TabWidget::setTabsClosable(bool on) {
    if (closableAll_ == on) return;
    closableAll_ = on;
    for (Tab& t : tabs_) t.closable = on;
    invalidateTabs();
    updateGeometry();
    update();
}

void TabWidget::setTabClosable(int index, bool on) {
    Tab* t = validTab(index) ? &tabs_[static_cast<size_t>(index)] : nullptr;
    if (!t || t->closable == on) return;
    t->closable = on;
    invalidateTabs();
    updateGeometry();
    update();
}

bool TabWidget::isTabClosable(int index) const {
    const Tab* t = tabOrNull(index);
    return t ? t->closable : false;
}

void TabWidget::setFontSize(int pointSize) {
    if (fontSize_ == pointSize) return;
    fontSize_ = pointSize;
    invalidateTabs();
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 宽度

int TabWidget::textWidth(const std::string& text) const {
    if (text.empty()) return 0;
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : style().fontPt;
    return measureTextStandalone(text, f, scaleFactor()).w;
}

int TabWidget::naturalWidth(const Tab& t) const {
    const TabStyle& s = style();
    int w = dp(std::max(0, s.padX)) * 2 + textWidth(t.text);
    if (t.icon != IconId::None) w += dp(s.iconSize) + dp(s.iconGap);
    if (t.closable) w += dp(s.closeRoom);
    return w;
}

void TabWidget::invalidateTabs() const {
    widthsDirty_ = true;
    cachedWidth_ = -1;
}

void TabWidget::ensureWidths() const {
    const int avail = width();
    if (!widthsDirty_ && cachedWidth_ == avail && widths_.size() == tabs_.size()) return;
    widthsDirty_ = false;
    cachedWidth_ = avail;
    widths_.assign(tabs_.size(), 0);
    starts_.assign(tabs_.size(), 0);
    if (tabs_.empty()) return;

    const TabStyle& s = style();
    const int minW = std::max(1, dp(s.minTabWidth));
    long long total = 0;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        widths_[i] = std::max(1, naturalWidth(tabs_[i]));
        total += widths_[i];
    }

    // 够宽就按内容宽从左往右排（不拉伸：标签宽跟着文字走，才看得出"文字变了"）
    if (avail > 0 && total > avail) {
        std::vector<int> floors(tabs_.size(), 0);
        long long floorSum = 0;
        long long weightSum = 0;
        for (size_t i = 0; i < tabs_.size(); ++i) {
            floors[i] = std::min(widths_[i], minW);
            floorSum += floors[i];
            weightSum += widths_[i] - floors[i];
        }
        if (floorSum >= avail) {
            // 连下限都放不下：从左往右排到放不下为止，后面的记 0（不画、不可点，键盘仍可达）
            int x = 0;
            size_t i = 0;
            for (; i < tabs_.size(); ++i) {
                if (x + floors[i] > avail) break;
                widths_[i] = floors[i];
                x += widths_[i];
            }
            for (; i < tabs_.size(); ++i) widths_[i] = 0;
        } else {
            // 先给每个标签它的下限，剩下的按"超出下限的部分"等比分配
            const long long extra = static_cast<long long>(avail) - floorSum;
            long long given = 0;
            for (size_t i = 0; i < tabs_.size(); ++i) {
                const long long room = widths_[i] - floors[i];
                const long long add = weightSum > 0 ? extra * room / weightSum : 0;
                widths_[i] = static_cast<int>(floors[i] + add);
                given += add;
            }
            // 整除余量补给最后一个还有余量的标签：严格铺满，不留下 1px 缝
            int last = static_cast<int>(tabs_.size()) - 1;
            while (last >= 0 && widths_[static_cast<size_t>(last)] <= floors[static_cast<size_t>(last)]) --last;
            if (last >= 0) widths_[static_cast<size_t>(last)] += static_cast<int>(extra - given);
        }
    }

    int x = 0;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        starts_[i] = x;
        x += widths_[i];
    }
}

Rect TabWidget::tabRect(int index) const {
    if (!validTab(index)) return Rect();
    ensureWidths();
    const size_t i = static_cast<size_t>(index);
    if (widths_[i] <= 0) return Rect();
    return Rect(starts_[i], 0, widths_[i], tabBarHeight());
}

Rect TabWidget::closeRect(int index) const {
    const Rect r = tabRect(index);
    if (r.isEmpty() || !isTabClosable(index)) return Rect();
    const TabStyle& s = style();
    const int side = dp(std::max(1, s.closePx));
    const int room = dp(std::max(side, s.closeRoom));
    return Rect(r.right() - room + (room - side) / 2, r.y + (r.h - side) / 2, side, side);
}

int TabWidget::tabAt(const Point& p) const {
    if (p.y < 0 || p.y >= tabBarHeight()) return -1;
    ensureWidths();
    for (int i = 0; i < count(); ++i) {
        const size_t k = static_cast<size_t>(i);
        if (widths_[k] <= 0) continue;
        if (p.x >= starts_[k] && p.x < starts_[k] + widths_[k]) return i;
    }
    return -1;
}

// ------------------------------------------------------------------ 样式

void TabWidget::setStyle(const TabStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    invalidateTabs();
    updateGeometry();
    update();
}

void TabWidget::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    invalidateTabs();
    updateGeometry();
    update();
}

const TabStyle& TabWidget::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveTab(theme());
    }
    return style_;
}

void TabWidget::notifyStyleChanged() {
    styleDirty_ = true;
    invalidateTabs();
    Widget::notifyStyleChanged();  // 顺带 updateGeometry + update
}

Size TabWidget::sizeHint() const {
    int w = 0;
    for (const Tab& t : tabs_) w += std::max(1, naturalWidth(t));
    w = std::max(w, dp(160));
    int h = tabBarHeight();
    if (Widget* p = currentPage()) {
        const Size ph = p->sizeHint();
        w = std::max(w, ph.w);
        h += ph.h;
    } else {
        h += dp(80);
    }
    return Size(w, h);
}

Size TabWidget::minimumSizeHint() const {
    const TabStyle& s = style();
    const int shown = std::min(count(), 3);  // 至少留三个标签的下限宽
    const int w = shown > 0 ? dp(std::max(1, s.minTabWidth)) * shown : dp(120);
    return Size(w, tabBarHeight() + dp(40));
}

// ------------------------------------------------------------------ 绘制

void TabWidget::paint(Canvas& c) {
    const TabStyle& s = style();
    const Rect r = rect();
    const int barH = tabBarHeight();
    if (r.isEmpty() || barH <= 0) return;
    ensureWidths();

    const bool en = isEnabled();
    VisualState st;
    st.enabled = en;
    st.focused = hasFocus();

    // 1) 标签条底板
    if (s.shape) {
        s.shape.call(c, Rect(0, 0, r.w, barH), st);
    } else if (s.barBg.a > 0) {
        c.fillRect(Rect(0, 0, r.w, barH), s.barBg);
    }

    FontSpec font;
    font.family = theme().fontFamily;
    font.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;

    // 2) 标签
    for (int i = 0; i < count(); ++i) {
        const Rect tr = tabRect(i);
        if (tr.isEmpty()) continue;  // 放不下的标签：不画（键盘仍可达）
        const Tab& tab = tabs_[static_cast<size_t>(i)];
        const bool sel = (i == current_);
        const bool tabEn = en && tab.enabled;
        const bool hov = tabEn && hovered_ == i;
        const Color fg = !tabEn ? s.textDisabled : (sel ? s.textSelected : s.text);

        if (sel) {
            if (s.tabBgSelected.a > 0) c.fillRect(tr, s.tabBgSelected);
            // 选中指示条：底部一条圆头短线。整块底色的方案在"标签条和页面同色"时看不出来，
            // 这条线换个主题也只是换 token，不会脏
            const int ih = std::max(1, dp(s.indicatorHeight));
            const int inset = dp(std::max(0, s.indicatorInset));
            const Rect ind(tr.x + inset, barH - ih - dp(1), std::max(0, tr.w - inset * 2), ih);
            if (ind.w > 0) c.fillRoundRect(ind, ih / 2, s.indicator);
        } else {
            // 未选中：悬停只画一条灰色下划线（与选中指示条同几何、同内缩），
            // 不铺整块底片 —— 整块高亮和选中态抢注意力，标签条也显脏。
            // 按下仍给一次底片反馈，按下去和划过要有区别。
            if (pressedTab_ == i) {
                const int v = dp(std::max(0, s.hoverInset));
                const Rect chip(tr.x + v, v, std::max(0, tr.w - v * 2), std::max(0, barH - v * 2));
                if (chip.w > 0 && chip.h > 0)
                    c.fillRoundRect(chip, dp(std::max(0, s.radius)), s.tabBgPressed);
            } else if (hov) {
                const int ih = std::max(1, dp(s.indicatorHeight));
                const int inset = dp(std::max(0, s.indicatorInset));
                const Rect ind(tr.x + inset, barH - ih - dp(1), std::max(0, tr.w - inset * 2), ih);
                if (ind.w > 0) c.fillRoundRect(ind, ih / 2, s.hoverUnderline);
            }
        }

        // 图标 + 文字：图标靠左，文字在"图标之后、关闭按钮之前"这块里居中
        int left = tr.x + dp(std::max(0, s.padX));
        int right = tr.right() - (tab.closable ? dp(std::max(0, s.closeRoom)) : dp(std::max(0, s.padX)));
        if (tab.icon != IconId::None) {
            const int ip = dp(std::max(1, s.iconSize));
            if (const PathRef g = iconGeometry(tab.icon, ip, std::max(1.f, ip / 12.f))) {
                c.fillPath(g, Point(static_cast<float>(left), static_cast<float>(tr.y + (tr.h - ip) / 2)), fg);
            }
            left += ip + dp(std::max(0, s.iconGap));
        }
        if (!tab.text.empty() && right > left) {
            c.setFont(font);
            c.drawText(Rect(left, tr.y, right - left, tr.h), tab.text, fg,
                       AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
        }

        // 关闭按钮（常显：隐藏到 hover 才出会让命中区不可预期）
        const Rect cr = closeRect(i);
        if (!cr.isEmpty()) {
            if (closeHover_ && hovered_ == i) c.fillRoundRect(cr, dp(3), s.closeBgHover);
            const int cp = dp(std::max(1, s.closePx));
            if (const PathRef x = iconGeometry(IconId::Close, cp, std::max(1.5f, cp * 0.09f))) {
                c.fillPath(x, Point(static_cast<float>(cr.x), static_cast<float>(cr.y)),
                           !tabEn ? s.textDisabled : (closeHover_ && hovered_ == i ? s.closeGlyphHover : s.closeGlyph));
            }
        }
    }

    // 3) 标签条与页面之间的那根线
    const int bw = visualStroke(c, s.borderWidth);
    if (bw > 0 && s.divider.a > 0) c.fillRect(Rect(0, barH - bw, r.w, bw), s.divider);

    // 4) 焦点环：只框当前标签，和表格的 focus 语义一致（键盘进来才画）
    if (hasFocus() && focusVisible() && validTab(current_)) {
        const Rect tr = tabRect(current_);
        if (!tr.isEmpty()) {
            c.strokeRoundRect(tr.adjusted(1, 1, 1, 1), dp(std::max(0, s.radius)), s.focusRing,
                              visualStroke(c, theme().focusRingWidth));
        }
    }

    if (s.decor) s.decor.call(c, Rect(0, 0, r.w, barH), st);
}

// ------------------------------------------------------------------ 事件

void TabWidget::resizeEvent(const Size& oldSize) {
    (void)oldSize;
    // 标签宽要按新宽度重算（压缩档和铺满都跟宽度有关）
    invalidateTabs();
    syncPages();
}

bool TabWidget::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    const int idx = tabAt(e.pos());
    if (idx < 0) return false;  // 空白区：不吃这个事件

    setFocus();
    if (!tabs_[static_cast<size_t>(idx)].enabled) {
        e.accept();  // 禁用的标签吃掉点击，但不切页
        return true;
    }
    if (closeRect(idx).contains(e.pos())) {
        pressedClose_ = idx;
    } else {
        pressedTab_ = idx;
    }
    update();
    e.accept();
    return true;
}

bool TabWidget::mouseReleaseEvent(MouseEvent& e) {
    const int pt = pressedTab_;
    const int pc = pressedClose_;
    if (pt < 0 && pc < 0) return false;
    pressedTab_ = -1;
    pressedClose_ = -1;
    update();
    e.accept();

    if (pc >= 0) {
        // 按下与松开必须落在同一个关闭按钮上才算一次点击（和表格格内部件同一口径）
        if (closeRect(pc).contains(e.pos())) tabCloseRequested.emit(pc);
        return true;
    }
    if (tabAt(e.pos()) == pt) {
        setCurrentIndex(pt);   // 先发 currentChanged
        tabClicked.emit(pt);   // 再发"点到这个标签"（槽里可能已经把它删了，之后不再碰成员）
    }
    return true;
}

bool TabWidget::mouseMoveEvent(MouseEvent& e) {
    const int idx = tabAt(e.pos());
    const bool hot = idx >= 0 && isEnabled() && tabs_[static_cast<size_t>(idx)].enabled &&
                     closeRect(idx).contains(e.pos());
    if (idx == hovered_ && hot == closeHover_) {
        e.accept();
        return true;
    }
    hovered_ = idx;
    closeHover_ = hot;
    setCursor(idx >= 0 && tabs_[static_cast<size_t>(idx)].enabled ? CursorShape::Hand : CursorShape::Arrow);
    update();
    e.accept();
    return true;
}

bool TabWidget::keyPressEvent(KeyEvent& e) {
    if (count() == 0) return false;
    const bool ctrl = (e.modifiers() & ControlModifier) != 0;
    const bool shift = (e.modifiers() & ShiftModifier) != 0;

    if (ctrl && e.key() == Key_Tab) {
        const int n = nextEnabled(current_, shift ? -1 : 1, true);
        if (n >= 0) setCurrentIndex(n);
        e.accept();
        return true;
    }

    int target = -1;
    switch (e.key()) {
    case Key_Left:
        target = nextEnabled(current_, -1, false);
        break;
    case Key_Right:
        target = nextEnabled(current_, 1, false);
        break;
    case Key_Home:
        target = nextEnabled(-1, 1, false);
        break;
    case Key_End:
        target = nextEnabled(count(), -1, false);
        break;
    default:
        return false;
    }
    if (target >= 0) setCurrentIndex(target);
    e.accept();
    return true;
}

void TabWidget::enterEvent() { update(); }

void TabWidget::leaveEvent() {
    if (hovered_ < 0 && !closeHover_) return;
    hovered_ = -1;
    closeHover_ = false;
    setCursor(CursorShape::Arrow);
    update();
}

int TabWidget::nextEnabled(int from, int dir, bool wrap) const {
    const int n = count();
    if (n == 0 || dir == 0) return -1;
    int i = from;
    for (int step = 0; step < n; ++step) {
        i += dir;
        if (i < 0 || i >= n) {
            if (!wrap) return -1;
            i = (i + n) % n;
        }
        if (tabs_[static_cast<size_t>(i)].enabled) return i;
    }
    return -1;
}

} // namespace nui