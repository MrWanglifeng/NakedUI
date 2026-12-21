#include "nakedui/widgets/wizard.h"
#include "nakedui/core/language.h"
#include "nakedui/core/layout.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/label.h"

namespace nui {
namespace {
// 取所有页面中的最大尺寸。前后移动时卡片和按钮不随表单高度跳动。
class Pages final : public Widget {
public:
    using Widget::Widget;
    Size sizeHint() const override {
        Size hint;
        for (auto* page : children())
            hint = hint.expandedTo(page->sizeHint().expandedTo(page->minimumSize()));
        return hint;
    }
    void resizeEvent(const Size&) override {
        for (auto* page : children()) page->setGeometry(rect());
    }
};
} // namespace

Wizard::Wizard(Window* owner, const std::string& title) : Dialog(owner, title) {
    auto* body = new Widget;
    auto layout = std::make_unique<Layout>(Layout::Vertical, Margins(0), 8);
    heading_ = new Label({}, body);
    heading_->setBold(true);
    layout->addWidget(heading_);
    deck_ = new Pages(body);
    layout->addWidget(deck_, 1);
    error_ = new Label({}, body);
    error_->setWordWrap(true);
    error_->setColor(theme().danger);
    error_->setMinimumSize({0, dp(22)});
    layout->addWidget(error_);
    body->setLayout(std::move(layout));
    setContent(body);
    addButton({}, ButtonVariant::Secondary, [this] { cancel(); }, false);
    addButton({}, ButtonVariant::Secondary, [this] { back(); }, false);
    addButton({}, ButtonVariant::Primary, [this] { next(); }, false);
    bindLanguage(*this, [this] { refresh(); });
    finished.connect([this](int result) {
        if (submitted_ && result == 1) committed.emit();
    });
}

int Wizard::addPage(std::string title, Widget* page, Validator validate) {
    if (isVisible() || isClosing() || !page || page->parent() || page == this) return -1;
    const int index = pageCount();
    page->setParent(deck_);
    page->setVisible(index == 0);
    page->setGeometry(deck_->rect());
    pages_.push_back({std::move(title), page, std::move(validate)});
    if (current_ < 0) current_ = 0;
    deck_->updateGeometry();
    refresh();
    return index;
}

Widget* Wizard::page(int index) const {
    return index < 0 || index >= pageCount() ? nullptr : pages_[index].widget;
}

bool Wizard::open(DialogPresentation presentation) {
    if (pages_.empty() || isVisible() || isClosing()) return false;
    Dialog::open(presentation);
    return isVisible();
}

void Wizard::refresh() {
    buttonAt(0)->setText(tr("common.cancel"));
    buttonAt(1)->setText(tr("wizard.back"));
    buttonAt(2)->setText(tr(current_ + 1 == pageCount() ? "wizard.finish" : "wizard.next"));
    setButtonEnabled(1, current_ > 0);
    setButtonEnabled(2, current_ >= 0);
    if (current_ >= 0)
        heading_->setText(tr("wizard.step", {std::to_string(current_ + 1), std::to_string(pageCount()),
                                             pages_[current_].title}));
    notifyStyleChanged();
}

const std::string& Wizard::errorText() const { return error_->text(); }

bool Wizard::moveTo(int index) {
    const auto life = guard();
    setFocus();
    if (life.expired() || isClosing()) return false;
    pages_[current_].widget->setVisible(false);
    current_ = index;
    error_->setText({});
    pages_[current_].widget->setVisible(true);
    refresh();
    currentChanged.emit(index);
    if (life.alive()) navigating_ = false;
    return true;
}

bool Wizard::back() {
    if (!isVisible() || !isEnabled() || isClosing() || navigating_ || current_ <= 0 || !buttonEnabled(1))
        return false;
    navigating_ = true;
    return moveTo(current_ - 1);
}

bool Wizard::next() {
    if (!isVisible() || !isEnabled() || isClosing() || navigating_ || current_ < 0 || !buttonEnabled(2))
        return false;
    const auto life = guard();
    navigating_ = true;
    const auto validate = pages_[current_].validate;
    const auto error = validate ? validate() : std::string{};
    if (life.expired() || isClosing()) return false;
    if (!error.empty()) {
        navigating_ = false;
        error_->setText(error);
        notifyStyleChanged();
        return false;
    }
    if (current_ + 1 < pageCount()) return moveTo(current_ + 1);
    submitted_ = true;
    close(1);
    return true;
}

void Wizard::cancel() {
    if (isVisible() && !isClosing()) close(-1);
}
} // namespace nui
