#include "nakedui/widgets/toast.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/popup_window.h"
#include "platform/platform.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <string>
#include <vector>

namespace nui {

namespace {

// 一条 Toast 的生命周期：淡入并放大 → 停留 → 淡出并缩小；手动关闭则立即走离场。
// 两段时长与曲线在 OverlayStyle 里（toastIn / toastOut）。
// 与 PipeUI 对齐：不再限制同时显示条数，新条插入时旧条平滑让位；
// 卡片自身（尤其是右上角关闭按钮）可接收点击，卡片以外的空白仍然穿透到下面。

constexpr float kToastMinScale = 0.86f;
constexpr float kToastStatusFillAlpha = 0.38f;
// 卡片整体（底色层 + 状态色层）合成后的不透明度：留一点透感，又不至于让背后的界面穿透到读不清。
constexpr float kToastCardOpacity = 0.95f;
constexpr int kToastDefaultWidthDp = 260;

float easeOutCubic(float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float inv = 1.f - t;
    return 1.f - inv * inv * inv;
}

struct ToastItem {
    std::string text;
    ToastKind kind = ToastKind::Info;
    ToastPlacement placement = ToastPlacement::TopCenter;
    int widthDp = 0;
    int heightDp = 0;
    int offsetX = 0;
    int offsetY = 0;
    int lifeMs = 2600;   // <= 0 表示常驻
    float closeLevel = 0.f;
    float ageMs = 0.f;
    int w = 0;
    int h = 0;
    int x = 0;
    // 垂直位置动画：y 是当前绘制位置，yFrom / yTo 是本轮让位缓动区间
    float y = 0.f;
    float yFrom = 0.f;
    float yTo = 0.f;
    float moveT = 1.f;
    bool placed = false;
    bool closing = false;
    float closeAge = 0.f;

    // 文本按最终尺寸预光栅成位图，动画期间只做整图缩放：
    // 如果每帧让文本按缩小后的矩形重新排版，换行/垂直居中会随像素取整逐帧跳，表现为文本抖动。
    ImageRef textImg;
    int textImgW = 0;
    int textImgH = 0;
    float textImgScale = 0.f;
    Color textImgColor{};
    FontSpec textImgFont;

    float alpha(const Motion& fadeIn, const Motion& fadeOut, float closeOutMs) const {
        if (closing) {
            const float outMs = std::max(1.f, closeOutMs);
            const float t = std::clamp(closeAge / outMs, 0.f, 1.f);
            // 与自然到期同一口径：剩余时间比例交给 fadeOut 曲线
            return std::max(0.f, fadeOut.ease(1.f - t));
        }
        const float inMs = static_cast<float>(std::max(1, fadeIn.ms));
        if (ageMs < inMs) return fadeIn.ease(ageMs / inMs);
        if (lifeMs > 0) {
            const float outMs = static_cast<float>(std::max(1, fadeOut.ms));
            const float left = static_cast<float>(lifeMs) - ageMs;
            if (left < outMs) return std::max(0.f, fadeOut.ease(left / outMs));
        }
        return 1.f;
    }
    // 缩放与淡入淡出一致：出现时从小放大到 1，离开（自然到期或手动关闭）时缩小到 kToastMinScale。
    float scale(const Motion& fadeIn, const Motion& fadeOut, float closeOutMs) const {
        float s = 1.f;
        const float inMs = static_cast<float>(std::max(1, fadeIn.ms));
        if (ageMs < inMs) {
            const float t = std::clamp(ageMs / inMs, 0.f, 1.f);
            s = kToastMinScale + (1.f - kToastMinScale) * easeOutCubic(t);
        }
        if (closing) {
            const float t = std::clamp(closeAge / std::max(1.f, closeOutMs), 0.f, 1.f);
            s = std::min(s, 1.f - (1.f - kToastMinScale) * easeOutCubic(t));
        } else if (lifeMs > 0) {
            const float outMs = static_cast<float>(std::max(1, fadeOut.ms));
            const float left = static_cast<float>(lifeMs) - ageMs;
            if (left < outMs) {
                const float t = std::clamp(1.f - left / outMs, 0.f, 1.f);
                s = std::min(s, 1.f - (1.f - kToastMinScale) * easeOutCubic(t));
            }
        }
        return s;
    }
    bool expired(float closeOutMs) const {
        if (closing) return closeAge >= closeOutMs;
        return lifeMs > 0 && ageMs >= static_cast<float>(lifeMs);
    }
};

bool isBottomPlacement(ToastPlacement p) {
    return p == ToastPlacement::BottomLeft || p == ToastPlacement::BottomCenter ||
           p == ToastPlacement::BottomRight || p == ToastPlacement::ScreenBottomLeft ||
           p == ToastPlacement::ScreenBottomCenter || p == ToastPlacement::ScreenBottomRight;
}

bool isScreenPlacement(ToastPlacement p) {
    return p == ToastPlacement::ScreenTopLeft || p == ToastPlacement::ScreenTopCenter ||
           p == ToastPlacement::ScreenTopRight || p == ToastPlacement::ScreenBottomLeft ||
           p == ToastPlacement::ScreenBottomCenter || p == ToastPlacement::ScreenBottomRight;
}

Color kindColor(const OverlayStyle& st, ToastKind k) {
    switch (k) {
    case ToastKind::Success:
        return st.toastSuccess;
    case ToastKind::Warning:
        return st.toastWarning;
    case ToastKind::Error:
        return st.toastError;
    default:
        return st.toastInfo;
    }
}

FontSpec toastFont(const Theme& t) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    return f;
}

// 顶层 Toast 宿主窗口：不抢焦点、不弹外投影（卡片自己画）、不启用毛玻璃，
// 并且不响应 owner 的“点外部/移动窗口 → dismissAllPopups”请求（Toast 自己按时间消失）。
class ToastPopupWindow : public PopupWindow {
public:
    ToastPopupWindow(Window* owner, Widget* content) : PopupWindow(owner, content, false, false, false) {
        // Toast 是纯提示层：不能拦 owner 主窗点击。
        setPopupBlocksOwnerInput(false);
    }

protected:
    bool closeRequested() override { return false; }
};

// 每个窗口一个宿主：Overlay 模式下是窗口的浮层，随窗口一起销毁；
// TopLevel 模式下作为独立 ToastPopupWindow 的内容控件，由 owner 的弹窗列表统一回收。
class ToastHost : public Widget {
public:
    ToastHost(Window* w, bool topLevel) : Widget(nullptr), win_(w), topLevel_(topLevel) {
        winGuard_ = w ? w->guard() : Guard();
        setVisible(false);
        setAnimated(true);
        setCursor(CursorShape::Arrow);
    }

    bool isTopLevelHost() const { return topLevel_; }
    void setTopHost(PopupWindow* host) {
        topHost_ = host;
        if (topHost_) {
            // 顶层弹窗跨到不同 DPI 显示器 / 系统缩放变化时，按新 scale 重新量尺寸并重排。
            topHost_->dpiChanged.connect(guard(), [this](float, float) {
                if (!win_ || items_.empty()) return;
                measure();
                layoutItems(false);
                syncHostWindow();
                update();
            });
        }
    }

    void push(const std::string& text, ToastKind kind, const ToastOptions& options) {
        prepareAreas();
        ToastItem it;
        it.text = text;
        it.kind = kind;
        it.placement = options.placement;
        it.widthDp = options.widthDp;
        it.heightDp = options.heightDp;
        it.offsetX = options.offsetX;
        it.offsetY = options.offsetY;
        it.lifeMs = options.durationMs;
        items_.push_back(std::move(it));
        measure();
        layoutItems(true);
        syncHostWindow();
        setVisible(true);
        setAnimated(true);
        update();
    }

    void clearAll() {
        items_.clear();
        hoverClose_ = -1;
        pressedOnCard_ = false;
        applyCursor(false);
        if (topHost_ && topHost_->guard().alive() && topHost_->isShown()) topHost_->Window::hide();
        setVisible(false);
        setAnimated(false);
        update();
    }

    // 提示层：对话框（模态）开着的时候也要画在遮罩之上
    bool overlayAboveModal() const override { return true; }

    // InputTransparent 策略下只让卡片区域命中：点关闭按钮/卡片本体由本宿主处理，
    // 卡片外仍然原样穿透到主界面（与 PipeUI ToastLayer 的 mask 语义一致）。
    bool overlayPointerHit(const Point& local) const override {
        for (int i = static_cast<int>(items_.size()) - 1; i >= 0; --i) {
            if (cardRect(items_[static_cast<size_t>(i)]).contains(local)) return true;
        }
        return false;
    }

    void paint(Canvas& c) override {
        Window* w = liveWin();
        if (!w) return;
        const Theme& t = theme();
        const OverlayStyle& st = w->overlayStyle();
        const int radius = std::max(1, st.toastRadius);
        const float outMs = static_cast<float>(std::max(1, st.toastOut.ms));
        const int closeExtent = closeExtentPx();
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            ToastItem& it = items_[static_cast<size_t>(i)];
            const float a = it.alpha(st.toastIn, st.toastOut, outMs);
            if (a <= 0.f) continue;
            const Rect card = cardRect(it);
            const float scale = it.scale(st.toastIn, st.toastOut, outMs);
            const bool scaled = scale < 0.9995f;

            auto fade = [a](Color col) {
                col.a = static_cast<uint8_t>(static_cast<float>(col.a) * a);
                return col;
            };
            const Color status = kindColor(st, it.kind);
            Color statusFill = status;
            statusFill.a = static_cast<uint8_t>(std::lround(static_cast<float>(status.a) * kToastStatusFillAlpha));
            // 底色层 alpha 由合成目标反解：状态色层在上，A + B(1 - A) = kToastCardOpacity。
            // 这样两层叠完正好 95%，不是"底色 95% 再加上状态色"的 97%。
            const float tintAlpha = static_cast<float>(statusFill.a) / 255.0f;
            const float baseAlpha = tintAlpha >= kToastCardOpacity
                                        ? 1.0f
                                        : (kToastCardOpacity - tintAlpha) / (1.0f - tintAlpha);
            const Color cardBase =
                st.cardBg.withAlpha(static_cast<int>(std::lround(255.0f * std::clamp(baseAlpha, 0.f, 1.f))));

            // 缩放围绕卡片中心：小→大出现，大→小消失；文字/图标/关闭按钮一起缩放。
            if (scaled) {
                const int cx = card.x + card.w / 2;
                const int cy = card.y + card.h / 2;
                c.save();
                c.translate(cx, cy);
                c.scale(scale, scale);
                c.translate(-cx, -cy);
            }
            VisualState vs;
            if (st.shape) {
                st.shape.call(c, card, vs);
            } else {
                // 硬阴影：错位半透明圆角块（软件光栅没有模糊）。默认 alpha=0，不画
                if (st.toastShadow.a > 0) {
                    c.fillRoundRect(Rect(card.x - dp(st.shadowPad) + dp(st.shadowDx),
                                         card.y + dp(st.shadowPad) + dp(st.shadowDy),
                                         card.w + dp(st.shadowPad) * 2, card.h + dp(st.shadowPad) * 2),
                                    radius + st.shadowPad, fade(st.toastShadow));
                }
                // 底色：先铺卡片底，再叠语义色。两层合成后约 95% 不透明（kToastCardOpacity），
                // 状态色只负责"这是哪类提示"，底色负责可读性，同时保留一点透感。
                c.fillRoundRect(card, radius, fade(cardBase));
                c.fillRoundRect(card, radius, fade(statusFill));
                c.strokeRoundRect(card, radius, fade(st.toastBorder),
                                  std::max(1, visualStroke(c, st.borderWidth)));
            }

            // 左侧类型竖条
            const Rect stripe(card.x + dp(3), card.y + dp(st.toastStripeInset),
                              std::max(2, dp(st.toastStripe)),
                              std::max(1, card.h - dp(st.toastStripeInset) * 2));
            const int stripeR = std::max(1, visualLogicalRadiusForPx(std::max(1, stripe.w / 2), c.scaleFactor()));
            c.fillRoundRect(stripe, stripeR, fade(status));

            // 文本区：右侧给关闭按钮留位，避免长文本压到叉号上。
            // 文本先按卡片最终尺寸排版并光栅成位图，动画里跟卡片一起整图缩放：
            // 不再每帧按缩小后的矩形重排文字，换行与垂直居中不会逐帧跳动。
            const int textLeft = card.x + dp(14);
            const int textW = std::max(1, card.w - dp(14) - closeExtent - dp(10));
            const Rect textRect(textLeft, card.y, textW, card.h);
            const ImageRef textImg = ensureTextImage(it, t, st, textW, card.h);
            if (textImg) {
                const float textAlpha = a * (static_cast<float>(st.text.a) / 255.f);
                if (textAlpha > 0.f) {
                    c.drawImage(textImg, Rect(0, 0, textImg->width, textImg->height), textRect, textAlpha,
                                ImageQuality::Bilinear);
                }
            }

            // 关闭按钮（右上/垂直居中）：hover 时补一圈淡底，点按后走淡出移除。
            const Rect cr = closeRectFor(card);
            const float closeLevel = motionEnabled() ? it.closeLevel : float(i == hoverClose_);
            if (closeLevel > 0 && cr.w > 0) {
                c.fillRoundRect(cr, std::max(1, cr.w / 2), fade(Color(st.text.r, st.text.g, st.text.b, int(34 * closeLevel))));
            }
            if (cr.w > 0) {
                const int inset = std::max(dp(5), cr.w / 4);
                const int lw = std::max(1, visualStroke(c, 1));
                const Color xc = fade(st.text);
                c.drawLine(Point(cr.x + inset, cr.y + inset), Point(cr.right() - inset, cr.bottom() - inset), xc, lw);
                c.drawLine(Point(cr.right() - inset, cr.y + inset), Point(cr.x + inset, cr.bottom() - inset), xc, lw);
            }

            if (st.decor) st.decor.call(c, card, vs);
            if (scaled) c.restore();
        }
    }

    bool animate(double dtMs) override {
        Window* w = liveWin();
        if (!w) return false;
        const Rect oldWindowArea = windowArea_;
        const Rect oldScreenArea = screenArea_;
        prepareAreas();
        const bool areaChanged = oldWindowArea != windowArea_ || oldScreenArea != screenArea_;
        const OverlayStyle& st = w->overlayStyle();
        const float dt = static_cast<float>(std::max(0.0, dtMs));
        const float outMs = static_cast<float>(std::max(1, st.toastOut.ms));
        const float moveMs = static_cast<float>(std::max(120, st.toastIn.ms + 60));
        const float hoverStep = motionEnabled() && theme().motionFastMs > 0 ? dt / theme().motionFastMs : 1.f;
        int index = 0;
        for (ToastItem& it : items_) {
            it.closeLevel = std::clamp(it.closeLevel + (index++ == hoverClose_ ? hoverStep : -hoverStep), 0.f, 1.f);
            it.ageMs += dt;
            if (it.closing) it.closeAge += dt;
            if (it.moveT < 1.f) {
                it.moveT = std::min(1.f, it.moveT + dt / moveMs);
                it.y = it.yFrom + (it.yTo - it.yFrom) * easeOutCubic(it.moveT);
            } else {
                it.y = it.yTo;
            }
        }
        const int oldHover = hoverClose_;
        const size_t oldCount = items_.size();
        items_.erase(std::remove_if(items_.begin(), items_.end(),
                                    [outMs](const ToastItem& it) { return it.expired(outMs); }),
                     items_.end());
        if (hoverClose_ >= static_cast<int>(items_.size())) hoverClose_ = -1;
        if (oldHover != hoverClose_) applyCursor(hoverClose_ >= 0);
        if (items_.empty()) {
            hoverClose_ = -1;
            pressedOnCard_ = false;
            applyCursor(false);
            if (topHost_ && topHost_->guard().alive() && topHost_->isShown()) topHost_->Window::hide();
            setVisible(false);
            setAnimated(false);
            update();
            return false;
        }
        if (items_.size() != oldCount) {
            measure();
            layoutItems(!areaChanged);
        } else if (areaChanged) {
            measure();
            layoutItems(false);
        }
        syncHostWindow();
        update();
        return true;
    }

    // ---- 鼠标：卡片区域命中，关闭按钮点按关闭 ----
    bool mouseMoveEvent(MouseEvent& e) override {
        const int idx = itemAt(e.pos());
        const bool onClose = idx >= 0 && closeRectFor(cardRect(items_[static_cast<size_t>(idx)])).contains(e.pos());
        const int newHover = onClose ? idx : -1;
        applyCursor(onClose);
        if (newHover != hoverClose_) {
            hoverClose_ = newHover;
            update();
        }
        e.accept();
        return true;
    }

    bool mousePressEvent(MouseEvent& e) override {
        if (e.button() != MouseButton::Left) return false;
        const int idx = itemAt(e.pos());
        if (idx < 0) return false;
        pressedOnCard_ = true;
        const Rect cr = closeRectFor(cardRect(items_[static_cast<size_t>(idx)]));
        if (cr.contains(e.pos())) {
            ToastItem& it = items_[static_cast<size_t>(idx)];
            if (!it.closing) {
                it.closing = true;
                it.closeAge = 0.f;
                hoverClose_ = -1;
                applyCursor(false);
                setAnimated(true);
                update();
            }
        }
        e.accept();
        return true;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        if (!pressedOnCard_) return false;
        pressedOnCard_ = false;
        e.accept();
        return true;
    }

    void leaveEvent() override {
        pressedOnCard_ = false;
        if (hoverClose_ != -1) {
            hoverClose_ = -1;
            applyCursor(false);
            update();
        }
    }

private:
    ImageRef ensureTextImage(ToastItem& it, const Theme& t, const OverlayStyle& st, int w, int h) {
        const FontSpec font = toastFont(t);
        const Color col = st.text;
        const float s = scaleFactor();
        const bool same = it.textImg && it.textImgW == w && it.textImgH == h &&
                          std::fabs(it.textImgScale - s) < 1e-3f && it.textImgColor.r == col.r &&
                          it.textImgColor.g == col.g && it.textImgColor.b == col.b &&
                          it.textImgColor.a == col.a && it.textImgFont == font;
        if (same) return it.textImg;
        it.textImgW = w;
        it.textImgH = h;
        it.textImgScale = s;
        it.textImgColor = col;
        it.textImgFont = font;
        it.textImg.reset();
        if (w <= 0 || h <= 0) return nullptr;

        auto img = std::make_shared<ImageData>();
        img->width = w;
        img->height = h;
        img->pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
        Surface surface = Surface::fromBuffer(img->pixels.data(), w, h, w, PixelFormat::BGRA8);
        DisplayList list;
        DisplayListCanvas canvas(list, surface.clip, s);
        canvas.setFont(font);
        canvas.drawText(Rect(0, 0, w, h), it.text, Color(col.r, col.g, col.b, 255),
                        AlignLeft | AlignVCenter | TextWordWrap | TextClip);
        textRenderer_.render(surface, list);
        it.textImg = img;
        return it.textImg;
    }

    Rect cardRect(const ToastItem& it) const {
        const int y = static_cast<int>(std::lround(it.y));
        return Rect(it.x - originX_, y - originY_, it.w, it.h);
    }

    int closeExtentPx() const { return dp(20); }

    Rect closeRectFor(const Rect& card) const {
        const int ce = closeExtentPx();
        if (card.w < ce + dp(12) || card.h < ce) return Rect();
        return Rect(card.right() - dp(6) - ce, card.y + (card.h - ce) / 2, ce, ce);
    }

    int itemAt(const Point& pos) const {
        for (int i = static_cast<int>(items_.size()) - 1; i >= 0; --i) {
            if (cardRect(items_[static_cast<size_t>(i)]).contains(pos)) return i;
        }
        return -1;
    }

    void applyCursor(bool hand) {
        if (handCursor_ == hand) return;
        handCursor_ = hand;
        setCursor(hand ? CursorShape::Hand : CursorShape::Arrow);
    }

    // 按弹出锚点分组堆叠：顶部三个位置向下排，底部三个位置向上排；
    // 每个位置内部最新一条贴锚点，旧条目随新条目插入平滑让位。
    void layoutItems(bool animate) {
        if (!win_) return;
        const OverlayStyle& st = win_->overlayStyle();
        const int gap = dp(st.toastGap);
        const int inset = dp(std::max(0, st.toastGap) * 2);
        const int sideInset = dp(12);
        const int slide = dp(10);
        const ToastPlacement placements[] = {
            ToastPlacement::TopLeft, ToastPlacement::TopCenter, ToastPlacement::TopRight,
            ToastPlacement::BottomLeft, ToastPlacement::BottomCenter, ToastPlacement::BottomRight,
            ToastPlacement::ScreenTopLeft, ToastPlacement::ScreenTopCenter, ToastPlacement::ScreenTopRight,
            ToastPlacement::ScreenBottomLeft, ToastPlacement::ScreenBottomCenter,
            ToastPlacement::ScreenBottomRight,
        };
        for (ToastPlacement p : placements) {
            // overlay 模式坐标即宿主客户区；顶层模式中窗口相对位置用 owner 客户区的全局矩形，
            // Screen* 位置用 owner 所在显示器工作区的全局矩形。
            const Rect a = topLevel_ ? (isScreenPlacement(p) ? screenArea_ : windowArea_)
                                     : Rect(0, 0, windowArea_.w, windowArea_.h);
            if (a.isEmpty()) continue;
            const bool bottom = isBottomPlacement(p);
            const int leftEdge = a.x + sideInset;
            const int rightEdge = a.right() - sideInset;
            const int topEdge = a.y + inset;
            const int bottomEdge = a.bottom() - inset;
            int cursor = bottom ? bottomEdge : topEdge;
            for (int i = static_cast<int>(items_.size()) - 1; i >= 0; --i) {
                ToastItem& it = items_[static_cast<size_t>(i)];
                if (it.placement != p) continue;
                switch (p) {
                case ToastPlacement::TopLeft:
                case ToastPlacement::BottomLeft:
                case ToastPlacement::ScreenTopLeft:
                case ToastPlacement::ScreenBottomLeft:
                    it.x = leftEdge + dp(it.offsetX);
                    break;
                case ToastPlacement::TopRight:
                case ToastPlacement::BottomRight:
                case ToastPlacement::ScreenTopRight:
                case ToastPlacement::ScreenBottomRight:
                    it.x = std::max(leftEdge, rightEdge - it.w + dp(it.offsetX));
                    break;
                default:
                    it.x = std::max(leftEdge, a.x + (a.w - it.w) / 2 + dp(it.offsetX));
                    break;
                }
                int targetTop = 0;
                if (bottom) {
                    targetTop = cursor + dp(it.offsetY) - it.h;
                    cursor = targetTop - gap;
                } else {
                    targetTop = cursor + dp(it.offsetY);
                    cursor = targetTop + it.h + gap;
                }
                if (!it.placed) {
                    it.placed = true;
                    it.yTo = static_cast<float>(targetTop);
                    // 顶部从上方轻微下滑，底部从下方轻微上滑，和入场时长同节奏
                    it.yFrom = animate ? static_cast<float>(bottom ? targetTop + slide : targetTop - slide)
                                       : it.yTo;
                    it.moveT = animate ? 0.f : 1.f;
                    it.y = it.yFrom;
                } else if (std::fabs(it.yTo - static_cast<float>(targetTop)) > 0.01f) {
                    it.yFrom = it.y;
                    it.yTo = static_cast<float>(targetTop);
                    it.moveT = animate ? 0.f : 1.f;
                    if (!animate) it.y = it.yTo;
                } else if (!animate) {
                    it.y = it.yTo;
                }
            }
        }
    }

    void measure() {
        Window* w = liveWin();
        if (!w) return;
        const int closeExtent = closeExtentPx();
        const int chrome = dp(14) + closeExtent + dp(10);  // 左留白 + 关闭按钮 + 右留白
        const int sideInset = dp(12);
        // 窗口内浮层按 owner 客户区夹宽；顶层形态按所在显示器工作区夹宽（可超出 owner 窗口）。
        const int limitW = (topLevel_ && screenArea_.w > 0) ? screenArea_.w : w->width();
        const int fixedMaxW = std::max(dp(60), limitW - sideInset * 2);
        const int autoMaxW = std::min(std::max(dp(kToastDefaultWidthDp), limitW - dp(96)),
                                      std::max(dp(60), limitW - sideInset * 2));
        const int autoMinW = std::min(dp(kToastDefaultWidthDp), autoMaxW);
        const int minFixedH = dp(24);
        for (ToastItem& it : items_) {
            if (it.widthDp > 0) {
                it.w = std::clamp(dp(it.widthDp), dp(60), fixedMaxW);
                const Size m = measureTextStandalone(it.text, toastFont(theme()), scaleFactor(),
                                                     std::max(1, it.w - chrome), TextWordWrap);
                it.h = it.heightDp > 0 ? std::max(minFixedH, dp(it.heightDp))
                                       : std::max(dp(40), m.h + dp(20));
            } else {
                const Size m = measureTextStandalone(it.text, toastFont(theme()), scaleFactor(),
                                                     std::max(1, autoMaxW - chrome), TextWordWrap);
                it.w = std::min(autoMaxW, std::max(autoMinW, m.w + chrome));
                it.h = it.heightDp > 0 ? std::max(minFixedH, dp(it.heightDp))
                                       : std::max(dp(40), m.h + dp(20));
            }
        }
    }

    Window* liveWin() const { return (win_ && winGuard_.alive()) ? win_ : nullptr; }

    void prepareAreas() {
        Window* w = liveWin();
        if (!w) return;
        if (!topLevel_) {
            originX_ = 0;
            originY_ = 0;
            windowArea_ = Rect(0, 0, w->width(), w->height());
            screenArea_ = windowArea_;
            return;
        }
        const Point org = w->screenOrigin();
        const int ww = w->width();
        const int wh = w->height();
        windowArea_ = Rect(org.x, org.y, ww, wh);
        const int si = detail::platformScreenIndexAtPoint(org.x + ww / 2, org.y + wh / 2);
        if (topHost_ && topHost_->guard().alive()) {
            const float targetScale = detail::platformScreenScale(si);
            if (targetScale > 0.f) topHost_->setPopupScaleFactor(targetScale);
        }
        Rect work = detail::platformScreenWorkRect(si);
        if (work.isEmpty()) work = detail::platformScreenRect(si);
        if (work.isEmpty()) work = windowArea_;
        screenArea_ = work;
    }

    // 同步宿主几何：Overlay 铺满 owner 客户区；TopLevel 只围住当前可见卡片（紧贴内容，
    // 避免整屏分层窗口每帧上传），卡片全局坐标减去宿主左上角后再绘制/命中。
    void syncHostWindow() {
        Window* w = liveWin();
        if (!w) return;
        if (!topLevel_) {
            const Rect client = w->rect();
            if (geometry() != client) setGeometry(client);
            return;
        }
        if (!topHost_ || !topHost_->guard().alive()) return;
        if (items_.empty()) {
            if (topHost_->isShown()) topHost_->Window::hide();
            return;
        }
        const OverlayStyle& st = w->overlayStyle();
        const int pad = dp(std::max(8, st.toastShadow.a > 0 ? st.shadowPad + 6 : 8));
        int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
        for (const ToastItem& it : items_) {
            const int gx = it.x;
            const int gy = static_cast<int>(std::lround(it.y));
            minX = std::min(minX, gx);
            minY = std::min(minY, gy);
            maxX = std::max(maxX, gx + it.w);
            maxY = std::max(maxY, gy + it.h);
        }
        minX -= pad;
        minY -= pad;
        maxX += pad;
        maxY += pad;
        originX_ = minX;
        originY_ = minY;
        const Rect g(minX, minY, std::max(1, maxX - minX), std::max(1, maxY - minY));
        const Rect local(0, 0, g.w, g.h);
        if (geometry() != local) setGeometry(local);
        if (topHost_->geometry() != g) topHost_->setGeometry(g);
        if (!topHost_->isShown()) topHost_->Window::show();
    }

    Window* win_ = nullptr;
    Guard winGuard_;
    bool topLevel_ = false;
    PopupWindow* topHost_ = nullptr;
    Rect windowArea_;
    Rect screenArea_;
    int originX_ = 0;
    int originY_ = 0;
    std::vector<ToastItem> items_;
    int hoverClose_ = -1;
    bool pressedOnCard_ = false;
    bool handCursor_ = false;
    Renderer textRenderer_;
};

