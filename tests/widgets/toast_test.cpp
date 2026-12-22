// NakedUI - Toast 专项测试
// 校验：
//   1) 顶部弹出并向下堆叠（最新一条在最上面）；
//   2) 入场从小放大、离场（自然到期 / 手动关闭）从大缩小；
//   3) 底色使用状态色半透明填充；
//   4) 多条叠加时旧条让位到新条下方。
// 期望输出末行 fails=0。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/toast.h"
#include "nakedui/widgets/popup_window.h"
#include "nakedui/core/window.h"
#include "platform/platform.h"
#include "raster/display_list_canvas.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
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

void check(bool ok, const char* tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-48s %s\n", ok ? "PASS" : "FAIL", tag, detail.c_str());
}

std::string rectStr(const Rect& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "(%d,%d,%d,%d)", r.x, r.y, r.w, r.h);
    return buf;
}

bool sameRgb(const Color& a, const Color& b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// 卡片底色是状态色的半透明填充；左侧竖条是同一色但不是全透明。取同色 + alpha < 255 的圆角填充里面积最大的那个。
const DrawCmd* findStatusFill(const DisplayList& list, const Color& status) {
    const DrawCmd* best = nullptr;
    long bestArea = 0;
    for (const DrawCmd& c : list.cmds) {
        if (c.type != CmdType::FillRoundRect) continue;
        if (!sameRgb(c.color, status)) continue;
        if (c.color.a == 0 || c.color.a >= 255) continue;
        const long area = static_cast<long>(c.rect.w) * c.rect.h;
        if (area > bestArea) {
            bestArea = area;
            best = &c;
        }
    }
    return best;
}

void paintHost(Widget* host, int w, int h, DisplayList& out) {
    out.clear();
    DisplayListCanvas canvas(out, Rect(0, 0, w, h), 1.f);
    host->paint(canvas);
}

} // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI Toast test\n");

    Window win;
    win.resize(900, 600);
    // 本节验证窗口内浮层承载的 Toast 版式与动画；默认顶层形态在 [6] 真机分支单独验证。
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    const OverlayStyle st = win.overlayStyle();
    const int inMs = std::max(1, st.toastIn.ms);
    const int outMs = std::max(1, st.toastOut.ms);
    const Color warn = st.toastWarning;

    // ---- 1. 顶部弹出、入场放大、状态色半透明底色 ----
    std::printf("\n[1] 顶部弹出 + 入场放大 + 状态色半透明底\n");
    Toast::warning(&win, "顶部提示", 1000);
    check(!win.overlays().empty(), "Toast 宿主已创建", "");
    Widget* host = win.overlays().empty() ? nullptr : win.overlays().back();
    if (!host) {
        std::printf("\nfails=%d\n", g_fails);
        return 1;
    }

    host->animate(20.0);
    DisplayList earlyList;
    paintHost(host, win.width(), win.height(), earlyList);
    const DrawCmd* early = findStatusFill(earlyList, warn);
    check(early != nullptr, "入场早期存在状态色半透明底", early ? rectStr(early->rect) : "未找到");
    if (early) {
        check(early->rect.y >= 0 && early->rect.y < win.height() / 2, "卡片从窗口顶部区域出现",
              rectStr(early->rect));
        check(early->color.a > 0 && early->color.a < 255, "底色为状态色半透明填充",
              "alpha=" + std::to_string(early->color.a));
    }

    host->animate(static_cast<double>(inMs) + 20.0);
    DisplayList fullList;
    paintHost(host, win.width(), win.height(), fullList);
    const DrawCmd* full = findStatusFill(fullList, warn);
    check(full != nullptr, "入场完成存在完整卡片", full ? rectStr(full->rect) : "未找到");
    if (early && full) {
        check(early->rect.w < full->rect.w, "入场宽度由小变大",
              "earlyW=" + std::to_string(early->rect.w) + " fullW=" + std::to_string(full->rect.w));
        check(full->rect.y < 80, "稳定位置贴近顶部", rectStr(full->rect));
        check(full->rect.w >= 260, "默认宽度已加大", rectStr(full->rect));
        check(full->color.a < 255 && full->color.a > 0, "稳定态底色仍为半透明状态色",
              "alpha=" + std::to_string(full->color.a));
        check(full->color.a == static_cast<int>(warn.a * 0.38f + 0.5f), "底色不透明度已提高",
              "alpha=" + std::to_string(full->color.a));
    }

    // 卡片是 95% 实底：只画语义色时后面的界面会整片透上来；全不透明又太死板，留一点透感。
    // 状态色层叠在底色层上，底色 alpha 由 toast.cpp 的 kToastCardOpacity 反解得到。
    {
        const DrawCmd* base = nullptr;
        long bestArea = 0;
        for (const DrawCmd& c : fullList.cmds) {
            if (c.type != CmdType::FillRoundRect || c.color.a < 230 || !sameRgb(c.color, st.cardBg)) continue;
            const long area = static_cast<long>(c.rect.w) * c.rect.h;
            if (area > bestArea) {
                bestArea = area;
                base = &c;
            }
        }
        check(base != nullptr, "卡片有 95% 实底", base ? rectStr(base->rect) : "未找到");
        if (base && full) {
            check(base->rect == full->rect, "实底与卡片同矩形", rectStr(base->rect));
            check(base->color.a < 250, "实底保留一点透感", "alpha=" + std::to_string(base->color.a));
        }
    }

    // ---- 2. 自然到期离场缩小 ----
    std::printf("\n[2] 到期离场缩小\n");
    const int fullAge = 20 + inMs + 20;
    const int outStartAge = std::max(inMs, 1000 - outMs);
    const int advanceToMidOut = std::max(1, outStartAge + outMs / 2 - fullAge);
    host->animate(static_cast<double>(advanceToMidOut));
    DisplayList outList;
    paintHost(host, win.width(), win.height(), outList);
    const DrawCmd* midOut = findStatusFill(outList, warn);
    check(midOut != nullptr, "离场中段仍有卡片", midOut ? rectStr(midOut->rect) : "未找到");
    if (midOut && full) {
        check(midOut->rect.w < full->rect.w, "消失时宽度由大变小",
              "midW=" + std::to_string(midOut->rect.w) + " fullW=" + std::to_string(full->rect.w));
        check(midOut->color.a <= full->color.a, "消失时同步淡出",
              "midA=" + std::to_string(midOut->color.a) + " fullA=" + std::to_string(full->color.a));
    }
    host->animate(static_cast<double>(outMs + 60));
    DisplayList goneList;
    paintHost(host, win.width(), win.height(), goneList);
    check(findStatusFill(goneList, warn) == nullptr, "到期后卡片移除", "");

    // ---- 3. 手动关闭也走缩小离场 ----
    std::printf("\n[3] 手动关闭缩小\n");
    const Color succ = st.toastSuccess;
    Toast::success(&win, "手动关闭", 5000);
    host->animate(static_cast<double>(inMs) + 120.0);
    DisplayList closeFullList;
    paintHost(host, win.width(), win.height(), closeFullList);
    const DrawCmd* closeFull = findStatusFill(closeFullList, succ);
    check(closeFull != nullptr, "手动关闭前存在完整卡片", closeFull ? rectStr(closeFull->rect) : "未找到");
    if (closeFull) {
        const Rect cr = closeFull->rect;
        // scale=1 时绘制矩形就是卡片本体；关闭按钮位于右上内缩 6dp、直径 20dp。
        const Point closePos(cr.right() - 16, cr.y + cr.h / 2);
        MouseEvent press(MouseAction::MousePress, closePos, closePos, MouseButton::Left, LeftButton, 0, NoModifier);
        host->mousePressEvent(press);
        host->animate(30.0);
        DisplayList closingList;
        paintHost(host, win.width(), win.height(), closingList);
        const DrawCmd* closing = findStatusFill(closingList, succ);
        check(closing != nullptr && closing->rect.w < closeFull->rect.w, "手动关闭宽度由大变小",
              closing ? ("closingW=" + std::to_string(closing->rect.w) + " fullW=" + std::to_string(closeFull->rect.w))
                      : "未找到");
    }
    Toast::clear(&win);

    // ---- 4. 顶部向下堆叠：新的在上、旧的在下 ----
    std::printf("\n[4] 顶部堆叠顺序\n");
    const Color info = st.toastInfo;
    Toast::success(&win, "旧提示", 3000);
    Toast::error(&win, "新提示", 3000);
    host->animate(static_cast<double>(inMs) + 120.0);
    DisplayList stackList;
    paintHost(host, win.width(), win.height(), stackList);
    const DrawCmd* oldFill = findStatusFill(stackList, succ);
    const DrawCmd* newFill = findStatusFill(stackList, st.toastError);
    check(oldFill != nullptr && newFill != nullptr, "堆叠两条都存在",
          (oldFill ? rectStr(oldFill->rect) : "无旧") + " / " + (newFill ? rectStr(newFill->rect) : "无新"));
    if (oldFill && newFill) {
        check(newFill->rect.y < oldFill->rect.y, "最新一条位于上方，旧条让位到下方",
              "newY=" + std::to_string(newFill->rect.y) + " oldY=" + std::to_string(oldFill->rect.y));
        check(newFill->rect.y < win.height() / 2 && oldFill->rect.y < win.height() / 2,
              "两条都位于窗口顶部区域", "");
    }
    (void)info;
    Toast::clear(&win);

    // ---- 5. ToastOptions：位置 / 尺寸 / 偏移 / 时间 ----
    std::printf("\n[5] ToastOptions 位置、尺寸、偏移与停留时间\n");
    ToastOptions brOpt;
    brOpt.placement = ToastPlacement::BottomRight;
    brOpt.widthDp = 320;
    brOpt.heightDp = 72;
    brOpt.durationMs = 5000;
    brOpt.offsetX = -10;
    brOpt.offsetY = -4;
    Toast::show(&win, "右下角固定尺寸", ToastKind::Success, brOpt);
    host->animate(static_cast<double>(inMs) + 120.0);
    DisplayList brList;
    paintHost(host, win.width(), win.height(), brList);
    const DrawCmd* br = findStatusFill(brList, succ);
    check(br != nullptr, "右下角 Toast 存在", br ? rectStr(br->rect) : "未找到");
    if (br) {
        check(br->rect.w == 320 && br->rect.h == 72, "固定宽高按逻辑 dp 生效",
              rectStr(br->rect));
        check(br->rect.right() == win.width() - 12 - 10, "BottomRight 与 offsetX 生效",
              "right=" + std::to_string(br->rect.right()) +
                  " want=" + std::to_string(win.width() - 22));
        check(br->rect.bottom() == win.height() - 16 - 4, "BottomRight 与 offsetY 生效",
              "bottom=" + std::to_string(br->rect.bottom()) +
                  " want=" + std::to_string(win.height() - 20));
    }

    Toast::clear(&win);
    ToastOptions tlOpt;
    tlOpt.placement = ToastPlacement::TopLeft;
    tlOpt.widthDp = 240;
    tlOpt.heightDp = 48;
    tlOpt.durationMs = 5000;
    tlOpt.offsetX = 8;
    tlOpt.offsetY = 6;
    Toast::success(&win, "左上角", tlOpt);
    host->animate(static_cast<double>(inMs) + 120.0);
    DisplayList tlList;
    paintHost(host, win.width(), win.height(), tlList);
    const DrawCmd* tl = findStatusFill(tlList, succ);
    check(tl != nullptr, "左上角 Toast 存在", tl ? rectStr(tl->rect) : "未找到");
    if (tl) {
        check(tl->rect.x == 12 + 8 && tl->rect.y == 16 + 6, "TopLeft 与 offsetX/offsetY 生效",
              rectStr(tl->rect));
        check(tl->rect.w == 240 && tl->rect.h == 48, "左上角固定宽高生效", rectStr(tl->rect));
    }

    // 底部堆叠：同一个位置内部最新一条贴底，旧条向上让位
    Toast::clear(&win);
    ToastOptions stackOpt;
    stackOpt.placement = ToastPlacement::BottomCenter;
    stackOpt.durationMs = 5000;
    Toast::success(&win, "旧底部提示", stackOpt);
    stackOpt.durationMs = 5000;
    Toast::error(&win, "新底部提示", stackOpt);
    host->animate(static_cast<double>(inMs) + 120.0);
    DisplayList bottomList;
    paintHost(host, win.width(), win.height(), bottomList);
    const DrawCmd* oldBottom = findStatusFill(bottomList, succ);
    const DrawCmd* newBottom = findStatusFill(bottomList, st.toastError);
    check(oldBottom != nullptr && newBottom != nullptr, "底部堆叠两条都存在",
          (oldBottom ? rectStr(oldBottom->rect) : "无旧") + " / " +
              (newBottom ? rectStr(newBottom->rect) : "无新"));
    if (oldBottom && newBottom) {
        check(newBottom->rect.y > oldBottom->rect.y, "底部堆叠：最新一条位于下方，旧条向上让位",
              "newY=" + std::to_string(newBottom->rect.y) +
                  " oldY=" + std::to_string(oldBottom->rect.y));
        check(oldBottom->rect.bottom() == newBottom->rect.y - st.toastGap,
              "底部堆叠间距为 toastGap",
              "oldBottom=" + std::to_string(oldBottom->rect.bottom()) +
                  " newTop=" + std::to_string(newBottom->rect.y));
    }

    // 停留时间：durationMs <= 0 常驻；短时长到期后移除
    Toast::clear(&win);
    ToastOptions resident;
    resident.placement = ToastPlacement::BottomLeft;
    resident.durationMs = 0;
    Toast::show(&win, "常驻提示", ToastKind::Info, resident);
    host->animate(100000.0);
    DisplayList residentList;
    paintHost(host, win.width(), win.height(), residentList);
    check(findStatusFill(residentList, info) != nullptr, "durationMs=0 常驻不消失", "");

    Toast::clear(&win);
    ToastOptions timed;
    timed.durationMs = 600;
    Toast::show(&win, "短时提示", ToastKind::Warning, timed);
    host->animate(200.0);
    DisplayList timedAlive;
    paintHost(host, win.width(), win.height(), timedAlive);
    check(findStatusFill(timedAlive, warn) != nullptr, "停留时间内提示仍存在", "");
    host->animate(500.0);
    DisplayList timedGone;
    paintHost(host, win.width(), win.height(), timedGone);
    check(findStatusFill(timedGone, warn) == nullptr, "超过停留时间后提示移除", "");
    Toast::clear(&win);

    // ---- 6. 可选真机冒烟：NAKEDUI_TOAST_LIVE=1 时验证顶层窗口与屏幕顶部定位 ----
    if (std::getenv("NAKEDUI_TOAST_LIVE")) {
        std::printf("\n[6] 顶层 Toast 与屏幕顶部真机冒烟\n");
        win.show();
        win.setPopupPanelMode(Window::PopupPanelMode::TopLevel);
        ToastOptions topOpt;
        topOpt.placement = ToastPlacement::ScreenTopCenter;
        topOpt.durationMs = 1600;
        Toast::success(&win, "屏幕顶部顶层 Toast 冒烟", topOpt);
        bool found = false;
        PopupWindow* host = nullptr;
        for (Window* p : win.popupWindows()) {
            auto* pw = dynamic_cast<PopupWindow*>(p);
            if (pw && pw->content()) {
                found = true;
                host = pw;
                break;
            }
        }
        for (int i = 0; i < 16; ++i) detail::platformProcessEvents();
        check(found && host && host->isShown(), "屏幕顶部 Toast 已用独立顶层窗口显示", "");
        check(host && !host->popupBlocksOwnerInput(), "Toast 顶层宿主不拦截主窗点击", "");
        if (host) {
            const Point org = win.screenOrigin();
            const Rect work = detail::platformScreenWorkRectAtPoint(org.x + win.width() / 2, org.y + win.height() / 2);
            const Point hp = host->screenOrigin();
            check(hp.y >= work.y - 20 && hp.y < work.y + 120, "屏幕顶部 Toast 宿主位于工作区顶部",
                  "hostY=" + std::to_string(hp.y) + " workY=" + std::to_string(work.y));
        }
        Toast::clear(&win);
        for (int i = 0; i < 4; ++i) detail::platformProcessEvents();
        check(host && !host->isShown(), "Toast::clear 隐藏顶层宿主", "");
        win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
        win.hide();
    }

    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}