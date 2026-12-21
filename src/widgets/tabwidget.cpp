#include "nakedui/widgets/tabwidget.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "motion_util.h"
#include "page_transition.h"

#include <algorithm>

namespace nui {

TabWidget::TabWidget(Widget* parent) : Widget(parent), pageSlide_(new detail::PageSlide) { setCursor(CursorShape::Arrow); }
TabWidget::~TabWidget() = default;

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
    if (current_ >= index) {
        ++current_;  // 插在当前页左边：当前页跟着往右挪一位
        snapSelectionAnim();
    }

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
    snapSelectionAnim();
    anim::stopTransition(this, &hoverProgress_);
    hoverProgress_ = 0.f;
    hoverAnimIndex_ = -1;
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
    snapSelectionAnim();
    anim::stopTransition(this, &hoverProgress_);
    hoverProgress_ = 0.f;
    hoverAnimIndex_ = -1;
    invalidateTabs();
    updateGeometry();
    update();
    if (oldCurrent != -1) currentChanged.emit(-1);
}

void TabWidget::setCurrentIndex(int index) {
    if (index != -1 && !validTab(index)) return;  // 越界当没听见，不发信号
    if (index == current_) return;
    const int prev = current_;
    Widget* const oldPage = prev >= 0 ? pageAt(prev) : nullptr;
    Widget* const newPage = index >= 0 ? pageAt(index) : nullptr;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    const Rect fromRect = validTab(prev) ? tabRect(prev) : Rect();
    const bool canSlide = oldPage && newPage && oldPage != newPage && isVisible() && window() &&
                          window()->isShown() && anim::allowsMotion(this);
    current_ = index;
    const Motion m = style().indicatorMotion;
    if (canSlide && m.ms > 0) {
        // 非当前页保持隐藏；旧页与目标页由切页过渡接管几何与可见性。
        for (int i = 0; i < count(); ++i) {
            Widget* p = pageAt(i);
            if (!p || p == oldPage || p == newPage) continue;
            p->setVisible(false);
            p->setGeometry(pageRect());
        }
        startPageSlide(oldPage, newPage, index > prev ? 1 : -1, m.ms, m.ease);
    } else {
        syncPages();
    }

    const Rect toRect = validTab(index) ? tabRect(index) : Rect();
    if (!fromRect.isEmpty() && !toRect.isEmpty() && window() && isVisible() && anim::allowsMotion(this)) {
        anim::stopTransition(this, &indicatorProgress_);
        selFrom_ = fromRect;
        selTo_ = toRect;
        indicatorFadeFrom_ = prev;
        indicatorProgress_ = 0.f;
        anim::tween(&indicatorProgress_, 0.f, 1.f, m.ms, m.ease)
            ->attach(this)
            ->onFinished([this]() {
                indicatorFadeFrom_ = -1;
                update();
            })
            ->start();
    } else {
        snapSelectionAnim();
    }
    update();
    currentChanged.emit(current_);
}

void TabWidget::startPageSlide(Widget* oldPage, Widget* newPage, int direction, int ms, Easing ease) {
    if (!pageSlide_ || !oldPage || !newPage) {
        syncPages();
        return;
    }
    const Guard oldG = oldPage->guard();
    const Guard newG = newPage->guard();
    // 整页推入/推出：旧页向左(-)/右(+)滑出一整页宽，新页从另一侧同步滑入一整页宽。
    // 两页几何始终首尾相接、互不重叠，页面透明处只会露出容器自己的底色，
    // 不会再出现新旧页叠在一起把背景混花。用整页距离而不是 22dp 小位移。
    const int distance = std::max(1, pageRect().w);
    oldPage->setVisible(true);
    newPage->setVisible(true);
    newPage->setGeometry(pageRect());
    setChildrenClip(pageRect());
    pageSlide_->start(this, oldPage, newPage, direction, distance, ms, ease,
                     [this, oldG, newG, direction, distance](float t) {
                         const Rect area = pageRect();
                         const float offNew = (direction >= 0 ? 1.f : -1.f) * (1.f - t) * static_cast<float>(distance);
                         const float offOld = (direction >= 0 ? -1.f : 1.f) * t * static_cast<float>(distance);
                         if (oldG.alive()) {
                             Widget* p = nullptr;
                             for (int i = 0; i < count(); ++i) {
                                 if (pageAt(i) && pageAt(i)->guard().sameSource(oldG)) { p = pageAt(i); break; }
                             }
                             if (p) {
                                 p->setGeometry(Rect(area.x + static_cast<int>(std::lround(offOld)), area.y, area.w, area.h));
                                 p->setVisible(t < 0.999f);
                             }
                         }
                         if (newG.alive()) {
                             Widget* p = nullptr;
                             for (int i = 0; i < count(); ++i) {
                                 if (pageAt(i) && pageAt(i)->guard().sameSource(newG)) { p = pageAt(i); break; }
                             }
                             if (p) {
                                 p->setGeometry(Rect(area.x + static_cast<int>(std::lround(offNew)), area.y, area.w, area.h));
                                 p->setVisible(true);
                             }
                         }
                     },
                     [this, oldG, newG]() {
                         setChildrenClip(Rect());
                         for (int i = 0; i < count(); ++i) {
                             Widget* p = pageAt(i);
                             if (!p) continue;
                             p->setGeometry(pageRect());
                             const bool isOld = p->guard().sameSource(oldG);
                             const bool isNew = p->guard().sameSource(newG);
                             if (isOld) {
                                 if (i != current_) p->setVisible(false);
                             } else if (isNew) {
                                 p->setVisible(i == current_);
                             }
                         }
                         update();
                     });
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

Rect TabWidget::indicatorRectFor(const Rect& tabR) const {
    if (tabR.isEmpty()) return Rect();
    const TabStyle& s = style();
    const int ih = std::max(1, dp(s.indicatorHeight));
    const int inset = dp(std::max(0, s.indicatorInset));
    const int barH = tabBarHeight();
    return Rect(tabR.x + inset, barH - ih - dp(1), std::max(0, tabR.w - inset * 2), ih);
}

Rect TabWidget::selectedTabRect() const {
    const Rect cur = tabRect(current_);
    if (indicatorProgress_ < 0.999f && !selFrom_.isEmpty() && !selTo_.isEmpty()) {
        const float t = std::clamp(indicatorProgress_, 0.f, 1.f);
        const auto lerpI = [t](int a, int b) {
            return a + static_cast<int>(static_cast<float>(b - a) * t + 0.5f);
        };
        return Rect(lerpI(selFrom_.x, selTo_.x), lerpI(selFrom_.y, selTo_.y),
                    lerpI(selFrom_.w, selTo_.w), lerpI(selFrom_.h, selTo_.h));
    }
    return cur;
}

Rect TabWidget::selectedIndicatorRect() const {
    if (!validTab(current_)) return Rect();
    return indicatorRectFor(selectedTabRect());
}

void TabWidget::snapSelectionAnim() {
    anim::stopTransition(this, &indicatorProgress_);
    indicatorProgress_ = 1.f;
    selFrom_ = Rect();
    selTo_ = Rect();
    indicatorFadeFrom_ = -1;
}

void TabWidget::syncPages() {
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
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
        updateHoverIndex(-1);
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
    if (pageSlide_) pageSlide_->update();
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
        // 只有标签条表面底色参与派生透明度；指示条、文字、图标、关闭按钮保持原样。
        c.fillRect(Rect(0, 0, r.w, barH), c.deriveSurfaceFill(s.barBg));
    }

    FontSpec font;
    font.family = theme().fontFamily;
    font.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;

    // 2) 指示条：先画在文字下面。
    //    选中滑块和 hover 下划线是同一层级，选中滑块永远在上；不铺点击/选中底色，
    //    也不给标签画边框，只靠底部色条区分状态。
    if (validTab(current_)) {
        const Rect ind = selectedIndicatorRect();
        if (!ind.isEmpty()) {
            const int ih = std::max(1, dp(s.indicatorHeight));
            const int indR = std::max(1, visualLogicalRadiusForPx(std::max(1, ih / 2), c.scaleFactor()));
            c.fillRoundRect(ind, indR, s.indicator);
        }
    }
    // hover 下划线：宽度按 hoverProgress_ 从中心展开 / 向中心收缩（PipeUI 同款 OutCubic）
    if (hoverAnimIndex_ >= 0 && hoverAnimIndex_ != current_ && hoverProgress_ > 0.01f &&
        validTab(hoverAnimIndex_) && en && tabs_[static_cast<size_t>(hoverAnimIndex_)].enabled) {
        const Rect tr = tabRect(hoverAnimIndex_);
        const Rect full = indicatorRectFor(tr);
        if (full.w > 0) {
            const float p = std::clamp(hoverProgress_, 0.f, 1.f);
            const int w = std::max(1, static_cast<int>(static_cast<float>(full.w) * p + 0.5f));
            const Rect hr(full.x + (full.w - w) / 2, full.y, std::min(full.w, w), full.h);
            const int hrR = std::max(1, visualLogicalRadiusForPx(std::max(1, full.h / 2), c.scaleFactor()));
            c.fillRoundRect(hr, hrR, s.hoverUnderline);
        }
    }

    // 3) 标签文字 / 图标 / 关闭按钮
    for (int i = 0; i < count(); ++i) {
        const Rect tr = tabRect(i);
        if (tr.isEmpty()) continue;  // 放不下的标签：不画（键盘仍可达）
        const Tab& tab = tabs_[static_cast<size_t>(i)];
        const bool sel = (i == current_);
        const bool tabEn = en && tab.enabled;

        // 选中文字颜色随滑块进度渐变：新选中由普通色→选中色，旧选中反向退回
        float selW = sel ? 1.f : 0.f;
        if (indicatorProgress_ < 0.999f) {
            if (sel) selW = indicatorProgress_;
            else if (i == indicatorFadeFrom_) selW = 1.f - indicatorProgress_;
        }
        Color fg = s.text;
        if (!tabEn) {
            fg = s.textDisabled;
        } else if (selW >= 0.999f) {
            fg = s.textSelected;
        } else if (selW > 0.001f) {
            fg = mixColor(s.text, s.textSelected, selW);
        } else if (hoverAnimIndex_ == i && hoverProgress_ > 0.001f) {
            // hover 文字略微向选中色靠拢，和逐渐展开的灰下划线同步
            const Color hoverCol = mixColor(s.text, s.textSelected, 0.5f);
            fg = mixColor(s.text, hoverCol, std::clamp(hoverProgress_, 0.f, 1.f));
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
            if (lastCloseTab_ == i && close01_ > 0.f) {
                const Color& cb = s.closeBgHover;
                // 关闭按钮 hover 圆底与 focusGlow 的 radius = 3 保持同一逻辑 dp，不能先 dp 再交给画布换算
                c.fillRoundRect(cr, 3, detail::mix01(Color(cb.r, cb.g, cb.b, 0), cb, close01_));
            }
            const int cp = dp(std::max(1, s.closePx));
            if (const PathRef x = iconGeometry(IconId::Close, cp, std::max(1.5f, cp * 0.09f))) {
                const Color g = !tabEn ? s.textDisabled
                                       : (lastCloseTab_ == i && close01_ > 0.f
                                              ? detail::mix01(s.closeGlyph, s.closeGlyphHover, close01_)
                                              : s.closeGlyph);
                c.fillPath(x, Point(static_cast<float>(cr.x), static_cast<float>(cr.y)), g);
            }
        }
    }

    // 3) 标签条与页面之间不画分隔边框，标签只保留底部色条。

    if (s.decor) s.decor.call(c, Rect(0, 0, r.w, barH), st);
}

// ------------------------------------------------------------------ 事件

void TabWidget::resizeEvent(const Size& oldSize) {
    // 标签宽只跟控件宽度有关。切页时页面 sizeHint 变化往往只改变高度，
    // 此时标签矩形并没变，不能打断正在进行的选中指示条滑动动画。
    if (oldSize.w != width()) snapSelectionAnim();
    invalidateTabs();
    if (pageSlide_ && pageSlide_->running()) {
        setChildrenClip(pageRect());
        pageSlide_->update();
    } else {
        syncPages();
    }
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
    if (idx != hovered_ || hot != closeHover_) {
        hovered_ = idx;
        if (hot != closeHover_ || (hot && lastCloseTab_ != idx)) {
            closeHover_ = hot;
            if (hot) {
                lastCloseTab_ = idx;
                detail::fadeIn01(this, close01_, style().close);
            } else {
                detail::animate01(this, close01_, false, style().close);
            }
        }
        setCursor(idx >= 0 && tabs_[static_cast<size_t>(idx)].enabled ? CursorShape::Hand : CursorShape::Arrow);
        updateHoverIndex(idx);
        update();
    }
    e.accept();
    return true;
}

bool TabWidget::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const TabStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;

    Rect target;
    int radius = 0;
    float strength = 0.f;
    int closeIdx = -1;
    if (pressedClose_ >= 0) {
        closeIdx = pressedClose_;
        strength = 0.85f;
    } else if (closeHover_ && hovered_ >= 0) {
        closeIdx = hovered_;
        strength = std::max(close01_ * 0.45f, 0.45f * close01_);
    } else if (close01_ > 0.001f && lastCloseTab_ >= 0) {
        closeIdx = lastCloseTab_;
        strength = close01_ * 0.45f;
    }
    if (closeIdx >= 0) {
        target = closeRect(closeIdx);
        if (target.isEmpty()) return false;
        radius = 3;
    } else {
        int tabIdx = -1;
        if (hoverProgress_ > 0.001f) {
            if (hoverAnimIndex_ >= 0) tabIdx = hoverAnimIndex_;
            else if (hovered_ >= 0) tabIdx = hovered_;
        }
        if (tabIdx < 0) tabIdx = hovered_;
        if (pressedTab_ >= 0) {
            const Rect tr = tabRect(pressedTab_);
            if (tr.isEmpty()) return false;
            // 标签本身不再铺点击底色，只保留下方色条：按下态光晕也取与 hover 相同的色条几何。
            const Rect full = indicatorRectFor(tr);
            if (full.w <= 0) return false;
            target = full;
            radius = std::max(1, visualLogicalRadiusForPx(
                                     std::max(1, std::max(1, dp(s.indicatorHeight)) / 2), scaleFactor()));
            strength = 0.85f;
        } else {
            if (tabIdx < 0) return false;
            // hover 态的颜色条就是底部指示条：光晕取同一宽度（随展开进度同步），
            // 不能再框住整个标签，否则会比可见的 hover 色条大一圈。
            const Rect tr = tabRect(tabIdx);
            if (tr.isEmpty()) return false;
            const Rect full = indicatorRectFor(tr);
            if (full.w <= 0) return false;
            const float p = std::clamp(hoverProgress_, 0.f, 1.f);
            const int w = std::max(1, static_cast<int>(static_cast<float>(full.w) * p + 0.5f));
            target = Rect(full.x + (full.w - w) / 2, full.y, std::min(full.w, w), full.h);
            radius = std::max(1, visualLogicalRadiusForPx(
                                     std::max(1, std::max(1, dp(s.indicatorHeight)) / 2), scaleFactor()));
            strength = hoverProgress_ * 0.45f;
        }
    }
    if (target.isEmpty() || strength <= 0.001f) return false;
    out.rect = target;
    out.radius = radius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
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
    if (hovered_ >= 0 || closeHover_) {
        hovered_ = -1;
        if (closeHover_) detail::animate01(this, close01_, false, style().close);
        closeHover_ = false;
        setCursor(CursorShape::Arrow);
        updateHoverIndex(-1);
    }
    update();
}

void TabWidget::updateHoverIndex(int index) {
    const bool eligible = index >= 0 && validTab(index) && isEnabled() &&
                          tabs_[static_cast<size_t>(index)].enabled;
    const int target = eligible ? index : -1;
    if (target == hoverAnimIndex_) {
        if (target >= 0 && hoverProgress_ < 0.999f) {
            // 又回到正在收缩 / 展开的那枚：从当前进度接着走完，不闪回 0
            if (window() && isVisible() && anim::allowsMotion(this)) {
                anim::stopTransition(this, &hoverProgress_);
                const Motion m = style().hover;
                anim::tween(&hoverProgress_, hoverProgress_, 1.f, m.ms, m.ease)
                    ->attach(this)
                    ->start();
            } else {
                hoverProgress_ = 1.f;
            }
        }
        return;
    }
    if (target < 0) {
        if (hoverAnimIndex_ < 0) return;
        anim::stopTransition(this, &hoverProgress_);
        if (!window() || !isVisible() || !anim::allowsMotion(this)) {
            hoverProgress_ = 0.f;
            hoverAnimIndex_ = -1;
            return;
        }
        const Motion m = style().hover;
        anim::tween(&hoverProgress_, hoverProgress_, 0.f, m.ms, m.ease)
            ->attach(this)
            ->onFinished([this]() {
                if (hovered_ < 0) {
                    hoverAnimIndex_ = -1;
                    hoverProgress_ = 0.f;
                    update();
                }
            })
            ->start();
        return;
    }
    // 进入（或换到）另一枚标签：下划线从中心重新展开（PipeUI updateHoverIndex 口径）
    anim::stopTransition(this, &hoverProgress_);
    hoverAnimIndex_ = target;
    if (!window() || !isVisible() || !anim::allowsMotion(this)) {
        hoverProgress_ = 1.f;
        return;
    }
    hoverProgress_ = 0.f;
    const Motion m = style().hover;
    anim::tween(&hoverProgress_, 0.f, 1.f, m.ms, m.ease)->attach(this)->start();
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