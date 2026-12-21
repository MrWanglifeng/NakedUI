#pragma once
#include "nakedui/core/widget.h"

namespace nui {
// 使用窗口的帧调度器。隐藏时保留运行意图，stop() 则清除它。
class LoadingSpinner : public Widget {
public:
    explicit LoadingSpinner(Widget* parent = nullptr);
    void start();
    void stop();
    bool isRunning() const { return running_; }
    bool isAnimated() const override;
    void setVisible(bool visible) override;
    void setEnabled(bool enabled) override;
    bool animate(double dtMs) override;
    void paint(Canvas& c) override;
    Size sizeHint() const override;
private:
    bool running_ = false;
    double elapsed_ = 0;
};
} // namespace nui
