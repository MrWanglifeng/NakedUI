// NakedUI 内核：把绘制调用记录成 DisplayList（不碰像素）
#pragma once

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "rasterizer.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace nui {

class DisplayListCanvas : public Canvas {
public:
    DisplayListCanvas(DisplayList& list, const Rect& bounds, float scale);

    // 覆盖了 drawImage(…, ImageQuality) 会把基类的 bool 兼容重载一起藏起来，
    // 这里显式拉回来，老的 drawImage(…, true/false) 调用点不用改。
    using Canvas::drawImage;

    // 派生类自己重载了同名接口，会隐藏基类的同名重载（含 Corners / align 版本），
    // 这里把基类整组拉回来，调用方写 cv.strokeRoundRect(r, 8, c, 2, StrokeAlign::Inner) 才编得过。
    using Canvas::clipRoundRect;
    using Canvas::fillRoundRect;
    using Canvas::beginMask;
    using Canvas::clipPath;
    using Canvas::strokePath;
    void fillStrokeBatch(const PathRef& path, const Color& color) override;
    using Canvas::fillPath;      // 带 FillRule 的一次性重载在基类里，别被下面的 override 藏掉
    using Canvas::strokeRect;
    using Canvas::strokeRoundRect;
    CanvasCaps caps() const override;
    float scaleFactor() const override { return scale_; }

    void save() override;
    void restore() override;
    void translate(int dx, int dy) override;
    // 变换：全部烘进几何（见 .cpp 顶部说明），渲染端拿到的永远是设备像素
    void scale(float sx, float sy) override;
    void rotate(float degrees) override;
    Mat2x3 transform() const override { return m_; }
    void setTransform(const Mat2x3& m) override { m_ = m; }

    void setStrokeStyle(const StrokeStyle& s) override { stroke_ = s; }
    StrokeStyle strokeStyle() const override { return stroke_; }
    // 混合模式（C2）：只影响之后录制的指令，随 save/restore 回滚
    void setBlendMode(BlendMode m) override { blend_ = m; }
    BlendMode blendMode() const override { return blend_; }
    // 填充规则（G7）：只影响之后录制的"用户几何填充"与路径裁剪，随 save/restore 回滚
    void setFillRule(FillRule r) override { fillRule_ = r; }
    FillRule fillRule() const override { return fillRule_; }
    void setSurfaceFillOpacity(float alpha) override;
    float surfaceFillOpacity() const override { return surfaceFillOpacity_; }
    void beginMask(const Rect& dst, const Brush& gradient) override;
    void beginMask(const ImageRef& alpha, const Rect& src, const Rect& dst) override;
    void endMask() override;
    void strokePath(const PathRef& path, const Point& at, const Color& c, int width) override;

    void clipRect(const Rect& r) override;
    Corners cornersToDevice(const Corners& c) const;
    void clipRoundRect(const Rect& r, int radius) override;
    void clipRoundRect(const Rect& r, const Corners& corners) override;
    void clipPath(const PathRef& path, const Point& at) override;
    Rect clip() const override { return clip_; }
    void beginOpacity(float alpha) override;
    void endOpacity() override;

    // 图层：把子树录进按 layerId 复用的一张子列表，endLayer 时压成一条 Layer 指令
    bool beginLayer(int layerId, const Rect& localRect) override;
    void endLayer() override;

    void fillRect(const Rect& r, const Color& c) override;
    void fillRect(const Rect& r, const Brush& b) override;
    void fillRoundRect(const Rect& r, int radius, const Color& c) override;
    void fillRoundRect(const Rect& r, int radius, const Brush& b) override;
    void strokeRect(const Rect& r, const Color& c, int width) override;
    void strokeRoundRect(const Rect& r, int radius, const Color& c, int width) override;
    // 渐变描边（C6）：纯色画刷直接转调上面的整数重载（逐位不变），
    // 渐变才走"指令带 brush"，渲染端四种描边形状都已有渐变分支。
    void strokeRect(const Rect& r, const Brush& b, int width) override;
    void strokeRoundRect(const Rect& r, int radius, const Brush& b, int width) override;
    void strokeRoundRect(const Rect& r, const Corners& corners, const Brush& b, int width) override;
    void strokeEllipse(const Rect& r, const Brush& b, int width) override;
    void drawLine(const Point& a, const Point& b, const Brush& br, int width) override;
    void drawPolyline(const Point* pts, int count, const Brush& b, int width) override;
    void strokePath(const PathRef& path, const Point& at, const Brush& b, int width) override;
    void fillPath(const PathRef& path, const Point& at, const Brush& b) override;
    void fillPath(const PathRef& path, const PointF& at, const Brush& b) override;
    // 四角独立圆角（S2）：uniform 直接转调上面四个 int 重载，保证默认路径逐位不变
    void fillRoundRect(const Rect& r, const Corners& corners, const Color& c) override;
    void fillRoundRect(const Rect& r, const Corners& corners, const Brush& b) override;
    void strokeRoundRect(const Rect& r, const Corners& corners, const Color& c, int width) override;
    void drawLine(const Point& a, const Point& b, const Color& c, int width) override;
    void fillEllipse(const Rect& r, const Color& c) override;
    void fillEllipse(const Rect& r, const Brush& b) override;
    void strokeEllipse(const Rect& r, const Color& c, int width) override;
    void drawPolyline(const Point* pts, int count, const Color& c, int width) override;
    void drawShadow(const Rect& rect, int radius, const ShadowSpec& spec) override;
    using Canvas::drawBackdropBlur;  // 单半径 / 单角的便捷重载不要被下面的 override 藏掉
    void drawBackdropBlur(const Rect& rect, float blur, const Corners& corners, float alpha) override;
    void fillPath(const PathRef& path, const Point& at, const Color& c) override;

    // ---- 亚像素几何（G3）----
    // 约定（也是判定口径）：RectF/PointF 的坐标是**几何位置的边**，四条边都落在整像素
    // 上时一律转调整数重载 —— 于是"DPI=1、整数版面"这条路径的输出一个字节都不会变。
    // 半径/线宽照整数版的换算走（radius 走 dp() 再乘 CTM 平均缩放，线宽只乘 CTM），
    // 只是不再把结果四舍五入成整数。
    void fillRect(const RectF& r, const Color& c) override;
    void fillRect(const RectF& r, const Brush& b) override;
    void fillRoundRect(const RectF& r, float radius, const Color& c) override;
    void fillRoundRect(const RectF& r, float radius, const Brush& b) override;
    void fillRoundRect(const RectF& r, const Corners& corners, const Color& c) override;
    void fillRoundRect(const RectF& r, const Corners& corners, const Brush& b) override;
    void strokeRect(const RectF& r, const Color& c, float width) override;
    void strokeRoundRect(const RectF& r, float radius, const Color& c, float width) override;
    void fillEllipse(const RectF& r, const Color& c) override;
    void fillEllipse(const RectF& r, const Brush& b) override;
    void strokeEllipse(const RectF& r, const Color& c, float width) override;
    void drawLine(const PointF& a, const PointF& b, const Color& c, float width) override;
    void fillPath(const PathRef& path, const PointF& at, const Color& c) override;
    void strokePath(const PathRef& path, const PointF& at, const Color& c, float width) override;
    void strokePath(const PathRef& path, const PointF& at, const Brush& b, float width) override;
    void drawImage(const ImageRef& img, const Rect& src, const Rect& dst, float alpha,
                   ImageQuality quality) override;
    void drawNinePatch(const ImageRef& img, const Rect& src, const Margins& insets, const Rect& dst, float alpha,
                       ImageQuality quality) override;

