/* The C time functions of okay-ms's runtime (Round 42): time, difftime, clock, gmtime, localtime, _gmtime64_s,
 * _localtime64_s, mktime, _mkgmtime64 and strftime. A file of its own, so only a program that asks for the time imports
 * these kernel32 functions.
 * Written from ISO/IEC 9899 7.27 (the tm fields and their ranges, what each function returns, the strftime conversions
 * in the "C" locale), Microsoft's documentation of localtime_s, gmtime_s, _mkgmtime and of GetSystemTimeAsFileTime,
 * FileTimeToLocalFileTime, LocalFileTimeToFileTime, GetTimeZoneInformation and QueryPerformanceCounter (a file time
 * counts 100-nanosecond steps since 1601-01-01 UTC). The day and date arithmetic is the proleptic Gregorian calendar
 * worked out here from its rules (a leap year every 4 years, not every 100, again every 400). No code from any other
 * project.
 * Own simplifications: localtime and mktime use the offset Windows gives for that instant (FileTimeToLocalFileTime and
 * LocalFileTimeToFileTime), tm_isdst is set from GetTimeZoneInformation's current state, gmtime and localtime share one
 * result object per thread-less program (as the standard allows, it is overwritten by the next call), strftime knows
 * the conversions listed above strftime and writes nothing for %Z (no time zone names). */

__declspec(dllimport) void GetSystemTimeAsFileTime(unsigned long long *time);
__declspec(dllimport) int FileTimeToLocalFileTime(unsigned long long *utc, unsigned long long *local);
__declspec(dllimport) int LocalFileTimeToFileTime(unsigned long long *local, unsigned long long *utc);
__declspec(dllimport) unsigned int GetTimeZoneInformation(void *info);
__declspec(dllimport) int QueryPerformanceCounter(long long *counter);
__declspec(dllimport) int QueryPerformanceFrequency(long long *frequency);

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

/* Seconds from 1601-01-01 to 1970-01-01: 369 years with 89 leap days. */
#define OKAY_EPOCH_DIFF 11644473600LL

static struct tm okay_tm_result;

long long time(long long *out) {
    unsigned long long ft;
    long long t;
    ft = 0;
    GetSystemTimeAsFileTime(&ft);
    t = (long long)(ft / 10000000ull) - OKAY_EPOCH_DIFF;
    if (out) *out = t;
    return t;
}

double difftime(long long end, long long start) { return (double)(end - start); }

/* The processor time used is not kept by Windows per process in this form; like Microsoft's runtime, clock() gives the
 * wall time since the program started, in CLOCKS_PER_SEC (1000) steps. */
static long long okay_clock_start;
static int okay_clock_started;
long clock(void) {
    long long now;
    long long freq;
    now = 0;
    freq = 0;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    if (!okay_clock_started) {
        okay_clock_started = 1;
        okay_clock_start = now;
    }
    if (freq <= 0) return -1;
    return (long)((now - okay_clock_start) * 1000 / freq);
}

static int okay_leap(long long y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static int okay_month_days(long long y, int m) {
    static int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 1 && okay_leap(y) ? 29 : days[m];
}

/* Days from 1970-01-01 to the first of January of year y (negative before 1970), for y >= 1. */
static long long okay_days_before_year(long long y) {
    long long n;
    long long a;
    long long b;
    n = y - 1;
    /* Leap days in years 1..n minus those in 1..1969: the count of multiples of 4, less those of 100, plus those of 400. */
    a = n / 4 - n / 100 + n / 400;
    b = 1969 / 4 - 1969 / 100 + 1969 / 400;
    return (y - 1970) * 365 + (a - b);
}

/* Fills *out from seconds since 1970-01-01 (UTC, or local seconds for localtime). Returns 0, or 22 (EINVAL). */
static int okay_split(long long t, struct tm *out, int isdst) {
    long long days;
    long long secs;
    long long y;
    int m;
    long long yday;
    days = t / 86400;
    secs = t % 86400;
    if (secs < 0) {
        secs = secs + 86400;
        days = days - 1;
    }
    out->tm_hour = (int)(secs / 3600);
    out->tm_min = (int)(secs / 60 % 60);
    out->tm_sec = (int)(secs % 60);
    /* 1970-01-01 was a Thursday (4). */
    out->tm_wday = (int)(((days % 7) + 11) % 7);
    y = 1970 + days / 366;
    if (days < 0) y = 1970 + days / 365 - 1;
    while (okay_days_before_year(y + 1) <= days) y = y + 1;
    while (okay_days_before_year(y) > days) y = y - 1;
    yday = days - okay_days_before_year(y);
    out->tm_year = (int)(y - 1900);
    out->tm_yday = (int)yday;
    m = 0;
    while (m < 11 && yday >= okay_month_days(y, m)) {
        yday = yday - okay_month_days(y, m);
        m = m + 1;
    }
    out->tm_mon = m;
    out->tm_mday = (int)yday + 1;
    out->tm_isdst = isdst;
    return 0;
}

/* Seconds since 1970-01-01 of the fields of *t, read as they are; each field may be outside its range (7.27.2.3 2), so
 * months are carried into years and the rest is added as plain seconds. The fields are not changed here. */
static long long okay_join(struct tm *t) {
    long long y;
    long long m;
    long long days;
    int k;
    y = 1900 + (long long)t->tm_year;
    m = t->tm_mon;
    y = y + m / 12;
    m = m % 12;
    if (m < 0) {
        m = m + 12;
        y = y - 1;
    }
    days = okay_days_before_year(y);
    for (k = 0; k < (int)m; k = k + 1) days = days + okay_month_days(y, k);
    days = days + (long long)t->tm_mday - 1;
    return days * 86400 + (long long)t->tm_hour * 3600 + (long long)t->tm_min * 60 + (long long)t->tm_sec;
}

/* Whether daylight saving time is in force now: GetTimeZoneInformation returns TIME_ZONE_ID_DAYLIGHT (2) then. Its
 * TIME_ZONE_INFORMATION is 172 bytes. */
static int okay_dst_now(void) {
    unsigned char info[176];
    return GetTimeZoneInformation(info) == 2 ? 1 : 0;
}

int _gmtime64_s(struct tm *out, long long *t) {
    if (!out || !t) return 22;
    if (*t < -43200) return 22; /* Microsoft's limit: not before 1969-12-31 12:00:00 UTC */
    return okay_split(*t, out, 0);
}

int _localtime64_s(struct tm *out, long long *t) {
    unsigned long long utc;
    unsigned long long local;
    long long lt;
    if (!out || !t) return 22;
    if (*t < -43200) return 22;
    utc = (unsigned long long)((*t + OKAY_EPOCH_DIFF) * 10000000LL);
    local = utc;
    if (!FileTimeToLocalFileTime(&utc, &local)) local = utc;
    lt = (long long)(local / 10000000ull) - OKAY_EPOCH_DIFF;
    return okay_split(lt, out, okay_dst_now());
}

struct tm *gmtime(long long *t) { return _gmtime64_s(&okay_tm_result, t) == 0 ? &okay_tm_result : 0; }

struct tm *localtime(long long *t) { return _localtime64_s(&okay_tm_result, t) == 0 ? &okay_tm_result : 0; }

/* _mkgmtime: the fields as UTC; the fields are brought into their ranges and tm_wday and tm_yday set. */
long long _mkgmtime64(struct tm *t) {
    long long s;
    if (!t) return -1;
    s = okay_join(t);
    okay_split(s, t, 0);
    return s;
}

/* mktime (7.27.2.3): the fields as local time. tm_isdst is not read (the offset Windows gives for that local time is
 * used); the fields are brought into their ranges. */
long long mktime(struct tm *t) {
    long long local_s;
    unsigned long long local;
    unsigned long long utc;
    long long s;
    if (!t) return -1;
    local_s = okay_join(t);
    local = (unsigned long long)((local_s + OKAY_EPOCH_DIFF) * 10000000LL);
    utc = local;
    if (!LocalFileTimeToFileTime(&local, &utc)) utc = local;
    s = (long long)(utc / 10000000ull) - OKAY_EPOCH_DIFF;
    okay_split(local_s, t, okay_dst_now());
    return s;
}

static char *okay_day_names[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static char *okay_month_names[12] = {"January", "February", "March",     "April",   "May",      "June",
                                     "July",    "August",   "September", "October", "November", "December"};

/* Appends the text s (at most `cut` characters when cut > 0) to out[*at], keeping room for the zero byte. 0 when it did
 * not fit. */
static int okay_put(char *out, unsigned long long n, unsigned long long *at, char *s, int cut) {
    int k;
    for (k = 0; s[k] && (cut <= 0 || k < cut); k = k + 1) {
        if (*at + 1 >= n) return 0;
        out[*at] = s[k];
        *at = *at + 1;
    }
    return 1;
}

/* Appends v in decimal, at least `width` digits (padded with `pad`). */
static int okay_put_num(char *out, unsigned long long n, unsigned long long *at, long long v, int width, char pad) {
    char digits[24];
    char text[32];
    int len;
    int k;
    int neg;
    neg = v < 0;
    if (neg) v = -v;
    len = 0;
    do {
        digits[len] = (char)('0' + v % 10);
        len = len + 1;
        v = v / 10;
    } while (v > 0);
    k = 0;
    if (neg) {
        text[k] = '-';
        k = k + 1;
    }
    while (len + k < width) {
        text[k] = pad;
        k = k + 1;
    }
    while (len > 0) {
        len = len - 1;
        text[k] = digits[len];
        k = k + 1;
    }
    text[k] = 0;
    return okay_put(out, n, at, text, 0);
}

/* strftime in the "C" locale (7.27.3.5): %a %A %b %B %c %C %d %D %e %F %g %G %h %H %I %j %m %M %n %p %r %R %S %t %T %u
 * %U %V %w %W %x %X %y %Y %z %Z %%, with the E and O modifiers read and ignored. Returns the length written, or 0 when
 * the text with its zero byte does not fit in n. */
static int okay_iso_week(struct tm *t, long long *iso_year) {
    int wday;
    int yday;
    int week;
    long long y;
    wday = (t->tm_wday + 6) % 7; /* Monday 0 */
    yday = t->tm_yday;
    y = 1900 + (long long)t->tm_year;
    week = (yday - wday + 10) / 7;
    if (week < 1) {
        int prev_days;
        y = y - 1;
        prev_days = okay_leap(y) ? 366 : 365;
        week = (yday + prev_days - wday + 10) / 7;
    } else {
        int days;
        days = okay_leap(y) ? 366 : 365;
        if (week == 53 && yday - wday + 3 >= days) {
            week = 1;
            y = y + 1;
        }
    }
    *iso_year = y;
    return week;
}

unsigned long long strftime(char *out, unsigned long long n, char *fmt, struct tm *t) {
    unsigned long long at;
    int i;
    long long iso_year;
    int ok;
    int alt;
    if (!out || n == 0 || !fmt || !t) return 0;
    at = 0;
    ok = 1;
    for (i = 0; fmt[i] && ok; i = i + 1) {
        char c;
        if (fmt[i] != '%') {
            if (at + 1 >= n) {
                ok = 0;
                break;
            }
            out[at] = fmt[i];
            at = at + 1;
            continue;
        }
        i = i + 1;
        alt = fmt[i] == '#';
        if (fmt[i] == 'E' || fmt[i] == 'O' || fmt[i] == '#') i = i + 1;
        c = fmt[i];
        if (c == 0) break;
        if (c == 'a') ok = okay_put(out, n, &at, okay_day_names[(t->tm_wday % 7 + 7) % 7], 3);
        else if (c == 'A') ok = okay_put(out, n, &at, okay_day_names[(t->tm_wday % 7 + 7) % 7], 0);
        else if (c == 'b' || c == 'h') ok = okay_put(out, n, &at, okay_month_names[(t->tm_mon % 12 + 12) % 12], 3);
        else if (c == 'B') ok = okay_put(out, n, &at, okay_month_names[(t->tm_mon % 12 + 12) % 12], 0);
        else if (c == 'c' && !alt) {
            /* Microsoft's "C" locale (Round 43): the short date and the time, "%m/%d/%y %H:%M:%S" ("11/14/23 22:13:20"),
             * as its strftime documentation's locale-dependent forms give in the C locale. Round 42 wrote the C
             * standard's form (7.27.3.5 7, "Tue Nov 14 22:13:20 2023"), which Microsoft's runtime does not print. */
            ok = okay_put_num(out, n, &at, t->tm_mon + 1, 2, '0') && okay_put(out, n, &at, "/", 0) &&
                 okay_put_num(out, n, &at, t->tm_mday, 2, '0') && okay_put(out, n, &at, "/", 0) &&
                 okay_put_num(out, n, &at, (1900 + (long long)t->tm_year) % 100, 2, '0') && okay_put(out, n, &at, " ", 0) &&
                 okay_put_num(out, n, &at, t->tm_hour, 2, '0') && okay_put(out, n, &at, ":", 0) &&
                 okay_put_num(out, n, &at, t->tm_min, 2, '0') && okay_put(out, n, &at, ":", 0) &&
                 okay_put_num(out, n, &at, t->tm_sec, 2, '0');
        } else if ((c == 'c' || c == 'x') && alt) {
            /* %#c and %#x (Microsoft's "long" forms): "Tuesday, November 14, 2023", then for %#c the time. */
            ok = okay_put(out, n, &at, okay_day_names[(t->tm_wday % 7 + 7) % 7], 0) && okay_put(out, n, &at, ", ", 0) &&
                 okay_put(out, n, &at, okay_month_names[(t->tm_mon % 12 + 12) % 12], 0) && okay_put(out, n, &at, " ", 0) &&
                 okay_put_num(out, n, &at, t->tm_mday, 2, '0') && okay_put(out, n, &at, ", ", 0) &&
                 okay_put_num(out, n, &at, 1900 + (long long)t->tm_year, 4, '0');
            if (ok && c == 'c')
                ok = okay_put(out, n, &at, " ", 0) && okay_put_num(out, n, &at, t->tm_hour, 2, '0') &&
                     okay_put(out, n, &at, ":", 0) && okay_put_num(out, n, &at, t->tm_min, 2, '0') &&
                     okay_put(out, n, &at, ":", 0) && okay_put_num(out, n, &at, t->tm_sec, 2, '0');
        } else if (c == 'C') ok = okay_put_num(out, n, &at, (1900 + (long long)t->tm_year) / 100, 2, '0');
        else if (c == 'd') ok = okay_put_num(out, n, &at, t->tm_mday, 2, '0');
        else if (c == 'e') ok = okay_put_num(out, n, &at, t->tm_mday, 2, ' ');
        else if (c == 'D' || c == 'x') {
            ok = okay_put_num(out, n, &at, t->tm_mon + 1, 2, '0') && okay_put(out, n, &at, "/", 0) &&
                 okay_put_num(out, n, &at, t->tm_mday, 2, '0') && okay_put(out, n, &at, "/", 0) &&
                 okay_put_num(out, n, &at, (1900 + (long long)t->tm_year) % 100, 2, '0');
        } else if (c == 'F') {
            ok = okay_put_num(out, n, &at, 1900 + (long long)t->tm_year, 4, '0') && okay_put(out, n, &at, "-", 0) &&
                 okay_put_num(out, n, &at, t->tm_mon + 1, 2, '0') && okay_put(out, n, &at, "-", 0) &&
                 okay_put_num(out, n, &at, t->tm_mday, 2, '0');
        } else if (c == 'g') {
            okay_iso_week(t, &iso_year);
            ok = okay_put_num(out, n, &at, iso_year % 100, 2, '0');
        } else if (c == 'G') {
            okay_iso_week(t, &iso_year);
            ok = okay_put_num(out, n, &at, iso_year, 4, '0');
        } else if (c == 'H') ok = okay_put_num(out, n, &at, t->tm_hour, 2, '0');
        else if (c == 'I') ok = okay_put_num(out, n, &at, t->tm_hour % 12 == 0 ? 12 : t->tm_hour % 12, 2, '0');
        else if (c == 'j') ok = okay_put_num(out, n, &at, t->tm_yday + 1, 3, '0');
        else if (c == 'm') ok = okay_put_num(out, n, &at, t->tm_mon + 1, 2, '0');
        else if (c == 'M') ok = okay_put_num(out, n, &at, t->tm_min, 2, '0');
        else if (c == 'n') ok = okay_put(out, n, &at, "\n", 0);
        else if (c == 't') ok = okay_put(out, n, &at, "\t", 0);
        else if (c == 'p') ok = okay_put(out, n, &at, t->tm_hour < 12 ? "AM" : "PM", 0);
        else if (c == 'r') {
            ok = okay_put_num(out, n, &at, t->tm_hour % 12 == 0 ? 12 : t->tm_hour % 12, 2, '0') &&
                 okay_put(out, n, &at, ":", 0) && okay_put_num(out, n, &at, t->tm_min, 2, '0') &&
                 okay_put(out, n, &at, ":", 0) && okay_put_num(out, n, &at, t->tm_sec, 2, '0') &&
                 okay_put(out, n, &at, t->tm_hour < 12 ? " AM" : " PM", 0);
        } else if (c == 'R') {
            ok = okay_put_num(out, n, &at, t->tm_hour, 2, '0') && okay_put(out, n, &at, ":", 0) &&
                 okay_put_num(out, n, &at, t->tm_min, 2, '0');
        } else if (c == 'S') ok = okay_put_num(out, n, &at, t->tm_sec, 2, '0');
        else if (c == 'T' || c == 'X') {
            ok = okay_put_num(out, n, &at, t->tm_hour, 2, '0') && okay_put(out, n, &at, ":", 0) &&
                 okay_put_num(out, n, &at, t->tm_min, 2, '0') && okay_put(out, n, &at, ":", 0) &&
                 okay_put_num(out, n, &at, t->tm_sec, 2, '0');
        } else if (c == 'u') ok = okay_put_num(out, n, &at, t->tm_wday == 0 ? 7 : t->tm_wday, 1, '0');
        else if (c == 'w') ok = okay_put_num(out, n, &at, t->tm_wday, 1, '0');
        else if (c == 'U') ok = okay_put_num(out, n, &at, (t->tm_yday + 7 - t->tm_wday) / 7, 2, '0');
        else if (c == 'W') ok = okay_put_num(out, n, &at, (t->tm_yday + 7 - (t->tm_wday + 6) % 7) / 7, 2, '0');
        else if (c == 'V') ok = okay_put_num(out, n, &at, okay_iso_week(t, &iso_year), 2, '0');
        else if (c == 'y') ok = okay_put_num(out, n, &at, (1900 + (long long)t->tm_year) % 100, 2, '0');
        else if (c == 'Y') ok = okay_put_num(out, n, &at, 1900 + (long long)t->tm_year, 1, '0');
        else if (c == 'z') {
            /* The offset from UTC, east positive, as +hhmm: -(Bias + StandardBias or DaylightBias) minutes; Bias is at
             * offset 0 of TIME_ZONE_INFORMATION, StandardBias at 84, DaylightBias at 168. */
            unsigned char info[176];
            int bias;
            int off;
            int k;
            for (k = 0; k < 176; k = k + 1) info[k] = 0;
            GetTimeZoneInformation(info);
            bias = *(int *)(info + 0) + (t->tm_isdst > 0 ? *(int *)(info + 168) : *(int *)(info + 84));
            off = -bias;
            ok = okay_put(out, n, &at, off < 0 ? "-" : "+", 0);
            if (off < 0) off = -off;
            ok = ok && okay_put_num(out, n, &at, off / 60, 2, '0') && okay_put_num(out, n, &at, off % 60, 2, '0');
        }
        else if (c == 'Z') {
            /* The time zone's name (Round 43; before, nothing): Windows' StandardName (offset 4 of
             * TIME_ZONE_INFORMATION, 32 UTF-16 units) or DaylightName (offset 88) for tm_isdst > 0, as Microsoft's
             * runtime takes it when TZ is not set; a unit outside ASCII is written as '?'. */
            unsigned char info[176];
            unsigned short *name;
            char narrow[33];
            int k;
            for (k = 0; k < 176; k = k + 1) info[k] = 0;
            GetTimeZoneInformation(info);
            name = (unsigned short *)(info + (t->tm_isdst > 0 ? 88 : 4));
            for (k = 0; k < 32 && name[k]; k = k + 1) narrow[k] = name[k] < 128 ? (char)name[k] : '?';
            narrow[k] = 0;
            ok = okay_put(out, n, &at, narrow, 0);
        }
        else if (c == '%') ok = okay_put(out, n, &at, "%", 0);
        else ok = okay_put(out, n, &at, "?", 0);
    }
    if (!ok) return 0;
    out[at] = 0;
    return at;
}
