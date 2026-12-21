#include "nakedui/widgets/inputdialog.h"
#include "nakedui/core/language.h"
#include "nakedui/core/layout.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/lineedit.h"

namespace nui {
InputDialog::InputDialog(Window* owner, const std::string& title, const std::string& prompt,
                         const std::string& initial) : Dialog(owner, title) {
    auto* body = new Widget;
    auto layout = std::make_unique<Layout>(Layout::Vertical, Margins(0), 6);
    auto* label = new Label(prompt, body);
    label->setWordWrap(true);
    layout->addWidget(label);
    editor_ = new LineEdit(body);
    editor_->setAccessibleLabel(prompt);
    editor_->setText(initial);
    editor_->clearUndoHistory();
    layout->addWidget(editor_);
    error_ = new Label({}, body);
    error_->setColor(theme().danger);
    error_->setWordWrap(true);
    error_->setMinimumSize({0, dp(24)});
    layout->addWidget(error_);
    body->setLayout(std::move(layout));
    setContent(body);
    addButton({}, ButtonVariant::Secondary);
    addButton({}, ButtonVariant::Primary, [this] { accept(); }, false);
    bindLanguage(*this, [this] {
        buttonAt(0)->setText(tr("common.cancel"));
        buttonAt(1)->setText(tr("common.ok"));
        notifyStyleChanged();
    });
    editor_->returnPressed.connect([this] { accept(); });
    editor_->textChanged.connect([this](const std::string&) { error_->setText({}); });
    finished.connect([this](int result) {
        if (result == 1 && confirmed_) accepted.emit(*confirmed_);
    });
}

void InputDialog::open(DialogPresentation presentation) {
    const auto life = guard();
    Dialog::open(presentation);
    if (life.expired() || !isVisible() || isClosing()) return;
    editor_->setFocus();
    editor_->selectAll();
}

const std::string& InputDialog::errorText() const { return error_->text(); }

bool InputDialog::accept() {
    if (accepting_ || isClosing() || !isVisible() || !isEnabled() || !buttonEnabled(1)) return false;
    const auto life = guard();
    const auto text = editor_->text();
    const auto validate = validate_;
    accepting_ = true;
    const auto error = validate ? validate(text) : std::string{};
    if (life.expired() || isClosing()) return false;
    if (!error.empty() || text != editor_->text()) {
        accepting_ = false;
        error_->setText(error);
        notifyStyleChanged();
        editor_->setFocus();
        return false;
    }
    confirmed_ = text;
    close(1);
    return true;
}
} // namespace nui
