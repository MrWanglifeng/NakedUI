#include "nakedui/widgets/combobox.h"
#include "nakedui/core/visual.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/popup_window.h"
#include "motion_util.h"
#include "nakedui/anim/hover.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <utility>

namespace nui {

namespace {

// 忽略大小写的子串匹配。只对 ASCII 折叠大小写 —— UTF-8 多字节的字节值都 >= 0x80，
// 不会被 tolower 碰到，中文就是逐字节精确匹配，正好是想要的口径。
bool containsFold(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const auto fold = [](char c) {
        const unsigned char u = static_cast<unsigned char>(c);
        return u < 0x80 ? static_cast<char>(std::tolower(u)) : c;
    };
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        std::size_t k = 0;
        for (; k < needle.size(); ++k) {
            if (fold(haystack[i + k]) != fold(needle[k])) break;
        }
        if (k == needle.size()) return true;
    }
    return false;
}

bool equalsFold(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    return containsFold(a, b);
}

}  // namespace

// ---------------------------------------------------------------- 下拉列表（浮层）
//
// 刻意不复用 Menu：菜单是"命令列表"，选中即执行、有图标/分隔线/子菜单；
// 下拉框是"值列表"，要显示当前值、要能滚动、选中后按钮上的文字要跟着变。
// 两者共用的只有浮层机制本身（addOverlay + placeOverlay），那部分本来就复用了。
class ComboPopup : public Widget {
public:
    ComboPopup(std::vector<std::string> items, int current, const ComboStyle& style, int rowHeight, int fontPt,
               int maxRows)
        : items_(std::move(items)),
          current_(current),
          style_(style),
          rowH_(rowHeight),
          fontPt_(fontPt),
          maxRows_(maxRows) {
        setCursor(CursorShape::Hand);
        hovered_ = current >= 0 ? current : 0;
        rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
        ensureVisible(hovered_);
    }

    // 宽度至少跟按钮一样宽（下拉列表比按钮窄会显得没对齐），高度按可见行算
    Size wantedSize(int minWidth) const {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = fontPt_;
        int w = 0;
        for (const std::string& it : items_) {
            const Size m = measureTextStandalone(it, f, scaleFactor());
            w = std::max(w, m.w);
        }
        const int rows = visibleRows();
        return Size(std::max(minWidth, w + dp(style_.padX * 2)), dp(style_.popupPadY * 2) + rows * rowH_);
    }

    Size sizeHint() const override { return wantedSize(0); }
    Size minimumSizeHint() const override { return sizeHint(); }
    bool acceptsFocus() const override { return true; }
    bool usesBackdropBlur() const override { return true; }
    int overlayCornerRadius() const override { return std::max(0, style_.radius); }

    bool focusGlow(FocusGlowSpec& out) const override {
        if (!isVisible() || !isEnabled()) return false;
        if (hovered_ < 0 || hovered_ >= static_cast<int>(items_.size())) return false;
        const float strength = std::max(rowFade_.level(hovered_ + 1) * 0.45f, pressed_ ? 0.85f : 0.f);
        if (strength <= 0.001f) return false;
        const Color glow = style_.focusRing.a > 0 ? style_.focusRing : theme().focusRing;
        if (glow.a <= 0) return false;
        const Rect r = rect();
        const int padY = dp(style_.popupPadY);
        const Rect row(r.x, r.y + padY + hovered_ * rowH_ - offsetY_, r.w, rowH_);
        const Rect target = row.adjusted(dp(2), dp(1), dp(2), dp(1));
        if (target.isEmpty()) return false;
        out.rect = target;
        out.radius = 3;
        out.color = glow;
        out.strength = std::min(strength, 0.95f);
        return true;
    }

