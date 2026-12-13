// NakedFont 内部：一个 Face 的全部解析结果
#pragma once

#include "nfont/face.h"

#include "bytes.h"
#include "cff_data.h"
#include "color_data.h"
#include "gdef_data.h"
#include "gpos_data.h"
#include "gsub_data.h"
#include "var_data.h"
#include "reader.h"

#include <atomic>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace nfont {
namespace detail {

struct TableEntry {
    uint32_t offset = 0;
    uint32_t length = 0;
};

struct KernPair {
    uint16_t left = 0;
    uint16_t right = 0;
    int16_t value = 0;
};

struct FaceData {
    // 并发：加载完成后 data/tables/度量都是只读的，只有下面几个懒解析结果和可变字体坐标
    // 会改写。所有读路径拿共享锁、懒解析与改轴拿独占锁（face.cpp 的 ensure*/Lock）。
    mutable std::shared_mutex mu;

    // 字体字节：优先是文件映射（零拷贝），loadMemory 时是自己持有的 vector
    ByteBlock data;
    MappedFile mapping;
    Reader r;

    bool collection = false;
    int faceIndex = 0;
    int faceCount = 1;
    Format format = Format::Unknown;
    Error error = Error::Ok;
    std::string detail;

    std::unordered_map<uint32_t, TableEntry> tables;

    // head
    uint16_t unitsPerEm = 1000;
    int16_t headXMin = 0, headYMin = 0, headXMax = 0, headYMax = 0;
    uint16_t macStyle = 0;
    int16_t indexToLocFormat = 0;

    // maxp
    uint16_t numGlyphs = 0;

    // hhea
    int16_t ascender = 0, descender = 0, lineGap = 0;
    uint16_t numberOfHMetrics = 0;

    // hmtx（已展开到 numGlyphs，避免逐次判断 numberOfHMetrics）
    std::vector<uint16_t> advance;
    std::vector<int16_t> lsb;

    // vhea / vmtx（竖排度量；同样展开到 numGlyphs）。hasVhea=false 表示字体没有竖排表，
    // 此时竖排推进退化为 "ascender - descender" 的正方形字身。
    bool hasVhea = false;
    int16_t vertAscender = 0, vertDescender = 0, vertLineGap = 0;
    uint16_t numberOfVMetrics = 0;
    std::vector<uint16_t> advHeight;
    std::vector<int16_t> tsb;

    // VORG（CFF 字体的竖排原点；TTF 用 hhea.ascender 兜底）
    bool hasVorg = false;
    int16_t vorgDefault = 0;
    std::vector<std::pair<uint16_t, int16_t>> vorgRecords;

    // loca（numGlyphs + 1）
    std::vector<uint32_t> loca;

    // cmap
    uint32_t cmapOffset = 0;
    uint16_t cmapPlatform = 0, cmapEncoding = 0, cmapFormat = 0;
    uint32_t symbolOffset = 0;  // (3,0) 符号字体子表，仅作兜底
    std::vector<uint32_t> cmapCandidates;  // 全部 Unicode 子表，按优先级降序

    // name
    std::string family, subfamily, fullName, postScriptName;
    // 同一族的其它语言/平台写法（nameID 1 与 16 的全部记录，去重）：
    // "Microsoft YaHei" / "微软雅黑" 是同一族的两条记录，选字体时要都认。
    std::vector<std::string> familyAliases;
    // nameID ≥ 18 的记录（fvar 命名实例名等），按 id 线性查找
    std::vector<std::pair<uint16_t, std::string>> extraNames;

    // 特征
    bool variable = false;
    bool color = false;

    // CFF（OTTO）：轮廓来源之一，与 loca/glyf 互斥
    CffFont cff;
    std::atomic<bool> cffTried{false};

    // kern（按 (left<<16|right) 升序）
    std::vector<KernPair> kernPairs;

    // 可变字体（fvar/avar/gvar/HVAR）
    VarData var;
    std::atomic<bool> varTried{false};
    bool parseVar();

    // COLR/CPAL 彩色字形（懒解析）
    ColorData colorData;
    std::atomic<bool> colorParsed{false};
    bool parseColorTables();

    // GPOS 字距（懒解析；kern 表的现代替代）
    GposData gpos;
    std::atomic<bool> gposTried{false};
    bool parseGpos();

    // GSUB 整形（懒解析）
    GsubData gsub;
    std::atomic<bool> gsubTried{false};
    bool parseGsub();

    // GDEF 字形分类（懒解析；给 GSUB/GPOS 的 lookupFlag 做 mark 过滤）
    GdefData gdef;
    std::atomic<bool> gdefTried{false};
    bool parseGdef();

    Metrics metrics;

    const TableEntry* table(uint32_t tag) const {
        auto it = tables.find(tag);
        return it == tables.end() ? nullptr : &it->second;
    }

    bool parseSfnt(unsigned index);
    bool parseHead();
    bool parseMaxpHhea();
    bool parseLoca();
    bool parseHmtx();
    bool parseVmtx();
    bool parseVorg();
    bool parseCmap();
    bool parseName();
    bool parseCff();
    void parseOS2();
    void parsePost();
    void parseKern();
    void parseFeatureFlags();
    void deriveMetrics();
};

// face.cpp：给子集化模块暴露内部数据（放在 detail 里，公共头文件不暴露）
const FaceData* faceDataOf(const Face& face);

// glyf.cpp
bool buildOutline(const FaceData& f, uint16_t gid, GlyphOutline& out, int depth);
bool readGlyphBounds(const FaceData& f, uint16_t gid, int16_t& xMin, int16_t& yMin, int16_t& xMax, int16_t& yMax);

// cmap.cpp
bool cmapLookup(const FaceData& f, uint32_t codepoint, uint16_t& gid);

} // namespace detail
} // namespace nfont