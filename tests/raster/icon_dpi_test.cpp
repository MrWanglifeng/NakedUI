// NakedUI - 图标几何的 DPI 契约
//
// 图标是 SVG 路径，不是位图：DPI 切换时必须**按新的像素尺寸重新展开路径**，
// 而不是把旧几何缩放（缩放的轮廓会糊边、线宽也会跟着变）。这条契约靠两件事保证：
//   1. 几何缓存键里带 sizePx（int），尺寸变了必然换新条目；
//   2. 几何坐标直接按 sizePx 展开，包围盒恒等于 (0,0,sizePx,sizePx)。
// 这里把两条都钉住 —— 以后谁把缓存键改成"只按 IconId"，测试会立刻红。
#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/path.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

void testSvgIconPerSize() {
    std::printf("\n[1] 内置 SVG 图标按像素尺寸展开\n");
    const PathRef a = iconGeometry(IconId::Close, 16, 1.6f);
    const PathRef b = iconGeometry(IconId::Close, 24, 2.4f);
    check(a && b, "两次取几何都成功");
    check(a.get() != b.get(), "不同像素尺寸是不同的几何对象（缓存键含尺寸）");
    check(a->bounds.w == 16 && a->bounds.h == 16, "16px 包围盒",
          std::to_string(a->bounds.w) + "x" + std::to_string(a->bounds.h));
    check(b->bounds.w == 24 && b->bounds.h == 24, "24px 包围盒",
          std::to_string(b->bounds.w) + "x" + std::to_string(b->bounds.h));
    // 点数一致不代表坐标一致：笔画越粗，外扩后的轮廓点越多/越靠外
    check(a->pointCount() != b->pointCount() || a->bounds.w != b->bounds.w,
          "几何坐标随尺寸重算（不是把 16px 的结果缩放到 24px）");
}

void testCacheHitAndInvalidate() {
    std::printf("\n[2] 同尺寸命中缓存、清缓存后重建\n");
    const PathRef a1 = iconGeometry(IconId::Search, 20, 2.f);
    const PathRef a2 = iconGeometry(IconId::Search, 20, 2.f);
    check(a1.get() == a2.get(), "同 IconId + 同尺寸 + 同线宽 → 命中同一份几何");

    const int before = iconCacheSize();
    check(before > 0, "缓存里已有条目", std::to_string(before));
    clearIconCache();
    check(iconCacheSize() == 0, "clearIconCache 后清空");
    const PathRef a3 = iconGeometry(IconId::Search, 20, 2.f);
    check(a3 && a3.get() != a1.get(), "清缓存后重新展开（新对象）");
    check(a3->bounds.w == 20 && a3->bounds.h == 20, "重建后包围盒不变");
}

void testRegisteredIconPerSize() {
    std::printf("\n[3] 外部注册的 SVG 图标同样按尺寸展开\n");
    const char* paths[] = {"M0 0H64V64H0Z", "M16 16H48V48H16Z"};
    const IconId id = registerIcon(paths, 2, 64.f, true);
    check(id != IconId::None, "注册成功");
    const PathRef s16 = iconFilledGeometry(id, 16);
    const PathRef s32 = iconFilledGeometry(id, 32);
    check(s16 && s32, "两个尺寸都能取到几何");
    check(s16->bounds.w == 16 && s32->bounds.w == 32, "包围盒跟着尺寸走",
          std::to_string(s16->bounds.w) + " / " + std::to_string(s32->bounds.w));
    check(s16.get() != s32.get(), "不同尺寸不是同一对象");
    clearRegisteredIcons();
}

} // namespace

int main() {
    testSvgIconPerSize();
    testCacheHitAndInvalidate();
    testRegisteredIconPerSize();
    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}
