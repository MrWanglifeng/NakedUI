#include "nakedui/widgets/dateedit.h"
#include "nakedui/core/language.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/popup_window.h"
#include <algorithm>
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
    calendar_ = nullptr;
    if (hostLife_.alive()) popupHost_->dismiss();
    else if (popup && ownerLife_.alive()) popupOwner_->closeOverlay(popup);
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
    panel->activated.connect(guard(), [this, panel, draft](Date day, Date) mutable {
        if (calendar() != panel) return;
        draft.date = day;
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
        auto* host = createTopLevelPanel(owner, panel, this, anchor, Placement::Below, 4, 8);
        if (!host) {
            popupClosed(panel);
            delete panel;
            return;
        }
        popupHost_ = host;
        hostLife_ = host->guard();
        host->dismissed.connect(guard(), [this, panel] { popupClosed(panel); });
        host->show();
    } else {
        const auto place = [owner, panel](const Rect& rect) {
            const auto sz = panel->sizeHint();
            const auto pos = placeOverlay(rect, sz, Size(owner->width(), owner->height()), Placement::Below, panel->dp(4)).pos;
            panel->setGeometry(Rect(pos.x, pos.y, sz.w, sz.h));
        };
        place(windowRect());
        owner->addOverlay(panel, Window::OverlayPolicy::DismissOnOutsideClick);
        owner->trackOverlayAnchor(panel, this, anchor, place);
    }
    panel->setFocus();
}

void DateEdit::closeCalendar() {
    auto* panel = calendar();
    if (!panel) return;
    if (hostLife_.alive()) popupHost_->dismiss();
    else if (ownerLife_.alive()) popupOwner_->closeOverlay(panel);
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
