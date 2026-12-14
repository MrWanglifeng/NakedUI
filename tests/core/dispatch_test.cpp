// NakedUI - 基础设施层验收：跨线程投递 / 连接类型 / 生命周期守卫 / 配置 / 文件工具
//
// 这一套不建窗口、不跑消息泵：dispatchDrain() 手动泵，等价于"UI 线程空转了一圈"。
// 覆盖的是"回到 UI 线程"和"对象死了回调不作废"这两件最容易出野指针的事。
#include "nakedui/core/dispatch.h"
#include "nakedui/data/file.h"
#include "nakedui/data/file_watcher.h"
#include "nakedui/core/guard.h"
#include "nakedui/data/settings.h"
#include "nakedui/core/signal.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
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

// 手动把队列泵干净（没有窗口，so 没有平台消息循环）
void drainAll(int rounds = 8) {
    for (int i = 0; i < rounds; ++i) detail::dispatchDrain();
}

void testThreadIdentity() {
    std::printf("\n[1] 线程判定\n");
    markUiThread();
    check(isUiThread(), "主线程认自己是 UI 线程");

    bool workerSaysNo = false;
    std::thread t([&] { workerSaysNo = !isUiThread(); });
    t.join();
    check(workerSaysNo, "工作线程认自己不是 UI 线程");
}

void testPost() {
    std::printf("\n[2] post：异步回到 UI 线程\n");
    markUiThread();

    std::atomic<bool> ran{false};
    std::thread::id ranOn{};
    std::thread t([&] {
        post([&] {
            ranOn = std::this_thread::get_id();
            ran = true;
        });
    });
    t.join();

    check(!ran.load(), "post 之后不会在工作线程里就地执行");
    drainAll();
    check(ran.load(), "泵一轮后任务执行了");
    check(ranOn == std::this_thread::get_id(), "任务在 UI 线程执行");
}

void testPostOrderAndUnique() {
    std::printf("\n[3] 顺序与合并\n");
    markUiThread();

    std::vector<int> order;
    for (int i = 0; i < 5; ++i) post([&order, i] { order.push_back(i); });
    drainAll();
    const std::vector<int> want = {0, 1, 2, 3, 4};
    check(order == want, "普通任务保持先进先出");

    order.clear();
    for (int i = 0; i < 5; ++i) postUnique(42, [&order, i] { order.push_back(i); });
    drainAll();
    check(order.size() == 1 && order[0] == 4, "同 key 只跑一次，跑的是最后一次投递",
          std::to_string(order.size()));

    // 合并只作用于"还没跑"的那一份：跑完之后再投同一 key 是新的任务
    order.clear();
    postUnique(7, [&order] { order.push_back(1); });
    drainAll();
    postUnique(7, [&order] { order.push_back(2); });
    drainAll();
    check(order.size() == 2, "上一份跑完后 key 可以再用", std::to_string(order.size()));
}

