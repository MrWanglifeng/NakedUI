// 独立示例：容器 · GroupBox / CardGroupBox / ContentPanel / Panel / TabWidget
#include "ui_helpers.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {

Widget* makeContainersPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "容器与标签页 · Panel / GroupBox / CardGroupBox / ContentPanel / TabWidget",
                     "GroupBox 一套实现两种外观（Frame 描边框 / Card 卡片 + 标题带）；ContentPanel 统一内边距与圆角裁剪；"
                     "TabWidget 标签条自绘、页面是真控件，支持图标、禁用标签与可关闭标签。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. GroupBox / CardGroupBox / ContentPanel
    {
        Panel* card = addCard(root, lay, "分组与容器 · GroupBox / CardGroupBox / ContentPanel",
                              "Frame 是带边框的分组；Card 是带标题带与左侧强调条的卡片分组；ContentPanel 只负责统一包裹内容。");
        Widget* row = addRow(card, card->layout(), 14);
        Layout* rl = row->layout();

        auto* frameBox = new GroupBox("线型与标注", row);
        frameBox->addContentWidget(new Button("线宽  0.35 mm"));
        frameBox->addContentWidget(new Button("线型  实线"));
        frameBox->addContentWidget(new Button("标注  箭头 + 文字"));

        auto* cardBox = new CardGroupBox("打印设置", row);
        cardBox->addContentWidget(new Button("纸张  A3 横向"));
        cardBox->addContentWidget(new Button("比例  1:100"));
        cardBox->addContentWidget(new Button("输出  PDF"));

        auto* contentPanel = new ContentPanel(row);
        contentPanel->addContentWidget(new Button("ContentPanel：内边距统一给"));
        contentPanel->addContentWidget(new Button("圆角裁剪贴着面板走"));
        auto* cpCheck = new CheckBox("保持比例", contentPanel);
        cpCheck->setChecked(true);
        contentPanel->addContentWidget(cpCheck);

        rl->addWidget(frameBox, 1);
        rl->addWidget(cardBox, 1);
        rl->addWidget(contentPanel, 1);
    }

    // 2. Panel 变体
    {
        Panel* card = addCard(root, lay, "面板 · Panel",
                              "默认跟随主题表面色；也可以显式覆盖底色/边框色，或设为透明纯容器用于排版。");
        Widget* row = addRow(card, card->layout(), 14);
        Layout* rl = row->layout();

        auto makePanel = [&](const std::string& title, const Color& bg, const Color& border) {
            auto* p = new Panel(row);
            p->setBackground(bg);
            p->setBorderColor(border);
            p->setMinimumSize(Size(row->dp(210), row->dp(104)));
            p->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(14, 12, 14, 12), 8)));
            auto* h = new Label(title, p);
            h->setBold(true);
            p->layout()->addWidget(h);
            auto* note = new Label("Panel 显式底色 + 描边，子控件照常参与布局与主题刷新。", p);
            note->setMuted(true);
            note->setWordWrap(true);
            note->setFontSize(9);
            p->layout()->addWidget(note);
            return p;
        };

        const Theme& t = theme();
        rl->addWidget(makePanel("主题表面", t.surface, t.border), 1);
        rl->addWidget(makePanel("强调淡底", t.accent.withAlpha(36), t.accent.withAlpha(120)), 1);
        rl->addWidget(makePanel("成功淡底", t.success.withAlpha(36), t.success.withAlpha(120)), 1);
        rl->addStretch(1);
    }

    // 3. TabWidget 完整特性
    {
        Panel* card = addCard(root, lay, "标签页 · TabWidget",
                              "页面状态保留、切页不重建；图标、禁用标签、可关闭标签都能单独控制。");
        auto* tabs = new TabWidget(card);
        tabs->setMinimumSize(Size(0, card->dp(210)));
        card->layout()->addWidget(tabs);

        auto makePage = [](const std::string& heading, const std::string& body) {
            auto* p = new Widget();
            p->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(14, 12, 14, 12), 8)));
            auto* h = new Label(heading, p);
            h->setBold(true);
            h->setFontSize(10);
            p->layout()->addWidget(h);
            auto* b = new Label(body, p);
            b->setWordWrap(true);
            b->setMuted(true);
            p->layout()->addWidget(b);
            p->layout()->addStretch(1);
            return p;
        };

        Widget* p1 = makePage("概览", "这一页只有文字；切走再回来，几何与可见性原样恢复。");
        Widget* p2 = makePage("输入", "页面状态会保留，比如下面这行输入的内容与开关状态。");
        auto* edit = new LineEdit(p2);
        edit->setText("切页再切回来，这段文字还在");
        p2->layout()->addWidget(edit);
        auto* sw = new Switch("随页保存的开关", p2);
        sw->setChecked(true);
        p2->layout()->addWidget(sw);
        Widget* p3 = makePage("设置", "页面里的控件也是真控件，勾选状态跟着页面留着。");
        auto* cb = new CheckBox("开机自动检查更新", p3);
        cb->setChecked(true);
        p3->layout()->addWidget(cb);
        Widget* p4 = makePage("禁用页", "setTabEnabled(3, false) 后不能点击切换到这一页。");
        Widget* p5 = makePage("可关闭页", "关闭按钮只发 tabCloseRequested，由调用方决定是否移除页面。");

        tabs->addTab("概览", p1);
        tabs->addTab("输入", p2);
        tabs->addTab("设置", p3);
        tabs->addTab("禁用", p4);
        tabs->addTab("可关闭", p5);
        tabs->setTabIcon(0, IconId::Info);
        tabs->setTabIcon(1, IconId::Text);
        tabs->setTabIcon(2, IconId::Settings);
        tabs->setTabIcon(3, IconId::Warning);
        tabs->setTabIcon(4, IconId::Close);
        tabs->setTabEnabled(3, false);
        tabs->setTabClosable(4, true);

        auto* echo = new Label("当前页 index=0", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        tabs->currentChanged.connect([echo](int i) {
            echo->setText(i < 0 ? "没有标签了" : "当前页 index=" + std::to_string(i));
        });
        tabs->tabCloseRequested.connect([tabs, echo](int i) {
            Widget* removed = tabs->removeTab(i);
            (void)removed;
            echo->setText("已请求关闭第 " + std::to_string(i) + " 页");
        });
    }

    // 4. 长短标签条
    {
        Panel* card = addCard(root, lay, "标签页 · 多标签与省略",
                              "标签条宽度不够时文字自动省略；仍能通过键盘左右切换。");
        auto* tabs = new TabWidget(card);
        tabs->setMinimumSize(Size(0, card->dp(130)));
        card->layout()->addWidget(tabs);
        const char* names[] = {"图纸总览", "管道", "设备", "仪表", "结构", "电气", "材料表", "计算书", "图签"};
        for (int i = 0; i < 9; ++i) {
            auto* p = new Widget();
            p->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(14, 12, 14, 12), 6)));
            auto* l = new Label(std::string("第 ") + std::to_string(i + 1) + " 页 · " + names[i], p);
            l->setMuted(true);
            p->layout()->addWidget(l);
            p->layout()->addStretch(1);
            tabs->addTab(names[i], p);
        }
        tabs->setCurrentIndex(2);
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo