// NakedUI - 排序：比较器接口 + 行号数组的排序算法
//
// 为什么"排序算法"放核心层、而"换行序"留给 Model：
//   算法本身只认 (行号, 列, 比较器)，跟数据存在哪儿无关，放核心层谁都能复用；
//   但"把第 3 行搬到第 1 行"只有 Model 自己知道怎么搬（可能是 vector、可能是游标、
//   可能是 SQL 的 ORDER BY），View 只发意图，不直接动数据。
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nui {

class TableModel;

enum class SortOrder : std::uint8_t {
    None,
    Ascending,
    Descending,
};

// 比较两段文本。不知道行号、不知道模型 —— 想按拼音、按单位换算、按自定义枚举序，
// 都只需要实现这一个函数。
class CellComparator {
public:
    virtual ~CellComparator() = default;
    // < 0：a 在前；= 0：相等；> 0：b 在前
    virtual int compare(std::string_view a, std::string_view b) const = 0;
};

// 纯文本：不区分大小写（只折 ASCII，避免为排序引入 locale/ICU）
class TextComparator : public CellComparator {
public:
    int compare(std::string_view a, std::string_view b) const override;
};

// 纯数值：两边都解析成数字才比数值，否则退回文本比较
class NumberComparator : public CellComparator {
public:
    int compare(std::string_view a, std::string_view b) const override;
};

// 默认比较器：SmartComparator 按"两边都能当数字才比数值"来比，
// 但混合数据（一半 "10"、一半 "DN80"）下这个规则**不满足传递性**，
// 直接拿来排序是未定义行为。所以内置模型排序前会先用 columnLooksNumeric()
// 决定整列用数值还是文本，保证同一列只有一套序。
class SmartComparator : public CellComparator {
public:
    int compare(std::string_view a, std::string_view b) const override;
};

// 内置算法。都是"自己实现"，不转手给 std::sort —— 行为、稳定性、复杂度可预期。
// 大表默认用 Merge：稳定、顺序访问、20 亿次比较也不怕；小表自动收尾巴用插入排序。
enum class SortAlgorithm : std::uint8_t {
    Stable,     // 稳定归并（默认，等同 Merge）
    Merge,      // 归并排序：O(n log n)，稳定，大表首选
    Quick,      // 快速排序：三数取中 + 插入排序收尾，原地，不稳定
    Heap,       // 堆排序：O(n log n)，原地，不稳定
    Shell,      // 希尔排序：按增量分组插入，中等规模很快
    Insertion,  // 插入排序：O(n²)，几乎有序时最快
    Selection,  // 选择排序：O(n²)，交换次数最少
    Bubble,     // 冒泡排序：O(n²)，只作对照/教学
};

// 算法名，调试与日志用
const char* sortAlgorithmName(SortAlgorithm algo);

// 按 model 的第 col 列给 rows 排序。rows 是"要排序的源行号"，可以是全表 0..n-1，
// 也可以是筛选后的子集；相等时按行号升序兜底，保证结果可复现。
//
// 性能约定：进入算法前**只取一次 key**（字符串或 double），之后所有比较都在 key 上做。
// 否则 n log n 次比较、每次都回调 Model 拼一类字符串，104 万行就是几千万次拼串。
// order == None 时不动 rows（返回 false）。
bool sortRowsByColumn(std::vector<int>& rows, const TableModel& model, int col,
                      const CellComparator& cmp, SortOrder order,
                      SortAlgorithm algo = SortAlgorithm::Stable);

// "是不是数字"：给 SmartComparator 和调用方共用（空串不算数字）
bool parseNumber(std::string_view text, double* out);

// 抽样判断整列是不是数值列：前 sampleLimit 个非空值全部能解析成数字才算。
// 内置模型用它决定默认比较器，避免"半列数字半列文本"导致不传递的比较。
bool columnLooksNumeric(const TableModel& model, int col, int sampleLimit = 64);

}  // namespace nui
