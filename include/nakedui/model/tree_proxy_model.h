// NakedUI - 保留节点 id 的树模型代理
#pragma once

#include "tree_model.h"

#include <functional>
#include <unordered_map>
#include <vector>

namespace nui {

class TreeProxyModel : public TreeModel {
public:
    ~TreeProxyModel() override;
    void setSourceModel(TreeModel* model);
    TreeModel* sourceModel() const { return source_; }
    int rootCount() const override { return childCount(0); }
    int childCount(int id) const override { return !source_ ? 0 : (id == 0 ? source_->rootCount() : source_->childCount(id)); }
    int childAt(int id, int index) const override { return source_ ? source_->childAt(id, index) : 0; }
    int parentOf(int id) const override { return source_ ? source_->parentOf(id) : 0; }
    int indexOf(int id) const override { return source_ ? source_->indexOf(id) : -1; }
    bool contains(int id) const override { return source_ && source_->contains(id); }
    bool retainsId(int id) const override { return source_ && source_->retainsId(id); }
    bool isLazy(int id) const override { return source_ && source_->isLazy(id); }
    void fetchChildren(int id) override { if (source_) source_->fetchChildren(id); }
    bool wantsExpanded(int id) const override { return source_ && source_->wantsExpanded(id); }
    int columnCount() const override { return source_ ? source_->columnCount() : 1; }
    std::string_view cellText(int id, int col) const override { return source_ ? source_->cellText(id, col) : std::string_view{}; }
    int columnAlign(int col) const override { return source_ ? source_->columnAlign(col) : TreeModel::columnAlign(col); }
    IconId nodeIcon(int id) const override { return source_ ? source_->nodeIcon(id) : IconId::None; }
    IconId cellIcon(int id, int col) const override { return source_ ? source_->cellIcon(id, col) : IconId::None; }
    std::optional<Color> cellForeground(int id, int col) const override { return source_ ? source_->cellForeground(id, col) : std::nullopt; }
    std::optional<Color> cellBackground(int id, int col) const override { return source_ ? source_->cellBackground(id, col) : std::nullopt; }
    std::optional<FontSpec> cellFont(int id, int col) const override { return source_ ? source_->cellFont(id, col) : std::nullopt; }
    bool nodeDim(int id) const override { return source_ && source_->nodeDim(id); }
    bool checkable(int id) const override { return source_ && source_->checkable(id); }
    bool checked(int id) const override { return source_ && source_->checked(id); }
    bool indeterminate(int id) const override { return source_ && source_->indeterminate(id); }
    void setChecked(int id, bool on) override { if (source_) source_->setChecked(id, on); }

protected:
    virtual void resetStructure() = 0;
    virtual bool projectsStructure() const = 0;
    virtual void sourceNodeChanged(int id) = 0;

private:
    void disconnectSource();
    void sourceStructureChanged();
    TreeModel* source_ = nullptr;
    int changedConn_ = 0;
    int insertedConn_ = 0;
    int removedConn_ = 0;
    int nodeConn_ = 0;
    int checkConn_ = 0;
    int destroyingConn_ = 0;
};

class FilterTreeModel : public TreeProxyModel {
public:
    using Predicate = std::function<bool(const TreeModel&, int id)>;
    explicit FilterTreeModel(TreeModel* source = nullptr);
    void setPredicate(Predicate predicate);
    void invalidateFilter();
    int childCount(int id) const override;
    int childAt(int id, int index) const override;
    int parentOf(int id) const override;
    int indexOf(int id) const override;
    bool contains(int id) const override;
    bool hasChildren(int id) const override;
    bool wantsExpanded(int id) const override;
    bool canMoveNode(int id, int parent, int index) const override;
    bool moveNode(int id, int parent, int index) override;

private:
    void resetStructure() override;
    bool projectsStructure() const override { return static_cast<bool>(predicate_); }
    void sourceNodeChanged(int id) override;
    const std::vector<int>* childrenOf(int id) const;
    Predicate predicate_;
    std::unordered_map<int, std::vector<int>> children_;
    std::unordered_map<int, int> positions_;
};

class SortTreeModel : public TreeProxyModel {
public:
    using Less = std::function<bool(const TreeModel&, int leftId, int rightId)>;
    explicit SortTreeModel(TreeModel* source = nullptr);
    void sortByColumn(int column, bool ascending = true);  // -1 恢复底层顺序
    void setComparator(Less less);
    int sortColumn() const { return column_; }
    bool ascending() const { return ascending_; }
    int childAt(int id, int index) const override;
    int indexOf(int id) const override;
    bool hasChildren(int id) const override;
    bool canMoveNode(int id, int parent, int index) const override;
    bool moveNode(int id, int parent, int index) override;

private:
    struct Siblings {
        std::vector<int> ids;
        std::unordered_map<int, int> positions;
    };
    void resetStructure() override;
    bool projectsStructure() const override;
    void sourceNodeChanged(int id) override;
    const Siblings& orderedChildren(int parent) const;
    mutable std::unordered_map<int, Siblings> ordered_;
    Less less_;
    int column_ = -1;
    bool ascending_ = true;
};

}   // namespace nui
