#!/usr/bin/env python3
"""Write the Unicode Character Database tables of okay.unicode.chars and okay.unicode.normal (and the normalization
test's data).

Usage:
  python3 scripts/gen_unicode_tables.py --from DIR       read the UCD files from DIR (downloaded by hand)
  python3 scripts/gen_unicode_tables.py --download DIR   download them from unicode.org into DIR first (an empty folder
                                                         outside the repository: downloads are untrusted data)
  options: --out-dir DIR (default okayscript/okay/unicode: chartables.okay and normaltables.okay)
           --test-out FILE (default okayscript/native/tests/run/unicode_normalization/normdata.okay: the
                            NormalizationTest.txt lines the test uses, chosen by pick_test_lines)

Two table modules, so a program pays only for what it imports (the compiler puts every constant array of every
imported module into the program): okay.unicode.chartables (categories, properties, case; read by okay.unicode.chars)
and okay.unicode.normaltables (decompositions and compositions; read by okay.unicode.normal). okay.unicode itself (the
encodings) imports neither.

Files used, all from https://www.unicode.org/Public/UCD/latest/ucd/ (the version is read from their first lines and
must be the same in each): UnicodeData.txt (general category, canonical combining class, decomposition mappings, simple
case mappings), PropList.txt (White_Space, Soft_Dotted), DerivedCoreProperties.txt (Uppercase, Lowercase, Cased,
Case_Ignorable), DerivedNormalizationProps.txt (Full_Composition_Exclusion), SpecialCasing.txt (the unconditional full
case mappings), CaseFolding.txt (statuses C, S, F and T) and NormalizationTest.txt (the test data). Licence: the Unicode
License v3, okayscript/okay/unicode/LICENSE-Unicode.txt. The file formats are the ones UAX #44 describes; this script is
our own and uses only Python's standard library. Rerun it with a newer UCD to update the tables.

How the tables are laid out (the generated modules also hold PropsOf, ClassOf and CaseRecordOf, which read them):
- Every code point has a property record (its general category, combining class and some yes/no properties packed in
  one number, PROP_RECORDS) and a case record (the differences to its simple upper, lower and title case and simple
  case folding: CASE_UPPER, CASE_LOWER, CASE_TITLE, CASE_FOLD). Equal records are stored once. A three-level table
  finds a code point's record: for the properties, PROP_LOW[PROP_MID[PROP_TOP[cp >> 9] * 32 + (cp >> 4 & 31)] * 16 +
  (cp & 15)]; for the case records the same with CASE_* and 64 in the middle (cp >> 10, cp >> 4 & 63). Equal blocks at
  each level are stored once, so the long runs of unassigned or alike code points cost almost nothing.
- Decomposition mappings (UnicodeData field 5, one level, applied again at run time as UAX #15 says): DECOMP_KEYS
  sorted, DECOMP_START[i]..DECOMP_START[i + 1] their code points in DECOMP_CODES. Hangul syllables are not here: they
  are decomposed by the arithmetic of the Unicode Standard section 3.12.
- Canonical composition pairs (primary composites: two-code-point canonical decompositions that are not
  Full_Composition_Exclusion): COMPOSE_KEYS = first << 21 | second, sorted, COMPOSE_INTO the composite.
- SpecialCasing.txt's unconditional lines: SPECIAL_KEYS with SPECIAL_LOWER, SPECIAL_TITLE, SPECIAL_UPPER as UTF-8 text.
  CaseFolding.txt's F lines: FOLD_KEYS with FOLD_TEXT. The conditional lines (Final_Sigma, Lithuanian, Turkish and
  Azeri) are written out in okay.unicode.chars; this script stops if they change (KNOWN_CONDITIONAL).
"""

import argparse
import os
import re
import sys
import urllib.request

BASE_URL = "https://www.unicode.org/Public/UCD/latest/ucd/"
FILES = ["ReadMe.txt", "UnicodeData.txt", "PropList.txt", "DerivedCoreProperties.txt", "DerivedNormalizationProps.txt",
         "SpecialCasing.txt", "CaseFolding.txt", "NormalizationTest.txt"]
MAX = 0x110000
PROP_MID, PROP_LOW = 32, 16  # block sizes of the property table's middle and lowest levels
CASE_MID, CASE_LOW = 64, 16

