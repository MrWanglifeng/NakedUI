#include "nakedui/widgets/toast.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <string>
#include <vector>

namespace nui {

namespace {

// 一条 Toast 的生命周期：淡入 120ms → 停留 → 淡出 180ms
constexpr float kFadeInMs = 120.f;
constexpr float kFadeOutMs = 180.f;
constexpr int kMaxVisible = 4;

struct ToastItem {
    std::string text;
    ToastKind kind = ToastKind::Info;
    int lifeMs = 2600;   // <= 0 表示常驻
    float ageMs = 0.f;
    int w = 0;
    int h = 0;

    float alpha() const {
        if (ageMs < kFadeInMs) return ageMs / kFadeInMs;
        if (lifeMs > 0) {
            const float left = static_cast<float>(lifeMs) - ageMs;
            if (left < kFadeOutMs) return std::max(0.f, left / kFadeOutMs);
        }
        return 1.f;
    }
    bool expired() const { return lifeMs > 0 && ageMs >= static_cast<float>(lifeMs); }
};

Color kindColor(const Theme& t, ToastKind k) {
    switch (k) {
    case ToastKind::Success:
        return t.success;
    case ToastKind::Warning:
        return t.warning;
    case ToastKind::Error:
        return t.danger;
    default:
        return t.accent;
    }
}

FontSpec toastFont(const Theme& t) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    return f;
}

// 每个窗口一个宿主：宿主是窗口的浮层（InputTransparent），随窗口一起销毁。
// 不做全局登记表 —— 窗口析构后表里就是野指针，而"在窗口的浮层里找"永远安全。
class ToastHost : public Widget {
public:
    explicit ToastHost(Window* w) : Widget(nullptr), win_(w) {
        setVisible(false);
        setAnimated(true);
        setCursor(CursorShape::Arrow);
    }

    void push(const std::string& text, ToastKind kind, int durationMs) {
        ToastItem it;
        it.text = text;
        it.kind = kind;
        it.lifeMs = durationMs;
        items_.push_back(std::move(it));
        while (static_cast<int>(items_.size()) > kMaxVisible) items_.erase(items_.begin());
        measure();
        fitToWindow();
        setVisible(true);
        setAnimated(true);
        update();
    }

    void clearAll() {
        items_.clear();
        setVisible(false);
        update();
    }

    // 提示层：对话框（模态）开着的时候也要画在遮罩之上
    bool overlayAboveModal() const override { return true; }

    void paint(Canvas& c) override {
        const Theme& t = theme();
        const int gap = dp(8);
        const int radius = std::max(1, dp(t.radiusSmall) + 2);
        int y = rect().h - dp(20);
        // 从下往上排：最新一条贴底
        for (int i = static_cast<int>(items_.size()) - 1; i >= 0; --i) {
            const ToastItem& it = items_[static_cast<size_t>(i)];
            const float a = it.alpha();
            if (a <= 0.f) continue;
            y -= it.h;
            // 底部居中：宽度各条不同，按自身宽度居中（老版本这里写死 dp(24)，
            // 结果整摞贴在左下角，和注释里的"底部居中"不符）
            const Rect card(std::max(dp(12), (rect().w - it.w) / 2), y, it.w, it.h);

            Color bg = t.surfaceAlt;
            bg.a = static_cast<uint8_t>(static_cast<float>(bg.a) * a);
            Color border = t.borderStrong;
            border.a = static_cast<uint8_t>(static_cast<float>(border.a) * a);
            c.fillRoundRect(card, radius, bg);
            c.strokeRoundRect(card, radius, border, visualStroke(c, t.borderWidth));

            // 左侧类型竖条
            Color bar = kindColor(t, it.kind);
            bar.a = static_cast<uint8_t>(static_cast<float>(bar.a) * a);
            const Rect stripe(card.x + dp(3), card.y + dp(8), std::max(2, dp(3)), std::max(1, card.h - dp(16)));
            c.fillRoundRect(stripe, std::max(1, stripe.w / 2), bar);

            Color fg = t.textPrimary;
            fg.a = static_cast<uint8_t>(static_cast<float>(fg.a) * a);
            c.setFont(toastFont(t));
            c.drawText(Rect(card.x + dp(14), card.y, std::max(1, card.w - dp(24)), card.h), it.text, fg,
                       AlignLeft | AlignVCenter | TextWordWrap | TextClip);
            y -= gap;
        }
    }

    bool animate(double dtMs) override {
        if (items_.empty()) {
            setAnimated(false);
            return false;
        }
        const float dt = static_cast<float>(dtMs);
        for (ToastItem& it : items_) it.ageMs += dt;
        items_.erase(std::remove_if(items_.begin(), items_.end(),
                                    [](const ToastItem& it) { return it.expired(); }),
                     items_.end());
        fitToWindow();
        update();
        if (items_.empty()) {
            setVisible(false);
            setAnimated(false);
            return false;
        }
        return true;
    }

private:
    void measure() {
        const int maxW = std::max(dp(160), (win_ ? win_->width() : dp(800)) - dp(96));
        for (ToastItem& it : items_) {
            const Size m =
                measureTextStandalone(it.text, toastFont(theme()), scaleFactor(), maxW - dp(38), TextWordWrap);
            it.w = std::min(maxW, m.w + dp(38));
            it.h = std::max(dp(40), m.h + dp(20));
        }
    }

    void fitToWindow() {
        if (!win_) return;
        const Rect client = win_->rect();
        if (geometry() != client) setGeometry(client);
    }

    Window* win_ = nullptr;
    std::vector<ToastItem> items_;
};

ToastHost* hostFor(Window* w) {
    if (!w) return nullptr;
    for (Widget* o : w->overlays()) {
        if (auto* host = dynamic_cast<ToastHost*>(o)) return host;
    }
    auto* host = new ToastHost(w);
    host->setGeometry(w->rect());
    // InputTransparent：鼠标穿过气泡，点得到下面的控件；也不抢焦点
    w->addOverlay(host, Window::OverlayPolicy::InputTransparent);
    return host;
}

}  // namespace

// ---------------------------------------------------------------- 对外入口

void Toast::show(Window* w, const std::string& text, ToastKind kind, int durationMs) {
    if (!w || text.empty()) return;
    // 模态期间照常提示，但要抬到遮罩之上：
    // 浮层链的顺序就是绘制顺序，老宿主还压在 scrim 底下，会被整块盖掉。
    // 只挪位置、不改策略 —— 宿主始终是 InputTransparent，点得到下面的对话框。
    ToastHost* host = hostFor(w);
    if (!host) return;
    if (w->hasModalOverlay()) w->raiseOverlay(host);
    host->push(text, kind, durationMs);
}

void Toast::success(Window* w, const std::string& text, int durationMs) {
    show(w, text, ToastKind::Success, durationMs);
}

void Toast::warning(Window* w, const std::string& text, int durationMs) {
    show(w, text, ToastKind::Warning, durationMs);
}

void Toast::error(Window* w, const std::string& text, int durationMs) {
    show(w, text, ToastKind::Error, durationMs);
}

void Toast::clear(Window* w) {
    if (!w) return;
    for (Widget* o : w->overlays()) {
        if (auto* host = dynamic_cast<ToastHost*>(o)) host->clearAll();
    }
}

}  // namespace nui
