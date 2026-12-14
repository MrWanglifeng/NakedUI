// NakedUI - S5 软遮罩（beginMask）的逐像素验收
//
// 遮罩是"软裁剪"：覆盖率 = 遮罩的 alpha，逐像素可变。这里验四件事：
//   1. 线性渐变遮罩的覆盖率与解析解一致（淡出方向、单调、端点）；
//   2. 遮罩只在 beginMask/endMask 之间生效，前后不受影响；
//   3. 图像遮罩取 alpha 通道，缩放取样后左右两半分明；
//   4. 与圆角裁剪叠加时是"乘积"（先裁后遮），不是覆盖。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 800;
constexpr int kH = 400;

struct Frame {
    std::vector<uint32_t> px;
    Renderer renderer;
    DisplayList list;
    explicit Frame(uint32_t bg = 0xFF000000u) : px(static_cast<size_t>(kW) * kH, bg) {}
    DisplayListCanvas canvas() { return DisplayListCanvas(list, Rect(0, 0, kW, kH), 1.f); }
    void render() {
        Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
        EngineConfig cfg;
        cfg.multithreaded = false;
        setEngineConfig(cfg);
        renderer.render(s, list);
    }
    uint32_t at(int x, int y) const { return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)]; }
    int blue(int x, int y) const { return static_cast<int>(at(x, y) & 0xFFu); }
};

bool near(int a, int b, int tol) { return std::abs(a - b) <= tol; }

const Color kWhite = Color::fromHex(0xFFFFFFFF);

} // namespace

int main() {
    // [1] 竖直淡出：顶部不透明、底部全透、中间单调递减
    {
        Frame f;
        {
            auto cv = f.canvas();
            cv.beginMask(Rect(0, 0, kW, kH),
                         Brush::linear(PointF(0.f, 0.f), PointF(0.f, static_cast<float>(kH)))
                             .stop(0.f, Color(255, 255, 255, 255))
                             .stop(1.f, Color(255, 255, 255, 0)));
            cv.fillRect(Rect(0, 0, kW, kH), kWhite);
            cv.endMask();
        }
        f.render();
        check(near(f.blue(400, 0), 255, 3), "[1] 顶部不透明", std::to_string(f.blue(400, 0)));
        check(near(f.blue(400, kH - 1), 0, 3), "[1] 底部全透", std::to_string(f.blue(400, kH - 1)));
        const int mid = f.blue(400, kH / 2);
        check(near(mid, 128, 6), "[1] 中点约 128", std::to_string(mid));
        bool mono = true;
        for (int y = 1; y < kH; ++y) {
            if (f.blue(400, y) > f.blue(400, y - 1) + 1) mono = false;
        }
        check(mono, "[1] 覆盖率自上而下单调不增");
    }

    // [2] 只作用于 beginMask / endMask 之间
    {
        Frame f;
        {
            auto cv = f.canvas();
            cv.fillRect(Rect(0, 0, kW, 100), kWhite);            // 遮罩前：满
            cv.beginMask(Rect(0, 0, kW, kH),
                         Brush::linear(PointF(0.f, 0.f), PointF(0.f, 100.f))
                             .stop(0.f, Color(255, 255, 255, 0))
                             .stop(1.f, Color(255, 255, 255, 255)));
            cv.fillRect(Rect(0, 120, kW, 100), kWhite);          // 遮罩中：被淡出
            cv.endMask();
            cv.fillRect(Rect(0, 260, kW, 100), kWhite);          // 遮罩后：满
        }
        f.render();
        check(f.blue(400, 50) == 255, "[2] 遮罩前的绘制不受影响", std::to_string(f.blue(400, 50)));
        check(f.blue(400, 265) == 255, "[2] 遮罩后的绘制不受影响", std::to_string(f.blue(400, 265)));
        // 遮罩里 y=120 那条线，遮罩本身在 y=0 处 alpha=0、y=100 处 255 → 这条线整条落在淡出区外
        // （y>100 → 覆盖率 255），所以这里应当仍是满的；真正的"被遮"证据在 [1]。
        check(f.blue(400, 170) >= 250, "[2] 遮罩外区域按解析解保持满覆盖", std::to_string(f.blue(400, 170)));
    }

    // [3] 图像遮罩：左边 alpha=0、右边 alpha=255，1:1 铺满
    {
        auto data = std::make_shared<ImageData>();
        data->width = 2;
        data->height = 1;
        data->pixels.assign(2, 0u);
        data->pixels[0] = 0x00FFFFFFu;  // alpha 0（预乘白）
        data->pixels[1] = 0xFFFFFFFFu;  // alpha 255
        const ImageRef img = data;

        Frame f;
        {
            auto cv = f.canvas();
            cv.beginMask(img, Rect(0, 0, 2, 1), Rect(0, 0, kW, kH));
            cv.fillRect(Rect(0, 0, kW, kH), kWhite);
            cv.endMask();
        }
        f.render();
        check(f.blue(10, 200) == 0, "[3] 左半 alpha=0 全透", std::to_string(f.blue(10, 200)));
        check(f.blue(kW - 10, 200) == 255, "[3] 右半 alpha=255 全留", std::to_string(f.blue(kW - 10, 200)));
        const int mid = f.blue(kW / 2, 200);
        check(mid > 20 && mid < 236, "[3] 中间是过渡带", std::to_string(mid));
    }

    // [4] 圆角裁剪 + 遮罩 = 乘积（角上被裁掉，正中间按遮罩值）
    {
        Frame f;
        {
            auto cv = f.canvas();
            cv.clipRoundRect(Rect(20, 20, 760, 360), 80);
            cv.beginMask(Rect(0, 0, kW, kH),
                         Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(kW), 0.f))
                             .stop(0.f, Color(255, 255, 255, 128))
                             .stop(1.f, Color(255, 255, 255, 128)));
            cv.fillRect(Rect(0, 0, kW, kH), kWhite);
            cv.endMask();
        }
        f.render();
        check(f.blue(22, 22) == 0, "[4] 圆角外仍被裁掉", std::to_string(f.blue(22, 22)));
        check(near(f.blue(400, 200), 128, 3), "[4] 圆角内按遮罩 alpha 减半", std::to_string(f.blue(400, 200)));
        check(f.blue(400, 5) == 0, "[4] 矩形外仍是背景", std::to_string(f.blue(400, 5)));
    }

    // [5] caps 反映真实实现
    {
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        check(cv.caps().mask, "[5] DisplayListCanvas caps().mask == true");
        cv.beginMask(Rect(0, 0, 100, 100),
                     Brush::linear(PointF(0.f, 0.f), PointF(0.f, 100.f))
                         .stop(0.f, Color(255, 255, 255, 255))
                         .stop(1.f, Color(255, 255, 255, 0)));
        cv.fillRect(Rect(0, 0, 100, 100), kWhite);
        cv.endMask();
        check(list.cmds.size() == 1 && list.cmds[0].mask.valid(), "[5] 遮罩跟着指令录下来");
        cv.fillRect(Rect(0, 0, 100, 100), kWhite);
        check(list.cmds.size() == 2 && !list.cmds[1].mask.valid(), "[5] endMask 之后指令不再带遮罩");
    }

    std::printf(g_fails == 0 ? "\n全部通过\n" : "\n%d 段失败\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}