#pragma once

#include "nakedui/anim/anim.h"
#include "nakedui/core/widget.h"
#include "nakedui/theme/style.h"

namespace nui::detail {
// 只保留当前项与上一项。动画绑定到固定地址，快速折返时从当前亮度继续。
template<class Key>
class ItemHover {
public:
    void move(Widget* owner, Key key, const Motion& motion) {
        if (key == active_) return;
        const float resume = level(key);
        if (active_ != Key{}) {
            outgoing_ = active_;
            fade_ = rise_;
            anim::transition(owner, fade_, 0.f, motion.ms, motion.ease);
        } else if (key == outgoing_) {
            outgoing_ = {};
            anim::stopTransition(owner, &fade_);
            fade_ = 0;
        }
        active_ = key;
        rise_ = resume;
        owner->update();
        anim::transition(owner, rise_, key == Key{} ? 0.f : 1.f, motion.ms, motion.ease);
    }
    void clear(Widget* owner) {
        anim::stopTransition(owner, &rise_);
        anim::stopTransition(owner, &fade_);
        active_ = outgoing_ = {};
        rise_ = fade_ = 0;
    }
    float level(Key key) const {
        if (key == Key{}) return 0;
        return key == active_ ? rise_ : key == outgoing_ ? fade_ : 0;
    }
    Key active() const { return active_; }
    Key outgoing() const { return fade_ > 0.f ? outgoing_ : Key{}; }
private:
    Key active_{}, outgoing_{};
    float rise_ = 0, fade_ = 0;
};
} // namespace nui::detail
