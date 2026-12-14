// TaskQueue 验收：跨线程投递的另一半方向（UI → worker）
#include "nakedui/core/guard.h"
#include "nakedui/core/signal.h"
#include "nakedui/concurrency/task_queue.h"

#include <atomic>
#include <chrono>
#include <cstdio>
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

bool waitFlag(const std::atomic<int>& f, int want, int ms = 2000) {
    for (int i = 0; i < ms; ++i) {
        if (f.load() >= want) return true;
        sleepMs(1);
    }
    return f.load() >= want;
}

} // namespace

int main() {
    std::printf("[1] 自带线程：post 在别的线程执行\n");
    {
        std::atomic<int> counter{0};
        std::atomic<bool> onOtherThread{false};
        const std::thread::id me = std::this_thread::get_id();
        nui::TaskQueue q("unit");
        for (int i = 0; i < 5; ++i) {
            q.post([&counter, &onOtherThread, me] {
                ++counter;
                if (std::this_thread::get_id() != me) onOtherThread = true;
            });
        }
        check(waitFlag(counter, 5), "5 条任务都跑了", std::to_string(counter.load()));
        check(onOtherThread.load(), "任务不在调用线程上执行");
        check(q.pending() == 0, "队列已排空", std::to_string(q.pending()));
        check(q.id() != 0 && q.name() == "unit", "id/name 可读");
    }

    std::printf("\n[2] postSync 阻塞到执行完，且不自锁\n");
    {
        nui::TaskQueue q;
        std::atomic<int> seq{0};
        q.postSync([&seq] {
            seq = 1;
            sleepMs(20);
            seq = 2;
        });
        check(seq.load() == 2, "返回时任务已完成", std::to_string(seq.load()));

        // 在工作线程里对自己 postSync：必须直调，不能自锁
        std::atomic<bool> innerRan{false};
        std::atomic<bool> returned{false};
        q.post([&q, &innerRan, &returned] {
            q.postSync([&innerRan] { innerRan = true; });
            returned = true;
        });
        for (int i = 0; i < 2000 && !returned.load(); ++i) sleepMs(1);
        check(returned.load(), "队列线程内 postSync 不挂死");
        check(innerRan.load(), "队列线程内 postSync 真的执行了");
    }

    std::printf("\n[3] postUnique 合并：只跑最后一份\n");
    {
        std::atomic<int> runs{0};
        std::atomic<int> lastValue{0};
        nui::TaskQueue q(false);   // 手动 attach，先攒够再跑
        q.attachCurrentThread();
        for (int i = 1; i <= 5; ++i) {
            q.postUnique(7, [&runs, &lastValue, i] {
                ++runs;
                lastValue = i;
            });
        }
        check(q.pending() == 1, "同 key 只排一份", std::to_string(q.pending()));
        const std::size_t n = q.drain();
        check(n == 1 && runs.load() == 1, "只执行一次", std::to_string(runs.load()));
        check(lastValue.load() == 5, "留下的是最后一份", std::to_string(lastValue.load()));

        // 合并之后再投同一 key：不能被旧位置带坏
        q.post([]{});
        q.postUnique(7, [&runs] { ++runs; });
        q.drain();
        check(runs.load() == 2, "出队后同 key 可再次入队", std::to_string(runs.load()));
        q.detachCurrentThread();
    }

    std::printf("\n[4] attach 已有线程 + drain/wait\n");
    {
        std::atomic<int> ran{0};
        nui::TaskQueue q(false, "borrowed");
        std::atomic<bool> stop{false};
        std::thread worker([&q, &ran, &stop] {
            q.attachCurrentThread();
            check(q.isQueueThread(), "attach 后识别为队列线程");
            while (!stop.load()) {
                q.drain();
                q.wait(2);
            }
            q.drain();
        });
        check(!q.isQueueThread(), "主线程不是队列线程");
        for (int i = 0; i < 3; ++i) q.post([&ran] { ++ran; });
        check(waitFlag(ran, 3), "借来的线程也能执行任务", std::to_string(ran.load()));
        stop = true;
        worker.join();
    }

    std::printf("\n[5] Signal 定向排队（UI → worker）\n");
    {
        std::atomic<int> got{0};
        std::atomic<int> payload{0};
        std::atomic<bool> otherThread{false};
        const std::thread::id me = std::this_thread::get_id();
        nui::TaskQueue q;
        nui::Signal<int> sig;
        sig.connect(q, [&got, &payload, &otherThread, me](int v) {
            ++got;
            payload = v;
            if (std::this_thread::get_id() != me) otherThread = true;
        });
        sig.emit(42);
        check(got.load() == 0, "emit 只是入队，不直调", std::to_string(got.load()));
        check(waitFlag(got, 1), "worker 上跑掉");
        check(payload.load() == 42, "实参传递正确", std::to_string(payload.load()));
        check(otherThread.load(), "槽在 worker 线程");

        // Unique 定向：同一连接连续 emit 只保留最后一份
        std::atomic<int> runs{0};
        std::atomic<int> last{0};
        nui::TaskQueue q2(false);
        q2.attachCurrentThread();
        nui::Signal<int> sig2;
        sig2.connect(q2, [&runs, &last](int v) {
            ++runs;
            last = v;
        }, nui::ConnectionType::Unique);
        for (int i = 1; i <= 4; ++i) sig2.emit(i);
        check(q2.pending() == 1, "Unique 定向只排一份", std::to_string(q2.pending()));
        q2.drain();
        check(runs.load() == 1 && last.load() == 4, "Unique 定向留下最后一份",
              std::to_string(runs.load()) + "/" + std::to_string(last.load()));
        q2.detachCurrentThread();

        // 守卫：对象先死，排队中的槽作废
        std::atomic<int> deadRuns{0};
        nui::TaskQueue q3(false);
        q3.attachCurrentThread();
        nui::Signal<> sig3;
        {
            nui::Guard g = nui::Guard::make();
            sig3.connect(g, [&deadRuns] { ++deadRuns; }, nui::ConnectionType::Queued);
            sig3.emit();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        q3.drain();
        check(deadRuns.load() == 0, "守卫失效后排队任务被丢弃");
        q3.detachCurrentThread();
    }

    std::printf("\n[6] stop / 析构：排队的跑完，之后的丢弃\n");
    {
        std::atomic<int> ran{0};
        {
            nui::TaskQueue q(false);
            q.attachCurrentThread();
            for (int i = 0; i < 3; ++i) q.post([&ran] { ++ran; });
            q.stop();
            check(!q.stopped(), "stop 但队列非空时还没算停干净");
            q.drain();
            check(q.stopped(), "跑完即 stopped");
            q.post([&ran] { ++ran; });   // 已停：丢弃
            std::atomic<int> direct{0};
            q.postSync([&direct] { ++direct; });
            check(direct.load() == 1, "已停队列上的 postSync 直调兜底", std::to_string(direct.load()));
            q.detachCurrentThread();
        }
        check(ran.load() == 3, "只有 stop 之前的 3 条跑了", std::to_string(ran.load()));
    }
    {
        // 自带线程：析构必须 join，不能挂
        nui::TaskQueue q;
        q.stop();
        q.join();
        check(q.stopped(), "自带线程 stop+join 后可判定");
    }

    std::printf("\n[7] 压测：1 万次投递串行执行\n");
    {
        std::atomic<int> counter{0};
        std::atomic<int> maxInFlight{0};
        std::atomic<int> inFlight{0};
        nui::TaskQueue q;
        std::vector<std::thread> producers;
        for (int t = 0; t < 4; ++t) {
            producers.emplace_back([&q, &counter, &maxInFlight, &inFlight] {
                for (int i = 0; i < 2500; ++i) {
                    q.post([&counter, &maxInFlight, &inFlight] {
                        const int now = ++inFlight;
                        int seen = maxInFlight.load();
                        while (now > seen && !maxInFlight.compare_exchange_weak(seen, now)) {}
                        ++counter;
                        --inFlight;
                    });
                }
            });
        }
        for (auto& p : producers) p.join();
        check(waitFlag(counter, 10000, 5000), "1 万条全部执行", std::to_string(counter.load()));
        check(maxInFlight.load() == 1, "同一时刻只有一个任务在跑（串行）",
              std::to_string(maxInFlight.load()));
    }

    std::printf("\nOK pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
