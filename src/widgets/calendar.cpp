#include "nakedui/widgets/calendar.h"
#include "nakedui/core/language.h"
#include "nakedui/core/visual.h"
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

// 日历里"悬停"这类很淡的一层底色，主题的快档 motionFastMs(90) 在 32ms 内就到半亮，
// 肉眼读起来等于瞬间变色。这里单独给一档 180ms：看得出渐显，又不会显得拖沓。
constexpr int kHoverFadeMs = 180;
Motion hoverFadeMotion() { return Motion{kHoverFadeMs, ease::outCubic()}; }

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

bool Time::isValid() const {
    return hour >= 0 && hour < 24 && minute >= 0 && minute < 60 && second >= 0 && second < 60;
}

std::string Time::toString() const {
    if (!isValid()) return {};
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", hour, minute, second);
    return buf;
}

bool Time::parse(std::string_view text, Time& result) {
    Time parsed;
    if (text.size() != 8 || text[2] != ':' || text[5] != ':') return false;
    parsed.hour = digits(text.substr(0, 2));
    parsed.minute = digits(text.substr(3, 2));
    parsed.second = digits(text.substr(6, 2));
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
    // 翻页动画：旧月份整页淡出、朝翻页方向滑走，新月份从另一侧滑入。
    // 用 pageFrom_ 记住旧页内容，动画期间两页同时参与绘制，所以不会出现空帧。
    pageFrom_ = cursor_;
    pageDir_ = months > 0 ? 1 : -1;
    anim::stopTransition(this, &page01_);
    page01_ = 0.f;
    setCursorDate(target);
    anim::transition(this, page01_, 1.f, theme().motionNormalMs, ease::outCubic());
}

// 浮层外框圆角跟主题走，并且比内部高亮块/翻页按钮大两档：
// 之前写死 dp(8)，亮色主题默认圆角是 6，面板反而比里面的小块"更圆"，看着不成套。
int Calendar::overlayCornerRadius() const { return theme().radius + dp(2); }

Rect Calendar::titleRect() const {
    const Rect first = arrow(-1), last = arrow(1);
    return {first.right(), first.y, std::max(0, last.x - first.right()), first.h};
}

void Calendar::setYearView(bool on) {
    if (yearView_ == on) return;
    yearView_ = on;
    hover_ = {};
    hoverFade_.clear(this);
    if (on) yearBase_ = (std::max(1, cursor_.year) / 12) * 12;
    anim::transition(this, view01_, on ? 1.f : 0.f, theme().motionNormalMs, ease::outCubic());
    update();
}

void Calendar::chooseYear(int year) {
    if (year < min_.year || year > max_.year) return;
    Date d{year, cursor_.month, 1};
    if (!d.isValid()) return;
    d.day = std::min(cursor_.day, d.daysInMonth());
    cursor_ = std::clamp(d, min_, max_);
    setYearView(false);
    update();
}

int Calendar::yearPageBase() const {
    return yearBase_ > 0 ? yearBase_ : (std::max(1, cursor_.year) / 12) * 12;
}

Rect Calendar::yearCell(int index) const {
    const int pad = dp(8), top = dp(66);
    const int w = std::max(0, width() - 2 * pad), h = std::max(0, height() - top - pad);
    const int cols = 4, rows = 3;
    const int row = index / cols, col = index % cols;
    const int x = pad + col * w / cols, y = top + row * h / rows;
    return {x, y, pad + (col + 1) * w / cols - x, top + (row + 1) * h / rows - y};
}

int Calendar::yearAt(Point p) const {
    for (int i = 0; i < 12; ++i)
        if (yearCell(i).contains(p)) return yearPageBase() + i;
    return 0;
}

void Calendar::pageYears(int pages) {
    if (!pages) return;
    const int base = std::clamp(yearPageBase() + pages * 12, 0, 9999);
    if (base == yearPageBase()) return;
    yearBase_ = base;
    hoverFade_.clear(this);
    update();
}

void Calendar::setCursorYear(int year) {
    const int clamped = std::clamp(year, 1, 9999);
    Date d{clamped, cursor_.month, 1};
    if (!d.isValid()) return;
    d.day = std::min(cursor_.day, d.daysInMonth());
    cursor_ = std::clamp(d, min_, max_);
    if (cursor_.year < yearPageBase() || cursor_.year > yearPageBase() + 11) yearBase_ = (cursor_.year / 12) * 12;
    update();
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
        if (!yearView_) {
            page(months);
        } else if (std::abs(months) == 12) {
            pageYears(months > 0 ? 1 : -1);              // 双箭头 = 翻一页（12 年）
        } else {
            setCursorYear(cursor_.year + (months > 0 ? 1 : -1));   // 单箭头 = 挪一年
        }
        update();
        return true;
    }
    // 点标题：日视图 ⇄ 年视图，转换有动画（旧页滑出淡出、新页滑入淡入）。
    if (titleRect().contains(e.pos())) {
        detail::fadeIn01(this, titlePress_, {theme().motionFastMs, ease::outCubic()});
        setYearView(!yearView_);
        return true;
    }
    if (yearView_) {
        if (const int year = yearAt(e.pos()); year > 0) chooseYear(year);
        return true;
    }
    choose(dateAt(e.pos()));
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
    // 悬停淡入走 180ms（见 hoverFadeMotion）；按下/松开这类即时反馈仍走主题快档。
    const auto motion = hoverFadeMotion();
    const bool overTitle = titleRect().contains(e.pos());
    detail::animate01(this, title01_, overTitle && !yearView_, motion);
    const int months = navigationAt(e.pos());
    const int year = yearView_ && !months && !overTitle ? yearAt(e.pos()) : 0;
    const auto d = (months || overTitle || yearView_) ? Date{} : dateAt(e.pos());
    if (d != hover_) { hover_ = d; update(); }
    // 年视图复用同一份 hover 淡入，用负年份做 key，和日期的 yyyymmdd 不会撞。
    hoverFade_.move(this, months ? months : overTitle ? 0 : yearView_ ? -year : dayKey(d), motion);
    return true;
}

void Calendar::mouseCaptureLostEvent() {
    detail::animate01(this, press01_, false, {theme().motionFastMs, ease::outCubic()});
    detail::animate01(this, titlePress_, false, {theme().motionFastMs, ease::outCubic()});
    update();
}

void Calendar::leaveEvent() {
    hover_ = {};
    const auto motion = hoverFadeMotion();
    detail::animate01(this, title01_, false, motion);
    hoverFade_.move(this, 0, motion);
    mouseCaptureLostEvent();
}

bool Calendar::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    if (yearView_) {
        switch (e.key()) {
        case Key_Left: case Key_Up: setCursorYear(cursor_.year - 1); e.accept(); return true;
        case Key_Right: case Key_Down: setCursorYear(cursor_.year + 1); e.accept(); return true;
        case Key_PageUp: pageYears(-1); e.accept(); return true;
        case Key_PageDown: pageYears(1); e.accept(); return true;
        case Key_Return: case Key_Space: setYearView(false); e.accept(); return true;
        default: break;
        }
    }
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
    // 圆角必须与浮层卡片同口径（PopupWindow 默认 8dp）。以前这里写死 7dp，
    // 卡片 8dp、面板 7dp，亮色主题下卡片白底会在四角露出一圈直角。
    const int radius = overlayCornerRadius();
    c.save();
    if (surface_) {
        c.clipRoundRect(rect(), radius);
        c.fillRoundRect(rect(), radius, c.deriveSurfaceFill(t.surface));
    } else {
        // 作为复合面板（日期 + 时分秒）的一部分时不画自己的底板和边框，
        // 只裁到自己的矩形，避免翻页滑动的格子溢到下面的时间行里。
        c.clipRect(rect());
    }

    const float v = std::clamp(view01_, 0.f, 1.f);
    const int slide = dp(16);
    const bool paging = page01_ < 0.999f && pageFrom_.isValid();
    if (v < 0.999f) {
        // 翻页：旧页朝翻页方向淡出，新页从反方向滑入；两页同时画，不会闪空。
        if (paging) paintDays(c, pageFrom_, 1.f - page01_, -pageDir_ * static_cast<int>(slide * page01_), false);
        paintDays(c, cursor_, paging ? page01_ : 1.f,
                  paging ? pageDir_ * static_cast<int>(slide * (1.f - page01_)) : 0, !paging);
    }
    if (v > 0.001f) paintYears(c, v, static_cast<int>(slide * (1.f - v)));
    c.restore();

    paintHeader(c);
    if (surface_) c.strokeRoundRect(rect(), radius, t.border);
}

void Calendar::setSurfaceVisible(bool on) {
    if (surface_ == on) return;
    surface_ = on;
    update();
}

