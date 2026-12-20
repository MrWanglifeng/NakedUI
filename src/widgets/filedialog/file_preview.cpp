#include "file_preview.h"
#include "file_navigation.h"
#include "nakedui/concurrency/task_queue.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/data/file.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/image_codec.h"
#include "nakedui/platform/shell_icon.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>

namespace nui::files {
namespace {
std::string extension(const std::string& path) {
    auto ext = file::extension(path);
    if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
    for (char& ch : ext)
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return ext;
}

bool imageType(const std::string& ext) {
    static const std::set<std::string> types{"png", "bmp", "jpg", "jpeg", "webp", "gif", "tif", "tiff", "ico"};
    return types.contains(ext);
}

ImageRef decode(const std::string& path, int side) {
    std::ifstream in(nativePath(path), std::ios::binary | std::ios::ate);
    auto n = in.tellg();
    if (n <= 0 || n > 32 * 1024 * 1024) return {};
    std::vector<uint8_t> data(static_cast<size_t>(n));
    if (!in.seekg(0).read(reinterpret_cast<char*>(data.data()), n)) return {};
    DecodeOptions opt;
    opt.targetWidth = opt.targetHeight = side;
    opt.maxPixels = 32u * 1024 * 1024;
    return decodeImage(data.data(), data.size(), opt);
}

std::string sampleText(const std::string& path) {
    static const std::set<std::string> types{"txt",  "md",    "log", "ini",  "json", "xml", "csv",  "cpp",  "c",
                                             "h",    "hpp",   "py",  "js",   "ts",   "css", "html", "yaml", "yml",
                                             "toml", "cmake", "rs",  "java", "qml",  "pro", "sql",  "svg"};
    if (!types.contains(extension(path))) return {};
    std::ifstream input(nativePath(path), std::ios::binary);
    std::string text(4096, 0);
    input.read(text.data(), text.size());
    text.resize(input.gcount());
    if (text.find('\0') != std::string::npos) return {};
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
    if (input.good()) {
        size_t end = text.size();
        while (end && (text[end - 1] & 0xc0) == 0x80) --end;
        if (end && (text[end - 1] & 0x80)) text.resize(end - 1);
        text += "…";
    }
    std::erase(text, '\r');
    return text;
}
} // namespace

void fitImage(Canvas& canvas, const Rect& bounds, const ImageRef& image) {
    if (!image || image->empty() || bounds.isEmpty()) return;
    const double factor = std::min({1., double(bounds.w) / image->width, double(bounds.h) / image->height});
    const int w = std::max(1, int(image->width * factor)), h = std::max(1, int(image->height * factor));
    canvas.drawImage(image, Rect(0, 0, image->width, image->height),
                     Rect(bounds.x + (bounds.w - w) / 2, bounds.y + (bounds.h - h) / 2, w, h), 1.f,
                     ImageQuality::Box);
}

bool isDriveRoot(const std::string& path) {
    return path.size() == 3 && path[1] == ':' && (path[2] == '\\' || path[2] == '/');
}

std::string capacityText(uint64_t bytes) {
    constexpr const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB", "EB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024 && unit < 6) {
        value /= 1024;
        ++unit;
    }
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.*f %s", unit && value > 0 && value < 100 ? 1 : 0, value, units[unit]);
    return buf;
}

std::string spaceSummary(const detail::DriveSpace& space) {
    if (!space.total) return "容量不可用";
    return capacityText(space.available) + " 可用，共 " + capacityText(space.total);
}

void paintUsage(Canvas& canvas, const Rect& bar, const detail::DriveSpace& space, const Theme& theme,
                bool onAccent) {
    if (!space.total || bar.isEmpty()) return;
    const double used = 1. - double(space.available) / double(space.total);
    canvas.fillRoundRect(bar, bar.h / 2, theme.borderStrong);
    const int fill = int(bar.w * used + .5);
    const Color color = used >= .9 ? theme.danger : (onAccent ? theme.textOnAccent : theme.accent);
    if (fill > 0) canvas.fillRoundRect(Rect(bar.x, bar.y, fill, bar.h), bar.h / 2, color);
}

const detail::DriveSpace* FileImages::spaceFor(const std::string& root) {
    if (!isDriveRoot(root)) return nullptr;
    auto [it, inserted] = spaces_.try_emplace(root);
    if (inserted) {
        // A disconnected mapped drive must not block local folder enumeration or painting.
        static TaskQueue volumes("file-volume-space");
        volumes.post([this, life = guard(), job = generation_, root] {
            if (!job.alive() || !life.alive()) return;
            auto space = detail::driveSpace(root);
            post([this, life, job, root, space] {
                if (!job.alive() || !life.alive()) return;
                spaces_[root] = space;
                ready.emit();
            });
        });
    }
    return it->second ? &*it->second : nullptr;
}

void FileImages::reset() {
    spaces_.clear();
    generation_.reset();
    generation_ = Guard::make();
    images_.clear();
}

ImageRef FileImages::get(const std::string& path, bool directory, bool thumbnail, bool location) {
    location = location || isDriveRoot(path);
    const auto ext = extension(path);
    const bool photo = !directory && thumbnail && imageType(ext);
    const auto key = location
                         ? (thumbnail ? "location-big:" : "location:") + path
                         : (thumbnail ? "big:" : "small:") + (directory ? std::string("folder")
                                                              : photo || ext == "exe" || ext == "lnk" ? path
                                                                                                      : "." + ext);
    if (auto it = images_.find(key); it != images_.end()) return it->second;
    images_.emplace(key, ImageRef{});
    static TaskQueue icons("file-icons");
    static TaskQueue photos("file-thumbnails");
    (photo ? photos : icons)
        .post([this, life = guard(), job = generation_, path, ext, directory, thumbnail, photo, key, location] {
            if (!job.alive() || !life.alive()) return;
            auto size = thumbnail ? ShellIconSize::ExtraLarge : ShellIconSize::Small;
            ImageRef img;
            if (location) {
                if (path == computer)
                    img = shellIconDrive(size);
                else if (!remote(path) && path != network)
                    img = shellIconForPath(path, size);
            }
            if (photo) img = decode(path, 144);
            if (!img)
                img = directory                        ? shellIconFolder(size)
                      : (ext == "exe" || ext == "lnk") ? shellIconForPath(path, size)
                                                       : shellIconForExtension(ext, size);
            post([this, life, job, key, img] {
                if (!life.alive() || !job.alive()) return;
                if (images_.size() > 384) {
                    for (auto it = images_.begin(); it != images_.end() && images_.size() > 320;) {
                        if (it->second && it->first != key)
                            it = images_.erase(it);
                        else
                            ++it;
                    }
                }
                images_[key] = img;
                ready.emit();
            });
        });
    return {};
}

void Preview::showSelection(const std::vector<std::string>& paths) {
    request_.reset();
    image_.reset();
    text_.clear();
    info_.clear();
    caption_ = paths.empty() ? "选择文件以预览" : "已选择 " + std::to_string(paths.size()) + " 项";
    update();
    if (!isVisible() || paths.size() != 1 || virtualLocation(paths.front())) return;
    request_ = Guard::make();
    const auto path = paths.front();
    caption_ = isDriveRoot(path) ? path : file::fileName(path);
    info_ = "正在读取…";
    static TaskQueue preview("file-preview");
    preview.postUnique(reinterpret_cast<uintptr_t>(this), [this, life = guard(), job = request_, path] {
        if (!job.alive() || !life.alive()) return;
        const bool dir = file::isDirectory(path);
        const auto ext = extension(path);
        ImageRef img;
        std::string text,
            info = dir ? "文件夹"
                       : (ext.empty() ? "文件" : ext) + " · " + std::to_string(file::fileSize(path)) + " 字节";
        if (isDriveRoot(path)) {
            info = spaceSummary(detail::driveSpace(path));
            img = shellIconForPath(path, ShellIconSize::ExtraLarge);
        } else if (!dir && file::isFile(path)) {
            if (imageType(ext))
                img = decode(path, 1024);
            else
                text = sampleText(path);
        }
        if (!img && text.empty())
            img = dir ? shellIconFolder() : shellIconForExtension(ext, ShellIconSize::ExtraLarge);
        post([this, life, job, img, text = std::move(text), info] {
            if (!life.alive() || !job.alive()) return;
            image_ = img;
            text_ = text;
            info_ = info;
            update();
        });
    });
}

void Preview::paint(Canvas& canvas) {
    const auto& t = theme();
    // 预览区保持直角，与文件区域、分割条直接拼合，不再切圆角。
    canvas.fillRect(rect(), t.surfaceAlt);
    FontSpec font;
    font.family = t.fontFamily;
    font.pointSize = t.fontNormal;
    canvas.setFont(font);
    const int pad = dp(10), h = dp(24);
    const Rect content(pad, pad, width() - pad * 2, height() - pad * 2 - h * 2);
    if (!content.isEmpty()) {
        fitImage(canvas, content, image_);
        if (!text_.empty())
            canvas.drawText(content, text_, t.textPrimary, AlignTop | AlignLeft | TextWordWrap | TextClip);
    }
    canvas.drawText(Rect(pad, content.bottom(), content.w, h), caption_, t.textPrimary,
                    AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
    canvas.drawText(Rect(pad, content.bottom() + h, content.w, h), info_, t.textSecondary,
                    AlignHCenter | AlignVCenter | TextEllipsis | TextClip);
}
} // namespace nui::files
