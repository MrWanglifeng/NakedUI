#include "nakedui/widgets/dateedit.h"
#include "nakedui/core/language.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/popup_window.h"
#include "nakedui/widgets/timefield.h"
#include "motion_util.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace nui {
namespace {
class DateField final : public LineEdit {
public:
    explicit DateField(DateEdit* owner) : LineEdit(owner), owner_(owner) {}
    bool keyPressEvent(KeyEvent& event) override {
        if (!isEnabled() || isComposing()) return LineEdit::keyPressEvent(event);
        if (event.key() == Key_F4 || (event.key() == Key_Down && event.modifiers() == AltModifier)) {
            event.accept();
            owner_->openCalendar();
            return true;
        }
        if (event.key() == Key_Escape) {
            event.accept();
            owner_->cancel();
            return true;
        }
        return LineEdit::keyPressEvent(event);
    }
    void focusOutEvent() override {
        const auto life = guard();
        LineEdit::focusOutEvent();
        if (life.alive() && isEnabled() && !owner_->isCalendarOpen() && text() != owner_->text()) owner_->commit();
    }
private:
    DateEdit* owner_;
};

class CalendarButton final : public Button {
public:
    explicit CalendarButton(Widget* parent) : Button("", parent) {}
    void paint(Canvas& canvas) override {
        Button::paint(canvas);
        const auto color = isEnabled() ? theme().textPrimary : theme().textDisabled;
        const int x = width() / 2, y = height() / 2;
        const int half = std::min({dp(7), x - dp(2), y - dp(3)});
        if (half < 3) return;
        const int pen = std::max(1, dp(1));
        canvas.strokeRoundRect(Rect(x - half, y - half + pen, half * 2, half * 2 - pen), dp(2), color, pen);
        canvas.drawLine(Point(x - half, y - half / 4), Point(x + half, y - half / 4), color, pen);
        for (int k : {-1, 1}) {
            const int px = x + k * half / 2;
            canvas.drawLine(Point(px, y - half - pen), Point(px, y - half / 2), color, pen);
        }
    }
};

// 时分秒滚动列已提成公开组件（nakedui/widgets/timefield.h 的 TimeWheel），
// 这里不再留一份私有实现，避免两套滚动手感越走越偏。

// 日期 + 时分秒复合面板：上面是日历（关掉自己的底板），下面是三列滚动时间。
// 外层统一画一次底板/边框/分隔线，圆角与浮层卡片同口径，四角不会再露出直角。
class DateTimePanel final : public Widget {
public:
    explicit DateTimePanel(Calendar* cal) : Widget(cal->parent()), cal_(cal) {
        cal_->setParent(this);
        cal_->setSurfaceVisible(false);
        hour_ = new TimeWheel(24, this);
        minute_ = new TimeWheel(60, this);
        second_ = new TimeWheel(60, this);
        for (TimeWheel* w : {hour_, minute_, second_}) w->changed.connect([this](int) { update(); });
        layoutChildren();
    }
    Calendar* calendar() const { return cal_; }
    DateTime value() const {
        DateTime v;
        v.date = cal_->date();
        v.hour = hour_->value();
        v.minute = minute_->value();
        v.second = second_->value();
        return v;
    }
    void setValue(const DateTime& v) {
        hour_->setValue(v.hour);
        minute_->setValue(v.minute);
        second_->setValue(v.second);
    }
    Size sizeHint() const override {
        const Size c = cal_->sizeHint();
        return {c.w, c.h + timeRowH()};
    }
    Size minimumSizeHint() const override {
        const Size c = cal_->minimumSizeHint();
        return {c.w, c.h + timeRowH()};
    }
    void setGeometry(const Rect& r) override {
        Widget::setGeometry(r);
        layoutChildren();
    }
    void resizeEvent(const Size&) override { layoutChildren(); }
    int overlayCornerRadius() const override { return cal_->overlayCornerRadius(); }
    void overlayClosing() override { cal_->overlayClosing(); }
    void paint(Canvas& c) override {
        const auto& t = theme();
        const int radius = overlayCornerRadius();
        c.fillRoundRect(rect(), radius, c.deriveSurfaceFill(t.surface));
        c.strokeRoundRect(rect(), radius, t.border);
        const int sepY = std::max(0, height() - timeRowH());
        c.fillRect(Rect(dp(12), sepY, std::max(0, width() - dp(24)), std::max(1, dp(1))), t.border);
        // 两个冒号画在两列之间的空隙里
        const int wheelW = dp(40), gap = dp(18);
        const int total = wheelW * 3 + gap * 2;
        const int x0 = (width() - total) / 2;
        const int cy = sepY + timeRowH() / 2;
        c.setFont(FontSpec{t.fontFamily, t.fontNormal, true, false});
        for (int k = 1; k <= 2; ++k) {
            const int cx = x0 + k * wheelW + (k - 1) * gap + gap / 2;
            c.drawText(Rect(cx - dp(6), cy - dp(10), dp(12), dp(20)), ":", t.textSecondary,
                       AlignHCenter | AlignVCenter);
        }
    }

private:
    int timeRowH() const { return dp(88); }
    void layoutChildren() {
        const int h = timeRowH();
        cal_->setGeometry(Rect(0, 0, width(), std::max(0, height() - h)));
        const int rowH = h - dp(14);
        const int rowTop = std::max(0, height() - h) + dp(7);
        const int wheelW = dp(40), gap = dp(18);
        const int total = wheelW * 3 + gap * 2;
        int x = (width() - total) / 2;
        for (TimeWheel* w : {hour_, minute_, second_}) {
            w->setGeometry(Rect(x, rowTop, wheelW, rowH));
            x += wheelW + gap;
        }
    }
    Calendar* cal_;
    TimeWheel* hour_ = nullptr;
    TimeWheel* minute_ = nullptr;
    TimeWheel* second_ = nullptr;
};
} // namespace

