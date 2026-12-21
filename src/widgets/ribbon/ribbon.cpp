#include "nakedui/core/language.h"
#include <array>
// NakedUI - 功能区（Ribbon）实现  v1.42
//
// 几何口径（改之前先看这几条，都是从 PipeUI 的 RibbonPage / RibbonMetrics 搬来的语义）：
//   1. 页高 = 项区 contentHeight + 底部组标题 titleHeight + 上下 6dp 呼吸；
//      项区在"页高 - titleHeight"里居中，组标题永远贴着底边。这三个数都来自
//      `resolveRibbon(theme, density)`，本文件不再自己推第二套。
//   2. 组不是控件，是"一段绘制 + 一个矩形"。组内项按列摆：大项独占一整列，
//      小项在列内从上往下堆、堆满 rows 换列；rows 由 contentHeight 反推（密度是权威）。
//   3. 组宽 = 左右 groupPadX + 内容宽；组与组之间只画一根 divider。
//   4. 放不下时（AutoCollapse）**从末尾往前**把整组折叠成"组名按钮"（竖排组名 +
//      悬停下划线），点开是该组的 chip 面板；连按钮都排不下才继续收进右端「»」。
//   5. 溢出按钮 / 滚动箭头的宽度必须先扣掉再判"放得下"——顺序反了就会出现
//      "刚好差 20px 不溢出、但「»」把最后一组盖住"（Toolbar 踩过同一个坑）。
//   6. ScrollCompact 档不折叠：所有项单行（大项退化成小项），越过页宽的靠箭头 / 滚轮横翻。
#include "nakedui/widgets/ribbon.h"
#include "nakedui/anim/hover.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "platform/platform.h"

#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/popup_window.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/widgets/commandgroup.h"
#include "nakedui/widgets/chiprow.h"
#include "../motion_util.h"
#include "../page_transition.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <unordered_map>

#include "nakedui/data/json.h"
#include <utility>
#include <vector>

// 大按钮标签断行（定义在文件后部，RibbonPage::paint 先用）
namespace nui {
static void wrapLargeLabel(Canvas& c, const FontSpec& font, float sc, const std::string& text, int availW,
                           int maxLines, std::string& l1, std::string& l2);
}

namespace nui {

namespace {

// 画廊 chip 的左右内边距
constexpr int kChipPadX = 8;
// 画廊：条目区四周留白 / 相邻格子间隙（口径照 PipeUI RibbonGallery.cpp 的
// kItemPadding=4 / kItemGap=3 / kItemPaddingV=4）
constexpr int kGalleryPad = 4;
constexpr int kGalleryGap = 3;
// 画廊首屏固定两列（展开网格的默认列数，见 Item::columns）
constexpr int kGalleryCols = 2;

// 翻页箭头的**命中区**必须跟"看得见的那块"一致：箭头块贴满页高、外侧两个角落在
// 功能区卡片上，而卡片是圆角的 —— 圆角切掉的那两个小三角里其实什么都没有，鼠标飘
// 过去却会点亮箭头（用户反馈"圆角之外不显示但能 hover"就是这个）。这里按卡片圆角
// 把外侧两个角抠掉，绘制和命中共用同一份圆角口径。
bool scrollBandContains(const Rect& r, int radiusPx, bool roundRight, const Point& p) {
    if (!r.contains(p)) return false;
    const int rr = std::max(0, std::min(radiusPx, std::min(r.w, r.h) / 2));
    if (rr <= 0) return true;
    const int cx = roundRight ? r.right() - rr : r.x + rr;   // 圆角圆心 x
    const bool inCornerColumn = roundRight ? p.x > cx : p.x < cx;
    if (!inCornerColumn) return true;
    const int cyTop = r.y + rr;
    const int cyBot = r.bottom() - rr;
    const int cy = p.y < cyTop ? cyTop : (p.y > cyBot ? cyBot : -1);
    if (cy < 0) return true;
    const double dx = static_cast<double>(p.x - cx);
    const double dy = static_cast<double>(p.y - cy);
    return dx * dx + dy * dy <= static_cast<double>(rr) * static_cast<double>(rr);
}

} // namespace

// ======================================================================
// RibbonCommandRegistry 的搜索和 KeyTip 派生，公共状态与触发逻辑在 core/command.cpp。

// 本库没有 ICU，做不了完整 NFKC；把命令搜索实际会遇到的差异折掉：
// 全角 ASCII（U+FF01–FF5E）→ 半角、全角空格（U+3000）→ 空格、ASCII 字母小写。
// 中文本身没有大小写，全角数字/字母/标点是中文输入法最常见的"打出来搜不到"。
std::string RibbonCommandRegistry::foldForSearch(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(std::tolower(c)));
            ++i;
            continue;
        }
        // UTF-8 解码一个码点
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > text.size()) len = text.size() - i;
        unsigned int cp = 0;
        if (len == 2) cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
        else if (len == 3)
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
        else if (len == 4)
            cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(text[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(text[i + 3]) & 0x3Fu);
        if (cp >= 0xFF01 && cp <= 0xFF5E) {
            char half = static_cast<char>(cp - 0xFF01 + 0x21);
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(half))));
        } else if (cp == 0x3000) {
            out.push_back(' ');
        } else {
            out.append(text, i, len);
        }
        i += len;
    }
    return out;
}

int RibbonCommandRegistry::searchScore(const RibbonCommand& cmd, const std::string& pageTitle,
                                       const std::string& query) {
    const std::string q = foldForSearch(query);
    if (q.empty()) return 1;   // 空查询：全部命中，保持原序
    const std::string title = foldForSearch(cmd.text);
    const std::string category = foldForSearch(cmd.category);
    const std::string shortcut = foldForSearch(cmd.shortcut);
    const std::string page = foldForSearch(pageTitle);
    const std::string idText = std::to_string(cmd.id);

    if (title == q) return 1000;
    if (!title.empty() && title.rfind(q, 0) == 0) return 900;
    if (title.find(q) != std::string::npos) return 800;
    // 快捷键：去掉空格和加号后整串相等也算，用户常打 "ctrls" / "ctrl shift s"
    auto strip = [](const std::string& s) {
        std::string r;
        for (char ch : s) {
            if (ch == ' ' || ch == '+' || ch == '\t' || ch == '-') continue;
            r.push_back(ch);
        }
        return r;
    };
    const std::string qs = strip(q);
    if (!shortcut.empty() && !qs.empty() && strip(shortcut) == qs) return 700;
    if (idText == q) return 650;
    if (!category.empty() && category.find(q) != std::string::npos) return 600;
    if (!shortcut.empty() && shortcut.find(q) != std::string::npos) return 500;
    if (!page.empty() && page.find(q) != std::string::npos) return 400;
    return 0;
}

// 派生规则跟 PipeUI deriveKeyTip 一个思路：能给显式 KeyTip 就给，给不出就取文本第一个
// "可当字母的字符"——ASCII 字母直接大写，汉字整字（+ 后面若紧跟字母也带上）。
std::string RibbonCommandRegistry::deriveKeyTip(const std::string& text) {
    size_t i = 0;
    // 跳过前导空白与常见前缀（"&" 是 Windows 菜单的助记符标记）
    while (i < text.size() && (text[i] == ' ' || text[i] == '&' || text[i] == '\t')) ++i;
    if (i >= text.size()) return std::string();
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) {
        char up = static_cast<char>(std::toupper(c));
        return std::string(1, up);
    }
    // 汉字：整字（3 字节 UTF-8）
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > text.size()) len = text.size() - i;
    return text.substr(i, len);
}

std::string RibbonCommandRegistry::keyTipOf(int id) const {
    const RibbonCommand* c = find(id);
    if (!c) return std::string();
    if (!c->keyTip.empty()) return c->keyTip;
    return deriveKeyTip(c->text);
}

// ======================================================================
// RibbonChipPopup：组面板 / 画廊展开共用的一块浮层
//
// 一行一个 chip（图标 + 文字），按列数换行；可以带小节标题（画廊用），
// 也可以只有一条通栏标题（组面板用）。点中 chip 发 chosen(id) 并自己关掉。
// ======================================================================

class RibbonChipPopup : public Widget {
public:
    struct Entry {
        int id = 0;
        std::string text;
        IconId icon = IconId::None;
        bool checked = false;
        bool enabled = true;
        std::string section;
        ImageRef bitmapIcon;
    };

    RibbonChipPopup(std::string title, std::vector<Entry> entries, int columns)
        : title_(std::move(title)), entries_(std::move(entries)), columns_(columns) {
        setClipRadius(dp(6));
    }

    static RibbonChipPopup* popupAt(Widget* owner, const Rect& anchorRect, std::string title,
                                    std::vector<Entry> entries, int columns) {
        if (!owner || !owner->window()) return nullptr;
        Window* w = owner->window();
        auto* p = new RibbonChipPopup(std::move(title), std::move(entries), columns);
        if (w->usesTopLevelPopups()) {
            const Rect ow = owner->windowRect();
            const Rect anchorLocal(anchorRect.x - ow.x, anchorRect.y - ow.y, anchorRect.w, anchorRect.h);
            PopupWindow* host = createTopLevelPanel(w, p, owner, anchorLocal, Placement::Below, 0, 4, 0,
                                                    true, true);
            if (!host) {
                delete p;
                return nullptr;
            }
            p->popupHost_ = host;
            host->show();
            return p;
        }
        const Size want = p->sizeHint();
        const PlacementResult pr =
            placeOverlay(anchorRect, want, Size(w->width(), w->height()), Placement::Below, 0, dpMargin(p));
        p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
        w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
        const Rect ow = owner->windowRect();
        const Rect anchorLocal(anchorRect.x - ow.x, anchorRect.y - ow.y, anchorRect.w, anchorRect.h);
        w->trackOverlayAnchor(p, owner, anchorLocal, [p, w](const Rect& ar) {
            const Size sz = p->sizeHint();
            const PlacementResult next =
                placeOverlay(ar, sz, Size(w->width(), w->height()), Placement::Below, 0, dpMargin(p));
            p->setGeometry(Rect(next.pos.x, next.pos.y, sz.w, sz.h));
        });
        return p;
    }

    const RibbonStyle& style() const {
        if (styleDirty_) {
            styleDirty_ = false;
            style_ = resolveRibbon(theme(), RibbonDensity::Normal);
        }
        return style_;
    }

    void notifyStyleChanged() override {
        styleDirty_ = true;
        dirty_ = true;
        updateGeometry();
        update();
    }

    Size sizeHint() const override {
        recompute();
        return size_;
    }
    Size minimumSizeHint() const override { return sizeHint(); }
    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(8); }

    void paint(Canvas& c) override {
        recompute();
        const RibbonStyle& s = style();
        const Rect all(0, 0, width(), height());
        const int radius = std::max(0, s.radius);
        // 弹层底板钩子：留空走库内默认两笔（popupBg → popupBorder），像素不变
        if (s.popupShape) {
            VisualState vs;
            vs.enabled = isEnabled();
            s.popupShape.call(c, all, vs);
        } else {
            if (s.popupBg.a > 0) c.fillRoundRect(all, radius, s.popupBg);
            if (s.popupBorder.a > 0)
                c.strokeRoundRect(all, radius, s.popupBorder, std::max(1, visualStroke(c, 1)));
        }

        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = s.fontPt;
        FontSpec sf = f;
        sf.pointSize = s.titlePt;
        const int iconPx = dp(std::max(1, s.popupIcon));
        const int iconGap = dp(std::max(0, s.iconGap));
        const int chipRadius = std::max(2, s.radius - 1);

        for (size_t i = 0; i < cells_.size(); ++i) {
            const Cell& cell = cells_[i];
            if (cell.header) {
                c.setFont(sf);
                c.drawText(cell.r, cell.text, s.groupTitle, AlignLeft | AlignVCenter | TextClip);
                continue;
            }
            const Entry& e = entries_[static_cast<size_t>(cell.entry)];
            const float hot = e.enabled ? popupFade_.level(cell.entry + 1) : 0.f;
            if (e.checked) c.fillRoundRect(cell.r, chipRadius, s.btnBgChecked);
            else if (hot) c.fillRoundRect(cell.r, chipRadius, s.chipBgHover.withAlpha(int(hot * s.chipBgHover.a)));
            const Color fg = e.enabled ? s.text : s.textDisabled;
            int left = cell.r.x + dp(kChipPadX);
            if ((e.icon != IconId::None || static_cast<bool>(e.bitmapIcon)) && iconPx > 0) {
                if (e.bitmapIcon) {
                    const ImageRef draw = e.enabled ? e.bitmapIcon : grayscaleImage(e.bitmapIcon);
                    const Rect dst(left, cell.r.y + (cell.r.h - iconPx) / 2, iconPx, iconPx);
                    c.drawImage(draw, Rect(0, 0, draw->width, draw->height), dst, 1.f,
                                ImageQuality::Box);
                } else {
                    const PathRef g = iconPaintGeometry(e.icon, iconPx, std::max(1.f, iconPx / 10.f));
                    if (g) {
                        c.fillPath(g,
                                   Point(static_cast<float>(left),
                                         static_cast<float>(cell.r.y + (cell.r.h - iconPx) / 2)),
                                   e.enabled ? (e.checked ? s.tabIndicator : s.icon) : s.textDisabled);
                    }
                }
                left += iconPx + iconGap;
            }
            if (!e.text.empty()) {
                c.setFont(f);
                c.drawText(Rect(left, cell.r.y, std::max(0, cell.r.right() - dp(kChipPadX) - left),
                                cell.r.h),
                           e.text, fg, AlignLeft | AlignVCenter | TextEllipsis | TextClip);
            }
        }
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        recompute();
        const int idx = cellAt(e.pos());
        if (idx != hover_) {
            hover_ = idx;
            popupFade_.move(this, idx + 1, {theme().motionFastMs, ease::outCubic()});
            update();
        }
        return false;
    }

    bool mousePressEvent(MouseEvent& e) override {
        recompute();
        press_ = cellAt(e.pos());
        if (press_ >= 0) {
            e.accept();
            return true;
        }
        return false;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        const int was = press_;
        press_ = -1;
        if (was >= 0 && cellAt(e.pos()) == was) {
            activate(was);
            e.accept();
            return true;
        }
        return was >= 0;
    }

    bool keyPressEvent(KeyEvent& e) override {
        if (e.key() != Key_Escape) return false;
        dismissSelf();
        e.accept();
        return true;
    }

    void leaveEvent() override {
        if (hover_ == -1) return;
        hover_ = -1;
        popupFade_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
        update();
    }

    Signal<int> chosen;

private:
    struct Cell {
        Rect r;
        int entry = -1;   // <0 = 小节 / 标题行
        bool header = false;
        std::string text;
    };

    static int dpMargin(Widget* w) { return w ? w->dp(4) : 4; }

    void recompute() const {
        if (!dirty_) return;
        dirty_ = false;
        const RibbonStyle& s = style();
        const int pad = dp(std::max(2, s.popupPad));
        const int gap = dp(std::max(2, s.popupGap));
        const int rowH = dp(std::max(1, s.smallRowH + 2));
        const int iconPx = dp(std::max(1, s.popupIcon));
        const int iconGap = dp(std::max(0, s.iconGap));
        const int cols = std::max(1, columns_);
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = s.fontPt;
        const float sc = scaleFactor();

        int chipW = dp(72);
        for (const Entry& e : entries_) {
            const std::string label = e.text.empty() ? nui::tr("ribbon.item") : e.text;
            int w = measureTextStandalone(label, f, sc).w + dp(kChipPadX) * 2;
            if (e.icon != IconId::None) w += iconPx + iconGap;
            chipW = std::max(chipW, w);
        }
        const int gridW = cols * chipW + (cols - 1) * gap;

        cells_.clear();
        int y = pad;
        if (!title_.empty()) {
            const int th = measureTextStandalone(title_, f, sc).h + dp(6);
            cells_.push_back(Cell{Rect(pad, y, gridW, th), -1, true, title_});
            y += th + dp(2);
        }

        std::string lastSection;
        bool hasSection = false;
        int col = 0;
        for (size_t i = 0; i < entries_.size(); ++i) {
            const Entry& e = entries_[i];
            if (!e.section.empty() && (!hasSection || e.section != lastSection)) {
                if (col != 0) {
                    y += rowH + gap;
                    col = 0;
                }
                const int sh = measureTextStandalone(e.section, f, sc).h + dp(4);
                cells_.push_back(Cell{Rect(pad, y, gridW, sh), -1, true, e.section});
                y += sh;
                lastSection = e.section;
                hasSection = true;
            }
            cells_.push_back(
                Cell{Rect(pad + col * (chipW + gap), y, chipW, rowH), static_cast<int>(i), false, e.text});
            ++col;
            if (col >= cols) {
                col = 0;
                y += rowH + gap;
            }
        }
        if (col != 0) y += rowH + gap;
        size_ = Size(pad * 2 + gridW, y + pad);
    }

    int cellAt(const Point& p) const {
        for (const Cell& cell : cells_) {
            if (!cell.header && cell.entry >= 0 && cell.r.contains(p)) return cell.entry;
        }
        return -1;
    }

    void activate(int entry) {
        if (entry < 0 || entry >= static_cast<int>(entries_.size())) return;
        if (!entries_[static_cast<size_t>(entry)].enabled) return;
        const int id = entries_[static_cast<size_t>(entry)].id;
        // 先关再发：回调里可能又要开一个新浮层（比如点到画廊里的另一组）
        dismissSelf();
        chosen.emit(id);
    }

    void dismissSelf() {
        if (popupHost_) {
            if (popupHost_->guard().alive()) popupHost_->dismiss();
            return;
        }
        if (Window* w = window()) w->closeOverlay(this);
    }

    PopupWindow* popupHost_ = nullptr;
    std::string title_;
    std::vector<Entry> entries_;
    int columns_ = 4;
    detail::ItemHover<int> popupFade_;
    int hover_ = -1;
    int press_ = -1;

    mutable RibbonStyle style_;
    mutable bool styleDirty_ = true;
    mutable bool dirty_ = true;
    mutable std::vector<Cell> cells_;
    mutable Size size_;
};

// ======================================================================
// RibbonGroupPanel：折叠组点开后的"流式组面板"（PipeUI：Popover 里放真组）
//
// 和 chip 列表的区别：这里画的是**真实的组**——项按原档位（大项图标上/文字下、
// 小项图标左/文字右）从左到右排，排不下换行；行高固定 = 内容高度；底部保留组名。
// 这样展开面板和主条里那一组长得一模一样，只是宽度由弹层决定（PipeUI 的 flow 模式）。
// ======================================================================

class RibbonGroupPanel : public Widget {
public:
    struct Entry {
        int index = -1;   // RibbonPage 里的项下标
        int id = 0;
        std::string text;
        IconId icon = IconId::None;
        int kind = 0;     // 1=large 2=medium 3=small（与 RibbonItemKind 对应的大/中/小）
        bool checked = false;
        bool enabled = true;
        bool checkBox = false;   // 勾选项：面板里也画勾选框（和页面里同一个外观函数）
        // 真控件（addWidget 挂进来的输入框之类）：面板里画一个"占位输入框"，
        // 点它 = 展开这一组并把焦点交回控件本体。以前这类项直接被过滤掉，
        // 组里只有一个输入框时整个面板就没内容，点了箭头什么都不弹。
        bool field = false;
        Widget* widget = nullptr;
        std::string hint;
        ImageRef bitmapIcon;
    };

    RibbonGroupPanel(std::string title, std::vector<Entry> entries, int wantWidth)
        : title_(std::move(title)), entries_(std::move(entries)), wantWidth_(wantWidth) {
        setClipRadius(dp(6));
    }

    static RibbonGroupPanel* popupAt(Widget* owner, const Rect& anchorRect, std::string title,
                                     std::vector<Entry> entries, int wantWidth) {
        if (!owner || !owner->window()) return nullptr;
        Window* w = owner->window();
        auto* p = new RibbonGroupPanel(std::move(title), std::move(entries), wantWidth);
        if (w->usesTopLevelPopups()) {
            const Rect ow = owner->windowRect();
            const Rect anchorLocal(anchorRect.x - ow.x, anchorRect.y - ow.y, anchorRect.w, anchorRect.h);
            PopupWindow* host = createTopLevelPanel(w, p, owner, anchorLocal, Placement::Below, 0, 8, 0,
                                                    true, true);
            if (!host) {
                delete p;
                return nullptr;
            }
            p->popupHost_ = host;
            p->ensureFieldEditors();
            p->layoutFieldEditors();
            host->show();
            return p;
        }
        const Size want = p->sizeHint();
        const PlacementResult pr = placeOverlay(anchorRect, want, Size(w->width(), w->height()),
                                                Placement::Below, 0, p->dp(8));
        p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
        w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
        const Rect ow = owner->windowRect();
        const Rect anchorLocal(anchorRect.x - ow.x, anchorRect.y - ow.y, anchorRect.w, anchorRect.h);
        w->trackOverlayAnchor(p, owner, anchorLocal, [p, w](const Rect& ar) {
            const Size sz = p->sizeHint();
            const PlacementResult next =
                placeOverlay(ar, sz, Size(w->width(), w->height()), Placement::Below, 0, p->dp(8));
            p->setGeometry(Rect(next.pos.x, next.pos.y, sz.w, sz.h));
            p->layoutFieldEditors();
        });
        p->ensureFieldEditors();
        p->layoutFieldEditors();
        return p;
    }

    const RibbonStyle& style() const {
        if (styleDirty_) {
            styleDirty_ = false;
            style_ = resolveRibbon(theme(), RibbonDensity::Normal);
        }
        return style_;
    }

    void notifyStyleChanged() override {
        styleDirty_ = true;
        dirty_ = true;
        updateGeometry();
        update();
    }

    Size sizeHint() const override {
        recompute();
        return size_;
    }
    Size minimumSizeHint() const override { return sizeHint(); }
    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(8); }

    void paint(Canvas& c) override {
        recompute();
        const RibbonStyle& s = style();
        const Rect all(0, 0, width(), height());
        const int radius = std::max(0, s.radius);
        // 弹层底板钩子：留空走库内默认两笔（popupBg → popupBorder），像素不变
        if (s.popupShape) {
            VisualState vs;
            vs.enabled = isEnabled();
            s.popupShape.call(c, all, vs);
        } else {
            if (s.popupBg.a > 0) c.fillRoundRect(all, radius, s.popupBg);
            if (s.popupBorder.a > 0)
                c.strokeRoundRect(all, radius, s.popupBorder, std::max(1, visualStroke(c, 1)));
        }

        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = s.fontPt;
        FontSpec tf = f;
        tf.pointSize = s.titlePt;

        const int iconLarge = dp(std::max(1, s.iconLarge));
        const int iconMedium = dp(std::max(1, s.iconMedium));
        const int iconSmall = dp(std::max(1, s.iconSmall));
        const int lineW = std::max(1, visualStroke(c, 1));

        for (size_t i = 0; i < entries_.size(); ++i) {
            const Rect r = cells_[i];
            if (r.isEmpty()) continue;
            const Entry& e = entries_[static_cast<size_t>(i)];
            // 这一格如果是真控件（输入框），整格交给子控件自己画：面板只画背景的话，
            // 底色矩形（整格）跟里面的输入框（内缩 2/3dp）会差一圈，hover 一亮就露馅。
            if (isRealCell(static_cast<int>(i))) continue;
            const bool hot = e.enabled && hover_ == static_cast<int>(i);
            const float level = e.enabled ? popupFade_.level(static_cast<int>(i) + 1) : 0.f;
            const bool press = e.enabled && press_ == static_cast<int>(i);
            Color bg(0, 0, 0, 0);
            if (press) bg = s.btnBgPressed;
            else if (e.checked) bg = s.btnBgChecked;
            else if (level > 0) bg = s.btnBgHover.withAlpha(int(s.btnBgHover.a * level));
            if (bg.a > 0) {
                const Rect br = r.adjusted(dp(1), dp(1), dp(1), dp(1));
                c.fillRoundRect(br.w > 0 && br.h > 0 ? br : r, std::max(2, s.radius - 1), bg);
            }
            const Color fg = e.enabled ? (e.checked ? s.tabIndicator : s.text) : s.textDisabled;
            const Color ic = e.enabled ? (e.checked ? s.tabIndicator : s.icon) : s.textDisabled;

            // 真控件的替身：装不下真 LineEdit 的（不是 LineEdit 的控件类型）才走占位框
            if (e.field) {
                const LineEditStyle ls = resolveLineEdit(theme());
                const int rr = std::max(2, ls.radius);
                const Rect box = r.adjusted(dp(2), dp(2), dp(2), dp(2));
                if (box.w <= 0 || box.h <= 0) continue;
                if (ls.bg.a > 0) c.fillRoundRect(box, rr, ls.bg);
                c.strokeRoundRect(box, rr, detail::mix01(ls.border, ls.borderFocus, level),
                                  std::max(1, visualStroke(c, ls.borderWidth)));
                if (!e.hint.empty()) {
                    c.setFont(f);
                    c.drawText(Rect(box.x + dp(std::max(4, ls.padX)), box.y,
                                    std::max(0, box.w - dp(std::max(4, ls.padX)) * 2), box.h),
                               e.hint, ls.placeholder, AlignLeft | AlignVCenter | TextEllipsis | TextClip);
                }
                continue;
            }

            auto drawIcon = [&](int left, int top, int boxW, int boxH, int px) {
                // 勾选项：走外观层（和页面里、菜单里、表格里同一个 paintCheckVisual）
                if (e.checkBox) {
                    const CheckStyle cs = resolveCheck(theme());
                    const int bs = std::min(visualDp(c, cs.boxSize), std::min(boxW, boxH));
                    const Rect b(left + (boxW - bs) / 2, top + (boxH - bs) / 2, bs, bs);
                    VisualState vs;
                    vs.enabled = e.enabled;
                    vs.hovered = hot;
                    vs.hover01 = level;
                    paintCheckVisual(c, b, theme(), cs, vs, e.checked ? 1.f : 0.f, false,
                                     CheckShape::Box, std::string(), Rect(), 0);
                    return;
                }
                if (px <= 0 || boxW <= 0 || boxH <= 0) return;
                if (e.icon == IconId::None && !e.bitmapIcon) return;
                if (e.bitmapIcon) {
                    const ImageRef draw = e.enabled ? e.bitmapIcon : grayscaleImage(e.bitmapIcon);
                    const Rect dst(left + (boxW - px) / 2, top + (boxH - px) / 2, px, px);
                    c.drawImage(draw, Rect(0, 0, draw->width, draw->height), dst, 1.f,
                                ImageQuality::Box);
                    return;
                }
                const PathRef g = iconPaintGeometry(e.icon, px, std::max(1.f, px / 10.f));
                if (!g) return;
                c.fillPath(g, Point(static_cast<float>(left + (boxW - px) / 2),
                                    static_cast<float>(top + (boxH - px) / 2)),
                           ic);
            };

            if (e.kind == 1) {
                // 大项：图标居中在上、文字居中在下
                const int textH = e.text.empty() ? 0 : measureTextStandalone(e.text, f, scaleFactor()).h;
                const int totalH = iconLarge + (textH > 0 ? dp(2) + textH : 0);
                const int top = r.y + std::max(0, (r.h - totalH) / 2);
                drawIcon(r.x + dp(2), top, std::max(0, r.w - dp(4)), iconLarge, iconLarge);
                if (textH > 0) {
                    c.setFont(f);
                    c.drawText(Rect(r.x + dp(2), top + iconLarge + dp(2), std::max(0, r.w - dp(4)), textH),
                               e.text, fg, AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
                }
            } else {
                // 中项 / 小项：图标左、文字右
                const int px = e.kind == 2 ? iconMedium : iconSmall;
                int left = r.x + s.spacing / 2;
                if (e.icon != IconId::None || e.checkBox) {
                    drawIcon(left, r.y, px, r.h, px);
                    left += px + s.spacing / 2;
                }
                if (!e.text.empty() && r.right() > left) {
                    c.setFont(f);
                    c.drawText(Rect(left, r.y, std::max(0, r.right() - s.spacing / 2 - left), r.h),
                               e.text, fg, AlignLeft | AlignVCenter | TextEllipsis | TextClip);
                }
            }
            (void)iconMedium;
            (void)iconSmall;
            (void)lineW;
        }

        // 底部组名（flow 模式也画标题，PipeUI layoutShowTitle = true）
        if (!title_.empty() && !titleRect_.isEmpty()) {
            c.setFont(tf);
            c.drawText(titleRect_, title_, s.groupTitle, AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
        }
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        recompute();
        const int idx = cellAt(e.pos());
        if (idx != hover_) {
            hover_ = idx;
            popupFade_.move(this, idx + 1, {theme().motionFastMs, ease::outCubic()});
            update();
        }
        return false;
    }

    bool mousePressEvent(MouseEvent& e) override {
        recompute();
        const int hit = cellAt(e.pos());
        press_ = hit;
        if (hit >= 0) {
            // 面板里点了别的格子：把键盘焦点从输入框收回来（否则光标还在框里闪，
            // 看上去像"点了别处没生效"）
            if (Window* w = window()) w->setFocusWidget(this);
            e.accept();
            return true;
        }
        // 点面板空白：真控件要跟着失焦。面板是浮层，焦点本来就在它里面的子控件上，
        // 浮层不吃这一下的话，输入框的光标会一直留着 —— 这就是"点空白处不能失焦"。
        if (Window* w = window()) w->setFocusWidget(nullptr);
        e.accept();
        return true;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        const int was = press_;
        press_ = -1;
        if (was >= 0 && cellAt(e.pos()) == was) {
            activate(was);
            e.accept();
            return true;
        }
        return was >= 0;
    }

    bool keyPressEvent(KeyEvent& e) override {
        if (e.key() != Key_Escape) return false;
        dismissSelf();
        e.accept();
        return true;
    }

    void leaveEvent() override {
        if (hover_ == -1) return;
        hover_ = -1;
        popupFade_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
        update();
    }

    Signal<int> chosen;   // 发的是 RibbonPage 的项下标
    Signal<Widget*> fieldActivated;   // 面板里点了"真控件的替身"：把焦点交还控件

private:
    int cellAt(const Point& p) const {
        for (size_t i = 0; i < cells_.size(); ++i)
            if (cells_[i].contains(p)) return static_cast<int>(i);
        return -1;
    }

    void activate(int i) {
        if (i < 0 || i >= static_cast<int>(entries_.size())) return;
        const Entry& e = entries_[static_cast<size_t>(i)];
        if (!e.enabled) return;
        // 真控件的替身：这一格挂着真输入框就**不关面板**，把焦点给它，就地打字；
        // 没有真输入框（不是 LineEdit 的控件类型）才退回"关面板 + 展开组 + 交还焦点"。
        if (e.field) {
            if (LineEdit* edit = fieldEditAt(i)) {
                edit->setFocus();
                return;
            }
            dismissSelf();
            fieldActivated.emit(e.widget);
            return;
        }
        dismissSelf();
        chosen.emit(e.index);
    }

    void dismissSelf() {
        if (popupHost_) {
            if (popupHost_->guard().alive()) popupHost_->dismiss();
            return;
        }
        if (Window* w = window()) w->closeOverlay(this);
    }

    PopupWindow* popupHost_ = nullptr;
    LineEdit* fieldEditAt(int cell) const {
        for (size_t k = 0; k < fieldCells_.size(); ++k)
            if (fieldCells_[k] == cell) return fieldEdits_[k];
        return nullptr;
    }

    bool isRealCell(int cell) const {
        for (int c : fieldCells_)
            if (c == cell) return true;
        return false;
    }

    void recompute() const {
        if (!dirty_) return;
        dirty_ = false;
        const RibbonStyle& s = style();
        const float sc = scaleFactor();
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = s.fontPt;
        FontSpec tf = f;
        tf.pointSize = s.titlePt;

        const int pad = s.spacing;   // PipeUI flowGroupPadding*2 + popupPadding 的合力，实测 8~12
        const int contentH = dp(std::max(1, s.contentHeight));
        const int iconLarge = dp(std::max(1, s.iconLarge));
        const int iconMedium = dp(std::max(1, s.iconMedium));
        const int iconSmall = dp(std::max(1, s.iconSmall));

        // 每项的自然宽：大项按"图标/文字取宽"，小项按"图标 + 间距 + 文字"，
            // 真控件按"占位输入框的合理宽"（比按钮宽，毕竟它是个输入框）
            std::vector<int> w(entries_.size(), 0);
            for (size_t i = 0; i < entries_.size(); ++i) {
                const Entry& e = entries_[i];
                if (e.field) {
                    w[i] = std::max(dp(164), s.spacing * 13);
                    continue;
                }
                const std::string label = e.text.empty() ? nui::tr("ribbon.item") : e.text;
                const int textW = measureTextStandalone(label, f, sc).w;
                if (e.kind == 1) {
                    w[i] = std::max(iconLarge + dp(10), textW + dp(10));
                } else {
                    const int px = e.kind == 2 ? iconMedium : iconSmall;
                    w[i] = s.spacing + (e.icon != IconId::None || e.checkBox ? px + s.spacing / 2 : 0) +
                           textW + s.spacing / 2;
                }
                w[i] = std::max(w[i], dp(38));
            }

        // 面板宽度：取"用户给的期望宽"和"最宽一项 + 两边留白"，夹在 240 ~ 屏宽-80
        int maxItem = dp(38);
        for (int v : w) maxItem = std::max(maxItem, v);
        Window* win = window();
        const int screenLimit = win ? std::max(dp(240), win->width() - dp(80)) : dp(600);
        int panelW = std::max(wantWidth_, maxItem + pad * 2);
        panelW = std::max(dp(240), std::min(panelW, screenLimit));

        const int titleH = title_.empty() ? 0 : measureTextStandalone(title_, tf, sc).h + dp(6);
        const int avail = std::max(1, panelW - pad * 2);

        cells_.assign(entries_.size(), Rect());
        // 行高按内容取：普通按钮一整档内容高，真控件占它的"显示高度"就够
        // （否则一个只有输入框的组会撑出三行高的空白面板）。
        // 行高按内容取：普通按钮一整档内容高，真控件按"正常控件高 + 一圈余量"
        // （以前 24dp 连内缩一起算进去，落到真 LineEdit 上只剩二十来像素，字几乎贴着上下边）。
        const int fieldH = std::max(dp(32), dp(std::max(1, s.controlMedium)) + dp(8));
        int x = pad;
        int y = pad;
        // 起始行高按 0 起：一个只放输入框的组（视图-查找）以前被 contentH(87dp) 撑成一整块空面板，
        // 输入框浮在上面、底下空一大片。行高只由本行实际内容决定。
        int rowH = 0;
        for (size_t i = 0; i < entries_.size(); ++i) {
            // 输入框独占一行：面板宽常常由「最小宽」决定（240dp），按自然宽排会在右边留一条空白，
            // 真控件就缩成半截。输入框直接撑满可用宽。
            const int iw = entries_[i].field ? avail : std::min(w[i], avail);
            if (entries_[i].field && x > pad) {   // 输入框前面还有同行内容 -> 换行，让它自己占一行
                x = pad;
                y += rowH;
                rowH = 0;
            }
            const int ih = entries_[i].field ? fieldH : contentH;
            if (x > pad && x + iw > pad + avail) {   // 排不下了，换行
                x = pad;
                y += rowH;
                rowH = ih;
            } else {
                rowH = std::max(rowH, ih);
            }
            cells_[i] = Rect(x, y, iw - 1, ih);
            x += iw;
        }
        const int contentBottom = entries_.empty() ? pad : y + rowH;
        size_ = Size(panelW, contentBottom + pad + titleH);
        titleRect_ = titleH > 0 ? Rect(0, contentBottom + pad, panelW, titleH) : Rect();
    }

    // 真控件的替身改成一个**真的 LineEdit**：原来只画一个占位框，点进去打不了字
    // （点一下就把面板关掉、展开组、把焦点交回页面里的本体，等于"想在面板里输入"根本做不到）。
    // 面板是浮层，但 overlayAt 会往浮层的子控件里钻，所以这颗真输入框照样收得到鼠标：
    // 点一下就聚焦，直接在面板里打字，面板不关。
    //
    // 一个组里可以有多个输入框，所以这里是"每个 field 格各挂一个"，不是只挂第一个：
    // 手绘占位框的 hover 底色按整格算、真框内缩 2/3dp，两者差一圈，鼠标一压上去就错位。
    void ensureFieldEditors() {
        if (!fieldEdits_.empty()) return;
        for (size_t i = 0; i < entries_.size(); ++i) {
            auto* target = dynamic_cast<LineEdit*>(entries_[i].widget);
            if (!entries_[i].field || !target) continue;
            auto* edit = new LineEdit(this);
            edit->setPlaceholder(entries_[i].hint);
            edit->setText(target->text());
            LineEditStyle ls = resolveLineEdit(theme());
            ls.fontPt = style().fontPt;
            edit->setStyle(ls);
            // 面板里敲的字直接进本体，关掉面板就是结果
            edit->textChanged.connect([target](const std::string& t) { target->setText(t); });
            fieldEdits_.push_back(edit);
            fieldCells_.push_back(static_cast<int>(i));
        }
    }

    void layoutFieldEditors() {
        if (fieldEdits_.empty()) return;
        recompute();
        for (size_t k = 0; k < fieldEdits_.size(); ++k) {
            const int c = fieldCells_[k];
            if (c < 0 || c >= static_cast<int>(cells_.size())) continue;
            const Rect r = cells_[static_cast<size_t>(c)];
            if (r.isEmpty()) continue;
            const Rect box = r.adjusted(dp(2), dp(2), dp(2), dp(2));
            if (box.isEmpty()) continue;
            if (fieldEdits_[k]->geometry() != box) fieldEdits_[k]->setGeometry(box);
        }
    }

    std::string title_;
    std::vector<Entry> entries_;
    int wantWidth_ = 0;
    detail::ItemHover<int> popupFade_;
    int hover_ = -1;
    int press_ = -1;
    std::vector<LineEdit*> fieldEdits_;   // 面板里的真输入框（一格一个）
    std::vector<int> fieldCells_;         // 每个真输入框占的格子下标

    mutable RibbonStyle style_;
    mutable bool styleDirty_ = true;
    mutable bool dirty_ = true;
    mutable std::vector<Rect> cells_;
    mutable Rect titleRect_;
    mutable Size size_;
};
// ======================================================================
// RibbonPage
// ======================================================================

RibbonPage::RibbonPage(Widget* parent) : Widget(parent) {
    // 页面自己是一整块底板：不要圆角裁剪，否则贴着页签条的下沿会露出窗口底色
    setClipRadius(0);
}

// ------------------------------------------------------------------ 密度 / 溢出

void RibbonPage::setDensity(RibbonDensity d) {
    if (density_ == d) return;
    density_ = d;
    styleDirty_ = true;      // 密度直接改 resolveRibbon 的产物
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void RibbonPage::setGroupTitlesVisible(bool on) {
    if (showTitles_ == on) return;
    showTitles_ = on;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void RibbonPage::setOverflowMode(RibbonOverflowMode m) {
    if (overflow_ == m) return;
    overflow_ = m;
    scrollOffset_ = 0;
    scrollTarget_ = 0;
    scrollAnimMs_ = -1.f;
    invalidate();
    syncWidgets();
    update();
}

int RibbonPage::scrollOffset() const {
    ensureLayout();
    return scrollOffset_;
}

int RibbonPage::scrollMax() const {
    ensureLayout();
    return std::max(0, contentWidth_ - viewportWidth_);
}

void RibbonPage::applyScrollOffset(int px) {
    if (px == scrollOffset_) return;
    scrollOffset_ = px;
    invalidate();
    syncWidgets();
    update();
}

void RibbonPage::setScrollOffset(int px) {
    ensureLayout();
    // 上限按"可视区"算：滚动档里两侧箭头各占一条，可用宽比页宽窄，用页宽会算出 0 上限
    const int maxOff = std::max(0, contentWidth_ - viewportWidth_);
    const int v = overflow_ == RibbonOverflowMode::ScrollCompact ? std::clamp(px, 0, maxOff) : 0;
    // 程序化定位（布局收口 / 游标保底可见）直接落位，不启动动画
    scrollAnimMs_ = -1.f;
    scrollTarget_ = v;
    applyScrollOffset(v);
}

bool RibbonPage::canScroll() const {
    ensureLayout();
    return overflow_ == RibbonOverflowMode::ScrollCompact && !rightArrowRect_.isEmpty();
}

Rect RibbonPage::scrollLeftRect() const {
    ensureLayout();
    return leftArrowRect_;
}

Rect RibbonPage::scrollRightRect() const {
    ensureLayout();
    return rightArrowRect_;
}

int RibbonPage::contentWidth() const {
    ensureLayout();
    return contentWidth_;
}

// 箭头压在内容上、不占布局，所以"翻不动"的那一侧要整块消失（画也不画、命中也不收），
// 否则静止在左端时左箭头会盖住第一组的图标与文字。
bool RibbonPage::scrollLeftShown() const {
    ensureLayout();
    return !leftArrowRect_.isEmpty() && scrollOffset_ > 0;
}

bool RibbonPage::scrollRightShown() const {
    ensureLayout();
    const int maxOff = std::max(0, contentWidth_ - viewportWidth_);
    return !rightArrowRect_.isEmpty() && scrollOffset_ < maxOff;
}

void RibbonPage::scrollBy(int px) {
    ensureLayout();
    if (overflow_ != RibbonOverflowMode::ScrollCompact) return;
    const int target = std::clamp(scrollTarget_ + px, 0, scrollMax());
    if (target == scrollTarget_ && scrollAnimMs_ < 0.f) return;
    scrollTarget_ = target;
    const int durationMs = style().pageScroll.ms;
    if (!motionEnabled() || durationMs <= 0) {
        scrollAnimMs_ = -1.f;
        applyScrollOffset(target);
        return;
    }
    scrollFrom_ = scrollOffset_;
    scrollAnimMs_ = 0.f;
    setAnimated(true);
    update();
}

// 翻页滑动：滚动偏移按 dt 积分，每帧 invalidate + syncWidgets 把整条组带挪到位。
// 与 CommandGroup 的翻页动画共用同一时长/缓动口径（OutCubic 风格的标准曲线）。
bool RibbonPage::animate(double dtMs) {
    bool busy = false;

    if (scrollAnimMs_ >= 0.f) {
        const Motion pm = style().pageScroll;
        const float ms = static_cast<float>(std::max(1, pm.ms));
        scrollAnimMs_ += static_cast<float>(dtMs);
        float u = scrollAnimMs_ / ms;
        if (u > 1.f) u = 1.f;
        const Easing& e = pm.ease;
        const float t = e.valid() ? e(u) : (1.f - (1.f - u) * (1.f - u) * (1.f - u));
        const int v = static_cast<int>(std::lround(static_cast<float>(scrollFrom_) +
                                                   static_cast<float>(scrollTarget_ - scrollFrom_) * t));
        applyScrollOffset(overflow_ == RibbonOverflowMode::ScrollCompact ? std::clamp(v, 0, scrollMax()) : 0);
        if (u >= 1.f) {
            scrollAnimMs_ = -1.f;
            applyScrollOffset(overflow_ == RibbonOverflowMode::ScrollCompact ? scrollTarget_ : 0);
        } else {
            busy = true;
        }
    }

    // 画廊首屏翻页（上下导轨）：条目按 baseFirst 槽位横滑，结束后落位。
    for (Item& it : items_) {
        if (it.kind != Kind::Gallery || it.pageAnimMs < 0.f) continue;
        const float ms = static_cast<float>(std::max(1, style().galleryPage.ms));
        it.pageAnimMs += static_cast<float>(dtMs);
        const float u = std::min(1.f, it.pageAnimMs / ms);
        update();
        if (u >= 1.f) {
            it.pageAnimMs = -1.f;
            it.baseFirst = it.pageAnimTo;
        } else {
            busy = true;
        }
    }

    if (busy) return true;
    setAnimated(false);
    return false;
}

// 一次翻页的步长：半个可视区，至少 40dp（窄条上也不会一步挪太远）
int RibbonPage::scrollStep() const {
    ensureLayout();
    return std::max(dp(40), viewportWidth_ / 2);
}

// ------------------------------------------------------------------ 加东西

int RibbonPage::addGroup(const std::string& title) {
    Group g;
    g.title = title;
    g.key = "g" + std::to_string(++groupSerial_);
    g.first = static_cast<int>(items_.size());
    g.count = 0;
    groups_.push_back(std::move(g));
    invalidate();
    updateGeometry();
    update();
    return static_cast<int>(groups_.size()) - 1;
}

int RibbonPage::addGroupWithId(const std::string& id, const std::string& title) {
    const int idx = addGroup(title);
    // id 为空 / 与已有组撞车时保留自动 gN：撞车要比在布局里悄悄改 id 更安全
    if (!id.empty() && idx >= 0 && groupIndexById(id) < 0) setGroupId(idx, id);
    return idx;
}
void RibbonPage::setGroupTitle(int group, const std::string& title) {
    if (group < 0 || group >= groupCount()) return;
    if (groups_[static_cast<size_t>(group)].title == title) return;
    groups_[static_cast<size_t>(group)].title = title;
    invalidate();   // 组名按钮的宽由标题算
    update();
}

std::string RibbonPage::groupTitle(int group) const {
    if (group < 0 || group >= groupCount()) return std::string();
    return groups_[static_cast<size_t>(group)].title;
}

std::string RibbonPage::groupId(int group) const {
    if (group < 0 || group >= groupCount()) return std::string();
    return groups_[static_cast<size_t>(group)].key;
}

void RibbonPage::setGroupId(int group, const std::string& id) {
    if (group < 0 || group >= groupCount()) return;
    if (id.empty() || groups_[static_cast<size_t>(group)].key == id) return;
    groups_[static_cast<size_t>(group)].key = id;
    // 撞车就顺手重排：别的同 id 组改成 id_2、id_3……
    for (int i = 0; i < groupCount(); ++i) {
        if (i == group) continue;
        if (groups_[static_cast<size_t>(i)].key != id) continue;
        int n = 2;
        std::string cand;
        do {
            cand = id + "_" + std::to_string(n++);
        } while (groupIndexById(cand) >= 0);
        groups_[static_cast<size_t>(i)].key = cand;
    }
}

int RibbonPage::groupIndexById(const std::string& id) const {
    if (id.empty()) return -1;
    for (int i = 0; i < groupCount(); ++i)
        if (groups_[static_cast<size_t>(i)].key == id) return i;
    return -1;
}

std::string RibbonPage::itemKey(int index) const {
    return index >= 0 && index < itemCount() ? items_[static_cast<size_t>(index)].layoutKey : std::string();
}

void RibbonPage::setGroupDialogLauncher(int group, bool on) {
    if (group < 0 || group >= groupCount()) return;
    if (groups_[static_cast<size_t>(group)].launcher == on) return;
    groups_[static_cast<size_t>(group)].launcher = on;
    invalidate();
    update();
}

bool RibbonPage::groupDialogLauncher(int group) const {
    if (group < 0 || group >= groupCount()) return false;
    return groups_[static_cast<size_t>(group)].launcher;
}

void RibbonPage::setCommandRegistry(RibbonCommandRegistry* reg) {
    if (registry_ == reg) return;
    closingRegistry_.disconnect();
    registry_ = reg;
    if (registry_) {
        closingRegistry_ = registry_->closing.scopedConnect(guard(), [this] { registry_ = nullptr; });
        refreshCommands();
    }
}

int RibbonPage::append(int group, Item it) {
    if (registry_ && isButtonLike(it.kind)) {
        if (const auto* cmd = registry_->find(it.id)) {
            it.commandBound = true;
            it.commandHidden = !registry_->visibleForRole(*cmd);
            it.enabled = cmd->enabled;
            it.checked = cmd->checked;
            it.bitmapIcon = cmd->bitmapIcon;
        }
    }
    // 项随布局换序时身份保持不变，重复命令和相同标签也各有自己的 key。
    std::string base = std::to_string(it.id);
    if (it.kind == Kind::Label) base = "label:" + it.text;
    if (it.kind == Kind::Spacer) base = "spacer:" + std::to_string(it.spacerW);
    it.layoutKey = base;
    const auto existing = [&it](const Item& entry) { return entry.layoutKey == it.layoutKey; };
    for (int ordinal = 2; std::any_of(items_.begin(), items_.end(), existing) ||
         std::any_of(detached_.begin(), detached_.end(), existing); ++ordinal) {
        it.layoutKey = base + "#" + std::to_string(ordinal);
    }
    it.group = std::max(0, std::min(group, groupCount() - 1));
    // 组在 items_ 里必须是连续区间（布局/面板/导出都按 first+count 遍历）。
    // 以前直接 push_back，只有"建一组、马上填满、再建下一组"才对；先建两组再填，
    // 两组的 first 都是 0，后一组的矩形会把前一组的项覆盖掉（项 3/4 直接没有矩形）。
    // 这里插到本组末尾，并把后面各组的第一项下标一起后移。
    int pos = static_cast<int>(items_.size());
    if (groupCount() > 0) {
        pos = groups_[static_cast<size_t>(it.group)].first +
              groups_[static_cast<size_t>(it.group)].count;
        pos = std::max(0, std::min(pos, static_cast<int>(items_.size())));
        ++groups_[static_cast<size_t>(it.group)].count;
        for (size_t g = 0; g < groups_.size(); ++g) {
            if (static_cast<int>(g) != it.group && groups_[g].first >= pos) ++groups_[g].first;
        }
    }
    items_.insert(items_.begin() + pos, std::move(it));
    invalidate();
    syncWidgets();
    return pos;
}

// 统一登记：所有"加命令型项"的入口都从这里过一遍。
// 注册表是命令的唯一工厂 —— 命令搜索、快速访问自定义清单、KeyTip 分发全从表里取，
// 所以只要走这些 addXxx 入口，就不存在"界面上有、搜不到"。
// 幂等：宿主先 registerCommand 补过快捷键 / 分组的，这里不会覆盖。
// 新条目顺手带上"所在 Ribbon 组"当分组，命令表按「分组 → 名称」排序才有依据；
// 这里直接改字段而不走 setCategory，避免在"加项中途"发 changed 引起整页重入。
void RibbonPage::registerCommandItem(int group, int id, const std::string& text, IconId icon,
                                     const std::string& tooltip, RibbonCommandKind kind) {
    if (!registry_ || id == 0) return;
    if (!registry_->addIfAbsent(id, text, icon, tooltip, kind)) return;
    RibbonCommand* cmd = registry_->find(id);
    if (!cmd || !cmd->category.empty()) return;
    const std::string title = groupTitle(group);
    if (!title.empty()) cmd->category = title;
}

int RibbonPage::addLargeButton(int group, int id, const std::string& text, IconId icon,
                               const std::string& tooltip) {
    registerCommandItem(group, id, text, icon, tooltip, RibbonCommandKind::Button);
    Item it;
    it.kind = Kind::LargeButton;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(group, std::move(it));
}

int RibbonPage::addLargeToggle(int group, int id, const std::string& text, IconId icon,
                               const std::string& tooltip) {
    registerCommandItem(group, id, text, icon, tooltip, RibbonCommandKind::Toggle);
    Item it;
    it.kind = Kind::LargeToggle;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(group, std::move(it));
}

int RibbonPage::addMediumButton(int group, int id, const std::string& text, IconId icon,
                                const std::string& tooltip) {
    registerCommandItem(group, id, text, icon, tooltip, RibbonCommandKind::Button);
    Item it;
    it.kind = Kind::MediumButton;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(group, std::move(it));
}

int RibbonPage::addMediumToggle(int group, int id, const std::string& text, IconId icon,
                                const std::string& tooltip) {
    registerCommandItem(group, id, text, icon, tooltip, RibbonCommandKind::Toggle);
    Item it;
    it.kind = Kind::MediumToggle;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(group, std::move(it));
}

int RibbonPage::addSmallButton(int group, int id, const std::string& text, IconId icon,
                               const std::string& tooltip) {
    registerCommandItem(group, id, text, icon, tooltip, RibbonCommandKind::Button);
    Item it;
    it.kind = Kind::SmallButton;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(group, std::move(it));
}

int RibbonPage::addSmallToggle(int group, int id, const std::string& text, IconId icon,
                               const std::string& tooltip) {
    registerCommandItem(group, id, text, icon, tooltip, RibbonCommandKind::Toggle);
    Item it;
    it.kind = Kind::SmallToggle;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(group, std::move(it));
}

int RibbonPage::addSeparator(int group) {
    Item it;
    it.kind = Kind::Separator;
    return append(group, std::move(it));
}

int RibbonPage::addWidget(int group, Widget* w, ItemSize size) {
    Item it;
    it.kind = Kind::Widget;
    it.widget = w;
    it.widgetSize = size;
    if (w) w->setParent(this);
    // 命令组是"特殊部件"：档位/朝向往宿主身上挂。功能区里它就该是大按钮横排，
    // 所以这里告诉组"你在功能区里"，并把调用方给的 ItemSize 当显式档位
    // （Auto 时组自己从 Large 起按可用宽度试档）。
    if (auto* cg = dynamic_cast<CommandGroup*>(w)) {
        cg->setHost(CommandGroup::Host::Ribbon);
        // 命令组的按钮也是命令：把本页的命令表递给它，之后 cg->addButton(id, …)
        // 就会自动登记（命令搜索 / QAT 自定义清单 / KeyTip 都从表里取）。
        cg->setCommandRegistry(registry_);
        // 组内按钮登记时用"所在 Ribbon 组"当默认分组（命令表按「分组 → 名称」排序）
        cg->setDefaultCategory(groupTitle(group));
        switch (size) {
            case ItemSize::Small: cg->setItemSize(CommandButtonSize::Small); break;
            case ItemSize::Medium: cg->setItemSize(CommandButtonSize::Medium); break;
            case ItemSize::Large: cg->setItemSize(CommandButtonSize::Large); break;
            case ItemSize::Auto: cg->setAutoItemSize(true); break;
        }
    }
    return append(group, std::move(it));
}

// C4：标签/空档没有业务 id，给一个页内唯一的负数 id（-1、-2…），
// 这样 setItemHidden/setItemSize 能单独命中某一个轻量项。
int RibbonPage::nextLightId() const {
    int id = -1;
    for (const Item& it : items_) {
        if (it.id <= 0) id = std::min(id, it.id - 1);
    }
    return id;
}

int RibbonPage::addLabel(int group, const std::string& text, ItemSize size) {
    Item it;
    it.kind = Kind::Label;
    it.text = text;
    it.widgetSize = size;
    // 轻量项给一个页内唯一的负 id：setItemHidden/setItemSize 都按 id 找项，
    // 全用 0 会把第一个标签当成整页所有标签。
    it.id = nextLightId();
    return append(group, std::move(it));
}

int RibbonPage::addSpacer(int group, int widthPx) {
    Item it;
    it.kind = Kind::Spacer;
    it.spacerW = std::max(0, widthPx);
    it.id = nextLightId();
    return append(group, std::move(it));
}

Widget* RibbonPage::addLabeledSlot(int group, const std::string& label, Widget* control,
                                   int widthDp, bool mutedLabel) {
    auto* row = new ChipRow(6, 6, 6, this);
    row->addLabel(label, mutedLabel);
    if (control) row->addWidget(control);
    if (widthDp > 0) row->setFixedSize(Size(dp(widthDp), row->sizeHint().h));
    // Small 档：跟「全局编号 / 当前编号」一样落进小项列，上下两行各占一格
    addWidget(group, row, ItemSize::Small);
    return row;
}

void RibbonPage::setGroupIcon(int group, IconId icon) {
    if (group < 0 || group >= groupCount()) return;
    if (groups_[static_cast<size_t>(group)].icon == icon) return;
    groups_[static_cast<size_t>(group)].icon = icon;
    invalidate();
    update();
}

IconId RibbonPage::groupIcon(int group) const {
    if (group < 0 || group >= groupCount()) return IconId::None;
    return groups_[static_cast<size_t>(group)].icon;
}

void RibbonPage::setCollapsedGroupActive(int group, bool on) {
    if (group < 0 || group >= groupCount()) return;
    const int want = on ? group : -1;
    if (activeCollapsedGroup_ == want) return;
    activeCollapsedGroup_ = want;
    update();
}

bool RibbonPage::isCollapsedGroupActive(int group) const {
    return group >= 0 && group == activeCollapsedGroup_;
}

// ------------------------------------------------------------------ 项外框 / 三态 / 弹前回调（C7 / C10 / C9）

void RibbonPage::setItemBorderVisible(int id, bool on) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        it.borderOn = on;
        update();
        return;
    }
}

bool RibbonPage::itemBorderVisible(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return it.borderOn;
    }
    return false;
}

void RibbonPage::setItemBorderColor(int id, Color color) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        it.borderColor = color;
        update();
        return;
    }
}

Color RibbonPage::itemBorderColor(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return it.borderColor;
    }
    return Color();
}

void RibbonPage::setItemBorderWidth(int id, int px) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        it.borderWidth = std::max(0, px);
        update();
        return;
    }
}

int RibbonPage::itemBorderWidth(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return it.borderWidth;
    }
    return 0;
}

void RibbonPage::setItemBorderRadius(int id, int radiusPx) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        it.borderRadius = radiusPx;
        update();
        return;
    }
}

int RibbonPage::itemBorderRadius(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return it.borderRadius;
    }
    return -1;
}

void RibbonPage::setItemCheckState(int id, CheckState state) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        const bool c = state != CheckState::Unchecked;
        const bool p = state == CheckState::Partially;
        if (it.checked == c && it.partial == p) return;
        it.checked = c;
        it.partial = p;
        update();
        if (registry_) registry_->setChecked(id, c);
        return;
    }
}

RibbonPage::CheckState RibbonPage::itemCheckState(int id) const {
    for (const Item& it : items_) {
        if (it.id != id) continue;
        if (it.partial) return CheckState::Partially;
        return it.checked ? CheckState::Checked : CheckState::Unchecked;
    }
    return CheckState::Unchecked;
}

void RibbonPage::setItemMenuAboutToShow(int id, std::function<void(std::vector<MenuItem>&)> cb) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        it.menuHook = std::move(cb);
        return;
    }
}

bool RibbonPage::hasItemMenuAboutToShow(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return static_cast<bool>(it.menuHook);
    }
    return false;
}

// ------------------------------------------------------------------ 注册表 / 下拉 / 勾选 / KeyTip

int RibbonPage::addCommand(int group, int id, ItemSize size, bool toggle) {
    const RibbonCommand* c = registry_ ? registry_->find(id) : nullptr;
    const std::string text = c ? c->text : std::string();
    const std::string tip = c ? c->tooltip : std::string();
    const IconId icon = c ? c->icon : IconId::None;
    const bool checked = c ? c->checked : false;
    int idx = -1;
    switch (size) {
        case ItemSize::Large:
            idx = toggle ? addLargeToggle(group, id, text, icon, tip) : addLargeButton(group, id, text, icon, tip);
            break;
        case ItemSize::Medium:
            idx = toggle ? addMediumToggle(group, id, text, icon, tip) : addMediumButton(group, id, text, icon, tip);
            break;
        case ItemSize::Small:
            idx = toggle ? addSmallToggle(group, id, text, icon, tip) : addSmallButton(group, id, text, icon, tip);
            break;
        case ItemSize::Auto:
            idx = toggle ? addLargeToggle(group, id, text, icon, tip) : addLargeButton(group, id, text, icon, tip);
            if (idx >= 0) items_[static_cast<size_t>(idx)].autoSize = true;
            break;
    }
    if (idx >= 0 && c) {
        Item& it = items_[static_cast<size_t>(idx)];
        it.checked = checked;
        it.enabled = c->enabled;
    }
    return idx;
}

void RibbonPage::refreshCommands() {
    if (!registry_) return;
    bool changed = false;
    for (Item& it : items_) {
        if (it.kind == Kind::Gallery) {
            // 画廊条目的文字/图标/勾选是现读注册表的（C11 绑定），这里只同步折叠面板要用的首项图标
            if (!it.entries.empty()) {
                const IconId ic = galleryEntryIcon(it.entries.front());
                if (it.icon != ic) {
                    it.icon = ic;
                    changed = true;
                }
            }
            changed = true;   // 绑定的条目状态可能变了，标脏让它重画
            continue;
        }
        if (!isButtonLike(it.kind)) continue;
        const RibbonCommand* c = registry_->find(it.id);
        if (c) it.commandBound = true;
        const bool hidden = it.commandBound && (!c || !registry_->visibleForRole(*c));
        if (hidden != it.commandHidden) {
            changed = true;
            it.commandHidden = hidden;
        }
        if (!c) continue;
        if (it.text != c->text || it.icon != c->icon || it.enabled != c->enabled ||
            it.checked != c->checked || it.bitmapIcon != c->bitmapIcon) {
            it.text = c->text;
            it.icon = c->icon;
            it.bitmapIcon = c->bitmapIcon;
            it.enabled = c->enabled;
            it.checked = c->checked;
            changed = true;
        }
    }
    if (changed) {
        invalidate();
        update();
    }
}

// C11：条目绑了注册表就以表为准。绑定的意义是"同一件事只有一个真相"：
// 画廊里点一下 = 改注册表的 checked，功能区别处显示同一条命令的项也会跟着变。
const RibbonCommand* RibbonPage::galleryCommand(const RibbonGalleryEntry& e) const {
    if (e.commandId == 0 || registry_ == nullptr) return nullptr;
    return registry_->find(e.commandId);
}

bool RibbonPage::galleryEntryIsChecked(const RibbonGalleryEntry& e) const {
    if (const RibbonCommand* c = galleryCommand(e)) return c->checked;
    return e.checked;
}

bool RibbonPage::galleryEntryIsEnabled(const RibbonGalleryEntry& e) const {
    if (!e.enabled) return false;
    if (e.commandId && registry_) return registry_->canTrigger(e.commandId);
    return true;
}

IconId RibbonPage::galleryEntryIcon(const RibbonGalleryEntry& e) const {
    if (const RibbonCommand* c = galleryCommand(e)) {
        if (c->icon != IconId::None) return c->icon;
    }
    return e.icon;
}

std::string RibbonPage::galleryEntryText(const RibbonGalleryEntry& e) const {
    if (const RibbonCommand* c = galleryCommand(e)) {
        if (!c->text.empty()) return c->text;
    }
    return e.text;
}

void RibbonPage::setGalleryCommandId(int itemIndex, int entryId, int commandId) {
    if (itemIndex < 0 || itemIndex >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery) return;
    for (RibbonGalleryEntry& e : it.entries) {
        if (e.id != entryId) continue;
        if (e.commandId == commandId) return;
        e.commandId = commandId;
        invalidate();
        update();
        return;
    }
}

int RibbonPage::galleryCommandId(int itemIndex, int entryId) const {
    if (itemIndex < 0 || itemIndex >= itemCount()) return 0;
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery) return 0;
    for (const RibbonGalleryEntry& e : it.entries) {
        if (e.id == entryId) return e.commandId;
    }
    return 0;
}

void RibbonPage::setGroupVisible(int group, bool on) {
    if (group < 0 || group >= groupCount()) return;
    Group& g = groups_[static_cast<size_t>(group)];
    if (g.visible == on) return;
    g.visible = on;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

bool RibbonPage::groupVisible(int group) const {
    if (group < 0 || group >= groupCount()) return false;
    return groups_[static_cast<size_t>(group)].visible;
}

bool RibbonPage::moveGroup(int from, int to) {
    if (from < 0 || from >= groupCount()) return false;
    normalizeGroups();
    if (to < 0) to = 0;
    if (to >= groupCount()) to = groupCount() - 1;
    if (from == to) return false;
    // 先按组把项拆出来（组号 -> 项），再按新组序拼回去，区间自然连续
    std::vector<std::vector<Item>> byGroup(static_cast<size_t>(groupCount()));
    for (const Item& it : items_) {
        const int g = it.group >= 0 && it.group < groupCount() ? it.group : groupCount() - 1;
        byGroup[static_cast<size_t>(g)].push_back(it);
    }
    std::vector<int> order;
    order.reserve(static_cast<size_t>(groupCount()));
    for (int i = 0; i < groupCount(); ++i) order.push_back(i);
    const int moved = order[static_cast<size_t>(from)];
    order.erase(order.begin() + from);
    order.insert(order.begin() + to, moved);

    std::vector<Group> ng;
    ng.reserve(groups_.size());
    for (int i = 0; i < groupCount(); ++i) ng.push_back(groups_[static_cast<size_t>(order[static_cast<size_t>(i)])]);
    groups_ = ng;

    items_.clear();
    for (int slot = 0; slot < groupCount(); ++slot) {
        groups_[static_cast<size_t>(slot)].first = static_cast<int>(items_.size());
        for (Item it : byGroup[static_cast<size_t>(order[static_cast<size_t>(slot)])]) {
            it.group = slot;
            items_.push_back(it);
        }
        groups_[static_cast<size_t>(slot)].count = static_cast<int>(items_.size()) -
                                                  groups_[static_cast<size_t>(slot)].first;
    }
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
    return true;
}

void RibbonPage::setItemHidden(int id, bool on) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        if (it.hidden == on) return;
        it.hidden = on;
        invalidate();
        updateGeometry();
        syncWidgets();
        update();
        return;
    }
}

bool RibbonPage::isItemHidden(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return it.hidden;
    }
    return false;
}

void RibbonPage::setItemSize(int id, ItemSize size) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        Kind k = it.kind;
        const bool button = k == Kind::LargeButton || k == Kind::LargeToggle || k == Kind::MediumButton ||
                            k == Kind::MediumToggle || k == Kind::SmallButton || k == Kind::SmallToggle;
        if (!button) return;   // 画廊 / 真控件 / 分隔条 / 标签不吃尺寸
        const bool toggle = isToggle(k);
        if (size == ItemSize::Auto) {
            // Auto：默认按大档挂牌，页宽不够时由 ensureLayout 整页降到小档
            it.autoSize = true;
            it.kind = toggle ? Kind::LargeToggle : Kind::LargeButton;
        } else {
            it.autoSize = false;
            if (size == ItemSize::Large) k = toggle ? Kind::LargeToggle : Kind::LargeButton;
            else if (size == ItemSize::Medium) k = toggle ? Kind::MediumToggle : Kind::MediumButton;
            else k = toggle ? Kind::SmallToggle : Kind::SmallButton;
            it.kind = k;
        }
        invalidate();
        updateGeometry();
        update();
        return;
    }
}

RibbonPage::ItemSize RibbonPage::itemSize(int id) const {
    for (const Item& it : items_) {
        if (it.id != id) continue;
        if (it.autoSize) return ItemSize::Auto;
        if (isLarge(it.kind)) return ItemSize::Large;
        if (isMedium(it.kind)) return ItemSize::Medium;
        return ItemSize::Small;
    }
    return ItemSize::Small;
}

void RibbonPage::normalizeGroups() {
    if (groups_.empty()) return;
    for (Item& it : items_) {
        if (it.group < 0 || it.group >= groupCount()) it.group = groupCount() - 1;
    }
    std::vector<Item> out;
    out.reserve(items_.size());
    for (int g = 0; g < groupCount(); ++g) {
        const int first = static_cast<int>(out.size());
        for (const Item& it : items_) {
            if (it.group == g) out.push_back(it);
        }
        groups_[static_cast<size_t>(g)].first = first;
        groups_[static_cast<size_t>(g)].count = static_cast<int>(out.size()) - first;
    }
    items_.swap(out);
}

bool RibbonPage::moveItem(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= itemCount()) return false;
    normalizeGroups();
    Item it = items_[static_cast<size_t>(fromIndex)];
    items_.erase(items_.begin() + fromIndex);
    int to = toIndex;
    if (to < 0) to = 0;
    if (to > itemCount()) to = itemCount();
    if (!items_.empty() && to < itemCount()) it.group = items_[static_cast<size_t>(to)].group;
    items_.insert(items_.begin() + to, it);
    normalizeGroups();
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
    return true;
}

bool RibbonPage::applyItemOrder(int group, const std::vector<std::string>& keys) {
    const Group& target = groups_[static_cast<size_t>(group)];
    if (target.count < 2 || keys.empty()) return false;
    std::unordered_map<std::string, size_t> rank;
    for (size_t i = 0; i < keys.size(); ++i) rank.try_emplace(keys[i], i);
    const auto order = [&](const Item& item) {
        const auto it = rank.find(item.layoutKey);
        return it == rank.end() ? keys.size() : it->second;
    };
    const auto less = [&](const Item& left, const Item& right) { return order(left) < order(right); };
    const auto first = items_.begin() + target.first;
    const auto end = first + target.count;
    if (std::is_sorted(first, end, less)) return false;
    const std::string focused = itemKey(cursor_.item);
    std::stable_sort(first, end, less);
    if (!focused.empty()) {
        const auto it = std::find_if(items_.begin(), items_.end(),
                                     [&](const Item& item) { return item.layoutKey == focused; });
        cursor_.item = it == items_.end() ? -1 : static_cast<int>(it - items_.begin());
    }
    hovered_ = hoveredMenu_ = pressed_ = -1;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
    return true;
}

int RibbonPage::detachItem(int id) {
    for (int i = 0; i < itemCount(); ++i) {
        if (items_[static_cast<size_t>(i)].id != id) continue;
        detached_.push_back(items_[static_cast<size_t>(i)]);
        items_.erase(items_.begin() + i);
        normalizeGroups();
        invalidate();
        updateGeometry();
        syncWidgets();
        update();
        return static_cast<int>(detached_.size()) - 1;
    }
    return -1;
}

bool RibbonPage::attachItem(int handle, int group, int atIndex) {
    if (handle < 0 || handle >= detachedItemCount() || group < 0 || group >= groupCount()) return false;
    normalizeGroups();
    Item it = detached_[static_cast<size_t>(handle)];
    it.group = group;
    const int first = groups_[static_cast<size_t>(group)].first;
    const int count = groups_[static_cast<size_t>(group)].count;
    int at = atIndex < 0 ? first + count : first + std::min(atIndex, count);
    if (at < 0) at = 0;
    if (at > itemCount()) at = itemCount();
    items_.insert(items_.begin() + at, it);
    detached_.erase(detached_.begin() + handle);
    normalizeGroups();
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
    return true;
}

int RibbonPage::detachedItemId(int handle) const {
    if (handle < 0 || handle >= detachedItemCount()) return -1;
    return detached_[static_cast<size_t>(handle)].id;
}

void RibbonPage::setItemMenu(int id, std::vector<MenuItem> items) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].menu = std::move(items);
    invalidate();
    update();
}

bool RibbonPage::hasItemMenu(int id) const {
    const int i = indexOfId(id);
    return i >= 0 && !items_[static_cast<size_t>(i)].menu.empty();
}

void RibbonPage::setItemSplit(int id, bool on) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].split = on;
    update();
}

// 箭头区：位置跟"按钮实际形状"走，不再只看是不是大项。
//   - 宽松三行里的大项：图标在上、文字在下，脚底有一条空带 → 箭头做底部横带
//     （PipeUI bottomSpace：高 ≥ 40 给 16，否则 14），命中区大也不挤内容；
//   - 两行 / 一行档与所有中、小项：底带会把唯一那行"图标 + 文字"压掉 → 一律右侧竖条
//     （trailingSpace：max(16, smallRowHeight*2/3)）。
// 以前只判"是不是大项"，于是两行档里大项的箭头还挂在底下，跟 PipeUI 对不上。
bool RibbonPage::bottomArrow(Kind k) const {
    return density_ == RibbonDensity::Loose && isLarge(k) && !largeAsSmall() && !forceSmall();
}

int RibbonPage::arrowStripW(Kind k) const {
    // 箭头区要能被"单独按住"，太窄就只剩几像素的命中带，手指/鼠标一抖就落回主体。
    // 宽度按小行高派生（3/4 行高），下限抬到 20：125% 下约 34 设备像素，比箭头本身宽一倍。
    //
    // 大项（两行档里那颗带下拉的大按钮）单独收窄一档：它横向本来就只放"图标 + 一行字"，
    // 竖条按小项口径走，文字就被顶到箭头边上（用户看到的就是"箭头离文本太近"）。
    // 大项下限 16、按半行高派生；chevron 本身 14×8，16 的面宽已经够按。
    const RibbonMetrics& m = metrics();
    if (isLarge(k))
        return std::max(dp(16), m.smallRowHeight / 2);
    return std::max(dp(20), m.smallRowHeight * 3 / 4);
}

int RibbonPage::arrowStripW() const { return arrowStripW(Kind::SmallButton); }

// 文字右边要留出的量：只有"右侧竖条"的带下拉按钮才占（底部横带是另一条空带，不抢文字宽）。
int RibbonPage::menuTailW(const Item& it) const {
    if (it.menu.empty() || bottomArrow(it.kind)) return 0;
    return arrowStripW(it.kind) + dp(2);
}

Rect RibbonPage::itemMenuRect(int id) const {
    return itemMenuRectAt(indexOfId(id));
}

Rect RibbonPage::itemMenuRectAt(int i) const {
    if (i < 0 || i >= itemCount()) return Rect();
    const Item& it = items_[static_cast<size_t>(i)];
    if (it.menu.empty()) return Rect();
    const Rect ir = itemRect(i);
    if (ir.isEmpty()) return Rect();
    if (bottomArrow(it.kind)) {
        // 底带同样抬一档（16 / 18），三行态里那颗箭头才有点按得住的面积
        const int hh = std::min(ir.h, std::min(std::max(dp(16), ir.h / 3), ir.h >= dp(40) ? dp(18) : dp(16)));
        return Rect(ir.x, ir.bottom() - hh, ir.w, hh);
    }
    const int side = std::min(ir.w, arrowStripW(it.kind));
    return Rect(ir.right() - side, ir.y, side, ir.h);
}

int RibbonPage::addLargeCheck(int group, int id, const std::string& text, IconId icon,
                              const std::string& tooltip) {
    const int idx = addLargeButton(group, id, text, icon, tooltip);
    if (idx >= 0) items_[static_cast<size_t>(idx)].checkBox = true;
    return idx;
}

int RibbonPage::addSmallCheck(int group, int id, const std::string& text, IconId icon,
                              const std::string& tooltip) {
    const int idx = addSmallButton(group, id, text, icon, tooltip);
    if (idx >= 0) items_[static_cast<size_t>(idx)].checkBox = true;
    return idx;
}

void RibbonPage::setKeyTipBadges(bool on, const std::string& filter) {
    if (keyTipBadges_ == on && keyTipFilter_ == filter) return;
    keyTipBadges_ = on;
    keyTipFilter_ = filter;
    // 页里嵌的命令组不是"页条目"，页面这套徽标画不到它们的按钮上 —— 把状态转给组，
    // 由组自己按按钮矩形画（以前按下 Alt 只有页条目亮、组按钮一片空白）。
    propagateKeyTips(this, on, filter);
    update();
}

void RibbonPage::propagateKeyTips(Widget* w, bool on, const std::string& filter) {
    if (!w) return;
    for (Widget* c : w->children()) {
        if (auto* g = dynamic_cast<CommandGroup*>(c)) g->setKeyTipBadges(on, filter);
        propagateKeyTips(c, on, filter);
    }
}

std::string RibbonPage::keyTipOfItem(int index) const {
    if (index < 0 || index >= itemCount()) return std::string();
    // 项自己的"基础徽标"（不含重名后缀）
    auto baseOf = [this](const Item& o) -> std::string {
        if (o.kind == Kind::Separator || o.kind == Kind::Widget || o.kind == Kind::Gallery)
            return std::string();
        if (registry_) {
            const RibbonCommand* c = registry_->find(o.id);
            if (c) return registry_->keyTipOf(o.id);
        }
        // 没有表就从项自己的文本派生（跟 PipeUI 的兜底一致）
        return RibbonCommandRegistry::deriveKeyTip(o.text);
    };
    const Item& it = items_[static_cast<size_t>(index)];
    const std::string base = baseOf(it);
    if (base.empty()) return base;
    // 同页重名：按整页顺序补数字后缀（Office / PipeUI 口径：V、V 两个变成 V1、V2）。
    // 不补的话 itemByKeyTipSequence 永远返回"多个候选"，两项都打不开。
    int total = 0;
    int ordinal = 0;
    for (int i = 0; i < itemCount(); ++i) {
        if (baseOf(items_[static_cast<size_t>(i)]) != base) continue;
        ++total;
        if (i <= index) ++ordinal;
    }
    if (total <= 1) return base;
    return base + std::to_string(ordinal);
}

int RibbonPage::itemByKeyTipSequence(const std::string& seq) const {
    if (seq.empty()) return -1;
    int hit = -1;
    for (int i = 0; i < itemCount(); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        if (!it.enabled || it.text.empty()) continue;
        const std::string kt = keyTipOfItem(i);
        if (kt.empty()) continue;
        if (kt.size() >= seq.size() && kt.compare(0, seq.size(), seq) == 0) {
            if (hit >= 0) return -2;   // 多个候选
            hit = i;
        }
    }
    return hit;
}

int RibbonPage::itemCountInGroup(int group) const {
    if (group < 0 || group >= groupCount()) return 0;
    return groups_[static_cast<size_t>(group)].count;
}

int RibbonPage::itemGroupOf(int index) const {
    if (index < 0 || index >= itemCount()) return -1;
    for (size_t g = 0; g < groups_.size(); ++g) {
        const Group& gr = groups_[g];
        if (index >= gr.first && index < gr.first + gr.count) return static_cast<int>(g);
    }
    return -1;
}

void RibbonPage::setItemCheckBox(int id, bool on) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].checkBox = on;
    update();
}

// 一行布局描述（RibbonBar::exportLayout 用）。Widget / Gallery 由宿主自己建，这里跳过。
std::string RibbonPage::exportItem(int index) const {
    if (index < 0 || index >= itemCount()) return std::string();
    const Item& it = items_[static_cast<size_t>(index)];
    const char* kind = nullptr;
    switch (it.kind) {
        case Kind::LargeButton: kind = "large"; break;
        case Kind::LargeToggle: kind = "largeToggle"; break;
        case Kind::MediumButton: kind = "medium"; break;
        case Kind::MediumToggle: kind = "mediumToggle"; break;
        case Kind::SmallButton: kind = "small"; break;
        case Kind::SmallToggle: kind = "smallToggle"; break;
        case Kind::Separator: kind = "separator"; break;
        default: return std::string();
    }
    std::string out = "item " + std::to_string(it.id) + " " + kind;
    if (it.kind != Kind::Separator) {
        out += " text=\"" + it.text + "\"";
        out += " icon=" + std::string(it.icon == IconId::None ? "none" : iconName(it.icon));
        out += " checked=" + std::to_string(it.checked ? 1 : 0);
        out += " enabled=" + std::to_string(it.enabled ? 1 : 0);
        out += " check=" + std::to_string(it.checkBox ? 1 : 0);
    }
    return out;
}

int RibbonPage::addGallery(int group, const std::vector<RibbonGalleryEntry>& entries, int visibleItems,
                           int columns) {
    Item it;
    it.kind = Kind::Gallery;
    it.entries = entries;
    it.visible = visibleItems;
    it.columns = columns;
    if (!it.entries.empty()) it.icon = galleryEntryIcon(it.entries.front());
    return append(group, std::move(it));
}

void RibbonPage::setGalleryColumns(int itemIndex, int columns) {
    if (itemIndex < 0 || itemIndex >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery) return;
    it.columns = columns;
}

void RibbonPage::setGalleryEntryChecked(int itemIndex, int entryId, bool on) {
    if (itemIndex < 0 || itemIndex >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery) return;
    for (RibbonGalleryEntry& e : it.entries) {
        if (e.id != entryId) continue;
        if (e.commandId != 0 && registry_ != nullptr) {
            registry_->setChecked(e.commandId, on);   // 表会发 changed → 全库一起刷
            return;
        }
        e.checked = on;
    }
    update();
}

int RibbonPage::galleryEntryCount(int itemIndex) const {
    if (itemIndex < 0 || itemIndex >= itemCount()) return 0;
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    return it.kind == Kind::Gallery ? static_cast<int>(it.entries.size()) : 0;
}

// ------------------------------------------------------------------ 组折叠

void RibbonPage::setGroupCollapsed(int group, bool on) {
    if (group < 0 || group >= groupCount()) return;
    Group& g = groups_[static_cast<size_t>(group)];
    if (g.userCollapsed == on) return;
    g.userCollapsed = on;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

bool RibbonPage::isGroupCollapsed(int group) const {
    if (group < 0 || group >= groupCount()) return false;
    ensureLayout();
    const size_t g = static_cast<size_t>(group);
    if (g >= collapsedRects_.size()) return false;
    return !collapsedRects_[g].isEmpty();
}

bool RibbonPage::isGroupAutoCollapsed(int group) const {
    if (group < 0 || group >= groupCount()) return false;
    ensureLayout();
    const size_t g = static_cast<size_t>(group);
    return g < autoFolded_.size() && autoFolded_[g];
}

Rect RibbonPage::collapsedGroupRect(int group) const {
    if (group < 0 || group >= groupCount()) return Rect();
    ensureLayout();
    const size_t g = static_cast<size_t>(group);
    if (g >= collapsedRects_.size()) return Rect();
    return collapsedRects_[g];
}

void RibbonPage::collapseAllGroups(bool on) {
    bool changed = false;
    for (Group& g : groups_) {
        if (g.userCollapsed != on) {
            g.userCollapsed = on;
            changed = true;
        }
    }
    if (!changed) return;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

// ------------------------------------------------------------------ 属性

int RibbonPage::indexOfId(int id) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id == id && isButtonLike(items_[i].kind)) return static_cast<int>(i);
    }
    return -1;
}

void RibbonPage::setItemEnabled(int id, bool on) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].enabled == on) return;
    items_[static_cast<size_t>(i)].enabled = on;
    update();
    if (registry_) registry_->setEnabled(id, on);
}

bool RibbonPage::isItemEnabled(int id) const {
    const int i = indexOfId(id);
    return i >= 0 && items_[static_cast<size_t>(i)].enabled;
}

void RibbonPage::setItemChecked(int id, bool on) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].checked == on) return;
    items_[static_cast<size_t>(i)].checked = on;
    update();
    if (registry_) registry_->setChecked(id, on);
}

bool RibbonPage::isItemChecked(int id) const {
    const int i = indexOfId(id);
    return i >= 0 && items_[static_cast<size_t>(i)].checked;
}

void RibbonPage::setItemText(int id, const std::string& text) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].text == text) return;
    items_[static_cast<size_t>(i)].text = text;
    invalidate();   // 小项宽度由文字决定，文字一改就得重排
    update();
}

std::string RibbonPage::itemText(int id) const {
    const int i = indexOfId(id);
    return i >= 0 ? items_[static_cast<size_t>(i)].text : std::string();
}

std::string RibbonPage::itemTextByIndex(int index) const {
    if (index < 0 || index >= itemCount()) return std::string();
    return items_[static_cast<size_t>(index)].text;
}

IconId RibbonPage::itemIcon(int index) const {
    if (index < 0 || index >= itemCount()) return IconId::None;
    return items_[static_cast<size_t>(index)].icon;
}

void RibbonPage::setItemBitmapIcon(int id, const ImageRef& bitmap) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].bitmapIcon = bitmap;
    invalidate();
    update();
}

ImageRef RibbonPage::itemBitmapIcon(int index) const {
    if (index < 0 || index >= itemCount()) return ImageRef{};
    return items_[static_cast<size_t>(index)].bitmapIcon;
}

int RibbonPage::itemIdByIndex(int index) const {
    if (index < 0 || index >= itemCount()) return 0;
    return items_[static_cast<size_t>(index)].id;
}

bool RibbonPage::itemCheckedByIndex(int index) const {
    if (index < 0 || index >= itemCount()) return false;
    return items_[static_cast<size_t>(index)].checked;
}

void RibbonPage::activateIndex(int index) { activate(index); }

// ------------------------------------------------------------------ 键盘光标
//
// PipeUI 的项是 QWidget，光标就是"给目标 setFocus"；这里的项是画出来的，
// 所以光标记成"项下标 / 折叠组下标"，几何从 rects_ 里取。两者的走位规则一致：
// 方向键找几何邻居，同排/同列优先；折叠后的组名按钮算一格。

void RibbonPage::setKeyboardCursor(Cursor c) {
    ensureLayout();
    if (c.item >= 0) {
        if (c.item >= itemCount()) c.item = -1;
        else {
            const Item& it = items_[static_cast<size_t>(c.item)];
            if (rects_[static_cast<size_t>(c.item)].isEmpty() ||
                it.kind == Kind::Separator || it.kind == Kind::Widget)
                c.item = -1;
        }
    }
    if (c.foldedGroup >= 0) {
        if (c.foldedGroup >= groupCount() || !isGroupCollapsed(c.foldedGroup)) c.foldedGroup = -1;
    }
    if (c.item >= 0) c.foldedGroup = -1;
    if (cursor_.item == c.item && cursor_.foldedGroup == c.foldedGroup) return;
    cursor_ = c;

    // 滚动档：把光标项带进视口（rects_ 是按当前 scrollOffset_ 算的，先折回内容坐标）
    if (canScroll() && cursor_.valid()) {
        const Rect r = cursor_.item >= 0 ? rects_[static_cast<size_t>(cursor_.item)]
                                         : collapsedRects_[static_cast<size_t>(cursor_.foldedGroup)];
        if (!r.isEmpty()) {
            const int contentX = r.x + scrollOffset_;
            int off = scrollOffset_;
            if (contentX < 0) off = contentX;
            else if (contentX + r.w > width()) off = contentX + r.w - width();
            if (off != scrollOffset_) setScrollOffset(off);
        }
    }
    update();
}

void RibbonPage::clearKeyboardCursor() {
    if (!cursor_.valid()) return;
    cursor_ = Cursor();
    update();
}

bool RibbonPage::moveKeyboardCursor(int dx, int dy) {
    if (dx == 0 && dy == 0) return false;
    ensureLayout();

    Rect cur;
    if (cursor_.item >= 0) cur = rects_[static_cast<size_t>(cursor_.item)];
    else if (cursor_.foldedGroup >= 0) cur = collapsedRects_[static_cast<size_t>(cursor_.foldedGroup)];

    Cursor best;
    int bestScore = 0;
    int bestSecondary = 0;
    bool found = false;

    auto consider = [&](const Rect& r, Cursor c) {
        if (r.isEmpty()) return;
        const int cx = cur.x + cur.w / 2, cy = cur.y + cur.h / 2;
        const int tx = r.x + r.w / 2, ty = r.y + r.h / 2;
        const int ddx = tx - cx, ddy = ty - cy;
        if (dx > 0 && ddx <= 0) return;
        if (dx < 0 && ddx >= 0) return;
        if (dy > 0 && ddy <= 0) return;
        if (dy < 0 && ddy >= 0) return;
        const int primary = dx != 0 ? std::abs(ddx) : std::abs(ddy);
        const int secondary = dx != 0 ? std::abs(ddy) : std::abs(ddx);
        // 主方向距离优先，垂直偏离按两倍计：同排的下一颗永远压过斜上/斜下那颗
        const int score = primary + secondary * 2;
        if (found && (score > bestScore || (score == bestScore && secondary >= bestSecondary)))
            return;
        found = true;
        bestScore = score;
        bestSecondary = secondary;
        best = c;
    };
    (void)bestSecondary;

    for (int i = 0; i < itemCount(); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        if (it.kind == Kind::Separator || it.kind == Kind::Widget) continue;
        if (i == cursor_.item) continue;
        consider(rects_[static_cast<size_t>(i)], Cursor{i, -1});
    }
    for (int g = 0; g < groupCount(); ++g) {
        if (g == cursor_.foldedGroup || !isGroupCollapsed(g)) continue;
        consider(collapsedRects_[static_cast<size_t>(g)], Cursor{-1, g});
    }

    if (!found) {
        // 还没有光标（或四个方向都没得走）：落到第一个可交互项；没有项就落到第一个折叠组
        if (!cursor_.valid()) {
            Cursor first;
            for (int i = 0; i < itemCount(); ++i) {
                const Item& it = items_[static_cast<size_t>(i)];
                if (it.kind == Kind::Separator || it.kind == Kind::Widget) continue;
                if (rects_[static_cast<size_t>(i)].isEmpty()) continue;
                first = Cursor{i, -1};
                break;
            }
            if (!first.valid()) {
                for (int g = 0; g < groupCount(); ++g) {
                    if (isGroupCollapsed(g) && !collapsedRects_[static_cast<size_t>(g)].isEmpty()) {
                        first = Cursor{-1, g};
                        break;
                    }
                }
            }
            if (!first.valid()) return false;
            setKeyboardCursor(first);
            return true;
        }
        return false;
    }
    setKeyboardCursor(best);
    return true;
}

bool RibbonPage::activateKeyboardCursor() {
    if (cursor_.foldedGroup >= 0) {
        const int g = cursor_.foldedGroup;
        openGroupPanel(g);
        groupButtonClicked.emit(g);
        return true;
    }
    if (cursor_.item < 0) return false;
    const Item& it = items_[static_cast<size_t>(cursor_.item)];
    if (!isEnabled() || !it.enabled) return false;
    activate(cursor_.item);
    return true;
}
void RibbonPage::setItemToolTip(int id, const std::string& tip) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].tooltip = tip;
}

bool RibbonPage::itemAccessible(int index) const {
    if (index < 0 || index >= itemCount()) return false;
    const Item& item = items_[static_cast<size_t>(index)];
    return !item.hiddenNow() && item.kind != Kind::Separator && item.kind != Kind::Spacer &&
           item.kind != Kind::Widget && item.kind != Kind::Label;
}

bool RibbonPage::itemAccessibleEnabled(int index) const {
    return itemAccessible(index) && isEnabled() && items_[static_cast<size_t>(index)].enabled;
}

bool RibbonPage::itemAccessibleToggle(int index) const {
    if (!itemAccessible(index)) return false;
    const Item& item = items_[static_cast<size_t>(index)];
    return item.checkBox || isToggle(item.kind);
}

RibbonPage::CheckState RibbonPage::itemCheckStateByIndex(int index) const {
    if (index < 0 || index >= itemCount()) return CheckState::Unchecked;
    const Item& item = items_[static_cast<size_t>(index)];
    if (item.partial) return CheckState::Partially;
    return item.checked ? CheckState::Checked : CheckState::Unchecked;
}

// ------------------------------------------------------------------ 外观

void RibbonPage::setContentMetricsOverride(int radiusPx, int sideMarginPx) {
    if (appearanceRadiusPx_ == radiusPx && appearanceSidePx_ == sideMarginPx) return;
    appearanceRadiusPx_ = radiusPx;
    appearanceSidePx_ = sideMarginPx;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void RibbonPage::setShowAllText(bool on) {
    if (showAllText_ == on) return;
    showAllText_ = on;
    // 这个开关决定"文字参不参与撑宽"（PipeUI sizeHint 口径），改的是**宽度**，
    // 只 update() 会停在旧列宽上：按钮不变宽、文字却开始落字/不落字。
    invalidate();
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 自定义模式（B18）

void RibbonPage::setCustomizeMode(bool on) {
    if (customizeMode_ == on) return;
    customizeMode_ = on;
    hovered_ = -1;
    hoveredGroup_ = -1;
    hoveredLauncher_ = -1;
    update();
}

Rect RibbonPage::groupHandleRect(int group) const {
    ensureLayout();
    if (group < 0 || group >= groupCount()) return Rect();
    const Rect gr = groupRects_[static_cast<size_t>(group)];
    if (gr.isEmpty()) return Rect();
    const int w = dp(18);
    const int h = std::max(dp(8), dp(9));
    return Rect(gr.x + dp(4), gr.y + dp(2), w, h);
}

int RibbonPage::customizeGroupAt(const Point& local) const {
    ensureLayout();
    for (int g = 0; g < groupCount(); ++g) {
        if (hiddenGroup_[static_cast<size_t>(g)]) continue;
        const Rect gr = groupRects_[static_cast<size_t>(g)];
        if (!gr.isEmpty() && gr.contains(local)) return g;
    }
    return -1;
}

void RibbonPage::setGroupTitleUnderline(bool on) {
    if (groupTitleUnderline_ == on) return;
    groupTitleUnderline_ = on;
    update();
}

void RibbonPage::setStyle(const RibbonStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void RibbonPage::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

const RibbonStyle& RibbonPage::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveRibbon(theme(), density_);
    }
    return style_;
}

void RibbonPage::notifyStyleChanged() {
    styleDirty_ = true;
    invalidate();
    Widget::notifyStyleChanged();
}

void RibbonPage::invalidate() const {
    layoutDirty_ = true;
    metricsDirty_ = true;
    cachedWidth_ = -1;
    cachedHeight_ = -1;
}

// ------------------------------------------------------------------ 度量

bool RibbonPage::isButtonLike(Kind k) {
    return k == Kind::LargeButton || k == Kind::LargeToggle || k == Kind::MediumButton ||
           k == Kind::MediumToggle || k == Kind::SmallButton || k == Kind::SmallToggle;
}

// C5：Auto 项的形态由页面档位决定（autoSmall_ 只在 ensureLayout 里改）。
// PipeUI 的两档口径：Large → Small；"仅图标"那一档已经取消（只剩图标既难认也不好点，
// 宽度不够就直接把组折成组名按钮）。
RibbonPage::Kind RibbonPage::fitKind(const Item& it) const {
    if (!it.autoSize) return it.kind;
    const bool toggle = isToggle(it.kind);
    if (autoSmall_) return toggle ? Kind::SmallToggle : Kind::SmallButton;
    return toggle ? Kind::LargeToggle : Kind::LargeButton;
}

// PipeUI `metricsFor(theme, font, density, titles)`：字高 / 行距都得现量，
// 所以这里缓存一份，字体、密度、标题开关任一变化就重算。
const RibbonMetrics& RibbonPage::metrics() const {
    if (metricsDirty_) {
        metricsDirty_ = false;
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = style().fontPt;
        const int fh = measureTextStandalone("国Ag", f, scaleFactor()).h;
        const int ls = std::max(fh + dp(2), static_cast<int>(std::lround(fh * 1.22)));
        // 页签字号比正文大 2 号（字号派生，不是写死的像素），页签高按它的字高算
        FontSpec tf;
        tf.family = theme().fontFamily;
        tf.pointSize = style().tabPt > 0 ? style().tabPt : style().fontPt + 2;
        tf.bold = true;
        const int tfh = measureTextStandalone("国Ag", tf, scaleFactor()).h;
        metrics_ = resolveRibbonMetrics(theme(), style(), density_, showTitles_, fh, ls, scaleFactor(), tfh);
    }
    return metrics_;
}

int RibbonPage::titleHeightPx() const { return metrics().groupTitleHeight; }

bool RibbonPage::compactRow() const { return overflow_ == RibbonOverflowMode::ScrollCompact; }

// 滚动档（ScrollCompact）**只决定溢出怎么办**（整页横向翻、不折叠组），
// 不改项档位 —— PipeUI 里 overflowMode / density / itemSize 是三件正交的事：
// H 版就是 Normal + ScrollCompact，按钮照旧是大项"图标上、文字下"竖排。
// 以前把滚动档当成"全部降 Small"，宿主一开横向翻页大按钮就整片退化成横排小项，
// 页高、列宽、文字位置全跟着变（"按钮大小差异很大"的主因）。
bool RibbonPage::forceSmall() const { return false; }

// PipeUI：Compact 密度下所有项统一按 Medium 排；滚动档另走 Small（Auto 小档），两者别混。
bool RibbonPage::largeAsSmall() const {
    return density_ == RibbonDensity::Compact || dp(std::max(0, style().largeW)) <= 0;
}

int RibbonPage::densityRows() const { return metrics().rows; }

int RibbonPage::currentIcon(int which) const {
    const RibbonMetrics& m = metrics();
    return which == 0 ? m.largeIcon : (which == 1 ? m.smallIcon : m.mediumIcon);
}

int RibbonPage::smallTextWidth(const Item& it) const {
    if (it.text.empty()) return 0;
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = style().fontPt;
    return measureTextStandalone(it.text, f, scaleFactor()).w;
}

int RibbonPage::chipWidth(const std::string& text) const {
    const RibbonStyle& s = style();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = s.fontPt;
    int w = text.empty() ? 0 : measureTextStandalone(text, f, scaleFactor()).w;
    return w + currentIcon(1) + dp(std::max(0, s.iconGap)) + dp(kChipPadX) * 2;
}

// C4：说明文字列宽 = 文本宽 + 左右留白（跟小按钮同一套 padding，排在一起才齐）。
int RibbonPage::labelWidthPx(const Item& it) const {
    const RibbonMetrics& m = metrics();
    const int sp = m.spacing;
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = style().fontPt;
    const int tw = it.text.empty() ? 0 : measureTextStandalone(it.text, f, scaleFactor()).w;
    return std::max(dp(24), tw + sp * 2);
}

int RibbonPage::galleryCols(const Item& it) const {
    return it.columns > 0 ? it.columns : kGalleryCols;
}

int RibbonPage::galleryVisibleCount(const Item& it) const {
    const int n = static_cast<int>(it.entries.size());
    if (n == 0) return 0;
    // PipeUI：setVisibleItemCount 收在 1..6，首屏就一行（横向排开），超出的靠导轨翻页。
    const int cap = it.visible > 0 ? std::clamp(it.visible, 1, 6) : std::min(6, n);
    return std::min(n, cap);
}

// 导轨宽：PipeUI railWidth() = clamp(largeButtonHeight/5, 12, 14)。
// 导轨里只放三枚小箭头，不跟大按钮同宽，免得抢走条目区的宽。
int RibbonPage::galleryRailW() const {
    return std::clamp(metrics().largeButtonHeight / 5, dp(12), dp(14));
}

// 单格宽：PipeUI itemWidth()。宽松/常规档 = max(48, largeButtonWidth)；
// 紧凑档（只排一行图标）按内容区高度收成近正方形（compactCellSide），
// 否则"只矮不窄"的格子会被拉成长条。
int RibbonPage::galleryChipW(const Item&) const {
    const RibbonMetrics& m = metrics();
    if (forceSmall()) {
        const int side = m.contentHeight - dp(2) - dp(8);
        return std::clamp(side, dp(20), dp(44));
    }
    return std::max(dp(48), m.largeButtonWidth);
}

// 槽位宽（含格间隙）：PipeUI 的格子绘制宽是 itemWidth-3，容量仍按 itemWidth 算。
int RibbonPage::gallerySlotW(const Item& it) const {
    return galleryChipW(it) + dp(kGalleryGap);
}

int RibbonPage::galleryItemWidth(const Item& it) const {
    const int n = galleryVisibleCount(it);
    if (n <= 0) return dp(48);
    // PipeUI sizeHint：n*itemWidth + rail + 边框 2 + 两侧各 4
    return dp(kGalleryPad) * 2 + n * gallerySlotW(it) + galleryRailW() + dp(2);
}

void RibbonPage::galleryPage(int itemIndex, int dir) {
    if (itemIndex < 0 || itemIndex >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery || dir == 0) return;
    const int cnt = static_cast<int>(it.entries.size());
    const int n = galleryVisibleCount(it);
    const int last = std::max(0, cnt - n);
    const int next = std::clamp(it.baseFirst + dir * std::max(1, n), 0, last);
    if (next == it.baseFirst) return;
    const int from = it.baseFirst;
    it.pageAnimFrom = from;
    it.pageAnimTo = next;
    // 逻辑首项立刻生效（和 PipeUI 的 _firstItem 一样），这样连点第二次不会按旧首项重算目标；
    // 绘制期再按 from → to 的槽位位移滑过去。
    it.baseFirst = next;
    if (!motionEnabled() || theme().motionNormalMs <= 0) {
        it.pageAnimMs = -1.f;
        update();
        return;
    }
    it.pageAnimMs = 0.f;
    setAnimated(true);
    update();
}

bool RibbonPage::interactive(int index) const {
    if (index < 0 || index >= itemCount()) return false;
    const Item& it = items_[static_cast<size_t>(index)];
    return isButtonLike(it.kind) && !it.hiddenNow() && it.enabled && isEnabled() &&
           (!it.commandBound || (registry_ && registry_->canTrigger(it.id)));
}

// 项宽：三档口径逐条照 RibbonButton::sizeHint。
//   Large  = max(largeButtonWidth, 最宽一行 + 2*spacing, 图标 + spacing)
//   Medium = max(mediumButtonWidth, spacing + 图标 + spacing/2 + min(文本, 2*基准宽) + spacing)
//   Small  = max(40, spacing + 图标 + spacing/2 + 文本 + spacing)
// 带下拉（右侧竖条）的按钮再加一条箭头宽：以前宽度按纯文字算，绘制时文字区右边又要扣掉
// 箭头带 —— 同一列里"带下拉那颗"的文字被截、两颗粒宽还对不齐。列宽按最大宽布局是好，
// 但前提是量出来的宽本身得含箭头，否则"按最大宽"也只是把窄的那套平均分给两颗。
int RibbonPage::itemWidthPx(const Item& it) const {
    const RibbonMetrics& m = metrics();
    const int sp = m.spacing;
    const int tw = smallTextWidth(it);
    const int tail = menuTailW(it);
    const Kind k = fitKind(it);
    // showAllText（PipeUI RibbonButton::_showAllText）决定"文字参不参与撑宽"：
    //   开：整段文字量宽，按钮自己变宽，文字不被省略（H 版 setShowAllText(true) 走这条）；
    //   关：大项按基准宽切行（最宽行必然 ≤ 基准宽）→ 宽就是基准宽，中项限 2 倍基准宽。
    // 以前不区开关，一律按整段文字算：没开 showAllText 的宿主也会得到一排长短不齐的按钮。
    const bool allText = showAllText_;
    if (forceSmall())
        return std::max(m.minSmallWidth, sp + (m.smallIcon + sp / 2) + tw + sp + tail);
    if (isLarge(k) && !largeAsSmall()) {
        const int textW = allText ? tw + sp * 2 : m.largeButtonWidth;
        return std::max({m.largeButtonWidth, textW + tail, m.largeIcon + sp});
    }
    if (isMedium(k) || (isLarge(k) && largeAsSmall())) {
        // 中项：未开 showAllText 时文字限 2 倍基准宽（PipeUI 同口径），开了就整段参与
        const int textW = allText ? tw : std::min(tw, m.mediumButtonWidth * 2);
        return std::max(m.mediumButtonWidth, sp + m.mediumIcon + sp / 2 + textW + sp + tail);
    }
    return std::max(m.minSmallWidth, sp + (m.smallIcon + sp / 2) + tw + sp + tail);
}

// 组宽：一组所有列宽 + 列间距 + 两侧半档留白（PipeUI relayout 的 x 起止口径）
int RibbonPage::groupWidthPx(int group) const {
    const RibbonMetrics& m = metrics();
    const int sp = m.spacing;
    const Group& grp = groups_[static_cast<size_t>(group)];
    int x = sp / 2;
    int stackedRows[2] = {0, 0};
    int lastKind = -1;
    int lastColW = 0;
    auto flush = [&]() {
        if (lastKind < 0) return;
        x += lastColW + (lastKind == 2 ? sp / 2 : sp);
        lastKind = -1;
        lastColW = 0;
    };
    for (int i = grp.first; i < grp.first + grp.count && i < itemCount(); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        if (it.hiddenNow()) continue;
        if (it.kind == Kind::Separator) {
            flush();
            x += m.separatorWidth + sp / 2;
            stackedRows[0] = stackedRows[1] = 0;
            continue;
        }
        // 真控件 / 画廊 / 轻量项的槽位档位（PipeUI buildColumns 的 EntryKind::Widget 口径）：
        // Large 独占一列（列宽不窄于 largeButtonWidth），Medium / Small 落进中项 / 小项列堆叠。
        const bool slotIsStripped = (it.kind == Kind::Widget || it.kind == Kind::Label) &&
                                    it.widgetSize != ItemSize::Large && it.widgetSize != ItemSize::Auto;
        const int slotKind = it.widgetSize == ItemSize::Medium ? 4 : 0;
        if (slotIsStripped) {
            const int cap = slotKind == 4 ? m.mediumCapacity() : m.smallCapacity();
            const int cw = it.kind == Kind::Label
                               ? labelWidthPx(it)
                               : (it.widget ? std::max(1, it.widget->preferredSize().w) : 0);
            if (lastKind != slotKind || stackedRows[slotKind == 4 ? 1 : 0] >= cap) {
                flush();
                lastKind = slotKind;
                stackedRows[0] = stackedRows[1] = 0;
            }
            lastColW = std::max(lastColW, cw);
            ++stackedRows[slotKind == 4 ? 1 : 0];
            continue;
        }
        if (it.kind == Kind::Widget || it.kind == Kind::Gallery) {
            flush();
            int cw = 0;
            if (it.kind == Kind::Gallery) {
                cw = galleryItemWidth(it);
            } else if (it.widget) {
                cw = std::max(1, it.widget->preferredSize().w);
            }
            x += std::max(m.largeButtonWidth, cw) + sp;
            continue;
        }
        if (it.kind == Kind::Spacer) {
            flush();
            x += it.spacerW + sp;
            continue;
        }
        // 槽位档位与按钮同口径：Small/Medium 的 Label 跟小项/中项列一起堆，Large 才整列。
        const bool labelStripped = it.kind == Kind::Label &&
                                   it.widgetSize != ItemSize::Large && it.widgetSize != ItemSize::Auto;
        if (labelStripped) {
            const int lk = it.widgetSize == ItemSize::Medium ? 4 : 0;
            const int lcap = lk == 4 ? m.mediumCapacity() : m.smallCapacity();
            if (lastKind != lk || stackedRows[lk == 4 ? 1 : 0] >= lcap) {
                flush();
                lastKind = lk;
                stackedRows[0] = stackedRows[1] = 0;
            }
            lastColW = std::max(lastColW, labelWidthPx(it));
            ++stackedRows[lk == 4 ? 1 : 0];
            continue;
        }
        if (it.kind == Kind::Label) {
            flush();
            x += labelWidthPx(it) + sp;
            continue;
        }
        const bool small = forceSmall();
        const Kind fk = fitKind(it);
        const bool large = isLarge(fk) && !largeAsSmall() && !small;
        const bool medium = !large && !small && (isMedium(fk) || isLarge(fk));
        const int kind = large ? 1 : (medium ? 4 : 0);
        const int cap = large ? 0 : (medium ? m.mediumCapacity() : m.smallCapacity());
        if (large) {
            flush();
            x += itemWidthPx(it) + sp;
            continue;
        }
        if (lastKind != kind || stackedRows[medium ? 1 : 0] >= cap) {
            flush();
            lastKind = kind;
            stackedRows[medium ? 1 : 0] = 0;
            stackedRows[medium ? 0 : 1] = 0;
        }
        lastColW = std::max(lastColW, itemWidthPx(it));
        ++stackedRows[medium ? 1 : 0];
    }
    flush();
    return x + sp / 2;
}

int RibbonPage::foldedWidth(const Group& g) const {
    const RibbonMetrics& m = metrics();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = style().titlePt;
    // PipeUI RibbonCollapsedGroupButton::sizeHint：组名是**横排**的，
    // 宽 = max(compactGroupMinWidth, 整串字宽 + spacing*2 + 10)，不是逐字取最宽。
    const std::string title = g.title.empty() ? nui::tr("ribbon.group") : g.title;
    const int textW = measureTextStandalone(title, f, scaleFactor()).w;
    return std::max(m.compactGroupMinWidth, textW + m.spacing * 2 + dp(10));
}

// ------------------------------------------------------------------ 布局
//
// 逐条照 RibbonPage::relayout（PipeUI）：
//   1. 每组算 largeWidth / smallWidth / compactWidth 三套宽；
//   2. compactSuffix[i] = 第 i 组及其后所有组"折成组名按钮"的宽之和；
//   3. 逐组累加，判据 used + widths[i] + compactSuffix[i+1] <= baseAvailable，
//      必须给后面的折叠按钮留位置，所以放不下就当场停；
//   4. 大/小两档都试，取能显示更多组的那档；一样多优先大档；
//   5. 滚动档 / Compact 密度：所有组一行排开、不折叠，越界用两侧箭头翻。
void RibbonPage::ensureLayout() const {
    const int w = width();
    const int h = height();
    if (!layoutDirty_ && cachedWidth_ == w && cachedHeight_ == h &&
        rects_.size() == items_.size() && groupRects_.size() == groups_.size()) {
        return;
    }
    layoutDirty_ = false;
    cachedWidth_ = w;
    cachedHeight_ = h;

    const size_t gn = groups_.size();
    rects_.assign(items_.size(), Rect());
    groupRects_.assign(gn, Rect());
    launchers_.assign(gn, Rect());
    collapsedRects_.assign(gn, Rect());
    hiddenGroup_.assign(gn, false);
    autoFolded_.assign(gn, false);
    overflowRect_ = Rect();
    leftArrowRect_ = Rect();
    rightArrowRect_ = Rect();
    contentWidth_ = 0;
    if (gn == 0 || w <= 0 || h <= 0) return;

    const RibbonMetrics& m = metrics();
    const int sp = m.spacing;
    // 组里挂的命令组要跟同页按钮同一份度量（PipeUI：按钮的 sizeHint 必须来自 RibbonBar）。
    // 每次重排都灌一次：密度 / 主题 / DPI 变了，三档按钮宽高和图标尺寸都得跟着变；
    // 组按可用宽度自己挑档（Auto），这里只负责给口径。
    for (const Item& it : items_) {
        if (it.kind == Kind::Widget && it.widget) {
            if (auto* cg = dynamic_cast<CommandGroup*>(it.widget)) cg->setRibbonMetrics(m);
        }
    }
    // 组再加上自己的 pageSidePadding。
    const int sidePad = (appearanceSidePx_ >= 0 ? appearanceSidePx_ : dp(std::max(0, style().contentSideMargin))) +
                        m.pageSidePadding;
    const int groupY = 2;
    const int groupH = std::max(1, h - 4);
    const int titleH = m.groupTitleHeight;
    // 宿主布局在启动阶段可能先给一个比 pageHeight 小的临时高度（随后一拍才撑到位）。
    // 以前 contentH 恒取 metrics().contentHeight，项区高度会比组面板还高：真控件是窗口的
    // 子控件、canvas 裁不到它，输入框就直接戳出组框（用户看到的"启动时输入框超出组面板"）。
    // 这里按组内实际可用高度夹一次；挤压到连上边距和标题行都放不下时，退化成"贴组内沿"。
    int contentTop = groupY + m.groupTopPadding;
    int availH = groupH - m.groupTopPadding - titleH;
    if (availH < 8) {
        contentTop = groupY + 1;
        availH = groupH - 2;
    }
    const int contentH = std::max(1, std::min(m.contentHeight, availH));
    const bool scrollMode = compactRow() || density_ == RibbonDensity::Compact;

    std::vector<int> widths(gn, 0);
    std::vector<int> compactW(gn, 0);
    std::vector<long long> suffix(gn + 1, 0);
    long long naturalTotal = 0;
    // C5：有 Auto 项就量两套宽（大档 / 小档），最终用哪套由"能放下更多组"决定。
    bool hasAuto = false;
    for (const Item& it : items_) {
        if (it.autoSize && !it.hiddenNow()) {
            hasAuto = true;
            break;
        }
    }
    autoSmall_ = false;
    for (size_t g = 0; g < gn; ++g) {
        if (!groups_[g].visible) {   // 整组隐藏：不占宽，位置让给后面的组
            widths[g] = 0;
            compactW[g] = 0;
            continue;
        }
        widths[g] = groupWidthPx(static_cast<int>(g));
        compactW[g] = foldedWidth(groups_[g]);
        naturalTotal += widths[g];
    }
    std::vector<int> widthsSmall;
    long long naturalSmall = 0;
    if (hasAuto && !scrollMode) {
        autoSmall_ = true;
        widthsSmall.assign(gn, 0);
        for (size_t g = 0; g < gn; ++g) {
            if (!groups_[g].visible) continue;
            widthsSmall[g] = groupWidthPx(static_cast<int>(g));
            naturalSmall += widthsSmall[g];
        }
        autoSmall_ = false;
    }
    for (int i = static_cast<int>(gn) - 1; i >= 0; --i)
        suffix[static_cast<size_t>(i)] = suffix[static_cast<size_t>(i) + 1] + compactW[static_cast<size_t>(i)];
    contentWidth_ = static_cast<int>(naturalTotal);

    int viewLeft = sidePad;
    int viewRight = w - sidePad;

    // ---- 组不折叠的模式：一行排开，越界左右翻 ----
    if (scrollMode) {
        // 「滚动档」和「紧凑密度」都是一行排开不折叠，但两侧翻页箭头只在**滚动档**
        // （ScrollCompact）真的滚得动的时候才出来：紧凑密度/组折叠档底下滚不动，
        // 箭头画出来就是两颗死按钮（用户说的"折叠模式下不该有滚动箭头"就是这个）。
        //
        // 箭头也不再从布局里扣宽：以前 viewLeft 往里推一个 arrowW、viewRight 再收一个，
        // 第一组白白让出一条空带，等于"箭头占着控件位"。现在视口就是卡片内沿，
        // 箭头压在内容之上，位置限制在圆角卡片内部（contentSideMargin 以内）。
        const int total = static_cast<int>(naturalTotal);
        viewportLeft_ = sidePad;
        viewportWidth_ = std::max(0, w - sidePad * 2);
        const int maxOff = std::max(0, total - viewportWidth_);
        scrollTarget_ = std::clamp(scrollTarget_, 0, maxOff);
        if (scrollAnimMs_ < 0.f) scrollTarget_ = std::clamp(scrollOffset_, 0, maxOff);
        if (compactRow() && maxOff > 0) {
            const int arrowW = std::max(dp(18), contentH / 2);
            const int cardL = dp(std::max(0, style().contentSideMargin));
            const int cardR = w - dp(std::max(0, style().contentSideMargin));
            // 箭头块跟功能区卡片同高、整条贴在卡片边上（不是项区里的小方片）：
            // 外侧圆角照搬卡片圆角，内侧直角，看起来就是卡片边上一段"翻页带"。
            leftArrowRect_ = Rect(cardL, 0, arrowW, h);
            rightArrowRect_ = Rect(cardR - arrowW, 0, arrowW, h);
            scrollOffset_ = std::max(0, std::min(scrollOffset_, maxOff));
        } else {
            scrollOffset_ = 0;
        }
    } else {
        viewportLeft_ = sidePad;
        viewportWidth_ = std::max(0, w - sidePad * 2);
        scrollOffset_ = 0;
        scrollTarget_ = 0;
        scrollAnimMs_ = -1.f;
        const int baseAvail = w - sidePad * 2;
        if (naturalTotal > baseAvail) {
            // 逐组累加，必须给"后面那些组折成组名按钮"留位置：放不下就当场停
            auto prefixCount = [&](const std::vector<int>& w, long long* usedOut) {
                long long used = 0;
                int vis = 0;
                for (size_t g = 0; g < gn; ++g) {
                    if (used + w[g] + suffix[g + 1] > baseAvail) break;
                    used += w[g];
                    ++vis;
                }
                if (usedOut) *usedOut = used;
                return vis;
            };
            long long usedLarge = 0;
            const int visLarge = prefixCount(widths, &usedLarge);
            long long usedSmall = 0;
            const int visSmall = widthsSmall.empty() ? visLarge : prefixCount(widthsSmall, &usedSmall);
            // PipeUI 口径：两档取"能完整放下更多组"的那档，一样多优先大档。
            int vis = visLarge;
            long long used = usedLarge;
            if (visSmall > visLarge) {
                autoSmall_ = true;
                widths = widthsSmall;
                naturalTotal = naturalSmall;
                vis = visSmall;
                used = usedSmall;
            }
            (void)used;
            // 一个完整组都放不下：从末尾往前折，直到放得下
            if (vis <= 0) {
                vis = 0;
                long long sum = naturalTotal;
                for (int g = static_cast<int>(gn) - 1; g >= 0 && sum > baseAvail; --g) {
                    autoFolded_[static_cast<size_t>(g)] = true;
                    sum -= widths[static_cast<size_t>(g)];
                    sum += compactW[static_cast<size_t>(g)];
                }
                long long acc = 0;
                for (size_t g = 0; g < gn; ++g) {
                    if (autoFolded_[g]) continue;
                    if (acc + widths[g] > baseAvail) break;
                    acc += widths[g];
                    ++vis;
                }
            } else {
                for (size_t g = static_cast<size_t>(vis); g < gn; ++g)
                    autoFolded_[g] = true;
            }
            (void)vis;
        }
    }
    contentWidth_ = static_cast<int>(naturalTotal);

    // ---- 定位：按组序一棵一棵摆，折叠的组名按钮留在它自己的位置上 ----
    // PipeUI 的 relayout 是"for (i : groups) 依序 setGeometry(x, …)"，
    // 折叠只是把这一组的宽换成 compactWidth，**不搬到末尾**；之前先把完整组摆完、
    // 再把折叠组均分到右侧，位置就全串了。
    int gx = viewLeft - scrollOffset_;
    for (size_t g = 0; g < gn; ++g) {
        if (!groups_[g].visible) {
            hiddenGroup_[g] = true;
            groupRects_[g] = Rect();
            collapsedRects_[g] = Rect();
            continue;
        }
        const bool folded = autoFolded_[g] || groups_[g].userCollapsed;
        if (folded) {
            if (gx + compactW[g] > viewRight) {   // 连组名按钮都放不下：收进「»
                hiddenGroup_[g] = true;
                continue;
            }
            groupRects_[g] = Rect(gx, groupY, compactW[g], groupH);
            // PipeUI RibbonPage::relayout：record.compact->setGeometry(x, y, width, contentHeight())
            // —— 按钮只有项区那么高，y 从项区顶算起（组标题那一行不属于它）。
            collapsedRects_[g] = Rect(gx, contentTop, compactW[g], contentH);
            gx += compactW[g];
        } else {
            // 量出来是 0 宽的组（项全是还没落位的真控件、或项被逐个隐藏）：不摆它。
            // 否则它的面板会与后面那一组落在同一个 x 上，两组的字叠在一起 ——
            // 用户看到的"全局编号压在标注样式上"就是这一种。
            if (widths[g] <= 0) {
                hiddenGroup_[g] = true;
                groupRects_[g] = Rect();
                collapsedRects_[g] = Rect();
                continue;
            }
            groupRects_[g] = Rect(gx, groupY, widths[g], groupH);
            gx += widths[g];
        }
    }

    // ---- 组内：按列落位 ----
    for (size_t g = 0; g < gn; ++g) {
        const Rect gr = groupRects_[g];
        if (gr.isEmpty() || !collapsedRects_[g].isEmpty()) continue;
        const Group& grp = groups_[g];
        struct Col {
            int kind = 0;   // 1=large 2=separator 3=fixed 4=medium 0=small
            int width = 0;
            int capacity = 0;
            std::vector<int> items;
            int single = -1;
        };
        std::vector<Col> cols;
        int stacked[2] = {0, 0};
        for (int i = grp.first; i < grp.first + grp.count && i < itemCount(); ++i) {
            const Item& it = items_[static_cast<size_t>(i)];
            if (it.hiddenNow()) continue;
            if (it.kind == Kind::Separator) {
                Col c;
                c.kind = 2;
                c.width = m.separatorWidth;
                c.single = i;
                cols.push_back(c);
                stacked[0] = stacked[1] = 0;
                continue;
            }
            if ((it.kind == Kind::Widget || it.kind == Kind::Label) &&
                it.widgetSize != ItemSize::Large && it.widgetSize != ItemSize::Auto) {
                // 槽位 Small / Medium：跟按钮同口径落进小项 / 中项列，同列上下堆叠。
                const int kind = it.widgetSize == ItemSize::Medium ? 4 : 0;
                const int cap = kind == 4 ? m.mediumCapacity() : m.smallCapacity();
                const int cw = it.kind == Kind::Label
                                   ? labelWidthPx(it)
                                   : (it.widget ? std::max(1, it.widget->preferredSize().w) : 0);
                if (cols.empty() || cols.back().kind != kind ||
                    static_cast<int>(cols.back().items.size()) >= cap) {
                    Col c;
                    c.kind = kind;
                    c.capacity = cap;
                    cols.push_back(c);
                    stacked[0] = stacked[1] = 0;
                }
                Col& c = cols.back();
                c.items.push_back(i);
                c.width = std::max(c.width, cw);
                ++stacked[kind == 4 ? 1 : 0];
                continue;
            }
            if (it.kind == Kind::Widget || it.kind == Kind::Gallery) {
                Col c;
                c.kind = 3;
                c.single = i;
                if (it.kind == Kind::Gallery) {
                    c.width = galleryItemWidth(it);
                } else if (it.widget) {
                    c.width = std::max(m.largeButtonWidth, std::max(1, it.widget->preferredSize().w));
                }
                cols.push_back(c);
                stacked[0] = stacked[1] = 0;
                continue;
            }
            if (it.kind == Kind::Spacer) {
                Col c;
                c.kind = 3;
                c.single = i;
                c.width = it.spacerW;
                cols.push_back(c);
                stacked[0] = stacked[1] = 0;
                continue;
            }
            if (it.kind == Kind::Label) {
                Col c;
                c.kind = 3;
                c.single = i;
                c.width = labelWidthPx(it);
                cols.push_back(c);
                stacked[0] = stacked[1] = 0;
                continue;
            }
            const bool small = forceSmall();
            const Kind fk = fitKind(it);
            const bool large = isLarge(fk) && !largeAsSmall() && !small;
            const bool medium = !large && !small && (isMedium(fk) || isLarge(fk));
            if (large) {
                Col c;
                c.kind = 1;
                c.width = itemWidthPx(it);
                c.single = i;
                cols.push_back(c);
                stacked[0] = stacked[1] = 0;
                continue;
            }
            const int kind = medium ? 4 : 0;
            const int cap = medium ? m.mediumCapacity() : m.smallCapacity();
            if (cols.empty() || cols.back().kind != kind ||
                static_cast<int>(cols.back().items.size()) >= cap) {
                Col c;
                c.kind = kind;
                c.capacity = cap;
                cols.push_back(c);
                stacked[medium ? 1 : 0] = 0;
            }
            Col& c = cols.back();
            c.items.push_back(i);
            c.width = std::max(c.width, itemWidthPx(it));
            ++stacked[medium ? 1 : 0];
        }

        int x = gr.x + sp / 2;
        for (const Col& c : cols) {
            if (c.kind == 1) {
                const int ih = std::min(m.largeButtonHeight, contentH);
                rects_[static_cast<size_t>(c.single)] =
                    Rect(x, contentTop + (contentH - ih) / 2, c.width, ih);
                x += c.width + sp;
            } else if (c.kind == 2) {
                rects_[static_cast<size_t>(c.single)] = Rect(x, contentTop, c.width, contentH);
                x += c.width + sp / 2;
            } else if (c.kind == 3) {
                const Item& it = items_[static_cast<size_t>(c.single)];
                if (it.kind == Kind::Widget && it.widget) {
                    // 真控件按自身高度走（PipeUI itemHeight：sizeHint 夹 minimum/maximum），
                    // 然后在这一列里纵向居中 —— 命令组是一条"高 = 大按钮"的横带，
                    // 不能撑满内容区（撑满后按钮变高、图标跑位）。
                    const int minH = it.widget->minimumSize().h;
                    const int hintH = it.widget->preferredSize().h;
                    int wh = std::max(minH, hintH);
                    if (wh <= 0 || wh > contentH) wh = contentH;
                    rects_[static_cast<size_t>(c.single)] =
                        Rect(x, contentTop + (contentH - wh) / 2, c.width, wh);
                } else {
                    rects_[static_cast<size_t>(c.single)] = Rect(x, contentTop, c.width, contentH);
                }
                x += c.width + sp;
            } else {
                const int cap = std::max(1, c.capacity);
                const int rows = static_cast<int>(c.items.size());
                // 同列上下两行之间只留 rowGap（PipeUI 口径 3dp）：先把缝扣掉再均分行高，
                // 而不是"每行缩 1px"，否则 2 行和 4 行看起来缝隙不一致。
                const int rowGap = dp(std::max(0, style().rowGap));
                const int rowH = std::max(1, (contentH - rowGap * (cap - 1)) / cap);
                // 中项（kind 4）按 PipeUI placeColumn 的口径：整块在内容区里**居中**，
                // 只有铺满 cap 行时才把最后一行撑到底。以前不管几行都从上往下顶、最后一行
                // 拉满内容区，单颗中项就变成"半高按钮贴在上沿"，跟 PipeUI 对不上。
                // 小项（kind 0）保持 PipeUI 的"从上往下、不居中"。
                const bool mediumCol = c.kind == 4;
                const int blockH = rowH * rows + rowGap * std::max(0, rows - 1);
                const int blockTop = contentTop + (mediumCol ? std::max(0, (contentH - blockH) / 2) : 0);
                for (size_t j = 0; j < c.items.size(); ++j) {
                    const int y0 = blockTop + static_cast<int>(j) * (rowH + rowGap);
                    const int hh = (static_cast<int>(j) == cap - 1 && rows == cap)
                                       ? std::max(1, contentTop + contentH - y0)
                                       : rowH;
                    rects_[static_cast<size_t>(c.items[j])] = Rect(x, y0, c.width, hh);
                }
                x += c.width + sp;
            }
        }

        if (grp.launcher && titleH > 0) {
            const int lp = std::max(6, m.launcherSize);
            launchers_[g] = Rect(gr.right() - sp / 2 - lp, gr.bottom() - titleH, lp, titleH);
        }
    }
}

// 页面尺寸一变，组里那些"真控件"（Kind::Widget）必须重新落位。
// 原来只在各个 setXxx 里 syncWidgets()，而那时页面还没几何（width()==0），
// ensureLayout 直接早退、rects_ 全空，控件就被判成"不可见"hide 掉 —— 于是组里空一块。
void RibbonPage::resizeEvent(const Size& oldSize) {
    (void)oldSize;
    layoutDirty_ = true;
    syncWidgets();
}

void RibbonPage::syncWidgets() {
    ensureLayout();
    // 真控件是页面树的子控件，canvas 的裁剪管不到它 —— 折叠、滚动、组被藏起来的时候，
    // 它会被画到组面板外面去（用户看到的就是"控件越出组框"）。这里一律按可见区判定：
    // 组折叠 / 组隐藏 / 落在滚动视口外 → 直接藏起来。
    const Rect view(viewportLeft_, 0, viewportWidth_, height());
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        if (it.kind != Kind::Widget || !it.widget) continue;
        const size_t gi = static_cast<size_t>(it.group);
        bool visible = !rects_[i].isEmpty();
        if (gi < hiddenGroup_.size() && hiddenGroup_[gi]) visible = false;
        if (gi < collapsedRects_.size() && !collapsedRects_[gi].isEmpty()) visible = false;
        if (visible && !view.isEmpty() && view.w > 0) {
            if (rects_[i].right() <= view.x || rects_[i].x >= view.right()) visible = false;
        }
        it.widget->setVisible(visible);
        if (visible) {
            // 兜底：真控件只按"可见区"藏还不够，它还得**物理**待在组面板里。
            // 布局被临时压扁、或项矩形算歪时，子控件会画到组框外；这里再夹一次。
            Rect box = rects_[i];
            if (gi < groupRects_.size() && !groupRects_[gi].isEmpty())
                box = box.intersected(groupRects_[gi]);
            const Rect pageBox(0, 0, width(), height());
            if (!pageBox.isEmpty()) box = box.intersected(pageBox);
            if (box.isEmpty()) {
                it.widget->setVisible(false);
            } else {
                it.widget->setGeometry(box);
            }
        }
    }
}

Rect RibbonPage::groupRect(int group) const {
    if (group < 0 || group >= groupCount()) return Rect();
    ensureLayout();
    const size_t g = static_cast<size_t>(group);
    if (g >= groupRects_.size() || hiddenGroup_[g]) return Rect();
    return groupRects_[g];
}

Rect RibbonPage::itemRect(int index) const {
    if (index < 0 || index >= itemCount()) return Rect();
    ensureLayout();
    const size_t i = static_cast<size_t>(index);
    if (i >= rects_.size() || hiddenGroup_[items_[i].group]) return Rect();
    return rects_[i];
}

Rect RibbonPage::launcherRect(int group) const {
    if (group < 0 || group >= groupCount()) return Rect();
    ensureLayout();
    const size_t g = static_cast<size_t>(group);
    if (g >= launchers_.size() || hiddenGroup_[g]) return Rect();
    return launchers_[g];
}

Rect RibbonPage::overflowRect() const {
    ensureLayout();
    return overflowRect_;
}

Rect RibbonPage::galleryChipRect(int itemIndex, int entry) const {
    if (itemIndex < 0 || itemIndex >= itemCount()) return Rect();
    ensureLayout();
    const size_t ii = static_cast<size_t>(itemIndex);
    const Rect ir = rects_[ii];
    if (ir.isEmpty()) return Rect();
    const Item& it = items_[ii];
    if (it.kind != Kind::Gallery) return Rect();
    const int n = galleryVisibleCount(it);
    if (entry < 0 || entry >= n) return Rect();
    const int cnt = static_cast<int>(it.entries.size());
    // entry 是"槽位"（0..n-1），真正的条目是 baseFirst + 槽位
    if (it.baseFirst + entry >= cnt) return Rect();

    // 条目区（PipeUI galleryLayout::content）：
    //   rect().adjusted(1+4, 1+4, -railW-1-4, -1-4)
    // 即外框 1px 边框 + 四边 4px 留白；右侧再把导轨整条让出去。
    // 单格宽 = 槽位宽 - 3（格与格之间那条 3px 缝），高撑满内容区。
    const int pad = dp(kGalleryPad) + dp(1);
    const int railSide = galleryRailW() + dp(1) + dp(kGalleryPad);
    const Rect content(ir.x + pad, ir.y + pad, std::max(0, ir.w - pad - railSide),
                       std::max(1, ir.h - pad * 2));
    const int slotW = gallerySlotW(it);
    return Rect(content.x + entry * slotW, content.y, std::max(1, slotW - dp(kGalleryGap)), content.h);
}

Rect RibbonPage::galleryRailRect(int itemIndex) const {
    if (itemIndex < 0 || itemIndex >= itemCount()) return Rect();
    ensureLayout();
    const size_t ii = static_cast<size_t>(itemIndex);
    const Rect ir = rects_[ii];
    if (ir.isEmpty()) return Rect();
    const Item& it = items_[ii];
    if (it.kind != Kind::Gallery || it.entries.empty()) return Rect();
    const int rw = galleryRailW();
    // 导轨贴条目区右边缘（PipeUI：rail = QRect(width-railW-1, 1, railW, height-2)）
    return Rect(ir.right() - rw - dp(1), ir.y + dp(1), rw, std::max(1, ir.h - dp(2)));
}

// 导轨三格：上翻 / 下翻 / 展开等分。紧凑档（滚动档）只有「展开」，整格占满高度。
Rect RibbonPage::galleryUpRect(int itemIndex) const {
    const Rect rail = galleryRailRect(itemIndex);
    if (rail.isEmpty() || forceSmall()) return Rect();
    const int each = std::max(dp(10), rail.h / 3);
    return Rect(rail.x, rail.y, rail.w, each);
}

Rect RibbonPage::galleryDownRect(int itemIndex) const {
    const Rect rail = galleryRailRect(itemIndex);
    if (rail.isEmpty() || forceSmall()) return Rect();
    const int each = std::max(dp(10), rail.h / 3);
    return Rect(rail.x, rail.y + each + 1, rail.w, std::max(dp(10), rail.h - 2 * each - 2));
}

Rect RibbonPage::galleryExpandRect(int itemIndex) const {
    const Rect rail = galleryRailRect(itemIndex);
    if (rail.isEmpty()) return Rect();
    if (forceSmall()) return rail;   // 紧凑档：整格都是「展开」
    const int each = std::max(dp(10), rail.h / 3);
    const Rect dn = galleryDownRect(itemIndex);
    const int y = std::max(dn.bottom() + 1, rail.bottom() - each + 1);
    return Rect(rail.x, y, rail.w, std::max(dp(10), rail.bottom() - y + 1));
}

int RibbonPage::itemAt(const Point& local) const {
    ensureLayout();
    // 滚动档下内容**画**在可视区里，命中也要照同一条边界来：卡片两侧的留白带（sideMargin）
    // 以及已经翻出去的项，都不该再有 hover 响应 —— 以前只裁了绘制，鼠标走到留白上还能
    // 命中看不见的按钮，冒出 hover 光晕。
    if (compactRow() && viewportWidth_ > 0 &&
        !Rect(viewportLeft_, 0, viewportWidth_, height()).contains(local))
        return -1;
    for (int i = 0; i < itemCount(); ++i) {
        const size_t ii = static_cast<size_t>(i);
        const Rect r = rects_[ii];
        if (r.isEmpty()) continue;
        if (hiddenGroup_[items_[ii].group]) continue;
        if (r.contains(local)) return i;
    }
    return -1;
}

int RibbonPage::groupAt(const Point& local) const {
    ensureLayout();
    // 同 itemAt：留白带不属于任何组
    if (compactRow() && viewportWidth_ > 0 &&
        !Rect(viewportLeft_, 0, viewportWidth_, height()).contains(local))
        return -1;
    for (int g = 0; g < groupCount(); ++g) {
        const Rect r = groupRects_[static_cast<size_t>(g)];
        if (!r.isEmpty() && r.contains(local)) return g;
    }
    return -1;
}

int RibbonPage::groupTitleAt(const Point& local) const {
    const int titleH = titleHeightPx();
    if (titleH <= 0) return -1;
    ensureLayout();
    if (compactRow() && viewportWidth_ > 0 &&
        !Rect(viewportLeft_, 0, viewportWidth_, height()).contains(local))
        return -1;
    for (int g = 0; g < groupCount(); ++g) {
        const Rect r = groupRects_[static_cast<size_t>(g)];
        if (r.isEmpty()) continue;
        if (local.x >= r.x && local.x < r.right() && local.y >= r.bottom() - titleH && local.y < r.bottom())
            return g;
    }
    return -1;
}

bool RibbonPage::isOverflowing() const {
    ensureLayout();
    return !overflowRect_.isEmpty();
}

int RibbonPage::collapsedGroupCount() const {
    ensureLayout();
    int n = 0;
    for (bool hid : hiddenGroup_) {
        if (hid) ++n;
    }
    return n;
}

// ------------------------------------------------------------------ 度量（对外）

int RibbonPage::naturalWidth() const {
    int total = 0;
    for (int g = 0; g < groupCount(); ++g) total += groupWidthPx(g);
    return total;
}

int RibbonPage::pageHeightHint() const { return metrics().pageHeight; }

Size RibbonPage::sizeHint() const {
    // 报"全部组一字排开"的自然宽（与 QToolBar 一个口径）：要给窄，由外层限宽，
    // 页面自己会把末尾的组折叠 / 收进「」而不改变 sizeHint
    return Size(std::max(naturalWidth(), dp(60)), pageHeightHint());
}

Size RibbonPage::minimumSizeHint() const {
    const RibbonMetrics& m = metrics();
    return Size(m.controlSide + m.compactGroupMinWidth + metrics().spacing * 4, pageHeightHint());
}

// ------------------------------------------------------------------ 绘制

// KeyTip 浮层：**子控件画完之后**再画一遍，所以能盖住命令组、也能浮到组矩形外面。
//
// 为什么要这一层：徽标画在各自的控件里，就必然被那个控件的裁剪区切掉 ——
// 想让它"浮在按钮上方、跨过组的边界"，只能有一个比它们更晚、更大的绘制时机。
// 数据有两个来源：
//   · 本页的条目（items_，页自己画的按钮）
//   · 各命令组里的真 CommandButton（组把几何交出来，见 CommandGroup::keyTipBadges）
// 落位统一成"贴着按钮上沿往上浮 1dp"，再夹进整页矩形。
void RibbonPage::paintTreeCulled(Canvas& c, const Rect& cull) {
    if (!isVisible()) return;
    if (!cull.isEmpty() && rect().intersected(cull).isEmpty()) return;
    Widget::paintTreeCulled(c, cull);
    paintKeyTipOverlay(c);
}

void RibbonPage::paintKeyTipOverlay(Canvas& c) {
    if (!keyTipBadges_) return;
    const RibbonStyle& s = style();
    FontSpec kf;
    kf.family = theme().fontFamily;
    kf.pointSize = std::max(8, static_cast<int>(std::lround(static_cast<double>(s.fontPt) * 0.85)));
    kf.bold = true;
    const Color bg = theme().accent;
    const Color fg = theme().textOnAccent;
    const int badgeH = std::max(dp(14), measureTextStandalone("A", kf, scaleFactor()).h + dp(4));
    const int badgeR = 3;
    const int pageW = width();
    const int pageH = height();
    if (pageW <= 0 || pageH <= 0) return;

    auto stamp = [&](int x, int y, int w, const std::string& text) {
        const int bx = std::max(0, std::min(x, std::max(0, pageW - w)));
        const int by = std::max(0, std::min(y, std::max(0, pageH - badgeH)));
        const Rect badge(bx, by, w, badgeH);
        c.fillRoundRect(badge, badgeR, bg);
        c.setFont(kf);
        c.drawText(badge, text, fg, AlignHCenter | AlignVCenter | TextClip);
    };

    // 1) 本页条目
    for (int i = 0; i < itemCount(); ++i) {
        const Rect ir = rects_[static_cast<size_t>(i)];
        if (ir.isEmpty() || hiddenGroup_[items_[static_cast<size_t>(i)].group]) continue;
        if (items_[static_cast<size_t>(i)].kind == Kind::Separator) continue;
        const std::string kt = keyTipOfItem(i);
        if (kt.empty()) continue;
        if (!keyTipFilter_.empty() &&
            (kt.size() < keyTipFilter_.size() || kt.compare(0, keyTipFilter_.size(), keyTipFilter_) != 0))
            continue;
        const int badgeW = std::max(dp(14), measureTextStandalone(kt, kf, scaleFactor()).w + dp(8));
        int x = ir.x + ir.w / 2 - badgeW / 2;
        int y = ir.y - badgeH - dp(1);
        if (ir.h < badgeH + dp(10)) {   // 一行高的小项：右上角内侧（同 PipeUI），不压上一行
            x = ir.right() - badgeW - dp(1);
            y = ir.y + dp(1);
        }
        stamp(x, y, badgeW, kt);
    }

    // 2) 命令组里的真按钮：几何是组内坐标，这里平移成页坐标
    std::vector<CommandGroup::KeyTipBadge> badges;
    for (Widget* child : children()) {
        auto* g = dynamic_cast<CommandGroup*>(child);
        if (!g || !g->isVisible()) continue;
        g->keyTipBadges(badges);
        const Rect gr = g->geometry();
        for (const CommandGroup::KeyTipBadge& b : badges) stamp(gr.x + b.rect.x, gr.y + b.rect.y, b.rect.w, b.text);
    }
}

// Ribbon 按钮圆角的统一口径：先在设备像素下按 PipeUI 公式算出实际圆角，
// 再换算回画布能精确还原的逻辑值（Canvas 的 fill/strokeRoundRect 圆角以逻辑 dp 传入，
// 画布内部乘一次 DPI）。paint 的 hover/checked 底片、焦点环和 focusGlow 共用本函数，
// 避免有的路径先 dp() 一次又被画布乘一次，导致激活态/焦点环比 hover/光晕更圆或错位。
int dpToPxRounded(int logical, float sc) {
    const float v = static_cast<float>(logical) * sc;
    return static_cast<int>(v < 0 ? v - 0.5f : v + 0.5f);
}

int logicalRadiusForPx(int paintPx, float sc) {
    sc = std::max(0.01f, sc);
    int radius = std::max(1, static_cast<int>(std::lround(static_cast<double>(paintPx) / sc)));
    while (dpToPxRounded(radius, sc) < paintPx) ++radius;
    while (radius > 1 && dpToPxRounded(radius - 1, sc) >= paintPx) --radius;
    return radius;
}

int ribbonCornerRadiusLogical(const RibbonStyle& s, bool large, bool medium, int heightPx,
                              int fallbackHeightPx, float sc) {
    sc = std::max(0.01f, sc);
    const float base = static_cast<float>(dpToPxRounded(std::max(0, s.contentRadius), sc));
    const float factor = large ? 1.0f : (medium ? 0.72f : 0.50f);
    const float hf = large ? 0.25f : (medium ? 0.16f : 0.14f);
    const int fallback = fallbackHeightPx > 0 ? fallbackHeightPx : dpToPxRounded(1, sc);
    const float capH = static_cast<float>(heightPx > 0 ? heightPx : fallback);
    const int paintPx = std::max(dpToPxRounded(2, sc),
                                 static_cast<int>(std::min(base * factor, capH * hf)));
    return logicalRadiusForPx(paintPx, sc);
}

// 快速访问栏小按钮：物理像素口径取 max(2dp, 短边 14%)，再换算回逻辑值给
// Canvas fill/strokeRoundRect 与 focusGlow 共用，保证 checked / hover / 光晕同圆角。
int ribbonQatRadiusLogical(const Rect& r, float sc) {
    sc = std::max(0.01f, sc);
    const int paintPx = std::max(dpToPxRounded(2, sc), std::min(r.w, r.h) * 14 / 100);
    return logicalRadiusForPx(paintPx, sc);
}

bool RibbonPage::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    const RibbonStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    ensureLayout();

    Rect r;
    Kind k = Kind::MediumButton;
    int radiusOverride = -1;
    int radiusHeightPx = 0;
    int target = -1;
    if (press01_ > 0.001f && lastPressed_ != -1) target = lastPressed_;
    else if (pressedArrow_ != 0) target = pressedArrow_ < 0 ? -3 : -4;
    else if (pressedGroupBtn_ >= 0) target = -1000 - pressedGroupBtn_;
    else if (pressedLauncher_ >= 0) target = -2000 - pressedLauncher_;
    else if (hovered_ != -1) target = hovered_;
    else if (hoveredGroupBtn_ >= 0) target = -1000 - hoveredGroupBtn_;
    else if (hoveredLauncher_ >= 0) target = -2000 - hoveredLauncher_;
    else if (hover01_ > 0.001f) target = lastHovered_;

    if (target == -2) {
        r = overflowRect_;
        radiusOverride = std::max(0, s.radius);
    } else if (target == -3) {
        r = leftArrowRect_;
        k = Kind::SmallButton;
    } else if (target == -4) {
        r = rightArrowRect_;
        k = Kind::SmallButton;
    } else if (target <= -2000) {
        const int lg = -target - 2000;
        if (lg >= 0 && lg < static_cast<int>(launchers_.size())) {
            r = launchers_[static_cast<size_t>(lg)];
            k = Kind::SmallButton;
            radiusOverride = 2;
            if (pressedLauncher_ == lg) strength = std::max(strength, 0.85f);
        }
    } else if (target <= -1000) {
        const int g = -target - 1000;
        if (g >= 0 && g < static_cast<int>(collapsedRects_.size())) {
            const Rect cr = collapsedRects_[static_cast<size_t>(g)];
            r = cr.adjusted(dp(1), dp(1), dp(1), dp(1));
            radiusHeightPx = cr.h;
            k = Kind::MediumButton;
            if (pressedGroupBtn_ == g) strength = std::max(strength, 0.85f);
        }
    } else if (target >= 0 && target < static_cast<int>(items_.size()) &&
               target < static_cast<int>(rects_.size()) && items_[static_cast<size_t>(target)].enabled) {
        const Rect ir = rects_[static_cast<size_t>(target)];
        const auto& targetItem = items_[static_cast<size_t>(target)];
        // 有项外框时外轮廓是 ir（边框比内缩 1px 的底色每边大 1px），否则光晕跟底色同矩形。
        // 悬停/按下时只保留纯色底片，不描项外框：外框矩形比底色大 1dp，
        // 且圆角各自取整，高 DPI 下容易在圆角处露出一圈不均的"边框"。
        const bool hovItem = hovered_ == target || pressed_ == target || (press01_ > 0.001f && lastPressed_ == target);
        const bool drawBorder = targetItem.borderOn && targetItem.borderWidth > 0 &&
                                (targetItem.borderColor.a > 0 || s.divider.a > 0) && !hovItem;
        r = drawBorder ? ir : ir.adjusted(dp(1), dp(1), dp(1), dp(1));
        radiusHeightPx = ir.h;
        k = targetItem.kind;
        if (targetItem.borderRadius >= 0) radiusOverride = std::max(0, targetItem.borderRadius);
    }
    if (pressedArrow_ != 0) strength = std::max(strength, 0.85f);
    if (r.isEmpty()) return false;
    if (strength <= 0.001f) return false;

    const bool large = isLarge(k);
    const bool medium = isMedium(k);
    const float sc = std::max(0.01f, scaleFactor());
    int radius = radiusOverride;
    if (radius < 0) {
        const int heightPx = radiusHeightPx > 0 ? radiusHeightPx : r.h;
        radius = ribbonCornerRadiusLogical(s, large, medium, heightPx, 0, sc);
    }
    out.rect = r;
    out.radius = radius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void RibbonPage::paint(Canvas& c) {
    ensureLayout();
    const RibbonStyle& s = style();
    const Rect all(0, 0, width(), height());

    // 页底板：纯色填充的圆角卡片，**不描边**。
    // 以前照 PipeUI 只描上/左/右三边，底边留空是为了不跟内容区多一根线，但底边那一截
    // 看着就像"边框没画完"；现在直接改成"整块填一个从主题派生的底色"（pageSurface），
    // 用明度差把功能区跟下面的内容区分开，四边都不描线。
    const int sideMargin = appearanceSidePx_ >= 0 ? appearanceSidePx_ : dp(std::max(0, s.contentSideMargin));
    const int cardRadius = appearanceRadiusPx_ >= 0
                               ? visualLogicalRadiusForPx(appearanceRadiusPx_, c.scaleFactor())
                               : std::max(0, s.contentRadius);
    const Rect card(sideMargin, 0,
                    std::max(0, width() - sideMargin * 2),
                    std::max(0, height()));
    if (card.w > 0 && card.h > 0) {
        if (s.pageShape) {
            // L5 外观钩子：整张页卡片交给皮肤函数。库不再铺 pageSurface，
            // 换肤想画描边/渐变/毛玻璃都在这一处解决。
            VisualState vs;
            vs.enabled = isEnabled();
            s.pageShape.call(c, card, vs);
        } else {
            const Color fill = s.pageSurface.a > 0 ? s.pageSurface : s.pageBg;
            if (fill.a > 0) c.fillRoundRect(card, cardRadius, fill);
        }
    }

    FontSpec font;
    font.family = theme().fontFamily;
    font.pointSize = s.fontPt;
    FontSpec titleFont = font;
    titleFont.pointSize = s.titlePt;

    const int titleH = titleHeightPx();
    const RibbonMetrics& m = metrics();
    const int pad = dp(std::max(0, s.groupPadX));
    const int iconLarge = m.largeIcon;
    const int iconSmall = m.smallIcon;
    const int iconMedium = m.mediumIcon;
    const int textLineH = std::max(dp(12), measureTextStandalone("Ag", font, scaleFactor()).h);
    // 逻辑 dp（不先乘 DPI）：Canvas 自己会换算，光晕 / 焦点环也用同口径。
    const int radius = std::max(0, s.radius);
    const int lineW = std::max(1, visualStroke(c, 1));
    // PipeUI RibbonMetrics.hpp::cornerRadiusFor：max(2, min(base*factor, height*hFactor))。
    // 按钮圆角不是一个常数，而是随**这颗按钮自己的高度**和档位（大/中/小）现算 ——
    // 这里必须传实际矩形高：中项两行一列时是 contentH/2，小项三行一列时是 contentH/3，
    // 用"标称行高"代进去会让同一页里的圆角跟公式算出来的不一样（用户说的"有些按钮圆角
    // 没按公式走"就是这个）。封顶高度传 0 时退回标称行高，仅供没有矩形的地方使用。
    auto cornerRadiusFor = [&](Kind k, int h) {
        const bool large = isLarge(k);
        const bool medium = isMedium(k);
        const int fallback = large ? m.contentHeight
                                   : (medium ? std::max(m.smallRowHeight, m.contentHeight / 2)
                                             : m.smallRowHeight);
        return ribbonCornerRadiusLogical(s, large, medium, h, fallback,
                                         std::max(0.01f, c.scaleFactor()));
    };

    // 统一的"下拉 / 翻页 V"：几何照 PipeUI paintChevron
    // （halfW = min(w*0.42, h*0.62)、halfH = min(h*0.34, halfW*0.55)）。
    // 下拉按钮的箭头、折叠组箭头、QAT「▾」、页签条折叠箭头以前各写一套系数，
    // 粗细和开角互不相同，看起来就是"几种不同的小三角"；现在只有这一份。
    auto paintChevron = [&](const Rect& box, const Color& col, int lwv, bool up) {
        if (box.w <= 0 || box.h <= 0) return;
        const float cx = static_cast<float>(box.x) + static_cast<float>(box.w) / 2.f;
        const float cy = static_cast<float>(box.y) + static_cast<float>(box.h) / 2.f;
        const float halfW = std::max(2.5f, std::min(static_cast<float>(box.w) * 0.42f,
                                                   static_cast<float>(box.h) * 0.62f));
        const float halfH = std::max(1.8f, std::min(static_cast<float>(box.h) * 0.34f, halfW * 0.55f));
        const float d = up ? -1.f : 1.f;
        c.drawLine(Point(cx - halfW, cy - d * halfH), Point(cx, cy + d * halfH), col, lwv);
        c.drawLine(Point(cx + halfW, cy - d * halfH), Point(cx, cy + d * halfH), col, lwv);
    };

    // 滚动档：内容只画在可视区里，别的滚到箭头底下就露出来了
    // 一行排开、不折叠的两档（滚动档 / 紧凑密度）都要裁到视口：
    // 以前只在 compactRow 里裁，紧凑密度下组会一路滑到卡片外的留白带上。
    const bool clipViewport = (compactRow() || density_ == RibbonDensity::Compact) && viewportWidth_ > 0;
    if (clipViewport) {
        c.save();
        c.clipRect(Rect(viewportLeft_, 0, viewportWidth_, height()));
    }

    // 1) 组：右侧分隔线 + 底部标题 + dialog launcher + 折叠后的组名按钮
    for (int g = 0; g < groupCount(); ++g) {
        const size_t gi = static_cast<size_t>(g);
        const Rect gr = groupRects_[gi];
        if (gr.isEmpty()) continue;
        const Group& grp = groups_[gi];
        const bool folded = !collapsedRects_[gi].isEmpty();

        // 面板级钩子：整组的底板（组面板）。放在分隔线之前，主题可以画卡片/描边/渐变，
        // 库内默认不铺任何东西 —— 留空即零像素变化。
        if (s.groupShape) {
            VisualState vs;
            vs.enabled = isEnabled();
            vs.hovered = folded && hoveredGroupBtn_ == g;
            vs.pressed = false;
            vs.checkT = isCollapsedGroupActive(g) ? 1.f : 0.f;
            vs.hover01 = folded ? groupFade_.level(g + 1) : 0.f;
            s.groupShape.call(c, gr, vs);
        }

        if (g + 1 < groupCount() && !groupRects_[static_cast<size_t>(g + 1)].isEmpty()) {
            if (s.divider.a > 0)
                c.fillRect(Rect(gr.right() - lineW, dp(4), lineW, std::max(0, height() - dp(8))),
                           s.divider);
        }

        if (folded) {
            // 组名按钮（PipeUI RibbonCollapsedGroupButton::paintEvent）：
            // 横排组名居中 + 底部居中一个 14×8、2px 线的"向下小箭头"，明示点这里是展开面板；
            // 悬停时底片 + 组名下方一条向两边展开的下划线。
            const Rect cr = collapsedRects_[gi];
            const float hot = groupFade_.level(g + 1);
            // C2：面板打开中的组名按钮给一层"选中底"，和 hover 叠着也不冲突
            const bool active = isCollapsedGroupActive(g);
            if (active && s.btnBgChecked.a > 0)
                c.fillRoundRect(cr.adjusted(dp(1), dp(1), dp(1), dp(1)),
                                cornerRadiusFor(Kind::MediumButton, cr.h), s.btnBgChecked);
            else if (hot && s.chipBgHover.a > 0)
                c.fillRoundRect(cr.adjusted(dp(1), dp(1), dp(1), dp(1)),
                                cornerRadiusFor(Kind::MediumButton, cr.h), s.chipBgHover.withAlpha(int(s.chipBgHover.a * hot)));

            const int arrowW = dp(14), arrowH = dp(8);
            // 箭头离底边再松开一点：贴着底线时（3dp）跟组名挤在一起，像被切掉了下半截
            const int bottomPad = dp(6);
            const int contentTop = dp(2);
            const int arrowTop = std::max(contentTop, cr.bottom() - bottomPad - arrowH);
            const int contentBottom = std::max(contentTop, arrowTop - dp(2));
            const int textH = std::max(dp(10), titleHeightPx());

            // C1：组图标（有就画在组名上方，整块往下让一行图标的位置）
            int iconBox = 0;
            if (grp.icon != IconId::None && contentBottom - contentTop >= textH + dp(12)) {
                iconBox = std::min(dp(16), std::max(dp(10), contentBottom - contentTop - textH - dp(2)));
                const PathRef gpath = iconPaintGeometry(grp.icon, iconBox, std::max(1.f, iconBox / 10.f));
                if (gpath) {
                    const Rect ib = gpath->bounds;
                    const int ix = cr.x + (cr.w - iconBox) / 2;
                    const int iy = contentTop;
                    c.fillPath(gpath, Point(static_cast<float>(ix),
                                            static_cast<float>(iy) + static_cast<float>(iconBox) / 2.f -
                                                (ib.y + static_cast<float>(ib.h) / 2.f)),
                               detail::mix01(s.groupIconIdle, s.icon, active ? 1.f : hot));
                }
            }

            // 文本区：箭头以上居中（有图标时让到图标下面）
            const int textTop = contentTop + iconBox + (iconBox > 0 ? dp(1) : 0) +
                                std::max(0, (contentBottom - contentTop - iconBox - textH) / 2);
            const Rect titleRect(cr.x + dp(2), cr.y + textTop, std::max(1, cr.w - dp(4)), textH);
            const Color fg = detail::mix01(s.groupTitle, s.text, active ? 1.f : hot);
            c.setFont(titleFont);
            c.drawText(titleRect, grp.title, fg, AlignHCenter | AlignVCenter | TextEllipsis | TextClip);

            if (hot && s.tabHoverUnderline.a > 0) {
                // 悬停下划线：原来是 1px，折叠成组名按钮后整条只有一根发丝，看不清"选中了谁"。
                // 按 2dp 走（125% 下约 2.5px），宽度仍跟着组名墨迹走。
                const int uw = std::max(dp(2), lineW + dp(1));
                const int tw = std::max(1, std::min(measureTextStandalone(grp.title, titleFont, scaleFactor()).w,
                                                    titleRect.w));
                const Rect ul(titleRect.x + (titleRect.w - tw) / 2, titleRect.y + textH, tw, uw);
                c.fillRect(ul, s.tabHoverUnderline.withAlpha(int(s.tabHoverUnderline.a * hot)));
            }

            // 下拉箭头：PipeUI 是 kRibbonChevronBoxWidth=14 / Height=8、线宽固定 2px
            const Color ac = detail::mix01(s.chevronIdle, s.chevronHot, hot);
            paintChevron(Rect(cr.x + (cr.w - arrowW) / 2, cr.y + arrowTop, arrowW, arrowH), ac,
                         std::max(1, dp(2)), false);
            continue;
        }

        if (!grp.title.empty() && titleH > 0) {
            const Rect trText(gr.x + pad, gr.bottom() - titleH, std::max(0, gr.w - pad * 2), titleH);
            c.setFont(titleFont);
            c.drawText(trText, grp.title, s.groupTitle, AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
            // 外观开关：组名下一条细线（默认关，开了才画）
            if (groupTitleUnderline_) {
                const int tw = std::max(1, std::min(measureTextStandalone(grp.title, titleFont, scaleFactor()).w,
                                                    trText.w));
                const Rect ul(trText.x + (trText.w - tw) / 2, trText.bottom() - dp(1), tw,
                              std::max(1, dp(1)));
                c.fillRect(ul, s.titleUnderline);
            }
        }
        if (grp.launcher) {
            const Rect lr = launchers_[gi];
            if (!lr.isEmpty()) {
                const float hot = groupFade_.level(-g - 1);
                const Color fg = detail::mix01(s.groupTitle, s.text, hot);
                if (hot && s.chipBgHover.a > 0) c.fillRoundRect(lr, 2, s.chipBgHover.withAlpha(int(s.chipBgHover.a * hot)));
                // PipeUI paintDialogLauncher 的形状：一条 45° 斜箭杆 + 一个"直角弯"箭嘴
                // （横边 + 竖边在右下角闭合）。
                // 以前是"drawLine 斜杆 + 两个 fillRect 拼箭嘴"，加粗之后箭嘴跟斜杆之间
                // 会露一道缝，放大看像三块碎片拼不上。现在整只箭头就是一份路径数据：
                // 横边、竖边、斜杆各给一个同向轮廓，非零环绕直接取并集 —— 拐角天然封闭，
                // 笔画再粗也是完整箭头。
                const float side = std::max(9.f, std::min(lr.w, lr.h) * 0.92f);
                const float cx = lr.x + lr.w * 0.5f;
                const float cy = lr.y + lr.h * 0.5f;
                // 笔画粗细按字形边长成比例（0.16×side，夹在 1.4~2.2px）：笔宽跟边长同阶时，
                // 箭嘴那两条边就只剩两个"点"，整个字形糊成方块。
                const float t = std::max(1.4f, std::min(2.2f, side * 0.16f));
                const float half = t * 0.5f;
                // 箭嘴两条边要明显长于笔宽（>=3 倍），否则角上一叠就成小方块
                const float arm = std::max(side * 0.55f, t * 3.f);
                const float hx = cx + side * 0.30f, hy = cy + side * 0.30f;   // 箭嘴外角
                const float tx = cx - side * 0.18f, ty = cy - side * 0.18f;   // 箭杆末端

                auto path = std::make_shared<PathData>();
                auto tick = [&path](float x0, float y0, float x1, float y1) {
                    path->beginContour();
                    path->addPoint(x0, y0);
                    path->addPoint(x1, y0);
                    path->addPoint(x1, y1);
                    path->addPoint(x0, y1);
                };
                tick(hx - arm, hy - t, hx, hy);          // 横边
                tick(hx - t, hy - arm, hx, hy);          // 竖边
                // 斜杆：端点向两侧各偏半个法向（法向 = 45° 方向的垂线）
                const float nx = -half * 0.70710678f, ny = half * 0.70710678f;
                path->beginContour();
                path->addPoint(tx + nx, ty + ny);
                path->addPoint(tx - nx, ty - ny);
                path->addPoint(hx - nx, hy - ny);
                path->addPoint(hx + nx, hy + ny);
                path->computeBounds(1);
                c.fillPath(PathRef(path), Point(0, 0), fg);
            }
        }
    }

    // 2) 项
    for (int i = 0; i < itemCount(); ++i) {
        const size_t ii = static_cast<size_t>(i);
        const Item& it = items_[ii];
        const Rect ir = rects_[ii];
        if (ir.isEmpty()) continue;

        if (it.kind == Kind::Separator) {
            if (s.divider.a > 0)
                c.fillRect(Rect(ir.x + (ir.w - lineW) / 2, ir.y + dp(2), lineW,
                                std::max(0, ir.h - dp(4))),
                           s.divider);
            continue;
        }
        if (it.kind == Kind::Widget) continue;   // 真控件自己画

        // C4：说明文字 / 占位。标签按小项的字号、竖直居中，不吃点击。
        if (it.kind == Kind::Label) {
            const bool enL = isEnabled() && it.enabled;
            c.setFont(font);
            c.drawText(ir, it.text, enL ? s.groupTitle : s.textDisabled,
                       AlignVCenter | AlignLeft | TextEllipsis | TextClip);
            continue;
        }
        if (it.kind == Kind::Spacer) continue;

        const bool en = isEnabled() && it.enabled;
        const Color fg = !en ? s.textDisabled : s.text;

        if (it.kind == Kind::Gallery) {
            // 首屏：一行 chip（大按钮式：图标在上、文字在下）+ 右侧导轨（上翻/下翻/展开）
            const int n = galleryVisibleCount(it);
            const int cnt = static_cast<int>(it.entries.size());
            const int first = std::clamp(it.baseFirst, 0, std::max(0, cnt - 1));
            const int textH = textLineH;
            const int iconBox = std::max(1, iconLarge + dp(3));
            const int capGap = textH > 0 ? std::max(dp(1), m.largeTextGap - dp(1)) : 0;
            const Rect rail = galleryRailRect(i);

            // ---- 画布（照 PipeUI RibbonGallery::paintEvent 的顺序）----
            // ① 底板：卡片色圆角矩形，圆角按大按钮口径、用画廊实际高度现算；四周 1px 描边。
            //    以前这里什么都没有，画廊和 Ribbon 底板糊成一片，用户看到的就是"没有边框"。
            const int panelRadius = cornerRadiusFor(Kind::LargeButton, ir.h);
            Color panelFill = s.pageSurface;
            if (panelFill.a == 0) panelFill = s.popupBg;
            const Color edge = s.galleryEdge;
            c.fillRoundRect(ir, panelRadius, panelFill);
            // ② 导轨底色：surface 混 16% 边框色（压暗一档），裁进圆角面板里。
            if (!rail.isEmpty()) {
                const Color railFill = Color::lerp(panelFill, edge, 0.16f);
                c.save();
                c.clipRoundRect(ir, panelRadius);
                c.fillRect(Rect(rail.x, ir.y, std::max(0, ir.right() - rail.x), ir.h), railFill);
                c.restore();
            }
            // ③ 面板描边 + 内容/导轨之间的 1px 竖线（PipeUI：分隔线 alpha *1.8、下限 0.45）。
            c.strokeRoundRect(ir, panelRadius, edge, std::max(1, visualStroke(c, 1)));
            const Color div = s.galleryDivider;
            if (!rail.isEmpty()) {
                c.fillRect(Rect(rail.x - std::max(1, dp(1)), ir.y + dp(1), std::max(1, dp(1)),
                                std::max(0, ir.h - dp(2))),
                           div);
            }
            // 首屏翻页动画：逻辑首项已经是目标 baseFirst，绘制期按 from→to 的槽位位移滑过去
            // （PipeUI RibbonGallery::_pageAnimation 口径），并裁剪在条目内容区里。
            const bool pageAnim = it.pageAnimMs >= 0.f && it.pageAnimFrom != it.pageAnimTo;
            float pageT = 1.f;
            if (pageAnim) {
                const Motion gm = style().galleryPage;
                const float ms = static_cast<float>(std::max(1, gm.ms));
                const float u = std::min(1.f, it.pageAnimMs / ms);
                const Easing& pe = gm.ease;
                pageT = pe.valid() ? pe(u) : (1.f - (1.f - u) * (1.f - u) * (1.f - u));
            }
            const int slotW = gallerySlotW(it);
            const int chipPad = dp(kGalleryPad) + dp(1);
            const int railSide = galleryRailW() + dp(1) + dp(kGalleryPad);
            const Rect chipClip(ir.x + chipPad, ir.y + chipPad, std::max(0, ir.w - chipPad - railSide),
                                std::max(0, ir.h - chipPad * 2));
            const int animBase = pageAnim ? std::min(it.pageAnimFrom, it.pageAnimTo) : first;
            const int animEnd = pageAnim ? std::max(it.pageAnimFrom, it.pageAnimTo) : first;
            const float slidePx = pageAnim
                                      ? static_cast<float>(it.pageAnimFrom - animBase) * slotW +
                                            (static_cast<float>(it.pageAnimTo - it.pageAnimFrom) * slotW) * pageT
                                      : 0.f;
            const int drawLast = std::min(cnt, animEnd + n);
            c.save();
            c.clipRect(chipClip);
            for (int ei = animBase; ei < drawLast; ++ei) {
                const Rect cr(static_cast<int>(std::lround(static_cast<float>(chipClip.x) +
                                                           static_cast<float>(ei - animBase) * slotW - slidePx)),
                              chipClip.y, std::max(1, slotW - dp(kGalleryGap)), chipClip.h);
                const int kSlot = ei - it.baseFirst;
                const bool slotVisible = kSlot >= 0 && kSlot < n;
                if (cr.right() <= chipClip.x || cr.x >= chipClip.right()) continue;
                const RibbonGalleryEntry& e = it.entries[static_cast<size_t>(ei)];
                const bool eChk = galleryEntryIsChecked(e);
                const bool eOn = galleryEntryIsEnabled(e);
                const IconId eIcon = galleryEntryIcon(e);
                const std::string eText = galleryEntryText(e);
                const float hot = en && slotVisible ? chipFade_.level({i + 1, kSlot}) : 0.f;
                // 圆角按"大按钮"口径、用实际格高算（跟大按钮同一套公式）
                const int chipRadius = cornerRadiusFor(Kind::LargeButton, cr.h);
                if (eChk) c.fillRoundRect(cr, chipRadius, s.btnBgChecked);
                else if (hot) c.fillRoundRect(cr, chipRadius,
                                              detail::mix01(Color(s.btnBgHover.r, s.btnBgHover.g, s.btnBgHover.b, 0),
                                                            s.btnBgHover, hot));
                // 内容按"格子实际高度"自适应（PipeUI paintCell 的 fittingIcon 口径）：
                // 紧凑档格子是近正方形，图标 + 一行字常常比格子高，直接把文字挤出格子下沿（会被面板边裁掉）。
                // 先把图标压到"放得下这一行字"，压到 18dp 还放不下就只画图标。
                const int innerH = std::max(1, cr.h - dp(2));
                int chipIcon = iconBox;
                int chipTextH = textH;
                if (chipIcon + capGap + chipTextH > innerH) {
                    chipIcon = std::max(dp(14), innerH - capGap - chipTextH);
                    if (chipIcon < dp(18) && chipTextH > 0) {
                        chipTextH = 0;
                        chipIcon = std::max(dp(14), innerH);
                    }
                }
                const int chipTotal = chipIcon + (chipTextH > 0 ? capGap : 0) + chipTextH;
                const int top = cr.y + std::max(0, (cr.h - chipTotal) / 2) + dp(1);
                const Color ic = eChk ? s.tabIndicator : ((en && eOn) ? s.icon : s.textDisabled);
                // 位图：命令注册表里的优先，否则用条目自带
                ImageRef eBitmap = e.bitmapIcon;
                if (const RibbonCommand* gc = galleryCommand(e)) {
                    if (gc->bitmapIcon) eBitmap = gc->bitmapIcon;
                }
                if ((eIcon != IconId::None || static_cast<bool>(eBitmap)) && chipIcon > 0) {
                    if (eBitmap) {
                        const ImageRef draw = eOn ? eBitmap : grayscaleImage(eBitmap);
                        const Rect dst(cr.x + (cr.w - chipIcon) / 2, top, chipIcon, chipIcon);
                        c.drawImage(draw, Rect(0, 0, draw->width, draw->height), dst, 1.f,
                                    ImageQuality::Box);
                    } else {
                        // 矢量：横向上按墨迹居中（跟大按钮同一个口径），纵向居中在图标框里
                        const PathRef gp = iconPaintGeometry(eIcon, chipIcon, std::max(1.f, chipIcon / 12.f));
                        if (gp) {
                            const Rect b = gp->bounds;
                            const float cx = static_cast<float>(cr.x + (cr.w - b.w) / 2) - static_cast<float>(b.x);
                            const float cy = static_cast<float>(top + (chipIcon - b.h) / 2);
                            c.fillPath(gp, Point(cx, cy), ic);
                        }
                    }
                }
                if (!eText.empty() && chipTextH > 0) {
                    c.setFont(font);
                    c.drawText(Rect(cr.x, top + chipIcon + capGap, cr.w, chipTextH), eText, fg,
                               AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
                }
            }
            c.restore();
            // 导轨：三格等分（紧凑档只有「展开」整格）。分隔线常驻、箭头按可用性提亮/压暗。
            if (!rail.isEmpty()) {
                const bool anyUp = first > 0;
                const bool anyDown = first + n < cnt;
                const Color dim = s.textDisabled;
                const Color norm = en ? s.icon : s.textDisabled;
                const int lw2 = std::max(1, visualStroke(c, 1));
                const Rect upR = galleryUpRect(i);
                const Rect dnR = galleryDownRect(i);
                const Rect exR = galleryExpandRect(i);
                // 格子的 hover/press 底色：**铺满整格、不带圆角**（PipeUI railCellFill 就是
                // drawRect 一整块）。以前这里 fillRoundRect(r, 3dp)，三格各缩成小圆角块，
                // 跟"右侧是一条竖直导轨"的观感对不上。
                auto cellFill = [&](const Rect& r, int tag, bool usable) {
                    if (!usable || r.isEmpty()) return;
                    const float fade = chipFade_.level({i + 1, tag});
                    if (fade <= 0.f) return;
                    const bool pressed = pressed_ == i;
                    c.fillRect(r, pressed ? s.railCellPressed : s.railCellHover.withAlpha(int(s.railCellHover.a * fade)));
                };
                cellFill(upR, -3, anyUp);
                cellFill(dnR, -4, anyDown);
                cellFill(exR, -2, true);
                const int chW = std::min(dp(9), std::max(dp(4), rail.w - dp(2)));
                const int chH = std::max(2, chW / 3);
                if (!upR.isEmpty()) {
                    paintChevron(Rect(upR.x + (upR.w - chW) / 2, upR.y + (upR.h - chH) / 2, chW, chH),
                                 anyUp ? norm : dim, lw2, true);
                    paintChevron(Rect(dnR.x + (dnR.w - chW) / 2, dnR.y + (dnR.h - chH) / 2, chW, chH),
                                 anyDown ? norm : dim, lw2, false);
                    // 格与格之间的横线（PipeUI 里用的是同一根提亮过的 divider）
                    c.fillRect(Rect(rail.x + dp(1), upR.bottom(), std::max(1, rail.w - dp(2)),
                                    std::max(1, dp(1))), div);
                }
                // 「展开」= 上面一条短横 + 下面一个箭头（PipeUI 的画法，不是双箭头叠画）
                if (!exR.isEmpty()) {
                    if (!upR.isEmpty()) {
                        c.fillRect(Rect(rail.x + dp(1), exR.y - std::max(1, dp(1)), std::max(1, rail.w - dp(2)),
                                        std::max(1, dp(1))), div);
                    }
                    const float hov = chipFade_.level({i + 1, -2});
                    const Color cch = detail::mix01(norm, s.text, hov);
                    const int cx = exR.x + exR.w / 2;
                    const int barW = std::min(dp(9), std::max(dp(4), rail.w - dp(2)));
                    const int barY = exR.y + exR.h / 2 - chH;
                    c.drawLine(Point(cx - barW / 2, barY), Point(cx + barW / 2, barY), cch, lw2);
                    paintChevron(Rect(cx - barW / 2, barY + dp(2), barW, chH), cch, lw2, false);
                }
            }
            continue;
        }

        const bool press = en && pressed_ == i;
        // 按下时也别把 hover 观感丢掉：hover 底照铺，按下只在它上面叠一层。
        const bool hov = en && (hovered_ == i || press);
        const float level = en ? pageFade_.level(i + 1) : 0.f;
        const bool fading = !hov && level > 0;
        const Rect menuRect = itemMenuRectAt(i);
        const bool split = it.split && !menuRect.isEmpty();
        const bool arrowHov = split && ((hov && hoveredMenu_ == i) || (fading && lastHoveredMenu_ == i));

        // 主体和箭头使用同一个圆角外形，分别裁到自己的命中区。
        const Rect inset = ir.adjusted(dp(1), dp(1), dp(1), dp(1));
        const Rect background = inset.isEmpty() ? ir : inset;
        const Rect mainRegion = !split ? ir
            : bottomArrow(it.kind) ? Rect::fromLTRB(ir.x, ir.y, ir.right(), menuRect.y)
                                   : Rect::fromLTRB(ir.x, ir.y, menuRect.x, ir.bottom());
        auto paintBackground = [&](Color color, const Rect& region) {
            if (color.a == 0 || region.isEmpty()) return;
            if (split) {
                c.save();
                c.clipRect(region);
            }
            c.fillRoundRect(background, cornerRadiusFor(it.kind, ir.h), color);
            if (split) c.restore();
        };
        if (s.shape) {
            // L5 外观钩子：底板整块交给皮肤函数，库里只画图标与文字。
            // 主题要换"胶囊/描边/渐变/强调条"这类形态时不用改库代码，
            // 也不用为外观创建控件 —— 皮肤自己按 r 和 h 算圆角。
            VisualState vs;
            vs.enabled = en;
            vs.hovered = hov && !arrowHov;
            vs.pressed = press;
            vs.focused = false;
            vs.hover01 = arrowHov ? 0.f : level;
            vs.checkT = it.checked ? 1.f : 0.f;
            s.shape.call(c, background, vs);
        } else {
            // 1) hover / 选中底
            const Color hoverCol = detail::mix01(Color(s.btnBgHover.r, s.btnBgHover.g, s.btnBgHover.b, 0),
                                                s.btnBgHover, press ? 1.f : level);
            Color bg(0, 0, 0, 0);
            if (it.checked) bg = s.btnBgChecked;
            else if ((hov || fading) && !arrowHov) bg = hoverCol;
            paintBackground(bg, mainRegion);
            if (arrowHov) paintBackground(hoverCol, menuRect);

            // 2) 按下：叠在被按的那一段上（主体 / 箭头各管各的）。
            //    按下时整颗按钮先按 hover 铺满，再叠按下色，于是没被按的另一半仍然亮着。
            if (press) {
                if (hov) paintBackground(it.checked ? s.btnBgChecked : s.btnBgHover, ir);
                const Rect hitRegion = (!split || !pressedSplitArrow_) ? mainRegion : menuRect;
                if (!hitRegion.isEmpty()) {
                    c.save();
                    c.clipRect(hitRegion);
                    c.fillRoundRect(background, cornerRadiusFor(it.kind, ir.h), s.btnBgPressed);
                    c.restore();
                }
            }
        }

        const Color ic = !en ? s.textDisabled : (it.checked ? s.tabIndicator : s.icon);
        const bool hasIcon = it.icon != IconId::None || static_cast<bool>(it.bitmapIcon);

        // 图标在给定盒子里双向居中（盒宽、盒高分开传：大项要横向占满、纵向只占 iconLarge）
        auto drawIcon = [&](int left, int top, int boxW, int boxH, int px) {
            if (px <= 0 || boxW <= 0 || boxH <= 0) return;
            // 勾选项（PipeUI RibbonCheckBox）：在图标的位置画勾选框，不画图标。
            // 直接调外观层 paintCheckVisual —— 它就是 CheckBox / RadioButton / 表格单元格 /
            // 面板共用那一条路（圆角、边框、hover 提亮、主题色填充、对号几何都在里面）。
            // 以前这里手画"描边方框 + 两段线对号"，跟真 CheckBox 是两套，难怪对不上。
            if (it.checkBox) {
                const CheckStyle cs = resolveCheck(theme());
                const int bs = std::min(visualDp(c, cs.boxSize), std::min(boxW, boxH));
                const Rect b(left + (boxW - bs) / 2, top + (boxH - bs) / 2, bs, bs);
                VisualState vs;
                vs.enabled = en;
                vs.hovered = hov && !arrowHov;
                vs.hover01 = arrowHov ? 0.f : level;
                paintCheckVisual(c, b, theme(), cs, vs, it.checked ? 1.f : 0.f, false, CheckShape::Box,
                                 std::string(), Rect(), 0);
                if (it.partial) {
                    // 半选：框内一条横杠（PipeUI Qt::PartiallyChecked 的观感），颜色跟对号同档
                    const int dw = std::max(2, bs / 2);
                    const int dh = std::max(1, dp(2));
                    c.fillRect(Rect(b.x + (b.w - dw) / 2, b.y + (b.h - dh) / 2 - dh / 2, dw, dh),
                               en ? s.tabIndicator : s.textDisabled);
                }
                return;
            }
            if (!hasIcon) return;
            if (it.bitmapIcon) {
                // 位图优先：缩放进 px 格、居中；禁用态画去饱和副本
                const ImageRef draw = en ? it.bitmapIcon : grayscaleImage(it.bitmapIcon);
                const Rect dst(left + (boxW - px) / 2, top + (boxH - px) / 2, px, px);
                c.drawImage(draw, Rect(0, 0, draw->width, draw->height), dst, 1.f,
                            ImageQuality::Box);
                return;
            }
            const PathRef g2 = iconPaintGeometry(it.icon, px, std::max(1.f, px / 12.f));
            if (!g2) return;
            // 纵向按"墨迹包围盒"居中，不按 24 网格：每个图标的上下留白并不一样
            // （有的下沿空出两三格），按网格落位就会整体看起来靠下。横向仍按网格对齐，
            // 这样一列图标的左沿齐平。
            const Rect b = g2->bounds;
            const float cx = static_cast<float>(left + (boxW - px) / 2);
            const float inkCy = b.y + static_cast<float>(b.h) / 2.f;
            const float cy = static_cast<float>(top) + static_cast<float>(boxH) / 2.f;
            c.fillPath(g2, Point(cx, cy - inkCy), ic);
        };

        const Kind fk = fitKind(it);
        if (isLarge(fk) && !largeAsSmall() && !forceSmall()) {
            // 大项：图标在上、文字紧贴其下，整块在列内纵向居中。
            // 标签按 PipeUI largeTextLines 排：整串装得下就一行，装不下断两行。
            // 行数取 metrics（PipeUI：Loose 两行、Normal 一行）—— Normal 下写死两行
            // 会把"图标 + 一行文字"的按钮撑成三行小按钮那么高，页高就降不下来。
            const int largeLines = std::max(1, std::min(2, m.largeTextLines));
            const int iconBox = std::max(1, iconLarge + dp(3));
            // 宽松档的大项箭头是**底部横带**，它会从下面吃掉一段：整块必须让开这条带，
            // 否则高度一收紧，文字下沿就压进箭头带里（"文本与下拉按钮重叠"）。
            const int bandH = bottomArrow(it.kind) ? menuRect.h : 0;
            const int availH = std::max(1, ir.h - bandH);
            // 两行档里的大项也带"右侧竖条"箭头：图标与文字都要让开那一条，
            // 否则文字右端顶到箭头上（这就是"箭头离文本太近"）。
            const int sideTail = menuTailW(it);
            // 图标与文字在按钮整宽内水平居中（只让开右侧下拉箭头竖条）；
            // 以前按 ir.w - spacing 算盒宽又贴左 +2dp 起画，整组内容相对按钮中心偏左半档。
            const int boxW = std::max(0, ir.w - sideTail);
            if (it.wrapText != it.text || it.wrapW != boxW || it.wrapLineH != textLineH) {
                wrapLargeLabel(c, font, scaleFactor(), it.text, boxW, largeLines, it.wrapL1, it.wrapL2);
                it.wrapText = it.text;
                it.wrapW = boxW;
                it.wrapLineH = textLineH;
            }
            const int nl = it.wrapL1.empty() ? 0 : (it.wrapL2.empty() ? 1 : 2);
            const int textH = nl * textLineH;
            const int gap = textH > 0 ? std::max(dp(1), m.largeTextGap - dp(1)) : 0;
            const int totalH = iconBox + gap + textH;
            const int top = ir.y + std::max(0, (availH - totalH) / 2) + dp(1);   // +1dp 光学补偿
            drawIcon(ir.x, top, boxW, iconBox, iconBox);
            if (textH > 0) {
                c.setFont(font);
                const int tx = ir.x;
                int ty = top + iconBox + gap;
                c.drawText(Rect(tx, ty, boxW, textLineH), it.wrapL1, fg,
                           AlignHCenter | AlignVCenter | TextClip);
                if (nl > 1) {
                    ty += textLineH;
                    c.drawText(Rect(tx, ty, boxW, textLineH), it.wrapL2, fg,
                               AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
                }
            }
        } else {
            // 中项 / 小项同一路横排：图标左、文字右（Compact 档的大项也按中项排）
            const int iconPx = forceSmall() ? iconSmall
                                            : ((isMedium(fk) || isLarge(fk)) ? iconMedium : iconSmall);
            // 下拉按钮的文字右边要留出箭头那一小块（宽口径与 itemMenuRect 的右侧竖条一致）
            const int tail = menuTailW(it);
            const int sp = m.spacing;
            const bool hasVisual = hasIcon || it.checkBox;
            const bool hasText = !it.text.empty() && showAllText_;
            const int fullTw = hasText ? measureTextStandalone(it.text, font, scaleFactor()).w : 0;
            // 主区域（扣掉右侧箭头带）内整块【图标 + 间距 + 文本】水平居中；
            // 以前从 ir.x + spacing/2 起贴左画，紧凑档统一按 Medium 宽后短文本按钮
            // 右侧会空出一大截，看起来就是图标和文字不居中。
            const int innerW = std::max(0, ir.w - tail);
            const int gap = (hasVisual && fullTw > 0) ? sp / 2 : 0;
            const int maxTw = std::max(0, innerW - sp - (hasVisual ? iconPx + gap : 0));
            const int shownTw = std::min(fullTw, maxTw);
            const int contentW = (hasVisual ? iconPx : 0) + (shownTw > 0 ? gap : 0) + shownTw;
            int left = ir.x + std::max(0, (innerW - contentW) / 2);
            if (hasVisual) {
                // 垂直严格居中在按钮行高里（不再加 1dp 整体下移，图标/文字与底板中心对齐）
                drawIcon(left, ir.y, iconPx, ir.h, iconPx);
                left += iconPx + (shownTw > 0 ? gap : 0);
            }
            if (shownTw > 0) {
                c.setFont(font);
                c.drawText(Rect(left, ir.y, shownTw, ir.h), it.text, fg,
                           AlignLeft | AlignVCenter | TextEllipsis | TextClip);
            }
        }

        // C7：项外框（默认关）。颜色无效（a==0）时取主题边框色；半径 -1 跟随档位圆角。
        // hover/按下时只画纯色底片、不描项外框（避免圆角处露出一圈边框）。
        if (it.borderOn && it.borderWidth > 0 && !hov) {
            const int bw = std::max(1, dp(it.borderWidth));
            const int br = it.borderRadius >= 0 ? it.borderRadius : cornerRadiusFor(fk, ir.h);  // 逻辑 dp，交给画布换算
            const Color bc = it.borderColor.a > 0 ? it.borderColor : s.divider;
            c.strokeRoundRect(ir, br, bc, bw);
        }

        // 下拉按钮的箭头（大小项同一套画法，位置由 itemMenuRect 给）：
        // 底部横带 or 右侧竖条，取决于这颗按钮落在哪种布局档里。
        if (!it.menu.empty() && (it.enabled || !en)) {
            const Rect& mr = menuRect;
            if (!mr.isEmpty()) {
                const int lw2 = std::max(1, visualStroke(c, 1));
                const Color ch = en ? s.groupTitle : s.textDisabled;
                // SplitButton 的分隔线只在**悬停**时露出来：平时按钮是一整块平面，
                // 常显一条线会把按钮"切成两个"，跟 PipeUI 的复合按钮观感不一致。
                if (it.split && hov) {
                    const Color sep = en ? s.splitSeparator : s.splitSeparatorDisabled;
                    if (bottomArrow(it.kind)) {
                        c.fillRect(Rect(ir.x + dp(1), mr.y, std::max(0, ir.w - dp(2)), std::max(1, lw2)), sep);
                    } else {
                        c.fillRect(Rect(mr.x, ir.y + dp(1), std::max(1, lw2), std::max(0, ir.h - dp(2))), sep);
                    }
                }
                // 箭头：跟折叠组那颗同尺寸（14×8）、同线宽（2dp），不再各画一套
                const int cw = std::min(dp(14), std::max(0, mr.w));
                const int chh = std::min(dp(8), std::max(0, mr.h));
                paintChevron(Rect(mr.x + (mr.w - cw) / 2, mr.y + (mr.h - chh) / 2, cw, chh), ch,
                             std::max(1, dp(2)), false);
            }
        }

        // L5 外观钩子 decor：整颗按钮（底板 + 图标 + 文字 + 箭头）画完之后追加一层。
        // 换肤要画"选中强调条、角标、外发光"这类东西时挂这里，不用改库，也不用为它建控件。
        if (s.decor) {
            VisualState vs;
            vs.enabled = en;
            vs.hovered = hov && !arrowHov;
            vs.pressed = press;
            vs.hover01 = arrowHov ? 0.f : level;
            vs.checkT = it.checked ? 1.f : 0.f;
            s.decor.call(c, ir, vs);
        }
    }

    // 面板级钩子（后置层）：整组的项都画完之后，按组矩形再追加一遍。
    if (s.groupDecor) {
        for (int g = 0; g < groupCount(); ++g) {
            const size_t gi = static_cast<size_t>(g);
            const Rect gr = groupRects_[gi];
            if (gr.isEmpty()) continue;
            VisualState vs;
            vs.enabled = isEnabled();
            vs.hovered = !collapsedRects_[gi].isEmpty() && hoveredGroupBtn_ == g;
            vs.checkT = isCollapsedGroupActive(g) ? 1.f : 0.f;
            vs.hover01 = !collapsedRects_[gi].isEmpty() ? groupFade_.level(g + 1) : 0.f;
            s.groupDecor.call(c, gr, vs);
        }
    }

    // 键盘光标：一圈主色描边。口径与 Toolbar 的焦点环一致（focusRing + focusRingWidth），
    // 圆角跟着这颗项自己的档位走，折叠组按中项算。
    if (cursor_.valid()) {
        Rect hr;
        Kind hk = Kind::MediumButton;
        if (cursor_.item >= 0) {
            hr = rects_[static_cast<size_t>(cursor_.item)];
            hk = items_[static_cast<size_t>(cursor_.item)].kind;
        } else {
            hr = collapsedRects_[static_cast<size_t>(cursor_.foldedGroup)];
        }
        if (!hr.isEmpty()) {
            c.strokeRoundRect(hr.adjusted(dp(1), dp(1), dp(1), dp(1)),
                              cornerRadiusFor(hk, hr.h), s.focusRing,
                              visualStroke(c, theme().focusRingWidth));
        }
    }

    if (clipViewport) c.restore();

    // 3) 右端「」：还有组没放下
    if (!overflowRect_.isEmpty()) {
        const float hov = pageFade_.level(-2);
        if (hov) c.fillRoundRect(overflowRect_, radius,
                                 detail::mix01(Color(s.btnBgHover.r, s.btnBgHover.g, s.btnBgHover.b, 0),
                                               s.btnBgHover, hov));
        const Color fg = detail::mix01(s.icon, s.text, hov);
        const int ap = std::max(4, dp(5));
        const int cx = overflowRect_.x + overflowRect_.w / 2;
        const int cy = overflowRect_.y + overflowRect_.h / 2;
        const int step = std::max(3, ap / 2 + 1);
        for (int k = 0; k < 2; ++k) {
            const int x = cx - step + k * step;
            const int half = std::max(1, dp(2));
            c.drawLine(Point(x - half, cy - ap / 2), Point(x + half, cy), fg, lineW);
            c.drawLine(Point(x + half, cy), Point(x - half, cy + ap / 2), fg, lineW);
        }
    }

    // 4) 滚动档两侧箭头（压在内容之上，命中优先）
    //    常态**不铺底**（一块方色块压在卡片边上太丑），鼠标进来/按下才渐显一块主题色底
    //    —— 这次反馈靠"多了一块 accent 底色"，而不是只把 chevron 提亮（太弱，像没反应）。
    //    底色的外侧两个角照抄卡片圆角（Corners 只给外角），所以贴边也不会溢出圆角。
    auto paintArrow = [&](const Rect& r, bool left) {
        if (r.isEmpty()) return;
        const float hov = pageFade_.level(left ? -3 : -4);
        const int dir = left ? -1 : 1;
        const bool pressed = pressedArrow_ == dir;
        const float idleOp = std::clamp(s.scrollArrowIdleOpacity, 0.f, 1.f);
        const float hotOp = std::clamp(s.scrollArrowHotOpacity, 0.f, 1.f);
        const float op = idleOp + (hotOp - idleOp) * hov;
        // 底色：hover 按进度 hov 渐显（0→1），按下直接满档
        const Color bg = pressed ? s.scrollArrowBgPressed : s.scrollArrowBgHover;
        const float bgT = pressed ? 1.f : hov;
        if (bg.a > 0 && bgT > 0.004f) {
            // 外侧两个角用**卡片实际用的那个圆角**（含外观覆盖），内侧直角：之前一律按
            // contentRadius 取，页面被外观改成别的圆角时，角上就会露出一小块方角。
            const float rr = static_cast<float>(std::max(0, cardRadius));
            const Corners cn = left ? Corners(rr, 0.f, 0.f, rr) : Corners(0.f, rr, rr, 0.f);
            c.fillRoundRect(r, cn, bg.withAlpha(static_cast<int>(std::lround(
                                         static_cast<float>(bg.a) * bgT))));
        }
        // PipeUI RibbonPage::scrollArrow 的绘制口径：整块按钮里画一个"盒内缩 3px"的
        // chevron（paintChevron：halfW = min(w*0.42, h*0.62)、halfH = min(h*0.34, halfW*0.55)，
        // 线宽 1.2 逻辑像素、圆头圆角），四个方向共用同一个"向下 V"旋转过去。
        const int inset = std::max(dp(2), std::min(r.w, r.h) / 6);
        const Rect gb = r.adjusted(inset, inset, inset, inset);
        if (gb.w <= 0 || gb.h <= 0) return;
        const float cx = static_cast<float>(gb.x) + static_cast<float>(gb.w) / 2.f;
        const float cy = static_cast<float>(gb.y) + static_cast<float>(gb.h) / 2.f;
        const float halfW = std::max(2.5f, std::min(static_cast<float>(gb.w) * 0.42f,
                                                    static_cast<float>(gb.h) * 0.62f));
        const float halfH = std::max(1.8f, std::min(static_cast<float>(gb.h) * 0.34f, halfW * 0.55f));
        const Color fg0 = detail::mix01(s.scrollArrowIdle, s.scrollArrowHot, hov);   // secondaryColor 0.9 / 0.62
        const Color fg = fg0.withAlpha(static_cast<int>(std::lround(static_cast<float>(fg0.a) * op)));
        const int aw = std::max(1, static_cast<int>(std::lround(1.2 * static_cast<double>(scaleFactor()))));
        if (left) {
            c.drawLine(Point(cx + halfH, cy - halfW), Point(cx - halfH, cy), fg, aw);
            c.drawLine(Point(cx - halfH, cy), Point(cx + halfH, cy + halfW), fg, aw);
        } else {
            c.drawLine(Point(cx - halfH, cy - halfW), Point(cx + halfH, cy), fg, aw);
            c.drawLine(Point(cx + halfH, cy), Point(cx - halfH, cy + halfW), fg, aw);
        }
    };
    if (scrollLeftShown()) paintArrow(leftArrowRect_, true);
    if (scrollRightShown()) paintArrow(rightArrowRect_, false);

    // KeyTip 徽标不在这里画：它得"浮"到按钮上方、并且能压过相邻组，
    // 画在页面自己的 paint 里会被随后的子控件（命令组）盖掉。
    // 见 RibbonPage::paintTree() 的浮层。

    // ---- 自定义模式（B18）：虚线外框 + 组把手 ----
    // Canvas 没有 dash，虚线用一段段短线拼；只画视觉、不接拖拽。
    if (customizeMode_) {
        Color line = theme().focusRing;
        if (line.a == 0) line = s.tabIndicator;
        const int on = std::max(1, dp(4));
        const int off = std::max(1, dp(3));
        auto dashedH = [&](int x0, int x1, int y) {
            for (int x = x0; x < x1; x += on + off) {
                const int xe = std::min(x + on, x1);
                if (xe > x) c.drawLine(Point(x, y), Point(xe, y), line, 1);
            }
        };
        auto dashedV = [&](int y0, int y1, int x) {
            for (int y = y0; y < y1; y += on + off) {
                const int ye = std::min(y + on, y1);
                if (ye > y) c.drawLine(Point(x, y), Point(x, ye), line, 1);
            }
        };
        for (int g = 0; g < groupCount(); ++g) {
            if (hiddenGroup_[static_cast<size_t>(g)]) continue;
            const Rect gr = groupRects_[static_cast<size_t>(g)];
            if (gr.isEmpty() || gr.w < dp(6) || gr.h < dp(6)) continue;
            const int x0 = gr.x + dp(1);
            const int x1 = gr.right() - dp(1);
            const int y0 = gr.y + dp(1);
            const int y1 = gr.bottom() - dp(1);
            dashedH(x0, x1, y0);
            dashedH(x0, x1, y1 - 1);
            dashedV(y0, y1, x0);
            dashedV(y0, y1, x1 - 1);

            // 把手：一小块圆角底 + 六颗点（视觉上像"可以抓"，但按约定不接拖拽）
            const Rect hr = groupHandleRect(g);
            if (hr.isEmpty()) continue;
            c.fillRoundRect(hr, 2, line);
            const Color dot = (s.pageSurface.a > 0 ? s.pageSurface : s.pageBg);
            const int r = std::max(1, dp(1));
            for (int row = 0; row < 2; ++row) {
                for (int col = 0; col < 3; ++col) {
                    const int cx = hr.x + hr.w / 2 - r * 5 + col * r * 4;
                    const int cy = hr.y + hr.h / 2 - r * 2 + row * r * 4;
                    c.fillEllipse(Rect(cx, cy, r * 2, r * 2), dot);
                }
            }
        }
    }
}

// ------------------------------------------------------------------ 交互

void RibbonPage::updateHover(int index) {
    if (hovered_ == index) return;
    hovered_ = index;
    if (index >= 0) lastHovered_ = index;
    if (index >= 0) detail::fadeIn01(this, hover01_, style().hover);
    else detail::animate01(this, hover01_, false, style().hover);
    setCursor(index != -1 ? CursorShape::Hand : CursorShape::Arrow);
    update();
}

bool RibbonPage::mouseMoveEvent(MouseEvent& e) {
    ensureLayout();
    const Point p = e.pos();

    int btn = -1;
    int chip = -1;
    int idx = -1;
    int lg = -1;

    if (scrollLeftShown() && scrollBandContains(leftArrowRect_, dp(std::max(0, style().contentRadius)), false, p)) {
        idx = -3;
    } else if (scrollRightShown() &&
               scrollBandContains(rightArrowRect_, dp(std::max(0, style().contentRadius)), true, p)) {
        idx = -4;
    } else if (!overflowRect_.isEmpty() && overflowRect_.contains(p)) {
        idx = -2;
    } else {
        for (int g = 0; g < groupCount(); ++g) {
            const Rect cr = collapsedRects_[static_cast<size_t>(g)];
            if (!cr.isEmpty() && cr.contains(p)) {
                btn = g;
                break;
            }
        }
        if (btn < 0) {
            for (int g = 0; g < groupCount(); ++g) {
                const Rect lr = launchers_[static_cast<size_t>(g)];
                if (!lr.isEmpty() && lr.contains(p)) {
                    lg = g;
                    break;
                }
            }
        }
        if (btn < 0 && lg < 0) {
            const int hit = itemAt(p);
            if (hit >= 0 && items_[static_cast<size_t>(hit)].kind == Kind::Gallery) {
                idx = hit;
                const Rect er = galleryExpandRect(hit);
                const Rect ur = galleryUpRect(hit);
                const Rect dr = galleryDownRect(hit);
                if (!ur.isEmpty() && ur.contains(p)) {
                    chip = -3;   // 导轨上翻
                } else if (!dr.isEmpty() && dr.contains(p)) {
                    chip = -4;   // 导轨下翻
                } else if (er.contains(p)) {
                    chip = -2;   // 「展开」
                } else {
                    const int n = galleryVisibleCount(items_[static_cast<size_t>(hit)]);
                    for (int k = 0; k < n; ++k) {
                        const Rect cr = galleryChipRect(hit, k);
                        if (!cr.isEmpty() && cr.contains(p)) {
                            chip = k;
                            break;
                        }
                    }
                }
            } else if (hit >= 0 && interactive(hit)) {
                idx = hit;
            }
        }
    }

    // 箭头区悬停单独记一份：SplitButton 的主体与箭头各亮各的（见 paint 里 arrowHov）。
    // 只有 split 才分两块 —— 整颗都是下拉的按钮，hover 就该整颗亮。
    int menuHover = -1;
    if (idx >= 0 && idx < itemCount()) {
        const Item& hi = items_[static_cast<size_t>(idx)];
        if (hi.split && !hi.menu.empty()) {
            const Rect mr = itemMenuRectAt(idx);
            if (!mr.isEmpty() && mr.contains(p)) menuHover = idx;
        }
    }
    if (idx >= 0) lastHoveredMenu_ = menuHover;
    if (hoveredMenu_ != menuHover) {
        hoveredMenu_ = menuHover;
        update();
    }

    std::string tip;
    if (btn >= 0) {
        tip = groups_[static_cast<size_t>(btn)].title + nui::tr("ribbon.expand");
    } else if (idx >= 0 && idx < itemCount()) {
        tip = items_[static_cast<size_t>(idx)].tooltip;
        if (chip == -2) {
            tip = nui::tr("ribbon.expandAll");
        } else if (chip == -3) {
            tip = nui::tr("ribbon.previous");
        } else if (chip == -4) {
            tip = nui::tr("ribbon.next");
        } else if (chip >= 0) {
            const Item& git = items_[static_cast<size_t>(idx)];
            const int ei = git.baseFirst + chip;
            if (ei >= 0 && ei < static_cast<int>(git.entries.size()))
                tip = galleryEntryText(git.entries[static_cast<size_t>(ei)]);
        }
    }

    const bool changed = (btn != hoveredGroupBtn_) || (chip != hoveredChip_) || (idx != hovered_) ||
                         (lg != hoveredLauncher_);
    const auto motion = style().hover;
    groupFade_.move(this, btn >= 0 ? btn + 1 : lg >= 0 ? -lg - 1 : 0, motion);
    chipFade_.move(this, idx >= 0 && chip != -1 ? std::pair{idx + 1, chip} : std::pair{0, 0}, motion);
    pageFade_.move(this, idx == -1 ? 0 : idx < 0 ? idx : idx + 1, motion);
    const bool fromGroup = hoveredGroupBtn_ >= 0 || hoveredLauncher_ >= 0;
    hoveredGroupBtn_ = btn;
    hoveredChip_ = chip;
    hoveredLauncher_ = lg;
    if (changed) {
        setToolTip(tip);
        // 一页就是一个控件：窗口只在"命中控件变了"时排气泡，换项得自己叫一次
        requestToolTipRefresh.emit();
        update();
    }
    if (btn >= 0 || lg >= 0) {
        // 折叠组按钮 / 组启动器也走同一套 hover 渐入；hovered_ 保持 -1，目标由 focusGlow 单独取
        hovered_ = lastHovered_ = -1;
        if (!fromGroup) detail::animateTo01(this, hover01_, 1.f, style().hover);
        setCursor(CursorShape::Hand);
        update();
    } else {
        if (fromGroup && idx == -1) detail::animate01(this, hover01_, false, motion);
        updateHover(idx);
    }
    return false;   // 悬停不算吃掉事件：外层的分栏拖动仍要能感知
}

bool RibbonPage::mousePressEvent(MouseEvent& e) {
    ensureLayout();
    const Point p = e.pos();
    auto beginPress = [this](int target) {
        lastPressed_ = target;
        press01_ = 0.f;
        detail::animateTo01(this, press01_, 1.f,
                            Motion{std::max(50, style().hover.ms / 3), style().hover.ease});
        update();
    };
    // 自定义模式：点组就是"要改这一组"，吞掉其余点击，避免误触发命令
    if (customizeMode_) {
        const int g = customizeGroupAt(p);
        if (g >= 0) customizeGroupClicked.emit(g);
        e.accept();
        return true;
    }
    // 翻页箭头按下就翻（PipeUI 也是按下即滚，不等松手）：一按半屏，长按可连点
    if (scrollLeftShown() && scrollBandContains(leftArrowRect_, dp(std::max(0, style().contentRadius)), false, p)) {
        pressedArrow_ = -1;
        scrollBy(-scrollStep());
        update();
        e.accept();
        return true;
    }
    if (scrollRightShown() && scrollBandContains(rightArrowRect_, dp(std::max(0, style().contentRadius)), true, p)) {
        pressedArrow_ = 1;
        scrollBy(scrollStep());
        update();
        e.accept();
        return true;
    }
    if (!overflowRect_.isEmpty() && overflowRect_.contains(p)) {
        openGroupMenu();
        e.accept();
        return true;
    }
    for (int g = 0; g < groupCount(); ++g) {
        const Rect cr = collapsedRects_[static_cast<size_t>(g)];
        if (!cr.isEmpty() && cr.contains(p)) {
            pressedGroupBtn_ = g;
            update();
            e.accept();
            return true;
        }
    }
    for (int g = 0; g < groupCount(); ++g) {
        const Rect lr = launchers_[static_cast<size_t>(g)];
        if (!lr.isEmpty() && lr.contains(p)) {
            pressedLauncher_ = g;
            update();
            e.accept();
            return true;
        }
    }
    const int hit = itemAt(p);
    if (hit >= 0 && items_[static_cast<size_t>(hit)].kind == Kind::Gallery) {
        const Rect er = galleryExpandRect(hit);
        const Rect ur = galleryUpRect(hit);
        const Rect dr = galleryDownRect(hit);
        int tag = -1;
        if (!ur.isEmpty() && ur.contains(p)) tag = -3;         // 导轨上翻
        else if (!dr.isEmpty() && dr.contains(p)) tag = -4;    // 导轨下翻
        else if (er.contains(p)) tag = -2;                     // 展开
        if (tag != -1) {
            pressed_ = hit;
            pressedSplitArrow_ = false;
            pressedChip_ = tag;
            beginPress(hit);
            e.accept();
            return true;
        }
        const int n = galleryVisibleCount(items_[static_cast<size_t>(hit)]);
        for (int k = 0; k < n; ++k) {
            const Rect cr = galleryChipRect(hit, k);
            if (!cr.isEmpty() && cr.contains(p)) {
                pressed_ = hit;
                pressedSplitArrow_ = false;
                pressedChip_ = k;
                beginPress(hit);
                e.accept();
                return true;
            }
        }
        return false;
    }
    if (hit >= 0 && interactive(hit)) {
        const Item& it = items_[static_cast<size_t>(hit)];
        const Rect arrowRect = itemMenuRectAt(hit);
        // 分裂按钮（DropButton）：箭头区跟主体各管各的按下态，松手才弹菜单。
        // 以前箭头是"按下即弹"，手指一抖就弹出一堆菜单，和 Toolbar 的 DropDown 也不一致。
        if (!it.menu.empty() && it.split && !arrowRect.isEmpty()) {
            pressed_ = hit;
            pressedSplitArrow_ = arrowRect.contains(p);
            beginPress(hit);
            e.accept();
            return true;
        }
        // 整颗弹菜单的下拉按钮：保持原来的"按下即弹"
        if (!it.menu.empty()) {
            openItemMenu(hit);
            e.accept();
            return true;
        }
        pressed_ = hit;
        pressedSplitArrow_ = false;
        beginPress(hit);
        e.accept();
        return true;
    }
    return false;
}

bool RibbonPage::mouseReleaseEvent(MouseEvent& e) {
    ensureLayout();
    const Point p = e.pos();
    const int wasPressed = pressed_;
    const int wasChip = pressedChip_;
    const int wasLauncher = pressedLauncher_;
    const int wasBtn = pressedGroupBtn_;
    const int wasArrow = pressedArrow_;
    const bool wasSplitArrow = pressedSplitArrow_;
    pressed_ = -1;
    pressedChip_ = -1;
    pressedLauncher_ = -1;
    pressedGroupBtn_ = -1;
    pressedArrow_ = 0;
    pressedSplitArrow_ = false;
    detail::animate01(this, press01_, false, Motion{std::max(50, style().hover.ms / 3), style().hover.ease});
    update();

    if (wasArrow != 0) {
        const Rect& r = wasArrow < 0 ? leftArrowRect_ : rightArrowRect_;
        if (!r.isEmpty() &&
            scrollBandContains(r, dp(std::max(0, style().contentRadius)), wasArrow > 0, p)) {
            e.accept();   // 页面已经在按下时翻过去了，松手只清按下态
            return true;
        }
        return false;
    }
    if (wasBtn >= 0) {
        const Rect cr = collapsedRects_[static_cast<size_t>(wasBtn)];
        if (!cr.isEmpty() && cr.contains(p)) openGroupPanel(wasBtn);
        e.accept();
        return true;
    }
    if (wasLauncher >= 0) {
        const Rect lr = launchers_[static_cast<size_t>(wasLauncher)];
        if (!lr.isEmpty() && lr.contains(p)) {
            dialogLauncherClicked.emit(wasLauncher);
            e.accept();
            return true;
        }
        return false;
    }
    if (wasPressed >= 0) {
        // SplitButton 的箭头：只有松手还在箭头里才弹菜单（按下阶段只点灯）
        if (wasSplitArrow) {
            const Rect ar = itemMenuRectAt(wasPressed);
            if (!ar.isEmpty() && ar.contains(p)) openItemMenu(wasPressed);
            e.accept();
            return true;
        }
        if (itemAt(p) == wasPressed) {
            if (items_[static_cast<size_t>(wasPressed)].kind == Kind::Gallery) {
                if (wasChip == -2) {
                    openGallery(wasPressed);
                } else if (wasChip == -3) {
                    galleryPage(wasPressed, -1);
                } else if (wasChip == -4) {
                    galleryPage(wasPressed, +1);
                } else if (wasChip >= 0) {
                    const int n = galleryVisibleCount(items_[static_cast<size_t>(wasPressed)]);
                    for (int k = 0; k < n; ++k) {
                        const Rect cr = galleryChipRect(wasPressed, k);
                        if (!cr.isEmpty() && cr.contains(p) && k == wasChip) {
                            const Item& git = items_[static_cast<size_t>(wasPressed)];
                            const int ei = git.baseFirst + k;
                            if (ei >= 0 && ei < static_cast<int>(git.entries.size()))
                                activateEntry(wasPressed, git.entries[static_cast<size_t>(ei)].id);
                            break;
                        }
                    }
                }
            } else {
                activate(wasPressed);
            }
        }
        e.accept();
        return true;
    }
    return false;
}

bool RibbonPage::mouseDoubleClickEvent(MouseEvent& e) {
    ensureLayout();
    const Point p = e.pos();
    // 折叠组的组名按钮：**双击 = 把这个组展开回三行**（PipeUI 的语义）。
    // 单击是"开/关那个面板"，双击不该再叠一次面板动作 —— Windows 会把双击的第二下单独发成
    // DBLCLK（不伴随 DOWN），所以这里除了展开，还要把可能已经开着的面板收掉，别让它挂在那儿。
    for (int g = 0; g < groupCount(); ++g) {
        const Rect cr = collapsedRects_[static_cast<size_t>(g)];
        if (!cr.isEmpty() && cr.contains(p)) {
            if (Window* w = window()) w->dismissAllOverlays();
            setGroupCollapsed(g, false);
            update();
            e.accept();
            return true;
        }
    }
    // 组标题条：双击折叠成组名按钮
    // 但右下角那枚 ↘（dialog launcher）不参与折叠：它跟标题条同处底部一条，
    // 双击它也会命中标题矩形 —— 用户连点两下想开对话框，结果整组被折起来。
    for (int g = 0; g < groupCount(); ++g) {
        if (g >= static_cast<int>(launchers_.size())) break;
        const Rect lr = launchers_[static_cast<size_t>(g)];
        if (!lr.isEmpty() && lr.contains(p)) return false;
    }
    const int g = groupTitleAt(p);
    if (g >= 0) {
        setGroupCollapsed(g, !groups_[static_cast<size_t>(g)].userCollapsed);
        e.accept();
        return true;
    }
    return false;
}

bool RibbonPage::wheelEvent(MouseEvent& e) {
    if (!canScroll()) return false;
    const int notches = e.wheelDelta() / 120;
    if (notches == 0) return false;
    scrollBy(-notches * std::max(dp(48), width() / 4));
    e.accept();
    return true;
}

void RibbonPage::leaveEvent() {
    if (hovered_ == -1 && hoveredLauncher_ == -1 && hoveredGroupBtn_ == -1 && hoveredChip_ == -1 &&
        hoveredMenu_ == -1 && pressed_ == -1)
        return;
    groupFade_.move(this, 0, style().hover);
    chipFade_.move(this, {}, style().hover);
    pageFade_.move(this, 0, style().hover);
    hovered_ = -1;
    detail::animate01(this, hover01_, false, style().hover);
    hoveredMenu_ = -1;
    hoveredLauncher_ = -1;
    hoveredGroupBtn_ = -1;
    hoveredChip_ = -1;
    pressed_ = -1;
    pressedLauncher_ = -1;
    pressedGroupBtn_ = -1;
    pressedArrow_ = 0;
    pressedChip_ = -1;
    detail::animate01(this, press01_, false, Motion{std::max(50, style().hover.ms / 3), style().hover.ease});
    setToolTip(std::string());
    requestToolTipRefresh.emit();
    update();
}

void RibbonPage::activate(int index) {
    if (!interactive(index)) return;
    Item& it = items_[static_cast<size_t>(index)];
    // 下拉按钮：整颗按钮弹菜单（SplitButton 的主体仍然发 clicked，箭头区另算）
    if (!it.menu.empty() && !it.split) {
        openItemMenu(index);
        return;
    }
    if (it.commandBound && registry_) {
        const auto life = guard();
        const auto regLife = registry_->guard();
        const int id = it.id;
        const bool toggle = it.checkBox || isToggle(it.kind);
        const bool partial = it.partial;
        it.partial = false;
        const auto* command = registry_->find(id);
        if (!command || !registry_->canTrigger(id)) return;
        const bool handled = toggle ? registry_->triggerChecked(id, partial || !command->checked) : registry_->trigger(id);
        if (!handled || regLife.expired() || life.expired()) return;
        if (toggle) toggled.emit(id, isItemChecked(id));
        else clicked.emit(id);
        return;
    }
    if (it.checkBox) {
        // C10：三态。半选只由业务层 setItemCheckState(Partially) 设定；
        // 用户点击只在 未选 ↔ 选中 之间走（PipeUI RibbonCheckBox 口径）：
        // 半选时点一下 = 变全选（不是"取消"），点完全选再点才是取消。
        const bool nowChecked = it.checked && !it.partial;
        it.partial = false;
        it.checked = !nowChecked;
        update();
        toggled.emit(it.id, it.checked);
        return;
    }
    if (isToggle(it.kind)) {
        it.checked = !it.checked;
        update();
        toggled.emit(it.id, it.checked);
        return;
    }
    clicked.emit(it.id);
}

// 下拉按钮：在箭头那一小块旁边弹 Menu（PipeUI RibbonDropDownButton 的位置口径：
// 菜单贴着按钮右下角展开，箭头区宽度不足时向左翻）
void RibbonPage::openItemMenu(int index) {
    if (index < 0 || index >= itemCount()) return;
    const Item& it = items_[static_cast<size_t>(index)];
    if (it.menu.empty() || !window()) return;
    const Rect lr = itemMenuRectAt(index);
    const Rect base = lr.isEmpty() ? itemRect(index) : lr;
    if (base.isEmpty()) return;
    const Rect wr = windowRect();
    const int id = it.id;
    // C9：弹出前回调（PipeUI 用 QMenu::aboutToShow 的等价物）。这里给的是**可变副本**，
    // 业务层可以往里加/删/改条目（例如把当前值前的勾打上），页面里的 it.menu 不被改动。
    std::vector<MenuItem> items = it.menu;
    if (it.menuHook) it.menuHook(items);
    if (items.empty()) return;
    Menu* m = Menu::popupAt(this, Rect(wr.x + base.x, wr.y + base.y, base.w, base.h), items,
                            Placement::Below);
    if (!m) return;
    m->triggered.connect([this, id](int chosen) { itemMenuTriggered.emit(id, chosen); });
    update();
}

void RibbonPage::activateEntry(int index, int entryId) {
    if (index < 0 || index >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(index)];
    if (it.kind != Kind::Gallery) return;
    for (RibbonGalleryEntry& e : it.entries) {
        if (e.id != entryId) continue;
        if (!galleryEntryIsEnabled(e)) return;   // 禁用的格子在弹层里点不响
        if (const RibbonCommand* c = galleryCommand(e)) {
            const auto life = guard();
            const auto regLife = registry_->guard();
            const int id = e.commandId;
            if (!registry_->triggerChecked(id, !c->checked) || life.expired() || regLife.expired()) return;
            update();
            clicked.emit(entryId);
            return;
        } else {
            e.checked = !e.checked;
        }
    }
    update();
    clicked.emit(entryId);
}

void RibbonPage::showGalleryPopup(int itemIndex) { openGallery(itemIndex); }

void RibbonPage::setGalleryEntryEnabled(int itemIndex, int entryId, bool on) {
    if (itemIndex < 0 || itemIndex >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery) return;
    for (RibbonGalleryEntry& e : it.entries) {
        if (e.id != entryId || e.enabled == on) continue;
        e.enabled = on;
        // 绑了注册表的条目：表里也得跟着启停，否则表一刷新又把本地的值盖回去
        if (e.commandId != 0 && registry_ != nullptr) registry_->setEnabled(e.commandId, on);
        update();
    }
}

bool RibbonPage::galleryEntryEnabled(int itemIndex, int entryId) const {
    if (itemIndex < 0 || itemIndex >= itemCount()) return false;
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    for (const RibbonGalleryEntry& e : it.entries) {
        if (e.id == entryId) return galleryEntryIsEnabled(e);
    }
    return false;
}

void RibbonPage::setGalleryEntryBitmapIcon(int itemIndex, int entryId, const ImageRef& bitmap) {
    if (itemIndex < 0 || itemIndex >= itemCount()) return;
    Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.kind != Kind::Gallery) return;
    for (RibbonGalleryEntry& e : it.entries) {
        if (e.id != entryId) continue;
        e.bitmapIcon = bitmap;
        update();
    }
}

bool RibbonPage::galleryEntryChecked(int itemIndex, int entryId) const {
    if (itemIndex < 0 || itemIndex >= itemCount()) return false;
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    for (const RibbonGalleryEntry& e : it.entries) {
        if (e.id == entryId) return galleryEntryIsChecked(e);
    }
    return false;
}

void RibbonPage::openGroupMenu() {
    // 收进「」的是整组：菜单里按组分段（组名做前缀，分隔线隔开），顺序与原样一致
    std::vector<MenuItem> entries;
    bool first = true;
    for (int g = 0; g < groupCount(); ++g) {
        const size_t gi = static_cast<size_t>(g);
        if (gi >= hiddenGroup_.size() || !hiddenGroup_[gi]) continue;
        if (!first) {
            MenuItem sep;
            sep.separator = true;
            entries.push_back(sep);
        }
        first = false;
        const Group& grp = groups_[gi];
        for (int i = grp.first; i < grp.first + grp.count && i < itemCount(); ++i) {
            const Item& it = items_[static_cast<size_t>(i)];
            if (it.hiddenNow()) continue;
            if (it.kind == Kind::Gallery) {
                for (const RibbonGalleryEntry& e : it.entries) {
                    MenuItem mi;
                    const std::string label = galleryEntryText(e);
                    mi.label = (grp.title.empty() ? std::string() : grp.title + " · ") +
                               (label.empty() ? nui::tr("ribbon.item") : label);
                    mi.id = e.id;
                    mi.enabled = galleryEntryIsEnabled(e);
                    mi.checked = galleryEntryIsChecked(e);
                    entries.push_back(std::move(mi));
                }
                continue;
            }
            if (!isButtonLike(it.kind)) continue;
            MenuItem mi;
            const std::string name =
                !it.text.empty() ? it.text : (!it.tooltip.empty() ? it.tooltip : nui::tr("ribbon.item"));
            mi.label = grp.title.empty() ? name : grp.title + " · " + name;
            mi.id = it.id;
            mi.enabled = it.enabled;
            mi.checked = it.checked;
            entries.push_back(std::move(mi));
        }
    }
    if (entries.empty()) return;

    // 锚点用「」那一格（不是整页），否则宽功能区会把菜单弹到最左边
    const Rect local = overflowRect_;
    const Rect wr = windowRect();
    const Rect anchor(wr.x + local.x, wr.y + local.y, std::max(1, local.w), std::max(1, local.h));
    Menu* menu = Menu::popupAt(this, anchor, std::move(entries), Placement::Below);
    if (!menu) return;
    menu->triggered.connect([this](int chosen) {
        const int idx = indexOfId(chosen);
        if (idx >= 0) {
            activate(idx);
            return;
        }
        clicked.emit(chosen);
    });
}

void RibbonPage::openGroupPanel(int group) {
    if (group < 0 || group >= groupCount()) return;
    const Rect cr = collapsedRects_[static_cast<size_t>(group)];
    if (cr.isEmpty()) return;

    // PipeUI：折叠组点开是"真组 + flow 排版"，不是一行一个的 chip 列表。
    // 这里把组里的按钮连同原档位一起带过去（大项图标上、小项图标左），面板自己换行。
    std::vector<RibbonGroupPanel::Entry> entries;
    const Group& grp = groups_[static_cast<size_t>(group)];
    for (int i = grp.first; i < grp.first + grp.count && i < itemCount(); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        if (it.hiddenNow()) continue;
        RibbonGroupPanel::Entry ge;
        if (it.kind == Kind::Widget) {
            // 真控件（输入框之类）也要有一条替身，否则"只有一个输入框的组"
            // 折叠之后面板是空的，点了箭头什么都不弹。
            if (!it.widget) continue;
            ge.field = true;
            ge.widget = it.widget;
            ge.enabled = it.widget->isEnabled();
            if (auto* le = dynamic_cast<LineEdit*>(it.widget)) {
                ge.hint = le->text().empty() ? le->placeholder() : le->text();
            } else if (!it.tooltip.empty()) {
                ge.hint = it.tooltip;
            }
            entries.push_back(std::move(ge));
            continue;
        }
        if (!isButtonLike(it.kind)) continue;
        ge.index = i;
        ge.id = it.id;
        ge.text = !it.text.empty() ? it.text : it.tooltip;
        ge.icon = it.icon;
        ge.bitmapIcon = it.bitmapIcon;
        ge.kind = isLarge(fitKind(it)) && !forceSmall() ? 1 : (isMedium(fitKind(it)) && !forceSmall() ? 2 : 3);
        ge.checked = it.checked;
        ge.enabled = it.enabled;
        ge.checkBox = it.checkBox;
        entries.push_back(std::move(ge));
    }
    if (entries.empty()) return;

    const Rect wr = windowRect();
    const Rect anchor(wr.x + cr.x, wr.y + cr.y, std::max(1, cr.w), std::max(1, cr.h));
    // 期望宽 = 这个组在主条里的自然宽（PipeUI：clamp(contentWidth, 240, 屏宽-80)）
    RibbonGroupPanel* popup =
        RibbonGroupPanel::popupAt(this, anchor, grp.title, std::move(entries), groupWidthPx(group));
    groupButtonClicked.emit(group);
    if (!popup) return;
    popup->chosen.connect([this](int idx) {
        if (idx >= 0) activate(idx);
    });
    // 面板里点了输入框的替身：把这一组展开回来，焦点交给控件本体（能直接打字）
    popup->fieldActivated.connect([this, group](Widget* w) {
        setGroupCollapsed(group, false);
        if (w) {
            w->setFocus();
            w->update();
        }
    });
}

void RibbonPage::openGallery(int index) {
    if (index < 0 || index >= itemCount()) return;
    const Item& it = items_[static_cast<size_t>(index)];
    if (it.kind != Kind::Gallery || it.entries.empty()) return;
    const Rect er = galleryExpandRect(index);
    if (er.isEmpty()) return;

    std::vector<RibbonChipPopup::Entry> entries;
    entries.reserve(it.entries.size());
    for (const RibbonGalleryEntry& e : it.entries) {
        RibbonChipPopup::Entry ce;
        ce.id = e.id;
        ce.text = galleryEntryText(e);
        ce.icon = galleryEntryIcon(e);
        ce.bitmapIcon = e.bitmapIcon;
        if (const RibbonCommand* gc = galleryCommand(e)) {
            if (gc->bitmapIcon) ce.bitmapIcon = gc->bitmapIcon;
        }
        ce.checked = galleryEntryIsChecked(e);
        ce.enabled = galleryEntryIsEnabled(e);
        ce.section = e.section;
        entries.push_back(std::move(ce));
    }
    const Rect wr = windowRect();
    const Rect anchor(wr.x + er.x, wr.y + er.y, std::max(1, er.w), std::max(1, er.h));
    RibbonChipPopup* popup =
        RibbonChipPopup::popupAt(this, anchor, std::string(), std::move(entries),
                                 it.columns > 0 ? it.columns : 4);
    if (!popup) return;
    popup->chosen.connect([this, index](int id) { activateEntry(index, id); });
}

// ======================================================================
// RibbonBar：页签条 + Quick Access + 当前页
// ======================================================================

// 折叠态页签浮层：把当前页（真正的 RibbonPage）临时借到窗口最上层做一个普通子控件，
// 不占 RibbonBar 的布局高度，也不会像 DismissOnOutsideClick 浮层那样吞掉页签条的点击。
// 位置紧贴页签条下方、宽度与页卡片一致；四周留出阴影 padding，开合时高度做展开/收拢动画。
class RibbonCollapsedPreview : public Widget {
public:
    RibbonCollapsedPreview(int anchorX, int anchorY, int pageX, int pageW, int cardX, int cardW,
                           int fullH, int padX, int padBottom, int radius, int durationMs,
                           std::function<void()> onDetach, std::function<void()> onDismiss)
        : anchorX_(anchorX),
          anchorY_(anchorY),
          pageX_(pageX),
          pageW_(pageW),
          cardX_(cardX),
          cardW_(cardW),
          fullH_(fullH),
          padX_(padX),
          padBottom_(padBottom),
          radius_(radius),
          durationMs_(std::max(1, durationMs)),
          onDetach_(std::move(onDetach)),
          onDismiss_(std::move(onDismiss)) {
        setClipRadius(0);
        applyProgress(0.f);
    }

    ~RibbonCollapsedPreview() override { detach(); }

    void open() {
        closing_ = false;
        from_ = 0.f;
        to_ = 1.f;
        progress_ = 0.f;
        elapsedMs_ = 0.f;
        animating_ = true;
        applyProgress(0.f);
        setAnimated(true);
    }

    void requestClose() {
        if (closing_) return;
        closing_ = true;
        from_ = progress_;
        to_ = 0.f;
        elapsedMs_ = 0.f;
        animating_ = true;
        setAnimated(true);
    }

    bool isClosing() const { return closing_; }
    int cardX() const { return cardX_; }
    int cardY() const { return anchorY_; }
    int cardW() const { return cardW_; }
    int cardH() const { return fullH_; }
    // 子页坐标：页面卡片的左边落在 cardX_，所以页原点 = cardX_ - 页内左边距。
    void placePage(Widget* page) const {
        if (page) page->setGeometry(Rect(cardX_ - pageX_, 0, pageW_, fullH_));
    }

    void detach() {
        if (detached_) return;
        detached_ = true;
        animating_ = false;
        setAnimated(false);
        if (onDetach_) {
            auto cb = std::move(onDetach_);
            onDetach_ = nullptr;
            cb();
        }
    }

    bool acceptsFocus() const override { return false; }

    bool animate(double dtMs) override {
        if (!animating_) return false;
        elapsedMs_ += static_cast<float>(dtMs);
        float u = elapsedMs_ / static_cast<float>(durationMs_);
        if (u < 0.f) u = 0.f;
        if (u > 1.f) u = 1.f;
        const float inv = 1.f - u;
        const float eased = 1.f - inv * inv * inv;   // outCubic
        progress_ = from_ + (to_ - from_) * eased;
        applyProgress(progress_);
        if (u >= 1.f) {
            progress_ = to_;
            animating_ = false;
            setAnimated(false);
            applyProgress(progress_);
            if (to_ <= 0.001f) {
                setVisible(false);
                const Guard life = guard();
                auto cb = onDismiss_;
                nui::post([life, cb]() {
                    if (life.alive() && cb) cb();
                });
            }
        }
        return animating_;
    }

    void paint(Canvas& c) override {
        if (c.caps().shadow && radius_ > 0) {
            const Rect card(cardX_, 0, cardW_, std::max(1, curH_));
            Canvas::ShadowSpec ambient;
            ambient.dx = 0.f;
            ambient.dy = static_cast<float>(dp(8));
            ambient.blur = static_cast<float>(dp(24));
            ambient.spread = 0.f;
            ambient.color = Color(0, 0, 0, 34);
            c.drawShadow(card, radius_, ambient);
            Canvas::ShadowSpec key;
            key.dx = 0.f;
            key.dy = static_cast<float>(dp(2));
            key.blur = static_cast<float>(dp(6));
            key.spread = 0.f;
            key.color = Color(0, 0, 0, 40);
            c.drawShadow(card, radius_, key);
        }
    }

private:
    void applyProgress(float t) {
        curH_ = std::max(1, static_cast<int>(std::lround(static_cast<float>(fullH_) * std::max(0.f, std::min(1.f, t)))));
        const int ow = cardW_ + 2 * padX_;
        setGeometry(Rect(anchorX_ - padX_, anchorY_, ow, curH_ + padBottom_));
        // 露出部分只到 curH_：余下的 padBottom_ 留给底部投影。
        setChildrenClip(Rect(0, 0, ow, curH_));
        // 子页坐标保持固定；父级 childrenClip 只露出当前高度那一段。
        for (Widget* ch : children_) placePage(ch);
        update();
    }

    int anchorX_ = 0;
    int anchorY_ = 0;
    int pageX_ = 0;
    int pageW_ = 0;
    int cardX_ = 0;
    int cardW_ = 0;
    int fullH_ = 0;
    int padX_ = 0;
    int padBottom_ = 0;
    int radius_ = 0;
    int durationMs_ = 160;
    int curH_ = 1;
    float progress_ = 0.f;
    float from_ = 0.f;
    float to_ = 0.f;
    float elapsedMs_ = 0.f;
    bool animating_ = false;
    bool closing_ = false;
    bool detached_ = false;
    std::function<void()> onDetach_;
    std::function<void()> onDismiss_;
};

RibbonBar::RibbonBar(Widget* parent) : Widget(parent), pageSlide_(new detail::PageSlide) {
    setClipRadius(0);
    // 放大镜自己就能干活：库内部挂上命令面板，宿主不用接线也能用
    commandSearchRequested.connect([this] { openCommandPalette(); });
    // 「▾」= 自定义快速访问栏（PipeUI RibbonQuickAccessBar::_customize）
    quickAccessDropClicked.connect([this] { openQuickCustomize(); });
    // QAT 数据改了（自己加、宿主换模型、注册表同步）就重排页签行：左端预留宽跟着变
    quickConn_ = quick_->changed.connect(guard(), [this] {
        refreshTabRowLayout();
        update();
    });
    // 命令注册表是"唯一真相"：任何一条命令改了（含画廊条目的 C11 绑定），整条跟着刷
    registry_.changed.connect([this] { refreshCommands(); });
    shortcutBinding_ = Application::instance().shortcuts().bind(registry_, ShortcutScope::Window, this);
    bindLanguage(*this, [this] {
        if (!customGroupTitle_) newGroupTitle_ = nui::tr("ribbon.newCommands");
        update();
    });
    // 构造时父链已经通了：顺手把 Alt 的前置监听挂上（不在 paint 里等第一次绘制）
    ensureKeyListener();
}

RibbonBar::~RibbonBar() {
    Application::instance().shortcuts().unbind(shortcutBinding_);
    closeCollapsePreviewNow();
    cancelKeyTipTimer();
    if (renamePressToken_ != 0) {
        if (Window* w = window()) w->removePressListener(renamePressToken_);
        renamePressToken_ = 0;
    }
    // 带着徽标销毁时把监听摘掉，否则窗口里留着指向已死对象的回调
    if (pressListener_ != 0) {
        if (Window* w = window()) w->removePressListener(pressListener_);
        pressListener_ = 0;
    }
    if (keyListener_ != 0) {
        if (Window* w = window()) w->removeKeyListener(keyListener_);
        keyListener_ = 0;
    }
}

// Alt 是窗口级快捷键：不能要求"先点一下功能区、让它拿到焦点"才生效。
// 窗口已经在 press 监听上用过同一套懒挂载，这里照抄：第一次绘制时（此时必定已在窗口里）
// 挂一枚前置按键监听，只消费 Alt。
void RibbonBar::ensureKeyListener() {
    if (keyListener_ != 0) return;
    Window* w = window();
    if (!w) return;
    keyListener_ = w->addKeyListener([this](int key, int) {
        if (key == 0x12 /* VK_MENU */) {
            if (!keyTipsEnabled_) return false;   // 宿主关掉了 KeyTip：Alt 原样往下发
            if (!isVisible()) return true;
            if (keyTips_) {                       // 已经开着：立刻收，不等定时器
                setKeyTipsVisible(false);
                return true;
            }
            armKeyTips();
            return true;   // Alt 不往下发，免得被别的控件当成普通按键
        }
        // 其它任何键：先撤掉还没到点的 Alt 定时器（Alt+X 的 X 到了，说明是组合键）
        cancelKeyTipTimer();
        // 徽标开着时，字母/数字直接当 KeyTip 序列吃进来：焦点可能已经交回窗口
        // （点过空白），那时 frameCharInput 只发焦点控件，字符永远到不了功能区。
        if (keyTips_ && !collapsed_) {
            if (key >= 0x41 && key <= 0x5A) return feedKeyTipChar(std::string(1, static_cast<char>(key)));
            if (key >= 0x30 && key <= 0x39) return feedKeyTipChar(std::string(1, static_cast<char>(key)));
        }
        return false;
    });
}

// 页签行整条的高度：PipeUI 的 tabBarHeight = tabHeight + spacing（页签在带内垂直居中）
const RibbonMetrics& RibbonBar::metrics() const {
    if (metricsDirty_) {
        metricsDirty_ = false;
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = style().fontPt;
        const int fh = measureTextStandalone("国Ag", f, scaleFactor()).h;
        const int ls = std::max(fh + dp(2), static_cast<int>(std::lround(fh * 1.22)));
        // 页签字号比正文大 2 号（字号派生，不是写死的像素），页签高按它的字高算
        FontSpec tf;
        tf.family = theme().fontFamily;
        tf.pointSize = tabPointSize();
        tf.bold = true;
        const int tfh = measureTextStandalone("国Ag", tf, scaleFactor()).h;
        metrics_ = resolveRibbonMetrics(theme(), style(), density_, showTitles_, fh, ls, scaleFactor(), tfh);
        // R3：宿主显式给了页签行高 / 右端控件尺寸就覆盖（0 = 自动）
        if (tabRowHeight_ > 0) metrics_.tabBarHeight = dp(tabRowHeight_);
        if (tabRowControlSize_ > 0) metrics_.controlSide = dp(tabRowControlSize_);
    }
    return metrics_;
}

int RibbonBar::tabHeight() const { return metrics().tabBarHeight; }

// 页签字号：显式给了 tabPt 就用它，否则按正文字号派生 +2 号
int RibbonBar::tabPointSize() const {
    const RibbonStyle& s = style();
    return s.tabPt > 0 ? s.tabPt : s.fontPt + 2;
}

RibbonPage* RibbonBar::addPage(const std::string& title, IconId icon) {
    return insertPage(pageCount(), title, icon);
}

RibbonPage* RibbonBar::insertPage(int index, const std::string& title, IconId icon) {
    return insertPageWithId(index, std::string(), title, icon);
}

// 自动 id：`page1`、`page2`…；与现有页 / 隐藏页撞车就顺延（不回收序号，
// 免得"删了再加"把旧布局文件里的 id 指向新页）。
std::string RibbonBar::makePageId() {
    for (;;) {
        const std::string id = "page" + std::to_string(nextPageSerial_++);
        if (pageIndexById(id) < 0 && hiddenIndexById(id) < 0) return id;
    }
}

RibbonPage* RibbonBar::addPageWithId(const std::string& id, const std::string& title, IconId icon) {
    return insertPageWithId(pageCount(), id, title, icon);
}

RibbonPage* RibbonBar::insertPageWithId(int index, const std::string& id, const std::string& title,
                                        IconId icon) {
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    index = std::max(0, std::min(index, pageCount()));
    // 显式 id 撞车时退回自动 id：宁可 id 不按调用方的来，也不能出现两个同 id 的页
    std::string pid = id;
    if (pid.empty() || pageIndexById(pid) >= 0 || hiddenIndexById(pid) >= 0) pid = makePageId();
    auto* p = new RibbonPage(this);
    p->setCommandRegistry(&registry_);
    p->setDensity(density_);
    p->setOverflowMode(overflow_);
    p->setGroupTitlesVisible(showTitles_);
    Tab t;
    t.id = pid;
    t.title = title;
    t.icon = icon;
    t.page = p;
    p->setVisible(false);
    // B18：自定义模式里点组，功能区把"页 id + 组 id"往上抛
    p->customizeGroupClicked.connect([this, p](int group) {
        for (size_t i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i].page != p) continue;
            groupCustomizeRequested.emit(tabs_[i].id, p->groupId(group));
            return;
        }
    });
    p->setCustomizeMode(customizeMode_);
    // 换项时让宿主重排气泡：一页是一个控件，页面内部换项窗口是感知不到的
    p->requestToolTipRefresh.connect([this]() {
        if (Window* w = window()) w->refreshToolTip();
    });
    // C12：组启动器带稳定 key（页 id + 组 id），旧的下标信号保留
    p->dialogLauncherClicked.connect([this, p](int group) {
        for (size_t i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i].page != p) continue;
            groupLauncherKey.emit(tabs_[i].id, p->groupId(group));
            return;
        }
        for (const HiddenTab& h : hidden_) {
            if (h.page != p) continue;
            groupLauncherKey.emit(h.id, p->groupId(group));
            return;
        }
    });
    tabs_.insert(tabs_.begin() + index, t);
    if (current_ >= index) ++current_;
    if (current_ < 0) current_ = index;
    snapTabAnim();
    layoutPages();
    updateGeometry();
    update();
    return p;
}

std::string RibbonBar::pageId(int index) const {
    if (index < 0 || index >= pageCount()) return std::string();
    return tabs_[static_cast<size_t>(index)].id;
}

int RibbonBar::pageIndexById(const std::string& id) const {
    if (id.empty()) return -1;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        if (tabs_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

int RibbonBar::hiddenIndexById(const std::string& id) const {
    if (id.empty()) return -1;
    for (size_t i = 0; i < hidden_.size(); ++i) {
        if (hidden_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

bool RibbonBar::setPageId(int index, const std::string& id) {
    if (index < 0 || index >= pageCount() || id.empty()) return false;
    if (tabs_[static_cast<size_t>(index)].id == id) return true;
    if (pageIndexById(id) >= 0 || hiddenIndexById(id) >= 0) return false;
    tabs_[static_cast<size_t>(index)].id = id;
    return true;
}

bool RibbonBar::movePage(int from, int to) {
    if (from < 0 || from >= pageCount() || to < 0 || to >= pageCount() || from == to) return false;
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    const Tab t = tabs_[static_cast<size_t>(from)];
    const bool movedCurrent = (current_ == from);
    int cur = current_;
    tabs_.erase(tabs_.begin() + from);
    if (from < cur) --cur;
    if (cur == from) cur = to;
    tabs_.insert(tabs_.begin() + to, t);
    if (!movedCurrent && cur >= to) ++cur;
    current_ = cur;
    snapTabAnim();
    layoutPages();
    update();
    pageOrderChanged.emit(from, to);
    return true;
}

bool RibbonBar::renamePage(int index, const std::string& title) {
    if (index < 0 || index >= pageCount()) return false;
    Tab& t = tabs_[static_cast<size_t>(index)];
    if (t.title == title) return true;
    t.title = title;
    updateGeometry();
    update();
    pageRenamed.emit(index, title);
    return true;
}

// 页签就地改名：LineEdit 没有"编辑完成"信号，焦点一走就当作提交。
// 这里只回调、不 delete 自己 —— 对象复用，真正销毁在 RibbonBar 析构。
namespace {
class TabRenameEdit : public LineEdit {
public:
    using LineEdit::LineEdit;
    std::function<void(bool commit)> finished;
    void focusOutEvent() override {
        LineEdit::focusOutEvent();
        if (done_) return;
        done_ = true;
        if (finished) finished(true);
    }
    void resetDone() { done_ = false; }

private:
    bool done_ = false;
};
} // namespace

void RibbonBar::beginPageRename(int index) {
    if (index < 0 || index >= pageCount()) return;
    if (!renameEdit_) {
        auto* ed = new TabRenameEdit(this);
        renameEdit_ = ed;
        ed->returnPressed.connect([this] { commitPageRename(); });
        ed->finished = [this](bool commit) {
            if (commit) commitPageRename();
            else cancelPageRename();
        };
    }
    cancelPageRename();   // 上一轮如果还挂着，先收掉（不动文字）
    renameIndex_ = index;
    auto* ed = static_cast<TabRenameEdit*>(renameEdit_);
    ed->resetDone();
    ed->setText(pageTitle(index));
    const Rect tr = tabRect(index);
    ed->setGeometry(Rect(tr.x + 8, tr.y + 3, std::max(48, tr.w - 16), std::max(20, tr.h - 6)));
    ed->setVisible(true);
    ed->setFocus();
    ed->selectAll();
    // 点到别处就提交：页签上的按下事件到不了这里，只能挂窗口级监听
    if (Window* w = window()) {
        renamePressToken_ = w->addPressListener([this](const Point& p) {
            if (renameIndex_ < 0 || !renameEdit_ || !renameEdit_->isVisible()) return;
            if (renameEdit_->windowRect().contains(p)) return;
            commitPageRename();
        });
    }
    update();
}

void RibbonBar::commitPageRename() {
    if (!renameEdit_ || renameIndex_ < 0) return;
    const std::string text = renameEdit_->text();
    const int index = renameIndex_;
    if (renamePressToken_ != 0) {
        if (Window* w = window()) w->removePressListener(renamePressToken_);
        renamePressToken_ = 0;
    }
    renameIndex_ = -1;
    // 先把焦点还给功能区再藏控件：焦点留在隐藏控件上，后面的按键会全丢
    if (Window* w = window(); w && w->focusWidget() == renameEdit_) setFocus();
    renameEdit_->setVisible(false);
    update();
    if (!text.empty() && text != pageTitle(index)) renamePage(index, text);
}

void RibbonBar::cancelPageRename() {
    if (!renameEdit_ || renameIndex_ < 0) return;
    if (renamePressToken_ != 0) {
        if (Window* w = window()) w->removePressListener(renamePressToken_);
        renamePressToken_ = 0;
    }
    renameIndex_ = -1;
    if (Window* w = window(); w && w->focusWidget() == renameEdit_) setFocus();
    renameEdit_->setVisible(false);
    update();
}

void RibbonBar::showPageContextMenu(int index, const Point& windowPos) {
    if (index < 0 || index >= pageCount()) return;
    std::vector<MenuItem> items;
    {
        MenuItem mi;
        mi.labelKey = "ribbon.rename";
        mi.label = nui::tr(mi.labelKey);
        mi.id = 1;
        mi.showCheck = false;
        items.push_back(mi);
    }
    {
        MenuItem mi;
        mi.labelKey = "ribbon.hide";
        mi.label = nui::tr(mi.labelKey);
        mi.id = 2;
        mi.showCheck = false;
        mi.enabled = pageClosable(index) && pageCount() > 1;
        items.push_back(mi);
    }
    if (hiddenPageCount() > 0) {
        MenuItem root;
        root.labelKey = "ribbon.restore";
        root.label = nui::tr(root.labelKey);
        root.showCheck = false;
        root.id = 0;
        const std::vector<std::string> ids = hiddenPageIds();
        for (size_t i = 0; i < ids.size(); ++i) {
            MenuItem sub;
            sub.label = hiddenPageTitle(ids[i]);
            sub.id = 100 + static_cast<int>(i);
            sub.showCheck = false;
            root.submenu.push_back(sub);
        }
        items.push_back(root);
    }
    {
        MenuItem sep;
        sep.separator = true;
        items.push_back(sep);
    }
    {
        MenuItem mi;
        mi.labelKey = "ribbon.customizeTab";
        mi.label = nui::tr(mi.labelKey);
        mi.id = 3;
        mi.showCheck = false;
        items.push_back(mi);
    }
    Menu* menu = Menu::popupAt(this, Rect(windowPos.x, windowPos.y, 1, 1), std::move(items),
                               Placement::Below);
    menu->triggered.connect([this, index](int id) {
        if (id == 1) {
            beginPageRename(index);
        } else if (id == 2) {
            closePage(index);
        } else if (id == 3) {
            pageCustomizeRequested.emit(index);
        } else if (id >= 100) {
            const std::vector<std::string> ids = hiddenPageIds();
            const size_t k = static_cast<size_t>(id - 100);
            if (k < ids.size()) restorePage(ids[k]);
        }
    });
}

bool RibbonBar::closePage(int index) {
    if (index < 0 || index >= pageCount()) return false;
    if (!tabs_[static_cast<size_t>(index)].closable || pageCount() <= 1) return false;
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    const Tab t = tabs_[static_cast<size_t>(index)];
    HiddenTab h;
    h.id = t.id;
    h.title = t.title;
    h.icon = t.icon;
    h.page = t.page;
    h.index = index;
    h.closable = t.closable;
    hidden_.push_back(h);

    tabs_.erase(tabs_.begin() + index);
    if (t.page) t.page->setVisible(false);   // 父对象不摘：页对象要留着给 restorePage
    if (tabs_.empty()) {
        current_ = -1;
    } else if (index < current_) {
        --current_;
    } else if (index == current_) {
        current_ = std::min(index, pageCount() - 1);
    }
    snapTabAnim();
    layoutPages();
    updateGeometry();
    update();
    pageClosed.emit(index);
    return true;
}

bool RibbonBar::restorePage(const std::string& id) {
    const int hi = hiddenIndexById(id);
    if (hi < 0) return false;
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    const HiddenTab h = hidden_[static_cast<size_t>(hi)];
    hidden_.erase(hidden_.begin() + hi);
    const int index = std::max(0, std::min(h.index, pageCount()));
    Tab t;
    t.id = h.id;
    t.title = h.title;
    t.icon = h.icon;
    t.page = h.page;
    t.closable = h.closable;
    if (t.page) {
        t.page->setDensity(density_);
        t.page->setOverflowMode(overflow_);
        t.page->setGroupTitlesVisible(showTitles_);
        t.page->setParent(this);
    }
    tabs_.insert(tabs_.begin() + index, t);
    if (current_ >= index) ++current_;
    if (current_ < 0) current_ = 0;
    // PipeUI 的恢复语义：回到原位并切到该页
    current_ = index;
    snapTabAnim();
    layoutPages();
    updateGeometry();
    update();
    pageRestored.emit(h.id);
    currentChanged.emit(current_);
    return true;
}

std::vector<std::string> RibbonBar::hiddenPageIds() const {
    std::vector<std::string> out;
    out.reserve(hidden_.size());
    for (const HiddenTab& h : hidden_) out.push_back(h.id);
    return out;
}

std::string RibbonBar::hiddenPageTitle(const std::string& id) const {
    const int hi = hiddenIndexById(id);
    if (hi < 0) return std::string();
    return hidden_[static_cast<size_t>(hi)].title;
}

RibbonPage* RibbonBar::page(int index) const {
    if (index < 0 || index >= pageCount()) return nullptr;
    return tabs_[static_cast<size_t>(index)].page;
}

void RibbonBar::setCurrentIndex(int index) {
    if (index < -1 || index >= pageCount()) return;
    if (index == current_) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    const int prev = current_;
    RibbonPage* const oldPage = page(prev);
    RibbonPage* const newPage = page(index);
    const Rect fromRect = (prev >= 0 && prev < pageCount()) ? tabRect(prev) : Rect();
    current_ = index;
    const Rect pr = pageRect();
    const bool canSlide = prev >= 0 && index >= 0 && oldPage && newPage && oldPage != newPage &&
                          !collapsed_ && collapseAnimMs_ < 0.f && oldPage != previewPage_ &&
                          newPage != previewPage_ && isVisible() && window() && window()->isShown() &&
                          anim::allowsMotion(this) && !pr.isEmpty();
    if (canSlide) {
        const Guard oldG = oldPage->guard();
        const Guard newG = newPage->guard();
        for (int i = 0; i < pageCount(); ++i) {
            RibbonPage* p = page(i);
            if (!p || p == oldPage || p == newPage) continue;
            p->setVisible(false);
            p->setGeometry(pr);
        }
        oldPage->setVisible(true);
        newPage->setVisible(true);
        newPage->setGeometry(pr);
        const int dir = index > prev ? 1 : -1;
        // 整页宽度推入/推出：旧页与新页首尾相接不重叠，避免透明页叠画混色。
        const int distance = std::max(0, pr.w);
        const Motion m = style().tabIndicatorMotion;
        setChildrenClip(Rect(pr.x, 0, pr.w, height()));
        pageSlide_->start(this, oldPage, newPage, dir, distance, m.ms, m.ease,
                          [this, oldG, newG, dir, distance](float t) {
                              const Rect a = pageRect();
                              setChildrenClip(Rect(a.x, 0, a.w, height()));
                              const float offNew = (dir >= 0 ? 1.f : -1.f) * (1.f - t) * static_cast<float>(distance);
                              const float offOld = (dir >= 0 ? -1.f : 1.f) * t * static_cast<float>(distance);
                              for (int i = 0; i < pageCount(); ++i) {
                                  RibbonPage* p = page(i);
                                  if (!p) continue;
                                  if (p->guard().sameSource(oldG)) {
                                      p->setGeometry(Rect(a.x + static_cast<int>(std::lround(offOld)), a.y, a.w, a.h));
                                      p->setVisible(t < 0.999f);
                                  } else if (p->guard().sameSource(newG)) {
                                      p->setGeometry(Rect(a.x + static_cast<int>(std::lround(offNew)), a.y, a.w, a.h));
                                      p->setVisible(true);
                                  }
                              }
                          },
                          [this]() {
                              setChildrenClip(Rect());
                              layoutPages();
                              update();
                          });
    } else {
        layoutPages();
    }
    ensureCurrentTabVisible();
    const Rect toRect = (index >= 0 && index < pageCount()) ? tabRect(index) : Rect();
    if (!fromRect.isEmpty() && !toRect.isEmpty() && window() && isVisible() && anim::allowsMotion(this)) {
        anim::stopTransition(this, &tabIndProgress_);
        tabSelFrom_ = fromRect;
        tabSelTo_ = toRect;
        tabSelFadeFrom_ = prev;
        tabIndProgress_ = 0.f;
        const Motion tm = style().tabIndicatorMotion;
        anim::tween(&tabIndProgress_, 0.f, 1.f, tm.ms, tm.ease)
            ->attach(this)
            ->onFinished([this]() {
                tabSelFadeFrom_ = -1;
                update();
            })
            ->start();
    } else {
        snapTabAnim();
    }
    update();
    currentChanged.emit(current_);
}

Rect RibbonBar::tabIndicatorRectFor(const Rect& tabR) const {
    if (tabR.isEmpty()) return Rect();
    const RibbonStyle& s = style();
    const int ih = std::max(1, dp(2));
    const int inset = dp(std::max(0, s.tabPadX) / 2);
    return Rect(tabR.x + inset, tabR.bottom() - ih, std::max(0, tabR.w - inset * 2), ih);
}

Rect RibbonBar::tabSelectedRect() const {
    const Rect cur = tabRect(current_);
    if (tabIndProgress_ < 0.999f && !tabSelFrom_.isEmpty() && !tabSelTo_.isEmpty()) {
        const float t = std::clamp(tabIndProgress_, 0.f, 1.f);
        const auto lerpI = [t](int a, int b) {
            return a + static_cast<int>(static_cast<float>(b - a) * t + 0.5f);
        };
        return Rect(lerpI(tabSelFrom_.x, tabSelTo_.x), lerpI(tabSelFrom_.y, tabSelTo_.y),
                    lerpI(tabSelFrom_.w, tabSelTo_.w), lerpI(tabSelFrom_.h, tabSelTo_.h));
    }
    return cur;
}

Rect RibbonBar::tabSelectedIndicatorRect() const {
    if (current_ < 0 || current_ >= pageCount()) return Rect();
    return tabIndicatorRectFor(tabSelectedRect());
}

void RibbonBar::snapTabAnim() {
    anim::stopTransition(this, &tabIndProgress_);
    tabIndProgress_ = 1.f;
    tabSelFrom_ = Rect();
    tabSelTo_ = Rect();
    tabSelFadeFrom_ = -1;
}

void RibbonBar::removePage(int index) {
    if (index < 0 || index >= pageCount()) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    const Tab t = tabs_[static_cast<size_t>(index)];
    tabs_.erase(tabs_.begin() + index);
    if (t.page) {
        // releaseChild 会把窗口里指向这页的焦点/抓取/悬停裸指针摘掉（v1.26 的坑）
        releaseChild(t.page);
        t.page->setVisible(false);
        t.page->setParent(nullptr);   // 所有权交回调用方，别跟着这条一起析构
    }
    if (tabs_.empty()) {
        current_ = -1;
    } else if (index < current_) {
        --current_;
    } else if (index == current_) {
        current_ = std::min(index, pageCount() - 1);
    }
    snapTabAnim();
    layoutPages();
    updateGeometry();
    update();
}

void RibbonBar::setPageTitle(int index, const std::string& title) {
    if (index < 0 || index >= pageCount()) return;
    tabs_[static_cast<size_t>(index)].title = title;
    updateGeometry();
    update();
}

std::string RibbonBar::pageTitle(int index) const {
    if (index < 0 || index >= pageCount()) return std::string();
    return tabs_[static_cast<size_t>(index)].title;
}

void RibbonBar::setPageIcon(int index, IconId icon) {
    if (index < 0 || index >= pageCount()) return;
    tabs_[static_cast<size_t>(index)].icon = icon;
    updateGeometry();
    update();
}

Rect RibbonBar::collapseButtonRect() const {
    // PipeUI RibbonTabBar::collapseButtonRect：贴整条右端，边长 controlSize，竖向居中
    const RibbonMetrics& m = metrics();
    const int side = std::max(dp(18), std::min(m.controlSide, tabHeight() - dp(2)));
    const int y = std::max(0, (tabHeight() - side) / 2);
    int extra = std::max(0, tabTrailGap_);
    if (tabTrailing_) extra += tabTrailing_->sizeHint().w + m.spacing;
    return Rect(std::max(0, width() - extra - side - dp(2)), y, side, side);
}

void RibbonBar::setCollapsed(bool on) {
    if (collapsed_ == on) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    // 正在折叠态浮层预览：先收回预览（页要还回本控件再参与动画）。
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    if (!collapsed_) {
        const int th = tabHeight();
        const int inset = appearance_.separateSurface ? std::max(0, dp(appearance_.surfaceInset)) : 0;
        const int avail = std::max(0, height() - th - inset);
        if (avail > 0) expandedPageHeight_ = std::max(metrics().pageHeight, avail);
    }
    collapsed_ = on;
    const Motion pm = style().pageScroll;
    const int durationMs = std::max(160, pm.ms);
    if (motionEnabled() && window() != nullptr && durationMs > 0) {
        collapseFrom_ = collapseProgress_;
        collapseTarget_ = on ? 0.f : 1.f;
        collapseAnimMs_ = 0.f;
        setAnimated(true);
    } else {
        collapseAnimMs_ = -1.f;
        collapseProgress_ = collapseTarget_ = on ? 0.f : 1.f;
        if (RibbonPage* cur = page(current_)) cur->setOpacity(1.f);
    }
    layoutPages();
    updateGeometry();
    announceHeight();
    update();
    collapsedChanged.emit(collapsed_);
}

// 整条折叠/展开：高度（sizeHint 跟着 collapseProgress_ 变，宿主布局自然把页面让出来）
// 与页面透明度同步过渡，箭头跟随进度翻转；时长取 RibbonStyle.pageScroll 且不少于 160ms。
bool RibbonBar::animate(double dtMs) {
    if (collapseAnimMs_ < 0.f) {
        setAnimated(false);
        return false;
    }
    const Motion pm = style().pageScroll;
    const float ms = static_cast<float>(std::max(160, pm.ms));
    collapseAnimMs_ += static_cast<float>(dtMs);
    float u = collapseAnimMs_ / ms;
    if (u > 1.f) u = 1.f;
    if (u < 0.f) u = 0.f;
    const Easing& e = pm.ease;
    const float t = e.valid() ? e(u) : (1.f - (1.f - u) * (1.f - u) * (1.f - u));
    collapseProgress_ = collapseFrom_ + (collapseTarget_ - collapseFrom_) * t;
    if (RibbonPage* cur = page(current_); cur && cur != previewPage_) {
        cur->setOpacity(std::clamp(collapseProgress_, 0.f, 1.f));
    }
    updateGeometry();
    announceHeight();
    update();
    if (u >= 1.f) {
        finishCollapseAnimation();
        return false;
    }
    return true;
}

void RibbonBar::finishCollapseAnimation() {
    collapseAnimMs_ = -1.f;
    collapseProgress_ = collapseTarget_;
    if (RibbonPage* cur = page(current_); cur && cur != previewPage_) {
        cur->setOpacity(collapsed_ ? 0.f : 1.f);
    }
    layoutPages();
    updateGeometry();
    announceHeight();
    update();
}

int RibbonBar::pageHeightFull() const {
    if (expandedPageHeight_ > 0) return expandedPageHeight_;
    return std::max(metrics().pageHeight, 0);
}

void RibbonBar::openCollapsePreview(int index, bool activated) {
    if (index < 0 || index >= pageCount()) return;
    Window* win = window();
    if (!win || !collapsed_ || collapseAnimMs_ >= 0.f || collapseProgress_ > 0.05f) return;
    previewOpenTimer_.stop();
    previewCloseTimer_.stop();
    if (previewOverlay_ && previewIndex_ == index) {
        previewActivated_ = previewActivated_ || activated;
        return;
    }
    if (previewOverlay_ || previewPage_) closeCollapsePreviewNow();
    if (current_ != index) setCurrentIndex(index);
    RibbonPage* pg = page(index);
    if (!pg) return;

    const RibbonStyle st = style();
    const int th = tabHeight();
    const int fullH = pageHeightFull();
    const int side = appearance_.contentSideMargin >= 0 ? dp(appearance_.contentSideMargin)
                                                       : dp(std::max(0, st.contentSideMargin));
    // 折叠预览的投影沿用 RibbonPage 的卡片逻辑圆角（drawShadow 内部换算一次）。
    const int radius = appearance_.contentRadius >= 0 ? std::max(0, appearance_.contentRadius)
                                                      : std::max(0, st.contentRadius);
    const Rect wr = windowRect();
    const int cardW = std::max(0, width() - 2 * side);
    // 与 Window 弹出面板同一套投影尺寸：四周留出足够投影 padding，不然影子会被控件矩形切掉。
    const int blurPx = dp(12);
    const int dyPx = dp(4);
    const int rr = std::max(1, static_cast<int>(static_cast<float>(blurPx) + 0.5f));
    const int pad = 3 * rr + 1 + dyPx + 1;
    const int padX = std::max(dp(12), pad);
    const int padBottom = std::max(dp(14), pad);
    const int durationMs = std::max(140, st.pageScroll.ms);

    const Guard barLife = guard();
    auto* ov = new RibbonCollapsedPreview(
        wr.x + side, wr.y + th, side, width(), padX, cardW, fullH, padX, padBottom, radius, durationMs,
        [barLife, this]() {
            if (barLife.alive()) onPreviewDetached();
        },
        [barLife, this]() {
            if (barLife.alive()) closeCollapsePreviewNow();
        });
    ov->setParent(win);
    pg->setParent(ov);
    pg->setOpacity(1.f);
    pg->setVisible(true);
    ov->placePage(pg);
    previewOverlay_ = ov;
    previewPage_ = pg;
    previewIndex_ = index;
    previewActivated_ = activated;
    previewClosing_ = false;
    previewClickConn_ = pg->clicked.connect([this](int) { requestClosePreview(); });
    previewPressToken_ = win->addPressListener([barLife, this](const Point& wp) {
        if (!barLife.alive() || !previewOverlay_) return;
        const Rect wr = windowRect();
        const Point local(wp.x - wr.x, wp.y - wr.y);
        const bool inTabs = local.x >= 0 && local.x < width() && local.y >= 0 && local.y < tabHeight();
        const Rect card(previewOverlay_->cardX(), previewOverlay_->cardY(), previewOverlay_->cardW(),
                        previewOverlay_->cardH());
        if (inTabs || card.contains(wp)) return;
        closeCollapsePreviewNow();
    });
    ov->open();
    previewPollTimer_.startRepeating(50, [this] { checkPreviewPointer(); });
    update();
}

void RibbonBar::requestClosePreview() {
    const Guard life = guard();
    nui::post([life, this]() {
        if (life.alive()) closeCollapsePreview(true);
    });
}

void RibbonBar::closeCollapsePreview(bool animated) {
    previewOpenTimer_.stop();
    previewCloseTimer_.stop();
    if (!previewOverlay_) return;
    if (!animated || !motionEnabled()) {
        closeCollapsePreviewNow();
        return;
    }
    if (previewOverlay_->isClosing()) return;
    previewClosing_ = true;
    previewOverlay_->requestClose();
}

void RibbonBar::closeCollapsePreviewNow() {
    previewOpenTimer_.stop();
    previewCloseTimer_.stop();
    RibbonCollapsedPreview* ov = previewOverlay_;
    if (!ov) return;
    ov->detach();
    if (ov->parent()) ov->setParent(nullptr);
    delete ov;
}

void RibbonBar::onPreviewDetached() {
    previewOpenTimer_.stop();
    previewCloseTimer_.stop();
    previewPollTimer_.stop();
    if (previewClickConn_ && previewPage_) previewPage_->clicked.disconnect(previewClickConn_);
    previewClickConn_ = 0;
    if (previewPressToken_ != 0) {
        if (Window* w = window()) w->removePressListener(previewPressToken_);
        previewPressToken_ = 0;
    }
    RibbonPage* pg = previewPage_;
    previewPage_ = nullptr;
    previewOverlay_ = nullptr;
    previewIndex_ = -1;
    previewActivated_ = false;
    previewClosing_ = false;
    if (pg) {
        pg->setOpacity(1.f);
        pg->setParent(this);
        pg->setVisible(false);
        pg->setGeometry(pageRect());
    }
    layoutPages();
    update();
}

void RibbonBar::checkPreviewPointer() {
    if (!previewOverlay_) {
        previewPollTimer_.stop();
        return;
    }
    Window* win = window();
    if (!win) return;
    int gx = 0;
    int gy = 0;
    detail::platformCursorPos(&gx, &gy);
    const Point wp = win->mapFromGlobal(Point(gx, gy));
    const Rect wr = windowRect();
    const Point local(wp.x - wr.x, wp.y - wr.y);
    const bool overTabs = local.x >= 0 && local.x < width() && local.y >= 0 && local.y < tabHeight();
    const Rect card(previewOverlay_->cardX(), previewOverlay_->cardY(), previewOverlay_->cardW(),
                    previewOverlay_->cardH());
    const bool overCard = card.contains(wp);
    if (overTabs || overCard) {
        previewCloseTimer_.stop();
        if (overTabs && !previewActivated_ && !previewOverlay_->isClosing()) {
            const int ti = tabAt(local);
            if (ti >= 0 && ti != previewIndex_) openCollapsePreview(ti, false);
        }
        return;
    }
    if (previewActivated_ || previewOverlay_->isClosing() || previewCloseTimer_.isActive()) return;
    previewCloseTimer_.start(220, [this] {
        if (!previewOverlay_ || previewActivated_) return;
        closeCollapsePreview(true);
    });
}

// 高度信号的口径：报"整条功能区应有的高度"（sizeHint），并且只在数字真的变了时发。
// 不放在 layoutPages() 里：那里每加一页都会走一遍，容易把同一个高度发很多次。
void RibbonBar::announceHeight() {
    const int h = sizeHint().h;
    if (h == announcedHeight_) return;
    announcedHeight_ = h;
    ribbonHeightChanged.emit(h);
}

void RibbonBar::applyDensityToPages() {
    for (Tab& t : tabs_) {
        if (!t.page) continue;
        t.page->setDensity(density_);
        t.page->setOverflowMode(overflow_);
        t.page->setGroupTitlesVisible(showTitles_);
    }
}

void RibbonBar::setDensity(RibbonDensity d) {
    metricsDirty_ = true;
    if (density_ == d) return;
    density_ = d;
    styleDirty_ = true;
    applyDensityToPages();
    updateGeometry();
    layoutPages();
    update();
    densityChanged.emit(density_);
    announceHeight();
}

void RibbonBar::setOverflowMode(RibbonOverflowMode m) {
    if (overflow_ == m) return;
    overflow_ = m;
    applyDensityToPages();
    layoutPages();
    updateGeometry();
    update();
    overflowModeChanged.emit(overflow_);
}

void RibbonBar::setGroupTitlesVisible(bool on) {
    metricsDirty_ = true;
    if (showTitles_ == on) return;
    showTitles_ = on;
    applyDensityToPages();
    layoutPages();
    updateGeometry();
    update();
    groupTitlesVisibilityChanged.emit(showTitles_);
    announceHeight();
}

// ---- Quick Access ----

int RibbonBar::addQuickAccess(int id, IconId icon, const std::string& tooltip, bool checked) {
    const int index = quick_->add(id, icon, tooltip, checked);
    quick_->syncFromRegistry(registry_);
    return index;
}

int RibbonBar::quickIndexById(int id) const {
    return quick_->indexOf(id);
}

bool RibbonBar::activateQuickAccess(int id) {
    const auto* item = quick_->find(id);
    if (!item || item->hidden || !item->enabled || !isEnabled()) return false;
    const auto life = guard();
    if (item->bound && !registry_.trigger(id)) return false;
    if (life.alive()) quickAccessClicked.emit(id);
    return true;
}

void RibbonBar::removeQuickAccess(int id) {
    quick_->remove(id);
}

void RibbonBar::clearQuickAccess() {
    quick_->clear();
}

// 共用一份数据：内建那排图标与宿主挂在标题栏 / 页签行的 RibbonQuickAccessBar 从此同源。
// 换模型后要重排页签行（左端被 QAT 占掉的宽会变），所以断旧连新 + refreshTabRowLayout。
void RibbonBar::setQuickAccessModel(RibbonQuickAccessModel* m) {
    bindQuickModel(m ? m : &ownedQuick_);
}

void RibbonBar::bindQuickModel(RibbonQuickAccessModel* m) {
    if (!m || m == quick_) return;
    quick_->changed.disconnect(quickConn_);
    quick_ = m;
    quick_->syncFromRegistry(registry_);
    quickConn_ = quick_->changed.connect(guard(), [this] {
        refreshTabRowLayout();
        update();
    });
    refreshTabRowLayout();
    update();
}

// Quick Access 在页签行**最左簇**（PipeUI：_tabRowLeadingLayout->addWidget(_quickAccess)），
// 不是右端。左栏起点 = contentSideMargin(10)，页签从这里往后接。
// 按钮是**正方形**：边长恒等于 controlSide（页签行里的控件高），不再按图标宽度撑宽。
int RibbonBar::visibleQuickCount() const {
    const int n = quick_->displayCount();
    if (quickMax_ > 0) return std::min(n, quickMax_);
    return n;
}

int RibbonBar::quickItemWidth() const {
    // 与 RibbonQuickAccessBar::side() 同口径：QAT 方按钮边长是主题里的一档（PipeUI 26）。
    // 以前这格取 metrics().controlSide、图标取 tabIcon，和标题栏里那颗独立控件算出来
    // 两套尺寸 —— 同一个 QAT 换个挂点就变大小。
    const RibbonStyle s = resolveRibbon(theme(), RibbonDensity::Normal);
    return std::max(1, dp(std::max(20, s.quickAccessButton)));
}

Rect RibbonBar::quickStripRect() const {
    const int vis = visibleQuickCount();
    if (!showQuick_ || vis <= 0) return Rect();
    const RibbonMetrics& m = metrics();
    const int itemW = quickItemWidth();
    const int h = m.controlSide;
    const int total = vis * itemW + (vis < quick_->displayCount() ? itemW : 0);
    return Rect(m.spacing + dp(2), (tabHeight() - h) / 2, total, h);
}

// QAT 溢出「⋯」：放不下的项收进一个菜单（PipeUI RibbonQuickAccessBar::_overflow）
Rect RibbonBar::quickOverflowRect() const {
    if (!showQuick_ || quick_->displayCount() == 0) return Rect();
    const int vis = visibleQuickCount();
    if (vis >= quick_->displayCount()) return Rect();
    const RibbonMetrics& m = metrics();
    const int side = quickItemWidth();
    const int x = m.spacing + dp(2) + vis * quickItemWidth();
    return Rect(x, (tabHeight() - m.controlSide) / 2, side, m.controlSide);
}

void RibbonBar::setQuickAccessMaximum(int n) {
    if (quickMax_ == n) return;
    quickMax_ = std::max(0, n);
    update();
    updateGeometry();
}

Rect RibbonBar::quickAccessRect(int index) const {
    if (index < 0 || index >= visibleQuickCount() || !showQuick_) return Rect();
    const RibbonMetrics& m = metrics();
    const int itemW = quickItemWidth();
    const int h = m.controlSide;
    // 第 0 个贴左端，往后依次向右排（与 Office / PipeUI 同侧同序）
    const int x = m.spacing + dp(2) + index * itemW;
    return Rect(x, (tabHeight() - h) / 2, itemW, h);
}

IconId RibbonBar::quickAccessIcon(int index) const {
    if (index < 0 || index >= quick_->displayCount()) return IconId::None;
    return quick_->displayItem(index).icon;
}

std::string RibbonBar::quickAccessLabel(int index) const {
    if (index < 0 || index >= quick_->displayCount()) return std::string();
    return quick_->displayItem(index).tooltip;
}

// 快速访问栏右端的「▾」：PipeUI RibbonQuickAccessBar::_customize，一颗方按钮画一个小三角。
// 它的宽也要计入页签的左起点，否则页签会压在它上面。
Rect RibbonBar::quickAccessDropRect() const {
    if (!showQuick_ || !showQuickDrop_ || quick_->displayCount() == 0) return Rect();
    const RibbonMetrics& m = metrics();
    const int side = m.controlSide;
    const int vis = visibleQuickCount();
    const int extra = (vis < quick_->displayCount()) ? quickItemWidth() : 0;
    const int x = m.spacing + dp(2) + vis * quickItemWidth() + extra + dp(2);
    return Rect(x, (tabHeight() - side) / 2, side, side);
}

// 页签行右端的搜索按钮（PipeUI RibbonCommandSearchButton：controlSide 见方的图标按钮，
// 位置在折叠箭头左边、与页签行同高）。
Rect RibbonBar::commandSearchRect() const {
    if (!showSearch_ || tabSearchWidget_) return Rect();   // 宿主给了自己的搜索框就顶掉内置的
    const RibbonMetrics& m = metrics();
    const int side = m.controlSide;
    const Rect cb = collapseButtonRect();
    return Rect(cb.x - dp(2) - side, (tabHeight() - side) / 2, side, side);
}

void RibbonBar::setCommandSearchVisible(bool on) {
    if (showSearch_ == on) return;
    showSearch_ = on;
    update();
}
int RibbonBar::quickIndexAt(const Point& local) const {
    for (int i = 0; i < quick_->displayCount(); ++i) {
        const Rect r = quickAccessRect(i);
        if (!r.isEmpty() && r.contains(local)) return i;
    }
    return -1;
}

void RibbonBar::setQuickAccessChecked(int id, bool on) {
    if (registry_.contains(id)) registry_.setChecked(id, on);
    else quick_->setChecked(id, on);
}

bool RibbonBar::isQuickAccessChecked(int id) const {
    return quick_->isChecked(id);
}

void RibbonBar::setQuickAccessVisible(bool on) {
    if (showQuick_ == on) return;
    showQuick_ = on;
    update();
}

// ---- 几何 ----

// 右端两颗翻页箭头的边长（跟折叠箭头同一档）
int RibbonBar::tabArrowSide() const { return std::max(dp(12), metrics().controlSide); }

// 各页签的"自然宽"（不含平移），与 tabRect 用同一套量法
std::vector<int> RibbonBar::tabWidths() const {
    const RibbonMetrics& m = metrics();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = tabPointSize();
    f.bold = true;   // PipeUI rebuildTabs：量宽一律按加粗字体
    std::vector<int> ws;
    ws.reserve(static_cast<size_t>(pageCount()));
    for (int i = 0; i < pageCount(); ++i) {
        const Tab& t = tabs_[static_cast<size_t>(i)];
        int w = measureTextStandalone(t.title, f, scaleFactor()).w + m.tabTextPadX * 2;
        if (t.icon != IconId::None) w += m.smallIcon + m.spacing / 2;
        if (t.closable) w += m.smallIcon + dp(2);
        ws.push_back(std::max(w, m.tabMinWidth));
    }
    return ws;
}

// 页签左端被 QAT 占掉的宽度（含宿主槽位）
int RibbonBar::tabLead() const {
    const RibbonMetrics& m = metrics();
    int lead = m.spacing + dp(2) + tabRowLeadingExtra();
    if (showQuick_ && quick_->displayCount() > 0) {
        const int vis = visibleQuickCount();
        lead += vis * quickItemWidth() + m.spacing;
        if (vis < quick_->displayCount()) lead += quickItemWidth();   // 「⋯」
        if (showQuickDrop_) lead += m.controlSide + dp(2);   // 右端那颗「▾」
    }
    return lead;
}

int RibbonBar::tabRowLeadingExtra() const {
    const RibbonMetrics& m = metrics();
    int x = std::max(0, tabLeadGap_);
    if (tabLeading_) x += tabLeading_->sizeHint().w + m.spacing;
    for (Widget* w : tabWidgets_) {
        if (w) x += w->sizeHint().w + m.spacing;
    }
    return x;
}

int RibbonBar::tabRowTrailingExtra() const {
    const RibbonMetrics& m = metrics();
    int x = 0;
    if (tabSearchWidget_) x += tabSearchWidget_->sizeHint().w + dp(2);
    if (tabTrailing_) x += tabTrailing_->sizeHint().w + m.spacing;
    x += std::max(0, tabTrailGap_);
    return x;
}

// 右端固定占位：折叠箭头 + 搜索按钮（+ 溢出时的两颗翻页箭头）
int RibbonBar::tabRightReserve(bool withArrows) const {
    const RibbonMetrics& m = metrics();
    int r = m.controlSide + m.spacing;
    if (tabSearchWidget_) r += tabSearchWidget_->sizeHint().w + dp(2);
    else if (showSearch_) r += m.controlSide + dp(2);
    if (tabTrailing_) r += tabTrailing_->sizeHint().w + m.spacing;
    r += std::max(0, tabTrailGap_);
    if (withArrows) r += tabArrowSide() * 2 + dp(2);
    return r;
}

bool RibbonBar::tabsOverflow() const {
    if (pageCount() == 0) return false;
    const std::vector<int> ws = tabWidths();
    int total = 0;
    for (int w : ws) total += w;
    const int usable = std::max(0, width() - tabLead() - tabRightReserve(false));
    return total > usable;
}

int RibbonBar::tabArrowsReserve() const { return tabsOverflow() ? tabArrowSide() * 2 + dp(2) : 0; }

Rect RibbonBar::tabOverflowLeftRect() const {
    if (!tabsOverflow()) return Rect();
    const int side = tabArrowSide();
    const int rightEdge = width() - tabRightReserve(false) - 2 * side - dp(2);
    const int band = tabHeight();
    return Rect(rightEdge, (band - side) / 2, side, side);
}

Rect RibbonBar::tabOverflowRightRect() const {
    if (!tabsOverflow()) return Rect();
    const Rect l = tabOverflowLeftRect();
    return Rect(l.right() + dp(2), l.y, l.w, l.h);
}

void RibbonBar::scrollTabs(int tabs) {
    if (pageCount() == 0 || !tabsOverflow()) return;
    if (tabs == 0) return;
    const std::vector<int> ws = tabWidths();
    int total = 0;
    for (int w : ws) total += w;
    const int usable = std::max(0, width() - tabLead() - tabRightReserve(true));
    const int maxScroll = std::max(0, total - usable);
    // 一次翻过 |tabs| 个页签的自然宽：向右用末尾那几页的宽，向左用开头那几页的宽
    int step = 0;
    const int n = static_cast<int>(ws.size());
    if (tabs > 0) {
        for (int i = 0; i < tabs && i < n; ++i) step += ws[static_cast<size_t>(n - 1 - i)];
        tabScroll_ = std::min(maxScroll, tabScroll_ + step);
    } else {
        for (int i = 0; i < -tabs && i < n; ++i) step += ws[static_cast<size_t>(i)];
        tabScroll_ = std::max(0, tabScroll_ - step);
    }
    update();
}

void RibbonBar::clampTabScroll() {
    if (!tabsOverflow()) {
        tabScroll_ = 0;
        return;
    }
    const std::vector<int> ws = tabWidths();
    int total = 0;
    for (int w : ws) total += w;
    const int usable = std::max(0, width() - tabLead() - tabRightReserve(true));
    tabScroll_ = std::max(0, std::min(std::max(0, total - usable), tabScroll_));
}

// 当前页必须看得见：滚出去就把整页签带回视口
void RibbonBar::ensureCurrentTabVisible() {
    if (!tabsOverflow() || current_ < 0) return;
    const Rect tr = tabRect(current_);
    const int left = tabLead();
    const int right = width() - tabRightReserve(true);
    if (tr.x < left) tabScroll_ = std::max(0, tabScroll_ - (left - tr.x));
    else if (tr.right() > right) tabScroll_ = std::max(0, tabScroll_ + (tr.right() - right));
    clampTabScroll();
}

int RibbonBar::tabIndexAtLocal(const Point& p) const {
    if (p.y < 0 || p.y >= tabHeight()) return -1;
    for (int i = 0; i < pageCount(); ++i) {
        if (tabRect(i).contains(p)) return i;
    }
    return -1;
}

Rect RibbonBar::tabRect(int index) const {
    if (index < 0 || index >= pageCount()) return Rect();
    const RibbonMetrics& m = metrics();
    const std::vector<int> ws = tabWidths();
    int total = 0;
    for (int w : ws) total += w;
    tabStripContentW_ = total;
    // 溢出判定：先按"没有翻页箭头"算可用宽；放不下才把箭头的位置扣出来
    const int lead = tabLead();
    const int baseUsable = std::max(0, width() - lead - tabRightReserve(false));
    const bool overflow = total > baseUsable;
    const int usable = overflow ? std::max(0, width() - lead - tabRightReserve(true)) : baseUsable;
    // 平移夹在 [0, total - usable]
    const int maxScroll = std::max(0, total - usable);
    if (tabScroll_ > maxScroll) tabScroll_ = maxScroll;
    if (tabScroll_ < 0) tabScroll_ = 0;
    // 放得下就整排居中（PipeUI：start = (usable-strip)/2）；放不下才左起 + 平移
    int x = overflow ? (lead - tabScroll_) : (lead + (usable - total) / 2);
    for (int i = 0; i < index; ++i) x += ws[static_cast<size_t>(i)];

    const int band = tabHeight();
    const int pillH = std::max(dp(18), std::min(m.tabHeight, band - dp(4)));
    return Rect(x, (band - pillH) / 2, ws[static_cast<size_t>(index)], pillH);
}

// ---- 页签条形态（R3）----

void RibbonBar::setTabStyle(RibbonTabStyle s) {
    if (tabStyle_ == s) return;
    tabStyle_ = s;
    update();
    tabStyleChanged.emit(s);
}

void RibbonBar::setTabRowHeight(int px) {
    px = std::max(0, px);
    if (tabRowHeight_ == px) return;
    tabRowHeight_ = px;
    metricsDirty_ = true;
    updateGeometry();
    layoutPages();
    refreshTabRowLayout();
    update();
    announceHeight();
}

void RibbonBar::setTabRowControlSize(int px) {
    px = std::max(0, px);
    if (tabRowControlSize_ == px) return;
    tabRowControlSize_ = px;
    metricsDirty_ = true;
    updateGeometry();
    layoutPages();
    refreshTabRowLayout();
    update();
}

void RibbonBar::setAppearance(const RibbonAppearance& a) {
    appearance_ = a;
    const int r = a.contentRadius >= 0 ? dp(a.contentRadius) : -1;
    const int side = a.contentSideMargin >= 0 ? dp(a.contentSideMargin) : -1;
    for (int i = 0; i < pageCount(); ++i) {
        if (RibbonPage* p = page(i)) {
            p->setContentMetricsOverride(r, side);
            p->setShowAllText(a.showAllText);
            p->setGroupTitleUnderline(a.groupTitleUnderline);
        }
    }
    for (HiddenTab& t : hidden_) {
        if (t.page) {
            t.page->setContentMetricsOverride(r, side);
            t.page->setShowAllText(a.showAllText);
            t.page->setGroupTitleUnderline(a.groupTitleUnderline);
        }
    }
    update();
    appearanceChanged.emit(true);
}

void RibbonBar::setShowAllText(bool on) {
    if (appearance_.showAllText == on) return;
    appearance_.showAllText = on;
    for (int i = 0; i < pageCount(); ++i) {
        if (RibbonPage* p = page(i)) p->setShowAllText(on);
    }
    for (HiddenTab& t : hidden_) {
        if (t.page) t.page->setShowAllText(on);
    }
    update();
    appearanceChanged.emit(on);
}

// ---- 页签行宿主槽位（R4）----

// 槽位控件统一处理：接管所有权（addChild），立即重排一次
static void ribbonAdoptSlotWidget(Widget* host, Widget* w) {
    if (!w) return;
    if (w->parent() != host) host->addChild(w);
    w->setVisible(true);
}

void RibbonBar::setTabRowLeadingWidget(Widget* w) {
    if (tabLeading_ == w) return;
    if (tabLeading_) tabLeading_->setVisible(false);
    tabLeading_ = w;
    ribbonAdoptSlotWidget(this, w);
    refreshTabRowLayout();
}

void RibbonBar::addTabRowWidget(Widget* w) {
    if (!w) return;
    if (std::find(tabWidgets_.begin(), tabWidgets_.end(), w) != tabWidgets_.end()) return;
    tabWidgets_.push_back(w);
    ribbonAdoptSlotWidget(this, w);
    refreshTabRowLayout();
}

void RibbonBar::removeTabRowWidget(Widget* w) {
    auto it = std::find(tabWidgets_.begin(), tabWidgets_.end(), w);
    if (it == tabWidgets_.end()) return;
    tabWidgets_.erase(it);
    if (w) w->setVisible(false);
    refreshTabRowLayout();
}

void RibbonBar::setTabRowTrailingWidget(Widget* w) {
    if (tabTrailing_ == w) return;
    if (tabTrailing_) tabTrailing_->setVisible(false);
    tabTrailing_ = w;
    ribbonAdoptSlotWidget(this, w);
    refreshTabRowLayout();
}

void RibbonBar::setTabRowSearchWidget(Widget* w) {
    if (tabSearchWidget_ == w) return;
    if (tabSearchWidget_) tabSearchWidget_->setVisible(false);
    tabSearchWidget_ = w;
    ribbonAdoptSlotWidget(this, w);
    refreshTabRowLayout();
}

void RibbonBar::setTabRowLeadingGap(int px) {
    px = std::max(0, px);
    if (tabLeadGap_ == px) return;
    tabLeadGap_ = px;
    refreshTabRowLayout();
}

void RibbonBar::setTabRowTrailingGap(int px) {
    px = std::max(0, px);
    if (tabTrailGap_ == px) return;
    tabTrailGap_ = px;
    refreshTabRowLayout();
}

// 把槽位控件摆到页签带上（垂直居中，高不超过带高 - 4dp），x 与 tabLead/tabRightReserve 同一套账
void RibbonBar::refreshTabRowLayout() {
    const RibbonMetrics& m = metrics();
    const int band = tabHeight();
    const int maxH = std::max(1, band - dp(4));
    auto place = [&](Widget* w, int& x) {
        if (!w) return;
        const Size hint = w->sizeHint();
        const int h = std::min(std::max(1, hint.h), maxH);
        const int wd = std::max(1, hint.w);
        w->setGeometry(Rect(x, (band - h) / 2, wd, h));
        x += wd + m.spacing;
    };
    int x = std::max(0, tabLeadGap_) + m.spacing + dp(2);
    place(tabLeading_, x);
    for (Widget* w : tabWidgets_) place(w, x);

    // 右端从尾部倒排：trailing → 搜索槽
    int right = width() - std::max(0, tabTrailGap_);
    auto placeRight = [&](Widget* w) {
        if (!w) return;
        const Size hint = w->sizeHint();
        const int h = std::min(std::max(1, hint.h), maxH);
        const int wd = std::max(1, hint.w);
        right -= wd;
        w->setGeometry(Rect(right, (band - h) / 2, wd, h));
        right -= m.spacing;
    };
    placeRight(tabTrailing_);
    // 折叠箭头是自绘的，位置夹在搜索槽与 trailing 之间：先让出它的边长
    right -= metrics().controlSide + dp(2);
    placeRight(tabSearchWidget_);

    clampTabScroll();
    update();
}

// ---- 页签关闭叉 ----

void RibbonBar::setTabsClosable(bool on) {
    tabsClosable_ = on;
    for (Tab& t : tabs_) t.closable = on;
    updateGeometry();
    update();
}

void RibbonBar::setPageClosable(int index, bool on) {
    if (index < 0 || index >= pageCount()) return;
    tabs_[static_cast<size_t>(index)].closable = on;
    updateGeometry();
    update();
}

// 叉常驻：默认只在当前页/悬停时露出来，置 true 后所有可关闭页签一直挂着叉。
// 宿主不用自己画、也不用每帧去同步 —— 关掉的还是同一条 pageCloseRequested。
void RibbonBar::setTabCloseAlwaysVisible(bool on) {
    if (tabCloseAlways_ == on) return;
    tabCloseAlways_ = on;
    update();
}

bool RibbonBar::pageClosable(int index) const {
    if (index < 0 || index >= pageCount()) return false;
    return tabs_[static_cast<size_t>(index)].closable;
}

// 叉只在"可关闭 + 悬停/当前"时显示（Office 的口径：不是所有页签都挂着叉）
Rect RibbonBar::tabCloseRect(int index) const {
    if (!pageClosable(index)) return Rect();
    const Rect tr = tabRect(index);
    if (tr.isEmpty()) return Rect();
    const int side = std::max(dp(12), std::min(tr.h - dp(4), dp(16)));
    return Rect(tr.right() - side - dp(2), tr.y + (tr.h - side) / 2, side, side);
}

int RibbonBar::tabAt(const Point& local) const {
    if (local.y < 0 || local.y >= tabHeight()) return -1;
    for (int i = 0; i < pageCount(); ++i) {
        if (tabRect(i).contains(local)) return i;
    }
    return -1;
}

Rect RibbonBar::pageRect() const {
    const int th = tabHeight();
    // separateSurface：页签条与内容卡分成两块底，中间露出 surfaceInset 的空隙。
    // 默认关（inset 走 0），老路径逐像素不变。
    const int inset = appearance_.separateSurface ? std::max(0, dp(appearance_.surfaceInset)) : 0;
    // 折叠 / 折叠动画期间页面高度保持展开态的完整高度：由 RibbonBar 自身的矩形裁剪露出，
    // 内容只随高度被"抽走"，不会因为页面被压扁而重新排版跳动。
    if (collapsed_ || collapseProgress_ < 0.999f) return Rect(0, th + inset, width(), pageHeightFull());
    return Rect(0, th + inset, width(), std::max(0, height() - th - inset));
}

void RibbonBar::layoutPages() {
    if (pageSlide_ && pageSlide_->running()) {
        pageSlide_->update();
        return;
    }
    const Rect pr = pageRect();
    if (!collapsed_ && collapseProgress_ >= 0.999f && height() > 0) {
        const int th = tabHeight();
        const int inset = appearance_.separateSurface ? std::max(0, dp(appearance_.surfaceInset)) : 0;
        const int avail = std::max(0, height() - th - inset);
        if (avail > 0) expandedPageHeight_ = std::max(metrics().pageHeight, avail);
    }
    const bool showPage = !collapsed_ || collapseProgress_ > 0.001f;
    for (int i = 0; i < pageCount(); ++i) {
        Tab& t = tabs_[static_cast<size_t>(i)];
        if (!t.page) continue;
        if (t.page == previewPage_) continue;   // 正借给折叠态浮层预览，几何由浮层接管
        t.page->setGeometry(pr);
        t.page->setVisible(showPage && i == current_);
    }
}

void RibbonBar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    if (previewOverlay_) closeCollapsePreviewNow();
    layoutPages();
    refreshTabRowLayout();
}

Size RibbonBar::sizeHint() const {
    const RibbonMetrics& m = metrics();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = tabPointSize();
    f.bold = true;
    int w = m.spacing * 3;
    for (int i = 0; i < pageCount(); ++i) {
        int tw = measureTextStandalone(pageTitle(i), f, scaleFactor()).w + m.tabTextPadX * 2;
        w += std::max(tw, m.tabMinWidth);
    }
    if (showQuick_ && quick_->displayCount() > 0)
        w += quick_->displayCount() * quickItemWidth() + m.spacing;
    return Size(std::max(w, dp(240)),
                tabHeight() + static_cast<int>(std::lround(static_cast<float>(m.pageHeight) *
                                                           std::clamp(collapseProgress_, 0.f, 1.f))));
}

Size RibbonBar::minimumSizeHint() const {
    const RibbonMetrics& m = metrics();
    return Size(dp(200), tabHeight() + static_cast<int>(std::lround(static_cast<float>(m.pageHeight) *
                                                                    std::clamp(collapseProgress_, 0.f, 1.f))));
}

void RibbonBar::setStyle(const RibbonStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    for (Tab& t : tabs_) {
        if (t.page) t.page->setStyle(s);
    }
    updateGeometry();
    layoutPages();
    update();
    announceHeight();
}

void RibbonBar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    for (Tab& t : tabs_) {
        if (t.page) t.page->clearStyle();
    }
    updateGeometry();
    layoutPages();
    update();
    announceHeight();
}

const RibbonStyle& RibbonBar::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveRibbon(theme(), density_);
    }
    return style_;
}

void RibbonBar::notifyStyleChanged() {
    styleDirty_ = true;
    // 度量也是 dp 派生量：换主题 / 换 DPI 后页签行高、三档按钮宽高、内容区高都得重算。
    // 只标 styleDirty_ 的话，功能区会拿**上一套缩放比**的度量去排新字号的按钮 ——
    // 槽位小、字形大，表现就是"换到 4K 后命令组整体变小、文字被裁、右边留一大片空白"。
    metricsDirty_ = true;
    for (Tab& t : tabs_) {
        if (t.page) t.page->notifyStyleChanged();
    }
    Widget::notifyStyleChanged();
    layoutPages();
    announceHeight();
}

// 大按钮标签断行（对齐 PipeUI largeTextLines=2）。
// 中文标签没有空格可切，逐码点找断点，取"两行里较长那行最窄"的位置；
// 两行仍放不下时保留两行、由第二行的 TextEllipsis 收尾（与 H 版一致）。
static void wrapLargeLabel(Canvas& c, const FontSpec& font, float sc, const std::string& text, int availW,
                           int maxLines, std::string& l1, std::string& l2) {
    (void)c;   // 测量走无画布环境（sizeHint 同一条路径），画布只留作接口一致
    l1.clear();
    l2.clear();
    if (text.empty()) return;
    const auto tw = [&](const std::string& t) { return measureTextStandalone(t, font, sc).w; };
    if (maxLines < 2 || availW <= 0 || tw(text) <= availW) {
        l1 = text;
        return;
    }
    std::vector<size_t> cuts{0};
    for (size_t i = 0; i < text.size();) {
        const unsigned char b = static_cast<unsigned char>(text[i]);
        const size_t n = b < 0x80 ? 1 : ((b & 0xE0) == 0xC0 ? 2 : ((b & 0xF0) == 0xE0 ? 3 : 4));
        i = std::min(text.size(), i + n);
        cuts.push_back(i);
    }
    if (cuts.size() < 3) {
        l1 = text;
        return;
    }
    size_t best = 1;
    int bestW = std::numeric_limits<int>::max();
    for (size_t k = 1; k + 1 < cuts.size(); ++k) {
        const int w1 = tw(text.substr(0, cuts[k]));
        const int w2 = tw(text.substr(cuts[k]));
        const int m = std::max(w1, w2);
        if (m < bestW) {
            bestW = m;
            best = k;
        }
    }
    l1 = text.substr(0, cuts[best]);
    l2 = text.substr(cuts[best]);
}

void RibbonBar::paint(Canvas& c) {
    if (pageSlide_) pageSlide_->update();
    ensureKeyListener();   // 第一次绘制时必定已经在窗口里：顺手挂上 Alt 的窗口级监听
    const RibbonStyle& s = style();
    const bool en = isEnabled();

    // 页签条这一层的箭头（QAT「▾」/ 折叠箭头）与页面里那几颗共用同一份几何，
    // 见 RibbonPage::paint 里同名 lambda：halfW = min(w*0.42, h*0.62)、halfH = min(h*0.34, halfW*0.55)
    auto paintChevron = [&](const Rect& box, const Color& col, int lwv, bool up) {
        if (box.w <= 0 || box.h <= 0) return;
        const float cx = static_cast<float>(box.x) + static_cast<float>(box.w) / 2.f;
        const float cy = static_cast<float>(box.y) + static_cast<float>(box.h) / 2.f;
        const float halfW = std::max(2.5f, std::min(static_cast<float>(box.w) * 0.42f,
                                                   static_cast<float>(box.h) * 0.62f));
        const float halfH = std::max(1.8f, std::min(static_cast<float>(box.h) * 0.34f, halfW * 0.55f));
        const float d = up ? -1.f : 1.f;
        c.drawLine(Point(cx - halfW, cy - d * halfH), Point(cx, cy + d * halfH), col, lwv);
        c.drawLine(Point(cx + halfW, cy - d * halfH), Point(cx, cy + d * halfH), col, lwv);
    };
    const int th = tabHeight();
    if (s.barBg.a > 0) c.fillRect(Rect(0, 0, width(), height()), s.barBg);
    if (s.tabStripBg.a > 0) c.fillRect(Rect(0, 0, width(), th), s.tabStripBg);

    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = tabPointSize();
    // 页签自己的小图标比条上的按钮图标小一档（按钮图标跟搜索放大镜同大）
    const int iconPx = std::max(1, dp(s.iconSmall) + dp(2));
    // QAT 图标同样读主题那一档（和 RibbonQuickAccessBar::paint 同一口径）
    const int qatIconPx = std::max(1, std::min(quickItemWidth() - dp(2),
                                                  dp(std::max(12, s.quickAccessIcon))));
    const int iconGap = dp(std::max(0, s.iconGap));
    const int ih = std::max(1, dp(2));
    const bool wantUnderline = tabStyle_ == RibbonTabStyle::Underline || tabStyle_ == RibbonTabStyle::Combined;

    // 1) 选中页签底片：四档形态共用一块几何，只是画法不同（Underline 不铺底）
    for (int i = 0; i < pageCount(); ++i) {
        if (i != current_ || tabStyle_ == RibbonTabStyle::Underline) break;
        const Rect tr = tabRect(i);
        if (tr.isEmpty()) break;
        const int tr6 = 6;
        if (tabStyle_ == RibbonTabStyle::Connected) {
            // 跟下方页面连成一片：铺到页签条底沿，底部不留圆角
            const Color bg = s.pageSurface.a > 0 ? s.pageSurface : s.pageBg;
            const Rect body(tr.x, tr.y, tr.w, std::max(0, th - tr.y));
            c.fillRoundRect(Rect(body.x, body.y, body.w, body.h + tr6), tr6, bg);
            c.fillRect(Rect(body.x, body.y + std::max(0, body.h - tr6), body.w, tr6), bg);
        } else {
            c.fillRoundRect(tr, tr6, s.btnBgChecked);
        }
        break;
    }

    // 2) 选中指示条 / hover 下划线：先统一画完再画文字。
    //    与 TabWidget 同一口径：选中条在最上层滑动，hover 下划线由中心展开。
    if (wantUnderline) {
        const int indR = std::max(1, visualLogicalRadiusForPx(std::max(1, ih / 2), c.scaleFactor()));
        if (current_ >= 0 && current_ < pageCount()) {
            const Rect selInd = tabSelectedIndicatorRect();
            if (selInd.w > 0 && s.tabIndicator.a > 0)
                c.fillRoundRect(selInd, indR, s.tabIndicator);
        }
        if (en && tabHoverAnim_ >= 0 && tabHoverAnim_ != current_ && tabHoverAnim_ < pageCount() &&
            tabHoverProgress_ > 0.01f && s.tabHoverUnderline.a > 0) {
            const Rect full = tabIndicatorRectFor(tabRect(tabHoverAnim_));
            if (full.w > 0) {
                const float p = std::clamp(tabHoverProgress_, 0.f, 1.f);
                const int w = std::max(1, static_cast<int>(static_cast<float>(full.w) * p + 0.5f));
                const Rect hr(full.x + (full.w - w) / 2, full.y, std::min(full.w, w), full.h);
                c.fillRoundRect(hr, indR, s.tabHoverUnderline);
            }
        }
    }

    for (int i = 0; i < pageCount(); ++i) {
        const Rect tr = tabRect(i);
        if (tr.isEmpty()) continue;
        const Tab& t = tabs_[static_cast<size_t>(i)];
        const bool sel = (i == current_);
        const bool hov = en && (i == hovered_) && !sel;

        int contentW = measureTextStandalone(t.title, f, scaleFactor()).w;
        if (t.icon != IconId::None) contentW += iconPx + iconGap;
        const int closeW = t.closable ? (std::max(dp(12), std::min(tr.h - dp(4), dp(16))) + dp(4)) : 0;
        const int left0 = tr.x + std::max(0, (tr.w - closeW - contentW) / 2);
        int left = left0;

        // 选中文字颜色随指示条进度过渡：新选中由普通色→选中色，旧选中反向退回；
        // hover 文字同步向选中色靠拢，与 TabWidget 一致。
        float selW = sel ? 1.f : 0.f;
        if (tabIndProgress_ < 0.999f) {
            if (sel) selW = tabIndProgress_;
            else if (i == tabSelFadeFrom_) selW = 1.f - tabIndProgress_;
        }
        Color fg = s.tabText;
        if (selW >= 0.999f) {
            fg = s.tabTextSelected;
        } else if (selW > 0.001f) {
            fg = mixColor(s.tabText, s.tabTextSelected, selW);
        } else if (en && tabHoverAnim_ == i && tabHoverProgress_ > 0.001f) {
            const Color hoverCol = mixColor(s.tabText, s.tabTextSelected, 0.5f);
            fg = mixColor(s.tabText, hoverCol, std::clamp(tabHoverProgress_, 0.f, 1.f));
        }

        if (t.icon != IconId::None) {
            const PathRef g = iconPaintGeometry(t.icon, iconPx, std::max(1.f, iconPx / 10.f));
            if (g) {
                c.fillPath(g, Point(static_cast<float>(left),
                                    static_cast<float>(tr.y + (tr.h - iconPx) / 2)),
                           fg);
            }
            left += iconPx + iconGap;
        }
        c.setFont(f);
        c.drawText(Rect(left, tr.y, std::max(0, tr.right() - left), tr.h), t.title, fg,
                   AlignLeft | AlignVCenter | TextEllipsis | TextClip);

        // 关闭叉：只在"可关闭 + （当前页 或 悬停）"时显示，避免整排页签挂满叉；
        // 宿主调过 setTabCloseAlwaysVisible(true) 就常驻（不靠悬停才冒出来）
        if (t.closable && (tabCloseAlways_ || sel || hov || (en && closeFade_.level(i + 1) > 0))) {
            const Rect xr = tabCloseRect(i);
            if (!xr.isEmpty()) {
                const float xhot = en ? closeFade_.level(i + 1) : 0.f;
                if (xhot && s.chipBgHover.a > 0)
                    c.fillRoundRect(xr, 3, s.chipBgHover.withAlpha(int(xhot * s.chipBgHover.a)));
                const int lw = std::max(1, visualStroke(c, 1));
                const int pad2 = std::max(dp(3), xr.w / 4);
                const Color fg = detail::mix01(s.tabCloseIdle, s.text, xhot);
                c.drawLine(Point(xr.x + pad2, xr.y + pad2), Point(xr.right() - pad2, xr.bottom() - pad2), fg, lw);
                c.drawLine(Point(xr.right() - pad2, xr.y + pad2), Point(xr.x + pad2, xr.bottom() - pad2), fg, lw);
            }
        }
    }

    // 页签溢出：右端两颗翻页箭头（‹ ›），页签超出可用宽时才出现
    if (tabsOverflow()) {
        for (int k = 0; k < 2; ++k) {
            const Rect ar = k == 0 ? tabOverflowLeftRect() : tabOverflowRightRect();
            if (ar.isEmpty()) continue;
            const float hot = en ? toolsFade_.level(5 + k) : 0.f;
            const bool press = en && pressedTabArrow_ == k;
            const int rr = ribbonQatRadiusLogical(ar, c.scaleFactor());
            if (press) c.fillRoundRect(ar, rr, s.btnBgPressed);
            else if (hot > 0) c.fillRoundRect(ar, rr, s.btnBgHover.withAlpha(int(s.btnBgHover.a * hot)));
            const Color fg = detail::mix01(s.icon, s.text, hot);
            // 人字形箭头（两条线），左箭头指左、右箭头指右
            const int cx = ar.x + ar.w / 2;
            const int cy = ar.y + ar.h / 2;
            const int s2 = std::max(dp(2), ar.w / 6);
            const int lw = std::max(1, visualStroke(c, 1));
            const int dir = k == 0 ? -1 : 1;
            c.drawLine(Point(cx - dir * s2, cy - s2), Point(cx + dir * s2, cy), fg, lw);
            c.drawLine(Point(cx + dir * s2, cy), Point(cx - dir * s2, cy + s2), fg, lw);
        }
    }

    // Quick Access：页签条左端的一小排正方形图标按钮
    for (int i = 0; i < visibleQuickCount(); ++i) {
        const Rect r = quickAccessRect(i);
        if (r.isEmpty()) continue;
        const RibbonQuickAccessModel::Item& q = quick_->displayItem(i);
        const float hot = en && q.enabled ? quickFade_.level(i + 1) : 0.f;
        const bool press = en && q.enabled && pressedQuick_ == i;
        // 快速访问栏是"小而密"的一条：圆角跟 ▾/搜索同一档（约 4dp），
        // 与 focusGlow 共用 ribbonQatRadiusLogical（逻辑值，由画布统一换算 DPI）。
        const int radius = ribbonQatRadiusLogical(r, c.scaleFactor());
        if (press) c.fillRoundRect(r, radius, s.btnBgPressed);
        else if (q.checked) c.fillRoundRect(r, radius, s.btnBgChecked);
        else if (hot > 0) c.fillRoundRect(r, radius, s.btnBgHover.withAlpha(int(s.btnBgHover.a * hot)));
        if ((q.icon == IconId::None && !q.bitmapIcon) || qatIconPx <= 0) continue;
        if (q.bitmapIcon) {
            const Rect dst(r.x + (r.w - qatIconPx) / 2, r.y + (r.h - qatIconPx) / 2,
                           qatIconPx, qatIconPx);
            c.drawImage(q.bitmapIcon, Rect(0, 0, q.bitmapIcon->width, q.bitmapIcon->height),
                        dst, 1.f, ImageQuality::Box);
        } else {
            const PathRef g = iconPaintGeometry(q.icon, qatIconPx, std::max(1.f, qatIconPx / 10.f));
            if (!g) continue;
            const Rect ib = g->bounds;
            const float inkCy = ib.y + static_cast<float>(ib.h) / 2.f;
            const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) / 2.f;
            c.fillPath(g,
                       Point(static_cast<float>(r.x + (r.w - qatIconPx) / 2), cy - inkCy),
                       !q.enabled ? s.textDisabled : q.checked ? s.tabIndicator : (press ? s.tabTextSelected : (detail::mix01(s.icon, s.text, hot))));
        }
    }

    // QAT 溢出「⋯」：放不下的项收在这里
    {
        const Rect orr = quickOverflowRect();
        if (!orr.isEmpty()) {
            const int rr = ribbonQatRadiusLogical(orr, c.scaleFactor());
            const float hotQuickMore = en ? toolsFade_.level(1) : 0.f;
            const bool pressQuickMore = en && pressedQuickMore_;
            if (pressQuickMore) c.fillRoundRect(orr, rr, s.btnBgPressed);
            else if (hotQuickMore > 0) c.fillRoundRect(orr, rr, s.btnBgHover.withAlpha(int(s.btnBgHover.a * hotQuickMore)));
            const Color fg = detail::mix01(s.icon, s.text, hotQuickMore);
            const int r2 = std::max(dp(1), dp(2) / 2 + 1);
            const int cy = orr.y + orr.h / 2;
            const int cx = orr.x + orr.w / 2;
            const int gap = std::max(dp(4), orr.w / 4);
            for (int k = -1; k <= 1; ++k) c.fillEllipse(Rect(cx + k * gap - r2, cy - r2, r2 * 2, r2 * 2), fg);
        }
    }

    // 快速访问栏右端的「▾」（PipeUI RibbonQuickAccessBar::_customize）：一颗方按钮、里面一个小三角
    {
        const Rect dr = quickAccessDropRect();
        if (!dr.isEmpty()) {
            const float hotQuickDrop = en ? toolsFade_.level(2) : 0.f;
            const Color fg = detail::mix01(s.tabText, s.text, hotQuickDrop);
            // 箭头跟按钮同圆角口径（按尺寸现算），不再拿功能区大圆角
            const int rr2 = ribbonQatRadiusLogical(dr, c.scaleFactor());
            if (en && pressedQuickDrop_) c.fillRoundRect(dr, rr2, s.btnBgPressed);
            else if (hotQuickDrop > 0) c.fillRoundRect(dr, rr2, s.btnBgHover.withAlpha(int(s.btnBgHover.a * hotQuickDrop)));
            const int cw = std::min(dp(11), std::max(0, dr.w - dp(8)));
            const int chh = std::min(dp(7), std::max(0, dr.h - dp(8)));
            paintChevron(Rect(dr.x + (dr.w - cw) / 2, dr.y + (dr.h - chh) / 2, cw, chh), fg,
                         std::max(1, dp(2)), false);
        }
    }

    // 页签行右端的搜索按钮（PipeUI RibbonCommandSearchButton）：一个放大镜
    {
        const Rect sr = commandSearchRect();
        if (!sr.isEmpty()) {
            const int sr2 = ribbonQatRadiusLogical(sr, c.scaleFactor());
            const float hotSearch = en ? toolsFade_.level(3) : 0.f;
            if (en && pressedSearch_) c.fillRoundRect(sr, sr2, s.btnBgPressed);
            else if (hotSearch > 0) c.fillRoundRect(sr, sr2, s.btnBgHover.withAlpha(int(s.btnBgHover.a * hotSearch)));
            const Color fg = detail::mix01(s.tabText, s.text, hotSearch);
            // 放大镜的外形总宽（镜圈 + 斜伸出去的手柄）要对齐快速访问栏图标那一档：
            // QAT 图标是 qatIconPx 见方，放大镜以前等于整个 tabIcon + 4dp 手柄，
            // 总宽就比 QAT 大一圈，看着"特别大"。这里把手柄算进总宽里。
            const int lw = std::max(dp(2), visualStroke(c, 2));
            // 比例照 PipeUI RibbonGlyphPainter::paintSearch：半径 0.30*side、镜心左上偏
            // 0.06*side、柄从圆的 45° 点接出、长度 0.34*side。
            // 0.60（镜圈）+ 0.24（45° 手柄在横竖上的投影）= 0.84 —— 拿 side 除回来，
            // 放大镜的**总占位**就正好等于 QAT 图标那一档（quickAccessIcon），
            // 而不再跟着按钮短边走（那样会顶满整颗按钮、比图标大一圈）。
            const int footprint = std::max(dp(12), dp(std::max(12, s.quickAccessIcon)));
            const float side = static_cast<float>(footprint) / 0.84f;
            const float radius = side * 0.30f;
            const float cx = static_cast<float>(sr.x) + static_cast<float>(sr.w) * 0.5f - side * 0.06f;
            const float cy = static_cast<float>(sr.y) + static_cast<float>(sr.h) * 0.5f - side * 0.06f;
            const int lensD = std::max(2, static_cast<int>(radius * 2.f));
            const Rect lens(static_cast<int>(cx - radius), static_cast<int>(cy - radius), lensD, lensD);
            c.strokeEllipse(lens, fg, lw);
            const float k = radius * 0.7071f;
            const Point from(cx + k, cy + k);
            c.drawLine(from, Point(from.x + side * 0.34f, from.y + side * 0.34f), fg, lw);
        }
    }
    // 页签条右端常驻的折叠箭头：展开态朝上、折叠态朝下（PipeUI drawChevronRotated）
    {
        const Rect cr = collapseButtonRect();
        if (!cr.isEmpty()) {
            const int rr = ribbonQatRadiusLogical(cr, c.scaleFactor());
            const float hotCollapse = en ? toolsFade_.level(4) : 0.f;
            if (hotCollapse > 0) c.fillRoundRect(cr, rr, s.btnBgHover.withAlpha(int(s.btnBgHover.a * hotCollapse)));
            const Color fg = detail::mix01(s.tabText, s.text, hotCollapse);
            const int cw = std::min(dp(12), std::max(0, cr.w - dp(8)));
            const int chh = std::min(dp(8), std::max(0, cr.h - dp(8)));
            // 折叠态箭头朝下、展开态朝上（PipeUI drawChevronRotated）
            paintChevron(Rect(cr.x + (cr.w - cw) / 2, cr.y + (cr.h - chh) / 2, cw, chh), fg,
                         std::max(1, dp(2)), collapseProgress_ > 0.5f);
        }
    }

    // 页签条与页面之间不再补一条线：PipeUI 的做法是"页签带和页卡片同一个实色，
    // 由页卡片自己的上边框收口"，多画一条就成了双线。

    // 键盘聚焦时不再给当前页签画一圈焦点框：焦点在功能区上本来就不该"选中"某个页签，
// 这圈框会被误读成"当前页被圈出来了"（用户按 Alt 看到的就是这圈主题色边框）。
// 键盘导航的可见反馈交给 KeyTip 徽标 + 页签底部强调线，够用了。
}

void RibbonBar::updateTabHover(int index) {
    if (hovered_ == index) return;
    hovered_ = index;
    setCursor(index >= 0 ? CursorShape::Hand : CursorShape::Arrow);
    startTabHoverAnim(index);
    update();
}

void RibbonBar::startTabHoverAnim(int index) {
    const bool eligible = index >= 0 && index < pageCount() && index != current_;
    const int target = eligible ? index : -1;
    if (target == tabHoverAnim_) {
        if (target >= 0 && tabHoverProgress_ < 0.999f) {
            if (window() && isVisible() && anim::allowsMotion(this)) {
                anim::stopTransition(this, &tabHoverProgress_);
                const Motion hm = style().tabHover;
                anim::tween(&tabHoverProgress_, tabHoverProgress_, 1.f, hm.ms, hm.ease)
                    ->attach(this)
                    ->start();
            } else {
                tabHoverProgress_ = 1.f;
            }
        }
        return;
    }
    if (target < 0) {
        if (tabHoverAnim_ < 0) return;
        anim::stopTransition(this, &tabHoverProgress_);
        if (!window() || !isVisible() || !anim::allowsMotion(this)) {
            tabHoverProgress_ = 0.f;
            tabHoverAnim_ = -1;
            return;
        }
        const Motion hm = style().tabHover;
        anim::tween(&tabHoverProgress_, tabHoverProgress_, 0.f, hm.ms, hm.ease)
            ->attach(this)
            ->onFinished([this]() {
                if (hovered_ < 0) {
                    tabHoverAnim_ = -1;
                    tabHoverProgress_ = 0.f;
                    update();
                }
            })
            ->start();
        return;
    }
    anim::stopTransition(this, &tabHoverProgress_);
    tabHoverAnim_ = target;
    if (!window() || !isVisible() || !anim::allowsMotion(this)) {
        tabHoverProgress_ = 1.f;
        return;
    }
    tabHoverProgress_ = 0.f;
    const Motion hm = style().tabHover;
    anim::tween(&tabHoverProgress_, 0.f, 1.f, hm.ms, hm.ease)->attach(this)->start();
}

void RibbonBar::updateQuickHover(int index) {
    if (hoveredQuick_ == index) return;
    hoveredQuick_ = index;
    setToolTip(index >= 0 && index < quick_->displayCount()
                   ? quick_->displayItem(index).tooltip
                   : std::string());
    if (Window* w = window()) w->refreshToolTip();
    update();
}

bool RibbonBar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const RibbonStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    Rect target;
    int radius = 4;
    float strength = 0.f;
    auto smallRadius = [&](const Rect& r) { return ribbonQatRadiusLogical(r, scaleFactor()); };

    // 按下优先：光晕跟着被按住的页签 / 页签叉 / 翻页箭头 / QAT 项 / 折叠 / 搜索等内部按钮
    if (pressedTabClose_ >= 0) {
        target = tabCloseRect(pressedTabClose_);
        radius = 3;
        strength = 0.85f;
    } else if (pressedTabArrow_ >= 0 && tabsOverflow()) {
        target = pressedTabArrow_ == 0 ? tabOverflowLeftRect() : tabOverflowRightRect();
        radius = smallRadius(target);
        strength = 0.85f;
    } else if (pressedQuick_ >= 0) {
        target = quickAccessRect(pressedQuick_);
        radius = ribbonQatRadiusLogical(target, scaleFactor());
        strength = 0.85f;
    } else if (pressedCollapse_) {
        target = collapseButtonRect();
        radius = smallRadius(target);
        strength = 0.85f;
    } else if (pressedSearch_) {
        target = commandSearchRect();
        radius = smallRadius(target);
        strength = 0.85f;
    } else if (pressedQuickMore_) {
        target = quickOverflowRect();
        radius = smallRadius(target);
        strength = 0.85f;
    } else if (pressedQuickDrop_) {
        target = quickAccessDropRect();
        radius = smallRadius(target);
        strength = 0.85f;
    }
    // 页签本身不参与光晕：hover / 按下只显示页签下方的色条（选中指示条与 hover 下划线
    // 已由 RibbonBar::paint 绘制），避免整枚页签外围出现一圈额外光晕。

    if (target.isEmpty()) {
        if (hoveredTabClose_ >= 0) {
            target = tabCloseRect(hoveredTabClose_);
            radius = 3;
            strength = 0.45f;
        } else if (hoverTabArrow_ >= 0) {
            target = hoverTabArrow_ == 0 ? tabOverflowLeftRect() : tabOverflowRightRect();
            radius = smallRadius(target);
            strength = 0.45f;
        } else if (hoveredQuick_ >= 0) {
            target = quickAccessRect(hoveredQuick_);
            radius = ribbonQatRadiusLogical(target, scaleFactor());
            strength = 0.45f;
        } else if (hoverCollapse_) {
            target = collapseButtonRect();
            radius = smallRadius(target);
            strength = 0.45f;
        } else if (hoverSearch_) {
            target = commandSearchRect();
            radius = smallRadius(target);
            strength = 0.45f;
        } else if (hoverQuickMore_) {
            target = quickOverflowRect();
            radius = smallRadius(target);
            strength = 0.45f;
        } else if (hoverQuickDrop_) {
            target = quickAccessDropRect();
            radius = smallRadius(target);
            strength = 0.45f;
        }
    }
    if (target.isEmpty() || strength <= 0.001f) return false;
    out.rect = target;
    out.radius = radius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

bool RibbonBar::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    // 页签溢出时的左右翻页箭头（压在页签条右端、折叠箭头左边）
    {
        const Rect la = tabOverflowLeftRect();
        const Rect ra = tabOverflowRightRect();
        if (!la.isEmpty() && la.contains(e.pos())) {
            pressedTabArrow_ = 0;
            setFocus();
            update();
            e.accept();
            return true;
        }
        if (!ra.isEmpty() && ra.contains(e.pos())) {
            pressedTabArrow_ = 1;
            setFocus();
            update();
            e.accept();
            return true;
        }
    }
    // 页签右键：内置菜单（重命名 / 隐藏 / 恢复 / 自定义此页）
    if (e.button() == MouseButton::Right) {
        const int ti = tabAt(e.pos());
        if (ti >= 0) {
            setFocus();
            const Rect wr = windowRect();
            showPageContextMenu(ti, Point(wr.x + e.pos().x, wr.y + e.pos().y));
            e.accept();
            return true;
        }
    }
    // 页签上的关闭叉优先（它压在页签里，必须先判）
    for (int i = 0; i < pageCount(); ++i) {
        const Rect xr = tabCloseRect(i);
        if (!xr.isEmpty() && xr.contains(e.pos())) {
            pressedTabClose_ = i;
            setFocus();
            update();
            e.accept();
            return true;
        }
    }
    {
        const Rect o = quickOverflowRect();
        if (!o.isEmpty() && o.contains(e.pos())) {
            pressedQuickMore_ = true;
            setFocus();
            update();
            e.accept();
            return true;
        }
    }
    if (commandSearchRect().contains(e.pos())) {
        pressedSearch_ = true;
        setFocus();
        update();
        e.accept();
        return true;
    }
    if (quickAccessDropRect().contains(e.pos())) {
        pressedQuickDrop_ = true;
        setFocus();
        update();
        e.accept();
        return true;
    }
    if (collapseButtonRect().contains(e.pos())) {
        pressedCollapse_ = true;
        setFocus();
        update();
        e.accept();
        return true;
    }
    const int qi = quickIndexAt(e.pos());
    if (qi >= 0) {
        pressedQuick_ = qi;
        setFocus();
        update();
        e.accept();
        return true;
    }
    const int idx = tabAt(e.pos());
    if (idx < 0) return false;
    pressed_ = idx;
    dragTab_ = idx;
    draggingTab_ = false;
    dragOrigin_ = e.pos();
    setFocus();
    update();
    e.accept();
    return true;
}

bool RibbonBar::mouseReleaseEvent(MouseEvent& e) {
    if (pressedTabArrow_ >= 0) {
        const int k = pressedTabArrow_;
        pressedTabArrow_ = -1;
        update();
        const Rect ar = k == 0 ? tabOverflowLeftRect() : tabOverflowRightRect();
        if (!ar.isEmpty() && ar.contains(e.pos())) scrollTabs(k == 0 ? -1 : 1);
        e.accept();
        return true;
    }
    if (pressedTabClose_ >= 0) {
        const int i = pressedTabClose_;
        pressedTabClose_ = -1;
        update();
        const Rect xr = tabCloseRect(i);
        // 没人接 pageCloseRequested 时自己把页关掉：以前只发信号，宿主（RibbonLab、
        // 各种演示）没接线，点了叉什么也不发生 —— 看起来就是"关闭按钮坏了"。
        // 接了线就交给宿主决定（它可能要先存盘 / 弹确认）。
        if (!xr.isEmpty() && xr.contains(e.pos())) {
            if (pageCloseRequested.empty()) removePage(i);
            else pageCloseRequested.emit(i);
        }
        e.accept();
        return true;
    }
    if (pressedQuickMore_) {
        pressedQuickMore_ = false;
        update();
        const Rect o = quickOverflowRect();
        if (!o.isEmpty() && o.contains(e.pos())) openQuickOverflow();
        e.accept();
        return true;
    }
    if (pressedSearch_) {
        pressedSearch_ = false;
        const bool hit = commandSearchRect().contains(e.pos());
        update();
        if (hit) commandSearchRequested.emit();
        e.accept();
        return true;
    }
    if (pressedQuickDrop_) {
        pressedQuickDrop_ = false;
        const bool hit = quickAccessDropRect().contains(e.pos());
        update();
        if (hit) quickAccessDropClicked.emit();
        e.accept();
        return true;
    }
    if (pressedCollapse_) {
        pressedCollapse_ = false;
        if (collapseButtonRect().contains(e.pos())) setCollapsed(!collapsed_);
        update();
        e.accept();
        return true;
    }
    const int wasQuick = pressedQuick_;
    const int was = pressed_;
    const bool wasDragging = draggingTab_;
    pressedQuick_ = -1;
    pressed_ = -1;
    dragTab_ = -1;
    draggingTab_ = false;
    update();
    if (wasDragging) {
        // 拖动换序之后松手：不再当作"点页签切页"
        e.accept();
        return true;
    }
    if (wasQuick >= 0) {
        if (quickIndexAt(e.pos()) == wasQuick && wasQuick < quick_->displayCount()) {
            const RibbonQuickAccessModel::Item& q = quick_->displayItem(wasQuick);
            const int id = q.id;
            if (q.enabled) activateQuickAccess(id);
        }
        e.accept();
        return true;
    }
    if (was < 0) return false;
    if (tabAt(e.pos()) == was) {
        const bool collapsedStable = collapsed_ && collapseAnimMs_ < 0.f && collapseProgress_ <= 0.05f;
        if (collapsedStable && window() != nullptr) {
            // 折叠态点页签 = 在浮层里显示该页（PipeUI PreviewMode::Activated：点过之后不随移出自动收）
            if (previewOverlay_ && previewIndex_ == was) {
                previewActivated_ = true;
                previewCloseTimer_.stop();
            } else {
                openCollapsePreview(was, true);
            }
        } else {
            setCurrentIndex(was);
        }
        tabClicked.emit(was);
    }
    e.accept();
    return true;
}

bool RibbonBar::mouseDoubleClickEvent(MouseEvent& e) {
    const int idx = tabAt(e.pos());
    if (idx < 0) return false;
    // Office 的语义：双击页签 = 折叠 / 展开整条
    setCollapsed(!collapsed_);
    tabDoubleClicked.emit(idx);
    e.accept();
    return true;
}

bool RibbonBar::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) {
        if (hovered_ >= 0 || hoveredQuick_ >= 0 || hoveredTabClose_ >= 0 || hoverTabArrow_ >= 0 ||
            hoverCollapse_ || hoverSearch_ || hoverQuickDrop_ || hoverQuickMore_)
            leaveEvent();
        return false;
    }
    // 溢出箭头的悬停
    {
        int arrow = -1;
        if (tabsOverflow()) {
            const Rect la = tabOverflowLeftRect();
            const Rect ra = tabOverflowRightRect();
            if (!la.isEmpty() && la.contains(e.pos())) arrow = 0;
            else if (!ra.isEmpty() && ra.contains(e.pos())) arrow = 1;
        }
        if (arrow != hoverTabArrow_) {
            hoverTabArrow_ = arrow;
            if (arrow >= 0) setCursor(CursorShape::Hand);
            update();
        }
    }
    // 页签拖拽换序：超过 4dp 才算拖，避免手抖把"点页签"变成"换序"。
    // 拖动过程中实时换位（和 VS/Chrome 一样），松手不再触发切页。
    if (dragTab_ >= 0 && (e.buttons() & LeftButton)) {
        if (!draggingTab_) {
            const int thr = dp(4);
            if (std::abs(e.pos().x - dragOrigin_.x) < thr && std::abs(e.pos().y - dragOrigin_.y) < thr)
                return true;
            draggingTab_ = true;
        }
        int target = dragTab_;
        for (int i = 0; i < pageCount(); ++i) {
            const Rect r = tabRect(i);
            if (e.pos().x >= r.x && e.pos().x < r.right()) {
                target = i;
                break;
            }
        }
        if (target != dragTab_) {
            movePage(dragTab_, target);
            dragTab_ = target;
            pressed_ = target;
        }
        update();
        e.accept();
        return true;
    }
    // 关闭叉 / QAT 溢出 的悬停
    int closeHot = -1;
    for (int i = 0; i < pageCount(); ++i) {
        const Rect xr = tabCloseRect(i);
        if (!xr.isEmpty() && xr.contains(e.pos())) {
            closeHot = i;
            break;
        }
    }
    const Rect ovf = quickOverflowRect();
    const bool moreHot = !ovf.isEmpty() && ovf.contains(e.pos());
    if (closeHot != hoveredTabClose_ || moreHot != hoverQuickMore_) {
        hoveredTabClose_ = closeHot;
        hoverQuickMore_ = moreHot;
        setCursor((closeHot >= 0 || moreHot) ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    const bool overCollapse = collapseButtonRect().contains(e.pos());
    if (hoverCollapse_ != overCollapse) {
        hoverCollapse_ = overCollapse;
        setCursor(overCollapse ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    const bool overSearch = commandSearchRect().contains(e.pos());
    const bool overDrop = quickAccessDropRect().contains(e.pos());
    if (hoverSearch_ != overSearch || hoverQuickDrop_ != overDrop) {
        hoverSearch_ = overSearch;
        hoverQuickDrop_ = overDrop;
        setCursor((overSearch || overDrop) ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    const int qi = (overCollapse || overSearch || overDrop) ? -1 : quickIndexAt(e.pos());
    updateQuickHover(qi);
    quickFade_.move(this, qi + 1, style().hover);
    closeFade_.move(this, closeHot + 1, style().hover);
    const int tool = moreHot ? 1 : overDrop ? 2 : overSearch ? 3 : overCollapse ? 4 :
                     hoverTabArrow_ >= 0 ? 5 + hoverTabArrow_ : 0;
    toolsFade_.move(this, tool, style().hover);
    const int hoverTab = (qi >= 0 || overCollapse || overSearch || overDrop) ? -1 : tabAt(e.pos());
    updateTabHover(hoverTab);

    // 折叠态：悬停页签一小会儿后在浮层里预览该页；已开着悬停预览时移到别的页签直接跟手切换。
    if (collapsed_ && collapseAnimMs_ < 0.f && collapseProgress_ <= 0.05f) {
        if (hoverTab >= 0) {
            if (previewOverlay_) {
                if (!previewActivated_ && !previewOverlay_->isClosing() && previewIndex_ != hoverTab)
                    openCollapsePreview(hoverTab, false);
            } else if (!previewOpenTimer_.isActive()) {
                const Guard life = guard();
                const int want = hoverTab;
                previewOpenTimer_.start(120, [life, this, want]() {
                    if (!life.alive() || !collapsed_ || previewOverlay_) return;
                    Window* w = window();
                    if (!w) return;
                    int gx = 0;
                    int gy = 0;
                    detail::platformCursorPos(&gx, &gy);
                    const Point wp = w->mapFromGlobal(Point(gx, gy));
                    const Rect wr = windowRect();
                    if (tabAt(Point(wp.x - wr.x, wp.y - wr.y)) == want) openCollapsePreview(want, false);
                });
            }
        } else {
            previewOpenTimer_.stop();
        }
    } else {
        previewOpenTimer_.stop();
    }
    return false;
}

// 页签条上的滚轮：溢出时横向翻页签（上下滚动都换算成左右），不溢出就交给父控件
bool RibbonBar::wheelEvent(MouseEvent& e) {
    if (!tabsOverflow() || e.pos().y >= tabHeight()) return false;
    const int dy = e.wheelDelta();
    if (dy == 0) return false;
    scrollTabs(dy > 0 ? -1 : 1);
    e.accept();
    return true;
}

void RibbonBar::leaveEvent() {
    previewOpenTimer_.stop();
    quickFade_.move(this, 0, style().hover);
    closeFade_.move(this, 0, style().hover);
    toolsFade_.move(this, 0, style().hover);
    hoveredTabClose_ = hoverTabArrow_ = -1;
    hoverQuickMore_ = false;
    updateTabHover(-1);
    updateQuickHover(-1);
    hoverCollapse_ = false;
    hoverQuickDrop_ = false;
    hoverSearch_ = false;
    setCursor(CursorShape::Arrow);
    update();
}

// ======================================================================
// RibbonCommandPalette —— 带输入框的命令搜索（PipeUI RibbonCommandSearch 的落地）
//
// 原来只是"把三页的项摊成一张列表"，没有输入框；现在顶部一行是真的搜索框：
// 键入即过滤（子串、忽略大小写）、上下键选、回车执行、Esc 关掉。
// 输入法不走 LineEdit 那套（这里只要子串过滤，不需要组字串），直接吃 charInput。
// ======================================================================

class RibbonCommandPalette : public Widget {
public:
    struct Row {
        int id = 0;
        std::string title;
        std::string pageTitle;
        std::string category;
        std::string shortcut;
        IconId icon = IconId::None;
        bool enabled = true;
        ImageRef bitmapIcon;
    };

    explicit RibbonCommandPalette(std::vector<Row> rows) : rows_(std::move(rows)) {
        setClipRadius(dp(6));
        // 输入框做成**实体控件**（LineEdit），不再自己攒按键 / 组字串。
        // 自绘那套只能收到"窗口已经翻译好的 charInput / composition"，一旦焦点、
        // IME 状态、光标闪烁有一处没接上，用户看到的就是"这个框打不进字"；
        // 实体控件把光标、选区、撤销、输入法全带上了，和普通输入框一模一样。
        edit_ = new LineEdit(this);
        bindLanguage(*this, [this] { edit_->setPlaceholder(nui::tr("ribbon.searchHint")); update(); });
        styleEdit();
        edit_->textChanged.connect([this](const std::string& t) {
            query_ = t;
            refilter();
        });
        edit_->returnPressed.connect([this] { activate(); });
        refilter();
    }

    void replaceRows(std::vector<Row> rows) {
        rows_ = std::move(rows);
        refilter();
        if (popupHost_) popupHost_->refitContent();
        else if (window()) window()->refreshTrackedPopups(this);
    }

    ~RibbonCommandPalette() override {
        // 顶层形态：监听挂在 PopupWindow 上，由 dismissed 回调在宿主销毁前摘除；
        // 宿主被 owner 直接 delete 时本对象作为子控件一起析构，此时绝不能再访问宿主窗口成员。
        if (keyToken_ >= 0 && keyWindow_ && !popupHost_) keyWindow_->removeKeyListener(keyToken_);
        keyToken_ = -1;
    }

    // 外观跟着功能区走：底板/边框全透明（底色由面板自己画），文字、光标取主题色
    void styleEdit() {
        if (!edit_) return;
        const RibbonStyle& s = style();
        LineEditStyle ls = resolveLineEdit(theme());
        ls.bg = Color(0, 0, 0, 0);
        ls.border = Color(0, 0, 0, 0);
        ls.borderFocus = Color(0, 0, 0, 0);
        ls.text = s.text;
        ls.placeholder = s.placeholder;
        ls.caret = s.tabIndicator;
        ls.fontPt = s.fontPt;
        ls.radius = 0;
        ls.padX = 2;
        ls.padY = 0;
        edit_->setStyle(ls);
        edit_->setInnerPadding(0);
        edit_->setCornerRadius(0);
    }

    // 键盘：焦点在输入框上，所以 ↑↓ / 回车得由窗口级监听先截走（按键只发给焦点控件，
    // 不会往父控件冒泡）。只认这三颗，别的原样交给输入框（打字、退格、左右、IME）。
    bool handleGlobalKey(int key) {
        if (key == Key_Return) {
            activate();
            return true;
        }
        if (key == Key_Up || key == Key_Down) {
            const int n = static_cast<int>(matched_.size());
            if (n > 0) {
                pointerCursor_ = false;
                rowFade_.clear(this);
                cursor_ = std::max(0, std::min(n - 1, cursor_ + (key == Key_Down ? 1 : -1)));
                if (cursor_ < scroll_) scroll_ = cursor_;
                if (cursor_ >= scroll_ + visibleRows()) scroll_ = cursor_ - visibleRows() + 1;
                update();
            }
            return true;
        }
        return false;
    }

    static RibbonCommandPalette* popupAt(Widget* owner, const Rect& anchorRect, std::vector<Row> rows) {
        if (!owner || !owner->window()) return nullptr;
        Window* w = owner->window();
        auto* p = new RibbonCommandPalette(std::move(rows));
        if (w->usesTopLevelPopups()) {
            const Rect ow = owner->windowRect();
            const Rect anchorLocal(anchorRect.x - ow.x, anchorRect.y - ow.y, anchorRect.w, anchorRect.h);
            PopupWindow* host = createTopLevelPanel(w, p, owner, anchorLocal, Placement::Below, 0, 8, 0,
                                                    true, true);
            if (!host) {
                delete p;
                return nullptr;
            }
            p->popupHost_ = host;
            p->layoutEdit();
            host->dismissed.connect(p->guard(), [p]() {
                if (p->keyToken_ >= 0 && p->keyWindow_) p->keyWindow_->removeKeyListener(p->keyToken_);
                p->keyToken_ = -1;
                p->keyWindow_ = nullptr;
            });
            host->show();
            if (p->edit_) p->edit_->setFocus();
            else p->setFocus();
            p->keyWindow_ = host;
            p->keyToken_ = host->addKeyListener([pp = p](int key, int) { return pp->handleGlobalKey(key); });
            return p;
        }
        const Size want = p->sizeHint();
        PlacementResult pr = placeOverlay(anchorRect, want, Size(w->width(), w->height()), Placement::Below, 0,
                                          p->dp(8));
        p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
        w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
        const Rect ow = owner->windowRect();
        const Rect anchorLocal(anchorRect.x - ow.x, anchorRect.y - ow.y, anchorRect.w, anchorRect.h);
        w->trackOverlayAnchor(p, owner, anchorLocal, [p, w](const Rect& ar) {
            const Size sz = p->sizeHint();
            const PlacementResult next =
                placeOverlay(ar, sz, Size(w->width(), w->height()), Placement::Below, 0, p->dp(8));
            p->setGeometry(Rect(next.pos.x, next.pos.y, sz.w, sz.h));
            p->layoutEdit();
        });
        p->layoutEdit();
        if (p->edit_) p->edit_->setFocus();
        else p->setFocus();
        // 焦点在输入框上时按键不再往父控件冒泡，所以在这里挂一条窗口级监听兜住 ↑↓ / 回车
        p->keyWindow_ = w;
        p->keyToken_ = w->addKeyListener([pp = p](int key, int) { return pp->handleGlobalKey(key); });
        return p;
    }

    void dismissSelf() {
        if (popupHost_) {
            if (popupHost_->guard().alive()) popupHost_->dismiss();
            return;
        }
        if (Window* w = window()) w->closeOverlay(this);
    }

    const RibbonStyle& style() const {
        if (styleDirty_) {
            styleDirty_ = false;
            style_ = resolveRibbon(theme(), RibbonDensity::Normal);
        }
        return style_;
    }
    void notifyStyleChanged() override {
        styleDirty_ = true;
        dirty_ = true;
        updateGeometry();
        update();
    }

    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(8); }
    bool focusGlow(FocusGlowSpec& out) const override {
        if (!isVisible() || !isEnabled()) return false;
        if (cursor_ < 0 || cursor_ >= static_cast<int>(matched_.size())) return false;
        if (cursor_ < scroll_) return false;
        const int rowH = dp(std::max(1, style().smallRowH + 2));
        if (cursor_ - scroll_ < 0 || cursor_ - scroll_ >= visibleRows()) return false;
        const Row& row = rows_[static_cast<size_t>(matched_[static_cast<size_t>(cursor_)])];
        if (!row.enabled) return false;
        const RibbonStyle& s = style();
        const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
        if (glow.a <= 0) return false;
        const Rect rr(padX(), searchRect().bottom() + dp(2) + (cursor_ - scroll_) * rowH,
                      std::max(0, width() - padX() * 2), rowH);
        if (rr.isEmpty()) return false;
        out.rect = rr;
        out.radius = 4;
        out.color = glow;
        out.strength = 0.45f;
        return true;
    }

    Size sizeHint() const override {
        recompute();
        return size_;
    }
    Size minimumSizeHint() const override { return sizeHint(); }

    void paint(Canvas& c) override {
        recompute();
        const RibbonStyle& s = style();
        const Rect all(0, 0, width(), height());
        const int radius = std::max(0, s.radius);
        // 弹层底板钩子：留空走库内默认两笔（popupBg → popupBorder），像素不变
        if (s.popupShape) {
            VisualState vs;
            vs.enabled = isEnabled();
            s.popupShape.call(c, all, vs);
        } else {
            if (s.popupBg.a > 0) c.fillRoundRect(all, radius, s.popupBg);
            if (s.popupBorder.a > 0)
                c.strokeRoundRect(all, radius, s.popupBorder, std::max(1, visualStroke(c, 1)));
        }

        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = s.fontPt;

        // 搜索框
        const Rect box = searchRect();
        if (s.chipBgHover.a > 0) c.fillRoundRect(box, 4, s.chipBgHover);
        const int iconPx = dp(std::max(1, s.popupIcon - 1));
        // 搜索图标以前用 groupTitle 那档灰，压在半透明底片上就"虚"了；提亮 + 加粗一档
        const Color fgIcon = s.searchIcon;
        {
            const int lw = std::max(dp(2), visualStroke(c, 2) + dp(1) / 2);
            const int b2 = std::min(box.h - dp(8), iconPx);
            const Rect lens(box.x + dp(6), box.y + (box.h - b2) / 2, std::max(dp(6), b2 - dp(2)),
                            std::max(dp(6), b2 - dp(2)));
            c.strokeEllipse(lens, fgIcon, lw);
            c.drawLine(Point(lens.right() - dp(1), lens.bottom() - dp(1)),
                       Point(lens.right() + dp(4), lens.bottom() + dp(4)), fgIcon, lw);
        }
        const int textX = box.x + dp(10) + iconPx;
        const Rect textR(textX, box.y, std::max(0, box.right() - dp(8) - textX), box.h);
        (void)textR;
        // 框里的文字/光标/组字串全交给实体 LineEdit（它是子控件，画在这一层之上），
        // 这里不再自己排字 —— 手写的那套和真输入框的光标位置、选中色、滚动永远差一点。
        layoutEdit();

        // 结果行
        const int rowH = dp(std::max(1, s.smallRowH + 2));
        const int first = scroll_;
        const int rowsFit = visibleRows();
        for (int i = 0; i < rowsFit; ++i) {
            const int idx = first + i;
            if (idx >= static_cast<int>(matched_.size())) break;
            const Row& r = rows_[static_cast<size_t>(matched_[static_cast<size_t>(idx)])];
            const Rect rr(padX(), searchRect().bottom() + dp(2) + i * rowH, std::max(0, width() - padX() * 2), rowH);
            const float fade = !pointerCursor_ && idx == cursor_ ? 1.f : rowFade_.level(idx + 1);
            if (fade > 0 && s.chipBgHover.a > 0) c.fillRoundRect(rr, 4, s.chipBgHover.withAlpha(int(fade * s.chipBgHover.a)));
            int left = rr.x + dp(6);
            if ((r.icon != IconId::None || static_cast<bool>(r.bitmapIcon)) && iconPx > 0) {
                if (r.bitmapIcon) {
                    const ImageRef draw = r.enabled ? r.bitmapIcon : grayscaleImage(r.bitmapIcon);
                    const Rect dst(left, rr.y + (rr.h - iconPx) / 2, iconPx, iconPx);
                    c.drawImage(draw, Rect(0, 0, draw->width, draw->height), dst, 1.f,
                                ImageQuality::Box);
                } else {
                    const PathRef g = iconPaintGeometry(r.icon, iconPx, std::max(1.f, iconPx / 10.f));
                    if (g) {
                        const Rect ib = g->bounds;
                        c.fillPath(g, Point(static_cast<float>(left),
                                            static_cast<float>(rr.y) + static_cast<float>(rr.h) / 2.f -
                                                (ib.y + static_cast<float>(ib.h) / 2.f)),
                                   r.enabled ? s.icon : s.textDisabled);
                    }
                }
                left += iconPx + dp(6);
            }
            c.setFont(f);
            c.drawText(Rect(left, rr.y, std::max(0, rr.right() - dp(90) - left), rr.h), r.title,
                       r.enabled ? s.text : s.textDisabled, AlignLeft | AlignVCenter | TextEllipsis | TextClip);
            c.drawText(Rect(rr.right() - dp(84), rr.y, dp(78), rr.h), r.pageTitle, s.groupTitle,
                       AlignRight | AlignVCenter | TextEllipsis | TextClip);
        }
        if (matched_.empty()) {
            c.setFont(f);
            c.drawText(Rect(padX(), searchRect().bottom() + dp(4), std::max(0, width() - padX() * 2), rowH),
                       nui::tr("ribbon.noMatch"), s.groupTitle, AlignLeft | AlignVCenter | TextClip);
        }
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        recompute();
        const int idx = rowAt(e.pos());
        if (idx >= 0) pointerCursor_ = true;
        rowFade_.move(this, idx + 1, {theme().motionFastMs, ease::outCubic()});
        if (idx >= 0 && idx != cursor_) {
            cursor_ = idx;
            update();
        }
        return false;
    }

    void leaveEvent() override {
        rowFade_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
    }

    bool mousePressEvent(MouseEvent& e) override {
        recompute();
        const int idx = rowAt(e.pos());
        if (idx >= 0) {
            cursor_ = idx;
            activate();
            e.accept();
            return true;
        }
        if (searchRect().contains(e.pos())) {
            // 点搜索区：焦点交给实体输入框（面板自己拿焦点的话按键就进不到框里）
            if (edit_) edit_->setFocus();
            else setFocus();
            e.accept();
            return true;
        }
        return false;
    }

    bool keyPressEvent(KeyEvent& e) override {
        const int k = e.key();
        if (k == Key_Escape) {
            dismissSelf();
            e.accept();
            return true;
        }
        if (k == Key_Return) {
            activate();
            e.accept();
            return true;
        }
        if (k == Key_Up || k == Key_Down) {
            const int n = static_cast<int>(matched_.size());
            if (n > 0) {
                pointerCursor_ = false;
                rowFade_.clear(this);
                cursor_ = std::max(0, std::min(n - 1, cursor_ + (k == Key_Down ? 1 : -1)));
                if (cursor_ < scroll_) scroll_ = cursor_;
                if (cursor_ >= scroll_ + visibleRows()) scroll_ = cursor_ - visibleRows() + 1;
                update();
            }
            e.accept();
            return true;
        }
        if (k == Key_Backspace) {
            if (!query_.empty()) {
                while (query_.size() > 1 && (static_cast<unsigned char>(query_.back()) & 0xC0) == 0x80)
                    query_.pop_back();
                query_.pop_back();
                refilter();
            }
            e.accept();
            return true;
        }
        return false;
    }

    bool charInputEvent(KeyEvent& e) override {
        // 兜底：焦点万一没有被 LineEdit 拿到（比如宿主自己 setFocus 到面板上），
        // 字符仍然能落到输入框里，不会出现"面板在、字进不去"。
        if (!edit_) return false;
        const std::string& t = e.text();
        if (t.empty()) return false;
        edit_->setText(edit_->text() + t);
        edit_->setCaret(edit_->text().size());
        e.accept();
        return true;
    }

    // 中文输入法由 LineEdit 自己处理（它实现了 compositionEvent / inputMethodRect）；
    // 面板只在焦点被抢走时做一个直通，避免组字串丢在这层。
    void compositionEvent(const std::string& preedit, bool commit) override {
        if (edit_) edit_->compositionEvent(preedit, commit);
    }

    // 输入法候选窗贴着输入框光标（面板自己不再算"文字画到哪了"）
    Rect inputMethodRect() const override {
        // LineEdit 给的就是窗口客户区坐标，直接用，不要再叠一次面板原点
        return edit_ ? edit_->inputMethodRect() : Rect();
    }

    std::function<void(int)> onChosen;

private:
    int padX() const { return dp(8); }
    int visibleRows() const { return 8; }
    Rect searchRect() const { return Rect(padX(), dp(8), std::max(0, width() - padX() * 2), dp(30)); }

    // 输入框铺在搜索框里、让开放大镜那一格；面板尺寸一变就跟着走
    void layoutEdit() {
        if (!edit_) return;
        const Rect box = searchRect();
        const int iconPx = dp(std::max(1, style().popupIcon - 1));
        const int left = box.x + dp(6) + iconPx + dp(8);
        const Rect er(left, box.y + dp(2), std::max(4, box.right() - dp(6) - left),
                      std::max(4, box.h - dp(4)));
        if (edit_->geometry() != er) edit_->setGeometry(er);
    }

    void resizeEvent(const Size& oldSize) override {
        (void)oldSize;
        layoutEdit();
    }

    void refilter() {
        matched_.clear();
        // 四路匹配 + 加权排序：标题整串 > 前缀 > 包含 > 快捷键整串 > id > 分组 > 快捷键包含 > 页名；
        // 同分保持原来的页/项顺序，避免每次输入都跳。
        std::vector<std::pair<int, int>> scored;   // {score, rowIndex}
        scored.reserve(rows_.size());
        const bool empty = RibbonCommandRegistry::foldForSearch(query_).empty();
        for (size_t i = 0; i < rows_.size(); ++i) {
            RibbonCommand probe;
            probe.id = rows_[i].id;
            probe.text = rows_[i].title;
            probe.category = rows_[i].category;
            probe.shortcut = rows_[i].shortcut;
            const int score = RibbonCommandRegistry::searchScore(probe, rows_[i].pageTitle, query_);
            if (score > 0) scored.push_back({score, static_cast<int>(i)});
        }
        if (!empty) {
            std::stable_sort(scored.begin(), scored.end(),
                             [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
                                 return a.first > b.first;
                             });
        }
        for (const auto& s : scored) matched_.push_back(s.second);
        pointerCursor_ = false;
        rowFade_.clear(this);
        cursor_ = 0;
        scroll_ = 0;
        dirty_ = true;
        updateGeometry();
        update();
    }

    int rowAt(const Point& p) const {
        const int rowH = dp(std::max(1, style().smallRowH + 2));
        const int top = searchRect().bottom() + dp(2);
        if (p.y < top) return -1;
        const int i = (p.y - top) / std::max(1, rowH) + scroll_;
        if (i < 0 || i >= static_cast<int>(matched_.size())) return -1;
        return i;
    }

    void activate() {
        if (matched_.empty()) return;
        const int i = std::max(0, std::min(static_cast<int>(matched_.size()) - 1, cursor_));
        const Row& r = rows_[static_cast<size_t>(matched_[static_cast<size_t>(i)])];
        if (!r.enabled) return;
        const int id = r.id;
        const auto deliver = onChosen;
        dismissSelf();
        if (deliver) deliver(id);
    }

    void recompute() const {
        if (!dirty_) return;
        dirty_ = false;
        const int rowH = dp(std::max(1, style().smallRowH + 2));
        const int rows = std::min(visibleRows(), std::max(1, static_cast<int>(matched_.size())));
        size_ = Size(dp(380), dp(8) + dp(30) + dp(4) + rows * rowH + dp(8));
    }

    std::vector<Row> rows_;
    std::vector<int> matched_;
    std::string query_;
    LineEdit* edit_ = nullptr;      // 实体输入框（面板的搜索框就是它）
    PopupWindow* popupHost_ = nullptr;
    int keyToken_ = -1;             // 窗口级按键监听（↑↓ / 回车）
    Window* keyWindow_ = nullptr;
    detail::ItemHover<int> rowFade_;
    bool pointerCursor_ = false;
    int cursor_ = 0;
    int scroll_ = 0;
    mutable bool dirty_ = true;
    mutable Size size_;
    mutable RibbonStyle style_;
    mutable bool styleDirty_ = true;
};

// 命令面板：把三页里所有项摊平，选中直接切页并执行
void RibbonBar::openCommandPalette() {
    const Rect sr = commandSearchRect();
    if (sr.isEmpty()) {
        // 页签行右端那一枚没显示（被 RibbonForm 收进标题栏了）：退到页签行右上角，
        // 至少不会"点了什么都不发生"。宿主想精确对齐自己的按钮，用 openCommandPaletteAt。
        const Rect wr = windowRect();
        openCommandPaletteAt(Rect(wr.w - dp(48), wr.y, dp(40), dp(28)));
        return;
    }
    const Rect wr = windowRect();
    openCommandPaletteAt(Rect(wr.x + sr.x, wr.y + sr.y, std::max(1, sr.w), std::max(1, sr.h)));
}

void RibbonBar::openCommandPaletteAt(const Rect& anchorInWindow) {
    auto collect = [this] {
        std::vector<RibbonCommandPalette::Row> rows;
        // 数据源只有一处：命令注册表（命令工厂）。页签按钮、勾选项、命令组按钮、快速访问栏
        // 里的命令都在添加入口自动登记过，所以"功能区里有、搜索搜不到"这件事不会再发生；
        // 顺序按「分组 → 名称」，和命令表一致（不是入表顺序）。
        // 以前是"遍历页签项 + 找不到再退回遍历"，那只是把漏登记的症状藏起来了。
        for (int id : registry_.sortedCommandIds()) {
            const RibbonCommand* cmd = registry_.find(id);
            if (!cmd || cmd->id == 0 || cmd->text.empty()) continue;
            if (!registry_.visibleForRole(*cmd)) continue;
            RibbonCommandPalette::Row r;
            r.id = cmd->id;
            r.title = cmd->text;
            // 右端那列：页签上有的显示页签，没有的（命令组按钮）显示它所在的分组
            const std::string pageName = pageTitleOfCommand(cmd->id);
            r.pageTitle = pageName.empty() ? cmd->category : pageName;
            r.category = cmd->category;
            r.shortcut = cmd->shortcut;
            r.icon = cmd->icon;
            r.bitmapIcon = cmd->bitmapIcon;
            r.enabled = cmd->enabled;
            rows.push_back(std::move(r));
        }
        return rows;
    };
    auto rows = collect();
    if (rows.empty()) return;
    if (anchorInWindow.isEmpty()) return;
    RibbonCommandPalette* palette =
        RibbonCommandPalette::popupAt(this, anchorInWindow, std::move(rows));
    if (!palette) return;
    palette->onChosen = [this, life = guard()](int id) {
        if (life.alive()) activateCommand(id);
    };
    commandsRefreshed.connect(palette->guard(), [palette, collect] { palette->replaceRows(collect()); });
}

// 命令搜索里选中一条命令：页签上摆着就跳页 + 激活那一项；
// 摆不着的（命令组按钮、纯注册进表里的命令）转成 commandActivated 交给宿主。
void RibbonBar::activateCommand(int id) {
    if (!registry_.canTrigger(id)) return;
    for (int i = 0; i < pageCount(); ++i) {
        RibbonPage* pg = page(i);
        if (!pg) continue;
        for (int k = 0; k < pg->itemCount(); ++k) {
            if (pg->itemIdByIndex(k) != id) continue;
            if (pg->itemTextByIndex(k).empty()) continue;   // 标签/空档不算同一条命令
            setCurrentIndex(i);
            pg->activateIndex(k);
            return;
        }
    }
    const auto life = guard();
    if (registry_.trigger(id) && life.alive()) commandActivated.emit(id);
}

std::string RibbonBar::pageTitleOfCommand(int id) const {
    if (id == 0) return std::string();
    for (int i = 0; i < pageCount(); ++i) {
        RibbonPage* pg = page(i);
        if (!pg) continue;
        for (int k = 0; k < pg->itemCount(); ++k) {
            if (pg->itemIdByIndex(k) != id) continue;
            if (pg->itemTextByIndex(k).empty()) continue;
            return pageTitle(i);
        }
    }
    return std::string();
}
std::vector<int> RibbonBar::matchingCommandIds(const std::string& query) const {
    struct Hit {
        int score = 0;
        int id = 0;
        int order = 0;
    };
    std::vector<Hit> hits;
    int order = 0;
    // 顺序与搜索面板、命令表一致：「分组 → 名称」。空查询（刚点开）看到的也是这个顺序，
    // 不是入表顺序 —— 后者是调用顺序，看着像随手排的。
    for (int id : registry_.sortedCommandIds()) {
        const RibbonCommand* cmd = registry_.find(id);
        if (!cmd || cmd->id == 0 || cmd->text.empty()) continue;
        if (!registry_.visibleForRole(*cmd)) continue;
        const int score =
            RibbonCommandRegistry::searchScore(*cmd, pageTitleOfCommand(cmd->id), query);
        if (score <= 0) continue;
        hits.push_back({score, cmd->id, order++});
    }
    const bool empty = RibbonCommandRegistry::foldForSearch(query).empty();
    if (!empty) {
        std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.order < b.order;
        });
    }
    std::vector<int> ids;
    ids.reserve(hits.size());
    for (const Hit& h : hits) ids.push_back(h.id);
    return ids;
}

void RibbonBar::moveCurrent(int dir) {
    const int n = pageCount();
    if (n == 0) return;
    int i = current_ < 0 ? 0 : current_;
    i = (i + dir + n) % n;
    setCurrentIndex(i);
}

bool RibbonBar::keyPressEvent(KeyEvent& e) {
    // 页签改名中：Esc 取消；Tab 先提交再把焦点让出去
    if (renameIndex_ >= 0) {
        if (e.key() == Key_Escape) {
            cancelPageRename();
            e.accept();
            return true;
        }
        if (e.key() == Key_Tab) commitPageRename();
    }
    // 键盘游走中：方向键在项网格里走，Enter/Space 触发，Esc 退出并还焦点
    if (keyboardNav_) {
        switch (e.key()) {
            case Key_Left:  moveKeyboardCursor(-1, 0); e.accept(); return true;
            case Key_Right: moveKeyboardCursor(1, 0);  e.accept(); return true;
            case Key_Up:    moveKeyboardCursor(0, -1); e.accept(); return true;
            case Key_Down:  moveKeyboardCursor(0, 1);  e.accept(); return true;
            case Key_Return:
            case Key_Space: activateKeyboardCursor(); e.accept(); return true;
            case Key_Escape:
                stopKeyboardNavigation(true);
                e.accept();
                return true;
            case Key_Tab:
                // Tab / Shift+Tab 退出游走，把 Tab 让给窗口做焦点转移
                stopKeyboardNavigation(false);
                return false;
            default: break;
        }
    }
    if (e.key() == Key_Tab && (e.modifiers() & (ShiftModifier | ControlModifier | AltModifier)) == 0) {
        startKeyboardNavigation();
        e.accept();
        return true;
    }
    // Alt 一下打开 / 关掉 KeyTip（PipeUI 是长按 130ms 或单击触发，这里取单击，
    // 少一个计时器、行为也更好预测）
    if (e.key() == 0x12 /* VK_MENU */) {
        if (!keyTipsEnabled_) return false;   // 宿主接管了 Alt（比如当了命令快捷键前缀）
        setFocusVisible(true);
        if (keyTips_) {
            setKeyTipsVisible(false);
        } else {
            armKeyTips();
        }
        e.accept();
        return true;
    }
    if (e.key() == Key_Escape) {
        if (keyTips_) {
            setKeyTipsVisible(false);
            e.accept();
            return true;
        }
        return false;
    }
    if (e.key() == Key_Left || e.key() == Key_Right) {
        setFocusVisible(true);   // 键盘进来的焦点要画环
        moveCurrent(e.key() == Key_Left ? -1 : 1);
        e.accept();
        return true;
    }
    if (e.key() == Key_Home || e.key() == Key_End) {
        setFocusVisible(true);
        setCurrentIndex(e.key() == Key_Home ? 0 : pageCount() - 1);
        e.accept();
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ 键盘游走

void RibbonBar::startKeyboardNavigation() {
    if (keyboardNav_) return;
    if (collapsed_) setCollapsed(false);   // 折叠着进来没有项可走
    RibbonPage* pg = page(current_);
    if (!pg) return;
    if (Window* w = window()) kbdReturnFocus_ = w->focusWidget();
    keyboardNav_ = true;
    setFocusVisible(true);
    setFocus();
    // 落在第一个可交互项；没有项就落在第一个折叠组
    if (!pg->keyboardCursor().valid()) pg->moveKeyboardCursor(1, 0);
    keyboardNavigationChanged.emit(true);
    update();
}

void RibbonBar::stopKeyboardNavigation(bool returnFocus) {
    if (!keyboardNav_) return;
    keyboardNav_ = false;
    if (RibbonPage* pg = page(current_)) pg->clearKeyboardCursor();
    Widget* back = kbdReturnFocus_;
    kbdReturnFocus_ = nullptr;
    if (returnFocus && back && back != this) {
        if (Window* w = window()) w->setFocusWidget(back);
    }
    keyboardNavigationChanged.emit(false);
    update();
}

bool RibbonBar::moveKeyboardCursor(int dx, int dy) {
    if (!keyboardNav_) return false;
    RibbonPage* pg = page(current_);
    return pg ? pg->moveKeyboardCursor(dx, dy) : false;
}

bool RibbonBar::activateKeyboardCursor() {
    if (!keyboardNav_) return false;
    RibbonPage* pg = page(current_);
    return pg ? pg->activateKeyboardCursor() : false;
}

RibbonPage::Cursor RibbonBar::keyboardCursor() const {
    const RibbonPage* pg = page(current_);
    return pg ? pg->keyboardCursor() : RibbonPage::Cursor();
}

void RibbonBar::focusInEvent() { update(); }

// KeyTip：键入的字符往序列上接，匹配到唯一一项就执行，多个候选继续收窄
bool RibbonBar::feedKeyTipChar(const std::string& text) {
    if (!keyTips_) return false;
    std::string t = text;
    if (t.empty()) return false;
    for (char& ch : t) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    keyTipSeq_ += t;
    RibbonPage* pg = page(current_);
    if (!pg) return false;
    const int idx = pg->itemByKeyTipSequence(keyTipSeq_);
    if (idx >= 0) {
        const int id = pg->itemIdByIndex(idx);
        setKeyTipsVisible(false);
        keyTipActivated.emit(id);
        pg->activateIndex(idx);
        return true;
    }
    if (idx == -1) keyTipSeq_.clear();   // 没匹配：清掉重来
    pushKeyTipState();                   // 序列变了：徽标要按前缀收窄
    update();
    return true;
}

bool RibbonBar::charInputEvent(KeyEvent& e) {
    if (!feedKeyTipChar(e.text())) return false;
    e.accept();
    return true;
}

void RibbonBar::focusOutEvent() {
    // 焦点被别人拿走（鼠标点了别处 / Tab 走人）：游走状态跟着结束，别再画环
    if (keyboardNav_) {
        keyboardNav_ = false;
        if (RibbonPage* pg = page(current_)) pg->clearKeyboardCursor();
        kbdReturnFocus_ = nullptr;
        keyboardNavigationChanged.emit(false);
    }
    update();
}

// ======================================================================
// KeyTip / 快速访问自定义 / 布局导出导入
// ======================================================================

void RibbonBar::setKeyTipDelay(int ms) {
    keyTipDelayMs_ = std::max(0, ms);
}

// Alt 只按下、还没到延迟时间就弹徽标，会把宿主的 Alt+X 前缀键吞掉（X 还没到，
// 徽标已经开了）。这里改成：按下先记一枚一次性定时器，其它键一到就取消；
// 定时器到点时再检查一次"还该不该弹"。
void RibbonBar::armKeyTips() {
    keyTipTimer_.stop();
    if (keyTipDelayMs_ <= 0) {
        setKeyTipsVisible(true);
        return;
    }
    keyTipTimer_.start(keyTipDelayMs_, [this]() {
        if (!keyTipsEnabled_ || keyTips_ || !isVisible()) return;
        setKeyTipsVisible(true);
    });
}

void RibbonBar::cancelKeyTipTimer() {
    keyTipTimer_.stop();
}

void RibbonBar::setKeyTipsVisible(bool on) {
    cancelKeyTipTimer();
    if (keyTips_ == on) return;
    keyTips_ = on;
    if (!on) keyTipSeq_.clear();
    // 徽标开着的时候挂一枚"窗口任意按下"监听：点到别处（别的控件、标题栏、空白）
    // 就自己收起来。RibbonBar 只能收到自己矩形内的按下，收不到别人的。
    if (on) {
        if (pressListener_ == 0) {
            if (Window* w = window())
                pressListener_ = w->addPressListener([this](const Point&) { setKeyTipsVisible(false); });
        }
    } else if (pressListener_ != 0) {
        if (Window* w = window()) w->removePressListener(pressListener_);
        pressListener_ = 0;
    }
    pushKeyTipState();
    update();
    keyTipsVisibleChanged.emit(keyTips_);
}

int RibbonBar::keyTipCount() const {
    const RibbonPage* pg = page(current_);
    if (!pg) return 0;
    int n = 0;
    for (int i = 0; i < pg->itemCount(); ++i) {
        if (!pg->keyTipOfItem(i).empty()) ++n;
    }
    return n;
}

std::string RibbonBar::keyTipForCommand(int id) const {
    const RibbonPage* pg = page(current_);
    if (!pg) return std::string();
    for (int i = 0; i < pg->itemCount(); ++i) {
        if (pg->itemIdByIndex(i) == id) return pg->keyTipOfItem(i);
    }
    return std::string();
}

// 徽标不该由 RibbonBar 画：RibbonPage 是它的子控件，父控件先画、子控件后画，
// 父控件画上去的徽标一定会被页面盖掉。所以这里只把状态推给页面，让页面自己收尾。
void RibbonBar::pushKeyTipState() {
    for (int i = 0; i < pageCount(); ++i) {
        if (RibbonPage* pg = page(i)) pg->setKeyTipBadges(keyTips_ && !collapsed_, keyTipSeq_);
    }
}

// 唯一命令注册入口。页签按钮 / 勾选项 / 命令组按钮的添加入口内部都落到
// RibbonCommandRegistry::addIfAbsent，宿主调这里可以做两件事：
//   · 给已经排进界面的命令补元数据（此时条目已存在，不覆盖 → 返回 false，
//     用 commands().setShortcut / setCategory 之类改）；
//   · 先登一条只有名字和图标的命令（快捷键、分组一起给），后面简写的 addXxx 不会冲掉它。
bool RibbonBar::registerCommand(int id, const std::string& text, IconId icon,
                                const std::string& tooltip, const std::string& shortcut,
                                const std::string& category) {
    if (id == 0 || text.empty()) return false;
    if (!registry_.contains(id)) {
        if (!registry_.addIfAbsent(id, text, icon, tooltip)) return false;
        RibbonCommand* cmd = registry_.find(id);
        if (cmd) {
            cmd->shortcut = shortcut;
            cmd->category = category;
        }
        registry_.touch();   // 宿主显式登记：让页 / QAT / 搜索都看到它
        return true;
    }
    // 已登记：只补"原来空着"的字段。用后到的补丁去覆盖已有元数据，
    // 会把宿主写好的快捷键 / 分组冲掉 —— 那正是"注册不重复"要防的事。
    RibbonCommand* cmd = registry_.find(id);
    if (!cmd) return false;
    bool touched = false;
    if (cmd->shortcut.empty() && !shortcut.empty()) {
        cmd->shortcut = shortcut;
        touched = true;
    }
    if (cmd->category.empty() && !category.empty()) {
        cmd->category = category;
        touched = true;
    }
    if (cmd->icon == IconId::None && icon != IconId::None) {
        cmd->icon = icon;
        touched = true;
    }
    if (cmd->text.empty()) {
        cmd->text = text;
        touched = true;
    }
    if (touched) registry_.touch();
    return false;
}

void RibbonBar::refreshCommands() {
    for (int i = 0; i < pageCount(); ++i) {
        if (RibbonPage* pg = page(i)) pg->refreshCommands();
    }
    // 快速访问栏的名字/图标也来自同一份命令注册表：以前加项时把 tooltip 当名字存进去，
    // 于是"下拉清单里叫'矩形'、加进快速访问栏叫'绘制矩形'"这种两套数据源的分叉就出现了。
    // 现在 QAT 数据是 RibbonQuickAccessModel，按 id 拉回 text/icon 交给它自己发 changed，
    // 共用同一份模型的独立 RibbonQuickAccessBar 也会跟着变。
    quick_->syncFromRegistry(registry_);
    update();
    commandsRefreshed.emit();
}

// QAT 的「▾」：自定义快速访问栏 —— 注册表里的每条命令都能勾进 / 勾出
void RibbonBar::openQuickCustomize() {
    const Rect dr = quickAccessDropRect();
    if (dr.isEmpty()) return;
    const Rect wr = windowRect();
    openQuickCustomizeAt(Rect(wr.x + dr.x, wr.y + dr.y, dr.w, dr.h));
}

void RibbonBar::openQuickCustomizeAt(const Rect& anchorInWindow) {
    // 候选清单只来自命令工厂（注册表）：页签按钮 / 勾选项 / 命令组按钮 / 快速访问栏
    // 的命令在各自的添加入口都已登记，所以这里不需要（也不该有）"退回遍历页签"。
    // 回退会把漏登记的症状藏起来，等换一份布局又在别处冒出来。
    struct Cand {
        int id = 0;
        std::string label;
        IconId icon = IconId::None;
    };
    std::vector<Cand> cands;
    auto addCand = [&cands](int id, const std::string& label, IconId icon) {
        for (const Cand& e : cands)
            if (e.id == id) return;
        cands.push_back({id, label, icon});
    };
    // 「▾」清单的排法：**已经在 QAT 里的条目顶在最前**（按栏里的顺序，一眼看到勾着哪些、
    // 想撤掉直接点），其余命令按名称排。勾选只改勾选框，行不跳位置。
    if (quick_) {
        for (int i = 0; i < quick_->displayCount(); ++i) {
            const RibbonQuickAccessModel::Item& it = quick_->displayItem(i);
            addCand(it.id, it.tooltip, it.icon);
        }
    }
    for (int id : registry_.sortedCommandIds()) {
        const RibbonCommand* cmd = registry_.find(id);
        if (!cmd || cmd->id == 0) continue;
        if (!registry_.visibleForRole(*cmd)) continue;
        addCand(cmd->id, cmd->text.empty() ? cmd->tooltip : cmd->text, cmd->icon);
    }

    std::vector<MenuItem> items;
    if (cands.empty()) {
        MenuItem m;
        m.labelKey = "ribbon.empty";
        m.label = nui::tr(m.labelKey);
        m.enabled = false;
        items.push_back(m);
    } else {
        for (const Cand& c : cands) {
            MenuItem m;
            m.label = c.label.empty() ? nui::tr("ribbon.unnamed") : c.label;
            m.id = c.id;
            m.icon = c.icon;   // 没图标就留 None：整列会统一让位，文字照样对齐
            m.checked = quickIndexById(c.id) >= 0;
            items.push_back(std::move(m));
        }
        MenuItem sep;
        sep.separator = true;
        items.push_back(sep);
        MenuItem reset;
        reset.labelKey = "ribbon.clearQuick";
        reset.label = nui::tr(reset.labelKey);
        reset.id = -1;
        reset.showCheck = false;   // 这是一条动作，不是一个开关：不摆勾选框
        items.push_back(reset);
    }
    if (anchorInWindow.isEmpty()) return;
    Menu* m = Menu::popupAt(this, anchorInWindow, items, Placement::Below);
    if (!m) return;
    m->setCheckable(true);   // 每一行都摆勾选框：没加进 QAT 的也要看得见"可以勾"
    // 勾一项就收面板太难受：清单保持打开、边勾边生效，关面板交给点外面 / Esc。
    m->setKeepOpenOnCheck(true);
    m->triggered.connect([this, cands](int id) {
        if (id == -1) {
            clearQuickAccess();
            return;
        }
        const bool in = quickIndexById(id) >= 0;
        if (in) removeQuickAccess(id);
        else {
            // 名字/图标取候选清单里的那一份（清单里叫"矩形"，栏里就得叫"矩形"）。
            // 以前只查注册表：注册表空时勾进来是一条没有名字、没有图标的空条目。
            std::string label;
            IconId icon = IconId::None;
            for (const Cand& c : cands) {
                if (c.id != id) continue;
                label = c.label;
                icon = c.icon;
                break;
            }
            if (label.empty()) {
                if (const RibbonCommand* c = registry_.find(id))
                    label = c->text.empty() ? c->tooltip : c->text;
            }
            addQuickAccess(id, icon, label);
        }
        quickAccessToggled.emit(id, !in);
    });
}

// QAT 溢出「⋯」：把收进去的那几项列出来
void RibbonBar::openQuickOverflow() {
    std::vector<MenuItem> items;
    const int vis = visibleQuickCount();
    for (int i = vis; i < quick_->displayCount(); ++i) {
        MenuItem m;
        m.label = quick_->displayItem(i).tooltip.empty() ? nui::tr("ribbon.item")
                                                                : quick_->displayItem(i).tooltip;
        m.id = quick_->displayItem(i).id;
        m.enabled = quick_->displayItem(i).enabled;
        items.push_back(std::move(m));
    }
    if (items.empty()) return;
    const Rect orr = quickOverflowRect();
    const Rect wr = windowRect();
    Menu* m = Menu::popupAt(this, Rect(wr.x + orr.x, wr.y + orr.y, orr.w, orr.h), items, Placement::Below);
    if (!m) return;
    m->triggered.connect(guard(), [this](int id) { activateQuickAccess(id); });
}

// ---- 布局导出 / 导入 ----
//
// 行格式（故意做成人类可读，PipeUI 那边是 JSON，这里不引 JSON 依赖）：
//   ribbon 1
//   page "开始" id="page1" icon=grid
//   group "文件"
//   item 1 large text="新建" icon=new-symbol checked=0 enabled=0 check=0
// 导入时按序重建：页 → 组 → 项。id 保留，所以外部信号不受影响。
std::string RibbonBar::exportLayout() const {
    std::string out = "ribbon 1\n";
    for (int p = 0; p < pageCount(); ++p) {
        const RibbonPage* pg = tabs_[static_cast<size_t>(p)].page;
        out += "page \"" + tabs_[static_cast<size_t>(p)].title + "\" id=\"" +
               tabs_[static_cast<size_t>(p)].id + "\" icon=" +
               std::string(iconName(tabs_[static_cast<size_t>(p)].icon)) + "\n";
        if (!pg) continue;
        for (int g = 0; g < pg->groupCount(); ++g) {
            out += "group \"" + pg->groupTitle(g) + "\"\n";
            for (int i = 0; i < pg->itemCount(); ++i) {
                if (pg->itemGroupOf(i) != g) continue;
                const std::string line = pg->exportItem(i);
                if (!line.empty()) out += line + "\n";
            }
        }
    }
    return out;
}

namespace {

std::string readQuoted(const std::string& s, size_t& i) {
    while (i < s.size() && s[i] != '"') ++i;
    if (i >= s.size()) return std::string();
    ++i;
    std::string out;
    while (i < s.size() && s[i] != '"') out.push_back(s[i++]);
    if (i < s.size()) ++i;
    return out;
}

int readIntField(const std::string& s, const std::string& key, int fallback) {
    const size_t p = s.find(key + "=");
    if (p == std::string::npos) return fallback;
    size_t i = p + key.size() + 1;
    int v = 0;
    bool any = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i] - '0');
        ++i;
        any = true;
    }
    return any ? v : fallback;
}

std::string readTextField(const std::string& s, const std::string& key) {
    const size_t p = s.find(key + "=\"");
    if (p == std::string::npos) return std::string();
    size_t i = p + key.size() + 1;
    return readQuoted(s, i);
}

std::string readWordField(const std::string& s, const std::string& key) {
    const size_t p = s.find(key + "=");
    if (p == std::string::npos) return std::string();
    size_t i = p + key.size() + 1;
    std::string out;
    while (i < s.size() && s[i] != ' ' && s[i] != '\n') out.push_back(s[i++]);
    return out;
}

} // namespace

bool RibbonBar::importLayout(const std::string& text) {
    if (text.rfind("ribbon", 0) != 0) return false;

    // 先拆成行
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char ch : text) {
            if (ch == '\n') {
                if (!cur.empty()) lines.push_back(cur);
                cur.clear();
            } else if (ch != '\r') {
                cur.push_back(ch);
            }
        }
        if (!cur.empty()) lines.push_back(cur);
    }

    const int keepIndex = current_;
    while (pageCount() > 0) {
        RibbonPage* p = page(pageCount() - 1);
        removePage(pageCount() - 1);
        delete p;
    }
    // 隐藏表里的页也一起清掉：导入是"换一份布局"，旧页留着会和新页抢同一个 id
    for (HiddenTab& h : hidden_) {
        if (!h.page) continue;
        releaseChild(h.page);
        h.page->setParent(nullptr);
        delete h.page;
    }
    hidden_.clear();
    RibbonPage* pg = nullptr;
    int group = -1;
    for (const std::string& line : lines) {
        if (line.rfind("page ", 0) == 0) {
            size_t i = 5;
            const std::string title = readQuoted(line, i);
            const std::string pid = readTextField(line, "id");
            const std::string ic = readWordField(line, "icon");
            pg = insertPageWithId(pageCount(), pid, title, iconFromName(ic));
            group = -1;
            continue;
        }
        if (!pg) continue;
        if (line.rfind("group ", 0) == 0) {
            size_t i = 6;
            group = pg->addGroup(readQuoted(line, i));
            continue;
        }
        if (line.rfind("item ", 0) != 0 || group < 0) continue;
        size_t i = 5;
        int id = 0;
        while (i < line.size() && line[i] >= '0' && line[i] <= '9') id = id * 10 + (line[i++] - '0');
        // 档位
        while (i < line.size() && line[i] == ' ') ++i;
        size_t k = i;
        while (k < line.size() && line[k] != ' ') ++k;
        const std::string kind = line.substr(i, k - i);
        const std::string label = readTextField(line, "text");
        const IconId icon = iconFromName(readWordField(line, "icon"));
        const bool checked = readIntField(line, "checked", 0) != 0;
        const bool enabled = readIntField(line, "enabled", 1) != 0;
        const bool check = readIntField(line, "check", 0) != 0;
        int idx = -1;
        if (kind == "separator") idx = pg->addSeparator(group);
        else if (kind == "large") idx = pg->addLargeButton(group, id, label, icon);
        else if (kind == "largeToggle") idx = pg->addLargeToggle(group, id, label, icon);
        else if (kind == "medium") idx = pg->addMediumButton(group, id, label, icon);
        else if (kind == "mediumToggle") idx = pg->addMediumToggle(group, id, label, icon);
        else if (kind == "small") idx = pg->addSmallButton(group, id, label, icon);
        else if (kind == "smallToggle") idx = pg->addSmallToggle(group, id, label, icon);
        if (idx < 0) continue;
        pg->setItemChecked(id, checked);
        pg->setItemEnabled(id, enabled);
        if (check) pg->setItemCheckBox(id, true);
    }
    current_ = std::max(0, std::min(keepIndex, pageCount() - 1));
    snapTabAnim();
    layoutPages();
    updateGeometry();
    update();
    layoutImported.emit();
    return pageCount() > 0;
}

// ------------------------------------------------------------------ 布局覆盖（R5）

RibbonLayout RibbonBar::exportLayoutModel() const {
    RibbonLayout L;
    L.version = layoutVersion_;
    L.baseVersion = layoutVersion_;
    for (int i = 0; i < pageCount(); ++i) {
        RibbonLayoutPage lp;
        lp.id = pageId(i);
        lp.title = pageTitle(i);
        lp.visible = true;
        if (RibbonPage* pg = page(i)) {
            for (int g = 0; g < pg->groupCount(); ++g) {
                lp.groupTitles.push_back(pg->groupTitle(g));
                RibbonLayoutGroup lg;
                lg.id = pg->groupId(g);
                lg.title = pg->groupTitle(g);
                lg.visible = pg->groupVisible(g);
                for (int k = 0; k < pg->itemCountInGroup(g); ++k) {
                    int idx = -1;
                    int seen = 0;
                    for (int i2 = 0; i2 < pg->itemCount(); ++i2) {
                        if (pg->itemGroupOf(i2) != g) continue;
                        if (seen++ == k) {
                            idx = i2;
                            break;
                        }
                    }
                    if (idx < 0) continue;
                    const int iid = pg->itemIdByIndex(idx);
                    RibbonLayoutItem li;
                    li.key = pg->itemKey(idx);
                    li.visible = !pg->isItemHidden(iid);
                    li.size = static_cast<int>(pg->itemSize(iid));
                    lg.items.push_back(std::move(li));
                }
                lp.groups.push_back(std::move(lg));
            }
        }
        L.pages.push_back(std::move(lp));
    }
    for (const std::string& id : hiddenPageIds()) {
        RibbonLayoutPage lp;
        lp.id = id;
        lp.title = hiddenPageTitle(id);
        lp.visible = false;
        L.pages.push_back(std::move(lp));
    }
    return L;
}

bool RibbonBar::applyLayout(const RibbonLayout& layout) {
    // 第一次应用覆盖前，把"现在这个样子"记成默认基线，resetLayout 才有地方回
    if (!hasDefaultLayout_) {
        defaultLayout_ = exportLayoutModel();
        defaultLayout_.baseVersion = layoutVersion_;
        defaultLayout_.version = layoutVersion_;
        hasDefaultLayout_ = true;
    }
    bool changed = false;

    // 1) 隐藏：布局里 visible=false 且当前还在页签上的，关掉（页对象进隐藏表）
    for (const RibbonLayoutPage& lp : layout.pages) {
        if (lp.visible) continue;
        const int idx = pageIndexById(lp.id);
        if (idx >= 0 && pageCount() > 1) {
            // 布局里的隐藏是用户显式意图，不受页签"可关闭"标记限制
            const bool wasClosable = pageClosable(idx);
            if (!wasClosable) setPageClosable(idx, true);
            const bool ok = closePage(idx);
            if (ok) {
                if (!wasClosable && !hidden_.empty()) hidden_.back().closable = false;
                changed = true;
            } else if (!wasClosable) {
                setPageClosable(idx, false);
            }
        }
    }
    // 2) 顺序 + 标题 + 恢复隐藏页
    int target = 0;
    for (const RibbonLayoutPage& lp : layout.pages) {
        if (!lp.visible) continue;
        int idx = pageIndexById(lp.id);
        if (idx < 0) {
            if (!restorePage(lp.id)) {
                // 布局里有、本版本从来没这页 → 建出来（自定义对话框的「新建页」）。
                // 以前这里直接跳过，所以新建的页永远落不到功能区上。
                if (lp.id.empty()) continue;
                if (!addPageWithId(lp.id, lp.title.empty() ? lp.id : lp.title)) continue;
                idx = pageIndexById(lp.id);
                if (idx < 0) continue;
                changed = true;
            } else {
                idx = pageIndexById(lp.id);
                if (idx < 0) continue;
                changed = true;
            }
        }
        if (idx != target) {
            if (movePage(idx, target)) changed = true;
        }
        if (!lp.title.empty() && pageTitle(target) != lp.title) {
            if (renamePage(target, lp.title)) changed = true;
        }
        ++target;
    }

    // 2.5) 组级 / 项级：顺序、隐藏、尺寸
    for (const RibbonLayoutPage& lp : layout.pages) {
        if (!lp.visible || lp.groups.empty()) continue;
        const int pi = pageIndexById(lp.id);
        if (pi < 0) continue;
        RibbonPage* pg = page(pi);
        if (!pg) continue;
        for (size_t gi = 0; gi < lp.groups.size(); ++gi) {
            const RibbonLayoutGroup& lg = lp.groups[gi];
            int cur = pg->groupIndexById(lg.id);
            if (cur < 0) {
                // 没有稳定 id 的旧布局按标题兜底
                for (int g = 0; g < pg->groupCount(); ++g) {
                    if (pg->groupTitle(g) == lg.title) {
                        cur = g;
                        break;
                    }
                }
            }
            if (cur < 0) {
                // 布局里有、页上没这组 → 建出来（自定义对话框的「新建组」）
                cur = pg->addGroupWithId(lg.id, lg.title.empty() ? nui::tr("ribbon.newGroup") : lg.title);
                if (cur < 0) continue;
                changed = true;
            }
            if (cur != static_cast<int>(gi)) {
                if (pg->moveGroup(cur, static_cast<int>(gi))) changed = true;
            }
            if (pg->groupVisible(static_cast<int>(gi)) != lg.visible) {
                pg->setGroupVisible(static_cast<int>(gi), lg.visible);
                changed = true;
            }
            for (const RibbonLayoutItem& li : lg.items) {
                int idx = -1;
                for (int k = 0; k < pg->itemCount(); ++k) {
                    if (pg->itemKey(k) == li.key) {
                        idx = k;
                        break;
                    }
                }
                if (idx < 0) {
                    // 布局里有、页上还没有这条命令 → 按布局补进这个组（新建组之后勾命令走这里）。
                    // 轻量项（label:/spacer:）没法凭空造，跳过。
                    int cid = 0;
                    for (char ch : li.key) {
                        if (ch < '0' || ch > '9') break;
                        cid = cid * 10 + (ch - '0');
                    }
                    if (cid <= 0) continue;
                    const int want = li.size < 0 ? 1 : std::min(2, std::max(0, li.size));
                    idx = pg->addCommand(static_cast<int>(gi), cid, static_cast<RibbonPage::ItemSize>(want));
                    if (idx < 0) continue;
                    changed = true;
                }
                const int iid = pg->itemIdByIndex(idx);
                if (pg->isItemHidden(iid) == li.visible) {
                    pg->setItemHidden(iid, !li.visible);
                    changed = true;
                }
                if (li.size >= 0 && static_cast<int>(pg->itemSize(iid)) != li.size) {
                    pg->setItemSize(iid, static_cast<RibbonPage::ItemSize>(std::min(2, std::max(0, li.size))));
                    changed = true;
                }
            }
            std::vector<std::string> order;
            order.reserve(lg.items.size());
            for (const RibbonLayoutItem& li : lg.items) order.push_back(li.key);
            if (pg->applyItemOrder(static_cast<int>(gi), order)) changed = true;
        }
    }

    // 3) 版本迁移：注册表里有、页面上没有的命令 → 「新命令」组
    const bool migrate = layout.baseVersion < layoutVersion_ || layout.baseVersion == 0;
    if (migrate && pageCount() > 0) {
        std::set<int> present;
        for (int i = 0; i < pageCount(); ++i) {
            RibbonPage* pg = page(i);
            if (!pg) continue;
            for (int k = 0; k < pg->itemCount(); ++k) present.insert(pg->itemIdByIndex(k));
        }
        std::vector<int> fresh;
        for (int id : registry_.sortedCommandIds()) {
            const RibbonCommand* c = registry_.find(id);
            if (!c || present.count(c->id)) continue;
            if (!registry_.visibleForRole(*c)) continue;
            fresh.push_back(c->id);
        }
        if (!fresh.empty()) {
            RibbonPage* host = page(pageCount() - 1);
            if (host) {
                int g = -1;
                for (int i = 0; i < host->groupCount(); ++i) {
                    if (host->groupTitle(i) == newGroupTitle_) {
                        g = i;
                        break;
                    }
                }
                if (g < 0) g = host->addGroup(newGroupTitle_);
                for (int id : fresh) host->addCommand(g, id, RibbonPage::ItemSize::Medium);
                changed = true;
            }
        }
    }
    if (changed) {
        updateGeometry();
        update();
        layoutOverrideChanged.emit(true);
    }
    return changed;
}

std::string RibbonBar::layoutToJson(const RibbonLayout& layout) const {
    JsonValue root = JsonValue::object();
    root.set("version", JsonValue(layout.version));
    root.set("baseVersion", JsonValue(layout.baseVersion));
    JsonValue pages = JsonValue::array();
    for (const RibbonLayoutPage& lp : layout.pages) {
        JsonValue p = JsonValue::object();
        p.set("id", JsonValue(lp.id));
        p.set("title", JsonValue(lp.title));
        p.set("visible", JsonValue(lp.visible));
        JsonValue groups = JsonValue::array();
        for (const RibbonLayoutGroup& lg : lp.groups) {
            JsonValue g = JsonValue::object();
            g.set("id", JsonValue(lg.id));
            g.set("title", JsonValue(lg.title.empty() ? lg.id : lg.title));
            g.set("visible", JsonValue(lg.visible));
            JsonValue items = JsonValue::array();
            for (const RibbonLayoutItem& li : lg.items) {
                JsonValue it = JsonValue::object();
                it.set("key", JsonValue(li.key));
                it.set("visible", JsonValue(li.visible));
                it.set("size", JsonValue(li.size));
                items.push(std::move(it));
            }
            g.set("items", std::move(items));
            groups.push(std::move(g));
        }
        p.set("groups", std::move(groups));
        pages.push(std::move(p));
    }
    root.set("pages", std::move(pages));
    return root.dump(2);
}

RibbonLayout RibbonBar::layoutFromJson(const std::string& text) const {
    RibbonLayout layout;
    std::string err;
    const JsonValue root = JsonValue::parse(text, &err);
    if (!err.empty() || !root.isObject()) return layout;
    layout.version = root["version"].asInt(0);
    layout.baseVersion = root["baseVersion"].asInt(0);
    const JsonValue& pages = root["pages"];
    for (size_t i = 0; i < pages.size(); ++i) {
        const JsonValue& p = pages.at(i);
        if (!p.isObject()) continue;
        RibbonLayoutPage lp;
        lp.id = p["id"].asString();
        if (lp.id.empty()) continue;
        lp.title = p["title"].asString();
        lp.visible = p["visible"].asBool(true);
        const JsonValue& groups = p["groups"];
        for (size_t g = 0; g < groups.size(); ++g) {
            const JsonValue& gj = groups.at(g);
            RibbonLayoutGroup lg;
            if (gj.isString()) {                 // 旧格式：只有标题
                lg.title = gj.asString();
                if (lg.title.empty()) continue;
                lp.groupTitles.push_back(lg.title);
                lg.visible = true;
                lp.groups.push_back(std::move(lg));
                continue;
            }
            if (!gj.isObject()) continue;
            lg.id = gj["id"].asString();
            lg.title = gj["title"].asString();
            lg.visible = gj["visible"].asBool(true);
            if (lg.title.empty()) lg.title = lg.id;
            if (!lg.title.empty()) lp.groupTitles.push_back(lg.title);
            const JsonValue& items = gj["items"];
            for (size_t k = 0; k < items.size(); ++k) {
                const JsonValue& ij = items.at(k);
                if (!ij.isObject()) continue;
                RibbonLayoutItem li;
                li.key = ij["key"].asString();
                if (li.key.empty()) continue;
                li.visible = ij["visible"].asBool(true);
                li.size = ij["size"].asInt(-1);
                lg.items.push_back(std::move(li));
            }
            lp.groups.push_back(std::move(lg));
        }
        layout.pages.push_back(std::move(lp));
    }
    return layout;
}

void RibbonBar::setCustomizeMode(bool on) {
    if (customizeMode_ == on) return;
    customizeMode_ = on;
    for (int i = 0; i < pageCount(); ++i) {
        if (RibbonPage* p = page(i)) p->setCustomizeMode(on);
    }
    for (HiddenTab& h : hidden_) {
        if (h.page) h.page->setCustomizeMode(on);
    }
    if (on) stopKeyboardNavigation(false);
    update();
    customizeModeChanged.emit(on);
}

bool RibbonBar::applyLayoutJson(const std::string& text) {
    std::string err;
    if (!JsonValue::parse(text, &err).isObject() || !err.empty()) return false;
    return applyLayout(layoutFromJson(text));
}

void RibbonBar::markDefaultLayout() {
    defaultLayout_ = exportLayoutModel();
    defaultLayout_.baseVersion = layoutVersion_;
    defaultLayout_.version = layoutVersion_;
    hasDefaultLayout_ = true;
}

bool RibbonBar::resetLayout() {
    if (!hasDefaultLayout_) return false;
    RibbonLayout base = defaultLayout_;
    base.baseVersion = base.version;   // 复位不是升级，别触发「新命令」迁移
    return applyLayout(base);
}

RibbonLayout RibbonBar::defaultLayoutModel() const {
    if (!hasDefaultLayout_) return RibbonLayout();
    RibbonLayout base = defaultLayout_;
    base.baseVersion = base.version;
    return base;
}

bool RibbonBar::resetPage(const std::string& id) {
    if (!hasDefaultLayout_ || id.empty()) return false;
    int d = -1;
    for (size_t i = 0; i < defaultLayout_.pages.size(); ++i) {
        if (defaultLayout_.pages[i].id == id) {
            d = static_cast<int>(i);
            break;
        }
    }
    if (d < 0) return false;
    const RibbonLayoutPage& want = defaultLayout_.pages[static_cast<size_t>(d)];
    bool changed = false;
    int idx = pageIndexById(id);
    if (!want.visible) {
        if (idx >= 0 && pageCount() > 1) {
            const bool wasClosable = pageClosable(idx);
            if (!wasClosable) setPageClosable(idx, true);
            if (closePage(idx)) {
                if (!wasClosable && !hidden_.empty()) hidden_.back().closable = false;
                changed = true;
            } else if (!wasClosable) {
                setPageClosable(idx, false);
            }
        }
        if (changed) layoutOverrideChanged.emit(true);
        return changed;
    }
    if (idx < 0) {
        if (restorePage(id)) {
            idx = pageIndexById(id);
            changed = true;
        }
    }
    if (idx < 0) return changed;
    if (!want.title.empty() && pageTitle(idx) != want.title) {
        if (renamePage(idx, want.title)) changed = true;
    }
    int target = 0;
    for (size_t i = 0; i < defaultLayout_.pages.size() && static_cast<int>(i) < d; ++i) {
        if (!defaultLayout_.pages[i].visible) continue;
        if (pageIndexById(defaultLayout_.pages[i].id) >= 0) ++target;
    }
    idx = pageIndexById(id);
    if (idx >= 0 && idx != target) {
        if (movePage(idx, target)) changed = true;
    }
    if (changed) layoutOverrideChanged.emit(true);
    return changed;
}

// 组级复位：只动这一组的可见性和组内各项（隐藏/尺寸），顺序沿用默认布局里的组内顺序。
bool RibbonBar::resetGroup(const std::string& pageId, const std::string& groupId) {
    if (!hasDefaultLayout_ || pageId.empty() || groupId.empty()) return false;
    const RibbonLayoutPage* dp_ = nullptr;
    for (const RibbonLayoutPage& lp : defaultLayout_.pages) {
        if (lp.id == pageId) {
            dp_ = &lp;
            break;
        }
    }
    if (!dp_) return false;
    const RibbonLayoutGroup* dg = nullptr;
    for (const RibbonLayoutGroup& lg : dp_->groups) {
        if (lg.id == groupId) {
            dg = &lg;
            break;
        }
    }
    RibbonPage* p = page(pageIndexById(pageId));
    if (!p) return false;
    const int g = p->groupIndexById(groupId);
    if (g < 0) return false;
    bool changed = false;
    if (p->groupVisible(g) != (dg ? dg->visible : true)) {
        p->setGroupVisible(g, dg ? dg->visible : true);
        changed = true;
    }
    if (!dg) return changed;
    // 组内顺序按默认布局重排一遍，再复位每项的可见/尺寸
    for (const RibbonLayoutItem& di : dg->items) {
        int idx = -1;
        for (int i = 0; i < p->itemCount(); ++i) {
            if (p->itemKey(i) == di.key) {
                idx = i;
                break;
            }
        }
        if (idx < 0) continue;
        const int id = p->itemIdByIndex(idx);
        if (p->isItemHidden(id) != !di.visible) {
            p->setItemHidden(id, !di.visible);
            changed = true;
        }
        const RibbonPage::ItemSize want = static_cast<RibbonPage::ItemSize>(di.size);
        if (p->itemSize(id) != want) {
            p->setItemSize(id, want);
            changed = true;
        }
    }
    if (changed) layoutOverrideChanged.emit(true);
    return changed;
}

// 项级复位：跨页找这个 id，按默认布局里的同 key 项复位（隐藏 + 尺寸）。
bool RibbonBar::resetItem(int itemId) {
    if (!hasDefaultLayout_) return false;
    for (int pi = 0; pi < pageCount(); ++pi) {
        RibbonPage* p = page(pi);
        if (!p) continue;
        int idx = -1;
        for (int k = 0; k < p->itemCount(); ++k) {
            if (p->itemIdByIndex(k) == itemId) {
                idx = k;
                break;
            }
        }
        if (idx < 0) continue;
        const std::string key = p->itemKey(idx);
        const std::string pid = pageId(pi);
        const RibbonLayoutPage* dp_ = nullptr;
        for (const RibbonLayoutPage& lp : defaultLayout_.pages) {
            if (lp.id == pid) {
                dp_ = &lp;
                break;
            }
        }
        const RibbonLayoutItem* di = nullptr;
        if (dp_) {
            for (const RibbonLayoutGroup& lg : dp_->groups) {
                for (const RibbonLayoutItem& it : lg.items) {
                    if (it.key == key) {
                        di = &it;
                        break;
                    }
                }
                if (di) break;
            }
        }
        if (!di) return false;
        bool changed = false;
        if (p->isItemHidden(itemId) != !di->visible) {
            p->setItemHidden(itemId, !di->visible);
            changed = true;
        }
        const RibbonPage::ItemSize want = static_cast<RibbonPage::ItemSize>(di->size);
        if (p->itemSize(itemId) != want) {
            p->setItemSize(itemId, want);
            changed = true;
        }
        if (changed) layoutOverrideChanged.emit(true);
        return changed;
    }
    return false;
}

bool RibbonBar::setMenuAboutToShow(int itemId, std::function<void(std::vector<MenuItem>&)> cb) {
    for (int pi = 0; pi < pageCount(); ++pi) {
        RibbonPage* p = page(pi);
        if (!p) continue;
        bool has = false;
        for (int k = 0; k < p->itemCount(); ++k) {
            if (p->itemIdByIndex(k) == itemId) {
                has = true;
                break;
            }
        }
        if (!has) continue;
        p->setItemMenuAboutToShow(itemId, std::move(cb));
        return true;
    }
    return false;
}

std::string RibbonBar::layoutToText(const RibbonLayout& layout) const {
    std::string out = "version=" + std::to_string(layout.version) +
                      " base=" + std::to_string(layout.baseVersion) + "\n";
    for (const RibbonLayoutPage& lp : layout.pages) {
        out += "page id=\"" + lp.id + "\" title=\"" + lp.title + "\" visible=" + (lp.visible ? "1" : "0") +
               " groups=\"";
        for (size_t i = 0; i < lp.groupTitles.size(); ++i) {
            if (i) out += "|";
            out += lp.groupTitles[i];
        }
        out += "\"\n";
        for (const RibbonLayoutGroup& lg : lp.groups) {
            out += "  group id=\"" + lg.id + "\" title=\"" + lg.title + "\" visible=" +
                   (lg.visible ? "1" : "0") + " items=\"";
            for (size_t k = 0; k < lg.items.size(); ++k) {
                if (k) out += "|";
                out += lg.items[k].key + ":" + (lg.items[k].visible ? "1" : "0") + ":" +
                       std::to_string(lg.items[k].size);
            }
            out += "\"\n";
        }
    }
    return out;
}

RibbonLayout RibbonBar::layoutFromText(const std::string& text) const {
    RibbonLayout L;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        if (line.rfind("version=", 0) == 0) {
            L.version = std::atoi(line.c_str() + 8);
            const size_t b = line.find(" base=");
            if (b != std::string::npos) L.baseVersion = std::atoi(line.c_str() + b + 6);
            continue;
        }
        if (line.compare(0, 8, "  group ") == 0) {
            if (L.pages.empty()) continue;
            RibbonLayoutGroup lg;
            auto pick = [&](const std::string& pat) {
                const size_t p0 = line.find(pat);
                if (p0 == std::string::npos) return std::string();
                const size_t s = p0 + pat.size();
                const size_t e = line.find('"', s);
                if (e == std::string::npos) return std::string();
                return line.substr(s, e - s);
            };
            lg.id = pick("id=\"");
            lg.title = pick("title=\"");
            const size_t vv = line.find("visible=");
            lg.visible = vv == std::string::npos || line.compare(vv + 8, 1, "0") != 0;
            const std::string items = pick("items=\"");
            size_t s = 0;
            while (s <= items.size()) {
                const size_t bar = items.find('|', s);
                const std::string one = items.substr(s, bar == std::string::npos ? std::string::npos : bar - s);
                const size_t c1 = one.find(':');
                const size_t c2 = (c1 == std::string::npos) ? std::string::npos : one.find(':', c1 + 1);
                if (c1 != std::string::npos) {
                    RibbonLayoutItem li;
                    li.key = one.substr(0, c1);
                    li.visible = one.compare(c1 + 1, 1, "0") != 0;
                    if (c2 != std::string::npos) li.size = std::atoi(one.c_str() + c2 + 1);
                    if (!li.key.empty()) lg.items.push_back(std::move(li));
                }
                if (bar == std::string::npos) break;
                s = bar + 1;
            }
            if (!lg.title.empty()) L.pages.back().groupTitles.push_back(lg.title);
            L.pages.back().groups.push_back(std::move(lg));
            continue;
        }
        if (line.rfind("page ", 0) != 0) continue;
        auto field = [&](const std::string& key, std::string& out) {
            const std::string pat = key + "=\"";
            const size_t p0 = line.find(pat);
            if (p0 == std::string::npos) return false;
            const size_t s = p0 + pat.size();
            const size_t e = line.find('"', s);
            if (e == std::string::npos) return false;
            out = line.substr(s, e - s);
            return true;
        };
        RibbonLayoutPage lp;
        field("id", lp.id);
        field("title", lp.title);
        const size_t v = line.find("visible=");
        lp.visible = v == std::string::npos || line.compare(v + 8, 1, "0") != 0;
        std::string groups;
        if (field("groups", groups) && !groups.empty()) {
            size_t s = 0;
            while (s <= groups.size()) {
                const size_t bar = groups.find('|', s);
                const std::string t = groups.substr(s, bar == std::string::npos ? std::string::npos : bar - s);
                if (!t.empty()) lp.groupTitles.push_back(t);
                if (bar == std::string::npos) break;
                s = bar + 1;
            }
        }
        L.pages.push_back(std::move(lp));
    }
    return L;
}

// ------------------------------------------------------------------ 自定义对话框（B19）

namespace {

// 对话框正文（R8）：宽版两栏。左列是按分类排的命令清单（只读，纯对照），右列是
// 页 → 组 → 项 结构树，逐级勾选控制可见性。改动先落在草稿 draft_ 里，点「应用」才
// applyLayout；草稿与功能区一致时「应用」自动置灰。拖拽按约定不做。
static bool layoutEquals(const RibbonLayout& a, const RibbonLayout& b) {
    if (a.pages.size() != b.pages.size()) return false;
    for (size_t i = 0; i < a.pages.size(); ++i) {
        const RibbonLayoutPage& x = a.pages[i];
        const RibbonLayoutPage& y = b.pages[i];
        if (x.id != y.id || x.title != y.title || x.visible != y.visible) return false;
        if (x.groups.size() != y.groups.size()) return false;
        for (size_t g = 0; g < x.groups.size(); ++g) {
            const RibbonLayoutGroup& xg = x.groups[g];
            const RibbonLayoutGroup& yg = y.groups[g];
            if (xg.id != yg.id || xg.visible != yg.visible) return false;
            if (xg.items.size() != yg.items.size()) return false;
            for (size_t k = 0; k < xg.items.size(); ++k) {
                if (xg.items[k].key != yg.items[k].key) return false;
                if (xg.items[k].visible != yg.items[k].visible) return false;
            }
        }
    }
    return true;
}

// R8 · 自定义功能区块（对齐 PipeUI 的 RibbonCustomizeDialog）
//
// 布局与 PipeUI 一致：上面搜索框，中间左右两棵树，下面一排结构操作，右下「应用」。
//  - 左树 = 命令目录（分类 → 命令，带勾选）：勾 = 这条命令在功能区上
//  - 右树 = 当前布局（页 → 组 → 项，第二列是尺寸）：只选不勾，操作靠底部按钮
//  - 差异只落草稿，`应用` 没有差异就置灰；`确定` 在对话框上（点了即关框）
class RibbonCustomizeView : public Widget {
public:
    explicit RibbonCustomizeView(RibbonBar* bar) : bar_(bar) {
        setFocusVisible(false);

        search_ = new LineEdit(this);
        search_->setPlaceholder(nui::tr("ribbon.searchHint"));
        search_->textChanged.connect([this](const std::string&) {
            if (suspend_) return;
            rebuildCatalog();
        });

        catalog_ = new TreeView(this);
        catalog_->setRowHeight(dp(22));
        catalog_->setIndent(dp(14));
        catalog_->setCheckMode(TreeView::CheckMode::Checkbox);
        catalog_->setEmptyText(nui::tr("ribbon.noMatch"));
        catalog_->setAccessibleName(nui::tr("ribbon.available"));
        catalog_->checkChanged.connect([this](int id, bool on) { onCatalogCheck(id, on); });

        layout_ = new TreeView(this);
        layout_->setRowHeight(dp(22));
        layout_->setIndent(dp(14));
        layout_->setEmptyText(nui::tr("ribbon.emptyLayout"));
        layout_->setAccessibleName(nui::tr("ribbon.layout"));
        layout_->setColumnWidth(1, dp(76));
        layout_->currentChanged.connect([this](int id) {
            if (suspend_) return;
            selKey_ = id > 0 ? layout_->data(id) : std::string();
            updateActions();
        });
        layout_->setDragDropEnabled(true);
        layout_->setDropValidator([this](int id, int parent, int) { return layout_->parentOf(id) == parent; });
        layout_->nodeMoved.connect([this](int id, int, int index) { moveDraftNode(id, index); });
        layout_->nodeDoubleClicked.connect([this](int id) { beginRename(id); });
        layout_->cellClicked.connect([this](int id, int col) {
            if (col == 1) openSizeMenu(id);
        });

        rename_ = new LineEdit(this);
        rename_->setVisible(false);
        rename_->returnPressed.connect([this] { commitRename(); });

        newPage_ = makeButton(nui::tr("ribbon.addTab"), [this] { addPageDraft(); });
        newGroup_ = makeButton(nui::tr("ribbon.addGroup"), [this] { addGroupDraft(); });
        up_ = makeButton(nui::tr("ribbon.up"), [this] { moveSelected(-1); });
        down_ = makeButton(nui::tr("ribbon.down"), [this] { moveSelected(1); });
        remove_ = makeButton(nui::tr("ribbon.remove"), [this] { removeSelected(); });
        revert_ = makeButton(nui::tr("ribbon.restoreSelected"), [this] { resetSelected(); });
        resetAll_ = makeButton(nui::tr("ribbon.reset"), [this] { resetAll(); });
        apply_ = makeButton(nui::tr("common.apply"), [this] { applyDraft(); });
        apply_->setVariant(ButtonVariant::Primary);

        ensureBase();
        reload();
        bindLanguage(*this, [this] {
            search_->setPlaceholder(nui::tr("ribbon.searchHint"));
            catalog_->setEmptyText(nui::tr("ribbon.noMatch"));
            catalog_->setAccessibleName(nui::tr("ribbon.available"));
            layout_->setEmptyText(nui::tr("ribbon.emptyLayout"));
            layout_->setAccessibleName(nui::tr("ribbon.layout"));
            newPage_->setText(nui::tr("ribbon.addTab"));
            newGroup_->setText(nui::tr("ribbon.addGroup"));
            up_->setText(nui::tr("ribbon.up"));
            down_->setText(nui::tr("ribbon.down"));
            remove_->setText(nui::tr("ribbon.remove"));
            revert_->setText(nui::tr("ribbon.restoreSelected"));
            resetAll_->setText(nui::tr("ribbon.reset"));
            apply_->setText(nui::tr("common.apply"));
            rebuildCatalog();
            if (!renameNode_) rebuildLayout();
            layoutChildren();
            update();
        });
    }

    Signal<> dirtyChanged;   // 草稿是否与当前功能区不同

    Size sizeHint() const override { return Size(dp(760), dp(500)); }
    Size minimumSizeHint() const override { return Size(dp(640), dp(400)); }
    bool acceptsFocus() const override { return true; }

    bool isDirty() const { return dirty_; }

    // 从功能区重新取草稿（打开对话框、应用完、恢复默认之后）
    void reload() {
        if (base_.pages.empty()) ensureBase();
        draft_ = bar_->exportLayoutModel();
        dirty_ = false;
        selKey_.clear();
        rebuildCatalog();
        rebuildLayout();
        updateActions();
        dirtyChanged.emit();
    }

    void selectPage(const std::string& pageId) {
        if (pageId.empty()) return;
        selKey_ = "P|" + pageId;
        selectByKey();
        updateActions();
    }

    // 草稿落盘。应用成功后草稿 == 功能区，「应用」随即置灰
    void applyDraft() {
        if (!dirty_) return;
        bar_->applyLayout(draft_);
        reload();
    }

    void resizeEvent(const Size& oldSize) override {
        (void)oldSize;
        layoutChildren();
    }

    // 焦点留在视图上：方向键/空格转给右树，回车留给对话框的默认按钮
    bool keyPressEvent(KeyEvent& e) override {
        if (e.key() == Key_Return || e.key() == Key_Escape) return false;
        if (renameNode_ != 0) return false;   // 行内改名时按键归编辑框
        return layout_ ? layout_->keyPressEvent(e) : false;
    }

    void paint(Canvas& c) override {
        const Theme& th = theme();
        c.fillRect(Rect(0, 0, width(), height()), th.surface);
        FontSpec f;
        f.family = th.fontFamily;
        f.pointSize = th.fontNormal;
        c.setFont(f);
        c.drawText(Rect(dp(12), dp(42), std::max(0, width() - dp(24)), dp(18)),
                   nui::tr("ribbon.help"),
                   th.textSecondary, AlignVCenter | AlignLeft | TextClip | TextEllipsis);
    }

private:
    Button* makeButton(const std::string& text, std::function<void()> fn) {
        auto* b = new Button(text, this);
        b->clicked.connect(std::move(fn));
        return b;
    }

    // 默认基线：布局档案没记过，就把「当前全显示」当作基线，恢复类按钮才有地方回
    void ensureBase() {
        base_ = bar_->defaultLayoutModel();
        if (!base_.pages.empty()) return;
        base_ = bar_->exportLayoutModel();
        for (RibbonLayoutPage& p : base_.pages) {
            p.visible = true;
            for (RibbonLayoutGroup& g : p.groups) {
                g.visible = true;
                for (RibbonLayoutItem& it : g.items) it.visible = true;
            }
        }
        base_.baseVersion = base_.version;
    }

    // ---- 数据小工具 ----

    // "201#2" → 201；"label:xx" / "spacer:60" → 0
    static int commandIdOfKey(const std::string& key) {
        int id = 0;
        size_t i = 0;
        while (i < key.size() && key[i] >= '0' && key[i] <= '9') {
            id = id * 10 + (key[i] - '0');
            ++i;
        }
        return id;
    }

    bool layoutHasCommand(int cmd) const {
        for (const RibbonLayoutPage& p : draft_.pages) {
            for (const RibbonLayoutGroup& g : p.groups) {
                for (const RibbonLayoutItem& it : g.items) {
                    if (it.visible && commandIdOfKey(it.key) == cmd) return true;
                }
            }
        }
        return false;
    }

    RibbonLayoutPage* findPageDraft(const std::string& id) {
        for (RibbonLayoutPage& p : draft_.pages) {
            if (p.id == id) return &p;
        }
        return nullptr;
    }

    const RibbonLayoutPage* findPageBase(const std::string& id) const {
        for (const RibbonLayoutPage& p : base_.pages) {
            if (p.id == id) return &p;
        }
        return nullptr;
    }

    static RibbonLayoutGroup* findGroupDraft(RibbonLayoutPage* p, const std::string& id) {
        if (!p) return nullptr;
        for (RibbonLayoutGroup& g : p->groups) {
            if (g.id == id) return &g;
        }
        return nullptr;
    }

    static const RibbonLayoutGroup* findGroupBase(const RibbonLayoutPage* p, const std::string& id) {
        if (!p) return nullptr;
        for (const RibbonLayoutGroup& g : p->groups) {
            if (g.id == id) return &g;
        }
        return nullptr;
    }

    std::string itemLabel(const std::string& key) const {
        if (key.rfind("label:", 0) == 0) return nui::tr("ribbon.label", {key.substr(6)});
        if (key.rfind("spacer:", 0) == 0) return nui::tr("ribbon.spacer", {key.substr(7)});
        const int id = commandIdOfKey(key);
        if (id == 0) return key;
        std::string t = commandTitle(id);
        const size_t at = key.find('#');
        if (at != std::string::npos) t += nui::tr("ribbon.index", {key.substr(at + 1)});
        return t;
    }

    std::string commandTitle(int id) const {
        for (const RibbonCommand& c : bar_->commands().commands()) {
            if (c.id == id) return c.text;
        }
        return "#" + std::to_string(id);
    }

    static bool itemHasSize(const std::string& key) {
        return key.rfind("label:", 0) != 0 && key.rfind("spacer:", 0) != 0;
    }

    static std::string sizeLabel(int size) {
        switch (size) {
        case 0: return nui::tr("ribbon.small");
        case 1: return nui::tr("ribbon.medium");
        case 2: return nui::tr("ribbon.large");
        default: return nui::tr("ribbon.auto");
        }
    }

    // ---- 左树：命令目录 ----

    void rebuildCatalog() {
        suspend_ = true;
        catalog_->clear();
        const std::string needle = trimmed(search_->text());
        std::string cat;
        int catId = 0;
        for (int cid : bar_->commands().groupedCommandIds()) {
            const RibbonCommand* cp = bar_->commands().find(cid);
            if (!cp) continue;
            const RibbonCommand& c = *cp;
            const bool catMatch = !needle.empty() && containsFold(c.category, needle);
            if (!needle.empty() && !catMatch && !containsFold(c.text, needle) &&
                !containsFold(std::to_string(c.id), needle)) {
                continue;
            }
            if (c.category != cat) {
                cat = c.category;
                catId = catalog_->addNode(0, cat.empty() ? nui::tr("common.other") : cat);
                if (auto* vm = catalog_->defaultModel()) vm->setCheckable(catId, false);
            }
            if (catId == 0) continue;
            const int id = catalog_->addNode(catId, c.text);
            catalog_->setData(id, "C|" + std::to_string(c.id));
            if (c.icon != IconId::None) catalog_->setIcon(id, c.icon);
            catalog_->setCheckState(id, layoutHasCommand(c.id) ? TreeView::CheckState::Checked
                                                               : TreeView::CheckState::Unchecked);
        }
        catalog_->setAllExpanded(true);
        // 布局里有、注册表却没登记的命令：照样得能勾，否则用户永远看不到它
        if (needle.empty()) {
            std::vector<int> known;
            for (const RibbonCommand& c : bar_->commands().commands()) known.push_back(c.id);
            int extraCat = 0;
            for (const RibbonLayoutPage& p : draft_.pages) {
                for (const RibbonLayoutGroup& g : p.groups) {
                    for (const RibbonLayoutItem& it : g.items) {
                        const int id = commandIdOfKey(it.key);
                        if (id == 0 || std::find(known.begin(), known.end(), id) != known.end()) continue;
                        if (std::find(known.begin(), known.end(), -id) != known.end()) continue;
                        known.push_back(id);
                        if (extraCat == 0) {
                            extraCat = catalog_->addNode(0, nui::tr("ribbon.unregistered"));
                            if (auto* vm = catalog_->defaultModel()) vm->setCheckable(extraCat, false);
                        }
                        const int node = catalog_->addNode(extraCat, nui::tr("ribbon.command", {std::to_string(id)}));
                        catalog_->setData(node, "C|" + std::to_string(id));
                        catalog_->setCheckState(node, it.visible ? TreeView::CheckState::Checked
                                                                : TreeView::CheckState::Unchecked);
                    }
                }
            }
        }
        suspend_ = false;
    }

    void onCatalogCheck(int node, bool on) {
        if (suspend_) return;
        const std::string d = catalog_->data(node);
        if (d.rfind("C|", 0) != 0) return;
        const int cmd = std::atoi(d.c_str() + 2);
        if (cmd == 0) return;
        setCommandInLayout(cmd, on);
        const bool was = dirty_;
        dirty_ = !layoutEquals(draft_, bar_->exportLayoutModel());
        rebuildLayout();   // 左树的勾选状态已经是用户刚点出来的，不必重建（也别在信号里 clear 模型）
        selectByKey();
        updateActions();
        if (dirty_ != was) dirtyChanged.emit();
    }

    // 勾上 = 让这条命令的项可见；取消 = 全部隐藏（项本身留在布局里，位置不丢）
    void setCommandInLayout(int cmd, bool on) {
        bool found = false;
        for (RibbonLayoutPage& p : draft_.pages) {
            for (RibbonLayoutGroup& g : p.groups) {
                for (RibbonLayoutItem& it : g.items) {
                    if (commandIdOfKey(it.key) != cmd) continue;
                    it.visible = on;
                    found = true;
                }
            }
        }
        if (on && !found) {
            // 命令是后注册的、布局里从来没有：优先落到当前选中的组（新建组之后就落那儿），
            // 没选中组就第一页第一个组
            RibbonLayoutGroup* target = nullptr;
            const int node = layout_->currentId();
            const std::string d = node ? layout_->data(node) : std::string();
            if (!d.empty()) {
                RibbonLayoutPage* p = findPageDraft(field(d, 1));
                const int gi = d.rfind("P|", 0) == 0 ? -1 : std::atoi(field(d, 2).c_str());
                if (p) {
                    if (gi >= 0 && gi < static_cast<int>(p->groups.size())) {
                        target = &p->groups[static_cast<size_t>(gi)];
                    } else if (!p->groups.empty()) {
                        target = &p->groups.front();
                    }
                }
            }
            if (!target) {
                for (RibbonLayoutPage& p : draft_.pages) {
                    if (p.groups.empty()) continue;
                    target = &p.groups.front();
                    break;
                }
            }
            if (target) {
                RibbonLayoutItem it;
                it.key = std::to_string(cmd);
                it.visible = true;
                target->items.push_back(std::move(it));
            }
        }
    }

    // ---- 右树：当前布局 ----

    void rebuildLayout() {
        suspend_ = true;
        layout_->clear();
        if (auto* vm = layout_->defaultModel()) vm->setColumnCount(2);   // 第 1 列是尺寸
        layout_->setColumnWidth(1, dp(76));
        for (size_t pi = 0; pi < draft_.pages.size(); ++pi) {
            const RibbonLayoutPage& p = draft_.pages[pi];
            const int pid = layout_->addNode(0, p.title.empty() ? p.id : p.title);
            layout_->setData(pid, "P|" + p.id);
            layout_->setDim(pid, !p.visible);
            layout_->setText(pid, p.visible ? "" : nui::tr("ribbon.hidden"), 1);
            for (size_t gi = 0; gi < p.groups.size(); ++gi) {
                const RibbonLayoutGroup& g = p.groups[gi];
                const int gid = layout_->addNode(pid, g.title.empty() ? g.id : g.title);
                layout_->setData(gid, "G|" + p.id + "|" + std::to_string(gi));
                layout_->setDim(gid, !p.visible || !g.visible);
                for (size_t ii = 0; ii < g.items.size(); ++ii) {
                    const RibbonLayoutItem& it = g.items[ii];
                    const int iid = layout_->addNode(gid, itemLabel(it.key));
                    layout_->setData(iid, "I|" + p.id + "|" + std::to_string(gi) + "|" + std::to_string(ii));
                    layout_->setDim(iid, !p.visible || !g.visible || !it.visible);
                    layout_->setText(iid, itemHasSize(it.key) ? sizeLabel(it.size) : "", 1);
                }
            }
        }
        layout_->setAllExpanded(true);
        suspend_ = false;
        selectByKey();
    }

    void selectByKey() {
        if (selKey_.empty()) {
            if (layout_->childCount(0) > 0) layout_->setCurrentId(layout_->childIdAt(0, 0));
            return;
        }
        std::vector<int> stack;
        for (int i = layout_->childCount(0) - 1; i >= 0; --i) stack.push_back(layout_->childIdAt(0, i));
        while (!stack.empty()) {
            const int id = stack.back();
            stack.pop_back();
            if (layout_->data(id) == selKey_) {
                layout_->setCurrentId(id);
                return;
            }
            for (int i = layout_->childCount(id) - 1; i >= 0; --i) stack.push_back(layout_->childIdAt(id, i));
        }
        selKey_.clear();
    }

    // ---- 编辑操作 ----

    void moveSelected(int delta) {
        const int id = layout_->currentId();
        if (!id) return;
        const int parent = layout_->parentOf(id);
        const int from = layout_->defaultModel()->indexOf(id);
        layout_->moveNode(id, parent, from + delta);
    }

    template<class T>
    static void moveEntry(std::vector<T>& entries, int from, int to) {
        if (from < to) std::rotate(entries.begin() + from, entries.begin() + from + 1, entries.begin() + to + 1);
        else if (to < from) std::rotate(entries.begin() + to, entries.begin() + from, entries.begin() + from + 1);
    }

    void moveDraftNode(int id, int to) {
        const std::string d = layout_->data(id);
        if (d.empty()) return;
        const std::string pageId = field(d, 1);
        const int gi = d.rfind("P|", 0) == 0 ? -1 : std::atoi(field(d, 2).c_str());
        const int ii = d.rfind("I|", 0) == 0 ? std::atoi(field(d, 3).c_str()) : -1;

        if (d.rfind("P|", 0) == 0) {
            int from = -1;
            for (size_t i = 0; i < draft_.pages.size(); ++i) {
                if (draft_.pages[i].id == pageId) from = static_cast<int>(i);
            }
            if (from < 0 || to < 0 || to >= static_cast<int>(draft_.pages.size())) return;
            moveEntry(draft_.pages, from, to);
        } else {
            RibbonLayoutPage* p = findPageDraft(pageId);
            if (!p) return;
            if (d.rfind("G|", 0) == 0) {
                if (gi < 0 || gi >= static_cast<int>(p->groups.size()) ||
                    to < 0 || to >= static_cast<int>(p->groups.size())) return;
                moveEntry(p->groups, gi, to);
            } else {
                if (gi < 0 || gi >= static_cast<int>(p->groups.size())) return;
                RibbonLayoutGroup& g = p->groups[static_cast<size_t>(gi)];
                if (ii < 0 || ii >= static_cast<int>(g.items.size()) ||
                    to < 0 || to >= static_cast<int>(g.items.size())) return;
                moveEntry(g.items, ii, to);
            }
        }
        // 树已经搬好了行。同步位置 key，保留选中节点、展开状态和当前视口。
        for (int pi = 0; pi < layout_->childCount(0); ++pi) {
            const int page = layout_->childIdAt(0, pi);
            const std::string pid = field(layout_->data(page), 1);
            for (int groupIndex = 0; groupIndex < layout_->childCount(page); ++groupIndex) {
                const int group = layout_->childIdAt(page, groupIndex);
                const std::string path = pid + "|" + std::to_string(groupIndex);
                layout_->setData(group, "G|" + path);
                for (int itemIndex = 0; itemIndex < layout_->childCount(group); ++itemIndex) {
                    layout_->setData(layout_->childIdAt(group, itemIndex), "I|" + path + "|" + std::to_string(itemIndex));
                }
            }
        }
        selKey_ = layout_->data(layout_->currentId());
        const bool was = dirty_;
        dirty_ = !layoutEquals(draft_, bar_->exportLayoutModel());
        rebuildCatalog();
        updateActions();
        if (dirty_ != was) dirtyChanged.emit();
    }

    void removeSelected() {
        const int id = layout_->currentId();
        const std::string d = layout_->data(id);
        if (d.empty()) return;
        setNodeVisible(d, false);
        refreshDraft();
    }

    // ---- 新建页 / 新建组（R8 遗留项）----

    // 页 id 在全库唯一：draft 里没占、功能区里也没占
    std::string nextPageId() const {
        for (int n = 1;; ++n) {
            const std::string cand = "page" + std::to_string(n);
            bool used = false;
            for (const RibbonLayoutPage& p : draft_.pages) {
                if (p.id == cand) {
                    used = true;
                    break;
                }
            }
            if (!used && bar_->pageIndexById(cand) < 0) return cand;
        }
    }

    // 组 id 只在页内唯一：`g1`、`g2`…
    static std::string nextGroupId(const RibbonLayoutPage& p) {
        for (int n = 1;; ++n) {
            const std::string cand = "g" + std::to_string(n);
            bool used = false;
            for (const RibbonLayoutGroup& g : p.groups) {
                if (g.id == cand) {
                    used = true;
                    break;
                }
            }
            if (!used) return cand;
        }
    }

    // 当前选中节点属于哪一页（P / G / I 都认）；没选就退到第一页
    RibbonLayoutPage* selectedPage() {
        const int node = layout_->currentId();
        const std::string d = node ? layout_->data(node) : std::string();
        if (!d.empty()) {
            if (RibbonLayoutPage* p = findPageDraft(field(d, 1))) return p;
        }
        return draft_.pages.empty() ? nullptr : &draft_.pages.front();
    }

    void addPageDraft() {
        RibbonLayoutPage p;
        p.id = nextPageId();
        p.title = nui::tr("ribbon.newTab");
        // 空页在功能区上是一片空白，给一个空组撑着，用户接着勾命令就行
        RibbonLayoutGroup g;
        g.id = "g1";
        g.title = nui::tr("ribbon.newGroup");
        p.groups.push_back(std::move(g));
        const std::string pid = p.id;
        draft_.pages.push_back(std::move(p));
        selKey_ = "P|" + pid;
        refreshDraft();                       // 按 selKey_ 选中新页
        beginRename(layout_->currentId());    // 直接进入行内改名
    }

    void addGroupDraft() {
        RibbonLayoutPage* p = selectedPage();
        if (!p) return;
        RibbonLayoutGroup g;
        g.id = nextGroupId(*p);
        g.title = nui::tr("ribbon.newGroup");
        p->groups.push_back(std::move(g));
        const std::string pid = p->id;
        const int gi = static_cast<int>(p->groups.size()) - 1;
        selKey_ = "G|" + pid + "|" + std::to_string(gi);
        refreshDraft();
        beginRename(layout_->currentId());
    }

    void resetSelected() {
        const int id = layout_->currentId();
        const std::string d = layout_->data(id);
        if (d.empty() || base_.pages.empty()) return;
        const std::string pageId = field(d, 1);
        const RibbonLayoutPage* bp = findPageBase(pageId);
        if (!bp) return;

        if (d.rfind("P|", 0) == 0) {
            RibbonLayoutPage* p = findPageDraft(pageId);
            if (p) *p = *bp;
        } else if (d.rfind("G|", 0) == 0) {
            const int gi = std::atoi(field(d, 2).c_str());
            RibbonLayoutPage* p = findPageDraft(pageId);
            if (!p || gi < 0 || gi >= static_cast<int>(p->groups.size())) return;
            const std::string gid = p->groups[static_cast<size_t>(gi)].id;
            if (const RibbonLayoutGroup* bg = findGroupBase(bp, gid)) p->groups[static_cast<size_t>(gi)] = *bg;
        } else {
            const int gi = std::atoi(field(d, 2).c_str());
            const int ii = std::atoi(field(d, 3).c_str());
            RibbonLayoutPage* p = findPageDraft(pageId);
            if (!p || gi < 0 || gi >= static_cast<int>(p->groups.size())) return;
            RibbonLayoutGroup& g = p->groups[static_cast<size_t>(gi)];
            if (ii < 0 || ii >= static_cast<int>(g.items.size())) return;
            const RibbonLayoutGroup* bg = findGroupBase(bp, g.id);
            if (!bg) return;
            const std::string key = g.items[static_cast<size_t>(ii)].key;
            for (const RibbonLayoutItem& bit : bg->items) {
                if (bit.key == key) {
                    g.items[static_cast<size_t>(ii)] = bit;
                    break;
                }
            }
        }
        refreshDraft();
    }

    void resetAll() {
        draft_ = base_;
        if (draft_.pages.empty()) {
            draft_ = bar_->exportLayoutModel();
            for (RibbonLayoutPage& p : draft_.pages) {
                p.visible = true;
                for (RibbonLayoutGroup& g : p.groups) {
                    g.visible = true;
                    for (RibbonLayoutItem& it : g.items) it.visible = true;
                }
            }
            draft_.baseVersion = draft_.version;
        }
        refreshDraft();
    }

    void setNodeVisible(const std::string& d, bool on) {
        const std::string pageId = field(d, 1);
        RibbonLayoutPage* p = findPageDraft(pageId);
        if (!p) return;
        if (d.rfind("P|", 0) == 0) {
            p->visible = on;
            return;
        }
        const int gi = std::atoi(field(d, 2).c_str());
        if (gi < 0 || gi >= static_cast<int>(p->groups.size())) return;
        RibbonLayoutGroup& g = p->groups[static_cast<size_t>(gi)];
        if (d.rfind("G|", 0) == 0) {
            g.visible = on;
            return;
        }
        const int ii = std::atoi(field(d, 3).c_str());
        if (ii >= 0 && ii < static_cast<int>(g.items.size())) g.items[static_cast<size_t>(ii)].visible = on;
    }

    void openSizeMenu(int node) {
        const std::string d = layout_->data(node);
        if (d.rfind("I|", 0) != 0) return;
        const std::string pageId = field(d, 1);
        const int gi = std::atoi(field(d, 2).c_str());
        const int ii = std::atoi(field(d, 3).c_str());
        RibbonLayoutPage* p = findPageDraft(pageId);
        if (!p || gi < 0 || gi >= static_cast<int>(p->groups.size())) return;
        RibbonLayoutGroup& g = p->groups[static_cast<size_t>(gi)];
        if (ii < 0 || ii >= static_cast<int>(g.items.size())) return;
        if (!itemHasSize(g.items[static_cast<size_t>(ii)].key)) return;
        const int cur = g.items[static_cast<size_t>(ii)].size;

        std::vector<MenuItem> items;
        const int values[] = {3, 0, 1, 2};
        const char* keys[] = {"ribbon.autoSize", "ribbon.smallSize", "ribbon.mediumSize", "ribbon.largeSize"};
        for (int k = 0; k < 4; ++k) {
            MenuItem mi;
            mi.labelKey = keys[k];
            mi.label = nui::tr(mi.labelKey);
            mi.id = values[k] + 1;   // 0 留给"没选"
            mi.checked = (cur == values[k]);
            items.push_back(std::move(mi));
        }
        const int row = layout_->rowOfId(node);
        const int rh = layout_->rowHeight();
        Rect wr = layout_->windowRect();
        const Rect anchor(wr.x, wr.y + row * rh - layout_->scrollY(), std::max(1, wr.w), rh);
        Menu::popupAt(this, anchor, items)->triggered.connect([this, pageId, gi, ii](int choice) {
            if (choice <= 0) return;
            const int size = choice - 1;
            RibbonLayoutPage* p2 = findPageDraft(pageId);
            if (!p2 || gi < 0 || gi >= static_cast<int>(p2->groups.size())) return;
            RibbonLayoutGroup& g2 = p2->groups[static_cast<size_t>(gi)];
            if (ii < 0 || ii >= static_cast<int>(g2.items.size())) return;
            if (g2.items[static_cast<size_t>(ii)].size == size) return;
            g2.items[static_cast<size_t>(ii)].size = size;
            refreshDraft();
        });
    }

    // ---- 行内改名 ----

    void beginRename(int node) {
        const std::string d = layout_->data(node);
        if (d.rfind("P|", 0) != 0 && d.rfind("G|", 0) != 0) return;   // 只有页 / 组能改名
        renameNode_ = node;
        renameKey_ = d;
        rename_->setText(layout_->text(node));
        const Rect r = layout_->rowRect(node);
        const int indent = layout_->indent() * 2;
        rename_->setGeometry(Rect(layout_->x() + indent, layout_->y() + r.y - layout_->scrollY(),
                                  std::max(dp(80), layout_->width() - indent - dp(20)), r.h));
        rename_->setVisible(true);
        rename_->setFocus();
        rename_->setCaret(rename_->text().size());
    }

    void commitRename() {
        if (renameNode_ == 0) return;
        const std::string text = trimmed(rename_->text());
        const int node = renameNode_;
        renameNode_ = 0;
        rename_->setVisible(false);
        if (text.empty()) return;   // 空标题不接受：改回原值

        const std::string pageId = field(renameKey_, 1);
        RibbonLayoutPage* p = findPageDraft(pageId);
        if (!p) return;
        if (renameKey_.rfind("P|", 0) == 0) {
            p->title = text;
        } else {
            const int gi = std::atoi(field(renameKey_, 2).c_str());
            if (gi < 0 || gi >= static_cast<int>(p->groups.size())) return;
            p->groups[static_cast<size_t>(gi)].title = text;
        }
        refreshDraft();
        (void)node;
    }

    // ---- 收尾 ----

    void refreshDraft() {
        const bool was = dirty_;
        dirty_ = !layoutEquals(draft_, bar_->exportLayoutModel());
        rebuildLayout();
        rebuildCatalog();
        updateActions();
        if (dirty_ != was) dirtyChanged.emit();
        layout_->setFocus();
    }

    void updateActions() {
        const std::string d = layout_->currentId() ? layout_->data(layout_->currentId()) : std::string();
        const bool has = !d.empty();
        newPage_->setEnabled(true);
        newGroup_->setEnabled(!draft_.pages.empty());
        up_->setEnabled(has);
        down_->setEnabled(has);
        remove_->setEnabled(has);
        revert_->setEnabled(has && !base_.pages.empty());
        resetAll_->setEnabled(!base_.pages.empty());
        apply_->setEnabled(dirty_);
    }

    void layoutChildren() {
        const int pad = dp(12);
        const int w = width();
        search_->setGeometry(Rect(pad, pad, std::max(0, w - pad * 2), dp(26)));

        const std::array<Button*, 8> buttons{newPage_, newGroup_, up_, down_, remove_, revert_, resetAll_, apply_};
        int required = pad * 2 + dp(6) * 7;
        for (auto* button : buttons) required += button->sizeHint().w;
        const bool wrap = required > w;
        const int bottomH = dp(wrap ? 62 : 30);
        const int treesY = pad + dp(26) + dp(24);
        const int treesH = std::max(dp(80), height() - treesY - bottomH - pad * 2);
        const int leftW = std::min(dp(280), std::max(dp(200), w * 38 / 100));
        catalog_->setGeometry(Rect(pad, treesY, leftW, treesH));
        const int lx = pad + leftW + dp(8);
        layout_->setGeometry(Rect(lx, treesY, std::max(0, w - lx - pad), treesH));

        int y = treesY + treesH + dp(6);
        int x = pad;
        for (size_t i = 0; i < buttons.size(); ++i) {
            if (wrap && i == 4) { x = pad; y += dp(32); }
            if (i == 6) x = std::max(x, w - pad - resetAll_->sizeHint().w - dp(6) - apply_->sizeHint().w);
            const int buttonW = buttons[i]->sizeHint().w;
            buttons[i]->setGeometry(Rect(x, y, buttonW, dp(26)));
            x += buttonW + dp(6);
        }
    }

    static std::string field(const std::string& d, int index) {
        int n = 0;
        size_t start = 0;
        for (size_t i = 0; i <= d.size(); ++i) {
            if (i != d.size() && d[i] != '|') continue;
            if (n == index) return d.substr(start, i - start);
            ++n;
            start = i + 1;
        }
        return {};
    }

    static std::string trimmed(const std::string& s) {
        size_t a = 0;
        size_t b = s.size();
        while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
        return s.substr(a, b - a);
    }

    static bool containsFold(const std::string& hay, const std::string& needle) {
        if (needle.empty()) return true;
        const size_t n = needle.size();
        if (hay.size() < n) return false;
        for (size_t i = 0; i + n <= hay.size(); ++i) {
            bool ok = true;
            for (size_t k = 0; k < n; ++k) {
                char a = hay[i + k];
                char b = needle[k];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                if (a != b) {
                    ok = false;
                    break;
                }
            }
            if (ok) return true;
        }
        return false;
    }

    RibbonBar* bar_ = nullptr;
    LineEdit* search_ = nullptr;
    TreeView* catalog_ = nullptr;
    TreeView* layout_ = nullptr;
    LineEdit* rename_ = nullptr;
    Button* newPage_ = nullptr;
    Button* newGroup_ = nullptr;
    Button* up_ = nullptr;
    Button* down_ = nullptr;
    Button* remove_ = nullptr;
    Button* revert_ = nullptr;
    Button* resetAll_ = nullptr;
    Button* apply_ = nullptr;

    RibbonLayout draft_;
    RibbonLayout base_;
    std::string selKey_;
    int renameNode_ = 0;
    std::string renameKey_;
    bool dirty_ = false;
    bool suspend_ = false;
};
}   // namespace

void RibbonBar::openCustomizeDialog(const std::string& focusPageId) {
    Window* w = window();
    if (!w) return;
    if (customizeDialog_) return;   // 已经在开着
    auto* dlg = new Dialog(w, nui::tr("ribbon.customize"));
    dlg->setMessage(nui::tr("ribbon.instructions"));
    auto* view = new RibbonCustomizeView(this);
    if (!focusPageId.empty()) {
        // 从页签右键进来时，先把那一页选中（结构树里高亮）
        view->selectPage(focusPageId);
    }
    dlg->setContent(view);
    dlg->setCardWidth(dp(800));      // 宽版两栏：默认 460 排不开
    dlg->setBodyMinHeight(dp(500));
    dlg->setCardMaxHeight(dp(720));
    dlg->addButton(nui::tr("common.cancel"), ButtonVariant::Secondary);
    dlg->addButton(nui::tr("common.ok"), ButtonVariant::Primary, [view] { view->applyDraft(); });   // 落实并关框
    bindLanguage(*dlg, [dlg] {
        dlg->setTitle(nui::tr("ribbon.customize"));
        dlg->buttonAt(0)->setText(nui::tr("common.cancel"));
        dlg->buttonAt(1)->setText(nui::tr("common.ok"));
        dlg->notifyStyleChanged();
    });
    customizeDialog_ = dlg;
    Dialog* raw = dlg;
    dlg->finished.connect([this, raw](int) {
        if (customizeDialog_ == raw) customizeDialog_ = nullptr;
    });
    dlg->open();
}
// ------------------------------------------------------------------ 快速访问栏数据（R4 收口）

int RibbonQuickAccessModel::add(int id, IconId icon, const std::string& tooltip, bool checked) {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id != id) continue;
        items_[i].icon = icon;
        items_[i].tooltip = tooltip;
        items_[i].checked = checked;
        publishItems();
        return static_cast<int>(i);
    }
    items_.push_back(Item{id, icon, tooltip, checked, {}});
    publishItems();
    return static_cast<int>(items_.size()) - 1;
}

bool RibbonQuickAccessModel::remove(int id) {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id != id) continue;
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
        publishItems();
        return true;
    }
    return false;
}

void RibbonQuickAccessModel::clear() {
    if (items_.empty()) return;
    items_.clear();
    publishItems();
}

void RibbonQuickAccessModel::publishItems() {
    visible_.clear();
    for (int i = 0; i < count(); ++i)
        if (!items_[i].hidden) visible_.push_back(i);
    changed.emit();
}

const RibbonQuickAccessModel::Item& RibbonQuickAccessModel::displayItem(int index) const {
    return item(index >= 0 && index < displayCount() ? visible_[index] : -1);
}

const RibbonQuickAccessModel::Item& RibbonQuickAccessModel::item(int index) const {
    static const Item kEmpty;
    if (index < 0 || index >= static_cast<int>(items_.size())) return kEmpty;
    return items_[static_cast<size_t>(index)];
}

const RibbonQuickAccessModel::Item* RibbonQuickAccessModel::find(int id) const {
    for (const Item& it : items_) {
        if (it.id == id) return &it;
    }
    return nullptr;
}

int RibbonQuickAccessModel::indexOf(int id) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

bool RibbonQuickAccessModel::setChecked(int id, bool on) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        if (it.checked == on) return false;
        it.checked = on;
        changed.emit();
        return true;
    }
    return false;
}

bool RibbonQuickAccessModel::isChecked(int id) const {
    const Item* it = find(id);
    return it != nullptr && it->checked;
}

bool RibbonQuickAccessModel::setIcon(int id, IconId icon) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        if (it.icon == icon) return false;
        it.icon = icon;
        changed.emit();
        return true;
    }
    return false;
}

bool RibbonQuickAccessModel::setBitmapIcon(int id, const ImageRef& bitmap) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        if (it.bitmapIcon == bitmap) return false;
        it.bitmapIcon = bitmap;
        changed.emit();
        return true;
    }
    return false;
}

bool RibbonQuickAccessModel::setTooltip(int id, const std::string& text) {
    for (Item& it : items_) {
        if (it.id != id) continue;
        if (it.tooltip == text) return false;
        it.tooltip = text;
        changed.emit();
        return true;
    }
    return false;
}

bool RibbonQuickAccessModel::move(int from, int to) {
    const int n = count();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return false;
    Item tmp = items_[static_cast<size_t>(from)];
    items_.erase(items_.begin() + from);
    items_.insert(items_.begin() + to, std::move(tmp));
    publishItems();
    return true;
}

void RibbonQuickAccessModel::syncFromRegistry(const RibbonCommandRegistry& reg) {
    bool any = false;
    for (Item& it : items_) {
        const RibbonCommand* c = reg.find(it.id);
        if (c) it.bound = true;
        const bool hidden = it.bound && (!c || !reg.visibleForRole(*c));
        if (it.hidden != hidden) { it.hidden = hidden; any = true; }
        if (!c) continue;
        if (it.enabled != c->enabled) { it.enabled = c->enabled; any = true; }
        if (it.checked != c->checked) { it.checked = c->checked; any = true; }
        const std::string name = c->text.empty() ? c->tooltip : c->text;
        if (it.icon != c->icon) {
            it.icon = c->icon;
            any = true;
        }
        if (it.bitmapIcon != c->bitmapIcon) {
            it.bitmapIcon = c->bitmapIcon;
            any = true;
        }
        if (it.tooltip != name) {
            it.tooltip = name;
            any = true;
        }
    }
    if (any) publishItems();
}

// ------------------------------------------------------------------ 独立快速访问栏（R4）

RibbonQuickAccessBar::RibbonQuickAccessBar() {
    setClipRadius(0);
    model_ = &owned_;
    modelConn_ = model_->changed.connect(guard(), [this] {
        updateGeometry();
        update();
    });
}

void RibbonQuickAccessBar::setModel(RibbonQuickAccessModel* m) {
    if (!m) m = &owned_;
    if (m == model_) return;
    model_->changed.disconnect(modelConn_);
    model_ = m;
    modelConn_ = model_->changed.connect(guard(), [this] {
        updateGeometry();
        update();
    });
    updateGeometry();
    update();
}

int RibbonQuickAccessBar::side() const {
    // PipeUI RibbonQuickAccessBar：_buttonSize{26}。以前取 controlMedium(24) 够"能点"，
    // 但图标再按 3/5 折成 14.4，塞进标题带里就是"图标缩在正中、四周一圈空"。
    const RibbonStyle s = resolveRibbon(theme(), RibbonDensity::Normal);
    return std::max(dp(20), dp(std::max(20, s.quickAccessButton)));
}

int RibbonQuickAccessBar::iconSide() const {
    // _iconExtent{18}：固定一档，不跟着按钮边长按比例飘。
    const RibbonStyle s = resolveRibbon(theme(), RibbonDensity::Normal);
    return std::max(1, std::min(side() - dp(2), dp(std::max(12, s.quickAccessIcon))));
}

int RibbonQuickAccessBar::visibleCount() const {
    const int n = model_->displayCount();
    if (maxVisible_ <= 0 || n <= maxVisible_) return n;
    return std::max(0, maxVisible_);
}

Rect RibbonQuickAccessBar::itemRect(int index) const {
    const int n = visibleCount();
    if (index < 0 || index >= n) return Rect();
    const int sd = side();
    const int gap = dp(2);
    const int y = std::max(0, (height() - sd) / 2);
    return Rect(index * (sd + gap), y, sd, sd);
}

Rect RibbonQuickAccessBar::overflowRect() const {
    const int n = model_->displayCount();
    if (maxVisible_ <= 0 || n <= maxVisible_) return Rect();
    const int sd = side();
    const int gap = dp(2);
    const int y = std::max(0, (height() - sd) / 2);
    return Rect(visibleCount() * (sd + gap), y, sd, sd);
}

Rect RibbonQuickAccessBar::customizeRect() const {
    if (!customizeVisible_) return Rect();
    const int sd = side();
    const int gap = dp(2);
    const int y = std::max(0, (height() - sd) / 2);
    int n = visibleCount();
    if (maxVisible_ > 0 && model_->displayCount() > maxVisible_) ++n;   // 先让「⋯」占一格
    if (n > 0) return Rect(n * (sd + gap), y, sd, sd);
    return Rect(0, y, sd, sd);
}

void RibbonQuickAccessBar::setCustomizeVisible(bool on) {
    if (customizeVisible_ == on) return;
    customizeVisible_ = on;
    updateGeometry();
    update();
}

Size RibbonQuickAccessBar::sizeHint() const {
    const int sd = side();
    const int gap = dp(2);
    int n = visibleCount();
    if (maxVisible_ > 0 && model_->displayCount() > maxVisible_) ++n;   // 「⋯」
    if (customizeVisible_) ++n;                                  // 「▾」
    const int w = n > 0 ? n * sd + (n - 1) * gap : 0;
    return Size(std::max(0, w), sd);
}

void RibbonQuickAccessBar::add(int id, IconId icon, const std::string& tooltip, bool checked) {
    model_->add(id, icon, tooltip, checked);
}

void RibbonQuickAccessBar::remove(int id) {
    model_->remove(id);
}

void RibbonQuickAccessBar::clear() {
    model_->clear();
}

void RibbonQuickAccessBar::setChecked(int id, bool on) {
    model_->setChecked(id, on);
}

bool RibbonQuickAccessBar::isChecked(int id) const {
    return model_->isChecked(id);
}

void RibbonQuickAccessBar::setMaxVisible(int n) {
    n = std::max(0, n);
    if (maxVisible_ == n) return;
    maxVisible_ = n;
    updateGeometry();
    update();
}

void RibbonQuickAccessBar::notifyStyleChanged() {
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 命令搜索按钮
//
// 放大镜的比例来自 RibbonGlyphPainter::paintSearch（PipeUI）：镜圈半径 0.30*side、
// 镜心左上偏 0.06*side、柄从圆的 45° 点接出、长 0.34*side。
// 0.60（镜圈）+ 0.24（45° 手柄的横竖投影）= 0.84，所以 side = footprint / 0.84，
// 这样"镜圈+手柄"的总占位正好等于 QAT 图标那一档，不和它错一圈。
RibbonCommandSearchButton::RibbonCommandSearchButton() {
    bindLanguage(*this, [this] {
        if (!customTooltip_) tooltip_ = nui::tr("ribbon.search");
    });
    setCursor(CursorShape::Hand);
}

int RibbonCommandSearchButton::buttonSize() const {
    const RibbonStyle s = resolveRibbon(theme(), RibbonDensity::Normal);
    const int v = sizeDp_ > 0 ? sizeDp_ : s.quickAccessButton;
    return std::max(dp(20), dp(std::max(20, v)));
}

int RibbonCommandSearchButton::iconExtent() const {
    const RibbonStyle s = resolveRibbon(theme(), RibbonDensity::Normal);
    const int v = iconDp_ > 0 ? iconDp_ : s.quickAccessIcon;
    return std::max(1, std::min(buttonSize() - dp(2), dp(std::max(12, v))));
}

void RibbonCommandSearchButton::setButtonSize(int logicalPx) {
    if (sizeDp_ == logicalPx) return;
    sizeDp_ = std::max(0, logicalPx);
    updateGeometry();
    update();
}

void RibbonCommandSearchButton::setIconExtent(int logicalPx) {
    if (iconDp_ == logicalPx) return;
    iconDp_ = std::max(0, logicalPx);
    update();
}

Size RibbonCommandSearchButton::sizeHint() const {
    const int sd = buttonSize();
    return Size(sd, sd);
}

void RibbonCommandSearchButton::notifyStyleChanged() {
    updateGeometry();
    update();
}

bool RibbonCommandSearchButton::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const RibbonStyle& s = resolveRibbon(theme(), RibbonDensity::Normal);
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect r = rect();
    if (r.isEmpty()) return false;
    out.rect = r;
    out.radius = ribbonQatRadiusLogical(r, scaleFactor());
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void RibbonCommandSearchButton::paint(Canvas& c) {
    const Rect r = rect();
    if (r.isEmpty()) return;
    const RibbonStyle& s = resolveRibbon(theme(), RibbonDensity::Normal);
    const bool en = isEnabled();
    const int radius = ribbonQatRadiusLogical(r, c.scaleFactor());
    if (en && (hover01_ > 0.001f || press01_ > 0.001f)) {
        Color bg = detail::mix01(Color(s.btnBgHover.r, s.btnBgHover.g, s.btnBgHover.b, 0), s.btnBgHover, hover01_);
        if (press01_ > 0.001f) bg = detail::mix01(bg, s.btnBgPressed, press01_);
        if (bg.a > 0) c.fillRoundRect(r, radius, bg);
    }

    const Color fg = !en ? s.textDisabled : detail::mix01(s.tabText, s.text, pressed_ ? 1.f : hover01_);
    const int lw = std::max(dp(2), visualStroke(c, 2));
    const int footprint = std::max(dp(12), iconExtent());
    const float side = static_cast<float>(footprint) / 0.84f;
    const float radiusLens = side * 0.30f;
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f - side * 0.06f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f - side * 0.06f;
    const int lensD = std::max(2, static_cast<int>(radiusLens * 2.f));
    const Rect lens(static_cast<int>(cx - radiusLens), static_cast<int>(cy - radiusLens), lensD, lensD);
    c.strokeEllipse(lens, fg, lw);
    const float k = radiusLens * 0.7071f;
    const Point from(cx + k, cy + k);
    c.drawLine(from, Point(from.x + side * 0.34f, from.y + side * 0.34f), fg, lw);
}

bool RibbonCommandSearchButton::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left || !rect().contains(e.pos())) return false;
    pressed_ = true;
    const Motion m{theme().motionFastMs, ease::outCubic()};
    detail::animateTo01(this, press01_, 1.f, m);
    update();
    e.accept();
    return true;
}

bool RibbonCommandSearchButton::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    detail::animate01(this, press01_, false, Motion{theme().motionFastMs, ease::outCubic()});
    update();
    const bool inside = rect().contains(e.pos());
    e.accept();
    if (inside) clicked.emit();
    return true;
}

bool RibbonCommandSearchButton::mouseMoveEvent(MouseEvent& e) {
    const bool on = isEnabled() && rect().contains(e.pos());
    if (on != hovered_) {
        hovered_ = on;
        detail::animate01(this, hover01_, on, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
    return true;
}

void RibbonCommandSearchButton::enterEvent() {
    hovered_ = isEnabled();
    if (!hovered_) return;
    detail::animateTo01(this, hover01_, 1.f, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

void RibbonCommandSearchButton::leaveEvent() {
    hovered_ = false;
    pressed_ = false;
    detail::animate01(this, hover01_, false, Motion{theme().motionFastMs, ease::outCubic()});
    detail::animate01(this, press01_, false, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

Rect RibbonQuickAccessBar::glowRect(int kind, int index) const {
    if (kind == 1) return index >= 0 && index < visibleCount() ? itemRect(index) : Rect();
    if (kind == 2) return overflowRect();
    if (kind == 3) return customizeRect();
    return Rect();
}

bool RibbonQuickAccessBar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    Rect target;
    float strength = 0.f;
    if (press01_ > 0.001f && lastPressKind_ != 0) {
        target = glowRect(lastPressKind_, lastPressIndex_);
        strength = press01_ * 0.85f;
    }
    if (hover01_ > 0.001f && lastHoverKind_ != 0) {
        const float hs = hover01_ * 0.45f;
        if (hs > strength) {
            const Rect hr = glowRect(lastHoverKind_, lastHoverIndex_);
            if (!hr.isEmpty()) {
                target = hr;
                strength = hs;
            }
        }
    }
    if (target.isEmpty() || strength <= 0.001f) return false;
    const RibbonStyle& s = resolveRibbon(theme(), RibbonDensity::Normal);
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    out.rect = target;
    out.radius = ribbonQatRadiusLogical(target, scaleFactor());
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void RibbonQuickAccessBar::paint(Canvas& c) {
    const RibbonStyle& s = resolveRibbon(theme(), RibbonDensity::Normal);
    const bool en = isEnabled();
    // 图标一档固定（PipeUI _iconExtent），不再按按钮边长折比例
    const int iconPx = iconSide();
    const auto hoverColor = detail::mix01(s.btnBgHover.withAlpha(0), s.btnBgHover, hover01_);
    auto paintCell = [&](const Rect& r, int idx, bool checked, IconId icon,
                         ImageRef bitmap, bool available) {
        const int radius = ribbonQatRadiusLogical(r, c.scaleFactor());
        if (en && idx >= 0 && pressed_ == idx) c.fillRoundRect(r, radius, s.btnBgPressed);
        else if (en && idx >= 0 && checked) c.fillRoundRect(r, radius, s.btnBgChecked);
        else if (en && lastHoverKind_ == 1 && lastHoverIndex_ == idx && hoverColor.a)
            c.fillRoundRect(r, radius, hoverColor);
        if (bitmap) {
            const Rect dst(r.x + (r.w - iconPx) / 2, r.y + (r.h - iconPx) / 2,
                           iconPx, iconPx);
            c.drawImage(bitmap, Rect(0, 0, bitmap->width, bitmap->height), dst, 1.f,
                        ImageQuality::Box);
            return;
        }
        if (icon == IconId::None) return;
        const PathRef g = iconPaintGeometry(icon, iconPx, std::max(1.f, iconPx / 10.f));
        if (!g) return;
        const Rect ib = g->bounds;
        const float inkCy = ib.y + static_cast<float>(ib.h) / 2.f;
        const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) / 2.f;
        c.fillPath(g,
                   Point(static_cast<float>(r.x + (r.w - iconPx) / 2), cy - inkCy),
                   !en || !available ? s.textDisabled : (checked ? s.tabIndicator : s.icon));
    };
    const int n = visibleCount();
    for (int i = 0; i < n; ++i) {
        const RibbonQuickAccessModel::Item& q = model_->displayItem(i);
        paintCell(itemRect(i), i, q.checked, q.icon, q.bitmapIcon, q.enabled);
    }
    const Rect o = overflowRect();
    if (!o.isEmpty()) {
        const float hotOverflow = en && lastHoverKind_ == 2 ? hover01_ : 0.f;
        const bool pressOverflow = en && pressed_ == -1 && pressKind_ == 2;
        const int radius = ribbonQatRadiusLogical(o, c.scaleFactor());
        if (pressOverflow) c.fillRoundRect(o, radius, s.btnBgPressed);
        else if (en && lastHoverKind_ == 2 && hoverColor.a) c.fillRoundRect(o, radius, hoverColor);
        const Color fg = !en ? s.textDisabled : detail::mix01(s.icon, s.text, hotOverflow);
        const int r2 = std::max(dp(1), dp(2) / 2 + 1);
        const int cy = o.y + o.h / 2;
        const int cx = o.x + o.w / 2;
        const int g2 = std::max(dp(4), o.w / 4);
        for (int k = -1; k <= 1; ++k) c.fillEllipse(Rect(cx + k * g2 - r2, cy - r2, r2 * 2, r2 * 2), fg);
    }
    // 「▾」自定义快速访问栏：常驻在最后，和「⋯」同一套底色规则
    const Rect cz = customizeRect();
    if (!cz.isEmpty()) {
        const int radius = ribbonQatRadiusLogical(cz, c.scaleFactor());
        if (en && pressedCustomize_) c.fillRoundRect(cz, radius, s.btnBgPressed);
        else if (en && lastHoverKind_ == 3 && hoverColor.a) c.fillRoundRect(cz, radius, hoverColor);
        const Color fg = !en ? s.textDisabled : detail::mix01(s.icon, s.text, pressedCustomize_ ? 1.f : lastHoverKind_ == 3 ? hover01_ : 0.f);
        const int px = std::max(dp(8), cz.w * 45 / 100);
        if (const PathRef g = iconPaintGeometry(IconId::ChevronDown, px, std::max(1.f, px / 9.f))) {
            const Rect ib = g->bounds;
            const float inkCy = ib.y + static_cast<float>(ib.h) / 2.f;
            const float cy = static_cast<float>(cz.y) + static_cast<float>(cz.h) / 2.f;
            c.fillPath(g, Point(static_cast<float>(cz.x + (cz.w - px) / 2), cy - inkCy), fg);
        }
    }
}

bool RibbonQuickAccessBar::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    const Motion m{theme().motionFastMs, ease::outCubic()};
    for (int i = 0; i < visibleCount(); ++i) {
        if (itemRect(i).contains(e.pos())) {
            pressed_ = i;
            pressKind_ = lastPressKind_ = 1;
            pressIndex_ = lastPressIndex_ = i;
            detail::animateTo01(this, press01_, 1.f, m);
            update();
            e.accept();
            return true;
        }
    }
    const Rect o = overflowRect();
    if (!o.isEmpty() && o.contains(e.pos())) {
        pressed_ = -1;
        hoveredOverflow_ = 1;
        pressKind_ = lastPressKind_ = 2;
        pressIndex_ = lastPressIndex_ = 0;
        detail::animateTo01(this, press01_, 1.f, m);
        update();
        e.accept();
        return true;
    }
    const Rect cz = customizeRect();
    if (!cz.isEmpty() && cz.contains(e.pos())) {
        pressedCustomize_ = true;
        hoveredCustomize_ = true;
        pressKind_ = lastPressKind_ = 3;
        pressIndex_ = lastPressIndex_ = 0;
        detail::animateTo01(this, press01_, 1.f, m);
        update();
        e.accept();
        return true;
    }
    return false;
}

bool RibbonQuickAccessBar::mouseReleaseEvent(MouseEvent& e) {
    const Motion m{theme().motionFastMs, ease::outCubic()};
    if (pressed_ >= 0) {
        const int i = pressed_;
        pressed_ = -1;
        pressKind_ = 0;
        detail::animate01(this, press01_, false, m);
        update();
        if (isEnabled() && i < visibleCount() && itemRect(i).contains(e.pos()) && model_->displayItem(i).enabled)
            clicked.emit(model_->displayItem(i).id);
        e.accept();
        return true;
    }
    if (hoveredOverflow_ == 1) {
        hoveredOverflow_ = -1;
        pressKind_ = 0;
        detail::animate01(this, press01_, false, m);
        update();
        const Rect o = overflowRect();
        if (!o.isEmpty() && o.contains(e.pos())) overflowClicked.emit(0);
        e.accept();
        return true;
    }
    if (pressedCustomize_) {
        pressedCustomize_ = false;
        pressKind_ = 0;
        detail::animate01(this, press01_, false, m);
        update();
        const Rect cz = customizeRect();
        e.accept();
        if (!cz.isEmpty() && cz.contains(e.pos())) customizeClicked.emit();
        return true;
    }
    return false;
}

bool RibbonQuickAccessBar::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) {
        if (hovered_ != -1 || hoveredOverflow_ != -1 || hoveredCustomize_ || hover01_ > 0.001f) leaveEvent();
        return false;
    }
    int hot = -1;
    for (int i = 0; i < visibleCount(); ++i) {
        if (itemRect(i).contains(e.pos())) {
            hot = i;
            break;
        }
    }
    const Rect o = overflowRect();
    const int hovOver = (!o.isEmpty() && o.contains(e.pos())) ? 1 : -1;
    const Rect cz = customizeRect();
    const bool hovCz = !cz.isEmpty() && cz.contains(e.pos());
    if (hot != hovered_ || hovOver != hoveredOverflow_ || hovCz != hoveredCustomize_) {
        hovered_ = hot;
        hoveredOverflow_ = hovOver;
        hoveredCustomize_ = hovCz;
        int kind = 0;
        int index = -1;
        if (hot >= 0) { kind = 1; index = hot; }
        else if (hovOver == 1) { kind = 2; index = 0; }
        else if (hovCz) { kind = 3; index = 0; }
        if (kind != 0) {
            lastHoverKind_ = kind;
            lastHoverIndex_ = index;
            detail::fadeIn01(this, hover01_, Motion{theme().motionFastMs, ease::outCubic()});
        } else {
            detail::animate01(this, hover01_, false, Motion{theme().motionFastMs, ease::outCubic()});
        }
        setCursor(hot >= 0 || hovOver == 1 || hovCz ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    return false;
}

void RibbonQuickAccessBar::leaveEvent() {
    if (hovered_ == -1 && hoveredOverflow_ == -1 && pressed_ == -1 && !hoveredCustomize_ &&
        !pressedCustomize_ && hover01_ <= 0.001f && press01_ <= 0.001f)
        return;
    hovered_ = -1;
    hoveredOverflow_ = -1;
    pressed_ = -1;
    hoveredCustomize_ = false;
    pressedCustomize_ = false;
    pressKind_ = 0;
    const Motion m{theme().motionFastMs, ease::outCubic()};
    detail::animate01(this, hover01_, false, m);
    detail::animate01(this, press01_, false, m);
    update();
}

} // namespace nui
