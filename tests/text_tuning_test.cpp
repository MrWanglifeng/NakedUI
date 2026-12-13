// 小字灰度渲染微调的单测：覆盖率 gamma 与竖笔对齐
#include "../src/raster/rasterizer.h"
#include "../src/raster/text_tuning.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const char* name, const char* note = "") {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name, note);
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name, note);
    }
}

nui::Contours rectContour(float x0, float y0, float x1, float y1) {
    nui::Contours cs(1);
    auto& c = cs[0];
    c.push_back({x0, y0});
    c.push_back({x1, y0});
    c.push_back({x1, y1});
    c.push_back({x0, y1});
    return cs;
}

float contourWidth(const nui::Contours& cs) {
    float lo = 1e9f;
    float hi = -1e9f;
    for (const auto& c : cs) {
        for (const auto& p : c) {
            lo = std::min(lo, p.x);
            hi = std::max(hi, p.x);
        }
    }
    return hi - lo;
}

uint8_t maxCoverage(const std::vector<uint8_t>& m) {
    uint8_t m0 = 0;
    for (uint8_t v : m) m0 = std::max(m0, v);
    return m0;
}

} // namespace

int main() {
    // ---- 覆盖率 gamma ----
    nui::TextTuning def = nui::textTuning();
    def.stemAlign = false;
    nui::setTextTuning(def);

    const uint8_t* lut = nui::coverageLut();
    check(lut[0] == 0 && lut[255] == 255, "LUT 端点保持 0 / 255");
    bool mono = true;
    for (int i = 1; i < 256; ++i) {
        if (lut[i] < lut[i - 1]) mono = false;
    }
    check(mono, "LUT 单调不减");
    check(lut[128] > 128, "gamma<1 抬高中调（字更实）",
          (std::to_string(lut[128]) + " vs 128").c_str());

    nui::TextTuning g1;
    g1.coverageGamma = 1.f;
    g1.stemAlign = false;
    nui::setTextTuning(g1);
    check(nui::coverageLut()[128] == 128, "gamma=1 时 LUT 为恒等");
    nui::TextTuning g2;
    g2.coverageGamma = 1.5f;
    g2.stemAlign = false;
    nui::setTextTuning(g2);
    check(nui::coverageLut()[128] < 128, "gamma>1 压低中调（字更细）");

    // ---- 竖笔吸附 ----
    def.stemAlign = true;
    def.stemSnapLimit = 0.35f;
    nui::setTextTuning(def);

    nui::Contours thin = rectContour(10.30f, 0.f, 11.36f, 12.f);
    const float w0 = contourWidth(thin);
    nui::alignVerticalStems(thin, 1.f);
    const float w1 = contourWidth(thin);
    check(std::abs(w0 - w1) < 0.01f, "吸附保持笔画宽度", (std::to_string(w0) + " -> " + std::to_string(w1)).c_str());
    float left = 1e9f;
    for (const auto& c : thin) {
        for (const auto& p : c) left = std::min(left, p.x);
    }
    check(std::abs(left - 10.f) < 0.01f, "左边落到整数像素", std::to_string(left).c_str());

    nui::Contours wide = rectContour(10.30f, 0.f, 13.30f, 12.f);
    const float wideBefore = contourWidth(wide);
    nui::alignVerticalStems(wide, 1.f);
    bool unchanged = true;
    for (const auto& c : wide) {
        for (const auto& p : c) {
            if (std::abs(p.x - 10.30f) > 1e-3f && std::abs(p.x - 13.30f) > 1e-3f) unchanged = false;
        }
    }
    check(unchanged && std::abs(contourWidth(wide) - wideBefore) < 1e-3f, "粗笔画（>2px）不动");

    nui::Contours far = rectContour(10.60f, 0.f, 11.60f, 12.f);
    float minX = 1e9f;
    for (const auto& c : far) {
        for (const auto& p : c) minX = std::min(minX, p.x);
    }
    // 10.60 距整数 0.40 > 0.35 上限：不应吸附
    nui::alignVerticalStems(far, 1.f);
    float minX2 = 1e9f;
    for (const auto& c : far) {
        for (const auto& p : c) minX2 = std::min(minX2, p.x);
    }
    check(std::abs(minX2 - minX) < 1e-3f, "超出位移上限不吸附");

    // ---- 端到端：细竖条栅格化后是否变实 ----
    {
        nui::TextTuning off;
        off.stemAlign = false;
        off.coverageGamma = 1.f;
        nui::setTextTuning(off);
        nui::Contours raw = rectContour(2.30f, 1.f, 3.36f, 9.f);
        std::vector<uint8_t> before;
        nui::Rasterizer::coverage(raw, 6, 10, before);

        nui::TextTuning on;
        on.stemAlign = true;
        on.coverageGamma = 1.f;
        nui::setTextTuning(on);
        nui::Contours snapped = rectContour(2.30f, 1.f, 3.36f, 9.f);
        nui::alignVerticalStems(snapped, 1.f);
        std::vector<uint8_t> after;
        nui::Rasterizer::coverage(snapped, 6, 10, after);
        check(maxCoverage(before) < 250, "未吸附时最黑像素不是满覆盖",
              std::to_string(maxCoverage(before)).c_str());
        check(maxCoverage(after) == 255, "吸附后竖笔有一列满覆盖",
              std::to_string(maxCoverage(after)).c_str());
    }

    // ---- 横笔吸附 ----
    {
        nui::TextTuning ht;
        ht.stemAlign = true;
        ht.hStemAlign = true;
        ht.stemSnapLimit = 0.35f;
        nui::setTextTuning(ht);

        nui::Contours bar = rectContour(0.f, 3.30f, 12.f, 4.55f);   // 1.25px 高的横画
        float top0 = 1e9f, bot0 = -1e9f;
        for (const auto& c : bar) {
            for (const auto& p : c) {
                top0 = std::min(top0, p.y);
                bot0 = std::max(bot0, p.y);
            }
        }
        nui::alignHorizontalStems(bar, 1.f);
        float top1 = 1e9f, bot1 = -1e9f;
        for (const auto& c : bar) {
            for (const auto& p : c) {
                top1 = std::min(top1, p.y);
                bot1 = std::max(bot1, p.y);
            }
        }
        check(std::abs((bot1 - top1) - (bot0 - top0)) < 0.01f, "横笔吸附保持笔画厚度",
              (std::to_string(bot0 - top0) + " -> " + std::to_string(bot1 - top1)).c_str());
        check(std::abs(top1 - std::round(top1)) < 0.01f || std::abs(bot1 - std::round(bot1)) < 0.01f,
              "横笔一侧落到整数像素", std::to_string(top1).c_str());

        nui::TextTuning mono;
        mono.stemAlign = false;
        mono.hStemAlign = false;
        nui::setTextTuning(mono);
        nui::Contours keep = rectContour(0.f, 3.30f, 12.f, 4.55f);
        nui::alignHorizontalStems(keep, 1.f);
        float top2 = 1e9f;
        for (const auto& c : keep) {
            for (const auto& p : c) top2 = std::min(top2, p.y);
        }
        check(std::abs(top2 - 3.30f) < 1e-3f, "hStemAlign 关闭时不动", std::to_string(top2).c_str());

        // 端到端：1.25px 横画原本两行都是半覆盖，吸附后应有一行满覆盖
        nui::TextTuning raw;
        raw.coverageGamma = 1.f;
        raw.stemAlign = false;
        raw.hStemAlign = false;
        nui::setTextTuning(raw);
        std::vector<uint8_t> beforeH;
        nui::Rasterizer::coverage(rectContour(0.f, 3.30f, 12.f, 4.55f), 12, 8, beforeH);

        nui::TextTuning on;
        on.coverageGamma = 1.f;
        on.hStemAlign = true;
        nui::setTextTuning(on);
        nui::Contours snappedH = rectContour(0.f, 3.30f, 12.f, 4.55f);
        nui::alignHorizontalStems(snappedH, 1.f);
        std::vector<uint8_t> afterH;
        nui::Rasterizer::coverage(snappedH, 12, 8, afterH);
        check(maxCoverage(beforeH) < 250, "未吸附横笔没有满覆盖行", std::to_string(maxCoverage(beforeH)).c_str());
        check(maxCoverage(afterH) == 255, "吸附后横笔有一行满覆盖", std::to_string(maxCoverage(afterH)).c_str());
    }

    // ---- 默认参数：gamma<1 + 吸附开启 ----
    nui::setTextTuning(nui::TextTuning{});
    check(nui::textTuning().stemAlign && nui::textTuning().hStemAlign && nui::textTuning().coverageGamma < 1.f,
          "默认开启小字微调");

    std::printf("\n==============\nPASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}