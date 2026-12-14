#include "nakedui/data/sort.h"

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

void insertionSort(std::vector<int>& v, std::size_t lo, std::size_t hi, const SortKeys& k) {
    for (std::size_t i = lo + 1; i <= hi; ++i) {
        const int key = v[i];
        std::size_t j = i;
        while (j > lo && k.lessPos(key, v[j - 1])) {
            v[j] = v[j - 1];
            --j;
        }
        v[j] = key;
    }
}

// 三数取中 + Hoare 分区；小段交给插入排序。先递归小的一侧，栈深 O(log n)。
void quickSort(std::vector<int>& v, std::size_t lo, std::size_t hi, const SortKeys& k) {
    while (lo < hi) {
        if (hi - lo < 24) {
            insertionSort(v, lo, hi, k);
            return;
        }
        const std::size_t mid = lo + (hi - lo) / 2;
        if (k.lessPos(v[mid], v[lo])) std::swap(v[mid], v[lo]);
        if (k.lessPos(v[hi], v[lo])) std::swap(v[hi], v[lo]);
        if (k.lessPos(v[mid], v[hi])) std::swap(v[mid], v[hi]);
        const int pivot = v[hi];
        std::size_t i = lo;
        for (std::size_t j = lo; j < hi; ++j) {
            if (k.lessPos(v[j], pivot)) std::swap(v[i++], v[j]);
        }
        std::swap(v[i], v[hi]);
        if (i - lo < hi - i) {
            if (i > lo) quickSort(v, lo, i - 1, k);
            lo = i + 1;
        } else {
            if (i < hi) quickSort(v, i + 1, hi, k);
            hi = i > 0 ? i - 1 : 0;
            if (i == 0) break;
        }
    }
}

void shellSort(std::vector<int>& v, const SortKeys& k) {
    const std::size_t n = v.size();
    for (std::size_t gap = n / 2; gap > 0; gap /= 2) {
        for (std::size_t i = gap; i < n; ++i) {
            const int key = v[i];
            std::size_t j = i;
            while (j >= gap && k.lessPos(key, v[j - gap])) {
                v[j] = v[j - gap];
                j -= gap;
            }
            v[j] = key;
        }
    }
}

// 自底向上归并：稳定、无递归、顺序访问。临时数组只开一次。
void mergeSort(std::vector<int>& v, const SortKeys& k) {
    const std::size_t n = v.size();
    if (n < 2) return;
    std::vector<int> buf(n);
    for (std::size_t width = 1; width < n; width *= 2) {
        for (std::size_t lo = 0; lo < n; lo += width * 2) {
            const std::size_t mid = std::min(lo + width, n);
            const std::size_t hi = std::min(lo + width * 2, n);
            std::size_t i = lo;
            std::size_t j = mid;
            std::size_t out = lo;
            while (i < mid && j < hi) {
                // 相等取左边：稳定排序的硬要求
                if (k.lessPos(v[j], v[i])) {
                    buf[out++] = v[j++];
                } else {
                    buf[out++] = v[i++];
                }
            }
            while (i < mid) buf[out++] = v[i++];
            while (j < hi) buf[out++] = v[j++];
        }
        v.swap(buf);
    }
}

void heapSort(std::vector<int>& v, const SortKeys& k) {
    const std::size_t n = v.size();
    auto siftDown = [&](std::size_t root, std::size_t end) {
        for (;;) {
            const std::size_t left = root * 2 + 1;
            if (left >= end) return;
            std::size_t child = left;
            if (left + 1 < end && k.lessPos(v[left], v[left + 1])) child = left + 1;
            if (!k.lessPos(v[root], v[child])) return;
            std::swap(v[root], v[child]);
            root = child;
        }
    };
    for (std::size_t start = n / 2; start-- > 0;) siftDown(start, n);
    for (std::size_t end = n; end > 1;) {
        std::swap(v[0], v[--end]);
        siftDown(0, end);
    }
}

void selectionSort(std::vector<int>& v, const SortKeys& k) {
    const std::size_t n = v.size();
    for (std::size_t i = 0; i + 1 < n; ++i) {
        std::size_t best = i;
        for (std::size_t j = i + 1; j < n; ++j) {
            if (k.lessPos(v[j], v[best])) best = j;
        }
        if (best != i) std::swap(v[i], v[best]);
    }
}

void bubbleSort(std::vector<int>& v, const SortKeys& k) {
    const std::size_t n = v.size();
    for (std::size_t end = n; end > 1; --end) {
        bool swapped = false;
        for (std::size_t i = 1; i < end; ++i) {
            if (k.lessPos(v[i], v[i - 1])) {
                std::swap(v[i], v[i - 1]);
                swapped = true;
            }
        }
        if (!swapped) return;
    }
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
    switch (algo) {
    case SortAlgorithm::Insertion: insertionSort(pos, 0, n - 1, k); break;
    case SortAlgorithm::Selection: selectionSort(pos, k); break;
    case SortAlgorithm::Bubble: bubbleSort(pos, k); break;
    case SortAlgorithm::Shell: shellSort(pos, k); break;
    case SortAlgorithm::Quick: quickSort(pos, 0, n - 1, k); break;
    case SortAlgorithm::Heap: heapSort(pos, k); break;
    case SortAlgorithm::Merge:
    case SortAlgorithm::Stable:
    default: mergeSort(pos, k); break;
    }

    // 一次性落位：pos 是位置排列，rows 只读，不会自己踩自己
    std::vector<int> sorted(n);
    for (std::size_t i = 0; i < n; ++i) sorted[i] = rows[static_cast<std::size_t>(pos[i])];
    rows.swap(sorted);
    return true;
}

}  // namespace nui
