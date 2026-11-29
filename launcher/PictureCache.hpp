#pragma once
// The keys of the launcher's picture caches (cover art and avatars, CoverArtAvatars.cpp) and forgetting a picture in them. A picture
// drawn small is cached as a copy averaged down to about its drawn size, under "<path or URL>#<long side>" beside the copy as loaded
// (plain "<path or URL>"); forgetting a picture (its file changed, a new avatar was saved) must forget every copy.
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
    int removed = 0;
    for (int i = 0; i < count; ++i) {
        auto it = caches[i].find(base);
        if (it == caches[i].end()) continue;
        if (it->second) release(i, it->second);
        caches[i].erase(it);
        ++removed;
    }
    return removed;
}

} // namespace okl