DateEdit::DateEdit(Widget* parent) : DateEdit(false, parent) {}

DateEdit::DateEdit(bool time, Widget* parent) : Widget(parent), includeTime_(time) {
    min_ = {{1, 1, 1}};
    max_ = time ? DateTime{{9999, 12, 31}, 23, 59, 59} : DateTime{{9999, 12, 31}};
    value_ = {Date::today()};
    if (!value_.isValid()) value_ = min_;
    input_ = new DateField(this);
    auto* button = new CalendarButton(this);
    button_ = button;
    bindLanguage(*this, [this] {
        button_->setAccessibleLabel(tr("calendar.open"));
        button_->setToolTip(tr("calendar.open"));
        input_->setAccessibleLabel(tr(includeTime_ ? "table.datetime" : "table.date"));
    });
    input_->setText(text());
    input_->returnPressed.connect([this] { commit(); });
    button->clicked.connect([this] { isCalendarOpen() ? closeCalendar() : openCalendar(); });
}

DateEdit::~DateEdit() {
    auto* popup = calendar();
    Widget* content = popupContent_ ? popupContent_ : popup;
    calendar_ = nullptr;
    popupContent_ = nullptr;
    if (hostLife_.alive()) popupHost_->dismiss();
    else if (content && ownerLife_.alive()) popupOwner_->closeOverlay(content);
}

std::string DateEdit::text() const { return includeTime_ ? value_.toString() : value_.date.toString(); }

bool DateEdit::parseInput(DateTime& parsed) const {
    parsed = {};
    const auto& raw = input_->text();
    const bool valid = includeTime_ ? DateTime::parse(raw, parsed) : Date::parse(raw, parsed.date);
    return valid && parsed >= min_ && parsed <= max_;
}

bool DateEdit::normalizedValue(std::string& normalized) const {
    DateTime parsed;
    if (!parseInput(parsed)) return false;
    normalized = includeTime_ ? parsed.toString() : parsed.date.toString();
    return true;
}

bool DateEdit::apply(DateTime next) {
    if (!next.isValid() || next < min_ || next > max_) return false;
    const auto old = value_;
    const auto life = guard();
    value_ = next;
    input_->setText(text());
    if (life.alive() && old.date != next.date) dateChanged.emit(next.date);
    if (life.alive() && old != next && value_ == next) dateTimeChanged.emit(next);
    return true;
}

bool DateEdit::setLimits(DateTime minimum, DateTime maximum) {
    if (!minimum.isValid() || !maximum.isValid() || minimum > maximum) return false;
    min_ = minimum;
    max_ = maximum;
    if (auto* popup = calendar()) popup->setDateRange(min_.date, max_.date);
    return apply(std::clamp(value_, min_, max_));
}

bool DateEdit::setDateRange(Date min, Date max) {
    return setLimits({min}, includeTime_ ? DateTime{max, 23, 59, 59} : DateTime{max});
}

bool DateEdit::setDate(Date day) {
    auto next = value_;
    next.date = day;
    return apply(next);
}

