// NakedUI - 功能区（Ribbon）：页签条 + 页面 + 分组 + 大/小项 + 画廊
//
// 布局语义参考 PipeUI（Qt 版 `lib/include/pipeui/ribbon/*.hpp`）后重写：
//   - 页签条：自绘 + 矩形命中，不建 N 个 Button（与 TabWidget 同一套）；
//   - 页面：每页一个真控件（`RibbonPage`），切页只 `setVisible`，状态原样保留；
//   - 分组：**不是控件**，是页面里的一段绘制 + 一个矩形；组标题画在底部；
//   - 项：大项（图标在上、文字在下，一列）、小项（图标在左，一列 N 行）、画廊三种，
//     同样不建控件；只有 `addWidget()` 挂进来的是真控件。
//
// v1.40 把 PipeUI 的剩余档位补齐（仍是"搬语义、自绘重写"）：
//   - 密度三档 `RibbonDensity`（Loose 三行 / Normal 两行 / Compact 单行无组标题）；
//   - 溢出两档 `RibbonOverflowMode`（AutoCollapse 组折叠成组名按钮 / ScrollCompact 横向翻页）；
//   - 分组折叠：双击组标题 → 整组收成"组名按钮"，单击开组面板、双击恢复；
//   - Quick Access：页签条右端一小排纯图标按钮；
//   - RibbonGallery：首屏若干条 + 「展开」网格弹层（支持小节与列数）。
//
// 仍然没做（写在 README「还没做」里）：折叠动画、SplitButton/DropDown 子项、
// KeyTip、JSON 布局 / RibbonLayoutOverride、自定义模式（拖拽改布局）。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/timer.h"
#include "nakedui/core/widget.h"
#include "nakedui/widgets/menu.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nui {

class Dialog;
namespace detail { class PageSlide; }

class RibbonBar;
class RibbonChipPopup;
class RibbonCollapsedPreview;
class LineEdit;

// 画廊（RibbonGallery）的一个条目：首屏一条、展开网格里一个格子。
struct RibbonGalleryEntry {
    int id = 0;
    std::string text;
    IconId icon = IconId::None;
    std::string section;   // 展开网格里的小节名（同名归一节）；空串 = 不建小节
    bool checked = false;
    bool enabled = true;
    // C11：绑到命令注册表里的哪条命令。非 0 时文字/图标/勾选/可用状态以注册表为准
    // （`text`/`icon` 变成首次显示的兜底值），改注册表这里就跟着变。
    int commandId = 0;
    // 位图图标（非 SVG）：非空时优先于矢量 icon
    ImageRef bitmapIcon;
};

// ---------------------------------------------------------------- 命令注册表
//
// PipeUI 的 RibbonCommandRegistry / RibbonCommandSpec：一条命令的文本、图标、快捷键、
// KeyTip、可用/勾选状态集中在一处，功能区里的项只记 id。这样"同一个命令出现在
// 快速访问栏 / 功能区 / 命令搜索 / 自定义对话框"里时，改一处就全跟着变。
// 命令种类：只影响搜索结果的排序提示和自定义对话框里的图标，不改变项的行为。
enum class RibbonCommandKind { Button, Toggle, Gallery, Menu, Other };

struct RibbonCommand {
    int id = 0;
    std::string text;
    std::string tooltip;
    std::string shortcut;   // 显示用，如 "Ctrl+S"；搜索也认它
    std::string keyTip;     // 空 = 从 text 派生
    std::string category;   // 命令分组（搜索的第三路匹配、自定义对话框分组）
    std::vector<std::string> roles;   // 只对这些角色可见；空 = 所有角色
    RibbonCommandKind kind = RibbonCommandKind::Button;
    IconId icon = IconId::None;
    bool enabled = true;
    bool checked = false;
    // 位图图标（非 SVG）：非空时优先于矢量 icon
    ImageRef bitmapIcon;
};

class RibbonCommandRegistry {
public:
    void add(RibbonCommand cmd);
    void add(int id, const std::string& text, IconId icon = IconId::None,
             const std::string& tooltip = std::string(), const std::string& shortcut = std::string(),
             const std::string& keyTip = std::string());
    // 幂等登记：id 已经有了就**原样不动**，返回 false。这是"任何一步加按钮都自动进命令工厂"
    // 的底座 —— 宿主先显式 add() 写全元数据（快捷键 / 分组 / KeyTip），后面简写的
    // addLargeButton(id, ...) 不会把那些元数据冲掉。静默（不发 changed）：
    // 调用点自己就在往页里加项，再回头发一次整页刷新只会在加项过程中重入。
    bool addIfAbsent(int id, const std::string& text, IconId icon = IconId::None,
                     const std::string& tooltip = std::string(),
                     RibbonCommandKind kind = RibbonCommandKind::Button);
    void remove(int id);
    void clear();
    void replaceFrom(const RibbonCommandRegistry& source);
    int count() const { return static_cast<int>(items_.size()); }
    bool contains(int id) const { return find(id) != nullptr; }
    const RibbonCommand* find(int id) const;
    RibbonCommand* find(int id);
    bool setEnabled(int id, bool on);
    bool setChecked(int id, bool on);
    bool setText(int id, const std::string& text);
    bool setIcon(int id, IconId icon);
    // 位图图标（非 SVG）：非空优先于矢量；传空清除
    bool setBitmapIcon(int id, const ImageRef& bitmap);
    // 元数据：分组 / 角色白名单 / 种类（都返回是否找到了这条命令）
    bool setCategory(int id, const std::string& category);
    bool setRoles(int id, std::vector<std::string> roles);
    bool setKind(int id, RibbonCommandKind kind);
    // 批量启停：整表，或按分组
    int setEnabledAll(bool on);
    int setEnabledForCategory(const std::string& category, bool on);

    // 当前角色：空 = 不做角色过滤。roles 为空的命令对所有角色可见。
    void setRole(const std::string& role);
    const std::string& role() const { return role_; }
    bool visibleForRole(const RibbonCommand& cmd) const;

    // 命令搜索打分（四路：文本 / 分组 / id / 快捷键）。0 = 不匹配，越大越靠前。
    // 全角字符先折半角、ASCII 转小写（本库没有 ICU，不做完整 NFKC）。
    static int searchScore(const RibbonCommand& cmd, const std::string& pageTitle,
                           const std::string& query);
    // 搜索用的归一化：全角 ASCII → 半角、全角空格 → 空格、字母小写
    static std::string foldForSearch(const std::string& text);

    // 有 spec.keyTip 就用它，否则从 text 派生（第一个字母 / 第一个汉字取整字）
    std::string keyTipOf(int id) const;
    // 从文本派生 KeyTip（ASCII 字母取大写首字母，汉字取整个字）
    static std::string deriveKeyTip(const std::string& text);
    const std::vector<RibbonCommand>& commands() const { return items_; }
    // 按名称（text）排好序的 id 列表。命令搜索、快速访问栏「▾」清单的"其余命令"都按它显示。
    // 排序键是字符串字节序（UTF-8 = Unicode 码点序），库内没有 ICU，不做拼音排序。
    std::vector<int> sortedCommandIds() const;
    // 按「分组 → 名称」排好序的 id 列表（空分组垫底）。只有需要成组展示的地方用它
    //（自定义对话框左树那种树结构，分组必须连续，否则同名分组会重复出现）。
    std::vector<int> groupedCommandIds() const;

    // 任何一条命令的字段变了都会发（增删改、启停、勾选、改名、换图标、换分组）。
    // RibbonBar 订阅它刷新页与快速访问栏；画廊条目的 commandId 绑定也靠它复活。
    Signal<> changed;

private:
    void touch() { changed.emit(); }
    std::vector<RibbonCommand> items_;
    std::string role_;
};

// 宽度不够时的处理策略（整条功能区一份，与密度正交）。
enum class RibbonOverflowMode {
    // 默认：末尾的组折叠成"一个组名按钮"（点开是该组的完整面板）；
    // 连组名按钮都排不下时，剩下的组才收进右端「»」。
    AutoCollapse,
    // 组一律一行排开、不折叠，越过页宽的部分用页面左右两侧的箭头 / 滚轮横向翻。
    ScrollCompact,
};

// 一页：若干分组，每组里若干项。所有几何都按当前宽度现算（与 Toolbar 一样靠缓存失效）
class RibbonPage : public Widget {
public:
    // Auto（C5）：页宽不够时整组从 Large 降到 Small；页面统一决策，不逐项乱跳。
    enum class ItemSize { Small, Medium, Large, Auto };
    // 勾选三态（C10）：Partially 只由宿主设置，点击仍在未选↔选中之间走。
    enum class CheckState { Unchecked, Checked, Partially };

    explicit RibbonPage(Widget* parent = nullptr);

    // ---- 密度 / 溢出 / 组标题 ----
    void setDensity(RibbonDensity d);
    RibbonDensity density() const { return density_; }
    // Compact 密度下恒不画（那一行要用来放项），这里只影响 Loose / Normal
    void setGroupTitlesVisible(bool on);
    bool groupTitlesVisible() const { return showTitles_; }
    void setOverflowMode(RibbonOverflowMode m);
    RibbonOverflowMode overflowMode() const { return overflow_; }
    // 只有 ScrollCompact 且内容比页宽时才真的能滚
    int scrollOffset() const;
    void setScrollOffset(int px);
    bool canScroll() const;
    Rect scrollLeftRect() const;    // 能滚动时才有内容
    Rect scrollRightRect() const;
    // 箭头当前是否露出来（压在内容上、不占布局，所以"翻不动"的那一侧连命中都不收）
    bool scrollLeftShown() const;
    bool scrollRightShown() const;
    int contentWidth() const;       // 全部组一字排开的总宽（滚动档的上限）

    // ---- 加分组 / 加项 ----
    int addGroup(const std::string& title);
    // 指定稳定 id 建组（自定义布局的「新建组」/applyLayout 用）：id 为空或已存在时
    // 退化成 addGroup 的自动 id；返回新组下标
    int addGroupWithId(const std::string& id, const std::string& title);
    int groupCount() const { return static_cast<int>(groups_.size()); }
    void setGroupTitle(int group, const std::string& title);
    std::string groupTitle(int group) const;
    std::string groupId(int group) const;              // 稳定标识（自动 gN，可改名不影响）
    void setGroupId(int group, const std::string& id);
    int groupIndexById(const std::string& id) const;   // -1 = 没有
    std::string itemKey(int index) const;              // 稳定标识：命令 id，重复项带 #2
    // 组右下角的 dialog launcher 小箭头；点了发 dialogLauncherClicked(group)
    void setGroupDialogLauncher(int group, bool on);
    bool groupDialogLauncher(int group) const;

    // 都返回"项下标"（全局，从 0 起）。id 给调用方认，同一页里应当唯一。
    int addLargeButton(int group, int id, const std::string& text, IconId icon,
                       const std::string& tooltip = std::string());
    int addLargeToggle(int group, int id, const std::string& text, IconId icon,
                       const std::string& tooltip = std::string());
    int addMediumButton(int group, int id, const std::string& text, IconId icon,
                        const std::string& tooltip = std::string());
    int addMediumToggle(int group, int id, const std::string& text, IconId icon,
                        const std::string& tooltip = std::string());
    int addSmallButton(int group, int id, const std::string& text, IconId icon,
                       const std::string& tooltip = std::string());
    int addSmallToggle(int group, int id, const std::string& text, IconId icon,
                       const std::string& tooltip = std::string());
    int addSeparator(int group);
    int addWidget(int group, Widget* w, ItemSize size = ItemSize::Large);   // 真控件：接管所有权，页面只摆几何
    // 真控件的档位照 PipeUI 的 WidgetSlot：Large 独占一列（按自身 sizeHint 垂直居中，
    // 列宽不窄于 largeButtonWidth）；Medium / Small 落进中项 / 小项列里上下堆叠，
    // 行高由内容区均分 —— 「全局编号 / 当前编号」就是两个 Small 槽位同列两行。

    // ---- C4：轻量项 ----
    // Label：一行说明文字，跟着小按钮列的行高走，不吃点击；
    // Spacer：定宽占位（像素），用来把后面的项推到右边。
    int addLabel(int group, const std::string& text, ItemSize size = ItemSize::Large);
    int addSpacer(int group, int widthPx);

    // ---- E：「标签 + 控件」一行（Small 槽位）----
    // 组里那种"全局编号 [开关]"、"当前编号 [输入框]"的格子。以前宿主得
    //   new Widget → new Layout(Horizontal, Margins(6,0,6,0), 6) → new Label
    //   → 放控件 → setFixedSize(dp(132), dp(22))  → addWidget(..., Small)
    // 五六行，宽度还是硬编码（换 DPI/换字号就错）。
    // 这里：宽度默认不写死（= 标签 + 间距 + 控件，随字号自适应），
    // 只有需要"两行等宽对齐"时才显式给 widthDp（0 = 自适应）。
    // 返回这个槽位控件本身，方便宿主再改（setMaximumWidth 之类）。
    Widget* addLabeledSlot(int group, const std::string& label, Widget* control,
                           int widthDp = 0, bool mutedLabel = true);

    // ---- C1：组图标 ----
    // 折叠成组名按钮时画在文字上方；组面板标题左侧也会用。
    void setGroupIcon(int group, IconId icon);
    IconId groupIcon(int group) const;

    // ---- C2：折叠组"面板打开中"高亮 ----
    // 只改底色，不动几何；面板关掉时记得拨回来（openGroupPanel 自己会管）。
    void setCollapsedGroupActive(int group, bool on);
    bool isCollapsedGroupActive(int group) const;

    // ---- C7：项外框（四件）----
    // 默认关闭：Ribbon 的常态是"无边框平面块 + hover/checked 才有底色"。
    void setItemBorderVisible(int id, bool on);
    bool itemBorderVisible(int id) const;
    void setItemBorderColor(int id, Color color);
    Color itemBorderColor(int id) const;
    void setItemBorderWidth(int id, int px);
    int itemBorderWidth(int id) const;
    void setItemBorderRadius(int id, int radiusPx);   // -1 = 跟随档位圆角
    int itemBorderRadius(int id) const;

    // ---- C10：勾选三态 ----
    void setItemCheckState(int id, CheckState state);
    CheckState itemCheckState(int id) const;

    // ---- C9：菜单弹前回调 ----
    // 下拉菜单每次弹出前调一次，宿主按当前文档状态改 enabled / checked / text。
    // 返回空 = 不接管，用静态度量。
    void setItemMenuAboutToShow(int id, std::function<void(std::vector<MenuItem>&)> cb);
    bool hasItemMenuAboutToShow(int id) const;

    // 画廊：首屏显示 visibleItems 条（0 = 按密度自动，最多列数×行数），
    // 右侧「展开」按钮弹出完整网格（columns <= 0 时按 4 列算）。
    int addGallery(int group, const std::vector<RibbonGalleryEntry>& entries, int visibleItems = 0,
                   int columns = 0);
    void setGalleryColumns(int itemIndex, int columns);
    void setGalleryEntryChecked(int itemIndex, int entryId, bool on);
    int galleryEntryCount(int itemIndex) const;
    void showGalleryPopup(int itemIndex);                       // 展开画廊弹层（等价 PipeUI showPopup）
    void setGalleryEntryEnabled(int itemIndex, int entryId, bool on);
    bool galleryEntryEnabled(int itemIndex, int entryId) const;
    bool galleryEntryChecked(int itemIndex, int entryId) const;
    // C11：把一个画廊条目绑到命令注册表（0 = 解绑）。绑定后文字/图标/勾选/可用状态都跟着表走，
    // 点条目翻转的是注册表里的 checked（表变了会发 changed，RibbonBar 负责整页刷新）。
    void setGalleryCommandId(int itemIndex, int entryId, int commandId);
    int galleryCommandId(int itemIndex, int entryId) const;
    // 位图图标（非 SVG）：非空优先于矢量
    void setGalleryEntryBitmapIcon(int itemIndex, int entryId, const ImageRef& bitmap);

    // ---- 命令注册表（可选）----
    // 设了表以后用 addCommand：文本 / 图标 / 勾选 / 可用状态都从表里取，
    // 之后改表调 refreshCommands() 就能整页刷新（PipeUI 的"命令中心"）。
    // 注册表是**唯一**的命令工厂：addLargeButton / addSmallToggle / addWidget(CommandGroup)
    // 这些入口都会自动登记（见 registerCommandItem / CommandGroup::setCommandRegistry），
    // 命令搜索与快速访问自定义清单只从表里取，所以"界面上有、搜不到"不再可能。
    void setCommandRegistry(RibbonCommandRegistry* reg) { registry_ = reg; }
    RibbonCommandRegistry* commandRegistry() const { return registry_; }
    int addCommand(int group, int id, ItemSize size, bool toggle = false);
    void refreshCommands();

    // ---- 下拉按钮（PipeUI RibbonDropDownButton / SplitButton）----
    // 整颗按钮弹菜单；setItemSplit(true) 后只有右侧那个小箭头区弹菜单，
    // 点主体照旧发 clicked（SplitButton 的两段行为）。
    // ---- 组/项级布局覆盖（R5 续）----
    void setGroupVisible(int group, bool on);
    bool groupVisible(int group) const;
    bool moveGroup(int from, int to);
    void setItemHidden(int id, bool on);
    bool isItemHidden(int id) const;
    void setItemSize(int id, ItemSize size);
    ItemSize itemSize(int id) const;             // 非按钮类项返回 Small（仅作占位）

    // ---- C8 运行时重排 ----
    bool moveItem(int fromIndex, int toIndex);            // 页内/跨组移动（保持组区间连续）
    int detachItem(int id);                               // 摘下，返回句柄；-1 = 没有
    bool attachItem(int handle, int group, int atIndex);  // 放回（atIndex < 0 = 追加到组尾）
    int detachedItemCount() const { return static_cast<int>(detached_.size()); }
    int detachedItemId(int handle) const;

    void setItemMenu(int id, std::vector<MenuItem> items);
    bool hasItemMenu(int id) const;
    void setItemSplit(int id, bool on);
    Rect itemMenuRect(int id) const;   // 箭头区（没有菜单返回空）

    // ---- 勾选项（PipeUI RibbonCheckBox）：一行"方框 + 文字"，点一下翻转 ----
    int addLargeCheck(int group, int id, const std::string& text, IconId icon = IconId::None,
                      const std::string& tooltip = std::string());
    int addSmallCheck(int group, int id, const std::string& text, IconId icon = IconId::None,
                      const std::string& tooltip = std::string());

    // ---- KeyTip ----
    std::string keyTipOfItem(int index) const;              // 空 = 这项没有 KeyTip
    void paintKeyTipOverlay(Canvas& c);                     // 浮层：所有徽标最后画一遍
    int itemByKeyTipSequence(const std::string& seq) const;  // -1 = 没匹配
    // ---- 键盘光标（PipeUI RibbonPage::keyboardTargets 的项级等价物）----
    // 项是画出来的，不是控件，所以光标用"项下标 / 折叠组下标"表示：
    // item >= 0 指向项，foldedGroup >= 0 指向折叠后的组名按钮（PipeUI 里折组算一格）。
    struct Cursor {
        int item = -1;
        int foldedGroup = -1;
        bool valid() const { return item >= 0 || foldedGroup >= 0; }
    };
    Cursor keyboardCursor() const { return cursor_; }
    void setKeyboardCursor(Cursor c);
    void clearKeyboardCursor();
    // 按几何找邻居（同排/同列优先），dx/dy 只该有一个非零
    bool moveKeyboardCursor(int dx, int dy);
    bool activateKeyboardCursor();
    // 徽标由页面自己画：RibbonPage 是子控件，画在 RibbonBar::paint 里会被整块盖掉。
    void setKeyTipBadges(bool on, const std::string& filter = std::string());
    bool keyTipBadges() const { return keyTipBadges_; }
private:
    // 把徽标状态转给页内嵌的命令组（组的按钮不是页条目，页面画不到）
    static void propagateKeyTips(Widget* w, bool on, const std::string& filter);
public:
    int itemCountInGroup(int group) const;
    int itemGroupOf(int index) const;                        // 项属于哪一组；-1 = 越界
    void setItemCheckBox(int id, bool on);                   // 把一项变成"勾选项"外观
    std::string exportItem(int index) const;                 // 一行布局描述（导出用）

    int itemCount() const { return static_cast<int>(items_.size()); }

    // ---- 项属性（按 id；找不到静默忽略）----
    void setItemEnabled(int id, bool on);
    bool isItemEnabled(int id) const;
    void setItemChecked(int id, bool on);
    bool isItemChecked(int id) const;
    void setItemText(int id, const std::string& text);
    std::string itemText(int id) const;
    // 按项下标直接取（命令面板 / 外部枚举用，不必先知道 id）
    std::string itemTextByIndex(int index) const;
    IconId itemIcon(int index) const;
    // 位图图标（非 SVG）：非空优先于矢量；传空清除，回到矢量 icon
    void setItemBitmapIcon(int id, const ImageRef& bitmap);
    ImageRef itemBitmapIcon(int index) const;
    int itemIdByIndex(int index) const;
    bool itemCheckedByIndex(int index) const;
    CheckState itemCheckStateByIndex(int index) const;
    bool itemAccessible(int index) const;
    bool itemAccessibleEnabled(int index) const;
    bool itemAccessibleToggle(int index) const;
    void activateIndex(int index);   // 等价于用鼠标点了这一项
    void setItemToolTip(int id, const std::string& tip);

    // ---- 组折叠（PipeUI B-01 / B-06 的语义）----
    // 手动折叠：该组收成一个"组名按钮"（整字竖排），单击开组面板、双击恢复。
    void setGroupCollapsed(int group, bool on);
    bool isGroupCollapsed(int group) const;      // 手动折叠 或 被空间挤成按钮
    bool isGroupAutoCollapsed(int group) const;  // 只因为空间不够
    Rect collapsedGroupRect(int group) const;    // 组名按钮矩形（没折叠返回空）
    void collapseAllGroups(bool on);

    // ---- 外观 ----
    void setStyle(const RibbonStyle& s);
    // 页底板圆角 / 左右留白的覆盖（px，-1 = 跟随样式）。由 RibbonBar::setAppearance 下发
    void setContentMetricsOverride(int radiusPx, int sideMarginPx);
    int contentMetricsRadius() const { return appearanceRadiusPx_; }
    int contentMetricsSide() const { return appearanceSidePx_; }
    // false = 小/中项只画图标（PipeUI showAllText 的最小实现：几何不变，仅不落字）
    void setShowAllText(bool on);
    bool showAllText() const { return showAllText_; }
    // ---- 自定义模式（B18，只做视觉与命中，不做拖拽）----
    void setCustomizeMode(bool on);
    bool isCustomizeMode() const { return customizeMode_; }
    Rect groupHandleRect(int group) const;                 // 组左上角的把手
    int customizeGroupAt(const Point& local) const;        // -1 = 没有
    Signal<int> customizeGroupClicked;                     // (group) 自定义模式下点了某组

    void setGroupTitleUnderline(bool on);
    bool groupTitleUnderline() const { return groupTitleUnderline_; }
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const RibbonStyle& style() const;
    void notifyStyleChanged() override;

    // ---- 几何（本地坐标）----
    Rect groupRect(int group) const;
    Rect itemRect(int index) const;         // 收进「»」或藏在折叠组里的项返回空矩形
    Rect launcherRect(int group) const;
    Rect overflowRect() const;              // 没有溢出时为空
    Rect galleryChipRect(int itemIndex, int entry) const;    // 画廊首屏第 entry 个槽位
    Rect galleryRailRect(int itemIndex) const;               // 画廊右侧导轨整块
    Rect galleryUpRect(int itemIndex) const;                 // 导轨上翻格
    Rect galleryDownRect(int itemIndex) const;               // 导轨下翻格
    Rect galleryExpandRect(int itemIndex) const;             // 画廊导轨「展开」
    int itemAt(const Point& local) const;   // 项下标；-1 = 空白 / 分组 / 「»」
    int groupAt(const Point& local) const;  // 命中分组；-1 = 没命中
    int groupTitleAt(const Point& local) const;   // 只命中底部标题条；-1 = 没命中
    bool isOverflowing() const;
    int collapsedGroupCount() const;        // 收进「»」的组数（自动折叠的组不算）

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    const RibbonMetrics& metrics() const;
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    void paint(Canvas& c) override;
    bool animate(double dtMs) override;
    // 浮层：本页的条目、以及各命令组里的真按钮，KeyTip 徽标都在这里**最后**画一遍。
    // 组的绘制有自己的裁剪区，画在组里就浮不到组上方；页面这一层不受那个裁剪。
    // 注意：子控件是被父级用 paintTreeCulled 递归画的（paintTree 只在自己是根时走），
    // 所以浮层挂在 paintTreeCulled 末尾，而不是 paintTree。
    void paintTreeCulled(Canvas& c, const Rect& cull) override;
    void resizeEvent(const Size& oldSize) override;   // 尺寸变了要重新摆"组里的真控件"
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    void leaveEvent() override;

    Signal<int> clicked;                 // (id)
    Signal<int, bool> toggled;           // (id, checked)
    Signal<int> dialogLauncherClicked;   // (group)
    Signal<int> groupButtonClicked;      // 折叠组的组名按钮被点（已弹出组面板）
    Signal<int, int> itemMenuTriggered;  // 下拉按钮的菜单里选中了一项：(项 id, 菜单项 id)
    Signal<> requestToolTipRefresh;      // 换个项就让宿主重排气泡（RibbonBar 转给 Window）

private:
    friend class RibbonChipPopup;
    friend class RibbonBar;

    enum class Kind { LargeButton, LargeToggle, MediumButton, MediumToggle, SmallButton, SmallToggle, Separator, Widget, Gallery, Label, Spacer };
    struct Item {
        Kind kind = Kind::SmallButton;
        int id = 0;
        int group = 0;
        std::string text;
        std::string layoutKey;
        std::string tooltip;
        IconId icon = IconId::None;
        bool enabled = true;
        bool checked = false;
        bool partial = false;                      // 三态里的"部分选中"（C10）
        Widget* widget = nullptr;
        std::vector<RibbonGalleryEntry> entries;   // Gallery
        int visible = 0;                           // Gallery：首屏条数（0 = 自动，最多 6）
        int columns = 0;                           // Gallery：展开网格列数（0 = 4）
        int baseFirst = 0;                         // Gallery：首屏第一条的下标（导轨上/下翻页用）
        // Gallery 首屏翻页动画：<0 表示静止；动画中 baseFirst 已是目标首项，绘制按下面的
        // 起止首项在格子间横向滑动（对齐 PipeUI RibbonGallery::_pageAnimation）。
        int pageAnimFrom = 0;
        int pageAnimTo = 0;
        float pageAnimMs = -1.f;
        bool checkBox = false;                     // 勾选项（RibbonCheckBox）
        bool hidden = false;                       // 布局覆盖：隐藏（不占位、不画、不可点）
        std::vector<MenuItem> menu;                // 非空 = 下拉按钮
        bool split = false;                        // true = 只有箭头区弹菜单
        bool autoSize = false;                     // C5：页面可把 Large 降到 Small
        ItemSize widgetSize = ItemSize::Large;      // Widget / Label 的槽位档位（PipeUI WidgetSlot 口径）
        int spacerW = 0;                           // Spacer 的固定宽度
        // C7：项外框四件
        bool borderOn = false;
        Color borderColor;                         // a == 0 时取主题 border
        int borderWidth = 1;
        int borderRadius = -1;                     // -1 = 跟随档位圆角
        // C9：弹前回调
        std::function<void(std::vector<MenuItem>&)> menuHook;
        // 大按钮标签的两行断行缓存（绘制期懒算；标签 / 可用宽 / 行高任一变化即失效）
        mutable std::string wrapText;
        mutable std::string wrapL1;
        mutable std::string wrapL2;
        mutable int wrapW = -1;
        mutable int wrapLineH = -1;
        // 位图图标（非 SVG）：非空时优先于矢量 icon
        ImageRef bitmapIcon;
    };
    struct Group {
        std::string title;
        bool launcher = false;
        int first = 0;   // 项区间的起点（items_[first, first+count)）
        int count = 0;
        bool userCollapsed = false;   // 用户手动折叠
        std::string key;              // 稳定组标识（布局覆盖用）
        bool visible = true;          // 布局覆盖：整组隐藏（宽算 0）
        IconId icon = IconId::None;   // C1：组图标
    };

    static bool isToggle(Kind k) { return k == Kind::LargeToggle || k == Kind::MediumToggle || k == Kind::SmallToggle; }
    static bool isLarge(Kind k) { return k == Kind::LargeButton || k == Kind::LargeToggle; }
    static bool isMedium(Kind k) { return k == Kind::MediumButton || k == Kind::MediumToggle; }
    static bool isButtonLike(Kind k);

    int titleHeightPx() const;             // 已经按"密度 / 标题开关"折算过的实际高度
    int densityRows() const;
    bool compactRow() const;               // 溢出 = ScrollCompact：所有组一行排开、不折叠，越界靠箭头翻
    bool forceSmall() const;               // 滚动档：所有项一律按 Small 排（PipeUI 的 Auto 小档）
    bool largeAsSmall() const;             // 大项当中项画：Compact 密度 或 样式把 largeW 收成 0
    int indexOfId(int id) const;
    int append(int group, Item it);
    bool applyItemOrder(int group, const std::vector<std::string>& keys);
    // C5：Auto 项按页面当前档位解析出的实际形态（autoSmall_ 只由 ensureLayout 改）
    Kind fitKind(const Item& it) const;
    int currentIcon(int which) const;      // which: 0=大 1=小
    int naturalWidth() const;              // 全部组一字排开的宽度（sizeHint 用）
    int foldedWidth(const Group& g) const; // 折叠成组名按钮时的宽
    int pageHeightHint() const;
    bool interactive(int index) const;
    void invalidate() const;
    void ensureLayout() const;
    void syncWidgets();
    void openGroupMenu();
    void openItemMenu(int index);   // 下拉按钮：在箭头方块旁弹 Menu
    void openGroupPanel(int group);
    void openGallery(int index);
    void activate(int index);
    void activateEntry(int index, int entryId);
    void updateHover(int index);
    int smallTextWidth(const Item& it) const;
    int labelWidthPx(const Item& it) const;   // C4：说明文字列宽
    int nextLightId() const;                  // C4：标签/空档的页内唯一负 id
    int itemWidthPx(const Item& it) const;
    // 下拉箭头的位置跟"按钮实际形状"走（PipeUI RibbonDropDownButton::effectiveArrowPlacement）：
    // 宽松三行里的大项底部有一条空带 → 箭头做底部横带；其余一律右侧竖条。
    Rect itemMenuRectAt(int index) const;
    bool bottomArrow(Kind k) const;
    int arrowStripW() const;              // 右侧竖条的宽（小/中项口径）
    int arrowStripW(Kind k) const;        // 按档位取：大项的竖条更窄，别把文字挤走
    int menuTailW(const Item& it) const;  // 这颗按钮的文字右边要留出的量（不占则 0）
    int groupWidthPx(int group) const;
    int chipWidth(const std::string& text) const;
    int galleryCols(const Item& it) const;
    int galleryVisibleCount(const Item& it) const;
    int galleryRailW() const;               // 画廊右侧导轨宽（PipeUI: clamp(h/5,12,14)）
    int galleryItemWidth(const Item& it) const;   // 画廊整块宽 = 留白 + n*格宽 + 导轨
    int galleryChipW(const Item& it) const;       // 单格宽（PipeUI: max(48, largeButtonWidth)）
    int gallerySlotW(const Item& it) const;       // 槽位宽 = 格宽 + 3（格间隙仍占位）
    void galleryPage(int itemIndex, int dir);     // 上/下翻一屏（改 baseFirst）
    // C11：条目绑了注册表就以表为准（未绑 / 表里没有 → 用条目自己的字段）
    const RibbonCommand* galleryCommand(const RibbonGalleryEntry& e) const;
    bool galleryEntryIsChecked(const RibbonGalleryEntry& e) const;
    bool galleryEntryIsEnabled(const RibbonGalleryEntry& e) const;
    IconId galleryEntryIcon(const RibbonGalleryEntry& e) const;
    std::string galleryEntryText(const RibbonGalleryEntry& e) const;
    void scrollBy(int px);
    void applyScrollOffset(int px);
    int scrollMax() const;
    int scrollStep() const;                 // 翻页步长 = 半个可视区

    std::vector<Item> items_;
    std::vector<Group> groups_;
    std::vector<Item> detached_;   // C8：摘下来的项，等着放回
    int groupSerial_ = 0;
    void normalizeGroups();        // 把 items_ 按组序重排成连续区间
    // 统一登记入口：所有"加命令型项"的方法（addLarge*/addMedium*/addSmall*/addXxxCheck）
    // 都在 append 之前调它。表没绑（页独立使用时）就跳过，行为与以前一致。
    // 新登记的条目会顺手把分组填成"它所在的 Ribbon 组标题"—— 命令搜索与 QAT 清单
    // 按「分组 → 名称」排序，靠的就是这个字段。
    void registerCommandItem(int group, int id, const std::string& text, IconId icon,
                             const std::string& tooltip, RibbonCommandKind kind);
    RibbonCommandRegistry* registry_ = nullptr;

    RibbonDensity density_ = RibbonDensity::Loose;
    RibbonOverflowMode overflow_ = RibbonOverflowMode::AutoCollapse;
    bool showTitles_ = true;
    bool keyTipBadges_ = false;
    bool customizeMode_ = false;
    std::string keyTipFilter_;
    Cursor cursor_;               // 键盘光标（项 / 折叠组）
    mutable int scrollOffset_ = 0;
    mutable int scrollTarget_ = 0;
    mutable int scrollFrom_ = 0;
    mutable float scrollAnimMs_ = -1.f;   // <0 表示没有滚动动画在跑

    int hovered_ = -1;         // 项下标；-2 = 右端「」；-3 = 左箭头；-4 = 右箭头
    float hover01_ = 0.f;      // 当前悬停项 hover 淡入系数（RibbonStyle.hover）
    float press01_ = 0.f;      // 当前按下项按下/回弹过渡系数
    int lastHovered_ = -1;     // 移出后保留最后悬停项，hover 光晕才能淡出
    int lastPressed_ = -1;     // 松开后保留最后按下项，按下光晕才能淡出
    int hoveredGroup_ = -1;
    int hoveredLauncher_ = -1;
    int hoveredGroupBtn_ = -1; // 折叠组的组名按钮
    int hoveredChip_ = -1;     // 画廊首屏的第几条
    int hoveredMenu_ = -1;     // SplitButton 的箭头区悬停（项下标；和主体各亮各的）
    int pressed_ = -1;
    bool pressedSplitArrow_ = false;  // pressed_ 那一下按的是 SplitButton 的箭头区
    int pressedLauncher_ = -1;
    int pressedGroupBtn_ = -1;
    int pressedArrow_ = 0;     // -1 左 / +1 右 / 0 无
    int pressedChip_ = -1;
    int activeCollapsedGroup_ = -1;   // C2：面板打开中的折叠组（只影响底色）
    mutable bool autoSmall_ = false;  // C5：当前页 Auto 项按 Small 排（ensureLayout 决定）

    // 缓存：宽高一变就重排（换密度/字号会改高度，所以两侧都要盯）
    mutable std::vector<Rect> rects_;
    mutable std::vector<Rect> launchers_;
    mutable std::vector<Rect> groupRects_;
    mutable std::vector<Rect> collapsedRects_;
    mutable std::vector<bool> hiddenGroup_;
    mutable std::vector<bool> autoFolded_;
    mutable Rect overflowRect_;
    mutable Rect leftArrowRect_;
    mutable Rect rightArrowRect_;
    mutable int contentWidth_ = 0;
    // 可视区（滚动档两侧要留翻页箭头，可用宽比页宽窄）：偏移上限与裁剪都按它算
    mutable int viewportLeft_ = 0;
    mutable int viewportWidth_ = 0;
    mutable bool layoutDirty_ = true;
    mutable int cachedWidth_ = -1;
    mutable int cachedHeight_ = -1;
    // 外观覆盖（R3）：-1 = 跟随样式；由 RibbonBar::setAppearance 下发，已经是 px
    int appearanceRadiusPx_ = -1;
    int appearanceSidePx_ = -1;
    bool showAllText_ = true;
    bool groupTitleUnderline_ = false;

    mutable RibbonStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    mutable RibbonMetrics metrics_;
    mutable bool metricsDirty_ = true;
};

// 页签外观四档（PipeUI RibbonTabStyle）。Underline 是当前唯一的形态，其余三档默认不影响观感。
enum class RibbonTabStyle {
    Underline,   // 选中只有一条底部强调线（默认）
    Tab,         // 选中铺一块圆角底
    Combined,    // 圆角底 + 底部强调线
    Connected,   // 选中页签与下方页面底板连成一片
};

// 外观开关（PipeUI RibbonAppearance）。默认值 == 现在的观感，升级不变样。
struct RibbonAppearance {
    int contentRadius = -1;             // 页底板圆角；-1 = 跟随样式
    int contentSideMargin = -1;         // 页底板左右留白；-1 = 跟随样式
    bool groupTitleUnderline = false;   // 组标题下加一条细线
    bool showAllText = true;            // false = 小项只画图标（几何不变，留给布局模型再收）
    bool effects = true;                // 阴影/渐变一类的装饰开关
    bool separateSurface = false;       // 页签条与内容卡分成两块底（默认关，等于现观感）
    int surfaceInset = 0;               // 两块底之间露出的空隙（仅 separateSurface 时生效）
};

// ---- 布局覆盖模型（R5 / PipeUI RibbonLayout）----
// 只描述"哪些页、按什么顺序、页里有哪些组"，不存像素。baseVersion 是生成这份布局时
// 的功能区版本；导入时版本落后就把"注册表里有、布局里没有"的命令收进「新命令」组，
// 免得升级后新功能在自定义布局里彻底消失。
struct RibbonLayoutItem {
    std::string key;        // 命令 id，重复项带 #2
    bool visible = true;
    int size = -1;          // 0=Small 1=Medium 2=Large；-1 = 不指定
};

struct RibbonLayoutGroup {
    std::string id;         // 稳定组 id（gN）
    std::string title;
    bool visible = true;
    std::vector<RibbonLayoutItem> items;
};

struct RibbonLayoutPage {
    std::string id;
    std::string title;
    bool visible = true;
    std::vector<std::string> groupTitles;   // 兼容旧的只记标题
    std::vector<RibbonLayoutGroup> groups;  // 组级覆盖（顺序 / 隐藏 / 项）
};

struct RibbonLayout {
    int baseVersion = 0;   // 布局基于哪个功能区版本（0 = 未知）
    int version = 0;       // 功能区当前版本（导出时写 RibbonBar::layoutVersion()）
    std::vector<RibbonLayoutPage> pages;
};

// 快速访问栏的数据（R4 收口）：内建 QAT 和独立 RibbonQuickAccessBar 共用一份。
// 以前两边各存一份 vector，"内建里加了一项、独立栏看不到"这种分叉全得宿主自己抹平；
// 现在鼠标点在哪个视图上都只是改这份数据，改完发 changed，两个视图各自重排重画。
class RibbonQuickAccessModel {
public:
    struct Item {
        int id = 0;
        IconId icon = IconId::None;
        std::string tooltip;
        bool checked = false;
        // 位图图标（非 SVG）：非空时优先于矢量 icon
        ImageRef bitmapIcon;
    };

    // 返回按钮下标；id 已经存在时不再追加，返回已有下标（同 id 不重复）
    int add(int id, IconId icon = IconId::None, const std::string& tooltip = std::string(),
            bool checked = false);
    bool remove(int id);
    void clear();
    int count() const { return static_cast<int>(items_.size()); }
    bool empty() const { return items_.empty(); }
    // 越界返回一个静态空项，视图里不用每次判空
    const Item& item(int index) const;
    const Item* find(int id) const;
    int indexOf(int id) const;   // -1 = 没有
    bool contains(int id) const { return indexOf(id) >= 0; }
    bool setChecked(int id, bool on);
    bool isChecked(int id) const;
    bool setIcon(int id, IconId icon);
    // 位图图标（非 SVG）：非空优先于矢量；传空清除
    bool setBitmapIcon(int id, const ImageRef& bitmap);
    bool setTooltip(int id, const std::string& text);
    bool move(int from, int to);
    const std::vector<Item>& items() const { return items_; }
    // 按命令注册表刷新名字与图标（id 不在表里的保持原样）
    void syncFromRegistry(const RibbonCommandRegistry& reg);

    Signal<> changed;

private:
    std::vector<Item> items_;
};

// 独立的快速访问栏（R4 / PipeUI RibbonQuickAccessBar）。它只认 id + 图标 + 勾选，
// 不依赖 RibbonBar：宿主可以把它塞进页签行（setTabRowLeadingWidget）、挂到标题栏，
// 或干脆独立摆一条。点击只发 clicked(id)，动作由宿主接。
class RibbonQuickAccessBar : public Widget {
public:
    RibbonQuickAccessBar();
    // 换成外部模型：内建 QAT 与它共用一份数据（生命周期归调用方）；传 nullptr 回到自带模型
    void setModel(RibbonQuickAccessModel* m);
    RibbonQuickAccessModel* model() const { return model_; }
    void add(int id, IconId icon, const std::string& tooltip = std::string(), bool checked = false);
    void remove(int id);
    void clear();
    int count() const { return model_->count(); }
    void setChecked(int id, bool on);
    bool isChecked(int id) const;
    void setMaxVisible(int n);   // 0 = 不限；超出部分收进右端「⋯」
    int maxVisible() const { return maxVisible_; }
    // 右端常驻的「▾」：自定义快速访问栏（PipeUI RibbonQuickAccessBar::_customize）。
    // 与「⋯」不是一回事：「⋯」是"被 maxVisible 挡掉的那几项"，
    // 「▾」是"想加/想删快捷命令"的入口，恒在、和条目数无关。
    void setCustomizeVisible(bool on);
    bool isCustomizeVisible() const { return customizeVisible_; }
    Rect customizeRect() const;
    Rect itemRect(int index) const;
    Rect overflowRect() const;
    Size sizeHint() const override;
    Size minimumSizeHint() const override { return sizeHint(); }
    void paint(Canvas& c) override;
    void notifyStyleChanged() override;

    Signal<int> clicked;          // (id)
    Signal<int> overflowClicked;  // 点了「⋯」，宿主自己弹菜单
    Signal<> customizeClicked;    // 点了「▾」

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

private:
    int side() const;
    int iconSide() const;
    int visibleCount() const;
    RibbonQuickAccessModel owned_;
    RibbonQuickAccessModel* model_ = nullptr;
    int modelConn_ = 0;
    int maxVisible_ = 0;
    bool customizeVisible_ = false;
    int hovered_ = -1;
    int pressed_ = -1;
    int hoveredOverflow_ = -1;
    bool hoveredCustomize_ = false;
    bool pressedCustomize_ = false;
    float hover01_ = 0.f;
    float press01_ = 0.f;
    int lastHoverKind_ = 0;   // 1 项 / 2 溢出 / 3 自定义
    int lastHoverIndex_ = -1;
    int pressKind_ = 0;
    int pressIndex_ = -1;
    int lastPressKind_ = 0;
    int lastPressIndex_ = -1;
    Rect glowRect(int kind, int index) const;
};

// 命令搜索按钮（PipeUI 的 RibbonCommandSearchButton）：一个放大镜方按钮。
// 它不依赖 RibbonBar —— 点击只发 clicked，宿主自己接 openCommandSearch()，
// 于是同一枚按钮既能待在页签行右端（RibbonBar 自己画的那一格），
// 也能被标题栏收养（RibbonForm 的 ChromePlacement::TitleBar 就是这么摆的：
// 放大镜排在"联系我们"左侧，和 H 版一致）。
class RibbonCommandSearchButton : public Widget {
public:
    RibbonCommandSearchButton();
    // 0 = 跟主题 quickAccessButton / quickAccessIcon；都收**逻辑像素**
    void setButtonSize(int logicalPx);
    int buttonSize() const;
    void setIconExtent(int logicalPx);
    int iconExtent() const;
    void setTooltip(const std::string& text) { tooltip_ = text; }
    const std::string& tooltip() const { return tooltip_; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return sizeHint(); }
    void paint(Canvas& c) override;
    void notifyStyleChanged() override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    Signal<> clicked;

private:
    int sizeDp_ = 0;
    int iconDp_ = 0;
    bool hovered_ = false;
    bool pressed_ = false;
    float hover01_ = 0.f;
    float press01_ = 0.f;
    std::string tooltip_ = "搜索命令";
};

// 整条功能区：顶部页签条（+ 右端 Quick Access）+ 下方当前页
class RibbonBar : public Widget {
public:
    explicit RibbonBar(Widget* parent = nullptr);
    ~RibbonBar() override;

    RibbonPage* addPage(const std::string& title, IconId icon = IconId::None);
    RibbonPage* insertPage(int index, const std::string& title, IconId icon = IconId::None);
    RibbonPage* page(int index) const;
    int pageCount() const { return static_cast<int>(tabs_.size()); }
    int currentIndex() const { return current_; }
    void setCurrentIndex(int index);
    void removePage(int index);            // 返回所有权给调用方（与 TabWidget 一致）
    void setPageTitle(int index, const std::string& title);
    std::string pageTitle(int index) const;
    void setPageIcon(int index, IconId icon);

    // ---- 页 id 与页操作（PipeUI A-04 / A-05 / A-06）----
    //
    // 页 id 是稳定主键：换序、关闭、恢复、布局文件都只认它，不认标题。
    // 不显式给 id 时自动派生 `page1`、`page2`…，与已有 id 冲突就顺延。
    RibbonPage* addPageWithId(const std::string& id, const std::string& title,
                              IconId icon = IconId::None);
    RibbonPage* insertPageWithId(int index, const std::string& id, const std::string& title,
                                 IconId icon = IconId::None);
    std::string pageId(int index) const;
    int pageIndexById(const std::string& id) const;   // -1 = 没有
    bool setPageId(int index, const std::string& id); // 空串 / 与别人重复 → false

    // 换序：`to` 是"移除源页之后"的目标下标（与 PipeUI movePage 同义）。
    bool movePage(int from, int to);
    // 改名：发 pageRenamed；等价于 setPageTitle 但带信号。
    bool renamePage(int index, const std::string& title);

    // 关闭：只有 `closable` 且不是最后一页才允许。页对象不销毁，进隐藏表，
    // restorePage 可原位恢复（与 PipeUI 的"关闭只是从当前布局移除"同义）。
    bool closePage(int index);
    bool restorePage(const std::string& id);
    int hiddenPageCount() const { return static_cast<int>(hidden_.size()); }
    std::vector<std::string> hiddenPageIds() const;
    std::string hiddenPageTitle(const std::string& id) const;

    // 整条折起来：只留页签条（Office 双击页签 / Ctrl+F1 的语义）
    void setCollapsed(bool on);
    bool collapsed() const { return collapsed_; }
    // 页签条右端那颗常驻的折叠箭头（PipeUI RibbonTabBar::collapseButtonRect）
    Rect collapseButtonRect() const;

    // ---- 密度 / 溢出 / 组标题：整条一份，统一下发给每一页 ----
    void setDensity(RibbonDensity d);
    RibbonDensity density() const { return density_; }
    void setOverflowMode(RibbonOverflowMode m);
    RibbonOverflowMode overflowMode() const { return overflow_; }
    void setGroupTitlesVisible(bool on);
    bool groupTitlesVisible() const { return showTitles_; }

    // ---- Quick Access：页签条右端的一小排纯图标按钮 ----
    // 返回按钮下标（0 起）；第 0 个贴右端，往后依次向左排。点击只发 clicked，
    // 勾选状态由调用方用 setQuickAccessChecked 维护（撤销/重做那种"有无可撤销"由外部决定）。
    int addQuickAccess(int id, IconId icon, const std::string& tooltip = std::string(),
                       bool checked = false);
    void removeQuickAccess(int id);
    void clearQuickAccess();
    int quickAccessCount() const { return quick_->count(); }
    // 共用一份 QAT 数据：宿主可以把自己的 RibbonQuickAccessModel 交给功能区，
    // 于是"内建那排图标"和挂在标题栏 / 页签行的独立 RibbonQuickAccessBar 就是同一份。
    // 传 nullptr 回到内置模型。生命周期归调用方。
    void setQuickAccessModel(RibbonQuickAccessModel* m);
    RibbonQuickAccessModel* quickAccessModel() const { return quick_; }
    RibbonQuickAccessModel& builtinQuickAccessModel() { return ownedQuick_; }
    Rect quickAccessRect(int index) const;
    // 读回某一格的图标/名字：名字跟命令注册表的 text 是同一个字段（refreshCommands 会同步），
    // 宿主拿它做气泡、无障碍、单测都行。
    IconId quickAccessIcon(int index) const;
    std::string quickAccessLabel(int index) const;
    void setQuickAccessChecked(int id, bool on);
    bool isQuickAccessChecked(int id) const;
    void setQuickAccessVisible(bool on);
    bool quickAccessVisible() const { return showQuick_; }
    // 快速访问栏右端的「▾」：点开自定义/溢出菜单（PipeUI RibbonQuickAccessBar::_customize）
    Rect quickAccessDropRect() const;
    void setQuickAccessDropVisible(bool on) { showQuickDrop_ = on; update(); }
    // 页签行右端的搜索按钮（PipeUI RibbonCommandSearchButton）：点击发 commandSearchRequested
    Rect commandSearchRect() const;
    void setCommandSearchVisible(bool on);
    // 打开命令搜索面板（标题栏上的搜索按钮 / 宿主自己的入口都走它）
    void openCommandSearch() { openCommandPalette(); }
    // 同上，但由宿主指定锚点（**窗口客户区坐标**）。
    // RibbonForm 把放大镜收进标题栏时，页签行右端那一格是空的，
    // 这时候必须用这版，否则面板会因为"锚点为空"直接 return —— 点了毫无反应。
    void openCommandSearchAt(const Rect& anchorInWindow) { openCommandPaletteAt(anchorInWindow); }
    // QAT「▾」：自定义快速访问栏。同样支持宿主指定锚点（RibbonForm 的标题栏 QAT）
    void openQuickCustomizeAt(const Rect& anchorInWindow);

    // ---- 页签行宿主槽位（R4，PipeUI setCornerWidget / addTabRowWidget / trailing）----
    // 左端：leading 槽 + 追加槽（可多个，按加入顺序从左往右排）；右端：搜索槽（设了就顶掉
    // 内置放大镜）+ trailing 槽。传 nullptr 摘掉该槽。**所有权交给功能区**（内部 addChild），
    // 宿主不要再 delete。宽高由控件自己的 sizeHint 决定，垂直居中于页签带。
    void setTabRowLeadingWidget(Widget* w);
    void addTabRowWidget(Widget* w);
    void removeTabRowWidget(Widget* w);
    void setTabRowTrailingWidget(Widget* w);
    void setTabRowSearchWidget(Widget* w);   // 非空时隐藏内置搜索按钮，改用它
    Widget* tabRowSearchWidget() const { return tabSearchWidget_; }
    void setTabRowLeadingGap(int px);
    int tabRowLeadingGap() const { return tabLeadGap_; }
    void setTabRowTrailingGap(int px);
    int tabRowTrailingGap() const { return tabTrailGap_; }
    // 槽位控件的尺寸变了（宿主自己的布局改过之后）调它重排
    void refreshTabRowLayout();

    // ---- 布局覆盖（R5）----
    // 版本号由宿主维护（比如跟软件版本走）；导入时 baseVersion < version 触发"新命令"迁移。
    void setLayoutVersion(int v) { layoutVersion_ = std::max(0, v); }
    int layoutVersion() const { return layoutVersion_; }
    void setNewCommandsGroupTitle(const std::string& t) { newGroupTitle_ = t; }
    const std::string& newCommandsGroupTitle() const { return newGroupTitle_; }
    // 读出当前布局（页顺序、页标题、可见性、组标题；不含像素与项级细节）
    RibbonLayout exportLayoutModel() const;
    // 应用布局：页顺序 / 页标题 / 页可见性（走 movePage / renamePage / closePage / restorePage），
    // 再按 baseVersion 决定是否把未出现的注册表命令收进「新命令」组。返回是否改动了什么。
    bool applyLayout(const RibbonLayout& layout);
    // 文本往返：一行一页，`page id="..." title="..." visible=1 groups="A|B"`；首行 `version=`
    std::string layoutToJson(const RibbonLayout& layout) const;
    RibbonLayout layoutFromJson(const std::string& text) const;
    bool applyLayoutJson(const std::string& text);   // 解析 + applyLayout
    void markDefaultLayout();                        // 把当前布局记成"默认"，给 resetLayout 用
    RibbonLayout defaultLayoutModel() const;         // 默认基线（还没记过就返回空布局）
    bool resetLayout();                              // 回到默认布局
    bool resetPage(const std::string& id);           // 只复位一页（标题/可见/位置）
    // 只复位一页里的一个组（可见性 + 组内各项的隐藏/尺寸），页/组顺序不动
    bool resetGroup(const std::string& pageId, const std::string& groupId);
    // 只复位一个项（隐藏/尺寸）。itemId 是全库唯一的项 id，跨页找
    bool resetItem(int itemId);
    // 项下拉菜单弹出前的回调直通（等价 PipeUI 的 QMenu::aboutToShow）；
    // 传空 std::function 即清除。id 不存于任何页时返回 false。
    bool setMenuAboutToShow(int itemId, std::function<void(std::vector<MenuItem>&)> cb);
    std::string layoutToText(const RibbonLayout& layout) const;
    RibbonLayout layoutFromText(const std::string& text) const;
    Signal<bool> layoutOverrideChanged;
    Signal<std::string, std::string> groupLauncherKey;   // (pageId, groupId) 组启动器
    // B18 自定义模式：只负责视觉与命中，拖拽按约定不做
    void setCustomizeMode(bool on);
    bool isCustomizeMode() const { return customizeMode_; }
    Signal<bool> customizeModeChanged;
    Signal<std::string, std::string> groupCustomizeRequested;   // (pageId, groupId)
    void openCustomizeDialog(const std::string& focusPageId = std::string());   // B19

