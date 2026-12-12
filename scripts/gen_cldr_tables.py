#!/usr/bin/env python3
"""Writes okay.locale's CLDR tables: okayscript/okay/locale/data.okay (module okay.locale.data) and the plural-sample
test okayscript/native/tests/run/locale_cldr_plurals.okay (+ .out).

Source: the Unicode Common Locale Data Repository (CLDR), a released version's core.zip from the official site
https://unicode.org/Public/cldr/<version>/core.zip (owner approval for this data table: issue #422, 2026-12-12). The
data is under the Unicode License v3 (okayscript/okay/locale/LICENSE-Unicode.txt, docs/status/THIRD_PARTY.md).

What is taken (UTS #35, "Unicode Locale Data Markup Language"):
  - Part 3 "Language Plural Rules": common/supplemental/plurals.xml (cardinal) and ordinals.xml (ordinal): every
    language's rules, as text (okay.locale evaluates them at run time with its own reader), and their @integer and
    @decimal samples (into the test only).
  - Part 3 "Number Symbols" and "Number Patterns" for the latn numbering system: decimal, group, minusSign,
    percentSign; the standard decimal and percent patterns; minimumGroupingDigits.
  - Part 4 "Calendar Elements" for the gregorian calendar: format-context month names (wide, abbreviated), day names
    (wide, abbreviated), abbreviated eras, and the medium date pattern.
  - Part 1 "Locale Inheritance and Matching" / "Inheritance and Validity": parentLocales (common/supplemental/
    supplementalData.xml, the set without a component), truncation, then root; alias elements in root are followed
    (lookup restarts in the original locale with the rewritten path). Values marked draft="unconfirmed" or
    draft="provisional" are not used (the parent's value is), as CLDR's production data does.
  - Which locales: every common/main locale whose inheritance chain reaches a locale listed at "modern" in
    common/properties/coverageLevels.txt (CLDR's own coverage data). A locale whose resolved row equals what the
    run-time lookup (RFC 4647 truncation of the tag) already finds is left out, so the table only keeps differences.

Written for this project from UTS #35's text; no code from CLDR's tools, ICU or any other project.

  python3 scripts/gen_cldr_tables.py --download 49     fetch cldr-common-49.zip (the same bytes as core.zip) from
                                                       unicode.org, check its SHA-512 against hashes/SHASUM512.txt,
                                                       then write (the download is deleted afterwards)
  python3 scripts/gen_cldr_tables.py --cldr PATH --version 49   PATH is core.zip or the folder it unpacks to
  add --check to compare with the committed files instead of writing (exit 1 when they differ).
"""
import argparse
import hashlib
import io
import os
import shutil
import sys
import tempfile
import urllib.request
import xml.etree.ElementTree as ET
import zipfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
OUT_MODULE = os.path.join(ROOT, "okayscript", "okay", "locale", "data.okay")
OUT_TEST = os.path.join(ROOT, "okayscript", "native", "tests", "run", "locale_cldr_plurals.okay")
OUT_TEST_OUT = OUT_TEST[:-5] + ".out"
OUT_LICENSE = os.path.join(ROOT, "okayscript", "okay", "locale", "LICENSE-Unicode.txt")
BASE_URL = "https://unicode.org/Public/cldr/"
SEP = "\t"  # between the items of one packed string (checked: no CLDR value used here has a tab)
CATEGORIES = ["zero", "one", "two", "few", "many", "other"]


# ---- reading the files (from a folder or straight from core.zip)

class Source:
    def __init__(self, path):
        self.zip = None
        self.dir = None
        if os.path.isdir(path):
            self.dir = path
        else:
            self.zip = zipfile.ZipFile(path)

    def read(self, name):
        if self.zip is not None:
            return self.zip.read(name)
        with open(os.path.join(self.dir, name), "rb") as f:
            return f.read()

    def main_locales(self):
        if self.zip is not None:
            names = [n for n in self.zip.namelist() if n.startswith("common/main/") and n.endswith(".xml")]
            return sorted(os.path.basename(n)[:-4] for n in names)
        return sorted(n[:-4] for n in os.listdir(os.path.join(self.dir, "common", "main")) if n.endswith(".xml"))


def download(version, folder):
    # cldr-common-<version>.zip (the same bytes as core.zip in that folder), checked against hashes/SHASUM512.txt.
    url = BASE_URL + version + "/"
    name = "cldr-common-%s.zip" % version
    readme = urllib.request.urlopen(url + "README.html").read().decode("utf-8", "replace")
    if "future CLDR release" in readme:
        sys.exit("CLDR %s is not a released version (its README says so)" % version)
    sums = urllib.request.urlopen(url + "hashes/SHASUM512.txt").read().decode("ascii")
    want = None
    for line in sums.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[1] == name:
            want = parts[0]
    data = urllib.request.urlopen(url + name).read()
    if want is None or hashlib.sha512(data).hexdigest() != want:
        sys.exit("%s's SHA-512 does not match hashes/SHASUM512.txt" % name)
    path = os.path.join(folder, name)
    with open(path, "wb") as f:
        f.write(data)
    return path


# ---- one locale file as {path: value} and {path: alias target}

DISTINGUISHING = ("type", "numberSystem", "alt", "count", "id")


DEFAULT_STANDARD = ("decimalFormat", "percentFormat", "dateFormat", "timeFormat")


def step_of(el):
    s = el.tag
    if el.tag in DEFAULT_STANDARD and "type" not in el.attrib:
        s += "[@type='standard']"  # the DTD's default type
        for a in DISTINGUISHING[1:]:
            if a in el.attrib:
                s += "[@%s='%s']" % (a, el.attrib[a])
        return s
    for a in DISTINGUISHING:
        if a in el.attrib:
            s += "[@%s='%s']" % (a, el.attrib[a])
    return s


def load_ldml(data):
    tree = ET.parse(io.BytesIO(data))
    values, aliases = {}, {}

    def walk(el, path):
        for child in el:
            if not isinstance(child.tag, str):
                continue
            if child.tag == "alias":
                aliases[path] = child.attrib["path"]
                continue
            draft = child.attrib.get("draft", "")
            p = path + (step_of(child),)
            if len(child) == 0:
                if draft in ("unconfirmed", "provisional"):
                    continue
                values[p] = (child.text or "").strip(" \t\r\n")  # not str.strip(): it would also take U+00A0 and U+202F off
            else:
                walk(child, p)
    walk(tree.getroot(), ())
    return values, aliases


def split_path(text):
    # "../../calendar[@type='gregorian']/months" -> ["..", "..", "calendar[@type='gregorian']", "months"]
    out, depth, cur = [], 0, ""
    for ch in text:
        if ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
        if ch == "/" and depth == 0:
            out.append(cur)
            cur = ""
        else:
            cur += ch
    out.append(cur)
    return out


def apply_alias(base, target):
    # `base` is the path of the element holding the alias; the target is relative to it.
    p = list(base)
    for step in split_path(target):
        if step == "..":
            p.pop()
        else:
            p.append(step)
    return tuple(p)


class Cldr:
    def __init__(self, src):
        self.src = src
        self.files = {}
        sup = ET.parse(io.BytesIO(src.read("common/supplemental/supplementalData.xml"))).getroot()
        self.parents = {}
        for pl in sup.iter("parentLocales"):
            if "component" in pl.attrib:
                continue
            for p in pl.iter("parentLocale"):
                for loc in p.attrib["locales"].split():
                    self.parents[loc] = p.attrib["parent"]
        self.available = set(src.main_locales())

    def file(self, loc):
        if loc not in self.files:
            self.files[loc] = load_ldml(self.src.read("common/main/%s.xml" % loc))
        return self.files[loc]

    def parent(self, loc):
        if loc == "root":
            return None
        if loc in self.parents:
            return self.parents[loc]
        if "_" in loc:
            return loc[:loc.rfind("_")]
        return "root"

    def chain(self, loc):
        out = []
        while loc is not None:
            if loc in self.available:
                out.append(loc)
            loc = self.parent(loc)
        return out

    def get(self, loc, path, depth=0):
        if depth > 20:
            raise RuntimeError("alias loop at %s" % (path,))
        for l in self.chain(loc):
            values, aliases = self.file(l)
            if path in values:
                return values[path]
            for k in range(len(path), 0, -1):
                if path[:k] in aliases:
                    return self.get(loc, apply_alias(path[:k], aliases[path[:k]]) + path[k:], depth + 1)
        return None


# ---- what one locale's row holds

GREG = ("dates", "calendars", "calendar[@type='gregorian']")
MONTHS = [str(m) for m in range(1, 13)]
DAYS = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"]  # ISO order: okay.time's Weekday() is 1 for Monday


def names(c, loc, kind, width):
    if kind == "month":
        base = GREG + ("months", "monthContext[@type='format']", "monthWidth[@type='%s']" % width)
        keys = MONTHS
    else:
        base = GREG + ("days", "dayContext[@type='format']", "dayWidth[@type='%s']" % width)
        keys = DAYS
    out = []
    for k in keys:
        v = c.get(loc, base + ("%s[@type='%s']" % (kind, k),))
        if v is None:
            raise RuntimeError("%s: no %s %s %s" % (loc, width, kind, k))
        out.append(v)
    return SEP.join(out)


def eras(c, loc):
    base = GREG + ("eras", "eraAbbr")
    out = []
    for k in ("0", "1"):
        v = c.get(loc, base + ("era[@type='%s']" % k,))
        out.append(v if v is not None else "")
    return SEP.join(out)


def numbers(c, loc):
    sym = ("numbers", "symbols[@numberSystem='latn']")
    vals = []
    for name in ("decimal", "group", "minusSign", "percentSign"):
        v = c.get(loc, sym + (name,))
        if v is None:
            raise RuntimeError("%s: no %s" % (loc, name))
        vals.append(v)
    mg = c.get(loc, ("numbers", "minimumGroupingDigits"))
    dec = c.get(loc, ("numbers", "decimalFormats[@numberSystem='latn']", "decimalFormatLength",
                      "decimalFormat[@type='standard']", "pattern"))
    pct = c.get(loc, ("numbers", "percentFormats[@numberSystem='latn']", "percentFormatLength",
                      "percentFormat[@type='standard']", "pattern"))
    return SEP.join(vals + [mg or "1", dec, pct])


def date_pattern(c, loc):
    return c.get(loc, GREG + ("dateFormats", "dateFormatLength[@type='medium']", "dateFormat[@type='standard']",
                              "pattern"))


def row(c, loc):
    return (numbers(c, loc), names(c, loc, "month", "wide"), names(c, loc, "month", "abbreviated"),
            names(c, loc, "day", "wide"), names(c, loc, "day", "abbreviated"), date_pattern(c, loc), eras(c, loc))


def bcp47(loc):
    # CLDR's file names to BCP 47 in the case okay.locale.ParseTag writes: language lower, Script title, REGION upper,
    # variants lower.
    parts = loc.split("_")
    out = [parts[0].lower()]
    for p in parts[1:]:
        if len(p) == 4 and p.isalpha():
            out.append(p.title())
        elif (len(p) == 2 and p.isalpha()) or (len(p) == 3 and p.isdigit()):
            out.append(p.upper())
        else:
            out.append(p.lower())
    return "-".join(out)


def truncations(tag):
    # RFC 4647 lookup (as okay.locale.FallbackChain): take the last subtag off, and a one-letter subtag left at the end.
    out = []
    cur = tag
    while cur:
        out.append(cur)
        if "-" not in cur:
            break
        cur = cur[:cur.rfind("-")]
        if "-" in cur and len(cur) - cur.rfind("-") - 1 == 1:
            cur = cur[:cur.rfind("-")]
    return out


# ---- plural rules

def read_plurals(data):
    root = ET.parse(io.BytesIO(data)).getroot()
    out = {}  # locale -> [(category, condition, samples)]
    for rules in root.iter("pluralRules"):
        items = []
        for r in rules.iter("pluralRule"):
            text = (r.text or "").strip(" \t\r\n")
            at = text.find("@")
            cond = (text if at < 0 else text[:at]).strip()
            samples = "" if at < 0 else text[at:].strip()
            items.append((r.attrib["count"], cond, samples))
        for loc in rules.attrib["locales"].split():
            out[loc] = items
    return out


def rule_text(items):
    # "one: i = 1 and v = 0; few: ..." (okay.locale.ParsePluralRules's form) with "other" (always last, with no
    # condition) left out.
    parts = []
    for cat, cond, _ in items:
        if cat == "other":
            if cond:
                raise RuntimeError("an 'other' rule with a condition")
            continue
        if ":" in cond or ";" in cond:
            raise RuntimeError("unexpected character in %r" % cond)
        parts.append("%s: %s" % (cat, cond))
    return "; ".join(parts)


# ---- writing OkayScript

def okay_string(s):
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\t":
            out.append("\\t")
        elif o < 0x20 or o == 0x7F:
            out.append("\\u{%X}" % o)
        elif o in (0xA0, 0xAD, 0x61C, 0xFEFF) or 0x2000 <= o <= 0x206F:
            out.append("\\u{%X}" % o)  # spaces, marks and other characters that cannot be seen: written as escapes
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def render(version, c, coverage_modern, plural_c, plural_o):
    # Which locales: those whose chain reaches a modern-coverage one.
    modern = set(coverage_modern)
    chosen = []
    for loc in sorted(c.available):
        if loc == "root":
            continue
        if any(l in modern for l in c.chain(loc)):
            chosen.append(loc)
    rows = {"root": row(c, "root")}
    for loc in chosen:
        rows[loc] = row(c, loc)
    # Keep a locale only when the run-time lookup would not already find the same row.
    kept = {}
    for loc in sorted(rows, key=lambda l: (l.count("_"), l)):
        if loc == "root":
            continue
        tag = bcp47(loc)
        found = rows["root"]
        for t in truncations(tag)[1:]:
            if t in kept:
                found = kept[t]
                break
        if rows[loc] != found:
            kept[tag] = rows[loc]

    pool, pool_index = [], {}

    def intern(s):
        if s not in pool_index:
            pool_index[s] = len(pool)
            pool.append(s)
        return pool_index[s]

    intern("")
    root_ids = [intern(x) for x in rows["root"]]
    locale_rows = []
    for tag in sorted(kept):
        locale_rows.append((tag, [intern(x) for x in kept[tag]]))

    # Plural rules: one row per locale id of either file; 65535 = "this file has no rules for it, keep looking".
    plural_tags = {}
    for loc, items in plural_c.items():
        plural_tags.setdefault(bcp47(loc) if loc != "root" else "", [65535, 65535])[0] = intern(rule_text(items))
    for loc, items in plural_o.items():
        plural_tags.setdefault(bcp47(loc) if loc != "root" else "", [65535, 65535])[1] = intern(rule_text(items))
    root_plural = plural_tags.pop("", [0, 0])
    if root_plural[0] == 65535:
        root_plural[0] = intern("")
    if root_plural[1] == 65535:
        root_plural[1] = intern("")
    if len(pool) >= 65535:
        raise RuntimeError("the string pool is too big for unsigned short indexes")

    L = []
    w = L.append
    w("module okay.locale.data")
    w("")
    w("// Generated by scripts/gen_cldr_tables.py from CLDR %s (https://unicode.org/Public/cldr/%s/core.zip). Do not edit:" % (version, version))
    w("// rerun the script. The data is the Unicode Consortium's, under the Unicode License v3 (LICENSE-Unicode.txt beside")
    w("// this file; docs/status/THIRD_PARTY.md). okay.locale reads it; this module has no code of its own.")
    w("//")
    w("// TEXT holds every distinct string once. A packed string's items are split by a tab:")
    w("//   numbers: decimal mark, group mark, minus sign, percent sign, minimum grouping digits, decimal pattern,")
    w("//            percent pattern (latn numbering system)")
    w("//   names:   12 months (January first) or 7 days (Monday first), format context, gregorian calendar")
    w("//   eras:    the abbreviated eras, BC then AD")
    w("//   plural rules: `category: condition` for each category but `other`, split by \"; \" (UTS #35 part 3's syntax)")
    w("// LOCALES: one row per locale that differs from what RFC 4647 truncation of its tag finds (sorted by tag);")
    w("// LOCALES[0] (tag "") is CLDR's root locale. Locales: every CLDR %s locale whose inheritance chain reaches one at the" % version)
    w("// \"modern\" level of common/properties/coverageLevels.txt (%d such languages, %d locales, %d rows kept)." % (len(modern), len(chosen), len(locale_rows)))
    w("")
    w("public const string_view VERSION = %s" % okay_string(version))
    w("")
    w("public struct LocaleRow {")
    w("    public string_view tag")
    w("    public unsigned short numbers")
    w("    public unsigned short monthsWide")
    w("    public unsigned short monthsShort")
    w("    public unsigned short daysWide")
    w("    public unsigned short daysShort")
    w("    public unsigned short datePattern")
    w("    public unsigned short eras")
    w("}")
    w("")
    w("public struct PluralRow {")
    w("    public string_view tag")
    w("    public unsigned short cardinal  // 65535: no rule here, keep looking")
    w("    public unsigned short ordinal")
    w("}")
    w("")
    w("public const unsigned short NONE = 65535")
    w("")
    fields = ("numbers", "monthsWide", "monthsShort", "daysWide", "daysShort", "datePattern", "eras")

    def lrow(tag, ids):
        return "LocaleRow { tag = %s, %s }" % (okay_string(tag), ", ".join("%s = %d" % (f, i) for f, i in zip(fields, ids)))
    w("public const LocaleRow[] LOCALES = [")
    w("    %s,  // CLDR's root locale" % lrow("", root_ids))
    for tag, ids in locale_rows:
        w("    %s," % lrow(tag, ids))
    w("]")
    w("")
    w("public const unsigned short PLURAL_ROOT_CARDINAL = %d" % root_plural[0])
    w("public const unsigned short PLURAL_ROOT_ORDINAL = %d" % root_plural[1])
    w("")
    w("public const PluralRow[] PLURALS = [")
    for tag in sorted(plural_tags):
        cv, ov = plural_tags[tag]
        w("    PluralRow { tag = %s, cardinal = %d, ordinal = %d }," % (okay_string(tag), cv, ov))
    w("]")
    w("")
    w("public const string_view[] TEXT = [")
    for s in pool:
        w("    %s," % okay_string(s))
    w("]")
    return "\n".join(L) + "\n", len(chosen), len(locale_rows), len(pool)


