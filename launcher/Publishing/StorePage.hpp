#pragma once
// Publishing Manager: store page drafts and artwork, checked before the admin types them into the Steamworks site (no Web API
// edits store pages or uploads art: that step is Guided). Also a preview layout for the UI to draw (no HTML, no server).
//
// The artwork table is written from Valve's "Store graphical assets" pages (partner.steamgames.com/doc/store/assets, .../standard,
// .../libraryassets, .../community), as of their August 2024 sizes; each slot says whether its facts are confirmed. Image sizes are
// read with the engine's own header reader (okay/Core/ImageDecode.hpp GetImageFileInfo). Text limits are not confirmed from Valve's
// pages, so they are only guidance, never errors. Our own code; no <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"

#include <string>
#include <vector>

namespace okaypub {

enum class SizeRule {
    Exact,         ///< width x height exactly
    AtLeast,       ///< at least width x height, same aspect (screenshots)
    LogoBox,       ///< 1280 wide and/or 720 tall, never more (library logo)
    SquareRange,   ///< square, from minWidth to width (achievement icons)
};

struct ArtSlot {
    const char* id;            ///< "header_capsule", ...
    const char* name;          ///< "Header capsule"
    int width, height;
    int minWidth;              ///< SquareRange: the smallest side
    SizeRule rule;
    const char* formats;       ///< "png,jpg", "png", "jpg", "png,ico"
    bool required;             ///< Valve lists it as required
    bool unverified;           ///< some fact of the slot is from memory
    const char* note;          ///< what Valve asks of the picture
};
const std::vector<ArtSlot>& ArtSlots();
const ArtSlot* FindArtSlot(const std::string& id);

enum class Severity { Ok, Guidance, Error };
const char* SeverityName(Severity s);   ///< "OK", "Advice", "Problem"

struct FileCheck {
    std::string slot;
    std::string path;
    Severity severity = Severity::Ok;
    int width = 0, height = 0;
    std::string format;        ///< "png", "jpg", ... ("" = unknown)
    std::string message;       ///< plain words
};

/// Check one picture for a slot (size, format, aspect). A missing or unreadable file is an Error.
FileCheck CheckArtFile(const ArtSlot& slot, const std::string& path);
/// Every artwork entry, every screenshot (slot "screenshot"), and a line for each required slot with no file.
std::vector<FileCheck> CheckArtwork(const StorePageDraft& page);

struct TextCheck {
    std::string field;         ///< "short_description", "about", "tags", "requirements", "languages", "price"
    Severity severity = Severity::Ok;
    std::string message;
};
/// Required fields are Errors when empty; lengths and counts are Guidance only (not confirmed from Valve's pages).
std::vector<TextCheck> CheckText(const Product& p);

/// A store page preview as blocks in order, for the UI to draw.
struct PreviewBlock {
    std::string kind;          ///< "title", "header_image", "short_description", "tags", "screenshots", "trailers", "about",
                               ///< "requirements", "languages", "price", "status"
    std::string text;
    std::vector<std::string> items;   ///< tags, file paths, requirement lines
};
std::vector<PreviewBlock> Preview(const Product& p);

}  // namespace okaypub
