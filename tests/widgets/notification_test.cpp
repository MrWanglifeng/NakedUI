// NakedUI - Notification 弹出式通知专项测试
// 校验：顶层默认承载、屏幕右上角定位、入场放大/离场缩小、排队与最大同屏、操作按钮回调。
// 期望输出末行 fails=0。
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/notification.h"
#include "nakedui/widgets/popup_window.h"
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
    std::printf("%s %-46s %s\n", ok ? "PASS" : "FAIL", tag, detail.c_str());
}

std::string rectStr(const Rect& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "(%d,%d,%d,%d)", r.x, r.y, r.w, r.h);
    buf[sizeof(buf) - 1] = 0;
    return buf;
}

void paintHost(Widget* host, int w, int h, DisplayList& out) {
    out.clear();
    DisplayListCanvas canvas(out, Rect(0, 0, w, h), 1.f);
    host->paint(canvas);
}

const DrawCmd* largestImage(const DisplayList& list) {
    const DrawCmd* best = nullptr;
    long bestArea = 0;
    for (const DrawCmd& c : list.cmds) {
        if (c.type != CmdType::Image) continue;
        const long area = static_cast<long>(c.rect.w) * c.rect.h;
        if (area > bestArea) {
            bestArea = area;
            best = &c;
        }
    }
    return best;
}

class PressProbe : public Widget {
public:
    explicit PressProbe(Widget* parent) : Widget(parent) {}
    int presses = 0;

protected:
    bool mousePressEvent(MouseEvent&) override {
        ++presses;
        return true;
    }
};

