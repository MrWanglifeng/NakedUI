// NakedFont 畸形字体健壮性测试
//
// 目标：任何输入都不崩、不死循环、不产出 NaN 坐标。
// 覆盖：细粒度截断、随机字节翻转、表目录破坏、numGlyphs 越界、loca 越界、
//       复合字形自引用、sbix strike 越界、COLR v1 记录数异常。
#include "nfont/face.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const char* name, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name, note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name, note.c_str());
    }
}

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n <= 0) return {};
    std::vector<uint8_t> buf(static_cast<size_t>(n));
    f.seekg(0, std::ios::beg);
    f.read(reinterpret_cast<char*>(buf.data()), n);
    return buf;
}

uint32_t lcg(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

uint16_t r16(const std::vector<uint8_t>& d, size_t o) {
    return uint16_t((uint16_t(d[o]) << 8) | d[o + 1]);
}
uint32_t r32(const std::vector<uint8_t>& d, size_t o) {
    return (uint32_t(d[o]) << 24) | (uint32_t(d[o + 1]) << 16) | (uint32_t(d[o + 2]) << 8) | d[o + 3];
}
void w16(std::vector<uint8_t>& d, size_t o, uint16_t v) {
    d[o] = uint8_t(v >> 8);
    d[o + 1] = uint8_t(v & 0xFF);
}
void w32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
    d[o] = uint8_t(v >> 24);
    d[o + 1] = uint8_t((v >> 16) & 0xFF);
    d[o + 2] = uint8_t((v >> 8) & 0xFF);
    d[o + 3] = uint8_t(v & 0xFF);
}

// 返回表在文件里的偏移（找不到返回 0）
size_t tableOffset(const std::vector<uint8_t>& d, const char tag[4]) {
    if (d.size() < 12) return 0;
    const uint16_t n = r16(d, 4);
    for (uint16_t i = 0; i < n; ++i) {
        const size_t rec = 12 + size_t(i) * 16;
        if (rec + 16 > d.size()) return 0;
        if (std::memcmp(d.data() + rec, tag, 4) == 0) return rec;
    }
    return 0;
}

bool finitePoints(const nfont::GlyphOutline& o) {
    for (const auto& c : o.contours) {
        for (const auto& p : c.vertices) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
        }
    }
    return true;
}

// 把能调的接口都调一遍：任何一个入口越界都会在这里暴露
bool poke(nfont::Face& f) {
    const auto m = f.metrics();
    if (m.unitsPerEm == 0 || m.unitsPerEm > 16384) return false;
    const uint16_t n = f.glyphCount();

    const uint32_t cps[] = {'A', 0x4E2D, 0x1F600, 0x2026};
    for (uint32_t cp : cps) {
        const uint16_t g = f.glyphIndex(cp);
        if (g >= n) continue;
        (void)f.advanceWidth(g);
        nfont::GlyphOutline o;
        if (!f.outline(g, o)) continue;
        if (!finitePoints(o)) return false;
    }

    if (n > 0) {
        const uint16_t gids[] = {0, 1, 2, uint16_t(n / 2), uint16_t(n - 1)};
        for (uint16_t g : gids) {
            if (g >= n) continue;
            nfont::GlyphOutline o;
            (void)f.outline(g, o);
            if (!finitePoints(o)) return false;
            (void)f.advanceWidth(g);
            (void)f.kerning(g, 0);
            nfont::PaintNode pn;
            (void)f.colorPaint(g, pn, nullptr);
            nfont::BitmapGlyph bm;
            (void)f.bitmapGlyph(g, 16, bm, nullptr);
        }
    }
    (void)f.family();
    (void)f.hasKerning();
    (void)f.variationInstanceCount();
    return true;
}

struct Case {
    int total = 0;
    int finite = 0;
};

} // namespace

int main() {
    const std::string root = ".";
    const std::string calibri = "C:\\Windows\\Fonts\\calibri.ttf";
    const std::vector<uint8_t> base = readFile(calibri);
    check(!base.empty(), "读取 Calibri 作为变异基线");

    // ---- [1] 128 档截断 ----
    std::printf("\n[1] 128 档截断\n");
    {
        Case c;
        const int steps = 128;
        for (int i = 1; i <= steps; ++i) {
            std::vector<uint8_t> cut(base.begin(),
                                     base.begin() + static_cast<std::ptrdiff_t>(base.size() * size_t(i) / steps));
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadMemory(std::move(cut), 0, &e, nullptr);
            ++c.total;
            if (f) {
                if (poke(*f)) ++c.finite;
            } else {
                ++c.finite;  // 明确失败也算安全
            }
        }
        check(c.finite == c.total, "128 档截断全部安全", std::to_string(c.finite) + "/" + std::to_string(c.total));
    }

    // ---- [2] 随机字节翻转 800 次 ----
    std::printf("\n[2] 随机字节翻转\n");
    {
        Case c;
        uint32_t seed = 0xC0FFEEu;
        const int iters = 800;
        for (int it = 0; it < iters; ++it) {
            std::vector<uint8_t> m = base;
            const int flips = 1 + int(lcg(seed) % 16);
            for (int k = 0; k < flips && !m.empty(); ++k) {
                m[lcg(seed) % m.size()] = uint8_t(lcg(seed) & 0xFF);
            }
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
            ++c.total;
            if (!f || poke(*f)) ++c.finite;
        }
        check(c.finite == c.total, "800 次变异全部安全", std::to_string(c.finite) + "/" + std::to_string(c.total));
    }

    // ---- [3] 表目录破坏 ----
    std::printf("\n[3] 表目录破坏\n");
    {
        const char* tags[] = {"glyf", "loca", "head", "maxp", "COLR", "sbix"};
        int safe = 0;
        int total = 0;
        for (const char* tag : tags) {
            const size_t rec = tableOffset(base, tag);
            if (rec == 0) continue;
            for (int mode = 0; mode < 3; ++mode) {
                std::vector<uint8_t> m = base;
                if (mode == 0) {
                    w32(m, rec + 8, 0xFFFFFFF0u);          // offset 越界
                } else if (mode == 1) {
                    w32(m, rec + 12, 0xFFFFFFFFu);         // length 越界
                } else {
                    w32(m, rec + 8, 0u);                   // offset 归零（指向 sfnt 头）
                }
                nfont::Error e = nfont::Error::Ok;
                auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
                ++total;
                if (!f || poke(*f)) ++safe;
            }
        }
        check(safe == total && total >= 6, "表目录破坏全部安全",
              std::to_string(safe) + "/" + std::to_string(total));
    }

    // ---- [4] maxp numGlyphs 巨量 / sfnt numTables 巨量 ----
    std::printf("\n[4] 结构字段越界\n");
    {
        int safe = 0;
        int total = 0;
        // numGlyphs = 0xFFFF
        if (const size_t rec = tableOffset(base, "maxp")) {
            std::vector<uint8_t> m = base;
            w16(m, r32(m, rec + 8) + 4, 0xFFFF);
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
            ++total;
            if (!f || poke(*f)) ++safe;
        }
        // numTables = 0xFFFF
        {
            std::vector<uint8_t> m = base;
            w16(m, 4, 0xFFFF);
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
            ++total;
            if (!f || poke(*f)) ++safe;
        }
        // 所有表 tag 改成 0：等于"没有任何已知表"
        {
            std::vector<uint8_t> m = base;
            const uint16_t n = r16(m, 4);
            for (uint16_t i = 0; i < n; ++i) {
                const size_t rec = 12 + size_t(i) * 16;
                if (rec + 16 <= m.size()) std::memset(m.data() + rec, 0, 4);
            }
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
            ++total;
            if (!f || poke(*f)) ++safe;
        }
        check(safe == total, "numGlyphs/numTables/tag 破坏全部安全",
              std::to_string(safe) + "/" + std::to_string(total));
    }

    // ---- [5] loca 越界 ----
    std::printf("\n[5] loca 越界\n");
    {
        const std::string p = "_badloca.ttf";
        if (fs::exists(p)) {
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadFile(p, 0, &e, nullptr);
            bool ok = true;
            if (f) ok = poke(*f);
            check(ok, "loca 偏移越界不崩", f ? "可加载" : "拒绝加载");
        } else {
            std::printf("  [SKIP] 缺 _badloca.ttf\n");
        }
    }

    // ---- [6] 复合字形自引用 ----
    std::printf("\n[6] 复合字形自引用\n");
    {
        const std::string p = "_cycle.ttf";
        if (fs::exists(p)) {
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadFile(p, 0, &e, nullptr);
            check(f != nullptr, "自引用字体可加载", f ? "" : "（被拒绝也算安全）");
            bool safe = true;
            if (f) {
                nfont::GlyphOutline o;
                (void)f->outline(5, o);   // Agrave 引用自己
                safe = finitePoints(o) && o.contours.size() < 100000;
                safe = safe && poke(*f);
            }
            check(safe, "自引用递归被深度限制拦住");
        } else {
            std::printf("  [SKIP] 缺 _cycle.ttf\n");
        }
    }

    // ---- [7] sbix strike 数越界 ----
    std::printf("\n[7] sbix 破坏\n");
    {
        const std::vector<uint8_t> s = readFile("_sbix.ttf");
        if (!s.empty()) {
            int safe = 0;
            int total = 0;
            const size_t rec = tableOffset(s, "sbix");
            for (int mode = 0; mode < 3; ++mode) {
                std::vector<uint8_t> m = s;
                const size_t off = r32(m, rec + 8);
                if (mode == 0) {
                    w32(m, off + 4, 0xFFFF);        // strike 数
                } else if (mode == 1) {
                    w32(m, off + 8, 0xFFFFFFF0u);   // strike 偏移
                } else {
                    w32(m, off + 20, 0xFFFFFFFFu);  // glyph 数据偏移
                }
                nfont::Error e = nfont::Error::Ok;
                auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
                ++total;
                if (!f || poke(*f)) ++safe;
            }
            check(safe == total, "sbix 破坏全部安全", std::to_string(safe) + "/" + std::to_string(total));
        } else {
            std::printf("  [SKIP] 缺 _sbix.ttf\n");
        }
    }

    // ---- [8] COLR v1 记录数异常 ----
    std::printf("\n[8] COLR v1 记录数异常\n");
    {
        const std::vector<uint8_t> emoji = readFile("C:\\Windows\\Fonts\\seguiemj.ttf");
        if (!emoji.empty()) {
            const size_t rec = tableOffset(emoji, "COLR");
            std::vector<uint8_t> m = emoji;
            const size_t colr = r32(m, rec + 8);
            const uint32_t bl = colr + r32(m, colr + 14);
            w32(m, bl, 0x00FFFFFFu);   // 记录数写成 1600 万
            nfont::Error e = nfont::Error::Ok;
            auto f = nfont::Face::loadMemory(std::move(m), 0, &e, nullptr);
            bool safe = true;
            if (f) {
                nfont::PaintNode pn;
                safe = !f->colorPaint(139, pn, nullptr) || pn.kind != nfont::PaintKind::Layers;
                safe = safe && poke(*f);
            }
            check(safe, "COLR 记录数异常时安全拒绝");
        } else {
            std::printf("  [SKIP] 没有 seguiemj\n");
        }
    }

    std::printf("\n==============\nPASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}