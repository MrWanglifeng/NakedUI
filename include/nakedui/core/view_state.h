#pragma once

#include <string>
#include <unordered_map>
#include <utility>

namespace nui {
class Widget;

// 轻量界面状态快照。只处理带稳定 stateId 的控件，不触碰业务文档和敏感输入。
class ViewState {
public:
    static std::string save(Widget& root, const std::string& pageId, const std::string& viewId);
    bool restore(Widget& root, const std::string& pageId, const std::string& viewId,
                 const std::string& data);
    void restoreScroll(Widget& root);
private:
    std::unordered_map<std::string, std::pair<int, int>> pendingScroll_;
};
} // namespace nui
