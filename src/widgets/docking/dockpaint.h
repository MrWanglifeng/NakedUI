#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/theme/style.h"

namespace nui {

class Widget;

namespace detail {

void paintDockButtonIcon(Canvas& canvas, IconId icon, const Rect& slot, Color color);

// 停靠体系的 Style 只有一个来源：往上找到 DockManager 取它那份；
// 找不到（独立 new 出来的 DockArea）就按当前主题现算一份，零分配、每帧直接读。
// 子部件一律走这个入口，不要在绘制里各读各的 theme()。
const DockStyle& dockStyleOf(const Widget& w);

}  // namespace detail
}  // namespace nui
