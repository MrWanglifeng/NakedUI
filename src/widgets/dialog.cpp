#include "nakedui/widgets/dialog.h"

#include "nakedui/anim/anim.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <utility>

namespace nui {

namespace {

FontSpec titleFont(const Theme& t) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontHeading;
    f.bold = true;
    return f;
}

FontSpec bodyFont(const Theme& t) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    return f;
}

}  // namespace

Dialog::Dialog(Window* owner, const std::string& title) : owner_(owner), title_(title) {
    setVisible(false);
    setCursor(CursorShape::Arrow);
    setAnimated(true);
}

Dialog::~Dialog() = default;

void Dialog::setTitle(const std::string& t) {
    title_ = t;
    update();
}

void Dialog::setIcon(const ImageRef& img) {
    icon_ = img;
    update();
}

void Dialog::setMessage(const std::string& text) {
    message_ = text;
    disposeContent();
    layoutChildren();
    update();
}

void Dialog::disposeContent() {
    // 走滚动时正文是 ScrollArea 的子控件，先把人摘出来再删宿主，否则会跟着宿主一起没了。
    if (bodyScrollHost_) {
        ScrollArea* s = bodyScrollHost_;
        bodyScrollHost_ = nullptr;
        Widget* c = s->content();
        if (c) s->setContent(nullptr);   // 释放所有权，控件本身不删
        releaseChild(s);
        delete s;
        content_ = c;
    }
    if (content_) {
        Widget* doomed = content_;
        content_ = nullptr;
        releaseChild(doomed);
        delete doomed;
    }
}

void Dialog::hostContent() {
    if (!content_) return;
    if (!bodyScroll_) {
        addChild(content_);
        return;
    }
    // 正文装进滚动视口：setContent 会 setParent 到此，随宿主一起析构。
    bodyScrollHost_ = new ScrollArea(this);
    addChild(bodyScrollHost_);
    bodyScrollHost_->setContent(content_);
}

void Dialog::setContent(Widget* content) {
    if (content_ == content) return;
    disposeContent();
    content_ = content;
    message_.clear();
    hostContent();
    layoutChildren();
    update();
}

void Dialog::setCardWidth(int px) {
    cardW_ = std::max(0, px);
    layoutChildren();
    update();
}

void Dialog::setCardMaxHeight(int px) {
    cardMaxH_ = std::max(0, px);
    layoutChildren();
    update();
}

void Dialog::setBodyMinHeight(int px) {
    bodyMinH_ = std::max(0, px);
    layoutChildren();
    update();
}

Size Dialog::cardSize() const {
    const Rect c = cardRect();
    return Size(c.w, c.h);
}

void Dialog::setBodyScrollable(bool on) {
    if (bodyScroll_ == on) return;
    if (!content_) {
        bodyScroll_ = on;
        return;
    }
    // 就地搬家：先把正文从当前宿主摘出来（不删控件），换宿主再挂回去。
    Widget* c = content_;
    content_ = nullptr;
    if (bodyScrollHost_) {                     // 现在挂在 ScrollArea 里
        bodyScrollHost_->setContent(nullptr);
        releaseChild(bodyScrollHost_);
        delete bodyScrollHost_;
        bodyScrollHost_ = nullptr;
    } else {                               // 现在直接挂在 Dialog 下
        releaseChild(c);
    }
    bodyScroll_ = on;
    content_ = c;
    hostContent();
    layoutChildren();
    update();
}

Button* Dialog::buttonAt(int index) const {
    if (index < 0 || index >= static_cast<int>(buttons_.size())) return nullptr;
    return buttons_[static_cast<size_t>(index)];
}

void Dialog::setButtonEnabled(int index, bool on) {
    if (Button* b = buttonAt(index)) b->setEnabled(on);
}

bool Dialog::buttonEnabled(int index) const {
    Button* b = buttonAt(index);
    return b && b->isEnabled();
}

