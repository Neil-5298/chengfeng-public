// ===================================================================
// cf/time/bjtime.h — 北京时间 (UTC+8) <-> epoch 毫秒 转换
// ===================================================================
//
// 乘风系统库内 datetime 一律存储为北京时间 TEXT "YYYY-MM-DD HH:MM:SS"。
// 本头文件提供其与 epoch 毫秒(真 UTC 基准)的快速互转，作为唯一的时间口径。
//
// 约定：
//   - 解析结果为**真 UTC** epoch 毫秒（已扣除 +8 时区偏移）。
//   - 格式化/星期判断按**北京时区**还原（加回偏移），保证显示与原始墙钟一致。
//
// 解析器为手写快速版（避免 sscanf/strptime 的运行时与时区依赖），
// 闰年规则：能被 4 整除但不能被 100 整除，或能被 400 整除。
//
// ===================================================================

#pragma once

#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>

namespace cf::time {

/// 北京时间 UTC+8 偏移（秒）。
inline constexpr int64_t kBjtOffsetSec = 8 * 3600;  // 28800

namespace detail {

/// 闰年判定。
inline bool isLeap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

/// 计算 1970-01-01 到 year/month/day 的天数（month/day 为 1 基）。
inline int64_t daysFromEpoch(int year, int month, int day) {
    static const int daysBeforeMonth[] =
        {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int64_t totalDays = static_cast<int64_t>(year - 1970) * 365;
    for (int y = 1970; y < year; ++y) {
        if (isLeap(y)) ++totalDays;
    }
    int doy = daysBeforeMonth[month - 1] + day;
    if (month > 2 && isLeap(year)) ++doy;  // 闰年 2 月补偿
    return totalDays + (doy - 1);          // 1 月 1 日记为第 0 天
}

inline int d2(const char* p) { return (p[0] - '0') * 10 + (p[1] - '0'); }
inline int d4(const char* p) {
    return (p[0]-'0')*1000 + (p[1]-'0')*100 + (p[2]-'0')*10 + (p[3]-'0');
}

} // namespace detail

/// 解析 "YYYY-MM-DD HH:MM:SS" → 真 UTC epoch 毫秒。解析失败返回 0。
inline int64_t parseBeijingMs(const char* dt) {
    if (!dt || std::strlen(dt) < 19) return 0;
    const int year  = detail::d4(dt);
    const int month = detail::d2(dt + 5);
    const int day   = detail::d2(dt + 8);
    const int hour  = detail::d2(dt + 11);
    const int min   = detail::d2(dt + 14);
    const int sec   = detail::d2(dt + 17);
    const int64_t bjSec = detail::daysFromEpoch(year, month, day) * 86400
                        + hour * 3600 + min * 60 + sec;
    return (bjSec - kBjtOffsetSec) * 1000;  // 北京墙钟 → 真 UTC 秒 → 毫秒
}

inline int64_t parseBeijingMs(const std::string& dt) {
    return parseBeijingMs(dt.c_str());
}

/// 解析日期部分 "YYYY-MM-DD"（取北京当天 00:00:00）→ 真 UTC epoch 毫秒。
inline int64_t parseBeijingDateMs(const char* dt) {
    if (!dt || std::strlen(dt) < 10) return 0;
    const int64_t bjSec =
        detail::daysFromEpoch(detail::d4(dt), detail::d2(dt + 5), detail::d2(dt + 8)) * 86400;
    return (bjSec - kBjtOffsetSec) * 1000;
}

inline int64_t parseBeijingDateMs(const std::string& dt) {
    return parseBeijingDateMs(dt.c_str());
}

/// 真 UTC epoch 毫秒 → 北京时间字符串（默认 "YYYY-MM-DD HH:MM:SS"）。
inline std::string formatBeijing(int64_t ms, const char* fmt = "%Y-%m-%d %H:%M:%S") {
    const time_t bjSec = static_cast<time_t>(ms / 1000 + kBjtOffsetSec);
    struct tm tmv{};
    gmtime_r(&bjSec, &tmv);  // 已加偏移，按 UTC 解读即得北京墙钟
    char buf[40];
    strftime(buf, sizeof(buf), fmt, &tmv);
    return buf;
}

/// 真 UTC epoch 毫秒 → 北京时区星期（0=周日 … 6=周六）。
inline int beijingWeekday(int64_t ms) {
    const time_t bjSec = static_cast<time_t>(ms / 1000 + kBjtOffsetSec);
    struct tm tmv{};
    gmtime_r(&bjSec, &tmv);
    return tmv.tm_wday;
}

} // namespace cf::time
