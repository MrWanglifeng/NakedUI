// NakedFont - 双向文本（UAX#9 子集）
//
// 用途：阿拉伯/希伯来文与拉丁、数字混排时，按逻辑顺序存的字符串必须重排成视觉顺序。
// 本模块只做"分段 + 级别"，不做字形整形（那是 shape.cpp 的事），也不做行级断行（linebreak.cpp）。
//
// 覆盖范围（够 UI 用，且每条规则都能说清）：
//   * P2/P3 段方向：第一个强字符（L→0，R/AL→1），没有强字符按 0；
//   * X1–X8：显式嵌入 LRE/RLE/LRO/RLO/PDF、隔离 LRI/RLI/FSI/PDI，
//     含 125 级深度上限与"溢出后按同级别继续"的处理；
//   * X9/X10：BN 与显式控制符在规则阶段移除，级别运行按隔离配对连成"隔离运行序列"，
//     每条序列各自算 sos/eos；
//   * W1–W7：NSM 归并、EN→AN（前面是 AL）、AL→R、ES/CS/ET 粘数字、EN→L（前面是 L）；
//   * N0：括号对配对（BD16），按"嵌入方向 + 内部首个强类型"定括号方向；
//   * N1/N2：中性字符取两侧同向，否则取嵌入方向；
//   * I1/I2：按序列级别的奇偶提升；
//   * L1：段分隔符、段尾空白（含隔离符）归段级别；
//   * L2：按级别从高到低反转连续段，输出视觉顺序；
//   * L4：bidiMirror() 给"右向上下文里要翻面的字符"（括号、比较符、箭头）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nfont {

enum class BidiClass : uint8_t {
    L,    // 强左（拉丁、CJK、多数文字）
    R,    // 强右（希伯来）
    AL,   // 强右（阿拉伯，参与 W2/W3）
    EN,   // 欧数（0-9）
    AN,   // 阿拉伯数（٠-٩）
    ES,   // 数字分隔（+ -）
    ET,   // 数字前缀（# $ % 等）
    CS,   // 逗号/句点/冒号
    NSM,  // 组合标记
    BN,   // 边界中性（软连字符、方向控制符）
    B,    // 段落分隔
    S,    // 段内分隔（Tab）
    WS,   // 空白
    ON,   // 其他中性（标点、符号）
};

// 括号在 BD14/BD15 里的角色
enum class BracketType : uint8_t { None, Open, Close };

struct BidiResult {
    int baseLevel = 0;             // 0=左起，1=右起
    bool rtl = false;              // 段方向是否为右起
    std::vector<uint8_t> levels;   // 与输入码位一一对应的嵌入级别

    bool anyRtl() const {
        for (uint8_t v : levels) {
            if (v & 1) return true;
        }
        return false;
    }
};

BidiClass bidiClassOf(uint32_t codepoint);

// baseLevel < 0 表示按 P2/P3 自动判定
BidiResult bidiResolve(const std::vector<uint32_t>& codepoints, int baseLevel = -1);

// L2：把逻辑顺序的级别数组换算成"视觉顺序下标表"（visual[k] = 逻辑下标）
std::vector<size_t> bidiVisualOrder(const std::vector<uint8_t>& levels);

// 该码位是不是括号（开/闭）
BracketType bidiBracketType(uint32_t codepoint);

// L4：镜像映射。非镜像字符原样返回。
// 用法：某字符的解析级别为奇数（RTL）时，把码位换成 bidiMirror(cp) 再查字形。
uint32_t bidiMirror(uint32_t codepoint);

} // namespace nfont