void Dialog::addButton(const std::string& text, ButtonVariant variant, std::function<void()> onClick) {
    auto* b = new Button(text, this);
    b->setVariant(variant);
    const int index = static_cast<int>(buttons_.size());
    b->clicked.connect([this, index] {
        if (index >= 0 && index < static_cast<int>(actions_.size()) && actions_[static_cast<size_t>(index)])
            actions_[static_cast<size_t>(index)]();
        close(index);
    });
    buttons_.push_back(b);
    actions_.push_back(std::move(onClick));
    // 默认主按钮：最后一个加进来的（视觉上最右），和 Windows 的"默认键"一致。
    defaultButton_ = index;
    layoutChildren();
    update();
}

void Dialog::open() {
    if (!owner_) owner_ = window();
    if (!owner_) return;
    setGeometry(owner_->rect());
    setVisible(true);
    enter01_ = 0.f;
    setAnimated(true);
    owner_->addOverlay(this, Window::OverlayPolicy::Modal);
    layoutChildren();
    setFocus();
    update();
}

void Dialog::close(int result) {
    if (closing_) return;
    closing_ = true;
    result_ = result;
    if (!owner_) owner_ = window();
    if (owner_ && owner_->hasOverlay(this)) {
        owner_->closeOverlay(this);  // 会在 overlayClosing() 里发 finished 并回收
    } else {
        overlayClosing();
        setVisible(false);
    }
}

void Dialog::overlayClosing() {
    if (!closing_) {
        closing_ = true;
        if (result_ == -1) result_ = -1;
    }
    finished.emit(result_);
}

// ---------------------------------------------------------------- 几何

Rect Dialog::cardRect() const {
    const Rect r = rect();
    if (r.isEmpty()) return Rect();
    const int margin = dp(32);
    // 宽度：默认仍是 460dp 上限；setCardWidth 之后按宿主要的宽度走（夹到可用宽与 240dp 下限之间）
    const int maxW = std::max(dp(240), r.w - margin * 2);
    int w = cardW_ > 0 ? cardW_ : dp(460);
    w = std::min(w, maxW);
    w = std::max(w, std::min(r.w, dp(240)));

    // 高度：标题带 + 正文（按卡片宽度换行量出来）+ 底部按钮行
    int bodyH = 0;
    if (content_) {
        bodyH = content_->sizeHint().h;
    } else if (!message_.empty()) {
        FontSpec f = bodyFont(theme());
        const int textW = std::max(1, w - dp(20) * 2);
        const Size m = measureTextStandalone(message_, f, scaleFactor(), textW, TextWordWrap);
        bodyH = m.h;
    }
    if (bodyMinH_ > 0) bodyH = std::max(bodyH, bodyMinH_);
    const int headerH = dp(46);
    const int footerH = buttons_.empty() ? dp(18) : dp(58);
    const int padY = dp(8);
    int h = headerH + bodyH + padY * 2 + footerH;
    int maxH = std::max(dp(120), r.h - margin * 2);
    if (cardMaxH_ > 0) maxH = std::min(maxH, cardMaxH_);
    h = std::min(h, maxH);
    h = std::max(h, dp(120));

    const int x = r.x + (r.w - w) / 2;
    const int y = r.y + (r.h - h) / 2;
    return Rect(x, y, w, h);
}

Rect Dialog::headerRect() const {
    const Rect card = cardRect();
    return Rect(card.x, card.y, card.w, dp(46));
}

Rect Dialog::bodyRect() const {
    const Rect card = cardRect();
    const Rect head = headerRect();
    const int footerH = buttons_.empty() ? dp(18) : dp(58);
    const int top = head.y + head.h + dp(8);
    const int bottom = card.y + card.h - footerH - dp(8);
    return Rect(card.x + dp(20), top, std::max(1, card.w - dp(40)), std::max(1, bottom - top));
}

Rect Dialog::footerRect() const {
    const Rect card = cardRect();
    const int h = buttons_.empty() ? dp(18) : dp(58);
    return Rect(card.x + dp(20), card.y + card.h - h, std::max(1, card.w - dp(40)), h);
}

Rect Dialog::closeButtonRect() const {
    const Rect head = headerRect();
    const int side = dp(30);
    return Rect(head.x + head.w - side - dp(8), head.y + (head.h - side) / 2, side, side);
}

