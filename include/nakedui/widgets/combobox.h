// NakedUI - 下拉框（ComboBox）
//
// 结构上是"按钮 + 浮层列表"：按钮部分自己画（当前项 + 右侧箭头），点开之后
// 在按钮下方挂一个浮层列表。列表走窗口浮层链，所以翻转定位、点外部关闭、
// Esc 关闭、焦点归还全部由既有机制承担，ComboBox 只负责"选择"这件事。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class ComboPopup;  // 定义在 .cpp 里：外部不需要知道下拉列表长什么样
class ComboEdit;   // 可输入模式里的那枚 LineEdit（同样只在 .cpp 里定义）
class LineEdit;
class PopupWindow;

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
    // 可输入模式返回编辑框里的文本（可能是列表外的值）；否则返回选中项。
    std::string currentText() const;

    // ---- 可输入模式（对齐 QComboBox::setEditable）----
    // 打开后文字区换成真正的 LineEdit：能直接键入列表外的值，浮层按输入过滤候选。
    // 默认关闭，关闭时与原来逐像素一致。
    void setEditable(bool on);
    bool isEditable() const { return editable_; }
    // 内部那枚编辑框（未开启可输入模式时为 nullptr）；想接输入法/自定义校验时用得上。
    LineEdit* lineEdit() const;
    // 可输入模式：填进编辑框；与某项完全相等（忽略大小写）时顺带同步 currentIndex。
    void setCurrentText(const std::string& text);

    void setPlaceholder(const std::string& text);
    // 超过这个行数就出现滚动条（0 或不设 = 不限，列表能有多长就多长）
    void setMaxVisibleItems(int n) { maxVisible_ = n > 0 ? n : 0; }
    void setFontSize(int pointSize);

    // ---- 样式 ----
    void setStyle(const ComboStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const ComboStyle& style() const;
    void notifyStyleChanged() override;

    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    void setGeometry(const Rect& r) override;
    void setEnabled(bool on) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    void focusInEvent() override;
    void focusOutEvent() override;

    void openPopup();
    void closePopup();
    bool isPopupOpen() const { return popup_ != nullptr; }

    Signal<int> currentIndexChanged;  // 用户改了选择（不含 setCurrentIndex）
    Signal<> activated;              // 用户确认了一次选择（键盘回车 / 点中某项）
    Signal<const std::string&> textChanged;  // 可输入模式：编辑框文本变了（含 setCurrentText）
    Signal<> returnPressed;          // 可输入模式：浮层没开时按了回车

private:
    friend class ComboEdit;

    void applyIndex(int index, bool fromUser);
    void ensureStyle() const;
    void tweenArrow(float target, int durationMs);

    // ---- 可输入模式 ----
    void ensureEdit();
    void applyEditStyle();
    void layoutEdit();
    void syncEditFromIndex();                 // current_ → 编辑框文本（不回灌信号）
    void buildPopupItems(std::vector<std::string>& shown, std::vector<int>& ids) const;
    void refreshPopup();                      // 按当前文本就地换一批候选
    void stepPopup(int delta);                // 上下键：开浮层或挪高亮行
    void commitEdit();                        // 回车：有浮层就选中高亮行，否则按文本对项

    std::vector<std::string> items_;
    int current_ = -1;
    std::string placeholder_;
    int maxVisible_ = 0;
    int fontSize_ = 0;
    bool hovered_ = false;
    float hover01_ = 0.f;
    float focus01_ = 0.f;   // 焦点边框/外圈光晕过渡（ComboStyle.focus）
    float arrow01_ = 0.f;   // 箭头翻转进度：0 = 朝下（收拢），1 = 朝上（展开）

    LineEdit* edit_ = nullptr;   // 可输入模式才有
    bool editable_ = false;
    bool settingText_ = false;   // 程序回填文本期间屏蔽过滤/信号
    std::vector<int> popupIds_;  // 浮层第 i 行对应的 items_ 下标（过滤后顺序可能不同）

    ComboPopup* popup_ = nullptr;  // 浮层活着的时候非空
    PopupWindow* popupHost_ = nullptr;  // 顶层弹窗形态下的宿主窗口
    // 标记本次点击是否在本控件上按过下：用于过滤"外部关闭浮层"那一下落在控件上的孤立 release
    bool pressedForClick_ = false;

    mutable ComboStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui