#pragma once
#include "nakedui/anim/hover.h"
#include "nakedui/core/widget.h"
#include "nakedui/data/date.h"

namespace nui {
class Calendar : public Widget {
public:
    enum class SelectionMode { Single, Range };
    explicit Calendar(Widget* parent = nullptr);
    void setSelectionMode(SelectionMode mode);
    SelectionMode selectionMode() const { return mode_; }
    bool setDateRange(Date minimum, Date maximum);
    Date minimumDate() const { return min_; }
    Date maximumDate() const { return max_; }
    bool setDate(Date date) { return selectRange(date, date); }
    bool selectRange(Date first, Date last);
    Date date() const { return start_; }
    Date rangeStart() const { return start_; }
    Date rangeEnd() const { return end_; }
    Date cursorDate() const { return cursor_; }
    bool setCursorDate(Date date);
    bool awaitingEnd() const { return anchor_.isValid(); }
    Date dateAt(Point local) const;
    Rect dayRect(Date date) const;
    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    bool acceptsFocus() const override { return true; }
    bool keyPressEvent(KeyEvent& event) override;
    bool mousePressEvent(MouseEvent& event) override;
    bool mouseReleaseEvent(MouseEvent& event) override;
    bool mouseMoveEvent(MouseEvent& event) override;
    void mouseCaptureLostEvent() override;
    void leaveEvent() override;
    void paint(Canvas& canvas) override;
    void overlayClosing() override;
    Signal<Date, Date> selectionChanged;
    Signal<Date, Date> activated;
    Signal<> canceled;
    Signal<> dismissed;
private:
    Rect cell(int slot) const;
    Rect arrow(int months) const;
    int navigationAt(Point local) const;
    Date pageTarget(int months) const;
    Date dayAtSlot(int slot) const;
    void choose(Date date);
    void page(int months);
    bool allowed(Date d) const;
    Date min_{1, 1, 1}, max_{9999, 12, 31};
    Date start_, end_, cursor_, anchor_, hover_;
    SelectionMode mode_ = SelectionMode::Single;
    detail::ItemHover<int> hoverFade_;
    int pressedMonths_ = 0;
    float press01_ = 0.f;
};
} // namespace nui
