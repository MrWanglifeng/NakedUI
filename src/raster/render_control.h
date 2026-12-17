#pragma once

namespace nui {

struct RenderControl {
    const void* context = nullptr;
    bool (*shouldStop)(const void*) noexcept = nullptr;
};

inline thread_local RenderControl g_renderControl{};

class ScopedRenderControl {
public:
    explicit ScopedRenderControl(RenderControl control) noexcept
        : previous_(g_renderControl) {
        g_renderControl = control;
    }

    ~ScopedRenderControl() noexcept { g_renderControl = previous_; }

    ScopedRenderControl(const ScopedRenderControl&) = delete;
    ScopedRenderControl& operator=(const ScopedRenderControl&) = delete;

private:
    RenderControl previous_;
};

inline bool renderStopRequested() noexcept {
    const RenderControl control = g_renderControl;
    return control.shouldStop != nullptr && control.shouldStop(control.context);
}

inline RenderControl currentRenderControl() noexcept { return g_renderControl; }

} // namespace nui
