// 独立示例：按钮 · 图标 · 图像 · 取色按钮
#include "ui_helpers.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {

Widget* makeButtonsPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "按钮 · Button / ColorButton / Icon / Image",
                     "四种按钮变体、字号档位、禁用态与悬停/按下光晕；ColorButton 展示纯色块与透明度色块；"
                     "Icon 为矢量路径自绘；Image 展示 Contain / Cover / Stretch 三种贴合。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. Button 变体与状态
    {
        Panel* card = addCard(root, lay, "按钮 · 四种变体与交互状态",
                              "Primary / Secondary / Ghost / Danger 同源，只在颜色 token 上分叉；"
                              "hover 与按下都有统一的顶层光晕与圆角底色。");
        Widget* row = addRow(card, card->layout(), 8);
        Layout* rl = row->layout();
        auto* primary = new Button("主要操作", row);
        primary->setVariant(ButtonVariant::Primary);
        auto* secondary = new Button("次要操作", row);
        auto* ghost = new Button("幽灵按钮", row);
        ghost->setVariant(ButtonVariant::Ghost);
        auto* danger = new Button("删除", row);
        danger->setVariant(ButtonVariant::Danger);
        auto* disabled = new Button("禁用", row);
        disabled->setEnabled(false);
        for (Button* b : {primary, secondary, ghost, danger, disabled}) rl->addWidget(b);
        rl->addStretch(1);

        auto* echo = new Label("点一下按钮", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);
        auto count = std::make_shared<int>(0);
        primary->clicked.connect([echo, count]() {
            echo->setText("主要操作点击次数：" + std::to_string(++*count));
        });
        secondary->clicked.connect([echo]() { echo->setText("次要按钮被点击"); });
        ghost->clicked.connect([echo]() { echo->setText("Ghost 按钮被点击"); });
        danger->clicked.connect([echo]() { echo->setText("危险按钮被点击（只回显）"); });

        Widget* row2 = addRow(card, card->layout(), 8);
        Layout* r2 = row2->layout();
        for (int pt : {9, 10, 12, 14}) {
            auto* b = new Button("字号 " + std::to_string(pt) + " pt", row2);
            b->setFontSize(pt);
            r2->addWidget(b);
        }
        auto* disabledPrimary = new Button("禁用主要按钮", row2);
        disabledPrimary->setVariant(ButtonVariant::Primary);
        disabledPrimary->setEnabled(false);
        auto* disabledDanger = new Button("禁用危险按钮", row2);
        disabledDanger->setVariant(ButtonVariant::Danger);
        disabledDanger->setEnabled(false);
        r2->addWidget(disabledPrimary);
        r2->addWidget(disabledDanger);
        r2->addStretch(1);
    }

    // 2. ColorButton
    {
        Panel* card = addCard(root, lay, "取色按钮 · ColorButton",
                              "点开浮层取色器（含拖动取色、屏幕拾取、预设色与 Hex/Alpha）；"
                              "按钮上的色块只做纯色填充，不描边，右侧下拉箭头与色块居中排布。");
        Widget* row = addRow(card, card->layout(), 14);
        Layout* rl = row->layout();
        auto* lineColor = new ColorButton(row);
        lineColor->setColor(Color::fromHex(0x2FC18C));
        rl->addWidget(lineColor);
        auto* fillColor = new ColorButton(row);
        fillColor->setColor(Color::rgba(0x4C, 0x8D, 0xFF, 0xB4));
        fillColor->setShowHex(false);
        rl->addWidget(fillColor);
        auto* opaqueColor = new ColorButton(row);
        opaqueColor->setColor(Color::fromHex(0xE8A33D));
        opaqueColor->setShowAlpha(false);
        opaqueColor->setShowHex(false);
        rl->addWidget(opaqueColor);
        auto* colorEcho = new Label("线色 #2FC18C · 填充带 70% 透明度", row);
        colorEcho->setMuted(true);
        colorEcho->setFontSize(9);
        rl->addWidget(colorEcho);
        rl->addStretch(1);
        lineColor->colorChanged.connect([colorEcho](const Color& c) {
            colorEcho->setText("线色 R" + std::to_string(c.r) + " G" + std::to_string(c.g) +
                               " B" + std::to_string(c.b));
        });
    }

    // 3. Icon 图标总览
    {
        Panel* card = addCard(root, lay, "矢量图标 · Icon",
                              "内置图标是同一套 24×24 SVG 路径，颜色由文本/图标 token 决定，任意尺寸都清晰。");
        const IconId ids[] = {
            IconId::NewSymbol, IconId::Open, IconId::Save, IconId::SaveAs, IconId::Undo, IconId::Redo,
            IconId::Paste, IconId::Copy, IconId::Trim, IconId::Rect, IconId::Circle, IconId::Text,
            IconId::Leader, IconId::DrawingStyle, IconId::ZoomIn, IconId::ZoomOut, IconId::Grid,
            IconId::Layers, IconId::Folder, IconId::File, IconId::Search, IconId::Settings,
            IconId::Menu, IconId::Eye, IconId::Funnel, IconId::Refresh, IconId::Info, IconId::Warning,
            IconId::Success, IconId::Play, IconId::Pause, IconId::External, IconId::Trash, IconId::Close,
        };
        Widget* grid = new Widget(card);
        grid->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), 14)));
        Layout* gl = grid->layout();
        for (IconId id : ids) {
            auto* box = new Widget(grid);
            box->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 4)));
            auto* icon = new Icon(id, box);
            icon->setFixedSize(Size(grid->dp(24), grid->dp(24)));
            box->layout()->addWidget(icon);
            auto* cap = new Label(iconName(id) ? iconName(id) : "icon", box);
            cap->setMuted(true);
            cap->setFontSize(8);
            box->layout()->addWidget(cap);
            gl->addWidget(box);
        }
        gl->addStretch(1);
        card->layout()->addWidget(grid);
    }

    // 4. Image 图像贴合
    {
        Panel* card = addCard(root, lay, "图像 · Image 贴合模式",
                              "同一张纯色位图分别用 Contain / Cover / Stretch / NinePatch 绘制。");
        Widget* row = addRow(card, card->layout(), 16);
        Layout* rl = row->layout();
        auto addImage = [&](ImageFit fit, const char* caption, const Color& c, const Size& px) {
            auto* cell = new Widget(row);
            cell->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 4)));
            auto* img = new Image(makeSolidImage(px.w, px.h, c), cell);
            img->setFit(fit);
            img->setFixedSize(Size(row->dp(110), row->dp(70)));
            cell->layout()->addWidget(img);
            auto* cap = new Label(caption, cell);
            cap->setMuted(true);
            cap->setFontSize(9);
            cell->layout()->addWidget(cap);
            rl->addWidget(cell);
        };
        addImage(ImageFit::Contain, "Contain · 160×90", Color::fromHex(0x3A5A96), Size(160, 90));
        addImage(ImageFit::Cover, "Cover · 60×120", Color::fromHex(0x2F5D50), Size(60, 120));
        addImage(ImageFit::Stretch, "Stretch · 80×80", Color::fromHex(0x5A4A6E), Size(80, 80));
        addImage(ImageFit::NinePatch, "NinePatch", Color::fromHex(0x9A5B3A), Size(64, 64));
        rl->addStretch(1);
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo