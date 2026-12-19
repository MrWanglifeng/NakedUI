// NakedUI - 取色系四件
//
//   ColorPickerPanel —— 饱和度/明度板 + 色相条 + 透明度条 + 预设色格（本体）
//   ColorEditor      —— RGB / HSV / Hex / Alpha 四种输入，互相同步
//   ColorPickerPopup —— Panel + Editor 装进 Popover
//   ColorButton      —— 色块 + 下拉箭头，点开 Popover
//
// 口径：
//   · 出口永远是一个 Color（含 alpha）。调用方不许自己拼通道，尤其是预乘 alpha ——
//     库里所有颜色都是直通 alpha，合成发生在光栅器里；
//   · 面板拖动时只脏"色板/色相条/透明度条"这几块，不整块重绘；
//   · 色相在灰阶（s=0）与纯黑（v=0）上是"不可见"的，所以 setColor 会尽量保留上一次的 h/s，
//     否则把明度拖到底再拖回来，色相就跳回 0 了。
#pragma once

#include "nakedui/core/color_hsv.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/popover.h"

#include <string>
#include <vector>

namespace nui {

class Popover;

// ---------------------------------------------------------------- 面板

class ColorPickerPanel : public Widget {
public:
    explicit ColorPickerPanel(Widget* parent = nullptr);

    Color color() const { return color_; }
    // 程序性设置：不发信号（避免"同步回自己"的回路）
    void setColor(const Color& c);

    bool alphaVisible() const { return alphaVisible_; }
    void setAlphaVisible(bool on);

    const std::vector<Color>& presets() const { return presets_; }
    void setPresets(std::vector<Color> colors);

    // 各块几何（设备像素，面板局部坐标）：宿主与单测读这里，别自己算
    Rect svRect() const;
    Rect hueRect() const;
    Rect alphaRect() const;
    int presetCount() const;
    Rect presetRect(int index) const;

    Size sizeHint() const override;
    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    Signal<Color> colorChanged;    // 拖动过程中连续发
    Signal<Color> colorCommitted;  // 松手 / 点预设后发一次

private:
    enum class Grab { None, Sv, Hue, Alpha };

    void applySv(const Point& p);
    void applyHue(const Point& p);
    void applyAlpha(const Point& p);
    void syncFromColor(const Color& c);
    Color computeColor() const;
    int presetColumns() const { return 8; }
    int partAt(const Point& p, int* presetIndex) const;
    void updateHoverAt(const Point& p);

    Hsv hsv_;
    int alpha_ = 255;
    Color color_;
    bool alphaVisible_ = true;
    Grab grab_ = Grab::None;
    std::vector<Color> presets_;
    int hoverPart_ = 0;          // 0 无 / 1 SV 光标 / 2 色相滑块 / 3 透明度滑块
    int hoverPreset_ = -1;
    int lastHoverPart_ = 0;      // 淡出期间保留最后一个发光目标
    int lastHoverPreset_ = -1;
    float hover01_ = 0.f;
};

// ---------------------------------------------------------------- 数值编辑

enum class ColorModel { Rgb, Hsv };

class ColorEditor : public Widget {
public:
    explicit ColorEditor(Widget* parent = nullptr);
    ~ColorEditor() override;

    Color color() const { return color_; }
    void setColor(const Color& c);  // 程序性设置：不发信号
    ColorModel model() const { return model_; }
    void setModel(ColorModel m);

    bool alphaVisible() const { return alphaVisible_; }
    void setAlphaVisible(bool on);

    // 分段按钮 / Hex / Alpha 的几何（设备像素，编辑器局部坐标）
    Rect modelRect(ColorModel m) const;
    Rect hexRect() const;
    Rect alphaFieldRect() const;

    // 三个数字字段 / Hex / Alpha 输入框（宿主换样式、单测造输入都从这里拿）
    LineEdit* numberField(int index) const;
    LineEdit* hexField() const { return hex_; }
    LineEdit* alphaFieldWidget() const { return alphaField_; }

    Size sizeHint() const override;
    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }
    void resizeEvent(const Size& oldSize) override;
    void notifyStyleChanged() override;

    Signal<Color> colorChanged;

private:
    void layoutFields();
    void refreshFields(bool skipFocused);
    void commitNumbers();
    void commitHex();
    void commitAlpha();
    void beginPick();
    void applyColor(const Color& c, bool emit);
    void applyHsv(const Hsv& h, bool emit);
    std::string fieldText(int index) const;
    Rect pickRect() const;

    ColorModel model_ = ColorModel::Rgb;
    Color color_;
    Hsv hsv_;
    int alpha_ = 255;
    bool alphaVisible_ = true;
    bool syncing_ = false;
    bool hoverPick_ = false;
    bool pressedPick_ = false;
    float hover01_ = 0.f;
    float press01_ = 0.f;

    LineEdit* fields_[3] = {nullptr, nullptr, nullptr};
    LineEdit* hex_ = nullptr;
    LineEdit* alphaField_ = nullptr;
};

// ---------------------------------------------------------------- 组合浮层

class ColorPickerPopup : public Widget {
public:
    explicit ColorPickerPopup(Widget* parent = nullptr);
    ~ColorPickerPopup() override;

    ColorPickerPanel* panel() const { return panel_; }
    ColorEditor* editor() const { return editor_; }
    Popover* popover() const { return popover_; }
    void setPopover(Popover* p) { popover_ = p; }
    Widget* owner() const { return owner_; }

    Color color() const;
    void setColor(const Color& c);
    void setAlphaVisible(bool on);

    Size sizeHint() const override;
    void resizeEvent(const Size& oldSize) override;

    // 在 anchor 旁弹出；返回容器（所有权归 Popover）。owner 记成 anchor，供 ColorButton 找自己那一层
    static ColorPickerPopup* open(Widget* anchor, const Color& initial, Placement pref = Placement::Auto);

    Signal<Color> colorChanged;

private:
    void syncFromPanel(const Color& c);
    void syncFromEditor(const Color& c);

    ColorPickerPanel* panel_ = nullptr;
    ColorEditor* editor_ = nullptr;
    Popover* popover_ = nullptr;
    Widget* owner_ = nullptr;
    bool syncing_ = false;
};

// ---------------------------------------------------------------- 按钮

class ColorButton : public Widget {
public:
    explicit ColorButton(Widget* parent = nullptr);
    ~ColorButton() override;

    Color color() const { return color_; }
    void setColor(const Color& c);

    bool showAlpha() const { return showAlpha_; }
    void setShowAlpha(bool on);
    bool showHex() const { return showHex_; }
    void setShowHex(bool on);

    bool isOpen() const;
    ColorPickerPopup* openPopup();
    void closePopup();

    Size sizeHint() const override;
    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    Signal<Color> colorChanged;

private:
    Rect swatchRect() const;
    Rect arrowRect() const;
    int hexTextWidthPx() const;
    ColorPickerPopup* findMine() const;
    void animateHover(bool on);
    void animatePress(bool on);

    Color color_;
    bool showAlpha_ = true;
    bool showHex_ = true;
    bool hovered_ = false;
    bool pressed_ = false;
    float hover01_ = 0.f;
    float press01_ = 0.f;
};

} // namespace nui
