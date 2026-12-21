// 固定字体、DPI、窗口大小和动画时刻，复用 golden 分块指纹及实际绘制入口。
#include "nakedui/nakedui.h"
#include "nakedui/core/engine.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/filterpanel.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "../../bench/golden/fingerprint.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace nui;
namespace {
int failures = 0, checks = 0;
int percent = 0;
std::string mode;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; std::printf("FAIL %s-%d %d: %s\n", mode.c_str(), percent, __LINE__, #expr); } } while (0)
std::string output;
std::ostringstream hashes;

void mouse(Widget& widget, Point p, MouseAction action) {
    MouseEvent e(action, p, p, action == MouseMove ? MouseButton::None : MouseButton::Left,
                 action == MousePress ? LeftButton : 0, 0, NoModifier);
    widget.sendEvent(e);
}

void click(Widget& widget, Point p) {
    mouse(widget, p, MousePress);
    mouse(widget, p, MouseRelease);
}

std::vector<uint32_t> render(const DisplayList& list, int width, int height, bool multi) {
    auto cfg = engineConfig();
    cfg.multithreaded = multi;
    cfg.gammaCorrectBlend = false;
    cfg.tileSize = 256;
    setEngineConfig(cfg);
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height);
    auto surface = Surface::fromBuffer(pixels.data(), width, height, width, PixelFormat::BGRA8);
    Renderer renderer;
    renderer.render(surface, list);
    return pixels;
}

void capture(Window& window, const char* name, int minText) {
    const int w = window.width(), h = window.height();
    CHECK(w > 0 && h > 0);
    DisplayList list;
    DisplayListCanvas canvas(list, window.rect(), window.scaleFactor());
    window.framePaint(canvas, {w, h});
    const int text = static_cast<int>(std::count_if(list.cmds.begin(), list.cmds.end(), [](const DrawCmd& cmd) {
        return cmd.type == CmdType::Text && !cmd.text.empty();
    }));
    CHECK(text >= minText);
    const auto single = render(list, w, h, false);
    const auto multi = render(list, w, h, true);
    const std::string id = mode + "-" + std::to_string(percent) + "-" + name;
    size_t diff = 0;
    for (size_t i = 0; i < single.size(); ++i) diff += single[i] != multi[i];
    std::printf("scene %s %dx%d text=%d px-diff=%zu\n", id.c_str(), w, h, text, diff);
    CHECK(diff == 0);
    std::vector<uint64_t> tiles;
    golden::tileHashes(multi, w, h, tiles);
    hashes << id << " " << w << "x" << h;
    for (auto value : tiles) hashes << " " << std::hex << std::setw(16) << std::setfill('0') << value;
    hashes << std::dec << "\n";
    if (!output.empty()) {
        const auto image = Bitmap::fromBuffer(w, h, w * 4, multi.data());
        CHECK(image.savePng(output + "/" + id + ".png"));
    }
}

void checkLineEdit(Window& w, LineEdit& field) {
    field.setFocus();
    const std::string text = "W-104 雨水管线 / 阀门连接件 / 规格 DN100";
    field.setText(text);
    const Rect wr = field.windowRect();
    for (size_t index : {size_t(0), size_t(4), text.size()}) {
        field.setCaret(index);
        const auto caret = field.inputMethodRect();
        CHECK(caret.x >= wr.x + w.dp(24) && caret.right() <= wr.right() - w.dp(24) + 1);
        CHECK(caret.y >= wr.y && caret.bottom() <= wr.bottom());
    }
    int changes = 0;
    auto watch = field.textChanged.scopedConnect([&](const auto& s) { CHECK(s.empty()); ++changes; });
    const int left = field.width() - w.dp(6) - w.dp(18);
    click(field, {left - 1, field.height() / 2});
    CHECK(!field.text().empty() && changes == 0);
    click(field, {left, field.height() / 2});
    CHECK(field.text().empty() && changes == 1);
    watch.disconnect();
    field.setText("W-104 雨水管线");
    w.setFocusWidget(nullptr);
}

void checkCommands(Window& w, CommandGroup& group) {
    using Align = CommandButton::ContentAlign;
    group.setItemSize(CommandButtonSize::Medium);
    group.addButton("定位", IconId::Search);
    group.addButton("打开", IconId::Folder);
    for (int font : {9, 14, 11}) {
        group.setItemMetrics(CommandButtonSize::Medium, 18, 9, 114, 36, font);
        for (auto align : {Align::Left, Align::Center}) {
            for (int i = 0; i < 2; ++i) {
                auto& b = *group.button(i);
                b.setContentAlign(align);
                const auto r = group.buttonRect(i);
                CHECK(r.w > w.dp(70) && b.metrics().fontPt == font);
                CHECK(group.buttonAt({r.x, r.y + r.h / 2}) == i);
                CHECK(group.buttonAt({r.right() - 1, r.y + r.h / 2}) == i);
                CHECK(group.buttonAt({r.right(), r.y + r.h / 2}) != i);
                const auto label = b.labelRect();
                CHECK(!label.isEmpty() && b.rect().contains(label));
                DisplayList list;
                DisplayListCanvas c(list, b.rect(), w.scaleFactor());
                b.paint(c);
                bool found = false;
                int iconEnd = -1;
                for (const auto& cmd : list.cmds) {
                    if (cmd.type == CmdType::FillPath) iconEnd = cmd.rect.right();
                    if (cmd.type == CmdType::Text && cmd.text == group.buttonText(i)) {
                        found = true;
                        CHECK(std::abs(cmd.rect.x - label.x) <= 1);
                        CHECK(iconEnd > 0 && iconEnd <= cmd.rect.x + 1);
                        CHECK(cmd.rect.right() <= b.width() && cmd.rect.h > 0);
                    }
                }
                CHECK(found);
            }
        }
    }
}

void checkSplitter(Window& w, Splitter& splitter, bool live = false) {
    for (auto* name : {"模型", "说明"}) {
        auto* pane = new Label(name);
        pane->setAlignment(AlignHCenter);
        splitter.addWidget(pane);
    }
    splitter.setGripVisible(true);
    const auto idle = splitter.handleRect(0);
    CHECK(splitter.children().front()->backgroundColor().a == 0);
    DisplayList list;
    DisplayListCanvas canvas(list, splitter.rect(), w.scaleFactor());
    splitter.paint(canvas);
    int area = 0;
    for (const auto& cmd : list.cmds)
        if (cmd.type == CmdType::FillRect && cmd.color == splitter.style().handleIdle && idle.contains(cmd.rect))
            area += cmd.rect.w * cmd.rect.h;
    CHECK(area == idle.w * idle.h);
    std::vector<int> hit;
    for (int x = 0; x < splitter.width(); ++x) hit.push_back(splitter.handleAt({x, idle.y + idle.h / 2}));
    CHECK(std::count(hit.begin(), hit.end(), 0) == idle.w);
    CHECK(hit.at(idle.x + idle.w / 2) == 0 && hit.front() == -1 && hit.back() == -1);
    for (bool glass : {false, true}) {
        w.setAcrylicBackdrop(glass, 0.62f);
        if (live) {
            processEvents();
            std::printf("native acrylic: requested=%d active=%d scale=%.2f\n", glass, w.acrylicBackdropActive(), w.scaleFactor());
            CHECK(w.acrylicBackdropActive() == glass);
        }
        const auto r = splitter.handleRect(0);
        CHECK(r == idle && r.w == w.dp(splitter.handleWidth()));
        for (int step = 0; step < 3; ++step) {
            mouse(splitter, {step == 1 ? r.x : r.x - 1, r.y + r.h / 2}, MouseMove);
            CHECK(splitter.handleRect(0) == r);
            for (int x = 0; x < splitter.width(); ++x)
                CHECK(splitter.handleAt({x, r.y + r.h / 2}) == hit.at(x));
        }
    }
    w.setAcrylicBackdrop(false);
}

void workspace(bool dark, int dpi) {
    percent = dpi;
    mode = dark ? "dark" : "light";
    const float scale = dpi / 100.f;
    auto theme = dark ? Theme::darkModern() : Theme::lightCloud();
    theme.fontFamily = "Microsoft YaHei UI";
    Application::instance().setTheme(theme);
    VectorTableModel rows;
    rows.setHeaders({"编号", "管线名称", "规格", "材料", "区域", "状态"});
    rows.setRowCount(25);
    for (int i = 0; i < 25; ++i) {
        rows.setRow(i, {"W-" + std::to_string(101 + i), i % 2 ? "雨水管线" : "给水管线",
                        i % 2 ? "DN100" : "DN150", i % 3 ? "碳钢" : "不锈钢",
                        i % 2 ? "北区" : "南区", i % 3 ? "已领料" : "待采购"});
    }
    FilterTableModel filter;
    filter.setSource(&rows);
    Window w("图纸材料");
    w.Widget::setVisible(true);  // 仅启用离屏绘制，不让实际显示器的 DPI 覆盖测试值。
    w.simulateDpiChange(scale);
    w.frameResize({w.dp(1040), w.dp(680)});
    w.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    const auto box = [&](int x, int y, int width, int height) {
        return Rect(w.dp(x), w.dp(y), w.dp(width), w.dp(height));
    };
    auto& bar = *new RibbonBar(&w);
    auto* page = bar.addPage("开始");
    bar.addPage("视图");
    bar.addPage("数据");
    const int files = page->addGroup("文件");
    page->addLargeButton(files, 1, "新建", IconId::Plus);
    page->addLargeButton(files, 2, "打开", IconId::Folder);
    const int edits = page->addGroup("编辑");
    page->addSmallButton(edits, 3, "保存", IconId::Save);
    page->addSmallButton(edits, 4, "撤销", IconId::Undo);
    bar.setGeometry({0, 0, w.width(), bar.sizeHint().h});
    page->setGeometry(bar.pageRect());
    for (int i = 0; i < 3; ++i) {
        const auto r = bar.tabRect(i);
        CHECK(r.w > 0 && bar.tabAt({r.x, r.y + r.h / 2}) == i);
        CHECK(bar.tabAt({r.right() - 1, r.y + r.h / 2}) == i);
        CHECK(bar.tabAt({r.right(), r.y + r.h / 2}) != i);
    }
    for (int i = 0; i < 4; ++i) {
        const auto r = page->itemRect(i);
        CHECK(!r.isEmpty() && page->itemAt({r.x + 1, r.y + 1}) == i);
        CHECK(page->itemAt({r.right() - 1, r.bottom() - 1}) == i);
        CHECK(page->itemAt({r.right(), r.y + 1}) != i);
    }

    auto& field = *new LineEdit(&w);
    field.setGeometry(box(14, 154, 244, 36));
    field.setLeadingIcon(IconId::Search);
    field.setClearButtonEnabled(true);
    checkLineEdit(w, field);
    auto& group = *new CommandGroup(&w);
    group.setGeometry(box(274, 152, 290, 40));
    checkCommands(w, group);
    auto& splitter = *new Splitter(Splitter::Orientation::Horizontal, &w);
    splitter.setGeometry(box(710, 156, 310, 32));
    checkSplitter(w, splitter);
    CHECK(bar.geometry().bottom() <= group.geometry().y);

    auto& manager = *new DockManager(&w);
    manager.setGeometry(box(14, 204, 280, 456));
    const auto panel = [](const char* id, const char* title, const char* value) {
        auto* dock = new DockWidget(id, title);
        auto* label = new Label(value);
        label->setAlignment(AlignHCenter);
        dock->setContent(label);
        return dock;
    };
    auto* first = manager.addDockWidget(DockSide::Center, panel("list", "目录", "给排水 / 北区"));
    manager.addDockWidget(DockSide::Center, panel("layers", "图层", "工艺管道"), first->area());
    manager.addDockWidget(DockSide::Bottom, panel("properties", "属性", "工作压力  1.6 MPa"));
    auto* area = first->area();
    CHECK(area && area->titleBar());
    if (area && area->titleBar()) {
        auto* title = area->titleBar();
        for (int i = 0; i < 2; ++i) {
            const Rect r = title->tabRect(i);
            CHECK(!r.isEmpty() && title->tabAt({r.x + 1, r.y + r.h / 2}) == i);
            CHECK(title->tabAt({r.right() - 1, r.y + r.h / 2}) == i);
            CHECK(title->tabAt({r.right(), r.y + r.h / 2}) != i);
        }
        area->setCurrentIndex(0);
    }
    auto& table = *new TableView(&w);
    table.setGeometry(box(308, 204, 712, 456));
    table.setModel(&filter);
    table.setColumnWidths({92, 160, 104, 108, 94, 128});
    table.setRowHeight(32);
    table.setSelectionMode(TableView::SelectionMode::Range);
    table.setFilterEnabled(true);
    table.setFindReplaceEnabled(true);
    table.setEditable(true);
    table.setAlternatingRowColors(true);
    table.setFrozenColumnCount(1);
    table.setConditionalFormat([](int, int col, std::string_view text) {
        if (col == 5 && text == "待采购")
            return TableView::CellFormat{Color::fromHex(0xFFF0C4), Color::fromHex(0x794900)};
        return TableView::CellFormat{};
    });
    CHECK(table.mergeCells({1, 1, 2, 1}));
    for (int col = 0; col < rows.columnCount(); ++col) {
        const auto r = table.cellRect(0, col);
        CHECK(table.cellAt({r.x, r.y}).column == col);
        CHECK(table.cellAt({r.right() - 1, r.bottom() - 1}).column == col);
        CHECK(table.cellAt({r.right(), r.y}).column != col);
    }
    const auto target = table.cellRect(4, 1);
    click(table, {target.right() - 1, target.bottom() - 1});
    CHECK(table.selection().left == 1 && table.selection().top == 4);
    CHECK(table.beginEdit(4, 1));
    CHECK(table.activeEditor() && table.activeEditor()->geometry() == target);
    if (table.activeEditor()) {
        CHECK(table.activeEditor()->windowRect() == target.translated(table.geometry().x, table.geometry().y));
    }
    table.cancelEdit();
    w.setFocusWidget(nullptr);
    capture(w, "workspace", 50);
    table.openFilterPanel(1);
    const auto* popup = dynamic_cast<FilterPanel*>(w.topOverlay());
    CHECK(popup);
    if (popup) {
        const Rect anchor = table.windowRect();
        const Rect p = popup->geometry();
        CHECK(std::abs(p.x - (anchor.x + table.columnWidth(0))) <= 1);
        CHECK(std::abs(p.y - (anchor.y + table.headerHeight() + w.dp(2))) <= 1);
        CHECK(w.rect().contains(p));
        CHECK(popup->children().size() == 1);
        if (!popup->children().empty()) {
            const Rect search = popup->children().front()->geometry();
            CHECK(std::abs(search.y - w.dp(10)) <= 1 && std::abs(search.h - w.dp(30)) <= 1);
            CHECK(search.bottom() < w.dp(10) + w.dp(30) + w.dp(6));
        }
        capture(w, "filter", 52);
    }
    table.closeFilterPanel();
    table.openFindReplace();
    auto* find = table.findReplaceWindow();
    CHECK(find && table.findReplaceOpen());
    if (find) {
        find->simulateDpiChange(scale);
        find->frameResize({w.dp(496), w.dp(206)});
        find->setFocusWidget(nullptr);
        std::vector<Rect> occupied;
        int fields = 0, buttons = 0;
        for (auto* child : find->children()) {
            const Rect r = child->geometry();
            if (!child->isVisible() || r.isEmpty()) continue;
            CHECK(find->rect().contains(r));
            for (const auto& other : occupied) CHECK(other.intersected(r).isEmpty());
            occupied.push_back(r);
            if (dynamic_cast<LineEdit*>(child)) ++fields;
            if (dynamic_cast<Button*>(child)) ++buttons;
        }
        CHECK(fields == 2 && buttons == 5);
        capture(*find, "find", 8);
    }
    table.closeFindReplace();
    CHECK(!table.filterPanelOpen() && !table.findReplaceOpen());
}
// 固定样本跨过闰日，避免“今天”高亮和计时器改变跨次渲染结果。
void controls(float scale) {
    PropertyObject pipe;
    CHECK(pipe.add({"code", "编号", "管道", PropertyType::Text, "W-104", "", true}));
    CHECK(pipe.add({"material", "材质", "管道", PropertyType::Choice, "不锈钢", "碳钢", false, {"碳钢", "不锈钢"}}));
    CHECK(pipe.add({"pressure", "压力 (MPa)", "管道", PropertyType::Number, "1.60", "1.00"}));
    CHECK(pipe.add({"date", "复检日期", "维护", PropertyType::Date, "2024-02-29", "2024-01-01"}));
    CHECK(pipe.add({"active", "在用", "维护", PropertyType::Boolean, "true", "false"}));
    GraphicsScene scene;
    Window w("管道检查");
    w.Widget::setVisible(true);
    w.simulateDpiChange(scale);
    w.frameResize({w.dp(1072), w.dp(700)});
    const auto box = [&](int x, int y, int width, int height) {
        return Rect(w.dp(x), w.dp(y), w.dp(width), w.dp(height));
    };
    const auto title = [&](int x, const std::string& text) {
        auto* label = new Label(text, &w);
        label->setGeometry(box(x, 16, 96, 36));
    };
    title(16, "压力 (MPa)");
    auto& pressure = *new DoubleSpinBox(&w);
    pressure.setGeometry(box(108, 16, 185, 36));
    CHECK(pressure.setDecimals(2) && pressure.setValue(1.60));
    title(320, "复检日期");
    auto& date = *new DateEdit(&w);
    date.setGeometry(box(404, 16, 224, 36));
    CHECK(date.setDate({2024, 2, 29}));
    title(658, "采集时间");
    auto& time = *new DateTimeEdit(&w);
    time.setGeometry(box(738, 16, 255, 36));
    CHECK(time.setDateTime({{2024, 2, 29}, 23, 59, 59}));
    auto& loading = *new LoadingSpinner(&w);
    loading.setGeometry(box(1020, 18, 32, 32));
    loading.start();
    CHECK(loading.isRunning() && !loading.isAnimated());
    for (auto* edit : {pressure.editor(), date.editor(), time.editor()}) {
        edit->setFocus();
        CHECK(w.focusWidget() == edit);
        CHECK(edit->parent()->rect().contains(edit->geometry()));
    }
    w.setFocusWidget(nullptr);
    CHECK(pressure.text() == "1.60" && date.text() == "2024-02-29" && time.text() == "2024-02-29 23:59:59");

    auto& days = *new Calendar(&w);
    days.setGeometry(box(16, 70, 300, 288));
    days.setSelectionMode(Calendar::SelectionMode::Range);
    CHECK(days.selectRange({2024, 2, 23}, {2024, 2, 29}));
    const Date leap{2024, 2, 29};
    const auto day = days.dayRect(leap);
    CHECK(!day.isEmpty() && days.dateAt({day.x, day.y}) == leap);
    CHECK(days.dateAt({day.right() - 1, day.bottom() - 1}) == leap);
    CHECK(days.dateAt({day.right(), day.y}) != leap);
    auto& grid = *new PropertyGrid(&w);
    grid.setGeometry(box(332, 70, 396, 288));
    grid.setObject(&pipe);
    CHECK(std::abs(grid.table().columnWidth(0) - w.dp(168)) <= 1);
    CHECK(grid.table().columnWidth(1) >= w.dp(200));
    auto& list = *new ListView(&w);
    list.setGeometry(box(744, 70, 312, 288));
    list.setMode(ListView::Mode::Icons);
    list.setItemSize({94, 86});
    list.setItems(9, [](int i) {
        return ListItem{std::uint64_t(i + 1), "北区 " + std::to_string(i + 1), IconId::Folder};
    });
    list.setCurrentIndex(4);
    CHECK(list.currentId() == 5 && list.columns() == 3);
    for (int i = 0; i < 9; ++i) {
        const auto r = list.itemRect(i);
        CHECK(list.itemAt({r.x, r.y}) == i);
        CHECK(list.itemAt({r.right() - 1, r.bottom() - 1}) == i);
        CHECK(list.itemAt({r.right(), r.y}) != i);
    }
    int x = 16;
    for (auto type : {Chart::Type::Line, Chart::Type::Bar, Chart::Type::Pie}) {
        auto& chart = *new Chart(&w);
        chart.setGeometry(box(x, 374, 336, 222));
        chart.setType(type);
        chart.setData("检修点位", {{"北区", 12}, {"南区", 8}, {"东区", 20}});
        const auto metrics = chart.chartGeometry();
        CHECK(metrics.state == Chart::State::Ready && chart.rect().contains(metrics.plot));
        CHECK(metrics.legend.intersected(metrics.plot).isEmpty());
        x += 352;
    }
    auto& view = *new GraphicsView(&w);
    view.setGeometry(box(16, 612, 1040, 72));
    view.setScene(&scene);
    const auto color = w.theme().accent;
    scene.addLine({80, 36}, {956, 36}, color, 3);
    for (int offset : {24, 450, 880}) {
        scene.addRect({double(offset), 12, 136, 48}, color, 1);
        scene.addText({double(offset + 12), 12, 112, 48}, "W-" + std::to_string(101 + offset / 400),
                      w.theme().textOnAccent, 11, 2);
    }
    capture(w, "controls", 65);
    CHECK(view.paintedItems().size() == 7);
    // 日期导航共用的边界两侧必须分属不同按钮，四档 DPI 都不能有空隙。
    const int edge = days.dp(8) + days.dp(28), mid = days.dp(22);
    click(days, {edge - 1, mid});
    CHECK(days.cursorDate() == Date(2023, 2, 28));
    click(days, {edge, mid});
    CHECK(days.cursorDate() == Date(2023, 1, 28));
    click(days, {days.width() - edge - 1, mid});
    CHECK(days.cursorDate() == Date(2023, 2, 28));
    click(days, {days.width() - edge, mid});
    CHECK(days.cursorDate() == Date(2024, 2, 28));
    CHECK(days.rangeStart() == Date(2024, 2, 23) && days.rangeEnd() == leap);
    loading.stop();
}

void dialogs(float scale) {
    Window w("管道资料");
    w.Widget::setVisible(true);
    w.simulateDpiChange(scale);
    w.frameResize({w.dp(620), w.dp(400)});
    const auto checkLayout = [&](Dialog& dialog, int count) {
        CHECK(w.topOverlay() == &dialog && dialog.content() && dialog.isVisible());
        const Rect body = dialog.content()->windowRect();
        CHECK(!body.isEmpty() && w.rect().contains(body));
        std::vector<Rect> buttons;
        for (int i = 0; i < count; ++i) {
            const auto r = dialog.buttonAt(i)->windowRect();
            CHECK(!r.isEmpty() && w.rect().contains(r) && body.bottom() <= r.y);
            for (auto other : buttons) CHECK(r.intersected(other).isEmpty());
            buttons.push_back(r);
        }
    };
    auto* input = new InputDialog(&w, "编辑标记", "请输入管道编号", "W-");
    input->setValidator([](const std::string& value) { return value.size() < 5 ? "编号还需要三位数字" : ""; });
    input->open();
    CHECK(!input->accept() && !input->errorText().empty());
    input->setFocus();
    checkLayout(*input, 2);
    CHECK(input->content()->windowRect().contains(input->editor()->windowRect()));
    capture(w, "input", 6);
    input->close();
    CHECK(!w.topOverlay());

    auto* wizard = new Wizard(&w, "新建管道");
    wizard->addPage("基础资料", new Label("W-104"));
    wizard->addPage("检查数据", new Label("W-104    DN100    不锈钢"));
    wizard->addPage("完成", new Label("确认并保存"));
    CHECK(wizard->open() && wizard->next() && wizard->currentIndex() == 1);
    checkLayout(*wizard, 3);
    CHECK(wizard->page(1)->isVisible() && !wizard->page(0)->isVisible() && !wizard->page(2)->isVisible());
    CHECK(wizard->content()->windowRect().contains(wizard->page(1)->windowRect()));
    capture(w, "wizard", 6);
    wizard->cancel();
    CHECK(!w.topOverlay());
}
} // namespace

