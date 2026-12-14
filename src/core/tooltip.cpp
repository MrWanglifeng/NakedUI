// NakedUI - 提示气泡
#include "nakedui/core/tooltip.h"
#include "nakedui/core/visual.h"

#include "nakedui/core/application.h"

#include <algorithm>

namespace nui {

namespace {
constexpr int kPadX = 10;
constexpr int kPadY = 7;
}

Tooltip::Tooltip(std::string text, Widget* parent) : Widget(parent), text_(std::move(text)) {
    font_.family = theme().fontFamily;
    font_.pointSize = theme().fontSmall;
    font_.bold = false;
    font_.italic = false;
    setCursor(CursorShape::Arrow);
}

void Tooltip::setText(std::string text) {
    if (text_ == text) return;
    text_ = std::move(text);
    update();
}

Size Tooltip::measure(const std::string& text, float scale) {
    const Theme& th = Application::instance().theme();
    FontSpec f;
    f.family = th.fontFamily;
    f.pointSize = th.fontSmall;
    const Size t = measureTextStandalone(text, f, scale);
    const int s = std::max(1, static_cast<int>(scale + 0.5f));
    // 字形按整数像素落位，逐字 advance 取整后墨迹总宽会比 layout 的宽度略大
    // （约 0.4px/字），这里留 3% + 3px 的余量，否则最后一两个字会被气泡边缘切掉。
    const int slack = t.w / 32 + 3 * s;
    return Size(t.w + slack + kPadX * 2 * s, t.h + kPadY * 2 * s + s);  // 底部多留 s 像素给阴影
}

Size Tooltip::sizeHint() const { return measure(text_, scaleFactor()); }

void Tooltip::paint(Canvas& c) {
    const float s = scaleFactor();
    const int radius = std::max(2, static_cast<int>(6.0f * s + 0.5f));
    const int shadow = std::max(1, static_cast<int>(s + 0.5f));
    // adjusted() 的右下是“往里收”的正数：气泡本体要比控件矮 shadow，给底部阴影让位
    const Rect body = rect().adjusted(0, 0, 0, shadow);
    const int padX = kPadX * static_cast<int>(s + 0.5f);

    // 硬阴影：软件光栅没有模糊，用错位半透明圆角块近似
    c.fillRoundRect(body.translated(shadow, shadow), radius, Color(0, 0, 0, 90));
    c.fillRoundRect(body, radius, theme().surfaceAlt);
    c.strokeRoundRect(body, radius, theme().border, visualStroke(c, 1));

    c.setFont(font_);
    c.drawText(body.adjusted(padX, 0, padX, 0), text_, theme().textPrimary,
               AlignLeft | AlignVCenter);
}

} // namespace nui