void testInvokeSync() {
    std::printf("\n[4] invokeSync：工作线程等 UI 线程执行\n");
    markUiThread();

    int value = 0;
    std::thread::id ranOn{};
    std::thread t([&] {
        invokeSync([&] {
            ranOn = std::this_thread::get_id();
            value = 99;
        });
    });

    // 工作线程此刻阻塞在条件变量上；主线程泵一次它就该醒
    for (int i = 0; i < 200 && value == 0; ++i) {
        drainAll(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    t.join();
    check(value == 99, "工作线程拿到了执行结果");
    check(ranOn == std::this_thread::get_id(), "执行发生在 UI 线程");

    // UI 线程自己调：必须直调，不能等自己（否则死锁）
    int direct = 0;
    invokeSync([&] { direct = 7; });
    check(direct == 7, "UI 线程上 invokeSync 退化成直调");
}

void testSignalConnectionTypes() {
    std::printf("\n[5] Signal 连接类型\n");
    markUiThread();

    // Queued：emit 时不执行，泵一轮后才执行
    Signal<int> sig;
    int got = -1;
    sig.connect([&got](int v) { got = v; }, ConnectionType::Queued);
    sig.emit(5);
    check(got == -1, "Queued 连接 emit 时不就地执行");
    drainAll();
    check(got == 5, "Queued 连接在泵里执行");

    // Direct：就地执行
    Signal<> direct;
    bool directRan = false;
    direct.connect([&directRan] { directRan = true; });
    direct.emit();
    check(directRan, "Direct 连接仍是就地执行（旧行为不变）");

    // Blocking：UI 线程上调用退化为直调
    Signal<> blocking;
    bool blockingRan = false;
    blocking.connect([&blockingRan] { blockingRan = true; }, ConnectionType::Blocking);
    blocking.emit();
    check(blockingRan, "Blocking 在 UI 线程上退化为直调");

    // Unique：连发多次，只补一次
    Signal<> unique;
    int hits = 0;
    unique.connect([&hits] { ++hits; }, ConnectionType::Unique);
    unique.emit();
    unique.emit();
    unique.emit();
    drainAll();
    check(hits == 1, "Unique 连接连发三次只执行一次", std::to_string(hits));
}

void testGuard() {
    std::printf("\n[6] 生命周期守卫\n");
    markUiThread();

    // Guard 失效后，Direct 连接不再触发
    Signal<int> sig;
    int hits = 0;
    Guard g = Guard::make();
    sig.connect(g, [&hits](int) { ++hits; });
    sig.emit(1);
    check(hits == 1, "守卫活着时连接生效");
    g.reset();
    sig.emit(2);
    check(hits == 1, "守卫失效后不再触发");
    check(sig.empty(), "失效连接在 emit 后被剔除");

    // 排队期间对象死亡：任务作废
    int queuedHits = 0;
    Guard g2 = Guard::make();
    Signal<> s2;
    s2.connect(g2, [&queuedHits] { ++queuedHits; }, ConnectionType::Queued);
    s2.emit();
    g2.reset();
    drainAll();
    check(queuedHits == 0, "排队期间对象死了，任务自动作废");

    // Trackable + post
    struct Host : Trackable {
        int touched = 0;
    };
    auto host = std::make_unique<Host>();
    Guard hg = host->guard();
    post([&host, hg] {
        if (!hg.alive()) return;
        ++host->touched;
    });
    drainAll();
    check(host->touched == 1, "Trackable 活着时任务正常跑");
    host.reset();
    check(!hg.alive(), "Trackable 析构后守卫立刻失效");
}

void testScopedConnection() {
    std::printf("\n[7] Connection（RAII 断连）\n");
    Signal<> sig;
    int hits = 0;
    {
        Connection c = sig.scopedConnect([&hits] { ++hits; });
        sig.emit();
        check(hits == 1, "作用域内连接有效");
        check(c.connected(), "Connection 报告已连接");
    }
    sig.emit();
    check(hits == 1, "作用域结束后自动断开");

    // Signal 先死：Connection 析构不能碰它
    {
        auto owned = std::make_unique<Signal<>>();
        Connection c = owned->scopedConnect([] {});
        owned.reset();
        // c 在这里析构——不能崩
    }
    check(true, "Signal 先于 Connection 析构不崩");
}

void testSettings() {
    std::printf("\n[8] Settings 往返\n");
    const std::string path = file::join(file::knownFolder("Temp"), "nakedui_settings_test.json");
    file::removeFile(path);

    {
        Settings& s = Settings::instance();
        check(s.load(path), "load 一个不存在的文件视为空配置");
        check(!s.dirty(), "刚 load 完不脏");
        s.set("app/name", "OnePDF");
        s.setInt("view/zoom", 175);
        s.setBool("view/fitWidth", true);
        s.setRect("main/geometry", Rect(10, 20, 1280, 900));
        s.setStringList("recent", {"a.pdf", "b.pdf"});
        check(s.dirty(), "set 之后变脏");
        check(s.sync(), "sync 写盘成功");
        check(!s.dirty(), "写盘后不脏");
    }
    {
        Settings& s = Settings::instance();
        s.load(path);
        check(s.get("app/name") == "OnePDF", "字符串往返");
        check(s.getInt("view/zoom") == 175, "整数往返");
        check(s.getBool("view/fitWidth"), "布尔往返");
        const Rect r = s.getRect("main/geometry");
        check(r.x == 10 && r.y == 20 && r.w == 1280 && r.h == 900, "矩形往返");
        const auto recent = s.getStringList("recent");
        check(recent.size() == 2 && recent[1] == "b.pdf", "字符串列表往返");
        check(s.get("missing/key", "fallback") == "fallback", "缺 key 返回默认值");
        check(s.getInt("app/name", -1) == -1, "类型不符返回默认值");
        s.remove("app/name");
        check(!s.contains("app/name"), "remove 之后取不到");
    }
    file::removeFile(path);
}

void testFileTools() {
    std::printf("\n[9] 文件工具\n");
    const std::string dir = file::join(file::knownFolder("Temp"), "nakedui_file_test");
    file::makeDirs(dir);
    const std::string p = file::join(dir, "a.txt");

    check(file::writeAllAtomic(p, std::string("hello")), "原子写成功");
    check(file::readAll(p) == "hello", "读回来一致");
    check(file::fileSize(p) == 5, "字节数正确", std::to_string(file::fileSize(p)));
    // 这条守的是"时间戳换算"：file_clock 的纪元随标准库不同（1601 / 1970），
    // 硬编码偏移会算出 0 或负数，所以必须与 system_clock 运行时对齐。
    check(file::modifiedTimeMs(p) > 1600000000000ull, "修改时间是合理的 Unix 毫秒",
          std::to_string(file::modifiedTimeMs(p)));
    check(file::extension(p) == ".txt", "后缀识别");
    check(file::fileTitle(p) == "a", "去后缀");
    check(file::fileName(p) == "a.txt", "文件名");
    check(file::parentDir(p) == dir, "父目录");
    check(file::listDir(dir).size() == 1, "列目录");
    check(file::listDir(dir, ".pdf").empty(), "按后缀过滤");

    // FileWatcher：改内容后 poll 必须报一次
    FileWatcher w;
    int changes = 0;
    w.changed.connect([&changes](const std::string&) { ++changes; });
    w.setPath(p);
    check(!w.poll(), "刚设上不误报");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    file::writeAll(p, std::string("hello world"));
    check(w.poll(), "内容变了报一次");
    check(changes == 1, "changed 信号发了一次", std::to_string(changes));
    check(!w.poll(), "没变不重复报");

    file::removeFile(p);
    file::removeFile(dir);
}

} // namespace

int main() {
    testThreadIdentity();
    testPost();
    testPostOrderAndUnique();
    testInvokeSync();
    testSignalConnectionTypes();
    testGuard();
    testScopedConnection();
    testSettings();
    testFileTools();

    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
