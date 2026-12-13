#include "nfont/face.h"

#include "face_data.h"

#include <cstring>

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <shared_mutex>

namespace nfont {

struct Face::Impl {
    detail::FaceData d;
};

namespace {

// 懒解析：先无锁快判，未解析再拿独占锁补一次（双检）。
// 解析结果只增不改，所以拿到共享锁的读者看到的一定是完整数据。
template <class ParseFn>
void ensureParsed(const std::atomic<bool>& tried, const detail::FaceData& d, ParseFn&& parse) {
    if (tried.load(std::memory_order_acquire)) return;
    std::unique_lock<std::shared_mutex> lk(d.mu);
    if (tried.load(std::memory_order_acquire)) return;
    parse(const_cast<detail::FaceData&>(d));
}

void ensureCff(const detail::FaceData& d) {
    ensureParsed(d.cffTried, d, [](detail::FaceData& m) { (void)m.parseCff(); });
}
void ensureVar(const detail::FaceData& d) {
    ensureParsed(d.varTried, d, [](detail::FaceData& m) { (void)m.parseVar(); });
}
void ensureColor(const detail::FaceData& d) {
    ensureParsed(d.colorParsed, d, [](detail::FaceData& m) { (void)m.parseColorTables(); });
}
void ensureGpos(const detail::FaceData& d) {
    ensureParsed(d.gposTried, d, [](detail::FaceData& m) { (void)m.parseGpos(); });
}

// 取轮廓的统一入口。调用方必须已经确保 CFF 解析完成并持有共享锁。
// 不在这里加锁，是因为 glyphBounds() 也要用，递归加共享锁会死锁。
bool outlineAny(const detail::FaceData& d, uint16_t gid, GlyphOutline& out) {
    if (d.format == Format::CFF) {
        if (!d.cff.loaded) {
            out.clear();
            return false;
        }
        if (!detail::cffBuildOutline(d.data, d.cff, gid, out)) return false;
        // CFF charstring 自带宽度只在"与 defaultWidthX 不同"时才有意义，
        // 统一以 hmtx 为准，避免调用方再查一遍。
        if (gid < d.advance.size()) out.advanceWidth = d.advance[gid];
        if (gid < d.lsb.size()) out.leftSideBearing = d.lsb[gid];
        return true;
    }
    return detail::buildOutline(d, gid, out, 0);
}

} // namespace

const char* errorName(Error e) {
    switch (e) {
        case Error::Ok: return "Ok";
        case Error::FileNotFound: return "FileNotFound";
        case Error::ReadFailed: return "ReadFailed";
        case Error::NotAFont: return "NotAFont";
        case Error::UnsupportedContainer: return "UnsupportedContainer";
        case Error::TruncatedTable: return "TruncatedTable";
        case Error::BadTable: return "BadTable";
        case Error::BadGlyphData: return "BadGlyphData";
        case Error::IndexOutOfRange: return "IndexOutOfRange";
        case Error::OutOfMemory: return "OutOfMemory";
    }
    return "Unknown";
}

Face::Face() : impl_(new Impl()) {}
Face::~Face() = default;
Face::Face(Face&&) noexcept = default;
Face& Face::operator=(Face&&) noexcept = default;

namespace {

// 解析已经放进 FaceData 的字节（映射或内存都适用）
bool parseLoaded(detail::FaceData& d, int index, Error* err, std::string* detail) {
    if (!d.parseSfnt(static_cast<unsigned>(index < 0 ? 0 : index))) {
        if (err) *err = d.error;
        if (detail) *detail = d.detail;
        return false;
    }
    if (!d.parseHead() || !d.parseMaxpHhea()) {
        if (err) *err = d.error;
        if (detail) *detail = d.detail;
        return false;
    }
    // 以下都是"尽力而为"：失败不阻断字体可用
    d.parseLoca();
    d.parseHmtx();
    d.parseVmtx();
    d.parseVorg();
    d.parseCmap();
    d.parseName();
    d.parseOS2();
    d.parsePost();
    d.parseKern();
    d.parseCff();
    d.parseFeatureFlags();
    d.deriveMetrics();
    d.error = Error::Ok;
    if (err) *err = Error::Ok;
    return true;
}

} // namespace

std::unique_ptr<Face> Face::loadMemory(std::vector<uint8_t> data, int index, Error* err, std::string* detail) {
    if (err) *err = Error::Ok;
    if (detail) detail->clear();

    std::unique_ptr<Face> face(new Face());
    Impl& impl = *face->impl_;
    impl.d.data.assignOwned(std::move(data));
    if (!parseLoaded(impl.d, index, err, detail)) return nullptr;
    return face;
}

namespace {

// 分块读，读满即止；不用 ftell，避免 32/64 位 long 差异。
bool readAll(std::FILE* fp, std::vector<uint8_t>& out, std::string* detail) {
    out.clear();
    uint8_t chunk[64 * 1024];
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof chunk, fp);
        out.insert(out.end(), chunk, chunk + got);
        // 512MB 上限：字体文件不可能这么大，防误传大文件把内存吃光
        if (out.size() > (512u << 20)) {
            if (detail) *detail = "文件过大";
            return false;
        }
        if (got < sizeof chunk) {
            if (std::ferror(fp) != 0) {
                if (detail) *detail = "读取文件失败";
                return false;
            }
            break;
        }
    }
    if (out.empty()) {
        if (detail) *detail = "文件为空";
        return false;
    }
    return true;
}

