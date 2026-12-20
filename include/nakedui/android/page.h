#pragma once
#include <functional>
#include <memory>
#include <string>

namespace nui {
class Window;
class Bitmap;
namespace android {
// 控件树由 Window 拥有。先根据 model 加载业务数据，再创建控件。
// publish 在 UI 线程异步送到本视图，允许监听者随后移除该视图。
using Publish = std::function<void(const std::string&)>;
class Page {
public:
    virtual ~Page() = default;
    virtual void build(Window& window, const std::string& model, Publish publish) = 0;
    virtual std::string saveModel() const { return {}; }
    // build() 判定文档失效或模型不兼容时返回 false，丢弃与旧模型绑定的整份界面快照。
    virtual bool acceptsSavedWidgets() const { return true; }
    virtual void receive(const std::string&) {}
};

// 由消费方在 CMake 共享库中实现，只接受已知的页面与视图组合。
std::unique_ptr<Page> createPage(const std::string& pageId, const std::string& viewId);
// 路径相对于 Android assets，读取失败返回 false 或空位图。
bool registerAssetFont(const std::string& path);
Bitmap loadAssetBitmap(const std::string& path);
}
}
