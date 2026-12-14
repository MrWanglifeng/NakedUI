// 分组框验收：GroupBox（Frame / Card 两种外观）+ CardGroupBox 兼容层
//
// 口径（与 docs/HANDOFF.md §4.4 对齐）：
//   * 一个控件两种外观；Card 就是原 CardGroupBox 的样子（卡片底 + 标题带 + 强调条）；
//   * 标题带高度按字体行高实测，内容区上边距自动跳过标题带，内容永远不压标题；
//   * contentPadding / contentRect / contentRadius / addContentWidget 与 CardGroupBox 同名同义；
//   * Frame 不铺底（能叠在卡片、侧栏、对话框任何一层上而不带自己的色块）。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/layout.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/groupbox.h"
#include "raster/display_list_canvas.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>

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

int paintCommands(GroupBox& gb) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, gb.width(), gb.height()), 1.f);
    gb.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 主题解析

void testResolve() {
    std::printf("\n[1] 两种外观的主题解析\n");
    const Theme& t = Application::instance().theme();

    GroupBox frame;
    check(frame.look() == GroupBoxLook::Frame, "默认外观 = Frame");
    check(frame.style().background.a == 0, "Frame 不铺底（background 透明）");
    check(frame.style().bandBackground.a == 0, "Frame 没有标题带底色");
    check(frame.style().border == t.border, "边框取 theme.border");
    check(frame.style().title == t.textSecondary, "Frame 标题用次级文字色");
    checkInt("Frame 内容留白", frame.style().contentPad, 10);
    checkInt("字号取 fontNormal", frame.style().fontPt, t.fontNormal);

    GroupBox card;
    card.setLook(GroupBoxLook::Card);
    check(card.style().background == t.surface, "Card 底板 = theme.surface");
    check(card.style().bandBackground == t.surfaceAlt, "标题带 = theme.surfaceAlt");
    check(card.style().title == t.textPrimary, "Card 标题用主文字色");
    check(card.style().accent == t.accent, "强调条 = theme.accent");
    check(card.style().radius == t.radius, "圆角取 theme.radius");

    CardGroupBox cgb("参数");
    check(cgb.look() == GroupBoxLook::Card, "CardGroupBox 构造即 Card");
    check(cgb.isAccentVisible(), "CardGroupBox 默认显示强调条");
    check(cgb.title() == "参数", "CardGroupBox 构造带标题");
    check(cgb.contentLayout() != nullptr, "CardGroupBox 自带内容布局");
    check(cgb.contentLayout() == cgb.layout(), "contentLayout() 就是 layout()");
}

// ---------------------------------------------------------------- 2. 内容区几何

void testContentGeometry() {
    std::printf("\n[2] 内容区几何与留白\n");

    GroupBox gb("尺寸");
    gb.setGeometry(Rect(0, 0, 240, 160));
    const Rect frameRect = gb.contentRect();
    checkInt("Frame contentRect.left", frameRect.x, gb.dp(10));
    checkInt("Frame contentRect.right 留白", gb.width() - frameRect.right(), gb.dp(10));
    checkInt("Frame contentRect.bottom 留白", gb.height() - frameRect.bottom(), gb.dp(10));
    check(frameRect.y > gb.dp(10), "Frame 内容从标题下方开始（top = " +
                                       std::to_string(frameRect.y) + "）");
    checkInt("Frame contentPadding()", gb.contentPadding(), 10);

    // 标题带高度必须真的按行高算：把标题换掉不改高度，换外观才改
    const int frameTop = frameRect.y;
    gb.setTitle("尺寸与单位（很长很长很长的标题，用来验证省略号不会把带子撑高）");
    checkInt("换长标题不改内容上边距", gb.contentRect().y, frameTop);

    gb.setLook(GroupBoxLook::Card);
    const Rect cardRect = gb.contentRect();
    check(cardRect.y > frameTop, "Card 标题带比 Frame 标题行高（" + std::to_string(cardRect.y) +
                                     " > " + std::to_string(frameTop) + "）");
    checkInt("Card contentRect.left", cardRect.x, gb.dp(10));

    // 留白归零：内容铺满左右下，但上边仍然让开标题带
    const int cardTop = cardRect.y;
    gb.setContentPadding(0);
    const Rect flush = gb.contentRect();
    checkInt("留白 0：左贴边", flush.x, 0);
    checkInt("留白 0：右贴边", gb.width() - flush.right(), 0);
    checkInt("留白 0：下贴边", gb.height() - flush.bottom(), 0);
    // Card 的上边距是"标题带 + pad/2"：铺满时仍让开整条标题带，只少了那半个 pad。
    checkInt("留白 0：上边只让开标题带", flush.y, cardTop - gb.dp(10) / 2);
    checkInt("contentPadding() 跟随覆盖", gb.contentPadding(), 0);

    gb.setContentPadding(10);
    check(gb.contentRect() == cardRect, "留白还原后几何回到原值");

    // 内圆角 = 外圆角 - 内容留白
    gb.setContentPadding(4);
    checkInt("contentRadius = radius - pad", gb.contentRadius(), gb.dp(gb.style().radius) - gb.dp(4));
    gb.setContentPadding(0);
    checkInt("留白 0 时内圆角 = 外圆角", gb.contentRadius(), gb.dp(gb.style().radius));
}

// ---------------------------------------------------------------- 3. 子控件摆放

