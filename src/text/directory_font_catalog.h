// 目录扫描型字体目录：给一组根目录，按族名找字体文件。
//
// 为什么不用 fontconfig：NakedUI 是零依赖库，Linux 上拉 fontconfig 等于要求用户装
// 一堆开发包；macOS 上 CoreText 又只能在 mac 上编译。这里只用 <filesystem> 递归列目录，
// 族名匹配分两级：
//   1) 文件名规整（去空格/连字符/下划线，小写）后按前缀命中 —— 只读目录项，快；
//   2) 第一级没命中时解析文件里的 name 表做精确匹配 —— 慢，但每个文件只解析一次。
// 返回的候选列表交给 TtfFontEngine 再按名称表打分挑字重，所以这里不必区分 Bold/Italic。
#pragma once

#include <map>
#include <string>
#include <vector>

namespace nui {

class DirectoryFontCatalog {
public:
    // allowContentIndex = false 时只做文件名匹配（给"启动时绝不解析字体"的场景用）
    explicit DirectoryFontCatalog(std::vector<std::string> roots, bool allowContentIndex = true);

    // 返回该族的候选字体文件绝对路径（可能多个字重/多个文件）。找不到返回空。
    const std::vector<std::string>& resolve(const std::string& family);

    // 当前平台的默认字体目录（含用户目录）
    static std::vector<std::string> defaultRoots();

    // 诊断
    std::size_t fileCount();
    std::size_t familyCount();

private:
    void listFiles();
    void indexContents();
    static std::string normalize(const std::string& s);

    std::vector<std::string> roots_;
    std::vector<std::string> files_;
    bool allowIndex_ = true;
    bool listed_ = false;
    bool indexed_ = false;
    std::map<std::string, std::vector<std::string>> byFamily_;
    std::map<std::string, std::vector<std::string>> cache_;
};

// 进程级单例（默认根目录、允许内容索引）：非 Windows 平台的后端直接用它当 resolver。
std::vector<std::string> directoryResolveFontFiles(const std::string& family);

} // namespace nui