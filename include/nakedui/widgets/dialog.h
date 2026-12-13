// NakedUI - 模态对话框
//
// 和菜单那类浮层不是一回事：菜单是"临时展开、点外面就收"，对话框是
// **把整个窗口挡住、只有它能收输入**。窗口层为此补了 OverlayPolicy::Modal：
//   - 它之下的主控件树与浮层收不到鼠标/键盘；
//   - Tab 焦点链被收进对话框内部循环，出不去；
//   - 点窗口空白处不关（必须显式 close()），Esc 由对话框自己决定。
//
// 版式照 PipeUI 的对话框口径：一层 scrim（theme.overlay）+ 居中的卡片，
// 卡片 = 标题带（含右上角关闭键）/ 正文 / 底部按钮行（右对齐，主按钮在最右）。
//
// 用法：
//   auto* dlg = new Dialog(window, "删除确认");
//   dlg->setMessage("这一块面板会被移除，可以之后再停靠回来。");
//   dlg->addButton("取消", ButtonVariant::Secondary, [] {});
//   dlg->addButton("删除", ButtonVariant::Danger, [=] { remove(); });
//   dlg->open();
//
// 按钮回调返回后对话框自动关闭；想在回调里读结果就用 result()。
#pragma once

#include "nakedui/style.h"
#include "nakedui/widget.h"

#include <functional>
#include <string>
#include <vector>

namespace nui {

class Button;
class Window;

class Dialog : public Widget {
public:
    // owner 用来取客户区尺寸并挂成 Modal 浮层；传 nullptr 时第一次 open(w) 再补。
    explicit Dialog(Window* owner = nullptr, const std::string& title = std::string());
    ~Dialog() override;

    void setTitle(const std::string& t);
    const std::string& title() const { return title_; }

    // 正文：纯文字（自动换行）或一个自定义内容控件
    void setMessage(const std::string& text);
    // 接管所有权；之后再 setMessage 会把内容控件换掉（旧控件删掉）
    void setContent(Widget* content);
    Widget* content() const { return content_; }

    // 底部按钮：从右往左排（第一个加的在最左）。variant 用 ButtonVariant。
    // onClick 可为空；非空时先回调，再以该按钮序号当结果码关闭。
    void addButton(const std::string& text, ButtonVariant variant, std::function<void()> onClick = {});
    int buttonCount() const { return static_cast<int>(buttons_.size()); }

    // 结果码：关闭时传给 finished。点按钮 = 按钮序号，Esc / 右上角关闭 = -1。
    int result() const { return result_; }
    void setResult(int r) { result_ = r; }

    // Esc 是否关闭（默认 true）。做成"必须点某个按钮才继续"时关掉它。
    void setClosesOnEscape(bool on) { closesOnEscape_ = on; }
    bool closesOnEscape() const { return closesOnEscape_; }

    // 回车触发哪个按钮（-1 = 不响应）。默认最后一个（最右、通常是主按钮）。
    void setDefaultButton(int index) { defaultButton_ = index; }
    int defaultButton() const { return defaultButton_; }

    void open();          // 挂成模态浮层并播入场
    void close(int result = -1);

    Signal<int> finished;  // 关闭后发一次（含结果码）

    // ---- Widget ----
    bool acceptsFocus() const override { return true; }
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool animate(double dtMs) override;
    void overlayClosing() override;

private:
    void layoutChildren();
    Rect cardRect() const;
    Rect headerRect() const;
    Rect bodyRect() const;
    Rect footerRect() const;
    Rect closeButtonRect() const;

    Window* owner_ = nullptr;
    std::string title_;
    std::string message_;
    Widget* content_ = nullptr;   // 自定义正文（owned）
    std::vector<Button*> buttons_;
    std::vector<std::function<void()>> actions_;
    int result_ = -1;
    int defaultButton_ = -1;
    bool closesOnEscape_ = true;
    bool closing_ = false;

    // 入场进度 0..1：scrim 淡入 + 卡片从 96% 放大到 100%
    float enter01_ = 0.f;
    bool hoverClose_ = false;
};

// ---------------------------------------------------------------- 常用对话框
// 一行代码弹一个提示：只有一个"知道了"按钮，Esc 关。
struct MessageDialogOptions {
    std::string title = "提示";
    std::string message;
    std::string okText = "知道了";
};
Dialog* showMessageDialog(Window* owner, const MessageDialogOptions& opt);

// 确认框：onConfirm 只有点了"确定"才跑（取消/Esc 都不跑）。
Dialog* showConfirmDialog(Window* owner, const std::string& title, const std::string& message,
                          std::function<void()> onConfirm, const std::string& okText = "确定",
                          const std::string& cancelText = "取消");

}  // namespace nui