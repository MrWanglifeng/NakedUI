#include <nakedui/nakedui.h>

int main() {
    auto& app = nui::Application::instance();
    if (!app.init()) return 1;
    nui::VectorTableModel rows;
    rows.setHeaders({"ID", "规格"});
    rows.setColumnIds({"id", "size"});
    rows.setRowCount(2);
    rows.setRow(0, {"1", "DN50"});
    rows.setRow(1, {"2", "DN80"});
    nui::Window window("NakedUI package");
    window.resize(400, 240);
    auto* table = new nui::TableView(&window);
    table->setGeometry(window.rect());
    table->setModel(&rows);
    table->setFrozenColumnCount(1);
    window.show();
    bool ready = false;
    nui::post([&] {
        ready = window.isShown() && table->columnCount() == 2 && table->frozenColumnCount() == 1 &&
                table->mergeCells({0, 1, 1, 1}) && table->cellText(1, 1) == "DN50" &&
                rows.cellText(1, 1) == "DN80" && table->unmergeCell(1, 1) && table->cellText(1, 1) == "DN80";
        window.close();
        app.quit();
    });
    const int code = app.exec();
    return ready ? code : 2;
}