    void paint(Canvas& c) override {
        const Rect r = rect();
        // Canvas 圆角参数是逻辑 dp；Window 的 overlayCornerRadius 仍按设备像素单独返回。
        const int radius = std::max(0, style_.radius);
        // 只有下拉列表卡片表面底色参与派生透明度；行高亮、滚动指示、文字、勾号、边框保持原样。
        c.fillRoundRect(r, radius, c.deriveSurfaceFill(style_.popupBg));
        c.save();
        c.clipRoundRect(r, radius);

        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = fontPt_;
        c.setFont(f);

        const int padY = dp(style_.popupPadY);
        const int viewH = r.h - padY * 2;
        const int first = offsetY_ / std::max(1, rowH_);
        const int rows = visibleRows() + 1;
        for (int i = first; i < std::min(static_cast<int>(items_.size()), first + rows); ++i) {
            const Rect row(r.x, r.y + padY + i * rowH_ - offsetY_, r.w, rowH_);
            if (row.bottom() < r.y || row.y > r.bottom()) continue;
            // adjusted() 的右/下是“从右/下边往里收”的正数，左右各收 2、上下各收 1 都写正数。
            if (const float fade = rowFade_.level(i + 1); fade > 0) {
                const Color& hb = style_.itemHover;
                const SurfaceGeometry g = makeSurfaceGeometry(
                    row.adjusted(dp(2), dp(1), dp(2), dp(1)), 3, 0, false, c.scaleFactor());
                paintSurfaceFill(c, g,
                                 detail::mix01(Color(hb.r, hb.g, hb.b, 0), hb, fade));
            }
            const bool cur = (i == current_);
            const Color fg = cur ? style_.itemTextCurrent : style_.itemText;
            c.drawText(Rect(row.x + dp(style_.padX), row.y, row.w - dp(style_.padX * 2), row.h), items_[size_t(i)],
                       fg, AlignLeft | AlignVCenter);
            if (cur) {
                // 当前项右侧打勾：颜色之外再给一个形状线索（色弱用户也能分辨）
                const PathRef g = iconGeometry(IconId::Check, dp(11), 2.f);
                if (g) c.fillPath(g, Point(row.right() - dp(style_.padX) - dp(11), row.y + (row.h - dp(11)) / 2), fg);
            }
        }

        // 滚动指示：只画两条细线，不做完整滚动条（列表通常只露出几行）
        const int total = static_cast<int>(items_.size()) * rowH_;
        if (total > viewH && viewH > 0) {
            const int barH = std::max(dp(16), viewH * viewH / total);
            const int travel = viewH - barH;
            const int maxOff = std::max(1, total - viewH);
            const int y = r.y + padY + travel * offsetY_ / maxOff;
            c.fillRoundRect(Rect(r.right() - dp(4), y, dp(2), barH), 1, style_.itemTextCurrent.withAlpha(120));
        }
        c.restore();

        if (style_.popupBorder.a > 0) {
            c.strokeRoundRect(Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1), radius,
                              style_.popupBorder, visualStroke(c, style_.borderWidth));
        }
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        const int i = indexAt(e.pos());
        if (i >= 0) hovered_ = i;
        rowFade_.move(this, i + 1, style_.itemHoverMotion);
        e.accept();
        return true;
    }

    void leaveEvent() override { rowFade_.move(this, 0, style_.itemHoverMotion); }

    bool mousePressEvent(MouseEvent& e) override {
        if (e.button() == MouseButton::Left) {
            pressed_ = true;
            update();
            e.accept();
            return true;
        }
        return false;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        if (!pressed_) return false;
        pressed_ = false;
        update();
        const int i = indexAt(e.pos());
        if (i >= 0) {
            if (onPick) onPick(i);
        } else if (onDismiss) {
            onDismiss();
        }
        e.accept();
        return true;
    }

    // 滚轮：一格 120 折三行，别一格一行地挪
    bool wheelEvent(MouseEvent& e) override {
        const int total = static_cast<int>(items_.size()) * rowH_;
        const int viewH = rect().h - dp(style_.popupPadY) * 2;
        if (total <= viewH) return false;
        const int lines = e.wheelDelta() / 120 * 3;
        offsetY_ = std::max(0, std::min(total - viewH, offsetY_ - lines * rowH_));
        update();
        e.accept();
        return true;
    }

    bool keyPressEvent(KeyEvent& e) override {
        const int n = static_cast<int>(items_.size());
        if (n == 0) return false;
        switch (e.key()) {
        case Key_Down:
            hovered_ = std::min(n - 1, hovered_ + 1);
            rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_Up:
            hovered_ = std::max(0, hovered_ - 1);
            rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_Home:
            hovered_ = 0;
            rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_End:
            hovered_ = n - 1;
            rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_Return:
        case Key_Space:
            if (hovered_ >= 0 && onPick) onPick(hovered_);
            e.accept();
            return true;
        case Key_Escape:
        case Key_Tab:
            if (onDismiss) onDismiss();
            e.accept();
            return true;
        default:
            return false;
        }
    }

    // 窗口关浮层（点外部 / Esc / 切窗口）之前回调：让 ComboBox 复位自己的状态
    void overlayClosing() override {
        if (onClosed) onClosed();
    }

    // 可输入模式：焦点在编辑框上，上下键由它转过来挪高亮行
    void stepHover(int delta) {
        const int n = static_cast<int>(items_.size());
        if (n == 0) return;
        hovered_ = std::max(0, std::min(n - 1, hovered_ + delta));
        rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
        ensureVisible(hovered_);
        update();
    }

    void pickHovered() {
        if (hovered_ >= 0 && onPick) onPick(hovered_);
    }

    // 可输入模式边打边过滤：候选在原地换一批，不重建浮层（重建会闪、会丢焦点）
    void resetItems(std::vector<std::string> items, int current) {
        items_ = std::move(items);
        current_ = current;
        hovered_ = current >= 0 ? current : 0;
        offsetY_ = 0;
        rowFade_.move(this, hovered_ + 1, style_.itemHoverMotion);
        ensureVisible(hovered_);
        update();
    }

    std::function<void(int)> onPick;
    std::function<void()> onDismiss;
    std::function<void()> onClosed;

