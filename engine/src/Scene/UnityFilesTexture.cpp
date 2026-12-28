// Unity project import, pictures: what a material's texture reference names. Today that is a picture file of the
// project (.png, .jpg ...), which is listed to be copied.
//
// Written from: the observable layout of Unity's text files (a texture reference `{fileID, guid, type}`, the guid
// of a picture file in its `.meta` file). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include <string>

namespace okay::unityfiles::detail {

void UsePictureFile(Ctx& c, const std::string& rel) { UseAsset(c, rel); }

std::string TexturePath(Ctx& c, const Node& ref) {
    const std::string guid = ref["guid"].Str();
    if (guid.empty() || !c.index) return std::string();
    const std::string path = c.index->PathOf(guid);
    if (!path.empty()) UsePictureFile(c, path);
    return path;
}

}  // namespace okay::unityfiles::detail
