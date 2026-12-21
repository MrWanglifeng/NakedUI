#include "nakedui/widgets/commandgroup.h"

#include "nakedui/widgets/commandbutton.h"
#include "nakedui/widgets/ribbon.h"   // RibbonCommandRegistry（命令 id 版 addButton 用）

#include "nakedui/graphics/canvas.h"
#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/visual.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace nui {

namespace {

int clampInt(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

// 徽标文字派生：跟 RibbonCommandRegistry::deriveKeyTip 同一规则（跳过空白与 & 前缀，
// ASCII 字母大写、汉字整字）。组不依赖 ribbon.h，所以这里各留一份小实现。
std::string deriveKeyTipText(const std::string& text) {
    size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '&' || text[i] == '\t')) ++i;
    if (i >= text.size()) return std::string();
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) {
        char up = static_cast<char>(std::toupper(c));
        return std::string(1, up);
    }
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > text.size()) len = text.size() - i;
    return text.substr(i, len);
}

}   // namespace

CommandGroup::CommandGroup(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

CommandGroup::CommandGroup(Orientation orientation, Widget* parent) : Widget(parent), orientation_(orientation) {
    setCursor(CursorShape::Arrow);
}

// ------------------------------------------------------------------ 样式

void CommandGroup::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    const float sc = scaleFactor();
    if (!hasStyle_) style_ = resolveCommandGroup(theme(), sc);
    itemStyle_ = resolveCommandButton(theme(), sc, hasRibbon_ ? &ribbon_ : nullptr);

    // 显式设过的几项继续压过解析结果（旧接口的语义：set 过就以调用方为准）
    if (spacingOverride_ >= 0) style_.spacing = dp(spacingOverride_);
    if (radiusOverride_ >= 0) {
        // 覆盖值本身就是逻辑 dp，且与 itemStyle_.radius 保持同一口径，不能再 dp 一次。
        style_.radius = std::max(1, radiusOverride_);
        itemStyle_.radius = radiusOverride_;
    }
    if (iconOverride_ >= 0) {
        itemStyle_.small.iconPx = dp(iconOverride_);
        itemStyle_.medium.iconPx = dp(iconOverride_);
    }

    // 宿主报过的"这一档该多大"压过解析结果。放最后，所以能覆盖 setIconSize。
    for (int i = 0; i < 3; ++i) {
        const MetricsPatch& p = metricsPatch_[i];
        if (!p.any()) continue;
        CommandButtonMetrics& m = itemStyle_.metricsFor(static_cast<CommandButtonSize>(i));
        if (p.icon >= 0) m.iconPx = dp(p.icon);
        if (p.padX >= 0) m.padX = dp(p.padX);
        if (p.minWidth >= 0) m.minWidth = dp(p.minWidth);
        if (p.height >= 0) m.height = dp(p.height);
        if (p.fontPt > 0) m.fontPt = p.fontPt;
    }
}

void CommandGroup::setStyle(const CommandGroupStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void CommandGroup::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    update();
}

const CommandGroupStyle& CommandGroup::style() const {
    ensureStyle();
    return style_;
}

const CommandButtonStyle& CommandGroup::itemStyle() const {
    ensureStyle();
    return itemStyle_;
}

void CommandGroup::notifyStyleChanged() {
    styleDirty_ = true;
    for (const Item& it : items_) {
        if (it.button) it.button->notifyStyleChanged();
    }
    // 换主题 / 换 DPI 都会走到这里：组内按钮的度量全是 dp 派生量，样式一变它们就
    // 换了一套尺寸，但组的子控件位置是 relayout() 现算的。少了这一句，按钮会按新
    // 尺寸画、按旧槽位摆，视觉上就是"文字叠到隔壁去了"（换屏后 ribbon 乱掉的根因）。
    relayout();
    Widget::notifyStyleChanged();
}

// ------------------------------------------------------------------ 度量

