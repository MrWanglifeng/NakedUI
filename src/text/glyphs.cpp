// 由 build/gen_glyphs.py 从 PipeDraw 的 ToolIcons.cpp 生成，别手改。
// 重新生成：python build\gen_glyphs.py
#include "nakedui/graphics/glyphs.h"

#include <cstring>

namespace nui {
namespace glyphs {

namespace {
const Shape kNewSymbol[] = {
    {"M13.6 3.6H7.6a2 2 0 0 0-2 2v12.8a2 2 0 0 0 2 2h8.8a2 2 0 0 0 2-2V8.2z", false},
    {"M13.6 3.6v4.6h4.6", false},
};

const Shape kOpen[] = {
    {"M5.9 20.4A1.9 1.9 0 0 1 3.9 18.5V6.9a1.8 1.8 0 0 1 1.8-1.8H9.6l2.2 2.6h4.5a1.8 1.8 0 0 1 1.8 1.8v1.9", false},
    {"M7.2 11.6H19.3A1.4 1.4 0 0 1 20.7 13.2L19.4 19.0A1.8 1.8 0 0 1 17.6 20.4H6.0A1.8 1.8 0 0 1 4.2 19.0L5.6 13.2A1.4 1.4 0 0 1 7.2 11.6Z", false},
};

const Shape kSave[] = {
    {"M6 3.8h12 A1.6 1.6 0 0 1 19.6 5.4 V18.6 A1.6 1.6 0 0 1 18 20.2 H6 A1.6 1.6 0 0 1 4.4 18.6 V5.4 A1.6 1.6 0 0 1 6 3.8 Z", false},
    {"M8.6 3.8v5.2h7V3.8", false},
    {"M8.4 13.2h7.2 A0.8 0.8 0 0 1 16.4 14 V19.4 A0.8 0.8 0 0 1 15.6 20.2 H8.4 A0.8 0.8 0 0 1 7.6 19.4 V14 A0.8 0.8 0 0 1 8.4 13.2 Z", false},
};

const Shape kSaveAs[] = {
    {"M4.1 3.4h9.4 A1.3 1.3 0 0 1 14.8 4.7 V17.7 A1.3 1.3 0 0 1 13.5 19 H4.1 A1.3 1.3 0 0 1 2.8 17.7 V4.7 A1.3 1.3 0 0 1 4.1 3.4 Z", false},
    {"M6.2 3.4v4.8h5.2V3.4", false},
    {"M5.9 12h5.8 A0.7 0.7 0 0 1 12.4 12.7 V17.7 A0.7 0.7 0 0 1 11.7 18.4 H5.9 A0.7 0.7 0 0 1 5.2 17.7 V12.7 A0.7 0.7 0 0 1 5.9 12 Z", false},
    {"M20.33 16.45 15.10 21.68 12.20 21.90 12.42 18.99 17.65 13.77z", false},
};

const Shape kUndo[] = {
    {"M19.6 18.4c0-6.6-5.4-9.8-12.4-8.4", false},
    {"M7.2 10l3.2-3.2M7.2 10l3.2 3.2", false},
};

const Shape kRedo[] = {
    {"M4.4 18.4c0-6.6 5.4-9.8 12.4-8.4", false},
    {"M16.8 10l-3.2-3.2M16.8 10l-3.2 3.2", false},
};

const Shape kSelect[] = {
    {"M8 4.4V18l3.2-3.6 2.6 5.4 2.7-1.4-2.8-5.2 4.7-.6z", false},
};

const Shape kLine[] = {
    {"M5 19 19 5", false},
    {"M3.8 19 A1.2 1.2 0 1 0 6.2 19 A1.2 1.2 0 1 0 3.8 19 Z", true},
    {"M17.8 5 A1.2 1.2 0 1 0 20.2 5 A1.2 1.2 0 1 0 17.8 5 Z", true},
};

const Shape kPolyline[] = {
    {"M4.4 19 9.4 8.6 14 15 19.6 5", false},
    {"M3.4 19 A1 1 0 1 0 5.4 19 A1 1 0 1 0 3.4 19 Z", true},
    {"M8.4 8.6 A1 1 0 1 0 10.4 8.6 A1 1 0 1 0 8.4 8.6 Z", true},
    {"M13 15 A1 1 0 1 0 15 15 A1 1 0 1 0 13 15 Z", true},
    {"M18.6 5 A1 1 0 1 0 20.6 5 A1 1 0 1 0 18.6 5 Z", true},
};

const Shape kRect[] = {
    {"M4.4 6.4h15.2 v11.2 h-15.2 Z", false},
};

const Shape kCircle[] = {
    {"M4.8 12 A7.2 7.2 0 1 0 19.2 12 A7.2 7.2 0 1 0 4.8 12 Z", false},
    {"M11 12 A1 1 0 1 0 13 12 A1 1 0 1 0 11 12 Z", true},
};

const Shape kEllipse[] = {
    {"M4 12 A8 5 0 1 0 20 12 A8 5 0 1 0 4 12 Z", false},
};

const Shape kPort[] = {
    {"M12 3.8v6.2", false},
    {"M9.2 3.8h5.6", false},
    {"M8.6 13.6 A3.4 3.4 0 1 0 15.4 13.6 A3.4 3.4 0 1 0 8.6 13.6 Z", false},
    {"M11 13.6 A1 1 0 1 0 13 13.6 A1 1 0 1 0 11 13.6 Z", true},
};

const Shape kCenter[] = {
    {"M12 3.4v17.2M3.4 12h17.2", false},
    {"M8.4 12 A3.6 3.6 0 1 0 15.6 12 A3.6 3.6 0 1 0 8.4 12 Z", false},
    {"M11 12 A1 1 0 1 0 13 12 A1 1 0 1 0 11 12 Z", true},
};

const Shape kNormalize[] = {
    {"M4.4 12h15.2", false},
    {"M4.4 12l3.2-3.2M4.4 12l3.2 3.2M19.6 12l-3.2-3.2M19.6 12l-3.2 3.2", false},
    {"M9 9.2v5.6M15 9.2v5.6", false},
};

const Shape kSnap[] = {
    {"M6.6 8.6v5.4a5.4 5.4 0 0 0 10.8 0v-5.4", false},
    {"M4.6 8.6h3.6M15.8 8.6h3.6", false},
};

const Shape kSnapSettings[] = {
    {"M7.8 12 A4.2 4.2 0 1 0 16.2 12 A4.2 4.2 0 1 0 7.8 12 Z", false},
    {"M12 6.4v-2.1M12 19.7v-2.1M6.4 12h-2.1M19.7 12h-2.1", false},
    {"M8.1 8.1 6.6 6.6M15.9 15.9 17.4 17.4M15.9 8.1 17.4 6.6M8.1 15.9 6.6 17.4", false},
};

const Shape kGrid[] = {
    {"M4.4 4.4h15.2 v15.2 h-15.2 Z", false},
    {"M12 4.4v15.2M4.4 12h15.2", false},
};

const Shape kFit[] = {
    {"M4.4 9.2V4.4h4.8M14.8 4.4h4.8v4.8", false},
    {"M4.4 14.8v4.8h4.8M19.6 14.8v4.8h-4.8", false},
};

const Shape kCancel[] = {
    {"M6.4 6.4 17.6 17.6", false},
    {"M17.6 6.4 6.4 17.6", false},
};

const Shape kCopy[] = {
    {"M9.8 3.6h8.6 A1.4 1.4 0 0 1 19.8 5 V14.8 A1.4 1.4 0 0 1 18.4 16.2 H9.8 A1.4 1.4 0 0 1 8.4 14.8 V5 A1.4 1.4 0 0 1 9.8 3.6 Z", false},
    {"M5.2 7.2v11.6a1.4 1.4 0 0 0 1.4 1.4h9.4", false},
};

const Shape kPaste[] = {
    {"M9.2 5.2H7.2a1.6 1.6 0 0 0-1.6 1.6v13.2a1.6 1.6 0 0 0 1.6 1.6h9.6a1.6 1.6 0 0 0 1.6-1.6V6.8a1.6 1.6 0 0 0-1.6-1.6h-2", false},
    {"M10 3.2h4 A0.8 0.8 0 0 1 14.8 4 V5.8 A0.8 0.8 0 0 1 14 6.6 H10 A0.8 0.8 0 0 1 9.2 5.8 V4 A0.8 0.8 0 0 1 10 3.2 Z", false},
    {"M8.2 11.4h7.6M8.2 15.4h5.2", false},
};

const Shape kMove[] = {
    {"M12 3.8v16.4M3.8 12h16.4", false},
    {"M12 3.8 10.4 5.6M12 3.8 13.6 5.6", false},
    {"M12 20.2 10.4 18.4M12 20.2 13.6 18.4", false},
    {"M3.8 12 5.6 10.4M3.8 12 5.6 13.6", false},
    {"M20.2 12 18.4 10.4M20.2 12 18.4 13.6", false},
};

const Shape kDelete[] = {
    {"M5.6 7.2h12.8", false},
    {"M9.2 7.2V5.2h5.6v2", false},
    {"M7.2 7.2l.9 12.6h7.8l.9-12.6", false},
    {"M10.4 10.6v6.4M13.6 10.6v6.4", false},
};

const Shape kMirror[] = {
    {"M12 2.8v18.4", false},
    {"M2.8 5.4 9.6 12 2.8 18.6z", true},
    {"M21.2 5.4 14.4 12 21.2 18.6z", false},
};

const Shape kRotate[] = {
    {"M12 4.9a7.1 7.1 0 1 1-7.1 7.1", false},
    {"M8.4 5.4 12.5 3.3 12.5 7.0Z", false},
};

const Shape kScale[] = {
    {"M3.4 3.4h17.2 v17.2 h-17.2 Z", false},
    {"M3.4 12.2h8.4 v8.4 h-8.4 Z", false},
};

const Shape kTrim[] = {
    {"M2.6 2.9h18.8", false},
    {"M3.2 6.8 A2.4 2.4 0 1 0 8 6.8 A2.4 2.4 0 1 0 3.2 6.8 Z", false},
    {"M3.2 16.4 A2.4 2.4 0 1 0 8 16.4 A2.4 2.4 0 1 0 3.2 16.4 Z", false},
    {"M16.8 5.2 7.3 14.7", false},
    {"M12.4 13.6 16.8 18", false},
    {"M7.3 8.5 10.4 11.6", false},
};

const Shape kExtend[] = {
    {"M19.4 4.2v15.6", false},
    {"M3.0 12h7.6", false},
    {"M10.6 12h8.8", false},
    {"M8.6 9.8 11.0 12 8.6 14.2", false},
};

const Shape kImage[] = {
    {"M4.8 4.8h14.4 A1.6 1.6 0 0 1 20.8 6.4 V17.6 A1.6 1.6 0 0 1 19.2 19.2 H4.8 A1.6 1.6 0 0 1 3.2 17.6 V6.4 A1.6 1.6 0 0 1 4.8 4.8 Z", false},
    {"M6.6 9.5 A1.7 1.7 0 1 0 10 9.5 A1.7 1.7 0 1 0 6.6 9.5 Z", false},
    {"M4.4 17.4 9.7 12.1 13.1 15.4 15.6 13.0 19.6 17.0", false},
};

const Shape kImport[] = {
    {"M14,12L10,8V11H2V13H10V16M20,18V6C20,4.89 19.1,4 18,4H6A2,2 0 0,0 4,6V9H6V6H18V18H6V15H4V18A2,2 0 0,0 6,20H18A2,2 0 0,0 20,18Z", true},
};

const Shape kCancelCommand[] = {
    {"M4.1 12 A7.9 7.9 0 1 0 19.9 12 A7.9 7.9 0 1 0 4.1 12 Z", false},
    {"M9.4 9.4 14.6 14.6", false},
    {"M14.6 9.4 9.4 14.6", false},
};

const Shape kText[] = {
    {"M18.5 4L19.66 8.35L18.7 8.61C18.25 7.74 17.79 6.87 17.26 6.43C16.73 6 16.11 6 15.5 6H13V16.5C13 17 13 17.5 13.33 17.75C13.67 18 14.33 18 15 18V19H9V18C9.67 18 10.33 18 10.67 17.75C11 17.5 11 17 11 16.5V6H8.5C7.89 6 7.27 6 6.74 6.43C6.21 6.87 5.75 7.74 5.3 8.61L4.34 8.35L5.5 4H18.5Z", true},
};

const Shape kSpecCheck[] = {
    {"M4.2 6.6h6.4M4.2 12h6.4M4.2 17.4h6.4", false},
    {"M12.6 12.9 15.2 15.5 20.2 9.6", false},
};

const Shape kLibraryProps[] = {
    {"M4.2 7.2h15.6M4.2 12h15.6M4.2 16.8h15.6", false},
    {"M13.4 7.2 A2 2 0 1 0 17.4 7.2 A2 2 0 1 0 13.4 7.2 Z", false},
    {"M7 12 A2 2 0 1 0 11 12 A2 2 0 1 0 7 12 Z", false},
    {"M11.2 16.8 A2 2 0 1 0 15.2 16.8 A2 2 0 1 0 11.2 16.8 Z", false},
};

const Shape kStandardCatalog[] = {
    {"M7.2 4.4h9.6 A1.8 1.8 0 0 1 18.6 6.2 V17.8 A1.8 1.8 0 0 1 16.8 19.6 H7.2 A1.8 1.8 0 0 1 5.4 17.8 V6.2 A1.8 1.8 0 0 1 7.2 4.4 Z", false},
    {"M9.2 4.4v15.2", false},
    {"M11.6 9.4h4.4M11.6 12.8h4.4", false},
};

const Shape kBoltGasket[] = {
    {"M8 3.7 10.86 5.35v3.3L8 10.3 5.14 8.65v-3.3Z", false},
    {"M8 10.3v9.3", false},
    {"M6.7 13.6h2.6M6.7 16.6h2.6", false},
    {"M13.3 7.6 A3.7 3.7 0 1 0 20.7 7.6 A3.7 3.7 0 1 0 13.3 7.6 Z", false},
    {"M15.1 7.6 A1.9 1.9 0 1 0 18.9 7.6 A1.9 1.9 0 1 0 15.1 7.6 Z", false},
};

const Shape kCodeRule[] = {
    {"M6.4 5h11.2 A2.2 2.2 0 0 1 19.8 7.2 V16.8 A2.2 2.2 0 0 1 17.6 19 H6.4 A2.2 2.2 0 0 1 4.2 16.8 V7.2 A2.2 2.2 0 0 1 6.4 5 Z", false},
    {"M10.4 8.4 9.2 15.6M15.0 8.4 13.8 15.6", false},
    {"M7.6 10.8h8.8M7.2 13.6h8.8", false},
};

const Shape kPlus[] = {
    {"M12 4.2v15.6M4.2 12h15.6", false},
};

const Shape kPencil[] = {
    {"M4.0 20.0l1.2-5.0L16.3 3.9l3.8 3.8L9.0 18.8Z", false},
    {"M14.9 5.3 18.7 9.1", false},
};

const Shape kFolderPlus[] = {
    {"M3.4 6.2a1.6 1.6 0 0 1 1.6-1.6h3.2l1.6 2.1h4.2a1.6 1.6 0 0 1 1.6 1.6v2.1", false},
    {"M3.4 6.2v9.6a1.6 1.6 0 0 0 1.6 1.6h3.3", false},
    {"M17.4 13.4v6.4M14.2 16.6h6.4", false},
};

const Shape kClearAll[] = {
    {"M3.6 6.4h10.6M3.6 11.0h8.0M3.6 15.6h5.2", false},
    {"M14.6 12.6 20.2 18.2M20.2 12.6 14.6 18.2", false},
};

const Shape kPartPromoteRoot[] = {
    {"M3.6 4.8h16.8", false},
    {"M8.2 19.2h7.6", false},
    {"M12 19.2V8.4", false},
    {"M8.8 11.6 12 8.4 15.2 11.6", false},
};

const Shape kPartLevelUp[] = {
    {"M12.6 5.6h7.8M12.6 12h7.8M12.6 18.4h7.8", false},
    {"M10.2 12H3.8", false},
    {"M7.2 8.6 3.8 12 7.2 15.4", false},
};

const Shape kPartLevelDown[] = {
    {"M3.6 5.6h7.8M3.6 12h7.8M3.6 18.4h7.8", false},
    {"M13.8 12h6.4", false},
    {"M16.8 8.6 20.2 12 16.8 15.4", false},
};

const Shape kExport[] = {
    {"M4.6 14.2v5.4h14.8v-5.4", false},
    {"M12 3.6v9.4M8.2 9.6 12 13.4 15.8 9.6", false},
};

const Shape kPrint[] = {
    {"M4.8 8.2h14.4 A1.4 1.4 0 0 1 20.6 9.6 V14.2 A1.4 1.4 0 0 1 19.2 15.6 H4.8 A1.4 1.4 0 0 1 3.4 14.2 V9.6 A1.4 1.4 0 0 1 4.8 8.2 Z", false},
    {"M7 8.2V4.2h10v4", false},
    {"M6.6 15.6h10.8v5H6.6z", false},
};

const Shape kDimension[] = {
    {"M5 3.5v17M19 3.5v17", false},
    {"M5 6h14", false},
    {"M5 6l3.4-1.9v3.8zM19 6l-3.4-1.9v3.8z", true},
};

const Shape kLeader[] = {
    {"M12.8 3.4h7 A1.2 1.2 0 0 1 21 4.6 V8 A1.2 1.2 0 0 1 19.8 9.2 H12.8 A1.2 1.2 0 0 1 11.6 8 V4.6 A1.2 1.2 0 0 1 12.8 3.4 Z", false},
    {"M11.6 9.2 4.6 19.6", false},
    {"M3.2 19.8 A1.2 1.2 0 1 0 5.6 19.8 A1.2 1.2 0 1 0 3.2 19.8 Z", true},
};

const Shape kFlowArrow[] = {
    {"M2.5 12h19", false},
    {"M10.6 7.8 19 12l-8.4 4.2z", true},
};

const Shape kSupportSingle[] = {
    {"M2.5 8.8h19", false},
    {"M12 8.8v7.2", false},
    {"M6.4 19.4h11.2", false},
    {"M12 16 7.6 19.4M12 16l4.4 3.4", false},
};

const Shape kSupportTwo[] = {
    {"M2.5 8h19", false},
    {"M8 8v7M16 8v7", false},
    {"M4.6 18.6h6.8M12.6 18.6h6.8", false},
};

const Shape kWeldMark[] = {
    {"M3.2 17.2 A2.2 2.2 0 1 0 7.6 17.2 A2.2 2.2 0 1 0 3.2 17.2 Z", true},
    {"M7.5 15.8 12.8 10.4H19.8", false},
};

const Shape kAutoAnnotate[] = {
    {"M3.2 16.6h11.6M3.2 14.2v5M14.8 14.2v5", false},
    {"M3.2 16.6l3.2-1.8v3.6zM14.8 16.6l-3.2-1.8v3.6z", true},
    {"M9 3.3l1.05 3.45L13.5 7.8l-3.45 1.05L9 12.3 7.95 8.85 4.5 7.8l3.45-1.05z", true},
};

const Shape kAutoDimension[] = {
    {"M4 3.6v16.8M20 3.6v16.8", false},
    {"M4 7.6h16", false},
    {"M4 7.6l3.2-1.8v3.6zM20 7.6l-3.2-1.8v3.6z", true},
    {"M12.6 11.8l-2.4 4.4h2.2l-1 3.8 3.4-4.8h-2.2z", true},
};

const Shape kDrawingStyle[] = {
    {"M16.8 7.2H21.2", false},
    {"M13.8 12.2H21.2", false},
    {"M10.6 17.2H21.2", false},
    {"M3.0 20.9 6.6 19.3 13.6 7.6 11.2 6.2 4.3 16.9Z", false},
    {"M4.3 16.9 6.6 19.3", false},
    {"M10.9 7.55 13.1 8.95", false},
};

const Shape kTagNote[] = {
    {"M12.586 2.586A2 2 0 0 0 11.172 2H4a2 2 0 0 0-2 2v7.172a2 2 0 0 0 .586 1.414l8.704 8.704a2.426 2.426 0 0 0 3.42 0l6.58-6.58a2.426 2.426 0 0 0 0-3.42z", false},
    {"M6.4 7.5 A1.1 1.1 0 1 0 8.6 7.5 A1.1 1.1 0 1 0 6.4 7.5 Z", true},
};

const Shape kWeldNumber[] = {
    {"M2.5 17.6 A3.9 3.9 0 1 0 10.3 17.6 A3.9 3.9 0 1 0 2.5 17.6 Z", true},
    {"M9.2 14.9 12.6 10H21.4", false},
    {"M14.6 10.4 16.6 3.2l2 7.2", false},
    {"M15.4 7.6h2.4", false},
};

const Shape kWeldSettings[] = {
    {"M3 8.4h18M3 15.6h18", false},
    {"M6.8 8.4 A2.2 2.2 0 1 0 11.2 8.4 A2.2 2.2 0 1 0 6.8 8.4 Z", false},
    {"M12.8 15.6 A2.2 2.2 0 1 0 17.2 15.6 A2.2 2.2 0 1 0 12.8 15.6 Z", false},
};

const Shape kRelayout[] = {
    {"M4.2 3.4h9.8 A1 1 0 0 1 15 4.4 V6.8 A1 1 0 0 1 14 7.8 H4.2 A1 1 0 0 1 3.2 6.8 V4.4 A1 1 0 0 1 4.2 3.4 Z", false},
    {"M4.2 9.8h9.8 A1 1 0 0 1 15 10.8 V13.2 A1 1 0 0 1 14 14.2 H4.2 A1 1 0 0 1 3.2 13.2 V10.8 A1 1 0 0 1 4.2 9.8 Z", false},
    {"M4.2 16.2h9.8 A1 1 0 0 1 15 17.2 V19.6 A1 1 0 0 1 14 20.6 H4.2 A1 1 0 0 1 3.2 19.6 V17.2 A1 1 0 0 1 4.2 16.2 Z", false},
    {"M19.2 4.2v15.6", false},
    {"M17.4 6 19.2 4.2 21 6M17.4 18 19.2 19.8 21 18", false},
};

const Shape kClearAnnotation[] = {
    {"M21 21H8a2 2 0 0 1-1.42-.587l-3.994-3.999a2 2 0 0 1 0-2.828l10-10a2 2 0 0 1 2.829 0l5.999 6a2 2 0 0 1 0 2.828L12.834 21", false},
    {"m5.082 11.09 8.828 8.828", false},
};

const Shape kCoordinateMark[] = {
    {"M4 20V4M4 20h16", false},
    {"M2.4 5.4 4 3.4l1.6 2M18.6 18.4 20.6 20l-2 1.6", false},
    {"M11.1 11.6 A1.1 1.1 0 1 0 13.3 11.6 A1.1 1.1 0 1 0 11.1 11.6 Z", true},
    {"M12.2 7.8v2.2M12.2 15.4v-2.2M8.4 11.6h2.2M16 11.6h-2.2", false},
};

const Shape kCoordinateSet[] = {
    {"M4 20V4M4 20h16", false},
    {"M2.4 5.4 4 3.4l1.6 2M18.6 18.4 20.6 20l-2 1.6", false},
    {"M8.8 16.2l.7-2.7 5.5-5.5 2 2-5.5 5.5z", false},
    {"M15.0 8.0l2 2", false},
};

const Shape kCoordinateRecalc[] = {
    {"M4.2 19.8V5.4M4.2 19.8h16.2", false},
    {"M2.7 6.9 4.2 3.9 5.7 6.9M17.5 18.3 20.7 19.8 17.5 21.3", false},
    {"M19.6 8.2A4.9 4.9 0 1 1 15.9 5.1", false},
    {"M17.7 5.4 L14.5 6.5 L15.1 3.3 Z", true},
};

const Shape kBaseElevation[] = {
    {"M12 3.4v8.2M4 11.6h16", false},
    {"M12 11.6l5 7.6H7z", false},
};

const Shape kAutoDimensionToggle[] = {
    {"M8.4 12.4 12 3.8l3.6 8.6M9.7 9.4h4.6", false},
    {"M4.6 17.4h14.8M4.6 15v4.8M19.4 15v4.8", false},
};

const Shape kFittingDimension[] = {
    {"M4 20.8V14.4a5 5 0 0 1 5-5h11", false},
    {"M4 2.6v3.8M20 2.6v3.8", false},
    {"M4 4.6h16", false},
    {"M4 4.6l3-1.7v3.4zM20 4.6l-3-1.7v3.4z", true},
};

const Shape kLock[] = {
    {"M6 10.6h12 A2 2 0 0 1 20 12.6 V18.6 A2 2 0 0 1 18 20.6 H6 A2 2 0 0 1 4 18.6 V12.6 A2 2 0 0 1 6 10.6 Z", false},
    {"M8 10.6V7a4 4 0 0 1 8 0v3.6", false},
    {"M10.8 15.2 A1.2 1.2 0 1 0 13.2 15.2 A1.2 1.2 0 1 0 10.8 15.2 Z", false},
    {"M12 16.4v1.4", false},
};

const Shape kRefreshWeld[] = {
    {"M9 6.6 A3 3 0 1 0 15 6.6 A3 3 0 1 0 9 6.6 Z", false},
    {"M12 4.3v4.6M9.7 6.6h4.6", false},
    {"M16 13.6H8.6A2 2 0 0 0 6.6 15.6V17.6A2 2 0 0 0 8.6 19.6H15.4A2 2 0 0 0 17.4 17.6V15.6", false},
    {"M15.2 11.8 17.4 13.6 15.2 15.4", false},
};

const Shape kZoomIn[] = {
    {"M4.3 10.4 A6.1 6.1 0 1 0 16.5 10.4 A6.1 6.1 0 1 0 4.3 10.4 Z", false},
    {"M14.9 14.9 20 20", false},
    {"M7.7 10.4h5.4M10.4 7.7v5.4", false},
};

const Shape kZoomOut[] = {
    {"M4.3 10.4 A6.1 6.1 0 1 0 16.5 10.4 A6.1 6.1 0 1 0 4.3 10.4 Z", false},
    {"M14.9 14.9 20 20", false},
    {"M7.7 10.4h5.4", false},
};

const Shape kFrameContent[] = {
    {"M3.6 4h16.8 v16 h-16.8 Z", false},
    {"M7 8h10M7 11.4h10M7 14.8h6.4", false},
};

const Shape kDrawRegion[] = {
    {"M3.6 4h16.8 v16 h-16.8 Z", false},
    {"M7.8 7.4h8.4 A0.6 0.6 0 0 1 16.8 8 V16.4 A0.6 0.6 0 0 1 16.2 17 H7.8 A0.6 0.6 0 0 1 7.2 16.4 V8 A0.6 0.6 0 0 1 7.8 7.4 Z", false},
};

const Shape kBomRegion[] = {
    {"M3.6 4h16.8 v16 h-16.8 Z", false},
    {"M10.6 4v11.4h9.8", false},
    {"M10.6 7.8h9.8M10.6 11.6h9.8", false},
    {"M13.9 4v11.4M17.2 4v11.4", false},
};

const Shape kBomGrid[] = {
    {"M3.6 4.4h16.8 v15.2 h-16.8 Z", false},
    {"M3.6 9h16.8M3.6 14.2h16.8", false},
    {"M9.4 4.4v15.2M15 4.4v15.2", false},
};

const Shape kPaneProject[] = {
    {"M4.1 6.4 A1.1 1.1 0 1 0 6.3 6.4 A1.1 1.1 0 1 0 4.1 6.4 Z", false},
    {"M8.6 6.4h10.8", false},
    {"M4.1 12 A1.1 1.1 0 1 0 6.3 12 A1.1 1.1 0 1 0 4.1 12 Z", false},
    {"M8.6 12h10.8", false},
    {"M4.1 17.6 A1.1 1.1 0 1 0 6.3 17.6 A1.1 1.1 0 1 0 4.1 17.6 Z", false},
    {"M8.6 17.6h6.8", false},
};

const Shape kPaneComponent[] = {
    {"M12 3.8 19 7.6v8.8L12 20.2 5 16.4V7.6z", false},
    {"M5 7.6 12 11.4l7-3.8M12 11.4v8.8", false},
};

const Shape kPaneResource[] = {
    {"M12 3.6 20 8l-8 4.4L4 8z", false},
    {"M4 12l8 4.4 8-4.4M4 16l8 4.4 8-4.4", false},
};

const Shape kPaneProperty[] = {
    {"M4.4 7h15.2M4.4 12h15.2M4.4 17h15.2", false},
    {"M7.1 7 A1.9 1.9 0 1 0 10.9 7 A1.9 1.9 0 1 0 7.1 7 Z", false},
    {"M13.5 12 A1.9 1.9 0 1 0 17.3 12 A1.9 1.9 0 1 0 13.5 12 Z", false},
    {"M5.7 17 A1.9 1.9 0 1 0 9.5 17 A1.9 1.9 0 1 0 5.7 17 Z", false},
};

const Shape kPaneSegment[] = {
    {"M9.3 3.9h6.8 A1.4 1.4 0 0 1 17.5 5.3 V8.1 A1.4 1.4 0 0 1 16.1 9.5 H9.3 A1.4 1.4 0 0 1 7.9 8.1 V5.3 A1.4 1.4 0 0 1 9.3 3.9 Z", false},
    {"M9.6 6.7 A0.8 0.8 0 1 0 11.2 6.7 A0.8 0.8 0 1 0 9.6 6.7 Z", true},
    {"M11.9 6.7 A0.8 0.8 0 1 0 13.5 6.7 A0.8 0.8 0 1 0 11.9 6.7 Z", true},
    {"M14.2 6.7 A0.8 0.8 0 1 0 15.8 6.7 A0.8 0.8 0 1 0 14.2 6.7 Z", true},
    {"M12.7 9.5v2.7", false},
    {"M3.6 15.4h16.8", false},
    {"M6.4 12.4v6M17.6 12.4v6", false},
};

const Shape kLayoutSave[] = {
    {"M4.4 3.8h11.1l4.5 4.5v11.9H4.4z", false},
    {"M8.2 3.8v5.3h6.6V3.8", false},
    {"M7.6 13.2h8.8 v7 h-8.8 Z", false},
    {"M12 13.2v7M7.6 16.7h8.8", false},
};

const Shape kLayoutReset[] = {
    {"M4 12a8 8 0 1 0 8-8 8.7 8.7 0 0 0-6 2.4L4 8", false},
    {"M4 3v5h5", false},
    {"M9.6 8.8h4.8 A0.8 0.8 0 0 1 15.2 9.6 V14.4 A0.8 0.8 0 0 1 14.4 15.2 H9.6 A0.8 0.8 0 0 1 8.8 14.4 V9.6 A0.8 0.8 0 0 1 9.6 8.8 Z", false},
    {"M12 8.8v6.4M8.8 12h6.4", false},
};

const Shape kNorthTopLeft[] = {
    {"M2.6 2.6 11.88 4.52 9.83 6.57 20.03 16.77 16.77 20.03 6.57 9.83 4.52 11.88Z", true},
};

const Shape kNorthTopRight[] = {
    {"M21.4 2.6 19.48 11.88 17.43 9.83 7.23 20.03 3.97 16.77 14.17 6.57 12.12 4.52Z", true},
};

const Shape kNorthBottomLeft[] = {
    {"M2.6 21.4 4.52 12.12 6.57 14.17 16.77 3.97 20.03 7.23 9.83 17.43 11.88 19.48Z", true},
};

const Shape kNorthBottomRight[] = {
    {"M21.4 21.4 12.12 19.48 14.17 17.43 3.97 7.23 7.23 3.97 17.43 14.17 19.48 12.12Z", true},
};

const Shape kAddFrame[] = {
    {"M4.6 3.4h9.6 A1.2 1.2 0 0 1 15.4 4.6 V14.2 A1.2 1.2 0 0 1 14.2 15.4 H4.6 A1.2 1.2 0 0 1 3.4 14.2 V4.6 A1.2 1.2 0 0 1 4.6 3.4 Z", false},
    {"M6.0 7.0h6.8M6.0 10.0h4.8", false},
    {"M18.2 15.2v6.0M15.2 18.2h6.0", false},
};

const Shape kUpdateFrame[] = {
    {"M4 3.4h8 A1.2 1.2 0 0 1 13.2 4.6 V12.6 A1.2 1.2 0 0 1 12 13.8 H4 A1.2 1.2 0 0 1 2.8 12.6 V4.6 A1.2 1.2 0 0 1 4 3.4 Z", false},
    {"M5.2 6.5h5.6M5.2 9.2h3.6", false},
    {"M20.8 8.4a5.2 5.2 0 1 0 .2 6.4", false},
    {"M20.8 8.4v3.2M20.8 8.4h-3.2", false},
};

const Shape kUpdateSymbols[] = {
    {"M3.2 8.2 8.6 5.4l5.4 2.8-5.4 2.8z", false},
    {"M3.2 8.2v5.6l5.4 2.8 5.4-2.8V8.2", false},
    {"M20.4 9.0a5.2 5.2 0 1 0 .2 6.4", false},
    {"M20.4 9.0v3.2M20.4 9.0h-3.2", false},
};

const Shape kElbow[] = {
    {"M4 20.5V14a5 5 0 0 1 5-5h11", false},
};

const Shape kBranch[] = {
    {"M2.5 15h19", false},
    {"M12 15V6", false},
};

} // namespace

const Shape* shapes(Glyph g, int* count) {
    if (count) *count = 0;
    switch (g) {
    case Glyph::NewSymbol: if (count) *count = 2; return kNewSymbol;
    case Glyph::Open: if (count) *count = 2; return kOpen;
    case Glyph::Save: if (count) *count = 3; return kSave;
    case Glyph::SaveAs: if (count) *count = 4; return kSaveAs;
    case Glyph::Undo: if (count) *count = 2; return kUndo;
    case Glyph::Redo: if (count) *count = 2; return kRedo;
    case Glyph::Select: if (count) *count = 1; return kSelect;
    case Glyph::Line: if (count) *count = 3; return kLine;
    case Glyph::Polyline: if (count) *count = 5; return kPolyline;
    case Glyph::Rect: if (count) *count = 1; return kRect;
    case Glyph::Circle: if (count) *count = 2; return kCircle;
    case Glyph::Ellipse: if (count) *count = 1; return kEllipse;
    case Glyph::Port: if (count) *count = 4; return kPort;
    case Glyph::Center: if (count) *count = 3; return kCenter;
    case Glyph::Normalize: if (count) *count = 3; return kNormalize;
    case Glyph::Snap: if (count) *count = 2; return kSnap;
    case Glyph::SnapSettings: if (count) *count = 3; return kSnapSettings;
    case Glyph::Grid: if (count) *count = 2; return kGrid;
    case Glyph::Fit: if (count) *count = 2; return kFit;
    case Glyph::Cancel: if (count) *count = 2; return kCancel;
    case Glyph::Copy: if (count) *count = 2; return kCopy;
    case Glyph::Paste: if (count) *count = 3; return kPaste;
    case Glyph::Move: if (count) *count = 5; return kMove;
    case Glyph::Delete: if (count) *count = 4; return kDelete;
    case Glyph::Mirror: if (count) *count = 3; return kMirror;
    case Glyph::Rotate: if (count) *count = 2; return kRotate;
    case Glyph::Scale: if (count) *count = 2; return kScale;
    case Glyph::Trim: if (count) *count = 6; return kTrim;
    case Glyph::Extend: if (count) *count = 4; return kExtend;
    case Glyph::Image: if (count) *count = 3; return kImage;
    case Glyph::Import: if (count) *count = 1; return kImport;
    case Glyph::CancelCommand: if (count) *count = 3; return kCancelCommand;
    case Glyph::Text: if (count) *count = 1; return kText;
    case Glyph::SpecCheck: if (count) *count = 2; return kSpecCheck;
    case Glyph::LibraryProps: if (count) *count = 4; return kLibraryProps;
    case Glyph::StandardCatalog: if (count) *count = 3; return kStandardCatalog;
    case Glyph::BoltGasket: if (count) *count = 5; return kBoltGasket;
    case Glyph::CodeRule: if (count) *count = 3; return kCodeRule;
    case Glyph::Plus: if (count) *count = 1; return kPlus;
    case Glyph::Pencil: if (count) *count = 2; return kPencil;
    case Glyph::FolderPlus: if (count) *count = 3; return kFolderPlus;
    case Glyph::ClearAll: if (count) *count = 2; return kClearAll;
    case Glyph::PartPromoteRoot: if (count) *count = 4; return kPartPromoteRoot;
    case Glyph::PartLevelUp: if (count) *count = 3; return kPartLevelUp;
    case Glyph::PartLevelDown: if (count) *count = 3; return kPartLevelDown;
    case Glyph::Export: if (count) *count = 2; return kExport;
    case Glyph::Print: if (count) *count = 3; return kPrint;
    case Glyph::Dimension: if (count) *count = 3; return kDimension;
    case Glyph::Leader: if (count) *count = 3; return kLeader;
    case Glyph::FlowArrow: if (count) *count = 2; return kFlowArrow;
    case Glyph::SupportSingle: if (count) *count = 4; return kSupportSingle;
    case Glyph::SupportTwo: if (count) *count = 3; return kSupportTwo;
    case Glyph::WeldMark: if (count) *count = 2; return kWeldMark;
    case Glyph::AutoAnnotate: if (count) *count = 3; return kAutoAnnotate;
    case Glyph::AutoDimension: if (count) *count = 4; return kAutoDimension;
    case Glyph::DrawingStyle: if (count) *count = 6; return kDrawingStyle;
    case Glyph::TagNote: if (count) *count = 2; return kTagNote;
    case Glyph::WeldNumber: if (count) *count = 4; return kWeldNumber;
    case Glyph::WeldSettings: if (count) *count = 3; return kWeldSettings;
    case Glyph::Relayout: if (count) *count = 5; return kRelayout;
    case Glyph::ClearAnnotation: if (count) *count = 2; return kClearAnnotation;
    case Glyph::CoordinateMark: if (count) *count = 4; return kCoordinateMark;
    case Glyph::CoordinateSet: if (count) *count = 4; return kCoordinateSet;
    case Glyph::CoordinateRecalc: if (count) *count = 4; return kCoordinateRecalc;
    case Glyph::BaseElevation: if (count) *count = 2; return kBaseElevation;
    case Glyph::AutoDimensionToggle: if (count) *count = 2; return kAutoDimensionToggle;
    case Glyph::FittingDimension: if (count) *count = 4; return kFittingDimension;
    case Glyph::Lock: if (count) *count = 4; return kLock;
    case Glyph::RefreshWeld: if (count) *count = 4; return kRefreshWeld;
    case Glyph::ZoomIn: if (count) *count = 3; return kZoomIn;
    case Glyph::ZoomOut: if (count) *count = 3; return kZoomOut;
    case Glyph::FrameContent: if (count) *count = 2; return kFrameContent;
    case Glyph::DrawRegion: if (count) *count = 2; return kDrawRegion;
    case Glyph::BomRegion: if (count) *count = 4; return kBomRegion;
    case Glyph::BomGrid: if (count) *count = 3; return kBomGrid;
    case Glyph::PaneProject: if (count) *count = 6; return kPaneProject;
    case Glyph::PaneComponent: if (count) *count = 2; return kPaneComponent;
    case Glyph::PaneResource: if (count) *count = 2; return kPaneResource;
    case Glyph::PaneProperty: if (count) *count = 4; return kPaneProperty;
    case Glyph::PaneSegment: if (count) *count = 7; return kPaneSegment;
    case Glyph::LayoutSave: if (count) *count = 4; return kLayoutSave;
    case Glyph::LayoutReset: if (count) *count = 4; return kLayoutReset;
    case Glyph::NorthTopLeft: if (count) *count = 1; return kNorthTopLeft;
    case Glyph::NorthTopRight: if (count) *count = 1; return kNorthTopRight;
    case Glyph::NorthBottomLeft: if (count) *count = 1; return kNorthBottomLeft;
    case Glyph::NorthBottomRight: if (count) *count = 1; return kNorthBottomRight;
    case Glyph::AddFrame: if (count) *count = 3; return kAddFrame;
    case Glyph::UpdateFrame: if (count) *count = 4; return kUpdateFrame;
    case Glyph::UpdateSymbols: if (count) *count = 4; return kUpdateSymbols;
    case Glyph::Elbow: if (count) *count = 1; return kElbow;
    case Glyph::Branch: if (count) *count = 2; return kBranch;
    default: return nullptr;
    }
}

const char* name(Glyph g) {
    switch (g) {
    case Glyph::NewSymbol: return "NewSymbol";
    case Glyph::Open: return "Open";
    case Glyph::Save: return "Save";
    case Glyph::SaveAs: return "SaveAs";
    case Glyph::Undo: return "Undo";
    case Glyph::Redo: return "Redo";
    case Glyph::Select: return "Select";
    case Glyph::Line: return "Line";
    case Glyph::Polyline: return "Polyline";
    case Glyph::Rect: return "Rect";
    case Glyph::Circle: return "Circle";
    case Glyph::Ellipse: return "Ellipse";
    case Glyph::Port: return "Port";
    case Glyph::Center: return "Center";
    case Glyph::Normalize: return "Normalize";
    case Glyph::Snap: return "Snap";
    case Glyph::SnapSettings: return "SnapSettings";
    case Glyph::Grid: return "Grid";
    case Glyph::Fit: return "Fit";
    case Glyph::Cancel: return "Cancel";
    case Glyph::Copy: return "Copy";
    case Glyph::Paste: return "Paste";
    case Glyph::Move: return "Move";
    case Glyph::Delete: return "Delete";
    case Glyph::Mirror: return "Mirror";
    case Glyph::Rotate: return "Rotate";
    case Glyph::Scale: return "Scale";
    case Glyph::Trim: return "Trim";
    case Glyph::Extend: return "Extend";
    case Glyph::Image: return "Image";
    case Glyph::Import: return "Import";
    case Glyph::CancelCommand: return "CancelCommand";
    case Glyph::Text: return "Text";
    case Glyph::SpecCheck: return "SpecCheck";
    case Glyph::LibraryProps: return "LibraryProps";
    case Glyph::StandardCatalog: return "StandardCatalog";
    case Glyph::BoltGasket: return "BoltGasket";
    case Glyph::CodeRule: return "CodeRule";
    case Glyph::Plus: return "Plus";
    case Glyph::Pencil: return "Pencil";
    case Glyph::FolderPlus: return "FolderPlus";
    case Glyph::ClearAll: return "ClearAll";
    case Glyph::PartPromoteRoot: return "PartPromoteRoot";
    case Glyph::PartLevelUp: return "PartLevelUp";
    case Glyph::PartLevelDown: return "PartLevelDown";
    case Glyph::Export: return "Export";
    case Glyph::Print: return "Print";
    case Glyph::Dimension: return "Dimension";
    case Glyph::Leader: return "Leader";
    case Glyph::FlowArrow: return "FlowArrow";
    case Glyph::SupportSingle: return "SupportSingle";
    case Glyph::SupportTwo: return "SupportTwo";
    case Glyph::WeldMark: return "WeldMark";
    case Glyph::AutoAnnotate: return "AutoAnnotate";
    case Glyph::AutoDimension: return "AutoDimension";
    case Glyph::DrawingStyle: return "DrawingStyle";
    case Glyph::TagNote: return "TagNote";
    case Glyph::WeldNumber: return "WeldNumber";
    case Glyph::WeldSettings: return "WeldSettings";
    case Glyph::Relayout: return "Relayout";
    case Glyph::ClearAnnotation: return "ClearAnnotation";
    case Glyph::CoordinateMark: return "CoordinateMark";
    case Glyph::CoordinateSet: return "CoordinateSet";
    case Glyph::CoordinateRecalc: return "CoordinateRecalc";
    case Glyph::BaseElevation: return "BaseElevation";
    case Glyph::AutoDimensionToggle: return "AutoDimensionToggle";
    case Glyph::FittingDimension: return "FittingDimension";
    case Glyph::Lock: return "Lock";
    case Glyph::RefreshWeld: return "RefreshWeld";
    case Glyph::ZoomIn: return "ZoomIn";
    case Glyph::ZoomOut: return "ZoomOut";
    case Glyph::FrameContent: return "FrameContent";
    case Glyph::DrawRegion: return "DrawRegion";
    case Glyph::BomRegion: return "BomRegion";
    case Glyph::BomGrid: return "BomGrid";
    case Glyph::PaneProject: return "PaneProject";
    case Glyph::PaneComponent: return "PaneComponent";
    case Glyph::PaneResource: return "PaneResource";
    case Glyph::PaneProperty: return "PaneProperty";
    case Glyph::PaneSegment: return "PaneSegment";
    case Glyph::LayoutSave: return "LayoutSave";
    case Glyph::LayoutReset: return "LayoutReset";
    case Glyph::NorthTopLeft: return "NorthTopLeft";
    case Glyph::NorthTopRight: return "NorthTopRight";
    case Glyph::NorthBottomLeft: return "NorthBottomLeft";
    case Glyph::NorthBottomRight: return "NorthBottomRight";
    case Glyph::AddFrame: return "AddFrame";
    case Glyph::UpdateFrame: return "UpdateFrame";
    case Glyph::UpdateSymbols: return "UpdateSymbols";
    case Glyph::Elbow: return "Elbow";
    case Glyph::Branch: return "Branch";
    default: return "";
    }
}

Glyph fromName(const char* n) {
    if (!n || !*n) return Glyph::None;
    if (std::strcmp(n, "NewSymbol") == 0) return Glyph::NewSymbol;
    if (std::strcmp(n, "Open") == 0) return Glyph::Open;
    if (std::strcmp(n, "Save") == 0) return Glyph::Save;
    if (std::strcmp(n, "SaveAs") == 0) return Glyph::SaveAs;
    if (std::strcmp(n, "Undo") == 0) return Glyph::Undo;
    if (std::strcmp(n, "Redo") == 0) return Glyph::Redo;
    if (std::strcmp(n, "Select") == 0) return Glyph::Select;
    if (std::strcmp(n, "Line") == 0) return Glyph::Line;
    if (std::strcmp(n, "Polyline") == 0) return Glyph::Polyline;
    if (std::strcmp(n, "Rect") == 0) return Glyph::Rect;
    if (std::strcmp(n, "Circle") == 0) return Glyph::Circle;
    if (std::strcmp(n, "Ellipse") == 0) return Glyph::Ellipse;
    if (std::strcmp(n, "Port") == 0) return Glyph::Port;
    if (std::strcmp(n, "Center") == 0) return Glyph::Center;
    if (std::strcmp(n, "Normalize") == 0) return Glyph::Normalize;
    if (std::strcmp(n, "Snap") == 0) return Glyph::Snap;
    if (std::strcmp(n, "SnapSettings") == 0) return Glyph::SnapSettings;
    if (std::strcmp(n, "Grid") == 0) return Glyph::Grid;
    if (std::strcmp(n, "Fit") == 0) return Glyph::Fit;
    if (std::strcmp(n, "Cancel") == 0) return Glyph::Cancel;
    if (std::strcmp(n, "Copy") == 0) return Glyph::Copy;
    if (std::strcmp(n, "Paste") == 0) return Glyph::Paste;
    if (std::strcmp(n, "Move") == 0) return Glyph::Move;
    if (std::strcmp(n, "Delete") == 0) return Glyph::Delete;
    if (std::strcmp(n, "Mirror") == 0) return Glyph::Mirror;
    if (std::strcmp(n, "Rotate") == 0) return Glyph::Rotate;
    if (std::strcmp(n, "Scale") == 0) return Glyph::Scale;
    if (std::strcmp(n, "Trim") == 0) return Glyph::Trim;
    if (std::strcmp(n, "Extend") == 0) return Glyph::Extend;
    if (std::strcmp(n, "Image") == 0) return Glyph::Image;
    if (std::strcmp(n, "Import") == 0) return Glyph::Import;
    if (std::strcmp(n, "CancelCommand") == 0) return Glyph::CancelCommand;
    if (std::strcmp(n, "Text") == 0) return Glyph::Text;
    if (std::strcmp(n, "SpecCheck") == 0) return Glyph::SpecCheck;
    if (std::strcmp(n, "LibraryProps") == 0) return Glyph::LibraryProps;
    if (std::strcmp(n, "StandardCatalog") == 0) return Glyph::StandardCatalog;
    if (std::strcmp(n, "BoltGasket") == 0) return Glyph::BoltGasket;
    if (std::strcmp(n, "CodeRule") == 0) return Glyph::CodeRule;
    if (std::strcmp(n, "Plus") == 0) return Glyph::Plus;
    if (std::strcmp(n, "Pencil") == 0) return Glyph::Pencil;
    if (std::strcmp(n, "FolderPlus") == 0) return Glyph::FolderPlus;
    if (std::strcmp(n, "ClearAll") == 0) return Glyph::ClearAll;
    if (std::strcmp(n, "PartPromoteRoot") == 0) return Glyph::PartPromoteRoot;
    if (std::strcmp(n, "PartLevelUp") == 0) return Glyph::PartLevelUp;
    if (std::strcmp(n, "PartLevelDown") == 0) return Glyph::PartLevelDown;
    if (std::strcmp(n, "Export") == 0) return Glyph::Export;
    if (std::strcmp(n, "Print") == 0) return Glyph::Print;
    if (std::strcmp(n, "Dimension") == 0) return Glyph::Dimension;
    if (std::strcmp(n, "Leader") == 0) return Glyph::Leader;
    if (std::strcmp(n, "FlowArrow") == 0) return Glyph::FlowArrow;
    if (std::strcmp(n, "SupportSingle") == 0) return Glyph::SupportSingle;
    if (std::strcmp(n, "SupportTwo") == 0) return Glyph::SupportTwo;
    if (std::strcmp(n, "WeldMark") == 0) return Glyph::WeldMark;
    if (std::strcmp(n, "AutoAnnotate") == 0) return Glyph::AutoAnnotate;
    if (std::strcmp(n, "AutoDimension") == 0) return Glyph::AutoDimension;
    if (std::strcmp(n, "DrawingStyle") == 0) return Glyph::DrawingStyle;
    if (std::strcmp(n, "TagNote") == 0) return Glyph::TagNote;
    if (std::strcmp(n, "WeldNumber") == 0) return Glyph::WeldNumber;
    if (std::strcmp(n, "WeldSettings") == 0) return Glyph::WeldSettings;
    if (std::strcmp(n, "Relayout") == 0) return Glyph::Relayout;
    if (std::strcmp(n, "ClearAnnotation") == 0) return Glyph::ClearAnnotation;
    if (std::strcmp(n, "CoordinateMark") == 0) return Glyph::CoordinateMark;
    if (std::strcmp(n, "CoordinateSet") == 0) return Glyph::CoordinateSet;
    if (std::strcmp(n, "CoordinateRecalc") == 0) return Glyph::CoordinateRecalc;
    if (std::strcmp(n, "BaseElevation") == 0) return Glyph::BaseElevation;
    if (std::strcmp(n, "AutoDimensionToggle") == 0) return Glyph::AutoDimensionToggle;
    if (std::strcmp(n, "FittingDimension") == 0) return Glyph::FittingDimension;
    if (std::strcmp(n, "Lock") == 0) return Glyph::Lock;
    if (std::strcmp(n, "RefreshWeld") == 0) return Glyph::RefreshWeld;
    if (std::strcmp(n, "ZoomIn") == 0) return Glyph::ZoomIn;
    if (std::strcmp(n, "ZoomOut") == 0) return Glyph::ZoomOut;
    if (std::strcmp(n, "FrameContent") == 0) return Glyph::FrameContent;
    if (std::strcmp(n, "DrawRegion") == 0) return Glyph::DrawRegion;
    if (std::strcmp(n, "BomRegion") == 0) return Glyph::BomRegion;
    if (std::strcmp(n, "BomGrid") == 0) return Glyph::BomGrid;
    if (std::strcmp(n, "PaneProject") == 0) return Glyph::PaneProject;
    if (std::strcmp(n, "PaneComponent") == 0) return Glyph::PaneComponent;
    if (std::strcmp(n, "PaneResource") == 0) return Glyph::PaneResource;
    if (std::strcmp(n, "PaneProperty") == 0) return Glyph::PaneProperty;
    if (std::strcmp(n, "PaneSegment") == 0) return Glyph::PaneSegment;
    if (std::strcmp(n, "LayoutSave") == 0) return Glyph::LayoutSave;
    if (std::strcmp(n, "LayoutReset") == 0) return Glyph::LayoutReset;
    if (std::strcmp(n, "NorthTopLeft") == 0) return Glyph::NorthTopLeft;
    if (std::strcmp(n, "NorthTopRight") == 0) return Glyph::NorthTopRight;
    if (std::strcmp(n, "NorthBottomLeft") == 0) return Glyph::NorthBottomLeft;
    if (std::strcmp(n, "NorthBottomRight") == 0) return Glyph::NorthBottomRight;
    if (std::strcmp(n, "AddFrame") == 0) return Glyph::AddFrame;
    if (std::strcmp(n, "UpdateFrame") == 0) return Glyph::UpdateFrame;
    if (std::strcmp(n, "UpdateSymbols") == 0) return Glyph::UpdateSymbols;
    if (std::strcmp(n, "Elbow") == 0) return Glyph::Elbow;
    if (std::strcmp(n, "Branch") == 0) return Glyph::Branch;
    return Glyph::None;
}

} // namespace glyphs
} // namespace nui
