#include "nakedui/core/language.h"
#include "nakedui/widgets/dialog.h"

#include "nakedui/graphics/icon.h"
#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <utility>

namespace nui {

namespace {

// 对话框外壳度量：与 PipeUI 的 dialogmetrics 同一张表，改版式只动这里。
//   左右 / 下留白 18、顶部 14（重心偏上）、正文档与按钮行之间 14、
//   按钮最小宽 80、默认卡片宽 420、可换行正文的最小宽度 300。
// 应用不另开一套数字：消息框、确认框、宽版卡片都从这里取。
constexpr int kOuterMargin = 18;
constexpr int kTopMargin = 14;
constexpr int kBlockSpacing = 14;
constexpr int kButtonMinWidth = 80;
constexpr int kButtonMaxWidth = 160;
// 按钮行高 26（PipeUI theme.buttonHeight）；标题栏 34（theme.titleBarHeight）。
constexpr int kButtonHeight = 26;
constexpr int kPreferredWidth = 420;
constexpr int kMinCardWidth = 240;
constexpr int kMinMessageWidth = 300;
constexpr int kHeaderHeight = 34;   // 浮层卡片自带的标题带（PipeUI titleBarHeight）
constexpr int kCloseWidth = 46;     // 关闭键：整格贴右，和 PipeUI titleBarButtonWidth 同值
constexpr int kTitleLead = 10;      // 标题栏左留白
constexpr int kTitleIcon = 16;      // 图标槽（无图标也占位，标题起点固定 34dp）
constexpr int kTitleGap = 8;        // 图标与标题间距
constexpr int kTitleGlyph = 12;     // 关闭 × 字形

}  // namespace

namespace {

class DialogWindow final : public Window {
public:
    explicit DialogWindow(Dialog& dialog) : Window(dialog.title()), dialog_(dialog), life_(dialog.guard()) {}

protected:
    bool closeRequested() override {
        if (life_.alive()) dialog_.close();
        return false;
    }

private:
    Dialog& dialog_;
    Guard life_;
};

FontSpec titleFont(const Theme& t) {
    // PipeUI TitleBar：fontBold + 像素字号 max(11, fontSize=12) —— 这里取正文字号加粗，
    // 不再用大号标题字体（那是 NakedUI 自己的卡片标题口吻）。
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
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

Dialog::Dialog(Window* owner, const std::string& title)
    : owner_(owner), ownerLife_(owner ? owner->guard() : Guard{}), title_(title) {
    setVisible(false);
    setCursor(CursorShape::Arrow);
    installEventFilter(this);
}

Dialog::~Dialog() = default;

void Dialog::setTitle(const std::string& t) {
    title_ = t;
    if (nativeHost_) nativeHost_->setTitle(t);
    update();
}

void Dialog::setIcon(const ImageRef& img) {
    icon_ = img;
    if (nativeHost_) nativeHost_->setIcon(img);
    update();
}

void Dialog::setMessage(const std::string& text) {
    message_ = text;
    messageScroll_ = 0;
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
    addButton(text, variant, std::move(onClick), true);
}

void Dialog::addButton(const std::string& text, ButtonVariant variant, std::function<void()> onClick,
                       bool closeOnClick) {
    auto* b = new Button(text, this);
    b->setVariant(variant);
    const int index = static_cast<int>(buttons_.size());
    b->clicked.connect([this, index, closeOnClick, action = std::move(onClick)] {
        if (closing_) return;
        const Guard life = guard();
        if (action) action();
        if (life.alive() && closeOnClick) close(index);
    });
    buttons_.push_back(b);
    // 默认主按钮：最后一个加进来的（视觉上最右），和 Windows 的"默认键"一致。
    defaultButton_ = index;
    layoutChildren();
    update();
}

void Dialog::open() { open(DialogPresentation::Overlay); }

void Dialog::open(DialogPresentation presentation) {
    if (closing_ || nativeHost_ || (ownerLife_.alive() && owner_->hasOverlay(this))) return;
    if (!ownerLife_.alive()) {
        owner_ = window();
        ownerLife_ = owner_ ? owner_->guard() : Guard{};
    }
    if (!owner_) return;
    while (owner_->modalChild_) owner_ = owner_->modalChild_;
    ownerLife_ = owner_->guard();
    if (presentation == DialogPresentation::NativeWindow && openNative()) return;
    setGeometry(owner_->rect());
    const bool fade = owner_->isShown() && motionEnabled() && style().enter.ms > 0;
    visibility_ = fade ? 0.f : 1.f;
    setOpacity(visibility_);
    setVisible(true);
    setAnimated(fade);
    owner_->addOverlay(this, Window::OverlayPolicy::Modal);
    layoutChildren();
    setFocus();
    update();
}

bool Dialog::openNative() {
    auto host = std::make_unique<DialogWindow>(*this);
    if (!host->nativeHandle()) return false;
    host->setFrameless(true);   // 改用 NakedUI 无边框窗体，标题栏/关闭键走自绘（与 PipeUI FramelessWindow 一致）
    host->setResizable(resizable_);
    host->setMaximizable(resizable_);
    host->setMinimumWindowSize(resizable_ ? Size(dp(440), dp(330)) : Size(240, 120));
    if (icon_) host->setIcon(icon_);

    const Rect ownerFrame = owner_->frameGeometry();
    const Point center(ownerFrame.x + ownerFrame.w / 2, ownerFrame.y + ownerFrame.h / 2);
    const auto& app = Application::instance();
    const Rect screen = app.screenRect(app.screenAt(center));
    if (!ownerFrame.isEmpty()) {
        const Rect frame = host->frameGeometry();
        host->setGeometry(Rect(ownerFrame.x, ownerFrame.y, frame.w, frame.h));
    }

    presentation_ = DialogPresentation::NativeWindow;
    nativeHost_ = host.release();
    visibility_ = 1.f;
    setOpacity(1.f);
    setVisible(true);
    nativeHost_->addOverlay(this, Window::OverlayPolicy::Modal);
    const int maxW = screen.isEmpty() ? dp(960) : std::max(1, screen.w - dp(48));
    int maxH = screen.isEmpty() ? dp(720) : std::max(1, screen.h - dp(96));
    if (cardMaxH_ > 0) maxH = std::min(maxH, cardMaxH_);
    const int width = std::min(maxW, std::max(dp(kMinCardWidth), cardW_ > 0 ? cardW_ : dp(kPreferredWidth)));
    const int height = std::min(maxH, std::max(dp(120), preferredCardHeight(width)));
    nativeHost_->resize(width, height);
    const Rect frame = nativeHost_->frameGeometry();
    const int x = screen.isEmpty() ? center.x - frame.w / 2 :
        std::clamp(center.x - frame.w / 2, screen.x, std::max(screen.x, screen.right() - frame.w));
    const int y = screen.isEmpty() ? center.y - frame.h / 2 :
        std::clamp(center.y - frame.h / 2, screen.y, std::max(screen.y, screen.bottom() - frame.h));
    nativeHost_->setGeometry(Rect(x, y, frame.w, frame.h));
    setGeometry(nativeHost_->rect());
    nativeHost_->attachModalOwner(*owner_);
    nativeHost_->raiseToFront();
    setFocus();
    return true;
}

void Dialog::close(int result) {
    if (closing_) return;
    closing_ = true;
    result_ = result;
    if (nativeHost_) {
        post([life = guard(), this] { if (life.alive()) finishClose(); });
        return;
    }
    if (ownerLife_.alive() && owner_->isShown() && owner_->hasOverlay(this) &&
        motionEnabled() && style().leave.ms > 0 && visibility_ > 0.f) {
        exitOpacity_ = opacity();
        visibility_ = 0.f;
        setFocus();
        setAnimated(true);
        update();
        return;
    }
    finishClose();
}

void Dialog::finishClose() {
    setAnimated(false);
    if (nativeHost_) {
        std::unique_ptr<Window> host(std::exchange(nativeHost_, nullptr));
        host->hide();
        host->detachModalOwner();
        host->closeOverlay(this);
    } else if (ownerLife_.alive() && owner_->hasOverlay(this)) {
        owner_->closeOverlay(this);
    } else {
        setVisible(false);
        overlayClosing();
        overlayClosed();
    }
}

void Dialog::overlayClosing() {
    closing_ = true;
}

void Dialog::overlayClosed() {
    if (finished_) return;
    finished_ = true;
    if (nativeHost_) {
        std::shared_ptr<Window> host(std::exchange(nativeHost_, nullptr));
        host->hide();
        host->detachModalOwner();
        post([host] {});
    }
    finished.emit(result_);
}

bool Dialog::eventFilter(Widget&, Event& event) {
    if (!closing_) return false;
    switch (event.type()) {
    case EventType::MousePress:
    case EventType::MouseRelease:
    case EventType::MouseDoubleClick:
    case EventType::MouseMove:
    case EventType::Wheel:
    case EventType::KeyPress:
    case EventType::KeyRelease:
    case EventType::CharInput:
    case EventType::Drop:
        return true;
    default:
        return false;
    }
}

Widget* Dialog::childAt(const Point& pos) const {
    return closing_ && rect().contains(pos) ? const_cast<Dialog*>(this) : Widget::childAt(pos);
}

// ---------------------------------------------------------------- 几何

Rect Dialog::cardRect() const {
    const Rect r = rect();
    if (r.isEmpty() || presentation_ == DialogPresentation::NativeWindow) return r;
    const int margin = dp(32);
    // 宽度：默认 420dp（PipeUI 的首选宽）；setCardWidth 之后按宿主要的宽度走（夹到可用宽与下限之间）
    const int maxW = std::min(r.w, std::max(dp(kMinCardWidth), r.w - margin * 2));
    int w = cardW_ > 0 ? cardW_ : dp(kPreferredWidth);
    w = std::min(w, maxW);
    w = std::max(w, std::min(r.w, dp(kMinCardWidth)));

    int maxH = std::min(r.h, std::max(dp(120), r.h - margin * 2));
    if (cardMaxH_ > 0) maxH = std::min(maxH, cardMaxH_);
    const int h = std::min(std::max(preferredCardHeight(w), dp(120)), maxH);
    return Rect(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h);
}

int Dialog::preferredCardHeight(int width) const {
    int bodyH = 0;
    if (content_) {
        bodyH = content_->sizeHint().h;
    } else if (!message_.empty()) {
        bodyH = messageHeight(std::max(dp(kMinMessageWidth), width - dp(kOuterMargin) * 2));
    }
    if (bodyMinH_ > 0) bodyH = std::max(bodyH, bodyMinH_);
    const int headerH = dp(kHeaderHeight);
    // 标题栏 + 正文 + 块距 + 按钮行；标题栏高度、按钮高度跟 PipeUI 的 34 / 26。
    // 没有按钮时省掉按钮行和它上面那格块距。
    const int footerH = buttons_.empty() ? 0 : dp(kBlockSpacing) + dp(kButtonHeight);
    return headerH + dp(kTopMargin) + bodyH + footerH + dp(kOuterMargin);
}

Rect Dialog::headerRect() const {
    const Rect card = cardRect();
    return Rect(card.x, card.y, card.w, dp(kHeaderHeight));
}

Rect Dialog::bodyRect() const {
    const Rect card = cardRect();
    const Rect head = headerRect();
    const Rect foot = footerRect();
    const int top = head.y + head.h + dp(kTopMargin);
    // 有按钮行：它上面留一格块距；没有按钮：正文自己收到底留白上面
    const int bottom = (foot.h > 0 ? foot.y : card.y + card.h - dp(kOuterMargin)) - dp(kBlockSpacing);
    return Rect(card.x + dp(kOuterMargin), top, std::max(1, card.w - dp(kOuterMargin) * 2),
                std::max(1, bottom - top));
}

int Dialog::messageHeight(int width) const {
    if (message_.empty()) return 0;
    return measureTextStandalone(message_, bodyFont(theme()), scaleFactor(),
                                 std::max(1, width), TextWordWrap).h;
}

bool Dialog::scrollMessage(int delta) {
    if (content_ || message_.empty()) return false;
    const Rect body = bodyRect();
    const int limit = std::max(0, messageHeight(body.w) - body.h);
    if (limit == 0) return false;
    messageScroll_ = std::clamp(messageScroll_ + delta, 0, limit);
    update();
    return true;
}

Rect Dialog::footerRect() const {
    const Rect card = cardRect();
    // 按钮行本身就是底部的 30dp：底留白 18 之外不再留别的空
    const int h = buttons_.empty() ? 0 : dp(kButtonHeight);
    const int bottom = card.y + card.h - dp(kOuterMargin);
    return Rect(card.x + dp(kOuterMargin), bottom - h,
                std::max(1, card.w - dp(kOuterMargin) * 2), h);
}

Rect Dialog::closeButtonRect() const {
    const Rect head = headerRect();
    if (head.isEmpty()) return {};
    // PipeUI TitleBarButton：整格贴标题栏右端，宽 46dp、高 = 标题栏高。
    return Rect(head.x + head.w - dp(kCloseWidth), head.y, dp(kCloseWidth), head.h);
}

void Dialog::layoutChildren() {
    if (nativeHost_ && resizable_) {
        const Rect close = closeButtonRect();
        nativeHost_->setCaptionBarRect(headerRect());
        nativeHost_->setCaptionButtonRects({}, Rect(close.x - close.w, close.y, close.w, close.h), close);
    }
    const Rect body = bodyRect();
    if (bodyScrollHost_) bodyScrollHost_->setGeometry(body);
    else if (content_) content_->setGeometry(body);

    if (buttons_.empty()) return;

    const Rect foot = footerRect();
    const int gap = dp(8);
    int x = foot.x + foot.w;
    const int y = foot.y + (foot.h - dp(kButtonHeight)) / 2;
    for (int i = static_cast<int>(buttons_.size()) - 1; i >= 0; --i) {
        Button* b = buttons_[reverseButtons_ ? buttons_.size() - 1 - i : size_t(i)];
        const Size hint = b->sizeHint();
        const int w = std::min(std::max(hint.w, dp(kButtonMinWidth)), dp(kButtonMaxWidth));
        x -= w;
        b->setGeometry(Rect(x, y, w, dp(kButtonHeight)));
        x -= gap;
    }
}

void Dialog::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutChildren();
}

void Dialog::notifyStyleChanged() {
    resolvedDirty_ = true;
    Widget::notifyStyleChanged();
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
        const Window* w = ownerLife_.alive() ? owner_ : window();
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
    const bool overlay = presentation_ == DialogPresentation::Overlay;
    if (overlay && visibility_ >= 1.f && !closing_ && st.dialogBackdropBlur > 0 && c.caps().backdropBlur) {
        c.drawBackdropBlur(r, static_cast<float>(dp(st.dialogBackdropBlur)));
    }
    if (overlay) c.fillRect(r, st.scrim);
    const Rect card = cardRect();
    if (card.isEmpty()) return;

    // Canvas 圆角参数是逻辑 dp；投影 drawShadow / fillRoundRect 共用同一逻辑圆角。
    const int radius = std::max(1, st.dialogRadius);
    // PipeUI 对话框两级底：正文 backgroundColorMain1、标题栏 backgroundColorMain2 偏移一档。
    // 只改了 cardBg 的自定义皮（dialogBg 透明）仍然退回 cardBg，不破坏旧的换皮用法。
    const Color bodyBg = st.dialogBg.a > 0 ? st.dialogBg : st.cardBg;
    const Color headBgSrc = st.dialogHeaderBg.a > 0 ? st.dialogHeaderBg : bodyBg;
    // 卡片是"浮层表面"：透明窗体下按窗口着色强度派生 alpha，文字/描边不透明。
    const Color bodyFill = c.deriveSurfaceFill(bodyBg);
    // 标题带是压在卡片上的第二层，派生后若照原 alpha 再铺一遍，两层叠加会把标题带
    // 压成明显更实的一块（暗色 k=0.38 时合成 0.62，亮色 k=0.63 时 0.86）。
    // 所以派生状态下按半强度铺，只保留"比正文亮一档"的层次差。
    Color headFill = c.deriveSurfaceFill(headBgSrc);
    if (headFill.a < 255) headFill = headFill.withAlpha(static_cast<uint8_t>((headFill.a * 127) / 255));
    const Color headBg = headFill;
    VisualState vs;
    if (!overlay) {
        c.fillRect(card, bodyFill);
    } else if (st.shape) {
        st.shape.call(c, card, vs);
    } else {
        if (c.caps().shadow && st.dialogShadowBlur > 0) {
            Canvas::ShadowSpec shadow;
            shadow.dx = static_cast<float>(dp(st.shadowDx));
            shadow.dy = static_cast<float>(dp(st.shadowDy));
            shadow.blur = static_cast<float>(dp(st.dialogShadowBlur));
            shadow.spread = static_cast<float>(dp(st.shadowPad));
            shadow.color = st.shadow;
            c.drawShadow(card, radius, shadow);
        } else {
            const Rect shadow = card.adjusted(-dp(st.shadowPad), -dp(st.shadowPad),
                                              dp(st.shadowPad), dp(st.shadowPad));
            c.fillRoundRect(Rect(shadow.x + dp(st.shadowDx), shadow.y + dp(st.shadowDy),
                                 shadow.w, shadow.h), radius + std::max(0, st.shadowPad), st.shadow);
        }
        c.fillRoundRect(card, radius, bodyFill);
        c.strokeRoundRect(card, radius, st.cardBorder, visualStroke(c, st.borderWidth));
    }

    {
        const Rect head = headerRect();
        const Rect cb = closeButtonRect();
        // 标题栏底带：浮层卡片按卡片圆角裁，无边框窗体直接铺满整宽。
        if (!st.shape && !head.isEmpty()) {
            if (overlay) {
                c.save();
                c.clipRoundRect(card, radius);
                c.fillRect(head, headBg);
                const int lineH = std::max(1, dp(1));
                if (st.headerLine.a > 0) c.fillRect(Rect(head.x, head.bottom() - lineH, head.w, lineH), st.headerLine);
                c.restore();
            } else {
                if (headBg.a > 0) c.fillRect(head, headBg);
                const int lineH = std::max(1, dp(1));
                if (st.headerLine.a > 0) c.fillRect(Rect(head.x, head.bottom() - lineH, head.w, lineH), st.headerLine);
            }
        }
        // 标题：左留白 10 + 图标槽 16 + 间距 8 = 34dp 起（PipeUI TitleBar 固定缩进，无图标也占位）
        c.setFont(titleFont(t));
        const int slotX = head.x + dp(kTitleLead);
        if (icon_) {
            const int iconSide = dp(kTitleIcon);
            const Rect iconDst(slotX, head.y + (head.h - iconSide) / 2, iconSide, iconSide);
            c.drawImage(icon_, Rect(0, 0, icon_->width, icon_->height), iconDst, 1.f, ImageQuality::Box);
        }
        const int titleLeft = slotX + dp(kTitleIcon) + dp(kTitleGap);
        const bool maximize = nativeHost_ && resizable_;
        if (maximize) {
            const int side = dp(10);
            Rect box(cb.x - (cb.w + side) / 2, cb.y + (cb.h - side) / 2, side, side);
            if (nativeHost_->isMaximized()) {
                c.strokeRoundRect(Rect(box.x + dp(2), box.y - dp(2), side, side), 0, t.textSecondary, 1);
                c.fillRect(box, headBg);
            }
            c.strokeRoundRect(box, 0, t.textPrimary, 1);
        }
        const int titleRight = cb.x - (maximize ? cb.w : 0) - dp(kTitleGap);
        const int titleW = std::max(1, titleRight - titleLeft);
        c.drawText(Rect(titleLeft, head.y, titleW, head.h), title_, st.titleText,
                   AlignLeft | AlignVCenter | TextEllipsis | TextClip);

        // 右上角关闭键（PipeUI TitleBarButton）：整格 hover 底 + 前景色 ×，常态无底只用次级色。
        if (closeHoverLevel_ > 0.f && cb.w > 0) {
            if (overlay) {
                c.save();
                c.clipRoundRect(card, radius);
                c.fillRect(cb, st.closeHoverBg.withAlpha(int(st.closeHoverBg.a * closeHoverLevel_)));
                c.restore();
            } else {
                c.fillRect(cb, st.closeHoverBg.withAlpha(int(st.closeHoverBg.a * closeHoverLevel_)));
            }
        }
        if (cb.w > 0) {
            const Color glyph = Color::lerp(st.closeGlyph, st.closeGlyphHover, closeHoverLevel_);
            const int gs = dp(kTitleGlyph);
            if (const PathRef x = iconPaintGeometry(IconId::Close, gs, 1.6f)) {
                c.fillPath(x, Point(cb.x + (cb.w - gs) / 2, cb.y + (cb.h - gs) / 2), glyph);
            }
        }
    }

    // 正文（自定义控件由子控件自己画）
    if (!content_ && !message_.empty()) {
        const Rect body = bodyRect();
        const int textHeight = messageHeight(body.w);
        const int offset = std::min(messageScroll_, std::max(0, textHeight - body.h));
        c.save();
        c.clipRect(body);
        c.setFont(bodyFont(t));
        // PipeUI 消息框正文用 WindowText（主文字色），不是次级灰。
        c.drawText(Rect(body.x, body.y - offset, body.w, std::max(body.h, textHeight)),
                   message_, st.text, AlignLeft | AlignTop | TextWordWrap | TextClip);
        c.restore();
    }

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
    } else if (e.button() == MouseButton::Left && nativeHost_ && headerRect().contains(e.pos())) {
        // 无边框窗体：拖标题栏移动窗口（与 PipeUI FramelessWindow 的 TitleBar 拖拽一致）
        if (resizable_ && e.pos().x >= closeButtonRect().x - closeButtonRect().w)
            nativeHost_->toggleMaximize();
        else nativeHost_->startDrag();
    }
    e.accept();
    return true;  // 模态：点在卡片外也只是吃掉，不穿透
}

void Dialog::leaveEvent() {
    if (!hoverClose_) return;
    hoverClose_ = false;
    anim::transition(this, closeHoverLevel_, 0.f, theme().motionFastMs, ease::outCubic());
    update(closeButtonRect());
}

bool Dialog::mouseMoveEvent(MouseEvent& e) {
    const bool hover = closeButtonRect().contains(e.pos());
    if (hover != hoverClose_) {
        hoverClose_ = hover;
        anim::transition(this, closeHoverLevel_, hover ? 1.f : 0.f, theme().motionFastMs, ease::outCubic());
        update(closeButtonRect());
    }
    e.accept();
    return true;
}

bool Dialog::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_PageDown || e.key() == Key_PageUp) {
        if (scrollMessage(e.key() == Key_PageDown ? bodyRect().h : -bodyRect().h)) {
            e.accept();
            return true;
        }
    }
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