Widget* firstHostContent(Window& win) {
    for (Window* p : win.popupWindows()) {
        if (auto* pw = dynamic_cast<PopupWindow*>(p)) return pw->content();
    }
    return nullptr;
}

}  // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI Notification test\n");

    Window win;
    win.resize(900, 600);
    const OverlayStyle st = win.overlayStyle();
    const float inMs = static_cast<float>(std::max(1, st.toastIn.ms));
    const float outMs = static_cast<float>(std::max(1, st.toastOut.ms));

    // ---- 1. 默认顶层承载 + 屏幕右上角 ----
    std::printf("\n[1] 默认顶层承载 + 屏幕右上角 + 入场放大\n");
    NotificationOptions opt;
    opt.title = "导出完成";
    opt.body = "已生成 12 个 PDF 文件";
    opt.status = NotificationStatus::Success;
    opt.durationMs = 5000;
    opt.actions.push_back({"查看文件", [] {}, false});
    opt.actions.push_back({"打开目录", [] {}, true});
    const std::string id = Notification::show(&win, opt);
    check(!id.empty(), "show 返回通知 id", id);
    check(win.usesTopLevelPopups(), "默认弹层模式为 TopLevel", "");
    check(!win.popupWindows().empty(), "默认创建独立顶层宿主", std::to_string(win.popupWindows().size()));
    check(win.overlays().empty(), "默认不占用窗口浮层链", std::to_string(win.overlays().size()));
    auto* pw = win.popupWindows().empty() ? nullptr : dynamic_cast<PopupWindow*>(win.popupWindows().front());
    Widget* host = pw ? pw->content() : nullptr;
    check(host != nullptr, "取到通知宿主控件", "");
    if (!host) {
        std::printf("\nfails=%d\n", g_fails);
        return 1;
    }

    // 入场早期：已经有卡片位图，但处于缩小态
    host->animate(10.0);
    DisplayList earlyList;
    paintHost(host, host->width(), host->height(), earlyList);
    const DrawCmd* early = largestImage(earlyList);
    check(early != nullptr, "入场早期已能绘制卡片", early ? rectStr(early->rect) : "未找到");

    host->animate(static_cast<double>(inMs) + 50.0);
    DisplayList fullList;
    paintHost(host, host->width(), host->height(), fullList);
    const DrawCmd* full = largestImage(fullList);
    check(full != nullptr, "入场完成已绘制完整卡片", full ? rectStr(full->rect) : "未找到");
    if (early && full) {
        check(early->rect.w < full->rect.w, "入场宽度由小变大",
              "earlyW=" + std::to_string(early->rect.w) + " fullW=" + std::to_string(full->rect.w) +
                  " (动画未结束)");
    }
    // 卡片是 95% 实底：只画语义色时后面的界面会整片透上来，全不透明又太死板。
    // 卡片内容整体光栅进一张预乘 BGRA 位图，取出现次数最多的 alpha（卡片底占绝大多数面积）。
    if (full && full->image && full->image->width > 0 && full->image->height > 0) {
        const auto& px = full->image->pixels;
        int hist[256] = {0};
        for (uint32_t p : px) ++hist[(p >> 24) & 0xFFu];
        int modeAlpha = 0;
        for (int a = 1; a < 256; ++a) {
            if (hist[a] > hist[modeAlpha]) modeAlpha = a;
        }
        check(modeAlpha >= 230, "卡片底已压成实底", "alpha=" + std::to_string(modeAlpha));
        check(modeAlpha < 250, "卡片底保留一点透感", "alpha=" + std::to_string(modeAlpha));
    } else {
        check(false, "卡片底已压成实底", "没有卡片位图");
    }

    // 离屏平台拿不到显示器工作区，至少验证宿主窗口按卡片包围盒贴合并比卡片略大（透明留边）。
    const Rect g = pw->geometry();
    check(g.w >= 340 && g.h >= 96, "宿主窗口按卡片包围盒贴合", rectStr(g));

    // ---- 2. 最大同屏与排队 ----
    std::printf("\n[2] 最大同屏与排队提升\n");
    Notification::setMaxVisible(&win, 1);
    NotificationOptions o2;
    o2.title = "第二条通知";
    o2.body = "排队等待";
    const std::string id2 = Notification::show(&win, o2);
    NotificationOptions o3;
    o3.title = "第三条通知";
    const std::string id3 = Notification::show(&win, o3);
    check(id != id2 && id2 != id3, "不同通知 id 唯一", "");
    // 先关掉当前唯一可见项（非动画），第二条应从队列提升出来
    Notification::dismiss(&win, id, false);
    host = firstHostContent(win);
    check(host != nullptr, "队列提升后宿主仍存在", "");
    if (host) {
        host->animate(static_cast<double>(inMs) + 50.0);
        DisplayList list;
        paintHost(host, host->width(), host->height(), list);
        check(largestImage(list) != nullptr, "队列中的下一条已显示", "");
    }
    Notification::dismissAll(&win);
    if (host) host->animate(static_cast<double>(outMs) + 100.0);
    check(win.popupWindows().size() == 1, "顶层宿主保留到 owner 销毁（复用）",
          std::to_string(win.popupWindows().size()));
    check(pw && !pw->isShown(), "通知清空后宿主窗口隐藏", pw ? (pw->isShown() ? "shown" : "hidden") : "null");

    // ---- 2.3 操作按钮可点击并触发回调 ----
    std::printf("\n[2.3] 操作按钮命中与回调\n");
    int actionClicks = 0;
    NotificationOptions clickOpt;
    clickOpt.id = "action-test";
    clickOpt.title = "操作通知";
    clickOpt.body = "点击主按钮";
    clickOpt.actions.push_back({"取消", [] {}, false});
    clickOpt.actions.push_back({"确认", [&actionClicks] { ++actionClicks; }, true});
    Notification::show(&win, clickOpt);
    if (Widget* h = firstHostContent(win)) {
        h->animate(static_cast<double>(inMs) + 50.0);
        const Point primaryPt(h->width() - 10 - 14 - 30, h->height() - 10 - 12 - 13);
        MouseEvent down(MousePress, primaryPt, primaryPt, MouseButton::Left, LeftButton, 0, NoModifier);
        h->mousePressEvent(down);
        MouseEvent up(MouseRelease, primaryPt, primaryPt, MouseButton::Left, NoButton, 0, NoModifier);
        h->mouseReleaseEvent(up);
        check(actionClicks == 1, "点击主操作按钮触发回调", std::to_string(actionClicks));
    }
    Notification::dismissAll(&win);
    if (Widget* h = firstHostContent(win)) h->animate(static_cast<double>(outMs) + 100.0);

    // ---- 2.4 通知不拦截 owner 主窗点击（含隐藏后复用的顶层宿主） ----
    std::printf("\n[2.4] 通知不拦截主窗按钮点击\n");
    PressProbe probe(&win);
    probe.setGeometry(Rect(20, 40, 180, 40));
    NotificationOptions blockOpt;
    blockOpt.title = "不拦点击";
    Notification::show(&win, blockOpt);
    check(pw && !pw->popupBlocksOwnerInput(), "顶层通知宿主不拦截 owner 输入", "");
    win.framePointer(PointerAction::Press, Point(30, 50), MouseButton::Left, LeftButton, 0, NoModifier);
    win.framePointer(PointerAction::Release, Point(30, 50), MouseButton::Left, NoButton, 0, NoModifier);
    check(probe.presses == 1, "通知显示时主窗按钮仍可立即点击", std::to_string(probe.presses));
    Notification::dismissAll(&win);
    if (Widget* h = firstHostContent(win)) h->animate(static_cast<double>(outMs) + 100.0);
    win.framePointer(PointerAction::Press, Point(30, 50), MouseButton::Left, LeftButton, 0, NoModifier);
    win.framePointer(PointerAction::Release, Point(30, 50), MouseButton::Left, NoButton, 0, NoModifier);
    check(probe.presses == 2, "通知隐藏后复用宿主仍不拦截点击", std::to_string(probe.presses));

    // ---- 3. 手动 dismiss 动画：由大缩小并最终移除 ----
    std::printf("\n[3] 离场由大缩小\n");
    NotificationOptions o4;
    o4.title = "即将关闭";
    o4.durationMs = 0;
    const std::string id4 = Notification::show(&win, o4);
    if (Widget* h = firstHostContent(win)) {
        h->animate(static_cast<double>(inMs) + 50.0);
        DisplayList beforeList;
        paintHost(h, h->width(), h->height(), beforeList);
        const DrawCmd* before = largestImage(beforeList);
        Notification::dismiss(&win, id4, true);
        h->animate(std::max(1.0, outMs * 0.45));
        DisplayList midList;
        paintHost(h, h->width(), h->height(), midList);
        const DrawCmd* mid = largestImage(midList);
        check(before && mid, "离场中仍有卡片缩放帧", "");
        if (before && mid) {
            check(mid->rect.w < before->rect.w, "离场宽度由大变小",
                  "beforeW=" + std::to_string(before->rect.w) + " midW=" + std::to_string(mid->rect.w));
        }
        h->animate(outMs + 100.0);
        check(!pw || !pw->isShown(), "离场完成后宿主隐藏", pw ? (pw->isShown() ? "shown" : "hidden") : "null");
    }

    // ---- 4. WindowTopRight 在 Overlay 模式走窗口内浮层 ----
    std::printf("\n[4] Overlay 模式与 Window 位置\n");
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    NotificationOptions o5;
    o5.title = "窗口内通知";
    o5.placement = NotificationPlacement::WindowTopRight;
    Notification::show(&win, o5);
    check(win.overlays().size() == 1, "Window 位置在 Overlay 模式挂窗口浮层",
          std::to_string(win.overlays().size()));
    Notification::dismissAll(&win);
    for (Widget* o : win.overlays()) o->animate(outMs * 2.0 + 100.0);
    win.setPopupPanelMode(Window::PopupPanelMode::TopLevel);

    // ---- 5. 可选真机冒烟：NAKEDUI_NOTIFICATION_LIVE=1 时验证顶层窗口上屏与屏幕右上角定位 ----
    if (std::getenv("NAKEDUI_NOTIFICATION_LIVE")) {
        std::printf("\n[5] 真机顶层通知冒烟\n");
        win.show();
        NotificationOptions live;
        live.title = "真机通知";
        live.body = "独立顶层窗口，屏幕右上角弹出";
        live.durationMs = 3000;
        Notification::show(&win, live);
        PopupWindow* hostWin = nullptr;
        for (Window* p : win.popupWindows()) {
            if (auto* pw = dynamic_cast<PopupWindow*>(p); pw && pw->content()) {
                hostWin = pw;
                break;
            }
        }
        for (int i = 0; i < 16; ++i) detail::platformProcessEvents();
        check(hostWin && hostWin->isShown(), "通知已用独立顶层窗口显示", "");
        if (hostWin) {
            const Point org = win.screenOrigin();
            const Rect work = detail::platformScreenWorkRectAtPoint(org.x + win.width() / 2,
                                                                   org.y + win.height() / 2);
            const Rect g = hostWin->frameGeometry();
            check(g.w >= 340 && g.h >= 80, "真机宿主按卡片包围盒贴合", rectStr(g));
            if (!work.isEmpty())
                // 入场初期还有 10dp 的轻微下滑（宿主已按卡片包围盒外扩 10dp），允许落到工作区上方一小段。
                check(g.right() >= work.right() - 80 && g.y >= work.y - 20 && g.y < work.y + 120,
                      "通知贴近屏幕右上角", rectStr(g) + " work=" + rectStr(work));
        }
        Notification::dismissAll(&win);
        for (int i = 0; i < 60; ++i) detail::platformProcessEvents();
        win.hide();
    }

    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}