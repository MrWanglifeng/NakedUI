// nfont_family：#47 族名归一化与匹配评分回归测试。
//
// 这个函数决定"用户写的族名能不能命中系统里那份字体"，判错就会退到默认字体、
// 整块文字换脸。用例覆盖：大小写/空格/连字符、UI 变体、同族字重、
// 前缀族（Noto Sans ↔ Noto Sans CJK SC）、以及不该匹配的组合。
// 另外用真实字体验证 name 表的本地化别名（"微软雅黑" 也要能认出来）。
#include "nfont/face.h"
#include "nfont/fallback.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;
int g_skip = 0;

void check(bool ok, const std::string& what, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", what.c_str(), note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", what.c_str(), note.c_str());
    }
}

void skip(const char* what) {
    ++g_skip;
    std::printf("  [SKIP] %s（字体不存在）\n", what);
}

std::string fontPath(const wchar_t* file) {
    namespace fs = std::filesystem;
    std::vector<fs::path> roots = {L"C:\\Windows\\Fonts"};
    const wchar_t* windir = _wgetenv(L"WINDIR");
    if (windir != nullptr) roots.push_back(fs::path(windir) / L"Fonts");
    for (const auto& r : roots) {
        const fs::path p = r / file;
        std::error_code ec;
        if (fs::exists(p, ec)) return p.string();
    }
    return std::string();
}

bool hasAlias(const nfont::Face& face, const std::string& want) {
    for (const std::string& a : face.familyAliases()) {
        if (a == want) return true;
    }
    return false;
}

} // namespace

int main() {
    std::printf("nfont_family\n");

    // ---------- 1) 归一化
    check(nfont::normalizeFamilyName("Microsoft YaHei") == "microsoftyahei", "归一化：去空格 + 小写");
    check(nfont::normalizeFamilyName("  Source-Sans_Pro  ") == "sourcesanspro", "归一化：去连字符/下划线/首尾空格");
    check(nfont::normalizeFamilyName("微软雅黑") == "微软雅黑", "归一化：中文原样保留");

    // ---------- 2) 评分阶梯
    check(nfont::familyMatchScore("Arial", "Arial") == 100, "完全一致 = 100");
    check(nfont::familyMatchScore("arial", "ARIAL") == 100, "大小写不影响 = 100",
          std::to_string(nfont::familyMatchScore("arial", "ARIAL")));
    check(nfont::familyMatchScore("Microsoft YaHei", "MicrosoftYaHei") >= 90, "空格差异仍算同一族",
          std::to_string(nfont::familyMatchScore("Microsoft YaHei", "MicrosoftYaHei")));
    check(nfont::familyMatchScore("Microsoft YaHei", "Microsoft YaHei UI") >= 80, "UI 变体命中",
          std::to_string(nfont::familyMatchScore("Microsoft YaHei", "Microsoft YaHei UI")));
    check(nfont::familyMatchScore("Microsoft YaHei UI", "Microsoft YaHei") >= 80, "UI 变体反向也命中");
    check(nfont::familyMatchScore("Arial", "Arial Bold") >= 75, "同族字重命中",
          std::to_string(nfont::familyMatchScore("Arial", "Arial Bold")));
    check(nfont::familyMatchScore("Arial", "Arial Bold Italic") >= 75, "多段样式词也命中",
          std::to_string(nfont::familyMatchScore("Arial", "Arial Bold Italic")));
    check(nfont::familyMatchScore("Noto Sans", "Noto Sans CJK SC") >= 60, "前缀族命中",
          std::to_string(nfont::familyMatchScore("Noto Sans", "Noto Sans CJK SC")));
    check(nfont::familyMatchScore("Sans CJK SC", "Noto Sans CJK SC") >= 40, "子串族命中",
          std::to_string(nfont::familyMatchScore("Sans CJK SC", "Noto Sans CJK SC")));

    // ---------- 3) 不该命中的
    check(nfont::familyMatchScore("Arial", "Segoe UI") == 0, "无关族名 = 0");
    check(nfont::familyMatchScore("Arial", "Arial Narrow") == 45, "Arial Narrow 只算亲戚（宽窄变体）",
          std::to_string(nfont::familyMatchScore("Arial", "Arial Narrow")));
    check(nfont::familyMatchScore("Arial", "Arial Narrow") < nfont::familyMatchScore("Arial", "Arial Bold"),
          "字重变体比宽窄变体更接近本族");
    check(nfont::familyMatchScore("Segoe UI", "Segoe UI Emoji") < 100, "Emoji 变体不与正文族同分",
          std::to_string(nfont::familyMatchScore("Segoe UI", "Segoe UI Emoji")));
    check(nfont::familyMatchScore("", "Arial") == 0, "空请求 = 0");
    check(nfont::familyMatchScore("Arial", "") == 0, "空候选 = 0");

    // 正向序：正文族必须比符号族更像"Segoe UI"
    const int plain = nfont::familyMatchScore("Segoe UI", "Segoe UI");
    const int emoji = nfont::familyMatchScore("Segoe UI", "Segoe UI Emoji");
    const int symbol = nfont::familyMatchScore("Segoe UI", "Segoe UI Symbol");
    check(plain > emoji && plain > symbol, "「Segoe UI」优先命中自身",
          std::to_string(plain) + " > " + std::to_string(emoji) + "/" + std::to_string(symbol));

    // ---------- 4) 真实字体：本地化别名进 familyAliases
    {
        std::string path = fontPath(L"msyh.ttc");
        if (path.empty()) path = fontPath(L"msyh.ttf");
        if (path.empty()) {
            skip("微软雅黑本地化别名");
        } else {
            nfont::Error err = nfont::Error::Ok;
            auto face = nfont::Face::loadFile(path, 0, &err, nullptr);
            if (!face || !face->valid()) {
                skip("微软雅黑加载");
            } else {
                std::printf("  字体：%s（别名 %zu 条）\n", face->family().c_str(), face->familyAliases().size());
                check(!face->familyAliases().empty(), "name 表收集到族名别名");
                check(hasAlias(*face, "Microsoft YaHei"), "别名含英文族名");
                const bool zh = hasAlias(*face, "微软雅黑");
                check(zh, "别名含中文族名「微软雅黑」");
                // 别名要能和请求串互相命中，才算"用户怎么写都能选中"
                int best = 0;
                for (const std::string& a : face->familyAliases()) {
                    best = std::max(best, nfont::familyMatchScore("微软雅黑", a));
                }
                check(best >= 90, "用「微软雅黑」请求时能命中该字体", "best=" + std::to_string(best));
            }
        }
    }

    // ---------- 5) 真实字体：英文族名 + UI 变体
    {
        std::string path = fontPath(L"segoeui.ttf");
        if (path.empty()) {
            skip("Segoe UI 族名");
        } else {
            nfont::Error err = nfont::Error::Ok;
            auto face = nfont::Face::loadFile(path, 0, &err, nullptr);
            if (!face || !face->valid()) {
                skip("Segoe UI 加载");
            } else {
                const int exact = nfont::familyMatchScore(face->family(), face->family());
                check(exact == 100, "取自字体的族名自匹配 = 100");
                int uiScore = 0;
                for (const std::string& a : face->familyAliases()) {
                    uiScore = std::max(uiScore, nfont::familyMatchScore("Segoe UI", a));
                }
                check(uiScore >= 90, "「Segoe UI」请求命中 Segoe UI",
                      "best=" + std::to_string(uiScore));
            }
        }
    }

    std::printf("PASS %d / FAIL %d / SKIP %d\n", g_pass, g_fail, g_skip);
    return g_fail == 0 ? 0 : 1;
}