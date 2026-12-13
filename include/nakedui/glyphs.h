// NakedUI - 功能区图标形状库（几何直接搬自 PipeDraw / ToolIcons.cpp）
//
// 每个图标是 24×24 viewBox 的描边几何，坐标与 PipeDraw 工具栏图标逐字一致；
// 搬运时把 <rect>/<circle>/<ellipse>/<polygon> 折成等价 path，
// fill="@C@" 的图元（点位、焊点那种实心小点）打 filled 标记，
// 其余按 strokeToFill 描边成轮廓 —— 颜色一律由调用方给，形状里不存颜色。
#pragma once

namespace nui {
namespace glyphs {

enum class Glyph {
    None,
    NewSymbol,
    Open,
    Save,
    SaveAs,
    Undo,
    Redo,
    Select,
    Line,
    Polyline,
    Rect,
    Circle,
    Ellipse,
    Port,
    Center,
    Normalize,
    Snap,
    SnapSettings,
    Grid,
    Fit,
    Cancel,
    Copy,
    Paste,
    Move,
    Delete,
    Mirror,
    Rotate,
    Scale,
    Trim,
    Extend,
    Image,
    Import,
    CancelCommand,
    Text,
    SpecCheck,
    LibraryProps,
    StandardCatalog,
    BoltGasket,
    CodeRule,
    Plus,
    Pencil,
    FolderPlus,
    ClearAll,
    PartPromoteRoot,
    PartLevelUp,
    PartLevelDown,
    Export,
    Print,
    Dimension,
    Leader,
    FlowArrow,
    SupportSingle,
    SupportTwo,
    WeldMark,
    AutoAnnotate,
    AutoDimension,
    DrawingStyle,
    TagNote,
    WeldNumber,
    WeldSettings,
    Relayout,
    ClearAnnotation,
    CoordinateMark,
    CoordinateSet,
    CoordinateRecalc,
    BaseElevation,
    AutoDimensionToggle,
    FittingDimension,
    Lock,
    RefreshWeld,
    ZoomIn,
    ZoomOut,
    FrameContent,
    DrawRegion,
    BomRegion,
    BomGrid,
    PaneProject,
    PaneComponent,
    PaneResource,
    PaneProperty,
    PaneSegment,
    LayoutSave,
    LayoutReset,
    NorthTopLeft,
    NorthTopRight,
    NorthBottomLeft,
    NorthBottomRight,
    AddFrame,
    UpdateFrame,
    UpdateSymbols,
    Elbow,
    Branch,
};

struct Shape {
    const char* d;
    bool filled;
};

// 取某图标的所有图元；没有则 count=0、返回 nullptr。
const Shape* shapes(Glyph g, int* count);
const char* name(Glyph g);
Glyph fromName(const char* n);

} // namespace glyphs
} // namespace nui
