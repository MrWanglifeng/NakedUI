// NakedFont 内部：可变字体解析结果 + gvar / HVAR 应用
#pragma once

#include "bytes.h"
#include "nfont/variation.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace nfont {
namespace detail {

struct VarRegionAxis {
    float start = 0.f;
    float peak = 0.f;
    float end = 0.f;
};

struct VarRegion {
    std::vector<VarRegionAxis> axes;
};

// ItemVariationStore：HVAR / MVAR 共用
struct IvStore {
    uint16_t axisCount = 0;
    std::vector<VarRegion> regions;
    struct Data {
        uint16_t wordCount = 0;      // 先用 16 位存的增量个数
        bool longWords = false;      // LONG_WORDS：这些是 32 位
        std::vector<uint16_t> regionIndexes;
        std::vector<std::vector<int32_t>> rows;  // 每个 item 一行，长度 = regionIndexes.size()
    };
    std::vector<Data> datas;
    bool valid() const { return !regions.empty() && !datas.empty(); }
};

// fvar 命名实例
struct NamedInstance {
    uint16_t subfamilyNameId = 0;
    uint16_t flags = 0;
    std::vector<float> values;  // 每轴一个用户值
};

// MVAR 单条记录
struct MvarRecord {
    uint32_t tag = 0;
    uint16_t outer = 0;
    uint16_t inner = 0;
};

struct VarData {
    bool tried = false;
    bool loaded = false;
    std::string note;

    uint16_t axisCount = 0;
    std::vector<VariationAxis> axes;
    // avar：每条轴一组 (from, to) 分段点（已按 from 升序）
    std::vector<std::vector<std::pair<float, float>>> avarMaps;

    // gvar
    bool haseGvar = false;
    uint32_t gvarOffset = 0;
    uint32_t gvarLength = 0;
    uint32_t gvarSharedTuples = 0;  // 共享 tuple 数组的绝对偏移
    uint16_t gvarSharedTupleCount = 0;
    std::vector<uint32_t> gvarGlyphOffsets;  // 绝对偏移，长度 numGlyphs+1

    // HVAR
    bool hasHvar = false;
    IvStore hvarStore;
    // DeltaSetIndexMap 展开成 per-gid 的 (outer<<16|inner)；为空表示恒等映射
    std::vector<uint32_t> hvarAdvanceMap;

    // MVAR：字体级度量变化（hasc/hdsc/undo/...) 共用 ItemVariationStore
    bool hasMvar = false;
    IvStore mvarStore;
    std::vector<MvarRecord> mvarRecords;

    // cvar：CVT 变化（仅在不做 hinting 时用于自检/导出完整性）
    bool hasCvar = false;
    uint32_t cvarOffset = 0;
    uint32_t cvarLength = 0;
    uint16_t cvarTupleCount = 0;
    bool cvarSharedPoints = false;

    // fvar 命名实例
    std::vector<NamedInstance> namedInstances;

    // 当前轴设置（用户值）与归一化坐标
    std::vector<float> userValues;
    std::vector<float> coords;

    bool active() const { return loaded && !coords.empty(); }
};

// 解析 fvar / avar / gvar / HVAR；失败不算致命错误，只是"没有可变能力"。
// 小工具：把表的入口交给 var.cpp（避免 var.cpp 依赖 FaceData）
struct VarTableRef {
    uint32_t offset = 0;
    uint32_t length = 0;
    bool present = false;
};

struct VarTables {
    VarTableRef fvar;
    VarTableRef avar;
    VarTableRef gvar;
    VarTableRef HVAR;
    VarTableRef MVAR;
    VarTableRef cvar;
};

bool varParse(const ByteBlock& data, const VarTables& tables, uint16_t numGlyphs, VarData& out);

// 用户值 → 归一化坐标（含 avar 重映射）
void varSetCoords(VarData& v, const std::vector<AxisValue>& settings);

// gvar 应用于简单字形：就地修改 xs/ys；advance/lsb 增量通过出参返回
bool gvarApplySimple(const ByteBlock& data, const VarData& v, uint16_t gid,
                     const std::vector<uint16_t>& endPts, std::vector<int32_t>& xs, std::vector<int32_t>& ys,
                     float& advanceDelta, float& lsbDelta);

// gvar 应用于复合字形：返回每个部件的 (dx,dy) 增量，长度 = compCount
bool gvarApplyComposite(const ByteBlock& data, const VarData& v, uint16_t gid, uint16_t compCount,
                        std::vector<std::pair<float, float>>& compDelta);

// HVAR：advance 增量（字体单位，可能带小数）
float hvarAdvanceDelta(const VarData& v, uint16_t gid);

// MVAR：字体级度量增量（tag 如 "hasc" "hdsc" "undo" "strs"），没有该记录返回 0
float mvarDelta(const VarData& v, uint32_t tag);

// cvar：把 CVT 的 per-index 增量算出来（长度 = cvtCount），不做 hinting 也可用于导出/自检
bool cvarDeltas(const ByteBlock& data, const VarData& v, uint16_t cvtCount, std::vector<float>& out);

} // namespace detail
} // namespace nfont