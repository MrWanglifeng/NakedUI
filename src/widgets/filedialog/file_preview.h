#pragma once
#include "nakedui/core/widget.h"
#include "nakedui/graphics/image.h"
#include "platform/file_dialog_platform.h"
#include <optional>
#include <unordered_map>

namespace nui::files {

void fitImage(Canvas& canvas, const Rect& bounds, const ImageRef& image);
bool isDriveRoot(const std::string& path);
std::string capacityText(uint64_t bytes);
std::string spaceSummary(const detail::DriveSpace& space);
void paintUsage(Canvas& canvas, const Rect& bar, const detail::DriveSpace& space, const Theme& theme,
                bool onAccent = false);

// Each pane owns its cache. A change of directory invalidates outstanding work.
class FileImages : public Trackable {
public:
    ImageRef get(const std::string& path, bool directory, bool thumbnail, bool location = false);
    const detail::DriveSpace* spaceFor(const std::string& root);
    void reset();
    Signal<> ready;

private:
    Guard generation_ = Guard::make();
    std::unordered_map<std::string, ImageRef> images_;
    std::unordered_map<std::string, std::optional<detail::DriveSpace>> spaces_;
};

class Preview final : public Widget {
public:
    explicit Preview(Widget* parent) : Widget(parent) {}
    void showSelection(const std::vector<std::string>& paths);
    Color backgroundColor() const override { return theme().surfaceAlt; }
    void paint(Canvas& canvas) override;

private:
    Guard request_;
    ImageRef image_;
    std::string text_, caption_, info_;
};

} // namespace nui::files