private:
    int visibleRows() const {
        const int n = static_cast<int>(items_.size());
        if (n <= 0) return 1;
        return maxRows_ > 0 ? std::min(n, maxRows_) : n;
    }

    int indexAt(const Point& p) const {
        const int padY = dp(style_.popupPadY);
        const int y = p.y - padY + offsetY_;
        if (y < 0) return -1;
        const int i = y / std::max(1, rowH_);
        if (i < 0 || i >= static_cast<int>(items_.size())) return -1;
        return i;
    }

    void ensureVisible(int index) {
        if (index < 0) return;
        const int viewH = rect().h - dp(style_.popupPadY) * 2;
        if (viewH <= 0) return;
        const int top = index * rowH_;
        if (top < offsetY_) offsetY_ = top;
        if (top + rowH_ > offsetY_ + viewH) offsetY_ = top + rowH_ - viewH;
        const int total = static_cast<int>(items_.size()) * rowH_;
        offsetY_ = std::max(0, std::min(std::max(0, total - viewH), offsetY_));
    }

    std::vector<std::string> items_;
    int current_ = -1;
    ComboStyle style_;
    int rowH_ = 26;
    int fontPt_ = 10;
    int maxRows_ = 0;
    int hovered_ = 0;
    detail::ItemHover<int> rowFade_;
    int offsetY_ = 0;
    bool pressed_ = false;
};

// ---------------------------------------------------------------- ComboBox

// 可输入模式里的那枚编辑框。它自己不画壳（底色/描边全透明，由 ComboBox 的底板负责），
// 只把四个"导航键"还回去 —— 其余按键、字符输入、输入法组合串全按 LineEdit 走。
class ComboEdit : public LineEdit {
public:
    explicit ComboEdit(ComboBox* owner) : LineEdit(owner), owner_(owner) {}

