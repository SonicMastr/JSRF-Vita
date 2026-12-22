// The clocks: the performance counter (10 MHz, as Jet2's posix layer has it, so the game's arithmetic on it is the
// same), the tick count and calendar time.
#include <windows.h>

#include "os.h"

namespace {

constexpr LONGLONG kCounterFrequency = 10 * 1000 * 1000;
// Seconds from 1601-01-01 (FILETIME's epoch) to 1970-01-01.
constexpr long long kEpochDifference = 11644473600ll;

// Days since 1970-01-01 of a date (H. Hinnant, "chrono-compatible low-level date algorithms").
long long days_from_civil(int year, int month, int day) {
    year -= month <= 2;
    const long long era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = (unsigned)(year - era * 400);
    const unsigned doy = (153u * (unsigned)(month + (month > 2 ? -3 : 9)) + 2) / 5 + (unsigned)day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

void civil_from_days(long long days, int& year, int& month, int& day) {
    days += 719468;
    const long long era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = (unsigned)(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    day = (int)(doy - (153 * mp + 2) / 5 + 1);
    month = (int)(mp < 10 ? mp + 3 : mp - 9);
    year = (int)((long long)yoe + era * 400) + (month <= 2);
}

void to_system_time(const jet2::os::CivilTime& civil, SYSTEMTIME* out) {
    out->wYear = (WORD)civil.year;
    out->wMonth = (WORD)civil.month;
    out->wDay = (WORD)civil.day;
    // 1970-01-01 was a Thursday (4).
    out->wDayOfWeek = (WORD)((((days_from_civil(civil.year, civil.month, civil.day) + 4) % 7) + 7) % 7);
    out->wHour = (WORD)civil.hour;
    out->wMinute = (WORD)civil.minute;
    out->wSecond = (WORD)civil.second;
    out->wMilliseconds = (WORD)civil.millisecond;
}

}  // namespace

extern "C" {

BOOL QueryPerformanceCounter(LARGE_INTEGER* counter) {
    counter->QuadPart = (LONGLONG)(jet2::os::monotonic_us() * (kCounterFrequency / 1000000));
    return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency) {
    frequency->QuadPart = kCounterFrequency;
    return TRUE;
}

DWORD GetTickCount(void) { return (DWORD)(jet2::os::monotonic_us() / 1000); }
ULONGLONG GetTickCount64(void) { return jet2::os::monotonic_us() / 1000; }

void GetSystemTime(SYSTEMTIME* time) {
    jet2::os::CivilTime now;
    jet2::os::utc_now(now);
    to_system_time(now, time);
}

void GetLocalTime(SYSTEMTIME* time) {
    jet2::os::CivilTime now;
    jet2::os::local_now(now);
    to_system_time(now, time);
}

void GetSystemTimeAsFileTime(FILETIME* file) {
    jet2::os::CivilTime now;
    jet2::os::utc_now(now);
    const long long seconds = days_from_civil(now.year, now.month, now.day) * 86400 + now.hour * 3600 +
                              now.minute * 60 + now.second + kEpochDifference;
    const ULONGLONG ticks = (ULONGLONG)seconds * 10000000ull + (ULONGLONG)now.millisecond * 10000;
    file->dwLowDateTime = (DWORD)ticks;
    file->dwHighDateTime = (DWORD)(ticks >> 32);
}

BOOL FileTimeToSystemTime(const FILETIME* file, SYSTEMTIME* system) {
    const ULONGLONG ticks = (ULONGLONG)file->dwHighDateTime << 32 | file->dwLowDateTime;
    const long long seconds = (long long)(ticks / 10000000) - kEpochDifference;
    long long days = seconds / 86400;
    long long rest = seconds % 86400;
    if (rest < 0) {
        rest += 86400;
        --days;
    }
    jet2::os::CivilTime civil;
    civil_from_days(days, civil.year, civil.month, civil.day);
    civil.hour = (int)(rest / 3600);
    civil.minute = (int)(rest / 60 % 60);
    civil.second = (int)(rest % 60);
    civil.millisecond = (int)(ticks / 10000 % 1000);
    to_system_time(civil, system);
    return TRUE;
}

}  // extern "C"
