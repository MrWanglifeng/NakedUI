#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"

#include <atomic>
#include <cstdio>
#include <thread>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)
struct Custom : VectorTableModel {
    std::string_view cellText(int, int) const override { return "custom"; }
};
void checkSnapshots() {
    Custom custom;
    CHECK(!custom.readSnapshot());
    std::shared_ptr<const TableReadSnapshot> saved;
    {
        VectorTableModel model;
        model.setHeaders({"id","type"});
        model.setRowCount(1025);
        for (int i = 0; i < model.rowCount(); ++i)
            model.setRow(i, {std::to_string(i), i % 2 == 0 ? "管道" : "设备"});
        const auto original = model.readSnapshot();
        CHECK(original && original->current());
        if (!original) return;
        CHECK(original->cellText(512, 0) == "512" && original->cellText(1024, 1) == "管道");
        CHECK(original->cellText(-1,0).empty() && original->cellText(1025,2).empty());
        CHECK(model.cellText(100, 0).data() == original->cellText(100, 0).data());
        model.setCell(100, 0, "100");
        CHECK(original->current());
        model.beginBatchEdit();
        model.setCell(100, 0, "9000");
        CHECK(!original->current() && !model.readSnapshot());
        model.endBatchEdit();
        CHECK(original->cellText(100,0) == "100" && model.cellText(100,0) == "9000");
        CHECK(model.cellText(900, 0).data() == original->cellText(900, 0).data());
        const auto beforeSort = model.readSnapshot();
        CHECK(model.sortByColumn(0, SortOrder::Descending));
        CHECK(!beforeSort->current() && beforeSort->recordId(0) == 1);
        const auto sorted = model.readSnapshot();
        CHECK(sorted->current() && sorted->recordId(0) == 101 && sorted->cellText(0, 0) == "9000");
        FilterTableModel first, second;
        first.setSource(&model);
        first.setColumnFilter(1, {"管道"});
        second.setSource(&first);
        saved = second.readSnapshot();
        CHECK(saved && saved->current() && saved->rowCount() == 513);
        for (int i = 0; saved && i < second.rowCount(); ++i) {
            CHECK(saved->recordId(i) == second.recordId(i));
            CHECK(saved->cellText(i, 1) == second.cellText(i, 1));
        }
        first.setColumnFilter(1, {"设备"});
        CHECK(!saved->current() && sorted->current());
        const auto filtered = second.readSnapshot();
        model.beginBatchEdit();
        model.setCell(0, 1, "设备");
        CHECK(!filtered->current() && !sorted->current());
        model.endBatchEdit();
        const auto resized = model.readSnapshot();
        model.setRowCount(511);
        model.setRowCount(512);
        model.setRowCount(1024);
        model.setRowCount(1026);
        CHECK(!resized->current() && resized->rowCount() == 1025 && resized->cellText(0,0) == "9000");
        CHECK(model.cellText(510,0) == "510" && model.cellText(511,0).empty());
        model.setColumnCount(4);
        CHECK(model.cellText(510,0) == "510" && model.cellText(1025,3).empty());
        model.setColumnCount(1);
        CHECK(original->cellText(1023,1) == "设备");
        model.clear();
        CHECK(resized->cellText(0,1) == "设备" && model.rowCount() == 0);
        model.setRowCount(1);
        model.setColumnCount(1);
        model.setCell(0,0,"close");
        const auto closing = model.readSnapshot();
        CHECK(closing->current() && closing->cellText(0,0) == "close");
    }
    CHECK(saved && saved->cellText(0,0) == "9000" && saved->recordId(0) == 101);

    VectorTableModel live;
    live.setColumnCount(1);
    live.setRowCount(2049);
    for (int i = 0; i < live.rowCount(); ++i) live.setCell(i, 0, std::string(40, 'a'));
    const auto read = live.readSnapshot();
    std::atomic<bool> entered = false;
    int mismatches = 0;
    std::thread reader([&] {
        const std::string before(40, 'a');
        entered.store(true);
        for (int pass = 0; pass < 20; ++pass)
            for (int i = 0; i < read->rowCount(); ++i)
                mismatches += read->cellText(i,0) != before;
    });
    while (!entered.load()) std::this_thread::yield();
    for (int i = 0; i < live.rowCount(); ++i) live.setCell(i, 0, std::string(40, 'b'));
    live.clear();
    reader.join();
    CHECK(!read->current() && mismatches == 0);
}
} // namespace
int main() {
    checkSnapshots();
    std::printf("snapshot failures=%d\n", failures);
    return failures ? 1 : 0;
}
