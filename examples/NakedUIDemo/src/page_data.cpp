// 独立示例：数据视图 · TreeView / TableView / VirtualList / Splitter
#include "ui_helpers.h"
#include "nakedui/model/filter_table_model.h"

#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {
namespace {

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
    model->setHeaders({"序号", "名称", "规格", "数量", "备注"});
    model->setRowCount(12);
    model->setColumnCount(5);
    for (int i = 0; i < 12; ++i) {
        model->setRow(i, {std::to_string(i + 1), "无缝钢管", "DN" + std::to_string(50 + (i % 4) * 50),
                          std::to_string(4 + i * 3) + " m", i % 3 == 0 ? "已领料" : "待采购"});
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
        table->setRowHeight(card->dp(28));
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
                          std::string(table->model()->cellText(row, 1)));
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
                              "拖动标题调整列顺序。点漏斗筛选后，按 Ctrl+F 查找和替换当前结果，F3 查找下一个。");
        auto* table = new TableView(card);
        table->setMinimumSize(Size(0, card->dp(180)));
        auto* source = makeMaterialTable();
        static std::vector<std::unique_ptr<FilterTableModel>> filters;
        auto& filtered = filters.emplace_back(std::make_unique<FilterTableModel>());
        filtered->setSource(source);
        table->setModel(filtered.get());
        table->setFilterEnabled(true);
        table->setFindReplaceEnabled(true);
        table->setRowHeight(card->dp(34));
        table->setColumnWidths({92, 180, 110, 100, 120});
        table->setColumnsMovable(true);
        table->setStretchLastSection(true);
        table->setAlternatingRowColors(true);
        card->layout()->addWidget(table);
        auto* echo = new Label("当前行：-", card);
        echo->setMuted(true);
        echo->setFontSize(9);
        card->layout()->addWidget(echo);
        table->rowSelected.connect([table, echo](int row) {
            if (row < 0) {
                echo->setText("当前行：-");
                return;
            }
            echo->setText("当前行：" + std::string(table->model()->cellText(row, 1)) + " · " +
                          std::string(table->model()->cellText(row, 2)));
        });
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
