#pragma once

#include "nakedui/data/date.h"
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace nui {

class Widget;
class TableModel;

// 控件归传入的 parent 管理，每次进入编辑态只创建一个。
// 设置初值和收集输入分开，便于自定义组件校验原始输入，避免控件自动夹值后误提交。
struct CellEditorFactory {
    std::function<Widget*(Widget* parent)> create;
    std::function<void(Widget&, std::string_view)> setValue;
    std::function<bool(Widget&, std::string& value, std::string& error)> readValue;
    std::function<std::string(std::string_view)> validate; // 空串表示通过
    std::function<bool(TableModel&, int, int, const std::string&)> commit;
    std::function<void(Widget&)> cancel;
    std::function<Widget*(Widget&)> focusTarget;
    std::function<bool(Widget&)> popupOpen;

    explicit operator bool() const { return create && setValue && readValue; }
    static CellEditorFactory text();
    static CellEditorFactory comboBox(std::vector<std::string> items);
    static CellEditorFactory spinBox(int minimum, int maximum, int step = 1);
    static CellEditorFactory doubleSpinBox(double minimum, double maximum, int decimals = 2, double step = 0.01);
    static CellEditorFactory dateEdit(Date minimum = {1, 1, 1}, Date maximum = {9999, 12, 31});
    static CellEditorFactory dateTimeEdit(DateTime minimum = {{1, 1, 1}},
                                          DateTime maximum = {{9999, 12, 31}, 23, 59, 59});
};

} // namespace nui
