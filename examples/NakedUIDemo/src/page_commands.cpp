// 独立示例：工具条 · 命令组
#include "ui_helpers.h"
#include "nakedui/widgets/commandbutton.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {

Widget* makeCommandsPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "工具条与命令组 · Toolbar / CommandGroup",
                     "工具条按钮不建控件、直接按矩形命中绘制；支持图标+文字 / 纯图标 / 纯文字、纵向、溢出、"
                     "多行换行以及塞入真控件。命令组承载真正的 CommandButton，按 Large / Medium / Small 三档"
                     "自动适配，按钮之间保持 6dp 间距，翻页和切换都带动画。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. Toolbar 多种排版
    {
        Panel* card = addCard(root, lay, "工具条 · Toolbar 横向布局与嵌入控件",
                              "同一套 Toolbar 支持三种 ButtonStyle、分隔线、弹簧、下拉菜单、切换按钮以及任意真控件。");
        auto* echo = new Label("点一下工具条或命令组", card);
        echo->setMuted(true);
        echo->setFontSize(9);

        auto* bar1 = new Toolbar(Toolbar::Orientation::Horizontal, card);
        bar1->setButtonStyle(Toolbar::ButtonStyle::TextUnderIcon);
        bar1->setItemHeight(44);
        bar1->addButton(1, "新建", IconId::NewSymbol);
        bar1->addButton(2, "打开", IconId::Open);
        bar1->addButton(3, "保存", IconId::Save);
        bar1->addSeparator();
        bar1->addToggle(4, "网格", IconId::Grid, "网格显示（可切换）");
        bar1->addDropDown(5, "导出", IconId::Folder,
                          {MenuItem{"导出 PNG", 51}, MenuItem{"导出 PDF", 52}, MenuItem{"导出 SVG", 53}});
        bar1->addSpacer();
        bar1->addButton(6, "设置", IconId::Settings);
        card->layout()->addWidget(bar1);

        auto* bar2 = new Toolbar(Toolbar::Orientation::Horizontal, card);
        bar2->setButtonStyle(Toolbar::ButtonStyle::IconOnly);
        bar2->addButton(11, "撤销", IconId::Undo);
        bar2->addButton(12, "重做", IconId::Redo);
        bar2->addSeparator();
        bar2->addButton(13, "放大", IconId::ZoomIn);
        bar2->addButton(14, "缩小", IconId::ZoomOut);
        bar2->addButton(15, "铺满", IconId::Eye);
        bar2->addSeparator();
        bar2->addButton(16, "删除", IconId::Trash);
        bar2->setItemEnabled(16, false);
        card->layout()->addWidget(bar2);

        auto* bar3 = new Toolbar(Toolbar::Orientation::Horizontal, card);
        bar3->setButtonStyle(Toolbar::ButtonStyle::TextOnly);
        bar3->addButton(21, "左对齐");
        bar3->addToggle(22, "等宽", IconId::None);
        bar3->addButton(23, "右对齐");
        bar3->addSeparator();
        auto* search = new LineEdit(bar3);
        search->setPlaceholder("搜索图纸…");
        search->setMinimumSize(Size(card->dp(170), card->dp(28)));
        bar3->addWidget(search);
        auto* combo = new ComboBox(bar3);
        combo->setItems({"全部专业", "管道", "设备", "仪表"});
        combo->setCurrentIndex(0);
        combo->setMinimumSize(Size(card->dp(112), card->dp(28)));
        bar3->addWidget(combo);
        card->layout()->addWidget(bar3);

        bar1->clicked.connect([echo](int id) { echo->setText("工具条 clicked id=" + std::to_string(id)); });
        bar1->toggled.connect([echo](int id, bool on) {
            echo->setText("工具条 toggled id=" + std::to_string(id) + " → " + (on ? "开" : "关"));
        });
        bar1->menuTriggered.connect([echo](int itemId, int chosen) {
            echo->setText("导出菜单 id=" + std::to_string(itemId) + " 选了 " + std::to_string(chosen));
        });
        bar2->clicked.connect([echo](int id) { echo->setText("图标条 clicked id=" + std::to_string(id)); });

        card->layout()->addWidget(echo);
    }

    // 2. Toolbar 窄条、换行、纵向
    {
        Panel* card = addCard(root, lay, "工具条 · 窄条溢出 / 多行换行 / 纵向",
                              "窄条右侧自动出现折叠溢出按钮，hover/按下底色一直铺满到右边缘；换行模式按宽度自动折行。");
        Widget* row = addRow(card, card->layout(), 18);
        Layout* rl = row->layout();

        auto* narrowCol = new Widget(row);
        narrowCol->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 6)));
        auto* narrowCap = new Label("窄条 · 溢出按钮贴右贯通", narrowCol);
        narrowCap->setMuted(true);
        narrowCap->setFontSize(9);
        narrowCol->layout()->addWidget(narrowCap);
        auto* narrow = new Toolbar(Toolbar::Orientation::Horizontal, narrowCol);
        narrow->setButtonStyle(Toolbar::ButtonStyle::TextUnderIcon);
        narrow->setMinimumSize(Size(row->dp(330), row->dp(48)));
        for (int i = 0; i < 8; ++i) narrow->addButton(100 + i, "操作" + std::to_string(i + 1), IconId::Grid);
        narrow->setOverflowEnabled(true);
        narrowCol->layout()->addWidget(narrow);
        rl->addWidget(narrowCol);

        auto* wrapCol = new Widget(row);
        wrapCol->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 6)));
        auto* wrapCap = new Label("多行换行 · maxRows=2", wrapCol);
        wrapCap->setMuted(true);
        wrapCap->setFontSize(9);
        wrapCol->layout()->addWidget(wrapCap);
        auto* wrap = new Toolbar(Toolbar::Orientation::Horizontal, wrapCol);
        wrap->setWrapEnabled(true);
        wrap->setPreferredRows(2);
        wrap->setMaxRows(2);
        wrap->setButtonStyle(Toolbar::ButtonStyle::TextOnly);
        wrap->setMinimumSize(Size(row->dp(380), row->dp(76)));
        for (int i = 0; i < 10; ++i) wrap->addButton(200 + i, "按钮 " + std::to_string(i + 1));
        wrapCol->layout()->addWidget(wrap);
        rl->addWidget(wrapCol, 1);

        auto* vertCol = new Widget(row);
        vertCol->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 6)));
        auto* vertCap = new Label("纵向工具条", vertCol);
        vertCap->setMuted(true);
        vertCap->setFontSize(9);
        vertCol->layout()->addWidget(vertCap);
        auto* vert = new Toolbar(Toolbar::Orientation::Vertical, vertCol);
        vert->setButtonStyle(Toolbar::ButtonStyle::IconOnly);
        vert->setMinimumSize(Size(row->dp(42), row->dp(120)));
        vert->addButton(301, "选择", IconId::Grid);
        vert->addButton(302, "插入", IconId::Plus);
        vert->addButton(303, "删除", IconId::Trash);
        vertCol->layout()->addWidget(vert);
        rl->addWidget(vertCol);
    }

    // 3. CommandGroup 三档尺寸
    {
        Panel* card = addCard(root, lay, "命令组 · CommandGroup（Large / Medium / Small）",
                              "组内按钮是真正的 RibbonButton 风格 CommandButton，按钮间距统一为 6dp；"
                              "Large 图标在上文字在下，Medium / Small 图标在左文字在右，组宽不足时整组按翻页箭头切换。");
        auto* echo = new Label("命令组：当前选中 0", card);
        echo->setMuted(true);
        echo->setFontSize(9);

        auto* rowLarge = addRow(card, card->layout(), 10);
        auto* large = new CommandGroup(CommandGroup::Orientation::Horizontal, rowLarge);
        large->setItemSize(CommandButtonSize::Large);
        large->setHost(CommandGroup::Host::Ribbon);
        large->addButton("选择", IconId::Grid);
        large->addButton("焊缝", IconId::NewSymbol);
        large->addButton("支架", IconId::Open);
        large->addButton("法兰", IconId::Copy);
        large->addButton("修剪", IconId::Trim);
        large->addButton("标注", IconId::Leader);
        large->addSeparator();
        large->addButton("设置", IconId::Settings);
        large->setCurrentIndex(0);
        rowLarge->layout()->addWidget(large, 1);
        large->buttonClicked.connect([echo](int i) { echo->setText("Large 命令组点中第 " + std::to_string(i) + " 个"); });

        auto* rowMedium = addRow(card, card->layout(), 10);
        auto* medium = new CommandGroup(CommandGroup::Orientation::Horizontal, rowMedium);
        medium->setItemSize(CommandButtonSize::Medium);
        medium->addButton("网格", IconId::Grid);
        medium->addButton("标尺", IconId::Leader);
        auto* captureBtn = medium->addButton("捕捉", IconId::Grid);
        captureBtn->setChecked(true);
        medium->addSeparator();
        medium->addButton("缩放", IconId::ZoomIn);
        medium->addButton("铺满", IconId::Eye);
        medium->setCurrentIndex(2);
        rowMedium->layout()->addWidget(medium, 0);
        medium->buttonClicked.connect([echo](int i) { echo->setText("Medium 命令组点中第 " + std::to_string(i) + " 个"); });

        auto* small = new CommandGroup(CommandGroup::Orientation::Horizontal, rowMedium);
        small->setItemSize(CommandButtonSize::Small);
        small->addButton("复制", IconId::Copy);
        small->addButton("粘贴", IconId::Paste);
        small->addButton("命令", IconId::NewSymbol);
        small->addSeparator();
        small->addButton("修剪", IconId::Trim);
        small->setCurrentIndex(3);
        small->setEnabled(false);
        rowMedium->layout()->addWidget(small, 0);
        rowMedium->layout()->addStretch(1);

        card->layout()->addWidget(echo);

        auto* rowNarrow = addRow(card, card->layout(), 10);
        auto* narrowGroup = new CommandGroup(CommandGroup::Orientation::Horizontal, rowNarrow);
        narrowGroup->setItemSize(CommandButtonSize::Medium);
        narrowGroup->setMinimumSize(Size(0, card->dp(36)));
        const IconId icons[] = {IconId::Grid, IconId::NewSymbol, IconId::Open,
                                IconId::Copy, IconId::Trim, IconId::Leader};
        for (int i = 0; i < 12; ++i)
            narrowGroup->addButton("命令" + std::to_string(i + 1), icons[i % 6]);
        narrowGroup->setCurrentIndex(0);
        rowNarrow->layout()->addWidget(narrowGroup, 1);
        narrowGroup->buttonClicked.connect([echo](int i) {
            echo->setText("窄命令组点中第 " + std::to_string(i) + " 个（可翻页）");
        });

        // 垂直命令组：高度受限时上下出现翻页箭头，滚轮/方向键/按钮都能翻页。
        auto* rowVertical = addRow(card, card->layout(), 10);
        auto* vHint = new Label("垂直命令组（高度不足时上下箭头翻页）", rowVertical);
        vHint->setMuted(true);
        rowVertical->layout()->addWidget(vHint);
        auto* vEcho = new Label("垂直命令组：当前选中 0", card);
        vEcho->setMuted(true);
        auto* vRow = addRow(card, card->layout(), 10);
        auto* verticalGroup = new CommandGroup(CommandGroup::Orientation::Vertical, vRow);
        verticalGroup->setItemSize(CommandButtonSize::Medium);
        const IconId vIcons[] = {IconId::Grid, IconId::NewSymbol, IconId::Open, IconId::Copy,
                                 IconId::Trim, IconId::Leader, IconId::Settings, IconId::Save};
        for (int i = 0; i < 10; ++i)
            verticalGroup->addButton("垂直命令 " + std::to_string(i + 1), vIcons[i % 8]);
        verticalGroup->setCurrentIndex(0);
        verticalGroup->setFixedSize(Size(vRow->dp(180), vRow->dp(156)));
        vRow->layout()->addWidget(verticalGroup);
        auto* vPrev = new Button("上一页", vRow);
        auto* vNext = new Button("下一页", vRow);
        vRow->layout()->addWidget(vPrev);
        vRow->layout()->addWidget(vNext);
        vRow->layout()->addStretch(1);
        verticalGroup->buttonClicked.connect([vEcho](int i) {
            vEcho->setText("垂直命令组点中第 " + std::to_string(i) + " 个");
        });
        vPrev->clicked.connect([verticalGroup] { verticalGroup->scrollPage(-1); });
        vNext->clicked.connect([verticalGroup] { verticalGroup->scrollPage(1); });
        card->layout()->addWidget(vEcho);
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo