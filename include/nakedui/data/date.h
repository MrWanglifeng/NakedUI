#pragma once
#include <compare>
#include <string>
#include <string_view>

namespace nui {
struct Date {
    int year = 0, month = 0, day = 0;
    auto operator<=>(const Date&) const = default;
    bool isValid() const;
    int daysInMonth() const;
    int weekday() const; // 周一为 0，周日为 6
    Date addDays(int offset) const;
    Date addMonths(int offset) const;
    static Date today();
    std::string toString() const;
    static bool parse(std::string_view iso, Date& result);
};

struct DateTime {
    Date date;
    int hour = 0, minute = 0, second = 0;
    auto operator<=>(const DateTime&) const = default;
    bool isValid() const;
    std::string toString() const;
    static bool parse(std::string_view iso, DateTime& result);
};

// 一天内的时刻。TimeField 的取值类型，也让"只有时分秒"的场合不必造一个假 Date。
struct Time {
    int hour = 0, minute = 0, second = 0;
    auto operator<=>(const Time&) const = default;
    bool isValid() const;
    std::string toString() const; // hh:mm:ss
    static bool parse(std::string_view text, Time& result);
};
} // namespace nui
