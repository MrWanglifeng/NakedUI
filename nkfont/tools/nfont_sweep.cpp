// nfont_sweep：扫一个目录下的全部字体，逐 face 解析、逐字形采样展开轮廓。
// 这是最接近"真实世界数据"的鲁棒性回归：系统字体里有大量畸形数据。
//
// 用法：nfont_sweep [目录] [每个 face 采样的字形数，默认 200]
#include "nfont/face.h"
#include "nfont/outline.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

void setupConsole() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

bool isFontFile(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext == ".ttf" || ext == ".ttc" || ext == ".otf";
}

} // namespace

int main(int argc, char** argv) {
    setupConsole();

    std::string dir = "C:\\Windows\\Fonts";
    int samplePerFace = 200;
    if (argc >= 2) dir = argv[1];
    if (argc >= 3) samplePerFace = std::atoi(argv[2]);
    if (samplePerFace <= 0) samplePerFace = 200;

    std::error_code ec;
    if (!fs::exists(dir, ec)) {
        std::printf("目录不存在: %s\n", dir.c_str());
        return 2;
    }

    const auto t0 = std::chrono::steady_clock::now();

    int files = 0;
    int facesOk = 0;
    int facesFailed = 0;
    int facesCff = 0;
    long long glyphsTried = 0;
    long long glyphsOk = 0;
    long long glyphsEmpty = 0;
    long long totalPoints = 0;
    std::size_t maxPoints = 0;
    std::string maxPointsFace;

    std::vector<std::string> failures;

    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec) || !isFontFile(e.path())) continue;
        ++files;

        // Windows 上系统字体里有大量中文/日文文件名，必须走宽字符路径，
        // 否则 fs::path::string() 会按 ANSI 代码页转换，名字对不上打不开。
#ifdef _WIN32
        const std::wstring wp = e.path().wstring();
        const std::string p = e.path().u8string();
        const int count = nfont::Face::countFaces(wp);
#else
        const std::string p = e.path().string();
        const int count = nfont::Face::countFaces(p);
#endif
        if (count <= 0) {
            ++facesFailed;
            failures.push_back(p + " : countFaces 失败");
            continue;
        }

        for (int i = 0; i < count; ++i) {
            nfont::Error err = nfont::Error::Ok;
            std::string detail;
#ifdef _WIN32
            std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(wp, i, &err, &detail);
#else
            std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(p, i, &err, &detail);
#endif
            if (!face) {
                ++facesFailed;
                failures.push_back(p + " [" + std::to_string(i) + "] : " + nfont::errorName(err) + " " + detail);
                continue;
            }
            ++facesOk;
            if (face->format() == nfont::Format::CFF) ++facesCff;

            const uint16_t n = face->glyphCount();
            if (n == 0) continue;
            const int step = std::max<int>(1, int(n) / std::max(1, samplePerFace));
            for (int gid = 0; gid < int(n); gid += step) {
                ++glyphsTried;
                nfont::GlyphOutline o;
                if (face->outline(static_cast<uint16_t>(gid), o)) {
                    ++glyphsOk;
                    if (o.empty()) ++glyphsEmpty;
                    const std::size_t pts = o.pointCount();
                    totalPoints += static_cast<long long>(pts);
                    if (pts > maxPoints) {
                        maxPoints = pts;
                        maxPointsFace = face->family() + " gid " + std::to_string(gid);
                    }
                }
            }
        }
    }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

    std::printf("目录        : %s\n", dir.c_str());
    std::printf("字体文件    : %d\n", files);
    std::printf("face 成功   : %d（其中 CFF %d，轮廓不支持但度量可用）\n", facesOk, facesCff);
    std::printf("face 失败   : %d\n", facesFailed);
    std::printf("字形采样    : %lld，返回轮廓 %lld（空字形 %lld），单点总数 %lld\n", glyphsTried, glyphsOk,
                glyphsEmpty, totalPoints);
    std::printf("最大点数    : %zu  %s\n", maxPoints, maxPointsFace.c_str());
    std::printf("耗时        : %lld ms\n", static_cast<long long>(ms));

    if (!failures.empty()) {
        std::printf("\n失败清单（最多 40 条）:\n");
        for (std::size_t i = 0; i < failures.size() && i < 40; ++i) std::printf("  %s\n", failures[i].c_str());
    }

    return facesFailed == 0 ? 0 : 1;
}
