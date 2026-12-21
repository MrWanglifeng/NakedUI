// Windows x64 Release。运行前读 docs/WINDOWS-IMPLEMENTATION.md 中锁定的环境和预算。
#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/window.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/tableview.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <thread>

using namespace nui;
using namespace std::chrono_literals;
namespace {
using Clock = std::chrono::steady_clock;
constexpr int rows = 1000000, columns = 8, warmups = 3, samples = 30;
constexpr unsigned seed = 0x50495045;
constexpr double ratioLimit = 1.2, probeLimit = 50, cancelLimit = 100;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
double ms(Clock::time_point from) {
    return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
}
double percentile(std::vector<double> v, double q) {
    require(!v.empty(), "no latency samples");
    std::sort(v.begin(), v.end());
    if (q == 0.5 && v.size() % 2 == 0) return (v[v.size()/2-1] + v[v.size()/2]) / 2;
    return v[static_cast<size_t>(std::ceil(v.size() * q)) - 1];
}
size_t peakBytes() {
    PROCESS_MEMORY_COUNTERS memory{};
    require(GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory) != 0, "GetProcessMemoryInfo");
    return memory.PeakWorkingSetSize;
}

void generate(VectorTableModel& source) {
    source.setHeaders({"编号", "材质", "口径", "区域", "数量", "状态", "标签", "说明"});
    source.setRowCount(rows);
    std::mt19937 rng(seed);
    source.beginBatchEdit();
    for (int i = 0; i < rows; ++i) {
        const auto r = rng();
        source.setRow(i, {i ? "P-" + std::to_string(i) : "首格-A", i % 2 ? "A" : "B",
                          "DN" + std::to_string((r % 80 + 1) * 5), r & 256 ? "北区" : "南区",
                          std::to_string(r % 1200), r & 512 ? "在用" : "停用",
                          "PIPE-" + std::to_string(r % 30000), i + 1 == rows ? "末格-Z" : "管段"});
    }
    source.endBatchEdit();
}

struct Probes {
    std::atomic<bool> measure = false;
    std::vector<double> latency;
    std::jthread sender;
    Probes() : sender([this](std::stop_token stop) {
        auto next = Clock::now();
        while (!stop.stop_requested()) {
            next += 16ms;
            std::this_thread::sleep_until(next);
            if (measure.load()) {
                const auto sent = Clock::now();
                post([this, sent] { latency.push_back(ms(sent)); });
            }
        }
    }) {}
    ~Probes() {
        sender.request_stop();
        sender.join();
        processEvents();
    }
};

struct Feedback final : Label {
    using Label::Label;
    int paints = 0;
    void paint(Canvas& canvas) override {
        Label::paint(canvas);
        ++paints;
    }
};

struct Scenario {
    const char* name;
    TableView::FindSpec find;
    TableFilter filter;
    int expected;
    bool filtering() const { return find.text.empty(); }
};

struct Fixture {
    VectorTableModel source;
    FilterTableModel proxy;
    Window host{"NakedUI · 百万行查询验收"};
    TableView* table = new TableView(&host);
    Feedback* status = new Feedback("准备数据", &host);
    TableQueryResult result;
    int reports = 0;
    Fixture() {
        generate(source);
        proxy.setSource(&source);
        host.resize(880, 450);
        status->setGeometry({12, 6, 840, 32});
        table->setGeometry({0, 44, 880, 406});
        table->setColumnWidths({100, 70, 85, 75, 65, 70, 114, 100});
        table->setModel(&proxy);
        table->setSelectionMode(TableView::SelectionMode::Range);
        table->queryFinished.connect([this](const TableQueryResult& r) { result = r; ++reports; });
        host.show();
        processEvents();
        display("准备就绪");
    }
    void display(std::string label) {
        require(host.isShown(), "benchmark window closed");
        status->setText(label);
        const auto before = status->paints;
        host.requestRepaint(host.rect());
        require(UpdateWindow(static_cast<HWND>(host.nativeHandle())) && status->paints > before, "result not painted");
    }
    void pump(Clock::time_point started) {
        require(ms(started) < 30000, "UI timeout");
        MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        processEvents();
    }
    bool run(const Scenario& scenario, Probes& probes) {
        std::vector<double> sync, async;
        const bool filtering = scenario.filtering();
        for (int i = -warmups; i < samples; ++i) {
            const std::string description = std::string(scenario.name) + " · " + std::to_string(i + 1);
            processEvents();
            const auto startSync = Clock::now();
            const int hit = filtering ? (proxy.setFilter(scenario.filter), proxy.rowCount()) :
                                        table->findNext(scenario.find, 0);
            display("同步 · " + description + " · " + std::to_string(hit));
            const double tSync = ms(startSync);
            require(hit == scenario.expected, "incorrect synchronous reference");
            const auto cell = table->selection();
            std::vector<std::uint64_t> ids;
            if (filtering) {
                ids.reserve(hit);
                for (int r = 0; r < hit; ++r) ids.push_back(proxy.recordId(r));
            }
            processEvents();
            const auto count = reports;
            probes.measure = i >= 0;
            const auto startAsync = Clock::now();
            const auto task = filtering ? table->applyFilterAsync(scenario.filter) :
                                          table->findNextAsync(scenario.find, 0);
            require(static_cast<bool>(task), "snapshot unavailable");
            while (reports == count) pump(startAsync);
            const int answer = filtering ? result.matches : result.row;
            display("异步 · " + description + " · " + std::to_string(answer));
            const double tAsync = ms(startAsync);
            probes.measure = false;
            processEvents();
            require(reports == count + 1 && result.request == task.request() && result.error.empty() &&
                    !task.cancelled() && answer == hit, "incorrect asynchronous result");
            if (filtering) {
                require(task.scanned() == rows && proxy.rowCount() == hit, "incomplete filter");
                for (int r = 0; r < hit; ++r)
                    require(proxy.recordId(r) == ids[r] && proxy.sourceRow(r) == static_cast<int>(ids[r] - 1),
                            "incorrect filter ID or order");
            } else {
                if (hit >= 0)
                    require(result.record == source.recordId(hit) && table->selection().top == hit &&
                            cell.left == table->selection().left && result.column == cell.left, "incorrect cell");
                const auto expected = hit == 0 ? 1 : (scenario.find.column < 0 ? columns : 1) * rows;
                require(task.scanned() == static_cast<unsigned>(expected), "incorrect early termination");
            }
            if (i >= 0) { sync.push_back(tSync); async.push_back(tAsync); }
            std::printf("raw,%s,%d,%.6f,%.6f,%zu,%llu,%d\n", scenario.name, i + 1, tSync, tAsync,
                        peakBytes(), static_cast<unsigned long long>(task.scanned()), answer);
            std::fflush(stdout);
        }
        const auto a = percentile(sync, .5), b = percentile(async, .5);
        const bool ok = (!filtering && scenario.expected == 0) || b <= ratioLimit * a;
        std::printf("summary,%s,%.6f,%.6f,%.6f,%.6f,%.5f,%zu,%s\n", scenario.name, a,
                    percentile(sync, .95), b, percentile(async, .95), b/a, peakBytes(), ok ? "PASS" : "FAIL");
        return ok;
    }
    bool cancel(Probes& probes) {
        proxy.clearFilters();
        std::vector<double> intervals;
        const int before = reports;
        for (int i = -warmups; i < samples; ++i) {
            const auto start = Clock::now();
            probes.measure = i >= 0;
            const auto task = table->findNextAsync({"无命中-X", -1, true}, 0);
            while (task.scanned() < rows * columns / 2 && !task.workerDone()) {
                processEvents();
                std::this_thread::yield();
                require(ms(start) < 30000, "scan stalled");
            }
            require(!task.workerDone(), "cancellation missed scan");
            const auto cancelAt = Clock::now();
            table->cancelQuery();
            while (!task.workerDone()) {
                std::this_thread::yield();
                require(ms(cancelAt) < 30000, "worker did not stop");
            }
            const auto elapsed = ms(cancelAt);
            probes.measure = false;
            processEvents();
            require(task.cancelled() && reports == before && task.scanned() < rows * columns,
                    "cancelled result committed or scan did not stop");
            if (i >= 0) intervals.push_back(elapsed);
            std::printf("cancel,%d,%.6f,%llu,%zu\n", i + 1, elapsed,
                        static_cast<unsigned long long>(task.scanned()), peakBytes());
        }
        const auto p95 = percentile(intervals, .95);
        std::printf("cancel_summary,%.6f,%.6f,%zu\n", percentile(intervals, .5), p95, peakBytes());
        return p95 <= cancelLimit;
    }
    void closeRepeatedly() {
        int writes = 0;
        std::vector<TableQuery> tickets;
        for (int i = 0; i < 100; ++i) {
            Window window;
            auto* view = new TableView(&window);
            view->setModel(&source);
            view->queryFinished.connect([&](const auto&) { ++writes; });
            for (const auto* text : {"末", "末格", "末格-Z"}) tickets.push_back(view->findNextAsync({text}, i));
            window.close();
        }
        const auto start = Clock::now();
        while (TableQuery::activeTasks() != 0) pump(start);
        processEvents();
        require(writes == 0, "stale write");
        for (const auto& t : tickets) require(t && t.cancelled() && t.workerDone(), "unfinished task");
        std::printf("close,100,requests,%zu,active,%d,writes,%d\n", tickets.size(), TableQuery::activeTasks(), writes);
    }
};
} // namespace

int main() try {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    std::printf("PipeRows-v1,seed,%u,rows,%d,columns,%d,warmups,%d,samples,%d,budgets,%.2f,%.1f,%.1f\n",
                seed, rows, columns, warmups, samples, ratioLimit, probeLimit, cancelLimit);
    std::printf("raw,scenario,trial,sync_ms,async_ms,peak_process_bytes,scanned,result\n");
    std::printf("summary,scenario,sync_median,sync_p95,async_median,async_p95,ratio,peak_process_bytes,status\n");
    Fixture fixture;
    Probes probes;
    bool pass = true;
    for (const auto& s : std::vector<Scenario>{{"first", {"首格-A",-1,true}, {}, 0},
                                              {"last", {"末格-Z",-1,true}, {}, rows-1},
                                              {"miss", {"无命中-X",-1,true}, {}, -1},
                                              {"column", {"末格-Z",7,true}, {}, rows-1}})
        pass &= fixture.run(s, probes);
    for (int percent : {0, 50, 100}) {
        TableFilter filter;
        filter.setColumn(1, percent == 100 ? std::vector<std::string>{"A","B"} : std::vector<std::string>{"A"});
        filter.setColumn(3, percent == 0 ? std::vector<std::string>{"未分配"} : std::vector<std::string>{"南区","北区"});
        const auto name = "filter" + std::to_string(percent);
        pass &= fixture.run({name.c_str(), {}, filter, rows / 100 * percent}, probes);
    }
    pass &= fixture.cancel(probes);
    fixture.closeRepeatedly();
    for (const auto value : probes.latency) std::printf("probe,%.6f\n", value);
    const double p95 = percentile(probes.latency, .95);
    std::printf("probes,count,%zu,median_ms,%.6f,p95_ms,%.6f,peak_process_bytes,%zu\n",
                probes.latency.size(), percentile(probes.latency, .5), p95, peakBytes());
    pass &= p95 <= probeLimit;
    std::printf("benchmark,%s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "benchmark error: %s\n", e.what());
    return 2;
}
