#!/usr/bin/env python3
"""Package the OkayScript VS Code extension as a .vsix, and check it (design note 31).

    python3 tools/okayscript-vscode/make_vsix.py [--out FILE]     write the .vsix (default build/okayscript.vsix here)
    python3 tools/okayscript-vscode/make_vsix.py --check FILE     check a .vsix (also done after every write)

A .vsix is a ZIP file laid out as an Open Packaging Conventions package (ECMA-376 part 2): `[Content_Types].xml` (the
content type of every file extension in it), `extension.vsixmanifest` (the VSIX manifest, schema version 2.0: identity,
display name, the VS Code engine it needs, and the asset that is the extension's package.json) and the extension's own
files under `extension/`. Written here from those documented layouts with Python's standard library (zipfile and
xml.etree); no packaging tool of another project is run. The ZIP is written the same way every time (fixed dates, sorted
names), so the same sources give the same bytes.

The check cannot run VS Code, so it checks what can be checked without it: the ZIP layout, that both XML files are well
formed and say what the extension's package.json says, that every content type is declared, that every file the
package.json names is in the package, that the JSON files parse, and that every pattern of the colour grammar compiles
(in Python's `re`, whose syntax covers what the grammar uses; VS Code uses Oniguruma). Our own code.
"""
import argparse
import io
import json
import os
import re
import sys
import zipfile
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
# The extension's files, relative to this folder; they go under extension/ in the package.
FILES = ["package.json", "extension.js", "language-configuration.json", "syntaxes/okayscript.tmLanguage.json"]
CONTENT_TYPES = {".json": "application/json", ".js": "application/javascript", ".vsixmanifest": "text/xml"}
OPC_TYPES_NS = "http://schemas.openxmlformats.org/package/2006/content-types"
VSIX_NS = "http://schemas.microsoft.com/developer/vsx-schema/2011"
DATE = (2026, 1, 1, 0, 0, 0)


def xml_text(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")


def manifest(pkg):
    engine = pkg["engines"]["vscode"]
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<PackageManifest Version="2.0.0" xmlns="%s" xmlns:d="http://schemas.microsoft.com/developer/vsx-schema-design/2011">\n'
        "  <Metadata>\n"
        '    <Identity Language="en-US" Id="%s" Version="%s" Publisher="%s" />\n'
        "    <DisplayName>%s</DisplayName>\n"
        '    <Description xml:space="preserve">%s</Description>\n'
        "    <Tags>okayscript,okay</Tags>\n"
        "    <Categories>%s</Categories>\n"
        "    <GalleryFlags>Public</GalleryFlags>\n"
        "    <Properties>\n"
        '      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="%s" />\n'
        '      <Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace" />\n'
        "    </Properties>\n"
        "  </Metadata>\n"
        "  <Installation>\n"
        '    <InstallationTarget Id="Microsoft.VisualStudio.Code" />\n'
        "  </Installation>\n"
        "  <Dependencies />\n"
        "  <Assets>\n"
        '    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />\n'
        "  </Assets>\n"
        "</PackageManifest>\n"
        % (VSIX_NS, xml_text(pkg["name"]), xml_text(pkg["version"]), xml_text(pkg["publisher"]),
           xml_text(pkg["displayName"]), xml_text(pkg["description"]), xml_text(",".join(pkg.get("categories", []))),
           xml_text(engine)))


def content_types(names):
    exts = sorted({os.path.splitext(n)[1] for n in names})
    lines = ['<?xml version="1.0" encoding="utf-8"?>', '<Types xmlns="%s">' % OPC_TYPES_NS]
    for e in exts:
        lines.append('  <Default Extension="%s" ContentType="%s" />' % (e, CONTENT_TYPES[e]))
    lines.append("</Types>")
    return "\n".join(lines) + "\n"


def build(out):
    with open(os.path.join(HERE, "package.json"), encoding="utf-8") as f:
        pkg = json.load(f)
    entries = {}
    for rel in FILES:
        with open(os.path.join(HERE, rel), "rb") as f:
            entries["extension/" + rel] = f.read()
    entries["extension.vsixmanifest"] = manifest(pkg).encode("utf-8")
    entries["[Content_Types].xml"] = content_types(entries.keys()).encode("utf-8")
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name in ["[Content_Types].xml", "extension.vsixmanifest"] + sorted(n for n in entries if n.startswith("extension/")):
            info = zipfile.ZipInfo(name, DATE)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, entries[name])
    return out


def grammar_patterns(node, found):
    """Every match/begin/end regex in a TextMate grammar, with where it is."""
    if isinstance(node, dict):
        for key in ("match", "begin", "end"):
            if isinstance(node.get(key), str):
                found.append(node[key])
        for v in node.values():
            grammar_patterns(v, found)
    elif isinstance(node, list):
        for v in node:
            grammar_patterns(v, found)
    return found


