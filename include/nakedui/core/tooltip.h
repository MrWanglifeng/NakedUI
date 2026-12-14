// NakedUI - 提示气泡
#pragma once

#include "widget.h"

#include <string>

namespace nui {

// 只显示、不接收输入的浮层。由 Window 在悬停延迟到点后创建，
// 位置交给 placeOverlay（光标右下起，空间不足自动翻转并夹紧）。
class Tooltip : public Widget {
public:
    explicit Tooltip(std::string text, Widget* parent = nullptr);

    void setText(std::string text);
    const std::string& text() const { return text_; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return sizeHint(); }
    void paint(Canvas& c) override;

    // 气泡尺寸（无窗口也能算，供定位前预判）
    static Size measure(const std::string& text, float scale);

private:
    std::string text_;
    FontSpec font_;
};

} // namespace nui