// 独立示例：勾选 · 单选 · 开关 · 分段控制器
#include "ui_helpers.h"

#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {

Widget* makeSelectionPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "选择控件 · CheckBox / RadioButton / Switch / SegmentedControl",
                     "勾选、单选、开关共用一套尺寸与状态体系：空 / 勾选 / 半选 / 禁用都有明确样式；"
                     "分段控制器使用 6dp 段间距与 220ms 滑块滑动，并带 hover 淡入。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. CheckBox
    {
        Panel* card = addCard(root, lay, "勾选框 · CheckBox",
                              "普通、选中、三态（空 → 勾 → 半选循环）、禁用已选 / 禁用未选；"
                              "尺寸与圆角由主题 CheckStyle 统一给出。");
        Widget* row = addRow(card, card->layout(), 14);
        Layout* rl = row->layout();
        auto* c1 = new CheckBox("自动保存", row);
        c1->setChecked(true);
        auto* c2 = new CheckBox("显示网格", row);
        auto* c3 = new CheckBox("三态（半选）", row);
        c3->setTristate(true);
        c3->setIndeterminate(true);
        c3->setToolTip("点一下：空 → 勾 → 半选 循环");
        auto* c4 = new CheckBox("禁用 · 已选", row);
        c4->setChecked(true);
        c4->setEnabled(false);
        auto* c5 = new CheckBox("禁用 · 未选", row);
        c5->setEnabled(false);
        for (CheckBox* c : {c1, c2, c3, c4, c5}) rl->addWidget(c);
        rl->addStretch(1);
        auto* echo = new Label("自动保存：开", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);
        c1->toggled.connect([echo](bool on) { echo->setText(std::string("自动保存：") + (on ? "开" : "关")); });
        c2->toggled.connect([echo](bool on) { echo->setText(std::string("显示网格：") + (on ? "开" : "关")); });
        c3->toggled.connect([echo](bool on) { echo->setText(std::string("三态：") + (on ? "开" : "关")); });
    }

    // 2. RadioButton 分组
    {
        Panel* card = addCard(root, lay, "单选框 · RadioButton",
                              "同一父控件下的 RadioButton 自动互斥；下面两组分别放在各自容器里，互不影响。");
        Widget* row = addRow(card, card->layout(), 28);
        Layout* rl = row->layout();

        auto* groupA = new Widget(row);
        groupA->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), 10)));
        auto* a1 = new RadioButton("按编号", groupA);
        auto* a2 = new RadioButton("按规格", groupA);
        auto* a3 = new RadioButton("按材质", groupA);
        a2->setChecked(true);
        auto* a4 = new RadioButton("禁用", groupA);
        a4->setEnabled(false);
        for (RadioButton* r : {a1, a2, a3, a4}) groupA->layout()->addWidget(r);
        rl->addWidget(groupA);

        auto* groupB = new Widget(row);
        groupB->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), 10)));
        auto* b1 = new RadioButton("平面图", groupB);
        auto* b2 = new RadioButton("轴测图", groupB);
        auto* b3 = new RadioButton("三维视图", groupB);
        b1->setChecked(true);
        for (RadioButton* r : {b1, b2, b3}) groupB->layout()->addWidget(r);
        rl->addWidget(groupB);
        rl->addStretch(1);

        auto* echo = new Label("当前：按规格 / 平面图", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);
        for (RadioButton* r : {a1, a2, a3}) {
            const std::string text = r->text();
            r->clicked.connect([echo, text]() { echo->setText("排序：" + text); });
        }
        for (RadioButton* r : {b1, b2, b3}) {
            const std::string text = r->text();
            r->clicked.connect([echo, text]() { echo->setText("视图：" + text); });
        }
    }

    // 3. Switch
    {
        Panel* card = addCard(root, lay, "开关 · Switch",
                              "开关与勾选语义一致、外形不同；开启/关闭、禁用开启/禁用关闭以及带说明文字的状态。");
        Widget* row = addRow(card, card->layout(), 16);
        Layout* rl = row->layout();
        auto* s1 = new Switch("自动更新", row);
        s1->setChecked(true);
        auto* s2 = new Switch("自动保存", row);
        auto* s3 = new Switch("禁止编辑", row);
        s3->setEnabled(false);
        auto* s4 = new Switch("只读（已开启）", row);
        s4->setChecked(true);
        s4->setEnabled(false);
        auto* s5 = new Switch("无文字开关", row);
        s5->setChecked(true);
        for (Switch* s : {s1, s2, s3, s4, s5}) rl->addWidget(s);
        rl->addStretch(1);
        auto* echo = new Label("自动更新：开", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);
        s1->toggled.connect([echo](bool on) { echo->setText(std::string("自动更新：") + (on ? "开" : "关")); });
        s2->toggled.connect([echo](bool on) { echo->setText(std::string("自动保存：") + (on ? "开" : "关")); });
    }

    // 4. SegmentedControl
    {
        Panel* card = addCard(root, lay, "分段控制器 · SegmentedControl",
                              "相邻段保留 6dp 间距；选中滑块带滑动动画，未选中段有 hover 淡入与光晕，"
                              "点击 / 方向键 / Home / End 都能切换。");
        Widget* row = addRow(card, card->layout(), 12);
        Layout* rl = row->layout();

        auto* seg1 = new SegmentedControl(row);
        seg1->addItem("单页");
        seg1->addItem("连续");
        seg1->addItem("对开");
        seg1->setCurrentIndex(1);
        seg1->setMinimumSize(Size(row->dp(240), row->dp(30)));
        rl->addWidget(seg1);

        auto* seg2 = new SegmentedControl(row);
        for (const char* t : {"网格", "实体", "线框", "着色", "隐藏线"}) seg2->addItem(t);
        seg2->setCurrentIndex(0);
        seg2->setMinimumSize(Size(row->dp(360), row->dp(30)));
        rl->addWidget(seg2);

        auto* seg3 = new SegmentedControl(row);
        seg3->addItem("小");
        seg3->addItem("中");
        seg3->addItem("大");
        seg3->setCurrentIndex(2);
        seg3->setEnabled(false);
        rl->addWidget(seg3);
        rl->addStretch(1);

        auto* echo = new Label("分段 1：连续", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        seg1->currentChanged.connect([seg1, echo](int i) {
            echo->setText("分段 1：" + (i >= 0 ? seg1->itemText(i) : std::string("未选")));
        });
        seg2->currentChanged.connect([seg2, echo](int i) {
            echo->setText("显示模式：" + (i >= 0 ? seg2->itemText(i) : std::string("未选")));
        });
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo