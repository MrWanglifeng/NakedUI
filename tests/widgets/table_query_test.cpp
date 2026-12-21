#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/window.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/filterpanel.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <future>
#include <stdexcept>
#include <thread>

using namespace nui;
using namespace std::chrono_literals;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

template<class Ready> bool waitFor(Ready ready, bool pump = true) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!ready() && std::chrono::steady_clock::now() < deadline) {
        if (pump) processEvents();
        std::this_thread::sleep_for(1ms);
    }
    return ready();
}

void data(VectorTableModel& source) {
    source.setHeaders({"编号", "材质", "口径", "区域"});
    source.setColumnIds({"tag","steel","dn","area"});
    source.setRowCount(4099);
    source.beginBatchEdit();
    for (int i = 0; i < source.rowCount(); ++i)
        source.setRow(i, {"管-" + std::to_string(i), i % 2 ? "A" : "B", i % 3 ? "dn80" : "DN150",
                          i == 4098 ? "末尾" : "北区"});
    source.endBatchEdit();
}

void compare() {
    VectorTableModel source;
    data(source);
    FilterTableModel syncModel, asyncModel;
    syncModel.setSource(&source);
    asyncModel.setSource(&source);
    TableView sync, async;
    sync.setModel(&syncModel);
    async.setModel(&asyncModel);
    for (auto* view : {&sync, &async}) {
        view->resize(480, 230);
        view->setSelectionMode(TableView::SelectionMode::Range);
        CHECK(view->moveColumn(2, 0));
        view->setColumnHidden(1, true);
    }
    int applied = 0;
    TableQueryResult result;
    async.queryFinished.connect([&](const TableQueryResult& r) {
        CHECK(isUiThread() && !async.queryPending());
        ++applied;
        result = r;
    });
    const auto compareFind = [&](TableView::FindSpec spec, int start) {
        const int expected = sync.findNext(spec, start);
        const int was = applied;
        auto q = async.findNextAsync(spec, start);
        CHECK(q && waitFor([&] { return !async.queryPending() && q.workerDone(); }));
        CHECK(!q.cancelled() && applied == was + 1 && result.request == q.request());
        CHECK(result.error.empty() && result.kind == TableQueryKind::Find && result.row == expected);
        if (expected >= 0) {
            CHECK(result.record == asyncModel.recordId(expected));
            CHECK(result.column == sync.logicalColumnIndex(sync.selection().left));
            CHECK(async.selection().top == expected && async.selection().left == sync.selection().left);
        } else CHECK(result.matches == 0 && result.column == -1);
        return q;
    };
    CHECK(compareFind({"dn150"}, 0).scanned() == 1);
    CHECK(compareFind({"末尾"}, 0).scanned() == 4099 * 3);
    CHECK(compareFind({"不存在", 3}, 0).scanned() == 4099);
    compareFind({"Dn80", 2, true}, 2000);
    compareFind({"DN80", -1, false, true, true}, 0);
    compareFind({"管-4098", 0, false, false, true, true}, 200);
    compareFind({"DN", -1, false, true}, 0);
    CHECK(!async.findNextAsync({"A", 1}, 0));
    CHECK(source.sortByColumn(0, SortOrder::Descending));
    TableFilter half, combined, none, all;
    half.setColumn(1, {"A"});
    combined = half;
    combined.setColumn(2, {"dn80"});
    none.setColumnNone(2);
    all.setColumn(1, {"B","A"});
    for (const auto& filter : {half, combined, none, all, TableFilter{}}) {
        syncModel.setFilter(filter);
        auto q = async.applyFilterAsync(filter);
        CHECK(q && waitFor([&] { return !async.queryPending() && q.workerDone(); }));
        CHECK(!q.cancelled() && result.kind == TableQueryKind::Filter && result.request == q.request());
        CHECK(result.error.empty() && result.matches == syncModel.rowCount());
        CHECK(syncModel.rowCount() == asyncModel.rowCount());
        for (int i = 0; i < syncModel.rowCount(); ++i) {
            CHECK(asyncModel.sourceRow(i) == syncModel.sourceRow(i));
            CHECK(asyncModel.recordId(i) == syncModel.recordId(i));
        }
        compareFind({"管-", 0}, 30);
    }
    const int was = applied;
    auto changed = async.applyFilterAsync(half);
    CHECK(waitFor([&] { return changed.workerDone(); }, false));
    source.beginBatchEdit();
    source.setCell(0, 1, "C");
    processEvents();
    CHECK(changed.cancelled() && !async.queryPending() && applied == was);
    source.endBatchEdit();
    auto queued = async.findNextAsync({"末尾"}, 0);
    CHECK(waitFor([&] { return queued.workerDone(); }, false));
    async.setColumnHidden(3, true);
    processEvents();
    CHECK(queued.cancelled() && applied == was);
    auto stale = async.findNextAsync({"dn"}, 0);
    asyncModel.setSource(nullptr);
    asyncModel.setSource(&source);
    CHECK(waitFor([&] { return stale.workerDone(); }) && stale.cancelled() && applied == was);
    auto switched = async.applyFilterAsync(half);
    async.setModel(&source);
    CHECK(waitFor([&] { return switched.workerDone(); }) && switched.cancelled() && applied == was);
    auto editing = async.findNextAsync({"dn"}, 0);
    source.setCell(100, 2, "编辑");
    CHECK(waitFor([&] { return editing.workerDone(); }) && editing.cancelled() && applied == was);
    auto noChange = async.findNextAsync({"dn"}, 0);
    async.cancelQuery();
    CHECK(waitFor([&] { return noChange.workerDone(); }) && noChange.cancelled() && applied == was);
}

struct Gate {
    std::promise<void> arrived;
    std::promise<void> release;
    std::atomic<int> wrongThread = 0;
};
struct ControlledSnapshot final : TableReadSnapshot {
    ControlledSnapshot(Guard stamp, std::shared_ptr<Gate> gate, bool fail)
        : TableReadSnapshot(stamp), gate(std::move(gate)), fail(fail) {}
    int rowCount() const override { return 1; }
    int columnCount() const override { return 1; }
    std::uint64_t recordId(int) const override { return 19; }
    std::string_view cellText(int, int) const override {
        if (fail) throw std::runtime_error("fixture read error");
        if (gate) {
            if (isUiThread()) ++gate->wrongThread;
            gate->arrived.set_value();
            gate->release.get_future().wait_for(5s);
        }
        return "payload";
    }
    std::shared_ptr<Gate> gate;
    bool fail;
};
struct ControlledModel : TableModel {
    std::shared_ptr<Gate> gate;
    bool fail = false, unsupported = false;
    int rowCount() const override { return 1; }
    int columnCount() const override { return 1; }
    std::string_view cellText(int, int) const override { CHECK(isUiThread()); return "payload"; }
    std::shared_ptr<const TableReadSnapshot> readSnapshot() const override {
        CHECK(isUiThread());
        if (unsupported) return {};
        return std::make_shared<ControlledSnapshot>(snapshotVersion(), gate, fail);
    }
};
void ordering() {
    ControlledModel model;
    TableView view;
    view.setModel(&model);
    int applied = 0;
    TableQueryResult last;
    view.queryFinished.connect([&](const auto& r) { ++applied; last = r; });
    model.gate = std::make_shared<Gate>();
    auto gate = model.gate;
    auto slow = view.findNextAsync({"not found"}, 0);
    CHECK(gate->arrived.get_future().wait_for(5s) == std::future_status::ready);
    model.gate.reset();
    auto newer = view.findNextAsync({"payload"}, 0);
    CHECK(waitFor([&] { return !view.queryPending(); }));
    CHECK(slow.cancelled() && !slow.workerDone() && last.row == 0 && applied == 1);
    gate->release.set_value();
    CHECK(waitFor([&] { return slow.workerDone(); }));
    processEvents();
    CHECK(gate->wrongThread == 0 && applied == 1 && last.request == newer.request());
    auto old = view.findNextAsync({"payload"}, 0);
    CHECK(waitFor([&] { return old.workerDone(); }, false));
    auto fresh = view.findNextAsync({"miss"}, 0);
    CHECK(waitFor([&] { return !view.queryPending(); }));
    CHECK(old.cancelled() && last.request == fresh.request() && applied == 2 && last.row == -1);
    model.fail = true;
    auto error = view.findNextAsync({"payload"}, 0);
    CHECK(waitFor([&] { return !view.queryPending(); }));
    CHECK(last.error == "fixture read error" && last.request == error.request() && applied == 3);
    model.unsupported = true;
    CHECK(!view.findNextAsync({"payload"}, 0) && view.findNext({"payload"}, 0) == 0);
}

