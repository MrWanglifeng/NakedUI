// NakedUI - Shell 文件类型图标验收
//
// 这个功能的失败模式是"静默空白"：拿不到图标就返回空，界面上只是少个小图，
// 没人会立刻发现，等用户抱怨"我的 zip 文件怎么是个白块"时已经发了版。
// 所以这里逐条钉住：尺寸对不对、有没有透明区、缓存有没有真的命中。
#include "nakedui/platform/shell_icon.h"

#include "nakedui/graphics/image.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>  // WIN32_LEAN_AND_MEAN 把 ole2.h 排掉了，COM 入口要单独引
#endif

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

std::string sizeText(const ImageData& img) {
    return std::to_string(img.width) + "x" + std::to_string(img.height);
}

// 图标必须有透明区域：整块不透明的图标贴在工具栏上会是一个方块，
// 这是"取到了图标但 alpha 丢了"的典型症状（老的 32bpp DIB alpha 全 0）。
bool hasTransparentPixel(const ImageData& img) {
    for (uint32_t p : img.pixels) {
        if ((p >> 24) == 0) return true;
    }
    return false;
}

bool hasVisiblePixel(const ImageData& img) {
    for (uint32_t p : img.pixels) {
        if ((p >> 24) != 0) return true;
    }
    return false;
}

}  // namespace

int main() {
#if defined(_WIN32)
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#endif

    // ---- 1. 三档尺寸：Small/32/48 是列表和工具栏最常用的 ----
    {
        const ImageRef smallIcon = shellIconFile(ShellIconSize::Small);
        if (!smallIcon) {
            std::printf("SKIP 取不到系统文件图标（Shell 图像列表不可用）\n");
            return 0;
        }
        check(smallIcon->width == 16 && smallIcon->height == 16, "file icon small = 16x16", sizeText(*smallIcon));
        check(hasVisiblePixel(*smallIcon), "file icon small has visible pixels");

        const ImageRef large = shellIconFile(ShellIconSize::Large);
        check(large != nullptr, "file icon large not null");
        if (large) {
            check(large->width == 32 && large->height == 32, "file icon large = 32x32", sizeText(*large));
            // 32bpp 图标应该带 alpha；全不透明说明 mask 没并进来
            check(hasTransparentPixel(*large), "file icon large has transparency");
        }
    }

    // ---- 2. 文件夹图标：不能用"此电脑"那个兜底 ----
    {
        const ImageRef folder = shellIconFolder(ShellIconSize::Large);
        check(folder != nullptr, "folder icon not null");
        const ImageRef generic = shellIconFile(ShellIconSize::Large);
        if (folder && generic) {
            // 文件夹图标和通用文件图标不该是同一张（说明 USEFILEATTRIBUTES 没生效）
            const bool same = folder->width == generic->width &&
                              folder->pixels == generic->pixels;
            check(!same, "folder icon differs from generic file icon");
        }
    }

    // ---- 3. 按扩展名取：列压缩包目录的主路径 ----
    {
        const ImageRef zip = shellIconForExtension("zip", ShellIconSize::Large);
        check(zip != nullptr, "zip icon by extension not null");
        if (zip) check(zip->width == 32, "zip icon size", sizeText(*zip));

        // 带点、大写都要认
        const ImageRef zip2 = shellIconForExtension(".ZIP", ShellIconSize::Large);
        check(zip2 != nullptr, "uppercase/dotted extension accepted");
        // 同一个图标索引 → 命中第二层缓存 → 同一个 ImageRef
        check(zip.get() == zip2.get(), "extension cache hit returns same ImageRef");
    }

    // ---- 4. 按真实路径取：exe 的图标是它自己的，不是通用文件图标 ----
    {
        const ImageRef exe = shellIconForPath("C:\\Windows\\notepad.exe", ShellIconSize::Large);
        check(exe != nullptr, "notepad.exe icon not null");
        if (exe) {
            check(hasVisiblePixel(*exe), "notepad.exe icon has content");
            // exe 按全路径缓存：同一个路径两次必须命中同一个对象
            const ImageRef again = shellIconForPath("C:\\Windows\\notepad.exe", ShellIconSize::Large);
            check(exe.get() == again.get(), "path cache hit returns same ImageRef");
        }
    }

    // ---- 5. 不存在的文件：按扩展名给通用图标，不能返回空 ----
    {
        const ImageRef missing = shellIconForPath("C:\\__nakedui_no_such_file__.zip", ShellIconSize::Large);
        check(missing != nullptr, "missing file falls back to extension icon");
        // 不存在走 X| 前缀，和真实文件的 E| 分开缓存
        const ImageRef byExt = shellIconForExtension("zip", ShellIconSize::Large);
        if (missing && byExt) {
            check(missing->pixels == byExt->pixels, "missing file icon == extension icon");
        }
    }

    // ---- 6. 大图标：Jumbo 拿不到要回落，不能返回空 ----
    {
        const ImageRef jumbo = shellIconFolder(ShellIconSize::Jumbo);
        check(jumbo != nullptr, "jumbo folder icon not null");
        if (jumbo) {
            check(jumbo->width >= 48, "jumbo at least 48px (fallback allowed)", sizeText(*jumbo));
        }
    }

    // ---- 7. 清缓存后仍能重新取到 ----
    {
        clearShellIconCache();
        const ImageRef again = shellIconFile(ShellIconSize::Large);
        check(again != nullptr, "icon available after cache clear");
    }

    std::printf(g_fails == 0 ? "\nALL PASS\n" : "\n%d FAILED\n", g_fails);
#if defined(_WIN32)
    CoUninitialize();
#endif
    return g_fails == 0 ? 0 : 1;
}
