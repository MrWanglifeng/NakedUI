// NakedUI - 滚动视图（单个内容控件）
#pragma once

#include "scrollview.h"

namespace nui {

// 单内容控件的滚动视口。
//
// 内核只做三件事：把内容整体平移（childOffset）、按视口裁剪、
// 视口外的子树一条绘制指令都不录。内容的 geometry 永远不动，
// 所以滚动一帧不触发任何重排，只是改两个整数。
//
// 内容是自己持有一个控件（比如一张长表单）。
// 上万行这种量级不要用它，用 VirtualList：它会复用行控件，只创建看得见的那几行。
class ScrollArea : public ScrollView {
public:
    explicit ScrollArea(Widget* parent = nullptr);

    // 接管所有权。内容宽度会被拉到不小于视口宽度，高度不小于视口高度。
    void setContent(Widget* content);
    Widget* content() const { return content_; }

    Size contentSize() const override;

    // 等价于 ensureVisible(w 在内容坐标系里的矩形)
    void ensureVisible(Widget* w);

    // 上一帧真正录制的顶层子控件数（视口裁剪的直观证据）
    int paintedChildren() const { return paintedChildren_; }
    int totalChildren() const;

protected:
    void paintContent(Canvas& c, const Rect& view) override;
    Widget* hitTestContent(const Point& contentPos) const override;
    void onViewportResized() override;

private:
    void updateContentGeometry();
    Rect contentRectOf(const Widget* w) const;

    Widget* content_ = nullptr;
    int paintedChildren_ = 0;
};

} // namespace nui