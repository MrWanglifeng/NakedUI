// TaskGraph 验收：依赖 / 优先级 / 取消 / help pump / 提交吞吐
#include "nakedui/concurrency/task_graph.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what, const std::string& detail = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("PASS %s\n", what.c_str());
    } else {
        ++g_fail;
        std::printf("FAIL %s %s\n", what.c_str(), detail.c_str());
    }
}

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// 把目标线程钉住的门闩：worker 卡在这里，后续节点全在桶里排队，
// 这样"提交耗时"和"优先级顺序"才是可控的
void spinUntil(const std::atomic<bool>& flag) {
    while (!flag.load(std::memory_order_acquire))
        std::this_thread::sleep_for(std::chrono::microseconds(200));
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // [1] 线性依赖
    {
        nui::TaskGraph g(2);
        std::mutex om;
        std::vector<int> order;
        auto a = g.add([&] { std::lock_guard<std::mutex> lk(om); order.push_back(1); });
        auto b = g.add([&] { std::lock_guard<std::mutex> lk(om); order.push_back(2); }, {a});
        auto c = g.add([&] { std::lock_guard<std::mutex> lk(om); order.push_back(3); }, {b});
        c.wait();
        std::string got;
        for (int v : order) got += std::to_string(v);
        check(got == "123", "[1] 线性链 A->B->C 严格按序", got);
        check(g.pending() == 0, "[1] 全部完成后 pending 归零", std::to_string(g.pending()));
    }

    // [2] 菱形依赖：合成节点必须看到两个上游都写完
    {
        nui::TaskGraph g(4);
        int bad = 0;
        for (int round = 0; round < 200; ++round) {
            std::atomic<int> a{0}, b{0}, c{0};
            std::atomic<bool> composed{false};
            auto ha = g.add([&] { a.store(1); });
            auto hb = g.add([&] { if (a.load() == 1) b.store(1); }, {ha});
            auto hc = g.add([&] { if (a.load() == 1) c.store(1); }, {ha});
            auto hd = g.add([&] { if (b.load() == 1 && c.load() == 1) composed.store(true); }, {hb, hc});
            hd.wait();
            if (!composed.load()) ++bad;
        }
        check(bad == 0, "[2] 菱形依赖 200 轮：合成节点总能看到两个上游", std::to_string(bad));
    }

    // [3] 取消连坐 + 依赖已取消节点的新节点
    {
        nui::TaskGraph g(1);
        std::atomic<bool> gate{false};
        auto gateH = g.add([&] { spinUntil(gate); });
        std::atomic<int> ran{0};
        auto a = g.add([&] { ++ran; });
        auto b = g.add([&] { ++ran; }, {a});
        sleepMs(20);                       // 让 worker 先落到门上，a/b 都还没开始
        a.cancel();
        const bool bCancelled = b.cancelled();
        auto d = g.add([&] { ++ran; }, {a});
        const bool dCancelled = d.cancelled();
        gate = true;
        gateH.wait();
        g.waitIdle();
        check(bCancelled && b.done(), "[3] 取消节点连坐全部下游");
        check(dCancelled, "[3] 依赖已取消节点的新节点直接取消");
        check(ran.load() == 0, "[3] 被取消的节点一条都没跑", std::to_string(ran.load()));
        check(g.pending() == 0, "[3] 取消后 pending 不残留", std::to_string(g.pending()));
    }

    // [4] 优先级顺序（单线程图，门闩把 worker 钉住后一次性放行）
    {
        nui::TaskGraph g(1);
        std::atomic<bool> gate{false};
        std::mutex om;
        std::vector<int> order;
        auto gateH = g.add([&] { spinUntil(gate); });
        auto push = [&](int v, nui::TaskPriority p) {
            g.add([&, v] { std::lock_guard<std::mutex> lk(om); order.push_back(v); }, p);
        };
        push(1, nui::TaskPriority::Low);
        push(2, nui::TaskPriority::Low);
        push(3, nui::TaskPriority::Critical);
        push(4, nui::TaskPriority::Normal);
        push(5, nui::TaskPriority::High);
        gate = true;
        gateH.wait();
        g.waitIdle();
        std::string got;
        for (int v : order) got += std::to_string(v);
        check(got == "35412", "[4] 高优先级先取（Critical > High > Normal > Low，同档 FIFO）", got);
    }

    // [5] 单线程图上"任务里等另一个任务"必须靠 help pump 过去
    {
        nui::TaskGraph g(1);
        std::atomic<int> inner{0};
        std::atomic<bool> outerOk{false};
        auto outer = g.add([&] {
            auto h = g.add([&] { inner.store(5); });
            h.wait();
            outerOk.store(inner.load() == 5);
        });
        outer.wait();
        check(outerOk.load(), "[5] 单线程图里任务内 wait 另一个任务：help pump 不死锁");
    }

    // [6] 10 万节点提交吞吐（门闩期间提交，零锁竞争，只量 add 本身）
    {
        nui::TaskGraph g(1);
        std::atomic<bool> gate{false};
        auto gateH = g.add([&] { spinUntil(gate); });
        sleepMs(10);
        std::atomic<int> ran{0};
        const int kN = 100000;
        const auto t0 = Clock::now();
        for (int i = 0; i < kN; ++i) g.add([&] { ++ran; });
        const double ms = msSince(t0);
        gate = true;
        gateH.wait();
        g.waitIdle();
        check(ran.load() == kN, "[6] 10 万节点全部执行", std::to_string(ran.load()));
        check(ms < 20.0, "[6] 10 万节点提交 < 20 ms（实测 " + std::to_string(ms) + " ms）");
    }

    // [7] 句柄活过图对象
    {
        nui::TaskHandle h1, h2;
        {
            nui::TaskGraph g(1);
            h1 = g.add([&] { std::this_thread::sleep_for(std::chrono::milliseconds(5)); });
            h2 = g.add([&] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); });
        }
        check(h1.done(), "[7] 图析构后句柄 done() 安全");
        check(h2.done() && h2.cancelled(), "[7] 图析构时未开始的节点被取消", std::to_string((int)h2.cancelled()));
        h1.wait();
        h2.wait();
        check(true, "[7] 图析构后 wait() 立即返回，不悬空");
    }

    // [9] pending / waitIdle
    {
        nui::TaskGraph g(2);
        std::atomic<bool> gate{false};
        auto gateH = g.add([&] { spinUntil(gate); });
        auto x = g.add([&] {}, {gateH});
        auto y = g.add([&] {}, {gateH});
        (void)x; (void)y;
        const std::size_t p = g.pending();
        check(p == 3, "[9] pending 统计未完成节点", std::to_string(p));
        gate = true;
        g.waitIdle();
        check(g.pending() == 0, "[9] waitIdle 之后 pending 归零", std::to_string(g.pending()));
    }

    // [10] 任务抛异常：不炸图、不挂 wait、下游取消
    {
        nui::TaskGraph g(2);
        std::atomic<int> ran{0};
        auto bad = g.add([] { throw std::runtime_error("boom"); });
        auto dep = g.add([&] { ++ran; }, {bad});
        dep.wait();
        g.waitIdle();
        check(bad.done() && bad.failed(), "[10] 抛异常的任务记为完成 + failed");
        check(dep.cancelled() && ran.load() == 0, "[10] 失败节点的下游一律取消",
              std::to_string(ran.load()));
    }

    // [11] addFor
    {
        nui::TaskGraph g(3);
        std::atomic<int> sum{0};
        auto hs = g.addFor(32, [&](int i) { sum += i; });
        nui::TaskGraph::waitAll(hs);
        check(sum.load() == 496, "[11] addFor 32 个并行节点结果正确", std::to_string(sum.load()));
        check(static_cast<int>(hs.size()) == 32, "[11] addFor 句柄数正确",
              std::to_string(hs.size()));
    }

    // [12] 默认线程数夹取
    {
        nui::TaskGraph g;
        const int w = g.workerCount();
        check(w >= 1 && w <= 32, "[12] 默认线程数夹在 [1, 32]", std::to_string(w));
    }

    // 同一优先级的就绪节点跨多个存储块，跳过被取消的头、中、尾节点。
    {
        nui::TaskGraph g(1);
        std::atomic<bool> release{false};
        auto root = g.add([&] { spinUntil(release); });
        std::vector<nui::TaskHandle> handles;
        std::vector<int> order, expected;
        for (int i = 0; i < 1025; ++i) {
            handles.push_back(g.add([&, i] { order.push_back(i); }));
            if (i % 255 == 0 || i == 1024) handles.back().cancel();
            else expected.push_back(i);
        }
        auto finish = g.add([&] { order.push_back(-1); }, {root, handles[256], handles[1023]});
        expected.push_back(-1);
        release = true;
        g.waitIdle();
        check(order == expected && finish.done() && !finish.cancelled(), "[13] 跨块 FIFO、取消与汇合依赖");
        auto last = g.add([&] { order.push_back(-2); });
        last.wait();
        check(order.back() == -2 && g.pending() == 0, "[13] 队列排空后重新入队并唤醒");
    }
    {
        nui::TaskGraph g(1);
        auto failed = g.add([] { throw std::runtime_error("late"); });
        failed.wait();
        std::atomic<int> ran{0};
        auto late = g.add([&] { ++ran; }, {failed});
        late.wait();
        check(failed.failed() && late.cancelled() && ran == 0, "[14] 失败后添加的下游仍须取消");
    }

    std::printf("\nOK pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
