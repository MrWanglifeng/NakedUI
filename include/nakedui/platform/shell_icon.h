// NakedUI - Windows Shell 文件类型图标
//
// 要的是"资源管理器里看到的那个图标"：.zip 就是压缩包的样子，.docx 就是 Word 的样子，
// 目录有目录的样子。拿不到就退化成通用文件图标，绝不让列表里出现一排空白。
//
// 为什么不自己画一套图标：文件类型是无穷的（用户装个软件就多几种），
// 只有 Shell 知道每个扩展名归谁。自己维护一份映射表，半年后就全是过期项。
//
// 和 PipeUI 的 ShellFileIconProvider 同源，两处关键结论直接沿用：
//   1. 不依赖 libuuid 导出的 IID_IImageList，自己带一份 GUID（MinGW 工具链不一定导）；
//   2. 缓存要分两层、按 iIcon 索引去重 —— 几千个 .dll 在系统图像列表里是同一个索引，
//      按路径缓存会全 miss（WinSxS 下 25000 个目录就是 19 秒，实测）。
#pragma once

#include "nakedui/graphics/image.h"

#include <string>
#include <string_view>

namespace nui {

// 系统图像列表的四档。数值**不**对应 SHIL_*（Jumbo 是 SHIL_JUMBO=4，这里是 3），
// 映射写在 .cpp 里：公共头不能 include windows.h，会把 min/max 宏和成堆 typedef
// 泄进每一个包含它的 TU。
enum class ShellIconSize {
    Small = 0,       // 16×16
    Large = 1,       // 32×32  （列表视图的默认档）
    ExtraLarge = 2,  // 48×48
    Jumbo = 3,       // 256×256（Vista+；系统给不了会回落到 ExtraLarge）
};

// 路径一律 UTF-8，与 nui::file 的约定一致。
// 不存在的路径也能取到图标（按扩展名走通用图标），保存对话框预填名字的场景靠这条。
ImageRef shellIconForPath(std::string_view path, ShellIconSize size = ShellIconSize::Large);

// "zip" / ".zip" 都收，大小写不敏感。列目录时按扩展名批量取图标走这条 ——
// 比一个文件一条 Path 快，而且不需要文件真实存在。
ImageRef shellIconForExtension(std::string_view extension, ShellIconSize size = ShellIconSize::Large);

ImageRef shellIconFolder(ShellIconSize size = ShellIconSize::Large);
ImageRef shellIconFile(ShellIconSize size = ShellIconSize::Large);
ImageRef shellIconDrive(ShellIconSize size = ShellIconSize::Large);

// 换 DPI / 系统换图标包后想重新取时调用。缓存本身有上限，正常用不着清。
void clearShellIconCache();

} // namespace nui