void Dialog::layoutChildren() {
    const Rect body = bodyRect();
    if (bodyScrollHost_) bodyScrollHost_->setGeometry(body);
    else if (content_) content_->setGeometry(body);

    if (buttons_.empty()) return;

    const Rect foot = footerRect();
    const int gap = dp(8);
    int x = foot.x + foot.w;
    const int y = foot.y + foot.h - dp(30) - dp(14);
    for (int i = static_cast<int>(buttons_.size()) - 1; i >= 0; --i) {
        Button* b = buttons_[static_cast<size_t>(i)];
        const Size hint = b->sizeHint();
        const int w = std::min(std::max(hint.w, dp(76)), dp(160));
        x -= w;
        b->setGeometry(Rect(x, y, w, dp(30)));
        x -= gap;
    }
}

void Dialog::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutChildren();
}

// ---------------------------------------------------------------- 绘制

void Dialog::setStyle(const OverlayStyle& s) {
    style_ = s;
    hasStyle_ = true;
    resolvedDirty_ = true;
    update();
}

void Dialog::clearStyle() {
    hasStyle_ = false;
    resolvedDirty_ = true;
    update();
}

const OverlayStyle& Dialog::style() const {
    if (hasStyle_) return style_;
    if (resolvedDirty_) {
        // 优先跟窗口走：对话框关了之后窗口上的其它浮层还要用同一份皮
        const Window* w = const_cast<Dialog*>(this)->window();
        resolved_ = w ? w->overlayStyle() : resolveOverlay(theme());
        resolvedDirty_ = false;
    }
    return resolved_;
}

void Dialog::paint(Canvas& c) {
    const Theme& t = theme();
    const OverlayStyle& st = style();
    const Rect r = rect();
    if (r.isEmpty()) return;
    const float k = std::clamp(st.enter.ease(enter01_), 0.f, 1.f);

    // scrim：整窗压暗（主题的 overlay 已经带 alpha）
    Color scrim = st.scrim;
    scrim.a = static_cast<uint8_t>(static_cast<float>(scrim.a) * k);
    c.fillRect(r, scrim);

    Rect card = cardRect();
    if (card.isEmpty()) return;

    // 入场：卡片从 96% 放大到 100%（以中心为锚）
    if (k < 1.f) {
        const float s = 0.96f + 0.04f * k;
        const int w = static_cast<int>(static_cast<float>(card.w) * s);
        const int h = static_cast<int>(static_cast<float>(card.h) * s);
        card = Rect(card.x + (card.w - w) / 2, card.y + (card.h - h) / 2, w, h);
    }

    const int radius = std::max(1, dp(st.dialogRadius));
    VisualState vs;
    if (st.shape) {
        st.shape.call(c, card, vs);
    } else {
        // 阴影：只靠卡片外围一圈半透明叠色近似（本库脏区模型不支持窗内投影外溢）
        const Rect sh(card.x - dp(st.shadowPad) + dp(st.shadowDx),
                      card.y + dp(st.shadowPad) + dp(st.shadowDy),
                      card.w + dp(st.shadowPad) * 2, card.h + dp(st.shadowPad) * 2);
        c.fillRoundRect(sh, radius + dp(st.shadowPad), st.shadow);
        c.fillRoundRect(card, radius, st.cardBg);
        c.strokeRoundRect(card, radius, st.cardBorder, visualStroke(c, st.borderWidth));
    }

    // 标题
    const Rect head = headerRect();
    c.setFont(titleFont(t));
    int titleLeft = head.x + dp(16);
    if (icon_) {
        // 标题左侧 dp20 图标，垂直居中；标题整体右移
        const int iconSide = dp(20);
        const Rect iconDst(titleLeft, head.y + (head.h - iconSide) / 2, iconSide, iconSide);
        c.drawImage(icon_, Rect(0, 0, icon_->width, icon_->height), iconDst, 1.f,
                    ImageQuality::Box);
        titleLeft += iconSide + dp(8);
    }
    const int titleW = std::max(1, head.x + head.w - dp(48) - titleLeft);
    c.drawText(Rect(titleLeft, head.y, titleW, head.h), title_, st.titleText,
               AlignLeft | AlignVCenter | TextEllipsis | TextClip);

    // 右上角关闭键：两条斜线，悬停时垫一层底色
    const Rect cb = closeButtonRect();
    if (hoverClose_) c.fillRoundRect(Rect(cb.x, cb.y, cb.w, cb.h), dp(t.radiusSmall), st.closeHoverBg);
    const int inset = dp(10);
    Color glyph = hoverClose_ ? st.closeGlyphHover : st.closeGlyph;
    const int lw = std::max(1, dp(1));
    c.drawLine(Point(cb.x + inset, cb.y + inset), Point(cb.x + cb.w - inset, cb.y + cb.h - inset), glyph, lw);
    c.drawLine(Point(cb.x + cb.w - inset, cb.y + inset), Point(cb.x + inset, cb.y + cb.h - inset), glyph, lw);

    // 正文（自定义控件由子控件自己画）
    if (!content_ && !message_.empty()) {
        const Rect body = bodyRect();
        c.setFont(bodyFont(t));
        c.drawText(body, message_, st.textMuted, AlignLeft | AlignTop | TextWordWrap | TextClip);
    }

    // 卡片与标题带之间的分隔线
    const Rect sep(head.x, head.y + head.h, head.w, 1);
    c.fillRect(sep, st.headerLine);

    // 按钮区上沿（可选）：默认不开，保持既有观感
    if (st.footerSeparator) {
        const Rect foot = footerRect();
        c.fillRect(Rect(foot.x + dp(st.footerSepPad), foot.y, std::max(1, foot.w - dp(st.footerSepPad) * 2), 1),
                   st.footerLine);
    }

    if (st.decor) st.decor.call(c, card, vs);
}

// ---------------------------------------------------------------- 事件

bool Dialog::mousePressEvent(MouseEvent& e) {
    if (e.button() == MouseButton::Left && closeButtonRect().contains(e.pos())) {
        close(-1);
    }
    e.accept();
    return true;  // 模态：点在卡片外也只是吃掉，不穿透
}

bool Dialog::mouseMoveEvent(MouseEvent& e) {
    const bool hover = closeButtonRect().contains(e.pos());
    if (hover != hoverClose_) {
        hoverClose_ = hover;
        update(closeButtonRect());
    }
    e.accept();
    return true;
}

bool Dialog::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Escape) {
        if (closesOnEscape_) close(-1);
        e.accept();
        return true;
    }
    if (e.key() == Key_Return) {
        const int idx = defaultButton_;
        if (idx >= 0 && idx < static_cast<int>(buttons_.size()) && buttons_[static_cast<size_t>(idx)]->isEnabled()) {
            // 走按钮自己的点击路径：回调 + 关闭都在那里
            buttons_[static_cast<size_t>(idx)]->clicked.emit();
            e.accept();
            return true;
        }
    }
    return false;
}

bool Dialog::animate(double dtMs) {
    if (enter01_ >= 1.f) {
        setAnimated(false);
        return false;
    }
    // 入场时长走 OverlayStyle.enter（默认 140ms、线性，与改前逐帧一致）
    const int ms = std::max(1, style().enter.ms);
    enter01_ = std::min(1.f, enter01_ + static_cast<float>(dtMs) / static_cast<float>(ms));
    update();
    return enter01_ < 1.f;
}

// ---------------------------------------------------------------- 便捷入口

Dialog* showMessageDialog(Window* owner, const MessageDialogOptions& opt) {
    auto* d = new Dialog(owner, opt.title);
    d->setMessage(opt.message);
    d->addButton(opt.okText, ButtonVariant::Primary, {});
    d->open();
    return d;
}

Dialog* showConfirmDialog(Window* owner, const std::string& title, const std::string& message,
                          std::function<void()> onConfirm, const std::string& okText,
                          const std::string& cancelText) {
    auto* d = new Dialog(owner, title);
    d->setMessage(message);
    d->addButton(cancelText, ButtonVariant::Secondary, {});
    d->addButton(okText, ButtonVariant::Primary, std::move(onConfirm));
    d->open();
    return d;
}

}  // namespace nui