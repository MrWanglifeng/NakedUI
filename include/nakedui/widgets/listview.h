#pragma once
#include "nakedui/anim/hover.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/widgets/virtuallist.h"

#include <cstdint>
#include <optional>

namespace nui {

struct ListItem {
    std::uint64_t id = 0;
    std::string text;
    IconId icon = IconId::None;
};

// 只为可见行和预加载行保存条目。索引和信号始终指数据项，row... 接口只度量物理行。
class ListView final : public VirtualList {
public:
    enum class Mode { List, Icons };
    using Provider = std::function<ListItem(int)>;
    explicit ListView(Widget* parent = nullptr);
    // provider 按索引读取数据，应为只读函数，ID 须唯一。换源时清空选择。
    void setItems(int count, Provider provider);
    int itemCount() const override { return count_; }
    void setMode(Mode mode);
    Mode mode() const { return mode_; }
    void setItemSize(Size logical);
    int columns() const { return columns_; }
    void setOverscan(int rows);
    void refreshItems(int first, int last);
    std::optional<ListItem> boundItem(int index) const;
    Rect itemRect(int index) const override;
    int itemAt(Point content) const override;
    bool acceptsFocus() const override { return true; }
    int currentIndex() const override { return selected_; }
    std::optional<std::uint64_t> currentId() const;
    void setCurrentIndex(int index, bool ensureScroll = true) override;
    void ensureVisible(int index) override;

protected:
    void onViewportResized() override;
    void onScrollChanged() override;
    Widget* hitTestContent(const Point&) const override { return nullptr; }
    bool keyPressEvent(KeyEvent& e) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    void mouseCaptureLostEvent() override { pressed_ = -1; }

private:
    using VirtualList::setItemFactory;
    using VirtualList::setItemBinder;
    using VirtualList::setItemCount;
    using VirtualList::setRowHeight;
    using VirtualList::setRowHeightProvider;
    class Row;
    detail::ItemHover<int> itemHover_;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    int hit(Point local) const;
    void reflow(bool rebind);
    Provider provider_;
    Mode mode_ = Mode::List;
    Size listSize_{120, 32}, iconSize_{108, 80};
    int count_ = 0, columns_ = 1, selected_ = -1, pressed_ = -1;
};

} // namespace nui