def check(path):
    problems = []
    try:
        z = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as e:
        return ["not a ZIP file: %s" % e]
    names = z.namelist()
    if z.testzip() is not None:
        problems.append("a file in the ZIP is damaged")
    for required in ("[Content_Types].xml", "extension.vsixmanifest", "extension/package.json"):
        if required not in names:
            problems.append("missing " + required)
    for n in names:
        if n.startswith("/") or ".." in n.split("/") or "\\" in n:
            problems.append("unsafe name in the ZIP: " + n)
        if not (n in ("[Content_Types].xml", "extension.vsixmanifest") or n.startswith("extension/")):
            problems.append("file outside extension/: " + n)
    if problems:
        return problems
    # [Content_Types].xml: well formed, and every extension of a part declared
    types = ET.fromstring(z.read("[Content_Types].xml"))
    if types.tag != "{%s}Types" % OPC_TYPES_NS:
        problems.append("[Content_Types].xml: root is not Types in the OPC namespace")
    declared = {d.get("Extension").lower() for d in types.findall("{%s}Default" % OPC_TYPES_NS)}
    for n in names:
        if n == "[Content_Types].xml":
            continue
        ext = os.path.splitext(n)[1].lower()
        if ext not in declared:
            problems.append("no content type for %s" % n)
    # package.json and the manifest agree
    pkg = json.loads(z.read("extension/package.json").decode("utf-8"))
    for key in ("name", "publisher", "version", "engines", "main", "contributes"):
        if key not in pkg:
            problems.append("package.json has no " + key)
    m = ET.fromstring(z.read("extension.vsixmanifest"))
    ns = {"v": VSIX_NS}
    ident = m.find("v:Metadata/v:Identity", ns)
    if m.tag != "{%s}PackageManifest" % VSIX_NS or m.get("Version") != "2.0.0" or ident is None:
        problems.append("extension.vsixmanifest is not a version 2.0.0 PackageManifest with an Identity")
    else:
        for attr, key in (("Id", "name"), ("Version", "version"), ("Publisher", "publisher")):
            if ident.get(attr) != pkg.get(key):
                problems.append("manifest %s %r is not package.json's %s %r" % (attr, ident.get(attr), key, pkg.get(key)))
    engine = m.find("v:Metadata/v:Properties/v:Property[@Id='Microsoft.VisualStudio.Code.Engine']", ns)
    if engine is None or engine.get("Value") != pkg.get("engines", {}).get("vscode"):
        problems.append("manifest engine is not package.json's engines.vscode")
    target = m.find("v:Installation/v:InstallationTarget", ns)
    if target is None or target.get("Id") != "Microsoft.VisualStudio.Code":
        problems.append("manifest InstallationTarget is not Microsoft.VisualStudio.Code")
    assets = {a.get("Type"): a.get("Path") for a in m.findall("v:Assets/v:Asset", ns)}
    if assets.get("Microsoft.VisualStudio.Code.Manifest") != "extension/package.json":
        problems.append("manifest asset Microsoft.VisualStudio.Code.Manifest is not extension/package.json")
    # every file package.json names is in the package
    contributes = pkg.get("contributes", {})
    wanted = [pkg.get("main", "")]
    wanted += [lang.get("configuration") for lang in contributes.get("languages", []) if lang.get("configuration")]
    wanted += [g.get("path") for g in contributes.get("grammars", [])]
    for rel in wanted:
        n = "extension/" + os.path.normpath(rel).replace(os.sep, "/").lstrip("./")
        if rel.startswith("./"):
            n = "extension/" + os.path.normpath(rel[2:]).replace(os.sep, "/")
        if n not in names:
            problems.append("package.json names %s, which is not in the package" % rel)
    langs = {lang.get("id") for lang in contributes.get("languages", [])}
    if "okayscript" not in langs or ".okay" not in sum((lang.get("extensions", []) for lang in contributes.get("languages", [])), []):
        problems.append("package.json does not contribute the okayscript language for .okay files")
    commands = {c.get("command") for c in contributes.get("commands", [])}
    for c in ("okayscript.build", "okayscript.run", "okayscript.check", "okayscript.runScript"):
        if c not in commands:
            problems.append("package.json has no command " + c)
    activation = set(pkg.get("activationEvents", []))
    if "onLanguage:okayscript" not in activation:
        problems.append("package.json does not activate on the okayscript language")
    js = z.read("extension/" + pkg.get("main", "./extension.js").lstrip("./")).decode("utf-8")
    for registered in commands:
        if ("'%s'" % registered) not in js:
            problems.append("extension.js does not register %s" % registered)
    for required in re.findall(r"require\('([^']+)'\)", js):
        if required not in ("vscode", "child_process", "fs", "path"):
            problems.append("extension.js requires %s: only VS Code's and Node's own modules may be used" % required)
    # the JSON files parse; the grammar's patterns compile
    for n in names:
        if n.endswith(".json"):
            try:
                json.loads(z.read(n).decode("utf-8"))
            except ValueError as e:
                problems.append("%s: %s" % (n, e))
    for g in contributes.get("grammars", []):
        n = "extension/" + g["path"][2:] if g["path"].startswith("./") else "extension/" + g["path"]
        grammar = json.loads(z.read(n).decode("utf-8"))
        if grammar.get("scopeName") != g.get("scopeName"):
            problems.append("%s: scopeName %r is not package.json's %r" % (n, grammar.get("scopeName"), g.get("scopeName")))
        repo = grammar.get("repository", {})
        for inc in re.findall(r'"include":\s*"#([^"]+)"', json.dumps(grammar)):
            if inc not in repo:
                problems.append("%s: include #%s has no repository entry" % (n, inc))
        for pattern in grammar_patterns(grammar, []):
            try:
                re.compile(pattern)
            except re.error as e:
                problems.append("%s: pattern %r does not compile: %s" % (n, pattern, e))
    lc = json.loads(z.read("extension/language-configuration.json").decode("utf-8"))
    for key in ("wordPattern",):
        if key in lc:
            re.compile(lc[key])
    for key in ("increaseIndentPattern", "decreaseIndentPattern"):
        if key in lc.get("indentationRules", {}):
            re.compile(lc["indentationRules"][key])
    return problems


