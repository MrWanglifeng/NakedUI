// MVAR 度量校对：粗体/光学尺寸变化时，行距、x 高、下划线粗细都该跟着变。
// 真值用 fontTools instancer 在同样的轴坐标上算出来，这里逐项钉死。
#include "nfont/face.h"

#include <cmath>
#include <cstdio>
#include <string>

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

void checkNear(float got, float want, float tol, const std::string& name) {
    const bool ok = std::fabs(got - want) <= tol;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "got=%.2f want=%.2f tol=%.2f", static_cast<double>(got),
                  static_cast<double>(want), static_cast<double>(tol));
    check(ok, name, buf);
}

nfont::AxisValue ax(const char* tag, float v) { return nfont::AxisValue{tag, v}; }

const char* kSitka = "C:\\Windows\\Fonts\\SitkaVF.ttf";
const char* kMsyh = "C:\\Windows\\Fonts\\msyh.ttc";

} // namespace

int main() {
    std::printf("== MVAR 度量 ==\n");

    // ---- 默认实例：MVAR 增量必须为 0，layoutMetrics 与 metrics() 逐项相等
    {
        std::string err;
        auto face = nfont::Face::loadFile(kSitka, 0, nullptr, &err);
        if (!face) {
            std::printf("  跳过：SitkaVF 加载失败（%s）\n", err.c_str());
        } else {
            const nfont::Metrics m = face->metrics();
            check(face->hasMvar(), "SitkaVF 有 MVAR");
            const nfont::Face::LayoutMetrics lm = face->layoutMetrics();
            checkNear(lm.ascender, static_cast<float>(m.ascender), 0.01f, "默认 ascender 不变");
            checkNear(lm.descender, static_cast<float>(m.descender), 0.01f, "默认 descender 不变");
            checkNear(lm.lineGap, static_cast<float>(m.lineGap), 0.01f, "默认 lineGap 不变");
            checkNear(lm.xHeight, static_cast<float>(m.xHeight), 0.01f, "默认 xHeight 不变");
            checkNear(lm.capHeight, static_cast<float>(m.capHeight), 0.01f, "默认 capHeight 不变");
            checkNear(lm.underlinePosition, static_cast<float>(m.underlinePosition), 0.01f,
                      "默认下划线位置不变");
            checkNear(lm.underlineThickness, static_cast<float>(m.underlineThickness), 0.01f,
                      "默认下划线粗细不变");
            // 该字体 MVAR 只有 cpht/undo/unds/xhgt，没有 hasc/hdsc/hlgp
            checkNear(face->metricDelta("hasc"), 0.f, 0.01f, "无 hasc 记录时增量为 0");
            check(std::fabs(face->metricDelta("undo")) < 0.01f, "默认实例 undo 增量为 0");
        }
    }

    // ---- opsz 6（小号文字）：xHeight 1076→1133、capHeight 1434→1484、下划线 -154/-102 → -158/104
    {
        std::string err;
        auto face = nfont::Face::loadFile(kSitka, 0, nullptr, &err);
        if (face) {
            std::vector<nfont::AxisValue> axes{ax("opsz", 6.f)};
            std::string detail;
            const bool ok = face->setVariations(axes, &detail);
            check(ok, "setVariations(opsz=6)", detail);
            const nfont::Face::LayoutMetrics lm = face->layoutMetrics();
            checkNear(lm.xHeight, 1133.f, 1.5f, "opsz6 xHeight");
            checkNear(lm.capHeight, 1484.f, 1.5f, "opsz6 capHeight");
            checkNear(lm.underlinePosition, -158.f, 1.5f, "opsz6 下划线位置");
            checkNear(lm.underlineThickness, 104.f, 1.5f, "opsz6 下划线粗细");
            checkNear(lm.ascender, 1703.f, 0.5f, "opsz6 ascender 不受影响");
            checkNear(lm.descender, -547.f, 0.5f, "opsz6 descender 不受影响");
        }
    }

    // ---- opsz 27.5（大标题）：xHeight 969、capHeight 1378
    {
        std::string err;
        auto face = nfont::Face::loadFile(kSitka, 0, nullptr, &err);
        if (face) {
            std::vector<nfont::AxisValue> axes{ax("opsz", 27.5f)};
            face->setVariations(axes, nullptr);
            const nfont::Face::LayoutMetrics lm = face->layoutMetrics();
            checkNear(lm.xHeight, 969.f, 1.5f, "opsz27.5 xHeight");
            checkNear(lm.capHeight, 1378.f, 1.5f, "opsz27.5 capHeight");
        }
    }

    // ---- wght 700：下划线明显变细变浅（-154/-102 → -75/50），xHeight 基本不变
    {
        std::string err;
        auto face = nfont::Face::loadFile(kSitka, 0, nullptr, &err);
        if (face) {
            std::vector<nfont::AxisValue> axes{ax("wght", 700.f)};
            face->setVariations(axes, nullptr);
            const nfont::Face::LayoutMetrics lm = face->layoutMetrics();
            checkNear(lm.underlinePosition, -75.f, 1.5f, "wght700 下划线位置");
            checkNear(lm.underlineThickness, 50.f, 1.5f, "wght700 下划线粗细");
            checkNear(lm.xHeight, 1075.f, 1.5f, "wght700 xHeight");
            // 清掉变化后必须回到静态值（增量不能粘住）
            face->clearVariations();
            const nfont::Face::LayoutMetrics back = face->layoutMetrics();
            checkNear(back.underlinePosition, -154.f, 0.5f, "clearVariations 后下划线位置复位");
            checkNear(back.xHeight, 1076.f, 0.5f, "clearVariations 后 xHeight 复位");
        }
    }

    // ---- 非可变字体：没有 MVAR，layoutMetrics 就是 metrics()
    {
        std::string err;
        auto face = nfont::Face::loadFile(kMsyh, 0, nullptr, &err);
        if (face) {
            check(!face->hasMvar(), "msyh 无 MVAR");
            const nfont::Metrics m = face->metrics();
            const nfont::Face::LayoutMetrics lm = face->layoutMetrics();
            checkNear(lm.ascender, static_cast<float>(m.ascender), 0.01f, "msyh ascender");
            checkNear(lm.lineGap, static_cast<float>(m.lineGap), 0.01f, "msyh lineGap");
            checkNear(lm.underlineThickness, static_cast<float>(m.underlineThickness), 0.01f,
                      "msyh 下划线粗细");
            checkNear(face->metricDelta("hasc"), 0.f, 0.01f, "msyh hasc 增量为 0");
        }
    }

    std::printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}