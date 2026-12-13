// nfont_subset —— 生成 TrueType 子集的命令行工具
// 用法: nfont_subset <font.ttf> <out.ttf> <文本或 "U+4E2D,U+0041"> ...
#include "nfont/face.h"
#include "nfont/subset.h"
#include "win_args.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

// 支持直接给一段 UTF-8 文本，也支持 U+XXXX / 0xXXXX 形式
std::vector<uint32_t> parseCodepoints(const std::string& s) {
    std::vector<uint32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(c);
            ++i;
            continue;
        }
        uint32_t cp = 0;
        int extra = 0;
        if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        ++i;
        for (int k = 0; k < extra && i < s.size(); ++k, ++i) cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        out.push_back(cp);
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args = cli::utf8Args(argc, argv);
    std::vector<char*> argBuf;
    for (const auto& a : args) argBuf.push_back(const_cast<char*>(a.c_str()));
    argc = int(argBuf.size());
    argv = argBuf.data();
    if (argc < 4) {
        std::fprintf(stderr, "usage: nfont_subset <font> <out.ttf> <text|U+XXXX,...>\n");
        return 2;
    }
    std::string detail;
    std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(argv[1], 0, nullptr, &detail);
    if (!face) {
        std::fprintf(stderr, "load failed: %s\n", detail.c_str());
        return 1;
    }
    std::vector<uint32_t> cps;
    for (int i = 3; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("U+", 0) == 0 || arg.rfind("u+", 0) == 0) {
            cps.push_back(static_cast<uint32_t>(std::strtoul(arg.c_str() + 2, nullptr, 16)));
        } else if (arg.rfind("0x", 0) == 0) {
            cps.push_back(static_cast<uint32_t>(std::strtoul(arg.c_str() + 2, nullptr, 16)));
        } else {
            const std::vector<uint32_t> more = parseCodepoints(arg);
            cps.insert(cps.end(), more.begin(), more.end());
        }
    }
    std::vector<uint8_t> out;
    nfont::SubsetStats st;
    if (!nfont::subsetFont(*face, cps, out, &st, &detail)) {
        std::fprintf(stderr, "subset failed: %s\n", detail.c_str());
        return 1;
    }
    std::ofstream f(argv[2], std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "write failed\n");
        return 1;
    }
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    std::printf("ok: %zu glyphs, %zu bytes (from %zu), tables kept=%zu dropped=%zu\n", st.glyphs, st.bytes,
                face->byteSize(), st.keptTables, st.droppedTables);
    return 0;
}