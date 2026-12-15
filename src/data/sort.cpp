#include "nakedui/data/sort.h"

#include "nakedui/core/sort_algos.h"
#include "nakedui/model/table_model.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>

namespace nui {
namespace {

char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

int compareTextFold(std::string_view a, std::string_view b) {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char ca = static_cast<unsigned char>(lowerAscii(a[i]));
        const unsigned char cb = static_cast<unsigned char>(lowerAscii(b[i]));
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

}  // namespace

bool parseNumber(std::string_view text, double* out) {
    const std::string_view s = trim(text);
    if (s.empty()) return false;
    // strtod 要 '\0' 结尾：临时拷一份（短字符串走 SSO，不堆分配）
    const std::string tmp(s);
    char* end = nullptr;
    const double v = std::strtod(tmp.c_str(), &end);
    if (end != tmp.c_str() + tmp.size()) return false;
    if (!std::isfinite(v)) return false;
    if (out) *out = v;
    return true;
}

bool columnLooksNumeric(const TableModel& model, int col, int sampleLimit) {
    if (col < 0 || col >= model.columnCount()) return false;
    int seen = 0;
    const int n = model.rowCount();
    for (int r = 0; r < n && seen < sampleLimit; ++r) {
        const std::string_view v = trim(model.cellText(r, col));
        if (v.empty()) continue;
        if (!parseNumber(v, nullptr)) return false;
        ++seen;
    }
    return seen > 0;
}

int TextComparator::compare(std::string_view a, std::string_view b) const { return compareTextFold(a, b); }

int NumberComparator::compare(std::string_view a, std::string_view b) const {
    double va = 0.0;
    double vb = 0.0;
    const bool na = parseNumber(a, &va);
    const bool nb = parseNumber(b, &vb);
    if (na && nb) return va < vb ? -1 : (va > vb ? 1 : 0);
    return compareTextFold(a, b);
}

int SmartComparator::compare(std::string_view a, std::string_view b) const {
    double va = 0.0;
    double vb = 0.0;
    const bool na = parseNumber(a, &va);
    const bool nb = parseNumber(b, &vb);
    if (na && nb) return va < vb ? -1 : (va > vb ? 1 : 0);
    return compareTextFold(a, b);
}

namespace {

// 排序期的全部状态：key 已提前抽好，比较只碰 key 数组。
// pos 是"位置下标"（0..rows.size()-1），不是源行号；数组本身不搬，最后一次性重排 rows。
struct SortKeys {
    bool numeric = false;
    bool ascending = true;
    const CellComparator* cmp = nullptr;
    const std::vector<int>* rows = nullptr;   // 原始行号（兜底比较 + 最后取值）
    std::vector<double> nums;                 // numeric == true 时有效，按 pos 对齐
    std::vector<std::string> text;            // numeric == false 时有效，按 pos 对齐

    bool lessPos(int a, int b) const {
        int c;
        if (numeric) {
            const double x = nums[static_cast<std::size_t>(a)];
            const double y = nums[static_cast<std::size_t>(b)];
            c = x < y ? -1 : (x > y ? 1 : 0);
        } else {
            c = cmp->compare(text[static_cast<std::size_t>(a)], text[static_cast<std::size_t>(b)]);
        }
        if (!ascending) c = -c;
        if (c != 0) return c < 0;
        // 相等按源行号兜底：结果与算法、输入顺序无关
        return (*rows)[static_cast<std::size_t>(a)] < (*rows)[static_cast<std::size_t>(b)];
    }
};

// 8 档算法的本体搬到了 core/sort_algos.h（光栅化也要排序，不该有第二份实现）。
// 这里只把"表格行号 + 列 key"折成一个谓词交给算法。
auto keysLess(const SortKeys& k) {
    return [&k](int a, int b) { return k.lessPos(a, b); };
}

}  // namespace

const char* sortAlgorithmName(SortAlgorithm algo) {
    switch (algo) {
    case SortAlgorithm::Merge: return "merge";
    case SortAlgorithm::Quick: return "quick";
    case SortAlgorithm::Heap: return "heap";
    case SortAlgorithm::Shell: return "shell";
    case SortAlgorithm::Insertion: return "insertion";
    case SortAlgorithm::Selection: return "selection";
    case SortAlgorithm::Bubble: return "bubble";
    case SortAlgorithm::Stable:
    default: return "stable-merge";
    }
}

bool sortRowsByColumn(std::vector<int>& rows, const TableModel& model, int col,
                      const CellComparator& cmp, SortOrder order, SortAlgorithm algo) {
    const std::size_t n = rows.size();
    if (order == SortOrder::None || n < 2) return false;
    if (col < 0 || col >= model.columnCount()) return false;

    SortKeys k;
    k.cmp = &cmp;
    k.rows = &rows;
    k.ascending = (order == SortOrder::Ascending);

    // 提前抽 key：n log n 次比较里绝不再回调 Model。
    // 数值比较器且整批值都能解析成数字时，只存 double，连字符串都不用留。
    const bool numericWanted = dynamic_cast<const NumberComparator*>(&cmp) != nullptr ||
                               dynamic_cast<const SmartComparator*>(&cmp) != nullptr;
    if (numericWanted) {
        k.nums.resize(n);
        bool allNumeric = true;
        for (std::size_t i = 0; i < n; ++i) {
            if (!parseNumber(model.cellText(rows[i], col), &k.nums[i])) {
                allNumeric = false;
                break;
            }
        }
        if (allNumeric) {
            k.numeric = true;
        } else {
            k.nums.clear();
            k.nums.shrink_to_fit();
        }
    }
    if (!k.numeric) {
        k.text.resize(n);
        for (std::size_t i = 0; i < n; ++i) k.text[i].assign(model.cellText(rows[i], col));
    }

    std::vector<int> pos(n);
    std::iota(pos.begin(), pos.end(), 0);
    const auto less = keysLess(k);
    switch (algo) {
    case SortAlgorithm::Insertion: sortInsertion(pos, less); break;
    case SortAlgorithm::Selection: sortSelection(pos, less); break;
    case SortAlgorithm::Bubble: sortBubble(pos, less); break;
    case SortAlgorithm::Shell: sortShell(pos, less); break;
    case SortAlgorithm::Quick: sortQuick(pos, less); break;
    case SortAlgorithm::Heap: sortHeap(pos, less); break;
    case SortAlgorithm::Merge:
    case SortAlgorithm::Stable:
    default: sortMergeStable(pos, less); break;
    }

    // 一次性落位：pos 是位置排列，rows 只读，不会自己踩自己
    std::vector<int> sorted(n);
    for (std::size_t i = 0; i < n; ++i) sorted[i] = rows[static_cast<std::size_t>(pos[i])];
    rows.swap(sorted);
    return true;
}

}  // namespace nui
