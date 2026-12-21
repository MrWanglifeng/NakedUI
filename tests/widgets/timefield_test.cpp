// TimeField / TimeWheel：只有时分秒的滚动时间组件。
// 覆盖取值、回绕、非法值拒绝、滚轮/键盘/点击上下格、列几何（三列 + 两段冒号空隙）。
#include "nakedui/core/application.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/widgets/timefield.h"
#include "raster/display_list_canvas.h"
#include <cstdio>
#include <memory>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

bool accepts(Widget& widget) { return widget.acceptsFocus(); }

void clicks(TimeWheel& wheel) {
    wheel.setGeometry(Rect(0, 0, 40, 84));
    const int start = wheel.value();
    // 点上半格 = -1（"上一格"），点下半格 = +1
    MouseEvent up(MousePress, Point(20, 4), Point(20, 4), MouseButton::Left, LeftButton, 0, NoModifier);
    CHECK(wheel.mousePressEvent(up) && wheel.value() == (start + 23) % 24);
    MouseEvent down(MousePress, Point(20, 80), Point(20, 80), MouseButton::Left, LeftButton, 0, NoModifier);
    CHECK(wheel.mousePressEvent(down) && wheel.value() == start);
    // 点中间一格不动
    MouseEvent middle(MousePress, Point(20, 42), Point(20, 42), MouseButton::Left, LeftButton, 0, NoModifier);
    CHECK(wheel.mousePressEvent(middle) && wheel.value() == start);
    // 滚轮：向上滚是减小
    MouseEvent scroll(MouseWheel, Point(20, 42), Point(20, 42), MouseButton::None, 0, 120, NoModifier);
    CHECK(wheel.wheelEvent(scroll) && wheel.value() == (start + 23) % 24);
    // 方向键 / PageUp / PageDown
    wheel.setValue(7);
    KeyEvent upKey(Key_Up, 0, "");
    KeyEvent downKey(Key_Down, 0, "");
    KeyEvent pageUp(Key_PageUp, 0, "");
    KeyEvent pageDown(Key_PageDown, 0, "");
    CHECK(wheel.keyPressEvent(upKey) && wheel.value() == 6);
    CHECK(wheel.keyPressEvent(downKey) && wheel.value() == 7);
    CHECK(wheel.keyPressEvent(pageDown) && wheel.value() == 12);
    CHECK(wheel.keyPressEvent(pageUp) && wheel.value() == 7);
    KeyEvent other(Key_Home, 0, "");
    CHECK(!wheel.keyPressEvent(other));
}

void wheels() {
    TimeWheel hour(24);
    CHECK(accepts(hour) && hour.count() == 24);
    hour.setValue(23);
    hour.step(1);
    CHECK(hour.value() == 0); // 23 → 0 回绕
    hour.step(-1);
    CHECK(hour.value() == 23);
    hour.setValue(-1);
    CHECK(hour.value() == 23); // 负数按取模回绕，不会出现 -1 点
    int changes = 0;
    hour.changed.connect([&](int v) { ++changes; CHECK(v >= 0 && v < 24); });
    hour.setValue(hour.value()); // 同值不重复发信号
    CHECK(changes == 0);
    hour.step(1);
    CHECK(changes == 1);
    // 列数变化时把当前值收敛进新范围
    auto wide = std::make_unique<TimeWheel>(60);
    wide->setValue(45);
    wide->setCount(24);
    CHECK(wide->count() == 24 && wide->value() == 21);
    clicks(*wide);
    // 失能后点击/滚轮/按键都不响应
    wide->setEnabled(false);
    const int frozen = wide->value();
    MouseEvent press(MousePress, Point(20, 80), Point(20, 80), MouseButton::Left, LeftButton, 0, NoModifier);
    CHECK(!wide->mousePressEvent(press) && wide->value() == frozen);
    MouseEvent scroll(MouseWheel, Point(20, 42), Point(20, 42), MouseButton::None, 0, 120, NoModifier);
    CHECK(!wide->wheelEvent(scroll));
    KeyEvent down(Key_Down, 0, "");
    CHECK(!wide->keyPressEvent(down) && wide->value() == frozen);
    wide->setEnabled(true);
}

