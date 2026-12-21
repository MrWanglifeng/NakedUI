// NakedUI - 命令组（CommandGroup）
//
// PipeUI CommandGroup 的对应物：一排（或一列）互斥命令按钮。
// **组本身只是容器**：不画底板、不画边框/阴影，边距为零；只画两样组级装饰——
// 分类分割线、溢出两端的翻页箭头。
//
// 组里承载的是**真正的 CommandButton 控件**（v1.5x 起，之前是一排自绘假按钮）。
// 差别是实打实的：每枚按钮有独立的 hover 过渡、焦点、键盘激活、可单独 setStyle()，
// 命中测试与无障碍都把它当元素；组的代码只剩"选档 + 排列 + 互斥"。
//
// 三档自动适配（Ribbon 的能力，不是组的私事）：
//   宿主通过 setRibbonMetrics() 灌下功能区度量，组据此换算出 Large / Medium / Small
//   三档的按钮度量；`Auto` 下按可用宽度挑"能放下的最大档"，放不下就降档，
//   最终降不动就开溢出（两头箭头 + 滚轮）。
//   宽度是**自由宽度**：按"图标 / 文字"二者的较大值算，不把按钮钉成固定宽。
//
// 两个可调的行为位（照 PipeUI 的口径）：
//   - `scrollable`（默认 true）：内容放不下时整条带子平移，两头出现箭头、滚轮可滚；
//     关掉之后最小尺寸 = 内容总长，按钮永远不被挤压。
//   - `addSeparator()`：按分类插一条 1px 分割线（两侧留出完整间距），分割线不参与按钮索引。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class CommandButton;
class RibbonCommandRegistry;

class CommandGroup : public Widget {
public:
    enum class Orientation { Horizontal, Vertical };

    // 宿主类型：命令组是"特殊部件"，档位与朝向随**嵌入它的部件**走，
    // 而不是自己猜（以前 Auto 一律 Medium 优先，功能区里怎么都长不成大按钮阵列）。
    //   Ribbon  —— 功能区：Auto 从 Large 起挑（图标上、文字下的大按钮阵列），横排；
    //   Sidebar —— 窄轨切页条：Auto 直接 Small（图标为主、不排文字），竖排；
    //   None    —— 未知宿主：Auto 仍按"从大到小"试档，横排，由宿主给的高度卡住。
    // 显式 setItemSize() / setOrientation() 永远优先于宿主默认值。
    enum class Host { None, Ribbon, Sidebar };

    explicit CommandGroup(Widget* parent = nullptr);
    explicit CommandGroup(Orientation orientation, Widget* parent = nullptr);

    // ---- 内容 ----
    CommandButton* addButton(std::string text, IconId icon = IconId::None);
    // 带命令 id 的版本：一并登记到命令注册表（已绑定、且该 id 还没有登记时）。
    // 命令组按钮要能被命令搜索 / 快速访问自定义清单认到，就必须有 id 并进表 ——
    // 只给文字和图标的话，它在界面上有、在"命令工厂"里没有，搜索永远搜不到。
    CommandButton* addButton(int commandId, std::string text, IconId icon = IconId::None);
    // 命令注册表（RibbonPage::addWidget 会把功能区那一份自动递过来）。
    // 绑定后 addButton(commandId, …) 自动登记，setButtonText / setButtonIcon 同步过去。
    void setCommandRegistry(RibbonCommandRegistry* reg);
    RibbonCommandRegistry* commandRegistry() const { return registry_; }
    // 登记命令时的默认分组（功能区里 = 组标题）。命令表按「分组 → 名称」排序，
    // 组内按钮没有这个字段就会全掉进"其他"，和页签项混在一起。
    void setDefaultCategory(std::string category) { defaultCategory_ = std::move(category); }
    const std::string& defaultCategory() const { return defaultCategory_; }
    void addSeparator();
    void clearItems();
    int count() const;              // 按钮数（分割线不算）
    int separatorCount() const;
    CommandButton* button(int index) const;
    std::string buttonText(int index) const;
    IconId buttonIcon(int index) const;
    void setButtonText(int index, std::string text);
    void setButtonIcon(int index, IconId icon);

    // ---- 选择 ----
    int currentIndex() const { return current_; }      // -1 = 不选
    void setCurrentIndex(int index);
    // true（默认）单选：点已选项不改选择；false：点已选项取消选择
    bool isExclusive() const { return exclusive_; }
    void setExclusive(bool on);

    // ---- 档位 ----
    // Auto（默认）：按可用空间自动挑档 —— **从大到小**依次试（Large → Medium → Small），
    // 装不下的档跳过。显式设档则钉死，不再降级。
    void setItemSize(CommandButtonSize sz);
    CommandButtonSize itemSize() const { return itemSize_; }
    void setAutoItemSize(bool on);
    bool isAutoItemSize() const { return autoSize_; }
    // 上一次实际排出来的档（Auto 时可能与 itemSize() 不同）
    CommandButtonSize resolvedItemSize() const { return resolvedSize_; }

    // ---- 宿主 ----
    // 只管"Auto 时的默认档位与朝向"，显式设过的档位/朝向不受影响。
    void setHost(Host h);
    Host host() const { return host_; }

    // ---- 键盘 ----
    // 整组是**一个** Tab 停留点：Tab 进来落在当前项（没有当前项就落第一枚），
    // 方向键在组内移动（横排走左右、竖排走上下，遇分割线跳过，到头不循环），
    // Home / End 到两端，空格 / 回车激活，PageUp / PageDown 翻页。
    // 游标移出视口时自动滚回来（走样式里的 scroll 动画）。
    bool acceptsFocus() const override { return count() > 0; }
    int cursorIndex() const { return cursor_; }       // 键盘游标（-1 = 没有）
    void setCursorIndex(int index);

    // ---- KeyTip（Alt 快捷键徽标）----
    // 组内按钮不是 RibbonPage 的条目，页面那套徽标画不到它们身上，所以组自己画。
    // 徽标文字默认从按钮文本派生（与 RibbonCommandRegistry::deriveKeyTip 同规则），
    // 需要显式指定时用 setKeyTip()。filter 非空时只亮出以它开头的徽标（Alt → 字母 → 回车）。
    void setKeyTipBadges(bool on, const std::string& filter = std::string());
    bool keyTipBadgesVisible() const { return keyTipBadges_; }
    void setKeyTip(int index, const std::string& tip);   // 空串 = 回到派生值
    std::string keyTip(int index) const;

    // 徽标几何（**组内坐标**，可以落在组矩形之外——正是"浮在组上方"那个意思）。
    // 组自己不再画徽标：RibbonPage 的浮层统一画一遍，才能跨过组的裁剪区、
    // 压在相邻组或页卡片上不被切掉。宿主一般不用调它。
    struct KeyTipBadge {
        Rect rect;
        std::string text;
    };
    void keyTipBadges(std::vector<KeyTipBadge>& out) const;

    // ---- 度量：宿主（Ribbon）灌功能区度量，组换算三档再灌给按钮 ----
    void setRibbonMetrics(const RibbonMetrics& m);
    void clearRibbonMetrics();
    bool hasRibbonMetrics() const { return hasRibbon_; }

