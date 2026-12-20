// 独立示例：滑块 · 进度条 · 数字输入 · 取色器
#include "ui_helpers.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {
namespace {

ProgressBar* addMeterRow(Panel* card, const std::string& caption) {
    Widget* row = addRow(card, card->layout(), 10);
    auto* label = new Label(caption, row);
    label->setMuted(true);
    label->setFontSize(9);
    label->setMinimumSize(Size(row->dp(48), 0));
    row->layout()->addWidget(label);
    auto* bar = new ProgressBar(row);
    row->layout()->addWidget(bar, 1);
    return bar;
}

}   // namespace

Widget* makeNumericColorPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "数值与取色 · Slider / ProgressBar / SpinBox / ColorPicker",
                     "滑块与数字框是输入控件，进度条是输出控件；取色器包含可内嵌的色板面板、"
                     "RGB/HSV/Hex/Alpha 数值编辑器以及 ColorButton 浮层三种使用方式。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. Slider / ProgressBar
    {
        Panel* card = addCard(root, lay, "滑块与进度 · Slider / ProgressBar",
                              "滑块 hover 旋钮变色、拖动放大并带光晕；进度条支持确定态、带文字、自定义颜色与不确定态条纹。");
        Widget* sliderRow = addRow(card, card->layout(), 10);
        auto* sliderCaption = new Label("数值", sliderRow);
        sliderCaption->setMuted(true);
        sliderCaption->setFontSize(9);
        sliderRow->layout()->addWidget(sliderCaption);
        auto* slider = new Slider(sliderRow);
        slider->setRange(0, 100);
        slider->setValue(42);
        sliderRow->layout()->addWidget(slider, 1);
        auto* sliderValue = new Label("42", sliderRow);
        sliderValue->setBold(true);
        sliderValue->setMinimumSize(Size(sliderRow->dp(34), 0));
        sliderValue->setAlignment(AlignRight | AlignVCenter);
        sliderRow->layout()->addWidget(sliderValue);

        ProgressBar* driven = addMeterRow(card, "联动");
        driven->setValue(42);
        slider->valueChanged.connect([driven, sliderValue](int v) {
            driven->setValue(v);
            sliderValue->setText(std::to_string(v));
        });

        ProgressBar* done = addMeterRow(card, "已完成");
        done->setValue(100);
        ProgressStyle ok = done->style();
        ok.fill = theme().success;
        done->setStyle(ok);

        ProgressBar* warning = addMeterRow(card, "带文字");
        warning->setValue(65);
        warning->setTextVisible(true);
        warning->setText("导出中 65%");

        ProgressBar* busy = addMeterRow(card, "连接中");
        busy->setIndeterminate(true);

        Widget* disabledRow = addRow(card, card->layout(), 10);
        auto* disabledLabel = new Label("禁用滑块", disabledRow);
        disabledLabel->setMuted(true);
        disabledLabel->setFontSize(9);
        disabledRow->layout()->addWidget(disabledLabel);
        auto* disabledSlider = new Slider(disabledRow);
        disabledSlider->setRange(0, 50);
        disabledSlider->setValue(30);
        disabledSlider->setEnabled(false);
        disabledRow->layout()->addWidget(disabledSlider, 1);
    }

    // 2. SpinBox
    {
        Panel* card = addCard(root, lay, "数字输入 · SpinBox",
                              "三段式自绘箭头与输入区背景饱满填充；前缀 / 后缀只读，不可选中、删除或编辑，"
                              "文本左右各保留 3px 内间隙。");
        Widget* row = addRow(card, card->layout(), 12);
        Layout* rl = row->layout();
        auto* sp1 = new SpinBox(row);
        sp1->setRange(1, 2000);
        sp1->setValue(120);
        sp1->setSingleStep(5);
        sp1->setSuffix(" mm");
        sp1->setMinimumSize(Size(row->dp(142), row->dp(30)));
        rl->addWidget(sp1);

        auto* sp2 = new SpinBox(row);
        sp2->setRange(0, 100);
        sp2->setValue(42);
        sp2->setPrefix("Qty ");
        sp2->setWrapping(true);
        sp2->setToolTip("wrapping：到 100 再往上就是 0");
        sp2->setMinimumSize(Size(row->dp(124), row->dp(30)));
        rl->addWidget(sp2);

        auto* sp3 = new SpinBox(row);
        sp3->setRange(-50, 50);
        sp3->setValue(0);
        sp3->setButtonSymbols(SpinBox::ButtonSymbols::PlusMinus);
        sp3->setMinimumSize(Size(row->dp(104), row->dp(30)));
        rl->addWidget(sp3);

        auto* sp4 = new SpinBox(row);
        sp4->setRange(0, 999);
        sp4->setValue(88);
        sp4->setSuffix(" °C");
        sp4->setEnabled(false);
        sp4->setMinimumSize(Size(row->dp(124), row->dp(30)));
        rl->addWidget(sp4);
        rl->addStretch(1);

        auto* spinEcho = new Label("壁厚 120 mm", card);
        spinEcho->setMuted(true);
        spinEcho->setFontSize(9);
        card->layout()->addWidget(spinEcho);
        sp1->valueChanged.connect([spinEcho](int v) { spinEcho->setText("壁厚 " + std::to_string(v) + " mm"); });
        sp2->valueChanged.connect([spinEcho](int v) { spinEcho->setText("数量 " + std::to_string(v)); });
    }

    // 3. 内嵌 ColorPickerPanel / ColorEditor
    {
        Panel* card = addCard(root, lay, "内嵌取色器 · ColorPickerPanel / ColorEditor",
                              "左边是饱和度/明度板 + 色相条 + 透明度条 + 预设色；右边是 RGB/HSV/Hex/Alpha 数值编辑，两边实时同步。");
        Widget* row = addRow(card, card->layout(), 18);
        Layout* rl = row->layout();

        auto* panel = new ColorPickerPanel(row);
        panel->setColor(Color::rgba(0x4C, 0x8D, 0xFF, 0xC0));
        panel->setAlphaVisible(true);
        panel->setMinimumSize(Size(row->dp(260), row->dp(330)));
        rl->addWidget(panel);

        auto* editor = new ColorEditor(row);
        editor->setColor(panel->color());
        editor->setModel(ColorModel::Rgb);
        editor->setAlphaVisible(true);
        editor->setMinimumSize(Size(row->dp(280), row->dp(150)));
        rl->addWidget(editor, 1);

        auto* echo = new Label("当前颜色：#4C8DFFC0", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);
        panel->colorChanged.connect([editor, echo](const Color& c) {
            editor->setColor(c);
            echo->setText("当前颜色：R" + std::to_string(c.r) + " G" + std::to_string(c.g) +
                          " B" + std::to_string(c.b) + " A" + std::to_string(c.a));
        });
        editor->colorChanged.connect([panel, echo](const Color& c) {
            panel->setColor(c);
            echo->setText("数值编辑：R" + std::to_string(c.r) + " G" + std::to_string(c.g) +
                          " B" + std::to_string(c.b) + " A" + std::to_string(c.a));
        });
    }

    // 4. ColorButton 浮层
    {
        Panel* card = addCard(root, lay, "取色按钮 · ColorButton",
                              "点色块打开 ColorPickerPopup（含鼠标拾取颜色功能）；三个按钮分别展示 Alpha / 无 Alpha / 无 Hex 形态。");
        Widget* row = addRow(card, card->layout(), 14);
        Layout* rl = row->layout();
        auto* c1 = new ColorButton(row);
        c1->setColor(Color::fromHex(0x2FC18C));
        rl->addWidget(c1);
        auto* c2 = new ColorButton(row);
        c2->setColor(Color::rgba(0x4C, 0x8D, 0xFF, 0xB4));
        c2->setShowHex(false);
        rl->addWidget(c2);
        auto* c3 = new ColorButton(row);
        c3->setColor(Color::fromHex(0xE8A33D));
        c3->setShowAlpha(false);
        c3->setShowHex(false);
        rl->addWidget(c3);
        auto* echo = new Label("线色 #2FC18C", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);
        rl->addStretch(1);
        c1->colorChanged.connect([echo](const Color& c) {
            echo->setText("线色 #" + std::to_string(c.r) + "/" + std::to_string(c.g) + "/" +
                          std::to_string(c.b));
        });
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo