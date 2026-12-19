// NakedUI - 滚动条（可复用，不属于 ScrollView 私有实现）
//
// 为什么单独抽出来：Qt 里 QScrollBar 是独立控件，任何容器都能挂；NakedUI 早期把
// 滚动条写死在 ScrollView 里，结果是自绘大画布、表格、树各自复制一份"描条+命中+拖拽"，
// 而且没有任何一处对外暴露 range/value——宿主（比如大画布旁边的缩略图条）想联动
// 滚轮与拖动，只能自己去猜控件内部的私有字段。
//
// 分层（关键，别糊在一起）：
//   · **摆放**（track 占哪块矩形、捕捉带多宽）归 owner —— 只有它知道视口、
//     表头占位、两轴互相让位。owner 每次布局调 layout(track, zone)。
//   · **比例与交互**（滑块多长、拖到哪、点轨道翻几页、悬停显形动画）归本类。
//     这样 ScrollView 只剩"算两个矩形"，而其它容器拿到的是一条能直接用的条子。
//
// 本类不是 Widget：不参与布局、不占子控件树、不接受事件派发，由 owner 在
// paint/事件里显式驱动。这样滚动一帧仍然是"改两个整数"，不会引入子控件重排。
#pragma once

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/geometry.h"
#include "nakedui/core/signal.h"
#include "nakedui/theme/style.h"
#include "nakedui/theme/theme.h"

#include <cstdint>

namespace nui {

class Widget;

// 与 Qt::ScrollBarPolicy 同名同义（ScrollView 用 using 继承，旧代码不用改）
enum class BarPolicy : std::uint8_t { AsNeeded, AlwaysOn, AlwaysOff };

enum class BarOrientation : std::uint8_t { Vertical, Horizontal };

class ScrollBar {
public:
    explicit ScrollBar(BarOrientation o = BarOrientation::Vertical);

    // host 只用于 scaleFactor()（dp 换算）与动画挂载，可为空（空则按 1.0 缩放、动画直接跳变）
    void setHost(Widget* host) { host_ = host; }
    Widget* host() const { return host_; }

    BarOrientation orientation() const { return orient_; }
    bool vertical() const { return orient_ == BarOrientation::Vertical; }

    void setPolicy(BarPolicy p);
    BarPolicy policy() const { return policy_; }
    // true = 浮层（静止完全隐藏、悬停淡入）；false = 预留（静止细条 4dp、悬停加宽 9dp）
    void setOverlay(bool on);
    bool overlay() const { return overlay_; }

    // 逻辑像素 -> 设备像素由 host 的 scaleFactor 换算
    void setThickness(int idleLogicalPx, int shownLogicalPx);
    void setHitThickness(int logicalPx);
    int idleThickness() const;     // 静止粗细（设备像素）
    int shownThickness() const;    // 显形粗细（设备像素）
    int thickness() const;         // 当前绘制粗细（按 reveal 插值）
    int reserveThickness() const;  // 预留格子（恒为 shown；视口不随悬停抖动）
    int hitThickness() const;

    // 范围：内容总长 / 视口长（像素）。value 在 [0, maximum()] 内。
    void setRange(int contentExtent, int pageExtent);
    int contentExtent() const { return contentExtent_; }
    int pageExtent() const { return pageExtent_; }
    int maximum() const;

    // 拖动/翻页/设值都会发 valueChanged（值没变时不发）
    void setValue(int v);
    int value() const { return value_; }
    // 点空轨一次走的距离：一页减去一点重叠（给内容留上下文）
    int pageStep() const;

    // 由 owner 摆位：track = 轨道格子（Reserved 恒为 shown 粗细），zone = 捕捉带
    void layout(const Rect& trackRect, const Rect& zoneRect);
    // owner 判定"按策略+内容该不该出现"后告知（本类不重复算内容尺寸）
    void setVisible(bool on);
    // 仅按策略答"要不要"（AsNeeded 交给 owner 结合内容判定）
    bool policyWants() const { return policy_ != BarPolicy::AlwaysOff; }

    float reveal() const { return reveal_; }
    bool hovered() const { return hover_; }
    bool dragging() const { return dragging_; }

    void paint(Canvas& c, const Theme& t) const;

    // ---- 外观（L5：对象与外观分离）----
    // 不设 style 时按主题现解析；设了就整条覆盖，单实例换肤不用改全局主题。
    void setStyle(const ScrollBarStyle& s) { style_ = s; hasStyle_ = true; }
    void clearStyle() { hasStyle_ = false; }
    bool hasStyle() const { return hasStyle_; }
    const ScrollBarStyle& styleFor(const Theme& t) const {
        if (hasStyle_) return style_;
        cached_ = resolveScrollBar(t);
        return cached_;
    }

    // 本帧真正要画的滑块矩形：粗细按当前显形进度现算（居中于预留格子）。
    // 与 thumb 区分开 —— thumb 的粗细是布局期定值，只用于"沿轨道的位置"；
    // 绘制/自绘主题/无障碍命中都该看这个，否则拿到的宽度是陈旧的。
    Rect visualThumb() const;

    // ---- 交互：true = 这条吃掉了事件 ----
    bool press(const Point& p);   // 抓滑块 → 拖动；压轨道 → 翻页
    bool move(const Point& p);    // 拖动中更新 value
    void release();
    bool hitZone(const Point& p) const { return visible && zone.contains(p); }
    void setHover(bool on);
    // 悬停/拖动状态变了以后推进显形动画（owner 在布局后调用一次即可）
    void syncReveal();

    Signal<int> valueChanged;  // 新值
    Signal<> dragStarted;
    Signal<> dragFinished;

    // ---- 状态（只读；owner 布局与单测都看这几个矩形）----
    bool visible = false;
    bool scrollable = false;
    Rect track;
    Rect thumb;
    Rect zone;

private:
    int dp(int logical) const;
    void updateThumb();
    void clampValue();

    BarOrientation orient_;
    BarPolicy policy_ = BarPolicy::AsNeeded;
    bool overlay_ = false;
    int idleLogical_ = 4;
    int shownLogical_ = 9;
    int hitLogical_ = 20;
    int contentExtent_ = 0;
    int pageExtent_ = 0;
    int value_ = 0;
    float reveal_ = 0.f;
    mutable float hover01_ = 0.f;   // 滑块提亮过渡（ScrollBarStyle.hover）
    bool revealWanted_ = false;
    bool hover_ = false;
    bool dragging_ = false;
    int grab_ = 0;  // 按下点相对滑块起始边的偏移
    Widget* host_ = nullptr;
    ScrollBarStyle style_;
    mutable ScrollBarStyle cached_;
    bool hasStyle_ = false;
};

} // namespace nui