int main(int argc, char** argv) {
    std::string store, check;
    bool live = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--live-glass") { live = true; continue; }
        if (i + 1 >= argc) return 2;
        if (arg == "--output") output = argv[++i];
        else if (arg == "--store") store = argv[++i];
        else if (arg == "--check") check = argv[++i];
        else return 2;
    }
    if (!check.empty() && !store.empty()) return 2;
    if (!output.empty()) std::filesystem::create_directories(output);
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(false);
    for (bool dark : {false, true}) for (int dpi : {100, 125, 150, 200}) {
        workspace(dark, dpi);
        controls(dpi / 100.f);
        dialogs(dpi / 100.f);
    }
    if (live) {
        Window w("Splitter · 拖动范围检查");
        w.resize(w.dp(420), w.dp(156));
        w.show();
        processEvents();
        auto& splitter = *new Splitter(Splitter::Orientation::Horizontal, &w);
        splitter.setGeometry({w.dp(16), w.dp(48), w.dp(368), w.dp(64)});
        checkSplitter(w, splitter, true);
        w.close();
    }
    if (!check.empty()) {
        std::ifstream stream(check);
        std::istringstream actual(hashes.str());
        std::string line, reference;
        bool matches = stream.good();
        while (std::getline(actual, line)) {
            if (!std::getline(stream, reference) || line != reference) {
                std::printf("fingerprint mismatch: %s\n", line.substr(0, line.find(' ')).c_str());
                matches = false;
            }
        }
        CHECK(matches && !std::getline(stream, reference));
    }
    if (!store.empty() && !failures) {
        std::ofstream file(store);
        file << hashes.str();
        file.close();
        CHECK(file.good());
    }
    std::printf("widget visual: checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
