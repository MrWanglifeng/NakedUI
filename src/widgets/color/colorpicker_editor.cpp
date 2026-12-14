#include "nakedui/widgets/colorpicker.h"

#include "nakedui/theme/theme.h"
#include "nakedui/core/visual.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace nui {

namespace {
// 逻辑尺寸（dp）
constexpr int kEditorW = 190;
constexpr int kRowH = 26;
constexpr int kRowGap = 8;
constexpr int kSegW = 44;
constexpr int kHexX = 92;
constexpr int kFieldW = 46;
constexpr int kLabelW = 10;
constexpr int kBlockGap = 6;

int clampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// 严格十进制：允许首尾空格，中间只许数字；空串/带符号一律算失败
bool parseInt(const std::string& s, int* out) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    if (a == b) return false;
    int v = 0;
    for (size_t i = a; i < b; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
        if (v > 1000000) return false;
    }
    if (out) *out = v;
    return true;
}

std::string num(int v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", v);
    return buf;
}

int blockX(int i) {
    return i * (kLabelW + 2 + kFieldW + kBlockGap);
}
} // namespace

ColorEditor::ColorEditor(Widget* parent) : Widget(parent) {
    for (int i = 0; i < 3; ++i) {
        fields_[i] = new LineEdit(this);
        fields_[i]->setInnerPadding(4);
    }
    hex_ = new LineEdit(this);
    hex_->setInnerPadding(4);
    alphaField_ = new LineEdit(this);
    alphaField_->setInnerPadding(4);

    for (int i = 0; i < 3; ++i) {
        LineEdit* f = fields_[i];
        f->textChanged.connect([this](const std::string&) { commitNumbers(); });
        f->returnPressed.connect([this]() { commitNumbers(); });
    }
    hex_->textChanged.connect([this](const std::string&) { commitHex(); });
    hex_->returnPressed.connect([this]() { commitHex(); });
    alphaField_->textChanged.connect([this](const std::string&) { commitAlpha(); });
    alphaField_->returnPressed.connect([this]() { commitAlpha(); });

    refreshFields(false);
}

ColorEditor::~ColorEditor() = default;

Rect ColorEditor::modelRect(ColorModel m) const {
    return Rect((m == ColorModel::Rgb ? 0 : dp(kSegW)), 0, dp(kSegW), dp(kRowH));
}

Rect ColorEditor::hexRect() const {
    return Rect(dp(kHexX), 0, std::max(0, width() - dp(kHexX)), dp(kRowH));
}

Rect ColorEditor::alphaFieldRect() const {
    return Rect(dp(kLabelW + 2), dp(kRowH + kRowGap + kRowH + kRowGap), dp(kFieldW), dp(kRowH));
}

Size ColorEditor::sizeHint() const {
    return Size(dp(kEditorW), dp(kRowH * 3 + kRowGap * 2));
}

LineEdit* ColorEditor::numberField(int index) const {
    if (index < 0 || index > 2) return nullptr;
    return fields_[index];
}

void ColorEditor::layoutFields() {
    const int y1 = dp(kRowH + kRowGap);
    const int y2 = dp(kRowH + kRowGap + kRowH + kRowGap);
    for (int i = 0; i < 3; ++i) {
        fields_[i]->setGeometry(Rect(dp(blockX(i) + kLabelW + 2), y1, dp(kFieldW), dp(kRowH)));
    }
    hex_->setGeometry(hexRect());
    alphaField_->setGeometry(Rect(dp(kLabelW + 2), y2, dp(kFieldW), dp(kRowH)));
}

void ColorEditor::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutFields();
}

void ColorEditor::notifyStyleChanged() {
    Widget::notifyStyleChanged();
    for (LineEdit* f : fields_) f->notifyStyleChanged();
    if (hex_) hex_->notifyStyleChanged();
    if (alphaField_) alphaField_->notifyStyleChanged();
    update();
}

void ColorEditor::setModel(ColorModel m) {
    if (model_ == m) return;
    model_ = m;
    refreshFields(false);
    update();
}

void ColorEditor::setAlphaVisible(bool on) {
    if (alphaVisible_ == on) return;
    alphaVisible_ = on;
    alphaField_->setVisible(on);
    update();
}

void ColorEditor::setColor(const Color& c) {
    applyColor(c, false);
}

// ---------------------------------------------------------------- 同步

void ColorEditor::applyColor(const Color& c, bool emit) {
    Color cc = c;
    Hsv nh = rgbToHsv(cc);
    // 与面板同一口径：灰阶保留 h、纯黑保留 h/s，否则编辑框里一按 RGB 就丢色相
    if (nh.s <= 0.0001f) nh.h = hsv_.h;
    if (nh.v <= 0.0001f) {
        nh.h = hsv_.h;
        nh.s = hsv_.s;
    }
    hsv_ = nh;
    alpha_ = cc.a;
    color_ = cc;
    refreshFields(true);
    update();
    if (emit) colorChanged.emit(color_);
}

void ColorEditor::applyHsv(const Hsv& h, bool emit) {
    hsv_.h = std::fmod(h.h, 360.f);
    if (hsv_.h < 0.f) hsv_.h += 360.f;
    hsv_.s = std::clamp(h.s, 0.f, 1.f);
    hsv_.v = std::clamp(h.v, 0.f, 1.f);
    color_ = hsvToRgb(hsv_, alpha_);
    refreshFields(true);
    update();
    if (emit) colorChanged.emit(color_);
}

