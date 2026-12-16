#include "nakedui/model/lazy_tree_model.h"

#include "nakedui/concurrency/task_queue.h"
#include "nakedui/core/dispatch.h"

#include <utility>

namespace nui {

// 跨线程共享的那一小块状态。故意做得极小：worker 线程只许读 cancelled，
// 其余字段都在 UI 线程上访问 —— 这样不用一把锁，也就不会因为持锁跑 loader 把 UI 卡住。
struct LazyTreeModel::Shared {
    // worker 线程读
    std::atomic<bool> cancelled{false};
    // 只在 UI 线程读写：post 回来的任务先看它，null 表示模型已经析构
    LazyTreeModel* model = nullptr;
};

LazyTreeModel::LazyTreeModel() : shared_(std::make_shared<Shared>()) {
    shared_->model = this;
    ownedWorker_ = std::make_unique<TaskQueue>("nui-lazy-tree");
}

LazyTreeModel::~LazyTreeModel() {
    // 顺序有讲究：先置 cancelled 让在跑的任务尽快返回，再断 model 指针，
    // 最后停队列并等线程退出。反过来写，队列线程可能拿着一个已经析构的模型。
    shared_->cancelled.store(true, std::memory_order_relaxed);
    shared_->model = nullptr;

    if (ownedWorker_) {
        ownedWorker_->stop();
        ownedWorker_->join();
    }
}

void LazyTreeModel::setLoader(Loader loader) {
    loader_ = std::move(loader);
}

void LazyTreeModel::setWorker(TaskQueue* worker) {
    worker_ = worker;
}

TaskQueue& LazyTreeModel::worker() {
    return worker_ ? *worker_ : *ownedWorker_;
}

void LazyTreeModel::refresh() {
    nodes_.clear();
    rootChildren_.clear();
    nextId_ = 1;
    rootFailed_ = false;
    // 换一代：refresh 之前投出去的任务回来时能认出自己过期了
    const std::uint64_t generation = ++generation_;
    requestLoad(0, generation);
}

const LazyTreeModel::Node* LazyTreeModel::find(int id) const {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

void LazyTreeModel::requestLoad(int id, std::uint64_t generation) {
    if (!loader_) {
        markFailed(id, generation);
        return;
    }

    if (id == 0) {
        rootLoading_ = true;
    } else {
        auto it = nodes_.find(id);
        if (it == nodes_.end()) return;
        it->second.loading = true;
        // 让视图能立刻画出"加载中"，而不是等数据回来才变
        nodeChanged.emit(id);
    }

    const std::shared_ptr<Shared> shared = shared_;
    // loader 拷贝一份：宿主可能在任务跑着的时候换掉它，拷贝能保证这次用的是原来那个
    const Loader loader = loader_;

    worker().post([shared, generation, id, loader] {
        if (shared->cancelled.load(std::memory_order_relaxed)) return;

        std::vector<LazyChildSpec> children;
        bool ok = true;
        try {
            children = loader(id);
        } catch (...) {
            // 宿主的 loader 可能因为压缩包损坏、IO 错误抛出来。
            // 这里必须吞掉：异常穿透队列线程的 std::function 就是 std::terminate，
            // 界面上表现为"程序毫无征兆地没了"。
            ok = false;
        }
        if (shared->cancelled.load(std::memory_order_relaxed)) return;

        // 注意下面这个 post 是在 worker 线程上调的，执行体在 UI 线程
        post([shared, generation, id, ok, children = std::move(children)]() mutable {
            LazyTreeModel* model = shared->model;
            if (!model) return;  // 模型已经析构，结果丢弃
            if (ok) {
                model->applyChildren(id, generation, std::move(children));
            } else {
                model->markFailed(id, generation);
            }
        });
    });
}

void LazyTreeModel::applyChildren(int id, std::uint64_t generation,
                                  std::vector<LazyChildSpec> children) {
    if (generation != generation_) return;  // refresh 过了，这是上一代的结果

    std::vector<int>* siblings = nullptr;
    if (id == 0) {
        rootLoading_ = false;
        rootFailed_ = false;
        siblings = &rootChildren_;
    } else {
        auto it = nodes_.find(id);
        if (it == nodes_.end()) return;
        Node& node = it->second;
        node.loading = false;
        node.failed = false;
        node.lazy = false;
        // unordered_map 的节点地址在 rehash 时不变，所以这个指针在整个循环里有效
        siblings = &node.children;
    }

    for (LazyChildSpec& spec : children) {
        const int childId = nextId_++;
        Node child;
        child.parent = id;
        child.text = std::move(spec.text);
        child.icon = spec.icon;
        child.lazy = spec.hasChildren;
        child.payload = spec.payload;
        child.indexInParent = static_cast<int>(siblings->size());
        siblings->push_back(childId);
        nodes_.emplace(childId, std::move(child));
    }

    // 整棵树摊平表重建。用 changed 而不是 nodeInserted：后者的下标语义是
    // "在父节点里的插入位置"，而这里一次性追加了 N 个，批量语义用 changed 更清楚，
    // 也免得视图那边为"连续插入"再写一套合并逻辑。展开一个目录本来就要重排一次。
    changed.emit();
}

void LazyTreeModel::markFailed(int id, std::uint64_t generation) {
    if (generation != generation_) return;

    if (id == 0) {
        rootLoading_ = false;
        rootFailed_ = true;
        changed.emit();
        return;
    }

    auto it = nodes_.find(id);
    if (it == nodes_.end()) return;
    it->second.loading = false;
    it->second.failed = true;
    // 保持 lazy = true：失败之后用户再点一次展开，应该能重试
    nodeChanged.emit(id);
}

bool LazyTreeModel::loading(int id) const {
    if (id == 0) return rootLoading_;
    const Node* node = find(id);
    return node ? node->loading : false;
}

bool LazyTreeModel::failed(int id) const {
    if (id == 0) return rootFailed_;
    const Node* node = find(id);
    return node ? node->failed : false;
}

std::uint64_t LazyTreeModel::payload(int id) const {
    const Node* node = find(id);
    return node ? node->payload : 0;
}

int LazyTreeModel::rootCount() const {
    return static_cast<int>(rootChildren_.size());
}

int LazyTreeModel::childCount(int parentId) const {
    if (parentId == 0) return static_cast<int>(rootChildren_.size());
    const Node* node = find(parentId);
    return node ? static_cast<int>(node->children.size()) : 0;
}

int LazyTreeModel::childAt(int parentId, int index) const {
    if (parentId == 0) {
        if (index < 0 || index >= static_cast<int>(rootChildren_.size())) return 0;
        return rootChildren_[static_cast<std::size_t>(index)];
    }
    const Node* node = find(parentId);
    if (!node || index < 0 || index >= static_cast<int>(node->children.size())) return 0;
    return node->children[static_cast<std::size_t>(index)];
}

int LazyTreeModel::parentOf(int id) const {
    const Node* node = find(id);
    return node ? node->parent : 0;
}

int LazyTreeModel::indexOf(int id) const {
    const Node* node = find(id);
    return node ? node->indexInParent : -1;
}

bool LazyTreeModel::isLazy(int id) const {
    const Node* node = find(id);
    return node ? (node->lazy && !node->loading) : false;
}

void LazyTreeModel::fetchChildren(int id) {
    // id = 0 是根层，不走这条：根由 refresh() 加载
    auto it = nodes_.find(id);
    if (it == nodes_.end()) return;
    Node& node = it->second;
    if (!node.lazy || node.loading) return;
    requestLoad(id, generation_);
}

std::string_view LazyTreeModel::cellText(int id, int col) const {
    if (col != 0) return {};
    const Node* node = find(id);
    return node ? std::string_view(node->text) : std::string_view();
}

IconId LazyTreeModel::nodeIcon(int id) const {
    const Node* node = find(id);
    return node ? node->icon : IconId::None;
}

}  // namespace nui
