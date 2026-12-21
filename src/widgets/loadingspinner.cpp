#include "nakedui/widgets/loadingspinner.h"
#include "nakedui/core/language.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <cmath>

namespace nui {
namespace {
constexpr int dots = 12;
constexpr double period = 960.0;
}
LoadingSpinner::LoadingSpinner(Widget* parent) : Widget(parent) {
    bindLanguage(*this, [this] { setAccessibleLabel(tr("spinner.loading")); });
}

void LoadingSpinner::start() {
    if (running_) return;
    running_ = true;
    setAnimated(isVisible());
    update();
}

void LoadingSpinner::stop() {
    running_ = false;
    elapsed_ = 0;
    setAnimated(false);
    update();
}

void LoadingSpinner::setVisible(bool visible) {
    Widget::setVisible(visible);
    setAnimated(visible && running_);
}

void LoadingSpinner::setEnabled(bool enabled) {
    Widget::setEnabled(enabled);
    setAnimated(isVisible() && enabled && running_);
}

bool LoadingSpinner::isAnimated() const {
    if (!Widget::isAnimated() || !running_ || !motionEnabled() || !isEnabled()) return false;
    for (auto* w = static_cast<const Widget*>(this); w; w = w->parent())
        if (!w->isVisible()) return false;
    return true;
}

bool LoadingSpinner::animate(double dtMs) {
    if (!isAnimated()) return false;
    const int old = static_cast<int>(elapsed_ * dots / period);
    if (dtMs > 0 && std::isfinite(dtMs)) elapsed_ = std::fmod(elapsed_ + dtMs, period);
    if (static_cast<int>(elapsed_ * dots / period) != old) update();
    return true;
}

Size LoadingSpinner::sizeHint() const { return {dp(28), dp(28)}; }

void LoadingSpinner::paint(Canvas& c) {
    if (!running_) return;
    const int diameter = std::min(width(), height());
    if (diameter <= 0) return;
    const int dot = std::max(1, diameter / 6);
    const double radius = (diameter - dot) * 0.5;
    const int step = static_cast<int>(elapsed_ * dots / period);
    for (int i = 0; i < dots; ++i) {
        const double angle = (step - i) * 6.283185307179586 / dots;
        const int x = static_cast<int>(std::lround((width() - dot) * 0.5 + radius * std::sin(angle)));
        const int y = static_cast<int>(std::lround((height() - dot) * 0.5 - radius * std::cos(angle)));
        c.fillEllipse(Rect(x, y, dot, dot), theme().accent.withAlpha(255 - i * 19));
    }
}
} // namespace nui
