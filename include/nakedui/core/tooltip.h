// NakedUI - 提示气泡
#pragma once

#include "widget.h"
#include "nakedui/theme/style.h"

#include <string>

namespace nui {

// 只显示、不接收输入的浮层。由 Window 在悬停延迟到点后创建，
// 位置交给 placeOverlay（光标右下起，空间不足自动翻转并夹紧）。
class Tooltip : public Widget {
public:
    explicit Tooltip(std::string text, Widget* parent = nullptr);

    void setText(std::string text);
    const std::string& text() const { return text_; }

    // 单实例覆盖（不设就走所在窗口的 overlayStyle()）
    void setStyle(const OverlayStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }
    const OverlayStyle& style() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return sizeHint(); }
    void paint(Canvas& c) override;

    // 气泡尺寸（无窗口也能算，供定位前预判）
    static Size measure(const std::string& text, float scale);

private:
    std::string text_;
    FontSpec font_;
    OverlayStyle style_;
    bool hasStyle_ = false;
};

} // namespace nui