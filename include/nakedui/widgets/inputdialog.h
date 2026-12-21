#pragma once
#include "nakedui/widgets/dialog.h"
#include <optional>

namespace nui {
class LineEdit;
class Label;

// 与 Dialog 一样，每次打开创建一个实例，窗口接管并在关闭后销毁。
// 只有合法确认才发 accepted，取消、父窗口销毁都不会交付输入值。
class InputDialog final : public Dialog {
public:
    using Validator = std::function<std::string(const std::string&)>;
    InputDialog(Window* owner, const std::string& title, const std::string& prompt,
                const std::string& initial = {});
    void setValidator(Validator validate) { validate_ = std::move(validate); }
    void open(DialogPresentation presentation = DialogPresentation::Overlay);
    bool accept();
    LineEdit* editor() const { return editor_; }
    const std::string& errorText() const;
    Signal<std::string> accepted;
private:
    using Dialog::setContent;
    using Dialog::setMessage;
    LineEdit* editor_;
    Label* error_;
    Validator validate_;
    std::optional<std::string> confirmed_;
    bool accepting_ = false;
};

} // namespace nui
