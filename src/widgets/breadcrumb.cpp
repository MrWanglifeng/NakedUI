#include "nakedui/widgets/breadcrumb.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/widgets/menu.h"
#include "motion_util.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace nui {

namespace {

std::string normalizePath(const std::string& in) {
    std::string out = in;
    for (char& c : out) {
        if (c == '\\') c = '/';
    }
    return out;
}

std::vector<std::string> splitPath(const std::string& p) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : p) {
        if (c == '/') {
            if (!cur.empty()) parts.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

} // namespace

BreadcrumbBar::BreadcrumbBar(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    rebuild();
}

void BreadcrumbBar::setPath(const std::string& path) {
    if (path == path_) return;
    path_ = path;
    rebuild();
    updateGeometry();
    update();
}

void BreadcrumbBar::setRootEntryVisible(bool visible) {
    if (visible == rootVisible_) return;
    rootVisible_ = visible;
    rebuild();
    updateGeometry();
    update();
}

void BreadcrumbBar::setRootEntryText(std::string text) {
    if (text == rootText_) return;
    rootText_ = std::move(text);
    rebuild();
    updateGeometry();
    update();
}

void BreadcrumbBar::setFontSize(int pointSize) {
    if (pointSize == fontSize_) return;
    fontSize_ = std::max(0, pointSize);
    relayout();
    updateGeometry();
    update();
}

void BreadcrumbBar::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = resolveBreadcrumb(theme());
    styleDirty_ = false;
}

const BreadcrumbStyle& BreadcrumbBar::style() const {
    ensureStyle();
    return style_;
}

void BreadcrumbBar::setStyle(const BreadcrumbStyle& s) {
    style_ = s;
    styleDirty_ = false;
    hasStyle_ = true;
    rebuild();
    updateGeometry();
    update();
}

void BreadcrumbBar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    rebuild();
    updateGeometry();
    update();
}

void BreadcrumbBar::notifyStyleChanged() {
    if (!hasStyle_) styleDirty_ = true;
    rebuild();
    updateGeometry();
    update();
}

int BreadcrumbBar::fontPt() const { return fontSize_ > 0 ? fontSize_ : style().fontSize; }

void BreadcrumbBar::rebuild() {
    crumbs_.clear();
    if (rootVisible_) crumbs_.push_back(Crumb{rootText_, std::string(), true});

    const std::string p = normalizePath(path_);
    if (!p.empty()) {
        const std::vector<std::string> parts = splitPath(p);
        const bool leadingSlash = p.front() == '/';
        std::string acc;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i == 0) {
                acc = p.starts_with("//") ? "//" + parts[i] : leadingSlash ? "/" + parts[i] : parts[i];
            } else {
                acc += "/" + parts[i];
            }
            crumbs_.push_back(Crumb{parts[i], acc, false});
        }
    }
    firstVisible_ = 0;
    hovered_ = -1;
    pressed_ = -1;
    relayout();
}

int BreadcrumbBar::naturalWidth(int index) const {
    if (index < 0 || index >= static_cast<int>(crumbs_.size())) return 0;
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontPt();
    const int tw = measureTextStandalone(crumbs_[static_cast<size_t>(index)].text, f, scaleFactor()).w;
    return tw + dp(style().padX) * 2;
}

int BreadcrumbBar::crumbsWidthFrom(int first) const {
    const int n = static_cast<int>(crumbs_.size());
    const int sepAdvance = dp(style().gap) * 2 + dp(style().iconSize);
    int w = 0;
    for (int i = first; i < n; ++i) {
        w += naturalWidth(i);
        if (i + 1 < n) w += sepAdvance;
    }
    return w;
}

void BreadcrumbBar::relayout() {
    rects_.assign(crumbs_.size(), Rect());
    overflowRect_ = Rect();
    const int n = static_cast<int>(crumbs_.size());
    if (n == 0 || width() <= 0 || height() <= 0) {
        firstVisible_ = 0;
        return;
    }

    const int pad = dp(2);
    const int avail = std::max(0, width() - pad * 2);
    const int sepAdvance = dp(style().gap) * 2 + dp(style().iconSize);
    const int ovW = dp(style().overflowWidth);
    const int h = height();

    // 全部放得下就不折
    if (crumbsWidthFrom(0) <= avail) {
        firstVisible_ = 0;
    } else {
        // 从左边折：找最小的 f，使「…」+ 箭头 + f..末尾 放得下
        int f = n;
        for (int i = 1; i < n; ++i) {
            if (ovW + sepAdvance + crumbsWidthFrom(i) <= avail) {
                f = i;
                break;
            }
        }
        if (f >= n) f = std::max(1, n - 1);   // 至少留最后一段
        firstVisible_ = f;
    }

    int x = pad;
    if (firstVisible_ > 0) {
        overflowRect_ = Rect(x, 0, std::min(ovW, avail), h);
        x += ovW + sepAdvance;
    }
    for (int i = firstVisible_; i < n; ++i) {
        const int w = std::min(naturalWidth(i), std::max(0, width() - pad - x));
        rects_[static_cast<size_t>(i)] = Rect(x, 0, w, h);
        x += w;
        if (i + 1 < n) x += sepAdvance;
    }
}

void BreadcrumbBar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    relayout();
}

Rect BreadcrumbBar::crumbRect(int index) const {
    if (index < 0 || index >= static_cast<int>(rects_.size())) return Rect();
    return rects_[static_cast<size_t>(index)];
}

std::string BreadcrumbBar::crumbText(int index) const {
    if (index < 0 || index >= static_cast<int>(crumbs_.size())) return std::string();
    return crumbs_[static_cast<size_t>(index)].text;
}

std::string BreadcrumbBar::crumbPath(int index) const {
    if (index < 0 || index >= static_cast<int>(crumbs_.size())) return std::string();
    return crumbs_[static_cast<size_t>(index)].path;
}

bool BreadcrumbBar::isRootCrumb(int index) const {
    if (index < 0 || index >= static_cast<int>(crumbs_.size())) return false;
    return crumbs_[static_cast<size_t>(index)].root;
}

int BreadcrumbBar::crumbAt(const Point& local) const {
    for (int i = 0; i < static_cast<int>(rects_.size()); ++i) {
        const Rect& r = rects_[static_cast<size_t>(i)];
        if (!r.isEmpty() && r.contains(local)) return i;
    }
    return -1;
}

Size BreadcrumbBar::sizeHint() const {
    const int w = std::max(crumbsWidthFrom(0) + dp(4), dp(120));
    return Size(w, std::max(dp(style().height), dp(18)));
}

Size BreadcrumbBar::minimumSizeHint() const {
    return Size(dp(80), std::max(dp(style().height), dp(18)));
}

void BreadcrumbBar::activate(int index) {
    if (index < 0 || index >= static_cast<int>(crumbs_.size())) return;
    pathActivated.emit(crumbs_[static_cast<size_t>(index)].path);
}

void BreadcrumbBar::showOverflowMenu() {
    if (firstVisible_ <= 0) return;
    std::vector<MenuItem> items;
    items.reserve(static_cast<size_t>(firstVisible_));
    for (int i = 0; i < firstVisible_; ++i) {
        MenuItem it;
        it.label = crumbs_[static_cast<size_t>(i)].text;
        it.id = i;
        items.push_back(std::move(it));
    }
    const Rect wr = windowRect();
    const Rect anchor(wr.x + overflowRect_.x, wr.y + overflowRect_.y,
                      std::max(1, overflowRect_.w), std::max(1, overflowRect_.h));
    Menu* menu = Menu::popupAt(this, anchor, std::move(items), Placement::Below);
    if (!menu) return;
    menu->triggered.connect([this](int chosen) { activate(chosen); });
}

void BreadcrumbBar::paint(Canvas& c) {
    ensureStyle();
    if (crumbs_.empty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.focused = hasFocus();

    const int lastVisible = static_cast<int>(crumbs_.size()) - 1;

    // 悬停 / 按下底
    for (int i = firstVisible_; i <= lastVisible; ++i) {
        const Rect r = crumbRect(i);
        if (r.isEmpty() || !isEnabled()) continue;
        const SurfaceGeometry g = makeSurfaceGeometry(r, style().radius, 0, false, c.scaleFactor());
        if (pressed_ == i) {
            c.fillRoundRect(g.fill, g.fillRadius, style().bgPressed);
        } else if (lastHovered_ == i && hover01_ > 0) {
            c.fillRoundRect(g.fill, g.fillRadius,
                            detail::mix01(Color(style().bgHover.r, style().bgHover.g, style().bgHover.b, 0),
                                          style().bgHover, hover01_));
        }
    }
    if (!overflowRect_.isEmpty() && isEnabled()) {
        const SurfaceGeometry g = makeSurfaceGeometry(overflowRect_, style().radius, 0, false, c.scaleFactor());
        if (pressed_ == -2) {
            c.fillRoundRect(g.fill, g.fillRadius, style().bgPressed);
        } else if (lastHovered_ == -2 && hover01_ > 0) {
            c.fillRoundRect(g.fill, g.fillRadius,
                            detail::mix01(Color(style().bgHover.r, style().bgHover.g, style().bgHover.b, 0),
                                          style().bgHover, hover01_));
        }
    }

    // 段间箭头：画在相邻两个可见块的中间
    const int icon = dp(style().iconSize);
    const Color sepColor = isEnabled() ? style().separator : style().textDisabled;
    auto drawSep = [&](int xLeft, int xRight) {
        const int cx = (xLeft + xRight) / 2;
        const PathRef g = iconGeometry(IconId::ChevronRight, icon, 1.6f);
        if (!g) return;
        c.fillPath(g, Point(cx - icon / 2, (height() - icon) / 2), sepColor);
    };
    int prevRight = -1;
    if (!overflowRect_.isEmpty()) prevRight = overflowRect_.right();
    for (int i = firstVisible_; i <= lastVisible; ++i) {
        const Rect r = crumbRect(i);
        if (r.isEmpty()) continue;
        if (prevRight >= 0) drawSep(prevRight, r.x);
        prevRight = r.right();
    }

    // 文字
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontPt();
    c.setFont(f);
    for (int i = firstVisible_; i <= lastVisible; ++i) {
        const Rect r = crumbRect(i);
        if (r.isEmpty()) continue;
        Color color = (i == lastVisible) ? style().textCurrent : style().text;
        if (!isEnabled()) {
            color = style().textDisabled;
        } else if (lastHovered_ == i && hover01_ > 0) {
            color = detail::mix01(color, style().textHover, hover01_);
        }
        const int padX = dp(style().padX);
        const Rect tr(r.x + padX, r.y, std::max(0, r.w - padX * 2), r.h);
        c.drawText(tr, crumbs_[static_cast<size_t>(i)].text, color,
                   AlignLeft | AlignVCenter | TextEllipsis);
    }

    // 「…」：三个点（没有现成省略号图标，三个小圆点最稳）
    if (!overflowRect_.isEmpty()) {
        const Color dot = isEnabled() ? style().text : style().textDisabled;
        const int d = std::max(2, dp(2));
        const int gap = std::max(1, dp(2));
        const int total = d * 3 + gap * 2;
        int x = overflowRect_.x + (overflowRect_.w - total) / 2;
        const int y = (height() - d) / 2;
        for (int i = 0; i < 3; ++i) {
            c.fillRoundRect(Rect(x, y, d, d), d / 2, dot);
            x += d + gap;
        }
    }

    // 键盘焦点（宿主若给焦点，就套一圈；默认不接受焦点）
    if (hasFocus() && focusVisible()) {
        const int ring = std::max(1, dp(1));
        const Rect r = rect();
        // 圆角传逻辑 dp，Canvas 内部统一换算一次 DPI
        c.strokeRoundRect(Rect(r.x, r.y, std::max(0, r.w - ring), std::max(0, r.h - ring)),
                          style().radius, style().focusRing, ring);
    }
}

bool BreadcrumbBar::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    const int idx = crumbAt(e.pos());
    if (idx >= 0) {
        pressed_ = idx;
    } else if (!overflowRect_.isEmpty() && overflowRect_.contains(e.pos())) {
        pressed_ = -2;
    } else {
        pressed_ = -3;   // 空白：松开时请求切成可编辑
    }
    update();
    e.accept();
    return true;
}

bool BreadcrumbBar::mouseReleaseEvent(MouseEvent& e) {
    if (pressed_ < 0 && pressed_ != -2 && pressed_ != -3) return false;
    const int was = pressed_;
    pressed_ = -1;

    const int idx = crumbAt(e.pos());
    const bool onOverflow = !overflowRect_.isEmpty() && overflowRect_.contains(e.pos());

    if (was >= 0) {
        update();
        if (idx == was) {
            activate(was);
            e.accept();
            return true;
        }
        return false;
    }
    if (was == -2) {
        update();
        if (onOverflow) {
            showOverflowMenu();
            e.accept();
            return true;
        }
        return false;
    }
    if (was == -3) {
        update();
        if (idx < 0 && !onOverflow) {
            editRequested.emit();
            e.accept();
            return true;
        }
    }
    return false;
}

bool BreadcrumbBar::mouseDoubleClickEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    editRequested.emit();
    e.accept();
    return true;
}

bool BreadcrumbBar::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const int idx = crumbAt(e.pos());
    const int h = (!overflowRect_.isEmpty() && overflowRect_.contains(e.pos())) ? -2 : idx;
    if (h != hovered_) {
        hovered_ = h;
        if (h >= 0 || h == -2) {
            lastHovered_ = h;
            detail::fadeIn01(this, hover01_, style().hover);
        } else {
            detail::animate01(this, hover01_, false, style().hover);
        }
        setCursor(h >= 0 || h == -2 ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    return false;
}

bool BreadcrumbBar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f,
                                    (pressed_ >= 0 || pressed_ == -2) ? 0.85f : 0.f);
    if (strength <= 0.001f) return false;
    const Color glow = style().focusRing.a > 0 ? style().focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    int idx = -1;
    if (pressed_ >= 0 || pressed_ == -2) idx = pressed_;
    else if (hovered_ >= 0 || hovered_ == -2) idx = hovered_;
    else if (hover01_ > 0.001f) idx = lastHovered_;
    Rect target;
    if (idx == -2) target = overflowRect_;
    else if (idx >= 0) target = crumbRect(idx);
    if (target.isEmpty()) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(target, style().radius, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void BreadcrumbBar::leaveEvent() {
    if (hovered_ == -1 && pressed_ == -1) return;
    hovered_ = -1;
    detail::animate01(this, hover01_, false, style().hover);
    pressed_ = -1;
    setCursor(CursorShape::Arrow);
    update();
}

} // namespace nui
