#pragma once
#include "calendar.h"
namespace nui {
class LineEdit;
class PopupWindow;

class DateEdit : public Widget {
public:
    explicit DateEdit(Widget* parent = nullptr);
    ~DateEdit() override;
    bool setDate(Date date);
    Date date() const { return value_.date; }
    bool setDateRange(Date minimum, Date maximum);
    Date minimumDate() const { return min_.date; }
    Date maximumDate() const { return max_.date; }
    std::string text() const;
    LineEdit* editor() const { return input_; }
    bool normalizedValue(std::string& normalized) const;
    bool commit();
    void cancel();
    void openCalendar();
    void closeCalendar();
    bool isCalendarOpen() const { return calendar_ && calendarLife_.alive(); }
    Calendar* calendar() const { return isCalendarOpen() ? calendar_ : nullptr; }
    void setEnabled(bool on) override;
    void setVisible(bool on) override;
    void resizeEvent(const Size&) override;
    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    Signal<Date> dateChanged;
    Signal<DateTime> dateTimeChanged;
    Signal<> inputRejected;
    Signal<> editingFinished;
protected:
    DateEdit(bool includeTime, Widget* parent);
    bool apply(DateTime value);
    bool setLimits(DateTime min, DateTime max);
    DateTime value_, min_, max_;
private:
    bool parseInput(DateTime& out) const;
    void popupClosed(Calendar* popup);
    bool includeTime_;
    LineEdit* input_ = nullptr;
    Widget* button_ = nullptr;
    Calendar* calendar_ = nullptr;
    Widget* popupContent_ = nullptr;   // 浮层真正的内容（带时间时是"日历 + 时分秒"复合面板）
    PopupWindow* popupHost_ = nullptr;
    Guard calendarLife_, hostLife_, ownerLife_;
    Window* popupOwner_ = nullptr;
};

class DateTimeEdit : public DateEdit {
public:
    explicit DateTimeEdit(Widget* parent = nullptr) : DateEdit(true, parent) {}
    bool setDateTime(DateTime value) { return apply(value); }
    DateTime dateTime() const { return value_; }
    bool setDateTimeRange(DateTime min, DateTime max) { return setLimits(min, max); }
    DateTime minimumDateTime() const { return min_; }
    DateTime maximumDateTime() const { return max_; }
};
} // namespace nui
