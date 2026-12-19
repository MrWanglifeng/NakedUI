#include "file_navigation.h"
#include "nakedui/concurrency/task_queue.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/data/file.h"
#include "platform/platform.h"
#include "nakedui/graphics/canvas.h"
#include <algorithm>

namespace nui::files {

bool remote(const std::string& path) {
    return path.starts_with("\\\\") || path.starts_with("//");
}

bool virtualLocation(const std::string& path) {
    if (path == computer || path == network) return true;
    if (!remote(path)) return false;
    auto slash = path.find_first_of("/\\", 2);
    return slash == std::string::npos || path.find_first_not_of("/\\", slash) == std::string::npos;
}

std::string parentLocation(const std::string& path) {
    if (path == computer || path == network) return {};
    if (virtualLocation(path)) return network;
    auto p = nativePath(path).lexically_normal();
    if (!p.has_filename() && p.has_relative_path()) p = p.parent_path();
    if (p == p.root_path()) return computer;
    return utf8Path(p.parent_path());
}

std::vector<detail::FileLocation> childrenOf(const std::string& location) {
    std::vector<detail::FileLocation> result;
    if (location == computer) {
        for (const auto& drive : detail::platformDriveRoots()) result.push_back({drive, drive});
    } else if (virtualLocation(location)) {
        result = detail::networkLocations(location == network ? "" : location);
    } else {
        std::error_code ec;
        for (fs::directory_iterator it(nativePath(location), ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code error;
            if (it->is_directory(error)) result.push_back({utf8Path(it->path().filename()), utf8Path(it->path())});
        }
        std::ranges::sort(result, {}, &detail::FileLocation::label);
    }
    return result;
}

static TaskQueue& locationsQueue() {
    static TaskQueue queue("nui-file-locations");
    return queue;
}

Navigation::Navigation(Widget* parent) : TreeView(parent) {
    setAccessibleName("导航窗格");
    setHeaderVisible(false);
    icons_.ready.connect([this] { update(); });
    setCellDecorator(0, [this](Canvas& canvas, const Rect& r, int id) {
        const auto path = data(id);
        const int side = dp(16);
        const int parent = parentOf(id);
        const bool location = !parent || data(parent) == computer;
        if (!path.empty()) {
            auto icon = icons_.get(path, true, false, location);
            if (icon) fitImage(canvas, Rect(r.x, r.y, side, r.h), icon);
        }
        auto label = r.adjusted(path.empty() ? 0 : side + dp(5), 0, 0, 0);
        if (isDriveRoot(path) && label.w >= dp(70)) {
            const auto* space = icons_.spaceFor(path);
            const int left = label.x + dp(29);
            if (space && space->total) {
                const int width = label.right() - left;
                paintUsage(canvas, Rect(left, r.bottom()-dp(5), width, dp(3)), *space, theme());
                FontSpec font;
                font.family = theme().fontFamily;
                font.pointSize = std::max(8, theme().fontNormal - 2);
                canvas.save();
                canvas.setFont(font);
                canvas.drawText(Rect(left, r.y, width, r.h-dp(5)), capacityText(space->available) +
                                (width >= dp(74) ? " 可用" : ""), theme().textSecondary,
                                AlignRight | AlignVCenter | TextClip | TextEllipsis);
                canvas.restore();
                label.w = dp(29);
            }
        }
        canvas.drawText(label, text(id), theme().textPrimary,
                        AlignLeft | AlignVCenter | TextClip | TextEllipsis);
    });
    setIndent(13);
    setRowHeight(28);
    setDefaultContextMenuEnabled(false);
    expandedChanged.connect([this](int id, bool on) {
        if (on) expandLocation(id);
    });
    auto choose = [this](int id) {
        const auto path = data(id);
        if (!path.empty()) chosen.emit(path);
    };
    cellClicked.connect([choose](int id, int) { choose(id); });
    activated.connect(choose);
    nodeDoubleClicked.connect(choose);
    reload();
}

int Navigation::addLocation(int parent, const detail::FileLocation& location) {
    const int id = addNode(parent, location.label);
    setData(id, location.path);
    setIcon(id, IconId::None);
    setExpanded(id, false);
    addNode(id, "正在读取…");
    return id;
}

void Navigation::reload() {
    icons_.reset();
    request_.reset();
    request_ = Guard::make();
    pending_.clear();
    clear();
    shortcuts.clear();
    addLocation(0, {"此电脑", computer});
    addLocation(0, {"网络", network});
    locationsQueue().post([this, life = guard(), job = request_] {
        if (!life.alive() || !job.alive()) return;
        auto places = detail::fileLocations();
        post([this, life, job, places = std::move(places)] {
            if (!life.alive() || !job.alive()) return;
            shortcuts = places;
            int index = 0;
            for (const auto& entry : places) {
                const int id = insertNode(0, index++, entry.label);
                setData(id, entry.path);
                setIcon(id, IconId::None);
                setExpanded(id, false);
                addNode(id, "正在读取…");
            }
            highlight(current_);
        });
    });
}

void Navigation::expandLocation(int id) {
    if (childCount(id) != 1 || !data(childIdAt(id, 0)).empty() || !pending_.insert(id).second) return;
    const auto path = data(id);
    static TaskQueue branches("nui-file-branches");
    branches.post([this, life = guard(), job = request_, path, id] {
        if (!life.alive() || !job.alive()) return;
        auto rows = childrenOf(path);
        post([this, life, job, id, rows = std::move(rows)] {
            if (!life.alive() || !job.alive() || !contains(id)) return;
            pending_.erase(id);
            const int placeholder = childIdAt(id, 0);
            if (rows.empty()) {
                setText(placeholder, "无可用子目录");
                return;
            }
            removeNode(placeholder);
            for (const auto& row : rows) addLocation(id, row);
            highlight(current_);
        });
    });
}

void Navigation::highlight(const std::string& path) {
    current_ = path;
    if (path.empty()) return;
    auto wanted = nativePath(path).lexically_normal();
    int best = 0;
    size_t depth = 0;
    for (int row = 0; row < visibleRowCount(); ++row) {
        int id = idAtRow(row);
        auto value = data(id);
        if (value.empty()) continue;
        auto prefix = nativePath(value).lexically_normal();
        if (prefix == wanted) {
            best = id;
            break;
        }
        if (virtualLocation(value)) continue;
        const auto relative = wanted.lexically_relative(prefix);
        if (!relative.empty() && *relative.begin() != ".." && value.size() > depth) {
            best = id;
            depth = value.size();
        }
    }
    if (!best) {
        for (int row = 0; row < visibleRowCount(); ++row) {
            int id = idAtRow(row);
            if (data(id) == (remote(path) ? network : computer)) {
                best = id;
                break;
            }
        }
    }
    setCurrentId(best);
    if (best && data(best) == computer && path != computer && !remote(path)) setExpanded(best, true);
}

} // namespace nui::files
