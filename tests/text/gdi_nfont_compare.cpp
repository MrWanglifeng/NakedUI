// GDI 与 nfont 同字号对照：同一段文字、同一 em 尺寸，三种画法各出一行，
// 输出裸 BGRA，由外部脚本转 PNG（避免在样例里再写一个 PNG 编码器）。
//
// 行①：GDI + ClearType（系统原生观感）
// 行②：GDI + 灰度抗锯齿（与 nfont 同为灰度，可比）
// 行③：nfont（自研解析 + 自研栅格 + 轻量 hinting）
#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

const uint32_t kWhite = 0xFFFFFFFFu;

// GDI 画一段字到独立条带（32bpp 顶向下 DIB），返回 BGRA
std::vector<uint32_t> gdiStrip(const std::wstring& text, const wchar_t* face, int px, int w, int h,
                               bool clearType) {
    std::vector<uint32_t> buf(static_cast<size_t>(w) * h, kWhite);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (dc) DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        return buf;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    std::memset(bits, 0xFF, static_cast<size_t>(w) * h * 4);

    HFONT font = CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
                             CLIP_DEFAULT_PRECIS, clearType ? CLEARTYPE_QUALITY : ANTIALIASED_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, face);
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(24, 32, 44));

    RECT rc{0, 0, w, h};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rc,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT);
    GdiFlush();

    std::memcpy(buf.data(), bits, static_cast<size_t>(w) * h * 4);
    for (uint32_t& p : buf) p |= 0xFF000000u; // ClearType 会写 alpha=0

    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return buf;
}

void blit(std::vector<uint32_t>& page, int pageW, int pageH, const std::vector<uint32_t>& src, int srcW, int srcH,
          int x, int y) {
    for (int r = 0; r < srcH; ++r) {
        const int dy = y + r;
        if (dy < 0 || dy >= pageH) continue;
        for (int c = 0; c < srcW; ++c) {
            const int dx = x + c;
            if (dx < 0 || dx >= pageW) continue;
            page[static_cast<size_t>(dy) * pageW + dx] = src[static_cast<size_t>(r) * srcW + c];
        }
    }
}

bool dump(const char* path, const std::vector<uint32_t>& px, int w, int h) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fprintf(f, "NFBG %d %d\n", w, h);
    const size_t n = static_cast<size_t>(w) * h * 4;
    const bool ok = std::fwrite(px.data(), 1, n, f) == n;
    std::fclose(f);
    return ok;
}

int inkCount(const std::vector<uint32_t>& px) {
    int n = 0;
    for (uint32_t p : px) {
        if ((p & 0x00FFFFFFu) != 0x00FFFFFFu) ++n;
    }
    return n;
}

} // namespace

int main(int argc, char** argv) {
    const char* outPath = argc > 1 ? argv[1] : "D:\\QtProject\\NakedUI\\build\\ut\\gdi_nfont_compare.bgra";
    const std::string utf8 = "管道 DN100 阀门 6.02mm Handgloves";
    const std::wstring wide = L"管道 DN100 阀门 6.02mm Handgloves";
    const char* family = "Microsoft YaHei";
    const wchar_t* face = L"Microsoft YaHei";

    const int sizes[] = {9, 10, 11, 12, 14, 16};
    const int nSizes = static_cast<int>(sizeof(sizes) / sizeof(sizes[0]));

    const int W = 700;
    const int HEADER = 24;
    const int LABEL_H = 15;
    const int GAP = 5;

    // 先算好每个元素的 y，画标签和贴图都用同一份，不会错位
    std::vector<int> labelY(nSizes), rowY(nSizes * 3), rowH(nSizes);
    int y = 4 + HEADER;
    for (int i = 0; i < nSizes; ++i) {
        const int px = sizes[i];
        rowH[i] = px * 2 + 2;
        labelY[i] = y;
        y += LABEL_H;
        for (int k = 0; k < 3; ++k) {
            rowY[i * 3 + k] = y;
            y += rowH[i] + GAP;
        }
        y += 4;
    }
    const int H = y + 6;

    std::vector<uint32_t> page(static_cast<size_t>(W) * H, kWhite);

    TtfFontEngine engine(&win32::resolveFontFiles);
    engine.setHintingEnabled(true);
    setFontEngine(&engine);

    // ---- ① ②：GDI 两种质量 ----
    for (int i = 0; i < nSizes; ++i) {
        const int px = sizes[i];
        const std::vector<uint32_t> ct = gdiStrip(wide, face, px, W, rowH[i], true);
        const std::vector<uint32_t> gr = gdiStrip(wide, face, px, W, rowH[i], false);
        blit(page, W, H, ct, W, rowH[i], 0, rowY[i * 3 + 0]);
        blit(page, W, H, gr, W, rowH[i], 0, rowY[i * 3 + 1]);
        std::printf("%2dpx  GDI: ClearType 墨量=%4d / 灰度 墨量=%4d\n", px, inkCount(ct), inkCount(gr));
    }

    // ---- ③：nfont；顺带画页眉与每段标签 ----
    {
        Surface surface = Surface::fromBuffer(page.data(), W, H, W, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, W, H);
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

        FontSpec title;
        title.family = "Microsoft YaHei";
        title.pointSize = 9;
        canvas.setFont(title);
        canvas.drawText(Rect(8, 6, W - 16, 16),
                        "① GDI ClearType    ② GDI 灰度抗锯齿    ③ nfont（自研栅格 + 轻量 hinting）",
                        Color(130, 136, 146, 255), 0);

        for (int i = 0; i < nSizes; ++i) {
            const int px = sizes[i];
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%dpx", px);
            FontSpec lab;
            lab.family = "Microsoft YaHei";
            lab.pointSize = 8;
            canvas.setFont(lab);
            canvas.drawText(Rect(8, labelY[i], 120, LABEL_H), buf, Color(120, 126, 136, 255), 0);

            FontSpec spec;
            spec.family = family;
            spec.pointSize = px * 72.0 / 96.0;
            canvas.setFont(spec);
            canvas.drawText(Rect(8, rowY[i * 3 + 2] + 2, W - 16, rowH[i] - 4), utf8, Color(24, 32, 44, 255), 0);
        }

        Renderer renderer;
        renderer.render(surface, list);
    }

    for (int i = 0; i < nSizes; ++i) {
        int ink = 0;
        for (int r = rowY[i * 3 + 2]; r < rowY[i * 3 + 2] + rowH[i] && r < H; ++r) {
            for (int c = 0; c < W; ++c) {
                if ((page[static_cast<size_t>(r) * W + c] & 0x00FFFFFFu) != 0x00FFFFFFu) ++ink;
            }
        }
        std::printf("%2dpx  nfont 墨量=%4d\n", sizes[i], ink);
    }

    if (!dump(outPath, page, W, H)) {
        std::printf("写文件失败：%s\n", outPath);
        return 1;
    }
    std::printf("已输出 %s（%dx%d）\n", outPath, W, H);

    // 指定字号段 3 倍放大：argv[2]/argv[3] 为组区间（默认 12px 那组）
    {
        int g0 = 3;
        int g1 = 3;
        if (argc > 2) g0 = std::atoi(argv[2]);
        if (argc > 3) g1 = std::atoi(argv[3]);
        if (g0 < 0) g0 = 0;
        if (g1 >= nSizes) g1 = nSizes - 1;
        if (g1 < g0) g1 = g0;
        const int zoom = 3;
        const int top = labelY[g0] - 2;
        const int bottom = rowY[g1 * 3 + 2] + rowH[g1] + GAP;
        const int cw = 300;
        const int bh = bottom - top;
        const int ZW = cw * zoom;
        const int ZH = bh * zoom;
        std::vector<uint32_t> z(static_cast<size_t>(ZW) * ZH, kWhite);
        for (int r = 0; r < ZH; ++r) {
            for (int c = 0; c < ZW; ++c) {
                const int sy = top + r / zoom;
                const int sx = 4 + c / zoom;
                if (sy >= 0 && sy < H && sx < W) z[static_cast<size_t>(r) * ZW + c] = page[static_cast<size_t>(sy) * W + sx];
            }
        }
        std::string zp = outPath;
        zp += ".zoom.bgra";
        if (dump(zp.c_str(), z, ZW, ZH)) std::printf("已输出 %s（%dx%d，%d 倍放大，%d~%d px）\n", zp.c_str(), ZW, ZH, zoom, sizes[g0], sizes[g1]);
    }
    return 0;
}
