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

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"
#include "nakedui/graphics/image.h"

#include <functional>
#include <string>
#include <vector>

namespace nui {

class Button;
class Window;
class ScrollArea;

enum class DialogPresentation { Overlay, NativeWindow };

class Dialog : public Widget, private EventFilter {
public:
    // owner 提供模态范围。未指定时使用当前父控件所在的窗口。
    explicit Dialog(Window* owner = nullptr, const std::string& title = std::string());
    ~Dialog() override;

    void setTitle(const std::string& t);
    const std::string& title() const { return title_; }

    // 标题栏图标：画在 header 标题左侧（dp20）；空 ImageRef 清除，标题回到原位。
    void setIcon(const ImageRef& img);
    ImageRef icon() const { return icon_; }

    // 浮层样式：不设就跟所在窗口的 overlayStyle() 走（Window::setOverlayStyle 能一块窗口一起换皮）
    void setStyle(const OverlayStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }
    const OverlayStyle& style() const;

    // 正文：纯文字（自动换行）或一个自定义内容控件
    void setMessage(const std::string& text);
    // 接管所有权；之后再 setMessage 会把内容控件换掉（旧控件删掉）
    void setContent(Widget* content);
    Widget* content() const { return content_; }

    // ---- 卡片尺寸（框架层给"宽版对话框"用的口子）----
    //
    // 默认口径不变：宽度取 min(可用宽, 460dp)，高度按正文量出来。下面这些只在显式调用后生效，
    // 所以消息框/确认框的观感和以前逐像素一致。
    void setCardWidth(int px);        // 0 = 自动（460dp 上限）；非 0 会夹到 [240, 可用宽]
    int cardWidth() const { return cardW_; }
    void setCardMaxHeight(int px);    // 0 = 不额外限制（仍受窗口 32dp 边距约束）
    int cardMaxHeight() const { return cardMaxH_; }
    void setBodyMinHeight(int px);    // 正文最小高度，短内容时别让卡片忽高忽低
    int bodyMinHeight() const { return bodyMinH_; }
    Size cardSize() const;            // 量一下当前卡片实际尺寸（宿主排浮层/截图用）

    // 正文走滚动视口：内容控件会被装进 ScrollArea，超过卡片高度就出滚动条。
    // 只在有 content 时有意义；可在 setContent 之前或之后调用（切换会就地搬家，不重建内容）。
    void setBodyScrollable(bool on);
    bool bodyScrollable() const { return bodyScroll_; }

    // 底部按钮：从右往左排（第一个加的在最左）。variant 用 ButtonVariant。
    // onClick 可为空；非空时先回调，再以该按钮序号当结果码关闭。
    void addButton(const std::string& text, ButtonVariant variant, std::function<void()> onClick = {});
    void addButton(const std::string& text, ButtonVariant variant, std::function<void()> onClick, bool closeOnClick);
    int buttonCount() const { return static_cast<int>(buttons_.size()); }
    Button* buttonAt(int index) const;          // 越界返回 nullptr
    void setButtonEnabled(int index, bool on);  // 「应用」无改动时置灰用
    bool buttonEnabled(int index) const;

    // 结果码：关闭时传给 finished。点按钮 = 按钮序号，Esc / 右上角关闭 = -1。
    int result() const { return result_; }
    void setResult(int r) { result_ = r; }

    // Esc 是否关闭（默认 true）。做成"必须点某个按钮才继续"时关掉它。
    void setClosesOnEscape(bool on) { closesOnEscape_ = on; }
    bool closesOnEscape() const { return closesOnEscape_; }

    // 回车触发哪个按钮（-1 = 不响应）。默认最后一个（最右、通常是主按钮）。
    void setDefaultButton(int index) { defaultButton_ = index; }
    int defaultButton() const { return defaultButton_; }

    // Opt in before opening. Message and confirmation dialogs keep their fixed size.
    void setWindowResizable(bool on) { resizable_ = on; }
    void setReverseButtonOrder(bool on) { reverseButtons_ = on; layoutChildren(); }
    void open();
    void open(DialogPresentation presentation);
    DialogPresentation presentation() const { return presentation_; }
    Window* nativeDialogWindow() const { return nativeHost_; }
    void close(int result = -1);
    bool isClosing() const { return closing_; }

    Signal<int> finished;  // 关闭后发一次（含结果码）

    // ---- Widget ----
    bool acceptsFocus() const override { return true; }
    Widget* childAt(const Point& pos) const override;
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    void notifyStyleChanged() override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool wheelEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool animate(double dtMs) override;
    void overlayClosing() override;
    void overlayClosed() override;

private:
    bool eventFilter(Widget& target, Event& event) override;
    bool openNative();
    int preferredCardHeight(int width) const;
    void finishClose();
    void layoutChildren();
    void disposeContent();      // 只处理旧正文（含滚动宿主），不碰新内容
    void hostContent();         // 按 bodyScroll_ 决定正文直接挂卡片还是挂 ScrollArea
    Rect cardRect() const;
    Rect headerRect() const;
    Rect bodyRect() const;
    Rect footerRect() const;
    Rect closeButtonRect() const;
    int messageHeight(int width) const;
    bool scrollMessage(int delta);

    Window* owner_ = nullptr;
    Guard ownerLife_;
    Window* nativeHost_ = nullptr;
    DialogPresentation presentation_ = DialogPresentation::Overlay;
    std::string title_;
    ImageRef icon_;
    std::string message_;
    Widget* content_ = nullptr;   // 自定义正文（owned；走滚动时由 ScrollArea 持有）
    ScrollArea* bodyScrollHost_ = nullptr;   // 正文滚动宿主（bodyScroll_ 为 true 且正文是控件时才有）
    int cardW_ = 0;               // 0 = 自动
    int cardMaxH_ = 0;            // 0 = 不额外限制
    int bodyMinH_ = 0;            // 0 = 按内容
    bool bodyScroll_ = false;
    std::vector<Button*> buttons_;
    int result_ = -1;
    int defaultButton_ = -1;
    bool closesOnEscape_ = true;
    bool closing_ = false;
    bool finished_ = false;

    // 进退场共用淡入进度，卡片与子控件的几何位置始终一致。
    float visibility_ = 0.f;
    float exitOpacity_ = 0.f;
    bool resizable_ = false;
    bool reverseButtons_ = false;
    bool hoverClose_ = false;
    float closeHoverLevel_ = 0.f;
    int messageScroll_ = 0;

    OverlayStyle style_;
    bool hasStyle_ = false;
    mutable OverlayStyle resolved_;
    mutable bool resolvedDirty_ = true;
};

// ---------------------------------------------------------------- 常用对话框
// 一行代码弹一个提示：只有一个"知道了"按钮，Esc 关。
struct MessageDialogOptions {
    std::string title = "提示";
    std::string message;
    std::string okText = "知道了";
    DialogPresentation presentation = DialogPresentation::Overlay;
};
Dialog* showMessageDialog(Window* owner, const MessageDialogOptions& opt);

// 确认框：onConfirm 只有点了"确定"才跑（取消/Esc 都不跑）。
Dialog* showConfirmDialog(Window* owner, const std::string& title, const std::string& message,
                          std::function<void()> onConfirm, const std::string& okText = "确定",
                          const std::string& cancelText = "取消");
Dialog* showConfirmDialog(Window* owner, const std::string& title, const std::string& message,
                          std::function<void()> onConfirm, DialogPresentation presentation,
                          const std::string& okText = "确定", const std::string& cancelText = "取消");

}  // namespace nui