    // ---- 页签条形态（R3）----
    void setTabStyle(RibbonTabStyle s);
    RibbonTabStyle tabStyle() const { return tabStyle_; }
    // 页签行高度 / 右端控件（折叠箭头、搜索、翻页箭头）边长；0 = 自动
    void setTabRowHeight(int px);
    int tabRowHeight() const { return tabRowHeight_; }
    void setTabRowControlSize(int px);
    int tabRowControlSize() const { return tabRowControlSize_; }
    // 页签溢出：总宽超出可用宽时出左右翻页箭头，页签按 tabScrollOffset 平移
    bool tabsOverflow() const;
    int tabScrollOffset() const { return tabScroll_; }
    void scrollTabs(int tabs);          // 正数向右、负数向左，按页签个数
    Rect tabOverflowLeftRect() const;
    Rect tabOverflowRightRect() const;
    void setAppearance(const RibbonAppearance& a);
    const RibbonAppearance& appearance() const { return appearance_; }
    void setShowAllText(bool on);
    bool showAllText() const { return appearance_.showAllText; }
    Signal<bool> appearanceChanged;
    Signal<RibbonTabStyle> tabStyleChanged;

    // ---- 命令注册表：整条一份，页里的项只记 id ----
    RibbonCommandRegistry& commands() { return registry_; }
    const RibbonCommandRegistry& commands() const { return registry_; }
    // 唯一命令注册入口（幂等：同一 id 只登一条，已登记的不覆盖）。
    // 页签项 / 勾选项 / 命令组按钮的添加入口内部都走它，宿主也可以直接调它：
    //   · 给已排进功能区或快速访问栏的命令补快捷键 / 分组（后面简写的 add 不会冲掉）；
    //   · 登记一条只出现在命令搜索里的命令（不占页签位置）。
    // 返回 true = 这次真的新增了一条。
    bool registerCommand(int id, const std::string& text, IconId icon = IconId::None,
                         const std::string& tooltip = std::string(),
                         const std::string& shortcut = std::string(),
                         const std::string& category = std::string());
    // 从命令搜索里选中一条"页签上找不到"的命令（命令组按钮、纯注册命令）时发出。
    // 页签上有的命令会被就地激活（跳页 + 点那一下），不走这个信号。
    Signal<int> commandActivated;
    // 当前角色（空 = 不过滤）。影响命令搜索可见性与后续自定义对话框的分组；
    // 已排在功能区里的项不会因此消失——那是布局层面的事，留给布局覆盖去做。
    void setRole(const std::string& role) { registry_.setRole(role); }
    const std::string& role() const { return registry_.role(); }
    // 命令搜索的四路匹配（文本 / 分组 / id / 快捷键），按分数从高到低返回项 id。
    // 空查询返回所有可见项（按页/项原序）。宿主自检、或自制搜索结果面板时用。
    std::vector<int> matchingCommandIds(const std::string& query) const;
    void refreshCommands();   // 把表里最新的文本/图标/勾选/可用状态刷到每一页

    // ---- KeyTip（PipeUI RibbonKeyTipOverlay）----
    // Alt 一下把当前页每一项的小徽标显示出来，接着敲字母就能定位；
    // 唯一命中直接执行，多个命中继续收窄，Esc 退出。
    void setKeyTipsVisible(bool on);
    bool keyTipsVisible() const { return keyTips_; }
    std::string keyTipSequence() const { return keyTipSeq_; }
    // PipeUI 的同义接口：宿主可以把它挂到 F10，也可以整体关掉（Alt 不再抢）
    void showKeyTips() { setKeyTipsVisible(true); }
    void hideKeyTips() { setKeyTipsVisible(false); }
    bool isKeyTipsVisible() const { return keyTips_; }
    void setKeyTipsEnabled(bool on) { keyTipsEnabled_ = on; }
    bool isKeyTipsEnabled() const { return keyTipsEnabled_; }
    // Alt 延迟：按住超过这个毫秒数才弹徽标，避免把宿主的 Alt+X 前缀键吞掉。
    // 0 = 立即弹（无定时器）。
    void setKeyTipDelay(int ms);
    int keyTipDelay() const { return keyTipDelayMs_; }
    int keyTipCount() const;                          // 当前页带徽标的项数
    std::string keyTipForCommand(int id) const;       // 空 = 这一页没有这条命令
    Signal<int> keyTipActivated;   // (id)

    // ---- 键盘游走（PipeUI RibbonBar::startKeyboardNavigation）----
    // 整条功能区只占一个 Tab 停靠点：Tab 进来以后方向键在项网格里走，
    // Enter/Space 触发，Esc 退出并把焦点还给进来之前的控件。
    void startKeyboardNavigation();
    void stopKeyboardNavigation(bool returnFocus = true);
    bool isKeyboardNavigationActive() const { return keyboardNav_; }
    bool moveKeyboardCursor(int dx, int dy);
    bool activateKeyboardCursor();
    RibbonPage::Cursor keyboardCursor() const;

    // ---- 页签关闭叉 ----
    void setTabsClosable(bool on);
    void setPageClosable(int index, bool on);
    bool pageClosable(int index) const;
    // 叉常驻：默认只在"当前页 / 悬停"时露出来（Office 口径）。置 true 后所有可关闭页签
    // 一直挂着叉，不用等悬停 —— 宿主不用自己画、也不用每帧同步。
    void setTabCloseAlwaysVisible(bool on);
    bool tabCloseAlwaysVisible() const { return tabCloseAlways_; }
    Rect tabCloseRect(int index) const;   // 叉的位置（页签右边那一小块）
    Signal<int> pageCloseRequested;

    // ---- 页签右键菜单 ----
    // 内置「重命名此页 / 隐藏此页 / 恢复隐藏页 ▸ / 自定义此页…」。右键页签自动弹；
    // 宿主也可以自己调（比如给页签绑键盘菜单键）。windowPos 是窗口坐标。
    void showPageContextMenu(int index, const Point& windowPos);
    // 页签上就地改名：Enter 提交、Esc 取消、点到别处提交。
    void beginPageRename(int index);
    void commitPageRename();
    void cancelPageRename();
    bool isRenamingPage() const { return renameIndex_ >= 0; }
    Signal<int> pageCustomizeRequested;   // 「自定义此页…」→ 宿主接（R6 的自定义对话框）

    // ---- 布局导出 / 导入（PipeUI RibbonExport + RibbonLayoutOverride）----
    // 纯文本行格式，一页一行、页内一项一段，带档位/勾选/启用；导入后整条重建内容。
    std::string exportLayout() const;
    bool importLayout(const std::string& text);
    Signal<> layoutImported;

    // ---- Quick Access 溢出 ----
    // 项数超过上限（或不放不下）时，末尾几项收进「⋯」菜单；0 = 不限制。
    void setQuickAccessMaximum(int n);
    Rect quickOverflowRect() const;

    int tabHeight() const;
    const RibbonMetrics& metrics() const;
    Rect tabRect(int index) const;
    int tabAt(const Point& local) const;
    Rect pageRect() const;

    void setStyle(const RibbonStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const RibbonStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    bool animate(double dtMs) override;
    void resizeEvent(const Size& oldSize) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;   // 页签溢出时滚轮横向翻页签
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    bool charInputEvent(KeyEvent& e) override;
    void focusInEvent() override;
    void focusOutEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }
    bool acceptsFocus() const override { return true; }

    Signal<int> currentChanged;
    Signal<int> tabClicked;
    Signal<int> tabDoubleClicked;
    Signal<int> quickAccessClicked;          // (id)
    Signal<> quickAccessDropClicked;         // 快速访问栏的「▾」
    Signal<int, bool> quickAccessToggled;     // (id, 现在在不在快速访问栏里)
    Signal<> commandSearchRequested;         // 页签行右端的放大镜

    // ---- 变更信号（PipeUI A-03 / A-04 / A-09）----
    // 宿主要靠它们做配置持久化与主窗口重排；每个 setter 只在值真的变了时发一次。
    Signal<RibbonDensity> densityChanged;
    Signal<RibbonOverflowMode> overflowModeChanged;
    Signal<bool> groupTitlesVisibilityChanged;
    Signal<bool> collapsedChanged;
    Signal<bool> keyTipsVisibleChanged;
    Signal<bool> keyboardNavigationChanged;
    Signal<int> ribbonHeightChanged;         // (px) 整条功能区应有的高度
    Signal<int, int> pageOrderChanged;       // (from, to) 移除源页后的目标下标
    Signal<int, std::string> pageRenamed;    // (index, title)
    Signal<int> pageClosed;                  // (index) 关闭前的位置
    Signal<std::string> pageRestored;        // (id)

private:
    struct Tab {
        std::string id;
        std::string title;
        IconId icon = IconId::None;
        RibbonPage* page = nullptr;
        bool closable = false;
    };
    // 关闭的页：保住页对象与插入位置，restorePage 原位放回。
    struct HiddenTab {
        std::string id;
        std::string title;
        IconId icon = IconId::None;
        RibbonPage* page = nullptr;
        int index = 0;
        bool closable = true;
    };
    void bindQuickModel(RibbonQuickAccessModel* m);   // 换模型：断旧连新 + 重排

