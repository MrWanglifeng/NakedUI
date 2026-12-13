// post / OS/2 装饰线度量校对：主库画下划线/删除线全靠这几个字段，
// 这里用 fontTools 读出来的真值钉住偏移，防止以后改 sfnt 解析时踩偏。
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

const char* kMsyh = "C:\\Windows\\Fonts\\msyh.ttc";
const char* kArial = "C:\\Windows\\Fonts\\arial.ttf";
const char* kSimsun = "C:\\Windows\\Fonts\\simsun.ttc";

} // namespace

int main() {
    std::printf("== post / OS/2 装饰线度量 ==\n");

    // 微软雅黑：fontTools 读到 upem 2048、post(-178, 129)、OS/2 strikeout(655, 102)
    {
        std::string err;
        auto facePtr = nfont::Face::loadFile(kMsyh, 0, nullptr, &err);
        if (!facePtr) {
            std::printf("  跳过：msyh 加载失败（%s）\n", err.c_str());
        } else {
            const nfont::Metrics m = facePtr->metrics();
            check(m.unitsPerEm == 2048, "msyh upem", std::to_string(m.unitsPerEm));
            check(m.underlinePosition == -178, "msyh post.underlinePosition",
                  std::to_string(m.underlinePosition));
            check(m.underlineThickness == 129, "msyh post.underlineThickness",
                  std::to_string(m.underlineThickness));
            check(m.strikeoutPosition == 655, "msyh OS/2.yStrikeoutPosition",
                  std::to_string(m.strikeoutPosition));
            check(m.strikeoutSize == 102, "msyh OS/2.yStrikeoutSize", std::to_string(m.strikeoutSize));
            check(m.xHeight > 0, "msyh OS/2.sxHeight 有值", std::to_string(m.xHeight));
        }
    }

    // Arial：post(-217, 150)、OS/2 strikeout(530, 102) —— 和雅黑不是一套数
    {
        std::string err;
        auto facePtr = nfont::Face::loadFile(kArial, 0, nullptr, &err);
        if (!facePtr) {
            std::printf("  跳过：arial 加载失败（%s）\n", err.c_str());
        } else {
            const nfont::Metrics m = facePtr->metrics();
            check(m.underlinePosition == -217, "arial post.underlinePosition",
                  std::to_string(m.underlinePosition));
            check(m.underlineThickness == 150, "arial post.underlineThickness",
                  std::to_string(m.underlineThickness));
            check(m.strikeoutPosition == 530, "arial OS/2.yStrikeoutPosition",
                  std::to_string(m.strikeoutPosition));
            check(m.strikeoutSize == 102, "arial OS/2.yStrikeoutSize", std::to_string(m.strikeoutSize));
        }
    }

    // 宋体：中文字体的下划线一般比西文更靠下、更粗，至少得是合法值（>=1 单位）
    {
        std::string err;
        auto facePtr = nfont::Face::loadFile(kSimsun, 0, nullptr, &err);
        if (!facePtr) {
            std::printf("  跳过：simsun 加载失败（%s）\n", err.c_str());
        } else {
            const nfont::Metrics m = facePtr->metrics();
            check(m.underlineThickness > 0, "simsun 有下划线粗细", std::to_string(m.underlineThickness));
            check(m.underlinePosition <= 0, "simsun 下划线在基线附近或下方",
                  std::to_string(m.underlinePosition));
            check(m.strikeoutSize > 0, "simsun 有删除线粗细", std::to_string(m.strikeoutSize));
        }
    }

    std::printf("\nPASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

