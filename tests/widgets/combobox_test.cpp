// 下拉框验收：不可输入（原行为）与可输入模式（对齐 QComboBox::setEditable）
//
// 口径：
//   * 默认不可输入，setEditable 之前的行为与改造前逐像素一致（这一段只用公开 API 验语义）；
//   * 可输入模式：文字区换成一枚真 LineEdit（Shell 由 ComboBox 自己画，编辑框只画文字），
//     currentText() 以编辑框为准，能承载列表外的值；
//   * 浮层候选按编辑框文本过滤，选中后要翻回 items_ 的原始下标；
//   * 编辑框不参与焦点抢占之外的事：焦点归它，上下键/回车由它转交给 ComboBox。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/lineedit.h"
#include "raster/display_list_canvas.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& name) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s\n", name.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", name.c_str());
    }
}

void checkInt(const std::string& name, int got, int want) {
    check(got == want, name + " = " + std::to_string(got) + "（期望 " + std::to_string(want) + "）");
}

void checkStr(const std::string& name, const std::string& got, const std::string& want) {
    check(got == want, name + " = \"" + got + "\"（期望 \"" + want + "\"）");
}

std::vector<std::string> sampleItems() {
    return {"参数", "Paver", "Pipe", "Pipe Support", "标注"};
}

int paintCommands(ComboBox& cb) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, cb.width(), cb.height()), 1.f);
    cb.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 不可输入模式（回归）

void testPlainMode() {
    std::printf("\n[1] 不可输入模式：原有语义不变\n");
    ComboBox cb;
    check(!cb.isEditable(), "默认不可输入");
    check(cb.lineEdit() == nullptr, "没开可输入就没有编辑框");

    cb.setItems(sampleItems());
    checkInt("项数", cb.count(), 5);
    // 自动选中首项只发生在 addItem 路径（setItems 是整体替换，选中项由调用方给）
    ComboBox appended;
    appended.addItem("甲");
    checkInt("addItem 自动选中首项", appended.currentIndex(), 0);
    checkStr("currentText 取选中项", appended.currentText(), "甲");

    cb.setCurrentIndex(2);
    checkStr("setCurrentIndex 生效", cb.currentText(), "Pipe");
    checkInt("越界夹到末项", (cb.setCurrentIndex(99), cb.currentIndex()), 4);
    cb.setCurrentIndex(-1);
    checkInt("负下标 = 无选中", cb.currentIndex(), -1);
    checkStr("无选中时 currentText 为空", cb.currentText(), "");

    // 手打不进字：不可输入模式下字符输入没人接
    cb.setFocus();
    KeyEvent ch(0x41, NoModifier, "A", EventType::CharInput);
    check(!cb.charInputEvent(ch), "不可输入模式不接字符输入");

    cb.setPlaceholder("请选择");
    cb.setGeometry(Rect(0, 0, 200, 30));
    check(paintCommands(cb) >= 2, "不可输入模式可绘制（底板 + 箭头 + 文字）");
}

// ---------------------------------------------------------------- 2. 打开/关闭可输入

void testEditableToggle() {
    std::printf("\n[2] setEditable 开关\n");
    ComboBox cb;
    cb.setItems(sampleItems());
    cb.setCurrentIndex(0);   // setItems 不代选，选中项由调用方给
    cb.setGeometry(Rect(0, 0, 240, 30));

    cb.setEditable(true);
    check(cb.isEditable(), "setEditable(true) 生效");
    LineEdit* ed = cb.lineEdit();
    check(ed != nullptr, "可输入模式给出一枚编辑框");
    check(ed && ed->isVisible(), "编辑框可见");
    checkStr("编辑框回填当前项", ed ? ed->text() : std::string(), "参数");
    checkStr("currentText 与编辑框一致", cb.currentText(), "参数");

    // 编辑框让开右侧箭头区：宽度必须小于控件本身
    check(ed && ed->width() < cb.width(), "编辑框宽度让开箭头区");
    check(ed && ed->x() > 0, "编辑框左侧有内边距");

    // 编辑框自己不画壳：底色与描边都是全透明
    check(ed && ed->style().bg.a == 0, "编辑框底板透明（壳由 ComboBox 画）");
    check(ed && ed->style().border.a == 0, "编辑框描边透明");

    cb.setEditable(false);
    check(!cb.isEditable(), "setEditable(false) 生效");
    check(ed && !ed->isVisible(), "关掉之后编辑框隐藏");
    checkStr("回到选中项文本", cb.currentText(), "参数");

    cb.setEditable(true);
    check(cb.lineEdit() == ed, "再次打开复用同一枚编辑框");
}

