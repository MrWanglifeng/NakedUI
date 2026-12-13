// NakedUI - 绘制命令列表（内核）
// 控件树只"记录"，不碰像素；光栅化由渲染器消费本列表完成。
// 坐标一律是设备像素，已展开 translate，裁剪区随命令携带。
#pragma once

#include "brush.h"
#include "canvas.h"
#include "color.h"
#include "geometry.h"
#include "image.h"
#include "path.h"

#include <memory>
#include <string>
#include <vector>

namespace nui {

class DisplayList;

enum class CmdType : uint8_t {
    FillRect,
    FillRoundRect,
    FillEllipse,
    StrokeRect,
    StrokeRoundRect,
    StrokeEllipse,
    Line,
    Text,
    // 任意多边形集合（非零环绕）。几何本体由 src 共享，这里只记落点 p0。
    FillPath,
    // 位图：image 是共享的像素数据（预乘 BGRA），src 是图片像素矩形，rect 是设备目标矩形
    Image,
    // 图层：把一块子列表光栅化一次并缓存，之后每帧只做一次带 alpha 的 blit。
    // 子列表坐标是"图层局部坐标"（0,0 起），rect 是它在设备上的落点。
    Layer,
    // 组透明：两条成对的标记，中间的内容先在离屏缓冲合成，再整体乘 opacity 叠加
    PushOpacity,
    PopOpacity,
};

// 一层圆角裁剪（设备坐标）。一条指令最多带两层，够了：
// 卡片(radius 8) > 内部小圆角(4) 这种嵌套再深就退化成矩形裁剪，视觉上几乎看不出。
struct RoundClip {
    Rect rect;
    float radius = 0.f;

    bool isEmpty() const { return rect.isEmpty() || radius <= 0.f; }
};

struct DrawCmd {
    CmdType type = CmdType::FillRect;
    Rect rect;
    Rect clip;
    Color color;
    // 旋转角（度，顺时针为正）。目前只有 Text 用：0 = 正常，
    // 90 的整数倍走图集/贴图路径，其他角度逐字形轮廓填充。
    float angle = 0.f;
    float radius = 0.f;
    float thickness = 1.f;
    Point p0;
    Point p1;
    int textFlags = 0;
    float scale = 1.f;
    std::string text;
    // 字体
    std::string family;
    int pointSize = 10;
    bool bold = false;
    bool italic = false;
    // 可变字体轴（写进指令，渲染端建 Font 时带上它；空 = 默认实例）
    std::vector<FontAxis> axes;
    // 图层（type == Layer）
    int layerId = 0;
    std::shared_ptr<DisplayList> layer;
    // 渐变（type 是填充类且 brush.isGradient() 时才看它）
    Brush brush;
    // 任意路径（type == FillPath）：几何与落点
    PathRef path;
    // 位图（type == Image）：像素 + 源矩形 + 不透明度 + 采样方式
    ImageRef image;
    Rect srcRect;
    float imageAlpha = 1.f;
    bool smooth = true;
    // 圆角裁剪（随指令携带，坐标为设备坐标）
    RoundClip rounds[2];
    int roundCount = 0;
    // 组透明（type == PushOpacity）
    float opacity = 1.f;
};

class DisplayList {
public:
    std::vector<DrawCmd> cmds;

    void clear() { cmds.clear(); }
    size_t size() const { return cmds.size(); }
    DrawCmd& push(CmdType t) {
        cmds.emplace_back();
        cmds.back().type = t;
        return cmds.back();
    }
};

} // namespace nui