    // ---- 样式 ----
    // 组级外观（选中底之外的分割线、箭头、组底板钩子）。
    // 按钮外观在 CommandButtonStyle 里，单枚可用 button(i)->setStyle() 覆盖。
    void setStyle(const CommandGroupStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const CommandGroupStyle& style() const;
    // 组的按钮共用样式（解析结果；测量与"统一样式"都用它）
    const CommandButtonStyle& itemStyle() const;

    void notifyStyleChanged() override;

    // ---- 尺寸 ----
    int spacing() const { return spacing_; }           // 逻辑像素，默认 6
    void setSpacing(int dp);
    int iconSize() const { return iconSize_; }         // 逻辑像素，默认 16
    void setIconSize(int dp);
    int itemCornerRadius() const { return itemRadius_; }  // 行底色圆角，默认 6
    void setItemCornerRadius(int dp);
    int itemMinExtent() const { return minExtent_; }   // 按钮沿轴最小尺寸，默认 30
    void setItemMinExtent(int dp);
    // 压某一档的几何（都是 dp；-1 = 该项不覆盖）。
    // 用途：状态栏、浮动条这类"既不是功能区也不是侧栏"的宿主——它们要的是
    // 28×28 的方形格子，而 Small 档缺省按"图标 + 文字"的口径给宽（40dp 起），
    // 排三枚就成了三颗药丸。宿主报出自己那一档的方格尺寸即可，不必改绘制代码。
    // DPI 变化后按 dp 重算（和 setIconSize 同一条路径），不会换屏缩水。
    void setItemMetrics(CommandButtonSize sz, int iconDp, int padXDp, int minWidthDp,
                        int heightDp, int fontPt = -1);
    void clearItemMetrics();
    // 按钮内容（图标 + 文字）在按钮内左对齐；默认居中（功能区/侧栏保持原样）。
    void setItemAlignLeft(bool on);
    bool isItemAlignLeft() const { return alignLeft_; }
    bool isScrollable() const { return scrollable_; }
    void setScrollable(bool on);

    Orientation orientation() const { return orientation_; }
    void setOrientation(Orientation o);

    // ---- 几何（本地坐标）----
    Rect buttonRect(int index) const;   // 按钮矩形（已含滚动平移）
    int buttonAt(const Point& local) const;
    int scrollOffset() const { return scrollOffset_; }
    bool hasOverflow() const;
    // 翻一页（PipeUI 同名 API）：dir<0 往起始端，dir>0 往结束端，按可见区宽度走。
    // 走样式里的 CommandGroupStyle::scroll 动画；ms=0 则直接落位。
    void scrollPage(int dir);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    bool animate(double dtMs) override;
    void resizeEvent(const Size& oldSize) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void focusInEvent() override;
    void focusOutEvent() override;
    void leaveEvent() override;

    Signal<int> currentIndexChanged;   // 选择变了
    Signal<int> buttonClicked;         // 点了某枚按钮（含点已选项）

private:
    struct Item {
        CommandButton* button = nullptr;   // nullptr = 分割线
        std::string keyTip;                // 显式 KeyTip（空 = 派生）
        bool hiddenByRole = false;
        int commandId = 0;                 // 登记进命令表用的 id（0 = 没登记）
    };

    void ensureStyle() const;
    void syncButtonTextVisibility();
    void relayout();
    void syncChecked();
    void onButtonClicked(int button);
    int buttonIndexOf(const CommandButton* b) const;   // 分割线返回 -1
    int itemCount() const { return static_cast<int>(items_.size()); }
    int buttonCountTotal() const;

    const CommandButtonMetrics& metricsOf(CommandButtonSize sz) const;
    int itemExtentPx(int itemIndex, CommandButtonSize sz) const;
    int totalExtentPx(CommandButtonSize sz) const;
    CommandButtonSize layoutSize(int avail) const;
    // Auto 时的试档顺序（从大到小；侧栏窄轨反向，永远先试 Small）
    void sizeOrder(CommandButtonSize out[3]) const;
    // 第 itemIndex 项内容起点的坐标（含分割线，未减 scrollOffset_）
    int itemContentOffset(int itemIndex) const;
    void ensureCursorVisible();
    int arrowExtentPx() const;
    // 内容区四周给按钮**光晕**留的余量（沿轴两端 + 竖排的左右）；见 kGlowPadDp
    int glowPadPx() const;
    int contentStart() const;
    int contentEnd() const;
    int maxScrollPx() const;
    void clampScroll();
    int crossExtentPx() const;
    Rect itemRectAt(int itemIndex) const;
    void scrollBy(int px);
    int hitArrow(const Point& local) const;            // -1 起始端 / +1 结束端 / 0 无
    void animateArrowFade();                            // 按 hoverArrow_ 把两头底片渐变到位

    std::vector<Item> items_;
    void refreshCommands();
    Connection registryChanged_, registryClosing_;
    RibbonCommandRegistry* registry_ = nullptr;
    std::string defaultCategory_;      // 登记命令时的默认分组（功能区里 = 组标题）
    int current_ = -1;
    bool keyTipBadges_ = false;
    std::string keyTipFilter_;
    int hoverArrow_ = 0;
    int pressedArrow_ = 0;
    // 两端箭头底片的渐显进度：下标 dir+1（0 = 起始端，1 = 中，2 = 结束端）。
    // 走 CommandGroupStyle::hover（Motion），关掉动画时直接 0/1。
    float arrowFade_[3] = {0.f, 0.f, 0.f};
    int scrollOffset_ = 0;
    // 翻页动画：scrollOffset_ 是**当前**位置，scrollTarget_ 是落点；
    // scrollAnimMs_ < 0 表示没有动画在跑。时长/曲线取 CommandGroupStyle::scroll。
    int scrollTarget_ = 0;
    float scrollAnimMs_ = -1.f;
    int scrollFrom_ = 0;
    // 选中药丸底片的滑动动画（对齐 PipeUI _pillAnimation）：从旧按钮矩形插值到新按钮矩形
    Rect pillFrom_;
    Rect pillTo_;
    float pillProgress_ = 1.f;

    Orientation orientation_ = Orientation::Horizontal;
    Host host_ = Host::None;
    int cursor_ = -1;                  // 键盘游标（按钮索引，不是项索引）
    bool exclusive_ = true;
    bool scrollable_ = true;
    bool autoSize_ = true;
    bool alignLeft_ = false;
    CommandButtonSize itemSize_ = CommandButtonSize::Medium;
    CommandButtonSize resolvedSize_ = CommandButtonSize::Medium;

    int spacing_ = 6;
    int iconSize_ = 16;
    int itemRadius_ = 6;
    int minExtent_ = 30;
    // 旧接口的"显式覆盖"语义：>=0 表示调用方 set 过，压过样式解析结果
    int spacingOverride_ = -1;
    int iconOverride_ = -1;
    int radiusOverride_ = -1;

    // 某一档的几何覆盖（dp，-1 = 不覆盖）。存在这里而不是直接写进 itemStyle_，
    // 是因为 itemStyle_ 每次换主题 / 换 DPI 都会重新解析，写进去就会被冲掉。
    struct MetricsPatch {
        int icon = -1;
        int padX = -1;
        int minWidth = -1;
        int height = -1;
        int fontPt = -1;
        bool any() const {
            return icon >= 0 || padX >= 0 || minWidth >= 0 || height >= 0 || fontPt >= 0;
        }
    };
    MetricsPatch metricsPatch_[3];

    bool hasRibbon_ = false;
    RibbonMetrics ribbon_;

    mutable CommandGroupStyle style_;
    mutable CommandButtonStyle itemStyle_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

}   // namespace nui
