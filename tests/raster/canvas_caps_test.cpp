// NakedUI - S6：后端能力查询 CanvasCaps 的不变量验收
//
// caps() 只有两种正确用法，所以只验两件事：
//   1. false 的项必须真的"安全降级"（不崩、不画错、不静默画一半）；
//   2. true 的项必须真的"按语义实现"——用录制出来的指令验证，不是信嘴。
// 任何一条 false 被悄悄做成真实现（或 true 其实没做），这里的断言就会失败。
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 最小后端：只实现纯虚，其余全吃基类默认实现 —— 用来验"降级到底有多安全"
class NullCanvas : public Canvas {
public:
    // 自己实现了 int 版会隐藏基类的 Corners / align 重载，拉回来
    using Canvas::clipRoundRect;
    using Canvas::fillRoundRect;
    using Canvas::strokeRect;
    using Canvas::strokeRoundRect;
    float scaleFactor() const override { return 1.f; }
    void save() override {}
    void restore() override {}
    void translate(int, int) override {}
    void clipRect(const Rect&) override {}
    void clipRoundRect(const Rect&, int) override {}
    Rect clip() const override { return Rect(0, 0, 400, 300); }
    void beginOpacity(float) override {}
    void endOpacity() override {}
    void fillRect(const Rect&, const Color&) override { ++fills; }
    void fillRect(const Rect&, const Brush&) override { ++fills; }
    void fillRoundRect(const Rect&, int, const Color&) override { ++fills; }
    void fillRoundRect(const Rect&, int, const Brush&) override { ++fills; }
    void strokeRect(const Rect&, const Color&, int) override { ++strokes; }
    void strokeRoundRect(const Rect&, int, const Color&, int) override { ++strokes; }
    void drawLine(const Point&, const Point&, const Color&, int) override { ++strokes; }
    void fillEllipse(const Rect&, const Color&) override { ++fills; }
    void fillEllipse(const Rect&, const Brush&) override { ++fills; }
    void strokeEllipse(const Rect&, const Color&, int) override { ++strokes; }
    void drawPolyline(const Point*, int, const Color&, int) override { ++strokes; }
    void fillPath(const PathRef&, const Point&, const Color&) override { ++paths; }
    void drawImage(const ImageRef&, const Rect&, const Rect&, float, ImageQuality) override { ++images; }
    void setFont(const FontSpec& f) override { f_ = f; }
    FontSpec font() const override { return f_; }
    void drawText(const Rect&, const std::string&, const Color&, int) override { ++texts; }
    Size measureText(const std::string&, int, int) override { return Size(0, 0); }

    int fills = 0, strokes = 0, paths = 0, images = 0, texts = 0;

private:
    FontSpec f_;
};

const ImageRef kImg = ImageRef();

int countType(const DisplayList& list, CmdType t) {
    int n = 0;
    for (const DrawCmd& c : list.cmds) {
        if (c.type == t) ++n;
    }
    return n;
}

} // namespace