int facesFromHeader(const uint8_t* head) {
    const uint32_t tag = (uint32_t(head[0]) << 24) | (uint32_t(head[1]) << 16) | (uint32_t(head[2]) << 8) | head[3];
    if (tag != detail::makeTag('t', 't', 'c', 'f')) return 1;
    const uint32_t n = (uint32_t(head[8]) << 24) | (uint32_t(head[9]) << 16) | (uint32_t(head[10]) << 8) | head[11];
    return n > 4096 ? 0 : static_cast<int>(n);
}

} // namespace

std::unique_ptr<Face> Face::loadFile(const std::string& path, int index, Error* err, std::string* detail) {
    if (err) *err = Error::Ok;
    if (detail) detail->clear();

    // 先试零拷贝映射：字体动辄几 MB 到 20MB，映射省掉一次整读拷贝，页按需换入。
    {
        std::unique_ptr<Face> face(new Face());
        Impl& impl = *face->impl_;
        std::string mdetail;
        if (impl.d.mapping.open(path, &mdetail)) {
            impl.d.data.assignBorrowed(impl.d.mapping.data(), impl.d.mapping.size());
            if (!parseLoaded(impl.d, index, err, detail)) return nullptr;
            return face;
        }
        // 映射失败（网络盘、FAT、权限）：退回整读，行为与旧版一致
    }

    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (fp == nullptr) {
        if (err) *err = Error::FileNotFound;
        if (detail) *detail = "打不开文件";
        return nullptr;
    }
    std::vector<uint8_t> buf;
    const bool ok = readAll(fp, buf, detail);
    std::fclose(fp);
    if (!ok) {
        if (err) *err = Error::ReadFailed;
        return nullptr;
    }
    return loadMemory(std::move(buf), index, err, detail);
}

std::unique_ptr<Face> Face::loadFile(const std::string& path, Error* err) {
    return loadFile(path, 0, err, nullptr);
}

int Face::countFaces(const std::string& path) {
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (fp == nullptr) return 0;
    uint8_t head[12] = {0};
    const std::size_t got = std::fread(head, 1, 12, fp);
    std::fclose(fp);
    if (got < 12) return 0;
    return facesFromHeader(head);
}

#if defined(_WIN32)
// 宽字符路径重载：Windows 上中文/日文文件名经窄字符转换会丢字（GBK/UTF-8/ACP 三者不一致），
// 真实项目里系统字体目录就有"方正粗黑宋简体.ttf"这种名字，必须走宽字符。
std::unique_ptr<Face> Face::loadFile(const std::wstring& path, int index, Error* err, std::string* detail) {
    if (err) *err = Error::Ok;
    if (detail) detail->clear();

    {
        std::unique_ptr<Face> face(new Face());
        Impl& impl = *face->impl_;
        std::string mdetail;
        if (impl.d.mapping.openWide(path, &mdetail)) {
            impl.d.data.assignBorrowed(impl.d.mapping.data(), impl.d.mapping.size());
            if (!parseLoaded(impl.d, index, err, detail)) return nullptr;
            return face;
        }
    }

    std::FILE* fp = _wfopen(path.c_str(), L"rb");
    if (fp == nullptr) {
        if (err) *err = Error::FileNotFound;
        if (detail) *detail = "打不开文件";
        return nullptr;
    }
    std::vector<uint8_t> buf;
    const bool ok = readAll(fp, buf, detail);
    std::fclose(fp);
    if (!ok) {
        if (err) *err = Error::ReadFailed;
        return nullptr;
    }
    return loadMemory(std::move(buf), index, err, detail);
}

std::unique_ptr<Face> Face::loadFile(const std::wstring& path, Error* err) {
    return loadFile(path, 0, err, nullptr);
}

int Face::countFaces(const std::wstring& path) {
    std::FILE* fp = _wfopen(path.c_str(), L"rb");
    if (fp == nullptr) return 0;
    uint8_t head[12] = {0};
    const std::size_t got = std::fread(head, 1, 12, fp);
    std::fclose(fp);
    if (got < 12) return 0;
    return facesFromHeader(head);
}
#endif

bool Face::valid() const { return impl_ && impl_->d.error == Error::Ok && impl_->d.numGlyphs > 0; }
Error Face::lastError() const { return impl_ ? impl_->d.error : Error::NotAFont; }
const std::string& Face::errorDetail() const {
    static const std::string kEmpty;
    return impl_ ? impl_->d.detail : kEmpty;
}

Format Face::format() const { return impl_ ? impl_->d.format : Format::Unknown; }
bool Face::isCollection() const { return impl_ && impl_->d.collection; }
int Face::faceIndex() const { return impl_ ? impl_->d.faceIndex : 0; }
int Face::faceCount() const { return impl_ ? impl_->d.faceCount : 0; }

const Metrics& Face::metrics() const { return impl_->d.metrics; }

const std::string& Face::family() const {
    static const std::string kEmpty;
    return impl_ ? impl_->d.family : kEmpty;
}
const std::vector<std::string>& Face::familyAliases() const {
    static const std::vector<std::string> kEmpty;
    return impl_ ? impl_->d.familyAliases : kEmpty;
}
const std::string& Face::subfamily() const {
    static const std::string kEmpty;
    return impl_ ? impl_->d.subfamily : kEmpty;
}
const std::string& Face::fullName() const {
    static const std::string kEmpty;
    return impl_ ? impl_->d.fullName : kEmpty;
}
const std::string& Face::postScriptName() const {
    static const std::string kEmpty;
    return impl_ ? impl_->d.postScriptName : kEmpty;
}

bool Face::isVariable() const { return impl_ && impl_->d.variable; }
bool Face::hasColor() const { return impl_ && impl_->d.color; }
ColorInfo Face::colorInfo() const {
    if (!impl_) return ColorInfo();
    ensureColor(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.colorData.info;
}

size_t Face::colorLayerCount(uint16_t gid) const {
    if (!impl_) return 0;
    ensureColor(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    auto it = impl_->d.colorData.baseGlyphs.find(gid);
    return it == impl_->d.colorData.baseGlyphs.end() ? 0u : it->second.numLayers;
}

bool Face::colorLayers(uint16_t gid, std::vector<ColorLayer>& out) const {
    out.clear();
    if (!impl_) return false;
    ensureColor(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    const detail::ColorData& c = impl_->d.colorData;
    auto it = c.baseGlyphs.find(gid);
    if (it == c.baseGlyphs.end()) return false;
    const detail::ColorData::BaseRecord& rec = it->second;
    for (uint16_t i = 0; i < rec.numLayers; ++i) {
        const uint32_t idx = uint32_t(rec.firstLayer) + i;
        if (idx >= c.layers.size()) break;
        out.push_back(c.layers[idx]);
    }
    return !out.empty();
}

const std::vector<ColorRGBA>& Face::colorPalette() const {
    static const std::vector<ColorRGBA> kEmpty;
    if (!impl_) return kEmpty;
    ensureColor(impl_->d);
    // 调色板是 const 引用返回，锁无法覆盖调用方使用期；解析完成后不再改写，安全。
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.colorData.palette;
}

bool Face::hasKerning() const { return impl_ && !impl_->d.kernPairs.empty(); }
uint16_t Face::cmapFormat() const { return impl_ ? impl_->d.cmapFormat : 0; }

uint16_t Face::glyphCount() const { return impl_ ? impl_->d.numGlyphs : 0; }

uint16_t Face::glyphIndex(uint32_t codepoint) const {
    uint16_t gid = 0;
    if (!impl_) return 0;
    detail::cmapLookup(impl_->d, codepoint, gid);
    return gid;
}

bool Face::hasGlyph(uint32_t codepoint) const { return glyphIndex(codepoint) != 0; }

uint16_t Face::advanceWidth(uint16_t gid) const {
    if (!impl_ || gid >= impl_->d.advance.size()) return 0;
    return impl_->d.advance[gid];
}

int16_t Face::leftSideBearing(uint16_t gid) const {
    if (!impl_ || gid >= impl_->d.lsb.size()) return 0;
    return impl_->d.lsb[gid];
}

uint16_t Face::advanceHeight(uint16_t gid) const {
    if (!impl_) return 0;
    const detail::FaceData& d = impl_->d;
    if (gid < d.advHeight.size() && d.advHeight[gid] != 0) return d.advHeight[gid];
    // 没有 vmtx（或该字形高度为 0）：用"字身高度"兜底，保证竖排不会字压字
    int h = static_cast<int>(d.metrics.vertAscender) - static_cast<int>(d.metrics.vertDescender);
    if (h <= 0) h = d.unitsPerEm ? d.unitsPerEm : 1000;
    return static_cast<uint16_t>(h);
}

int16_t Face::topSideBearing(uint16_t gid) const {
    if (!impl_ || gid >= impl_->d.tsb.size()) return 0;
    return impl_->d.tsb[gid];
}

int16_t Face::verticalOriginY(uint16_t gid) const {
    if (!impl_) return 0;
    const detail::FaceData& d = impl_->d;
    if (d.hasVorg) {
        // VORG 记录按 gid 升序，二分；没命中退回默认值
        auto it = std::lower_bound(d.vorgRecords.begin(), d.vorgRecords.end(), gid,
                                   [](const std::pair<uint16_t, int16_t>& a, uint16_t key) {
                                       return a.first < key;
                                   });
        if (it != d.vorgRecords.end() && it->first == gid) return it->second;
        return d.vorgDefault;
    }
    return d.metrics.ascender;
}

bool Face::hasVerticalMetrics() const {
    if (!impl_) return false;
    return impl_->d.metrics.hasVerticalMetrics;
}

bool Face::glyphBounds(uint16_t gid, int16_t& xMin, int16_t& yMin, int16_t& xMax, int16_t& yMax) const {
    if (!impl_) return false;
    if (impl_->d.format == Format::CFF) ensureCff(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    if (impl_->d.format == Format::CFF) {
        // CFF 没有 glyf 包围盒，只能展开一遍算
        GlyphOutline o;
        if (!outlineAny(impl_->d, gid, o) || o.segments.empty()) return false;
        float ax = 1e9f, ay = 1e9f, bx = -1e9f, by = -1e9f;
        for (const Segment& s : o.segments) {
            const Point pts[4] = {s.p0, s.p1, s.p2, s.p3};
            for (const Point& p : pts) {
                ax = std::min(ax, p.x);
                ay = std::min(ay, p.y);
                bx = std::max(bx, p.x);
                by = std::max(by, p.y);
            }
        }
        xMin = static_cast<int16_t>(ax);
        yMin = static_cast<int16_t>(ay);
        xMax = static_cast<int16_t>(bx);
        yMax = static_cast<int16_t>(by);
        return true;
    }
    // 可变字体实例下 glyf 头里的 bbox 是静态值，必须按实际点重算
    if (impl_->d.var.active()) {
        GlyphOutline o;
        if (!outlineAny(impl_->d, gid, o)) return false;
        xMin = o.xMin;
        yMin = o.yMin;
        xMax = o.xMax;
        yMax = o.yMax;
        return true;
    }
    return detail::readGlyphBounds(impl_->d, gid, xMin, yMin, xMax, yMax);
}

bool Face::outline(uint16_t gid, GlyphOutline& out) const {
    if (!impl_) {
        out.clear();
        return false;
    }
    if (impl_->d.format == Format::CFF) ensureCff(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return outlineAny(impl_->d, gid, out);
}

size_t Face::variationAxisCount() const {
    if (!impl_) return 0;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.var.loaded ? impl_->d.var.axes.size() : 0;
}

VariationAxis Face::variationAxis(size_t index) const {
    if (!impl_) return {};
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    if (!impl_->d.var.loaded || index >= impl_->d.var.axes.size()) return {};
    return impl_->d.var.axes[index];
}

size_t Face::variationInstanceCount() const {
    if (!impl_) return 0;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    if (!impl_->d.var.loaded) return 0;
    return impl_->d.var.namedInstances.size();
}

VariationInstance Face::variationInstance(size_t index) const {
    VariationInstance out;
    if (!impl_) return out;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    const detail::VarData& v = impl_->d.var;
    if (!v.loaded || index >= v.namedInstances.size()) return out;
    const detail::NamedInstance& ni = v.namedInstances[index];
    out.nameId = ni.subfamilyNameId;
    out.flags = ni.flags;
    for (const auto& n : impl_->d.extraNames) {
        if (n.first == ni.subfamilyNameId) {
            out.name = n.second;
            break;
        }
    }
    out.values.reserve(v.axes.size());
    for (size_t a = 0; a < v.axes.size(); ++a) {
        AxisValue av;
        av.tag = v.axes[a].tag;
        av.value = a < ni.values.size() ? ni.values[a] : v.axes[a].defaultValue;
        out.values.push_back(std::move(av));
    }
    return out;
}

bool Face::setVariationInstance(size_t index, std::string* detail) {
    if (!impl_) return false;
    const VariationInstance inst = variationInstance(index);
    if (inst.values.empty()) {
        if (detail) *detail = "实例索引越界或没有 fvar";
        return false;
    }
    return setVariations(inst.values, detail);
}

bool Face::hasMvar() const {
    if (!impl_) return false;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.var.loaded && impl_->d.var.hasMvar;
}

float Face::metricDelta(const std::string& tag) const {
    if (!impl_) return 0.f;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    if (!impl_->d.var.loaded || !impl_->d.var.hasMvar) return 0.f;
    uint32_t t = 0;
    for (size_t i = 0; i < 4; ++i) t = (t << 8) | uint32_t(i < tag.size() ? uint8_t(tag[i]) : 0x20u);
    return detail::mvarDelta(impl_->d.var, t);
}

Face::LayoutMetrics Face::layoutMetrics(bool vertical) const {
    LayoutMetrics lm;
    if (!impl_) return lm;
    const Metrics& m = impl_->d.metrics;
    lm.ascender = vertical ? static_cast<float>(m.vertAscender) : static_cast<float>(m.ascender);
    lm.descender = vertical ? static_cast<float>(m.vertDescender) : static_cast<float>(m.descender);
    lm.lineGap = vertical ? static_cast<float>(m.vertLineGap) : static_cast<float>(m.lineGap);
    lm.xHeight = static_cast<float>(m.xHeight);
    lm.capHeight = static_cast<float>(m.capHeight);
    lm.underlinePosition = static_cast<float>(m.underlinePosition);
    lm.underlineThickness = static_cast<float>(m.underlineThickness);
    lm.strikeoutPosition = static_cast<float>(m.strikeoutPosition);
    lm.strikeoutSize = static_cast<float>(m.strikeoutSize);
    if (!hasMvar()) return lm;
    lm.ascender += metricDelta(vertical ? "vasc" : "hasc");
    lm.descender += metricDelta(vertical ? "vdsc" : "hdsc");
    lm.lineGap += metricDelta(vertical ? "vlgp" : "hlgp");
    lm.xHeight += metricDelta("xhgt");
    lm.capHeight += metricDelta("cpht");
    lm.underlinePosition += metricDelta("undo");
    lm.underlineThickness += metricDelta("unds");
    lm.strikeoutPosition += metricDelta("stro");
    lm.strikeoutSize += metricDelta("strs");
    return lm;
}

bool Face::bitmapGlyph(uint16_t gid, uint16_t preferPpem, BitmapGlyph& out, std::string* detail) const {
    if (!impl_) return false;
    ensureColor(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return detail::bitmapGlyphLookup(impl_->d, gid, preferPpem, out, detail);
}

bool Face::bitmapImage(uint16_t gid, uint16_t preferPpem, BitmapImage& out, std::string* detail) const {
    if (!impl_) return false;
    return nfont::bitmapImage(*this, gid, preferPpem, out, detail);
}

bool Face::colorPaint(uint16_t gid, PaintNode& out, std::string* detail) const {
    if (!impl_) return false;
    ensureColor(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return detail::colrPaintLookup(impl_->d, gid, out, detail);
}

bool Face::hasCvar() const {
    if (!impl_) return false;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.var.loaded && impl_->d.var.hasCvar;
}

bool Face::setVariations(const std::vector<AxisValue>& axes, std::string* detail) {
    if (!impl_) return false;
    // 改坐标要独占：此时可能有别的线程正在按旧坐标取轮廓
    std::unique_lock<std::shared_mutex> lk(impl_->d.mu);
    if (!impl_->d.var.loaded && !impl_->d.parseVar()) {
        if (detail) *detail = impl_->d.var.note;
        return false;
    }
    detail::varSetCoords(impl_->d.var, axes);
    return true;
}

void Face::clearVariations() {
    if (!impl_) return;
    std::unique_lock<std::shared_mutex> lk(impl_->d.mu);
    if (!impl_->d.var.loaded) return;
    detail::varSetCoords(impl_->d.var, {});
}

float Face::variationValue(const std::string& tag) const {
    if (!impl_) return 0.f;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    const detail::VarData& v = impl_->d.var;
    for (size_t i = 0; i < v.axes.size(); ++i) {
        if (v.axes[i].tag == tag) return i < v.userValues.size() ? v.userValues[i] : v.axes[i].defaultValue;
    }
    return 0.f;
}

namespace detail {
struct FaceAccess {
    static const FaceData* get(const Face& f) { return static_cast<const FaceData*>(f.rawFaceData()); }
};
const FaceData* faceDataOf(const Face& face) { return FaceAccess::get(face); }
} // namespace detail

const void* Face::rawFaceData() const { return impl_ ? &impl_->d : nullptr; }

uint32_t Face::variationHash() const {
    if (!impl_) return 0u;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    if (!impl_->d.var.loaded) return 0u;
    // FNV-1a，按归一化坐标逐位混入；未启用可变字体时恒为 0
    const std::vector<float>& c = impl_->d.var.coords;
    uint32_t h = 2166136261u;
    for (float v : c) {
        uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof(bits));
        h = (h ^ bits) * 16777619u;
    }
    return h;
}

bool Face::hasGvar() const {
    if (!impl_) return false;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.var.haseGvar;
}

bool Face::hasHvar() const {
    if (!impl_) return false;
    ensureVar(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    return impl_->d.var.hasHvar;
}

int16_t Face::kerning(uint16_t left, uint16_t right) const {
    if (!impl_) return 0;
    // GPOS 优先（现代字体基本只有 GPOS，kern 表是旧格式；两者都在时以 GPOS 为准）
    ensureGpos(impl_->d);
    std::shared_lock<std::shared_mutex> lk(impl_->d.mu);
    if (impl_->d.gpos.loaded) {
        const int16_t v = static_cast<int16_t>(detail::gposKerning(impl_->d.gpos, left, right));
        if (v != 0) return v;
    }
    if (impl_->d.kernPairs.empty()) return 0;
    const std::vector<detail::KernPair>& v = impl_->d.kernPairs;
    const uint32_t key = (uint32_t(left) << 16) | right;
    std::size_t lo = 0;
    std::size_t hi = v.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const uint32_t k = (uint32_t(v[mid].left) << 16) | v[mid].right;
        if (k < key) {
            lo = mid + 1;
        } else if (k > key) {
            hi = mid;
        } else {
            return v[mid].value;
        }
    }
    return 0;
}

const uint8_t* Face::bytes() const { return impl_ ? impl_->d.data.data() : nullptr; }

std::size_t Face::byteSize() const { return impl_ ? impl_->d.data.size() : 0; }

bool Face::memoryMapped() const { return impl_ && impl_->d.data.borrowed() && impl_->d.mapping.isOpen(); }

// color.h 里的自由函数形式：等价于同名成员，方便只拿到 Face 引用（如缓存/回调）的调用点
bool bitmapGlyph(const Face& face, uint16_t gid, uint16_t preferPpem, BitmapGlyph& out, std::string* detail) {
    return face.bitmapGlyph(gid, preferPpem, out, detail);
}

bool colorPaint(const Face& face, uint16_t gid, PaintNode& out, std::string* detail) {
    return face.colorPaint(gid, out, detail);
}

} // namespace nfont