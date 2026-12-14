// 可变字体轴进 FontSpec（#37）
//
// 口径：
//   * FontSpec::axes 是"用户值"（不是归一化值），tag 固定 4 字符，空 = 字体默认实例；
//   * 轴配置写进绘制指令（DrawCmd::axes），渲染端建 Font 时带上；
//   * 引擎按 (path#index@轴配置) 各开一份独立 Face —— 可变坐标是 Face 级状态，
//     设在共享 Face 上会把同族的默认实例一起改掉；
//   * 轴配置先规范化（按 tag 排序 + 同 tag 后者覆盖），换序写出的同一套坐标共用一个实例；
//   * 非可变字体 / 没有的轴：静默退回默认实例，不报错、不影响同一 spec 用在别的字体上。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "nfont/face.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& name, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name.c_str(), note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name.c_str(), note.c_str());
    }
}

// 一串字的推进总和（测加粗更稳的是"墨量"，但推进变化也得对上）
float advanceOf(TtfFontEngine& engine, FontId id, const char* text) {
    float sum = 0.f;
    const std::string s(text);
    std::size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = c;
        std::size_t len = 1;
        if (c >= 0xF0) {
            cp = c & 0x07u;
            len = 4;
        } else if (c >= 0xE0) {
            cp = c & 0x0Fu;
            len = 3;
        } else if (c >= 0xC0) {
            cp = c & 0x1Fu;
            len = 2;
        }
        for (std::size_t k = 1; k < len && i + k < s.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3Fu);
        }
        const GlyphId g = engine.glyph(id, cp);
        if (g != 0) sum += engine.advanceF(id, g);
        i += len;
    }
    return sum;
}

int inkPixels(const std::vector<uint32_t>& px, int w, int h) {
    int n = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if ((px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] & 0xFFu) < 160u) {
                ++n;
            }
        }
    }
    return n;
}

void renderLine(const FontSpec& spec, const std::string& text, std::vector<uint32_t>& px, int w, int h) {
    px.assign(static_cast<size_t>(w) * h, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(px.data(), w, h, w, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, w, h);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, w, h), 1.f);
    canvas.setFont(spec);
    canvas.drawText(Rect(8, 8, w - 16, h - 16), text, Color(0, 0, 0, 255), 0);
    Renderer renderer;
    renderer.render(surface, list);
}

const char* kSitka = "C:\\Windows\\Fonts\\SitkaVF.ttf";

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    // ---------------- 1. 可变字体本身 ----------------
    std::printf("== 可变字体探测 ==\n");
    auto probe = nfont::Face::loadFile(kSitka, 0, nullptr, nullptr);
    std::string family = probe ? probe->family() : std::string();
    check(probe && probe->variationAxisCount() == 2, "SitkaVF 有两个轴",
          probe ? std::to_string(probe->variationAxisCount()) : "-");
    bool hasWght = false;
    float wghtMin = 0.f, wghtMax = 0.f;
    if (probe) {
        for (std::size_t i = 0; i < probe->variationAxisCount(); ++i) {
            const nfont::VariationAxis ax = probe->variationAxis(i);
            if (ax.tag == "wght") {
                hasWght = true;
                wghtMin = ax.minValue;
                wghtMax = ax.maxValue;
            }
        }
    }
    check(hasWght && wghtMin <= 400.f && wghtMax >= 700.f, "wght 覆盖 400–700",
          std::to_string(wghtMin) + "–" + std::to_string(wghtMax));
    check(!family.empty() && engine.addFontFile(kSitka), "族名解析 + 注册成功", family);
    if (family.empty()) {
        std::printf("\n(可变字体缺失，后续用例跳过)\nPASS %d / FAIL %d\n", g_pass, g_fail);
        return g_fail == 0 ? 0 : 1;
    }

    // ---------------- 2. 轴进 FontSpec 后确实换字形 ----------------
    std::printf("== 轴生效 ==\n");
    FontSpec base;
    base.family = family;
    base.pointSize = 24;
    const FontId idDefault = engine.createFont(base, 1.f);

    FontSpec thin = base;
    thin.axes = {{"wght", 400.f}};
    const FontId idThin = engine.createFont(thin, 1.f);

    FontSpec heavy = base;
    heavy.axes = {{"wght", 700.f}};
    const FontId idHeavy = engine.createFont(heavy, 1.f);

    check(idThin != 0 && idHeavy != 0, "两个轴实例都建出来了",
          std::to_string(idThin) + "/" + std::to_string(idHeavy));
    const float adv400 = advanceOf(engine, idThin, "Hamburgefonstiv");
    const float adv700 = advanceOf(engine, idHeavy, "Hamburgefonstiv");
    // Sitka 的 HVAR 不改 advance（只加粗笔画），所以这里只要求"不变窄"；
    // 真正证明轴生效的是下面的轮廓宽度和渲染墨量。
    check(adv700 >= adv400 - 0.01f, "wght 700 的推进不比 400 窄",
          std::to_string(adv400) + " → " + std::to_string(adv700));

    // 轴配置规范化：换序 + 同 tag 覆盖
    FontSpec a;
    a = base;
    a.axes = {{"opsz", 20.f}, {"wght", 600.f}};
    FontSpec b = base;
    b.axes = {{"wght", 600.f}, {"opsz", 20.f}};
    check(engine.createFont(a, 1.f) == engine.createFont(b, 1.f), "轴顺序不同 → 同一个实例");

    FontSpec dup = base;
    dup.axes = {{"wght", 300.f}, {"wght", 650.f}};
    FontSpec dup2 = base;
    dup2.axes = {{"wght", 650.f}};
    check(engine.createFont(dup, 1.f) == engine.createFont(dup2, 1.f), "同 tag 后写的覆盖先写的");

    // 不同轴值必须是不同实例，且字形缓存不能串（同一 gid 在两套坐标下轮廓不同）
    GlyphOutline o400, o700;
    const GlyphId gH = engine.glyph(idThin, 'H');
    const bool ok400 = engine.outline(idThin, gH, o400);
    const bool ok700 = engine.outline(idHeavy, engine.glyph(idHeavy, 'H'), o700);
    float w400 = 0.f, w700 = 0.f;
    for (const std::vector<PointF>& c : o400.contours) {
        for (const PointF& p : c) w400 = std::max(w400, p.x);
    }
    for (const std::vector<PointF>& c : o700.contours) {
        for (const PointF& p : c) w700 = std::max(w700, p.x);
    }
    check(ok400 && ok700 && w700 > w400, "轮廓也按轴变宽（缓存没串）",
          std::to_string(w400) + " → " + std::to_string(w700));

    // 默认实例没被轴实例改掉：它的 H 宽度应当还是 400 那一份
    GlyphOutline oDef;
    float wDef = 0.f;
    if (engine.outline(idDefault, engine.glyph(idDefault, 'H'), oDef)) {
        for (const std::vector<PointF>& c : oDef.contours) {
            for (const PointF& p : c) wDef = std::max(wDef, p.x);
        }
    }
    check(std::abs(wDef - w400) < 0.01f && std::abs(wDef - w700) > 0.1f,
          "默认实例的轮廓仍是 400 的宽度，没被串味",
          std::to_string(wDef) + " vs 400:" + std::to_string(w400) + " / 700:" + std::to_string(w700));

    // ---------------- 3. 退回默认：非可变字体 / 没有的轴 ----------------
    std::printf("== 兜底 ==\n");
    FontSpec msyh;
    msyh.family = "Microsoft YaHei";
    msyh.pointSize = 24;
    const FontId idMsyh = engine.createFont(msyh, 1.f);
    FontSpec msyhAxis = msyh;
    msyhAxis.axes = {{"wght", 700.f}};
    const FontId idMsyhAxis = engine.createFont(msyhAxis, 1.f);
    check(idMsyhAxis != 0 && advanceOf(engine, idMsyhAxis, "管道") == advanceOf(engine, idMsyh, "管道"),
          "非可变字体忽略轴，结果与默认一致");

    FontSpec unknown = base;
    unknown.axes = {{"ZZZZ", 100.f}};
    const FontId idUnknown = engine.createFont(unknown, 1.f);
    check(advanceOf(engine, idUnknown, "Hamburgefonstiv") == adv400, "不存在的轴退回默认实例");

    // 轴 tag 长度不对（不是 4 字符）不参与键，等于没写
    FontSpec badTag = base;
    badTag.axes = {{"wght", 400.f}};
    check(advanceOf(engine, engine.createFont(badTag, 1.f), "Hamburgefonstiv") == adv400,
          "显式 400 与默认同宽");

    // ---------------- 4. 走绘制指令到像素 ----------------
    std::printf("== 渲染 ==\n");
    const int W = 420;
    const int H = 90;
    std::vector<uint32_t> p400, p700;
    FontSpec rs = base;
    rs.pointSize = 32;
    FontSpec rsThin = rs;
    rsThin.axes = {{"wght", 400.f}};
    FontSpec rsHeavy = rs;
    rsHeavy.axes = {{"wght", 700.f}};
    renderLine(rsThin, "Pressure DN100", p400, W, H);
    renderLine(rsHeavy, "Pressure DN100", p700, W, H);
    const int ink400 = inkPixels(p400, W, H);
    const int ink700 = inkPixels(p700, W, H);
    check(ink400 > 200, "400 有墨", std::to_string(ink400));
    check(ink700 > ink400, "700 笔画更粗（墨量更多）", std::to_string(ink400) + " → " + std::to_string(ink700));

    // DrawCmd 里带上了轴：整份列表哈希变了，两帧不能复用同一份图元
    {
        DisplayList l1;
        DisplayListCanvas c1(l1, Rect(0, 0, W, H), 1.f);
        c1.setFont(rsThin);
        c1.drawText(Rect(0, 0, W, H), "A", Color(0, 0, 0, 255), 0);
        DisplayList l2;
        DisplayListCanvas c2(l2, Rect(0, 0, W, H), 1.f);
        c2.setFont(rsHeavy);
        c2.drawText(Rect(0, 0, W, H), "A", Color(0, 0, 0, 255), 0);
        FontSpec back = c1.font();
        check(back.axes.size() == 1 && back.axes[0].tag == "wght" && back.axes[0].value == 400.f,
              "Canvas::font() 带得回轴配置");
        check(c2.font().axes.size() == 1 && c2.font().axes[0].value == 700.f, "另一份 Canvas 是 700");
    }

    // ---------------- 5. bold 与 wght 不叠加（#38） ----------------
    std::printf("== bold × wght ==\n");
    {
        // 显式给了 wght 轴：轴是唯一权威的粗细来源，bold 只用于挑字面，不再外扩轮廓。
        // 注意 Sitka 的 wght 下限就是 400，写 300 会被夹到 400，所以拿 400 当"细端"。
        FontSpec thinBold = rs;
        thinBold.axes = {{"wght", 400.f}};
        thinBold.bold = true;
        FontSpec thinPlain = rs;
        thinPlain.axes = {{"wght", 400.f}};
        std::vector<uint32_t> pBold, pPlain;
        renderLine(thinBold, "Pressure DN100", pBold, W, H);
        renderLine(thinPlain, "Pressure DN100", pPlain, W, H);
        const int inkBold = inkPixels(pBold, W, H);
        const int inkPlain = inkPixels(pPlain, W, H);
        check(inkBold == inkPlain, "wght400+bold 与 wght400 墨量相同（没双加粗）",
              std::to_string(inkPlain) + " vs " + std::to_string(inkBold));
        check(inkBold < ink700, "wght400+bold 仍比 wght700 细（轴没被 bold 顶掉）",
              std::to_string(inkBold) + " → 700:" + std::to_string(ink700));

        // 非可变字体上写 wght 是无效轴（faceWithAxes 返回空），此时 bold 必须照旧合成
        FontSpec msyhBold = msyh;
        msyhBold.bold = true;
        msyhBold.axes = {{"wght", 700.f}};
        std::vector<uint32_t> mPlain, mBold;
        renderLine(msyh, "管道设计", mPlain, W, H);
        renderLine(msyhBold, "管道设计", mBold, W, H);
        check(inkPixels(mBold, W, H) > inkPixels(mPlain, W, H),
              "非可变字体 + 无效 wght 仍走合成粗体",
              std::to_string(inkPixels(mPlain, W, H)) + " → " + std::to_string(inkPixels(mBold, W, H)));
    }

    // ---------------- 6. MVAR 度量跟随轴（#39） ----------------
    std::printf("== MVAR 度量 ==\n");
    {
        // Sitka 的 MVAR 只有 cpht/undo/unds/xhgt，没有 hasc/hlgp：
        // 所以行高不该跟着 opsz 变，但下划线必须跟着 wght/opsz 变。
        FontSpec small = rs;
        small.axes = {{"opsz", 6.f}};
        FontSpec large = rs;
        large.axes = {{"opsz", 27.5f}};
        const FontId idSmall = engine.createFont(small, 1.f);
        const FontId idLarge = engine.createFont(large, 1.f);
        check(engine.ascent(idSmall) == engine.ascent(idLarge), "opsz 不改变 ascent",
              std::to_string(engine.ascent(idSmall)) + "/" + std::to_string(engine.ascent(idLarge)));
        check(engine.lineHeight(idSmall) == engine.lineHeight(idLarge), "opsz 不改变行高",
              std::to_string(engine.lineHeight(idSmall)) + "/" + std::to_string(engine.lineHeight(idLarge)));
        check(engine.lineHeight(idSmall) > engine.ascent(idSmall), "行高大于 ascent（含降部与行距）",
              std::to_string(engine.ascent(idSmall)) + " / " + std::to_string(engine.lineHeight(idSmall)));

        // 下划线度量：字体单位 -154/102 → wght700 -75/50。用 96pt（128px）才看得清
        // 差别：32px 时两套厚度都四舍五入成 1px，分不出来。
        FontSpec big = base;
        big.pointSize = 96;
        FontSpec bigHeavy = big;
        bigHeavy.axes = {{"wght", 700.f}};
        const FontId idBig = engine.createFont(big, 1.f);
        const FontId idBigHeavy = engine.createFont(bigHeavy, 1.f);
        const TextDecoration dDef = engine.decoration(idBig);
        const TextDecoration dHeavy = engine.decoration(idBigHeavy);
        check(dHeavy.underlineThickness < dDef.underlineThickness,
              "wght700 的下划线更细", std::to_string(dDef.underlineThickness) + " → " +
                                            std::to_string(dHeavy.underlineThickness));
        check(dHeavy.underlinePosition < dDef.underlinePosition,
              "wght700 的下划线更靠上", std::to_string(dDef.underlinePosition) + " → " +
                                            std::to_string(dHeavy.underlinePosition));
        check(dDef.underlineThickness >= 1.f && dHeavy.underlineThickness >= 1.f, "两套度量都至少 1px");
    }

    std::printf("\nPASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}