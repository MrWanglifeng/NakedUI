// NakedUI - 内置矢量图标（SVG 路径自绘，随主题着色）
//
// 图标不贴图、不带颜色：几何是"纯形状"（PathData），颜色在绘制时给。
// 因此同一个图标在两套主题下自动换色，也支持半透明着色、任意 DPI（按设备像素现算）。
//
// 几何按 (图标, 尺寸设备像素, 线宽) 缓存：一帧里画 100 个同一个图标只付一次转换成本。
// 线程约定：缓存只在 UI 线程（录制阶段）访问，渲染线程只读 Prim 里已展开的轮廓。
#pragma once

#include "nakedui/graphics/path.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

enum class IconId {
    None = 0,
    Minimize,
    Maximize,
    Restore,
    Close,
    ChevronLeft,
    ChevronRight,
    ChevronUp,
    ChevronDown,
    Check,
    Plus,
    Minus,
    Search,
    Settings,
    Menu,
    Grid,
    Layers,
    Folder,
    File,
    Save,
    Undo,
    Redo,
    ZoomIn,
    ZoomOut,
    Eye,
    Trash,
    ArrowLeft,
    ArrowRight,
    ArrowUp,
    ArrowDown,
    Info,
    Warning,
    Success,
    Play,
    Pause,
    Refresh,
    External,
    Funnel,

    // ---- 停靠窗标题带（几何照搬 PipeUI 的 dock_back.svg / auto_hide_pin.svg）----
    DockBack,     // 停靠回主窗：方框左侧开口 + 斜杆入框、箭头指向框内
    DockPin,      // 自动隐藏（停靠态）：图钉轮廓（竖带另用 DockPinBand 填实）
    DockPinBand,  // 图钉右侧那条实心竖带（PipeUI 的 SVG 里是 fill 段，不是描边）

    // ---- 搬家自 PipeDraw / ToolIcons 的形状（功能区、绘图工具都会用到）----
    // 这几个与上面的旧手绘图标语义重叠（Save/Undo/Redo/ZoomIn/ZoomOut/Grid），
    // 几何一律以 PipeDraw 那份为准，保证功能区与 PipeDraw 长得一模一样。
    NewSymbol,   // 新建：右上折角的空白文件页
    Open,        // 打开：双层文件夹（后盖带标签 + 前盖压在下半）
    SaveAs,      // 另存为：软盘 + 压一支笔
    Paste,       // 粘贴：剪贴板 + 纸页
    Copy,        // 复制：两张叠起来的纸
    Trim,        // 修剪：剪刀张开
    Rect,        // 矩形图元
    Circle,      // 圆形图元
    Text,        // 插入文本：大写 T + 基线
    Leader,      // 引线标注：折线 + 文字短线
    DrawingStyle,// 绘图样式：笔 + 三种线型

    // ---- 文件浏览器顶部快捷操作：参照 Windows 资源管理器的线条图标 ----
    WinCut,      // 剪切：竖放的剪刀（双刃交叉 + 底部指环）
    WinCopy,     // 复制：两张错开的圆角纸页
    WinPaste,    // 粘贴：剪贴板 + 顶部夹子
    WinRename,   // 重命名：文本框里的 T + 文本光标
    WinDelete,   // 删除：带盖垃圾桶
};

// 内置图标的 path 数据（24×24 viewBox，描边风格）。nullptr 表示没有这个图标。
const char* iconPathData(IconId id);
// 名字 → 图标（找不到返回 None），方便从配置文件里写 "settings"
IconId iconFromName(const std::string& name);
const char* iconName(IconId id);

