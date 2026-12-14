// NakedUI - DockWidget（可停靠面板）
//
// 一个 DockWidget 就是"一块内容 + 一个标题 + 一组能力位"。它本身不知道自己
// 被停在哪 —— 位置由 DockArea（同一组里的页签）和 DockContainer（分割树）决定，
// 浮出、自动隐藏由 DockManager 决定。这一点和 PipeUI 里 DockWidget 只做
// "被谁收养"的薄壳是同一个分工。
//
// 内容控件由 DockWidget 接管所有权（成为它的子控件）；没有内容时画一行占位标题，
// 方便先搭布局后填内容。
#pragma once

#include "nakedui/widgets/docktypes.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class DockArea;
class DockManager;
class DockContainer;

class DockWidget : public Widget {
public:
    DockWidget(const std::string& id, const std::string& title, Widget* parent = nullptr);
    ~DockWidget() override;

    // 持久化主键：save/restore 按它配对。空 id 时退回标题（和 PipeUI 一致）。
    void setId(const std::string& id);
    const std::string& id() const { return id_; }

    void setTitle(const std::string& t);
    const std::string& title() const { return title_; }

    void setIcon(int iconId);
    int icon() const { return iconId_; }

    // 接管所有权
    void setContent(Widget* content);
    Widget* content() const { return content_; }

    void setFeatures(DockFeatures f) { features_ = f; update(); }
    DockFeatures features() const { return features_; }
    bool hasFeature(DockFeature f) const { return hasDockFeature(features_, f); }

    // 关闭键：面板级开关。等价于在能力位里加减 Closable，只是叫得明白一点；
    // 区域还可以用 DockArea::setCloseButtonVisible 再盖一层（工作区文档页签默认常显）。
    void setClosable(bool on) {
        setFeatures(on ? (features_ | DockFeature::Closable) : (features_ & ~DockFeature::Closable));
    }
    bool closable() const { return hasFeature(DockFeature::Closable); }

    void setAllowedSides(DockSides s) { allowedSides_ = s; }
    DockSides allowedSides() const { return allowedSides_; }

    // 被谁收养：常态是 DockArea；浮出/自动隐藏时 area 仍然指向它自己那块区域
    DockArea* area() const { return area_; }
    DockContainer* container() const;
    DockManager* manager() const;
    // 内部：由 DockArea 维护
    void setArea(DockArea* a) { area_ = a; }

    // 关闭：从所在区域摘下、隐藏，并发 closed。等价 PipeUI 的 closeDockWidget()
    void close();
    bool isClosed() const { return closed_; }
    // 重新显示（回到原来的区域；原区域没了就由管理器挑一块）
    void toggleView(bool visible);

    // 浮出 / 收回 / 收进侧边条 的便捷入口（转发给 DockManager）
    void setFloating(bool on);
    bool isFloating() const;
    void setAutoHidden(bool on);
    bool isAutoHidden() const;

    // ---- Widget ----
    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    bool acceptsFocus() const override { return true; }
    bool keyPressEvent(KeyEvent& e) override;

    Signal<> closed;
    Signal<> titleChanged;

private:
    friend class DockManager;
    DockManager* owner_ = nullptr;
    std::string id_;
    std::string title_;
    int iconId_ = 0;
    Widget* content_ = nullptr;
    DockFeatures features_ = DockFeature::Closable | DockFeature::Movable | DockFeature::Floatable |
                             DockFeature::AutoHideable;
    DockSides allowedSides_ = DockSidesAll;
    DockArea* area_ = nullptr;
    bool closed_ = false;
};

}  // namespace nui
