// NakedUI 内核：把绘制调用记录成 DisplayList（不碰像素）
#pragma once

#include "nakedui/canvas.h"
#include "nakedui/display_list.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace nui {

class DisplayListCanvas : public Canvas {
public:
    DisplayListCanvas(DisplayList& list, const Rect& bounds, float scale);

    float scaleFactor() const override { return scale_; }

    void save() override;
    void restore() override;
    void translate(int dx, int dy) override;
    void clipRect(const Rect& r) override;
    void clipRoundRect(const Rect& r, int radius) override;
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
    void drawLine(const Point& a, const Point& b, const Color& c, int width) override;
    void fillEllipse(const Rect& r, const Color& c) override;
    void fillEllipse(const Rect& r, const Brush& b) override;
    void strokeEllipse(const Rect& r, const Color& c, int width) override;
    void drawPolyline(const Point* pts, int count, const Color& c, int width) override;
    void fillPath(const PathRef& path, const Point& at, const Color& c) override;
    void drawImage(const ImageRef& img, const Rect& src, const Rect& dst, float alpha, bool smooth) override;

    void setFont(const FontSpec& f) override { fontSpec_ = f; }
    FontSpec font() const override { return fontSpec_; }
    void drawText(const Rect& r, const std::string& utf8, const Color& c, int flags) override;
    void drawTextRotated(const Rect& r, const std::string& utf8, float degrees, const Color& c,
                         int flags) override;
    Size measureText(const std::string& utf8, int maxWidth, int flags) override;

private:
    Rect toDevice(const Rect& r) const { return r.translated(origin_); }
    Point toDevice(const Point& p) const { return Point(p.x + origin_.x, p.y + origin_.y); }
    bool visible(const Rect& deviceRect) const;
    DrawCmd& push(CmdType t);

    struct State {
        Point origin;
        Rect clip;
        int roundCount = 0;
        RoundClip rounds[2];
    };

    // 正在录制的图层帧：cur_ 指向它的子列表
    struct LayerFrame {
        int id = 0;
        Rect deviceRect;
        Point prevOrigin;
        Rect prevClip;
        int prevRoundCount = 0;
        RoundClip prevRounds[2];
        std::shared_ptr<DisplayList> owned;
    };

    DisplayList& list_;
    DisplayList* cur_ = nullptr;  // 当前录制目标：根列表或某层子列表
    std::vector<LayerFrame> layerStack_;
    std::unordered_map<int, std::shared_ptr<DisplayList>> layerPool_;  // 按 id 复用，避免每帧新建
    float scale_ = 1.f;
    Point origin_;
    Rect clip_;
    Rect bounds_;
    RoundClip rounds_[2];
    int roundCount_ = 0;
    std::vector<bool> opacityStack_;  // 每次 beginOpacity 压一位：这条是否真的产生了 Push 指令
    FontSpec fontSpec_;
    std::vector<State> stack_;
};

} // namespace nui