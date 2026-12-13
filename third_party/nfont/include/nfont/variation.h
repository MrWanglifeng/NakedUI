// NakedFont - 可变字体（fvar / avar / gvar / HVAR）
//
// 支持范围：
//   * fvar：轴表（tag / 最小值 / 默认值 / 最大值 / 名称）与命名实例（含实例名解析）；
//   * avar：分段线性重映射（1.0 之前的 avar 表）；
//   * gvar：per-glyph tuple 变体，含共享/私有点数、ZERO 与 WORD 增量压缩、IUP 插值；
//   * HVAR：advance 增量（ItemVariationStore + DeltaSetIndexMap）；
//   * MVAR：字体级度量增量（hasc/hdsc/hlgp/undo/strs ...，与 HVAR 共用 ItemVariationStore）；
//   * cvar：CVT 变化（只算增量，不做 hinting）；
//   * 静态实例导出：把某个坐标固化成普通 TTF（见 nfont/instance.h）。
//
// 不支持：CFF2 的 blend、gvar 的 IUP 之外的插值规则（中间 tuple 已支持）。
#pragma once

#include "types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

struct VariationAxis {
    std::string tag;  // 4 字符，例如 "wght"
    std::string name; // 轴名（name 表里的字符串，可能为空）
    float minValue = 0.f;
    float defaultValue = 0.f;
    float maxValue = 0.f;
};

// 用户态的轴取值（不是归一化值）
struct AxisValue {
    std::string tag;
    float value = 0.f;
};

// fvar 里的命名实例（如 "Bold" "Light Condensed"），values 与 axes 顺序一一对应
struct VariationInstance {
    std::string name;          // name 表解析出的实例名，可能为空
    uint16_t nameId = 0;
    uint16_t flags = 0;        // bit0 = 该实例是该轴默认值的子集（"隐性"实例）
    std::vector<AxisValue> values;
};

} // namespace nfont