// 独立示例：文本输入 · 多行编辑 · 下拉框 · 面包屑
#include "ui_helpers.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {

Widget* makeTextInputsPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "文本与选择输入 · LineEdit / PlainTextEdit / ComboBox / FontComboBox / Breadcrumb",
                     "单行支持占位、口令、只读、禁用与输入法；多行带行号、软换行与撤销；"
                     "下拉框是窗口浮层列表，可输入模式按当前文字过滤；字体下拉带实时字体列表。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. LineEdit
    {
        Panel* card = addCard(root, lay, "单行输入 · LineEdit",
                              "空占位、已填充、口令掩码、只读、禁用五种典型状态；聚焦时外圈有 8px 渐变光晕。");
        Layout* cl = card->layout();
        auto* name = new LineEdit(card);
        name->setPlaceholder("管段名称，例如 A-101 / DN150 主蒸汽");
        addFormRow(card, cl, "占位", name);

        auto* filled = new LineEdit(card);
        filled->setText("A-101 管段平面图");
        addFormRow(card, cl, "已填充", filled);

        auto* password = new LineEdit(card);
        password->setEchoMode(LineEdit::EchoMode::Password);
        password->setText("pipe-2026");
        password->setPlaceholder("口令");
        addFormRow(card, cl, "口令", password);

        auto* locked = new LineEdit(card);
        locked->setText("PIPE-WORKS\\王利峰（只读）");
        locked->setReadOnly(true);
        addFormRow(card, cl, "只读", locked);

        auto* disabled = new LineEdit(card);
        disabled->setText("禁用状态不可编辑");
        disabled->setEnabled(false);
        addFormRow(card, cl, "禁用", disabled);

        auto* echo = new Label("名称：A-101 管段平面图", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        cl->addWidget(echo);
        filled->textChanged.connect([echo](const std::string& t) {
            echo->setText("名称：" + (t.empty() ? std::string("（空）") : t));
        });
    }

    // 2. PlainTextEdit
    {
        Panel* card = addCard(root, lay, "多行编辑 · PlainTextEdit",
                              "行号栏 + 软换行 + Ctrl+Z 撤销；只读实例可用于日志/说明文本。");
        Layout* cl = card->layout();
        auto* notes = new PlainTextEdit(card);
        notes->setLineNumbersVisible(true);
        notes->setMinimumSize(Size(0, card->dp(130)));
        notes->setPlainText(
            "// 单位：mm\n"
            "管段 DN150，3 号轴线，焊缝 W-1001 ~ W-1014。\n"
            "这一行故意写得很长，用来验证软换行：窄窗口里应当自动折成多行，行号栏只标逻辑行号。");
        cl->addWidget(notes);

        auto* state = new Label("多行文本：3 行", card);
        state->setMuted(true);
        state->setFontSize(9);
        cl->addWidget(state);
        notes->textChanged.connect([state, notes](const std::string&) {
            state->setText("多行文本：" + std::to_string(notes->lineCount()) + " 行 · " +
                           std::to_string(notes->byteLength()) + " 字节");
        });

        auto* logView = new PlainTextEdit(card);
        logView->setLineNumbersVisible(true);
        logView->setReadOnly(true);
        logView->setMinimumSize(Size(0, card->dp(84)));
        logView->setPlainText("[12:00:01] 只读多行编辑：可选择、滚动，但不可修改\n"
                              "[12:00:02] 行号与软换行均可独立开关");
        cl->addWidget(logView);
    }

    // 3. ComboBox / FontComboBox
    {
        Panel* card = addCard(root, lay, "下拉选择 · ComboBox / FontComboBox",
                              "普通下拉、可输入下拉（候选随输入过滤）、禁用下拉与字体下拉；"
                              "箭头展开时带 180° 翻转动画，列表在窗口浮层中绘制。");
        Widget* row = addRow(card, card->layout(), 12);
        Layout* rl = row->layout();

        auto* combo = new ComboBox(row);
        combo->setItems({"暗色 · 现代", "暗色 · 工业", "跟随系统", "自定义品牌"});
        combo->setCurrentIndex(0);
        combo->setMinimumSize(Size(row->dp(160), row->dp(30)));
        rl->addWidget(combo);

        auto* editable = new ComboBox(row);
        editable->setItems({"DN50", "DN80", "DN100", "DN150", "DN200"});
        editable->setEditable(true);
        editable->setCurrentText("DN150");
        editable->setToolTip("直接打字可以填列表外的值，候选按输入过滤");
        editable->setMinimumSize(Size(row->dp(130), row->dp(30)));
        rl->addWidget(editable);

        auto* disabled = new ComboBox(row);
        disabled->setItems({"A3 横向", "A4 纵向"});
        disabled->setCurrentIndex(0);
        disabled->setEnabled(false);
        disabled->setMinimumSize(Size(row->dp(130), row->dp(30)));
        rl->addWidget(disabled);

        auto* fonts = new FontComboBox(row);
        fonts->setCurrentFamily(theme().fontFamily);
        fonts->setMinimumSize(Size(row->dp(190), row->dp(30)));
        rl->addWidget(fonts);
        rl->addStretch(1);

        auto* echo = new Label("当前下拉：暗色 · 现代", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        combo->currentIndexChanged.connect([combo, echo](int) {
            echo->setText("当前下拉：" + combo->currentText());
        });
        editable->textChanged.connect([echo](const std::string& t) {
            echo->setText("规格输入：" + t);
        });
        fonts->familyChanged.connect([echo](const std::string& family) {
            echo->setText("当前字体：" + family);
        });
    }

    // 4. BreadcrumbBar
    {
        Panel* card = addCard(root, lay, "面包屑 · BreadcrumbBar",
                              "长路径自动从左侧折成省略号；点段发 pathActivated，双击空白段发 editRequested。");
        auto* crumb = new BreadcrumbBar(card);
        crumb->setPath("D:/QtProject/NakedUIDemo/src/page_text_inputs.cpp");
        card->layout()->addWidget(crumb);
        auto* crumbEcho = new Label("点任意一段 → pathActivated；双击 → editRequested", card);
        crumbEcho->setMuted(true);
        crumbEcho->setFontSize(9);
        card->layout()->addWidget(crumbEcho);
        crumb->pathActivated.connect([crumbEcho](std::string p) {
            crumbEcho->setText("已激活：" + (p.empty() ? std::string("（根条目）") : p));
        });
        crumb->editRequested.connect([crumbEcho]() { crumbEcho->setText("editRequested：这里可以换成输入框"); });

        auto* shortCrumb = new BreadcrumbBar(card);
        shortCrumb->setPath("项目 / 管段 / DN150");
        card->layout()->addWidget(shortCrumb);
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo