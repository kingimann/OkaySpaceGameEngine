// "Did you mean" (Diag.hpp, design note 117): the closest name by edit distance. Written from the textbook definition
// of the edit distance with swaps of neighbours (the dynamic-programming table over the two words). Our own code.
#include "Diag.hpp"

#include <algorithm>
#include <cctype>

namespace okayscript {
namespace native {

namespace {

// The fewest single-letter edits (add, remove, change, swap two neighbours) that turn a into b; more than `most`
// is given as most + 1.
// dup-allow: the engine's script::checker_detail::EditDistance cannot be linked here (this compiler is built alone);
// listed in docs/engine/shared_code.md
int Distance(const std::string& a, const std::string& b, int most) {
    const int n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
    if (n - m > most || m - n > most) return most + 1;
    std::vector<int> prev2(static_cast<std::size_t>(m) + 1), prev(static_cast<std::size_t>(m) + 1),
        cur(static_cast<std::size_t>(m) + 1);
    for (int j = 0; j <= m; ++j) prev[static_cast<std::size_t>(j)] = j;
    for (int i = 1; i <= n; ++i) {
        cur[0] = i;
        int best = cur[0];
        for (int j = 1; j <= m; ++j) {
            const std::size_t J = static_cast<std::size_t>(j);
            const int same = a[static_cast<std::size_t>(i - 1)] == b[J - 1] ? 0 : 1;
            int v = std::min({prev[J] + 1, cur[J - 1] + 1, prev[J - 1] + same});
            if (i > 1 && j > 1 && a[static_cast<std::size_t>(i - 1)] == b[J - 2] && a[static_cast<std::size_t>(i - 2)] == b[J - 1])
                v = std::min(v, prev2[J - 2] + 1);
            cur[J] = v;
            best = std::min(best, v);
        }
        if (best > most) return most + 1;
        prev2.swap(prev);
        prev.swap(cur);
    }
    return prev[static_cast<std::size_t>(m)];
}

}  // namespace

std::string ClosestName(const std::string& word, const std::vector<std::string>& names) {
    if (word.empty()) return "";
    const int most = word.size() <= 4 ? 1 : word.size() <= 8 ? 2 : 3;
    std::string lowWord = word;
    for (char& c : lowWord) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    int best = most + 1, second = most + 1;
    const std::string* bestName = nullptr;
    for (const std::string& n : names) {
        if (n.empty() || n == word || n.find('$') != std::string::npos) continue;
        if (bestName && *bestName == n) continue;  // the same name listed twice
        std::string low = n;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        // the same word in other capitals is the closest there is
        const int d = low == lowWord ? 0 : std::max(1, Distance(word, n, most));
        if (d < best) {
            second = best;
            best = d;
            bestName = &n;
        } else if (d < second) {
            second = d;
        }
    }
    if (!bestName || best > most || second == best) return "";
    // a short word must share its first letter: `a` is not a likely slip for `b`
    if (word.size() <= 2 && std::tolower(static_cast<unsigned char>(word[0])) != std::tolower(static_cast<unsigned char>((*bestName)[0])))
        return "";
    return *bestName;
}

}  // namespace native
}  // namespace okayscript
