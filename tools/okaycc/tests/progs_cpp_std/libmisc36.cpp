// Library members the engine uses: directory_entry(p, ec) and last_write_time(ec) ([fs.dir.entry.cons]
// p3, [fs.dir.entry.obs]; Core/AssetDatabase.cpp), basic_string<char16_t>::append(s, pos, n)
// ([string.append] p3; JavaScript/JsLibObject.cpp), deque::insert(pos, first, last)
// ([sequence.reqmts]; Platform/OwnLinuxAudio.cpp), a number times a duration
// ([time.duration.nonmember] p6).
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <string>
#include <system_error>
int main() {
    std::error_code ec;
    std::filesystem::directory_entry e(std::filesystem::path("/nonexistent/okaycc36"), ec);
    std::printf("%d %d\n", (int)e.exists(), (int)(bool)ec);
    std::filesystem::directory_entry root(std::filesystem::path("/"), ec);
    auto t = root.last_write_time(ec);
    std::printf("%d %d\n", (int)(bool)ec, (int)(t.time_since_epoch().count() != 0));
    std::u16string s = u"abcdef", out;
    out.append(s, 2, 3);
    out.append(s, 5, 9);
    std::printf("%zu %d %d\n", out.size(), (int)out[0], (int)out[3]);
    std::deque<unsigned char> q{1, 2};
    const unsigned char b[3] = {7, 8, 9};
    q.insert(q.end(), b, b + 3);
    q.insert(q.begin() + 1, b, b + 2);
    for (unsigned char c : q) std::printf("%d ", (int)c);
    std::printf("\n");
    const auto period = std::chrono::milliseconds(5);
    auto twice = 2 * period;
    std::printf("%ld %d\n", (long)twice.count(), (int)(twice > period));
    return 0;
}
