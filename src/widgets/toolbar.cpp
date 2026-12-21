// NakedUI - 工具条实现
//
// 布局不是"随便摆"，而是照 Qt QToolBar 的三条规则来（改之前先看注释里的因果）：
//   1. 从左往右按内容宽摆（不拉伸）。**只有 Spacer 吃剩余空间**，其余项宽 = 内容宽。
//   2. 摆不下时，从**末尾**开始把项收进溢出按钮（Qt 的 extension button），
//      不是横向滚动：滚动会让"常用项在视野外"，溢出按钮至少能一眼看到还有东西。
//   3. 溢出按钮本身也要占宽度，所以"要不要溢出"是按 `可用宽 - 溢出按钮宽` 判的；
//      先按全放得下算，放不下才把这一块预留出来 —— 这一步顺序反了就会出现
//      "刚好差 20px 时不溢出、但溢出按钮把最后一项盖住"。
#include "nakedui/widgets/toolbar.h"
#include "nakedui/core/command.h"

#include "nakedui/core/color_util.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "motion_util.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace nui {

namespace {
// 下拉箭头那一小块（dp）：画得窄，但命中是独立的一块，不跟按钮主体抢
constexpr int kArrowRoom = 14;
constexpr int kMinButtonLen = 22;
} // namespace

Toolbar::Toolbar(Orientation o, Widget* parent) : Widget(parent), orientation_(o) {}

// ------------------------------------------------------------------ 加东西

int Toolbar::append(Item it) {
    items_.push_back(std::move(it));
    invalidate();
    syncWidgets();
    return static_cast<int>(items_.size()) - 1;
}

int Toolbar::addButton(int id, const std::string& text, IconId icon, const std::string& tooltip) {
    Item it;
    it.kind = Kind::Button;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(std::move(it));
}

int Toolbar::addToggle(int id, const std::string& text, IconId icon, const std::string& tooltip) {
    Item it;
    it.kind = Kind::Toggle;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.tooltip = tooltip;
    return append(std::move(it));
}

int Toolbar::addDropDown(int id, const std::string& text, IconId icon, std::vector<MenuItem> items,
                         const std::string& tooltip) {
    Item it;
    it.kind = Kind::DropDown;
    it.id = id;
    it.text = text;
    it.icon = icon;
    it.menu = std::move(items);
    it.tooltip = tooltip;
    return append(std::move(it));
}

int Toolbar::addSeparator() {
    Item it;
    it.kind = Kind::Separator;
    return append(std::move(it));
}

int Toolbar::addSpacer() {
    Item it;
    it.kind = Kind::Spacer;
    return append(std::move(it));
}

int Toolbar::addWidget(Widget* w) {
    Item it;
    it.kind = Kind::Widget;
    it.widget = w;
    if (w) w->setParent(this);
    return append(std::move(it));
}

void Toolbar::setCommands(CommandRegistry& registry, std::vector<int> ids) {
    clear();
    commandsBound_ = true;
    auto refresh = [this, &registry, ids = std::move(ids)] {
        const int selected = isButtonLike(current_) ? items_[current_].id : 0;
        std::vector<Item> next;
        for (int id : ids) {
            Item item;
            if (!id) {
                if (next.empty() || next.back().kind == Kind::Separator) continue;
                item.kind = Kind::Separator;
            } else {
                const auto* action = registry.find(id);
                if (!action || !registry.visibleForRole(*action)) continue;
                item.kind = action->kind == ActionKind::Toggle ? Kind::Toggle : Kind::Button;
                item.id = id;
                item.text = action->text;
                item.tooltip = action->tooltip.empty() ? action->text : action->tooltip;
                item.icon = action->icon;
                item.bitmapIcon = action->bitmapIcon;
                item.enabled = action->enabled;
                item.checked = action->checked;
            }
            next.push_back(std::move(item));
        }
        if (!next.empty() && next.back().kind == Kind::Separator) next.pop_back();
        items_ = std::move(next);
        current_ = indexOfId(selected);
        hovered_ = pressed_ = lastHoverItem_ = lastPressItem_ = -1;
        invalidate();
        updateGeometry();
        update();
    };
    actionsChanged_ = registry.changed.scopedConnect(guard(), refresh);
    actionTriggered_ = clicked.scopedConnect(registry.guard(), [&registry](int id) { registry.trigger(id); });
    actionsClosing_ = registry.closing.scopedConnect(guard(), [this] { clear(); });
    refresh();
}

void Toolbar::clear() {
    commandsBound_ = false;
    actionsChanged_.disconnect();
    actionTriggered_.disconnect();
    actionsClosing_.disconnect();
    for (Item& it : items_) {
        if (it.kind == Kind::Widget && it.widget) {
            it.widget->setParent(nullptr);  // 释放所有权前先摘掉，避免析构里再动 items_
            delete it.widget;
            it.widget = nullptr;
        }
    }
    items_.clear();
    hovered_ = -1;
    pressed_ = -1;
    hover01_ = press01_ = 0.f;
    lastHoverItem_ = lastPressItem_ = -1;
    current_ = -1;
    invalidate();
}

// ------------------------------------------------------------------ 条目属性

int Toolbar::indexOfId(int id) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id == id && items_[i].kind != Kind::Separator && items_[i].kind != Kind::Spacer) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Toolbar::setItemEnabled(int id, bool on) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].enabled == on) return;
    items_[static_cast<size_t>(i)].enabled = on;
    if (!on && pressed_ == i) {
        pressed_ = -1;
        detail::animate01(this, press01_, false, style().press);
    }
    // 可用性会改文字/图标颜色，也可能改宽度（禁用态的量宽口径不同）：
    // 只 update() 的话布局缓存还是旧的，界面上会留着上一次的灰/亮状态。
    invalidate();
    update();
}

bool Toolbar::isItemEnabled(int id) const {
    const int i = indexOfId(id);
    return i >= 0 && items_[static_cast<size_t>(i)].enabled;
}

void Toolbar::setItemChecked(int id, bool on) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].checked == on) return;
    items_[static_cast<size_t>(i)].checked = on;
    invalidate();
    update();
}

bool Toolbar::isItemChecked(int id) const {
    const int i = indexOfId(id);
    return i >= 0 && items_[static_cast<size_t>(i)].checked;
}

void Toolbar::setItemText(int id, const std::string& text) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].text == text) return;
    items_[static_cast<size_t>(i)].text = text;
    invalidate();
    update();
}

std::string Toolbar::itemText(int id) const {
    const int i = indexOfId(id);
    return i >= 0 ? items_[static_cast<size_t>(i)].text : std::string();
}

void Toolbar::setItemIcon(int id, IconId icon) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].icon == icon) return;
    items_[static_cast<size_t>(i)].icon = icon;
    invalidate();
    update();
}

IconId Toolbar::itemIcon(int id) const {
    const int i = indexOfId(id);
    return i >= 0 ? items_[static_cast<size_t>(i)].icon : IconId::None;
}

void Toolbar::setItemBitmapIcon(int id, const ImageRef& bitmap) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].bitmapIcon = bitmap;
    invalidate();
    update();
}

ImageRef Toolbar::itemBitmapIcon(int id) const {
    const int i = indexOfId(id);
    return i >= 0 ? items_[static_cast<size_t>(i)].bitmapIcon : ImageRef{};
}

void Toolbar::setItemToolTip(int id, const std::string& tip) {
    const int i = indexOfId(id);
    if (i < 0) return;
    items_[static_cast<size_t>(i)].tooltip = tip;
    if (hovered_ == i) setToolTip(tip);
}

void Toolbar::setDropDownItems(int id, std::vector<MenuItem> items) {
    const int i = indexOfId(id);
    if (i < 0 || items_[static_cast<size_t>(i)].kind != Kind::DropDown) return;
    items_[static_cast<size_t>(i)].menu = std::move(items);
    invalidate();
    update();
}

bool Toolbar::hasDropDown(int id) const {
    const int i = indexOfId(id);
    return i >= 0 && items_[static_cast<size_t>(i)].kind == Kind::DropDown;
}

// ------------------------------------------------------------------ 外观

void Toolbar::setOrientation(Orientation o) {
    if (orientation_ == o) return;
    orientation_ = o;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setButtonStyle(ButtonStyle s) {
    if (buttonStyle_ == s) return;
    buttonStyle_ = s;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setIconSize(int logicalPx) {
    if (iconSize_ == logicalPx) return;
    iconSize_ = logicalPx;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setFontSize(int pointSize) {
    if (fontSize_ == pointSize) return;
    fontSize_ = pointSize;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setItemHeight(int logicalPx) {
    if (itemHeight_ == logicalPx) return;
    itemHeight_ = logicalPx;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setOverflowEnabled(bool on) {
    if (overflowEnabled_ == on) return;
    overflowEnabled_ = on;
    invalidate();
    update();
}

void Toolbar::setWrapEnabled(bool on) {
    if (wrapEnabled_ == on) return;
    wrapEnabled_ = on;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setPreferredRows(int rows) {
    rows = std::max(1, rows);
    if (preferredRows_ == rows) return;
    preferredRows_ = rows;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setMaxRows(int rows) {
    rows = std::max(0, rows);
    if (maxRows_ == rows) return;
    maxRows_ = rows;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::setCenterWidgets(bool on) {
    if (centerWidgets_ == on) return;
    centerWidgets_ = on;
    syncWidgets();
    update();
}

void Toolbar::setStyle(const ToolbarStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

void Toolbar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    invalidate();
    updateGeometry();
    syncWidgets();
    update();
}

const ToolbarStyle& Toolbar::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveToolbar(theme());
    }
    return style_;
}

void Toolbar::notifyStyleChanged() {
    styleDirty_ = true;
    invalidate();
    Widget::notifyStyleChanged();  // 顺带 updateGeometry + update
}

void Toolbar::invalidate() const {
    layoutDirty_ = true;
    cachedWidth_ = -1;
    cachedHeight_ = -1;
}

// ------------------------------------------------------------------ 度量

int Toolbar::currentHeight() const {
    const ToolbarStyle& s = style();
    int v = itemHeight_ > 0 ? itemHeight_ : s.height;
    // 图标在上、文字在下时，单行内容比普通按钮高出"图标 + 间距 + 文字"两行；
    // 之前 textUnderExtra 只有字段没人用，按钮命中区 / hover 底片只有 28dp，比图标+文字还矮，
    // 悬停底只盖住中间一条。显式 setItemHeight() 时以调用方给的整高为准。
    if (itemHeight_ <= 0 && buttonStyle_ == ButtonStyle::TextUnderIcon) {
        v += std::max(0, s.textUnderExtra);
    }
    return std::max(1, dp(v));
}

int Toolbar::currentIconSize() const {
    const int v = iconSize_ > 0 ? iconSize_ : style().iconSize;
    return std::max(1, dp(v));
}

int Toolbar::textWidth(int index) const {
    const Item& it = items_[static_cast<size_t>(index)];
    if (it.text.empty()) return 0;
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : style().fontSize;
    return measureTextStandalone(it.text, f, scaleFactor()).w;
}

int Toolbar::naturalLength(int index) const {
    const Item& it = items_[static_cast<size_t>(index)];
    const ToolbarStyle& s = style();
    const int gap = dp(std::max(0, s.gap));
    switch (it.kind) {
    case Kind::Separator:
        // 两侧各留一档缝 + 1 根线；作为"分组"它得比普通缝更显眼
        return gap * 2 + std::max(1, dp(1));
    case Kind::Spacer:
        return 0;  // 弹性：由剩余空间决定，见 ensureLayout
    case Kind::Widget:
        if (!it.widget) return 0;
        // 真控件按"要多少给多少"：preferredSize() = 固定尺寸 > max(sizeHint, minimumSize)。
        // 用 sizeHint 会漏掉只 setFixedSize 过的控件（如状态栏里的滑块），
        // 那些控件 sizeHint 是 0×0，条目宽就塌成 0，看着像"滑块没了"。
        return orientation_ == Orientation::Horizontal
                   ? it.widget->preferredSize().w
                   : it.widget->preferredSize().h;
    default:
        break;
    }

    const int pad = dp(std::max(0, s.btnPadX)) * 2;
    const int icon = currentIconSize();
    const int tw = textWidth(index);
    const bool hasIcon = it.icon != IconId::None || static_cast<bool>(it.bitmapIcon);
    int content = 0;
    switch (buttonStyle_) {
    case ButtonStyle::IconOnly:
        // 只画图标时文字不参与宽度（Qt 也是这样）；没图标就退化成文字按钮
        content = hasIcon ? icon : tw;
        break;
    case ButtonStyle::TextOnly:
        content = tw > 0 ? tw : (hasIcon ? icon : 0);
        break;
    case ButtonStyle::TextUnderIcon:
        content = std::max(hasIcon ? icon : 0, tw);
        break;
    case ButtonStyle::TextBesideIcon:
        // 没有文字时不该给图标留 iconGap：留了就是"左边图标、右边一截空白"，
        // 图标看着偏左（gallery 第一排就是这种空文字按钮）。
        content = (hasIcon ? icon + (tw > 0 ? dp(std::max(0, s.iconGap)) : 0) : 0) + tw;
        break;
    }
    if (it.kind == Kind::DropDown) content += dp(kArrowRoom);
    return std::max(content + pad, dp(std::max(kMinButtonLen, s.iconSize + 8)));
}

// ------------------------------------------------------------------ 布局

void Toolbar::ensureLayout() const {
    const int w = width();
    const int h = height();
    // 缓存键必须带**两侧**尺寸：竖向摆法要靠宽来居中，横向摆法要靠高来居中，
    // 只盯宽度会出现"高度变了但 y/高没重算"，表现就是文字被底板边缘切掉
    if (!layoutDirty_ && cachedWidth_ == w && cachedHeight_ == h && rects_.size() == items_.size()) return;
    layoutDirty_ = false;
    cachedWidth_ = w;
    cachedHeight_ = h;

    const size_t n = items_.size();
    rects_.assign(n, Rect());
    hidden_.assign(n, false);
    overflowRect_ = Rect();
    rowsUsed_ = 1;
    if (n == 0) return;

    const ToolbarStyle& s = style();
    const bool horiz = orientation_ == Orientation::Horizontal;
    const int total = horiz ? w : h;
    const int cross = horiz ? h : w;
    if (total <= 0 || cross <= 0) return;

    const int outer = dp(std::max(0, s.padX));
    const int gap = dp(std::max(0, s.gap));
    const int avail = std::max(0, total - outer * 2);
    const int crossItem = std::min(cross, currentHeight());

    std::vector<int> len(n, 0);
    for (size_t i = 0; i < n; ++i) len[i] = std::max(0, naturalLength(static_cast<int>(i)));

    // ---------------- 自动换行：先换行，换到头才收「»」 ----------------
    // 行数由**给到的高度**算：第一行要 crossItem，之后每行多要 gap + crossItem。
    // 行数 <= 1 时直接落到下面的单行逻辑（与 v1.38 逐像素一致）。
    const int rowPitch = crossItem + gap;
    int rowsFit = rowPitch > 0 ? (cross - crossItem) / rowPitch + 1 : 1;
    if (rowsFit < 1) rowsFit = 1;
    if (maxRows_ > 0) rowsFit = std::min(rowsFit, maxRows_);
    if (wrapEnabled_ && rowsFit > 1) {
        const int owDock = dp(std::max(1, s.overflowWidth));
        const int reserve = owDock + gap;
        // 溢出条是贴右边缘的整高竖条：出现时所有行都要为它让出右侧空间
        const int reserveAll = std::max(0, reserve - outer);
        const int reserveLast = reserve;
        std::vector<int> rowOf(n, -1);

        // 排一遍：mode 0=不预留，1=只在最后一行预留，2=每行都预留（贴边整高溢出条）
        auto packRows = [&](int mode) -> int {
            for (size_t i = 0; i < n; ++i) rowOf[i] = -1;
            int r = 0;
            int used = 0;
            bool rowEmpty = true;
            for (size_t i = 0; i < n; ++i) {
                const int l = items_[i].kind == Kind::Spacer ? 0 : len[i];
                const int cut = (mode == 2 || (mode == 1 && r == rowsFit - 1))
                                    ? (mode == 2 ? reserveAll : reserveLast)
                                    : 0;
                const int budget = std::max(0, avail - cut);
                if (!rowEmpty && used + gap + l > budget) {
                    if (r + 1 >= rowsFit) return static_cast<int>(i);  // 行用完了：后面的收进「»
                    ++r;
                    used = 0;
                    rowEmpty = true;
                }
                rowOf[i] = r;
                used += rowEmpty ? l : gap + l;
                rowEmpty = false;
            }
            return static_cast<int>(n);
        };

        int keep = packRows(0);
        bool overflow = false;
        if (keep < static_cast<int>(n)) {
            if (overflowEnabled_) {
                overflow = true;
                keep = packRows(2);
            }
            for (int i = keep; i < static_cast<int>(n); ++i) hidden_[static_cast<size_t>(i)] = true;
        }

        // 用到的行数 = 最后一项所在行 + 1（末尾若全被收起，不去占空行）
        int usedRows = 1;
        for (int i = 0; i < keep; ++i) usedRows = std::max(usedRows, rowOf[static_cast<size_t>(i)] + 1);
        rowsUsed_ = usedRows;
        const int block = usedRows * crossItem + (usedRows - 1) * gap;
        const int start = (cross - block) / 2;   // 整块在 cross 方向居中（单行时等于 (cross-crossItem)/2）

        int i = 0;
        while (i < keep) {
            const int r = rowOf[static_cast<size_t>(i)];
            int j = i;
            while (j < keep && rowOf[static_cast<size_t>(j)] == r) ++j;

            // 这一行的自然宽：只有最后一行（被截断那一行）会有剩余空间给弹性空白
            int usedW = gap * (j - i - 1);
            int spacers = 0;
            for (int k = i; k < j; ++k) {
                if (items_[static_cast<size_t>(k)].kind == Kind::Spacer) ++spacers;
                else usedW += len[static_cast<size_t>(k)];
            }
            const int budget = overflow ? std::max(0, avail - reserveAll) : avail;
            const int leftover = std::max(0, budget - usedW);
            int perSpacer = 0;
            int remSpacer = 0;
            if (spacers > 0 && leftover > 0) {
                perSpacer = leftover / spacers;
                remSpacer = leftover % spacers;
            }

            const int rowOrigin = start + r * (crossItem + gap);
            int cursor = outer;
            int si = 0;
            for (int k = i; k < j; ++k) {
                const Item& it = items_[static_cast<size_t>(k)];
                int l = len[static_cast<size_t>(k)];
                if (it.kind == Kind::Spacer) {
                    l = perSpacer + (si == spacers - 1 ? remSpacer : 0);
                    ++si;
                    if (l <= 0) {
                        cursor += gap;  // 与单行一致：收成 0 宽就不留额外的缝
                        continue;
                    }
                    rects_[static_cast<size_t>(k)] = horiz ? Rect(cursor, rowOrigin, l, crossItem)
                                                           : Rect(rowOrigin, cursor, crossItem, l);
                    cursor += l + gap;
                    continue;
                }
                if (horiz) {
                    const int ch = (it.kind == Kind::Widget && it.widget)
                                       ? std::min(crossItem, std::max(std::max(1, it.widget->sizeHint().h),
                                                                      it.widget->minimumSize().h))
                                       : crossItem;
                    rects_[static_cast<size_t>(k)] = Rect(cursor, rowOrigin + (crossItem - ch) / 2, l, ch);
                } else {
                    const int cw = (it.kind == Kind::Widget && it.widget)
                                       ? std::min(crossItem, std::max(std::max(1, it.widget->sizeHint().w),
                                                                      it.widget->minimumSize().w))
                                       : crossItem;
                    rects_[static_cast<size_t>(k)] = Rect(rowOrigin + (crossItem - cw) / 2, cursor, cw, l);
                }
                cursor += l + gap;
            }
            i = j;
        }

        // 溢出按钮：贴右边缘、贯通整高（竖向时贴底边贯通整宽）
        if (overflow) {
            const int ow = std::max(1, owDock);
            overflowRect_ = horiz ? Rect(total - ow, 0, ow, cross)
                                  : Rect(0, total - ow, cross, ow);
        }
        return;
    }

    // "前 keep 项排下来要占多少"——含项间缝。n 很小，直接每次数一遍，
    // 比维护增量求和更不容易在"隐藏后缝没了"上算错
    auto needFor = [&](int keep) -> int {
        long long acc = 0;
        for (int i = 0; i < keep; ++i) acc += len[static_cast<size_t>(i)];
        if (keep > 1) acc += static_cast<long long>(gap) * (keep - 1);
        return static_cast<int>(std::min<long long>(acc, 1 << 28));
    };

    // 第一步：全放得下吗？放不下才把溢出按钮的宽度预留出来（顺序反过来会盖住最后一项）
    bool overflow = false;
    int reserve = 0;
    const int owDock = dp(std::max(1, s.overflowWidth));
    if (needFor(static_cast<int>(n)) > avail && overflowEnabled_) {
        overflow = true;
        // 溢出按钮贴右边缘贯通整高，不再吃右侧 outer 留白；预留量相应扣掉 outer
        reserve = std::max(0, owDock + gap - outer);
    }
    const int budget = std::max(0, avail - reserve);

    int keep = static_cast<int>(n);
    while (keep > 0 && needFor(keep) > budget) {
        --keep;
        // 末尾的弹性空白先丢：它本来就是"填充剩余"的角色，留着也占不到空间
        while (keep > 0 && items_[static_cast<size_t>(keep - 1)].kind == Kind::Spacer) --keep;
    }
    for (int i = keep; i < static_cast<int>(n); ++i) hidden_[static_cast<size_t>(i)] = true;

    // 剩余空间分给弹性空白（均分，余数给最后一个）
    long long freeSpace = static_cast<long long>(avail) - needFor(keep) - reserve;
    if (freeSpace < 0) freeSpace = 0;
    int spacers = 0;
    for (int i = 0; i < keep; ++i) {
        if (items_[static_cast<size_t>(i)].kind == Kind::Spacer) ++spacers;
    }
    int perSpacer = 0;
    int remSpacer = 0;
    if (spacers > 0 && freeSpace > 0) {
        perSpacer = static_cast<int>(freeSpace / spacers);
        remSpacer = static_cast<int>(freeSpace % spacers);
    }

    // 单行工具条：按钮在 cross 方向铺满"工具栏高度 - 上下各 3dp 内边距"。
    // 自然高度时正好等于 currentHeight()（sizeHint 就是 currentHeight + 6dp）；
    // 被外层布局拉高时按钮也随之增高，hover / 按下底片与命中区一起铺满，而不是固定高度的中间一条。
    const int singlePad = dp(3);
    const int singleCross = std::max(1, cross - singlePad * 2);
    int cursor = outer;
    int si = 0;
    for (int i = 0; i < keep; ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        int l = len[static_cast<size_t>(i)];
        if (it.kind == Kind::Spacer) {
            l = perSpacer + (si == spacers - 1 ? remSpacer : 0);
            ++si;
        }
        if (l <= 0 && it.kind == Kind::Spacer) {
            cursor += gap;  // 收成 0 宽的弹性空白：不留缝，否则会多出一条莫名的空档
            continue;
        }
        if (horiz) {
            const int ch = (it.kind == Kind::Widget && it.widget)
                               ? std::min(singleCross, std::max(std::max(1, it.widget->sizeHint().h),
                                                                it.widget->minimumSize().h))
                               : singleCross;
            rects_[static_cast<size_t>(i)] = Rect(cursor, (cross - ch) / 2, l, ch);
        } else {
            const int cw = (it.kind == Kind::Widget && it.widget)
                               ? std::min(singleCross, std::max(std::max(1, it.widget->sizeHint().w),
                                                                it.widget->minimumSize().w))
                               : singleCross;
            rects_[static_cast<size_t>(i)] = Rect((cross - cw) / 2, cursor, cw, l);
        }
        cursor += l + gap;
    }

    // 溢出按钮：贴右边缘、贯通整高（竖向时贴底边贯通整宽）
    if (overflow) {
        const int ow = std::max(1, owDock);
        if (horiz) {
            overflowRect_ = Rect(total - ow, 0, ow, cross);
        } else {
            overflowRect_ = Rect(0, total - ow, cross, ow);
        }
    }
}

void Toolbar::syncWidgets() {
    ensureLayout();
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        if (it.kind != Kind::Widget || !it.widget) continue;
        const bool visible = !hidden_[i] && !rects_[i].isEmpty();
        it.widget->setVisible(visible);
        if (visible) {
            Rect g = rects_[i];
            if (centerWidgets_) {
                // 按控件自己的 sizeHint 高度在格子里居中：工具条高 54dp、输入框高 26dp 时，
                // 填满会把输入框拉成一根粗柱子
                const Size hint = it.widget->sizeHint();
                if (hint.h > 0 && hint.h < g.h) {
                    g.y += (g.h - hint.h) / 2;
                    g.h = hint.h;
                }
            }
            it.widget->setGeometry(g);
        }
    }
}

Rect Toolbar::itemRect(int index) const {
    if (index < 0 || index >= static_cast<int>(items_.size())) return Rect();
    ensureLayout();
    const size_t i = static_cast<size_t>(index);
    if (i >= rects_.size() || hidden_[i]) return Rect();
    return rects_[i];
}

Rect Toolbar::dropDownArrowRect(int index) const {
    const Rect r = itemRect(index);
    if (r.isEmpty() || items_[static_cast<size_t>(index)].kind != Kind::DropDown) return Rect();
    const int room = dp(kArrowRoom);
    const bool horiz = orientation_ == Orientation::Horizontal;
    if (horiz) return Rect(r.right() - room, r.y, room, r.h);
    return Rect(r.x, r.bottom() - room, r.w, room);
}

Rect Toolbar::overflowRect() const {
    ensureLayout();
    return overflowRect_;
}

bool Toolbar::isOverflowing() const {
    ensureLayout();
    return !overflowRect_.isEmpty();
}

int Toolbar::rows() const {
    ensureLayout();
    return rowsUsed_;
}

int Toolbar::hiddenCount() const {
    ensureLayout();
    int c = 0;
    for (bool h : hidden_) {
        if (h) ++c;
    }
    return c;
}

int Toolbar::itemAt(const Point& local) const {
    ensureLayout();
    for (size_t i = 0; i < rects_.size(); ++i) {
        if (hidden_[i] || rects_[i].isEmpty()) continue;
        if (rects_[i].contains(local)) return static_cast<int>(i);
    }
    return -1;
}

bool Toolbar::isButtonLike(int index) const {
    if (index < 0 || index >= static_cast<int>(items_.size())) return false;
    const Kind k = items_[static_cast<size_t>(index)].kind;
    return k == Kind::Button || k == Kind::Toggle || k == Kind::DropDown;
}

bool Toolbar::interactive(int index) const {
    return isButtonLike(index) && isEnabled() && items_[static_cast<size_t>(index)].enabled;
}

Size Toolbar::sizeHint() const {
    const ToolbarStyle& s = style();
    const int gap = dp(std::max(0, s.gap));
    int main = 0;
    int cnt = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].kind == Kind::Spacer) continue;
        main += naturalLength(static_cast<int>(i));
        ++cnt;
    }
    main += gap * std::max(0, cnt - 1) + dp(std::max(0, s.padX)) * 2;
    // 换行要靠高度：preferredRows > 1 时按"这么多行"报高，外层才会给足空间
    const int rows = std::max(1, preferredRows_);
    const int cross = rows * currentHeight() + (rows - 1) * gap + dp(6);
    return orientation_ == Orientation::Horizontal ? Size(main, cross) : Size(cross, main);
}

Size Toolbar::minimumSizeHint() const {
    const ToolbarStyle& s = style();
    // 最小宽：溢出按钮 + 一个图标按钮，再不够就该由外层布局压缩了（Qt 同样允许压到只剩 "»"）
    const int oneItem = currentHeight() + dp(std::max(0, s.btnPadX)) * 2;
    const int main = dp(std::max(1, s.overflowWidth)) + oneItem + dp(std::max(0, s.padX)) * 2;
    const int cross = currentHeight() + dp(6);
    return orientation_ == Orientation::Horizontal ? Size(main, cross) : Size(cross, main);
}

// ------------------------------------------------------------------ 绘制

bool Toolbar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    ensureLayout();
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const ToolbarStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;

    int target = -1;
    if (press01_ > 0.001f && lastPressItem_ != -1) target = lastPressItem_;
    else if (hovered_ != -1) target = hovered_;
    else target = lastHoverItem_;

    Rect r;
    if (target == -2) {
        r = overflowRect_;
    } else if (target >= 0 && target < static_cast<int>(items_.size()) &&
               target < static_cast<int>(rects_.size()) && isButtonLike(target) &&
               items_[static_cast<size_t>(target)].enabled) {
        r = rects_[static_cast<size_t>(target)];
    }
    if (r.isEmpty()) return false;
    // 溢出条是直角铺满到工具栏边缘的整高条，光晕也按直角矩形匹配。
    const int glowRadius = target == -2 ? 0 : s.radius;
    const SurfaceGeometry g = makeSurfaceGeometry(r, glowRadius, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void Toolbar::paint(Canvas& c) {
    const ToolbarStyle& s = style();
    const Rect r = rect();
    if (r.isEmpty()) return;
    ensureLayout();

    VisualState st;
    st.enabled = isEnabled();
    st.focused = hasFocus();

    // 1) 底板：圆角面板既裁背景也裁内部内容，避免悬停底片/溢出按钮从圆角外露出直角
    // Canvas 圆角参数是逻辑 dp：面板与按钮圆角都在这里保持逻辑值，统一交给画布换算一次。
    const int panelR = std::max(0, s.panelRadius >= 0 ? s.panelRadius : s.radius);
    const bool clipPanel = !s.shape && panelR > 0;
    if (clipPanel) {
        c.save();
        c.clipRoundRect(r, panelR);
    }
    if (s.shape) {
        s.shape.call(c, r, st);
    } else if (s.bg.a > 0) {
        c.fillRoundRect(r, panelR, c.deriveSurfaceFill(s.bg));
    }
    const int bw = visualStroke(c, s.borderWidth);
    if (s.border.a > 0 && bw > 0) {
        // 面板描边与按钮底片分开取半径：面板要直角时按钮照样是圆的
        c.strokeRoundRect(r.adjusted(0, 0, bw, bw), panelR, s.border, bw);
    }

    // Canvas 的 fillRoundRect / strokeRoundRect 圆角参数是逻辑 dp（画布内部再乘 DPI），
// 这里必须传 style 的逻辑圆角；与 focusGlow 的 makeSurfaceGeometry(..., s.radius, ...) 同口径。
    const int radius = std::max(0, s.radius);
    const int iconPx = currentIconSize();
    const int iconGap = dp(std::max(0, s.iconGap));
    const int padX = dp(std::max(0, s.btnPadX));
    FontSpec font;
    font.family = theme().fontFamily;
    font.pointSize = fontSize_ > 0 ? fontSize_ : s.fontSize;
    // 文字行高按真实字体重一次（"字号 + 6dp"在 125%/150% 下会偏矮，文字底边被底板切掉）
    const int lineH = std::max(1, measureTextStandalone("测", font, scaleFactor()).h);

    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        const size_t k = static_cast<size_t>(i);
        if (hidden_[k]) continue;
        const Rect ir = rects_[k];
        if (ir.isEmpty()) continue;
        const Item& it = items_[k];

        // 2) 分隔条：细线画在项矩形正中间，两端留一点边
        if (it.kind == Kind::Separator) {
            if (s.divider.a == 0) continue;
            const int lineW = std::max(1, dp(1));
            if (orientation_ == Orientation::Horizontal) {
                const int inset = ir.h / 5;
                c.fillRect(Rect(ir.x + (ir.w - lineW) / 2, ir.y + inset, lineW, std::max(1, ir.h - inset * 2)),
                           s.divider);
            } else {
                const int inset = ir.w / 5;
                c.fillRect(Rect(ir.x + inset, ir.y + (ir.h - lineW) / 2, std::max(1, ir.w - inset * 2), lineW),
                           s.divider);
            }
            continue;
        }
        if (it.kind == Kind::Widget || it.kind == Kind::Spacer) continue;  // 真控件自己画

        // 3) 按钮底：hover / 选中先铺满整颗，按下只在上面叠一层。
        //    下拉按钮的"主体"和"右侧箭头"是两块：按下哪块只叠哪块，另一块保持 hover ——
        //    以前 press 分支把 hover 整段跳过，一按下去那颗按钮的 hover 观感就没了。
        const bool en = isEnabled() && it.enabled;
        const bool press = en && pressed_ == i;
        const SurfaceGeometry sgr = makeSurfaceGeometry(ir, radius, 0, false, c.scaleFactor());

        Color bg(0, 0, 0, 0);
        const float h01 = en && lastHoverItem_ == i ? hover01_ : 0.f;
        if (it.checked) bg = mixColor(s.bgChecked, s.bgHover, 0.5f * h01);
        else if (h01 > 0) bg = detail::mix01(Color(s.bgHover.r, s.bgHover.g, s.bgHover.b, 0), s.bgHover, h01);
        if (bg.a > 0) paintSurfaceFill(c, sgr, bg);

        if (press) {
            Rect hit = ir;
            if (it.kind == Kind::DropDown) {
                const Rect ar = dropDownArrowRect(i);
                const int room = dp(kArrowRoom);
                if (pressedOnArrow_ && !ar.isEmpty()) {
                    hit = ar;                       // 箭头自己那一条
                } else if (orientation_ == Orientation::Horizontal) {
                    hit.w = std::max(0, hit.w - room);   // 主体不含箭头
                } else {
                    hit.h = std::max(0, hit.h - room);
                }
            }
            // 裁到命中区、按整颗的圆角填：轮廓和 hover 底严丝合缝，不会在交界处露出缝隙
            if (!hit.isEmpty()) {
                c.save();
                c.clipRect(hit);
                paintSurfaceFill(c, sgr, s.bgPressed);
                c.restore();
            }
        }

        const Color fg = !en ? s.fgDisabled : (it.checked ? s.fgChecked : s.fg);
        const bool hasIcon = it.icon != IconId::None || static_cast<bool>(it.bitmapIcon);
        // 注意 Rect::adjusted(l,t,r,b) 的 r/b 是"从右边/下边减掉多少"，收边要传正数；
        // 传 -padX 会把右边撑出去 padX，内容区等于没缩，图标于是整体右偏一个 padX。
        Rect content = ir.adjusted(padX, 0, padX, 0);
        if (it.kind == Kind::DropDown) {
            // 箭头单独占一条：横向永远从右边抠、竖向从下边抠，
            // 这样 TextUnderIcon 也不会被箭头挤成"图标+文字+箭头"三层
            if (orientation_ == Orientation::Horizontal) content.w = std::max(0, content.w - dp(kArrowRoom));
            else content.h = std::max(0, content.h - dp(kArrowRoom));
        }

        auto drawIcon = [&](const Rect& at, int px) {
            if (!hasIcon || px <= 0) return;
            if (it.bitmapIcon) {
                // 位图优先：缩放到 px 格、居中；禁用态画去饱和副本
                const Rect dst(at.x + (at.w - px) / 2, at.y + (at.h - px) / 2, px, px);
                const ImageRef draw = en ? it.bitmapIcon : grayscaleImage(it.bitmapIcon);
                c.drawImage(draw, Rect(0, 0, draw->width, draw->height), dst, 1.f,
                            ImageQuality::Box);
                return;
            }
            if (const PathRef g = iconPaintGeometry(it.icon, px, std::max(1.f, px / 12.f))) {
                c.fillPath(g, Point(static_cast<float>(at.x + (at.w - px) / 2),
                                    static_cast<float>(at.y + (at.h - px) / 2)),
                           fg);
            }
        };
        auto drawLabel = [&](const Rect& at) {
            if (it.text.empty() || at.w <= 0) return;
            c.setFont(font);
            c.drawText(at, it.text, fg, AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
        };

        if (orientation_ == Orientation::Vertical) {
            // 竖条：一律"图标在上、文字在下"，横排挤不开
            const int textH = it.text.empty() ? 0 : std::max(1, ir.h / 3);
            const int iconAt = ir.y + (ir.h - (hasIcon ? iconPx : 0) - textH) / 2;
            if (hasIcon) drawIcon(Rect(ir.x, iconAt, ir.w, iconPx), iconPx);
            if (textH > 0) drawLabel(Rect(ir.x, iconAt + (hasIcon ? iconPx : 0), ir.w, textH));
        } else {
            switch (buttonStyle_) {
            case ButtonStyle::IconOnly:
                if (hasIcon) {
                    drawIcon(content, iconPx);
                } else {
                    drawLabel(content);
                }
                break;
            case ButtonStyle::TextOnly:
                // 没有文字时退化成图标（与 naturalLength 的 "tw > 0 ? tw : icon" 对齐），
                // 否则图标按钮套 TextOnly 会画成一片空白
                if (!it.text.empty()) drawLabel(content);
                else if (hasIcon) drawIcon(content, iconPx);
                break;
            case ButtonStyle::TextUnderIcon: {
                const bool hasText = !it.text.empty();
                const int textH = hasText ? lineH : 0;
                const int totalH = (hasIcon ? iconPx + (hasText ? iconGap : 0) : 0) + textH;
                const int top = ir.y + (ir.h - totalH) / 2;
                if (hasIcon) drawIcon(Rect(content.x, top, content.w, iconPx), iconPx);
                if (hasText) drawLabel(Rect(content.x, top + (hasIcon ? iconPx + iconGap : 0), content.w, textH));
                break;
            }
            case ButtonStyle::TextBesideIcon: {
                // 空文字 = 图标按钮：图标在 content 里居中（左对齐 + 右侧留 iconGap 会显得偏左）
                if (it.text.empty()) {
                    if (hasIcon) drawIcon(content, iconPx);
                    break;
                }
                int left = content.x;
                if (hasIcon) {
                    drawIcon(Rect(left, ir.y, iconPx, ir.h), iconPx);
                    left += iconPx + iconGap;
                }
                if (content.right() > left) {
                    c.setFont(font);
                    c.drawText(Rect(left, ir.y, content.right() - left, ir.h), it.text, fg,
                               AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
                }
                break;
            }
            }
        }

        // 4) 下拉箭头
        if (it.kind == Kind::DropDown) {
            const Rect ar = dropDownArrowRect(i);
            if (!ar.isEmpty()) {
                const int ap = std::max(6, dp(8));
                const IconId glyph = orientation_ == Orientation::Horizontal ? IconId::ChevronDown
                                                                           : IconId::ChevronRight;
                if (const PathRef g = iconPaintGeometry(glyph, ap, std::max(1.f, ap / 9.f))) {
                    c.fillPath(g, Point(static_cast<float>(ar.x + (ar.w - ap) / 2),
                                        static_cast<float>(ar.y + (ar.h - ap) / 2)),
                               !en ? s.fgDisabled : s.fg);
                }
            }
        }
    }

    // 5) 溢出按钮：贴右贯通整高的收起/折叠入口。
    //    左侧用一根分割线隔开，hover/pressed 底铺满整个按钮区（外轮廓由面板圆角裁剪）。
    if (!overflowRect_.isEmpty()) {
        const bool press = pressed_ == -2 && isEnabled();
        Color bg(0, 0, 0, 0);
        if (press) bg = s.bgPressed;
        else if (lastHoverItem_ == -2 && isEnabled()) bg = detail::mix01(Color(s.bgHover.r, s.bgHover.g, s.bgHover.b, 0), s.bgHover, hover01_);
        // 溢出按钮是贴着工具栏右/下边缘的整高条：hover/按下底必须直角铺满到边缘，
// 不能用圆角块，否则右侧上下角会露出面板底色。外圆角由面板裁剪处理。
        if (bg.a > 0) c.fillRect(overflowRect_, bg);

        const bool horiz = orientation_ == Orientation::Horizontal;

        // 双尖「»」（竖向为双下尖）：对齐 PipeUI DocumentTabs 的溢出字形——两段折线。
        // 图标左右两侧各留 6dp（按钮宽 = 图标宽 + 12dp），不再画左侧分割线。
        const int padL = dp(6);
        const int padR = dp(6);
        const int glyphDim = horiz ? std::max(1, overflowRect_.w - padL - padR)
                                   : std::max(1, overflowRect_.h - padL - padR);
        const float span = static_cast<float>(glyphDim);
        const float cx = horiz ? static_cast<float>(overflowRect_.x + padL) + span * 0.5f
                               : static_cast<float>(overflowRect_.x) + static_cast<float>(overflowRect_.w) * 0.5f;
        const float cy = horiz ? static_cast<float>(overflowRect_.y) + static_cast<float>(overflowRect_.h) * 0.5f
                               : static_cast<float>(overflowRect_.y + padL) + span * 0.5f;
        const float arm = span * (0.30f / 0.52f);
        const float step = span * (0.22f / 0.52f);
        const float start = (horiz ? cx : cy) - (arm + step) * 0.5f;
        const Color fg = isEnabled() ? (press ? s.fgChecked : s.fg) : s.fgDisabled;
        const int lw = std::max(1, dp(1));
        c.save();
        c.clipRect(overflowRect_.adjusted(1, 1, -1, -1));
        for (int k = 0; k < 2; ++k) {
            const float a = start + step * static_cast<float>(k);
            const float mid = a + arm;
            Point pts[3];
            if (horiz) {
                pts[0] = Point(static_cast<int>(std::lround(a)), static_cast<int>(std::lround(cy - span * 0.5f)));
                pts[1] = Point(static_cast<int>(std::lround(mid)), static_cast<int>(std::lround(cy)));
                pts[2] = Point(static_cast<int>(std::lround(a)), static_cast<int>(std::lround(cy + span * 0.5f)));
            } else {
                pts[0] = Point(static_cast<int>(std::lround(cx - span * 0.5f)), static_cast<int>(std::lround(a)));
                pts[1] = Point(static_cast<int>(std::lround(cx)), static_cast<int>(std::lround(mid)));
                pts[2] = Point(static_cast<int>(std::lround(cx + span * 0.5f)), static_cast<int>(std::lround(a)));
            }
            c.drawPolyline(pts, 3, fg, lw);
        }
        c.restore();
    }

    // 6) 键盘焦点环：只框当前项
    if (hasFocus() && focusVisible() && isButtonLike(current_) && !itemRect(current_).isEmpty()) {
        c.strokeRoundRect(itemRect(current_).adjusted(1, 1, 1, 1), radius, s.focusRing,
                          visualStroke(c, theme().focusRingWidth));
    }

    if (clipPanel) c.restore();
    if (s.decor) s.decor.call(c, r, st);
}

// ------------------------------------------------------------------ 事件

void Toolbar::resizeEvent(const Size& oldSize) {
    (void)oldSize;
    invalidate();
    syncWidgets();
}

bool Toolbar::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    ensureLayout();

    // 溢出按钮先判：它压在最后一像素上，不能靠 itemAt 抢
    if (!overflowRect_.isEmpty() && overflowRect_.contains(e.pos())) {
        // 这里不 setFocus：折叠/溢出按钮是弹出器入口，不是工具条上的命令项。
        // 之前 setFocus 会触发 focusInEvent 把 current_ 落到第一个按钮上，
        // 收起菜单后看起来就是"第一个按钮莫名被聚焦"。
        pressed_ = -2;
        lastPressItem_ = -2;
        press01_ = 0.f;
        detail::animateTo01(this, press01_, 1.f, style().press);
        update();
        openMenu(-1);
        e.accept();
        return true;
    }

    const int idx = itemAt(e.pos());
    if (idx < 0) {
        setFocus();
        return false;  // 空白区不吃事件，让外层照常处理
    }

    setFocus();
    if (!isButtonLike(idx)) {
        // 分隔条 / 弹性空白 / 真控件的位置：不吃事件（真控件自己的鼠标事件根本到不了这里）
        return false;
    }
    const bool en = items_[static_cast<size_t>(idx)].enabled;
    if (!en) {
        e.accept();  // 禁用项吃掉点击，但不触发
        return true;
    }

    // 点在下拉箭头上：记成"箭头按下"，松开还在箭头上才弹菜单
    // （按下即弹会让菜单在按下派发里吃掉松开事件，箭头底色也会卡住）
    const Rect ar = dropDownArrowRect(idx);
    if (!ar.isEmpty() && ar.contains(e.pos())) {
        pressed_ = idx;
        pressedOnArrow_ = true;
        lastPressItem_ = idx;
        press01_ = 0.f;
        detail::animateTo01(this, press01_, 1.f, style().press);
        update();
        e.accept();
        return true;
    }

    pressed_ = idx;
    pressedOnArrow_ = false;
    lastPressItem_ = idx;
    press01_ = 0.f;
    detail::animateTo01(this, press01_, 1.f, style().press);
    update();
    e.accept();
    return true;
}

bool Toolbar::mouseReleaseEvent(MouseEvent& e) {
    if (pressed_ == -2) {
        // 按下态只维持到松手；菜单关闭后的收尾交给 openMenu 里的 closed 回调。
        pressed_ = -1;
        detail::animate01(this, press01_, false, style().press);
        update();
        e.accept();
        return true;
    }
    const int p = pressed_;
    if (p < 0) return false;
    const bool onArrow = pressedOnArrow_;
    pressed_ = -1;
    pressedOnArrow_ = false;
    detail::animate01(this, press01_, false, style().press);
    const int idx = itemAt(e.pos());
    update();
    e.accept();
    if (idx != p) return true;  // 在别处松手：取消
    if (onArrow) {
        // 箭头松手才弹；主体松手只走默认动作，不弹菜单
        if (dropDownArrowRect(p).contains(e.pos())) openMenu(p);
        return true;
    }
    activate(p);
    return true;
}

bool Toolbar::mouseMoveEvent(MouseEvent& e) {
    ensureLayout();
    int hit = -1;
    if (!overflowRect_.isEmpty() && overflowRect_.contains(e.pos())) {
        hit = -2;
    } else {
        const int idx = itemAt(e.pos());
        if (idx >= 0 && isButtonLike(idx)) hit = idx;
    }
    bool changed = false;
    if (hit != hovered_) {
        hovered_ = hit;
        if (hit != -1) lastHoverItem_ = hit;
        if (hit >= 0) detail::fadeIn01(this, hover01_, style().hover);
        else if (hit == -2) detail::fadeIn01(this, hover01_, style().hover);
        else detail::animate01(this, hover01_, false, style().hover);
        // 单项提示：一条工具条就是一个控件，窗口只在"命中控件变了"时排气泡，
        // 所以换项后必须自己叫 window()->refreshToolTip()，否则只有第一项会弹
        setToolTip(hit >= 0 ? items_[static_cast<size_t>(hit)].tooltip : std::string());
        if (Window* w = window()) w->refreshToolTip();
        changed = true;
    }
    const CursorShape want = (hit != -1) ? CursorShape::Hand : CursorShape::Arrow;
    if (cursor() != want) setCursor(want);
    if (changed) update();
    return false;  // 悬停不算吃掉事件：外层（比如分栏拖动）仍可感知
}

void Toolbar::leaveEvent() {
    if (hovered_ != -1) {
        hovered_ = -1;
        detail::animate01(this, hover01_, false, style().hover);
        setToolTip(std::string());
        update();
    }
}

bool Toolbar::keyPressEvent(KeyEvent& e) {
    const bool horiz = orientation_ == Orientation::Horizontal;
    const int prevKey = horiz ? Key_Left : Key_Up;
    const int nextKey = horiz ? Key_Right : Key_Down;
    // 键盘一动就算"键盘导航"：鼠标点出来的焦点原本不画环，这回要画
    if (e.key() == prevKey || e.key() == nextKey || e.key() == Key_Return || e.key() == Key_Space)
        setFocusVisible(true);
    if (e.key() == prevKey) {
        moveCurrent(-1);
        e.accept();
        return true;
    }
    if (e.key() == nextKey) {
        moveCurrent(1);
        e.accept();
        return true;
    }
    if (e.key() == Key_Return || e.key() == Key_Space) {
        // 键盘没法点箭头：下拉按钮在这一下直接弹菜单，其余按钮照常激活
        if (isButtonLike(current_)) {
            if (items_[static_cast<size_t>(current_)].kind == Kind::DropDown &&
                items_[static_cast<size_t>(current_)].enabled) {
                openMenu(current_);
            } else {
                activate(current_);
            }
        }
        e.accept();
        return true;
    }
    return false;
}

void Toolbar::moveCurrent(int dir) {
    ensureLayout();
    const int n = static_cast<int>(items_.size());
    if (n == 0) return;
    int i = current_;
    // 找下一个"可见且是按钮"的项；到头就停在原地（不绕圈，和列表的选择语义一致）
    for (int step = 0; step < n; ++step) {
        i += dir;
        if (i < 0 || i >= n) break;
        if (!isButtonLike(i) || hidden_[static_cast<size_t>(i)]) continue;
        current_ = i;
        update();
        return;
    }
}

void Toolbar::focusInEvent() {
    // 只有键盘焦点（Tab 进来 / 键盘导航）才把当前项落到第一个按钮上。
    // 鼠标点空白、点溢出按钮、或菜单关闭把焦点还给工具条时，current_ 不能被篡改，
    // 否则第一个命令会无端带出键盘焦点态。
    if (focusVisible() && !isButtonLike(current_)) {
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (isButtonLike(i) && !hidden_[static_cast<size_t>(i)]) {
                current_ = i;
                break;
            }
        }
    }
    update();
}

void Toolbar::focusOutEvent() {
    update();
}

// ------------------------------------------------------------------ 动作

void Toolbar::activate(int index) {
    if (!isButtonLike(index)) return;
    Item& it = items_[static_cast<size_t>(index)];
    if (!isEnabled() || !it.enabled) return;
    if (it.kind == Kind::Toggle) {
        if (!commandsBound_) it.checked = !it.checked;
        update();
        // 两个信号都发（与 QAbstractButton 一致：clicked 之后跟 toggled）。
        // 以前 Toggle 只发 toggled —— 宿主把 toggle 当按钮连 clicked 就"点了没反应"，
        // 状态栏那颗侧栏开关就是这么静默失效的。只关心"点了一下"的宿主连 clicked，
        // 关心新状态的连 toggled，两拨人都不必知道对方存在。
        const int id = it.id;
        const auto life = guard();
        clicked.emit(id);
        if (life.alive() && indexOfId(id) >= 0) toggled.emit(id, isItemChecked(id));
        return;
    }
    clicked.emit(it.id);
    // 下拉按钮的主体点击**不**弹菜单：菜单归右侧箭头（这是拆分按钮的语义）。
    // 以前这里顺手 openMenu，于是"点主体执行默认动作"和"弹菜单"同时发生，
    // 用户看到的是一半动作一半菜单。键盘激活另外走 openMenu（见 keyPressEvent）。
}

void Toolbar::openMenu(int index) {
    std::vector<MenuItem> entries;
    const int itemId = index >= 0 ? items_[static_cast<size_t>(index)].id : -1;

    if (index >= 0) {
        if (items_[static_cast<size_t>(index)].kind != Kind::DropDown) return;
        entries = items_[static_cast<size_t>(index)].menu;
    } else {
        // 溢出菜单：把收起来的按钮按原顺序列出来；下拉按钮的菜单挂成子菜单
        ensureLayout();
        for (size_t i = 0; i < items_.size(); ++i) {
            if (!hidden_[i] || !isButtonLike(static_cast<int>(i))) continue;
            const Item& it = items_[i];
            // 只有图标的按钮：菜单里借 tooltip 当名字，比清一色「(图标)」可读
            MenuItem mi;
            mi.label = !it.text.empty() ? it.text
                     : (!it.tooltip.empty() ? it.tooltip : std::string("(图标)"));
            mi.id = it.id;
            mi.enabled = it.enabled;
            mi.checked = it.checked;
            if (it.kind == Kind::DropDown) mi.submenu = it.menu;
            entries.push_back(std::move(mi));
        }
    }
    if (entries.empty()) return;

    // 锚点用"这一格"而不是整条：否则 1600 宽的条会把菜单弹到最左边
    const Rect local = index >= 0 ? itemRect(index) : overflowRect_;
    const Rect wr = windowRect();
    const Rect anchorRect(wr.x + local.x, wr.y + local.y, std::max(1, local.w), std::max(1, local.h));

    Menu* menu = Menu::popupAt(this, anchorRect, std::move(entries), Placement::Below);
    if (!menu) return;
    // 注释：菜单归窗口所有，窗口关闭时先释放浮层；工具条比窗口活得久（它是子控件），
    // 所以这里的 this 在菜单生命周期内始终有效
    menu->triggered.connect(guard(), [this, itemId](int chosen) {
        if (itemId >= 0) {
            menuTriggered.emit(itemId, chosen);
            return;
        }
        // 溢出菜单里选中的是一项按钮：按原语义触发它
        const int idx = indexOfId(chosen);
        if (idx >= 0) activate(idx);
    });
    const bool fromOverflow = index < 0;
    menu->closed.connect(guard(), [this, fromOverflow] {
        // 菜单彻底关闭后统一收尾（选完 / Esc / 点外部都走这里）：
        // 清掉按下残留，折叠入口还要清 hover、键盘当前项与焦点，避免"收起后按钮还亮着 /
        // 第一个按钮被聚焦"。
        pressed_ = -1;
        if (fromOverflow) {
            hovered_ = -1;
            current_ = -1;
            if (Window* w = window(); w && w->focusWidget() == this) w->setFocusWidget(nullptr);
        }
        update();
    });
}

} // namespace nui
