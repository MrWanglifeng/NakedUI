#include "nakedui/core/application.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/widgets/listview.h"
#include "raster/display_list_canvas.h"

#include <algorithm>
#include <cstdio>

using namespace nui;
namespace {
int checks = 0, failures = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { if (++failures < 30) std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)
constexpr int count = 100000;
std::uint64_t idFor(int index) { return 123456789012ULL + 29ULL * index; }
std::string name(int index) { return "管段 " + std::to_string(index + 1); }
void verify(ListView& view, int selected) {
    const auto& accessible = static_cast<const VirtualList&>(view);
    CHECK(accessible.itemCount() == count && accessible.currentIndex() == selected);
    CHECK(view.currentId() == idFor(selected));
    CHECK(accessible.accessibleRowName(selected) == name(selected));
    const auto viewport = view.viewport().translated(0, view.scrollY());
    if (view.itemRect(selected).intersected(viewport).isEmpty()) {
        const auto item = view.itemRect(selected);
        std::printf("lost index=%d rect=%d,%d,%d,%d viewport=%d,%d,%d,%d cols=%d max=%d\n", selected,
                    item.x,item.y,item.w,item.h,viewport.x,viewport.y,viewport.w,viewport.h,view.columns(),view.maximumScrollY());
    }
    CHECK(!view.itemRect(selected).intersected(viewport).isEmpty());
    const int first = view.rowIndexAt(view.scrollY());
    const int last = view.rowIndexAt(view.scrollY() + viewport.h - 1);
    CHECK(view.poolSize() == view.boundRowCount());
    CHECK(view.poolSize() <= last - first + 1 + 2 * view.overscan());
    CHECK(static_cast<int>(view.children().size()) == view.poolSize());
    for (int i = view.firstVisibleRow() * view.columns();
         i < std::min(count, view.lastVisibleRow() * view.columns()); ++i) {
        const auto item = view.boundItem(i);
        CHECK(item && item->text == name(i) && item->id == idFor(i));
        CHECK(item && item->icon == (i % 2 ? IconId::Grid : IconId::File));
        const Rect rect = accessible.itemRect(i);
        CHECK(accessible.itemAt({rect.x, rect.y}) == i);
        CHECK(accessible.itemAt({rect.x + rect.w - 1, rect.y + rect.h - 1}) == i);
    }
    DisplayList list;
    DisplayListCanvas canvas(list, view.rect(), 1.0f);
    view.paintTree(canvas);
    CHECK(view.paintedRows() <= last - first + 1);
}
void exercise() {
    ListView view;
    view.resize(460, 253);
    int reads = 0, altered = -1;
    view.setItems(count, [&](int i) {
        ++reads;
        CHECK(i >= 0 && i < count);
        return ListItem{idFor(i), i == altered ? "更新" : name(i), i % 2 ? IconId::Grid : IconId::File};
    });
    view.setOverscan(2);
    CHECK(!view.currentId() && reads < 100);
    int selections = 0, clicked = -1, activated = -1;
    view.currentChanged.connect([&](int index) { CHECK(index == view.currentIndex()); ++selections; });
    view.itemClicked.connect([&](int index) { clicked = index; });
    view.itemActivated.connect([&](int index) { activated = index; });
    for (auto mode : {ListView::Mode::List, ListView::Mode::Icons, ListView::Mode::List}) {
        view.setMode(mode);
        for (int index : {0, 50000, 99999}) {
            view.setCurrentIndex(index);
            const int saved = selections;
            for (int width : {530, 319, 800, 101, 222, 460}) {
                view.resize(width, 253);
                verify(view, index);
                view.resize(width, 111);
                verify(view, index);
            }
            CHECK(selections == saved);
        }
    }
    view.setMode(ListView::Mode::Icons);
    view.setItemSize({103, 73});
    view.resize(view.dp(103) * 5 + 4, view.rowHeight() * 3 + view.dp(24));
    std::printf("dpi=%.2f cols=%d vp=%dx%d rowH=%d\n", view.scaleFactor(),view.columns(),view.viewport().w,view.viewport().h,view.rowHeight());
    CHECK(view.columns() == 5);
    verify(view, count - 1);
    CHECK(reads < 12000);
    auto key = [&](int k) { KeyEvent e(k, 0, ""); return view.sendEvent(e); };
    CHECK(key(Key_Home) && key(Key_Right) && key(Key_Down) && view.currentIndex() == 6);
    CHECK(key(Key_PageDown) && view.currentIndex() == 21);
    CHECK(key(Key_PageUp) && key(Key_Up) && key(Key_Left) && view.currentIndex() == 0);
    CHECK(key(Key_End) && key(Key_Return) && activated == count - 1);
    view.setCurrentIndex(50000);
    view.scrollBy(0, -5);
    const auto rect = view.itemRect(50002).translated(view.childOffset());
    const Point point{rect.x + 6, rect.y + 6};
    auto click = [&](auto type, Point p) {
        MouseEvent e(type, p, {}, MouseButton::Left, LeftButton, 0, 0);
        view.sendEvent(e);
    };
    click(MousePress, point);
    click(MouseRelease, {point.x + rect.w, point.y});
    CHECK(clicked == -1);
    click(MousePress, point);
    click(MouseRelease, point);
    click(MouseDoubleClick, point);
    CHECK(clicked == 50002 && activated == clicked && view.currentId() == idFor(clicked));
    altered = clicked;
    view.refreshItems(clicked, clicked);
    CHECK(view.boundItem(clicked) && view.boundItem(clicked)->text == "更新");
    view.setCurrentIndex(0);
    view.setCurrentIndex(clicked);
    CHECK(view.boundItem(clicked) && view.boundItem(clicked)->text == "更新");
    view.setOverscan(0);
    CHECK(view.poolSize() <= 5);
    view.setItems(7, [](int i) { return ListItem{std::uint64_t(i), "新源", IconId::File}; });
    CHECK(!view.currentId() && view.itemAt({view.viewport().w - 5, view.rowHeight() + 2}) == -1 && view.itemAt({0, -1}) == -1);
    CHECK(view.itemAt({10, 2 * view.rowHeight()}) == -1 && !view.boundItem(7));
    view.setEnabled(false);
    key(Key_End);
    CHECK(!view.currentId());
    view.setItems(0, {});
    CHECK(view.poolSize() == 0 && view.children().empty());
}
} // namespace
int main() {
    if (!Application::instance().init()) return 2;
    exercise();
    std::printf("list view checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
