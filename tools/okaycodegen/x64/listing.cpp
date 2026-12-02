// The listing of a module's machine code (x64/listing.hpp). Our own format; the instruction text
// comes from the encoder's notes (x64/encode.hpp note()), so it names what was encoded.
#include "x64/listing.hpp"

#include "obj/image.hpp"
#include "x64/select.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <utility>
#include <vector>

namespace okaycodegen {
namespace x64 {
namespace {

std::string hexOffset(std::size_t at) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%06zx", at);
    return buf;
}

std::string hexBytes(const std::vector<unsigned char>& b, std::size_t from, std::size_t to) {
    std::string s;
    char buf[4];
    for (std::size_t i = from; i < to; ++i) {
        std::snprintf(buf, sizeof buf, "%02X", b[i]);
        if (i > from) s += ' ';
        s += buf;
    }
    return s;
}

// The labels at offsets in [from, to), by offset, then by name.
std::vector<std::pair<std::size_t, std::string>> labelsIn(const Image& im, std::size_t from, std::size_t to) {
    std::vector<std::pair<std::size_t, std::string>> out;
    for (const auto& kv : im.labels)
        if (kv.second >= from && kv.second < to) out.emplace_back(kv.second, kv.first);
    std::sort(out.begin(), out.end());
    return out;
}

void code(std::string& s, const Image& im) {
    s += ".text\n";
    // Notes at one offset are one line; each line has the bytes up to the next note.
    std::vector<std::pair<std::size_t, std::string>> lines;
    for (const auto& n : im.notes) {
        if (!lines.empty() && lines.back().first == n.first) lines.back().second += "; " + n.second;
        else lines.push_back(n);
    }
    auto labels = labelsIn(im, 0, im.textEnd + 1);
    std::size_t li = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::size_t at = lines[i].first;
        std::size_t end = i + 1 < lines.size() ? lines[i + 1].first : im.textEnd;
        while (li < labels.size() && labels[li].first <= at) s += labels[li++].second + ":\n";
        std::string bytes = hexBytes(im.bytes, at, end);
        if (bytes.size() < 30) bytes.resize(30, ' ');
        s += "  " + hexOffset(at) + "  " + bytes + "  " + lines[i].second + "\n";
    }
    while (li < labels.size()) s += labels[li++].second + ":\n";
}

void data(std::string& s, const Image& im, const char* section, std::size_t from, std::size_t to) {
    if (to <= from) return;
    s += std::string(section) + "\n";
    std::map<std::size_t, std::string> words;  // an address to fill in: ".quad name"
    for (const Fix& f : im.fixes)
        if (f.kind == FixKind::Abs64 && f.at >= from && f.at < to) words[f.at] = f.target;
    auto labels = labelsIn(im, from, to);
    std::size_t li = 0;
    std::size_t at = from;
    while (at < to) {
        while (li < labels.size() && labels[li].first <= at) s += labels[li++].second + ":\n";
        auto w = words.find(at);
        if (w != words.end()) {
            s += "  " + hexOffset(at - from) + "  .quad " + w->second + "\n";
            at += 8;
            continue;
        }
        std::size_t end = std::min(to, at + 16);
        if (li < labels.size()) end = std::min(end, labels[li].first);
        auto next = words.lower_bound(at);
        if (next != words.end()) end = std::min(end, next->first);
        std::string line = "  " + hexOffset(at - from) + "  .byte ";
        for (std::size_t i = at; i < end; ++i) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "%s0x%02x", i > at ? ", " : "", im.bytes[i]);
            line += buf;
        }
        s += line + "\n";
        at = end;
    }
}

}  // namespace

std::string listing(const Module& m) {
    Image im;
    im.listing = true;
    for (const Function& f : m.funcs) selectFunction(im, f);
    im.textEnd = im.bytes.size();
    layoutData(im, m);
    std::string s = "; OkayCodegen x86-64 listing (Intel syntax): offset, bytes, instruction. Not assembler input.\n";
    code(s, im);
    data(s, im, ".rodata", im.roStart, im.roEnd);
    data(s, im, ".data", im.dataStart, im.dataEnd);
    return s;
}

}  // namespace x64
}  // namespace okaycodegen
