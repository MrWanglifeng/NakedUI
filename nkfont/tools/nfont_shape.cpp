// nfont_shape - 整形结果查看：nfont_shape <字体> "文本" [--vertical] [--no-liga] [索引]
#include "nfont/face.h"
#include "nfont/shape.h"
#include "nfont/position.h"
#include "win_args.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#ifdef _WIN32
// 控制台参数是 ANSI（GBK），直接当 UTF-8 解会乱码：先从宽字符命令行取回再转 UTF-8
static std::string toUtf8(const wchar_t* w) {
    if (w == nullptr) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}
#endif

int main(int argc, char** argv) {
    std::vector<std::string> utf8Args;
#ifdef _WIN32
    {
        int wargc = 0;
        LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        if (wargv != nullptr) {
            for (int i = 0; i < wargc; ++i) utf8Args.push_back(toUtf8(wargv[i]));
            LocalFree(wargv);
        }
    }
    std::vector<char*> argvBuf;
    for (auto& a : utf8Args) argvBuf.push_back(a.data());
    if (!argvBuf.empty()) {
        argc = static_cast<int>(argvBuf.size());
        argv = argvBuf.data();
    }
#endif
    if (argc < 3) {
        std::printf("用法: nfont_shape <字体文件> \"文本\" [--vertical] [--no-liga] [--no-context] [--script=tag] [索引]\n");
        return 2;
    }
    nfont::ShapeOptions opt;
    bool place = false;
    int index = 0;
    for (int i = 3; i < argc; ++i) {
        const char* a = argv[i];
        if (std::strcmp(a, "--vertical") == 0) opt.vertical = true;
        else if (std::strcmp(a, "--no-liga") == 0) opt.ligatures = false;
        else if (std::strcmp(a, "--no-context") == 0) opt.contextual = false;
        else if (std::strcmp(a, "--place") == 0) place = true;
        else if (std::strncmp(a, "--script=", 9) == 0) opt.script = a + 9;
        else index = std::atoi(a);
    }
    std::string err;
    auto face = nfont::Face::loadFile(std::string(argv[1]), index, nullptr, &err);
    if (!face || !face->valid()) {
        std::printf("加载失败: %s\n", err.c_str());
        return 1;
    }
    std::printf("字体: %s  face=%d  upem=%u  字形数=%u\n", argv[1], index, unsigned(face->metrics().unitsPerEm),
                unsigned(face->glyphCount()));
    std::printf("特征: liga=%d  calt=%d  vert=%d\n", nfont::hasFeature(*face, "liga"), nfont::hasFeature(*face, "calt"),
                nfont::hasFeature(*face, "vert"));
    nfont::ShapeResult r;
    if (!nfont::shape(*face, std::string(argv[2]), opt, r, &err)) {
        std::printf("整形失败: %s\n", err.c_str());
        return 1;
    }
    std::printf("字形 %zu 个，替换 %zu 次，连字=%d 上下文=%d\n", r.glyphs.size(), r.substitutions, int(r.usedLigature),
                int(r.usedContext));
    for (const auto& g : r.glyphs) {
        std::printf("  gid=%-6u cluster=%u\n", unsigned(g.gid), g.cluster);
    }
    if (place) {
        std::vector<nfont::PositionedGlyph> placed;
        if (!nfont::position(*face, r.glyphs, nfont::PositionOptions(), placed, &err)) {
            std::printf("定位失败: %s\n", err.c_str());
            return 1;
        }
        std::printf("定位:\n");
        for (const auto& p : placed) {
            std::printf("  gid=%-6u x=%-6d y=%-6d adv=%d\n", unsigned(p.gid), int(p.x), int(p.y), int(p.advance));
        }
    }
    return 0;
}
