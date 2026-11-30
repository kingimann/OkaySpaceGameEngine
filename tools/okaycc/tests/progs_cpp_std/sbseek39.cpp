// streambuf's public members ([streambuf.pub.buffer], [streambuf.pub.get], [streambuf.pub.put]): pubseekoff,
// pubseekpos, pubsync, sgetc, sbumpc, snextc, sgetn, sputc, sputn on string buffers.
#include <cstdio>
#include <sstream>
#include <string>
int main() {
    std::istringstream in("hello world 42");
    std::string w;
    in >> w;
    long at = (long)in.rdbuf()->pubseekoff(0, std::ios::cur, std::ios::in);
    std::printf("%s %ld\n", w.c_str(), at);
    std::streambuf *sb = in.rdbuf();
    char c1 = (char)sb->sgetc();
    char c2 = (char)sb->sbumpc();
    char c3 = (char)sb->snextc();
    std::printf("%c %c %c\n", c1, c2, c3);
    long p = (long)sb->pubseekpos(6, std::ios::in);
    char buf[6] = {0};
    long n = (long)sb->sgetn(buf, 5);
    std::printf("%ld %ld %s\n", p, n, buf);
    long e = (long)sb->pubseekoff(0, std::ios::end, std::ios::in);
    std::printf("%ld %d\n", e, sb->sgetc() == EOF ? 1 : 0);
    std::ostringstream out;
    out.rdbuf()->sputn("abc", 3);
    out.rdbuf()->sputc('d');
    out.rdbuf()->pubseekoff(1, std::ios::beg, std::ios::out);
    out << "X";
    std::printf("%s\n", out.str().c_str());
    std::stringstream both("0123456789");
    long b = (long)both.rdbuf()->pubseekoff(3, std::ios::beg);
    char c = 0;
    both.get(c);
    std::printf("%ld %c %d\n", b, c, both.rdbuf()->pubsync());
    return 0;
}
