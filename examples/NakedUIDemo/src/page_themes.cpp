// 独立示例：主题总览与切换（2 基础 + 10 现代主题）
#include "demo_app.h"
#include "ui_helpers.h"

#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {
namespace {

class ThemePreview final : public Widget {
public:
    ThemePreview(const Theme& t, Widget* parent) : Widget(parent), t_(t) {}
    Size sizeHint() const override { return Size(dp(290), dp(96)); }
    Size minimumSizeHint() const override { return Size(dp(230), dp(96)); }

    void paint(Canvas& c) override {
        const Rect r = rect();
        const int rad = std::max(2, dp(t_.radius));
        c.fillRoundRect(r, rad, t_.windowBackground);
        c.strokeRoundRect(r, rad, t_.border, std::max(1, dp(1)));
        const int pad = dp(10);
        // 模拟三个表面 + 主色 + 文字块
        const int h = r.h - pad * 2;
        int x = r.x + pad;
        const Color swatches[] = {t_.surface, t_.surfaceAlt, t_.controlBg, t_.accent, t_.success, t_.warning, t_.danger};
        const int n = static_cast<int>(sizeof(swatches) / sizeof(swatches[0]));
        const int sw = dp(24);
        const int gap = dp(6);
        for (int i = 0; i < n; ++i) {
            c.fillRoundRect(Rect(x, r.y + pad, sw, dp(26)), std::max(2, dp(5)), swatches[i]);
            x += sw + gap;
        }
        c.setFont(FontSpec{t_.fontFamily, t_.fontNormal, true, false});
        c.drawText(Rect(r.x + pad, r.y + pad + dp(36), r.w - pad * 2, dp(20)), "Aa 主题文字 Text",
                   t_.textPrimary, AlignLeft | AlignVCenter);
        c.setFont(FontSpec{t_.fontFamily, t_.fontSmall, false, false});
        c.drawText(Rect(r.x + pad, r.y + pad + dp(56), r.w - pad * 2, dp(16)),
                   "次要文字 · 圆角 " + std::to_string(t_.radius) + "dp · 控件高 " + std::to_string(t_.controlHeight) + "dp",
                   t_.textSecondary, AlignLeft | AlignVCenter);
        (void)h;
    }

private:
    Theme t_;
};

}   // namespace

Widget* makeThemesPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "主题系统 · 2 套基础主题 + 10 套现代主题",
                     "所有颜色、圆角、间距、字号、动效毫秒与光晕总开关都由 Theme token 驱动。"
                     "下方每张卡片可直接点击“应用主题”，标题栏右侧的下拉框也会保持同步；点击标题栏“光晕”开关可验证主题级光效控制。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 当前主题控制卡
    {
        Panel* card = addCard(root, lay, "主题切换入口",
                              "标题栏右侧一直显示“主题”下拉框（全部 12 套主题）与“光晕”总开关；本页的按钮也可切换，方便逐个对比。");
        Widget* row = addRow(card, card->layout(), 10);
        auto* status = new Label("", row);
        status->setBold(true);
        row->layout()->addWidget(status);
        auto* note = new Label("切换到任意主题：控件会立即重绘，带过渡动效。", row);
        note->setMuted(true);
        note->setFontSize(9);
        row->layout()->addWidget(note);
        row->layout()->addStretch(1);
        // 用标题栏同步入口做演示按钮
        auto* cycle = new Button("循环下一套主题", row);
        cycle->clicked.connect([status]() {
            static int idx = 0;
            idx = (idx + 1) % Theme::builtinThemeCount();
            demo::applyThemeIndex(idx);
            const ThemePresetInfo info = Theme::builtinThemeInfo(idx);
            status->setText("当前主题：" + info.name + (info.dark ? "（暗色）" : "（亮色）"));
        });
        row->layout()->addWidget(cycle);
        status->setText("当前主题可通过标题栏“主题”下拉框切换");
    }

    // 12 套主题预览卡片，每行 3 张
    {
        const int count = Theme::builtinThemeCount();
        const int cols = 3;
        for (int start = 0; start < count; start += cols) {
            Widget* row = addRow(root, lay, 12);
            Layout* rl = row->layout();
            for (int i = start; i < start + cols && i < count; ++i) {
                const Theme t = Theme::builtinTheme(i);
                const ThemePresetInfo info = Theme::builtinThemeInfo(i);
                auto* card = new Panel(row);
                card->setBackground(theme().surface);
                card->setBorderColor(theme().border);
                card->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(12, 12, 12, 12), 8)));

                auto* header = new Widget(card);
                header->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), 8)));
                auto* idxLabel = new Label(std::to_string(i + 1), header);
                idxLabel->setMuted(true);
                idxLabel->setFontSize(9);
                header->layout()->addWidget(idxLabel);
                auto* name = new Label(info.name, header);
                name->setBold(true);
                name->setFontSize(10);
                header->layout()->addWidget(name);
                auto* mode = new Label(info.dark ? "暗色" : "亮色", header);
                mode->setMuted(true);
                mode->setFontSize(8);
                header->layout()->addWidget(mode);
                header->layout()->addStretch(1);
                card->layout()->addWidget(header);

                auto* preview = new ThemePreview(t, card);
                preview->setMinimumSize(Size(0, card->dp(92)));
                card->layout()->addWidget(preview);

                auto* apply = new Button("应用此主题", card);
                apply->setFontSize(9);
                apply->clicked.connect([i]() { demo::applyThemeIndex(i); });
                card->layout()->addWidget(apply);

                rl->addWidget(card, 1);
            }
            for (int i = count - start; i < cols; ++i) {
                auto* spacer = new Widget(row);
                rl->addWidget(spacer, 1);
            }
        }
    }

    // 当前主题下的全套控件快照
    {
        Panel* card = addCard(root, lay, "当前主题实时快照",
                              "切换任意主题后，下面这些控件立即换皮；光晕开关关闭后，按钮与输入框都不再外发光。");
        Widget* row = addRow(card, card->layout(), 10);
        Layout* rl = row->layout();
        auto* b1 = new Button("主要", row);
        b1->setVariant(ButtonVariant::Primary);
        auto* b2 = new Button("次要", row);
        auto* b3 = new Button("危险", row);
        b3->setVariant(ButtonVariant::Danger);
        auto* edit = new LineEdit(row);
        edit->setPlaceholder("聚焦看 8px 渐变光晕");
        edit->setMinimumSize(Size(row->dp(190), row->dp(32)));
        auto* spinner = new SpinBox(row);
        spinner->setRange(0, 100);
        spinner->setValue(48);
        spinner->setSuffix(" %");
        spinner->setMinimumSize(Size(row->dp(120), row->dp(32)));
        auto* combo = new ComboBox(row);
        combo->setItems({"选项一", "选项二", "选项三"});
        combo->setCurrentIndex(1);
        combo->setMinimumSize(Size(row->dp(120), row->dp(32)));
        auto* color = new ColorButton(row);
        color->setColor(theme().accent);
        for (Widget* w : std::initializer_list<Widget*>{b1, b2, b3, edit, spinner, combo, color}) rl->addWidget(w);
        rl->addStretch(1);

        Widget* row2 = addRow(card, card->layout(), 14);
        Layout* r2 = row2->layout();
        auto* cb = new CheckBox("勾选", row2);
        cb->setChecked(true);
        auto* rb = new RadioButton("单选", row2);
        rb->setChecked(true);
        auto* sw = new Switch("开关", row2);
        sw->setChecked(true);
        auto* slider = new Slider(row2);
        slider->setRange(0, 100);
        slider->setValue(60);
        slider->setMinimumSize(Size(row2->dp(180), row2->dp(30)));
        auto* seg = new SegmentedControl(row2);
        seg->addItem("甲");
        seg->addItem("乙");
        seg->addItem("丙");
        seg->setCurrentIndex(1);
        seg->setMinimumSize(Size(row2->dp(190), row2->dp(30)));
        for (Widget* w : std::initializer_list<Widget*>{cb, rb, sw, slider, seg}) r2->addWidget(w);
        r2->addStretch(1);
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo