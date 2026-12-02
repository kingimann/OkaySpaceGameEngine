// okay-winrun's msvcrt: math and time (msvcrt.hpp says how the C runtime files were written).
//
// Math: each function is the C standard's, computed by the host's math library; a domain or range error sets errno to
// EDOM (33) or ERANGE (34) as Microsoft documents. The float versions (sinf, ...) are the x64 runtime's.
// Time: written from Microsoft's documentation of time / _time64, clock (milliseconds since the process started,
// CLOCKS_PER_SEC = 1000), _gmtime64 / _localtime64 and their _s forms (struct tm; a negative time or one past
// 3000-12-31 23:59:59 is refused with EINVAL), _mktime64 / _mkgmtime64 (fields are normalized), _ftime64
// (struct __timeb64), asctime / ctime ("Wed Jan 02 02:03:55 1980\n"), and strftime / wcsftime (the directives
// Microsoft lists for its "C" locale, with the # flag: no leading zeros, or the long date for %#c and %#x; any other
// directive is an invalid parameter: 0 and EINVAL). Wine as a black box showed that %#c has no comma before the time and
// that %Z / %z name the zone by its Windows name: under UTC that is "Greenwich Standard Time".
#include "msvcrt.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <sys/time.h>

namespace okaywinrun {
namespace crt {

namespace {

// ---- math ----

constexpr int kEDOM = 33;

template <typename T>
T Checked(T v) {
    if (errno == EDOM) Errno() = kEDOM;
    else if (errno == ERANGE) Errno() = kERANGE;
    return v;
}
#define MATH1(Name, fn) double MSABI Name(double x) { errno = 0; return Checked(std::fn(x)); }
#define MATH2(Name, fn) double MSABI Name(double x, double y) { errno = 0; return Checked(std::fn(x, y)); }
#define MATH1F(Name, fn) float MSABI Name(float x) { errno = 0; return Checked(std::fn(x)); }
#define MATH2F(Name, fn) float MSABI Name(float x, float y) { errno = 0; return Checked(std::fn(x, y)); }
MATH1(Sin, sin) MATH1(Cos, cos) MATH1(Tan, tan) MATH1(Asin, asin) MATH1(Acos, acos) MATH1(Atan, atan)
MATH1(Sinh, sinh) MATH1(Cosh, cosh) MATH1(Tanh, tanh) MATH1(Exp, exp) MATH1(Log, log) MATH1(Log10, log10)
MATH1(Sqrt, sqrt) MATH1(Ceil, ceil) MATH1(Floor, floor) MATH1(Fabs, fabs) MATH1(Logb, logb)
MATH2(Atan2, atan2) MATH2(Pow, pow) MATH2(Fmod, fmod) MATH2(Hypot, hypot) MATH2(Copysign, copysign)
MATH2(Nextafter, nextafter)
MATH1F(SinF, sin) MATH1F(CosF, cos) MATH1F(TanF, tan) MATH1F(AsinF, asin) MATH1F(AcosF, acos) MATH1F(AtanF, atan)
MATH1F(SinhF, sinh) MATH1F(CoshF, cosh) MATH1F(TanhF, tanh) MATH1F(ExpF, exp) MATH1F(LogF, log)
MATH1F(Log10F, log10) MATH1F(SqrtF, sqrt) MATH1F(CeilF, ceil) MATH1F(FloorF, floor)
MATH2F(Atan2F, atan2) MATH2F(PowF, pow) MATH2F(FmodF, fmod)
#undef MATH1
#undef MATH2
#undef MATH1F
#undef MATH2F

double MSABI Ldexp(double x, int e) { errno = 0; return Checked(std::ldexp(x, e)); }
double MSABI Frexp(double x, int* e) { return std::frexp(x, e); }
double MSABI Modf(double x, double* ip) { return std::modf(x, ip); }
float MSABI ModfF(float x, float* ip) { return std::modf(x, ip); }
int MSABI IsNan(double x) { return std::isnan(x) ? 1 : 0; }
int MSABI Finite(double x) { return std::isfinite(x) ? 1 : 0; }
double MSABI ChgSign(double x) { return -x; }

// ---- time ----

constexpr int64_t kMaxTime64 = 32535215999LL;  // 3000-12-31 23:59:59 UTC, the largest time Microsoft accepts

MsTm FromLinux(const struct tm& t) {
    return MsTm{t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year, t.tm_wday, t.tm_yday, t.tm_isdst > 0 ? 1 : 0};
}
struct tm ToLinux(const MsTm& m) {
    struct tm t{};
    t.tm_sec = m.tm_sec; t.tm_min = m.tm_min; t.tm_hour = m.tm_hour; t.tm_mday = m.tm_mday; t.tm_mon = m.tm_mon;
    t.tm_year = m.tm_year; t.tm_wday = m.tm_wday; t.tm_yday = m.tm_yday; t.tm_isdst = m.tm_isdst;
    return t;
}

int64_t MSABI Time64(int64_t* out) {
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    if (out) *out = now;
    return now;
}
int32_t MSABI Time32(int32_t* out) {
    const int32_t now = static_cast<int32_t>(std::time(nullptr));
    if (out) *out = now;
    return now;
}

const auto gStart = std::chrono::steady_clock::now();
int32_t MSABI Clock() {
    return static_cast<int32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - gStart).count());
}

// 0, or EINVAL for a time Microsoft refuses.
int Broken(int64_t t, bool local, MsTm& out) {
    if (t < 0 || t > kMaxTime64) return kEINVAL;
    const time_t tt = static_cast<time_t>(t);
    struct tm parts;
    if (!(local ? localtime_r(&tt, &parts) : gmtime_r(&tt, &parts))) return kEINVAL;
    out = FromLinux(parts);
    return 0;
}

MsTm& StaticTm() {
    static thread_local MsTm tm;
    return tm;
}

MsTm* BrokenStatic(const int64_t* t, bool local) {
    if (!t) { Errno() = kEINVAL; return nullptr; }
    const int e = Broken(*t, local, StaticTm());
    if (e) {  // the shared result becomes all -1, as the _s forms document (Wine shows the same for these)
        std::memset(&StaticTm(), 0xFF, sizeof(MsTm));
        Errno() = e;
        return nullptr;
    }
    return &StaticTm();
}

MsTm* MSABI Gmtime64(const int64_t* t) { return BrokenStatic(t, false); }
MsTm* MSABI Localtime64(const int64_t* t) { return BrokenStatic(t, true); }
MsTm* MSABI Gmtime32(const int32_t* t) { if (!t) return nullptr; const int64_t v = *t; return BrokenStatic(&v, false); }
MsTm* MSABI Localtime32(const int32_t* t) { if (!t) return nullptr; const int64_t v = *t; return BrokenStatic(&v, true); }

int BrokenInto(MsTm* out, const int64_t* t, bool local) {
    if (!out || !t) return Errno() = kEINVAL;
    const int e = Broken(*t, local, *out);
    if (e) { std::memset(out, 0xFF, sizeof *out); return Errno() = e; }  // documented: every field becomes -1
    return 0;
}
int MSABI Gmtime64S(MsTm* out, const int64_t* t) { return BrokenInto(out, t, false); }
int MSABI Localtime64S(MsTm* out, const int64_t* t) { return BrokenInto(out, t, true); }

int64_t MakeTime(MsTm* m, bool local) {
    if (!m) { Errno() = kEINVAL; return -1; }
    struct tm t = ToLinux(*m);
    const time_t r = local ? mktime(&t) : timegm(&t);
    if (r == static_cast<time_t>(-1) || r < 0 || r > kMaxTime64) { Errno() = kEINVAL; return -1; }
    *m = FromLinux(t);
    return static_cast<int64_t>(r);
}
int64_t MSABI Mktime64(MsTm* m) { return MakeTime(m, true); }
int64_t MSABI Mkgmtime64(MsTm* m) { return MakeTime(m, false); }
int32_t MSABI Mktime32(MsTm* m) { return static_cast<int32_t>(MakeTime(m, true)); }
double MSABI Difftime64(int64_t a, int64_t b) { return static_cast<double>(a - b); }

// struct __timeb64 { __time64_t time; unsigned short millitm; short timezone; short dstflag; }
struct MsTimeb64 {
    int64_t time;
    uint16_t millitm;
    int16_t timezone, dstflag;
};
void MSABI Ftime64(MsTimeb64* out) {
    if (!out) return;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    const time_t now = tv.tv_sec;
    struct tm parts;
    localtime_r(&now, &parts);
    out->time = tv.tv_sec;
    out->millitm = static_cast<uint16_t>(tv.tv_usec / 1000);
    out->timezone = static_cast<int16_t>(-parts.tm_gmtoff / 60 + (parts.tm_isdst > 0 ? 60 : 0));
    out->dstflag = static_cast<int16_t>(parts.tm_isdst > 0);
}

void MSABI Tzset() { tzset(); }

const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const char* const kMonths[] = {"January", "February", "March", "April", "May", "June", "July", "August",
                               "September", "October", "November", "December"};

bool TmValid(const MsTm& t) {
    return t.tm_sec >= 0 && t.tm_sec <= 59 && t.tm_min >= 0 && t.tm_min <= 59 && t.tm_hour >= 0 && t.tm_hour <= 23 &&
           t.tm_mday >= 1 && t.tm_mday <= 31 && t.tm_mon >= 0 && t.tm_mon <= 11 && t.tm_year >= 0 &&
           t.tm_wday >= 0 && t.tm_wday <= 6 && t.tm_yday >= 0 && t.tm_yday <= 365;
}

// asctime's 26 characters: "Www Mmm dd hh:mm:ss yyyy\n".
std::string AscText(const MsTm& t) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.3s %.3s %02d %02d:%02d:%02d %d\n", kDays[t.tm_wday], kMonths[t.tm_mon], t.tm_mday,
                  t.tm_hour, t.tm_min, t.tm_sec, t.tm_year + 1900);
    return buf;
}

char* KeepText(const std::string& s) {
    static thread_local char buf[64];
    std::snprintf(buf, sizeof buf, "%s", s.c_str());
    return buf;
}

char* MSABI Asctime(const MsTm* t) {
    if (!t || !TmValid(*t)) { Errno() = kEINVAL; return nullptr; }
    return KeepText(AscText(*t));
}
char* MSABI Ctime64(const int64_t* t) {
    MsTm m;
    if (!t || Broken(*t, true, m)) { Errno() = kEINVAL; return nullptr; }
    return KeepText(AscText(m));
}

// The zone's name for %Z / %z: Windows names zones by long names; UTC (no offset, no daylight time) is
// "Greenwich Standard Time", as Wine reports it. Other zones use the host's abbreviation.
std::string ZoneName(const MsTm& t) {
    tzset();
    const time_t now = std::time(nullptr);
    struct tm parts;
    localtime_r(&now, &parts);
    if (parts.tm_gmtoff == 0 && daylight == 0) return "Greenwich Standard Time";
    return tzname[t.tm_isdst > 0 ? 1 : 0];
}

void Number(std::string& out, int v, int width, bool noPad) {
    std::string s = std::to_string(v);
    if (!noPad) while (static_cast<int>(s.size()) < width) s.insert(s.begin(), '0');
    out += s;
}

}  // namespace