std::string ColorEditor::fieldText(int index) const {
    if (index < 0 || index > 2) return {};
    if (model_ == ColorModel::Rgb) {
        const uint8_t v[3] = {color_.r, color_.g, color_.b};
        return num(v[index]);
    }
    // HSV：H 取整（0..359），S/V 用百分比（0..100），比 0..1 的小数好输入
    if (index == 0) return num(clampInt(static_cast<int>(hsv_.h + 0.5f), 0, 359));
    if (index == 1) return num(clampInt(static_cast<int>(hsv_.s * 100.f + 0.5f), 0, 100));
    return num(clampInt(static_cast<int>(hsv_.v * 100.f + 0.5f), 0, 100));
}

void ColorEditor::refreshFields(bool skipFocused) {
    if (!hex_ || !alphaField_) return;
    syncing_ = true;
    for (int i = 0; i < 3; ++i) {
        LineEdit* f = fields_[i];
        if (!(skipFocused && f->hasFocus())) {
            const std::string t = fieldText(i);
            if (f->text() != t) f->setText(t);
        }
    }
    if (!(skipFocused && hex_->hasFocus())) {
        // Hex 固定六位：alpha 有独立的 A 字段，八位 Hex 只当"高级输入"接受
        const std::string h = formatHexColor(color_, false);
        if (hex_->text() != h) hex_->setText(h);
    }
    if (!(skipFocused && alphaField_->hasFocus())) {
        const std::string a = num(alpha_);
        if (alphaField_->text() != a) alphaField_->setText(a);
    }
    syncing_ = false;
}

// ---------------------------------------------------------------- 输入提交

void ColorEditor::commitNumbers() {
    if (syncing_) return;
    int v[3];
    for (int i = 0; i < 3; ++i) {
        if (!parseInt(fields_[i]->text(), &v[i])) return;
    }
    if (model_ == ColorModel::Rgb) {
        Color c(clampInt(v[0], 0, 255), clampInt(v[1], 0, 255), clampInt(v[2], 0, 255), color_.a);
        if (c == color_) return;
        applyColor(c, true);
    } else {
        Hsv h(static_cast<float>(clampInt(v[0], 0, 360)), static_cast<float>(clampInt(v[1], 0, 100)) / 100.f,
              static_cast<float>(clampInt(v[2], 0, 100)) / 100.f);
        const Color c = hsvToRgb(h, alpha_);
        if (c == color_) return;
        applyHsv(h, true);
    }
}

void ColorEditor::commitHex() {
    if (syncing_) return;
    Color c;
    if (!parseHexColor(hex_->text(), &c)) return;
    // 6 位不写 alpha：保留当前 A，而不是被解析成 255（Hex 短格式只是"底色"）
    std::string t;
    for (char ch : hex_->text())
        if (ch != '#' && ch != ' ') t.push_back(ch);
    if (t.size() == 6) c.a = static_cast<uint8_t>(alpha_);
    if (c == color_) return;
    applyColor(c, true);
}

void ColorEditor::commitAlpha() {
    if (syncing_) return;
    int a = 0;
    if (!parseInt(alphaField_->text(), &a)) return;
    a = clampInt(a, 0, 255);
    if (a == alpha_) return;
    Color c = color_;
    c.a = static_cast<uint8_t>(a);
    applyColor(c, true);
}

// ---------------------------------------------------------------- 绘制

void ColorEditor::paint(Canvas& c) {
    const Theme& t = theme();

    // 分段按钮：RGB | HSV
    const Rect group(modelRect(ColorModel::Rgb).x, 0, dp(kSegW) * 2, dp(kRowH));
    c.fillRoundRect(group, dp(6), t.controlBg);
    for (int i = 0; i < 2; ++i) {
        const ColorModel m = i == 0 ? ColorModel::Rgb : ColorModel::Hsv;
        const Rect r = modelRect(m);
        const bool on = model_ == m;
        if (on) c.fillRoundRect(Rect(r.x + dp(2), r.y + dp(2), r.w - dp(4), r.h - dp(4)), dp(4), t.accent);
    }
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontSmall;
    c.setFont(f);
    const char* names[2] = {"RGB", "HSV"};
    for (int i = 0; i < 2; ++i) {
        const ColorModel m = i == 0 ? ColorModel::Rgb : ColorModel::Hsv;
        const Rect r = modelRect(m);
        c.drawText(r, names[i], model_ == m ? t.textOnAccent : t.textSecondary,
                   AlignHCenter | AlignVCenter | TextEllipsis);
    }

    // 三个数字字段的标签
    const char* labels[3];
    if (model_ == ColorModel::Rgb) {
        labels[0] = "R";
        labels[1] = "G";
        labels[2] = "B";
    } else {
        labels[0] = "H";
        labels[1] = "S";
        labels[2] = "V";
    }
    const int y1 = dp(kRowH + kRowGap);
    for (int i = 0; i < 3; ++i) {
        c.drawText(Rect(dp(blockX(i)), y1, dp(kLabelW), dp(kRowH)), labels[i], t.textSecondary,
                   AlignLeft | AlignVCenter);
    }
    if (alphaVisible_) {
        c.drawText(Rect(0, dp(kRowH + kRowGap + kRowH + kRowGap), dp(kLabelW), dp(kRowH)), "A", t.textSecondary,
                   AlignLeft | AlignVCenter);
    }
}

bool ColorEditor::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point p = e.pos();
    if (modelRect(ColorModel::Rgb).contains(p)) {
        setModel(ColorModel::Rgb);
        e.accept();
        return true;
    }
    if (modelRect(ColorModel::Hsv).contains(p)) {
        setModel(ColorModel::Hsv);
        e.accept();
        return true;
    }
    return false;
}

} // namespace nui
