#pragma once
#include "nakedui/widgets/dialog.h"

namespace nui {
class Label;

// 每页只保留编辑状态，业务写入放在 committed 回调。页面随向导一起销毁。
class Wizard final : public Dialog {
public:
    using Validator = std::function<std::string()>;
    explicit Wizard(Window* owner, const std::string& title = {});
    // 打开前添加页面。成功返回从零开始的页号并接管页面，失败返回 -1。
    int addPage(std::string title, Widget* page, Validator validate = {});
    Widget* page(int index) const;
    int pageCount() const { return static_cast<int>(pages_.size()); }
    int currentIndex() const { return current_; }
    const std::string& errorText() const;
    bool open(DialogPresentation presentation = DialogPresentation::Overlay);
    bool next();
    bool back();
    void cancel();
    Signal<int> currentChanged;
    Signal<> committed;

private:
    using Dialog::setContent;
    using Dialog::setMessage;
    struct Page {
        std::string title;
        Widget* widget;
        Validator validate;
    };
    void refresh();
    bool moveTo(int index);
    Widget* deck_;
    Label *heading_, *error_;
    std::vector<Page> pages_;
    int current_ = -1;
    bool navigating_ = false;
    bool submitted_ = false;
};
} // namespace nui