// ---------------------------------------------------------------- 3. 自由输入

void testFreeText() {
    std::printf("\n[3] 自由输入：列表外的值也是合法当前值\n");
    ComboBox cb;
    cb.setItems(sampleItems());
    cb.setEditable(true);
    cb.setGeometry(Rect(0, 0, 240, 30));
    LineEdit* ed = cb.lineEdit();

    std::string lastText;
    int textSignals = 0;
    cb.textChanged.connect([&](const std::string& t) {
        lastText = t;
        ++textSignals;
    });
    int idxSignals = 0;
    cb.currentIndexChanged.connect([&](int) { ++idxSignals; });

    if (ed) ed->setText("自定义值");
    checkStr("currentText 取编辑框文本", cb.currentText(), "自定义值");
    checkInt("列表外的值 = 无选中项", cb.currentIndex(), -1);
    checkInt("textChanged 发了一次", textSignals, 1);
    checkStr("textChanged 带新文本", lastText, "自定义值");

    // 打回列表里的原文（忽略大小写）应当重新对上某一项
    if (ed) ed->setText("paver");
    checkInt("忽略大小写对回 Paver", cb.currentIndex(), 1);
    checkStr("显示的仍是用户输入的写法", cb.currentText(), "paver");
    check(idxSignals >= 1, "对回列表项时 currentIndexChanged 有通知");

    // setCurrentText 程序回填：同时刷新文本与选中项
    cb.setCurrentText("Pipe Support");
    checkInt("setCurrentText 同步下标", cb.currentIndex(), 3);
    checkStr("setCurrentText 同步文本", cb.currentText(), "Pipe Support");

    cb.setCurrentText("完全不在列表里");
    checkInt("setCurrentText 认不出的值 = 无选中", cb.currentIndex(), -1);
    checkStr("认不出的值仍保留文本", cb.currentText(), "完全不在列表里");
}

// ---------------------------------------------------------------- 4. 选中项回填编辑框

void testIndexSync() {
    std::printf("\n[4] 选中项 → 编辑框回填\n");
    ComboBox cb;
    cb.setItems(sampleItems());
    cb.setEditable(true);
    LineEdit* ed = cb.lineEdit();

    cb.setCurrentIndex(2);
    checkStr("setCurrentIndex 回填编辑框", ed ? ed->text() : std::string(), "Pipe");
    checkStr("currentText 跟上", cb.currentText(), "Pipe");

    cb.setCurrentIndex(-1);
    checkStr("setCurrentIndex(-1) 清空编辑框", ed ? ed->text() : std::string(), "");

    // 收起着看：编辑框在列表外也能带着值
    cb.setCurrentText("Pipe Support");
    cb.setCurrentIndex(0);
    checkStr("改下标后文本跟着换", cb.currentText(), "参数");
}

// ---------------------------------------------------------------- 5. 绘制

void testPaint() {
    std::printf("\n[5] 绘制\n");
    ComboBox cb;
    cb.setItems(sampleItems());
    cb.setEditable(true);
    cb.setGeometry(Rect(0, 0, 240, 32));

    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, cb.width(), cb.height()), 1.f);
    cb.paint(canvas);
    check(list.size() >= 2, "可输入模式照常画完底板（" + std::to_string(list.size()) + " 条指令）");

    cb.setEnabled(false);
    check(!cb.lineEdit()->isEnabled(), "禁用态透传给了编辑框");
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testPlainMode();
    testEditableToggle();
    testFreeText();
    testIndexSync();
    testPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}