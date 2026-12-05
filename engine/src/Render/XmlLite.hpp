#pragma once
// A small strict XML reader for the own 3MF / AMF / X3D readers. Internal: not installed.
//
// Reads elements, attributes and text into a flat node array. It has hard caps (file size, element count,
// nesting depth, attributes per element, attribute and name length) so a hostile file costs a bounded
// amount of memory and time. It never reads a DTD: a DOCTYPE is skipped, and when its internal subset declares
// an <!ENTITY the file is refused (no entity is ever expanded, so there is no billion-laughs and no external
// entity). Only the five predefined entities and numeric references are decoded; any other &name; fails the file.
// Namespace prefixes are dropped from element and attribute names ("p:UUID" -> "UUID"); xmlns attributes are
// ignored. UTF-8 only: a UTF-16 byte order mark is refused, a UTF-8 one is skipped.
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace okay {
namespace detail {
namespace xml {

struct Limits {
    std::size_t maxBytes = 512u * 1024u * 1024u;
    std::size_t maxElements = 2000000;
    int         maxDepth = 256;
    int         maxAttrs = 256;
    std::size_t maxNameBytes = 256;
    std::size_t maxTextBytes = 512u * 1024u * 1024u;   // all character data together
    // false: character data is checked as usual (the limits, entity references) but not stored, so Text() is always empty.
    // For readers that only use elements and attributes (OGRE): the white space between the elements of a pretty-printed file
    // otherwise gives every parent a text string on the heap.
    bool keepText = true;
};

struct Node {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<int> kids;
    std::string text;
};

struct Doc {
    std::vector<Node> n;   // n[0] is the root element
    const std::string* Attr(int i, const char* key) const {
        if (i < 0 || (std::size_t)i >= n.size()) return nullptr;
        for (const auto& a : n[(std::size_t)i].attrs) if (a.first == key) return &a.second;
        return nullptr;
    }
    std::string AttrOr(int i, const char* key, const char* dflt = "") const { const std::string* s = Attr(i, key); return s ? *s : std::string(dflt); }
    int First(int i, const char* name) const {
        if (i < 0) return -1;
        for (int k : n[(std::size_t)i].kids) if (n[(std::size_t)k].name == name) return k;
        return -1;
    }
    const std::string& Name(int i) const { return n[(std::size_t)i].name; }
    const std::string& Text(int i) const { return n[(std::size_t)i].text; }
    const std::vector<int>& Kids(int i) const { return n[(std::size_t)i].kids; }
};

inline bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// The UTF-8 bytes of code point cp, unchecked (the caller has checked the range).
inline void PutUtf8(std::string& dst, long cp) {
    if (cp < 0x80) dst += (char)cp;
    else if (cp < 0x800) { dst += (char)(0xC0 | (cp >> 6)); dst += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { dst += (char)(0xE0 | (cp >> 12)); dst += (char)(0x80 | ((cp >> 6) & 63)); dst += (char)(0x80 | (cp & 63)); }
    else { dst += (char)(0xF0 | (cp >> 18)); dst += (char)(0x80 | ((cp >> 12) & 63)); dst += (char)(0x80 | ((cp >> 6) & 63)); dst += (char)(0x80 | (cp & 63)); }
}

inline bool AppendUtf8(std::string& dst, long cp) {
    if (cp <= 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    PutUtf8(dst, cp);
    return true;
}

// The character of one of the five predefined entities ("amp", "lt", "gt", "quot", "apos"), 0 for any other name.
inline char NamedEntity(const std::string& ent) {
    if (ent == "amp") return '&';
    if (ent == "lt") return '<';
    if (ent == "gt") return '>';
    if (ent == "quot") return '"';
    if (ent == "apos") return '\'';
    return 0;
}

// The value of a numeric character reference's body ("#65", "#x41", the text between '&' and ';'); false when the
// body is not '#' followed by at least one decimal digit, or 'x' / 'X' and at least one hex digit, and nothing else.
// The range is not checked.
inline bool CharRefValue(const std::string& ent, long& cp) {
    if (ent.size() < 2 || ent[0] != '#') return false;
    cp = 0;
    bool ok = true;
    if (ent[1] == 'x' || ent[1] == 'X') {
        ok = ent.size() > 2;
        for (std::size_t k = 2; k < ent.size() && ok; ++k) {
            const char c = ent[k];
            const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (d < 0) ok = false; else cp = cp * 16 + d;
        }
    } else {
        for (std::size_t k = 1; k < ent.size() && ok; ++k) { if (ent[k] < '0' || ent[k] > '9') ok = false; else cp = cp * 10 + (ent[k] - '0'); }
    }
    return ok;
}

// Appends s[a,b) with entity references decoded; false on an unknown or malformed reference.
inline bool Decode(std::string& dst, const std::string& s, std::size_t a, std::size_t b) {
    std::size_t i = a;
    while (i < b) {
        // searched inside [i, b) only: a find() to the end of the file for every text node would be quadratic on a file with no '&'
        const void* hit = std::memchr(s.data() + i, '&', b - i);
        const std::size_t amp = hit ? (std::size_t)(static_cast<const char*>(hit) - s.data()) : std::string::npos;
        if (amp == std::string::npos) { dst.append(s, i, b - i); return true; }
        dst.append(s, i, amp - i);
        std::size_t e = amp + 1;
        const std::size_t lim = std::min(b, amp + 11);   // a reference is short: never scan further (a long run of '&' would be quadratic)
        while (e < lim && s[e] != ';') ++e;
        if (e >= lim || s[e] != ';') return false;
        const std::string ent = s.substr(amp + 1, e - amp - 1);
        long cp = 0;
        if (const char c = NamedEntity(ent)) dst += c;
        else if (!CharRefValue(ent, cp) || !AppendUtf8(dst, cp)) return false;
        i = e + 1;
    }
    return true;
}

// s[b, e) without a namespace prefix (what follows the first ':').
inline std::string_view Unprefixed(const std::string& s, std::size_t b, std::size_t e) {
    const void* c = e > b ? std::memchr(s.data() + b, ':', e - b) : nullptr;
    if (c) b = (std::size_t)(static_cast<const char*>(c) - s.data()) + 1;
    return std::string_view(s.data() + b, e - b);
}

inline std::string StripPrefix(const std::string& s) {
    const std::size_t c = s.find(':');
    return c == std::string::npos ? s : s.substr(c + 1);
}

// How many '<' from s[p] on can open an element (not '</', '<!' or '<?'): enough room for every element at once (an
// array that grows by doubling holds old and new copies while it moves). Comments and CDATA make this a little high.
inline std::size_t ElementStarts(const std::string& s, std::size_t p) {
    std::size_t starts = 0;
    for (const char* c = s.data() + p, *e = s.data() + s.size(); (c = (const char*)std::memchr(c, '<', (std::size_t)(e - c))) != nullptr; ++c)
        if (c + 1 < e && c[1] != '/' && c[1] != '!' && c[1] != '?') ++starts;
    return starts;
}

// The strict reader both results share: it walks the text, applies every limit and check, and hands what it finds to
// `out`, which builds its own kind of document (Doc or FlatDoc below). Out's members:
//   void Clear()                             forget everything (on a failure)
//   void Reserve(std::size_t elements)
//   std::size_t Count() const                elements so far
//   std::string_view Name(int i) const       element i's name, without its prefix
//   bool Text(int i, size_t a, size_t b)     character data s[a,b) of element i; false on a bad entity reference
//   void Cdata(int i, size_t a, size_t b)    CDATA content s[a,b) of element i
//   void Begin(size_t b, size_t e)           a start tag named s[b,e) (prefix still on)
//   int Attrs() const                        attributes kept so far on this element (xmlns ones are not kept)
//   bool Attr(size_t nb, size_t ne, size_t vb, size_t ve)   attribute s[nb,ne)=s[vb,ve); false on a bad entity reference
//   int End(int parent)                      the start tag is complete: store it under parent (-1: the root); its index
template <class Out>
inline bool Scan(const std::string& s, std::string& err, const Limits& lim, Out& out) {
    auto fail = [&](const char* m) { err = m; out.Clear(); return false; };
    const std::size_t n = s.size();
    std::size_t p = 0;
    if (n >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) p = 3;
    else if (n >= 2 && (((unsigned char)s[0] == 0xFF && (unsigned char)s[1] == 0xFE) || ((unsigned char)s[0] == 0xFE && (unsigned char)s[1] == 0xFF)))
        return fail("XML: UTF-16 is not supported (re-save as UTF-8)");
    std::vector<int> stack;
    bool haveRoot = false, rootClosed = false;
    std::size_t textBytes = 0;
    out.Reserve(std::min(ElementStarts(s, p), lim.maxElements));
    while (p < n) {
        if (s[p] != '<') {
            const void* hit = std::memchr(s.data() + p, '<', n - p);
            const std::size_t e = hit ? (std::size_t)(static_cast<const char*>(hit) - s.data()) : n;
            if (stack.empty()) {   // outside the root only white space is allowed
                for (std::size_t k = p; k < e; ++k) if (!IsWs(s[k])) return fail("XML: text outside the root element");
            } else {
                textBytes += e - p;
                if (textBytes > lim.maxTextBytes) return fail("XML: too much character data");
                if (!out.Text(stack.back(), p, e)) return fail("XML: unknown or malformed entity reference");
            }
            p = e;
            continue;
        }
        if (s.compare(p, 4, "<!--") == 0) {
            const std::size_t e = s.find("-->", p + 4);
            if (e == std::string::npos) return fail("XML: unterminated comment");
            p = e + 3; continue;
        }
        if (s.compare(p, 9, "<![CDATA[") == 0) {
            const std::size_t e = s.find("]]>", p + 9);
            if (e == std::string::npos) return fail("XML: unterminated CDATA");
            if (stack.empty()) return fail("XML: CDATA outside the root element");
            textBytes += e - p - 9;
            if (textBytes > lim.maxTextBytes) return fail("XML: too much character data");
            out.Cdata(stack.back(), p + 9, e);
            p = e + 3; continue;
        }
        if (s.compare(p, 2, "<?") == 0) {
            const std::size_t e = s.find("?>", p + 2);
            if (e == std::string::npos) return fail("XML: unterminated processing instruction");
            p = e + 2; continue;
        }
        if (s.compare(p, 2, "<!") == 0) {   // DOCTYPE: skipped, never expanded
            if (haveRoot) return fail("XML: unexpected declaration inside the document");
            std::size_t q = p + 2;
            int depth = 0;
            char quote = 0;
            for (; q < n; ++q) {
                const char c = s[q];
                if (quote) { if (c == quote) quote = 0; continue; }
                if (c == '"' || c == '\'') quote = c;
                else if (c == '[') ++depth;
                else if (c == ']') --depth;
                else if (c == '>' && depth <= 0) break;
                else if (c == '<' && s.compare(q, 9, "<!ENTITY ") == 0) return fail("XML: DTD entity declarations are not supported");
                else if (c == '<' && s.compare(q, 4, "<!--") == 0) { const std::size_t e = s.find("-->", q + 4); if (e == std::string::npos) return fail("XML: unterminated comment"); q = e + 2; }
            }
            if (q >= n) return fail("XML: unterminated DOCTYPE");
            p = q + 1; continue;
        }
        if (s.compare(p, 2, "</") == 0) {
            std::size_t q = p + 2;
            const std::size_t b = q;
            while (q < n && !IsWs(s[q]) && s[q] != '>') ++q;
            if (q - b > lim.maxNameBytes) return fail("XML: name too long");
            const std::string_view nm = Unprefixed(s, b, q);
            while (q < n && IsWs(s[q])) ++q;
            if (q >= n || s[q] != '>') return fail("XML: malformed end tag");
            if (stack.empty() || out.Name(stack.back()) != nm) return fail("XML: mismatched end tag");
            stack.pop_back();
            if (stack.empty()) rootClosed = true;
            p = q + 1; continue;
        }
        // start tag
        if (rootClosed) return fail("XML: more than one root element");
        std::size_t q = p + 1;
        const std::size_t b = q;
        while (q < n && !IsWs(s[q]) && s[q] != '/' && s[q] != '>') ++q;
        if (q == b) return fail("XML: empty tag name");
        if (q - b > lim.maxNameBytes) return fail("XML: name too long");
        if (out.Count() >= lim.maxElements) return fail("XML: too many elements");
        if ((int)stack.size() >= lim.maxDepth) return fail("XML: nesting too deep");
        out.Begin(b, q);
        bool selfClose = false;
        for (;;) {
            while (q < n && IsWs(s[q])) ++q;
            if (q >= n) return fail("XML: unterminated tag");
            if (s[q] == '>') { ++q; break; }
            if (s[q] == '/') {
                if (q + 1 >= n || s[q + 1] != '>') return fail("XML: malformed tag");
                selfClose = true; q += 2; break;
            }
            const std::size_t ab = q;
            while (q < n && !IsWs(s[q]) && s[q] != '=' && s[q] != '>' && s[q] != '/') ++q;
            if (q == ab) return fail("XML: malformed attribute");
            if (q - ab > lim.maxNameBytes) return fail("XML: name too long");
            const std::size_t ae = q;
            while (q < n && IsWs(s[q])) ++q;
            if (q >= n || s[q] != '=') return fail("XML: attribute without a value");
            ++q;
            while (q < n && IsWs(s[q])) ++q;
            if (q >= n || (s[q] != '"' && s[q] != '\'')) return fail("XML: attribute value not quoted");
            const char quote = s[q++];
            const void* qe = std::memchr(s.data() + q, quote, n - q);
            if (!qe) return fail("XML: unterminated attribute value");
            const std::size_t ve = (std::size_t)(static_cast<const char*>(qe) - s.data());
            if (std::memchr(s.data() + q, '<', ve - q) != nullptr) return fail("XML: '<' in an attribute value");
            if (out.Attrs() >= lim.maxAttrs) return fail("XML: too many attributes on one element");
            if (!out.Attr(ab, ae, q, ve)) return fail("XML: unknown or malformed entity reference");
            q = ve + 1;
        }
        const int idx = out.End(stack.empty() ? -1 : stack.back());
        if (stack.empty()) haveRoot = true;
        if (!selfClose) stack.push_back(idx); else if (stack.empty()) rootClosed = true;
        p = q;
    }
    if (!stack.empty()) return fail("XML: unclosed element");
    if (!haveRoot) return fail("XML: no root element");
    return true;
}

// True for an xmlns or xmlns:prefix attribute name (they are not kept).
inline bool IsXmlns(std::string_view an) { return an == "xmlns" || an.compare(0, 6, "xmlns:") == 0; }

inline bool Parse(const std::string& s, Doc& x, std::string& err, const Limits& lim = Limits()) {
    struct Out {
        const std::string& s; Doc& x; const Limits& lim;
        Node node;
        std::vector<std::pair<std::string, std::string>> attrs;   // one element's attributes, then moved in at their exact size
        std::string scratch;   // keepText off: where a text piece with a '&' is decoded to check it
        void Clear() { x.n.clear(); }
        void Reserve(std::size_t k) { x.n.reserve(k); }
        std::size_t Count() const { return x.n.size(); }
        std::string_view Name(int i) const { return x.n[(std::size_t)i].name; }
        bool Text(int i, std::size_t a, std::size_t b) {
            if (lim.keepText) return Decode(x.n[(std::size_t)i].text, s, a, b);
            if (std::memchr(s.data() + a, '&', b - a) == nullptr) return true;   // not kept, but a bad reference still fails the file
            scratch.clear();
            return Decode(scratch, s, a, b);
        }
        void Cdata(int i, std::size_t a, std::size_t b) { if (lim.keepText) x.n[(std::size_t)i].text.append(s, a, b - a); }
        void Begin(std::size_t b, std::size_t e) { node = Node(); node.name.assign(Unprefixed(s, b, e)); attrs.clear(); }
        int Attrs() const { return (int)attrs.size(); }
        bool Attr(std::size_t nb, std::size_t ne, std::size_t vb, std::size_t ve) {
            std::string av;
            if (!Decode(av, s, vb, ve)) return false;
            if (!IsXmlns(std::string_view(s.data() + nb, ne - nb))) attrs.emplace_back(std::string(Unprefixed(s, nb, ne)), std::move(av));
            return true;
        }
        int End(int parent) {
            if (!attrs.empty()) {
                node.attrs.reserve(attrs.size());
                for (auto& a : attrs) node.attrs.push_back(std::move(a));
            }
            const int idx = (int)x.n.size();
            x.n.push_back(std::move(node));
            if (parent >= 0) x.n[(std::size_t)parent].kids.push_back(idx);
            return idx;
        }
    } out{s, x, lim, {}, {}, {}};
    x.n.clear();
    if (s.size() > lim.maxBytes) { err = "XML: file too large"; return false; }
    return Scan(s, err, lim, out);
}


// The same reader with a compact result, for big files whose elements are many and small (OGRE XML meshes): element
// and attribute names and values are kept as offsets into the source text (which must outlive the FlatDoc), children as
// a first-child / next-sibling chain, and character data is checked but not kept. It accepts and refuses exactly the
// files Parse does, with the same messages (both are Scan); only an attribute value with an entity reference is decoded
// and stored.
struct FlatDoc {
    struct N { std::uint32_t nameOff = 0, nameLen = 0, attr0 = 0, attrN = 0; int first = -1, last = -1, next = -1; };
    struct A { std::uint32_t keyOff = 0, keyLen = 0, valOff = 0, valLen = 0; int dec = -1; };   // dec: index into `decoded`
    const std::string* src = nullptr;
    std::vector<N> n;   // n[0] is the root element
    std::vector<A> a;
    std::vector<std::string> decoded;
    std::string_view Name(int i) const { const N& x = n[(std::size_t)i]; return std::string_view(src->data() + x.nameOff, x.nameLen); }
    // the first attribute `key` of element i (as Doc::Attr), false when there is none
    bool Attr(int i, std::string_view key, std::string_view& val) const {
        if (i < 0 || (std::size_t)i >= n.size()) return false;
        const N& x = n[(std::size_t)i];
        for (std::uint32_t k = x.attr0; k < x.attr0 + x.attrN; ++k) {
            const A& at = a[k];
            if (std::string_view(src->data() + at.keyOff, at.keyLen) != key) continue;
            val = at.dec >= 0 ? std::string_view(decoded[(std::size_t)at.dec]) : std::string_view(src->data() + at.valOff, at.valLen);
            return true;
        }
        return false;
    }
    std::string AttrOr(int i, std::string_view key, const char* dflt = "") const { std::string_view v; return Attr(i, key, v) ? std::string(v) : std::string(dflt); }
    int First(int i, std::string_view name) const {
        if (i < 0) return -1;
        for (int k = n[(std::size_t)i].first; k >= 0; k = n[(std::size_t)k].next) if (Name(k) == name) return k;
        return -1;
    }
    int Kid(int i) const { return n[(std::size_t)i].first; }
    int Next(int i) const { return n[(std::size_t)i].next; }
};

inline bool ParseFlat(const std::string& s, FlatDoc& x, std::string& err, const Limits& lim = Limits()) {
    struct Out {
        const std::string& s; FlatDoc& x;
        FlatDoc::N node;
        int count = 0;
        std::string scratch;   // character data is decoded here to check it, then dropped
        void Clear() { x.n.clear(); x.a.clear(); x.decoded.clear(); }
        void Reserve(std::size_t k) { x.n.reserve(k); }
        std::size_t Count() const { return x.n.size(); }
        std::string_view Name(int i) const { return x.Name(i); }
        bool Text(int, std::size_t a, std::size_t b) {
            if (!std::memchr(s.data() + a, '&', b - a)) return true;
            scratch.clear();
            return Decode(scratch, s, a, b);
        }
        void Cdata(int, std::size_t, std::size_t) {}
        // a name with its namespace prefix dropped, as offsets
        void Stripped(std::size_t b, std::size_t e, std::uint32_t& off, std::uint32_t& len) const {
            const std::string_view v = Unprefixed(s, b, e);
            off = (std::uint32_t)(v.data() - s.data()); len = (std::uint32_t)v.size();
        }
        void Begin(std::size_t b, std::size_t e) {
            node = FlatDoc::N();
            Stripped(b, e, node.nameOff, node.nameLen);
            node.attr0 = (std::uint32_t)x.a.size();
            count = 0;
        }
        int Attrs() const { return count; }
        bool Attr(std::size_t nb, std::size_t ne, std::size_t vb, std::size_t ve) {
            FlatDoc::A at;
            if (std::memchr(s.data() + vb, '&', ve - vb)) {
                std::string av;
                if (!Decode(av, s, vb, ve)) return false;
                at.dec = (int)x.decoded.size();
                x.decoded.push_back(std::move(av));
            }
            if (!IsXmlns(std::string_view(s.data() + nb, ne - nb))) {
                ++count;   // as Parse: only the attributes kept count towards the cap
                Stripped(nb, ne, at.keyOff, at.keyLen);
                at.valOff = (std::uint32_t)vb; at.valLen = (std::uint32_t)(ve - vb);
                x.a.push_back(at);
            } else if (at.dec >= 0) x.decoded.pop_back();
            return true;
        }
        int End(int parent) {
            node.attrN = (std::uint32_t)x.a.size() - node.attr0;
            const int idx = (int)x.n.size();
            x.n.push_back(node);
            if (parent >= 0) {
                FlatDoc::N& par = x.n[(std::size_t)parent];
                if (par.last >= 0) x.n[(std::size_t)par.last].next = idx; else par.first = idx;
                par.last = idx;
            }
            return idx;
        }
    } out{s, x, {}, 0, {}};
    x.n.clear(); x.a.clear(); x.decoded.clear();
    x.src = &s;
    if (s.size() > lim.maxBytes || s.size() >= 0xFFFFFFFFu) {   // offsets are 32-bit
        err = "XML: file too large"; out.Clear(); return false;
    }
    return Scan(s, err, lim, out);
}

} // namespace xml
} // namespace detail
} // namespace okay
