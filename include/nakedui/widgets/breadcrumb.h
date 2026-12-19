// NakedUI - 面包屑路径条（BreadcrumbBar）
//
// 把一条绝对路径拆成「此电脑 › C: › Users › Administrator」：每段可点，
// 发 pathActivated(该段累计路径)；根条目（默认「此电脑」）发空串。
//
// 三条口径（与 PipeUI 的 BreadcrumbBar 对齐）：
//   1. **单击某段** = 跳到那一段；**双击任意处 / 点空白** = editRequested()，
//      由宿主把地址栏切成可编辑的输入框（资源管理器"点地址栏变输入"是同一个动作）。
//   2. **宽度不够时从左边折**：折叠掉的段进最左边的「…」，点它弹菜单，选一段跳过去。
//   3. **不持有路径状态机**：只做显示与命中，跳转由宿主接信号；setPath 之外不改 path。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class BreadcrumbBar : public Widget {
public:
    explicit BreadcrumbBar(Widget* parent = nullptr);

    // 设置当前路径（会重建各段）；空串 = 只显示根条目。'/' 与 '\\' 都认。
    void setPath(const std::string& path);
    const std::string& path() const { return path_; }

    // 根条目（默认显示，文案「此电脑」）
    void setRootEntryVisible(bool visible);
    bool isRootEntryVisible() const { return rootVisible_; }
    void setRootEntryText(std::string text);
    const std::string& rootEntryText() const { return rootText_; }

    void setFontSize(int pointSize);   // 0 = 跟随样式

    // ---- 段（含根条目与折叠后的段；overflow 不算段）----
    int crumbCount() const { return static_cast<int>(crumbs_.size()); }
    std::string crumbText(int index) const;
    std::string crumbPath(int index) const;
    bool isRootCrumb(int index) const;
    // 可见段范围：firstVisible..count-1（前面的折进「…」）
    int firstVisibleCrumb() const { return firstVisible_; }
    bool isOverflowVisible() const { return firstVisible_ > 0; }
    Rect overflowRect() const { return overflowRect_; }
    Rect crumbRect(int index) const;      // 不可见 / 越界返回空矩形
    int crumbAt(const Point& local) const;  // -1 = 不在任何段上

    // ---- 样式 ----
    void setStyle(const BreadcrumbStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const BreadcrumbStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    // 某一段被点：path 为空串 = 根条目
    Signal<std::string> pathActivated;
    // 用户要求把地址栏切成可编辑状态
    Signal<> editRequested;

private:
    struct Crumb {
        std::string text;
        std::string path;
        bool root = false;
    };

    void ensureStyle() const;
    int fontPt() const;
    void rebuild();
    void relayout();
    int naturalWidth(int index) const;
    int crumbsWidthFrom(int first) const;   // 从 first 到末尾（含段间箭头）的总宽
    void activate(int index);
    void showOverflowMenu();

    std::vector<Crumb> crumbs_;
    std::vector<Rect> rects_;     // 与 crumbs_ 一一对应；折叠掉的段是空矩形
    Rect overflowRect_;
    int firstVisible_ = 0;
    int hovered_ = -1;            // 段下标；-2 = 悬停在「…」上
    int lastHovered_ = -1;
    int pressed_ = -1;
    float hover01_ = 0.f;         // 当前悬停段 hover 渐入系数（BreadcrumbStyle.hover）
    std::string path_;
    bool rootVisible_ = true;
    std::string rootText_ = "此电脑";
    int fontSize_ = 0;

    mutable BreadcrumbStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui
