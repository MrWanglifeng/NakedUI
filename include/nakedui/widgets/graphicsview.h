#pragma once
#include "nakedui/core/widget.h"
#include "nakedui/graphics/scene.h"
#include "nakedui/anim/hover.h"

namespace nui {
class Bitmap;

// 场景由调用者持有。窗口坐标为本控件内的设备像素，场景坐标在整个编辑过程保持双精度。
class GraphicsView : public Widget {
public:
    using Id = GraphicsScene::Id;
    explicit GraphicsView(Widget* parent = nullptr);
    ~GraphicsView() override;
    // 大场景全图浏览时复用整数平移前的像素。逐像素导出可关闭。
    void setOverviewCacheEnabled(bool enabled);
    bool overviewCacheEnabled() const { return cacheEnabled_; }
    void setScene(GraphicsScene* scene);
    GraphicsScene* scene() const { return scene_; }
    PointD mapToScene(PointD local) const;
    PointD mapFromScene(PointD point) const;
    RectD visibleSceneRect() const;
    double zoom() const { return zoom_; }
    PointD pan() const { return pan_; }
    bool setZoomAt(double zoom, PointD localAnchor);
    void panBy(PointD deviceDelta);
    void resetView();
    Id itemAt(Point local) const;
    void setSelection(std::vector<Id> ids);
    const std::vector<Id>& selection() const { return selected_; }
    UndoStack& undoStack() { return history_; }
    const std::vector<Id>& paintedItems() const { return painted_; }
    Signal<> selectionChanged;
    Signal<> viewChanged;

    bool acceptsFocus() const override { return true; }
    Size sizeHint() const override;
    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void mouseCaptureLostEvent() override;
    void setEnabled(bool enabled) override;
    void setVisible(bool visible) override;
private:
    enum class Drag { Idle, Pan, Move, Select };
    void cancelDrag();
    bool selected(Id id) const;
    double factor() const;
    Rect deviceBox(RectD bounds) const;
    enum class PaintPass { Normal, Base, Feedback };
    struct Outline { Rect rect; Color color; Point p{}, q{}; int pen = 0; Color ink{}; };
    void paintItem(Canvas& canvas, const GraphicsScene::Item& item, PointD delta,
                   std::vector<Outline>& outlines, PaintPass pass = PaintPass::Normal) const;

    struct Overview;
    bool cacheEnabled_ = true;
    std::unique_ptr<Overview> overview_;
    bool drawOverview(Canvas& canvas, bool build);
    bool paintPatch(Bitmap& image, Rect patch, PointD offset, PointD delta) const;
    GraphicsScene* scene_ = nullptr;
    Connection changed_, closing_;
    UndoStack history_;
    std::vector<Id> selected_, painted_;
    PointD pan_, press_, cursor_, startPan_;
    double zoom_ = 1;
    Drag drag_ = Drag::Idle;
    bool addSelection_ = false;
    detail::ItemHover<Id> hover_;
};
} // namespace nui
