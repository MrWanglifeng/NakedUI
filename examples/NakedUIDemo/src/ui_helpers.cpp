#include "ui_helpers.h"

#include <cstdlib>
#include <memory>

using namespace nui;

namespace demo {

Label* addCaption(Widget* parent, Layout* lay, const std::string& text) {
    auto* label = new Label(text, parent);
    label->setBold(true);
    label->setFontSize(11);
    lay->addWidget(label);
    return label;
}

Label* addNote(Widget* parent, Layout* lay, const std::string& text) {
    auto* label = new Label(text, parent);
    label->setWordWrap(true);
    label->setMuted(true);
    label->setFontSize(9);
    lay->addWidget(label);
    return label;
}

Widget* addRow(Widget* parent, Layout* lay, int spacing) {
    auto* row = new Widget(parent);
    row->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), spacing)));
    lay->addWidget(row);
    return row;
}

Panel* addCard(Widget* parent, Layout* pageLay, const std::string& title, const std::string& note,
               int stretch) {
    // 不写 setBackground / setBorderColor：Panel 不吃显式色时走主题派生，
    // 标题栏那个「换主题」按钮一点，整页跟着重解析。
    auto* card = new Panel(parent);
    auto* lay = new Layout(Layout::Vertical, Margins(18, 14, 18, 14), 8);
    card->setLayout(std::unique_ptr<Layout>(lay));

    auto* caption = new Label(title, card);
    caption->setBold(true);
    caption->setFontSize(12);
    lay->addWidget(caption);

    if (!note.empty()) {
        auto* desc = new Label(note, card);
        desc->setWordWrap(true);
        desc->setMuted(true);
        desc->setFontSize(9);
        lay->addWidget(desc);
    }

    pageLay->addWidget(card, stretch);
    return card;
}

ScrollArea* makeScrolledPage(Widget* page, Panel** outRoot, const std::string& title,
                             const std::string& subtitle, const Margins& contentMargins) {
    auto* layout = new Layout(Layout::Vertical, Margins(0), 0);
    page->setLayout(std::unique_ptr<Layout>(layout));

    // 页头固定在滚动区外：滚卡片时标题不跟着跑
    auto* header = new Panel(page);
    header->setBackground(Color(0, 0, 0, 0));
    header->setBorderColor(Color(0, 0, 0, 0));
    header->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(24, 14, 24, 10), 6)));

    auto* heading = new Label(title, header);
    heading->setBold(true);
    heading->setFontSize(18);
    header->layout()->addWidget(heading);

    auto* sub = new Label(subtitle, header);
    sub->setMuted(true);
    sub->setWordWrap(true);
    header->layout()->addWidget(sub);
    layout->addWidget(header);

    auto* scroll = new ScrollArea(page);
    layout->addWidget(scroll, 1);

    auto* root = new Panel();
    // 纯容器：底色与描边都关掉，只负责给内容定宽
    root->setBackground(Color(0, 0, 0, 0));
    root->setBorderColor(Color(0, 0, 0, 0));
    root->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, contentMargins, 12)));
    scroll->setContent(root);

    // 调试用：NAKEDUI_DEMO_SCROLL=1200 时把页面钉在给定滚动位置，方便截图
    if (const char* s = std::getenv("NAKEDUI_DEMO_SCROLL")) {
        const int target = std::atoi(s);
        struct ScrollPin final : Widget {
            ScrollPin(ScrollArea* area, int y) : Widget(area), area_(area), y_(y) {
                setAnimated(true);
                setVisible(false);
            }
            bool animate(double) override {
                if (area_->scrollY() != y_) area_->setScrollOffset(0, y_);
                return true;
            }
            ScrollArea* area_;
            int y_;
        };
        new ScrollPin(scroll, target);
    }

    if (outRoot) *outRoot = root;
    return scroll;
}

Label* addFormRow(Widget* card, Layout* lay, const std::string& text, Widget* control) {
    Widget* row = addRow(card, lay, 12);
    auto* label = new Label(text, row);
    label->setMuted(true);
    label->setFontSize(9);
    label->setAlignment(AlignRight | AlignVCenter);
    label->setFixedSize(Size(row->dp(64), row->dp(30)));
    row->layout()->addWidget(label);
    row->layout()->addWidget(control, 1);
    return label;
}

}   // namespace demo