    void layoutPages();
    void applyDensityToPages();
    std::string makePageId();
    int hiddenIndexById(const std::string& id) const;
    void announceHeight();   // 高度真的变了才发 ribbonHeightChanged
    void updateTabHover(int index);
    void updateQuickHover(int index);
    // 页签条动效（与 TabWidget 同一套口径：选中底条滑动 + hover 下划线由中心展开）
    Rect tabIndicatorRectFor(const Rect& tabR) const;
    Rect tabSelectedRect() const;
    Rect tabSelectedIndicatorRect() const;
    void snapTabAnim();
    void startTabHoverAnim(int index);
    void moveCurrent(int dir);
    void openCommandPalette();   // 页签行右端放大镜：带输入框的命令搜索
    void openCommandPaletteAt(const Rect& anchorInWindow);   // 锚点由宿主给（标题栏那一枚用）
    // 命令搜索里选中一条命令：页签上摆着就跳页 + 激活那一项，摆不着的（命令组按钮 /
    // 纯注册命令）转成 commandActivated 交给宿主。
    void activateCommand(int id);
    // 命令摆在哪一页上（搜索的"按页名匹配"要用）；命令组按钮这类不占页签项的返回空
    std::string pageTitleOfCommand(int id) const;
    void openQuickCustomize();   // QAT 的「▾」：自定义快速访问栏
    void openQuickOverflow();    // QAT 的「⋯」：收进去的那几项
    int visibleQuickCount() const;
    int tabPointSize() const;     // 页签字号：tabPt > 0 用它，否则 fontPt + 2
    void pushKeyTipState();      // 把"要不要画徽标 + 已键入的序列"推给所有页
    int quickIndexAt(const Point& local) const;
    int quickIndexById(int id) const;
    Rect quickStripRect() const;
    int quickItemWidth() const;

    std::vector<Tab> tabs_;
    std::vector<HiddenTab> hidden_;
    int nextPageSerial_ = 1;
    int announcedHeight_ = -1;
    RibbonQuickAccessModel ownedQuick_;
    RibbonQuickAccessModel* quick_ = &ownedQuick_;
    int quickConn_ = 0;
    int current_ = -1;
    bool collapsed_ = false;
    bool showQuick_ = true;
    RibbonDensity density_ = RibbonDensity::Loose;
    RibbonOverflowMode overflow_ = RibbonOverflowMode::AutoCollapse;
    bool showTitles_ = true;
    int hovered_ = -1;
    // 页签条动效状态（与 TabWidget 同名字段同语义）
    float tabIndProgress_ = 1.f;
    Rect tabSelFrom_;
    Rect tabSelTo_;
    int tabSelFadeFrom_ = -1;
    int tabHoverAnim_ = -1;
    float tabHoverProgress_ = 0.f;
    int pressed_ = -1;
    int hoveredQuick_ = -1;
    int pressedQuick_ = -1;
    bool hoverCollapse_ = false;
    bool pressedCollapse_ = false;
    bool hoverQuickDrop_ = false;
    bool pressedQuickDrop_ = false;
    bool hoverSearch_ = false;
    bool pressedSearch_ = false;
    bool showQuickDrop_ = true;
    bool showSearch_ = true;
    bool hoverQuickMore_ = false;
    bool pressedQuickMore_ = false;
    int quickMax_ = 8;   // 默认容量 10（PipeUI QAT 默认口径）；0 = 不限制

    RibbonCommandRegistry registry_;
    bool keyTips_ = false;
    std::string keyTipSeq_;
    bool tabsClosable_ = false;
    bool tabCloseAlways_ = false;   // 叉常驻（见 setTabCloseAlwaysVisible）
    int hoveredTabClose_ = -1;
    int pressedTabClose_ = -1;
    // 页签拖拽换序：按下先记候选，超过阈值才真的拖（和项内就地拖拽无关）
    int dragTab_ = -1;
    bool draggingTab_ = false;
    Point dragOrigin_;
    int pressListener_ = 0;   // KeyTip 外部点击监听的令牌
    int keyListener_ = 0;     // 窗口级按键监听（Alt 开 KeyTip，不管焦点在哪）
    bool keyboardNav_ = false;
    Widget* kbdReturnFocus_ = nullptr;   // 进来之前的焦点控件（Esc 还给它）
    bool keyTipsEnabled_ = true;         // false = Alt 不再自动弹徽标（宿主自己接管）
    Timer keyTipTimer_;                  // Alt 延迟
    LineEdit* renameEdit_ = nullptr;     // 页签就地改名用的输入框（懒建、复用）
    int renameIndex_ = -1;               // 正在改名的页；-1 = 没在编辑
    int renamePressToken_ = 0;           // "点别处提交"的窗口按下监听
    int keyTipDelayMs_ = 150;
    // ---- R3 页签条形态 ----
    RibbonTabStyle tabStyle_ = RibbonTabStyle::Underline;
    RibbonAppearance appearance_;
    int tabRowHeight_ = 0;        // 0 = 自动（metrics）
    int tabRowControlSize_ = 0;   // 0 = 自动（metrics.controlSide）
    mutable int tabScroll_ = 0;   // 溢出时的横向平移（px）
    mutable int tabStripContentW_ = 0;   // 整排页签总宽（tabRect 里算，缓存给滚动夹取用）
    int hoverTabArrow_ = -1;      // 0 = 左翻页箭头，1 = 右翻页箭头
    int pressedTabArrow_ = -1;
    // ---- R4 页签行宿主槽位 ----
    Widget* tabLeading_ = nullptr;
    std::vector<Widget*> tabWidgets_;
    Widget* tabTrailing_ = nullptr;
    Widget* tabSearchWidget_ = nullptr;
    int tabLeadGap_ = 0;
    int tabTrailGap_ = 0;
    int tabRowLeadingExtra() const;    // gap + 左槽 + 追加槽（含间距）
    int tabRowTrailingExtra() const;   // 搜索槽/内置搜索 + trailing + gap
    // ---- R5 布局覆盖 ----
    int layoutVersion_ = 0;
    std::string newGroupTitle_ = "新命令";
    bool customizeMode_ = false;
    Dialog* customizeDialog_ = nullptr;
    RibbonLayout defaultLayout_;
    bool hasDefaultLayout_ = false;
    int tabArrowSide() const;
    std::vector<int> tabWidths() const;      // 各页签自然宽（与 tabRect 同一套量法）
    int tabLead() const;                     // 左端被 QAT 占掉的宽
    int tabRightReserve(bool withArrows) const;
    int tabArrowsReserve() const;   // 溢出时右端两颗箭头占的宽（未溢出 = 0）
    void clampTabScroll();
    void ensureCurrentTabVisible();
    int tabIndexAtLocal(const Point& p) const;   // 含平移后的命中（拖拽/悬停用）
    void armKeyTips();
    void cancelKeyTipTimer();
    void ensureKeyListener(); // 懒挂载：功能区进入某个窗口后第一次绘制时注册
    // KeyTip 的字符输入：焦点不在功能区上时也要能接（frameCharInput 只发给焦点控件，
    // 点一下空白把焦点交还窗口之后，字符就到不了这里 —— 所以走窗口级按键监听兜一层）
    bool feedKeyTipChar(const std::string& text);

    // ---- 整条折叠动画 / 折叠态浮层预览（对齐 PipeUI RibbonBar）----
    int pageHeightFull() const;             // 展开态页面高度（折叠动画与浮层预览共用）
    void finishCollapseAnimation();
    void openCollapsePreview(int index, bool activated);
    void closeCollapsePreview(bool animated);
    void closeCollapsePreviewNow();
    void onPreviewDetached();               // 浮层销毁/收场时把页还回 RibbonBar
    void checkPreviewPointer();             // 预览期间轮询光标：离开页签行 + 浮层后延时收起
    void requestClosePreview();
    float collapseProgress_ = 1.f;          // 1 = 完全展开，0 = 完全折叠
    float collapseFrom_ = 1.f;
    float collapseTarget_ = 1.f;
    float collapseAnimMs_ = -1.f;           // <0 = 没在动画
    int expandedPageHeight_ = 0;            // 最近一次展开态的页面高度
    RibbonCollapsedPreview* previewOverlay_ = nullptr;
    std::unique_ptr<detail::PageSlide> pageSlide_;
    RibbonPage* previewPage_ = nullptr;
    int previewIndex_ = -1;
    bool previewActivated_ = false;
    bool previewClosing_ = false;
    int previewClickConn_ = 0;
    int previewPressToken_ = 0;
    Timer previewOpenTimer_;
    Timer previewCloseTimer_;
    Timer previewPollTimer_;

    mutable RibbonStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    mutable RibbonMetrics metrics_;
    mutable bool metricsDirty_ = true;
};

} // namespace nui
