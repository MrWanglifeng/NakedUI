// NakedUI - T2：字形缓存预热的等价性验收
//
// 预热把 `GlyphAtlas::get()` 拆成两段：`rasterizeGlyph()`（纯计算，可并行）+
// `insertRaster()`（装图集，仅主线程）。拆完必须保证：
//   1. 两段串起来的结果与老的 get() 逐字段、逐字节相同（否则所有文字渲染都变了）；
//   2. rasterizeGlyph 在多个线程上并发跑，结果与单线程逐字节相同（否则并行会串字）；
//   3. 空字形（空格）两条路径记的 advance 也相同。
// 任何一条被破坏，这里的断言就会失败。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/font.h"
#include "platform/win32/win32_font_catalog.h"
#include "text/glyph_atlas.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

std::uint32_t decodeOne(const char* s) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    if (p[0] < 0x80) return p[0];
    if ((p[0] & 0xE0) == 0xC0 && p[1] != 0) return ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
    if ((p[0] & 0xF0) == 0xE0 && p[1] != 0 && p[2] != 0) {
        return ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
    }
    return p[0];
}

bool sameEntry(const GlyphAtlas::Entry* a, const GlyphAtlas::Entry* b) {
    if (!a || !b) return a == b;
    return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h && a->offsetX == b->offsetX &&
           a->offsetY == b->offsetY && a->advance == b->advance;
}

std::string entryText(const GlyphAtlas::Entry* e) {
    if (!e) return "(null)";
    char buf[160];
    std::snprintf(buf, sizeof buf, "x=%d y=%d w=%d h=%d off=(%d,%d) adv=%d", e->x, e->y, e->w, e->h, e->offsetX,
                  e->offsetY, e->advance);
    return buf;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    // 覆盖：中文（复杂轮廓 + 内孔）、极简笔画、拉丁、符号、空格（空字形）
    const char* samples[] = {"的", "一", "国", "永", "A", "g", "@", " "};

    struct Case {
        FontId font;
        GlyphId glyph;
        int phase;
        std::string tag;
    };
    std::vector<Case> cases;

    for (int pt : {12, 16, 24, 40}) {
        FontSpec spec;
        spec.family = "Microsoft YaHei";
        spec.pointSize = static_cast<float>(pt);
        Font font(spec, 1.f);
        if (!font.valid()) {
            check(false, "字体构建", "pt=" + std::to_string(pt));
            continue;
        }
        for (int phase = 0; phase < 4; ++phase) {
            for (const char* s : samples) {
                const std::uint32_t cp = decodeOne(s);
                const GlyphId gid = engine.glyph(font.id(), cp);
                if (gid == 0) continue;
                cases.push_back(Case{font.id(), gid, phase,
                                     "pt=" + std::to_string(pt) + " phase=" + std::to_string(phase) + " " + s});
            }
        }
    }
    check(!cases.empty(), "采样集非空", std::to_string(cases.size()) + " 例");

    // ---- 1. get() 与 rasterizeGlyph + insertRaster 等价 ----
    {
        size_t badEntry = 0, badPixels = 0;
        std::string firstBad;
        for (const Case& c : cases) {
            GlyphAtlas oldAtlas(1024);
            const GlyphAtlas::Entry* eOld = oldAtlas.get(c.font, c.glyph, c.phase);

            GlyphAtlas newAtlas(1024);
            GlyphAtlas::Raster r;
            GlyphAtlas::rasterizeGlyph(c.font, c.glyph, c.phase, r);
            const GlyphAtlas::Entry* eNew = newAtlas.insertRaster(c.font, c.glyph, c.phase, std::move(r));

            if (!sameEntry(eOld, eNew)) {
                if (badEntry == 0) firstBad = c.tag + " old{" + entryText(eOld) + "} new{" + entryText(eNew) + "}";
                ++badEntry;
            }
            if (oldAtlas.pixels() != newAtlas.pixels()) ++badPixels;
        }
        check(badEntry == 0, "Entry 逐字段一致", badEntry ? std::to_string(badEntry) + " 例不一致，首个：" + firstBad
                                                         : std::to_string(cases.size()) + " 例");
        check(badPixels == 0, "图集像素逐字节一致", std::to_string(badPixels) + " 例不一致");
    }

    // ---- 2. 并发 rasterizeGlyph 与单线程逐字节相同 ----
    {
        // 先按真实预取路径把 advance 填进引擎缓存：TtfFontEngine 的 advanceCache 是无锁 map，
        // 并行阶段必须只读。这一步同时验证了"预填后并发安全"这个前提。
        for (const Case& c : cases) engine.advance(c.font, c.glyph);

        std::vector<GlyphAtlas::Raster> single(cases.size());
        for (size_t i = 0; i < cases.size(); ++i) {
            GlyphAtlas::rasterizeGlyph(cases[i].font, cases[i].glyph, cases[i].phase, single[i]);
        }

        std::vector<GlyphAtlas::Raster> multi(cases.size());
        auto worker = [&](size_t begin, size_t step) {
            for (size_t i = begin; i < cases.size(); i += step) {
                GlyphAtlas::rasterizeGlyph(cases[i].font, cases[i].glyph, cases[i].phase, multi[i]);
            }
        };
        std::thread t1(worker, 1, 4);
        std::thread t2(worker, 2, 4);
        std::thread t3(worker, 3, 4);
        worker(0, 4);
        t1.join();
        t2.join();
        t3.join();

        size_t diff = 0;
        std::string firstBad;
        for (size_t i = 0; i < cases.size(); ++i) {
            const GlyphAtlas::Raster& a = single[i];
            const GlyphAtlas::Raster& b = multi[i];
            const bool same = a.w == b.w && a.h == b.h && a.offsetX == b.offsetX && a.offsetY == b.offsetY &&
                              a.advance == b.advance && a.blank == b.blank && a.mask == b.mask;
            if (!same) {
                if (diff == 0) firstBad = cases[i].tag;
                ++diff;
            }
        }
        check(diff == 0, "4 线程栅格化与单线程逐字节一致",
              diff ? std::to_string(diff) + " 例不一致，首个：" + firstBad : std::to_string(cases.size()) + " 例");
    }

    // ---- 3. 相位按 4 档取模（get 与 insertRaster 口径一致）----
    {
        GlyphAtlas a(1024), b(1024);
        GlyphId gid = 0;
        FontId fid = 0;
        for (const Case& c : cases) {
            if (c.phase == 1) {
                fid = c.font;
                gid = c.glyph;
                break;
            }
        }
        if (gid != 0) {
            const GlyphAtlas::Entry* e1 = a.get(fid, gid, 1);
            const GlyphAtlas::Entry* e5 = a.get(fid, gid, 5);  // 5 & 3 == 1
            check(sameEntry(e1, e5), "phase=5 等价于 phase=1", entryText(e5));

            GlyphAtlas::Raster r;
            GlyphAtlas::rasterizeGlyph(fid, gid, 5, r);
            const GlyphAtlas::Entry* e = b.insertRaster(fid, gid, 5, std::move(r));
            GlyphAtlas::Raster r1;
            GlyphAtlas::rasterizeGlyph(fid, gid, 1, r1);
            const GlyphAtlas::Entry* ref = b.insertRaster(fid, gid, 1, std::move(r1));
            check(sameEntry(e, ref), "insertRaster 同样按 4 档取模");
        }
    }

    // ---- 4. 预热后 get() 全部命中，不再产生新的驻留 ----
    {
        GlyphAtlas atlas(2048);
        for (const Case& c : cases) {
            GlyphAtlas::Raster r;
            GlyphAtlas::rasterizeGlyph(c.font, c.glyph, c.phase, r);
            atlas.insertRaster(c.font, c.glyph, c.phase, std::move(r));
        }
        const size_t before = atlas.residentGlyphs();
        const size_t repacksBefore = atlas.repacks();
        for (const Case& c : cases) {
            check(atlas.contains(c.font, c.glyph, c.phase), "预热后 contains 为真", c.tag);
            atlas.get(c.font, c.glyph, c.phase);  // 应全部命中
        }
        check(atlas.residentGlyphs() == before, "预热后 get 不新增驻留",
              std::to_string(before) + " -> " + std::to_string(atlas.residentGlyphs()));
        check(atlas.repacks() == repacksBefore, "预热后 get 不触发重打包");
    }

    std::printf("\n%s：%d 项失败\n", g_fails == 0 ? "全部通过" : "存在失败", g_fails);
    return g_fails;
}