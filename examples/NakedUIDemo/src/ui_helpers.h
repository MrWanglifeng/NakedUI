#pragma once

#include "nakedui/nakedui.h"
#include "pages.h"

// 三个页面共用的一点点骨架：卡片、说明行、表单行、整页滚动。
namespace demo {

// 卡片标题（12pt 粗体）
nui::Label* addCaption(nui::Widget* parent, nui::Layout* lay, const std::string& text);

// 卡片说明（9pt、次要色、自动换行）
nui::Label* addNote(nui::Widget* parent, nui::Layout* lay, const std::string& text);

// 一条水平内容行（返回行容器，调用方往 row->layout() 里塞控件）
nui::Widget* addRow(nui::Widget* parent, nui::Layout* lay, int spacing = 8);

// 一张卡片：Panel 默认底色 + 标题 + 说明，返回卡片
nui::Panel* addCard(nui::Widget* parent, nui::Layout* pageLay, const std::string& title,
                    const std::string& note, int stretch = 0);

// 整页：固定页头（标题 + 说明）+ 下方滚动内容。返回 ScrollArea，内容根节点从 outRoot 取。
nui::ScrollArea* makeScrolledPage(nui::Widget* page, nui::Panel** outRoot, const std::string& title,
                                 const std::string& subtitle,
                                 const nui::Margins& contentMargins = nui::Margins(24, 4, 24, 20));

// 表单一行：左边固定宽标签 + 右边可拉伸控件
nui::Label* addFormRow(nui::Widget* card, nui::Layout* lay, const std::string& text,
                       nui::Widget* control);

}   // namespace demo
