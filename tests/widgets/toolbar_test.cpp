// NakedUI - Toolbar 单测：条目添加 / 布局 / 溢出收纳 / 点击与切换 / 禁用 / 键盘 / 弹性空白 / 绘制
// 期望输出末行 fails=0。
//
// 度量前提：StubFontEngine 的 advance 恒为 10、scaleFactor 在没挂窗口时取 Application 的 1.0，
// 所以这里所有期望值都是"10 的倍数 + 样式 token"这种能手算的整数。
#include "nakedui/anim/anim.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/toolbar.h"
#include "raster/display_list_canvas.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

class StubFontEngine : public FontEngine {
public:
    FontId createFont(const FontSpec&, float) override { return 1; }
    int lineHeight(FontId) override { return 16; }
    int ascent(FontId) override { return 12; }
    GlyphId glyph(FontId, uint32_t codepoint) override { return codepoint ? codepoint : 1; }
    int advance(FontId, GlyphId) override { return 10; }
    bool outline(FontId, GlyphId, GlyphOutline&) override { return false; }
};

StubFontEngine g_stubFont;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-46s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectRect(const char* tag, const Rect& got, const Rect& want) {
    char buf[192];
    std::snprintf(buf, sizeof buf, "got=(%d,%d,%d,%d) want=(%d,%d,%d,%d)", got.x, got.y, got.w, got.h, want.x,
                  want.y, want.w, want.h);
    check(got == want, tag, buf);
}

// 事件是 protected：开个口子
class TestToolbar : public Toolbar {
public:
    using Toolbar::Toolbar;
    using Toolbar::keyPressEvent;
    using Toolbar::mouseMoveEvent;
    using Toolbar::mousePressEvent;
    using Toolbar::mouseReleaseEvent;
};

