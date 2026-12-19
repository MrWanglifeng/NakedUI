#include "file_commands.h"
#include "file_dialog_state.h"
#include "platform/platform.h"
#include "nakedui/core/window.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/data/file.h"
#include <algorithm>

namespace nui::files {
std::vector<MenuItem> fileMenu(bool selection, bool single, bool writable, bool icons, int sort, bool ascending) {
    auto item = [](const char* text, int id, bool on = true, bool checked = false) {
        MenuItem m;
        m.label = text;
        m.id = id;
        m.enabled = on;
        m.checked = checked;
        return m;
    };
    MenuItem line;
    line.separator = true;
    auto view = item("查看", 0);
    view.submenu = {item("详细信息", Details, true, !icons), item("图标", Icons, true, icons)};
    auto order = item("排序方式", 0);
    order.submenu = {item("名称", SortName, true, sort == 0),
                     item("修改日期", SortModified, true, sort == 1),
                     item("类型", SortType, true, sort == 2),
                     item("大小", SortSize, true, sort == 3),
                     line,
                     item("升序", Ascending, true, ascending),
                     item("降序", Descending, true, !ascending)};
    return {item("打开     Enter", Open, selection),
            view,
            order,
            item("刷新     F5", Refresh),
            line,
            item("复制路径     Ctrl+Shift+C", CopyPath, selection),
            line,
            item("新建文件夹     Ctrl+Shift+N", NewFolder, writable),
            item("属性     Alt+Enter", Properties, single)};
}

void properties(Window* owner, const std::string& path) {
    std::error_code ec;
    auto time = fs::last_write_time(nativePath(path), ec);
    std::string message = path + "\n\n";
    if (file::isDirectory(path))
        message += "类型　文件夹";
    else
        message +=
            "类型　" + file::extension(path) + " 文件\n大小　" + std::to_string(file::fileSize(path)) + " 字节";
    if (!ec) message += "\n修改日期　" + modifiedText(time);
    showMessageDialog(owner, {"属性", message, "确定"});
}

namespace {
enum class Conflict { Ask, Replace, Keep, Skip };
struct Transfer : std::enable_shared_from_this<Transfer> {
    Widget* browser = nullptr;
    Guard life;
    detail::FileClipboard files;
    fs::path target;
    std::function<void()> refresh;
    size_t next = 0;
    std::string errors;
    bool skipped = false;

    // Only replace regular files after the complete new file is available. Never
    // remove a destination to make way for an unverified source or a directory.
    static bool perform(const fs::path& source, fs::path dest, bool move, Conflict policy, std::error_code& ec) {
        auto dir = fs::is_directory(source, ec);
        if (ec || fs::is_symlink(source, ec) || ec) return false;
        if (dir) {
            auto from = fs::canonical(source, ec);
            if (ec) return false;
            for (auto parent = dest.parent_path(); !parent.empty(); parent = parent.parent_path()) {
                if (fs::equivalent(parent, from, ec) || ec) return false;
                if (parent == parent.parent_path()) break;
            }
        }
        if (policy == Conflict::Keep) {
            for (int n = 2; n < 10000; ++n) {
                auto candidate = dest.parent_path() / nativePath(utf8Path(dest.stem()) + " (" + std::to_string(n) +
                                                                 ")" + utf8Path(dest.extension()));
                if (!fs::exists(candidate, ec) && !ec) {
                    dest = candidate;
                    break;
                }
                if (ec) return false;
            }
        }
        if (policy == Conflict::Replace) {
            if (dir || !fs::is_regular_file(dest, ec) || ec || fs::is_symlink(dest, ec) || ec ||
                fs::equivalent(source, dest, ec) || ec)
                return false;
            auto temp = dest;
            temp += nativePath(".nui-" + std::to_string(nextTaskKey()) + ".tmp");
            if (!fs::copy_file(source, temp, fs::copy_options::none, ec)) return false;
            fs::rename(temp, dest, ec);
            if (ec) {
                std::error_code ignored;
                fs::remove(temp, ignored);
                return false;
            }
            if (move) fs::remove(source, ec);
            return !ec;
        }
        if (fs::exists(dest, ec) || ec) return false;
        if (move) {
            if (detail::platformRenamePath(utf8Path(source), utf8Path(dest))) return true;
        }
        if (dir)
            return detail::transferFolder(utf8Path(source), utf8Path(dest.parent_path()),
                                          utf8Path(dest.filename()), move);
        if (!fs::copy_file(source, dest, fs::copy_options::none, ec)) return false;
        if (move) return fs::remove(source, ec) && !ec;
        return true;
    }

    void advance(Conflict policy = Conflict::Ask) {
        if (!life.alive()) return;
        if (next == files.paths.size()) {
            if (!skipped && errors.empty() && files.cut && files.sequence)
                detail::finishFileMove(browser->window()->nativeHandle(), files.sequence);
            refresh();
            if (!errors.empty()) showMessageDialog(browser->window(), {"未能完成以下操作", errors, "确定"});
            return;
        }
        static TaskQueue transfers("file-transfer");
        transfers.post([self = shared_from_this(), policy] {
            if (!self->life.alive()) return;
            const auto source = nativePath(self->files.paths[self->next]).lexically_normal();
            const auto dest = self->target / source.filename();
            std::error_code ec;
            const bool valid = source.is_absolute() && source.has_filename() && source.filename() != ".." &&
                               source.filename() != ".";
            const bool conflict = valid && policy == Conflict::Ask && fs::exists(dest, ec);
            const bool replace = conflict && fs::is_regular_file(source, ec) && fs::is_regular_file(dest, ec) &&
                                 !fs::equivalent(source, dest, ec) && !ec;
            const bool ok = !conflict && valid &&
                            (policy == Conflict::Skip || perform(source, dest, self->files.cut, policy, ec));
            post([self, conflict, replace, policy, ok] {
                if (!self->life.alive()) return;
                if (conflict) {
                    auto* box = new Dialog(self->browser->window(), "同名文件或文件夹");
                    box->setMessage(self->files.paths[self->next] + "\n目标位置已有同名项。");
                    box->addButton("跳过", ButtonVariant::Secondary);
                    box->addButton("保留两者", ButtonVariant::Primary);
                    box->addButton("替换", ButtonVariant::Danger);
                    box->setButtonEnabled(2, replace);
                    box->setDefaultButton(1);
                    box->finished.connect([self](int code) {
                        if (code < 0) {
                            if (self->life.alive()) self->refresh();
                            return;
                        }
                        self->advance(code == 0 ? Conflict::Skip : code == 1 ? Conflict::Keep : Conflict::Replace);
                    });
                    box->open();
                    return;
                }
                if (policy == Conflict::Skip) self->skipped = true;
                if (!ok) self->errors += self->files.paths[self->next] + "\n";
                ++self->next;
                self->advance();
            });
        });
    }
};
} // namespace

void pasteFiles(Widget* browser, const std::string& directory, detail::FileClipboard files,
                std::function<void()> refresh) {
    auto transfer = std::make_shared<Transfer>();
    transfer->files = std::move(files);
    if (transfer->files.paths.empty()) return;
    transfer->browser = browser;
    transfer->life = browser->guard();
    transfer->target = nativePath(directory);
    transfer->refresh = std::move(refresh);
    transfer->advance();
}
} // namespace nui::files
