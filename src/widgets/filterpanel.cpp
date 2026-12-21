#include "nakedui/core/language.h"
#include "nakedui/widgets/filterpanel.h"

#include "nakedui/core/color_util.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/lineedit.h"
#include "motion_util.h"

#include <algorithm>
#include <cstdio>
#include <unordered_set>

namespace nui {

namespace {

// 值列表的「仅筛选此项」：悬停到某一行时，行右端浮出这枚小按钮（PipeUI 同款）。
// 文案固定，宽度也就固定，所以文字区永远给它留位 —— 悬停时不会因为按钮出现而重排。

char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool containsFolded(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    const std::size_t last = hay.size() - needle.size();
    for (std::size_t i = 0; i <= last; ++i) {
        bool ok = true;
        for (std::size_t k = 0; k < needle.size(); ++k) {
            if (lowerAscii(hay[i + k]) != lowerAscii(needle[k])) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

}  // namespace

FilterPanel::FilterPanel(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    // 面板里唯一的常驻子控件：搜索框。它不是"每格一个控件"那种用法，
    // 面板一次只活一个，副作用为零。
    search_ = new LineEdit(this);
    bindLanguage(*this, [this] {
        search_->setPlaceholder(title_.empty() ? tr("filter.search") : tr("filter.column", {title_}));
        updateGeometry();
        update();
    });
    search_->setInnerPadding(4);
    searchConn_ = search_->textChanged.connect([this](const std::string& t) {
        if (searchText_ == t) return;
        searchText_ = t;
        offsetY_ = 0;
        rowFade_.clear(this);
        hoverRow_ = -1;
        rebuildShown();
        update();
    });
}

FilterPanel::~FilterPanel() {
    if (search_) {
        if (searchConn_) search_->textChanged.disconnect(searchConn_);
        searchConn_ = 0;
    }
}

// ------------------------------------------------------------------ 打开

void FilterPanel::open(int column, std::string title, std::vector<std::string> values,
                       std::vector<std::string> selected, bool selectNone) {
    column_ = column;
    title_ = std::move(title);
    values_ = std::move(values);
    // 值列表要能一眼扫到目标值，所以按文本升序展示。
    // Model 的索引本身已经是有序的（FilterTableModel 建索引时就排过），
    // 先判一次 is_sorted：百万级清单省掉一次 20M 次比较的排序 —— 这是首开卡顿的一半。
    if (!std::is_sorted(values_.begin(), values_.end()))
        std::sort(values_.begin(), values_.end());
    checked_.assign(values_.size(), 0);
    noneOnOpen_ = selectNone;
    if (!selectNone && selected.empty()) {
        // 空 = 全选（与 PipeUI 一致：没筛等于所有值都留着）
        std::fill(checked_.begin(), checked_.end(), 1);
    } else if (!selectNone) {
        // 用哈希查勾选：百万个值 × 几百个已选项时，逐个 std::find 是 1e8 次比较，
        // 面板会像"没记住筛选状态"一样卡半天才弹出来。
        std::unordered_set<std::string_view> picked;
        picked.reserve(selected.size() * 2 + 1);
        for (const std::string& s : selected) picked.emplace(s);
        for (std::size_t i = 0; i < values_.size(); ++i)
            if (picked.count(values_[i]) != 0) checked_[i] = 1;
    }

    searchText_.clear();
    if (search_) {
        // setText 会触发 textChanged，那条路径只做 rebuildShown，这里再显式来一次也幂等
        search_->setText(std::string());
        search_->setPlaceholder(title_.empty() ? tr("filter.search") : tr("filter.column", {title_}));
    }
    offsetY_ = 0;
    rowFade_.clear(this);
    hoverRow_ = -1;
    hoverOnly_ = false;
    pressedRow_ = -1;
    pressedTool_ = -1;
    pressedFooter_ = -1;
    rebuildShown();
    update();
}

void FilterPanel::setSearchText(std::string text) {
    if (search_) {
        search_->setText(text);              // 走 textChanged → searchText_ / rebuildShown
        if (searchText_ != text) {           // setText 判定"没变"时不会发信号，这里补一次
            searchText_ = text;
            offsetY_ = 0;
            rowFade_.clear(this);
            hoverRow_ = -1;
            rebuildShown();
            update();
        }
        return;
    }
    if (searchText_ == text) return;
    searchText_ = std::move(text);
    offsetY_ = 0;
    rowFade_.clear(this);
    hoverRow_ = -1;
    rebuildShown();
    update();
}

bool FilterPanel::isChecked(int index) const {
    return index >= 0 && index < static_cast<int>(checked_.size()) && checked_[static_cast<std::size_t>(index)];
}

int FilterPanel::checkedCount() const {
    int n = 0;
    for (char c : checked_)
        if (c) ++n;
    return n;
}

void FilterPanel::rebuildShown() {
    shown_.clear();
    shown_.reserve(values_.size());
    for (std::size_t i = 0; i < values_.size(); ++i) {
        if (searchText_.empty() || containsFolded(values_[i], searchText_))
            shown_.push_back(static_cast<int>(i));
    }
}

void FilterPanel::setChecked(int index, bool on) {
    if (index < 0 || index >= static_cast<int>(checked_.size())) return;
    const char v = on ? 1 : 0;
    if (checked_[static_cast<std::size_t>(index)] == v) return;
    checked_[static_cast<std::size_t>(index)] = v;
    update();
}

// ------------------------------------------------------------------ 度量

Size FilterPanel::minimumSizeHint() const { return wantedSize(0, 0); }

Size FilterPanel::wantedSize(int minWidth, int maxHeight) const {
    const float sc = scaleFactor();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = theme().fontNormal;

    // 量文字宽度不能把上万个值逐个量：打开面板会明显卡一下。
    // 采样最多 60 个 + 字节数最长的那一个，宽度上限也收紧（清单项不需要那么宽）。
    int textW = measureTextStandalone(std::string("WWWW"), f, sc).w;
    const int n = static_cast<int>(values_.size());
    if (n > 0) {
        const int step = std::max(1, n / 60);
        int longest = 0;
        int longestIdx = 0;
        for (int i = 0; i < n; ++i) {
            const int len = static_cast<int>(values_[static_cast<std::size_t>(i)].size());
            if (len > longest) {
                longest = len;
                longestIdx = i;
            }
            if (i % step) continue;
            textW = std::max(textW, measureTextStandalone(values_[static_cast<std::size_t>(i)], f, sc).w);
        }
        textW = std::max(textW, measureTextStandalone(values_[static_cast<std::size_t>(longestIdx)], f, sc).w);
    }
    // 上限：一列全是长备注时不能撑满整屏
    textW = std::min(textW, dp(170));

    const int onlyW = measureTextStandalone(tr("filter.only"), f, sc).w + dp(16);
    int w = dp(kPad) * 2 + dp(kBoxSize) + dp(10) + textW + dp(8) + onlyW + dp(kBarGutter);
    w = std::max(w, dp(kMinWidth));
    w = std::min(w, dp(kMaxWidth));
    if (minWidth > w) w = std::max(w, std::min(minWidth, dp(kMaxWidth)));
    if (maxHeight > 0) w = std::max(dp(kMinWidth), w);

    const int rows = std::max(1, std::min(static_cast<int>(values_.size()), kMaxRows));
    int h = dp(kPad) + dp(kSearchH) + dp(6) + dp(kToolsH) + dp(8) + rows * dp(kRowH) + dp(8) + dp(kFooterH) +
            dp(kPad) + shadowExtent();
    if (maxHeight > 0) h = std::min(h, maxHeight);
    return Size(w, h);
}

// 不再画"硬阴影"：软件光栅的错位黑影在面板下沿会变成一条明显的黑带，
// 和表格底色叠在一起很脏。面板本身有 borderStrong，够分清边界。
int FilterPanel::shadowExtent() const { return 0; }

// ------------------------------------------------------------------ 布局

Rect FilterPanel::listRect() const {
    const int pad = dp(kPad);
    const int top = pad + dp(kSearchH) + dp(6) + dp(kToolsH) + dp(8);
    const int bottom = rect().h - shadowExtent() - pad - dp(kFooterH) - dp(8);
    // 右侧整条给滚动条：列表项宽度不再盖住滑块（之前滑块点不到就是因为这个）
    const int w = std::max(0, rect().w - pad * 2 - dp(kBarGutter));
    return Rect(pad, top, w, std::max(0, bottom - top));
}

Rect FilterPanel::scrollBarRect() const {
    const Rect lr = listRect();
    return Rect(rect().w - dp(kPad) - dp(kBarW), lr.y, dp(kBarW), lr.h);
}

Rect FilterPanel::scrollBarThumbRect() const {
    const Rect bar = scrollBarRect();
    const int total = static_cast<int>(shown_.size()) * dp(kRowH);
    if (total <= bar.h || bar.h <= 0) return Rect();
    const int thumbH = std::max(dp(24), bar.h * bar.h / total);
    const int maxOff = std::max(1, total - bar.h);
    const int y = bar.y + (bar.h - thumbH) * offsetY_ / maxOff;
    return Rect(bar.x, y, bar.w, thumbH);
}

void FilterPanel::scrollToBarY(int y) {
    const Rect bar = scrollBarRect();
    const Rect thumb = scrollBarThumbRect();
    const int maxOff = maxListScroll();
    if (thumb.isEmpty() || maxOff <= 0) return;
    const int travel = bar.h - thumb.h;
    if (travel <= 0) return;
    int top = y - dragGrab_;
    top = std::max(bar.y, std::min(bar.y + travel, top));
    // 64 位算：maxOff 上千万（一列上百万个不同值）时，maxOff * travel 会超出 int，
    // 溢出成负数后 offsetY_ 变负，绘制端拿它当行号就是越界访存 —— 之前的闪退。
    const long long off = static_cast<long long>(maxOff) * (top - bar.y) / travel;
    offsetY_ = static_cast<int>(std::clamp<long long>(off, 0, maxOff));
    rowFade_.clear(this);
    hoverRow_ = -1;
    hoverOnly_ = false;
    update();
}

Rect FilterPanel::rowRect(int shownIndex) const {
    const Rect lr = listRect();
    return Rect(lr.x, lr.y + shownIndex * dp(kRowH) - offsetY_, lr.w, dp(kRowH));
}

Rect FilterPanel::onlyButtonRect(const Rect& row, const std::string& text) const {
    const int w = measureTextStandalone(text, FontSpec{theme().fontFamily, theme().fontSmall, false, false},
                                        scaleFactor())
                      .w +
                  dp(12);
    const int h = std::min(dp(18), row.h - dp(4));
    return Rect(row.right() - dp(4) - w, row.y + (row.h - h) / 2, w, h);
}

std::string FilterPanel::toolsLabel(int index) const {
    // 「全选 / 清空」是同一枚按钮：全部勾上时变成「清空」（PipeUI 在这里用的是固定文案）
    switch (index) {
    case 0:
        return checkedCount() == static_cast<int>(checked_.size()) && !checked_.empty() ? tr("filter.none") : tr("filter.all");
    case 1:
        return tr("filter.invert");
    default:
        return tr("filter.clear");
    }
}

Rect FilterPanel::toolsButtonRect(int index) const {
    const int pad = dp(kPad);
    const float sc = scaleFactor();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = theme().fontSmall;
    const int gap = dp(6);
    int x = pad;
    for (int i = 0; i < 3; ++i) {
        const int w = measureTextStandalone(std::string(toolsLabel(i)), f, sc).w + dp(18);
        // 第三枚「清除筛选」靠右对齐：它和前面两枚不是一类操作（前面是改勾选，它是撤筛选）
        if (i == 2) x = rect().w - pad - w;
        if (i == index) return Rect(x, pad + dp(kSearchH) + dp(6), w, dp(kToolsH));
        x += w + gap;
    }
    return Rect();
}

Rect FilterPanel::footerButtonRect(int index) const {
    const int pad = dp(kPad);
    const float sc = scaleFactor();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = theme().fontNormal;
    const int y = rect().h - shadowExtent() - pad - dp(kFooterH);
    const int h = dp(kFooterH);
    const int wOk = measureTextStandalone(tr("common.ok"), f, sc).w + dp(28);
    const int wCancel = measureTextStandalone(tr("common.cancel"), f, sc).w + dp(24);
    // index 0 = 确定（最右），1 = 取消（确定左边）
    if (index == 0) return Rect(rect().w - pad - wOk, y, wOk, h);
    return Rect(rect().w - pad - wOk - dp(8) - wCancel, y, wCancel, h);
}

int FilterPanel::maxListScroll() const {
    const int total = static_cast<int>(shown_.size()) * dp(kRowH);
    return std::max(0, total - listRect().h);
}

void FilterPanel::ensureVisible(int shownIndex) {
    if (shownIndex < 0) return;
    const int viewH = listRect().h;
    if (viewH <= 0) return;
    const int top = shownIndex * dp(kRowH);
    if (top < offsetY_) offsetY_ = top;
    if (top + dp(kRowH) > offsetY_ + viewH) offsetY_ = top + dp(kRowH) - viewH;
    offsetY_ = std::max(0, std::min(maxListScroll(), offsetY_));
}

// ------------------------------------------------------------------ 外观

void FilterPanel::setStyle(const FilterPanelStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void FilterPanel::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    update();
}

void FilterPanel::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = hasStyle_ ? style_ : resolveFilterPanel(theme());
    styleDirty_ = false;
}

const FilterPanelStyle& FilterPanel::style() const {
    ensureStyle();
    return style_;
}

void FilterPanel::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
    layoutSearch();
}

// ------------------------------------------------------------------ 绘制

void FilterPanel::paint(Canvas& c) {
    const Theme& t = theme();
    const FilterPanelStyle& fs = style();
    const Rect r = rect();
    const int radius = std::max(0, fs.radius >= 0 ? fs.radius : t.radius);
    const Rect body(0, 0, r.w, r.h);
    if (fs.shape) {
        VisualState vs;
        vs.enabled = isEnabled();
        fs.shape.call(c, body, vs);
    } else {
        c.fillRoundRect(body, radius, fs.bg);
        c.strokeRoundRect(Rect::fromLTRB(body.left(), body.top(), body.right() - 1, body.bottom() - 1), radius,
                          fs.border, visualStroke(c, fs.borderWidth));
    }

    // ---- 搜索结果为空：给一句说明，别让面板看着像坏了 ----
    const Rect lr = listRect();
    if (shown_.empty()) {
        c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
        c.drawText(lr, values_.empty() ? tr("filter.empty")
                                       : tr("filter.noMatches"),
                   fs.textMuted, AlignHCenter | AlignVCenter);
    }

    // ---- 值列表（虚拟化：只画视口里那几行）----
    if (!shown_.empty() && lr.h > 0) {
        c.save();
        c.clipRect(lr);
        const int rowH = dp(kRowH);
        // 行号一律夹在 [0, size-1]：偏移量算错过一次（int 溢出成负数）就会
        // 直接拿负数当下标读 shown_，那是越界访存 —— 绘制端自己也要兜住。
        offsetY_ = std::max(0, std::min(maxListScroll(), offsetY_));
        const int first = std::max(0, offsetY_ / std::max(1, rowH));
        const int last = std::min(static_cast<int>(shown_.size()) - 1, first + lr.h / std::max(1, rowH) + 1);
        const CheckStyle cs = resolveCheck(t);
        for (int i = first; i <= last; ++i) {
            const int vi = shown_[static_cast<std::size_t>(i)];
            const Rect row = rowRect(i);
            if (row.bottom() < lr.y || row.y > lr.bottom()) continue;
            const bool hov = (i == hoverRow_);
            if (const float fade = rowFade_.level(i + 1); fade > 0) {
                const Color& hb = fs.rowHover;
                const SurfaceGeometry g = makeSurfaceGeometry(
                    row.adjusted(dp(2), 0, dp(2), 0), fs.rowHoverRadius, 0, false, c.scaleFactor());
                c.fillRoundRect(g.fill, g.fillRadius,
                                detail::mix01(Color(hb.r, hb.g, hb.b, 0), hb, fade));
            }

            // 勾选框（复用外观函数，只有盒子，文字自己画以便裁剪）
            const int box = dp(kBoxSize);
            const Rect boxRect(row.x + dp(2), row.y + (row.h - box) / 2, box, box);
            VisualState st;
            st.enabled = true;
            st.hovered = hov;
            st.hover01 = rowFade_.level(i + 1);
            paintCheckVisual(c, boxRect, t, cs, st, isChecked(vi) ? 1.f : 0.f, false, CheckShape::Box,
                             std::string(), Rect(), 0);

            // 文字：右端永远给「仅筛选此项」留位（悬停时按钮出现，不重排）
            const Rect only = onlyButtonRect(row, tr("filter.only"));
            const int textX = boxRect.right() + dp(8);
            const Rect textRect(textX, row.y, std::max(0, only.x - dp(6) - textX), row.h);
            if (textRect.w > 0) {
                c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
                c.drawText(textRect, values_[static_cast<std::size_t>(vi)], fs.text,
                           AlignLeft | AlignVCenter | TextFlag::TextEllipsis | TextFlag::TextClip);
            }

            // 悬停那一行浮出「仅筛选此项」
            if (hov) {
                const bool onBtn = hoverOnly_;
                const SurfaceGeometry g =
                    makeSurfaceGeometry(only, 3, 0, false, c.scaleFactor());
                paintSurfaceFill(c, g, onBtn ? fs.accent : withAlpha(fs.accent, 34));
                c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
                c.drawText(only, tr("filter.only"), onBtn ? fs.accentText : fs.accent,
                           AlignHCenter | AlignVCenter);
            }
        }
        c.restore();

        // 滚动条：整条轨道常驻（细底线），滑块可按、可拖
        const Rect bar = scrollBarRect();
        const Rect thumb = scrollBarThumbRect();
        if (!thumb.isEmpty()) {
            const int barR = std::max(1, visualLogicalRadiusForPx(
                                           std::max(1, std::min(thumb.w, thumb.h) / 2), c.scaleFactor()));
            c.fillRoundRect(bar, barR, fs.barTrack);
            c.fillRoundRect(thumb, barR,
                            draggingBar_ ? fs.barThumbActive : fs.barThumb);
        }
    }

    // ---- 工具行（全选/清空、反选、清除筛选）----
    {
        const ButtonStyle bs = resolveButton(t, ButtonVariant::Secondary);
        for (int i = 0; i < 3; ++i) {
            const Rect br = toolsButtonRect(i);
            if (br.w <= 0) continue;
            VisualState st;
            st.enabled = true;
            st.hovered = (i == pressedTool_ || i == hoverTool_);
            st.pressed = (i == pressedTool_);
            // 第二枚是「清除筛选」：没有筛选时它没有意义，画成禁用态
            if (i == 2) st.enabled = checkedCount() < static_cast<int>(checked_.size()) || !searchText_.empty();
            st.hover01 = st.pressed ? 1.f : buttonFade_.level(i + 1);
            paintButtonVisual(c, br, t, bs, st, std::string(toolsLabel(i)), t.fontSmall);
        }
    }

    // ---- 底部：计数 + 确定 / 取消 ----
    {
        const Rect cancelR = footerButtonRect(1);
        const Rect okR = footerButtonRect(0);
        const Rect countR(dp(kPad), cancelR.y, std::max(0, cancelR.x - dp(kPad) - dp(8)), cancelR.h);
        const auto count = tr("filter.count", {std::to_string(checkedCount()), std::to_string(values_.size())});
        c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
        c.drawText(countR, count, fs.textMuted, AlignLeft | AlignVCenter);

        const ButtonStyle primary = resolveButton(t, ButtonVariant::Primary);
        const ButtonStyle secondary = resolveButton(t, ButtonVariant::Secondary);
        VisualState stOk;
        stOk.enabled = true;
        stOk.pressed = (pressedFooter_ == 0);
        stOk.hovered = (pressedFooter_ == 0 || hoverFooter_ == 0);
        stOk.hover01 = stOk.pressed ? 1.f : buttonFade_.level(4);
        paintButtonVisual(c, okR, t, primary, stOk, tr("common.ok"), t.fontNormal);
        VisualState stCancel;
        stCancel.enabled = true;
        stCancel.pressed = (pressedFooter_ == 1);
        stCancel.hovered = (pressedFooter_ == 1 || hoverFooter_ == 1);
        stCancel.hover01 = stCancel.pressed ? 1.f : buttonFade_.level(5);
        paintButtonVisual(c, cancelR, t, secondary, stCancel, tr("common.cancel"), t.fontNormal);
    }

    // 内容画完追加一次（阴影、角标、渐变）：默认不设，等于没有
    if (fs.decor) {
        VisualState vs;
        vs.enabled = isEnabled();
        fs.decor.call(c, body, vs);
    }
}

bool FilterPanel::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const FilterPanelStyle& fs = style();
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    Rect target;
    int radius = 3;
    float strength = 0.f;
    if (pressedFooter_ >= 0 || hoverFooter_ >= 0) {
        const int bi = pressedFooter_ >= 0 ? pressedFooter_ : hoverFooter_;
        target = footerButtonRect(bi);
        radius = std::max(0, resolveButton(theme(), bi == 0 ? ButtonVariant::Primary
                                                             : ButtonVariant::Secondary).radius);
        strength = pressedFooter_ >= 0 ? 0.85f : 0.45f;
    } else if (pressedTool_ >= 0 || hoverTool_ >= 0) {
        const int bi = pressedTool_ >= 0 ? pressedTool_ : hoverTool_;
        target = toolsButtonRect(bi);
        radius = std::max(0, resolveButton(theme(), ButtonVariant::Secondary).radius);
        strength = pressedTool_ >= 0 ? 0.85f : 0.45f;
    } else if (hoverRow_ >= 0 && hoverRow_ < static_cast<int>(shown_.size())) {
        const Rect row = rowRect(hoverRow_);
        if (hoverOnly_ || pressedOnly_) {
            target = onlyButtonRect(row, tr("filter.only"));
            radius = 3;
            strength = pressedOnly_ ? 0.85f : 0.45f;
        } else if (rowFade_.level(hoverRow_ + 1) > 0.001f) {
            // 与 paint 的 makeSurfaceGeometry(row.adjusted(dp(2), 0, dp(2), 0), ...) 完全同矩形。
            target = row.adjusted(dp(2), 0, dp(2), 0);
            radius = std::max(1, fs.rowHoverRadius);
            strength = rowFade_.level(hoverRow_ + 1) * 0.45f;
        }
    }
    if (target.isEmpty() || strength <= 0.001f) return false;
    if (target.intersected(rect()).isEmpty()) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(target, radius, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void FilterPanel::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutSearch();
}

void FilterPanel::layoutSearch() {
    if (!search_) return;
    const int pad = dp(kPad);
    search_->setGeometry(Rect(pad, pad, std::max(0, rect().w - pad * 2), dp(kSearchH)));
    offsetY_ = std::max(0, std::min(maxListScroll(), offsetY_));
}

void FilterPanel::focusInEvent() {
    // 打开面板就把焦点交给搜索框：否则要用户先点一下输入框才能输入
    if (search_) search_->setFocus();
}

// ------------------------------------------------------------------ 命中

int FilterPanel::rowAt(const Point& p) const {
    bool dummy = false;
    return rowOfPoint(p, &dummy);
}

int FilterPanel::rowOfPoint(const Point& p, bool* onOnlyButton) const {
    if (onOnlyButton) *onOnlyButton = false;
    const Rect lr = listRect();
    if (!lr.contains(p)) return -1;   // 空矩形时 contains 恒 false，正好
    const int i = (p.y - lr.y + offsetY_) / std::max(1, dp(kRowH));
    if (i < 0 || i >= static_cast<int>(shown_.size())) return -1;
    if (onOnlyButton) *onOnlyButton = onlyButtonRect(rowRect(i), tr("filter.only")).contains(p);
    return i;
}

// ------------------------------------------------------------------ 事件

bool FilterPanel::mouseMoveEvent(MouseEvent& e) {
    if (draggingBar_) {
        scrollToBarY(e.pos().y);
        e.accept();
        return true;
    }
    if (scrollBarThumbRect().contains(e.pos()) && hoverRow_ >= 0) {
        rowFade_.clear(this);
        hoverRow_ = -1;
        hoverOnly_ = false;
        update();
    }
    // 工具行 / 底部按钮的悬停：和按下态分开记（原来只在按下时才有反应，鼠标划过去是死的）
    int ht = -1;
    for (int i = 0; i < 3; ++i) {
        if (toolsButtonRect(i).contains(e.pos())) {
            ht = i;
            break;
        }
    }
    int hf = -1;
    if (footerButtonRect(0).contains(e.pos())) hf = 0;
    else if (footerButtonRect(1).contains(e.pos())) hf = 1;
    if (ht != hoverTool_ || hf != hoverFooter_) {
        buttonFade_.move(this, hf >= 0 ? hf + 4 : ht + 1, style().hover);
        hoverTool_ = ht;
        hoverFooter_ = hf;
        update();
    }
    bool onOnly = false;
    const int row = rowOfPoint(e.pos(), &onOnly);
    if (row != hoverRow_ || onOnly != hoverOnly_) {
        rowFade_.move(this, row + 1, style().hover);
        hoverRow_ = row;
        hoverOnly_ = onOnly;
        update();
    }
    const bool onBar = !scrollBarThumbRect().isEmpty() && scrollBarRect().contains(e.pos());
    const bool onButton = ht >= 0 || hf >= 0 || onOnly;
    setCursor(onBar || onButton || draggingBar_ ? CursorShape::Hand
                                                : (row >= 0 ? CursorShape::Hand : CursorShape::Arrow));
    e.accept();
    return true;
}

void FilterPanel::leaveEvent() {
    if (hoverRow_ < 0 && !hoverOnly_ && hoverTool_ < 0 && hoverFooter_ < 0) return;
    rowFade_.move(this, 0, style().hover);
    buttonFade_.move(this, 0, style().hover);
    hoverRow_ = -1;
    hoverOnly_ = false;
    hoverTool_ = -1;
    hoverFooter_ = -1;
    update();
}

bool FilterPanel::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point p = e.pos();
    pressedRow_ = -1;
    pressedTool_ = -1;
    pressedFooter_ = -1;

    // 先拦滚动条：它在列表右侧那一条，不能落到行上
    const Rect thumb = scrollBarThumbRect();
    if (!thumb.isEmpty() && thumb.contains(p)) {
        draggingBar_ = true;
        dragGrab_ = p.y - thumb.y;
        update();
        e.accept();
        return true;
    }
    if (!thumb.isEmpty() && scrollBarRect().contains(p)) {
        draggingBar_ = true;
        dragGrab_ = thumb.h / 2;
        scrollToBarY(p.y);
        e.accept();
        return true;
    }

    for (int i = 0; i < 3; ++i) {
        if (toolsButtonRect(i).contains(p)) {
            pressedTool_ = i;
            update();
            e.accept();
            return true;
        }
    }
    if (footerButtonRect(0).contains(p)) {
        pressedFooter_ = 0;
        update();
        e.accept();
        return true;
    }
    if (footerButtonRect(1).contains(p)) {
        pressedFooter_ = 1;
        update();
        e.accept();
        return true;
    }
    bool onOnly = false;
    const int row = rowOfPoint(p, &onOnly);
    if (row >= 0) {
        pressedRow_ = shown_[static_cast<std::size_t>(row)];
        pressedOnly_ = onOnly;
        update();
        e.accept();
        return true;
    }
    return false;
}

bool FilterPanel::mouseReleaseEvent(MouseEvent& e) {
    const Point p = e.pos();
    if (draggingBar_) {
        draggingBar_ = false;
        update();
        e.accept();
        return true;
    }
    if (pressedTool_ >= 0) {
        const int tool = pressedTool_;
        pressedTool_ = -1;
        if (!toolsButtonRect(tool).contains(p)) return true;

        if (tool == 0) {
            // 全选 / 清空：先看"搜索过滤后的可见行"，只对看得见的那批生效（PipeUI 同款）
            const bool allOn = [&] {
                if (shown_.empty()) return false;
                for (int vi : shown_)
                    if (!checked_[static_cast<std::size_t>(vi)]) return false;
                return true;
            }();
            for (int vi : shown_) setChecked(vi, !allOn);
        } else if (tool == 1) {
            for (int vi : shown_) setChecked(vi, !isChecked(vi));
        } else {
            // 清除筛选 = 全选（等价于没有筛选），并清掉搜索词。
            // 这枚按钮是"撤掉这一列的条件"，点下去立即写回并收面板，不再等「确定」。
            std::fill(checked_.begin(), checked_.end(), 1);
            searchText_.clear();
            if (search_) search_->setText(std::string());
            rebuildShown();
            noneOnOpen_ = false;
            closeSelf(false);
            return true;
        }
        update();
        e.accept();
        return true;
    }

    if (pressedFooter_ >= 0) {
        const int which = pressedFooter_;
        pressedFooter_ = -1;
        if (!footerButtonRect(which).contains(p)) return true;
        // 只有「确定」才把勾选写回筛选；「取消」直接丢掉本次勾选
        closeSelf(which != 0);
        e.accept();
        return true;
    }

    if (pressedRow_ >= 0) {
        const int vi = pressedRow_;
        const bool onOnly = pressedOnly_;
        pressedRow_ = -1;
        pressedOnly_ = false;
        bool hitOnly = false;
        const int row = rowOfPoint(p, &hitOnly);
        // 按下与松开必须在同一行、同一目标上（按钮和勾选框是两个不同的目标）
        if (row >= 0 && shown_[static_cast<std::size_t>(row)] == vi && hitOnly == onOnly) {
            if (onOnly) {
                // 「仅筛选此项」当场生效：只留这一个值，写回筛选后直接收面板
                std::fill(checked_.begin(), checked_.end(), 0);
                checked_[static_cast<std::size_t>(vi)] = 1;
                closeSelf(false);
                return true;
            }
            setChecked(vi, !isChecked(vi));
        }
        update();
        e.accept();
        return true;
    }

    // 点在面板空白处：吃掉，别让它穿透到下面的表格
    e.accept();
    return true;
}

bool FilterPanel::wheelEvent(MouseEvent& e) {
    const int maxOff = maxListScroll();
    if (maxOff <= 0) return false;
    const int lines = e.wheelDelta() / 120 * 3;
    offsetY_ = std::max(0, std::min(maxOff, offsetY_ - lines * dp(kRowH)));
    // 滚过的新一行不该继续显示旧行的悬停按钮
    rowFade_.clear(this);
    hoverRow_ = -1;
    hoverOnly_ = false;
    update();
    e.accept();
    return true;
}

bool FilterPanel::keyPressEvent(KeyEvent& e) {
    const int n = static_cast<int>(shown_.size());
    switch (e.key()) {
    case Key_Escape:
        closeSelf(true);   // 丢弃本次勾选
        e.accept();
        return true;
    case Key_Return:
        closeSelf(false);  // 应用
        e.accept();
        return true;
    case Key_Down:
    case Key_Up: {
        if (n == 0) return false;
        const int step = e.key() == Key_Down ? 1 : -1;
        hoverRow_ = std::max(0, std::min(n - 1, (hoverRow_ < 0 ? 0 : hoverRow_ + step)));
        ensureVisible(hoverRow_);
        update();
        e.accept();
        return true;
    }
    case Key_Space: {
        if (hoverRow_ < 0 || hoverRow_ >= n) return false;
        const int vi = shown_[static_cast<std::size_t>(hoverRow_)];
        setChecked(vi, !isChecked(vi));   // 只改本地勾选，确定才生效
        e.accept();
        return true;
    }
    default:
        return false;
    }
}

void FilterPanel::overlayClosing() {
    if (onClosed) onClosed();
}

// ------------------------------------------------------------------ 生效 / 关闭

void FilterPanel::applyNow() {
    const auto apply = onApply;
    const auto applyNone = onApplyNone;
    if (!apply && !applyNone) return;
    // 搜索框里有词时，写回的候选范围就是"搜索命中的这些行"：
    // 用户打了关键字再点确定，本意是"只留匹配的"，不该把没显示的几百万个值也全选进去。
    const bool searching = !searchText_.empty();
    const int total = searching ? static_cast<int>(shown_.size()) : static_cast<int>(checked_.size());
    int picked = 0;
    if (searching) {
        for (int vi : shown_)
            if (checked_[static_cast<std::size_t>(vi)]) ++picked;
    } else {
        for (char c : checked_)
            if (c) ++picked;
    }
    if (picked == 0 && (searching || total > 0 || noneOnOpen_)) {
        // 一个都不勾 = 这列 0 行。不能走"空 values"那条路，那条是「清除筛选」
        if (applyNone) {
            applyNone(column_);
            return;
        }
        if (apply) apply(column_, {});
        return;
    }
    if (!apply) return;
    std::vector<std::string> vals;
    if (searching) {
        vals.reserve(static_cast<std::size_t>(picked));
        for (int vi : shown_)
            if (checked_[static_cast<std::size_t>(vi)]) vals.push_back(values_[static_cast<std::size_t>(vi)]);
        // 搜索词命中全部值 → 等价于没筛，别把整列值都塞进筛选表
        if (vals.size() == values_.size()) vals.clear();
    } else if (picked < total) {
        // 全选不写进筛选：filter_.empty() 是"没筛"的快速路径，
        // 把全部值塞进去会让 104 万行白扫一遍还多存一张索引表
        vals.reserve(checked_.size());
        for (std::size_t i = 0; i < values_.size(); ++i)
            if (checked_[i]) vals.push_back(values_[i]);
    }
    apply(column_, std::move(vals));
}

void FilterPanel::closeSelf(bool cancelled) {
    // 写入时的 changed 可能同步换源并关闭面板，之后不再解引用 this。
    const auto dismiss = onDismiss;
    const Guard life = guard();
    if (!cancelled) applyNow();
    if (life.alive() && dismiss) dismiss();
}

}  // namespace nui
