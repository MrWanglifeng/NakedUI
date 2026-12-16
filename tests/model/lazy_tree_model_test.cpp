// NakedUI - 异步懒加载树模型验收
//
// 这里是整库唯一一处"跨线程 + 生命周期"的组合，失败模式全是很难复现的那种：
// 数据没到（界面永远转圈）、数据到了但模型没了（野指针崩溃）、
// loader 抛异常把队列线程打死（进程静默消失）。逐条钉住。
#include "nakedui/model/lazy_tree_model.h"

#include "nakedui/concurrency/task_queue.h"
#include "nakedui/core/dispatch.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 异步结果什么时候回来不确定，只泵固定轮次会漏。泵到条件成立或超时。
template <typename F>
bool pumpUntil(F pred, int timeoutMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        detail::dispatchDrain();
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    detail::dispatchDrain();
    return pred();
}

}  // namespace

int main() {
    markUiThread();

    // ---- 1. 根层异步加载 ----
    {
        LazyTreeModel model;
        model.setLoader([](int id) {
            if (id != 0) return std::vector<LazyChildSpec>{};
            return std::vector<LazyChildSpec>{
                {"alpha", IconId::None, true, 101},
                {"beta", IconId::None, false, 102},
            };
        });

        check(model.rootCount() == 0, "root empty before refresh");
        model.refresh();
        check(model.rootLoading(), "root marked loading right after refresh");

        check(pumpUntil([&] { return model.rootCount() == 2; }), "root children arrived");
        check(!model.rootLoading(), "root loading cleared");
        check(!model.rootFailed(), "root not failed");
        check(model.childCount(0) == 2, "childCount(0) matches rootCount");

        const int first = model.childAt(0, 0);
        const int second = model.childAt(0, 1);
        check(model.cellText(first, 0) == "alpha", "first child text");
        check(model.cellText(second, 0) == "beta", "second child text");
        check(model.payload(first) == 101, "payload carried through");
        check(model.parentOf(second) == 0, "parentOf root child");
        check(model.indexOf(second) == 1, "indexOf second child");
        // 有子项标记 → 应该呈现为懒节点
        check(model.isLazy(first), "hasChildren -> isLazy");
        check(!model.isLazy(second), "leaf is not lazy");
    }

    // ---- 2. 展开懒节点 + 只加载一次 ----
    {
        std::atomic<int> loads{0};
        LazyTreeModel model;
        model.setLoader([&loads](int id) {
            loads.fetch_add(1);
            if (id == 0) {
                return std::vector<LazyChildSpec>{{"folder", IconId::None, true, 1}};
            }
            return std::vector<LazyChildSpec>{{"inside", IconId::None, false, 2}};
        });

        model.refresh();
        pumpUntil([&] { return model.rootCount() == 1; });
        const int folder = model.childAt(0, 0);

        model.fetchChildren(folder);
        check(pumpUntil([&] { return model.childCount(folder) == 1; }), "lazy child loaded");
        check(model.cellText(model.childAt(folder, 0), 0) == "inside", "grandchild text");
        check(!model.isLazy(folder), "lazy flag cleared after load");

        // 已经加载过的节点再点一次不该重新读盘
        const int before = loads.load();
        model.fetchChildren(folder);
        pumpUntil([&] { return false; }, 100);
        check(loads.load() == before, "fetchChildren on loaded node does not reload");
    }

    // ---- 3. loader 抛异常：标记 failed，不打死进程 ----
    {
        LazyTreeModel model;
        model.setLoader([](int id) -> std::vector<LazyChildSpec> {
            if (id == 0) {
                return std::vector<LazyChildSpec>{{"broken", IconId::None, true, 7}};
            }
            throw std::runtime_error("archive is corrupt");
        });

        model.refresh();
        pumpUntil([&] { return model.rootCount() == 1; });
        const int broken = model.childAt(0, 0);

        model.fetchChildren(broken);
        check(pumpUntil([&] { return model.failed(broken); }), "loader exception -> failed flag");
        check(!model.loading(broken), "loading cleared after failure");
        // 失败后保持 lazy，用户再点应该能重试
        check(model.isLazy(broken), "failed node stays lazy for retry");
        check(model.childCount(broken) == 0, "failed node has no children");
    }

    // ---- 4. 析构时任务还在跑：不能崩 ----
    {
        std::atomic<bool> started{false};
        {
            LazyTreeModel model;
            model.setLoader([&started](int) {
                started.store(true);
                std::this_thread::sleep_for(std::chrono::milliseconds(60));
                return std::vector<LazyChildSpec>{{"late", IconId::None, false, 0}};
            });
            model.refresh();
            // 等 loader 真的开始跑，再析构 —— 这样析构时必然有在途任务
            pumpUntil([&] { return started.load(); }, 1000);
        }
        // 走完析构不崩就行；顺便泵一下，确认没有迟到的任务去碰已释放的对象
        detail::dispatchDrain();
        check(true, "destroy with in-flight loader");
    }

    // ---- 5. refresh 换代：旧一代的结果不许写进新树 ----
    {
        std::atomic<int> generation{0};
        LazyTreeModel model;
        model.setLoader([&generation](int) {
            const int gen = generation.load();
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            const std::string text = "gen" + std::to_string(gen);
            return std::vector<LazyChildSpec>{{text, IconId::None, false, 0}};
        });

        model.refresh();  // 第 1 代
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        generation.store(1);
        model.refresh();  // 第 2 代，第 1 代的结果此时还没回来

        check(pumpUntil([&] { return model.rootCount() == 1; }), "second generation loaded");
        // 等足够久让第 1 代的任务也回来
        pumpUntil([&] { return false; }, 200);

        check(model.rootCount() == 1, "stale generation did not append rows");
        const int child = model.childAt(0, 0);
        check(model.cellText(child, 0) == "gen1", "only newest generation content survived",
              std::string(model.cellText(child, 0)));
    }

    // ---- 6. 没有 loader 时 refresh：标记失败，不崩 ----
    {
        LazyTreeModel model;
        model.refresh();
        check(model.rootFailed(), "no loader -> rootFailed");
        check(model.rootCount() == 0, "no loader -> empty root");
    }

    std::printf(g_fails == 0 ? "\nALL PASS\n" : "\n%d FAILED\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
