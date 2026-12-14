// NakedUI - 下拉框（ComboBox）
//
// 结构上是"按钮 + 浮层列表"：按钮部分自己画（当前项 + 右侧箭头），点开之后
// 在按钮下方挂一个浮层列表。列表走窗口浮层链，所以翻转定位、点外部关闭、
// Esc 关闭、焦点归还全部由既有机制承担，ComboBox 只负责"选择"这件事。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <chrono>
#include <string>
#include <vector>

namespace nui {

class ComboPopup;  // 定义在 .cpp 里：外部不需要知道下拉列表长什么样

class ComboBox : public Widget {
public:
    explicit ComboBox(Widget* parent = nullptr);
    ~ComboBox() override;

    void addItem(const std::string& text);
    void setItems(std::vector<std::string> items);
    const std::vector<std::string>& items() const { return items_; }
    int count() const { return static_cast<int>(items_.size()); }

    int currentIndex() const { return current_; }
    void setCurrentIndex(int index);  // 不发信号（回填数据用）
    std::string currentText() const;

    void setPlaceholder(const std::string& text);
    // 超过这个行数就出现滚动条（0 或不设 = 不限，列表能有多长就多长）
    void setMaxVisibleItems(int n) { maxVisible_ = n > 0 ? n : 0; }
    void setFontSize(int pointSize) { fontSize_ = pointSize; updateGeometry(); }

    // ---- 样式 ----
    void setStyle(const ComboStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const ComboStyle& style() const;
    void notifyStyleChanged() override;

    bool acceptsFocus() const override { return true; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    void focusInEvent() override { update(); }
    void focusOutEvent() override { update(); }

    void openPopup();
    void closePopup();
    bool isPopupOpen() const { return popup_ != nullptr; }

    Signal<int> currentIndexChanged;  // 用户改了选择（不含 setCurrentIndex）
    Signal<> activated;              // 用户确认了一次选择（键盘回车 / 点中某项）

private:
    void applyIndex(int index, bool fromUser);
    void ensureStyle() const;

    std::vector<std::string> items_;
    int current_ = -1;
    std::string placeholder_;
    int maxVisible_ = 0;
    int fontSize_ = 0;
    bool hovered_ = false;
    float hover01_ = 0.f;

    ComboPopup* popup_ = nullptr;  // 浮层活着的时候非空
    // 浮层刚被外部点击关掉的时间戳：用来躲开「关掉又立刻重开」的抖动
    std::chrono::steady_clock::time_point lastDismiss_{};

    mutable ComboStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui