#include "nakedui/widgets/notification.h"

#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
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

constexpr float kNotificationMinScale = 0.86f;
constexpr float kNotificationStatusFillAlpha = 0.32f;
// 卡片整体（底色层 + 状态色层）合成后的不透明度，与 Toast 同档：留一点透感又保证可读。
constexpr float kNotificationCardOpacity = 0.95f;
constexpr int kNotificationDefaultMaxVisible = 3;
constexpr int kNotificationDefaultWidthDp = 340;
int g_nextNotificationId = 0;

float easeOutCubic(float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float inv = 1.f - t;
    return 1.f - inv * inv * inv;
}

bool isScreenPlacement(NotificationPlacement p) {
    return p == NotificationPlacement::ScreenTopRight ||
           p == NotificationPlacement::ScreenTopCenter ||
           p == NotificationPlacement::ScreenBottomRight;
}

bool isBottomPlacement(NotificationPlacement p) {
    return p == NotificationPlacement::ScreenBottomRight;
}

Color statusColor(const OverlayStyle& st, NotificationStatus s) {
    switch (s) {
    case NotificationStatus::Success:
        return st.toastSuccess;
    case NotificationStatus::Warning:
        return st.toastWarning;
    case NotificationStatus::Error:
        return st.toastError;
    default:
        return st.toastInfo;
    }
}

IconId statusIcon(NotificationStatus s) {
    switch (s) {
    case NotificationStatus::Success:
        return IconId::Success;
    case NotificationStatus::Warning:
    case NotificationStatus::Error:
        return IconId::Warning;
    default:
        return IconId::Info;
    }
}

FontSpec uiFont(const Theme& t, bool bold = false) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    f.bold = bold;
    return f;
}

// 顶层 Notification 宿主：不抢焦点、不弹外投影、不启用毛玻璃，
// 不响应 owner 的“点外部 → dismissAllPopups”请求（通知自己按时或按钮关闭）。
class NotificationPopupWindow : public PopupWindow {
public:
    NotificationPopupWindow(Window* owner, Widget* content)
        : PopupWindow(owner, content, false, false, false) {
        // 通知是纯提示层：不能拦 owner 主窗点击，否则通知在场时下面所有按钮都点不动。
        setPopupBlocksOwnerInput(false);
    }

protected:
    bool closeRequested() override { return false; }
};

struct NotificationItem {
    std::string id;
    std::string title;
    std::string body;
    NotificationStatus status = NotificationStatus::Info;
    NotificationPlacement placement = NotificationPlacement::ScreenTopRight;
    int widthDp = kNotificationDefaultWidthDp;
    int durationMs = 5000;
    bool closable = true;
    bool pauseOnHover = true;
    std::vector<NotificationAction> actions;

    int w = 0;
    int h = 0;
    int x = 0;
    float y = 0.f;
    float yFrom = 0.f;
    float yTo = 0.f;
    float moveT = 1.f;
    bool placed = false;

    // 量尺寸时算好的纵向排版，绘制与命中都复用同一组值
    int titleH = 0;
    int bodyH = 0;
    int bodyTop = 0;
    int actionsTop = 0;
    int blockH = 0;
    std::vector<int> actionWidths;

    float ageMs = 0.f;
    bool closing = false;
    float closeAge = 0.f;

    bool hovered = false;
    bool hoverClose = false;
    int hoverAction = -1;
    float closeLevel = 0;
    std::vector<float> actionLevels;
    bool pressedClose = false;
    int pressedAction = -1;

    int visualRev = 0;
    ImageRef img;
    int imgW = 0;
    int imgH = 0;
    int imgRev = -1;
    float imgScale = 0.f;
    Color imgStatus{};
    Color imgText{};
    Color imgText2{};
    Color imgAccent{};
    Color imgBorder{};
    FontSpec imgFont;
    bool imgBold = false;

    float alpha(const Motion& fadeIn, const Motion& fadeOut, float outMs) const {
        if (closing) {
            const float t = std::clamp(closeAge / std::max(1.f, outMs), 0.f, 1.f);
            return std::max(0.f, fadeOut.ease(1.f - t));
        }
        const float inMs = static_cast<float>(std::max(1, fadeIn.ms));
        if (ageMs < inMs) return fadeIn.ease(ageMs / inMs);
        if (durationMs > 0) {
            const float left = static_cast<float>(durationMs) - ageMs;
            if (left < outMs) return std::max(0.f, fadeOut.ease(left / outMs));
        }
        return 1.f;
    }

    float scale(const Motion& fadeIn, const Motion& fadeOut, float outMs) const {
        float s = 1.f;
        const float inMs = static_cast<float>(std::max(1, fadeIn.ms));
        if (ageMs < inMs) {
            const float t = std::clamp(ageMs / inMs, 0.f, 1.f);
            s = kNotificationMinScale + (1.f - kNotificationMinScale) * easeOutCubic(t);
        }
        if (closing) {
            const float t = std::clamp(closeAge / std::max(1.f, outMs), 0.f, 1.f);
            s = std::min(s, 1.f - (1.f - kNotificationMinScale) * easeOutCubic(t));
        } else if (durationMs > 0) {
            const float left = static_cast<float>(durationMs) - ageMs;
            if (left < outMs) {
                const float t = std::clamp(1.f - left / outMs, 0.f, 1.f);
                s = std::min(s, 1.f - (1.f - kNotificationMinScale) * easeOutCubic(t));
            }
        }
        return s;
    }

    bool expired(float outMs) const {
        if (closing) return closeAge >= outMs;
        return durationMs > 0 && ageMs >= static_cast<float>(durationMs);
    }
};

class NotificationHost final : public Widget {
public:
    NotificationHost(Window* w, bool topLevel) : Widget(nullptr), win_(w), topLevel_(topLevel) {
        winGuard_ = w ? w->guard() : Guard();
        setVisible(false);
        setAnimated(true);
        setCursor(CursorShape::Arrow);
    }

    bool isTopLevelHost() const { return topLevel_; }

    void setTopHost(PopupWindow* host) {
        topHost_ = host;
        if (topHost_) {
            topHost_->dpiChanged.connect(guard(), [this](float, float) {
                if (!win_ || items_.empty()) return;
                refreshLayout();
                syncHostWindow();
                update();
            });
        }
    }

    void setMaxVisible(int n) {
        maxVisible_ = std::max(1, n);
        while (static_cast<int>(items_.size()) > maxVisible_) {
            NotificationItem moved = std::move(items_.front());
            items_.erase(items_.begin());
            queued_.insert(queued_.begin(), std::move(moved));
        }
        promoteQueued();
        if (!items_.empty()) {
            refreshLayout();
            syncHostWindow();
            update();
        }
    }

    std::string push(NotificationOptions options) {
        if (options.id.empty()) options.id = "notification-" + std::to_string(++g_nextNotificationId);
        prepareAreas();
        // 同 id 替换 / 去重：可见项原位换内容并重新计时，排队项原位更新。
        for (NotificationItem& it : items_) {
            if (it.id == options.id) {
                applyOptions(it, options);
                it.closing = false;
                it.closeAge = 0.f;
                it.ageMs = 0.f;
                it.placed = false;
                refreshLayout();
                layoutItems(true);
                syncHostWindow();
                update();
                return it.id;
            }
        }
        for (NotificationItem& it : queued_) {
            if (it.id == options.id) {
                applyOptions(it, options);
                return it.id;
            }
        }
        NotificationItem it;
        applyOptions(it, options);
        const std::string id = it.id;
        if (static_cast<int>(items_.size()) < maxVisible_) {
            items_.push_back(std::move(it));
            refreshLayout();
            layoutItems(true);
            syncHostWindow();
            setVisible(true);
            setAnimated(true);
            update();
        } else {
            queued_.push_back(std::move(it));
        }
        return id;
    }

    void dismiss(const std::string& id, bool animated) {
        for (size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].id != id) continue;
            if (animated) {
                if (!items_[i].closing) {
                    items_[i].closing = true;
                    items_[i].closeAge = 0.f;
                    setAnimated(true);
                    update();
                }
            } else {
                items_.erase(items_.begin() + static_cast<long>(i));
                promoteQueued();
                refreshLayout();
                layoutItems(false);
                if (items_.empty()) hideHost();
                else syncHostWindow();
                update();
            }
            return;
        }
        for (size_t i = 0; i < queued_.size(); ++i) {
            if (queued_[i].id == id) {
                queued_.erase(queued_.begin() + static_cast<long>(i));
                return;
            }
        }
    }

    void dismissAll(bool animated) {
        queued_.clear();
        if (animated) {
            bool any = false;
            for (NotificationItem& it : items_) {
                if (!it.closing) {
                    it.closing = true;
                    it.closeAge = 0.f;
                    any = true;
                }
            }
            if (any) {
                setAnimated(true);
                update();
            }
        } else {
            items_.clear();
            hideHost();
            update();
        }
    }

    void clearImmediate() {
        items_.clear();
        queued_.clear();
        hideHost();
        update();
    }

    bool overlayAboveModal() const override { return true; }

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
        const float outMs = static_cast<float>(std::max(1, st.toastOut.ms));
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            NotificationItem& it = items_[static_cast<size_t>(i)];
            const float a = it.alpha(st.toastIn, st.toastOut, outMs);
            if (a <= 0.f) continue;
            const Rect card = cardRect(it);
            if (card.w <= 0 || card.h <= 0) continue;
            const float scale = it.scale(st.toastIn, st.toastOut, outMs);
            const bool scaled = scale < 0.9995f;
            if (scaled) {
                const int cx = card.x + card.w / 2;
                const int cy = card.y + card.h / 2;
                c.save();
                c.translate(cx, cy);
                c.scale(scale, scale);
                c.translate(-cx, -cy);
            }
            if (ImageRef img = ensureImage(it, t, st)) {
                c.drawImage(img, Rect(0, 0, img->width, img->height), card, a, ImageQuality::Bilinear);
            }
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
        const float inMs = static_cast<float>(std::max(1, st.toastIn.ms));
        for (NotificationItem& it : items_) {
            // 卡片按值存储，沿用宿主时钟，避免动画持有会被 vector 搬移的字段地址。
            const float step = motionEnabled() && theme().motionFastMs > 0 ? dt / theme().motionFastMs : 1.f;
            const auto advance = [&](float& value, bool on) {
                const float next = std::clamp(value + (on ? step : -step), 0.f, 1.f);
                if (next != value) { value = next; ++it.visualRev; }
            };
            advance(it.closeLevel, it.hoverClose);
            it.actionLevels.resize(it.actions.size());
            for (size_t i = 0; i < it.actions.size(); ++i) advance(it.actionLevels[i], it.hoverAction == int(i));
            // 悬停暂停倒计时；入场动画期间照常走完，避免卡片停在放大中途。
            const bool paused = it.pauseOnHover && it.hovered && !it.closing && it.ageMs >= inMs;
            if (!paused) it.ageMs += dt;
            if (it.closing) it.closeAge += dt;
            if (it.moveT < 1.f) {
                it.moveT = std::min(1.f, it.moveT + dt / moveMs);
                it.y = it.yFrom + (it.yTo - it.yFrom) * easeOutCubic(it.moveT);
            } else {
                it.y = it.yTo;
            }
        }
        const size_t oldCount = items_.size();
        items_.erase(std::remove_if(items_.begin(), items_.end(),
                                    [outMs](const NotificationItem& it) { return it.expired(outMs); }),
                     items_.end());
        const size_t afterErase = items_.size();
        promoteQueued();
        if (items_.empty()) {
            hoverIndex_ = -1;
            applyCursor(false);
            hideHost();
            update();
            return false;
        }
        if (items_.size() != oldCount || afterErase != oldCount) {
            refreshLayout();
            layoutItems(!areaChanged);
        } else if (areaChanged) {
            refreshLayout();
            layoutItems(false);
        }
        syncHostWindow();
        update();
        return true;
    }

    // ---- 鼠标：卡片/关闭/操作按钮命中；卡片外穿透 ----
    bool mouseMoveEvent(MouseEvent& e) override {
        const int idx = itemIndexAt(e.pos());
        bool hand = false;
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            NotificationItem& it = items_[static_cast<size_t>(i)];
            const bool hov = i == idx;
            if (it.hovered != hov) it.hovered = hov;
        }
        if (idx >= 0) {
            NotificationItem& it = items_[static_cast<size_t>(idx)];
            const Rect card = cardRect(it);
            const CardParts parts = computeParts(it, card);
            const bool onClose = parts.close.w > 0 && parts.close.contains(e.pos());
            const int onAction = actionIndexAt(parts, e.pos());
            if (onClose != it.hoverClose || onAction != it.hoverAction) {
                it.hoverClose = onClose;
                it.hoverAction = onAction;
                ++it.visualRev;
                update();
            }
            hand = onClose || onAction >= 0;
        }
        // 清掉离开卡片的 hover 视觉
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (i == idx) continue;
            NotificationItem& it = items_[static_cast<size_t>(i)];
            if (it.hoverClose || it.hoverAction >= 0) {
                it.hoverClose = false;
                it.hoverAction = -1;
                ++it.visualRev;
                update();
            }
        }
        applyCursor(hand);
        if (hoverIndex_ != idx) hoverIndex_ = idx;
        e.accept();
        return true;
    }

    bool mousePressEvent(MouseEvent& e) override {
        if (e.button() != MouseButton::Left) return false;
        const int idx = itemIndexAt(e.pos());
        if (idx < 0) return false;
        NotificationItem& it = items_[static_cast<size_t>(idx)];
        const CardParts parts = computeParts(it, cardRect(it));
        pressedId_ = it.id;
        it.pressedClose = parts.close.w > 0 && parts.close.contains(e.pos());
        it.pressedAction = parts.close.contains(e.pos()) ? -1 : actionIndexAt(parts, e.pos());
        if (it.pressedClose) it.pressedAction = -1;
        it.hoverClose = it.pressedClose;
        it.hoverAction = it.pressedAction;
        ++it.visualRev;
        update();
        e.accept();
        return true;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        if (pressedId_.empty()) return false;
        const std::string id = pressedId_;
        pressedId_.clear();
        int idx = -1;
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (items_[static_cast<size_t>(i)].id == id) {
                idx = i;
                break;
            }
        }
        std::function<void()> cb;
        if (idx >= 0) {
            NotificationItem& it = items_[static_cast<size_t>(idx)];
            const CardParts parts = computeParts(it, cardRect(it));
            const bool releasedClose = it.pressedClose && parts.close.w > 0 && parts.close.contains(e.pos());
            const int releasedAction =
                it.pressedAction >= 0 && actionIndexAt(parts, e.pos()) == it.pressedAction ? it.pressedAction : -1;
            const bool wasClose = it.pressedClose;
            it.pressedClose = false;
            it.pressedAction = -1;
            ++it.visualRev;
            if (releasedClose && wasClose) {
                if (!it.closing) {
                    it.closing = true;
                    it.closeAge = 0.f;
                    setAnimated(true);
                }
            } else if (releasedAction >= 0 && releasedAction < static_cast<int>(it.actions.size())) {
                cb = it.actions[static_cast<size_t>(releasedAction)].onClick;
            }
        }
        update();
        e.accept();
        // 回调里可能 dismiss/关闭 owner，触发后不再碰 this。
        if (cb) cb();
        return true;
    }

    void leaveEvent() override {
        pressedId_.clear();
        bool changed = false;
        for (NotificationItem& it : items_) {
            if (it.hovered || it.hoverClose || it.hoverAction >= 0) {
                it.hovered = false;
                it.hoverClose = false;
                it.hoverAction = -1;
                ++it.visualRev;
                changed = true;
            }
            it.pressedClose = false;
            it.pressedAction = -1;
        }
        applyCursor(false);
        if (changed) update();
    }

private:
    struct CardParts {
        Rect icon;
        Rect title;
        Rect body;
        Rect close;
        std::vector<Rect> actions;
    };

    void applyOptions(NotificationItem& it, NotificationOptions& options) {
        it.id = std::move(options.id);
        it.title = std::move(options.title);
        it.body = std::move(options.body);
        it.status = options.status;
        it.placement = options.placement;
        it.widthDp = options.widthDp > 0 ? options.widthDp : kNotificationDefaultWidthDp;
        it.durationMs = options.durationMs;
        it.closable = options.closable;
        it.pauseOnHover = options.pauseOnHover;
        it.actions = std::move(options.actions);
        it.visualRev++;
    }

    Rect cardRect(const NotificationItem& it) const {
        const int y = static_cast<int>(std::lround(it.y));
        return Rect(it.x - originX_, y - originY_, it.w, it.h);
    }

    CardParts computeParts(const NotificationItem& it, const Rect& card) const {
        CardParts parts;
        const int padX = dp(14);
        const int padY = dp(12);
        const int iconPx = dp(20);
        const int iconGap = dp(10);
        const int closePx = it.closable ? dp(20) : 0;
        const int closeGap = it.closable ? dp(6) : 0;
        const int contentLeft = padX + iconPx + iconGap;
        const int textW = std::max(1, card.w - contentLeft - padX - closePx - closeGap);
        parts.icon = Rect(card.x + padX, card.y + padY, iconPx, iconPx);
        if (it.closable) parts.close = Rect(card.x + card.w - padX - closePx, card.y + padY, closePx, closePx);
        parts.title = Rect(card.x + contentLeft, card.y + padY, textW, std::max(0, it.titleH));
        parts.body = Rect(card.x + contentLeft, card.y + it.bodyTop, textW, std::max(0, it.bodyH));
        const int actTop = card.y + it.actionsTop;
        const int gap = dp(8);
        int total = 0;
        for (int w : it.actionWidths) total += w + gap;
        if (!it.actionWidths.empty()) total -= gap;
        int ax = card.x + card.w - padX - total;
        parts.actions.reserve(it.actionWidths.size());
        for (int w : it.actionWidths) {
            parts.actions.emplace_back(ax, actTop, w, dp(26));
            ax += w + gap;
        }
        return parts;
    }

    int actionIndexAt(const CardParts& parts, const Point& p) const {
        for (int i = 0; i < static_cast<int>(parts.actions.size()); ++i) {
            if (parts.actions[static_cast<size_t>(i)].contains(p)) return i;
        }
        return -1;
    }

    int itemIndexAt(const Point& pos) const {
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

    void measureItem(NotificationItem& it, const Theme& t) {
        Window* w = liveWin();
        if (!w) return;
        const OverlayStyle& st = w->overlayStyle();
        const int sideInset = dp(isScreenPlacement(it.placement) ? 16 : 12);
        const int maskW = topLevel_ ? (isScreenPlacement(it.placement) ? screenArea_.w : windowArea_.w)
                                    : w->width();
        const int maxW = std::max(dp(180), maskW - sideInset * 2);
        it.w = std::clamp(dp(it.widthDp), std::min(dp(180), maxW), maxW);

        const int padX = dp(14);
        const int padY = dp(12);
        const int iconPx = dp(20);
        const int iconGap = dp(10);
        const int closePx = it.closable ? dp(20) : 0;
        const int closeGap = it.closable ? dp(6) : 0;
        const int contentLeft = padX + iconPx + iconGap;
        const int textW = std::max(1, it.w - contentLeft - padX - closePx - closeGap);
        const float s = scaleFactor();

        it.titleH = it.title.empty()
                        ? 0
                        : measureTextStandalone(it.title, uiFont(t, true), s, textW, TextWordWrap).h;
        it.bodyH = it.body.empty()
                       ? 0
                       : measureTextStandalone(it.body, uiFont(t, false), s, textW, TextWordWrap).h;
        const int gap = dp(4);
        const int textBlockH = it.titleH + (it.titleH > 0 && it.bodyH > 0 ? gap : 0) + it.bodyH;
        it.bodyTop = padY + it.titleH + (it.titleH > 0 && it.bodyH > 0 ? gap : 0);
        it.blockH = std::max(iconPx, textBlockH);

        const int actBtnH = dp(26);
        it.actionsTop = padY + it.blockH + (it.actions.empty() ? 0 : dp(10));
        it.actionWidths.clear();
        for (const NotificationAction& act : it.actions) {
            const int tw = measureTextStandalone(act.text, uiFont(t, false), s).w;
            it.actionWidths.push_back(tw + dp(20));
        }
        it.h = padY + it.blockH + (it.actions.empty() ? 0 : dp(10) + actBtnH) + padY;
        (void)st;
    }

    void refreshLayout() {
        Window* w = liveWin();
        if (!w) return;
        const Theme& t = theme();
        for (NotificationItem& it : items_) measureItem(it, t);
        if (queued_.empty()) return;
        for (NotificationItem& it : queued_) measureItem(it, t);
    }

    void promoteQueued() {
        bool promoted = false;
        while (!queued_.empty() && static_cast<int>(items_.size()) < maxVisible_) {
            NotificationItem it = std::move(queued_.front());
            queued_.erase(queued_.begin());
            it.ageMs = 0.f;
            it.closeAge = 0.f;
            it.closing = false;
            it.placed = false;
            it.hovered = it.hoverClose = false;
            it.hoverAction = it.pressedAction = -1;
            items_.push_back(std::move(it));
            promoted = true;
        }
        if (promoted) {
            setVisible(true);
            setAnimated(true);
        }
    }

    void layoutItems(bool animate) {
        if (!win_) return;
        const int gap = dp(8);
        const int sideInset = dp(12);
        const int screenInset = dp(16);
        const int slide = dp(10);
        const NotificationPlacement placements[] = {
            NotificationPlacement::ScreenTopRight,
            NotificationPlacement::ScreenTopCenter,
            NotificationPlacement::ScreenBottomRight,
            NotificationPlacement::WindowTopRight,
        };
        for (NotificationPlacement p : placements) {
            const bool screen = isScreenPlacement(p);
            const Rect a = topLevel_ ? (screen ? screenArea_ : windowArea_)
                                     : Rect(0, 0, windowArea_.w, windowArea_.h);
            if (a.isEmpty()) continue;
            const int inset = screen ? screenInset : sideInset;
            const int leftEdge = a.x + inset;
            const int rightEdge = a.right() - inset;
            const int topEdge = a.y + inset;
            const int bottomEdge = a.bottom() - inset;
            const bool bottom = isBottomPlacement(p);
            int cursor = bottom ? bottomEdge : topEdge;
            // 最新的一条贴锚点，旧条向远离锚点方向让位
            for (int i = static_cast<int>(items_.size()) - 1; i >= 0; --i) {
                NotificationItem& it = items_[static_cast<size_t>(i)];
                if (it.placement != p) continue;
                if (p == NotificationPlacement::ScreenTopCenter) {
                    it.x = std::max(leftEdge, a.x + (a.w - it.w) / 2);
                } else {
                    it.x = std::max(leftEdge, rightEdge - it.w);
                }
                int targetTop = 0;
                if (bottom) {
                    targetTop = cursor - it.h;
                    cursor = targetTop - gap;
                } else {
                    targetTop = cursor;
                    cursor = targetTop + it.h + gap;
                }
                // 防止小屏/多条时越出工作区
                targetTop = std::clamp(targetTop, a.y + inset, std::max(a.y + inset, a.bottom() - inset - it.h));
                if (!it.placed) {
                    it.placed = true;
                    it.yTo = static_cast<float>(targetTop);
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

    ImageRef ensureImage(NotificationItem& it, const Theme& t, const OverlayStyle& st) {
        const Color status = statusColor(st, it.status);
        const FontSpec font = uiFont(t, true);
        const float s = scaleFactor();
        const bool same = it.img && it.imgW == it.w && it.imgH == it.h && it.imgRev == it.visualRev &&
                          std::fabs(it.imgScale - s) < 1e-3f && it.imgStatus == status &&
                          it.imgText == t.textPrimary && it.imgText2 == t.textSecondary &&
                          it.imgAccent == t.accent && it.imgBorder == st.toastBorder &&
                          it.imgFont == font && it.imgBold == true;
        if (same) return it.img;
        it.imgW = it.w;
        it.imgH = it.h;
        it.imgRev = it.visualRev;
        it.imgScale = s;
        it.imgStatus = status;
        it.imgText = t.textPrimary;
        it.imgText2 = t.textSecondary;
        it.imgAccent = t.accent;
        it.imgBorder = st.toastBorder;
        it.imgFont = font;
        it.imgBold = true;
        it.img.reset();
        if (it.w <= 0 || it.h <= 0) return nullptr;

        auto image = std::make_shared<ImageData>();
        image->width = it.w;
        image->height = it.h;
        image->pixels.assign(static_cast<size_t>(it.w) * static_cast<size_t>(it.h), 0u);
        Surface surface = Surface::fromBuffer(image->pixels.data(), it.w, it.h, it.w, PixelFormat::BGRA8);
        DisplayList list;
        DisplayListCanvas canvas(list, surface.clip, s);
        paintCardContent(canvas, it, Rect(0, 0, it.w, it.h), t, st);
        textRenderer_.render(surface, list);
        it.img = image;
        return it.img;
    }

    void paintCardContent(Canvas& c, const NotificationItem& it, const Rect& card, const Theme& t,
                          const OverlayStyle& st) {
        const int radius = std::max(1, st.toastRadius);
        const Color status = statusColor(st, it.status);
        const Color statusFill(status.r, status.g, status.b,
                               static_cast<uint8_t>(std::lround(static_cast<float>(status.a) *
                                                               kNotificationStatusFillAlpha)));
        // 底色层 alpha 由合成目标反解：状态色层在上，A + B(1 - A) = kNotificationCardOpacity。
        const float tintAlpha = static_cast<float>(statusFill.a) / 255.0f;
        const float baseAlpha = tintAlpha >= kNotificationCardOpacity
                                    ? 1.0f
                                    : (kNotificationCardOpacity - tintAlpha) / (1.0f - tintAlpha);
        const Color cardBase =
            st.cardBg.withAlpha(static_cast<int>(std::lround(255.0f * std::clamp(baseAlpha, 0.f, 1.f))));
        // 卡片底 + 状态色语义层 + 边框；卡片内容全部画进同一张位图，动画期间整体缩放。
        if (st.toastShadow.a > 0) {
            const int pad = dp(st.shadowPad);
            c.fillRoundRect(Rect(card.x + dp(st.shadowDx), card.y + pad + dp(st.shadowDy),
                                 card.w, card.h),
                            radius + st.shadowPad, st.toastShadow);
        }
        c.fillRoundRect(card, radius, cardBase);
        c.fillRoundRect(card, radius, statusFill);
        c.strokeRoundRect(card, radius, st.toastBorder, std::max(1, visualStroke(c, st.borderWidth)));

        const CardParts parts = computeParts(it, card);
        // 状态图标
        if (PathRef glyph = iconGeometry(statusIcon(it.status), parts.icon.w, 1.6f)) {
            c.fillPath(glyph, Point(parts.icon.x, parts.icon.y), status);
        }
        // 标题
        if (!it.title.empty()) {
            c.setFont(uiFont(t, true));
            c.drawText(parts.title, it.title, t.textPrimary,
                       AlignLeft | AlignTop | TextWordWrap | TextClip);
        }
        // 正文
        if (!it.body.empty()) {
            c.setFont(uiFont(t, false));
            c.drawText(parts.body, it.body, t.textSecondary,
                       AlignLeft | AlignTop | TextWordWrap | TextClip);
        }
        // 关闭按钮
        if (parts.close.w > 0) {
            const float fade = motionEnabled() ? it.closeLevel : float(it.hoverClose);
            if (fade > 0.f || it.pressedClose) {
                c.fillRoundRect(parts.close, std::max(1, parts.close.w / 2),
                                it.pressedClose ? t.controlPressed : t.controlHover.withAlpha(int(fade * t.controlHover.a)));
            }
            if (PathRef x = iconGeometry(IconId::Close, parts.close.w - dp(8), 1.6f)) {
                c.fillPath(x, Point(parts.close.x + dp(4), parts.close.y + dp(4)),
                           Color::lerp(t.textSecondary, t.textPrimary, fade));
            }
        }
        // 操作按钮
        c.setFont(uiFont(t, false));
        for (int i = 0; i < static_cast<int>(it.actions.size()) && i < static_cast<int>(parts.actions.size()); ++i) {
            const NotificationAction& act = it.actions[static_cast<size_t>(i)];
            const Rect r = parts.actions[static_cast<size_t>(i)];
            const float hot = motionEnabled() && size_t(i) < it.actionLevels.size() ? it.actionLevels[i] : float(it.hoverAction == i);
            const bool down = it.pressedAction == i;
            if (act.primary) {
                const Color bg = down ? t.accentPressed : Color::lerp(t.accent, t.accentHover, hot);
                c.fillRoundRect(r, std::max(1, dp(4)), bg);
                c.drawText(r, act.text, t.textOnAccent, AlignHCenter | AlignVCenter | TextEllipsis);
            } else {
                if (hot || down) c.fillRoundRect(r, std::max(1, dp(4)), down ? t.controlPressed : t.controlHover.withAlpha(int(hot * t.controlHover.a)));
                c.strokeRoundRect(r, std::max(1, dp(4)), st.toastBorder, std::max(1, visualStroke(c, 1)));
                c.drawText(r, act.text, t.textPrimary, AlignHCenter | AlignVCenter | TextEllipsis);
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
            for (NotificationItem& it : items_) measureItem(it, theme());
            for (NotificationItem& it : queued_) measureItem(it, theme());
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
        const int pad = dp(10);
        int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
        for (const NotificationItem& it : items_) {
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

    void hideHost() {
        if (topHost_ && topHost_->guard().alive() && topHost_->isShown()) topHost_->Window::hide();
        setVisible(false);
        setAnimated(false);
    }

    Window* win_ = nullptr;
    Guard winGuard_;
    bool topLevel_ = false;
    PopupWindow* topHost_ = nullptr;
    Rect windowArea_;
    Rect screenArea_;
    int originX_ = 0;
    int originY_ = 0;
    int maxVisible_ = kNotificationDefaultMaxVisible;
    std::vector<NotificationItem> items_;
    std::vector<NotificationItem> queued_;
    std::string pressedId_;
    int hoverIndex_ = -1;
    bool handCursor_ = false;
    Renderer textRenderer_;
};

NotificationHost* hostFor(Window* w, bool topLevel) {
    if (!w) return nullptr;
    if (topLevel) {
        Window* root = w->isPopup() ? w->popupFamilyRoot() : w;
        if (!root) root = w;
        for (Window* p : root->popupWindows()) {
            auto* pw = dynamic_cast<PopupWindow*>(p);
            if (!pw) continue;
            auto* host = dynamic_cast<NotificationHost*>(pw->content());
            if (host && host->isTopLevelHost()) return host;
        }
        auto* host = new NotificationHost(w, true);
        auto* pw = new NotificationPopupWindow(root, host);
        pw->setPopupRadiusDp(0);
        host->setTopHost(pw);
        return host;
    }
    for (Widget* o : w->overlays()) {
        if (auto* host = dynamic_cast<NotificationHost*>(o)) {
            if (!host->isTopLevelHost()) return host;
        }
    }
    auto* host = new NotificationHost(w, false);
    host->setGeometry(w->rect());
    w->addOverlay(host, Window::OverlayPolicy::InputTransparent);
    return host;
}

std::vector<NotificationHost*> hostsFor(Window* w) {
    std::vector<NotificationHost*> out;
    if (!w) return out;
    for (Widget* o : w->overlays()) {
        if (auto* host = dynamic_cast<NotificationHost*>(o)) out.push_back(host);
    }
    Window* root = w->isPopup() ? w->popupFamilyRoot() : w;
    if (root) {
        for (Window* p : root->popupWindows()) {
            auto* pw = dynamic_cast<PopupWindow*>(p);
            if (!pw) continue;
            if (auto* host = dynamic_cast<NotificationHost*>(pw->content())) out.push_back(host);
        }
    }
    return out;
}

}  // namespace

std::string Notification::show(Window* owner, NotificationOptions options) {
    if (!owner) return {};
    if (options.title.empty() && options.body.empty()) return {};
    const bool topLevel = owner->usesTopLevelPopups() || isScreenPlacement(options.placement);
    NotificationHost* host = hostFor(owner, topLevel);
    if (!host) return {};
    if (!topLevel && owner->hasModalOverlay()) owner->raiseOverlay(host);
    return host->push(std::move(options));
}

void Notification::dismiss(Window* owner, const std::string& id, bool animated) {
    if (!owner || id.empty()) return;
    for (NotificationHost* host : hostsFor(owner)) host->dismiss(id, animated);
}

void Notification::dismissAll(Window* owner) {
    for (NotificationHost* host : hostsFor(owner)) host->dismissAll(true);
}

void Notification::setMaxVisible(Window* owner, int maxVisible) {
    for (NotificationHost* host : hostsFor(owner)) host->setMaxVisible(maxVisible);
}

}  // namespace nui