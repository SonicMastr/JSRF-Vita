// Rtl string, memory and time helpers, and the NTSTATUS -> Win32 error table (spec M2 §4.6).
#include <cstdint>
#include <cstring>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

constexpr int64_t kTicksPerMillisecond = 10'000;   // 100 ns units
constexpr int64_t kMillisecondsPerDay = 86'400'000;

// The largest millisecond count whose value in 100 ns ticks still fits a signed 64-bit LARGE_INTEGER (30828-09-14).
constexpr int64_t kMaxMilliseconds = INT64_MAX / kTicksPerMillisecond;

// Days between 1970-01-01 and a date in the proleptic Gregorian calendar (H. Hinnant's days_from_civil).
constexpr int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t year_of_era = y - era * 400;
    const int64_t day_of_year = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

// The inverse (H. Hinnant's civil_from_days).
void civil_from_days(int64_t z, int64_t& y, int& m, int& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t day_of_era = z - era * 146097;
    const int64_t year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    const int64_t day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const int64_t mp = (5 * day_of_year + 2) / 153;
    d = int(day_of_year - (153 * mp + 2) / 5 + 1);
    m = int(mp < 10 ? mp + 3 : mp - 9);
    y = year_of_era + era * 400 + (m <= 2);
}

// Days from 1601-01-01 (Xbox time zero) to 1970-01-01.
constexpr int64_t kDays1601To1970 = -days_from_civil(1601, 1, 1);
static_assert(kDays1601To1970 == 134774, "the NT epoch is 134774 days before the Unix epoch");
// ... which is the same epoch gap as time_util.h's, in 100 ns ticks.
static_assert(kDays1601To1970 * kMillisecondsPerDay * kTicksPerMillisecond == detail::kUnixEpochIn100ns,
              "the day count and the tick count of the 1601-1970 gap must agree");

bool is_leap(int64_t y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

int days_in_month(int64_t y, int m) {
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && is_leap(y) ? 29 : days[m - 1];
}

// ASCII-only upper-casing, a deliberate subset: the Xbox's RtlUpperChar also folds Latin-1 (0xE0-0xFE except 0xF7),
// but the only XAPI caller of RtlEqualString, XGetSectionHandle (0x0014B6C4), compares XBE section names, which are
// ASCII. Extend this if a caller with non-ASCII names appears.
unsigned char upcase(unsigned char c) {
    return (c >= 'a' && c <= 'z') ? static_cast<unsigned char>(c - 'a' + 'A') : c;
}

// NTSTATUS -> Win32 error, for the statuses xkrnl returns (spec M2 §4.6: a table limited to those).
struct StatusError {
    NTSTATUS status;
    ULONG error;
};
constexpr StatusError kErrors[] = {
    {STATUS_SUCCESS, 0},                          // ERROR_SUCCESS
    {STATUS_TIMEOUT, 258},                        // WAIT_TIMEOUT
    {STATUS_PENDING, 997},                        // ERROR_IO_PENDING
    {STATUS_BUFFER_OVERFLOW, 234},                // ERROR_MORE_DATA
    {STATUS_NO_MORE_FILES, 18},                   // ERROR_NO_MORE_FILES
    {STATUS_UNSUCCESSFUL, 31},                    // ERROR_GEN_FAILURE
    {STATUS_NOT_IMPLEMENTED, 1},                  // ERROR_INVALID_FUNCTION
    {STATUS_INVALID_INFO_CLASS, 87},              // ERROR_INVALID_PARAMETER
    {STATUS_INFO_LENGTH_MISMATCH, 24},            // ERROR_BAD_LENGTH
    {STATUS_INVALID_HANDLE, 6},                   // ERROR_INVALID_HANDLE
    {STATUS_INVALID_PARAMETER, 87},               // ERROR_INVALID_PARAMETER
    {STATUS_NO_SUCH_FILE, 2},                     // ERROR_FILE_NOT_FOUND
    {STATUS_INVALID_DEVICE_REQUEST, 1},           // ERROR_INVALID_FUNCTION
    {STATUS_END_OF_FILE, 38},                     // ERROR_HANDLE_EOF
    {STATUS_NO_MEMORY, 8},                        // ERROR_NOT_ENOUGH_MEMORY
    {STATUS_CONFLICTING_ADDRESSES, 487},          // ERROR_INVALID_ADDRESS
    {STATUS_ACCESS_DENIED, 5},                    // ERROR_ACCESS_DENIED
    {STATUS_BUFFER_TOO_SMALL, 122},               // ERROR_INSUFFICIENT_BUFFER
    {STATUS_OBJECT_TYPE_MISMATCH, 6},             // ERROR_INVALID_HANDLE
    {STATUS_NOT_COMMITTED, 487},                  // ERROR_INVALID_ADDRESS
    {STATUS_OBJECT_NAME_INVALID, 123},            // ERROR_INVALID_NAME
    {STATUS_OBJECT_NAME_NOT_FOUND, 2},            // ERROR_FILE_NOT_FOUND
    {STATUS_OBJECT_NAME_COLLISION, 183},          // ERROR_ALREADY_EXISTS
    {STATUS_OBJECT_PATH_NOT_FOUND, 3},            // ERROR_PATH_NOT_FOUND
    {STATUS_SHARING_VIOLATION, 32},               // ERROR_SHARING_VIOLATION
    {STATUS_INVALID_PAGE_PROTECTION, 87},         // ERROR_INVALID_PARAMETER
    {STATUS_DELETE_PENDING, 5},                   // ERROR_ACCESS_DENIED
    {STATUS_DISK_FULL, 112},                      // ERROR_DISK_FULL
    {STATUS_INSUFFICIENT_RESOURCES, 1450},        // ERROR_NO_SYSTEM_RESOURCES
    {STATUS_DEVICE_NOT_CONNECTED, 1167},          // ERROR_DEVICE_NOT_CONNECTED
    {STATUS_FREE_VM_NOT_AT_BASE, 487},            // ERROR_INVALID_ADDRESS
    {STATUS_MEMORY_NOT_ALLOCATED, 487},           // ERROR_INVALID_ADDRESS
    {STATUS_MEDIA_WRITE_PROTECTED, 19},           // ERROR_WRITE_PROTECT
    {STATUS_FILE_IS_A_DIRECTORY, 5},              // ERROR_ACCESS_DENIED
    {STATUS_NOT_SAME_DEVICE, 17},                 // ERROR_NOT_SAME_DEVICE
    {STATUS_DIRECTORY_NOT_EMPTY, 145},            // ERROR_DIR_NOT_EMPTY
    {STATUS_NOT_A_DIRECTORY, 267},                // ERROR_DIRECTORY
    {STATUS_FILE_CLOSED, 6},                      // ERROR_INVALID_HANDLE
};
constexpr ULONG kErrorMrMidNotFound = 317;   // ERROR_MR_MID_NOT_FOUND: what NT returns for unmapped statuses

}  // namespace

void XBOXAPI RtlInitAnsiString(xmem::GuestPtr<ANSI_STRING> DestinationString, xmem::GuestPtr<const char> SourceString) {
    DestinationString->Buffer = xmem::GuestPtr<char>::at(SourceString.address());
    const size_t n = SourceString ? std::strlen(SourceString.get()) : 0;
    DestinationString->Length = USHORT(n);
    DestinationString->MaximumLength = SourceString ? USHORT(n + 1) : 0;   // counts the NUL
}

BOOLEAN XBOXAPI RtlEqualString(xmem::GuestPtr<const STRING> String1, xmem::GuestPtr<const STRING> String2,
                               BOOLEAN CaseInSensitive) {
    if (String1->Length != String2->Length) return FALSE;
    for (USHORT i = 0; i < String1->Length; ++i) {
        unsigned char a = static_cast<unsigned char>(String1->Buffer[i]);
        unsigned char b = static_cast<unsigned char>(String2->Buffer[i]);
        if (CaseInSensitive) {
            a = upcase(a);
            b = upcase(b);
        }
        if (a != b) return FALSE;
    }
    return TRUE;
}

SIZE_T XBOXAPI RtlCompareMemoryUlong(PVOID Source, SIZE_T Length, ULONG Pattern) {
    // Compares whole ULONGs only (a trailing partial ULONG is ignored), returning the bytes that matched.
    const auto* bytes = xmem::host<const uint8_t>(Source);
    SIZE_T matched = 0;
    for (; matched + 4 <= Length; matched += 4) {
        ULONG v = 0;
        std::memcpy(&v, bytes + matched, 4);
        if (v != Pattern) break;
    }
    return matched;
}

void XBOXAPI RtlTimeToTimeFields(xmem::GuestPtr<const LARGE_INTEGER> Time, xmem::GuestPtr<TIME_FIELDS> TimeFields) {
    // Times before 1601 do not exist on NT (the count is unsigned there); clamp rather than divide a negative.
    const int64_t total_ms = (Time->QuadPart < 0 ? 0 : Time->QuadPart) / kTicksPerMillisecond;
    const int64_t days_since_1601 = total_ms / kMillisecondsPerDay;
    int64_t ms = total_ms % kMillisecondsPerDay;
    int64_t year = 0;
    int month = 0, day = 0;
    civil_from_days(days_since_1601 - kDays1601To1970, year, month, day);
    TimeFields->Year = CSHORT(year);
    TimeFields->Month = CSHORT(month);
    TimeFields->Day = CSHORT(day);
    TimeFields->Hour = CSHORT(ms / 3'600'000);
    ms %= 3'600'000;
    TimeFields->Minute = CSHORT(ms / 60'000);
    ms %= 60'000;
    TimeFields->Second = CSHORT(ms / 1000);
    TimeFields->Milliseconds = CSHORT(ms % 1000);
    TimeFields->Weekday = CSHORT((days_since_1601 + 1) % 7);   // 1601-01-01 was a Monday; 0 = Sunday
}

BOOLEAN XBOXAPI RtlTimeFieldsToTime(xmem::GuestPtr<const TIME_FIELDS> TimeFields, xmem::GuestPtr<LARGE_INTEGER> Time) {
    const TIME_FIELDS& t = *TimeFields;
    if (t.Year < 1601 || t.Month < 1 || t.Month > 12 || t.Day < 1 || t.Day > days_in_month(t.Year, t.Month) ||
        t.Hour < 0 || t.Hour > 23 || t.Minute < 0 || t.Minute > 59 || t.Second < 0 || t.Second > 59 ||
        t.Milliseconds < 0 || t.Milliseconds > 999)
        return FALSE;
    const int64_t days = days_from_civil(t.Year, t.Month, t.Day) + kDays1601To1970;
    // The guest chooses the year (any CSHORT), so check before multiplying: a signed 64-bit count of 100 ns runs out in
    // the year 30828. `days` is at most about 1.2e7 here, so the millisecond count below cannot overflow itself; it
    // is then compared with the largest count whose tick value fits.
    if (days > kMaxMilliseconds / kMillisecondsPerDay) return FALSE;
    const int64_t ms = days * kMillisecondsPerDay + t.Hour * 3'600'000LL + t.Minute * 60'000LL + t.Second * 1000LL +
                       t.Milliseconds;
    if (ms > kMaxMilliseconds) return FALSE;
    Time->QuadPart = ms * kTicksPerMillisecond;   // Weekday is ignored, as on the Xbox
    return TRUE;
}

ULONG XBOXAPI RtlNtStatusToDosError(NTSTATUS Status) {
    for (const StatusError& e : kErrors) {
        if (e.status == Status) return e.error;
    }
    detail::warn_once("RtlNtStatusToDosError", uint32_t(Status), "no Win32 error for this status; returning 317");
    return kErrorMrMidNotFound;
}

}  // namespace xkrnl
