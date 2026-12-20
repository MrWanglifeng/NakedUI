#include "nakedui/android/page.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/touch_target.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/colorpicker.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/plaintextedit.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/widgets/slider.h"
#include <algorithm>
#include <charconv>

namespace nui::android {
namespace {
std::string colorText(Color c) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string s = "#";
    for (unsigned v : {c.r, c.g, c.b}) {
        s += hex[v >> 4];
        s += hex[v & 15];
    }
    return s;
}

bool parseColor(const std::string& value, Color& out) {
    if (value.size() != 7 || value.front() != '#') return false;
    unsigned rgb = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data()+1, end, rgb, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
    out = Color::rgb(rgb >> 16, (rgb >> 8) & 255, rgb & 255);
    return true;
}

// 仅由内容决定高度，宽度始终跟随宿主，避免宽文本框撑出横向滚动条。
class Column final : public Widget {
public:
    Column(Widget* parent, int inset) : Widget(parent) {
        setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(inset), dp(9)));
    }
    Size sizeHint() const override { return {0, layout()->sizeHint().h}; }
    Size minimumSizeHint() const override { return {0, 0}; }
    void add(Widget* widget) { layout()->addWidget(widget); }
    Label* title(const std::string& text) {
        auto* label = new Label(text, this);
        label->setBold(true);
        label->setFontSize(16);
        add(label);
        return label;
    }
    LineEdit* field(const std::string& hint, const std::string& id) {
        auto* edit = new LineEdit(this);
        edit->setPlaceholder(hint);
        edit->setStateId(id);
        edit->setMinimumSize({dp(100), dp(42)});
        add(edit);
        return edit;
    }
};

class GestureCanvas final : public Widget, public TouchTarget {
public:
    explicit GestureCanvas(Widget* p) : Widget(p) { setMinimumSize({dp(120),dp(164)}); }
    bool touchGestureEvent(const TouchGestureResult& r) override {
        if (r.kind == TouchGestureKind::PinchRotate) {
            if (!pair_) {
                initialScale_ = scale_;
                initialAngle_ = angle_;
            }
            scale_ = std::clamp(initialScale_*r.scale, .5f, 3.f);
            angle_ = initialAngle_ + r.rotationRadians;
            pair_ = !r.ended;
        } else if (r.kind == TouchGestureKind::Scroll) {
            offset_.x += static_cast<int>(r.scrollX);
            offset_.y += static_cast<int>(r.scrollY);
        } else if (r.kind == TouchGestureKind::Cancel) {
            pair_ = false;
        } else if (r.kind == TouchGestureKind::DoubleTap) {
            scale_ = 1.f;
            angle_ = 0.f;
            offset_ = {};
        } else return false;
        update();
        return true;
    }
    void paint(Canvas& c) override {
        c.fillRect(rect(), Color::rgba(30, 110, 190, 24));
        c.save();
        c.clipRect(rect());
        c.translate(width()/2 + offset_.x, height()/2 + offset_.y);
        c.rotate(angle_*57.29578f);
        c.scale(scale_);
        c.fillRect(Rect{-dp(50),-dp(38),dp(68),dp(68)}, Color::rgb(255,0,0));
        c.fillRect(Rect{-dp(18),-dp(30),dp(68),dp(68)}, Color::rgba(0,0,255,128));
        c.restore();
    }
private:
    float scale_ = 1.f, initialScale_ = 1.f, angle_ = 0.f, initialAngle_ = 0.f;
    bool pair_ = false;
    Point offset_{};
};

class DemoPage final : public Page {
public:
    explicit DemoPage(std::string view) : view_(std::move(view)) {}
    void build(Window& w, const std::string& model, Publish publish) override {
        publish_ = std::move(publish);
        modelValid_ = model.empty() || parseColor(model, color_);
        if (view_ != "main") {
            auto colors = Theme::lightCloud();
            colors.fontFamily = w.theme().fontFamily;
            w.setThemeOverride(colors);
        }
        w.setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(0), 0));
        auto* scroll = new ScrollArea(&w);
        scroll->setStateId("page-scroll");
        w.layout()->addWidget(scroll, 1);
        auto* form = new Column(scroll, w.dp(14));
        form->title(view_ == "main" ? "NakedUI · 色彩与输入" :
                    view_ == "palette" ? "取色器" : "RGB 通道");
        if (view_ != "controls") {
            picker_ = new ColorPickerPanel(form);
            picker_->setAlphaVisible(false);
            picker_->setMinimumSize({w.dp(100),w.dp(182)});
            picker_->colorChanged.connect([this](Color c) { change(c, true); });
            form->add(picker_);
        }
        echo_ = new Label("", form);
        form->add(echo_);
        if (view_ != "palette") addSliders(*form);
        change(color_, false);
        form->field("输入颜色说明 · 支持中文", "local-line");
        if (view_ != "palette") addEditors(*form);
        if (view_ == "main") addCanvasAndList(*form);
        scroll->setContent(form);
    }
    std::string saveModel() const override { return colorText(color_); }
    bool acceptsSavedWidgets() const override { return modelValid_; }
    void receive(const std::string& message) override {
        Color next;
        if (parseColor(message, next)) change(next, false);
    }
private:
    void addSliders(Column& form) {
        const char* names[] = {"红", "绿", "蓝"};
        for (int i=0; i<3; ++i) {
            auto* row = new Widget(&form);
            row->setLayout(std::make_unique<Layout>(Layout::Horizontal, Margins(0), form.dp(8)));
            auto* label = new Label(names[i], row);
            row->layout()->addWidget(label);
            auto* slider = sliders_[i] = new Slider(row);
            slider->setRange(0,255);
            slider->setMinimumSize({form.dp(80),form.dp(38)});
            slider->setAccentColor(Color::rgb(i == 0 ? 212 : 36, i == 1 ? 152 : 75, i == 2 ? 216 : 60));
            row->layout()->addWidget(slider, 1);
            slider->valueChanged.connect([this, i](int v) {
                Color next = color_;
                (i == 0 ? next.r : i == 1 ? next.g : next.b) = static_cast<uint8_t>(v);
                change(next, true);
            });
            form.add(row);
        }
    }
    void change(Color color, bool notify) {
        color_ = color;
        if (picker_) picker_->setColor(color);
        const int v[] = {color.r, color.g, color.b};
        for (int i=0; i<3; ++i) {
            if (!sliders_[i]) continue;
            auto silence = sliders_[i]->valueChanged.block();
            sliders_[i]->setValue(v[i]);
        }
        echo_->setText(colorText(color) + "    " + std::to_string(v[0]) + " / " +
                       std::to_string(v[1]) + " / " + std::to_string(v[2]));
        if (notify && publish_) publish_(colorText(color));
    }
    void addEditors(Column& form) {
        form.field("数字键盘", "quantity")->setKeyboard(LineEdit::Keyboard::Number);
        form.field("密码 · 不保存", "")->setEchoMode(LineEdit::EchoMode::Password);
        auto* notes = new PlainTextEdit(&form);
        notes->setStateId("local-notes");
        notes->setPlainText("长按选词，拖动手柄跨行选择。\nNakedUI · 中文与 emoji 😀");
        notes->setMinimumSize({form.dp(100),form.dp(112)});
        form.add(notes);
        auto* reset = new Button("恢复默认颜色", &form);
        reset->clicked.connect([this] { change(Color::rgb(0x35,0x8a,0xd4), true); });
        form.add(reset);
    }
    void addCanvasAndList(Column& form) {
        form.title("双指缩放与旋转 · 双击复位");
        form.add(new GestureCanvas(&form));
        form.title("嵌套滚动");
        auto* nested = new ScrollArea(&form);
        auto* list = new Column(nested, form.dp(4));
        for (int i=1; i<=60; ++i) {
            auto* row = new Label("列表条目 " + std::to_string(i), list);
            row->setMinimumSize({form.dp(80),form.dp(32)});
            list->add(row);
        }
        nested->setContent(list);
        nested->setStateId("long-list");
        nested->setMinimumSize({form.dp(120),form.dp(174)});
        form.add(nested);
    }
    std::string view_;
    bool modelValid_ = true;
    Publish publish_;
    Color color_ = Color::rgb(0x35,0x8a,0xd4);
    Label* echo_ = nullptr;
    ColorPickerPanel* picker_ = nullptr;
    Slider* sliders_[3]{};
};
} // namespace

std::unique_ptr<Page> createPage(const std::string& page, const std::string& view) {
    if ((page == "standalone" && view == "main") ||
        (page == "embedded" && (view == "palette" || view == "controls")))
        return std::make_unique<DemoPage>(view);
    return {};
}
} // namespace nui::android