def render_test(version, plural_c, plural_o):
    # Every sample of every rule, with the category it must give (CLDR's own test data for the rules).
    L = []
    w = L.append
    w("// Generated by scripts/gen_cldr_tables.py from CLDR %s's plurals.xml and ordinals.xml. Do not edit: rerun the" % version)
    w("// script. Each line: kind (c cardinal, o ordinal), a locale, a category, and that rule's @integer/@decimal samples")
    w("// as CLDR writes them (UTS #35 part 3, \"Samples\"): every sample must give the rule's category.")
    w("import okay.locale.formats")
    w("import okay.text")
    w("")
    w("const string_view[] kSamples = [")
    count = 0
    expected = 0
    for kind, table in (("c", plural_c), ("o", plural_o)):
        for loc in sorted(table):
            for cat, _, samples in table[loc]:
                if not samples:
                    continue
                tag = "root" if loc == "root" else bcp47(loc)
                w("    %s," % okay_string("%s %s %s %s" % (kind, tag, cat, samples)))
                count += 1
                expected += count_samples(samples)
    w("]")
    w("")
    w(TEST_BODY)
    out = "rules %d\nsamples %d\nwrong 0\n" % (count, expected)
    return "\n".join(L) + "\n", out


def count_samples(samples):
    # How many numbers the sample text stands for, worked out here independently of the OkayScript test's own reading.
    n = 0
    for part in samples.replace("@integer", ",").replace("@decimal", ",").split(","):
        part = part.strip()
        if not part or part == "…":
            continue
        if "~" in part:
            a, b = part.split("~")
            if "c" in a:
                raise RuntimeError("a range with an exponent")
            digits = len(a.split(".")[1]) if "." in a else 0
            n += int(round(float(b) * 10 ** digits)) - int(round(float(a) * 10 ** digits)) + 1
        else:
            n += 1
    return n