void fields() {
    TimeField field;
    field.setGeometry(Rect(0, 0, 156, 88));
    CHECK(field.wheel(0)->count() == 24 && field.wheel(1)->count() == 60 && field.wheel(2)->count() == 60);
    CHECK(field.time() == Time{});
    field.setTime({9, 8, 7});
    CHECK(field.time() == Time{9, 8, 7});
    CHECK(field.time().toString() == "09:08:07");
    CHECK(field.isValid());
    // 非法时间直接拒绝，控件保持原值
    field.setTime({24, 0, 0});
    CHECK(field.time() == Time{9, 8, 7});
    field.setTime({-1, 0, 0});
    CHECK(field.time() == Time{9, 8, 7});
    // 任一列变化都汇总成一次 Time 通知
    Time lastTime;
    int changes = 0;
    field.changed.connect([&](Time value) {
        ++changes;
        lastTime = value;
    });
    field.wheel(1)->step(1);
    CHECK(changes == 1 && lastTime == Time{9, 9, 7});
    field.wheel(2)->step(-1);
    CHECK(changes == 2 && lastTime == Time{9, 9, 6});
    // 三列宽度 + 两段 18dp 空隙，列宽均分、无重叠
    const Rect h = field.wheel(0)->geometry(), m = field.wheel(1)->geometry(), s = field.wheel(2)->geometry();
    CHECK(h.x == 0 && h.w == m.w && m.w == s.w && h.h == 88);
    const int gap = m.x - h.right();
    CHECK(gap > 0 && s.x - m.right() == gap); // 两段空隙等宽，冒号正好落在中间
    CHECK(s.right() == 156);
    field.resize(96, 60);
    const Rect h2 = field.wheel(0)->geometry();
    CHECK(h2.y == 0 && h2.h == 60 && field.wheel(2)->geometry().right() == 96);
    // 尺寸提示：三列 + 两段空隙，与内部实际布局同口径
    const Size hint = field.sizeHint();
    field.setGeometry(Rect(0, 0, hint.w, hint.h));
    const Rect h3 = field.wheel(0)->geometry(), s3 = field.wheel(2)->geometry();
    CHECK(s3.right() == hint.w && h3.w * 3 + (s3.x - field.wheel(1)->geometry().right()) * 2 == hint.w);
    CHECK(Time::parse("23:59:59", lastTime) && lastTime == Time{23, 59, 59});
    CHECK(!Time::parse("24:00:00", lastTime) && !Time::parse("12:00", lastTime) && !Time::parse("12-00-00", lastTime));
    // 绘制：三列各自出"当前格 / 上格 / 下格"三个数字，组件再补两个冒号
    DisplayList list;
    DisplayListCanvas canvas(list, field.rect(), field.scaleFactor());
    field.setTime({5, 6, 7});
    field.paint(canvas);
    int colons = 0;
    for (const auto& cmd : list.cmds)
        if (cmd.type == CmdType::Text && cmd.text == ":") ++colons;
    CHECK(colons == 2);
    // 绘制：每列出"当前格 + 上下邻居"，滚动过渡期间邻居会滑出控件被裁掉，
    // 所以下限是当前格（必须画在正中），上限是三格。
    // 取一个没动过的组件来断言居中：改动过的列正处于滚动过渡，中位会瞬时偏移。
    TimeField fresh;
    fresh.setGeometry(Rect(0, 0, 156, 88));
    for (TimeWheel* wheel : {fresh.wheel(0), fresh.wheel(1), fresh.wheel(2)}) {
        DisplayList wheelList;
        DisplayListCanvas wheelCanvas(wheelList, wheel->rect(), wheel->scaleFactor());
        wheel->paint(wheelCanvas);
        const std::string expected = [](int v) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "%02d", v);
            return std::string(buf);
        }(wheel->value());
        int numbers = 0, centered = 0;
        for (const auto& cmd : wheelList.cmds) {
            if (cmd.type != CmdType::Text || cmd.text.size() != 2) continue;
            ++numbers;
            if (cmd.text != expected) continue;
            ++centered;
            // 当前值必须落在列的竖直中位，偏一格就会和"上一格/下一格"混在一起
            CHECK(std::abs(cmd.rect.y + cmd.rect.h / 2 - wheel->height() / 2) <= 1);
        }
        CHECK(centered == 1); // 当前值有且只有一个，且居中
        CHECK(numbers >= 2 && numbers <= 3);
    }
}
} // namespace

int main() {
    if (!Application::instance().init()) return 2;
    wheels();
    fields();
    std::printf("timefield failures=%d\n", failures);
    return failures ? 1 : 0;
}
