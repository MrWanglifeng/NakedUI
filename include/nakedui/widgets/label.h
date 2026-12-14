// NakedUI - 文本标签
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class Label : public Widget {
public:
    explicit Label(const std::string& text = std::string(), Widget* parent = nullptr);

    void setText(const std::string& text);
    const std::string& text() const { return text_; }

    // 0 表示跟随样式/主题
    void setFontSize(int pointSize);
    int fontSize() const { return fontSize_; }
    void setBold(bool bold);
    void setColor(const Color& c);
    void clearColor();
    // 次要文本（textSecondary），跟随主题
    void setMuted(bool on);
    void setWordWrap(bool on);
    void setAlignment(int textFlags);  // AlignLeft / AlignHCenter / AlignRight（垂直居中固定）

    void setStyle(const LabelStyle& s);
    const LabelStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    // 换行文本按给定宽度量高度（布局竖向排布时必须用这个，见 Widget::heightForWidth）
    int heightForWidth(int width) const override;
    void paint(Canvas& c) override;

private:
    FontSpec fontSpec() const;

    std::string text_;
    int fontSize_ = 0;
    bool bold_ = false;
    bool muted_ = false;
    bool wrap_ = false;
    bool hasColor_ = false;
    Color color_;
    int align_ = AlignLeft | AlignVCenter;

    mutable LabelStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui