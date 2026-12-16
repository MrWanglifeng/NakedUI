// NakedUI - 异步懒加载树模型
//
// 解决的问题：展开"这个目录里有什么"必须先读磁盘/解压包，同步做就会把 UI 线程
// 钉住几百毫秒到几秒。TreeView 这边早就备好了钩子（isLazy / fetchChildren，
// treeview.cpp 展开时调），缺的是一个能用的异步实现 —— 之前只有 demo 里的同步假加载。
//
// 线程模型（这条是全部复杂度所在，别简化）：
//   · loader 在**后台线程**跑，只做"读数据源、返回列表"，绝不碰本对象的成员；
//   · 结果经 nui::post 回到 UI 线程，在那里写节点表并发通知；
//   · 于是"写节点表"和"析构"永远在同一个线程上，不需要锁，也不会并发；
//   · 析构时把 cancelled 置位、model 指针清空，还在队列里的任务看到就丢弃。
//
// 因此 loader 里**不许捕获本对象或宿主的 UI 对象**：模型析构后 worker 上可能还有
// 任务在跑，捕获 this 就是野指针。压缩包场景捕获 IArchiveReader 的 shared_ptr。
#pragma once

#include "nakedui/model/tree_model.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nui {

class TaskQueue;

// 一个子节点的描述。
// text 用 std::string 而不是 string_view：数据要跨线程搬过来，源那一侧（压缩包目录、
// 数据库游标）随时可能被释放，view 活不到绘制那一刻。
struct LazyChildSpec {
    std::string text;
    IconId icon = IconId::None;
    bool hasChildren = false;   // 这一项自己还能再展开
    std::uint64_t payload = 0;  // 宿主自己的句柄（节点索引 / 偏移量），模型不解释
};

class LazyTreeModel : public TreeModel {
public:
    using Loader = std::function<std::vector<LazyChildSpec>(int id)>;

    LazyTreeModel();
    ~LazyTreeModel() override;

    LazyTreeModel(const LazyTreeModel&) = delete;
    LazyTreeModel& operator=(const LazyTreeModel&) = delete;

    // 装载器在后台线程调用。id = 0 表示根层。
    // loader 抛出的异常会被吞掉并标记为 failed（库不能让异常穿透队列线程，
    // 那是一次 std::terminate，连日志都来不及留）。
    void setLoader(Loader loader);

    // 不设就用模型自带的单线程队列；宿主已有工作线程池时传进来，省一条线程。
    // 传进来的队列**不归模型所有**，生命周期要长于模型。
    void setWorker(TaskQueue* worker);

    // 从根开始加载。构造之后必须调一次，否则树是空的。
    void refresh();

    // ---- 加载状态（界面画转圈 / 重试按钮用）----
    bool loading(int id) const;
    bool failed(int id) const;
    bool rootLoading() const { return rootLoading_; }
    bool rootFailed() const { return rootFailed_; }
    std::uint64_t payload(int id) const;

    // ---- TreeModel ----
    int rootCount() const override;
    int childCount(int parentId) const override;
    int childAt(int parentId, int index) const override;
    int parentOf(int id) const override;
    int indexOf(int id) const override;
    bool isLazy(int id) const override;
    void fetchChildren(int id) override;
    std::string_view cellText(int id, int col) const override;
    IconId nodeIcon(int id) const override;

private:
    struct Shared;
    struct Node {
        int parent = 0;
        std::vector<int> children;
        std::string text;
        IconId icon = IconId::None;
        std::uint64_t payload = 0;
        int indexInParent = 0;
        bool lazy = false;
        bool loading = false;
        bool failed = false;
    };

    TaskQueue& worker();
    void requestLoad(int id, std::uint64_t generation);
    void applyChildren(int id, std::uint64_t generation, std::vector<LazyChildSpec> children);
    void markFailed(int id, std::uint64_t generation);
    const Node* find(int id) const;

    std::shared_ptr<Shared> shared_;
    std::unordered_map<int, Node> nodes_;
    std::vector<int> rootChildren_;
    int nextId_ = 1;
    std::uint64_t generation_ = 0;
    bool rootLoading_ = false;
    bool rootFailed_ = false;
    Loader loader_;
    TaskQueue* worker_ = nullptr;  // 非拥有
    std::unique_ptr<TaskQueue> ownedWorker_;
};

}  // namespace nui
