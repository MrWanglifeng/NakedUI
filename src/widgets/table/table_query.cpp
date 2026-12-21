#include "nakedui/widgets/tableview.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/language.h"
#include "nakedui/core/window.h"
#include "nakedui/model/filter_table_model.h"
#include "table_match.h"

#include <atomic>
#include <exception>
#include <typeinfo>

namespace nui {
namespace {
std::atomic<int> tasks{0};

// 两条共享的串行队列，避免每次按键启动线程。取消时不在窗口析构路径 join。
TaskQueue& queueFor(std::uint64_t request) {
    static TaskQueue even("nui-table-0"), odd("nui-table-1");
    return request % 2 ? odd : even;
}
} // namespace

struct TableQuery::State {
    std::uint64_t id = 0;
    std::atomic<bool> cancelled{false}, done{false};
    std::atomic<std::uint64_t> scanned{0};
};

std::uint64_t TableQuery::request() const { return state_ ? state_->id : 0; }
bool TableQuery::cancelled() const { return state_ && state_->cancelled.load(); }
bool TableQuery::workerDone() const { return !state_ || state_->done.load(); }
std::uint64_t TableQuery::scanned() const { return state_ ? state_->scanned.load() : 0; }
int TableQuery::activeTasks() { return tasks.load(); }

// 线程间只传值、版本标记和不可变数据。界面回调在 UI 队列出队后才访问控件。
struct TableView::QueryWork {
    TableQuery ticket;
    TableQueryResult result;
    std::shared_ptr<const TableReadSnapshot> snapshot;
    std::vector<int> columns, rows;
    std::vector<CellRange> merges;
    FindSpec spec;
    TableFilter filter;
    int startRow = 0, startColumn = 0;
    std::uint64_t revision = 0;

    bool stop(std::uint64_t scanned) const {
        ticket.state_->scanned.store(scanned, std::memory_order_relaxed);
        return ticket.cancelled() || !snapshot->current();
    }
    void scan() {
        if (stop(0)) return;
        if (result.kind == TableQueryKind::Find) {
            const auto hit = table_detail::scan(*snapshot, spec, startRow, startColumn, columns, merges,
                                                 [this](auto n) { return stop(n); });
            if (stop(hit.cells)) return;
            result.row = hit.row;
            result.column = hit.column;
            if (hit.row >= 0) {
                result.record = snapshot->recordId(hit.row);
                result.matches = 1;
            }
        } else {
            const int count = snapshot->rowCount();
            if (filter.empty()) { result.matches = count; return; }
            rows.reserve(static_cast<size_t>(std::min(count, 1 << 20)));
            for (int i = 0; i < count; ++i) {
                if ((i & 511) == 0 && stop(i)) return;
                if (snapshot->rowMatches(i, filter)) rows.push_back(i);
            }
            stop(count);
            result.matches = static_cast<int>(rows.size());
        }
    }
};

void TableView::setAsyncQueriesEnabled(bool enabled) {
    if (asyncQueries_ && !enabled) cancelQuery();
    asyncQueries_ = enabled;
}

void TableView::cancelQuery() {
    if (!query_) return;
    query_.state_->cancelled.store(true);
    queryWindowClosing_.disconnect();
    query_ = {};
}

TableQuery TableView::findNextAsync(const FindSpec& spec, int fromRow) {
    return findFromAsync(spec, fromRow, spec.backwards ? visibleColumnCount() - 1 : 0);
}

TableQuery TableView::findFromAsync(const FindSpec& spec, int row, int visual) {
    cancelQuery();
    if (!model_ || spec.text.empty() || spec.column >= columnCount() || isColumnHidden(spec.column)) return {};
    auto snapshot = model_->readSnapshot();
    if (!snapshot) return {};
    auto work = std::make_shared<QueryWork>();
    work->snapshot = std::move(snapshot);
    work->spec = spec;
    work->columns = columnOrder_;
    work->merges = visibleMerges();
    work->startRow = row;
    work->startColumn = visual;
    return startQuery(std::move(work));
}

TableQuery TableView::applyFilterAsync(TableFilter filter) {
    cancelQuery();
    auto* proxy = dynamic_cast<FilterTableModel*>(model_);
    if (!proxy || typeid(*proxy) != typeid(FilterTableModel) || !proxy->source() || proxy->batchDepth_) return {};
    auto snapshot = proxy->source()->readSnapshot();
    if (!snapshot) return {};
    auto work = std::make_shared<QueryWork>();
    work->snapshot = std::move(snapshot);
    work->result.kind = TableQueryKind::Filter;
    work->filter = std::move(filter);
    return startQuery(std::move(work));
}

bool TableView::filterColumnAsync(int column, const std::vector<std::string>& values, bool none) {
    if (!asyncQueries_) return false;
    auto* proxy = dynamic_cast<FilterTableModel*>(model_);
    if (!proxy) return false;
    TableFilter filter = proxy->filter();
    if (none) filter.setColumnNone(column);
    else filter.setColumn(column, values);
    return static_cast<bool>(applyFilterAsync(std::move(filter)));
}

TableQuery TableView::startQuery(std::shared_ptr<QueryWork> work) {
    work->revision = modelRevision_;
    query_.state_ = std::make_shared<TableQuery::State>();
    work->ticket = query_;
    query_.state_->id = work->result.request = ++querySequence_;
    if (auto* host = window())
        queryWindowClosing_ = host->aboutToClose.scopedConnect(guard(), [this] { cancelQuery(); });
    auto publish = [this, life = guard(), work] {
        if (life.alive() && !work->ticket.cancelled()) finishQuery(*work);
    };
    auto& queue = queueFor(work->result.request);
    ++tasks;
    queue.post([work, publish = std::move(publish)]() mutable {
        try {
            work->scan();
        } catch (const std::exception& e) {
            work->result.error = e.what();
            if (work->result.error.empty()) work->result.error = "Table snapshot read failed";
        } catch (...) {
            work->result.error = "Unknown table snapshot error";
        }
        if (!work->ticket.cancelled()) post(std::move(publish));
        --tasks;
        work->ticket.state_->done.store(true);
    });
    return query_;
}

void TableView::finishQuery(QueryWork& work) {
    auto& result = work.result;
    if (query_.request() != result.request || query_.cancelled()) return;
    if (!model_ || work.revision != modelRevision_ || !work.snapshot->current() ||
        (result.kind == TableQueryKind::Find && work.columns != columnOrder_)) {
        cancelQuery();
        return;
    }
    auto* proxy = dynamic_cast<FilterTableModel*>(model_);
    if (result.kind == TableQueryKind::Filter && (!proxy || proxy->batchDepth_)) {
        cancelQuery();
        return;
    }
    query_ = {};
    queryWindowClosing_.disconnect();
    const auto life = guard();
    if (result.error.empty()) {
        if (result.kind == TableQueryKind::Filter) {
            if (!proxy->publishFilter(std::move(work.filter), std::move(work.rows), work.snapshot->rowCount())) {
                result.error = tr("table.mergeSplit");
            } else if (life.alive() && model_ == proxy && result.request == querySequence_) {
                columnFiltered_.clear();
                for (int c = 0; c < columnCount(); ++c)
                    setColumnFiltered(c, proxy->columnFilterNone(c) || !proxy->filter().columnValues(c).empty());
            }
        } else if (result.row >= 0) {
            showFindHit(result.row, result.column);
        }
    }
    if (life.alive() && result.request == querySequence_) queryFinished.emit(result);
}

} // namespace nui
