// 竖排：vhea/vmtx/VORG 度量 + vert/vrt2 字形替换
// 目标：竖排落笔所需的三个量（字高推进、垂直原点、顶部边距）都能取到，
// 标点在竖排下换成竖排专用字形（、。，（）等），并且缺表字体有确定兜底。
#include <nfont/face.h>
#include <nfont/shape.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const char* what) {
    if (ok) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  失败：%s\n", what);
    }
}

const char* kFonts[] = {"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\simsun.ttc",
                        "C:\\Windows\\Fonts\\arial.ttf", "C:\\Windows\\Fonts\\seguiemj.ttf"};

std::unique_ptr<nfont::Face> openFirst() {
    for (const char* p : kFonts) {
        nfont::Error err = nfont::Error::Ok;
        std::string detail;
        std::unique_ptr<nfont::Face> f = nfont::Face::loadFile(p, 0, &err, &detail);
        if (f) return f;
    }
    return nullptr;
}

uint16_t shapeOne(const nfont::Face& f, uint32_t cp) {
    nfont::ShapeOptions opt;
    opt.vertical = true;
    nfont::ShapeResult r;
    const std::vector<uint32_t> cps{cp};
    if (!nfont::shape(f, cps, opt, r) || r.glyphs.empty()) return 0;
    return r.glyphs[0].gid;
}

} // namespace

int main() {
    std::unique_ptr<nfont::Face> face = openFirst();
    if (!face) {
        std::printf("SKIP：找不到可用的 CJK 测试字体\n");
        return 0;
    }

    const nfont::Metrics& m = face->metrics();
    std::printf("字体：%s  upem=%u  hasVertical=%d  vAsc=%d vDesc=%d\n", face->family().c_str(),
                static_cast<unsigned>(m.unitsPerEm), m.hasVerticalMetrics ? 1 : 0, m.vertAscender,
                m.vertDescender);

    // 1) 度量兜底：任何字体都必须给出正的推进高度和一个可用的垂直原点
    const uint16_t gidCjk = face->glyphIndex(0x4E2D);  // 中
    check(gidCjk != 0, "CJK 字体能映射到『中』");
    const uint16_t ah = face->advanceHeight(gidCjk);
    check(ah > 0, "advanceHeight 为正");
    check(face->verticalOriginY(gidCjk) > 0, "verticalOriginY > 0");
    std::printf("中：gid=%u advH=%u tsb=%d vorgY=%d\n", static_cast<unsigned>(gidCjk), static_cast<unsigned>(ah),
                face->topSideBearing(gidCjk), face->verticalOriginY(gidCjk));

    // 2) 竖排字身一般等于 em（CJK 方块字），允许 ±5% 的出入
    if (m.hasVerticalMetrics) {
        const int diff = static_cast<int>(ah) - static_cast<int>(m.unitsPerEm);
        check(diff > -static_cast<int>(m.unitsPerEm) / 20 && diff < static_cast<int>(m.unitsPerEm) / 20,
              "CJK 竖排推进≈em");
        check(m.vertAscender > 0 && m.vertDescender <= 0, "vhea ascender 正 / descender 非正");
    } else {
        // 没有 vhea：兜底必须落在 (0, 2*em] 里，不能是 0 让字叠在一起
        check(ah > 0 && ah <= 2 * m.unitsPerEm, "无 vhea 时兜底推进合理");
    }

    // 3) vert/vrt2：中文标点在竖排下应换成竖排字形（不同 gid）
    const uint32_t puncts[] = {0x3001, 0x3002, 0xFF0C, 0xFF08, 0x300A};  // 、。，（）《
    int swapped = 0;
    for (uint32_t cp : puncts) {
        const uint16_t h = face->glyphIndex(cp);
        const uint16_t v = shapeOne(*face, cp);
        if (h != 0 && v != 0 && v != h) ++swapped;
    }
    std::printf("竖排标点替换：%d / 5\n", swapped);
    check(swapped >= 1, "至少一种标点在竖排下换成竖排字形");

    // 4) 竖排整形不能破坏字形数：两个 CJK 字符进、两个字形出
    nfont::ShapeOptions opt;
    opt.vertical = true;
    nfont::ShapeResult r;
    const bool ok = nfont::shape(*face, std::vector<uint32_t>{0x4E2D, 0x6587}, opt, r);
    check(ok && r.glyphs.size() == 2, "两个 CJK 字符整形后仍是两个字形");

    // 5) 横排与竖排的推进口径互相独立：advW 与 advH 都为正
    const uint16_t gw = face->advanceWidth(gidCjk);
    check(gw > 0 && ah > 0, "横排 advW 与竖排 advH 都为正");

    // 6) 没有 vhea 的西文字体（arial）必须落到兜底，且兜底高度 = ascender - descender
    {
        nfont::Error err = nfont::Error::Ok;
        std::string detail;
        std::unique_ptr<nfont::Face> a = nfont::Face::loadFile("C:\\Windows\\Fonts\\arial.ttf", 0, &err, &detail);
        if (a) {
            const nfont::Metrics& ma = a->metrics();
            const uint16_t ga = a->glyphIndex(0x41);  // A
            const int expect = static_cast<int>(ma.ascender) - static_cast<int>(ma.descender);
            std::printf("arial：hasVertical=%d advH(A)=%u 期望兜底=%d\n", ma.hasVerticalMetrics ? 1 : 0,
                        static_cast<unsigned>(a->advanceHeight(ga)), expect);
            check(!ma.hasVerticalMetrics, "arial 没有 vhea");
            check(a->advanceHeight(ga) == static_cast<uint16_t>(expect), "无 vmtx 时推进= ascender-descender");
            check(a->verticalOriginY(ga) == ma.ascender, "无 VORG 时垂直原点= ascender");
        }
    }

    std::printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}