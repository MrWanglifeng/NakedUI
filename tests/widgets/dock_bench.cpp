// NakedUI - Dock 模块性能压测（控制台，无消息泵）
//
// 目的不是跑分，是给出"这套 Dock 在什么规模下还够快"的硬数字，方便日后回归对比：
//   A 建树      32 个面板铺成多层分割，到底花多少时间
//   B 落点判定  拖拽时每帧都要算的 dropTargetAt，微秒级还是毫秒级
//   C 页签切换  区域 setCurrentIndex 的固定开销（含 ensureTabVisible）
//   D 快照      saveState/restoreState 一整棵树序列化 + 反序列化重建
//   E 自动隐藏  收进条里 / 弹回来（含条的重排）
//   F 浮出/停回  真开浮窗（会建 HWND，但不 pump，所以不画）
//   G 整窗绘制  录指令 + 光栅化一帧的耗时（含 32 个面板的标题带）
//
// 用法：dock_bench.exe [--fast]   --fast 把循环次数降到 1/5，CI 里用
// 输出末行是 SUMMARY，便于脚本抓取。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/splitter.h"
#include "nakedui/core/window.h"

#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

double ms() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double, std::milli>(clock::now() - t0).count();
}

struct Row {
    std::string name;
    int ops = 0;
    double total = 0.0;
    std::string note;
};

std::vector<Row> g_rows;

void report(const std::string& name, int ops, double totalMs, const std::string& note = std::string()) {
    Row r;
    r.name = name;
    r.ops = ops;
    r.total = totalMs;
    r.note = note;
    g_rows.push_back(r);
    std::printf("  %-22s %8d ops  %9.2f ms  %10.1f us/op  %s\n", name.c_str(), ops, totalMs,
                ops > 0 ? totalMs * 1000.0 / ops : 0.0, note.c_str());
}

DockWidget* makeDock(const std::string& id, const std::string& title) {
    auto* d = new DockWidget(id, title);
    d->setContent(new Panel());
    return d;
}

}  // namespace

int main(int argc, char** argv) {
    bool fast = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--fast") fast = true;
    }
    const int kBig = fast ? 2000 : 10000;
    const int kMid = fast ? 40 : 200;
    const int kFrames = fast ? 40 : 200;

    const int W = 1280, H = 820;

    Window win("dock_bench");
    win.resize(W, H);
    // 控制台里没有后端窗口，resize 只落在 impl 上；直接驱动内核的尺寸入口，
    // 否则整棵树按 0x0 布局，录出来是空的（这一点坑过一轮"绘制只要 2us"）。
    win.frameResize(Size(W, H));
    win.setVisible(true);   // 控制台没有 show()，可见位得手动立起来，否则整棵树被剪掉

    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, W, H));
    mgr->setVisible(true);

    // ---------------------------------------------------------------- A 建树
    std::printf("\n[A] 建 %d 个面板的树\n", 32);
    std::vector<DockWidget*> docks;
    {
        const double t0 = ms();
        for (int i = 0; i < 32; ++i) {
            char id[16], title[16];
            std::snprintf(id, sizeof id, "d%d", i);
            std::snprintf(title, sizeof title, "面板%d", i);
            DockWidget* d = makeDock(id, title);
            docks.push_back(d);
            // 前 8 个并成页签（一块区域 8 页），其余按四边轮流切分
            static const DockSide sides[] = {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom};
            if (i < 8) {
                mgr->addDockWidget(i == 0 ? DockSide::Center : DockSide::Center, d);
            } else {
                mgr->addDockWidget(sides[i % 4], d);
            }
        }
        mgr->setGeometry(Rect(0, 0, W, H));
        win.frameResize(Size(W, H));
        const double dt = ms() - t0;
        report("build32", 32, dt, "含区域创建与 relayoutTree");
    }
    {
        auto areas = mgr->container()->areas();
        std::printf("  区域数=%d  面板数=%d\n", static_cast<int>(areas.size()), static_cast<int>(docks.size()));
    }

    // ---------------------------------------------------------------- B 落点判定
    {
        const double t0 = ms();
        int hits = 0;
        for (int i = 0; i < kBig; ++i) {
            const int x = 40 + (i * 37) % (W - 80);
            const int y = 40 + (i * 53) % (H - 80);
            DockDropTarget t;
            DockArea* hover = nullptr;
            if (mgr->container()->dropTargetAt(Point(x, y), &t, &hover, nullptr, DockSidesAll)) ++hits;
        }
        const double dt = ms() - t0;
        char note[64];
        std::snprintf(note, sizeof note, "命中 %d", hits);
        report("dropTargetAt", kBig, dt, note);
    }

    // ---------------------------------------------------------------- C 页签切换
    {
        auto areas = mgr->container()->areas();
        DockArea* multi = nullptr;
        for (DockArea* a : areas) {
            if (a->count() > 1) {
                multi = a;
                break;
            }
        }
        if (multi) {
            const int n = multi->count();
            const double t0 = ms();
            for (int i = 0; i < kBig; ++i) multi->setCurrentIndex(i % n);
            report("setCurrentIndex", kBig, ms() - t0, "含 ensureTabVisible");
        }
    }

    // ---------------------------------------------------------------- D 快照
    {
        std::string snapshot;
        {
            const double t0 = ms();
            for (int i = 0; i < kMid; ++i) snapshot = mgr->saveState();
            report("saveState", kMid, ms() - t0, std::to_string(snapshot.size()) + " 字节");
        }
        {
            const double t0 = ms();
            for (int i = 0; i < kMid; ++i) mgr->restoreState(snapshot);
            report("restoreState", kMid, ms() - t0, "重建整棵树");
        }
    }

    // ---------------------------------------------------------------- E 自动隐藏
    {
        DockWidget* d = docks.empty() ? nullptr : docks.back();
        if (d) {
            const double t0 = ms();
            for (int i = 0; i < kMid; ++i) {
                mgr->setDockWidgetAutoHidden(d, true);
                mgr->setDockWidgetAutoHidden(d, false);
            }
            report("autoHide x2", kMid, ms() - t0, "收进条 + 弹回");
        }
    }

    // ---------------------------------------------------------------- F 浮出 / 停回
    {
        DockWidget* d = docks.empty() ? nullptr : docks[docks.size() / 2];
        if (d) {
            const int n = fast ? 20 : 100;
            // 没有消息泵，浮窗的销毁靠 animate 里的延迟删除；每轮排空一次，
            // 否则窗口会越堆越多，测出来的是"堆窗口"不是"浮出"。
            auto drain = [mgr] {
                for (int k = 0; k < 16 && mgr->animate(16.0); ++k) {
                }
            };
            double tFloat = 0.0, tBack = 0.0;
            for (int i = 0; i < n; ++i) {
                double t0 = ms();
                mgr->setDockWidgetFloating(d, true);
                tFloat += ms() - t0;
                t0 = ms();
                mgr->setDockWidgetFloating(d, false);
                tBack += ms() - t0;
                drain();
            }
            report("float→窗口", n, tFloat, "建浮窗 + 搬区域");
            report("stop→停回", n, tBack, "复原树 + 排队销毁窗口");
        }
    }

    // ---------------------------------------------------------------- G 整窗绘制
    {
        std::vector<uint32_t> buf(static_cast<size_t>(W) * H, 0u);
        Surface s = Surface::fromBuffer(buf.data(), W, H, W, PixelFormat::BGRA8);
        Renderer r;

        double recMs = 0.0, renMs = 0.0;
        std::size_t cmds = 0;
        for (int f = 0; f < kFrames; ++f) {
            DisplayList list;
            DisplayListCanvas c(list, Rect(0, 0, W, H), 1.f);
            const double t0 = ms();
            win.framePaint(c, Size(W, H));
            recMs += ms() - t0;
            cmds = list.size();

            const double t1 = ms();
            r.render(s, list);
            renMs += ms() - t1;
        }
        report("framePaint(record)", kFrames, recMs, "布局 + 录指令，指令数 " + std::to_string(cmds));
        report("framePaint(render)", kFrames, renMs, "光栅化整窗");
        char bufNote[96];
        std::snprintf(bufNote, sizeof bufNote, "合计 %.2f ms/帧", (recMs + renMs) / kFrames);
        report("frame total", kFrames, recMs + renMs, bufNote);
    }

    // ---------------------------------------------------------------- 汇总
    std::printf("\nSUMMARY  rows=%d  mode=%s\n", static_cast<int>(g_rows.size()), fast ? "fast" : "full");
    for (const Row& r : g_rows) {
        std::printf("  %-22s %10.1f us/op\n", r.name.c_str(), r.ops > 0 ? r.total * 1000.0 / r.ops : 0.0);
    }
    return 0;
}