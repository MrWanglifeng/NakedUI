#include "directory_font_catalog.h"

#include "nfont/face.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <memory>

namespace fs = std::filesystem;

namespace nui {
namespace {

bool isFontFileExtension(const std::string& ext) {
    std::string e = ext;
    for (char& c : e) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return e == ".ttf" || e == ".ttc" || e == ".otf" || e == ".otc";
}

std::string envDir(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr ? std::string(v) : std::string();
}

// nfont 在 Windows 上要宽字符路径，其余平台直接用 UTF-8
#if defined(_WIN32)
// UTF-8 → 宽字符：走 std::filesystem，避免在这里引入 windows.h
std::wstring toNative(const std::string& path) {
    if (path.empty()) return std::wstring();
    const std::u8string u8(reinterpret_cast<const char8_t*>(path.data()), path.size());
    return fs::path(u8).wstring();
}
#else
const std::string& toNative(const std::string& path) { return path; }
#endif

// 读一个文件里所有 face 的族名（TTC 里可能有好几个）
void familiesInFile(const std::string& path, std::vector<std::string>& out) {
    nfont::Error err = nfont::Error::Ok;
    const int faces = nfont::Face::countFaces(toNative(path));
    for (int i = 0; i < std::max(1, faces); ++i) {
        std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(toNative(path), i, &err, nullptr);
        if (!face || !face->valid()) continue;
        const std::string fam = face->family();
        if (!fam.empty()) out.push_back(fam);
        // name 表的其它写法（中文名、UI 变体）也算：注册表只有英文名时靠这个兜底
        for (const std::string& alias : face->familyAliases()) {
            if (!alias.empty()) out.push_back(alias);
        }
    }
}

} // namespace

DirectoryFontCatalog::DirectoryFontCatalog(std::vector<std::string> roots, bool allowContentIndex)
    : roots_(std::move(roots)), allowIndex_(allowContentIndex) {}

std::string DirectoryFontCatalog::normalize(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (c == ' ' || c == '-' || c == '_' || c == '.') continue;
        o.push_back(static_cast<char>(std::tolower(uc)));
    }
    return o;
}

void DirectoryFontCatalog::listFiles() {
    if (listed_) return;
    listed_ = true;
    std::error_code ec;
    for (const std::string& root : roots_) {
        if (root.empty()) continue;
        fs::path p(root);
        if (!fs::exists(p, ec)) continue;
        // 深度限制在 6 层：系统字体目录不会更深，避免有人把字体丢在 home 深处时扫到天亮
        fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        const fs::recursive_directory_iterator end;
        while (it != end) {
            if (it.depth() > 6) {
                it.disable_recursion_pending();
                it.increment(ec);
                if (ec) break;
                continue;
            }
            std::error_code ecc;
            const fs::directory_entry& entry = *it;
            if (entry.is_regular_file(ecc) && isFontFileExtension(entry.path().extension().string())) {
                files_.push_back(entry.path().string());
            }
            it.increment(ec);
            if (ec) break;
        }
    }
}

const std::vector<std::string>& DirectoryFontCatalog::resolve(const std::string& family) {
    auto cached = cache_.find(family);
    if (cached != cache_.end()) return cached->second;

    listFiles();
    const std::string want = normalize(family);
    std::vector<std::string> hits;
    if (!want.empty()) {
        // 一级：文件名前缀命中（Calibri → calibri.ttf / calibrib.ttf / Calibri Bold.ttf）
        for (const std::string& f : files_) {
            const std::string stem = normalize(fs::path(f).stem().string());
            if (stem.rfind(want, 0) == 0) hits.push_back(f);
        }
    }
    // 二级：解析 name 表精确匹配
    if (hits.empty() && allowIndex_ && !want.empty()) {
        if (!indexed_) {
            indexed_ = true;
            for (const std::string& f : files_) {
                std::vector<std::string> fams;
                familiesInFile(f, fams);
                for (const std::string& fam : fams) byFamily_[normalize(fam)].push_back(f);
            }
        }
        auto it = byFamily_.find(want);
        if (it != byFamily_.end()) hits = it->second;
    }
    return cache_.emplace(family, std::move(hits)).first->second;
}

std::vector<std::string> DirectoryFontCatalog::defaultRoots() {
    std::vector<std::string> roots;
#if defined(_WIN32)
    if (const std::string win = envDir("WINDIR"); !win.empty()) roots.push_back(win + "\\Fonts");
    if (const std::string la = envDir("LOCALAPPDATA"); !la.empty()) {
        roots.push_back(la + "\\Microsoft\\Windows\\Fonts");  // 用户级安装（免管理员）
    }
#elif defined(__APPLE__)
    roots.push_back("/System/Library/Fonts");
    roots.push_back("/System/Library/Fonts/Supplemental");
    roots.push_back("/Library/Fonts");
    if (const std::string home = envDir("HOME"); !home.empty()) roots.push_back(home + "/Library/Fonts");
#else
    roots.push_back("/usr/share/fonts");
    roots.push_back("/usr/local/share/fonts");
    if (const std::string home = envDir("HOME"); !home.empty()) {
        roots.push_back(home + "/.local/share/fonts");
        roots.push_back(home + "/.fonts");
    }
#endif
    return roots;
}

std::size_t DirectoryFontCatalog::fileCount() {
    listFiles();
    return files_.size();
}

std::size_t DirectoryFontCatalog::familyCount() {
    if (allowIndex_ && !indexed_) {
        indexed_ = true;
        for (const std::string& f : files_) {
            std::vector<std::string> fams;
            familiesInFile(f, fams);
            for (const std::string& fam : fams) byFamily_[normalize(fam)].push_back(f);
        }
    }
    return byFamily_.size();
}

std::vector<std::string> directoryResolveFontFiles(const std::string& family) {
    static DirectoryFontCatalog catalog(DirectoryFontCatalog::defaultRoots());
    return catalog.resolve(family);
}

} // namespace nui