void CommandGroup::setRibbonMetrics(const RibbonMetrics& m) {
    if (hasRibbon_ && ribbon_.largeIcon == m.largeIcon && ribbon_.mediumIcon == m.mediumIcon &&
        ribbon_.smallIcon == m.smallIcon && ribbon_.largeButtonWidth == m.largeButtonWidth &&
        ribbon_.mediumButtonWidth == m.mediumButtonWidth && ribbon_.largeButtonHeight == m.largeButtonHeight &&
        ribbon_.mediumRowHeight == m.mediumRowHeight && ribbon_.smallRowHeight == m.smallRowHeight &&
        ribbon_.minSmallWidth == m.minSmallWidth && ribbon_.spacing == m.spacing)
        return;
    hasRibbon_ = true;
    ribbon_ = m;
    styleDirty_ = true;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::clearRibbonMetrics() {
    if (!hasRibbon_) return;
    hasRibbon_ = false;
    styleDirty_ = true;
    relayout();
    updateGeometry();
    update();
}

const CommandButtonMetrics& CommandGroup::metricsOf(CommandButtonSize sz) const { return itemStyle().metricsFor(sz); }

// ------------------------------------------------------------------ 内容

void CommandGroup::syncButtonTextVisibility() {
    // 横排默认显示文字；竖排通用列表也显示文字（图标在左、文字在右），
    // 只有侧栏窄轨这种图标专用宿主才隐藏文字。
    const bool showText = orientation_ == Orientation::Horizontal || host_ != Host::Sidebar;
    for (const Item& it : items_) {
        if (it.button) it.button->setShowText(showText);
    }
}

CommandButton* CommandGroup::addButton(std::string text, IconId icon) {
    auto* b = new CommandButton(std::move(text), icon, this);
    b->setShowText(orientation_ == Orientation::Horizontal || host_ != Host::Sidebar);
    b->setSize(resolvedSize_);
    // 组内按钮不占 Tab 停留点：整组算一个（见头文件"键盘"一节）
    b->setFocusable(false);
    b->clicked.connect([this, b]() {
        const int idx = buttonIndexOf(b);
        if (idx >= 0) onButtonClicked(idx);
    });
    items_.push_back(Item{b, std::string()});
    relayout();
    updateGeometry();
    update();
    return b;
}

// 带命令 id：登记进命令表（幂等），并把 id 记在项上，改文字/图标时同步过去。
CommandButton* CommandGroup::addButton(int commandId, std::string text, IconId icon) {
    const std::string label = text;
    CommandButton* b = addButton(std::move(text), icon);
    if (!b) return nullptr;
    items_.back().commandId = commandId;
    if (registry_ && commandId != 0 && registry_->addIfAbsent(commandId, label, icon)) {
        // 新登记的（不是宿主事先写全元数据的那条）顺手带上本组的分组名，
        // 命令表按「分组 → 名称」排序时它才和自己所在的 Ribbon 组排在一起。
        if (RibbonCommand* c = registry_->find(commandId))
            if (c->category.empty()) c->category = defaultCategory_;
    }
    if (registry_) refreshCommands();
    return b;
}

void CommandGroup::setCommandRegistry(RibbonCommandRegistry* reg) {
    registryChanged_.disconnect();
    registryClosing_.disconnect();
    registry_ = reg;
    if (!registry_) { refreshCommands(); return; }
    registryChanged_ = reg->changed.scopedConnect(guard(), [this] { refreshCommands(); });
    registryClosing_ = reg->closing.scopedConnect(guard(), [this] { setCommandRegistry(nullptr); });
    // 组可能"先 addButton 后挂进页"（OnePDF 的焊缝标注组就是这样）：这里把已经带着
    // 命令 id 的按钮补登记一遍。顺序无关 —— 谁先谁后，按钮都进命令工厂。
    for (const Item& it : items_) {
        if (!it.button || it.commandId == 0) continue;
        if (!registry_->addIfAbsent(it.commandId, it.button->text(), it.button->icon())) continue;
        if (RibbonCommand* c = registry_->find(it.commandId))
            if (c->category.empty()) c->category = defaultCategory_;
    }
    refreshCommands();
}

void CommandGroup::refreshCommands() {
    for (auto& item : items_) {
        if (!item.button || !item.commandId) continue;
        const auto* cmd = registry_ ? registry_->find(item.commandId) : nullptr;
        item.hiddenByRole = registry_ && (!cmd || !registry_->visibleForRole(*cmd));
        if (item.hiddenByRole) item.button->setVisible(false);
        if (!cmd) continue;
        item.button->setText(cmd->text);
        item.button->setIcon(cmd->icon);
        item.button->setEnabled(cmd->enabled);
        if (cmd->kind == ActionKind::Toggle) item.button->setChecked(cmd->checked);
    }
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::addSeparator() {
    items_.push_back(Item{});
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::clearItems() {
    for (const Item& it : items_) {
        if (!it.button) continue;
        releaseChild(it.button);
        delete it.button;
    }
    items_.clear();
    current_ = -1;
    scrollOffset_ = 0;
    relayout();
    updateGeometry();
    update();
}

int CommandGroup::count() const {
    int n = 0;
    for (const Item& it : items_)
        if (it.button) ++n;
    return n;
}

int CommandGroup::separatorCount() const { return itemCount() - count(); }

int CommandGroup::buttonCountTotal() const { return count(); }

int CommandGroup::buttonIndexOf(const CommandButton* b) const {
    if (!b) return -1;
    int n = 0;
    for (const Item& it : items_) {
        if (!it.button) continue;
        if (it.button == b) return n;
        ++n;
    }
    return -1;
}

CommandButton* CommandGroup::button(int index) const {
    if (index < 0) return nullptr;
    int n = 0;
    for (const Item& it : items_) {
        if (!it.button) continue;
        if (n == index) return it.button;
        ++n;
    }
    return nullptr;
}

std::string CommandGroup::buttonText(int index) const {
    const CommandButton* b = button(index);
    return b ? b->text() : std::string();
}

IconId CommandGroup::buttonIcon(int index) const {
    const CommandButton* b = button(index);
    return b ? b->icon() : IconId::None;
}

void CommandGroup::setButtonText(int index, std::string text) {
    if (CommandButton* b = button(index)) {
        const std::string label = text;
        b->setText(std::move(text));
        // 有命令 id 的按钮：名字改了，命令表跟着改（搜索里看到的也得是新名字）
        for (const Item& it : items_) {
            if (it.button != b || it.commandId == 0) continue;
            if (registry_) registry_->addIfAbsent(it.commandId, label, b->icon());
            if (registry_) registry_->setText(it.commandId, label);
            break;
        }
        relayout();
        update();
    }
}

void CommandGroup::setButtonIcon(int index, IconId icon) {
    if (CommandButton* b = button(index)) {
        b->setIcon(icon);
        for (const Item& it : items_) {
            if (it.button != b || it.commandId == 0) continue;
            if (registry_) registry_->addIfAbsent(it.commandId, b->text(), icon);
            if (registry_) registry_->setIcon(it.commandId, icon);
            break;
        }
        relayout();
        update();
    }
}

// ------------------------------------------------------------------ 选择

void CommandGroup::setCurrentIndex(int index) {
    const int n = count();
    const int v = (index < 0 || index >= n) ? -1 : index;
    if (v == current_) return;
    const Rect oldPill = current_ >= 0 ? buttonRect(current_) : Rect();
    current_ = v;
    const Rect newPill = current_ >= 0 ? buttonRect(current_) : Rect();
    if (window() && isVisible() && !oldPill.isEmpty() && !newPill.isEmpty() && anim::allowsMotion(this)) {
        anim::stopTransition(this, &pillProgress_);
        pillFrom_ = oldPill;
        pillTo_ = newPill;
        pillProgress_ = 0.f;
        const Motion m = style().pillMotion;
        anim::tween(&pillProgress_, 0.f, 1.f, m.ms, m.ease)->attach(this)->start();
    } else {
        anim::stopTransition(this, &pillProgress_);
        pillProgress_ = 1.f;
    }
    syncChecked();
    update();
    currentIndexChanged.emit(current_);
}

void CommandGroup::setExclusive(bool on) {
    if (exclusive_ == on) return;
    exclusive_ = on;
    update();
}

void CommandGroup::syncChecked() {
    int n = 0;
    for (const Item& it : items_) {
        if (!it.button) continue;
        it.button->setGroupPill(true);
        it.button->setChecked(n == current_);
        ++n;
    }
}

void CommandGroup::onButtonClicked(int buttonIndex) {
    auto* target = button(buttonIndex);
    if (!isEnabled() || !target || !target->isEnabled()) return;
    if (registry_) {
        for (const auto& it : items_) {
            if (it.button != target || !it.commandId) continue;
            const auto life = guard();
            if (it.hiddenByRole || !registry_->trigger(it.commandId) || life.expired()) return;
            break;
        }
    }
    cursor_ = buttonIndex;
    // 先落状态、再发信号（与 Qt 的 QAbstractButton/triggered 同序）。
    // 反过来的话，监听方在信号里改状态（典型：侧栏窄条点当前页 = 收起，
    // 收起时组被要求"取消选中"）会被这一行随后覆盖，按钮就一直是选中/按下态。
    if (exclusive_) setCurrentIndex(buttonIndex);
    else setCurrentIndex(buttonIndex == current_ ? -1 : buttonIndex);
    update();   // 游标环可能换位
    buttonClicked.emit(buttonIndex);
}

// ------------------------------------------------------------------ 档位

void CommandGroup::setItemSize(CommandButtonSize sz) {
    if (itemSize_ == sz && !autoSize_) return;
    itemSize_ = sz;
    autoSize_ = false;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setAutoItemSize(bool on) {
    if (autoSize_ == on) return;
    autoSize_ = on;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setHost(Host h) {
    if (host_ == h) return;
    host_ = h;
    // 宿主类型只决定 Auto 的默认朝向（功能区横排大按钮、侧栏竖轨小按钮）。
    // 档位本身不在这里钉死 —— 由 sizeOrder() 给顺序、layoutSize() 按空间试。
    if (h == Host::Ribbon) {
        if (orientation_ != Orientation::Horizontal) setOrientation(Orientation::Horizontal);
    } else if (h == Host::Sidebar) {
        if (orientation_ != Orientation::Vertical) setOrientation(Orientation::Vertical);
        else syncButtonTextVisibility();
    }
    relayout();
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 尺寸开关（旧口径）

void CommandGroup::setSpacing(int dpValue) {
    if (spacingOverride_ == dpValue) return;
    spacing_ = dpValue;
    spacingOverride_ = dpValue;
    styleDirty_ = true;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setIconSize(int dpValue) {
    if (iconOverride_ == dpValue) return;
    iconSize_ = dpValue;
    iconOverride_ = dpValue;
    styleDirty_ = true;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setItemCornerRadius(int dpValue) {
    if (radiusOverride_ == dpValue) return;
    itemRadius_ = dpValue;
    radiusOverride_ = dpValue;
    styleDirty_ = true;
    relayout();
    update();
}

void CommandGroup::setItemMinExtent(int dpValue) {
    if (minExtent_ == dpValue) return;
    minExtent_ = dpValue;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setItemMetrics(CommandButtonSize sz, int iconDp, int padXDp, int minWidthDp,
                                 int heightDp, int fontPt) {
    MetricsPatch& p = metricsPatch_[static_cast<int>(sz)];
    p.icon = iconDp;
    p.padX = padXDp;
    p.minWidth = minWidthDp;
    p.height = heightDp;
    p.fontPt = fontPt;
    styleDirty_ = true;   // 让 ensureStyle 重新解析并套上覆盖
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setItemAlignLeft(bool on) {
    if (alignLeft_ == on) return;
    alignLeft_ = on;
    relayout();
    update();
}

void CommandGroup::clearItemMetrics() {
    for (MetricsPatch& p : metricsPatch_) p = MetricsPatch{};
    styleDirty_ = true;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setScrollable(bool on) {
    if (scrollable_ == on) return;
    scrollable_ = on;
    scrollOffset_ = 0;
    relayout();
    updateGeometry();
    update();
}

void CommandGroup::setOrientation(Orientation o) {
    if (orientation_ == o) return;
    orientation_ = o;
    syncButtonTextVisibility();
    scrollOffset_ = 0;
    scrollTarget_ = 0;
    scrollAnimMs_ = -1.f;
    setAnimated(false);
    relayout();
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 几何

int CommandGroup::arrowExtentPx() const {
    // 样式给了正数就按样式的（dp），否则沿用自动口径
    const int fixed = style().arrowExtent;
    if (fixed > 0) return dp(fixed);
    return std::max(dp(12), dp(14));
}

int CommandGroup::itemExtentPx(int itemIndex, CommandButtonSize sz) const {
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.hiddenByRole) return 0;
    if (!it.button) return std::max(1, dp(1));
    const Size s = it.button->sizeForMetrics(metricsOf(sz));
    return orientation_ == Orientation::Horizontal ? s.w : s.h;
}

int CommandGroup::totalExtentPx(CommandButtonSize sz) const {
    int total = 0;
    const int gap = dp(spacing_);
    for (int i = 0; i < itemCount(); ++i) {
        if (items_[i].hiddenByRole) continue;
        total += itemExtentPx(i, sz);
        if (i + 1 < itemCount()) total += gap;
    }
    return total;
}

void CommandGroup::sizeOrder(CommandButtonSize out[3]) const {
    // 「从大到小依次优先」是命令组这个特殊部件的口径：
    // 先按放得下的**最大**档试，放不下才往下降 —— 反过来（小档优先）在功能区里
    // 永远长不成大按钮阵列，在侧栏窄轨里又会整天溢出。
    // 侧栏是唯一反向的宿主：那是一条 3x 像素宽的竖轨，只要 Small。
    if (host_ == Host::Sidebar) {
        out[0] = CommandButtonSize::Small;
        out[1] = CommandButtonSize::Medium;
        out[2] = CommandButtonSize::Large;
        return;
    }
    out[0] = CommandButtonSize::Large;
    out[1] = CommandButtonSize::Medium;
    out[2] = CommandButtonSize::Small;
}

CommandButtonSize CommandGroup::layoutSize(int avail) const {
    if (!autoSize_) return itemSize_;

    CommandButtonSize order[3];
    sizeOrder(order);
    // 交叉方向（横排是高、竖排是宽）装不下这一档就不试：功能区给的高度就是"行高"，
    // 硬升上去只会把文字裁掉；竖轨给的宽度不够就把文字省掉。
    const int cross = crossExtentPx();
    const auto fitsCross = [&](CommandButtonSize sz) {
        if (cross <= 0) return true;
        const CommandButtonMetrics& m = metricsOf(sz);
        if (orientation_ == Orientation::Horizontal) return m.height <= cross;
        // 竖排：宽度不够时按钮仍可"只画图标"（showText 由 setOrientation 置好），
        // 所以只卡 minWidth，不卡文字宽。
        return m.minWidth <= cross;
    };
    // 两轮：先按"还不一定溢出"算满宽，再按"两头要留箭头"扣掉箭头区。
    for (int pass = 0; pass < 2; ++pass) {
        const int room = pass == 0 ? avail : std::max(0, avail - arrowExtentPx() * 2);
        for (int i = 0; i < 3; ++i) {
            const CommandButtonSize sz = order[static_cast<size_t>(i)];
            if (!fitsCross(sz)) continue;
            if (totalExtentPx(sz) <= room) return sz;
        }
    }
    // 都放不下（常见于宿主还没给几何、avail 只有 1）：先按最小档排，
    // 下次拿到真实空间再升级。这里必须显式取 Small —— 不能取 order[2]，
    // 侧栏的 order 是反的（Small 在 [0]），取 [2] 会让窄轨一上来就按 Large 排。
    return CommandButtonSize::Small;
}

int CommandGroup::crossExtentPx() const {
    const Rect r = rect();
    return orientation_ == Orientation::Horizontal ? r.h : r.w;
}

bool CommandGroup::hasOverflow() const {
    if (!scrollable_) return false;
    const Rect r = rect();
    const int full = orientation_ == Orientation::Horizontal ? r.w : r.h;
    return totalExtentPx(resolvedSize_) > full;
}

// 组内容区四周留出的"光晕空间"：按钮的 hover / 按下光晕是往轮廓**外侧**铺的
// （paintSurfaceGlow 最多铺 12dp，看得见的部分大约 4dp），按钮一旦贴到组边上，
// 光晕就被组的矩形裁掉，只剩一条硬边。沿轴两端（横排的左右 / 竖排的上下）没有箭头时
// 由 contentStart()/contentEnd() 各让出这么多；横排看竖直方向本来就有居中余量，
// 竖排的左右（交叉方向）则靠 itemRect 内缩同样一档。
static constexpr int kGlowPadDp = 4;

int CommandGroup::glowPadPx() const { return dp(kGlowPadDp); }

int CommandGroup::contentStart() const {
    // 有箭头时箭头带（14dp）本来就比光晕更宽，不用再叠一档，否则两头的项会被推得太靠里
    return hasOverflow() ? arrowExtentPx() : glowPadPx();
}

int CommandGroup::contentEnd() const {
    const Rect r = rect();
    const int full = orientation_ == Orientation::Horizontal ? r.w : r.h;
    return hasOverflow() ? std::max(contentStart(), full - arrowExtentPx())
                         : std::max(contentStart(), full - glowPadPx());
}

int CommandGroup::maxScrollPx() const {
    if (!hasOverflow()) return 0;
    const int vis = std::max(0, contentEnd() - contentStart());
    return std::max(0, totalExtentPx(resolvedSize_) - vis);
}

void CommandGroup::clampScroll() {
    scrollTarget_ = clampInt(scrollTarget_, 0, maxScrollPx());
    scrollOffset_ = clampInt(scrollOffset_, 0, maxScrollPx());
    if (scrollAnimMs_ >= 0.f && scrollOffset_ == scrollTarget_) {
        scrollAnimMs_ = -1.f;
        setAnimated(false);
    }
}

Rect CommandGroup::itemRectAt(int itemIndex) const {
    const int cross = crossExtentPx();
    int at = contentStart() - scrollOffset_;
    const int gap = dp(spacing_);
    for (int i = 0; i < itemIndex && i < itemCount(); ++i)
        if (!items_[i].hiddenByRole) at += itemExtentPx(i, resolvedSize_) + gap;
    const int extent = itemExtentPx(itemIndex, resolvedSize_);
    const int pad = glowPadPx();
    if (orientation_ == Orientation::Horizontal) {
        // 与 relayout 同口径：按钮高是"这一档的行高"，不是组高；比组矮就垂直居中
        // （竖直方向的余量本来就够光晕铺开，所以横排只在两端让位）
        const Item& it = items_[static_cast<size_t>(itemIndex)];
        int bh = cross;
        if (it.button) bh = std::min(cross, std::max(1, it.button->sizeForMetrics(metricsOf(resolvedSize_)).h));
        return Rect(at, (cross - bh) / 2, extent, bh);
    }
    // 竖排：左右两侧各内缩一档，按钮的光晕才不会被组矩形切掉
    return Rect(pad, at, std::max(1, cross - pad * 2), extent);
}

Rect CommandGroup::buttonRect(int index) const {
    if (index < 0) return Rect();
    int n = 0;
    for (int i = 0; i < itemCount(); ++i) {
        if (!items_[static_cast<size_t>(i)].button) continue;
        if (n == index) return itemRectAt(i);
        ++n;
    }
    return Rect();
}

int CommandGroup::buttonAt(const Point& local) const {
    int n = 0;
    for (int i = 0; i < itemCount(); ++i) {
        if (!items_[static_cast<size_t>(i)].button) continue;
        if (itemRectAt(i).contains(local)) return n;
        ++n;
    }
    return -1;
}

// ------------------------------------------------------------------ KeyTip 徽标

void CommandGroup::setKeyTipBadges(bool on, const std::string& filter) {
    if (keyTipBadges_ == on && keyTipFilter_ == filter) return;
    keyTipBadges_ = on;
    keyTipFilter_ = filter;
    update();
}

void CommandGroup::setKeyTip(int index, const std::string& tip) {
    int n = 0;
    for (Item& it : items_) {
        if (!it.button) continue;
        if (n == index) {
            it.keyTip = tip;
            update();
            return;
        }
        ++n;
    }
}

std::string CommandGroup::keyTip(int index) const {
    int n = 0;
    for (const Item& it : items_) {
        if (!it.button) continue;
        if (n == index) {
            if (!it.keyTip.empty()) return it.keyTip;
            return deriveKeyTipText(it.button->text());
        }
        ++n;
    }
    return std::string();
}

// 徽标几何：组内坐标，**可以落在组矩形之外**（负 y 也行）——
// 页面浮层拿到后自己平移、自己夹进页卡片，所以"浮在按钮上方"才画得出来。
void CommandGroup::keyTipBadges(std::vector<KeyTipBadge>& out) const {
    out.clear();
    if (!keyTipBadges_) return;
    FontSpec kf;
    kf.family = theme().fontFamily;
    // 字号跟着当前档位的按钮走（徽标比按钮文字小 0.85）
    const CommandButtonMetrics& bm = metricsOf(resolvedSize_);
    kf.pointSize = std::max(8, static_cast<int>(std::lround(static_cast<double>(bm.fontPt) * 0.85)));
    kf.bold = true;
    const int badgeH = std::max(dp(14), measureTextStandalone("A", kf, scaleFactor()).h + dp(4));
    int n = 0;
    for (int i = 0; i < itemCount(); ++i) {
        if (!items_[static_cast<size_t>(i)].button) continue;
        const int index = n++;
        const std::string kt = keyTip(index);
        if (kt.empty()) continue;
        if (!keyTipFilter_.empty() &&
            (kt.size() < keyTipFilter_.size() || kt.compare(0, keyTipFilter_.size(), keyTipFilter_) != 0))
            continue;
        const Rect b = itemRectAt(i);
        if (b.isEmpty()) continue;
        const int badgeW = std::max(dp(14), measureTextStandalone(kt, kf, scaleFactor()).w + dp(8));
        // 落位：贴着按钮**上沿**往上浮 1dp。矮按钮（一行高的小项）改成右上角**内侧**，
        // 与 PipeUI RibbonBar::showKeyTips 的小档规则一致（那一档本来就是 right/top+1）——
        // 往上一格会压住上一行按钮的文字，内侧那点右留白是唯一干净的地方。
        // 这里不做任何"夹进本组"的动作 —— 那是页面的活。
        int bx = b.x + b.w / 2 - badgeW / 2;
        int by = b.y - badgeH - dp(1);
        if (b.h < badgeH + dp(10)) {
            bx = b.right() - badgeW - dp(1);
            by = b.y + dp(1);
        }
        KeyTipBadge badge;
        badge.rect = Rect(bx, by, badgeW, badgeH);
        badge.text = kt;
        out.push_back(badge);
    }
}

int CommandGroup::hitArrow(const Point& local) const {
    if (!hasOverflow()) return 0;
    const Rect r = rect();
    const int a = arrowExtentPx();
    if (orientation_ == Orientation::Horizontal) {
        if (local.x < a) return -1;
        if (local.x >= r.w - a) return 1;
        return 0;
    }
    if (local.y < a) return -1;
    if (local.y >= r.h - a) return 1;
    return 0;
}

void CommandGroup::scrollBy(int px) {
    if (!hasOverflow()) return;
    const int target = clampInt(scrollTarget_ + px, 0, maxScrollPx());
    if (target == scrollTarget_ && scrollAnimMs_ < 0.f) return;
    scrollTarget_ = target;
    const CommandGroupStyle& s = style();
    if (s.scroll.ms <= 0 || !motionEnabled()) {
        // 样式里把时长设成 0：直接落位，不留动画
        scrollAnimMs_ = -1.f;
        if (scrollOffset_ != scrollTarget_) {
            scrollOffset_ = scrollTarget_;
            relayout();
            update();
        }
        return;
    }
    scrollFrom_ = scrollOffset_;
    scrollAnimMs_ = 0.f;
    setAnimated(true);
    update();
}

void CommandGroup::scrollPage(int dir) {
    if (dir == 0) return;
    const int page = std::max(dp(40), (contentEnd() - contentStart()) - dp(20));
    scrollBy(dir < 0 ? -page : page);
}

// 翻页滑动：自己按 dt 积分（不加对象），每帧把按钮挪到位。
// 子控件靠 Widget::childrenClip 裁到视口里，半露的那一枚是"被切一半"而不是整颗消失。
bool CommandGroup::animate(double dtMs) {
    if (scrollAnimMs_ < 0.f) {
        setAnimated(false);
        return false;
    }
    const CommandGroupStyle& s = style();
    const float ms = static_cast<float>(std::max(1, s.scroll.ms));
    scrollAnimMs_ += static_cast<float>(dtMs);
    float u = scrollAnimMs_ / ms;
    if (u >= 1.f) u = 1.f;
    const float t = s.scroll.ease.valid() ? s.scroll.ease(u) : u;
    const int v = static_cast<int>(std::lround(static_cast<float>(scrollFrom_) +
                                              static_cast<float>(scrollTarget_ - scrollFrom_) * t));
    if (v != scrollOffset_) {
        scrollOffset_ = v;
        relayout();
        update();
    }
    if (u >= 1.f) {
        scrollAnimMs_ = -1.f;
        scrollOffset_ = scrollTarget_;
        relayout();
        update();
        setAnimated(false);
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ 布局（真子控件）

void CommandGroup::relayout() {
    const Rect r = rect();
    const bool horiz = orientation_ == Orientation::Horizontal;
    const int avail = horiz ? r.w : r.h;

    resolvedSize_ = layoutSize(std::max(1, avail));
    const CommandButtonMetrics& m = metricsOf(resolvedSize_);
    // 选中药丸的圆角由组画（itemStyle().radius），组内按钮的 hover / 按下 / 焦点光晕
    // 必须用同一份，否则宿主 setItemCornerRadius() 之后两者差一档，角对不上。
    const int itemRadius = itemStyle().radius;
    const int gap = dp(spacing_);
    const int start = contentStart();
    const int end = contentEnd();

    // 内容视口：滚到两头箭头之间那块。childrenClip 一设，半露的按钮就被裁着显示
    const Rect clipArea = horiz ? Rect(start, 0, std::max(0, end - start), r.h)
                                : Rect(0, start, r.w, std::max(0, end - start));
    setChildrenClip(hasOverflow() ? clipArea : Rect());

    int at = start - scrollOffset_;
    for (int i = 0; i < itemCount(); ++i) {
        Item& it = items_[static_cast<size_t>(i)];
        if (it.hiddenByRole) continue;
        const int extent = itemExtentPx(i, resolvedSize_);
        if (it.button) {
            it.button->setSize(resolvedSize_);
            it.button->setMetrics(m);
            it.button->setCornerRadius(itemRadius);
            it.button->setContentAlign(alignLeft_ ? CommandButton::ContentAlign::Left
                                                  : CommandButton::ContentAlign::Center);
            // 按钮底板就是"这一档的行高"，不是宿主给的整块高：
            // 组被拉高时（功能区内容区比按钮行高、或宿主给 stretch）按钮必须保持自己那一档，
            // 否则选中底会拉成一条竖直长条。横向时垂直居中，竖向时按行高往下排。
            Rect cell;
            if (horiz) {
                const int bh = std::min(r.h, std::max(1, it.button->sizeForMetrics(m).h));
                cell = Rect(at, (r.h - bh) / 2, extent, bh);
            } else {
                // 竖排：左右内缩一档光晕余量（与 itemRectAt 同口径）
                const int pad = glowPadPx();
                cell = Rect(pad, at, std::max(1, r.w - pad * 2), extent);
            }
            // 子控件不参与父的裁剪：靠 childrenClip 把内容裁到两头箭头之间，
            // 半露的那一枚只显示露出来的部分（滑动时才有东西可看），也不会接住视口外的鼠标。
            const bool inside = !cell.intersected(clipArea).isEmpty();
            it.button->setVisible(inside);
            if (inside) it.button->setGeometry(cell);
        }
        at += extent + gap;
    }
}

void CommandGroup::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    anim::stopTransition(this, &pillProgress_);
    pillProgress_ = 1.f;
    relayout();
    clampScroll();
}

// ------------------------------------------------------------------ 尺寸

Size CommandGroup::sizeHint() const {
    const bool horiz = orientation_ == Orientation::Horizontal;
    if (!horiz) {
        // 竖排（侧栏窄轨 / 下拉命令列表）：宽取内容最大宽，高按当前档累加。
        // 侧栏窄轨按定义就是窄的，hint 取 Small；通用竖向列表要按每个按钮的
        // 实际宽度给出，否则放进布局后文字会被裁掉。
        const int gap = dp(spacing_);
        const CommandButtonSize sz = autoSize_ ? (host_ == Host::Ribbon ? CommandButtonSize::Large
                                                                        : CommandButtonSize::Small)
                                               : itemSize_;
        int h = 0;
        int w = std::max(dp(minExtent_), metricsOf(sz).minWidth);
        if (host_ != Host::Sidebar) {
            for (int i = 0; i < itemCount(); ++i) {
                const Item& it = items_[static_cast<size_t>(i)];
                if (it.button) w = std::max(w, it.button->sizeForMetrics(metricsOf(sz)).w);
            }
        }
        for (int i = 0; i < itemCount(); ++i) {
            h += itemExtentPx(i, sz);
            if (i + 1 < itemCount()) h += gap;
        }
        // 上下各留一档光晕余量，hint 必须把它算进来，否则放进布局后最后一枚按钮
        // 会顶到组底边上（光晕照样被切）
        h += glowPadPx() * 2;
        w += glowPadPx() * 2;
        return Size(std::max(1, w), std::max(1, h));
    }
    // 横排：Auto 的 hint 用**最大档**（Large）。
    // 这里不能沿用"上一档"的 hint：宿主是照 hint 给高度的，hint 要是 Medium，
    // 组只拿到 43dp 高，再按"高度装不下 Large"降档 —— 自己把自己锁死在 Medium，
    // 永远吃不到大按钮阵列（这就是"怎么改都是中按钮"的来路）。
    const CommandButtonSize sz = autoSize_ ? CommandButtonSize::Large : itemSize_;
    // 两端各让出光晕余量（同 contentStart/contentEnd 的口径）
    int w = totalExtentPx(sz) + glowPadPx() * 2;
    if (items_.empty()) w = std::max(dp(60), w);
    return Size(std::max(1, w), std::max(1, metricsOf(sz).height));
}

Size CommandGroup::minimumSizeHint() const {
    if (scrollable_) {
        const int icon = metricsOf(CommandButtonSize::Medium).iconPx;
        const int cross = std::max(dp(minExtent_), icon + dp(10) * 2);
        return orientation_ == Orientation::Horizontal ? Size(dp(40), cross) : Size(cross, dp(40));
    }
    return sizeHint();
}

// ------------------------------------------------------------------ 键盘游标

void CommandGroup::setCursorIndex(int index) {
    const int n = count();
    const int v = (index < 0 || index >= n) ? -1 : index;
    if (v == cursor_) return;
    cursor_ = v;
    if (cursor_ >= 0) ensureCursorVisible();
    update();
}

// 第 itemIndex 项沿轴的内容坐标（含分割线，未减 scrollOffset_）。
int CommandGroup::itemContentOffset(int itemIndex) const {
    const int gap = dp(spacing_);
    int at = 0;
    for (int i = 0; i < itemIndex && i < itemCount(); ++i) at += itemExtentPx(i, resolvedSize_) + gap;
    return at;
}

// 游标被方向键移到视口外时把它拉回来：只走"刚好露出"的距离，
// 不做居中对齐 —— 键盘连续按的时候画面会来回弹，居中对齐反而晃。
void CommandGroup::ensureCursorVisible() {
    if (cursor_ < 0 || !hasOverflow()) return;
    int itemIndex = -1;
    int n = 0;
    for (int i = 0; i < itemCount(); ++i) {
        if (!items_[static_cast<size_t>(i)].button) continue;
        if (n == cursor_) {
            itemIndex = i;
            break;
        }
        ++n;
    }
    if (itemIndex < 0) return;
    const int vis = std::max(0, contentEnd() - contentStart());
    const int start = itemContentOffset(itemIndex);
    const int end = start + itemExtentPx(itemIndex, resolvedSize_);
    if (start - scrollTarget_ < 0) scrollBy(start - scrollTarget_);
    else if (end - scrollTarget_ > vis) scrollBy(end - scrollTarget_ - vis);
}

// ------------------------------------------------------------------ 绘制（组级装饰）

void CommandGroup::paint(Canvas& c) {
    const Rect r = rect();
    if (r.isEmpty()) return;
    const CommandGroupStyle& s = style();
    const int cross = crossExtentPx();

    // ---- 1. 组底板（默认不画；设了 shape 才铺）----
    VisualState st;
    st.enabled = isEnabled();
    st.hovered = false;
    st.pressed = false;
    st.focused = hasFocus() && focusVisible();
    if (s.shape) s.shape.call(c, r, st);

    // 组内按钮的选中底片由组统一绘制（滑动的药丸），按钮只负责内容
    for (const Item& it : items_)
        if (it.button) it.button->setGroupPill(true);

    // ---- 1.5 选中药丸底片（PipeUI CommandGroup _pillAnimation 口径）----
    if (current_ >= 0) {
        Rect pill;
        if (pillProgress_ < 0.999f && !pillFrom_.isEmpty() && !pillTo_.isEmpty()) {
            const float t = clampInt(static_cast<int>(pillProgress_ * 1000.f + 0.5f), 0, 1000) / 1000.f;
            const auto lerp = [t](int a, int b) {
                return a + static_cast<int>(static_cast<float>(b - a) * t + 0.5f);
            };
            pill = Rect(lerp(pillFrom_.x, pillTo_.x), lerp(pillFrom_.y, pillTo_.y),
                        lerp(pillFrom_.w, pillTo_.w), lerp(pillFrom_.h, pillTo_.h));
        } else {
            pill = buttonRect(current_);
        }
        if (!pill.isEmpty()) {
            // 激活底片与 CommandButton 的 hover / 光晕共用同一份 SurfaceGeometry：
            // 同一矩形、同一逻辑圆角（画布内部只做一次 DPI 换算），高 DPI 下不会再出现
            // 激活态圆角比 hover/光晕大一档、或内缩不一致的问题。
            const CommandButtonStyle& bs = itemStyle();
            const bool showBorder = bs.borderWidth > 0 && bs.border.a > 0;
            const SurfaceGeometry g = makeSurfaceGeometry(pill, bs.radius, bs.borderWidth, showBorder,
                                                          c.scaleFactor());
            // 药丸的位置来自 itemRectAt()，窗口窄/组高度不足时那一格可能在组外（被上/下
            // 箭头压住、或整体滑出了组），不裁就会有一块选中色挂到组外面去。
            // 按组自己的矩形（含圆角）裁一次，组内看得到多少就画多少。
            c.save();
            c.clipRoundRect(r, std::max(0, s.radius));
            c.fillRoundRect(g.fill, g.fillRadius, bs.bgChecked);
            c.restore();
        }
    }

    // ---- 2. 分割线（贯通交叉方向，两端内缩）----
    const int inset = std::max(0, s.separatorInset);
    const int lw = std::max(1, dp(std::max(1, s.separatorWidth)));
    for (int i = 0; i < itemCount(); ++i) {
        if (items_[static_cast<size_t>(i)].button) continue;
        const Rect b = itemRectAt(i);
        if (orientation_ == Orientation::Horizontal) {
            c.fillRect(Rect(b.x, inset, lw, std::max(0, cross - inset * 2)), s.separator);
        } else {
            c.fillRect(Rect(inset, b.y, std::max(0, cross - inset * 2), lw), s.separator);
        }
    }

    // ---- 3. 两头的溢出箭头 ----
    if (hasOverflow()) {
        const int a = arrowExtentPx();
        const int g = std::max(dp(8), metricsOf(resolvedSize_).iconPx / 2);
        for (int dir = -1; dir <= 1; dir += 2) {
            const bool canScroll = dir < 0 ? scrollOffset_ > 0 : scrollOffset_ < maxScrollPx();
            // 溢出箭头常态只留一个淡 chevron（以前常态挂一块实心灰底，跟组边圆角对不齐，
            // 像"挂在外面的小药丸"）；hover / 按下才铺主题色底，反馈才看得出来。
            const float ft = arrowFade_[static_cast<size_t>(dir + 1)];
            const bool pressed = pressedArrow_ == dir;
            const float idleOp = std::clamp(s.arrowIdleOpacity, 0.f, 1.f);
            const float hotOp = std::clamp(s.arrowHotOpacity, 0.f, 1.f);
            const float op = pressed ? hotOp : idleOp + (hotOp - idleOp) * ft;
            // 底片只在 hover / 按下时铺，颜色是主题色：常态保持干净（以前常态就挂一块
            // 灰底，跟组边对不齐，很难看），鼠标进来渐显一块 accent、按下更深 —— 这才是
            // 能看得出的交互反馈，只把 chevron 提亮根本不够。
            const Color bg = pressed ? s.arrowBgPressed : s.arrowBgHover;
            const float bgT = pressed ? 1.f : ft;
            if (canScroll && bg.a > 0 && bgT > 0.004f) {
                const Rect box = orientation_ == Orientation::Horizontal
                                     ? Rect(dir < 0 ? 0 : r.w - a, 0, a, cross)
                                     : Rect(0, dir < 0 ? 0 : r.h - a, cross, a);
                // 底片的**外侧两个角**照抄组自己的圆角（内侧直角）：箭头区贴着组边，
                // 四角都按 arrowRadius 画会是一块方角矩形，在组/卡片的圆角处直接顶出去，
                // 看起来就是"按钮超出组范围"。
                const float rr = static_cast<float>(std::max(0, s.radius));
                const Corners cn = orientation_ == Orientation::Horizontal
                                       ? (dir < 0 ? Corners(rr, 0.f, 0.f, rr) : Corners(0.f, rr, rr, 0.f))
                                       : (dir < 0 ? Corners(rr, rr, 0.f, 0.f) : Corners(0.f, 0.f, rr, rr));
                c.fillRoundRect(box, cn, bg.withAlpha(static_cast<int>(std::lround(
                                                  static_cast<float>(bg.a) * bgT))));
            }
            const Color base = !canScroll ? s.arrowDisabled
                                          : (pressed ? s.arrowHover : Color::lerp(s.arrow, s.arrowHover, ft));
            const Color col = !canScroll ? base
                                         : base.withAlpha(static_cast<int>(std::lround(
                                               static_cast<float>(base.a) * op)));
            const IconId arrow = orientation_ == Orientation::Horizontal
                                     ? (dir < 0 ? IconId::ChevronLeft : IconId::ChevronRight)
                                     : (dir < 0 ? IconId::ChevronUp : IconId::ChevronDown);
            const PathRef path = iconGeometry(arrow, g, 1.6f);
            if (!path) continue;
            const int cx = orientation_ == Orientation::Horizontal ? (dir < 0 ? a / 2 : r.w - a / 2) : cross / 2;
            const int cy = orientation_ == Orientation::Horizontal ? cross / 2 : (dir < 0 ? a / 2 : r.h - a / 2);
            c.fillPath(path, Point(cx - g / 2, cy - g / 2), col);
        }
    }

    // ---- 4. 自定义装饰 ----
    if (s.decor) s.decor.call(c, r, st);

    // ---- 5. 键盘游标环 ----
    // 组自己持焦点（组内按钮不占 Tab 点），所以环由组画：画在游标那一枚的矩形上，
    // 颜色/粗细取按钮样式的 focusRing —— 换 CommandButtonStyle 时环跟着变。
    if (cursor_ >= 0 && hasFocus() && focusVisible() && isEnabled()) {
        int n = 0;
        for (int i = 0; i < itemCount(); ++i) {
            if (!items_[static_cast<size_t>(i)].button) continue;
            if (n == cursor_) {
                const Rect b = itemRectAt(i);
                if (!b.isEmpty()) {
                    const int ring = std::max(1, dp(2));
                    c.strokeRoundRect(Rect(b.x, b.y, std::max(0, b.w - ring), std::max(0, b.h - ring)),
                                      std::max(1, itemStyle().radius), itemStyle().focusRing, ring);
                }
                break;
            }
            ++n;
        }
    }

    // ---- 6. KeyTip 徽标 ----
    // 本组**不再自己画**徽标：几何交给 RibbonPage 的浮层统一画。
    // 画在组自己的 paint 里，徽标一定被组矩形裁掉 —— 想让它"浮在按钮上方"就做不到。
    // 见 CommandGroup::keyTipBadges()。
}

void CommandGroup::animateArrowFade() {
    const CommandGroupStyle& s = style();
    for (int dir = -1; dir <= 1; dir += 2) {
        float& v = arrowFade_[static_cast<size_t>(dir + 1)];
        const float target = (hoverArrow_ == dir || pressedArrow_ == dir) ? 1.f : 0.f;
        anim::transition(this, v, target, s.hover.ms, s.hover.ease);
    }
}
// ------------------------------------------------------------------ 交互（按钮自己的事件在 CommandButton 里）

bool CommandGroup::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    setFocus();
    setFocusVisible(false);
    const int arrow = hitArrow(e.pos());
    if (arrow != 0) {
        pressedArrow_ = arrow;
        update();
        e.accept();
        return true;
    }
    return false;
}

bool CommandGroup::mouseReleaseEvent(MouseEvent& e) {
    if (pressedArrow_ == 0) return false;
    const int dir = pressedArrow_;
    pressedArrow_ = 0;
    animateArrowFade();
    if (hitArrow(e.pos()) == dir) scrollPage(dir);
    update();
    e.accept();
    return true;
}

bool CommandGroup::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const int arrow = hitArrow(e.pos());
    if (arrow != hoverArrow_) {
        hoverArrow_ = arrow;
        setCursor(arrow != 0 ? CursorShape::Hand : CursorShape::Arrow);
        animateArrowFade();
        update();
    }
    return false;
}

bool CommandGroup::wheelEvent(MouseEvent& e) {
    if (!hasOverflow()) return false;
    const int delta = e.wheelDelta();
    if (delta == 0) return false;
    const int step = std::max(dp(24), dp(40));
    scrollBy(delta > 0 ? -step : step);
    e.accept();
    return true;
}

void CommandGroup::leaveEvent() {
    if (hoverArrow_ == 0 && pressedArrow_ == 0) return;
    hoverArrow_ = 0;
    setCursor(CursorShape::Arrow);
    animateArrowFade();
    update();
}

void CommandGroup::focusInEvent() {
    if (cursor_ < 0) cursor_ = current_ >= 0 ? current_ : (count() > 0 ? 0 : -1);
    if (cursor_ >= 0) ensureCursorVisible();
    update();
}

void CommandGroup::focusOutEvent() { update(); }

// 键盘：整组一个 Tab 点，组内用方向键走。
// 走位不循环（到头停住）：功能区里 7 条命令带首尾相接时，循环会让用户
// 从最后一组按右键直接跳回第一组，看不出"已经到头了"。
bool CommandGroup::keyPressEvent(KeyEvent& e) {
    if (!isEnabled() || count() == 0) return false;
    const bool horiz = orientation_ == Orientation::Horizontal;
    const int k = e.key();

    int delta = 0;
    if (k == (horiz ? Key_Left : Key_Up)) delta = -1;
    else if (k == (horiz ? Key_Right : Key_Down)) delta = +1;
    if (delta != 0) {
        const int from = cursor_ >= 0 ? cursor_ : (current_ >= 0 ? current_ : (delta > 0 ? -1 : count()));
        const int to = clampInt(from + delta, 0, count() - 1);
        if (to != cursor_) setCursorIndex(to);
        e.accept();
        return true;
    }
    if (k == Key_Home || k == Key_End) {
        setCursorIndex(k == Key_Home ? 0 : count() - 1);
        e.accept();
        return true;
    }
    if (k == Key_Space || k == Key_Return) {
        const int idx = cursor_ >= 0 ? cursor_ : current_;
        if (idx >= 0 && idx < count()) onButtonClicked(idx);
        e.accept();
        return true;
    }
    if (k == Key_PageUp || k == Key_PageDown) {
        if (hasOverflow()) {
            scrollPage(k == Key_PageUp ? -1 : 1);
            e.accept();
            return true;
        }
        return false;
    }
    return false;
}

}   // namespace nui
