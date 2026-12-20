// NakedUI - 总入口（一键全引）
//
// 公共头的组织与 src/ 同构：按层分组（core / anim / theme / data / model /
// graphics / concurrency / widgets）。分组只是"检索与依赖方向"的表达，
// 用户完全可以只引需要的单个头，例如：
//     #include "nakedui/graphics/canvas.h"
//     #include "nakedui/core/widget.h"
//
// 根层（include/nakedui/xxx.h）保留了一份转发壳，兼容 0.6 之前的老路径，
// deprecated since 0.6，计划 0.8 删除。新代码请直接用分组路径。
#pragma once

// ---- core：应用与窗口、控件树、事件、布局、脏区、信号、计时、绘制指令 ----
#include "core/application.h"
#include "core/window.h"
#include "core/widget.h"
#include "core/event.h"
#include "core/dispatch.h"
#include "core/dirty.h"
#include "core/signal.h"
#include "core/layout.h"
#include "core/placement.h"
#include "core/guard.h"
#include "core/timer.h"
#include "core/clock.h"
#include "core/engine.h"
#include "core/visual.h"
#include "core/visual_paint.h"
#include "core/tooltip.h"
#include "core/color.h"
#include "core/color_hsv.h"
#include "core/color_util.h"

// ---- anim：时间曲线与补间 ----
#include "anim/anim.h"
#include "anim/easing.h"

// ---- theme：主题 token 与样式函数 ----
#include "theme/theme.h"
#include "theme/style.h"

// ---- data：配置、文件、字符串、排序 ----
#include "data/json.h"
#include "data/settings.h"
#include "data/file.h"
#include "data/string.h"
#include "data/sort.h"
#include "data/file_watcher.h"

// ---- model：表格 / 树模型 ----
#include "model/table_model.h"
#include "model/tree_model.h"
#include "model/tree_proxy_model.h"
#include "model/vector_table_model.h"
#include "model/vector_tree_model.h"
#include "model/filter_table_model.h"

// ---- graphics：几何、路径、画布、位图、字体、图标 ----
#include "graphics/geometry.h"
#include "graphics/canvas.h"
#include "graphics/brush.h"
#include "graphics/path.h"
#include "graphics/stroke.h"
#include "graphics/transform.h"
#include "graphics/surface.h"
#include "graphics/display_list.h"
#include "graphics/image.h"
#include "graphics/font.h"
#include "graphics/glyphs.h"
#include "graphics/icon.h"
#include "graphics/svg.h"

// ---- concurrency：任务队列 ----
#include "concurrency/task_queue.h"

// ---- widgets：控件（单层，与 src/widgets 一致）----
#include "widgets/accordionwindow.h"
#include "widgets/accordionform.h"
#include "widgets/breadcrumb.h"
#include "widgets/button.h"
#include "widgets/checkbox.h"
#include "widgets/colorpicker.h"
#include "widgets/combobox.h"
#include "widgets/commandgroup.h"
#include "widgets/contentpanel.h"
#include "widgets/dialog.h"
#include "widgets/dockarea.h"
#include "widgets/dockautohide.h"
#include "widgets/dockcontainer.h"
#include "widgets/dockmanager.h"
#include "widgets/docktypes.h"
#include "widgets/dockwidget.h"
#include "widgets/expander.h"
#include "widgets/filterpanel.h"
#include "widgets/filedialog.h"
#include "widgets/fontcombobox.h"
#include "widgets/groupbox.h"
#include "widgets/image.h"
#include "widgets/label.h"
#include "widgets/lineedit.h"
#include "widgets/menu.h"
#include "widgets/panel.h"
#include "widgets/plaintextedit.h"
#include "widgets/popover.h"
#include "widgets/progressbar.h"
#include "widgets/ribbon.h"
#include "widgets/ribbonform.h"
#include "widgets/scrollarea.h"
#include "widgets/scrollbar.h"
#include "widgets/scrollview.h"
#include "widgets/segmented.h"
#include "widgets/sidebar.h"
#include "widgets/slider.h"
#include "widgets/spinbox.h"
#include "widgets/splitter.h"
#include "widgets/statusbar.h"
#include "widgets/switch.h"
#include "widgets/tableview.h"
#include "widgets/tabwidget.h"
#include "widgets/titlebar.h"
#include "widgets/titlebarbutton.h"
#include "widgets/chiprow.h"
#include "widgets/toast.h"
#include "widgets/notification.h"
#include "widgets/toolbar.h"
#include "widgets/treeview.h"
#include "widgets/virtuallist.h"
