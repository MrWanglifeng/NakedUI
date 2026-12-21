// 独立示例：数据视图 · TreeView / TableView / VirtualList / Splitter
#include "ui_helpers.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/core/command.h"
#include "nakedui/widgets/toolbar.h"
#include "nakedui/widgets/propertygrid.h"
#include "nakedui/widgets/listview.h"
#include "nakedui/widgets/graphicsview.h"
#include "nakedui/widgets/combobox.h"

#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {
namespace {

class MaterialTable final : public TableView {
public:
    using TableView::TableView;
    CommandRegistry commands;
    UndoGroup history;
};

class VirtualRow final : public Widget {
public:
    explicit VirtualRow(VirtualList* owner) : Widget(), owner_(owner) {}

    Size sizeHint() const override { return Size(120, 30); }
    Size minimumSizeHint() const override { return Size(40, 30); }
    void setIndex(int i) { idx_ = i; }

    void paint(Canvas& c) override {
        const Theme& t = theme();
        const bool cur = owner_ && owner_->currentIndex() == idx_;
        Color bg = (idx_ % 2) ? t.surface : t.surfaceAlt;
        if (cur) bg = t.accent.withAlpha(40);
        else if (hovered_) bg = t.controlHover;
        c.fillRect(rect(), bg);
        if (cur || hovered_) c.fillRect(Rect(0, 0, 3, height()), t.accent);
        c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
        c.drawText(rect().adjusted(12, 0, 8, 0),
                   "行 " + std::to_string(idx_ + 1) + " · 管段 DN" + std::to_string(50 + idx_ % 300),
                   (cur || hovered_) ? t.textPrimary : t.textSecondary, AlignLeft | AlignVCenter);
    }

    void enterEvent() override {
        hovered_ = true;
        update();
    }
    void leaveEvent() override {
        hovered_ = false;
        update();
    }

private:
    VirtualList* owner_ = nullptr;
    int idx_ = 0;
    bool hovered_ = false;
};

void fillLayerTree(TreeView* tree) {
    tree->setHeaderVisible(true);
    tree->setColumnTitle(0, "图层");
    tree->setColumnTitle(1, "数量");
    tree->setColumnWidth(0, 190);

    const int drawing = tree->addNode(0, "A-101 管段平面图");
    const int equip = tree->addNode(drawing, "设备");
    const int pump = tree->addNode(equip, "泵 P-101");
    const int exchanger = tree->addNode(equip, "换热器 E-201");
    const int pipes = tree->addNode(drawing, "管道");
    const int steam = tree->addNode(pipes, "DN150 主蒸汽");
    tree->addNode(pipes, "DN80 冷凝水");
    const int notes = tree->addNode(drawing, "标注");
    tree->addNode(notes, "焊缝编号");
    tree->addNode(notes, "材料表");
    tree->setText(equip, "2", 1);
    tree->setText(pipes, "2", 1);
    tree->setText(notes, "2", 1);
    tree->setText(pump, "1", 1);
    tree->setText(exchanger, "1", 1);
    tree->setText(steam, "1", 1);
    tree->setExpanded(drawing, true);
    tree->setExpanded(pipes, true);
    tree->setIcon(drawing, IconId::File);
    tree->setIcon(pipes, IconId::Layers);
}

VectorTableModel* makeWeldTable() {
    static std::vector<std::unique_ptr<VectorTableModel>> keep;
    auto model = std::make_unique<VectorTableModel>();
    model->setHeaders({"焊口编号", "规格", "材质", "检验", "状态"});
    model->setRowCount(40);
    model->setColumnCount(5);
    const char* specs[] = {"DN150", "DN100", "DN80", "DN50"};
    const char* mats[] = {"20#", "304", "316L"};
    const char* kinds[] = {"RT 20%", "UT 全检", "PT 抽检", "外观"};
    for (int i = 0; i < 40; ++i) {
        model->setRow(i, {"W-" + std::to_string(1001 + i), specs[i % 4], mats[i % 3], kinds[i % 4],
                          i % 5 == 0 ? "待返修" : "合格"});
    }
    model->setColumnAlign(0, AlignLeft | AlignVCenter);
    model->setColumnAlign(4, AlignHCenter | AlignVCenter);
    keep.push_back(std::move(model));
    return keep.back().get();
}

VectorTableModel* makeMaterialTable() {
    static std::vector<std::unique_ptr<VectorTableModel>> keep;
    auto model = std::make_unique<VectorTableModel>();
    model->setHeaders({"序号", "名称", "规格", "数量 (m)", "备注"});
    model->setColumnIds({"no", "name", "size", "length", "note"});
    model->setColumnReadOnly(0, true);
    model->setRowCount(12);
    model->setColumnCount(5);
    for (int i = 0; i < 12; ++i) {
        model->setRow(i, {std::to_string(i + 1), "无缝钢管", "DN" + std::to_string(50 + (i % 4) * 50),
                          std::to_string(4 + i * 3), i % 3 == 0 ? "已领料" : "待采购"});
    }
    keep.push_back(std::move(model));
    return keep.back().get();
}

}   // namespace

Widget* makeDataPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "数据视图 · TreeView / TableView / VirtualList / Splitter",
                     "树与表都是“行是数据不是控件”：一帧只向模型询问视口里那十几行；滚动条以半透明浮层形式绘制在视图内部，"
                     "不占单独列宽，鼠标进入时加深显示。分隔器只挪相邻两格，总长守恒。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 1. TreeView + TableView + Splitter
    {
        Panel* card = addCard(root, lay, "树 + 表 + 分隔器 · TreeView / TableView / Splitter",
                              "拖动分隔器调整左右区域。拖动表头分隔线调整列宽，拖动标题换列，单击标题排序。");
        auto* splitter = new Splitter(Splitter::Orientation::Horizontal, card);
        splitter->setMinimumSize(Size(0, card->dp(240)));

        auto* tree = new TreeView(splitter);
        tree->setAccessibleName("图层");
        fillLayerTree(tree);
        splitter->addWidget(tree);

        auto* table = new TableView(splitter);
        table->setModel(makeWeldTable());
        table->setFindReplaceEnabled(true);
        table->setAsyncQueriesEnabled(true);
        table->setRowHeight(28);
        table->setColumnWidths({130, 80, 80, 100, 80});
        table->setColumnsMovable(true);
        table->setAlternatingRowColors(true);
        table->setStretchLastSection(true);
        splitter->addWidget(table);

        splitter->setSizes({260, 640});
        card->layout()->addWidget(splitter, 1);

        auto* echo = new Label("选中项会回显在这里", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        tree->currentChanged.connect([tree, echo](int id) {
            if (id) echo->setText("当前节点：" + tree->text(id));
        });
        table->rowClicked.connect([table, echo](int row) {
            echo->setText("表格点击第 " + std::to_string(row + 1) + " 行：" +
                          std::string(table->model()->cellText(row, 0)) + " · " +
                          std::string(table->cellText(row, 1)));
        });
    }

    // 2. TreeView 勾选 / 多选 / 网格线
    {
        Panel* card = addCard(root, lay, "树 · 勾选模式与折叠箭头",
                              "Checkbox / TriState 勾选列；折叠箭头本身不带光晕，只有行与勾选框有 hover 反馈。");
        auto* tree = new TreeView(card);
        tree->setMinimumSize(Size(0, card->dp(200)));
        tree->setHeaderVisible(true);
        tree->setColumnTitle(0, "系统 / 专业");
        tree->setColumnTitle(1, "状态");
        tree->setColumnWidth(0, 260);
        tree->setCheckMode(TreeView::CheckMode::Checkbox);
        tree->setSelectionMode(TreeView::SelectionMode::Extended);
        tree->setGridLines(true, false);
        tree->setAlternatingRowColors(true);

        const int rootNode = tree->addNode(0, "NakedUI 管廊轴测");
        const int piping = tree->addNode(rootNode, "管道");
        const int p1 = tree->addNode(piping, "DN150 主蒸汽");
        const int p2 = tree->addNode(piping, "DN80 冷凝水");
        const int equip = tree->addNode(rootNode, "设备");
        const int e1 = tree->addNode(equip, "泵 P-101");
        const int e2 = tree->addNode(equip, "换热器 E-201");
        const int structs = tree->addNode(rootNode, "结构");
        tree->addNode(structs, "立柱 Z-01");
        tree->setExpanded(rootNode, true);
        tree->setExpanded(piping, true);
        tree->setExpanded(equip, true);
        for (int id : {rootNode, piping, p1, p2, equip, e1, e2, structs}) {
            if (id) tree->setIcon(id, id == piping ? IconId::Layers : (id == equip ? IconId::Grid : IconId::File));
        }
        tree->setCheckState(p1, TreeView::CheckState::Checked);
        tree->setCheckState(p2, TreeView::CheckState::Checked);
        tree->setCheckState(e1, TreeView::CheckState::Checked);
        card->layout()->addWidget(tree);

        auto* echo = new Label("勾选状态实时回显", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        tree->checkChanged.connect([echo](int id, bool on) {
            echo->setText("节点 " + std::to_string(id) + (on ? " 已勾选" : " 已取消"));
        });
        tree->selectionChanged.connect([tree, echo]() {
            echo->setText("已选 " + std::to_string(tree->selectedIds().size()) + " 项");
        });
    }

    // 3. TableView 密集行与自定义行高
    {
        Panel* card = addCard(root, lay, "表格 · 密集行与弹性列",
                              "首列冻结。右键表头选择列，Shift 单击组合排序。双击编辑，框选后 Ctrl+C / Ctrl+V 复制粘贴，Ctrl+F 查找。");
        auto* table = new MaterialTable(card);
        table->setMinimumSize(Size(0, card->dp(180)));
        auto* source = makeMaterialTable();
        static std::vector<std::unique_ptr<FilterTableModel>> filters;
        auto& filtered = filters.emplace_back(std::make_unique<FilterTableModel>());
        filtered->setSource(source);
        table->setModel(filtered.get());
        table->setAsyncQueriesEnabled(true);
        table->setConditionalFormat([](int, int column, std::string_view text) {
            if (column == 4 && text == "待采购")
                return TableView::CellFormat{Color::fromHex(0xFFF0C4), Color::fromHex(0x794900)};
            return TableView::CellFormat{};
        });
        table->setFilterEnabled(true);
        table->setFindReplaceEnabled(true);
        table->setHeaderMenuEnabled(true);
        table->setFrozenColumnCount(1);
        table->setMultiSortEnabled(true);
        table->setClipboardEnabled(true);
        table->setUndoEnabled(true);
        table->setSelectionMode(TableView::SelectionMode::Range);
        table->setEditable(true);
        table->setColumnEditor(2, CellEditorFactory::comboBox({"DN50", "DN100", "DN150", "DN200"}));
        table->setColumnEditor(3, CellEditorFactory::spinBox(0, 10000));
        table->setRowHeight(34);
        table->setColumnWidths({92, 180, 110, 100, 120});
        table->setColumnsMovable(true);
        table->setStretchLastSection(true);
        table->setAlternatingRowColors(true);
        card->layout()->addWidget(table);
        auto* actions = addRow(card, card->layout());
        auto* save = new Button("暂存列布局", actions);
        auto* restore = new Button("恢复列布局", actions);
        actions->layout()->addWidget(save);
        actions->layout()->addWidget(restore);
        auto* merge = new Button("合并选区", actions);
        auto* split = new Button("取消合并", actions);
        actions->layout()->addWidget(merge);
        actions->layout()->addWidget(split);
        auto* commands = &table->commands;
        commands->add(1, "撤销", IconId::None, "撤销上一次修改", "Ctrl+Z");
        commands->add(2, "重做", IconId::None, "重做上一次修改", "Ctrl+Y");
        commands->setTextKey(1, "common.undo");
        commands->setTextKey(2, "common.redo");
        auto* history = &table->history;
        history->setActiveStack(&table->undoStack());
        history->bindActions(*commands, 1, 2);
        table->setContextCommands(commands, {1, 2});
        auto* tools = new Toolbar(Toolbar::Orientation::Horizontal, actions);
        tools->setButtonStyle(Toolbar::ButtonStyle::TextOnly);
        tools->setCommands(*commands, {1, 2});
        actions->layout()->addWidget(tools);
        actions->layout()->addStretch(1);
        auto* echo = new Label("当前行：-", card);
        merge->clicked.connect([table, echo] {
            if (table->mergeCells(table->selection())) echo->setText("已合并，原始值保留在模型中");
        });
        split->clicked.connect([table, echo] {
            const auto r = table->selection();
            if (table->unmergeCell(r.top, table->logicalColumnIndex(r.left))) echo->setText("已恢复显示各格内容");
        });
        table->mergeRejected.connect(echo->guard(), [echo](TableView::MergeError error) {
            using E = TableView::MergeError;
            if (error == E::InvalidRange) echo->setText("请选择连续的多个单元格，或点击已合并的单元格取消合并");
            else if (error == E::FrozenBoundary) echo->setText("合并区域不能跨越冻结边界");
            else if (error == E::Overlap) echo->setText("选区与已有合并区域重叠");
            else if (error == E::ActiveEditor) echo->setText("请先完成当前编辑");
            else if (error == E::SourceChanged) echo->setText("数据源已改变，原合并区域失效");
            else echo->setText("操作会拆散合并区域，请先取消合并");
        });
        auto layout = std::make_shared<std::string>();
        save->clicked.connect([table, layout, echo] {
            *layout = table->saveState();
            echo->setText(layout->empty() ? "列布局无效" : "列布局已暂存");
        });
        restore->clicked.connect([table, layout, echo] {
            echo->setText(table->restoreState(*layout) ? "列布局已恢复" : "没有可恢复的列布局");
        });
        table->undoStack().failed.connect(echo->guard(), [echo](UndoResult result) {
            const auto position = "记录 " + std::to_string(result.record) + "，列 " + result.column;
            if (result.error == UndoError::Conflict) echo->setText(position + " 已被其他操作修改，整批已停止");
            else if (result.error == UndoError::RollbackFailed) echo->setText(position + " 回滚失败，请核查源数据");
            else if (result.error == UndoError::MissingTarget) echo->setText("缺少可靠的数据标识，历史已清空");
            else echo->setText(position + " 拒绝写入");
        });
        table->pasteFinished.connect([echo](TableView::PasteResult result) {
            if (result.error == TableView::PasteError::MergeConflict) {
                echo->setText("粘贴内容与合并区域冲突，未写入任何单元格");
                return;
            }
            echo->setText(result.error == TableView::PasteError::None ?
                "已写入 " + std::to_string(result.written) + " 格，跳过 " + std::to_string(result.skipped) +
                " 格，失败 " + std::to_string(result.failed) + " 格" : "粘贴失败，请检查内容和目标选区");
        });
        table->editRejected.connect([echo](int row, int col, const std::string& error) {
            echo->setText("第 " + std::to_string(row + 1) + " 行，第 " + std::to_string(col + 1) + " 列  " + error);
        });
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        table->rowSelected.connect([table, echo](int row) {
            if (row < 0) {
                echo->setText("当前行：-");
                return;
            }
            echo->setText("当前行：" + std::string(table->cellText(row, 1)) + " · " +
                          std::string(table->cellText(row, 2)));
        });
    }

    {
        auto* card = addCard(root, lay, "管道属性 · PropertyGrid",
                             "双击值或按 F2 编辑。单击组名折叠分组，Delete 恢复默认值。撤销按原管道回放。");
        auto* row = addRow(card, card->layout());
        auto* pipes = new ComboBox(row);
        pipes->addItem("P-101 主蒸汽");
        pipes->addItem("P-102 冷凝水");
        pipes->setCurrentIndex(0);
        auto* reset = new Button("恢复默认值", row);
        auto* undo = new Button("撤销", row);
        auto* redo = new Button("重做", row);
        row->layout()->addWidget(pipes, 1);
        row->layout()->addWidget(reset);
        row->layout()->addWidget(undo);
        row->layout()->addWidget(redo);
        auto* grid = new PropertyGrid(card);
        grid->setMinimumSize({0, card->dp(300)});
        card->layout()->addWidget(grid);
        auto* status = new Label("口径的范围为 25 到 600 毫米", card);
        card->layout()->addWidget(status);
        auto makePipe = [status](std::string tag, std::string dn) {
            auto obj = std::make_shared<PropertyObject>();
            obj->add({"tag", "管道编号", "标识", PropertyType::Text, tag, tag, true});
            obj->add({"note", "备注", "标识", PropertyType::Text, "", ""});
            PropertyDescriptor diameter{"dn", "口径 (mm)", "设计/规格", PropertyType::Number, dn, "100"};
            diameter.minimum = 25; diameter.maximum = 600; diameter.decimals = 0; diameter.step = 5;
            diameter.validate = [](std::string_view text) {
                return text.back() == '0' || text.back() == '5' ? "" : "请选择 5 毫米的整数倍";
            };
            obj->add(std::move(diameter));
            obj->add({"material", "材质", "设计/规格", PropertyType::Choice, "碳钢", "碳钢", false,
                      {"碳钢", "不锈钢", "合金钢"}});
            obj->add({"insulated", "保温", "设计", PropertyType::Boolean, "true", "false"});
            obj->add({"inspection", "复检日期", "维护", PropertyType::Date, "2027-06-01", "2027-01-01"});
            obj->valueChanged.connect(status->guard(), [tag, status](std::string id, std::string value) {
                status->setText(tag + " · " + id + " = " + value);
            });
            return obj;
        };
        auto steam = makePipe("P-101", "150"), water = makePipe("P-102", "80");
        grid->setObject(steam.get());
        pipes->currentIndexChanged.connect(grid->guard(), [grid, steam, water](int i) {
            grid->setObject(i == 0 ? steam.get() : water.get());
        });
        grid->rejected.connect(status->guard(), [status](std::string id, std::string error) {
            status->setText(id + " · " + error);
        });
        reset->clicked.connect([grid] { grid->resetProperty(grid->currentProperty()); });
        undo->clicked.connect([grid] { grid->undoStack().undo(); });
        redo->clicked.connect([grid] { grid->undoStack().redo(); });
        auto refresh = [grid, undo, redo] {
            undo->setEnabled(grid->undoStack().canUndo());
            redo->setEnabled(grid->undoStack().canRedo());
        };
        grid->undoStack().changed.connect(refresh);
        refresh();
    }

    {
        auto* card = addCard(root, lay, "管段清单 · ListView",
                             "共 100,000 项。方向键移动，Home 和 End 跳转，切换排列后保留选中的管段。");
        auto* row = addRow(card, card->layout());
        auto* lines = new Button("列表", row);
        auto* icons = new Button("图标", row);
        auto* selected = new Label("未选中管段", row);
        row->layout()->addWidget(lines);
        row->layout()->addWidget(icons);
        row->layout()->addWidget(selected, 1);
        auto* view = new ListView(card);
        view->setMinimumSize({0, card->dp(240)});
        view->setItems(100000, [](int index) {
            const auto id = 120001ULL + index;
            return ListItem{id, "P-" + std::to_string(id), index % 2 ? IconId::File : IconId::Layers};
        });
        card->layout()->addWidget(view);
        lines->clicked.connect([view] { view->setMode(ListView::Mode::List); });
        icons->clicked.connect([view] { view->setMode(ListView::Mode::Icons); });
        view->currentChanged.connect([view, selected](int) {
            const auto id = view->currentId();
            selected->setText(id ? "已选管段 P-" + std::to_string(*id) : "未选中管段");
        });
        view->setCurrentIndex(50000);
    }

    {
        auto* card = addCard(root, lay, "管道布置 · GraphicsView",
                             "拖拽图元或从空白处框选。中键平移，滚轮围绕光标缩放，Esc 取消拖动。");
        struct Drawing final : GraphicsView {
            using GraphicsView::GraphicsView;
            GraphicsScene content;
        };
        auto* view = new Drawing(card);
        view->setMinimumSize({0, card->dp(250)});
        auto& scene = view->content;
        auto station = [&scene](double x, double y, const std::string& name, Color color) {
            scene.addRect({x, y, 114, 52}, color, 1);
            scene.addText({x+12, y+8, 94, 36}, name, Color::fromHex(0xFFFFFF), 10, 2);
        };
        const auto pipe = Color::fromHex(0x8095AA);
        scene.addLine({149, 115}, {278, 115}, pipe, 5);
        scene.addLine({278, 51}, {278, 181}, pipe, 5);
        scene.addLine({278, 51}, {380, 51}, pipe, 5);
        scene.addLine({278, 181}, {380, 181}, pipe, 5);
        station(35, 89, "P-101 泵", Color::fromHex(0x3376AE));
        station(380, 25, "E-1 预热", Color::fromHex(0x188778));
        station(380, 155, "E-2 冷却", Color::fromHex(0x188778));
        scene.addText({180, 80, 80, 30}, "DN150", pipe, 10, 1);
        view->setScene(&scene);
        card->layout()->addWidget(view);
        auto* row = addRow(card, card->layout());
        auto* reset = new Button("复位视图", row);
        auto* undo = new Button("撤销移动", row);
        auto* redo = new Button("重做移动", row);
        auto* status = new Label("已选择 0 项", row);
        row->layout()->addWidget(reset);
        row->layout()->addWidget(undo);
        row->layout()->addWidget(redo);
        row->layout()->addWidget(status, 1);
        reset->clicked.connect([view] { view->resetView(); });
        undo->clicked.connect([view] { view->undoStack().undo(); });
        redo->clicked.connect([view] { view->undoStack().redo(); });
        view->selectionChanged.connect(status->guard(), [view, status] {
            status->setText("已选择 " + std::to_string(view->selection().size()) + " 项");
        });
        auto updateActions = [view, undo, redo] {
            undo->setEnabled(view->undoStack().canUndo());
            redo->setEnabled(view->undoStack().canRedo());
        };
        view->undoStack().changed.connect(undo->guard(), updateActions);
        updateActions();
    }

    // 4. VirtualList 5000 行
    {
        Panel* card = addCard(root, lay, "虚拟列表 · VirtualList（5,000 行）",
                              "常驻控件只有一屏：行控件是池子复用的，滚出视口就被改成别的行；滚动条同样在浮层中半透明绘制。");
        auto* list = new VirtualList(card);
        list->setMinimumSize(Size(0, card->dp(220)));
        list->setRowHeight(card->dp(30));
        list->setOverscan(2);
        list->setItemCount(5000);
        list->setItemFactory([list]() {
            auto* row = new VirtualRow(list);
            row->setToolTip("这个控件是复用的：滚出视口后会被改成别的行");
            return row;
        });
        list->setItemBinder([](Widget* w, int i) { static_cast<VirtualRow*>(w)->setIndex(i); });
        card->layout()->addWidget(list, 1);

        auto* echo = new Label("池 0 个控件 / 共 5000 行", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        struct PoolEcho final : Widget {
            PoolEcho(Widget* parent, VirtualList* list, Label* label)
                : Widget(parent), list_(list), label_(label) {
                setAnimated(true);
                setVisible(false);
            }
            bool animate(double) override {
                const int n = list_->poolSize();
                if (n <= 0) return true;
                label_->setText("池 " + std::to_string(n) + " 个控件 · 共 5000 行");
                return false;
            }
            VirtualList* list_;
            Label* label_;
        };
        new PoolEcho(card, list, echo);
        list->currentChanged.connect([list, echo](int i) {
            echo->setText("池 " + std::to_string(list->poolSize()) + " 个控件 · 当前第 " + std::to_string(i + 1) + " 行");
        });
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo
