#pragma once

// Resources for OkayLink (round 2): the .rsrc section of an image, built from the resource objects windres (MinGW) or
// cvtres (MSVC) write. Written from Microsoft's "PE Format" document, section "The .rsrc Section" (Resource Directory
// Table, Resource Directory Entries, Resource Directory String, Resource Data Entry) and the x64 relocation list
// (IMAGE_REL_AMD64_ADDR32NB, which the data entries of a resource object use). Our own code.
//
// Every resource object is read into its leaves (type, name, language, bytes, code page); the leaves of all objects are
// merged into one tree (a program and a library may both bring resources), and one new .rsrc section is written. A
// leaf given twice (same type, name and language) keeps the first one, with a warning.

#include "okayms/coff.hpp"
#include "okayms/result.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okayms {

// A resource type, name or language: a number, or a name (UTF-16 code units).
struct ResourceId {
    bool named = false;
    uint32_t id = 0;
    std::u16string name;
    bool operator==(const ResourceId& o) const { return named == o.named && id == o.id && name == o.name; }
};

// "#16", "MYICON" (non-ASCII units as \uXXXX): for messages and okay-pedump.
std::string resource_id_text(const ResourceId& id);

struct ResourceLeaf {
    ResourceId type;
    ResourceId name;
    ResourceId language;
    std::vector<uint8_t> data;
    uint32_t codepage = 0;
    std::string origin;  // the object it came from
};

// True when a section of an object belongs to the image's .rsrc (".rsrc", ".rsrc$01", ".rsrc$02").
bool is_resource_section(const std::string& name);

// The leaves of one object's resource sections. The data entries' addresses are its ADDR32NB relocations.
Result<std::vector<ResourceLeaf>> read_object_resources(const ObjectFile& object);

// The leaves of a finished image's resource directory (`section` holds the bytes from RVA `section_rva` on).
Result<std::vector<ResourceLeaf>> read_image_resources(const std::vector<uint8_t>& section, uint32_t section_rva);

// One object with one ".rsrc" section holding the merged tree. Names sort before numbers, names in upper-case order and
// numbers in increasing order at each level, as the PE Format asks.
ObjectFile build_resource_object(std::vector<ResourceLeaf> leaves, std::string* warnings);

}  // namespace okayms
