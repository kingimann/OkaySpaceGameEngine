// OkayLink resources (docs/platform/okaylink.md, "Resources"). Written from Microsoft's "PE Format" document, "The
// .rsrc Section": a tree of Resource Directory Tables (16 bytes: characteristics, time stamp, major and minor version,
// number of name entries, number of ID entries), each followed by its 8-byte entries (a name offset with the high bit
// set or an integer ID; then a subdirectory offset with the high bit set or a data entry offset), Resource Directory
// Strings (a 16-bit length and UTF-16 units) and 16-byte Resource Data Entries (data RVA, size, code page, reserved).
// Offsets in the tree are from the start of the resource section; the data entries hold RVAs. Level 1 is the type, level
// 2 the name, level 3 the language. Our own code.

#include "okayms/link_rsrc.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace okayms {
namespace {

uint16_t rd16(const std::vector<uint8_t>& b, size_t at) {
    return static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
}
uint32_t rd32(const std::vector<uint8_t>& b, size_t at) {
    return static_cast<uint32_t>(b[at]) | (static_cast<uint32_t>(b[at + 1]) << 8) |
           (static_cast<uint32_t>(b[at + 2]) << 16) | (static_cast<uint32_t>(b[at + 3]) << 24);
}
void wr16(std::vector<uint8_t>& b, size_t at, uint16_t v) {
    b[at] = static_cast<uint8_t>(v);
    b[at + 1] = static_cast<uint8_t>(v >> 8);
}
void wr32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

constexpr uint32_t kHigh = 0x80000000u;

// Walks the tree in `tree`. `data_offset` turns a data entry's address field into an offset in `data_source` (or fails).
struct TreeReader {
    const std::vector<uint8_t>& tree;
    const std::vector<uint8_t>& data_source;
    bool (*data_offset)(uint32_t field, const void* context, size_t* out);
    const void* context;
    std::string origin;
    std::vector<ResourceLeaf> leaves;
    std::string error;
    std::set<size_t> visiting;

    bool id_at(uint32_t field, ResourceId* id) {
        if ((field & kHigh) == 0) {
            id->named = false;
            id->id = field;
            return true;
        }
        const size_t at = field & ~kHigh;
        if (at + 2 > tree.size()) return fail("a resource name is outside the section");
        const size_t length = rd16(tree, at);
        if (at + 2 + length * 2 > tree.size()) return fail("a resource name is outside the section");
        id->named = true;
        id->name.clear();
        for (size_t k = 0; k < length; ++k) id->name.push_back(static_cast<char16_t>(rd16(tree, at + 2 + k * 2)));
        return true;
    }
    bool fail(const std::string& what) {
        if (error.empty()) error = what;
        return false;
    }
    // level 0 type, 1 name, 2 language
    bool walk(size_t at, int level, ResourceLeaf path) {
        if (at + 16 > tree.size()) return fail("a resource directory is outside the section");
        if (!visiting.insert(at).second) return fail("the resource tree loops");
        const size_t count = static_cast<size_t>(rd16(tree, at + 12)) + rd16(tree, at + 14);
        if (at + 16 + count * 8 > tree.size()) return fail("a resource directory is outside the section");
        for (size_t k = 0; k < count; ++k) {
            const size_t entry = at + 16 + k * 8;
            ResourceId id;
            if (!id_at(rd32(tree, entry), &id)) return false;
            const uint32_t target = rd32(tree, entry + 4);
            ResourceLeaf here = path;
            (level == 0 ? here.type : level == 1 ? here.name : here.language) = id;
            if ((target & kHigh) != 0) {
                if (level >= 2) return fail("the resource tree is deeper than type, name and language");
                if (!walk(target & ~kHigh, level + 1, here)) return false;
                continue;
            }
            if (level != 2) return fail("a resource data entry above the language level");
            if (target + 16 > tree.size()) return fail("a resource data entry is outside the section");
            const uint32_t size = rd32(tree, target + 4);
            size_t from = 0;
            if (!data_offset(rd32(tree, target), context, &from)) return fail("a resource's data address cannot be read");
            if (from > data_source.size() || size > data_source.size() - from) return fail("a resource's data is outside the section");
            here.data.assign(data_source.begin() + static_cast<long>(from), data_source.begin() + static_cast<long>(from + size));
            here.codepage = rd32(tree, target + 8);
            here.origin = origin;
            leaves.push_back(std::move(here));
        }
        visiting.erase(at);
        return true;
    }
};

bool identity_offset(uint32_t field, const void*, size_t* out) {
    *out = field;
    return true;
}
bool rva_offset(uint32_t field, const void* context, size_t* out) {
    const uint32_t base = *static_cast<const uint32_t*>(context);
    if (field < base) return false;
    *out = field - base;
    return true;
}

// Order of entries at one level: names first, in upper-case order; then numbers, increasing.
bool id_less(const ResourceId& a, const ResourceId& b) {
    if (a.named != b.named) return a.named;
    if (!a.named) return a.id < b.id;
    auto upper = [](char16_t c) { return (c >= u'a' && c <= u'z') ? static_cast<char16_t>(c - 32) : c; };
    const size_t n = std::min(a.name.size(), b.name.size());
    for (size_t i = 0; i < n; ++i) {
        const char16_t x = upper(a.name[i]), y = upper(b.name[i]);
        if (x != y) return x < y;
    }
    return a.name.size() < b.name.size();
}

}  // namespace

std::string resource_id_text(const ResourceId& id) {
    if (!id.named) return "#" + std::to_string(id.id);
    std::string text;
    for (char16_t c : id.name) {
        if (c >= 0x20 && c < 0x7F) {
            text.push_back(static_cast<char>(c));
        } else {
            char hex[8];
            std::snprintf(hex, sizeof hex, "\\u%04x", static_cast<unsigned>(c));
            text += hex;
        }
    }
    return text;
}

bool is_resource_section(const std::string& name) {
    return name == ".rsrc" || name.compare(0, 6, ".rsrc$") == 0;
}

Result<std::vector<ResourceLeaf>> read_object_resources(const ObjectFile& object) {
    using R = Result<std::vector<ResourceLeaf>>;
    // The object's resource sections, in the order their names sort (".rsrc$01" the tree, ".rsrc$02" the data, for
    // cvtres; windres writes one ".rsrc"), joined into one buffer whose start is the start of the tree.
    std::vector<size_t> order;
    for (size_t si = 0; si < object.sections.size(); ++si)
        if (is_resource_section(object.sections[si].name)) order.push_back(si);
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return object.sections[a].name < object.sections[b].name; });
    std::vector<uint8_t> buffer;
    std::map<size_t, size_t> base;  // section index -> offset in buffer
    for (size_t si : order) {
        while (buffer.size() % 8 != 0) buffer.push_back(0);
        base[si] = buffer.size();
        buffer.insert(buffer.end(), object.sections[si].data.begin(), object.sections[si].data.end());
    }
    // The data entries' addresses: ADDR32NB relocations (the field holds the addend) to a symbol in one of these
    // sections. With them applied, each address is an offset in the buffer.
    for (size_t si : order) {
        for (const Relocation& reloc : object.sections[si].relocations) {
            if (reloc.type == 0) continue;  // IMAGE_REL_AMD64_ABSOLUTE
            if (reloc.type != kRelAmd64Addr32Nb) {
                return R::fail(object.origin + ": a relocation other than ADDR32NB in its resource section");
            }
            if (reloc.symbol >= object.symbols.size()) return R::fail(object.origin + ": a resource relocation names no symbol");
            const Symbol& symbol = object.symbols[reloc.symbol];
            if (symbol.section <= 0 || base.count(static_cast<size_t>(symbol.section) - 1) == 0) {
                return R::fail(object.origin + ": a resource relocation points outside its resource sections (" + symbol.name + ")");
            }
            const size_t at = base[si] + reloc.offset;
            if (at + 4 > buffer.size()) return R::fail(object.origin + ": a resource relocation is outside its section");
            const uint64_t value = static_cast<uint64_t>(rd32(buffer, at)) + base[static_cast<size_t>(symbol.section) - 1] + symbol.value;
            if (value > 0xFFFFFFFFu) return R::fail(object.origin + ": a resource relocation overflows");
            wr32(buffer, at, static_cast<uint32_t>(value));
        }
    }
    TreeReader reader{buffer, buffer, identity_offset, nullptr, object.origin, {}, {}, {}};
    if (buffer.empty()) return R::success({});
    if (!reader.walk(0, 0, ResourceLeaf())) return R::fail(object.origin + ": " + reader.error);
    return R::success(std::move(reader.leaves));
}

