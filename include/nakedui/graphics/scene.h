#pragma once
#include "nakedui/core/color.h"
#include "nakedui/core/undo.h"
#include "nakedui/graphics/geometry.h"

#include <unordered_map>

namespace nui {

// 场景坐标为双精度，图元 ID 从 1 开始且不复用。层号相同时，后添加的位于上方。
class GraphicsScene final : public Trackable {
public:
    using Id = std::uint64_t;
    enum class Kind { Line, Rectangle, Text };
    struct Item {
        Id id;
        Kind kind;
        PointD a, b; // 线端点，或矩形、文字框的左上角和右下角
        Color color;
        int layer;
        double strokeWidth = 0;
        std::string text;
        int fontSize = 10;
        RectD bounds() const;
        bool intersects(RectD area) const;
        bool contains(PointD point, double tolerance = 0) const;
    };

    ~GraphicsScene() override { closing.emit(); }
    Id addLine(PointD a, PointD b, Color color, double width = 1, int layer = 0);
    Id addRect(RectD box, Color fill, int layer = 0);
    Id addText(RectD box, std::string text, Color color, int fontSize = 10, int layer = 0);
    bool setLayer(Id id, int layer);
    bool remove(Id id);
    void clear();
    int count() const { return static_cast<int>(items_.size()); }
    const Item* item(Id id) const;
    // 包含边界。拾取最上层，框选结果按绘制顺序从底到顶返回。
    Id pick(PointD point, double tolerance = 0) const;
    std::vector<Id> itemsIn(RectD area) const;
    // 拖动多项生成一条命令。传空栈为外部几何更新。
    UndoResult moveItems(const std::vector<Id>& ids, PointD delta, UndoStack* history = nullptr);
    Signal<> changed;
    Signal<> closing;

private:
    friend class GraphicsView;
    // 只保留最近一次小范围移动的前后包围盒。视图跨过多个版本时整图失效。
    std::uint64_t revision_ = 0;
    std::vector<RectD> moveDamage_;
    struct Entry {
        Id id;
        RectD box;
        double maxRight;
    };
    Id insert(Item item);
    void invalidate();
    void ensureIndex() const;
    bool below(Id a, Id b) const;
    template<class Visitor> void candidates(RectD area, Visitor visitor) const;
    Id next_ = 1;
    std::unordered_map<Id, Item> items_;
    mutable std::vector<Entry> index_;
    mutable bool dirty_ = true;
};
} // namespace nui
