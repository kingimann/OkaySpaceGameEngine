// std::num_get and std::num_put facets of the program's own in a locale, imbued in a stream
// ([locale.cons] p8, [locale.num.get], [locale.nm.put], [facet.num.get.virtuals],
// [facet.num.put.virtuals], [istream.formatted.arithmetic], [ostream.inserters.arithmetic]).
#include <cstdio>
#include <cctype>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
// Reads "nan" and "inf" as well as numbers (the engine's TolerantNumGet, in small).
class Tolerant : public std::num_get<char> {
public:
    explicit Tolerant(std::size_t refs) : std::num_get<char>(refs) {}
protected:
    using std::num_get<char>::do_get;
    iter_type do_get(iter_type in, iter_type end, std::ios_base &str, std::ios_base::iostate &err, float &v) const override {
        return Get(in, end, str, err, v);
    }
    iter_type do_get(iter_type in, iter_type end, std::ios_base &str, std::ios_base::iostate &err, double &v) const override {
        return Get(in, end, str, err, v);
    }
private:
    template <class F>
    iter_type Get(iter_type in, iter_type end, std::ios_base &str, std::ios_base::iostate &err, F &v) const {
        bool neg = false;
        if (in != end && (*in == '-' || *in == '+')) {
            neg = (*in == '-');
            ++in;
        }
        if (in != end && (*in == 'n' || *in == 'i')) {
            std::string word;
            while (in != end && std::isalpha(static_cast<unsigned char>(*in))) {
                word += static_cast<char>(*in);
                ++in;
            }
            if (word == "nan") v = std::numeric_limits<F>::quiet_NaN();
            else if (word == "inf") v = std::numeric_limits<F>::infinity();
            else {
                v = 0;
                err |= std::ios_base::failbit;
                return in;
            }
            if (neg) v = -v;
            if (in == end) err |= std::ios_base::eofbit;
            return in;
        }
        iter_type r = std::num_get<char>::do_get(in, end, str, err, v);
        if (neg && !(err & std::ios_base::failbit)) v = -v;
        return r;
    }
};
// Writes a double that is exactly a float with "f" after it (a num_put override).
class Marked : public std::num_put<char> {
public:
    explicit Marked(std::size_t refs) : std::num_put<char>(refs) {}
protected:
    iter_type do_put(iter_type out, std::ios_base &str, char fill, double v) const override {
        out = std::num_put<char>::do_put(out, str, fill, v);
        if (static_cast<double>(static_cast<float>(v)) == v) *out++ = 'f';
        return out;
    }
};
static void show(const char *text) {
    static const std::locale *loc = new std::locale(std::locale::classic(), new Tolerant(0));
    std::istringstream in(text);
    in.imbue(*loc);
    float a = 1, b = 1;
    double c = 1;
    int i = 7;
    in >> a >> b >> c >> i;
    std::printf("%s: %d %d %d %d | %g %g %g %d\n", text, a != a ? 1 : 0, b > 1e30f ? 1 : b < -1e30f ? -1 : 0,
                (int)in.fail(), (int)in.eof(), a == a ? (double)a : 0.0, (b > -1e30f && b < 1e30f) ? (double)b : 0.0, c, i);
}
int main() {
    show("nan -inf 2.5 42");
    show("1.25 inf -3e2 -17");
    show("0.5 1e3 7 0x1f");
    show("nan --5 1 2");
    show("1 2 3 99999999999");
    std::istringstream plain("nan");
    double d = 5;
    plain >> d;
    std::printf("plain %g %d\n", d, (int)plain.fail());
    std::ostringstream out;
    out.imbue(std::locale(std::locale::classic(), new Marked(0)));
    out << 0.5 << ' ' << 0.1 << ' ' << 3.0f << ' ' << 12 << ' ' << true << ' ';
    out.width(8);
    out.fill('*');
    out << 2.25;
    out << '|';
    out.width(6);
    out << std::left << -42 << '|' << std::hex << 255L << '|' << std::boolalpha << false;
    std::printf("%s\n", out.str().c_str());
    std::istringstream hx("ff 0x10 017");
    hx.imbue(std::locale(std::locale::classic(), new Tolerant(0)));
    long h1 = 0, h2 = 0, h3 = 0;
    hx >> std::hex >> h1 >> h2 >> std::oct >> h3;
    std::printf("%ld %ld %ld %d\n", h1, h2, h3, (int)hx.fail());
    return 0;
}
