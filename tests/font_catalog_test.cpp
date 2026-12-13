// 字体目录（DirectoryFontCatalog）验收：文件名命中、name 表精确命中、找不到时返回空。
#include "backend/directory_font_catalog.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace nui;
namespace fs = std::filesystem;

namespace {
int g_checks = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_fail;
        std::printf("  [FAIL] %s\n", what.c_str());
    }
}

bool endsWithFontExt(const std::string& p) {
    std::string e = fs::path(p).extension().string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".ttf" || e == ".ttc" || e == ".otf" || e == ".otc";
}
} // namespace

int main() {
    std::printf("[font_catalog_test] 默认根目录：\n");
    const std::vector<std::string> roots = DirectoryFontCatalog::defaultRoots();
    for (const std::string& r : roots) std::printf("  %s%s\n", r.c_str(), fs::exists(r) ? "" : " (不存在)");
    check(!roots.empty(), "默认字体根目录非空");

    // ---- 一级：文件名命中（Windows 系统字体目录）----
    {
        DirectoryFontCatalog cat(roots, false);  // 关掉内容索引，只测文件名匹配
        const std::vector<std::string>& calibri = cat.resolve("Calibri");
        check(!calibri.empty(), "Calibri 按文件名命中，候选 " + std::to_string(calibri.size()));
        bool allExist = true;
        bool allFont = true;
        for (const std::string& f : calibri) {
            if (!fs::exists(f)) allExist = false;
            if (!endsWithFontExt(f)) allFont = false;
        }
        check(allExist, "候选文件都存在");
        check(allFont, "候选文件都是字体扩展名");

        const std::vector<std::string>& missing = cat.resolve("No Such Family 不存在的族");
        check(missing.empty(), "不存在的族返回空");
        // 同一个查询必须命中缓存（指针相同）
        check(&cat.resolve("Calibri") == &calibri, "查询结果被缓存");
        std::printf("[font_catalog_test] 目录里字体文件 %zu 个\n", cat.fileCount());
    }

    // ---- 二级：文件名对不上时靠 name 表（把样本改名塞进临时目录）----
    {
        const fs::path tmp = fs::temp_directory_path() / "nakedui_font_catalog_test";
        std::error_code ec;
        fs::remove_all(tmp, ec);
        fs::create_directories(tmp, ec);
        std::string sample;
        for (const std::string& r : roots) {
            const fs::path c = fs::path(r) / "calibri.ttf";
            if (fs::exists(c)) {
                sample = c.string();
                break;
            }
        }
        if (sample.empty()) {
            std::printf("  [SKIP] 找不到 calibri.ttf 做改名样本\n");
        } else {
            const fs::path renamed = tmp / "zz_unknown_name.ttf";
            fs::copy_file(sample, renamed, fs::copy_options::overwrite_existing, ec);
            check(fs::exists(renamed), "样本复制成功");

            DirectoryFontCatalog cat({tmp.string()}, true);
            const std::vector<std::string>& hit = cat.resolve("Calibri");
            check(!hit.empty(), "改名后仍能靠 name 表找到 Calibri");
            check(cat.familyCount() > 0, "索引里至少有一个族 " + std::to_string(cat.familyCount()));
            const std::vector<std::string>& miss = cat.resolve("No Such Family 不存在的族");
            check(miss.empty(), "索引模式下不存在的族仍返回空");
        }
        fs::remove_all(tmp, ec);
    }

    std::printf("\n[font_catalog_test] 断言 %d 条, 失败 %d 条\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}