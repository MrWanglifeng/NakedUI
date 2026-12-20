// 独立示例：导航与状态 · Sidebar / StatusBar / ChipRow
#include "ui_helpers.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {
namespace {

Widget* makeSidebarPage(Widget* parent, const std::string& title, IconId icon, const std::string& a,
                        const std::string& b) {
    auto* p = new Widget();
    p->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(12, 10, 12, 10), 8)));
    auto* h = new Label(title, p);
    h->setBold(true);
    p->layout()->addWidget(h);
    p->layout()->addWidget(new Button(a, p));
    p->layout()->addWidget(new Button(b, p));
    auto* chk = new CheckBox("启用 " + title, p);
    chk->setChecked(true);
    p->layout()->addWidget(chk);
    (void)icon;
    return p;
}

}   // namespace

Widget* makeNavigationPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "导航与状态 · Sidebar / StatusBar / ChipRow",
                     "侧栏是窄轨图标条 + 可折叠的页面面板；状态栏左侧临时消息、右侧常驻槽位；"
                     "ChipRow 把“标签 + 控件”组成紧凑的一行，适合状态栏与标题栏扩展。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. Sidebar
    {
        Panel* card = addCard(root, lay, "侧栏 · Sidebar",
                              "窄轨图标条 + 展开页；页内容是真控件，收起 / 展开有宽度动画，窄轨与展开态都有 hover/光晕。");
        Widget* row = addRow(card, card->layout(), 14);
        Layout* rl = row->layout();

        auto* sidebar = new Sidebar(Sidebar::Side::Left, row);
        // 不再 setFixedSize：固定宽会把收起/展开动画一帧拉回原宽；用逻辑总宽，
        // 让 Sidebar 在 Layout 里按当前动画帧宽度平滑挤出/收进。
        sidebar->setExpandedTotalWidth(310);
        sidebar->addPage(IconId::Settings, "属性",
                         makeSidebarPage(row, "属性", IconId::Settings, "编辑参数", "复制属性"));
        sidebar->addPage(IconId::Layers, "图层",
                         makeSidebarPage(row, "图层", IconId::Layers, "显示管道", "显示设备"));
        sidebar->addPage(IconId::Save, "设置",
                         makeSidebarPage(row, "设置", IconId::Save, "保存设置", "恢复默认"));
        sidebar->addPage(IconId::Info, "关于",
                         makeSidebarPage(row, "关于", IconId::Info, "版本信息", "检查更新"));
        sidebar->setCurrentIndex(0);
        sidebar->setCollapsed(false);
        rl->addWidget(sidebar);

        auto* ops = new Widget(row);
        ops->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 8)));
        auto* collapseBtn = new Button("收起 / 展开", ops);
        ops->layout()->addWidget(collapseBtn);
        auto* state = new Label("侧栏状态：展开", ops);
        state->setMuted(true);
        state->setFontSize(9);
        ops->layout()->addWidget(state);
        auto* gripCombo = new ComboBox(ops);
        gripCombo->setItems({"抓手：边框中间（默认）", "抓手：内部", "抓手：外部", "抓手：不绘制"});
        gripCombo->setCurrentIndex(0);
        gripCombo->setMinimumSize(Size(row->dp(158), row->dp(26)));
        ops->layout()->addWidget(gripCombo);
        gripCombo->currentIndexChanged.connect([sidebar](int i) {
            switch (i) {
            case 1: sidebar->setGripPlacement(Sidebar::GripPlacement::Inside); break;
            case 2: sidebar->setGripPlacement(Sidebar::GripPlacement::Outside); break;
            case 3: sidebar->setGripPlacement(Sidebar::GripPlacement::None); break;
            default: sidebar->setGripPlacement(Sidebar::GripPlacement::BorderMiddle); break;
            }
        });
        auto* pageEcho = new Label("当前侧栏页 index=0", ops);
        pageEcho->setMuted(true);
        pageEcho->setFontSize(9);
        ops->layout()->addWidget(pageEcho);
        ops->layout()->addStretch(1);
        collapseBtn->clicked.connect([sidebar, state]() {
            sidebar->setCollapsed(!sidebar->isCollapsed());
            state->setText(std::string("侧栏状态：") + (sidebar->isCollapsed() ? "收起" : "展开"));
        });
        sidebar->currentIndexChanged.connect([pageEcho](int i) {
            pageEcho->setText("当前侧栏页 index=" + std::to_string(i));
        });
        rl->addWidget(ops, 1);
    }

    // 2. StatusBar
    {
        Panel* card = addCard(root, lay, "状态栏 · StatusBar",
                              "左侧 showMessage 显示临时消息，右侧按 sizeHint 摆放常驻槽位（缩放、单位、状态提示）。");
        auto* bar = new StatusBar(card);
        bar->showMessage("就绪 · 8 个对象已选中");
        bar->addPermanentWidget(new Button("100%"));
        bar->addPermanentWidget(new Button("毫米"));
        bar->addPermanentWidget(new Button("捕捉: 开"));
        card->layout()->addWidget(bar);

        Widget* row = addRow(card, card->layout(), 8);
        auto* b1 = new Button("显示临时消息", row);
        auto* b2 = new Button("显示长消息", row);
        auto* b3 = new Button("清空消息", row);
        for (Button* b : {b1, b2, b3}) row->layout()->addWidget(b);
        row->layout()->addStretch(1);
        b1->clicked.connect([bar]() { bar->showMessage("已保存当前图纸 · A-101"); });
        b2->clicked.connect([bar]() {
            bar->showMessage("正在导出 PDF：包含 12 张图纸、3 份材料表与 2 份计算书，请稍候……");
        });
        b3->clicked.connect([bar]() { bar->showMessage(""); });
    }

    // 3. ChipRow
    {
        Panel* card = addCard(root, lay, "信息条 · ChipRow",
                              "把若干“标签 + 控件”横向紧凑排成一行；间隔、内边距与圆角都由参数控制，适合工具区与状态栏。");
        auto* chips = new ChipRow(8, 6, 4, card);
        chips->addLabel("自动保存");
        auto* chipSwitch = new Switch();
        chipSwitch->setChecked(true);
        chips->addWidget(chipSwitch);
        chips->addLabel("同步");
        auto* syncBtn = new Button("立即同步");
        chips->addWidget(syncBtn);
        chips->addLabel("格式");
        auto* combo = new ComboBox();
        combo->setItems({"PDF", "DWG", "PNG"});
        combo->setCurrentIndex(0);
        combo->setMinimumSize(Size(card->dp(96), card->dp(26)));
        chips->addWidget(combo);
        card->layout()->addWidget(chips);

        auto* echo = new Label("自动保存：开 · 点击“立即同步”回显", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        chipSwitch->toggled.connect([echo](bool on) {
            echo->setText(std::string("自动保存：") + (on ? "开" : "关"));
        });
        syncBtn->clicked.connect([echo]() { echo->setText("已触发立即同步"); });
        combo->currentIndexChanged.connect([combo, echo](int) {
            echo->setText("导出格式：" + combo->currentText());
        });
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo