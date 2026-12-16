// NakedUI - 绘制命令列表（内核）
// 控件树只"记录"，不碰像素；光栅化由渲染器消费本列表完成。
// 坐标一律是设备像素，已展开 translate，裁剪区随命令携带。
#pragma once

#include "blend.h"
#include "brush.h"
#include "canvas.h"
#include "nakedui/core/color.h"
#include "geometry.h"
#include "image.h"
#include "mask.h"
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
    // 富文本（S3b）：spans 里每段文字自带颜色与字体，渲染端一次排版、共享基线。
    RichText,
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
    // 九宫格：srcRect 里按 insets（设备像素）切九块，角块原尺寸、边块单轴拉伸、中心双轴拉伸。
    // 录成一条指令而不是九条 Image：接缝取整只算一次，且在 tile 边界处不会被拆成
    // 两条各自裁剪的指令（那样接缝上会出现半像素缝）。
    NinePatch,
    // 阴影：rect 是卡片本身的矩形，radius 是它的圆角，下面 shDx..shInset 描述投影。
    // 渲染端按"尺寸 + 圆角 + 模糊"缓存 8 位 alpha 遮罩，一张卡片一帧只算一次。
    Shadow,
    // 背景模糊（S7，磨砂玻璃）：把 rect 覆盖区域内**已经画好的内容**抓出来做三次盒式模糊，
    // 再按圆角（radius/corners）与 imageAlpha 合成回去。shBlur 是模糊量（设备像素，>0）。
    // 它是"屏障型"指令：渲染端遇到它必须先落盘前面的内容，因此含此指令的帧按段串行光栅化
    // （段内仍多线程），脏区渲染对它不生效 —— 这是语义决定的，不是实现偷懒。
    BackdropBlur,
};

// 一层圆角裁剪（设备坐标）。一条指令最多带两层，够了：
// 卡片(radius 8) > 内部小圆角(4) 这种嵌套再深就退化成矩形裁剪，视觉上几乎看不出。
struct RoundClip {
    Rect rect;
    float radius = 0.f;      // 四角相同时的等价写法（= corners.tl），旧代码与阴影照旧读它
    Corners corners;         // 四角独立圆角；只在非 uniform 时才和 radius 不同

    bool isEmpty() const { return rect.isEmpty() || (radius <= 0.f && corners.empty()); }
    // 取"实际生效的四角"：录四角时以 corners 为准，只给 radius 的老数据自动补齐
    Corners effectiveCorners() const { return corners.empty() ? Corners(radius) : corners; }
};

// 一层任意路径裁剪（设备坐标）。几何本体与 PathRef 共享，只多记一个落点。
// bounds 是几何在**设备空间**的包围盒（旋转后也正确）：渲染端按它开遮罩，
// 与 clip 求过交，所以遮罩不会比可见区更大。
struct PathClip {
    PathRef path;
    Point at;
    Rect bounds;
    // 裁剪规则（G7）：与填充同一套语义（SVG clip-rule / PDF 的 W n 与 W* n）。
    // 旧数据（默认 NonZero）与既有行为逐位相同，遮罩缓存键里带上它。
    FillRule rule = FillRule::NonZero;

    // 同一裁剪状态下的指令共享祖先。轮廓哈希在录制时计算一次，避免逐指令重扫顶点。
    std::shared_ptr<const PathClip> parent;
    uint64_t fingerprint = 0;
    uint64_t computeFingerprint() const;
    bool valid() const { return path && !path->empty() && !bounds.isEmpty(); }
};

// 富文本的一个片段（type == RichText 时用）。字体在录制时已按"画布当前字体"解析完，
// family / pointSize 不会是继承态 —— 渲染端拿到就能直接建 Font。
struct RichTextSpan {
    std::string text;
    Color color;
    std::string family;
    int pointSize = 0;
    bool bold = false;
    bool italic = false;
    std::vector<FontAxis> axes;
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
    // 四角独立圆角（FillRoundRect / StrokeRoundRect / clipRoundRect）。
    // 录单半径 API 时这里被写成 Corners(radius)，两者始终一致；读的时候优先用 corners。
    Corners corners;
    // 取"实际生效的四角"：corners 有值就以它为准，只有 radius 的老数据自动补齐
    Corners effectiveCorners() const { return corners.empty() ? Corners(radius) : corners; }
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
    // 富文本（type == RichText）
    std::vector<RichTextSpan> spans;
    // 任意路径（type == FillPath）：几何与落点
    PathRef path;
    // 位图（type == Image）：像素 + 源矩形 + 不透明度 + 采样档位
    ImageRef image;
    Rect srcRect;
    float imageAlpha = 1.f;
    ImageQuality quality = ImageQuality::Bilinear;
    // 位图带任意变换（旋转/斜切）时：localRect 是本地目标矩形，xform 是本地→设备的矩阵。
    // 渲染端按"逆向映射 + 双线性"逐像素采样；轴对齐时走原来的 blitImage 快路。
    Rect localRect;
    Mat2x3 xform;
    bool hasXform = false;
    // 九宫格（type == NinePatch）：四边固定宽度，设备像素
    Margins insets;
    // 圆角裁剪（随指令携带，坐标为设备坐标）
    RoundClip rounds[2];
    int roundCount = 0;
    // 任意路径裁剪（只留一层；嵌套时内层退化成它的包围盒矩形，不会多露内容）
    PathClip pathClip;
    // 软遮罩（S5）：!valid() 表示这条指令不受遮罩影响
    MaskSpec mask;
    // 组透明（type == PushOpacity）
    float opacity = 1.f;
    // 混合模式（C2）：这条指令画完后按 BlendMode 合到背景上（SourceOver = 常规覆盖）。
    // 渲染端对非 SourceOver 的指令走"离屏隔离 + 整片合成"，不改变指令内部任何像素算法。
    BlendMode blend = BlendMode::SourceOver;
    // 填充规则（G7）：只有 FillPath 读它。录制端在"内部生成的轮廓"（描边外扩、
    // 旋转矩形、环）上**恒写 NonZero** —— 那些轮廓必须按非零环绕填，
    // 奇偶规则会把粗线尖角的自交处捅成洞。
    FillRule fillRule = FillRule::NonZero;
    bool independentPaths = false;
    // 阴影（type == Shadow）：投影方向 / 模糊 / 外扩 / 内阴影。全部是设备像素
    float shDx = 0.f;
    float shDy = 0.f;
    float shBlur = 0.f;
    float shSpread = 0.f;
    bool shInset = false;

    // ---- 亚像素几何（G3）----
    // rf 是设备空间的**精确**几何；rect 恒为它的覆盖盒（左右 floor/ceil），
    // 所有既有判据（裁剪求交、tile 剔除、图层包围盒、缓存键）仍然只读 rect，
    // 所以带上 rf 不会让任何剔除逻辑漏画，也不会改变任何既有指令的字节。
    // subpixel == false 时 rf/p0f/p1f 无意义，渲染端走原来的整数路径（逐位不变）。
    RectF rf;
    // 线段的精确端点（type == Line）。坐标是几何位置，不是"像素中心"——
    // 老的整数接口给的是像素索引，这里给的是边，两者差 0.5 的故事写在 canvas.h。
    PointF p0f;
    PointF p1f;
    bool subpixel = false;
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
