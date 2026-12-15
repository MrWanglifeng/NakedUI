// NakedUI - 排序算法本体：只排"下标数组"，比较器是一个 Less 谓词
//
// 为什么单开一个头：data/sort.h 那 8 档算法原本绑死在"表格行号 + 列 key"上，
// 但算法本身跟数据是什么无关，跟"key 从哪儿来"更无关。光栅化的扫描线要排横切点、
// 批处理要排图元、遮挡剔除要排深度 —— 这些都不该复制一份排序实现。
// 所以这里只留"算法骨架"，key 由调用方的谓词给；data/sort.cpp 的 8 档是这里的薄封装，
// 全库只有这一份实现。
//
// 约定：less(a, b) 为真表示 a 应排在 b 之前；v 里放的是"下标"（0..n-1 或任意句柄）。
// 稳定性：sortMergeStable / sortInsertionRange 稳定，其余不稳定（与 data/sort.h 的档位语义一致）。
#pragma once

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace nui {

// 插入排序：几乎有序时最快。lo..hi 闭区间。
template <class Less>
void sortInsertionRange(std::vector<int>& v, std::size_t lo, std::size_t hi, Less less) {
    const std::size_t n = v.size();
    if (n < 2 || hi >= n) hi = n - 1;
    for (std::size_t i = lo + 1; i <= hi; ++i) {
        const int key = v[i];
        std::size_t j = i;
        while (j > lo && less(key, v[j - 1])) {
            v[j] = v[j - 1];
            --j;
        }
        v[j] = key;
    }
}

template <class Less>
void sortInsertion(std::vector<int>& v, Less less) {
    if (v.size() < 2) return;
    sortInsertionRange(v, 0, v.size() - 1, less);
}

// 三数取中 + Hoare 分区；小段交给插入排序。先递归小的一侧，栈深 O(log n)。不稳定。
template <class Less>
void sortQuickRange(std::vector<int>& v, std::size_t lo, std::size_t hi, Less& less) {
    while (lo < hi) {
        if (hi - lo < 24) {
            sortInsertionRange(v, lo, hi, less);
            return;
        }
        const std::size_t mid = lo + (hi - lo) / 2;
        if (less(v[mid], v[lo])) std::swap(v[mid], v[lo]);
        if (less(v[hi], v[lo])) std::swap(v[hi], v[lo]);
        if (less(v[mid], v[hi])) std::swap(v[mid], v[hi]);
        const int pivot = v[hi];
        std::size_t i = lo;
        for (std::size_t j = lo; j < hi; ++j) {
            if (less(v[j], pivot)) std::swap(v[i++], v[j]);
        }
        std::swap(v[i], v[hi]);
        if (i - lo < hi - i) {
            if (i > lo) sortQuickRange(v, lo, i - 1, less);
            lo = i + 1;
        } else {
            if (i < hi) sortQuickRange(v, i + 1, hi, less);
            hi = i > 0 ? i - 1 : 0;
            if (i == 0) break;
        }
    }
}

template <class Less>
void sortQuick(std::vector<int>& v, Less less) {
    if (v.size() < 2) return;
    sortQuickRange(v, 0, v.size() - 1, less);
}

// 希尔排序：按增量分组插入，中等规模很快。不稳定。
template <class Less>
void sortShell(std::vector<int>& v, Less less) {
    const std::size_t n = v.size();
    for (std::size_t gap = n / 2; gap > 0; gap /= 2) {
        for (std::size_t i = gap; i < n; ++i) {
            const int key = v[i];
            std::size_t j = i;
            while (j >= gap && less(key, v[j - gap])) {
                v[j] = v[j - gap];
                j -= gap;
            }
            v[j] = key;
        }
    }
}

// 自底向上归并：稳定、无递归、顺序访问。临时数组只开一次。
// 光栅化横切点排序固定用它 —— 稳定是硬要求（相等 x 的边必须保持入表次序，否则 span 配对会变）。
template <class Less>
void sortMergeStable(std::vector<int>& v, Less less) {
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
                buf[out++] = less(v[j], v[i]) ? v[j++] : v[i++];
            }
            while (i < mid) buf[out++] = v[i++];
            while (j < hi) buf[out++] = v[j++];
        }
        v.swap(buf);
    }
}

// 堆排序：O(n log n)，原地。不稳定。
template <class Less>
void sortHeap(std::vector<int>& v, Less less) {
    const std::size_t n = v.size();
    if (n < 2) return;
    auto siftDown = [&](std::size_t root, std::size_t end) {
        for (;;) {
            const std::size_t left = root * 2 + 1;
            if (left >= end) return;
            std::size_t child = left;
            if (left + 1 < end && less(v[left], v[left + 1])) child = left + 1;
            if (!less(v[root], v[child])) return;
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

// 选择排序：交换次数最少。不稳定。
template <class Less>
void sortSelection(std::vector<int>& v, Less less) {
    const std::size_t n = v.size();
    for (std::size_t i = 0; i + 1 < n; ++i) {
        std::size_t best = i;
        for (std::size_t j = i + 1; j < n; ++j) {
            if (less(v[j], v[best])) best = j;
        }
        if (best != i) std::swap(v[i], v[best]);
    }
}

// 冒泡排序：只作对照/教学。稳定。
template <class Less>
void sortBubble(std::vector<int>& v, Less less) {
    const std::size_t n = v.size();
    for (std::size_t end = n; end > 1; --end) {
        bool swapped = false;
        for (std::size_t i = 1; i < end; ++i) {
            if (less(v[i], v[i - 1])) {
                std::swap(v[i], v[i - 1]);
                swapped = true;
            }
        }
        if (!swapped) return;
    }
}

// "小规模插入、大规模稳定归并"的混合档：光栅化/渲染热路径默认用它。
// 阈值 24 与 sortQuickRange 里插入收尾的阈值一致 —— 低于它插入排序常数更小。
template <class Less>
void sortIndexStable(std::vector<int>& v, Less less) {
    const std::size_t n = v.size();
    if (n < 2) return;
    if (n <= 24) {
        sortInsertion(v, less);
        return;
    }
    sortMergeStable(v, less);
}

}  // namespace nui