bool FormatTime(std::string& out, const char* f, const MsTm& t) {
    for (; *f; ++f) {
        if (*f != '%') { out += *f; continue; }
        ++f;
        const bool alt = *f == '#';
        if (alt) ++f;
        switch (*f) {
            case 'a': if (t.tm_wday < 0 || t.tm_wday > 6) return false; out.append(kDays[t.tm_wday], 3); break;
            case 'A': if (t.tm_wday < 0 || t.tm_wday > 6) return false; out += kDays[t.tm_wday]; break;
            case 'b': if (t.tm_mon < 0 || t.tm_mon > 11) return false; out.append(kMonths[t.tm_mon], 3); break;
            case 'B': if (t.tm_mon < 0 || t.tm_mon > 11) return false; out += kMonths[t.tm_mon]; break;
            case 'c':
                if (alt) { if (!FormatTime(out, "%#x %H:%M:%S", t)) return false; }
                else if (!FormatTime(out, "%m/%d/%y %H:%M:%S", t)) return false;
                break;
            case 'x':
                // The "C" locale's long date is "dddd, MMMM dd, yyyy": the day keeps its leading zero (round 7: was
                // "%#d"; Wine and okay-ms's own runtime both print "November 04").
                if (alt) { if (!FormatTime(out, "%A, %B %d, %Y", t)) return false; }
                else if (!FormatTime(out, "%m/%d/%y", t)) return false;
                break;
            case 'X': if (!FormatTime(out, "%H:%M:%S", t)) return false; break;
            case 'd': Number(out, t.tm_mday, 2, alt); break;
            case 'H': Number(out, t.tm_hour, 2, alt); break;
            case 'I': Number(out, t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12, 2, alt); break;
            case 'j': Number(out, t.tm_yday + 1, 3, alt); break;
            case 'm': Number(out, t.tm_mon + 1, 2, alt); break;
            case 'M': Number(out, t.tm_min, 2, alt); break;
            case 'p': out += t.tm_hour < 12 ? "AM" : "PM"; break;
            case 'S': Number(out, t.tm_sec, 2, alt); break;
            case 'U': Number(out, (t.tm_yday + 7 - t.tm_wday) / 7, 2, alt); break;
            case 'W': Number(out, (t.tm_yday + 7 - (t.tm_wday + 6) % 7) / 7, 2, alt); break;
            case 'w': Number(out, t.tm_wday, 1, alt); break;
            case 'y': Number(out, (t.tm_year + 1900) % 100, 2, alt); break;
            case 'Y': Number(out, t.tm_year + 1900, 1, alt); break;
            case 'z': case 'Z': out += ZoneName(t); break;
            case '%': out += '%'; break;
            default: return false;
        }
    }
    return true;
}

namespace {

size_t MSABI Strftime(char* buffer, size_t size, const char* format, const MsTm* t) {
    if (!buffer || !format || !t || size == 0) { Errno() = kEINVAL; return 0; }
    std::string out;
    if (!FormatTime(out, format, *t)) { buffer[0] = 0; Errno() = kEINVAL; return 0; }
    if (out.size() + 1 > size) { buffer[0] = 0; Errno() = kERANGE; return 0; }
    std::memcpy(buffer, out.c_str(), out.size() + 1);
    return out.size();
}

size_t MSABI Wcsftime(char16_t* buffer, size_t size, const char16_t* format, const MsTm* t) {
    if (!buffer || !format || !t || size == 0) { Errno() = kEINVAL; return 0; }
    std::string out;
    if (!FormatTime(out, Utf16ToUtf8(format).c_str(), *t)) { buffer[0] = 0; Errno() = kEINVAL; return 0; }
    const std::u16string w = Utf8ToUtf16(out);
    if (w.size() + 1 > size) { buffer[0] = 0; Errno() = kERANGE; return 0; }
    std::memcpy(buffer, w.c_str(), (w.size() + 1) * sizeof(char16_t));
    return w.size();
}

#define X(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(fn)}
const Export kMath[] = {
    X("sin", &Sin), X("cos", &Cos), X("tan", &Tan), X("asin", &Asin), X("acos", &Acos), X("atan", &Atan),
    X("sinh", &Sinh), X("cosh", &Cosh), X("tanh", &Tanh), X("exp", &Exp), X("log", &Log), X("log10", &Log10),
    X("sqrt", &Sqrt), X("ceil", &Ceil), X("floor", &Floor), X("fabs", &Fabs), X("_logb", &Logb), X("atan2", &Atan2),
    X("pow", &Pow), X("fmod", &Fmod), X("_hypot", &Hypot), X("hypot", &Hypot), X("_copysign", &Copysign),
    X("_nextafter", &Nextafter), X("sinf", &SinF), X("cosf", &CosF), X("tanf", &TanF), X("asinf", &AsinF),
    X("acosf", &AcosF), X("atanf", &AtanF), X("sinhf", &SinhF), X("coshf", &CoshF), X("tanhf", &TanhF),
    X("expf", &ExpF), X("logf", &LogF), X("log10f", &Log10F), X("sqrtf", &SqrtF), X("ceilf", &CeilF),
    X("floorf", &FloorF), X("atan2f", &Atan2F), X("powf", &PowF), X("fmodf", &FmodF), X("ldexp", &Ldexp),
    X("frexp", &Frexp), X("modf", &Modf), X("modff", &ModfF), X("_isnan", &IsNan), X("_finite", &Finite),
    X("_chgsign", &ChgSign),
    X("time", &Time64), X("_time64", &Time64), X("_time32", &Time32), X("clock", &Clock),
    X("_gmtime64", &Gmtime64), X("gmtime", &Gmtime64), X("_localtime64", &Localtime64), X("localtime", &Localtime64),
    X("_gmtime32", &Gmtime32), X("_localtime32", &Localtime32), X("_gmtime64_s", &Gmtime64S),
    X("_localtime64_s", &Localtime64S), X("_mktime64", &Mktime64), X("mktime", &Mktime64), X("_mktime32", &Mktime32),
    X("_mkgmtime64", &Mkgmtime64), X("_difftime64", &Difftime64), X("_ftime64", &Ftime64), X("_tzset", &Tzset),
    X("asctime", &Asctime), X("ctime", &Ctime64), X("_ctime64", &Ctime64), X("strftime", &Strftime),
    X("wcsftime", &Wcsftime),
};
#undef X
const RegisterExports<sizeof(kMath) / sizeof(kMath[0])> gMath(kMath);

}  // namespace
}  // namespace crt
}  // namespace okaywinrun
