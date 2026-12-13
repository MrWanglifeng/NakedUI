// TreeView 体验入口。所有操作使用演示数据。
#include "nakedui/application.h"
#include "nakedui/layout.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/window.h"

#include <optional>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using namespace nui;

class DemoModel : public VectorTreeModel {
public:
    DemoModel() {
        setColumnCount(3);
        const int work = addNode(0, "当前项目");
        setIcon(work, IconId::Folder);
        for (int i = 1; i <= 6; ++i) {
            const int id = addNode(work, "任务 " + std::to_string(i));
            setText(id, i <= 3 ? "进行中" : "待处理", 1);
        }
        lazy_ = addNode(0, "懒加载目录（点箭头加载）");
        setIcon(lazy_, IconId::Folder);
        const int archive = addNode(0, "历史记录");
        setIcon(archive, IconId::Folder);
        for (int i = 1; i <= 24; ++i) {
            const int id = addNode(archive, "记录 " + std::to_string(i));
            setText(id, "已完成", 1);
        }
        setAllCheckable(true);
        setCheckAggregation(true);
    }

    bool isLazy(int id) const override { return id == lazy_ && !loaded_; }

    void fetchChildren(int id) override {
        if (!isLazy(id)) return;
        loaded_ = true;
        const int child = addNode(id, "从数据源加载的条目");
        setText(child, "已加载", 1);
        setCheckable(child, true);
    }

private:
    int lazy_ = 0;
    bool loaded_ = false;
};

class DetailsButton : public Button {
public:
    DetailsButton(int node, const DemoModel& model, Label& status) : Button("查看"), node_(node) {
        clicked.connect([this, &model, &status] {
            status.setText("当前单元格控件：" + std::string(model.cellText(node_, 0)));
        });
    }
    void bind(int node) { node_ = node; }

private:
    int node_;
};

int runDemo() {
    auto& app = Application::instance();
    DemoModel model;
    FilterTreeModel filter(&model);
    std::optional<TreeView::State> state;

    Window window("NakedUI · TreeView 体验");
    window.setFrameless(false);
    window.resize(window.dp(960), window.dp(700));
    window.setMinimumWindowSize(Size(760, 490));
    window.centerOnScreen();
    auto content = std::make_unique<Layout>(Layout::Vertical, Margins(window.dp(14)), window.dp(8));

    auto* ribbon = new RibbonBar(&window);
    auto* page = ribbon->addPage("开始");
    const int group = page->addGroup("常用");
    page->addMediumButton(group, 1, "复制", IconId::Copy);
    page->addMediumButton(group, 2, "粘贴", IconId::Paste);
    page->addMediumButton(group, 3, "保存", IconId::Save);
    auto* insert = ribbon->addPage("插入");
    const int insertGroup = insert->addGroup("内容");
    insert->addMediumButton(insertGroup, 4, "添加", IconId::Plus);
    insert->addMediumButton(insertGroup, 5, "查找", IconId::Search);
    ribbon->pageCustomizeRequested.connect([ribbon](int tab) { ribbon->openCustomizeDialog(ribbon->pageId(tab)); });
    content->addWidget(ribbon);

    auto* tools = new Widget(&window);
    auto bar = std::make_unique<Layout>(Layout::Horizontal, Margins(), window.dp(6));
    auto* search = new LineEdit(tools);
    search->setPlaceholder("过滤名称");
    bar->addWidget(search, 1);
    auto* tree = new TreeView(&window);
    auto* status = new Label("Ctrl / Shift 多选，F2 改名。拖到行间可换序，拖到行上可改父节点。", &window);
    const auto addAction = [&](const char* label, auto action) {
        auto* button = new Button(label, tools);
        button->clicked.connect(std::move(action));
        bar->addWidget(button);
    };
    addAction("恢复原顺序", [tree] { tree->sortByColumn(-1); });
    addAction("保存视图", [tree, status, &state] {
        state = tree->saveState();
        status->setText("已保存当前视图状态");
    });
    addAction("恢复视图", [tree, status, &state] {
        if (!state) {
            status->setText("请先点击「保存视图」");
            return;
        }
        tree->restoreState(*state);
        status->setText("已恢复列宽、展开状态、选中和滚动位置");
    });
    addAction("自定义功能区", [ribbon] { ribbon->openCustomizeDialog(); });
    tools->setLayout(std::move(bar));
    content->addWidget(tools);

    tree->setAccessibleName("TreeView 演示树");
    tree->setModel(&filter);
    tree->setHeaderVisible(true);
    tree->setColumnTitle(0, "名称");
    tree->setColumnTitle(1, "进度");
    tree->setColumnTitle(2, "操作");
    tree->setColumnWidth(1, 140);
    tree->setColumnWidth(2, 100);
    tree->setSelectionMode(TreeView::SelectionMode::Extended);
    tree->setEditable(true);
    tree->setDragDropEnabled(true);
    tree->setDefaultContextMenuEnabled(true);
    tree->setRubberBandSelectionEnabled(true);
    tree->setAlternatingRowColors(true);
    tree->setRootDecorationLines(true);
    tree->setGridLines(true, true);
    tree->setRowHeightProvider([&model](int id) { return model.parentOf(id) == 0 ? 36 : 32; });
    tree->editCommitted.connect([&model](int id, int col, const std::string& value) { model.setText(id, value, col); });
    tree->nodeMoved.connect([tree, status](int id, int parent, int) {
        status->setText("已将「" + tree->text(id) + "」移到「" +
                        (parent ? tree->text(parent) : std::string("根节点")) + "」下");
    });
    tree->setCellWidgetFactory([&model, status](int id, int col) -> Widget* {
        return col == 2 && model.parentOf(id) != 0 ? new DetailsButton(id, model, *status) : nullptr;
    }, [&model](Widget& widget, int id, int col) {
        if (col != 2 || model.parentOf(id) == 0) return false;
        static_cast<DetailsButton&>(widget).bind(id);
        return true;
    });
    search->textChanged.connect([status, &filter](const std::string& text) {
        if (text.empty()) {
            filter.setPredicate({});
            status->setText("已清除过滤");
        } else {
            filter.setPredicate([text](const TreeModel& source, int id) {
                return source.cellText(id, 0).find(text) != std::string_view::npos;
            });
            status->setText("过滤时保留命中项的祖先路径");
        }
    });
    content->addWidget(tree, 1);
    content->addWidget(status);
    window.setLayout(std::move(content));
    window.show();
    tree->setFocus();
    return app.exec();
}

}   // namespace

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return runDemo(); }
#else
int main() { return runDemo(); }
#endif
