// NakedFont - 轻量 hinting（不做字节码解释器）
//
// 目标：让 8–16px 的竖笔/横笔从"跨两个像素列的灰边"变成"一根整像素的实笔"，
// 顺便把字身框（基线 / x-height / 大写高 / 上下缘）对齐到整像素。
//
// 做法是 FreeType 那条 "light auto-hinter" 思路的极简版：
//   * 只在「连续两个 on-curve 顶点组成的直线段」上找侧线，曲线一个点都不碰；
//   * 每个轴上把同位置的边聚成一条侧线（一根笔被横梁切成几段时一起动），
//     从低到高单调地整像素归整，并保证相邻侧线至少留 1px（笔画不会糊成一坨）；
//   * 交给渲染端的坐标仍是字体单位，本模块只改坐标，不丢曲线、不改 advance。
//
// 不做的事（有意取舍）：不执行 TrueType 字节码、不做指示指令（fpgm/prep）、
// 不做 LCD 子像素。坐标改动一律夹在 ±0.5px 以内，宁可欠hint也不把字形改坏。
#pragma once

#include "face.h"  // Metrics
#include "types.h" // GlyphOutline

namespace nfont {

struct HintOptions {
    bool enabled = true;
    float ppem = 0.f;    // 每 em 的设备像素；<= 0 直接跳过
    float minPpem = 8.f; // 小于这个字号不 hint（再小只会更糊，靠渲染端兜底）
    float maxPpem = 16.f; // 大于这个字号笔画本来就 >1px，hint 收益趋零

    bool verticalStems = true;   // 竖笔归整
    bool horizontalStems = true; // 横笔归整
    bool blueZones = true;       // 基线 / x 高 / 大写高 / 上下缘吸附

    // CJK：小字号下相邻笔画中心距 < 1px 时会把两笔糊成一坨，这里把它们推开
    bool cjkCompression = true;
    // 字重补偿上限：0.6px 的细笔被撑成满 1px 会整体变黑一档，这里把多出来的部分按比例还回去。
    // 0 = 关闭（笔画一律满 1px，最锐但偏黑）；1 = 全额还原（宽度回到原始值，等于不 hint）。
    // 实际强度还会按字号缩放：9px 及以下只还 15%（小字保墨），12px 及以上还满，
    // 中间线性过渡——小字要够黑才看得清，中字号才需要收字重。
    float weightCompensation = 0.6f;
};

// 诊断量：测试与调参用，不影响输出
struct HintStats {
    int stems = 0;         // 认出来的笔画数（相邻侧线间距 < 1.9px 的配对数，竖 + 横）
    int stemClusters = 0;  // 侧线数（同位置被切开的边算一条）
    int blueEdges = 0;     // 落在 blue zone（基线 / x 高 / 大写高 / 上下缘）附近的侧线数
    int compressed = 0;    // 原本会粘连、被推开到 >= 0.8px 的笔画对数
    int movedPoints = 0;   // 实际改动的顶点数
    float maxShiftPx = 0.f;
    float stemWidthBefore = 0.f; // 归整前平均笔画宽（px）
    float stemWidthAfter = 0.f;  // 归整后平均笔画宽（px）
    float weightComp = 0.f;      // 本字号实际生效的补偿强度（0.15~1.0，乘过字号斜坡）
};

// 就地把轮廓的直线边对齐到像素网格。ppem 超出 [minPpem, maxPpem]、
// 轮廓是 CFF 三次曲线、或边数异常多时返回 false（轮廓保持原样）。
bool hintOutline(const Metrics& metrics, GlyphOutline& outline, const HintOptions& opt,
                 HintStats* stats = nullptr);

} // namespace nfont