#include "nakedui/widgets/calendar.h"
#include "nakedui/core/language.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "motion_util.h"
#include "nakedui/theme/theme.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace nui {
namespace {
constexpr int navigationSteps[] = {-12, -1, 1, 12};

int dayKey(Date d) { return d.isValid() ? d.year * 10000 + d.month * 100 + d.day : 0; }

int digits(std::string_view text) {
    int n = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return -1;
        n = 10 * n + c - '0';
    }
    return n;
}

std::chrono::sys_days serial(Date d) {
    return std::chrono::year(d.year) / d.month / d.day;
}

Date fromSerial(std::chrono::sys_days days) {
    const std::chrono::year_month_day date(days);
    return {int(date.year()), int(unsigned(date.month())), int(unsigned(date.day()))};
}
} // namespace

bool Date::isValid() const { return day > 0 && day <= daysInMonth(); }

int Date::daysInMonth() const {
    if (year < 1 || year > 9999 || month < 1 || month > 12) return 0;
    const auto last = std::chrono::year(year) / month / std::chrono::last;
    return int(unsigned(last.day()));
}

int Date::weekday() const {
    return isValid() ? static_cast<int>(std::chrono::weekday(serial(*this)).iso_encoding()) - 1 : -1;
}

Date Date::addDays(int offset) const {
    if (!isValid()) return {};
    const auto result = serial(*this) + std::chrono::days(offset);
    if (result < serial({1, 1, 1}) || result > serial({9999, 12, 31})) return {};
    return fromSerial(result);
}

Date Date::addMonths(int offset) const {
    if (!isValid()) return {};
    const auto index = (year - 1) * 12 + month - 1 + std::int64_t(offset);
    if (index < 0 || index >= 9999 * 12) return {};
    Date result{int(index / 12) + 1, int(index % 12) + 1, day};
    result.day = std::min(day, result.daysInMonth());
    return result;
}

Date Date::today() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &now) != 0) return {};
#else
    if (!localtime_r(&now, &local)) return {};
#endif
    return {1900 + local.tm_year, local.tm_mon + 1, local.tm_mday};
}

std::string Date::toString() const {
    if (!isValid()) return {};
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", year, month, day);
    return buf;
}

bool Date::parse(std::string_view iso, Date& result) {
    if (iso.size() != 10 || iso[4] != '-' || iso[7] != '-') return false;
    Date parsed{digits(iso.substr(0, 4)), digits(iso.substr(5, 2)), digits(iso.substr(8, 2))};
    if (!parsed.isValid()) return false;
    result = parsed;
    return true;
}

bool DateTime::isValid() const {
    return date.isValid() && hour >= 0 && hour < 24 && minute >= 0 && minute < 60 && second >= 0 && second < 60;
}

std::string DateTime::toString() const {
    if (!isValid()) return {};
    char time[32];
    std::snprintf(time, sizeof time, " %02d:%02d:%02d", hour, minute, second);
    return date.toString() + time;
}

bool DateTime::parse(std::string_view iso, DateTime& result) {
    DateTime parsed;
    if (iso.size() != 19 || (iso[10] != ' ' && iso[10] != 'T') || iso[13] != ':' || iso[16] != ':' ||
        !Date::parse(iso.substr(0, 10), parsed.date)) return false;
    parsed.hour = digits(iso.substr(11, 2));
    parsed.minute = digits(iso.substr(14, 2));
    parsed.second = digits(iso.substr(17, 2));
    if (!parsed.isValid()) return false;
    result = parsed;
    return true;
}

Calendar::Calendar(Widget* parent) : Widget(parent) {
    cursor_ = Date::today();
    if (!cursor_.isValid()) cursor_ = {2000, 1, 1};
    start_ = end_ = cursor_;
    bindLanguage(*this, [this] { setAccessibleLabel(tr("calendar.open")); update(); });
}

void Calendar::setSelectionMode(SelectionMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    anchor_ = {};
    if (mode == SelectionMode::Single) setDate(start_);
    update();
}

bool Calendar::allowed(Date d) const { return d.isValid() && d >= min_ && d <= max_; }

bool Calendar::setDateRange(Date minimum, Date maximum) {
    if (!minimum.isValid() || !maximum.isValid() || minimum > maximum) return false;
    min_ = minimum;
    max_ = maximum;
    return selectRange(std::clamp(start_, min_, max_), std::clamp(end_, min_, max_));
}

bool Calendar::selectRange(Date first, Date last) {
    if (!allowed(first) || !allowed(last) || (mode_ == SelectionMode::Single && first != last)) return false;
    cursor_ = last;
    if (first > last) std::swap(first, last);
    anchor_ = {};
    const bool changed = start_ != first || end_ != last;
    start_ = first;
    end_ = last;
    update();
    if (changed) selectionChanged.emit(start_, end_);
    return true;
}

bool Calendar::setCursorDate(Date date) {
    if (!allowed(date)) return false;
    cursor_ = date;
    update();
    return true;
}

void Calendar::choose(Date date) {
    if (!allowed(date)) return;
    if (mode_ == SelectionMode::Range && !awaitingEnd()) {
        anchor_ = cursor_ = date;
        update();
        return;
    }
    const auto life = guard();
    if (selectRange(awaitingEnd() ? anchor_ : date, date) && life.alive()) activated.emit(start_, end_);
}

Date Calendar::pageTarget(int months) const {
    const Date target = cursor_.addMonths(months);
    if (!target.isValid()) return {};
    // 目标月份只有部分日期可选时落到最近可选日，整月越界则禁用。
    const Date bounded = std::clamp(target, min_, max_);
    if (bounded.year != target.year || bounded.month != target.month) return {};
    return bounded;
}

void Calendar::page(int months) {
    const Date target = pageTarget(months);
    if (!target.isValid()) return;
    hover_ = {};
    setCursorDate(target);
}

Size Calendar::sizeHint() const { return {dp(292), dp(270)}; }
Size Calendar::minimumSizeHint() const { return {dp(232), dp(218)}; }

Rect Calendar::arrow(int months) const {
    const int pad = dp(8), side = std::clamp((width() - 2 * pad) / 4, 0, dp(28));
    const int inset = pad + (std::abs(months) == 1 ? side : 0);
    return {months > 0 ? width() - inset - side : inset, pad, side, dp(28)};
}

int Calendar::navigationAt(Point local) const {
    for (int months : navigationSteps)
        if (arrow(months).contains(local)) return months;
    return 0;
}

Rect Calendar::cell(int slot) const {
    const int pad = dp(8), top = dp(66);
    const int w = std::max(0, width() - 2 * pad), h = std::max(0, height() - top - pad);
    const int row = slot / 7, col = slot % 7;
    const int x = pad + col * w / 7, y = top + row * h / 6;
    return {x, y, pad + (col + 1) * w / 7 - x, top + (row + 1) * h / 6 - y};
}

Date Calendar::dayAtSlot(int slot) const {
    const Date first{cursor_.year, cursor_.month, 1};
    return first.addDays(slot - first.weekday());
}

Date Calendar::dateAt(Point p) const {
    for (int i = 0; i < 42; ++i) if (cell(i).contains(p)) return dayAtSlot(i);
    return {};
}

Rect Calendar::dayRect(Date d) const {
    if (!d.isValid()) return {};
    const Date first{cursor_.year, cursor_.month, 1};
    const int slot = static_cast<int>((serial(d) - serial(first)).count()) + first.weekday();
    return slot >= 0 && slot < 42 ? cell(slot) : Rect{};
}

bool Calendar::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    setFocus();
    e.accept();
    if (const int months = navigationAt(e.pos())) {
        anim::stopTransition(this, &press01_);
        pressedMonths_ = months;
        press01_ = 1.f;
        hoverFade_.move(this, months, {theme().motionFastMs, ease::outCubic()});
        update();
        page(months);
    }
    else choose(dateAt(e.pos()));
    return true;
}

bool Calendar::mouseReleaseEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    mouseCaptureLostEvent();
    e.accept();
    return true;
}

bool Calendar::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const int months = navigationAt(e.pos());
    const auto d = months ? Date{} : dateAt(e.pos());
    if (d != hover_) { hover_ = d; update(); }
    hoverFade_.move(this, months ? months : dayKey(d), {theme().motionFastMs, ease::outCubic()});
    return true;
}

void Calendar::mouseCaptureLostEvent() {
    detail::animate01(this, press01_, false, {theme().motionFastMs, ease::outCubic()});
    update();
}

void Calendar::leaveEvent() {
    hover_ = {};
    hoverFade_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
    mouseCaptureLostEvent();
}

bool Calendar::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    Date next = cursor_;
    switch (e.key()) {
    case Key_Left: next = cursor_.addDays(-1); break;
    case Key_Right: next = cursor_.addDays(1); break;
    case Key_Up: next = cursor_.addDays(-7); break;
    case Key_Down: next = cursor_.addDays(7); break;
    case Key_PageUp: case Key_PageDown:
        page((e.key() == Key_PageUp ? -1 : 1) * ((e.modifiers() & ControlModifier) ? 12 : 1));
        e.accept();
        return true;
    case Key_Home: next.day = 1; break;
    case Key_End: next.day = cursor_.daysInMonth(); break;
    case Key_Return: case Key_Space: e.accept(); choose(cursor_); return true;
    case Key_Escape:
        anchor_ = {};
        cursor_ = start_;
        update();
        e.accept();
        canceled.emit();
        return true;
    default: return false;
    }
    if (next.isValid()) setCursorDate(std::clamp(next, min_, max_));
    e.accept();
    return true;
}

void Calendar::overlayClosing() { dismissed.emit(); }

void Calendar::paint(Canvas& c) {
    const auto& t = theme();
    const int radius = dp(7);
    c.fillRoundRect(rect(), radius, c.deriveSurfaceFill(t.surface));
    c.strokeRoundRect(rect(), radius, t.border);
    const bool enabled = isEnabled();
    const auto ink = enabled ? t.textPrimary : t.textDisabled;
    const auto first = arrow(-1), last = arrow(1);
    const auto month = cursor_.month < 10 ? "0" + std::to_string(cursor_.month) : std::to_string(cursor_.month);
    c.setFont(FontSpec{t.fontFamily, t.fontNormal, true, false});
    c.drawText(Rect(first.right(), first.y, std::max(0, last.x - first.right()), first.h),
               tr("calendar.title", {std::to_string(cursor_.year), month}), ink, AlignHCenter | AlignVCenter);
    for (int months : navigationSteps) {
        const auto button = arrow(months);
        const int x = button.x + button.w / 2, y = button.y + button.h / 2;
        const bool canPage = enabled && pageTarget(months).isValid();
        const float hover = hoverFade_.level(months);
        const float press = pressedMonths_ == months ? press01_ : 0.f;
        if (canPage && (hover > 0 || press > 0))
            c.fillRoundRect(button, dp(5), t.accent.withAlpha(static_cast<int>(44 * hover + 78 * press)));
        const auto icon = months < 0 ? IconId::ChevronLeft : IconId::ChevronRight;
        const int size = dp(14), offset = std::abs(months) == 12 ? dp(3) : 0;
        if (const PathRef glyph = iconGeometry(icon, size, 2.f)) {
            const auto color = canPage ? detail::mix01(ink, t.accent, hover) : t.textDisabled;
            c.fillPath(glyph, Point(x - size / 2 - offset, y - size / 2), color);
            if (offset) c.fillPath(glyph, Point(x - size / 2 + offset, y - size / 2), color);
        }
    }
    c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
    for (int i = 0; i < 7; ++i) {
        const auto day = cell(i);
        c.drawText(Rect(day.x, dp(40), day.w, dp(24)), tr("calendar.week" + std::to_string(i)),
                   t.textSecondary, AlignHCenter | AlignVCenter);
    }
    c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
    const auto today = Date::today();
    const Date preview = allowed(hover_) ? hover_ : cursor_;
    const Date from = awaitingEnd() ? std::min(anchor_, preview) : start_;
    const Date to = awaitingEnd() ? std::max(anchor_, preview) : end_;
    for (int i = 0; i < 42; ++i) {
        const auto d = dayAtSlot(i);
        if (!d.isValid()) continue;
        const auto r = cell(i).adjusted(1, 1, -1, -1);
        if (r.isEmpty()) continue;
        const bool endpoint = enabled && (d == from || d == to);
        const bool available = enabled && allowed(d);
        if (endpoint) c.fillRoundRect(r, dp(5), t.accent);
        else if (available && d > from && d < to) c.fillRect(r, t.accent.withAlpha(40));
        else if (const float h = hoverFade_.level(dayKey(d)); available && h > 0)
            c.fillRoundRect(r, dp(5), t.controlHover.withAlpha(static_cast<int>(t.controlHover.a * h)));
        if (available && cursor_ == d && hasFocus()) c.strokeRoundRect(r, dp(5), t.accent, dp(2));
        const auto color = !available ? t.textDisabled : endpoint ? t.textOnAccent :
                           d == today ? t.accent : d.month != cursor_.month ? t.textSecondary : ink;
        c.drawText(r, std::to_string(d.day), color, AlignHCenter | AlignVCenter);
    }
}
} // namespace nui