ToastHost* hostFor(Window* w, bool topLevel) {
    if (!w) return nullptr;
    if (topLevel) {
        Window* root = w->isPopup() ? w->popupFamilyRoot() : w;
        if (!root) root = w;
        for (Window* p : root->popupWindows()) {
            auto* pw = dynamic_cast<PopupWindow*>(p);
            if (!pw) continue;
            auto* host = dynamic_cast<ToastHost*>(pw->content());
            if (host && host->isTopLevelHost()) return host;
        }
        auto* host = new ToastHost(w, true);
        auto* pw = new ToastPopupWindow(root, host);
        pw->setPopupRadiusDp(0);   // 顶层宿主只做透明承载，卡片圆角由 Toast 自己画
        host->setTopHost(pw);
        return host;
    }
    for (Widget* o : w->overlays()) {
        if (auto* host = dynamic_cast<ToastHost*>(o)) {
            if (!host->isTopLevelHost()) return host;
        }
    }
    auto* host = new ToastHost(w, false);
    host->setGeometry(w->rect());
    // InputTransparent：卡片外鼠标穿过，点得到下面的控件；也不抢焦点。
    // 卡片自身通过 overlayPointerHit() 局部接管命中（关闭按钮 / 不穿透）。
    w->addOverlay(host, Window::OverlayPolicy::InputTransparent);
    return host;
}

}  // namespace

// ---------------------------------------------------------------- 对外入口

void Toast::show(Window* w, const std::string& text, ToastKind kind, int durationMs) {
    ToastOptions options;
    options.durationMs = durationMs;
    show(w, text, kind, options);
}

void Toast::show(Window* w, const std::string& text, const ToastOptions& options) {
    show(w, text, ToastKind::Info, options);
}

void Toast::show(Window* w, const std::string& text, ToastKind kind, const ToastOptions& options) {
    if (!w || text.empty()) return;
    // 窗口模式切到 TopLevel 时全部 Toast 走独立顶层窗口；Screen* 位置本质上需要越过
    // owner 窗口边界，因此即使处于 Overlay 模式也自动改用顶层宿主。
    const bool topLevel = w->usesTopLevelPopups() || isScreenPlacement(options.placement);
    ToastHost* host = hostFor(w, topLevel);
    if (!host) return;
    // 模态期间照常提示，但要抬到遮罩之上：
    // 浮层链的顺序就是绘制顺序，老宿主还压在 scrim 底下，会被整块盖掉。
    // 只挪位置、不改策略 —— 宿主始终是 InputTransparent，卡片外仍然点得到下面的对话框。
    if (!topLevel && w->hasModalOverlay()) w->raiseOverlay(host);
    host->push(text, kind, options);
}

void Toast::success(Window* w, const std::string& text, int durationMs) {
    ToastOptions options;
    options.durationMs = durationMs;
    success(w, text, options);
}

void Toast::success(Window* w, const std::string& text, const ToastOptions& options) {
    show(w, text, ToastKind::Success, options);
}

void Toast::warning(Window* w, const std::string& text, int durationMs) {
    ToastOptions options;
    options.durationMs = durationMs;
    warning(w, text, options);
}

void Toast::warning(Window* w, const std::string& text, const ToastOptions& options) {
    show(w, text, ToastKind::Warning, options);
}

void Toast::error(Window* w, const std::string& text, int durationMs) {
    ToastOptions options;
    options.durationMs = durationMs;
    error(w, text, options);
}

void Toast::error(Window* w, const std::string& text, const ToastOptions& options) {
    show(w, text, ToastKind::Error, options);
}

void Toast::clear(Window* w) {
    if (!w) return;
    for (Widget* o : w->overlays()) {
        if (auto* host = dynamic_cast<ToastHost*>(o)) host->clearAll();
    }
    Window* root = w->isPopup() ? w->popupFamilyRoot() : w;
    if (root) {
        for (Window* p : root->popupWindows()) {
            auto* pw = dynamic_cast<PopupWindow*>(p);
            if (!pw) continue;
            if (auto* host = dynamic_cast<ToastHost*>(pw->content())) host->clearAll();
        }
    }
}

}  // namespace nui