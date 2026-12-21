#pragma once
#include "table_history.h"

#include <algorithm>

namespace nui::table_detail {
inline char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

inline bool wordByte(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
}

// 每次操作只处理一次查找串。区分大小写或不含英文字母时直接走 string_view::find。
class CellMatcher {
public:
    explicit CellMatcher(const TableView::FindSpec& spec)
        : text_(spec.text), wholeCell_(spec.wholeCell), wholeWord_(spec.wholeWord) {
        if (!spec.matchCase) {
            for (char& ch : text_) {
                ch = lowerAscii(ch);
                if (ch >= 'a' && ch <= 'z') fold_ = true;
            }
        }
    }

    std::size_t find(std::string_view cell, std::size_t start = 0) const {
        constexpr auto none = std::string_view::npos;
        if (wholeCell_ && (start || cell.size() != text_.size())) return none;
        if (text_.empty() || text_.size() > cell.size()) return none;
        while (start <= cell.size() - text_.size()) {
            if (fold_) {
                const auto it = std::search(cell.begin() + start, cell.end(), text_.begin(), text_.end(),
                                            [](char a, char b) { return lowerAscii(a) == b; });
                if (it == cell.end()) return none;
                start = static_cast<std::size_t>(it - cell.begin());
            } else {
                start = cell.find(text_, start);
                if (start == none) return none;
            }
            const auto end = start + text_.size();
            if (!wholeWord_ || ((!start || !wordByte(cell[start - 1])) &&
                                (end == cell.size() || !wordByte(cell[end])))) return start;
            ++start;
        }
        return none;
    }

    bool replace(TableOperation& operation, TableModel& model, int row, int col, const std::string& with) const {
        const auto cell = model.cellText(row, col);
        auto pos = find(cell);
        if (pos == std::string_view::npos) return false;
        std::string out;
        out.reserve(cell.size());
        std::size_t start = 0;
        do {
            out.append(cell.substr(start, pos - start));
            out.append(with);
            start = pos + text_.size();
            pos = find(cell, start);
        } while (pos != std::string_view::npos);
        out.append(cell.substr(start));
        return cell != out && model.isCellEditable(row, col) && operation.write(row, col, [&] {
            return model.setCellText(row, col, std::move(out));
        });
    }

private:
    std::string text_;
    bool wholeCell_, wholeWord_;
    bool fold_ = false;
};


struct FindHit {
    int row = -1, column = -1;
    std::uint64_t cells = 0;
};

// 同步模型与不可变快照共用一条遍历路径。按当前显示列顺序，最多绕回起点一次。
template<class Data, class Stop>
FindHit scan(const Data& data, const TableView::FindSpec& spec, int row, int visual,
             const std::vector<int>& columns, const std::vector<TableView::CellRange>& merges, Stop stop) {
    const int rows = data.rowCount();
    const int count = spec.column >= 0 ? 1 : static_cast<int>(columns.size());
    if (rows <= 0 || count <= 0 || spec.text.empty()) return {};
    const CellMatcher match(spec);
    const int dir = spec.backwards ? -1 : 1;
    row = std::clamp(row, 0, rows - 1);
    if (spec.column >= 0) visual = 0;
    const auto cells = std::uint64_t(rows) * count;
    const int fixedVisual = spec.column >= 0 && !merges.empty()
        ? static_cast<int>(std::find(columns.begin(), columns.end(), spec.column) - columns.begin()) : -1;
    for (std::uint64_t i = 0; i < cells; ++i) {
        if ((i & 511) == 0 && stop(i)) return {-1, -1, i};
        if (visual == count) {
            visual = 0;
            if (++row == rows) row = 0;
        } else if (visual < 0) {
            visual = count - 1;
            if (--row < 0) row = rows - 1;
        }
        const int col = spec.column >= 0 ? spec.column : columns[visual];
        const int x = spec.column >= 0 ? fixedVisual : visual;
        const bool covered = !merges.empty() && std::any_of(merges.begin(), merges.end(), [&](const auto& r) {
            return row >= r.top && row <= r.bottom && x >= r.left && x <= r.right &&
                   (row != r.top || x != r.left);
        });
        if (!covered && match.find(data.cellText(row, col)) != std::string_view::npos)
            return {row, col, i + 1};
        visual += dir;
    }
    return {-1, -1, cells};
}
} // namespace nui::table_detail