bool DateEdit::commit() {
    if (!isEnabled()) return false;
    DateTime next;
    if (!parseInput(next)) {
        inputRejected.emit();
        return false;
    }
    const auto life = guard();
    if (!apply(next)) return false;
    if (life.alive()) editingFinished.emit();
    return true;
}

void DateEdit::cancel() {
    if (isCalendarOpen()) { closeCalendar(); return; }
    input_->setText(text());
}

void DateEdit::popupClosed(Calendar* popup) {
    if (popup != calendar_) return;
    calendar_ = nullptr;
    popupContent_ = nullptr;
    popupHost_ = nullptr;
    popupOwner_ = nullptr;
    calendarLife_ = hostLife_ = ownerLife_ = {};
    if (isEnabled() && isVisible() && window()) input_->setFocus();
}

void DateEdit::openCalendar() {
    auto* owner = window();
    if (!isEnabled() || !isVisible() || !owner || isCalendarOpen()) return;
    DateTime draft;
    if (!parseInput(draft)) draft = value_;
    auto* panel = new Calendar;
    panel->setDateRange(min_.date, max_.date);
    panel->setDate(draft.date);
    calendar_ = panel;
    calendarLife_ = panel->guard();
    ownerLife_ = owner->guard();
    popupOwner_ = owner;
    // 带时间的编辑框：日历外面再套一层复合面板，底部挂三列时分秒滚动选择。
    DateTimePanel* time = nullptr;
    Widget* content = panel;
    if (includeTime_) {
        time = new DateTimePanel(panel);
        time->setValue(draft);
        content = time;
    }
    popupContent_ = content;
    panel->activated.connect(guard(), [this, panel, time, draft](Date day, Date) mutable {
        if (calendar() != panel) return;
        draft.date = day;
        if (time) {
            const DateTime picked = time->value();
            draft.hour = picked.hour;
            draft.minute = picked.minute;
            draft.second = picked.second;
        }
        const auto life = guard();
        closeCalendar();
        if (life.expired()) return;
        if (!apply(draft)) { inputRejected.emit(); return; }
        if (life.alive()) editingFinished.emit();
    });
    panel->canceled.connect(guard(), [this] { closeCalendar(); });
    panel->dismissed.connect(guard(), [this, panel] { popupClosed(panel); });
    const Rect anchor(0, 0, std::max(1, width()), std::max(1, height()));
    if (owner->usesTopLevelPopups()) {
        auto* host = createTopLevelPanel(owner, content, this, anchor, Placement::Below, 4, 8);
        if (!host) {
            popupClosed(panel);
            delete content;
            return;
        }
        popupHost_ = host;
        hostLife_ = host->guard();
        host->dismissed.connect(guard(), [this, panel] { popupClosed(panel); });
        host->show();
    } else {
        const auto place = [owner, content](const Rect& rect) {
            const auto sz = content->sizeHint();
            const auto pos = placeOverlay(rect, sz, Size(owner->width(), owner->height()), Placement::Below, content->dp(4)).pos;
            content->setGeometry(Rect(pos.x, pos.y, sz.w, sz.h));
        };
        place(windowRect());
        owner->addOverlay(content, Window::OverlayPolicy::DismissOnOutsideClick);
        owner->trackOverlayAnchor(content, this, anchor, place);
    }
    panel->setFocus();
}

void DateEdit::closeCalendar() {
    auto* panel = calendar();
    if (!panel) return;
    Widget* content = popupContent_ ? popupContent_ : panel;
    if (hostLife_.alive()) popupHost_->dismiss();
    else if (ownerLife_.alive()) popupOwner_->closeOverlay(content);
    else popupClosed(panel);
}

void DateEdit::setEnabled(bool on) {
    Widget::setEnabled(on);
    if (!on) closeCalendar();
}

void DateEdit::setVisible(bool on) {
    Widget::setVisible(on);
    if (!on) closeCalendar();
}

void DateEdit::resizeEvent(const Size&) {
    const int buttonWidth = std::min(width(), dp(32));
    const int fieldWidth = std::max(0, width() - buttonWidth - dp(3));
    input_->setGeometry(Rect(0, 0, fieldWidth, height()));
    button_->setGeometry(Rect(width() - buttonWidth, 0, buttonWidth, height()));
}

Size DateEdit::minimumSizeHint() const { return {dp(includeTime_ ? 196 : 141), dp(26)}; }
Size DateEdit::sizeHint() const { return {dp(includeTime_ ? 218 : 162), dp(theme().controlHeight)}; }
} // namespace nui
