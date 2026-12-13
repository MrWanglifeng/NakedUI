// NakedUI - 内置矢量图标（SVG 路径自绘，随主题着色）
//
// 图标不贴图、不带颜色：几何是"纯形状"（PathData），颜色在绘制时给。
// 因此同一个图标在两套主题下自动换色，也支持半透明着色、任意 DPI（按设备像素现算）。
//
// 几何按 (图标, 尺寸设备像素, 线宽) 缓存：一帧里画 100 个同一个图标只付一次转换成本。
// 线程约定：缓存只在 UI 线程（录制阶段）访问，渲染线程只读 Prim 里已展开的轮廓。
#pragma once

#include "nakedui/path.h"
#include "nakedui/widget.h"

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
};

// 内置图标的 path 数据（24×24 viewBox，描边风格）。nullptr 表示没有这个图标。
const char* iconPathData(IconId id);
// 名字 → 图标（找不到返回 None），方便从配置文件里写 "settings"
IconId iconFromName(const std::string& name);
const char* iconName(IconId id);

// 取（并缓存）几何。sizePx / strokePx 都是设备像素；strokePx <= 0 时按 sizePx 的 1/12 取。
PathRef iconGeometry(IconId id, int sizePx, float strokePx = 0.f);
// 实心几何：把 path 的闭合轮廓直接填出来（不加描边外扩），用于"选中/激活"态图标。
// 只对本身是闭合轮廓的图标有意义（漏斗、播放三角这类）。
PathRef iconFilledGeometry(IconId id, int sizePx);
// 已缓存的几何数量（bench / 泄漏观察用）
int iconCacheSize();
void clearIconCache();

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