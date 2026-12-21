#include "nakedui/widgets/tableview.h"
#include "table_history.h"

#include "nakedui/core/window.h"
#include "platform/platform.h"

#include <algorithm>
#include <limits>
#include <map>
#include <utility>

namespace nui {
namespace {

void appendField(std::string& text, std::string_view field) {
    if (field.find_first_of("\t\r\n\"") == std::string_view::npos) {
        text.append(field);
        return;
    }
    text += '"';
    for (char c : field) {
        if (c == '"') text += '"';
        text += c;
    }
    text += '"';
}

using Cells = std::vector<std::vector<std::string>>;

// 引号内保留原始换行。行末制表符代表一个空字段，最后一个换行符不额外产生空行。
bool parseCells(std::string_view text, Cells& rows) {
    if (text.find('\0') != std::string_view::npos || text.size() >= std::numeric_limits<int>::max()) return false;
    size_t i = 0;
    rows.emplace_back();
    for (;;) {
        std::string field;
        if (i < text.size() && text[i] == '"') {
            ++i;
            for (;;) {
                if (i == text.size()) return false;
                if (text[i++] != '"') {
                    field += text[i - 1];
                } else if (i < text.size() && text[i] == '"') {
                    ++i;
                    field += '"';
                } else break;
            }
        } else {
            const auto start = i;
            while (i < text.size() && text[i] != '\t' && text[i] != '\r' && text[i] != '\n') {
                if (text[i] == '"') return false;
                ++i;
            }
            field = text.substr(start, i - start);
        }
        rows.back().push_back(std::move(field));
        if (i == text.size()) break;
        const char sep = text[i++];
        if (sep == '\t') continue;
        if (sep != '\r' && sep != '\n') return false;
        if (sep == '\r' && i < text.size() && text[i] == '\n') ++i;
        if (i == text.size()) break;
        rows.emplace_back();
    }
    return true;
}

struct Target {
    int row, col;
    std::uint64_t record;
    std::string value;
};

struct Batch {
    TableModel& model;
    Guard guard;
    explicit Batch(TableModel& bound) : model(bound), guard(bound.modelGuard()) { model.beginBatchEdit(); }
    ~Batch() { if (guard.alive()) model.endBatchEdit(); }
};
} // namespace

std::string TableView::selectionText() const {
    if (!model_) return {};
    std::string out;
    bool firstRow = true;
    const auto appendRow = [&](int row, int left, int right) {
        if (row < 0 || row >= model_->rowCount()) return;
        if (!firstRow) out += "\r\n";
        firstRow = false;
        for (int i = left; i <= right; ++i) {
            if (i > left) out += '\t';
            const auto field = cellText(row, logicalColumnIndex(i));
            if (left == right && field.empty()) out += "\"\"";
            else appendField(out, field);
        }
    };
    if (selectionMode_ == SelectionMode::Range) {
        const auto range = selection();
        if (range.valid())
            for (int row = range.top; row <= range.bottom; ++row) appendRow(row, range.left, range.right);
    } else if (selectionMode_ == SelectionMode::MultiRow) {
        for (int row : selRows_) appendRow(row, 0, visibleColumnCount() - 1);
    } else appendRow(selected_, 0, visibleColumnCount() - 1);
    return out;
}

bool TableView::copySelection() const {
    if (!isEnabled() || !clipboardEnabled_ || !model_ || isEditing() || visibleColumnCount() == 0) return false;
    if (selectionMode_ == SelectionMode::Range ? !selection().valid() : selected_ < 0) return false;
    return detail::platformClipboardSetText(selectionText(), window() ? window()->nativeHandle() : nullptr);
}

TableView::PasteResult TableView::pasteFromClipboard() {
    std::string text;
    if (!clipboardEnabled_ || !isEnabled() || !editable_ || isEditing()) return pasteText({});
    if (detail::platformReadClipboardText(text)) return pasteText(text);
    PasteResult result;
    result.error = PasteError::ClipboardUnavailable;
    pasteFinished.emit(result);
    return result;
}

TableView::PasteResult TableView::pasteText(const std::string& text) {
    const auto life = guard();
    const auto result = pasteParsed(text);
    if (life.alive()) pasteFinished.emit(result);
    return result;
}

TableView::PasteResult TableView::pasteParsed(const std::string& text) {
    PasteResult result;
    if (!clipboardEnabled_ || !isEnabled() || !editable_ || isEditing()) {
        result.error = PasteError::Disabled;
        return result;
    }
    const bool rangeMode = selectionMode_ == SelectionMode::Range;
    const auto range = selection();
    const int firstRow = rangeMode ? range.top : selected_;
    const int firstCol = rangeMode ? range.left : std::max(0, visualColumnIndex(currentCol_));
    if (!model_ || firstRow < 0 || firstCol < 0 || !visibleColumnCount()) {
        result.error = PasteError::NoTarget;
        return result;
    }
    Cells cells;
    if (!parseCells(text, cells)) {
        result.error = PasteError::InvalidText;
        return result;
    }
    const bool limited = rangeMode && (range.right > range.left || range.bottom > range.top);
    const int columns = limited ? range.right + 1 : visibleColumnCount();
    const int rows = limited ? range.bottom + 1 : model_->rowCount();
    const auto epoch = modelRevision_;
    TableModel* const bound = model_;
    TableModel* const source = bound->recordSource();
    std::vector<Target> targets;
    // 先检查所有落到同一主格的值，包括只读和原值相同的格；冲突时一格也不写。
    std::map<std::pair<int, int>, std::string> masters;
    for (size_t i = 0; i < cells.size(); ++i) {
        if (i >= static_cast<size_t>(std::max(0, rows - firstRow))) {
            result.skipped += static_cast<int>(cells[i].size());
            continue;
        }
        const int displayRow = firstRow + static_cast<int>(i);
        for (size_t j = 0; j < cells[i].size(); ++j) {
            if (j >= static_cast<size_t>(std::max(0, columns - firstCol))) {
                ++result.skipped;
                continue;
            }
            int row = displayRow;
            int col = logicalColumnIndex(firstCol + static_cast<int>(j));
            if (const auto* m = mergeAt(row, col)) {
                row = m->range.top;
                col = m->columns.front();
                auto [it, inserted] = masters.try_emplace(std::pair{row, col}, cells[i][j]);
                if (!inserted) {
                    if (it->second != cells[i][j]) {
                        result.error = PasteError::MergeConflict;
                        ++result.failed;
                        return result;
                    }
                    ++result.skipped;
                    continue;
                }
            }
            const auto record = bound->recordId(row);
            if (col < 0 || !bound->isCellEditable(row, col) || bound->cellText(row, col) == cells[i][j]) {
                ++result.skipped;
                continue;
            }
            targets.push_back({row, col, record, std::move(cells[i][j])});
        }
    }
    // 同一源模型的其他视图也可能通过筛选建立了合并区。写第一格前检查所有目标。
    if (source && !source->editChecks_.empty()) {
        for (const auto& t : targets) {
            if (!source->acceptsEdit(t.record, t.col, t.value)) {
                result.error = PasteError::MergeConflict;
                ++result.failed;
                return result;
            }
        }
    }
    if (targets.empty()) return result;
    const auto life = guard();
    TableOperation operation(*this);
    {
        Batch batch(*bound);
        for (size_t i = 0; i < targets.size(); ++i) {
            auto& target = targets[i];
            if (life.expired() || batch.guard.expired() || bound != model_ || bound->recordSource() != source ||
                modelRevision_ != epoch || target.row >= bound->rowCount() || target.col >= bound->columnCount() ||
                (target.record && target.record != bound->recordId(target.row))) {
                result.error = PasteError::SourceChanged;
                result.failed += static_cast<int>(targets.size() - i);
                break;
            }
            if (operation.write(target.row, target.col, [&] {
                return bound->setCellText(target.row, target.col, std::move(target.value));
            })) ++result.written;
            else ++result.failed;
        }
    }
    operation.finish("paste");
    return result;
}

bool TableView::handleClipboardKey(KeyEvent& e) {
    if (!isEnabled() || e.modifiers() != ControlModifier) return false;
    if (e.key() == 'C') {
        if (!copySelection()) return false;
    } else if (e.key() == 'V' && editable_) {
        pasteFromClipboard();
    } else return false;
    e.accept();
    return true;
}
} // namespace nui
