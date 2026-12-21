#pragma once
#include "nakedui/core/undo.h"
#include "nakedui/core/widget.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nui {
class TableView;

enum class PropertyType { Text, Choice, Boolean, Number, Date };

struct PropertyDescriptor {
    std::string id, name, group; // 分组路径以 / 分隔，空串表示根级
    PropertyType type = PropertyType::Text;
    std::string value, defaultValue; // Boolean 使用 true/false，日期使用 yyyy-MM-dd
    bool readOnly = false;
    std::vector<std::string> choices{};
    double minimum = 0, maximum = 100, step = 1;
    int decimals = 2;
    // 输入已规范化。只做校验，不写入业务对象，空串表示可接受。
    std::function<std::string(std::string_view)> validate{};
};

// 业务对象与其描述独立于视图。setValue 是外部更新入口，不会创建撤销记录。
class PropertyObject final : public Trackable {
public:
    ~PropertyObject() override { closing.emit(); }
    bool add(PropertyDescriptor property);
    int count() const { return static_cast<int>(values_.size()); }
    const PropertyDescriptor* property(const std::string& id) const;
    const PropertyDescriptor& at(int index) const { return values_.at(index); }
    bool setValue(const std::string& id, std::string value);
    const std::string& lastError() const { return error_; }

    Signal<> structureChanged;
    Signal<std::string, std::string> valueChanged;
    Signal<> closing;
private:
    std::unordered_map<std::string, int> indices_;
    std::vector<PropertyDescriptor> values_;
    std::string error_;
};

// 视图不持有对象。切换对象丢弃未提交输入，历史按原对象的生命周期和属性 ID 回放。
class PropertyGrid final : public Widget {
public:
    explicit PropertyGrid(Widget* parent = nullptr);
    ~PropertyGrid() override;
    void setObject(PropertyObject* object);
    PropertyObject* object() const { return object_; }
    int rowForProperty(const std::string& id) const;
    std::string currentProperty() const;
    bool setExpanded(const std::string& group, bool expanded);
    bool isExpanded(const std::string& group) const;
    bool editProperty(const std::string& id);
    bool resetProperty(const std::string& id);
    UndoStack& undoStack() { return history_; }
    TableView& table() const;
    Size sizeHint() const override;
    void resizeEvent(const Size& oldSize) override;

    Signal<std::string, std::string> rejected; // id，错误
private:
    class Rows;
    class View;
    void rebuild();
    bool change(const std::string& id, std::string value);
    PropertyObject* object_ = nullptr;
    std::unique_ptr<Rows> rows_;
    View* table_;
    UndoStack history_;
    Connection closing_, structure_, changed_;
};

} // namespace nui