int main() {
    const Rect r(10, 20, 200, 120);

    // [1] 默认后端：caps 全 false、stop 上限 4
    {
        NullCanvas cv;
        const CanvasCaps c = cv.caps();
        const bool allFalse = !c.clipPath && !c.clipRoundCorners && !c.corners && !c.strokeAlign && !c.shadow &&
                              !c.ninePatch && !c.imageXform && !c.imageQuality && !c.mask && !c.blendModes &&
                              !c.mipmap && !c.subpixel && !c.gradientStroke && !c.rotatedText && !c.anisotropic;
        check(allFalse, "[1] 最小后端的 caps 全为 false");
        check(c.maxGradientStops == nui::kMaxGradientStops, "[1] 最小后端 maxGradientStops == kMaxGradientStops");
    }

    // [2] false 项必须安全降级
    {
        NullCanvas cv;
        Canvas::ShadowSpec sp;
        cv.drawShadow(r, 12, sp);            // shadow=false：空转，不画
        check(cv.fills == 0 && cv.strokes == 0 && cv.paths == 0, "[2] drawShadow 在 false 后端不画东西");

        cv.drawTextRotated(r, "abc", 17.f, Color::fromHex(0xFF000000), 0); // rotatedText=false：退回 drawText
        check(cv.texts == 1, "[2] drawTextRotated 在 false 后端退回 drawText");

        cv.clipRoundRect(r, Corners(0, 8, 0, 8));  // clipRoundCorners=false：走 clipPath 轮廓
        check(cv.paths == 0, "[2] clipRoundCorners 在 false 后端不走路径（基类 clipPath 是空转）");

        cv.fillRoundRect(r, Corners(0, 8, 0, 8), Color::fromHex(0xFF4C8DFF)); // corners=false：走 fillPath
        check(cv.paths == 1 && cv.fills == 0, "[2] 四角填充在 false 后端退化成 fillPath");

        cv.strokeRoundRect(r, Corners(0, 8, 0, 8), Color::fromHex(0xFF4C8DFF), 2, StrokeAlign::Outer);
        check(cv.paths == 2, "[2] 四角落位描边在 false 后端退化成 fillPath");
    }

    // [3] true 项必须有真指令兜着（DisplayListCanvas）
    {
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, 400, 300), 1.f);
        const CanvasCaps c = cv.caps();
        check(c.clipPath && c.clipRoundCorners && c.corners && c.strokeAlign && c.shadow && c.ninePatch &&
                  c.imageXform && c.imageQuality && c.mask && c.richText && c.rotatedText && c.anisotropic,
              "[3] DisplayListCanvas 的 true 项");

        {
            const size_t beforeRich = list.cmds.size();
            TextSpan s1;
            s1.text = "a";
            s1.color = Color::fromHex(0xFFFF0000);
            TextSpan s2;
            s2.text = "b";
            s2.color = Color::fromHex(0xFF00FF00);
            s2.font = FontSpec{"Microsoft YaHei UI", 20};
            cv.drawRichText(r, {s1, s2}, 0);
            check(c.richText && list.cmds.size() == beforeRich + 1 && list.cmds.back().type == CmdType::RichText &&
                      list.cmds.back().spans.size() == 2,
                  "[3] richText=true -> 单条 RichText 指令带两段");
        }

        {
            const size_t beforeMask = list.cmds.size();
            cv.beginMask(r, Brush::linear(PointF(0.f, 0.f), PointF(0.f, 100.f))
                                .stop(0.f, Color(255, 255, 255, 255))
                                .stop(1.f, Color(255, 255, 255, 0)));
            cv.fillRect(r, Color::fromHex(0xFF4C8DFF));
            cv.endMask();
            check(c.mask && list.cmds.size() == beforeMask + 1 && list.cmds.back().mask.valid(),
                  "[3] mask=true -> 指令真的带上遮罩");
        }

        cv.drawShadow(r, 12, Canvas::ShadowSpec());
        check(countType(list, CmdType::Shadow) == 1, "[3] shadow=true -> Shadow 指令");

        const size_t before = list.cmds.size();
        cv.fillRoundRect(r, Corners(0, 8, 0, 8), Color::fromHex(0xFF4C8DFF));
        check(list.cmds.size() == before + 1 && list.cmds.back().type == CmdType::FillRoundRect,
              "[3] corners=true -> 单条 FillRoundRect");
        check(list.cmds.back().corners.empty() == false && !list.cmds.back().corners.uniform(),
              "[3] corners=true -> 四角真的记进指令");

        const size_t beforeClip = list.cmds.size();
        cv.clipRoundRect(r, Corners(0, 8, 0, 8));
        cv.fillRect(r, Color::fromHex(0xFF102030));
        bool clipCarried = false;
        for (size_t i = beforeClip; i < list.cmds.size(); ++i) {
            if (!list.cmds[i].rounds[0].effectiveCorners().uniform()) clipCarried = true;
        }
        check(clipCarried, "[3] clipRoundCorners=true -> RoundClip.corners 非 uniform");

        const size_t beforeAlign = list.cmds.size();
        cv.strokeRoundRect(r, 8, Color::fromHex(0xFF4C8DFF), 2, StrokeAlign::Outer);
        check(list.cmds.size() == beforeAlign + 1 && list.cmds.back().type == CmdType::FillPath,
              "[3] strokeAlign=true(Outer) -> 轮廓 FillPath");
    }

    // [4] false 项不许偷偷变 true（subpixel 随 G3、blendModes 随 C2、gradientStroke 随 C6 转 true，
    //     见 subpixel_geom_test / blend_mode_test / gradient_stroke_test）
    {
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, 400, 300), 1.f);
        const CanvasCaps c = cv.caps();
        check(c.blendModes && !c.mipmap && c.gradientStroke && c.subpixel,
              "[4] 未实现的能力仍为 false（mipmap 由 EngineConfig 管，不走 caps）");
    }

    std::printf(g_fails == 0 ? "\n全部通过\n" : "\n%d 段失败\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}