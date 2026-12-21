// NakedUI - 数字输入框（SpinBox）
//
// 与 `QSpinBox` 同语义：
//   - 值永远落在 [minimum, maximum]，`setRange` 给反了自动交换（和 ProgressBar 一条规矩）
//   - 步进 = `singleStep`（默认 1），`PageUp/PageDown` 走 `pageStep`（默认 10）
//   - `wrapping` 打开后到顶回到底（按 range 长度取模，不是简单归零）
//   - `accelerated` 打开后按住箭头越久步得越快
//   - `keyboardTracking`：输入过程中只要解析出的数落在范围内就实时改值
//   - 提交时解析不出数（或超范围）就**退回上一个有效值**，不抛错也不留半截文本
//
// 文本编辑本身不重复实现：内部挂一个 `LineEdit` 当编辑框（IME / 选区 / 撤销 /
// 粘贴全是现成的），SpinBox 只管"数字语义 + 上下箭头 + 提交与回退"。
// 焦点也留给内部编辑框 —— Tab 进去就能直接打字，这是和 Qt 一致的手感。
#pragma once
#include "nakedui/anim/hover.h"

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <utility>
#include <cstdint>

namespace nui {

class LineEdit;

class AbstractSpinBox : public Widget {
public:
    enum class ButtonSymbols {
        UpDownArrows,  // 上箭头 / 下箭头（默认）
        PlusMinus,     // + / −
        NoButtons,     // 只有编辑框
    };

    explicit AbstractSpinBox(Widget* parent = nullptr);
    ~AbstractSpinBox() override;
    virtual void stepBy(int steps) = 0;

    void setPrefix(const std::string& s);
    void setSuffix(const std::string& s);
    const std::string& prefix() const { return prefix_; }
    const std::string& suffix() const { return suffix_; }
    virtual std::string text() const = 0;  // 当前显示串（prefix + 数字 + suffix）

    // ---- 行为开关 ----
    void setWrapping(bool on) { wrapping_ = on; }
    bool wrapping() const { return wrapping_; }
    void setAccelerated(bool on) { accelerated_ = on; }
    bool accelerated() const { return accelerated_; }
    void setKeyboardTracking(bool on) { tracking_ = on; }
    bool keyboardTracking() const { return tracking_; }
    void setReadOnly(bool on);
    bool isReadOnly() const { return readOnly_; }
    void setButtonSymbols(ButtonSymbols s);
    ButtonSymbols buttonSymbols() const { return symbols_; }
    void setFontSize(int pointSize);

    // 焦点在内部编辑框上（Tab 直接进编辑态）
    bool acceptsFocus() const override { return false; }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    // 连点箭头时，系统的第二次按下是以"双击"发过来的（WM_LBUTTONDBLCLK）。
    // 不接这一下就等于丢一次点击：用户会觉得"点了没反应、要等一下再点"。
    bool mouseDoubleClickEvent(MouseEvent& e) override { return mousePressEvent(e); }
    bool mouseMoveEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    void leaveEvent() override;
    void resizeEvent(const Size& oldSize) override;

    // ---- 几何（本地坐标；测试与外部命中用同一套）----
    Rect fieldRect() const;         // 编辑框占据的矩形
    Rect buttonColumnRect() const;  // 箭头列（NoButtons 时为空）
    Rect upButtonRect() const;
    Rect downButtonRect() const;

    Signal<> editingFinished;  // 回车 / 失焦提交完成

    // 内部编辑框（贴 IME 候选窗、测试走真实按键路径时用得到）
    LineEdit* editor() const { return edit_; }

    void notifyStyleChanged() override;

    // ---- 外观（L5）----
    void setStyle(const SpinBoxStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }
    const SpinBoxStyle& style() const;

protected:
    void refreshText();
    bool numericPart(const std::string& raw, std::string& digits) const;
    virtual void readField(bool commit) = 0;
    virtual void stepPage(int direction) = 0;
    virtual std::pair<std::string, std::string> rangeTexts() const = 0;

private:
    void applyFieldStyle();
    void commitFromText();
    void placeField();
    int buttonAt(const Point& p) const;  // 1 = 上，2 = 下，0 = 没有
    void pressButton(int which);
    void stopRepeat();

    LineEdit* edit_ = nullptr;
    std::string prefix_;
    std::string suffix_;
    bool wrapping_ = false;
    bool accelerated_ = true;  // 与 QAbstractSpinBox 一致，默认开
    bool tracking_ = true;     // 与 QAbstractSpinBox 一致，默认开
    bool readOnly_ = false;
    bool syncing_ = false;     // 程序回填文本时不要反过来改值
    ButtonSymbols symbols_ = ButtonSymbols::UpDownArrows;
    int fontSize_ = 0;
    int hoverBtn_ = 0;    // 光标压在哪个箭头上
    int pressedBtn_ = 0;  // 按住的箭头（拖出去也不改）
    detail::ItemHover<int> buttonHover_;
    float press01_ = 0.f;   // 箭头按下渐入系数
    float focus01_ = 0.f;   // 焦点边框渐入系数
    int repeatTimer_ = 0;
    int repeatTicks_ = 0;
    SpinBoxStyle style_;
    mutable SpinBoxStyle cached_;
    bool hasStyle_ = false;
};

class SpinBox : public AbstractSpinBox {
public:
    explicit SpinBox(Widget* parent = nullptr);
    // ---- 值与范围 ----
    void setRange(int minimum, int maximum);  // 倒序参数自动交换
    int minimum() const { return min_; }
    int maximum() const { return max_; }
    void setValue(int v);  // 夹进范围；值真变才发 valueChanged
    int value() const { return value_; }
    void stepBy(int steps) override;  // 以 singleStep 为单位，正负都行

    void setSingleStep(int s);
    int singleStep() const { return singleStep_; }
    void setPageStep(int s);
    int pageStep() const { return pageStep_; }

    std::string text() const override;
    Signal<int> valueChanged;

private:
    void applyValue(std::int64_t value);
    void readField(bool commit) override;
    void stepPage(int direction) override;
    bool parseText(const std::string& s, int& out) const;
    std::string formatValue(int v) const;
    std::pair<std::string, std::string> rangeTexts() const override {
        return {formatValue(min_), formatValue(max_)};
    }
    int min_ = 0;
    int max_ = 99;
    int value_ = 0;
    int singleStep_ = 1;
    int pageStep_ = 10;
};

}  // namespace nui
