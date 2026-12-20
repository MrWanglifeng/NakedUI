#pragma once
#include "platform/platform_window.h"
#include <cstdint>

namespace nui::android {
struct AndroidWindow final : detail::WindowImpl {
    explicit AndroidWindow(Window* w);
    std::int64_t id = 0;
    float scale = 1;
    bool visible = false, attached = false, dirty = true, frameless = true;
    Point origin;
    Size size;
    void show() override { visible = true; invalidate(); }
    void hide() override { visible = false; }
    void close() override { hide(); }
    bool quitOnLastWindowClosed() const override { return false; }
    void invalidate() override;
    void invalidateRect(const Rect&) override { invalidate(); }
    void* nativeHandle() const override { return const_cast<AndroidWindow*>(this); }
    double scaleFactor() const override { return scale; }
    void setScaleFactor(float value) override { scale = value; }
    Point screenPosition() const override { return origin; }
    Rect frameGeometry() const override { return Rect(origin.x, origin.y, size.w, size.h); }
    bool isMinimized() const override { return !visible || !attached; }
    bool isFrameless() const override { return frameless; }
    void setFrameless(bool on) override { frameless = on; }
    // 视图的几何和系统装饰始终由 Android 父布局决定。
    void setClientSize(const Size&) override {}
    void setFrame(const Rect&) override {}
    void setTitle(const std::string&) override {}
    void centerOnScreen() override {}
    void startSystemMove() override {}
    void toggleMaximize() override {}
    bool isMaximized() const override { return false; }
    void minimize() override {}
    void setCaptionButtonRects(const Rect&, const Rect&, const Rect&) override {}
    bool systemHandlesCaptionButtons() const override { return false; }
};

void configureScreen(int width, int height, float scale, float hz, std::string files);
bool tick(double dt);
void runTimer(int id);
void postFrame();
void wake();
void scheduleTimer(int id, int delay);
std::string readClipboard();
void writeClipboard(const std::string& text);
}