bool Dialog::wheelEvent(MouseEvent& e) {
    if (!bodyRect().contains(e.pos()) || e.wheelDelta() == 0) return false;
    if (!scrollMessage(e.wheelDelta() > 0 ? -dp(44) : dp(44))) return false;
    e.accept();
    return true;
}

bool Dialog::animate(double dtMs) {
    const Motion& motion = closing_ ? style().leave : style().enter;
    const float step = motionEnabled() && motion.ms > 0
        ? static_cast<float>(dtMs) / static_cast<float>(motion.ms)
        : 1.f;
    visibility_ = std::clamp(visibility_ + step, 0.f, 1.f);
    const float value = std::clamp(motion.ease(visibility_), 0.f, 1.f);
    setOpacity(closing_ ? exitOpacity_ * (1.f - value) : value);
    if (visibility_ < 1.f) return true;
    setAnimated(false);
    if (closing_) {
        post([life = guard(), this] { if (life.alive()) finishClose(); });
    }
    return false;
}

// ---------------------------------------------------------------- 便捷入口

Dialog* showMessageDialog(Window* owner, const MessageDialogOptions& opt) {
    auto* d = new Dialog(owner, opt.title);
    d->setMessage(opt.message);
    d->addButton(opt.okText, ButtonVariant::Primary, {});
    bindLanguage(*d, [d, defaultTitle = opt.title == "提示", defaultButton = opt.okText == "知道了"] {
        if (defaultTitle) d->setTitle(tr("dialog.notice"));
        if (defaultButton) d->buttonAt(0)->setText(tr("dialog.gotIt"));
        d->notifyStyleChanged();
    });
    d->open(opt.presentation);
    return d;
}

Dialog* showConfirmDialog(Window* owner, const std::string& title, const std::string& message,
                          std::function<void()> onConfirm, const std::string& okText,
                          const std::string& cancelText) {
    return showConfirmDialog(owner, title, message, std::move(onConfirm), DialogPresentation::Overlay, okText, cancelText);
}

Dialog* showConfirmDialog(Window* owner, const std::string& title, const std::string& message,
                          std::function<void()> onConfirm, DialogPresentation presentation,
                          const std::string& okText, const std::string& cancelText) {
    auto* d = new Dialog(owner, title);
    d->setMessage(message);
    d->addButton(cancelText, ButtonVariant::Secondary, {});
    d->addButton(okText, ButtonVariant::Primary, std::move(onConfirm));
    bindLanguage(*d, [d, ok = okText == "确定", cancel = cancelText == "取消"] {
        if (cancel) d->buttonAt(0)->setText(tr("common.cancel"));
        if (ok) d->buttonAt(1)->setText(tr("common.ok"));
        d->notifyStyleChanged();
    });
    d->open(presentation);
    return d;
}

}  // namespace nui