def colour_samples(grammar_path):
    """A few lines coloured by the grammar's top-level patterns (the first match at the earliest place wins, as in
    TextMate), compared with the scopes worked out by hand."""
    with open(grammar_path, encoding="utf-8") as f:
        grammar = json.load(f)
    repo = grammar["repository"]

    def flat(entry):
        if "patterns" in entry and "match" not in entry and "begin" not in entry:
            out = []
            for p in entry["patterns"]:
                out += flat(repo[p["include"][1:]] if "include" in p else p)
            return out
        return [entry]

    rules = []
    for p in grammar["patterns"]:
        rules += flat(repo[p["include"][1:]])

    def first_scope(line, word):
        at = 0
        while at < len(line):
            best = None
            for r in rules:
                m = re.compile(r.get("match") or r.get("begin")).search(line, at)
                if m and (best is None or m.start() < best[1].start()):
                    best = (r, m)
            if not best:
                return None
            r, m = best
            if m.end() == m.start():
                at += 1
                continue
            if "captures" in r:
                for k, v in r["captures"].items():
                    if m.group(int(k)) == word and m.start(int(k)) <= line.find(word, at) < m.end(int(k)):
                        return v["name"]
            if m.start() <= line.find(word, at) < m.end():
                return r.get("name")
            at = m.end()
        return None

    samples = [
        ("module shapes.util", "shapes.util", "entity.name.namespace.okayscript"),
        ("import okay.math as m", "as", "keyword.other.as.okayscript"),
        ("public struct Point {", "Point", "entity.name.type.okayscript"),
        ("    int x", "int", "support.type.primitive.okayscript"),
        ("    if (a >= 0x1F) return 2.5e3", "0x1F", "constant.numeric.hex.okayscript"),
        ("    if (a >= 0x1F) return 2.5e3", "return", "keyword.control.okayscript"),
        ("    if (a >= 0x1F) return 2.5e3", "2.5e3", "constant.numeric.float.okayscript"),
        ('    print("a\\n") // note', "print", "entity.name.function.okayscript"),
        ('    print("a\\n") // note', "// note", "comment.line.double-slash.okayscript"),
        ("    var c = 'x'", "'x'", "string.quoted.single.okayscript"),
        ("        Box(w, h) => return w * h", "=>", "keyword.operator.arrow.okayscript"),
        ("    ref this", "this", "variable.language.this.okayscript"),
    ]
    problems = []
    for line, word, want in samples:
        got = first_scope(line, word)
        if got != want:
            problems.append("colour of %r in %r: %s, expected %s" % (word, line, got, want))
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=os.path.join(HERE, "build", "okayscript.vsix"))
    ap.add_argument("--check", metavar="FILE", help="only check this .vsix")
    a = ap.parse_args()
    path = a.check or build(a.out)
    problems = check(path) + colour_samples(os.path.join(HERE, "syntaxes", "okayscript.tmLanguage.json"))
    for p in problems:
        print("FAIL: vsix: " + p)
    if problems:
        return 1
    with zipfile.ZipFile(path) as z:
        count = len(z.namelist())
    print("PASS: vsix %s (%d files, %d bytes)" % (path, count, os.path.getsize(path)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