TEST_BODY = r'''// A sample's form: a number, or `a~b` (every number from a to b in steps of the last written digit; a and b have the
// same number of digits after the point), or `…` (more of the same; skipped).
function Check(string_view tag, string_view category, string_view sample, bool ordinal, ref long seen, ref long wrong) {
    string_view lang = if (tag == "root") "und" else tag
    string_view got = formats.PluralCategory(lang, sample, ordinal)
    seen++
    if (got != category) {
        wrong++
        print($"{tag} {sample}: {got}, not {category}")
    }
}

function main() {
    long seen = 0
    long wrong = 0
    foreach (line in kSamples) {
        List<string_view> head = List<string_view>()
        foreach (word in text.Split(line, " ")) {
            head.Push(word)
        }
        bool ordinal = head.Get(0) == "o"
        string_view tag = head.Get(1)
        string_view category = head.Get(2)
        long at = text.Find(line, "@")
        string marks = text.Replace(line[at as unsigned long..line.length], "@integer", ",")
        string samples = text.Replace(marks.AsStr(), "@decimal", ",")
        foreach (raw in text.Split(samples.AsStr(), ",")) {
            string_view item = text.Trim(raw)
            if (item.length == 0 || item == "…") {
                continue
            }
            long tilde = text.Find(item, "~")
            if (tilde < 0) {
                Check(tag, category, item, ordinal, ref seen, ref wrong)
                continue
            }
            string_view a = item[0..tilde as unsigned long]
            string_view b = item[(tilde as unsigned long) + 1..item.length]
            long dot = text.Find(a, ".")
            unsigned long places = if (dot >= 0) a.length - (dot as unsigned long) - 1 else 0
            string digitsA = text.Replace(a, ".", "")
            string digitsB = text.Replace(b, ".", "")
            long from = 0
            long to = 0
            text.ParseI64(digitsA.AsStr(), ref from)
            text.ParseI64(digitsB.AsStr(), ref to)
            for v in from..to + 1 {
                string s = string()
                string whole = $"{v}"
                while (whole.Length() <= places) {
                    string z = string("0")
                    z.Append(whole.AsStr())
                    whole = z
                }
                if (places == 0) {
                    s.Append(whole.AsStr())
                } else {
                    s.Append(whole.AsStr()[0..whole.Length() - places])
                    s.PushByte('.')
                    s.Append(whole.AsStr()[whole.Length() - places..whole.Length()])
                }
                Check(tag, category, s.AsStr(), ordinal, ref seen, ref wrong)
            }
        }
    }
    print($"rules {kSamples.length}")
    print($"samples {seen}")
    print($"wrong {wrong}")
}'''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cldr", help="core.zip or the folder it unpacks to")
    ap.add_argument("--download", metavar="VERSION", help="fetch this released version's core.zip from unicode.org")
    ap.add_argument("--version", help="the CLDR version written into the files (with --cldr)")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    tmp = None
    if a.download:
        tmp = tempfile.mkdtemp(prefix="cldr-")
        path, version = download(a.download, tmp), a.download
        print("downloaded and checked %s" % os.path.basename(path))
    elif a.cldr:
        path, version = a.cldr, a.version
        if not version:
            sys.exit("--version is needed with --cldr")
    else:
        sys.exit("give --download VERSION or --cldr PATH --version VERSION")
    src = Source(path)
    c = Cldr(src)
    modern = []
    for line in src.read("common/properties/coverageLevels.txt").decode("utf-8").splitlines():
        if line.startswith("#") or ";" not in line:
            continue
        parts = [p.strip() for p in line.split(";")]
        if parts[1] == "modern":
            modern.append(parts[0])
    plural_c = read_plurals(src.read("common/supplemental/plurals.xml"))
    plural_o = read_plurals(src.read("common/supplemental/ordinals.xml"))
    module, n_locales, n_rows, n_pool = render(version, c, modern, plural_c, plural_o)
    test, test_out = render_test(version, plural_c, plural_o)
    license_text = src.read("LICENSE").decode("utf-8")
    if "UNICODE LICENSE V3" not in license_text:
        sys.exit("LICENSE has no Unicode License v3 part")
    license_text = ("The CLDR data in data.okay (and the samples in okayscript/native/tests/run/locale_cldr_plurals.okay)\n"
                    "comes from CLDR %s, https://unicode.org/Public/cldr/%s/core.zip, and is \"other content\" under the\n"
                    "Unicode License v3 below. The LICENSE file of that archive, word for word:\n\n" % (version, version)
                    + license_text)
    outs = [(OUT_MODULE, module), (OUT_TEST, test), (OUT_TEST_OUT, test_out), (OUT_LICENSE, license_text)]
    if tmp is not None:
        src.zip.close()
        shutil.rmtree(tmp)
    if a.check:
        bad = 0
        for p, t in outs:
            try:
                with open(p, encoding="utf-8") as f:
                    if f.read() != t:
                        print("differs: " + os.path.relpath(p, ROOT))
                        bad = 1
            except FileNotFoundError:
                print("missing: " + os.path.relpath(p, ROOT))
                bad = 1
        sys.exit(bad)
    for p, t in outs:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(t)
    print("CLDR %s: %d modern languages, %d locales, %d rows kept, %d strings; %s is %d bytes" % (
        version, len(modern), n_locales, n_rows, n_pool, os.path.relpath(OUT_MODULE, ROOT), len(module.encode("utf-8"))))


if __name__ == "__main__":
    main()
