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
    // 面板圆角与浮层卡片同口径（8dp）：两边不一致时，卡片白色底会在圆角外露一角直角。
    int overlayCornerRadius() const override;
    // 作为复合面板（日期 + 时分秒）的一部分时关掉自己的底板与边框，由外层统一画一次。
    void setSurfaceVisible(bool on);
    bool surfaceVisible() const { return surface_; }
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
    // ---- 标题 / 年视图 ----
    Rect titleRect() const;
    void setYearView(bool on);
    void chooseYear(int year);
    int yearAt(Point local) const;
    Rect yearCell(int index) const;         // 年视图第 index 格（12 格一页）
    int yearPageBase() const;               // 年视图页首年（12 的整数倍）
    void pageYears(int pages);
    void setCursorYear(int year);           // 只挪光标年（年视图里用），不退出年视图
    void paintHeader(Canvas& c);
    void paintDays(Canvas& c, Date pageDate, float alpha, int dx, bool interactive);
    void paintYears(Canvas& c, float alpha, int dx);
    Date min_{1, 1, 1}, max_{9999, 12, 31};
    Date start_, end_, cursor_, anchor_, hover_;
    SelectionMode mode_ = SelectionMode::Single;
    detail::ItemHover<int> hoverFade_;
    int pressedMonths_ = 0;
    float press01_ = 0.f;
    bool yearView_ = false;
    float view01_ = 0.f;     // 0 = 日视图，1 = 年视图（切换动画进度）
    float page01_ = 1.f;     // 翻页动画：1 = 稳定，起手从 0 播到 1
    int pageDir_ = 1;        // +1 往后翻，-1 往前翻
    Date pageFrom_;          // 翻页动画期间正在淡出的旧月份
    int yearBase_ = 0;       // 年视图当前页首年
    float title01_ = 0.f;    // 标题 hover / 按下淡入
    float titlePress_ = 0.f;
    bool surface_ = true;    // false = 复合面板里的裸日历（不画底板/边框）
};
} // namespace nui