void testLayout() {
    std::printf("\n[3] 子控件按内容区摆放\n");

    CardGroupBox card("参数");
    auto* name = new Button("名称");
    auto* value = new Button("值");
    card.addContentWidget(name);
    card.addContentWidget(value);
    checkInt("布局项数", card.contentLayout()->itemCount(), 2);

    card.setGeometry(Rect(0, 0, 260, 180));
    const Rect content = card.contentRect();
    checkInt("第一个子控件 x = 内容区左边界", name->x(), content.x);
    checkInt("第一个子控件宽度 = 内容区宽度", name->width(), content.w);
    check(name->y() >= content.y, "第一个子控件不压标题带（y = " + std::to_string(name->y()) + "）");
    check(value->y() > name->y(), "第二个子控件接在下面");
    check(value->y() + value->height() <= content.bottom(), "最后一个子控件落在内容区内");

    card.setGeometry(Rect(0, 0, 300, 220));
    checkInt("改尺寸后子控件跟着变宽", name->width(), card.contentRect().w);
    checkInt("内容区宽度 = 控件宽 - 2×留白", card.contentRect().w, 300 - card.dp(10) * 2);

    // 嵌一层：内层的内容区必须在外层的内容区里
    auto* inner = new GroupBox("内层");
    card.addContentWidget(inner);
    card.relayout();
    card.setGeometry(Rect(0, 0, 300, 260));
    const Rect innerRect(inner->x(), inner->y(), inner->width(), inner->height());
    const Rect outer = card.contentRect();
    check(innerRect.x >= outer.x && innerRect.right() <= outer.right(), "内层分组框横向在内容区内");
    check(innerRect.y >= outer.y && innerRect.bottom() <= outer.bottom(), "内层分组框纵向在内容区内");
    check(inner->contentRect().w > 0 && inner->contentRect().h > 0, "内层内容区非空");
}

// ---------------------------------------------------------------- 4. 尺寸提示

void testMetrics() {
    std::printf("\n[4] sizeHint / minimumSizeHint\n");

    GroupBox empty;
    empty.setTitle("分组");
    const Size hint = empty.sizeHint();
    check(hint.w >= empty.dp(200), "空分组框宽度 ≥ 200dp（" + std::to_string(hint.w) + "）");
    check(hint.h > empty.dp(30), "高度含标题带（" + std::to_string(hint.h) + "）");

    GroupBox longTitle("一个特别长的标题用来验证最小宽度会把标题算进去");
    check(longTitle.sizeHint().w > empty.sizeHint().w, "长标题把最小宽度撑开");

    const Size minHint = longTitle.minimumSizeHint();
    check(minHint.w >= longTitle.dp(160), "最小宽度 ≥ 160dp");
    check(minHint.h <= hint.h + longTitle.dp(60), "最小高度不至于比常规高度还夸张");

    CardGroupBox card("卡片");
    card.setGeometry(Rect(0, 0, 240, 180));
    check(card.minimumSizeHint().h >= card.contentRect().y,
          "最小高度不小于标题带 + 留白（" + std::to_string(card.minimumSizeHint().h) + "）");
}

// ---------------------------------------------------------------- 5. 样式覆盖 / 信号

void testStyleAndSignal() {
    std::printf("\n[5] 样式覆盖与 titleChanged\n");

    GroupBox gb("标题");
    int fired = 0;
    std::string last;
    gb.titleChanged.connect([&]() {
        ++fired;
        last = gb.title();
    });

    gb.setTitle("标题");
    checkInt("同值 setTitle 不发信号", fired, 0);
    gb.setTitle("新标题");
    checkInt("改标题发一次信号", fired, 1);
    check(last == "新标题", "信号里读到的是新标题");

    GroupBoxStyle custom = gb.style();
    custom.background = Color::fromHex(0x123456);
    custom.border = Color::fromHex(0x654321);
    custom.radius = 2;
    gb.setStyle(custom);
    check(gb.style().background == Color::fromHex(0x123456), "setStyle 覆盖底板");
    checkInt("setStyle 覆盖圆角", gb.style().radius, 2);

    gb.notifyStyleChanged();
    check(gb.style().background == Color::fromHex(0x123456), "notifyStyleChanged 不丢显式覆盖");
    check(gb.style().title == custom.title, "标题色仍是覆盖值");
}

// ---------------------------------------------------------------- 6. 绘制冒烟

void testPaint() {
    std::printf("\n[6] 绘制冒烟\n");

    GroupBox frame("Frame 外观");
    frame.addContentWidget(new Button("确定"));
    frame.setGeometry(Rect(0, 0, 240, 120));
    const int frameCount = paintCommands(frame);
    check(frameCount >= 2, "Frame 一帧录出 " + std::to_string(frameCount) + " 条指令（边框 + 标题）");

    CardGroupBox card("卡片外观");
    card.addContentWidget(new Button("确定"));
    card.setGeometry(Rect(0, 0, 240, 120));
    const int cardCount = paintCommands(card);
    check(cardCount > frameCount, "Card 比 Frame 多画（底板 / 标题带 / 分隔线 / 强调条）：" +
                                      std::to_string(cardCount) + " > " + std::to_string(frameCount));

    card.setAccentVisible(false);
    const int noAccent = paintCommands(card);
    check(noAccent < cardCount, "关掉强调条少一条指令（" + std::to_string(noAccent) + "）");

    GroupBox noTitle;
    noTitle.setGeometry(Rect(0, 0, 200, 100));
    check(paintCommands(noTitle) < frameCount, "空标题不录文字指令");

    frame.setEnabled(false);
    check(paintCommands(frame) >= 2, "禁用态照常画完");

    // 内容铺满 + 自定义底板：不崩、有指令
    GroupBox flush;
    GroupBoxStyle s = flush.style();
    s.background = Color::fromHex(0x202830);
    flush.setStyle(s);
    flush.setContentPadding(0);
    flush.setGeometry(Rect(0, 0, 200, 100));
    check(paintCommands(flush) >= 2, "铺满 + 自定义底板可绘制");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testResolve();
    testContentGeometry();
    testLayout();
    testMetrics();
    testStyleAndSignal();
    testPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