// 取（并缓存）几何。sizePx / strokePx 都是设备像素；strokePx <= 0 时按 sizePx 的 1/12 取。
PathRef iconGeometry(IconId id, int sizePx, float strokePx = 0.f);
// 绘制用几何：注册的填充图标返回"轮廓直接填充"，其余返回"中心线描边外扩"。
// 内置图标与业务图标混排的控件（Ribbon / Toolbar / Menu）一律用它取几何 ——
// 拿 iconGeometry 直接画填充字形，等于把一条闭合轮廓当中心线再描一遍，
// 外边界与内边界各描一道，屏幕上就是"双线"。
PathRef iconPaintGeometry(IconId id, int sizePx, float strokePx = 0.f);
// 实心几何：把 path 的闭合轮廓直接填出来（不加描边外扩），用于"选中/激活"态图标。
// 只对本身是闭合轮廓的图标有意义（漏斗、播放三角这类）。
PathRef iconFilledGeometry(IconId id, int sizePx);
// 已缓存的几何数量（bench / 泄漏观察用）
int iconCacheSize();
void clearIconCache();

// ---------------------------------------------------------------- 外部图标集
//
// 业务图标（PIPE Works 的 Ribbon、PipeDraw 的工具条等）是 64 网格上的**填充**
// 几何：一块实心形状，镂空靠子路径反向绕出来（Qt 那边是 WindingFill）。这与内置
// 图标的 24 网格描边风格是两套画法，所以单独走一条注册通道，不塞进 IconId 的枚举。
// 光栅器本身按非零环绕收边，注册项直接 fillPath 就能得到正确的镂空。

// 注册一组 path（绝对 M/L/C/Z，同一 viewBox×viewBox 坐标系）。
// filled = true 按非零环绕填充；false 按描边（线宽由绘制方给）。
// 进程级注册、不回收；返回的 IconId 从 4096 起编号，与内置项共用。
IconId registerIcon(const char* const* paths, int count, float viewBox, bool filled);
// 单段 path 的便捷版
IconId registerIcon(const char* path, float viewBox, bool filled);

// 逐图元的注册规格：一个图标里可以既有实心块、又有描边线（"软盘 + 铅笔"这类复合图标）。
//
// 为什么必须逐图元：SVG 图标包（FontAwesome / Lucide / MingCute ...）一半是 fill 画的、
// 一半是 stroke 画的。把 stroke 的中心线当闭合轮廓去 fill，屏幕上就是空心细线/双线 ——
// 这正是"业务图标一半画错"的根因。strokeUnits 用 viewBox 单位给（原 SVG 的 stroke-width），
// 绘制时按 sizePx / viewBox 折算成设备像素；填 0 表示"用调用方给的 strokePx"。
struct IconPathSpec {
    const char* d = nullptr;
    bool filled = true;
    float strokeUnits = 0.f;
};
IconId registerIconPaths(const IconPathSpec* specs, int count, float viewBox);

bool iconIsFilled(IconId id);   // 只有"全部图元都是实心"的注册项才为 true
int registeredIconCount();
void clearRegisteredIcons();    // 测试用；会让已发出的注册 IconId 失效

// 统一绘制入口：origin 是方框左上角、sizePx 是边长（设备像素）。
// 填充图标填轮廓、描边图标描边，调用方不必再判 iconIsFilled。
void paintIcon(Canvas& c, IconId id, const Point& origin, int sizePx, const Color& color,
               float strokePx = 0.f);

// ---------------------------------------------------------------- 图标控件

class Icon : public Widget {
public:
    explicit Icon(IconId id = IconId::None, Widget* parent = nullptr);

    void setIcon(IconId id);
    IconId icon() const { return id_; }

    // 不设颜色就跟随主题（次要文字色）
    void setColor(const Color& c);
    void clearColor();
    bool hasColor() const { return hasColor_; }

    // 逻辑像素；0 表示跟随主题字号/密度（默认 16）
    void setIconSize(int logicalPx);
    int iconSize() const { return size_; }
    // 线宽（24 viewBox 单位，默认 2）
    void setStrokeWidth(float units) { stroke_ = units; update(); }

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return sizeHint(); }
    void paint(Canvas& c) override;

private:
    IconId id_ = IconId::None;
    int size_ = 0;
    float stroke_ = 2.f;
    bool hasColor_ = false;
    Color color_;
};

} // namespace nui