    void focusInEvent() override {
        LineEdit::focusInEvent();
        if (owner_) detail::animate01(owner_, owner_->focus01_, true, owner_->style().focus);
    }
    void focusOutEvent() override {
        LineEdit::focusOutEvent();
        if (owner_) detail::animate01(owner_, owner_->focus01_, false, owner_->style().focus);
    }

    bool keyPressEvent(KeyEvent& e) override {
        switch (e.key()) {
        case Key_Down:
            owner_->stepPopup(1);
            e.accept();
            return true;
        case Key_Up:
            owner_->stepPopup(-1);
            e.accept();
            return true;
        case Key_Return:
                owner_->commitEdit();
                e.accept();
                return true;
        case Key_Escape:
            if (owner_->isPopupOpen()) {
                owner_->closePopup();
                e.accept();
                return true;
            }
            return false;
        default:
            break;
        }
        return LineEdit::keyPressEvent(e);
    }

private:
    ComboBox* owner_ = nullptr;
};

ComboBox::ComboBox(Widget* parent) : Widget(parent) { setCursor(CursorShape::Hand); }

ComboBox::~ComboBox() {
    // 浮层自己持有 items 的拷贝，不反向引用 ComboBox；但还开着的话要关掉，
    // 否则孤儿浮层会留在窗口里
    if (popupHost_ && popupHost_->guard().alive()) {
        if (popup_) {
            popup_->onPick = nullptr;
            popup_->onDismiss = nullptr;
            popup_->onClosed = nullptr;
        }
        popupHost_->dismiss();
    }
    popupHost_ = nullptr;
    popup_ = nullptr;
}

void ComboBox::addItem(const std::string& text) {
    items_.push_back(text);
    if (current_ < 0) current_ = 0;
    updateGeometry();
    update();
}

void ComboBox::setItems(std::vector<std::string> items) {
    items_ = std::move(items);
    if (current_ >= static_cast<int>(items_.size())) current_ = items_.empty() ? -1 : static_cast<int>(items_.size()) - 1;
    updateGeometry();
    update();
}

void ComboBox::setCurrentIndex(int index) {
    const int n = static_cast<int>(items_.size());
    const int i = (index < 0 || index >= n) ? (n > 0 ? (index < 0 ? -1 : n - 1) : -1) : index;
    if (current_ == i) return;
    current_ = i;
    syncEditFromIndex();
    update();
}

std::string ComboBox::currentText() const {
    // 可输入模式以编辑框为准：用户可能输入了列表外的值，那才是当前值
    if (editable_ && edit_) return edit_->text();
    if (current_ >= 0 && current_ < static_cast<int>(items_.size())) return items_[size_t(current_)];
    return std::string();
}

LineEdit* ComboBox::lineEdit() const { return edit_; }

void ComboBox::ensureEdit() {
    if (edit_) return;
    auto* ed = new ComboEdit(this);
    edit_ = ed;
    ed->setInnerPadding(0);
    ed->setLeftInset(0);
    ed->setCornerRadius(0);
    ed->textChanged.connect([this](const std::string& t) {
        if (!editable_ || settingText_) return;
        // 键入的值可能对不上任何项：current_ 跟着失效，currentText() 仍返回文本框里的内容
        int matched = -1;
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (equalsFold(items_[size_t(i)], t)) {
                matched = i;
                break;
            }
        }
        if (matched != current_) {
            current_ = matched;
            currentIndexChanged.emit(current_);   // 打字也是用户改选择，宿主照常收到通知
            update();
        }
        textChanged.emit(t);
        // 边打边过滤：浮层开着就换一批候选，没开就为这次输入弹出来
        if (popup_) refreshPopup();
        else if (!t.empty()) openPopup();
        update();
    });
    applyEditStyle();
}