# UAX #44 section 5.7.1, in the table's order; okay.unicode.chars's Category enum has the same order.
CATEGORIES = ["Lu", "Ll", "Lt", "Lm", "Lo", "Mn", "Mc", "Me", "Nd", "Nl", "No", "Pc", "Pd", "Ps", "Pe", "Pi", "Pf",
              "Po", "Sm", "Sc", "Sk", "So", "Zs", "Zl", "Zp", "Cc", "Cf", "Cs", "Co", "Cn"]

# Record flag bits (okay.unicode.chars has the same constants). Bits 0-4: category, 5-12: combining class.
F_WHITE_SPACE = 1 << 13
F_UPPERCASE = 1 << 14
F_LOWERCASE = 1 << 15
F_CASED = 1 << 16
F_CASE_IGNORABLE = 1 << 17
F_SPECIAL = 1 << 18        # has an unconditional SpecialCasing.txt line
F_FOLD_FULL = 1 << 19      # has a CaseFolding.txt F line
F_SOFT_DOTTED = 1 << 20
F_DECOMP = 1 << 21         # has a decomposition mapping (not Hangul)
F_COMPAT = 1 << 22         # ... and it is a compatibility one (<tag>)
F_COMPOSE_SECOND = 1 << 23  # is the second code point of some composition pair
F_COMPOSE_FIRST = 1 << 24   # is the first code point of some composition pair


def fetch(folder):
    os.makedirs(folder, exist_ok=True)
    for name in FILES:
        path = os.path.join(folder, name)
        if os.path.exists(path):
            continue
        with urllib.request.urlopen(BASE_URL + name) as r, open(path, "wb") as f:
            f.write(r.read())


def lines(folder, name):
    with open(os.path.join(folder, name), encoding="utf-8") as f:
        for raw in f:
            line = raw.split("#", 1)[0].strip()
            if line:
                yield [p.strip() for p in line.split(";")]


def file_version(folder, name):
    with open(os.path.join(folder, name), encoding="utf-8") as f:
        first = f.readline()
    m = re.search(r"-(\d+\.\d+\.\d+)\.txt", first)
    return m.group(1) if m else None


def code_range(text):
    if ".." in text:
        a, b = text.split("..")
        return range(int(a, 16), int(b, 16) + 1)
    return range(int(text, 16), int(text, 16) + 1)


def codes(text):
    return [int(x, 16) for x in text.split()]


def binary_property(folder, name, prop):
    out = set()
    for f in lines(folder, name):
        if len(f) >= 2 and f[1] == prop:
            out.update(code_range(f[0]))
    return out


def utf8_literal(cps):
    """An OkayScript string literal of these code points (escapes for everything but plain ASCII letters/digits)."""
    out = []
    for c in cps:
        if (0x30 <= c <= 0x39) or (0x41 <= c <= 0x5A) or (0x61 <= c <= 0x7A) or c == 0x20:
            out.append(chr(c))
        else:
            out.append("\\u{%X}" % c)
    return '"' + "".join(out) + '"'


def array(kind, name, values, per_line=24):
    body = []
    for i in range(0, len(values), per_line):
        body.append("    " + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
    return "public const %s[] %s = [\n%s\n]\n" % (kind, name, "\n".join(body).rstrip(","))


def smallest(values, signed=False):
    lo, hi = min(values), max(values)
    if not signed:
        for kind, limit in (("unsigned char", 255), ("unsigned short", 65535), ("unsigned int", 2 ** 32 - 1)):
            if hi <= limit:
                return kind
        return "unsigned long"
    for kind, limit in (("signed char", 127), ("short", 32767), ("int", 2 ** 31 - 1)):
        if -limit - 1 <= lo and hi <= limit:
            return kind
    return "long"


def blocks_of(values, size):
    """values cut into blocks of `size`, equal blocks stored once: (block number of each block, the stored blocks)."""
    seen, index, stored = {}, [], []
    for i in range(0, len(values), size):
        chunk = tuple(values[i:i + size])
        n = seen.get(chunk)
        if n is None:
            n = seen[chunk] = len(seen)
            stored.extend(chunk)
        index.append(n)
    return index, stored


def trie(values, mid, low):
    """A three-level table of values[0..MAX): (top, middle, lowest)."""
    middle_index, lowest = blocks_of(values, low)
    top, middle = blocks_of(middle_index, mid)
    return top, middle, lowest


def build(folder):
    versions = {n: file_version(folder, n) for n in FILES if n != "ReadMe.txt"}
    version = versions["UnicodeData.txt"] or file_version(folder, "PropList.txt")
    for n, v in versions.items():
        if v is not None and v != version:
            sys.exit("version mismatch: %s is %s, PropList.txt is %s" % (n, v, version))
    if version is None:
        sys.exit("cannot read the UCD version")

    gc = [CATEGORIES.index("Cn")] * MAX
    ccc = [0] * MAX
    upper = [0] * MAX
    lower = [0] * MAX
    title = [0] * MAX
    decomp = {}
    first = None
    for f in lines(folder, "UnicodeData.txt"):
        cp = int(f[0], 16)
        cat = CATEGORIES.index(f[2])
        if f[1].endswith(", First>"):
            first = cp
            continue
        span = range(first, cp + 1) if f[1].endswith(", Last>") else range(cp, cp + 1)
        first = None
        for c in span:
            gc[c] = cat
            ccc[c] = int(f[3])
            if f[12]:
                upper[c] = int(f[12], 16) - c
            if f[13]:
                lower[c] = int(f[13], 16) - c
            if f[14]:
                title[c] = int(f[14], 16) - c
            elif f[12]:
                title[c] = upper[c]  # UAX #44: an empty titlecase field means the uppercase mapping
        if f[5]:
            compat = f[5].startswith("<")
            mapping = codes(f[5].split(">", 1)[1] if compat else f[5])
            decomp[cp] = (compat, mapping)

    white = binary_property(folder, "PropList.txt", "White_Space")
    soft = binary_property(folder, "PropList.txt", "Soft_Dotted")
    up_prop = binary_property(folder, "DerivedCoreProperties.txt", "Uppercase")
    lo_prop = binary_property(folder, "DerivedCoreProperties.txt", "Lowercase")
    cased = binary_property(folder, "DerivedCoreProperties.txt", "Cased")
    ignorable = binary_property(folder, "DerivedCoreProperties.txt", "Case_Ignorable")
    exclusion = binary_property(folder, "DerivedNormalizationProps.txt", "Full_Composition_Exclusion")

    special = {}
    for f in lines(folder, "SpecialCasing.txt"):
        if len(f) >= 5 and f[4]:
            continue  # conditional: written out in okay.unicode.chars
        special[int(f[0], 16)] = (codes(f[1]), codes(f[2]), codes(f[3]))

    fold = [0] * MAX
    fold_full = {}
    turkic = {}
    for f in lines(folder, "CaseFolding.txt"):
        cp, status, mapping = int(f[0], 16), f[1], codes(f[2])
        if status in ("C", "S"):
            fold[cp] = mapping[0] - cp
        elif status == "F":
            fold_full[cp] = mapping
        elif status == "T":
            turkic[cp] = mapping

    pairs = {}
    for cp, (compat, mapping) in decomp.items():
        if not compat and len(mapping) == 2 and cp not in exclusion:
            pairs[(mapping[0], mapping[1])] = cp
    seconds = {b for (_, b) in pairs}
    firsts = {a for (a, _) in pairs}

    prop_ids, prop_list = {}, []
    case_ids, case_list = {}, []
    prop_of = [0] * MAX
    case_of = [0] * MAX
    for c in range(MAX):
        props = gc[c] | (ccc[c] << 5)
        props |= F_WHITE_SPACE if c in white else 0
        props |= F_UPPERCASE if c in up_prop else 0
        props |= F_LOWERCASE if c in lo_prop else 0
        props |= F_CASED if c in cased else 0
        props |= F_CASE_IGNORABLE if c in ignorable else 0
        props |= F_SPECIAL if c in special else 0
        props |= F_FOLD_FULL if c in fold_full else 0
        props |= F_SOFT_DOTTED if c in soft else 0
        if c in decomp:
            props |= F_DECOMP | (F_COMPAT if decomp[c][0] else 0)
        props |= F_COMPOSE_SECOND if c in seconds else 0
        props |= F_COMPOSE_FIRST if c in firsts else 0
        prop_of[c] = prop_ids.setdefault(props, len(prop_ids))
        if prop_of[c] == len(prop_list):
            prop_list.append(props)
        key = (upper[c], lower[c], title[c], fold[c])
        case_of[c] = case_ids.setdefault(key, len(case_ids))
        if case_of[c] == len(case_list):
            case_list.append(key)

    dkeys = sorted(decomp)
    dstart = [0]
    dcodes = []
    for k in dkeys:
        dcodes.extend(decomp[k][1])
        dstart.append(len(dcodes))

    ckeys = sorted(pairs)
    skeys = sorted(special)
    fkeys = sorted(fold_full)

    t = {
        "version": version,
        "prop_trie": trie(prop_of, PROP_MID, PROP_LOW), "props": prop_list,
        "case_trie": trie(case_of, CASE_MID, CASE_LOW),
        "upper": [r[0] for r in case_list], "lower": [r[1] for r in case_list],
        "title": [r[2] for r in case_list], "fold": [r[3] for r in case_list],
        "dkeys": dkeys, "dstart": dstart, "dcodes": dcodes,
        "ckeys": [(a << 21) | b for (a, b) in ckeys], "cinto": [pairs[p] for p in ckeys],
        "skeys": skeys, "special": special, "fkeys": fkeys, "fold_full": fold_full, "turkic": turkic,
    }
    return t


HEADER = (
    "// Generated by scripts/gen_unicode_tables.py from the Unicode Character Database %s\n"
    "// (https://www.unicode.org/Public/UCD/latest/ucd/). Do not edit: change the script and run it again.\n"
    "// Data: Copyright (c) 1991-2026 Unicode, Inc., under the Unicode License v3 (LICENSE-Unicode.txt beside this\n"
    "// file). The layout is described at the top of the script.\n\n")


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


LOOKUP = """
// The property record of a code point. Above U+10FFFF: the record of an unassigned one (category 29, Cn).
public function PropsOf(unsigned int cp) -> unsigned int {
    if (cp > 0x10FFFF) { return 29 }
    unsigned long mid = (PROP_TOP[(cp >> 9) as unsigned long] as unsigned long) * 32 + ((cp >> 4) & 31) as unsigned long
    unsigned long low = (PROP_MID[mid] as unsigned long) * 16 + (cp & 15) as unsigned long
    return PROP_RECORDS[PROP_LOW[low] as unsigned long] as unsigned int
}

// The canonical combining class of a code point (bits 5-12 of its record).
public function ClassOf(unsigned int cp) -> unsigned int { return (PropsOf(cp) >> 5) & 255 }

// The case record of a code point (an index into CASE_UPPER, CASE_LOWER, CASE_TITLE and CASE_FOLD).
public function CaseRecordOf(unsigned int cp) -> unsigned long {
    if (cp > 0x10FFFF) { return 0 }
    unsigned long mid = (CASE_TOP[(cp >> 10) as unsigned long] as unsigned long) * 64 + ((cp >> 4) & 63) as unsigned long
    unsigned long low = (CASE_MID[mid] as unsigned long) * 16 + (cp & 15) as unsigned long
    return CASE_LOW[low] as unsigned long
}

"""


def write_char_tables(t, path):
    parts = ["module okay.unicode.chartables\n\n", HEADER % t["version"],
             "// Read by okay.unicode.chars (and okay.unicode.normal for the combining classes).\n",
             'public const string_view VERSION = "%s"\n\n' % t["version"],
             "// The property record of code point cp: PROP_RECORDS[PROP_LOW[PROP_MID[PROP_TOP[cp >> 9] * 32 +\n"
             "// (cp >> 4 & 31)] * 16 + (cp & 15)]]: category (bits 0-4), combining class (5-12), flags (13-24, named\n"
             "// below). PropsOf and CaseRecordOf (after the property records) read the two tables.\n"]
    for name, values in zip(("PROP_TOP", "PROP_MID", "PROP_LOW"), t["prop_trie"]):
        parts.append(array(smallest(values), name, values, 32))
    parts.append(array(smallest(t["props"]), "PROP_RECORDS", t["props"], 12))
    flags = [(n, v) for n, v in globals().items() if n.startswith("F_")]
    parts.append("\n// The flags of a property record.\n")
    for n, v in sorted(flags, key=lambda x: x[1]):
        parts.append("public const unsigned int %s = 1 << %d\n" % (n[2:], v.bit_length() - 1))
    parts.append(LOOKUP)
    parts.append("\n// The case record of cp: CASE_LOW[CASE_MID[CASE_TOP[cp >> 10] * 64 + (cp >> 4 & 63)] * 16 + (cp & 15)];\n"
                 "// its simple mappings as differences (mapped code point - code point).\n")
    for name, values in zip(("CASE_TOP", "CASE_MID", "CASE_LOW"), t["case_trie"]):
        parts.append(array(smallest(values), name, values, 32))
    for key, name in (("upper", "CASE_UPPER"), ("lower", "CASE_LOWER"), ("title", "CASE_TITLE"),
                      ("fold", "CASE_FOLD")):
        parts.append(array(smallest(t[key], True), name, t[key]))
    parts.append("\n// SpecialCasing.txt's unconditional full mappings (lower, title, upper) as UTF-8.\n")
    parts.append(array(smallest(t["skeys"]), "SPECIAL_KEYS", t["skeys"], 16))
    for i, name in ((0, "SPECIAL_LOWER"), (1, "SPECIAL_TITLE"), (2, "SPECIAL_UPPER")):
        parts.append(array("string_view", name, [utf8_literal(t["special"][k][i]) for k in t["skeys"]], 8))
    parts.append("\n// CaseFolding.txt's full foldings (status F) as UTF-8.\n")
    parts.append(array(smallest(t["fkeys"]), "FOLD_KEYS", t["fkeys"], 16))
    parts.append(array("string_view", "FOLD_TEXT", [utf8_literal(t["fold_full"][k]) for k in t["fkeys"]], 8))
    write(path, "".join(parts))


def write_normal_tables(t, path):
    parts = ["module okay.unicode.normaltables\n\n", HEADER % t["version"],
             "// Read by okay.unicode.normal.\n\n",
             "// Decomposition mappings (one level), sorted by code point: DECOMP_KEYS[i]'s mapping is\n"
             "// DECOMP_CODES[DECOMP_START[i] .. DECOMP_START[i + 1]].\n"]
    parts.append(array(smallest(t["dkeys"]), "DECOMP_KEYS", t["dkeys"], 16))
    parts.append(array(smallest(t["dstart"]), "DECOMP_START", t["dstart"], 20))
    parts.append(array(smallest(t["dcodes"]), "DECOMP_CODES", t["dcodes"], 16))
    parts.append("\n// Canonical composition: first << 21 | second, sorted, and the composite.\n")
    parts.append(array("unsigned long", "COMPOSE_KEYS", t["ckeys"], 8))
    parts.append(array(smallest(t["cinto"]), "COMPOSE_INTO", t["cinto"], 16))
    write(path, "".join(parts))


# ---- the normalization test's data

def normalization_lines(folder):
    """NormalizationTest.txt as (part, [c1..c5]) with each column a list of code points."""
    part = None
    out = []
    with open(os.path.join(folder, "NormalizationTest.txt"), encoding="utf-8") as f:
        for raw in f:
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            if line.startswith("@Part"):
                part = int(line[5:].split()[0])
                continue
            cols = [codes(c) for c in line.split(";")[:5]]
            out.append((part, cols))
    return out


def pick_test_lines(rows):
    """The fixed rule: every line of every part except 1 and 2; of part 2 (canonical ordering, 2,004 lines) every 8th
    line; of part 1 (one line per code point that changes, about 17,000) every 16th line."""
    chosen = []
    seen = {}
    for part, cols in rows:
        k = seen.get(part, 0)
        seen[part] = k + 1
        if (part == 1 and k % 16) or (part == 2 and k % 8):
            continue
        chosen.append((part, cols))
    return chosen


def ranges_of(points):
    out = []
    for c in sorted(points):
        if out and out[-1][1] == c - 1:
            out[-1][1] = c
        else:
            out.append([c, c])
    return out


def write_test_data(folder, path, version):
    rows = normalization_lines(folder)
    part1 = {cols[0][0] for part, cols in rows if part == 1}
    chosen = pick_test_lines(rows)
    lines_out = []
    for part, cols in chosen:
        fields = []
        for i, c in enumerate(cols):
            same = next((j for j in range(i) if cols[j] == c), None)
            fields.append(str(same + 1) if same is not None else " ".join("%X" % x for x in c))
        lines_out.append("%d;%s" % (part, ";".join(fields)))
    text = ["module normdata\n\n",
            "// Generated by scripts/gen_unicode_tables.py from NormalizationTest-%s.txt\n"
            "// (https://www.unicode.org/Public/UCD/latest/ucd/). Do not edit. Data: Copyright (c) 1991-2026 Unicode, Inc.,\n"
            "// Unicode License v3 (okayscript/okay/unicode/LICENSE-Unicode.txt).\n" % version,
            "// LINES: the file's lines chosen by pick_test_lines (every line of parts 0, 3, 4 and 5, every 8th of part 2,\n"
            "// every 16th of part 1), one per line: part;c1;c2;c3;c4;c5, each column code points in hex, or the number\n"
            "// (1 to 4) of an earlier column it equals.\n",
            'public const string_view VERSION = "%s"\n' % version,
            'public const string_view LINES = """\n' + "\n".join(lines_out) + '\n"""\n\n',
            "// The code points in c1 of part 1, as first, last pairs: every other code point is the same in all four\n"
            "// forms (the file's own rule).\n"]
    flat = [v for r in ranges_of(part1) for v in r]
    text.append(array("unsigned int", "PART1", flat, 12))
    write(path, "".join(text))
    return len(chosen), len(flat) // 2


# The conditional lines of SpecialCasing.txt that okay.unicode.chars writes out by hand (code point, condition list).
# If a newer UCD changes them, this script stops so the code is changed with it.
KNOWN_CONDITIONAL = {
    ("03A3", "03C2", "03A3", "03A3", "Final_Sigma"),
    ("0307", "0307", "", "", "lt After_Soft_Dotted"),
    ("0049", "0069 0307", "0049", "0049", "lt More_Above"),
    ("004A", "006A 0307", "004A", "004A", "lt More_Above"),
    ("012E", "012F 0307", "012E", "012E", "lt More_Above"),
    ("00CC", "0069 0307 0300", "00CC", "00CC", "lt"),
    ("00CD", "0069 0307 0301", "00CD", "00CD", "lt"),
    ("0128", "0069 0307 0303", "0128", "0128", "lt"),
    ("0130", "0069", "0130", "0130", "tr"),
    ("0130", "0069", "0130", "0130", "az"),
    ("0307", "", "0307", "0307", "tr After_I"),
    ("0307", "", "0307", "0307", "az After_I"),
    ("0049", "0131", "0049", "0049", "tr Not_Before_Dot"),
    ("0049", "0131", "0049", "0049", "az Not_Before_Dot"),
    ("0069", "0069", "0130", "0130", "tr"),
    ("0069", "0069", "0130", "0130", "az"),
}
KNOWN_TURKIC_FOLDS = {(0x49, (0x131,)), (0x130, (0x69,))}


def check_special_casing_conditions(folder, t):
    found = {tuple(f[:5]) for f in lines(folder, "SpecialCasing.txt") if len(f) >= 5 and f[4]}
    if found != KNOWN_CONDITIONAL:
        sys.exit("SpecialCasing.txt's conditional lines changed: update okay.unicode.chars and KNOWN_CONDITIONAL\n"
                 "new: %s\ngone: %s" % (sorted(found - KNOWN_CONDITIONAL), sorted(KNOWN_CONDITIONAL - found)))
    turkic = {(k, tuple(v)) for k, v in t["turkic"].items()}
    if turkic != KNOWN_TURKIC_FOLDS:
        sys.exit("CaseFolding.txt's T lines changed: update okay.unicode.chars and KNOWN_TURKIC_FOLDS")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--from", dest="src")
    ap.add_argument("--download")
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument("--out-dir", default=os.path.join(root, "okayscript/okay/unicode"))
    ap.add_argument("--test-out",
                    default=os.path.join(root, "okayscript/native/tests/run/unicode_normalization/normdata.okay"))
    a = ap.parse_args()
    folder = a.src
    if a.download:
        fetch(a.download)
        folder = a.download
    if not folder:
        ap.error("give --from DIR or --download DIR")
    t = build(folder)
    check_special_casing_conditions(folder, t)
    chars = os.path.join(a.out_dir, "chartables.okay")
    normal = os.path.join(a.out_dir, "normaltables.okay")
    write_char_tables(t, chars)
    write_normal_tables(t, normal)
    n, r = write_test_data(folder, a.test_out, t["version"])
    print("UCD %s: %d property records, %d case records, %d decompositions, %d composition pairs, %d special, "
          "%d full folds; chartables.okay %d bytes, normaltables.okay %d bytes; test: %d lines, %d part-1 ranges, %d bytes"
          % (t["version"], len(t["props"]), len(t["upper"]), len(t["dkeys"]), len(t["ckeys"]), len(t["skeys"]),
             len(t["fkeys"]), os.path.getsize(chars), os.path.getsize(normal), n, r, os.path.getsize(a.test_out)))


if __name__ == "__main__":
    main()
