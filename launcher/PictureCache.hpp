#pragma once
// The keys of the launcher's picture caches (cover art and avatars, CoverArtAvatars.cpp) and forgetting a picture in them. A picture
// drawn small is cached as a copy averaged down to about its drawn size, under "<path or URL>#<long side>" beside the copy as loaded
// (plain "<path or URL>"); forgetting a picture (its file changed, a new avatar was saved) must forget every copy.
#include <cstddef>
#include <map>
#include <string>

namespace okl {

/// The cache key of a picture's copy averaged down to `level` pixels on its long side; 0 = the copy as loaded.
inline std::string PictureCacheKey(const std::string& base, int level) {
    return level ? base + "#" + std::to_string(level) : base;
}

/// Forget the picture `base` in each of `count` caches (one per render slot); `release(slot, texture)` gets every texture that goes
/// (null entries, "no picture", are only erased). Returns how many entries were removed.
template <class Tex, class Release>
int DropPicture(std::map<std::string, Tex>* caches, int count, const std::string& base, Release release) {
    // "<base>" and "<base>#<digits>" sort together from "<base>" on (every key starting with base does); other keys in that run
    // (a longer path, "<base>#tag") are another picture and stay.
    auto isCopy = [&](const std::string& key) {
        if (key.size() == base.size()) return true;
        if (key[base.size()] != '#' || key.size() == base.size() + 1) return false;
        for (std::size_t k = base.size() + 1; k < key.size(); ++k) if (key[k] < '0' || key[k] > '9') return false;
        return true;
    };
    int removed = 0;
    for (int i = 0; i < count; ++i)
        for (auto it = caches[i].lower_bound(base); it != caches[i].end() && it->first.compare(0, base.size(), base) == 0;) {
            if (!isCopy(it->first)) { ++it; continue; }
            if (it->second) release(i, it->second);
            it = caches[i].erase(it);
            ++removed;
        }
    return removed;
}

} // namespace okl