Result<std::vector<ResourceLeaf>> read_image_resources(const std::vector<uint8_t>& section, uint32_t section_rva) {
    using R = Result<std::vector<ResourceLeaf>>;
    TreeReader reader{section, section, rva_offset, &section_rva, "image", {}, {}, {}};
    if (!reader.walk(0, 0, ResourceLeaf())) return R::fail(reader.error);
    return R::success(std::move(reader.leaves));
}

ObjectFile build_resource_object(std::vector<ResourceLeaf> leaves, std::string* warnings) {
    // Merge: one leaf per (type, name, language), the first one given.
    std::vector<ResourceLeaf> kept;
    for (ResourceLeaf& leaf : leaves) {
        bool duplicate = false;
        for (const ResourceLeaf& other : kept) {
            if (other.type == leaf.type && other.name == leaf.name && other.language == leaf.language) {
                duplicate = true;
                if (warnings != nullptr)
                    *warnings += "duplicate resource type " + resource_id_text(leaf.type) + ", name " + resource_id_text(leaf.name) +
                                 ", language " + resource_id_text(leaf.language) + " in " + leaf.origin + ": the one from " +
                                 other.origin + " is kept\n";
                break;
            }
        }
        if (!duplicate) kept.push_back(std::move(leaf));
    }
    std::stable_sort(kept.begin(), kept.end(), [](const ResourceLeaf& a, const ResourceLeaf& b) {
        if (!(a.type == b.type)) return id_less(a.type, b.type);
        if (!(a.name == b.name)) return id_less(a.name, b.name);
        return id_less(a.language, b.language);
    });
    // The tree as nested groups: types -> names -> languages (leaf indexes).
    struct NameGroup {
        ResourceId id;
        std::vector<size_t> leaves;
    };
    struct TypeGroup {
        ResourceId id;
        std::vector<NameGroup> names;
    };
    std::vector<TypeGroup> types;
    for (size_t i = 0; i < kept.size(); ++i) {
        if (types.empty() || !(types.back().id == kept[i].type)) types.push_back({kept[i].type, {}});
        TypeGroup& type = types.back();
        if (type.names.empty() || !(type.names.back().id == kept[i].name)) type.names.push_back({kept[i].name, {}});
        type.names.back().leaves.push_back(i);
    }
    auto table_size = [](size_t entries) { return 16 + entries * 8; };
    // Layout: the root, every type's table, every name's table; then the strings; then the data entries; then the data.
    size_t cursor = table_size(types.size());
    std::vector<size_t> type_at, name_at;  // name_at in the order of the walk
    for (const TypeGroup& type : types) {
        type_at.push_back(cursor);
        cursor += table_size(type.names.size());
    }
    for (const TypeGroup& type : types)
        for (const NameGroup& name : type.names) {
            name_at.push_back(cursor);
            cursor += table_size(name.leaves.size());
        }
    std::map<std::u16string, size_t> string_at;
    auto add_string = [&](const ResourceId& id) {
        if (!id.named || string_at.count(id.name) != 0) return;
        string_at[id.name] = cursor;
        cursor += 2 + id.name.size() * 2;
    };
    for (const ResourceLeaf& leaf : kept) {
        add_string(leaf.type);
        add_string(leaf.name);
        add_string(leaf.language);
    }
    cursor = (cursor + 3) & ~static_cast<size_t>(3);
    const size_t entries_at = cursor;
    cursor += kept.size() * 16;
    std::vector<size_t> data_at;
    for (const ResourceLeaf& leaf : kept) {
        cursor = (cursor + 7) & ~static_cast<size_t>(7);
        data_at.push_back(cursor);
        cursor += leaf.data.size();
    }
    std::vector<uint8_t> out(cursor, 0);
    auto id_field = [&](const ResourceId& id) { return id.named ? kHigh | static_cast<uint32_t>(string_at[id.name]) : id.id; };
    auto write_table = [&](size_t at, const std::vector<ResourceId>& ids, const std::vector<uint32_t>& targets) {
        uint16_t named = 0;
        for (const ResourceId& id : ids) named = static_cast<uint16_t>(named + (id.named ? 1 : 0));
        wr16(out, at + 12, named);
        wr16(out, at + 14, static_cast<uint16_t>(ids.size() - named));
        for (size_t k = 0; k < ids.size(); ++k) {
            wr32(out, at + 16 + k * 8, id_field(ids[k]));
            wr32(out, at + 16 + k * 8 + 4, targets[k]);
        }
    };
    {
        std::vector<ResourceId> ids;
        std::vector<uint32_t> targets;
        for (size_t t = 0; t < types.size(); ++t) {
            ids.push_back(types[t].id);
            targets.push_back(kHigh | static_cast<uint32_t>(type_at[t]));
        }
        write_table(0, ids, targets);
    }
    size_t walk = 0;
    for (size_t t = 0; t < types.size(); ++t) {
        std::vector<ResourceId> ids;
        std::vector<uint32_t> targets;
        for (size_t n = 0; n < types[t].names.size(); ++n) {
            ids.push_back(types[t].names[n].id);
            targets.push_back(kHigh | static_cast<uint32_t>(name_at[walk + n]));
        }
        write_table(type_at[t], ids, targets);
        for (size_t n = 0; n < types[t].names.size(); ++n) {
            std::vector<ResourceId> langs;
            std::vector<uint32_t> leaf_targets;
            for (size_t i : types[t].names[n].leaves) {
                langs.push_back(kept[i].language);
                leaf_targets.push_back(static_cast<uint32_t>(entries_at + i * 16));
            }
            write_table(name_at[walk + n], langs, leaf_targets);
        }
        walk += types[t].names.size();
    }
    for (const auto& item : string_at) {
        wr16(out, item.second, static_cast<uint16_t>(item.first.size()));
        for (size_t k = 0; k < item.first.size(); ++k) wr16(out, item.second + 2 + k * 2, static_cast<uint16_t>(item.first[k]));
    }
    ObjectFile object;
    object.origin = "the linker (resources)";
    object.machine = kMachineAmd64;
    Section rsrc;
    rsrc.name = ".rsrc";
    rsrc.characteristics = kScnCntInitData | kScnMemRead | 0x00300000u;  // 4-byte aligned
    for (size_t i = 0; i < kept.size(); ++i) {
        const size_t entry = entries_at + i * 16;
        wr32(out, entry, static_cast<uint32_t>(data_at[i]));  // the addend: the data's place in this section
        wr32(out, entry + 4, static_cast<uint32_t>(kept[i].data.size()));
        wr32(out, entry + 8, kept[i].codepage);
        std::copy(kept[i].data.begin(), kept[i].data.end(), out.begin() + static_cast<long>(data_at[i]));
        Relocation reloc;
        reloc.offset = static_cast<uint32_t>(entry);
        reloc.symbol = 0;
        reloc.type = kRelAmd64Addr32Nb;
        rsrc.relocations.push_back(reloc);
    }
    rsrc.data = std::move(out);
    object.sections.push_back(std::move(rsrc));
    Symbol section_symbol;
    section_symbol.name = ".rsrc";
    section_symbol.section = 1;
    section_symbol.storage = kClassStatic;
    object.symbols.push_back(section_symbol);
    return object;
}

}  // namespace okayms
