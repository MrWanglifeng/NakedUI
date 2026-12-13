// NakedFont - 断行机会（UAX#14 子集）
//
// 为什么字体库要管断行：中文的"避头尾"（，。、）」不能出现在行首，（）《 不能出现在行尾）
// 是排版正确性的一部分，交给调用方用 isCjk() 猜是猜不对的。
//
// 覆盖范围：
//   * 强制断行：BK/LF/NL/CR（CRLF 算一个）；
//   * 空格：行尾空格前的断点保留、空格后的断点允许（LB7/LB8/LB18）；
//   * CJK 禁则：× CL/CP/EX/IS/SY（行首禁则）、OP SP* ×、B2 SP* × B2；
//   * 拉丁：AL × AL、× BA/HY/NS、BB ×、× IN、PR/PO 与数字、NU × NU/SY/IS/CL/CP/PO；
//   * 韩文音节（JL/JV/JT/H2/H3）按 LB26/27 处理；emoji ZWJ 序列（EB × EM）不断。
//
// 明确不做：RI（国旗）配对计数、复杂 SA/XX 回退、字典式泰文断词（无字典，按字符断）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nfont {

enum class LineBreakClass : uint8_t {
    BK,  // 强制断行（\n 的变体、U+2028）
    CR,
    LF,
    NL,
    SP,
    ZW,
    WJ,
    GL,
    CM,  // 组合标记
    BA,  // 断行后可挂（- 之后）
    BB,
    B2,
    HY,
    CB,
    CL,  // 收尾标点（，。等 → 行首禁则）
    CP,  // 收尾括号
    EX,
    IN,
    NS,
    OP,  // 开头括号（→ 行尾禁则）
    QU,
    IS,
    NU,
    PO,
    PR,
    SY,
    AI,
    AL,
    HL,  // 希伯来字母（LB21a：HL + 连字符之后不断）
    CJ,
    ID,
    EB,
    EM,
    H2,
    H3,
    JL,
    JV,
    JT,
    RI,
    SA,
    XX,
};

LineBreakClass lineBreakClassOf(uint32_t codepoint);

// breakBefore[i] == true 表示"可以在第 i 个码位之前断行"，i==0 恒为 false。
// 返回长度与输入一致；最后一个位置恒为 true（行尾总能断）。
std::vector<bool> lineBreakOpportunities(const std::vector<uint32_t>& codepoints);

// 便捷判断：两个码位之间能否断行
bool canBreakBetween(uint32_t before, uint32_t after);

} // namespace nfont