void Calendar::paintHeader(Canvas& c) {
    const auto& t = theme();
    const bool enabled = isEnabled();
    const auto ink = enabled ? t.textPrimary : t.textDisabled;
    const Rect title = titleRect();
    const float v = std::clamp(view01_, 0.f, 1.f);
    const int slide = dp(16);

    // 标题不再铺 hover 底板：一块比文字宽很多的胶囊压在标题栏上，两侧留白一大一小，
    // 怎么调都显歪。改成"文字自己变色"——hover / 按下时过渡到强调色，位置一个像素都不动。
    const float titleLevel = std::clamp(std::max(title01_, titlePress_), 0.f, 1.f);
    const Color titleInk = enabled ? detail::mix01(ink, t.accent, titleLevel) : ink;

    c.setFont(FontSpec{t.fontFamily, t.fontNormal, true, false});
    if (v < 0.999f) {
        const auto month = cursor_.month < 10 ? "0" + std::to_string(cursor_.month) : std::to_string(cursor_.month);
        const Color col = enabled ? titleInk.withAlpha(static_cast<int>(titleInk.a * (1.f - v))) : titleInk;
        c.drawText(Rect(title.x - static_cast<int>(slide * v), title.y, title.w, title.h),
                   tr("calendar.title", {std::to_string(cursor_.year), month}), col, AlignHCenter | AlignVCenter);
    }
    if (v > 0.001f) {
        const int base = yearPageBase();
        const std::string range = std::to_string(base) + " - " + std::to_string(base + 11);
        const Color col = enabled ? titleInk.withAlpha(static_cast<int>(titleInk.a * v)) : titleInk;
        c.drawText(Rect(title.x + static_cast<int>(slide * (1.f - v)), title.y, title.w, title.h), range, col,
                   AlignHCenter | AlignVCenter);
    }

    for (int months : navigationSteps) {
        const auto button = arrow(months);
        const int x = button.x + button.w / 2, y = button.y + button.h / 2;
        const bool canPage = enabled && (yearView_ || pageTarget(months).isValid());
        const float hover = hoverFade_.level(months);
        const float press = pressedMonths_ == months ? press01_ : 0.f;
        const float level = std::clamp(hover + press * 0.5f, 0.f, 1.f);
        // 圆角跟主题走：以前这里写死 dp(5)，主题换成工业方角也还是圆的，
        // 而且和光晕的圆角不是一个数，视觉上就是"底色一个小圆角、外面套一个大方角"。
        const int buttonRadius = std::min(t.radius, std::min(button.w, button.h) / 2);
        if (canPage && level > 0.001f) {
            // 光晕复用全库统一实现（visual.h 的 paintSurfaceGlow）：只在圆角轮廓外侧铺柔光，
            // 轮廓内不叠色。以前是三层同心圆角矩形手搓，形状/圆角/同心度都和控件对不上。
            if (t.glowEnabled) paintSurfaceGlow(c, button, buttonRadius, t.accent, level);
            c.fillRoundRect(button, buttonRadius, t.accent.withAlpha(static_cast<int>(44 * hover + 78 * press)));
        }
        const auto icon = months < 0 ? IconId::ChevronLeft : IconId::ChevronRight;
        const int size = dp(14), offset = std::abs(months) == 12 ? dp(3) : 0;
        if (const PathRef glyph = iconGeometry(icon, size, 2.f)) {
            // 箭头本身也做淡入：静息略淡，hover 拉到满色
            const Color base = canPage ? detail::mix01(ink, t.accent, hover) : t.textDisabled;
            const auto color = canPage ? base.withAlpha(static_cast<int>(base.a * (0.7f + 0.3f * level))) : base;
            c.fillPath(glyph, Point(x - size / 2 - offset, y - size / 2), color);
            if (offset) c.fillPath(glyph, Point(x - size / 2 + offset, y - size / 2), color);
        }
    }
}

void Calendar::paintDays(Canvas& c, Date pageDate, float alpha, int dx, bool interactive) {
    if (alpha <= 0.001f || !pageDate.isValid()) return;
    const auto& t = theme();
    const bool enabled = isEnabled();
    const auto fade = [alpha](Color col) { return col.withAlpha(static_cast<int>(col.a * alpha)); };
    const auto otherMonth = [](Date d, Date page) { return d.year != page.year || d.month != page.month; };

    c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
    for (int i = 0; i < 7; ++i) {
        const auto day = cell(i);
        c.drawText(Rect(day.x + dx, dp(40), day.w, dp(24)), tr("calendar.week" + std::to_string(i)),
                   fade(t.textSecondary), AlignHCenter | AlignVCenter);
    }

    c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
    const auto today = Date::today();
    const Date first{pageDate.year, pageDate.month, 1};
    const Date preview = allowed(hover_) ? hover_ : cursor_;
    const Date from = awaitingEnd() ? std::min(anchor_, preview) : start_;
    const Date to = awaitingEnd() ? std::max(anchor_, preview) : end_;
    for (int i = 0; i < 42; ++i) {
        const auto d = first.addDays(i - first.weekday());
        if (!d.isValid()) continue;
        const auto cr = cell(i);
        const Rect r(cr.x + dx, cr.y, cr.w, cr.h);
        const Rect chip = r.adjusted(1, 1, -1, -1);
        if (chip.isEmpty()) continue;
        const bool outside = otherMonth(d, pageDate);
        const bool endpoint = enabled && (d == from || d == to);
        const bool available = enabled && allowed(d);
        // 圆角跟主题走，且不超过格子半径的一半——高亮块和圆角是同一个数，
        // 才不会出现"圆角底色里套一个更方的整块"。
        const int chipRadius = std::min(t.radius, chip.h / 2);
        // hover 淡入只作用在当前月份的格子上，别的月份那几格不抢注意力
        const float h = interactive && !outside ? hoverFade_.level(dayKey(d)) : 0.f;
        if (endpoint) c.fillRoundRect(chip, chipRadius, fade(t.accent));
        else if (interactive && available && d > from && d < to) c.fillRect(chip, fade(t.accent.withAlpha(40)));
        else if (available && h > 0) {
            // hover 光晕：和翻页按钮同一份实现，只在圆角外侧铺一层很淡的强调色柔光，
            // 让"鼠标停在这一格"有边界感，而不是只有一块浅浅的底色。
            if (t.glowEnabled) paintSurfaceGlow(c, chip, chipRadius, t.accent, h * 0.55f);
            c.fillRoundRect(chip, chipRadius, fade(t.controlHover.withAlpha(static_cast<int>(t.controlHover.a * h))));
        }
        if (interactive && available && cursor_ == d && hasFocus()) c.strokeRoundRect(chip, chipRadius, fade(t.accent), dp(2));
        auto color = !available ? t.textDisabled : endpoint ? t.textOnAccent
                     : d == today ? t.accent
                     : outside   ? t.textSecondary
                                 : (enabled ? t.textPrimary : t.textDisabled);
        // 数字本身也跟着 hover 淡入（偏一点点强调色），不是整块底色突变
        if (available && !endpoint && h > 0) color = detail::mix01(color, t.accent, 0.55f * h);
        // 文字画在 chip 上而不是 r 上：高亮块和数字用同一个矩形居中，
        // 位置计算只有一份，hover 时也不会出现"块和字差半个像素"的错位感。
        c.drawText(chip, std::to_string(d.day), fade(color), AlignHCenter | AlignVCenter);
    }
}

void Calendar::paintYears(Canvas& c, float alpha, int dx) {
    if (alpha <= 0.001f) return;
    const auto& t = theme();
    const bool enabled = isEnabled();
    const auto fade = [alpha](Color col) { return col.withAlpha(static_cast<int>(col.a * alpha)); };
    c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
    const int base = yearPageBase();
    for (int i = 0; i < 12; ++i) {
        const int year = base + i;
        const auto cr = yearCell(i);
        const Rect r(cr.x + dx, cr.y, cr.w, cr.h);
        const Rect chip = r.adjusted(dp(4), dp(4), -dp(4), -dp(4));
        if (chip.isEmpty()) continue;
        const int chipRadius = std::min(t.radius, chip.h / 2);
        const bool current = year == cursor_.year;
        const bool available = enabled && year >= min_.year && year <= max_.year;
        const float h = hoverFade_.level(-year);
        if (current) c.fillRoundRect(chip, chipRadius, fade(t.accent));
        else if (available && h > 0) {
            if (t.glowEnabled) paintSurfaceGlow(c, chip, chipRadius, t.accent, h * 0.55f);
            c.fillRoundRect(chip, chipRadius, fade(t.controlHover.withAlpha(static_cast<int>(t.controlHover.a * h))));
        }
        auto color = !available ? t.textDisabled : current ? t.textOnAccent : (enabled ? t.textPrimary : t.textDisabled);
        if (available && !current && h > 0) color = detail::mix01(color, t.accent, 0.55f * h);
        // 年份文字画在 chip 上：和选中/悬停块严格同心，四个字的年份也不会偏
        c.drawText(chip, std::to_string(year), fade(color), AlignHCenter | AlignVCenter);
    }
}
} // namespace nui
