// NakedUI - 对象生命周期守卫
//
// 解决的是"回调还在，对象没了"。Qt 用 QObject 的 destroyed 信号 + QPointer 兜住；
// 本库不引入对象基类，改用一枚可以随便拷的令牌：
//
//   class Page : public nui::Trackable { ... };               // 继承后自动有 guard()
//   nui::Signal<int> loaded;
//   page->loaded.connect(page->guard(), [page](int n){ ... }); // 对象死了连接自动失效
//   nui::post([g = page->guard(), page]{ if (!g.alive()) return; page->repaint(); });
//
// 三条设计约束：
//   1. Guard 只读一个 atomic<bool>，可跨线程随便拷、随便读，不加锁。
//   2. Trackable 的析构置位，所以"对象已死"与"内存已释放"是同一时刻，不存在 TOCTOU 窗口
//      （比较：QPointer 在被 delete 的瞬间清空，本库等价）。
//   3. Guard 为空（默认构造）表示"永远失效"，不是"永远有效"——漏传 guard 的连接不会
//      意外变成永久连接，而是直接不触发。要"永久"，就别传 guard。
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace nui {

class Guard {
public:
    Guard() = default;

    // 生成一枚"活着"的令牌（Trackable 构造时用）。
    static Guard make() {
        Guard g;
        g.alive_ = std::make_shared<std::atomic<bool>>(true);
        return g;
    }

    bool alive() const { return alive_ && alive_->load(std::memory_order_acquire); }
    bool expired() const { return !alive(); }
    explicit operator bool() const { return alive(); }

    // 立即作废（Trackable 析构时用；也能手动用，例如"这个控件以后不要再收回调了"）。
    void reset() {
        if (alive_) alive_->store(false, std::memory_order_release);
    }

    // 两个 Guard 是否指向同一个对象（同一个令牌）
    bool sameSource(const Guard& other) const { return alive_ == other.alive_; }

private:
    std::shared_ptr<std::atomic<bool>> alive_;
};

// 需要"可被守卫"的类继承它（控件已经继承，见 Widget）。
class Trackable {
public:
    Trackable() = default;
    virtual ~Trackable() { guard_.reset(); }

    Trackable(const Trackable&) = delete;
    Trackable& operator=(const Trackable&) = delete;

    const Guard& guard() const { return guard_; }

protected:
    Guard guard_ = Guard::make();
};

// RAII 断连：析构即断开，等价 Qt 的 QMetaObject::Connection。
// 目标 Signal 先死也安全（内部只持 weak 状态，不会去碰已释放的 Signal）。
class Connection {
public:
    Connection() = default;
    Connection(std::weak_ptr<std::atomic<bool>> owner, std::function<void()> closer)
        : owner_(std::move(owner)), closer_(std::move(closer)) {}

    ~Connection() { disconnect(); }

    Connection(Connection&& o) noexcept : owner_(std::move(o.owner_)), closer_(std::move(o.closer_)) {}
    Connection& operator=(Connection&& o) noexcept {
        if (this != &o) {
            disconnect();
            owner_ = std::move(o.owner_);
            closer_ = std::move(o.closer_);
        }
        return *this;
    }

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void disconnect() {
        if (!closer_) return;
        std::function<void()> closer = std::move(closer_);
        closer_ = nullptr;
        // Signal 已经析构：它的 close 闭包里的 this 已经失效，直接丢掉
        if (auto owner = owner_.lock(); !owner || !owner->load(std::memory_order_acquire)) return;
        closer();
    }

    bool connected() const { return static_cast<bool>(closer_); }
    explicit operator bool() const { return connected(); }

private:
    std::weak_ptr<std::atomic<bool>> owner_;
    std::function<void()> closer_;
};

} // namespace nui
