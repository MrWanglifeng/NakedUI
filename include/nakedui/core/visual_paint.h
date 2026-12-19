// NakedUI - 外观回调（零分配）
//
// 为什么不用 std::function
//   Style 是纯值类型，每帧被 style() 按值返回、按值比较。std::function 一旦装进
//   Style，每次复制都可能堆分配，且 operator== 无从比较。这里用「函数指针 + void*」
//   两组 16 字节搞定：可拷贝、可比较、零分配。
//
// 两种用法
//   1. 无捕获 lambda（最常见）：
//        auto p = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState& st) {
//            c.fillRoundRect(r, 6, Color(255, 0, 0));
//        });
//   2. 需要持有状态（缓存的 Path、动画相位、配置）：
//        struct MyPainter : VisualPainter {
//            void paintVisual(Canvas& c, const Rect& r, const VisualState& st) override { ... }
//        };
//        VisualPaint p{&myPainter};   // myPainter 的生命周期由调用方保证
#pragma once

#include "nakedui/graphics/geometry.h"

#include <type_traits>

namespace nui {

class Canvas;

// 外观状态。刻意做成纯数据，方便调用方构造「假状态」——
// 比如在表格里画一个 hover 态的按钮，但没有真的鼠标停在上面。
struct VisualState {
    bool enabled = true;
    bool hovered = false;
    bool pressed = false;
    bool focused = false;
    float hover01 = 0.f;  // 0..1：hover 过渡系数（没有过渡时直接给 0 或 1）
    float press01 = 1.f;  // 0..1：按下过渡系数（未做按下动画的调用方保持 1 = 立即按下态）
    float checkT = 0.f;   // 0..1：勾选/选中过渡（勾选框、开关类控件用）
    float open01 = 0.f;   // 0..1：展开/打开过渡（下拉、折叠头用）
};

// 有状态的外观绘制器。生命周期不归 NakedUI 管，调用方负责。
class VisualPainter {
public:
    virtual ~VisualPainter() = default;
    virtual void paintVisual(Canvas& c, const Rect& r, const VisualState& st) = 0;
};

// 外观回调句柄：纯数据、可拷贝、可比较、零分配
struct VisualPaint {
    using Fn = void (*)(void*, Canvas&, const Rect&, const VisualState&);

    Fn fn = nullptr;
    void* user = nullptr;

    VisualPaint() = default;
    VisualPaint(Fn f, void* u) noexcept : fn(f), user(u) {}
    explicit VisualPaint(VisualPainter* p) noexcept : fn(&invokeInterface), user(p) {}

    explicit operator bool() const noexcept { return fn != nullptr; }

    void call(Canvas& c, const Rect& r, const VisualState& st) const {
        if (fn) fn(user, c, r, st);
    }

    bool operator==(const VisualPaint& o) const noexcept { return fn == o.fn && user == o.user; }
    bool operator!=(const VisualPaint& o) const noexcept { return !(*this == o); }

private:
    static void invokeInterface(void* u, Canvas& c, const Rect& r, const VisualState& st) {
        static_cast<VisualPainter*>(u)->paintVisual(c, r, st);
    }
};

namespace detail {
template <class F>
struct LambdaThunk {
    static void invoke(void*, Canvas& c, const Rect& r, const VisualState& st) {
        static_assert(std::is_default_constructible<F>::value,
                      "makeVisualPaint 只接受无捕获 lambda；需要状态请实现 VisualPainter");
        F()(c, r, st);
    }
};
}  // namespace detail

// 无捕获 lambda → 零分配回调
template <class F>
inline VisualPaint makeVisualPaint(F) {
    return VisualPaint(&detail::LambdaThunk<F>::invoke, nullptr);
}

}  // namespace nui