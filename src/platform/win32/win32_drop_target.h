// NakedUI - Win32 OLE 拖放（内部头，不进公共 API）
//
// 两件事分开看：
//   · install/uninstall —— 窗口作为**放置目标**（从资源管理器拖文件进来，带悬停反馈）
//   · beginFileDrag     —— 窗口作为**拖动源**（把文件拖出去给资源管理器/别的程序）
//
// 坐标一律是客户区物理像素，和 WM_MOUSEMOVE / WM_DROPFILES 的口径一致；
// DPI 换算在窗口层做，平台层不掺和。
#pragma once

#include <string>
#include <vector>

namespace nui {

class Window;

namespace win32drop {

// 在窗口上注册 IDropTarget。**要求调用线程已经 OleInitialize**，否则 RegisterDragDrop
// 会返回 CO_E_NOTINITIALIZED。
// 返回 false 表示注册失败：调用方必须保留 DragAcceptFiles 那条降级路径 ——
// 没有 OLE 拖放时至少还能靠 WM_DROPFILES 收文件，只是没有悬停反馈。
bool install(void* hwnd, Window* owner);
void uninstall(void* hwnd);

// DoDragDrop 把一组真实文件拖出去。utf8Paths 是 UTF-8 绝对路径。
// allowedEffects 用 DropEffect 位（Copy/Move/Link），返回是否真的放下了。
//
// 只支持 CF_HDROP（真实存在的文件）。压缩包里**尚未解压**的条目要靠
// CFSTR_FILEDESCRIPTORW + CFSTR_FILECONTENTS 延迟流，那需要数据源（解压引擎）配合，
// 归 Zip 项目那边实现，不在通用库里做。
bool beginFileDrag(void* hwnd, const std::vector<std::string>& utf8Paths, unsigned allowedEffects,
                   unsigned* resultEffect);

}  // namespace win32drop
}  // namespace nui
