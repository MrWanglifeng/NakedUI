#include "nakedui/graphics/icon.h"

#include "nakedui/graphics/glyphs.h"
#include "nakedui/graphics/svg.h"

#include <cmath>
#include <unordered_map>
#include <vector>

namespace nui {

namespace {

// ---------------------------------------------------------------- 外部注册图标
//
// 业务图标（PIPE Works / PipeDraw 那批）是 64 网格上的填充字形：一块实心形状，
// 镂空靠子路径反向绕出来。内置图标是 24 网格描边，两套画法分开走，但共用同一张
// 几何缓存与同一个 IconId 通道，上层控件不需要区分。
struct RegIcon {
    std::vector<std::string> paths;
    float viewBox = 24.f;
    bool filled = false;
};

std::vector<RegIcon>& registry() {
    static std::vector<RegIcon> r;
    return r;
}

constexpr int kRegBase = 4096;

bool regIndex(IconId id, size_t* out) {
    const int v = static_cast<int>(id);
    if (v < kRegBase) return false;
    const size_t i = static_cast<size_t>(v - kRegBase);
    if (i >= registry().size()) return false;
    if (out) *out = i;
    return true;
}

// 展平注册项的全部 path 并归一到 sizePx 方框。
// fit 对应 Qt 那边的 fitGlyphPaths：越界或贴满网格时整体收 90%，再按包围盒中心对中。
// 64 网格的字形普遍顶到边（见 FolderOpen 的 0..64），不收会在 16px 下糊成一团。
void flattenRegIcon(const RegIcon& ri, int sizePx, std::vector<std::vector<PointF>>& out) {
    const float s = static_cast<float>(sizePx) / (ri.viewBox > 1.f ? ri.viewBox : 24.f);
    for (const std::string& d : ri.paths) {
        if (d.empty()) continue;
        auto polys = svg::flatten(svg::parse(d));
        for (auto& pl : polys) {
            if (pl.size() < 3) continue;
            for (PointF& pt : pl) {
                pt.x *= s;
                pt.y *= s;
            }
            out.push_back(std::move(pl));
        }
    }
    if (out.empty()) return;

    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const auto& pl : out) {
        for (const PointF& pt : pl) {
            x0 = std::min(x0, pt.x);
            y0 = std::min(y0, pt.y);
            x1 = std::max(x1, pt.x);
            y1 = std::max(y1, pt.y);
        }
    }
    const float side = static_cast<float>(sizePx);
    const float full = (x1 - x0 >= side * 0.985f || y1 - y0 >= side * 0.985f) ? 1.f : 0.f;
    const bool outside = x0 < -0.01f || y0 < -0.01f || x1 > side + 0.01f || y1 > side + 0.01f;
    const float k = (full > 0.f || outside) ? 0.9f : 1.f;
    const float tx = side * 0.5f - (x0 + x1) * 0.5f * k;
    const float ty = side * 0.5f - (y0 + y1) * 0.5f * k;
    if (k == 1.f && std::fabs(tx) < 0.01f && std::fabs(ty) < 0.01f) return;
    for (auto& pl : out) {
        for (PointF& pt : pl) {
            pt.x = pt.x * k + tx;
            pt.y = pt.y * k + ty;
        }
    }
}

struct Entry {
    IconId id;
    const char* name;
    const char* d;
};

// 24×24 viewBox、描边风格（与 lucide/feather 同源的手写版本，保持 2 单位线宽）
// 只保留 UI 真正会用到的形状；宁少不滥，避免"图标集很大但一半是废的"。
const Entry kIcons[] = {
    {IconId::Minimize, "minimize", "M4 12h16"},
    {IconId::Maximize, "maximize", "M4 4h16v16H4Z"},
    {IconId::Restore, "restore", "M8 5h11v11"},
    {IconId::Restore, "restore", "M5 8h11v11H5Z"},
    {IconId::Close, "close", "M6 6l12 12M18 6L6 18"},
    {IconId::ChevronLeft, "chevron-left", "M15 4l-8 8 8 8"},
    {IconId::ChevronRight, "chevron-right", "M9 4l8 8-8 8"},
    {IconId::ChevronUp, "chevron-up", "M5 15l7-7 7 7"},
    {IconId::ChevronDown, "chevron-down", "M5 9l7 7 7-7"},
    {IconId::Check, "check", "M5 12.5l4.5 4.5L19 7"},
    {IconId::Plus, "plus", "M12 5v14M5 12h14"},
    {IconId::Minus, "minus", "M5 12h14"},
    {IconId::Search, "search", "M17 10.5a6.5 6.5 0 1 1-13 0 6.5 6.5 0 0 1 13 0ZM15.6 15.6L20 20"},
    {IconId::Settings, "settings",
     "M4 7h3.8M12.2 7h7.8M4 12h7.8M16.2 12h3.8M4 17h1.8M10.2 17h9.8"
     "M12.2 7a2.2 2.2 0 1 1-4.4 0 2.2 2.2 0 0 1 4.4 0Z"
     "M16.2 12a2.2 2.2 0 1 1-4.4 0 2.2 2.2 0 0 1 4.4 0Z"
     "M10.2 17a2.2 2.2 0 1 1-4.4 0 2.2 2.2 0 0 1 4.4 0Z"},
    {IconId::Menu, "menu", "M4 7h16M4 12h16M4 17h16"},
    {IconId::Grid, "grid", "M4 4h6v6H4ZM14 4h6v6h-6ZM4 14h6v6H4ZM14 14h6v6h-6Z"},
    {IconId::Layers, "layers", "M12 3l9 5-9 5-9-5 9-5ZM3 12l9 5 9-5M3 16.5l9 5 9-5"},
    {IconId::Folder, "folder", "M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7Z"},
    {IconId::File, "file", "M6 3h8l4 4v14H6V3ZM14 3v4h4"},
    {IconId::Save, "save", "M5 3h11l3 3v15H5V3ZM8 3v6h8V3M8 14h8v7H8Z"},
    {IconId::Undo, "undo", "M9 5L4 10l5 5M4 10h10a5 5 0 0 1 0 10h-2"},
    {IconId::Redo, "redo", "M15 5l5 5-5 5M20 10H10a5 5 0 0 0 0 10h2"},
    {IconId::ZoomIn, "zoom-in",
     "M17 10.5a6.5 6.5 0 1 1-13 0 6.5 6.5 0 0 1 13 0ZM15.6 15.6L20 20M10.5 7.5v6M7.5 10.5h6"},
    {IconId::ZoomOut, "zoom-out", "M17 10.5a6.5 6.5 0 1 1-13 0 6.5 6.5 0 0 1 13 0ZM15.6 15.6L20 20M7.5 10.5h6"},
    {IconId::Eye, "eye", "M2 12s4-6 10-6 10 6 10 6-4 6-10 6-10-6-10-6ZM15 12a3 3 0 1 1-6 0 3 3 0 0 1 6 0Z"},
    {IconId::Trash, "trash", "M4 7h16M9 7V5h6v2M6 7l1 13h10l1-13M10 11v6M14 11v6"},
    {IconId::ArrowLeft, "arrow-left", "M20 12H5M11 6l-6 6 6 6"},
    {IconId::ArrowRight, "arrow-right", "M4 12h15M13 6l6 6-6 6"},
    {IconId::ArrowUp, "arrow-up", "M12 20V5M6 11l6-6 6 6"},
    {IconId::ArrowDown, "arrow-down", "M12 4v15M6 13l6 6 6-6"},
    {IconId::Info, "info", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18ZM12 11v6"},
    {IconId::Warning, "warning", "M12 3l9 16H3ZM12 9.5v5"},
    {IconId::Success, "success", "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18ZM8 12.5l2.7 2.7L16 9.5"},
    {IconId::Play, "play", "M7 4l13 8-13 8V4Z"},
    {IconId::Pause, "pause", "M9 4v16M15 4v16"},
    {IconId::Refresh, "refresh", "M20 12a8 8 0 1 1-2.4-5.7M20 4v5h-5"},
    {IconId::External, "external", "M14 4h6v6M20 4l-9 9M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5"},
    // 漏斗：上宽下窄 + 短柄，一笔闭合（描边转轮廓后是"一体"的形状，不会有拼接缝）
    {IconId::Funnel, "funnel", "M3 4h18l-6 8.5V20H9v-7.5z"},

    // ---- 停靠窗标题带：直接照搬 PipeUI 的 SVG ----
    // dock_back.svg：viewBox 24、内部 translate(12,12) scale(1.2) translate(-12,-12)、
    // stroke-width 1.667 → 换算回 24 栅格后就是下面这三段（线宽 2/24 栅格）。
    {IconId::DockBack, "dockback",
     "M1.2 17.4 L1.2 3.6 Q1.2 1.2 3.6 1.2 L20.4 1.2 Q22.8 1.2 22.8 3.6 L22.8 22.8 L11.4 22.8 "
     "M1.2 22.8 L14.88 9.12 "
     "M10.08 9.12 L14.88 9.12 L14.88 13.92"},
    // auto_hide_pin.svg 的描边部分：圆角矩形 + 横档 + 针杆（stroke-width 2）。
    {IconId::DockPin, "dockpin",
     "M7.8 1.8 L16.2 1.8 A1.9 1.9 0 0 1 18.1 3.7 L18.1 13.1 A1.9 1.9 0 0 1 16.2 15 "
     "L7.8 15 A1.9 1.9 0 0 1 5.9 13.1 L5.9 3.7 A1.9 1.9 0 0 1 7.8 1.8 Z "
     "M1.2 15 L22.8 15 "
     "M12 15 L12 22.2"},
    // 同一条 SVG 里的实心竖带（fill 段），单独一条路径按"填实"画。
    {IconId::DockPinBand, "dockpinband",
     "M14 1.8 L16.2 1.8 A1.9 1.9 0 0 1 18.1 3.7 L18.1 15 L12.1 15 L12.1 1.8 Z"},
};

// IconId → PipeDraw 形状。表里有的图标一律用 PipeDraw 那份几何（含形状不一致的 Save/Undo/
// Redo/ZoomIn/ZoomOut/Grid）——功能区的图标必须和 PipeDraw 长得是同一个东西。
struct GlyphEntry {
    IconId id;
    glyphs::Glyph glyph;
};

const GlyphEntry kGlyphIcons[] = {
    {IconId::Save, glyphs::Glyph::Save},
    {IconId::Undo, glyphs::Glyph::Undo},
    {IconId::Redo, glyphs::Glyph::Redo},
    {IconId::ZoomIn, glyphs::Glyph::ZoomIn},
    {IconId::ZoomOut, glyphs::Glyph::ZoomOut},
    {IconId::Grid, glyphs::Glyph::Grid},
    {IconId::NewSymbol, glyphs::Glyph::NewSymbol},
    {IconId::Open, glyphs::Glyph::Open},
    {IconId::SaveAs, glyphs::Glyph::SaveAs},
    {IconId::Paste, glyphs::Glyph::Paste},
    {IconId::Copy, glyphs::Glyph::Copy},
    {IconId::Trim, glyphs::Glyph::Trim},
    {IconId::Rect, glyphs::Glyph::Rect},
    {IconId::Circle, glyphs::Glyph::Circle},
    {IconId::Text, glyphs::Glyph::Text},
    {IconId::Leader, glyphs::Glyph::Leader},
    {IconId::DrawingStyle, glyphs::Glyph::DrawingStyle},
};

bool glyphOf(IconId id, glyphs::Glyph* out) {
    for (const GlyphEntry& e : kGlyphIcons) {
        if (e.id == id) {
            if (out) *out = e.glyph;
            return true;
        }
    }
    return false;
}

// 这几个图标的坐标本来就画满 24 栅格、且彼此要严丝合缝（图钉轮廓 + 实心带共用一套坐标），
// 按包围盒重新居中会把两者错开，所以按栅格锚定、只做整体缩放。
bool gridAnchored(IconId id) {
    return id == IconId::DockBack || id == IconId::DockPin || id == IconId::DockPinBand;
}

const Entry* findEntry(IconId id) {
    if (id == IconId::None) return nullptr;
    // 同名条目可能有多条（Restore 由两段拼成），全部拼起来
    for (const Entry& e : kIcons) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

// Restore 是两个方框：把它们合成一条 d
std::string pathOf(IconId id) {
    if (id == IconId::Restore) return "M8 5h11v11M5 8h11v11H5Z";
    const Entry* e = findEntry(id);
    return e ? std::string(e->d) : std::string();
}

std::unordered_map<uint64_t, PathRef>& cache() {
    static std::unordered_map<uint64_t, PathRef> c;
    return c;
}

uint64_t cacheKey(IconId id, int sizePx, int strokeQ) {
    return (static_cast<uint64_t>(id) << 40) | (static_cast<uint64_t>(sizePx) << 16) |
           static_cast<uint64_t>(strokeQ & 0xFFFF);
}

} // namespace

const char* iconPathData(IconId id) {
    const Entry* e = findEntry(id);
    return e ? e->d : nullptr;
}

IconId iconFromName(const std::string& name) {
    if (name.empty()) return IconId::None;
    for (const Entry& e : kIcons) {
        if (name == e.name) return e.id;
    }
    for (const GlyphEntry& e : kGlyphIcons) {
        if (name == glyphs::name(e.glyph)) return e.id;
    }
    return IconId::None;
}

const char* iconName(IconId id) {
    for (const Entry& e : kIcons) {
        if (e.id == id) return e.name;
    }
    for (const GlyphEntry& e : kGlyphIcons) {
        if (e.id == id) return glyphs::name(e.glyph);
    }
    return "";
}

PathRef iconGeometry(IconId id, int sizePx, float strokePx) {
    if (id == IconId::None || sizePx <= 0) return PathRef();
    size_t regIdx = 0;
    if (regIndex(id, &regIdx)) {
        // 注册项 filled=false 时才走这里：按描边展开成轮廓
        if (strokePx <= 0.f) strokePx = static_cast<float>(sizePx) / 10.f;
        const int strokeQ = static_cast<int>(std::lround(strokePx * 16.f));
        const uint64_t key = cacheKey(id, sizePx, strokeQ);
        auto& c = cache();
        auto it = c.find(key);
        if (it != c.end()) return it->second;
        std::vector<std::vector<PointF>> polys;
        flattenRegIcon(registry()[regIdx], sizePx, polys);
        auto out = std::make_shared<PathData>();
        if (!polys.empty()) svg::strokeToFill(polys, static_cast<float>(strokeQ) / 16.f, *out);
        out->computeBounds(0);
        out->bounds = Rect(0, 0, sizePx, sizePx);
        c.emplace(key, out);
        return out;
    }
    if (strokePx <= 0.f) strokePx = static_cast<float>(sizePx) / 10.f;   // 默认线宽按 24 网格 2.4 走，和 PipeDraw 的笔画粗一档
    const int strokeQ = static_cast<int>(std::lround(strokePx * 16.f));
    const uint64_t key = cacheKey(id, sizePx, strokeQ);
    auto& c = cache();
    auto it = c.find(key);
    if (it != c.end()) return it->second;

    const float s = static_cast<float>(sizePx) / 24.f;
    auto out = std::make_shared<PathData>();
    glyphs::Glyph g;
    const bool fromGlyph = glyphOf(id, &g);
    if (fromGlyph) {
        int n = 0;
        const glyphs::Shape* sh = glyphs::shapes(g, &n);
        std::vector<std::vector<PointF>> strokes;
        std::vector<std::vector<PointF>> fills;
        for (int i = 0; i < n; ++i) {
            auto polys = svg::flatten(svg::parse(std::string(sh[i].d)));
            svg::scalePolylines(polys, s);
            std::vector<std::vector<PointF>>& sink = sh[i].filled ? fills : strokes;
            for (auto& pl : polys) sink.push_back(std::move(pl));
        }
        svg::strokeToFill(strokes, static_cast<float>(strokeQ) / 16.f, *out);
        // 实心图元（点位、焊点那种小圆点）不再描边，轮廓直接填
        for (const auto& pl : fills) {
            if (pl.size() < 3) continue;
            out->beginContour();
            for (const PointF& pt : pl) out->addPoint(pt.x, pt.y);
        }
    } else {
        const std::string d = pathOf(id);
        svg::Path p = svg::parse(d);
        auto polys = svg::flatten(p);
        svg::scalePolylines(polys, s);
        svg::strokeToFill(polys, static_cast<float>(strokeQ) / 16.f, *out);
    }

    // 居中：把几何包围盒的中心对齐到 sizePx 方框中心。
    // 不做这一步，图标会按 SVG 原始坐标落位（24 网格里的留白不对称时看起来偏），
    // 描边外扩还会让包围盒起点变成负值 —— 那正是"图标不居中"的根因。
    if (!fromGlyph && !gridAnchored(id)) {
    out->computeBounds(0);
    const Rect b = out->bounds;
    const float cx = static_cast<float>(sizePx) * 0.5f;
    out->translate(cx - (b.x + static_cast<float>(b.w) * 0.5f),
                   cx - (b.y + static_cast<float>(b.h) * 0.5f));
    }
    // 归一化后对外声明为整格：脏区与裁剪都按这个盒子算
    out->computeBounds(0);
    out->bounds = Rect(0, 0, sizePx, sizePx);

    c.emplace(key, out);
    return out;
}

PathRef iconFilledGeometry(IconId id, int sizePx) {
    if (id == IconId::None || sizePx <= 0) return PathRef();
    size_t regIdx = 0;
    if (regIndex(id, &regIdx)) {
        // 业务图标的实心几何：多段轮廓一次填，镂空靠绕向（光栅器按非零环绕收边）
        const uint64_t key = cacheKey(id, sizePx, 0xFFFF);
        auto& c = cache();
        auto it = c.find(key);
        if (it != c.end()) return it->second;
        std::vector<std::vector<PointF>> polys;
        flattenRegIcon(registry()[regIdx], sizePx, polys);
        auto out = std::make_shared<PathData>();
        for (const auto& poly : polys) {
            out->beginContour();
            for (const PointF& pt : poly) out->addPoint(pt.x, pt.y);
        }
        if (out->empty()) return PathRef();
        out->computeBounds(0);
        out->bounds = Rect(0, 0, sizePx, sizePx);
        c.emplace(key, out);
        return out;
    }
    glyphs::Glyph g;
    // PipeDraw 搬来的形状本来就是描边几何，没有"实心版本"，直接返回描边结果
    if (glyphOf(id, &g)) return iconGeometry(id, sizePx);
    // 和描边几何共用一张缓存表：strokeQ 用 0xFFFF 这个不可能出现的值当"实心"标记
    const uint64_t key = cacheKey(id, sizePx, 0xFFFF);
    auto& c = cache();
    auto it = c.find(key);
    if (it != c.end()) return it->second;

    const std::string d = pathOf(id);
    if (d.empty()) return PathRef();
    svg::Path p = svg::parse(d);
    auto polys = svg::flatten(p);
    const float s = static_cast<float>(sizePx) / 24.f;
    svg::scalePolylines(polys, s);

    auto out = std::make_shared<PathData>();
    for (const auto& poly : polys) {
        if (poly.size() < 3) continue;
        out->beginContour();
        for (const PointF& pt : poly) out->addPoint(pt.x, pt.y);
    }
    if (out->empty()) return PathRef();

    if (!gridAnchored(id)) {
        out->computeBounds(0);
        const Rect b = out->bounds;
        const float cx = static_cast<float>(sizePx) * 0.5f;
        out->translate(cx - (b.x + static_cast<float>(b.w) * 0.5f),
                       cx - (b.y + static_cast<float>(b.h) * 0.5f));
    }
    out->bounds = Rect(0, 0, sizePx, sizePx);

    c.emplace(key, out);
    return out;
}

int iconCacheSize() { return static_cast<int>(cache().size()); }
void clearIconCache() { cache().clear(); }

// ---------------------------------------------------------------- 外部图标集

IconId registerIcon(const char* const* paths, int count, float viewBox, bool filled) {
    if (!paths || count <= 0) return IconId::None;
    RegIcon ri;
    ri.viewBox = viewBox > 1.f ? viewBox : 24.f;
    ri.filled = filled;
    for (int i = 0; i < count; ++i) {
        if (paths[i] && paths[i][0]) ri.paths.emplace_back(paths[i]);
    }
    if (ri.paths.empty()) return IconId::None;
    registry().push_back(std::move(ri));
    return static_cast<IconId>(kRegBase + static_cast<int>(registry().size()) - 1);
}

IconId registerIcon(const char* path, float viewBox, bool filled) {
    return registerIcon(&path, 1, viewBox, filled);
}

bool iconIsFilled(IconId id) {
    size_t i = 0;
    return regIndex(id, &i) && registry()[i].filled;
}

int registeredIconCount() { return static_cast<int>(registry().size()); }

void clearRegisteredIcons() {
    registry().clear();
    clearIconCache();
}

void paintIcon(Canvas& c, IconId id, const Point& origin, int sizePx, const Color& color,
               float strokePx) {
    if (id == IconId::None || sizePx <= 0) return;
    // 两条路最后都是 fillPath：描边图标取几何时已经外扩成轮廓了
    const PathRef g = iconIsFilled(id) ? iconFilledGeometry(id, sizePx)
                                       : iconGeometry(id, sizePx, strokePx);
    if (!g || g->empty()) return;
    c.fillPath(g, origin, color);
}

// ---------------------------------------------------------------- Icon 控件

Icon::Icon(IconId id, Widget* parent) : Widget(parent), id_(id) { setCursor(CursorShape::Arrow); }

void Icon::setIcon(IconId id) {
    if (id_ == id) return;
    id_ = id;
    update();
}

void Icon::setColor(const Color& c) {
    color_ = c;
    hasColor_ = true;
    update();
}

void Icon::clearColor() {
    hasColor_ = false;
    update();
}

void Icon::setIconSize(int logicalPx) {
    if (size_ == logicalPx) return;
    size_ = logicalPx;
    updateGeometry();
    update();
}

Size Icon::sizeHint() const {
    const int px = size_ > 0 ? dp(size_) : dp(16);
    return Size(px, px);
}

void Icon::paint(Canvas& c) {
    if (id_ == IconId::None) return;
    const Rect r = rect();
    const int side = std::min(r.w, r.h);
    if (side <= 0) return;
    const int want = size_ > 0 ? dp(size_) : side;
    const int sizePx = std::max(1, std::min(want, side));   // 控件再小也不放大溢出
    const float strokePx = stroke_ * (static_cast<float>(sizePx) / 24.f);
    const PathRef g = iconGeometry(id_, sizePx, strokePx);
    if (!g) return;
    const Color color = hasColor_ ? color_ : (isEnabled() ? theme().textSecondary : theme().textDisabled);
    c.fillPath(g, Point((r.w - sizePx) / 2, (r.h - sizePx) / 2), color);
}

} // namespace nui