MouseEvent press(const Point& p) {
    return MouseEvent(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
}
MouseEvent release(const Point& p) {
    return MouseEvent(MouseAction::MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}
MouseEvent move(const Point& p) {
    return MouseEvent(MouseAction::MouseMove, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}
KeyEvent key(int k) { return KeyEvent(k, NoModifier, std::string()); }

void click(TestToolbar& tb, const Point& p) {
    MouseEvent e1 = press(p);
    tb.mousePressEvent(e1);
    MouseEvent e2 = release(p);
    tb.mouseReleaseEvent(e2);
}

// ---- 1. 条目管理 ----
void testItems() {
    std::printf("\n[1] 条目管理\n");
    TestToolbar tb;
    expectInt("空工具条 count", tb.count(), 0);
    expectInt("addButton 返回下标", tb.addButton(10, "保存", IconId::Save), 0);
    expectInt("addToggle 返回下标", tb.addToggle(11, "粗体", IconId::None), 1);
    expectInt("addSeparator 返回下标", tb.addSeparator(), 2);
    expectInt("addSpacer 返回下标", tb.addSpacer(), 3);
    expectInt("count=4", tb.count(), 4);

    check(tb.isItemEnabled(10), "默认启用", "true");
    tb.setItemEnabled(10, false);
    check(!tb.isItemEnabled(10), "setItemEnabled(false)", "false");
    tb.setItemEnabled(10, true);

    tb.setItemChecked(11, true);
    check(tb.isItemChecked(11), "setItemChecked", "true");
    // 用 id 改文字后自然宽度要跟着变（invalidated）
    tb.setGeometry(Rect(0, 0, 600, 34));
    const int before = tb.itemRect(1).w;
    tb.setItemText(11, "粗体加粗");
    const int after = tb.itemRect(1).w;
    check(after > before, "改文字后宽度变大", "after>before");
    expectInt("itemText 读回", static_cast<int>(tb.itemText(11).size()), 12);  // 4 个汉字 = 12 字节
    expectInt("改不存在的 id 静默", tb.itemRect(999).isEmpty() ? 0 : 1, 0);
    tb.clear();
    expectInt("clear 后 count", tb.count(), 0);
}

// ---- 2. 布局：够宽时按内容宽从左往右摆 ----
void testLayout() {
    std::printf("\n[2] 布局\n");
    TestToolbar tb;
    tb.addButton(1, "", IconId::Save);
    tb.addButton(2, "", IconId::Folder);
    tb.setGeometry(Rect(0, 0, 600, 34));

    // 图标按钮：btnPadX*2 + iconSize = 8*2+16 = 32；纵向居中 (34-28)/2 = 3
    expectRect("首项", tb.itemRect(0), Rect(6, 3, 32, 28));
    expectRect("次项(含 gap=2)", tb.itemRect(1), Rect(40, 3, 32, 28));
    expectInt("无溢出", tb.isOverflowing() ? 1 : 0, 0);
    expectInt("sizeHint 宽 = 12+64+2", tb.sizeHint().w, 78);
    expectInt("sizeHint 高 = 28+6", tb.sizeHint().h, 34);

    // TextOnly：只按文字宽算（"保存" 2 字 = 20）→ 20+16 = 36
    tb.setButtonStyle(Toolbar::ButtonStyle::TextOnly);
    expectInt("TextOnly 无文字项按图标宽退化", tb.itemRect(0).w, 32);
    TestToolbar t2;
    t2.addButton(1, "保存");
    t2.setGeometry(Rect(0, 0, 600, 34));
    expectInt("TextOnly 文字宽", t2.itemRect(0).w, 36);

    // TextBesideIcon：图标 + gap + 文字
    t2.setButtonStyle(Toolbar::ButtonStyle::TextBesideIcon);
    t2.setItemIcon(1, IconId::Save);
    expectInt("TextBesideIcon = 16+16+6+20", t2.itemRect(0).w, 58);

    // 空文字的 TextBesideIcon = 图标按钮：不留 iconGap，宽度与 IconOnly 一致
    // （留 gap 会让图标左对齐、右边空一截，看起来像"图标不居中"）
    TestToolbar t3;
    t3.setButtonStyle(Toolbar::ButtonStyle::TextBesideIcon);
    t3.addButton(1, "", IconId::Save);
    t3.setGeometry(Rect(0, 0, 600, 34));
    expectInt("TextBesideIcon 空文字 = 16+16", t3.itemRect(0).w, 32);

    // 竖向：主轴变 y
    TestToolbar tv(Toolbar::Orientation::Vertical);
    tv.addButton(1, "", IconId::Save);
    tv.setGeometry(Rect(0, 0, 34, 200));
    expectRect("竖向首项", tv.itemRect(0), Rect(3, 6, 28, 32));
}

// ---- 3. 溢出收纳 ----
void testOverflow() {
    std::printf("\n[3] 溢出\n");
    TestToolbar tb;
    for (int i = 0; i < 4; ++i) tb.addButton(i + 1, "", IconId::Save);
    tb.setGeometry(Rect(0, 0, 120, 34));

    check(tb.isOverflowing(), "放不下时出溢出按钮", "true");
    // avail=108，贴边溢出条 23，预留 23+2-6=19 → 预算 89；两项 66 放得下，三项 100 放不下
    expectInt("收进两项", tb.hiddenCount(), 2);
    expectInt("仍可见的项数", 4 - tb.hiddenCount(), 2);
    expectRect("溢出按钮贴右端贯通整高", tb.overflowRect(), Rect(120 - 23, 0, 23, 34));
    check(tb.itemRect(2).isEmpty(), "第 3 项被收起→无矩形", "true");
    check(!tb.itemRect(1).isEmpty(), "第 2 项仍在", "true");
    // 最后可见项的右边界不能压到溢出按钮
    check(tb.itemRect(1).right() <= tb.overflowRect().x, "可见项不压溢出按钮", "true");
    expectInt("溢出项命中 -1", tb.itemAt(Point(tb.overflowRect().x + 4, 17)), -1);

    // 关掉溢出：不再出 "»"，放不下的项直接不参与布局（Qt 没有扩展按钮时就是裁掉）
    tb.setOverflowEnabled(false);
    check(!tb.isOverflowing(), "关掉溢出后无溢出按钮", "true");
    expectInt("关掉溢出后仍放不下第 4 项", tb.hiddenCount(), 1);
    check(!tb.itemRect(1).isEmpty(), "能放下的项仍然可见", "true");
}

// ---- 4. 点击 / 切换 / 禁用 ----
void testClick() {
    std::printf("\n[4] 点击\n");
    TestToolbar tb;
    tb.addButton(1, "", IconId::Save);
    tb.addToggle(2, "", IconId::Eye);
    tb.setGeometry(Rect(0, 0, 600, 34));

    int clicks = 0;
    int lastId = -1;
    tb.clicked.connect([&](int id) {
        ++clicks;
        lastId = id;
    });
    int toggles = 0;
    bool lastOn = false;
    bool clickBeforeToggle = true;
    tb.toggled.connect([&](int id, bool on) {
        ++toggles;
        lastOn = on;
        // 第一次普通按钮点击之后，每次切换应先收到同一项的 clicked。
        clickBeforeToggle = clickBeforeToggle && id == 2 && lastId == id && clicks == toggles + 1;
    });

    click(tb, Point(22, 17));
    expectInt("点击发一次", clicks, 1);
    expectInt("id 正确", lastId, 1);

    // 按下在 A、松开在 B：取消
    MouseEvent p = press(Point(22, 17));
    tb.mousePressEvent(p);
    MouseEvent r = release(Point(56, 17));
    tb.mouseReleaseEvent(r);
    expectInt("松开在别项不触发", clicks, 1);

    // toggle
    click(tb, Point(56, 17));
    expectInt("toggle 发一次", toggles, 1);
    check(lastOn, "首次切换 → 选中", "true");
    check(tb.isItemChecked(2), "checked 状态同步", "true");
    click(tb, Point(56, 17));
    check(!lastOn, "再点 → 取消", "false");
    expectInt("普通点击和两次切换各发一次 clicked", clicks, 3);
    expectInt("两次切换各发一次 toggled", toggles, 2);
    check(clickBeforeToggle, "同一项先发 clicked 再发 toggled", "true");

    // 禁用项：吃掉点击但不触发
    tb.setItemEnabled(1, false);
    const int before = clicks;
    click(tb, Point(22, 17));
    expectInt("禁用项不触发", clicks, before);

    // 空白区：不吃事件
    MouseEvent blank = press(Point(400, 17));
    check(!tb.mousePressEvent(blank), "空白区按下返回 false", "false");
}

// ---- 5. 键盘 ----
void testKeyboard() {
    std::printf("\n[5] 键盘\n");
    TestToolbar tb;
    tb.addButton(1, "", IconId::Save);
    tb.addSeparator();                    // 键盘要跳过
    tb.addButton(2, "", IconId::Folder);
    tb.setGeometry(Rect(0, 0, 600, 34));

    int clicks = 0;
    int lastId = -1;
    tb.clicked.connect([&](int id) {
        ++clicks;
        lastId = id;
    });

    KeyEvent right = key(Key_Right);
    check(tb.keyPressEvent(right), "→ 被接受", "true");
    KeyEvent enter = key(Key_Return);
    tb.keyPressEvent(enter);
    expectInt("Enter 激活当前项", clicks, 1);
    expectInt("当前项 = 第一个按钮", lastId, 1);

    KeyEvent r2 = key(Key_Right);
    tb.keyPressEvent(r2);  // 跳过分隔条，落到第 3 项
    tb.keyPressEvent(enter);
    expectInt("第二次 Enter 又触发一次", clicks, 2);
    expectInt("跳过分隔条落到 Folder", lastId, 2);

    // 到头不绕圈：再按 → 停在原地，激活的还是同一项
    KeyEvent r3 = key(Key_Right);
    tb.keyPressEvent(r3);
    tb.keyPressEvent(enter);
    expectInt("到末尾不绕回第一项", lastId, 2);

    KeyEvent left = key(Key_Left);
    tb.keyPressEvent(left);
    tb.keyPressEvent(enter);
    expectInt("← 回到上一项", lastId, 1);

    KeyEvent tab = key(Key_Tab);
    check(!tb.keyPressEvent(tab), "Tab 不处理", "false");
}

// ---- 6. 弹性空白 ----
void testSpacer() {
    std::printf("\n[6] 弹性空白\n");
    TestToolbar tb;
    tb.addButton(1, "", IconId::Save);
    tb.addSpacer();
    tb.addButton(2, "", IconId::Save);
    tb.setGeometry(Rect(0, 0, 600, 34));

    // avail=588；两项 64 + 两个 gap 4 = 68；空间全给弹性空白 → 520
    expectRect("首项", tb.itemRect(0), Rect(6, 3, 32, 28));
    expectRect("弹性空白吃掉剩余", tb.itemRect(1), Rect(40, 3, 520, 28));
    expectRect("末项贴右端", tb.itemRect(2), Rect(562, 3, 32, 28));
    expectInt("末项右边 = 宽 - padX", tb.itemRect(2).right(), 594);

    // 再放一个按钮后收窄：弹性空白被抓回去（它不该占位把按钮挤进菜单）
    tb.addButton(3, "", IconId::Save);
    tb.setGeometry(Rect(0, 0, 100, 34));
    check(tb.isOverflowing(), "窄了会溢出", "true");
    check(!tb.itemRect(0).isEmpty(), "首项仍在", "true");
    check(tb.hiddenCount() >= 1, "放不下的进了溢出菜单", "true");
}

// ---- 7. 挂真控件 ----
void testChildWidget() {
    std::printf("\n[7] 真控件\n");
    TestToolbar tb;
    auto* probe = new Widget();   // 空白 Widget 当探针：只看几何被摆到哪
    probe->setMinimumSize(Size(80, 20));
    tb.addWidget(probe);
    tb.setGeometry(Rect(0, 0, 400, 34));

    expectInt("控件项在工具条的子树里", static_cast<int>(tb.children().size()), 1);
    const Rect r = tb.itemRect(0);
    expectInt("控件宽 = sizeHint 宽", r.w >= 80 ? 1 : 0, 1);
    check(probe->geometry() == r, "子控件几何跟 itemRect 一致", "true");
    expectInt("子控件在本地坐标 = 父坐标", probe->x(), r.x);
}

// ---- 8. 绘制 ----
void testPaint() {
    std::printf("\n[8] 绘制\n");
    TestToolbar tb;
    tb.addButton(1, "", IconId::Save);
    tb.addToggle(2, "", IconId::Eye);
    tb.addSeparator();
    tb.addButton(3, "", IconId::Folder);
    tb.setGeometry(Rect(0, 0, 400, 34));

    auto countRounded = [&](int& hovers) {
        DisplayList list;
        DisplayListCanvas c(list, Rect(0, 0, 400, 34), 1.f);
        tb.paint(c);
        hovers = 0;
        for (const DrawCmd& cmd : list.cmds) {
            // 整块圆角是面板底板；这里只数按钮级圆角底片
            if (cmd.type == CmdType::FillRoundRect && !(cmd.rect.x == 0 && cmd.rect.y == 0 &&
                                                        cmd.rect.w == 400 && cmd.rect.h == 34))
                ++hovers;
        }
    };
    int base = 0;
    countRounded(base);
    expectInt("无悬停/无选中时圆角底为 0", base, 0);

    // 悬停第一项 → 多一层圆角底
    MouseEvent mv = move(Point(22, 17));
    tb.mouseMoveEvent(mv);
    anim::finishAll();  // hover 是渐入动画：把过渡推到终点再看绘制结果
    int hov = 0;
    countRounded(hov);
    expectInt("悬停后 1 层", hov, 1);
    expectInt("悬停命中的项", tb.itemAt(Point(22, 17)) >= 0 ? 1 : 0, 1);

    // 移出后经过淡出，再清零。
    MouseEvent away = move(Point(390, 33));
    tb.mouseMoveEvent(away);
    int after = 0;
    anim::tickAll(16);
    countRounded(after);
    expectInt("移出时保留正在淡出的底片", after, 1);
    anim::finishAll();
    countRounded(after);
    expectInt("移开后回到 0 层", after, 0);

    // 选中态常驻：不悬停也有一层
    tb.setItemChecked(2, true);
    int checked = 0;
    countRounded(checked);
    expectInt("选中项画一层底", checked, 1);

    // 分隔条画了 1 条 FillRect
    int lines = 0;
    DisplayList list;
    DisplayListCanvas c(list, Rect(0, 0, 400, 34), 1.f);
    tb.paint(c);
    for (const DrawCmd& cmd : list.cmds) {
        if (cmd.type == CmdType::FillRect && cmd.rect.w <= 2) ++lines;
    }
    check(lines >= 1, "分隔条细线已绘制", "lines>=1");
}

// ---- 9. 样式 ----
void testStyle() {
    std::printf("\n[9] 样式\n");
    TestToolbar tb;
    tb.addButton(1, "", IconId::Save);
    tb.setGeometry(Rect(0, 0, 400, 34));
    check(!tb.hasExplicitStyle(), "默认跟随主题", "false");
    expectInt("主题项高 28", tb.itemRect(0).h, 28);

    ToolbarStyle st = tb.style();
    st.height = 22;
    st.iconSize = 20;
    st.btnPadX = 4;
    tb.setStyle(st);
    check(tb.hasExplicitStyle(), "setStyle 生效", "true");
    // 项在 cross 方向随工具条实际高度铺满（上下各留 3dp）：这里 34 - 6 = 28
    expectRect("覆盖后的项矩形", tb.itemRect(0), Rect(6, 3, 28, 28));

    tb.clearStyle();
    check(!tb.hasExplicitStyle(), "clearStyle 回到主题", "false");
    expectInt("回主题项高", tb.itemRect(0).h, 28);

    // 换主题通知不崩，且能重解析
    tb.notifyStyleChanged();
    expectInt("notifyStyleChanged 后仍可查询", tb.itemRect(0).h, 28);

    // TextUnderIcon（图标在上、文字在下）：默认项高要把 textUnderExtra 算进去，
    // 否则 hover/按下底片只有 28dp，比图标+文字还矮
    {
        TestToolbar tu;
        tu.setButtonStyle(Toolbar::ButtonStyle::TextUnderIcon);
        tu.addButton(1, "操作", IconId::Grid);
        const int expectH = tu.style().height + tu.style().textUnderExtra;
        tu.setGeometry(Rect(0, 0, 300, expectH + 6));
        expectInt("TextUnderIcon 项高含 textUnderExtra", tu.itemRect(0).h, expectH);
    }
}

// ---- 10. 自动换行（与溢出共存）----
void testWrap() {
    std::printf("\n[10] 换行\n");
    // 10 个图标按钮：宽 200 只能放 5 个/行；高 68 正好两行（28*2 + gap 2）
    TestToolbar tb;
    for (int i = 0; i < 10; ++i) tb.addButton(i + 1, "", IconId::Save);
    tb.setWrapEnabled(true);
    tb.setGeometry(Rect(0, 0, 200, 68));

    // avail=188；一行 5 项 = 32*5 + 2*4 = 168，第 6 项要 202 放不下
    expectInt("两行装下 10 项", tb.rows(), 2);
    check(!tb.isOverflowing(), "换行能装下时不出溢出按钮", "true");
    expectInt("没有项被收起", tb.hiddenCount(), 0);
    // 整块在高度里居中：start=(68-58)/2=5
    expectRect("第 1 项在第一行", tb.itemRect(0), Rect(6, 5, 32, 28));
    expectRect("第 5 项仍在第一行", tb.itemRect(4), Rect(142, 5, 32, 28));
    expectRect("第 6 项换到第二行", tb.itemRect(5), Rect(6, 35, 32, 28));
    expectRect("第 10 项", tb.itemRect(9), Rect(142, 35, 32, 28));

    // 窄到两行也装不下：才收进「»」，且「»」贴在被截断那一行的末端
    tb.setGeometry(Rect(0, 0, 120, 68));
    expectInt("仍是两行", tb.rows(), 2);
    check(tb.isOverflowing(), "换行也装不下→出溢出按钮", "true");
    // avail=108，溢出条预留 23+2-6=19 → 每行预算 89：32*2+2=66 放得下，第 3 个要 100 放不下
    expectInt("收进 6 项", tb.hiddenCount(), 6);
    expectRect("溢出按钮贴右端贯通整高", tb.overflowRect(), Rect(120 - 23, 0, 23, 68));
    check(tb.itemRect(1).right() <= tb.overflowRect().x, "可见项不压溢出按钮", "true");
    check(tb.itemRect(4).isEmpty(), "第 5 项被收起→无矩形", "true");

    // 行数封顶：高度够三行，但 maxRows=1 就退回"单行 + 溢出"
    tb.setMaxRows(1);
    tb.setGeometry(Rect(0, 0, 120, 98));
    expectInt("maxRows 封顶到一行", tb.rows(), 1);
    // 单行时溢出条仍贯通整高
    expectRect("单行时的溢出按钮位置", tb.overflowRect(), Rect(120 - 23, 0, 23, 98));

    // preferredRows 决定 sizeHint 的高度（否则外层永远只给一行高，换行无从发生）
    tb.setMaxRows(0);
    expectInt("默认 sizeHint 高 = 一行", tb.sizeHint().h, 34);
    tb.setPreferredRows(2);
    expectInt("两行 sizeHint 高 = 28*2 + 2 + 6", tb.sizeHint().h, 64);
    expectInt("最小高仍按一行（可以缩）", tb.minimumSizeHint().h, 34);

    // 弹性空白：贴在被截断那一行，吃掉该行剩余空间
    TestToolbar ts;
    for (int i = 0; i < 5; ++i) ts.addButton(i + 1, "", IconId::Save);
    ts.addSpacer();  // 第 6 项：跟在 5 个按钮后面 → 落在第一行末尾的空隙里
    ts.setWrapEnabled(true);
    ts.setGeometry(Rect(0, 0, 200, 68));
    // 第一行 5 项占 168，余 20 → 空白宽 18（右侧到 200-6=194）；只用到一行时整块居中 → y=(68-28)/2=20
    expectRect("换行时的弹性空白吃掉行内余量", ts.itemRect(5), Rect(176, 20, 18, 28));
}

}  // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI Toolbar test\n");
    testItems();
    testLayout();
    testOverflow();
    testClick();
    testKeyboard();
    testSpacer();
    testChildWidget();
    testPaint();
    testStyle();
    testWrap();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