void ComboBox::applyEditStyle() {
    if (!edit_) return;
    const ComboStyle& s = style();
    LineEditStyle es = edit_->style();   // 先从主题解析一份，再按下拉框的口径覆盖
    es.bg = Color(0, 0, 0, 0);           // 壳由 ComboBox 的底板负责，编辑框只画文字
    es.border = Color(0, 0, 0, 0);
    es.borderFocus = Color(0, 0, 0, 0);
    es.borderWidth = 0;
    es.radius = 0;
    es.padX = 0;
    es.padY = 0;
    es.text = s.text;
    es.placeholder = s.placeholder;
    es.caret = s.text;
    es.fontPt = fontSize_ > 0 ? fontSize_ : s.fontPt;
    edit_->setStyle(es);
}

void ComboBox::layoutEdit() {
    if (!edit_) return;
    const ComboStyle& s = style();
    const Rect r = rect();
    const int inset = std::max(1, dp(s.borderWidth));
    const int left = r.x + dp(s.padX);
    const int right = r.right() - dp(s.arrowArea);   // 右侧让给箭头
    edit_->setGeometry(Rect(left, r.y + inset, std::max(0, right - left),
                            std::max(0, r.h - inset * 2)));
}

void ComboBox::setEditable(bool on) {
    if (on == editable_) return;
    if (on) {
        ensureEdit();
        editable_ = true;
        edit_->setVisible(true);
        applyEditStyle();
        syncEditFromIndex();
        layoutEdit();
    } else {
        editable_ = false;
        closePopup();
        if (edit_) edit_->setVisible(false);
    }
    updateGeometry();
    update();
}

void ComboBox::setCurrentText(const std::string& text) {
    if (!editable_) {
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (items_[size_t(i)] == text) {
                setCurrentIndex(i);
                return;
            }
        }
        return;
    }
    ensureEdit();
    settingText_ = true;
    edit_->setText(text);
    edit_->setCaret(text.size());
    settingText_ = false;
    current_ = -1;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        if (equalsFold(items_[size_t(i)], text)) {
            current_ = i;
            break;
        }
    }
    textChanged.emit(text);
    update();
}

void ComboBox::syncEditFromIndex() {
    if (!edit_) return;
    settingText_ = true;
    const bool ok = current_ >= 0 && current_ < static_cast<int>(items_.size());
    edit_->setText(ok ? items_[size_t(current_)] : std::string());
    edit_->setCaret(edit_->text().size());
    settingText_ = false;
}

void ComboBox::buildPopupItems(std::vector<std::string>& shown, std::vector<int>& ids) const {
    shown.clear();
    ids.clear();
    // 可输入模式下拉也始终列出全部候选项：编辑框里的当前文字只用于
    // 高亮 current_ 对应的那一项，不再把列表过滤成只剩输入的那一项。
    // （用户要搜索筛选时自己用搜索框/过滤面板，不该由 ComboBox 的候选列表暗改语义。）
    shown.reserve(items_.size());
    ids.reserve(items_.size());
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        shown.push_back(items_[size_t(i)]);
        ids.push_back(i);
    }
}

void ComboBox::stepPopup(int delta) {
    if (!popup_) {
        openPopup();   // 第一次按上下键先把候选弹出来
        return;
    }
    popup_->stepHover(delta);
}

void ComboBox::commitEdit() {
    if (popup_) {
        popup_->pickHovered();
        return;
    }
    // 浮层没开：文本正好等于某一项就认成一次选择，否则保留自由输入
    if (edit_) {
        const std::string t = edit_->text();
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (!equalsFold(items_[size_t(i)], t)) continue;
            if (current_ != i) {
                current_ = i;
                currentIndexChanged.emit(current_);
            }
            break;
        }
    }
    activated.emit();
    returnPressed.emit();
}

void ComboBox::setFontSize(int pointSize) {
    if (pointSize == fontSize_) return;
    fontSize_ = pointSize;
    applyEditStyle();
    layoutEdit();
    updateGeometry();
    update();
}

void ComboBox::setGeometry(const Rect& r) {
    Widget::setGeometry(r);
    layoutEdit();
}

void ComboBox::setEnabled(bool on) {
    Widget::setEnabled(on);
    if (edit_) edit_->setEnabled(on);   // 编辑框是子控件，禁用态要跟着走
}

bool ComboBox::focusGlow(FocusGlowSpec& out) const {
    const float strength = std::max(focus01_, hover01_ * .36f);
    if (!isVisible() || !isEnabled() || strength <= 0.001f) return false;
    const ComboStyle& s = style();
    if (s.borderFocus.a <= 0) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(rect(), s.radius, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = s.borderFocus;
    out.strength = strength;
    return true;
}

void ComboBox::focusInEvent() {
    // 可输入模式：焦点属于编辑框 —— 光标要闪在那里，键盘也得打进那里
    if (editable_ && edit_) {
        edit_->setFocus();
        return;
    }
    detail::animate01(this, focus01_, true, style().focus);
    update();
}

void ComboBox::focusOutEvent() {
    detail::animate01(this, focus01_, popup_ != nullptr, style().focus);
    update();
}

void ComboBox::setPlaceholder(const std::string& text) {
    placeholder_ = text;
    if (edit_) edit_->setPlaceholder(text);
    update();
}

void ComboBox::applyIndex(int index, bool fromUser) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    if (current_ == index) {
        if (fromUser) activated.emit();
        return;
    }
    current_ = index;
    syncEditFromIndex();
    update();
    if (fromUser) {
        currentIndexChanged.emit(current_);
        activated.emit();
    }
}

void ComboBox::setStyle(const ComboStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    applyEditStyle();
    layoutEdit();
    update();
}

void ComboBox::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    applyEditStyle();
    layoutEdit();
    update();
}

void ComboBox::notifyStyleChanged() {
    styleDirty_ = true;
    applyEditStyle();   // 换肤后编辑框要跟着换一套字色/字号
    Widget::notifyStyleChanged();
}

const ComboStyle& ComboBox::style() const {
    ensureStyle();
    return style_;
}

void ComboBox::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveCombo(theme());
}

Size ComboBox::sizeHint() const {
    const ComboStyle& s = style();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
    const float sc = scaleFactor();
    int w = 0;
    for (const std::string& it : items_) w = std::max(w, measureTextStandalone(it, f, sc).w);
    if (w == 0) w = measureTextStandalone(placeholder_.empty() ? "请选择" : placeholder_, f, sc).w;
    return Size(w + dp(s.padX * 2 + s.arrowArea), dp(theme().controlHeight));
}

Size ComboBox::minimumSizeHint() const {
    const ComboStyle& s = style();
    return Size(dp(s.padX * 2 + s.arrowArea + 40), dp(theme().controlHeight));
}

void ComboBox::paint(Canvas& c) {
    VisualState st;
    st.enabled = isEnabled();
    st.hovered = hovered_;
    // 可输入模式下焦点在编辑框上：外框得按"有焦点"画，否则看着像失焦的死控件
    st.focused = popup_ || hasFocus() || (editable_ && edit_ && edit_->hasFocus());
    st.hover01 = hover01_;
    if (editable_ && edit_) {
        // 文字（含 placeholder/选区/光标）由编辑框自己画，这里只出底板和箭头
        paintComboVisual(c, rect(), theme(), style(), st, std::string(), false, popup_ != nullptr, fontSize_, arrow01_);
        return;
    }
    const bool hasValue = current_ >= 0 && current_ < static_cast<int>(items_.size());
    const std::string& label = hasValue ? items_[size_t(current_)] : placeholder_;
    paintComboVisual(c, rect(), theme(), style(), st, label, hasValue, popup_ != nullptr, fontSize_, arrow01_);
}

void ComboBox::tweenArrow(float target, int durationMs) {
    if (arrow01_ == target) {
        update();
        return;
    }
    if (!motionEnabled() || durationMs <= 0) {
        arrow01_ = target;
        update();
        return;
    }
    const Motion m = style().arrowFlip;
    if (!motionEnabled() || m.ms <= 0) {
        arrow01_ = target;
        update();
        return;
    }
    anim::tween(&arrow01_, arrow01_, target, durationMs > 0 ? durationMs : m.ms, m.ease)
        ->attach(this)->start();
}

bool ComboBox::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    pressedForClick_ = true;
    e.accept();
    return true;
}

bool ComboBox::mouseReleaseEvent(MouseEvent& e) {
    const bool hadPress = pressedForClick_;
    pressedForClick_ = false;
    if (!isEnabled()) return false;
    if (!rect().contains(e.pos())) return false;
    // 按下时浮层还开着，主窗会按“点外部”吞掉 press 并收起浮层；
    // 随后落在这里的 release 没有配对的 press，必须忽略，避免把刚关掉的下拉又弹开。
    // 不用时间冷却，否则紧接着再点一次 ComboBox 也会被误判成“等一会儿才能点”。
    if (!hadPress) {
        e.accept();
        return true;
    }
    if (popup_) {
        closePopup();
    } else {
        openPopup();
    }
    e.accept();
    return true;
}

bool ComboBox::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    const int n = static_cast<int>(items_.size());
    switch (e.key()) {
    case Key_Down:
        if (!popup_ && n > 0) {
            applyIndex(std::min(n - 1, current_ + 1), true);
            e.accept();
            return true;
        }
        return false;
    case Key_Up:
        if (!popup_ && n > 0) {
            applyIndex(std::max(0, current_ - 1), true);
            e.accept();
            return true;
        }
        return false;
    case Key_Return:
    case Key_Space:
        if (popup_)
            closePopup();
        else
            openPopup();
        e.accept();
        return true;
    case Key_Escape:
        if (popup_) {
            closePopup();
            e.accept();
            return true;
        }
        return false;
    default:
        return false;
    }
}

void ComboBox::enterEvent() {
    hovered_ = isEnabled();
    if (!hovered_) return;
    detail::animate01(this, hover01_, true, style().hover);
    update();
}

void ComboBox::leaveEvent() {
    hovered_ = false;
    detail::animate01(this, hover01_, false, style().hover);
    update();
}

void ComboBox::openPopup() {
    if (popup_ || items_.empty()) return;
    Window* w = window();
    if (!w) return;

    // 可输入模式：候选按编辑框里的文本过滤，选中后要映射回 items_ 的下标
    std::vector<std::string> shown;
    std::vector<int> ids;
    buildPopupItems(shown, ids);
    if (shown.empty()) return;
    int cur = -1;
    for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
        if (ids[i] == current_) {
            cur = i;
            break;
        }
    }

    const ComboStyle& s = style();
    auto* p = new ComboPopup(shown, cur, s, dp(s.rowHeight), fontSize_ > 0 ? fontSize_ : s.fontPt, maxVisible_);
    popupIds_ = std::move(ids);
    popup_ = p;
    p->onPick = [this](int i) {
        const int idx = (i >= 0 && i < static_cast<int>(popupIds_.size())) ? popupIds_[size_t(i)] : -1;
        if (idx >= 0) applyIndex(idx, true);
        closePopup();
    };
    p->onDismiss = [this]() { closePopup(); };
    p->onClosed = [this]() {
        // 点外部 / Esc 由窗口（或顶层弹窗）关掉浮层，这里只负责复位指针与焦点
        if (popup_) {
            popup_ = nullptr;
            popupHost_ = nullptr;
            if (Window* win = window()) {
                setFocusVisible(false);   // 鼠标点开的下拉，不要焦点环
                // 可输入模式把焦点还给编辑框：关掉候选之后用户接着打字是常态
                win->setFocusWidget(editable_ && edit_ ? static_cast<Widget*>(edit_) : this);
            }
            tweenArrow(0.f, std::max(140, theme().motionNormalMs));
            update();
        }
    };

    const Size want = p->wantedSize(width());
    if (w->usesTopLevelPopups()) {
        const bool activate = !(editable_ && edit_);
        const Rect anchorLocal(0, 0, std::max(1, width()), std::max(1, height()));
        PopupWindow* host = createTopLevelPanel(w, p, this, anchorLocal, want, Placement::Below, 4, 8, 0,
                                                activate, true);
        if (!host) {
            popup_ = nullptr;
            delete p;
            return;
        }
        popupHost_ = host;
        host->dismissed.connect(p->guard(), [p]() { p->overlayClosing(); });
        host->show();
        if (editable_ && edit_) edit_->setFocus();
        tweenArrow(1.f, std::max(140, theme().motionNormalMs));
        update();
        return;
    }

    const PlacementResult pr =
        placeOverlay(windowRect(), want, Size(w->width(), w->height()), Placement::Below, dp(4));
    p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
    w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
    w->trackOverlayAnchor(p, this, Rect(0, 0, std::max(1, width()), std::max(1, height())),
                          [this, w](const Rect& ar) {
                              if (!popup_ || window() != w) return;
                              const Size sz = popup_->wantedSize(width());
                              const PlacementResult next =
                                  placeOverlay(ar, sz, Size(w->width(), w->height()), Placement::Below, dp(4));
                              popup_->setGeometry(Rect(next.pos.x, next.pos.y, sz.w, sz.h));
                          });
    // 浮层默认会抢焦点；可输入模式不能让它拿走，否则后续按键就打不进编辑框了
    if (editable_ && edit_) edit_->setFocus();
    tweenArrow(1.f, std::max(140, theme().motionNormalMs));
    update();
}