void windows() {
    VectorTableModel source;
    data(source);
    FilterTableModel proxy;
    proxy.setSource(&source);
    Window host;
    host.resize(640, 400);
    host.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* table = new TableView(&host);
    table->setGeometry(host.rect());
    table->setAsyncQueriesEnabled(true);
    table->setFindReplaceEnabled(true);
    table->setFilterEnabled(true);
    table->setModel(&proxy);
    host.show();
    table->openFindReplace();
    auto* find = table->findReplaceWindow();
    auto* input = find ? dynamic_cast<LineEdit*>(find->focusWidget()) : nullptr;
    if (!input) { CHECK(false); return; }
    int applied = 0;
    table->queryFinished.connect([&](const auto&) { ++applied; });
    input->setText("末尾");
    find->frameKeyPress(Key_Return, 0);
    CHECK(table->queryPending());
    input->setText("管-50");
    CHECK(!table->queryPending());
    find->frameKeyPress(Key_Return, 0);
    CHECK(waitFor([&] { return !table->queryPending(); }));
    CHECK(applied == 1 && table->selectedRow() == 50);
    table->closeFindReplace();
    table->openFilterPanel(1);
    auto* panel = dynamic_cast<FilterPanel*>(host.topOverlay());
    if (!panel) { CHECK(false); return; }
    panel->onApply(1, {"A"});
    CHECK(table->queryPending() && waitFor([&] { return !table->queryPending(); }));
    CHECK(proxy.rowCount() == 2049 && table->columnFiltered(1));
    panel->onApplyNone(1);
    CHECK(waitFor([&] { return !table->queryPending(); }) && proxy.rowCount() == 0);
    panel->onCancel(1, {});
    CHECK(waitFor([&] { return !table->queryPending(); }) && proxy.rowCount() == 4099);
    table->closeFilterPanel();
    auto closing = table->findNextAsync({"北区"}, 0);
    host.close();
    CHECK(waitFor([&] { return closing.workerDone(); }) && closing.cancelled() && applied == 4);
}
void churn() {
    VectorTableModel source;
    data(source);
    int stale = 0;
    std::vector<TableQuery> tickets;
    for (int i = 0; i < 100; ++i) {
        Window host;
        auto* view = new TableView(&host);
        view->setModel(&source);
        view->queryFinished.connect([&](const auto&) { ++stale; });
        for (const auto* term : {"管", "管道", "末尾"})
            tickets.push_back(view->findNextAsync({term}, i));
        if (i % 2) view->cancelQuery();
    }
    CHECK(waitFor([] { return TableQuery::activeTasks() == 0; }));
    processEvents();
    for (const auto& t : tickets) CHECK(t.cancelled() && t.workerDone());
    CHECK(stale == 0);
}
} // namespace

int main() {
    if (!Application::instance().init()) return 2;
    compare();
    ordering();
    windows();
    churn();
    std::printf("query failures=%d tasks=%d\n", failures, TableQuery::activeTasks());
    return failures ? 1 : 0;
}
