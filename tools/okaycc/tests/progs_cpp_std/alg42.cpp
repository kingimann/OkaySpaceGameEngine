// Round 42: the algorithms added to <algorithm> (for_each, copy_if, merge, set_difference,
// next_permutation, ...), compared with g++.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <iterator>
#include <string>
#include <vector>
static void show(const char *what, const std::vector<int> &v) {
    std::printf("%s:", what);
    for (int x : v) std::printf(" %d", x);
    std::printf("\n");
}
int main() {
    std::vector<int> a = {1, 3, 5, 7, 9}, b = {2, 3, 4, 9, 10};
    std::vector<int> out;
    std::merge(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
    show("merge", out);
    out.clear();
    std::merge(a.rbegin(), a.rend(), b.rbegin(), b.rend(), std::back_inserter(out), std::greater<int>());
    show("merge>", out);
    out.clear();
    std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
    show("diff", out);
    out.clear();
    std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
    show("symdiff", out);
    std::vector<int> sub = {3, 9};
    std::printf("includes %d %d\n", (int)std::includes(a.begin(), a.end(), sub.begin(), sub.end()),
                (int)std::includes(b.begin(), b.end(), a.begin(), a.end()));
    out.clear();
    std::copy_if(b.begin(), b.end(), std::back_inserter(out), [](int x) { return x % 2 == 0; });
    show("copy_if", out);
    int sum = 0;
    std::for_each(a.begin(), a.end(), [&](int x) { sum += x; });
    std::printf("sum %d\n", sum);
    std::printf("find_if_not %d\n", *std::find_if_not(a.begin(), a.end(), [](int x) { return x < 5; }));
    std::vector<int> f(5);
    std::fill_n(f.begin(), 3, 4);
    int n = 0;
    std::generate(f.begin() + 3, f.end(), [&] { return ++n * 10; });
    show("fill_n+generate", f);
    std::vector<int> p = {1, 2, 3};
    int perms = 0;
    do {
        ++perms;
        std::printf("%d%d%d ", p[0], p[1], p[2]);
    } while (std::next_permutation(p.begin(), p.end()));
    std::printf("| %d back to %d%d%d\n", perms, p[0], p[1], p[2]);
    std::prev_permutation(p.begin(), p.end());
    show("prev", p);
    std::vector<int> q = {5, 1, 4, 2, 3, 6};
    auto mid = std::partition(q.begin(), q.end(), [](int x) { return x % 2 == 0; });
    std::printf("partition %d %d\n", (int)(mid - q.begin()), (int)std::is_partitioned(q.begin(), q.end(), [](int x) { return x % 2 == 0; }));
    std::sort(q.begin(), q.end());
    std::printf("sorted %d %d\n", (int)std::is_sorted(q.begin(), q.end()), (int)std::is_sorted(b.rbegin(), b.rend()));
    auto er = std::equal_range(q.begin(), q.end(), 4);
    std::printf("equal_range %d %d\n", (int)(er.first - q.begin()), (int)(er.second - q.begin()));
    auto mm = std::minmax_element(b.begin(), b.end());
    std::printf("minmax %d %d\n", *mm.first, *mm.second);
    std::string s1 = "apple", s2 = "apricot";
    std::printf("lex %d %d\n", (int)std::lexicographical_compare(s1.begin(), s1.end(), s2.begin(), s2.end()),
                (int)std::lexicographical_compare(s2.begin(), s2.end(), s1.begin(), s1.end()));
    std::string hay = "the quick brown fox", needle = "brown";
    std::printf("search %d\n", (int)(std::search(hay.begin(), hay.end(), needle.begin(), needle.end()) - hay.begin()));
    std::vector<int> r(5);
    std::reverse_copy(a.begin(), a.end(), r.begin());
    show("reverse_copy", r);
    std::vector<int> c(7, 0);
    std::copy_backward(a.begin(), a.end(), c.end());
    show("copy_backward", c);
    std::replace_if(c.begin(), c.end(), [](int x) { return x == 0; }, -1);
    show("replace_if", c);
    out.clear();
    std::remove_copy(c.begin(), c.end(), std::back_inserter(out), -1);
    show("remove_copy", out);
    std::printf("min3 %d max3 %d\n", std::min(3, 7, std::greater<int>()), std::max(3, 7, std::greater<int>()));
    std::vector<int> d(3);
    std::copy_n(b.begin(), 3, d.begin());
    show("copy_n", d);
    return 0;
}