void ComboBox::refreshPopup() {
    if (!popup_) return;
    std::vector<std::string> shown;
    std::vector<int> ids;
    buildPopupItems(shown, ids);
    if (shown.empty()) {
        closePopup();
        return;
    }
    int cur = -1;
    for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
        if (ids[i] == current_) {
            cur = i;
            break;
        }
    }
    popupIds_ = std::move(ids);
    popup_->resetItems(std::move(shown), cur);

    // 行数变了，浮层高度也要跟着变（否则最后一行会被自己裁掉或空一大块）
    Window* w = window();
    if (!w) return;
    const Size want = popup_->wantedSize(width());
    if (popupHost_ && popupHost_->guard().alive()) {
        // 位置交给锚点跟踪：外部滚动区域滚动时下拉会跟着输入框一起移动。
        popupHost_->followAnchorWidget(this, Rect(0, 0, std::max(1, width()), std::max(1, height())), want,
                                       Placement::Below, 4, 8, 0);
        update();
        return;
    }
    const PlacementResult pr =
        placeOverlay(windowRect(), want, Size(w->width(), w->height()), Placement::Below, dp(4));
    popup_->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
    update();
}

void ComboBox::closePopup() {
    if (!popup_) return;
    ComboPopup* p = popup_;
    popup_ = nullptr;
    if (popupHost_) {
        PopupWindow* host = popupHost_;
        popupHost_ = nullptr;
        if (host->guard().alive()) host->dismiss();
        if (Window* w = window()) {
            setFocusVisible(false);
            w->setFocusWidget(editable_ && edit_ ? static_cast<Widget*>(edit_) : this);
        }
        detail::animate01(this, focus01_, hasFocus() || (edit_ && edit_->hasFocus()), style().focus);
        tweenArrow(0.f, std::max(140, theme().motionNormalMs));
        update();
        return;
    }
    if (Window* w = window()) {
        const bool restore = w->focusWidget() == p;
        w->closeOverlay(p);
        if (restore && !w->focusWidget()) setFocus();
    }
    detail::animate01(this, focus01_, hasFocus() || (edit_ && edit_->hasFocus()), style().focus);
    tweenArrow(0.f, std::max(140, theme().motionNormalMs));
    update();
}

} // namespace nui