    void setFont(const FontSpec& f) override { fontSpec_ = f; }
    FontSpec font() const override { return fontSpec_; }
    void drawText(const Rect& r, const std::string& utf8, const Color& c, int flags) override;
    void drawTextRotated(const Rect& r, const std::string& utf8, float degrees, const Color& c,
                         int flags) override;
    Size measureText(const std::string& utf8, int maxWidth, int flags) override;
    void drawRichText(const Rect& r, const std::vector<TextSpan>& spans, int flags) override;
    Size measureRichText(const std::vector<TextSpan>& spans, int maxWidth, int flags) override;

private:
    // 亚像素几何的两个出口：设备空间轮廓 → 一条 FillPath 指令
    void emitContoursDevice(const Contours& deviceCs, const Color& c);
    // 同上，但落一支渐变（C6）：旋转后的矩形/圆角矩形/椭圆不再退化成"中点色"
    void emitContoursDevice(const Contours& deviceCs, const Brush& b);
    // 同上，但轮廓是本地坐标，先整体过当前变换（旋转/斜切和虚线兜底走这条）
    void emitContoursTransformed(Contours cs, const Color& c);
    void emitContoursTransformed(Contours cs, const Brush& b);
    // 把片段的"部分填写"字体按当前字体补全（规则同 resolveTextSpanFont），录制与测量共用
    std::vector<TextSpan> resolveSpans(const std::vector<TextSpan>& spans) const;
    Rect toDevice(const Rect& r) const;
    Point toDevice(const Point& p) const { return m_.apply(p); }
    // 本地点 → 设备点（浮点，不走整像素取整：路径/折线要保住几何精度）
    PointF toDeviceF(float x, float y) const { return m_.apply(PointF{x, y}); }
    bool visible(const Rect& deviceRect) const;
    DrawCmd& push(CmdType t);

    // 把"填充/描边"烘成一条 FillPath（旋转后的矩形、虚线、任意角度圆角矩形都走这条）
    // rule 默认 NonZero：**内部生成的轮廓**（描边外扩、旋转矩形、环）吃非零环绕，
    // 只有用户自己给的几何才可能按 fillRule_ 走奇偶。
    void emitPath(const PathData& geometry, const Color& c, bool deviceCoords, const Point& at,
                  FillRule rule = FillRule::NonZero);
    // 同上，但落一支渐变（C6）：渲染端的 FillPath 早就有渐变分支，缺的只是录制入口
    void emitPath(const PathData& geometry, const Brush& b, bool deviceCoords, const Point& at,
                  FillRule rule = FillRule::NonZero);
    void emitStroke(const PathData& outlineLocal, const Color& c, int width);
    // 本地坐标的轮廓整体过一遍当前变换，写进 out
    static void transformPath(const PathData& src, const Mat2x3& m, PathData& out);

    struct State {
        Mat2x3 m;
        Rect clip;
        int roundCount = 0;
        RoundClip rounds[2];
        PathClip pathClip;
        MaskSpec mask;
        StrokeStyle stroke;
        BlendMode blend = BlendMode::SourceOver;
        FillRule fillRule = FillRule::NonZero;
        float surfaceFillOpacity = 1.f;
    };

    // 正在录制的图层帧：cur_ 指向它的子列表
    struct LayerFrame {
        int id = 0;
        Rect deviceRect;
        Mat2x3 prevM;
        Rect prevClip;
        PathClip prevPathClip;
        int prevRoundCount = 0;
        RoundClip prevRounds[2];
        std::shared_ptr<DisplayList> owned;
    };

    DisplayList& list_;
    DisplayList* cur_ = nullptr;  // 当前录制目标：根列表或某层子列表
    std::vector<LayerFrame> layerStack_;
    std::unordered_map<int, std::shared_ptr<DisplayList>> layerPool_;  // 按 id 复用，避免每帧新建
    float scale_ = 1.f;
    Mat2x3 m_;
    Rect clip_;
    Rect bounds_;
    RoundClip rounds_[2];
    int roundCount_ = 0;
    PathClip pathClip_;
    // 软遮罩（S5）：只支持一层（嵌套时内层覆盖外层——多乘一层的收益远小于实现与缓存成本）
    MaskSpec mask_;
    std::vector<bool> opacityStack_;  // 每次 beginOpacity 压一位：这条是否真的产生了 Push 指令
    FontSpec fontSpec_;
    StrokeStyle stroke_;
    BlendMode blend_ = BlendMode::SourceOver;
    FillRule fillRule_ = FillRule::NonZero;
    float surfaceFillOpacity_ = 1.f;
    std::vector<State> stack_;
};

} // namespace nui
