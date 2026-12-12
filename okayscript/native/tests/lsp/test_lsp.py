#!/usr/bin/env python3
"""`okayscript lsp` request/response tests (docs/scripting/okayscript_systems_design.md, section 31).

    python3 test_lsp.py <okayscript>

Starts the server, sends Language Server Protocol messages (JSON-RPC 2.0 after a Content-Length header, as the
protocol's base specification describes) and checks every reply: the diagnostics of a good file (none) and of a bad
one (the checker's code, message and range), hover, go to definition, completion, document symbols, a change that
breaks the file, a program file (no `module` line), a script file of an engine project, the fileKind setting, an
unknown method, several diagnostics per file with warnings and "did you mean" (design note 117), its quick fix,
incremental changes, a module file without main, hover in a file with mistakes and on library functions, references,
highlights, signature help, workspace symbols, semantic tokens, inlay hints, folding ranges, code lenses (step 13),
and shutdown and exit. The expected values were worked out by hand
from the files in this folder. Standard library only. Our own code.
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FAILS = []
PASSES = 0


def check(name, ok, got=None):
    global PASSES
    if ok:
        PASSES += 1
    else:
        FAILS.append(name)
        print("FAIL: lsp %s: got %s" % (name, json.dumps(got)[:600] if got is not None else "nothing"))


class Server:
    def __init__(self, exe):
        # the server finds the library's .okay files (go to definition into okay/) beside its own folder; a compiler
        # built elsewhere (OKAYSCRIPT_OUT) is told where this checkout's library is
        env = dict(os.environ)
        env.setdefault("OKAYSCRIPT_LIBRARY", os.path.normpath(os.path.join(HERE, "../../../okay")))
        self.p = subprocess.Popen([exe, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, cwd=HERE, env=env)
        self.next_id = 1
        self.notes = []

    def send(self, obj):
        body = json.dumps(obj).encode("utf-8")
        self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.p.stdin.flush()

    def read(self):
        length = None
        while True:
            line = self.p.stdout.readline()
            if not line:
                return None
            line = line.strip()
            if not line:
                if length is not None:
                    break
                continue
            name, _, value = line.decode("ascii").partition(":")
            if name.lower() == "content-length":
                length = int(value)
        return json.loads(self.p.stdout.read(length).decode("utf-8"))

    def request(self, method, params):
        rid = self.next_id
        self.next_id += 1
        self.send({"jsonrpc": "2.0", "id": rid, "method": method, "params": params})
        while True:
            msg = self.read()
            if msg is None:
                return None
            if msg.get("id") == rid:
                return msg
            self.notes.append(msg)

    def notify(self, method, params):
        self.send({"jsonrpc": "2.0", "method": method, "params": params})

    def diagnostics(self, uri):
        """The next publishDiagnostics for `uri` (notes already read first)."""
        while True:
            for i, n in enumerate(self.notes):
                if n.get("method") == "textDocument/publishDiagnostics" and n["params"]["uri"] == uri:
                    del self.notes[i]
                    return n["params"]["diagnostics"]
            msg = self.read()
            if msg is None:
                return None
            self.notes.append(msg)


def uri_of(name):
    return "file://" + os.path.join(HERE, name)


def text_of(name):
    with open(os.path.join(HERE, name), encoding="utf-8") as f:
        return f.read()


def pos(text, needle, nth=0, offset=0):
    """The protocol position of the nth occurrence of `needle` (plus offset characters)."""
    at = -1
    for _ in range(nth + 1):
        at = text.index(needle, at + 1)
    at += offset
    line = text.count("\n", 0, at)
    col = at - (text.rfind("\n", 0, at) + 1)
    return {"line": line, "character": col}


def hover_text(reply):
    try:
        return reply["result"]["contents"]["value"]
    except (KeyError, TypeError):
        return ""


def labels(reply):
    try:
        return {item["label"] for item in reply["result"]}
    except (KeyError, TypeError):
        return set()


def main():
    exe = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "../../build/okayscript"))
    s = Server(exe)

    # Before initialize: refused with ServerNotInitialized (-32002).
    r = s.request("textDocument/hover", {"textDocument": {"uri": uri_of("good.okay")}, "position": {"line": 0, "character": 0}})
    check("request before initialize", r and r.get("error", {}).get("code") == -32002, r)

    r = s.request("initialize", {"processId": None, "rootUri": None, "capabilities": {}})
    caps = (r or {}).get("result", {}).get("capabilities", {})
    check("initialize capabilities", caps.get("hoverProvider") is True and caps.get("definitionProvider") is True
          and caps.get("documentSymbolProvider") is True and caps.get("textDocumentSync", {}).get("change") == 2
          and "." in caps.get("completionProvider", {}).get("triggerCharacters", []), r)
    s.notify("initialized", {})

    good = text_of("good.okay")
    gu = uri_of("good.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": gu, "languageId": "okayscript", "version": 1, "text": good}})
    d = s.diagnostics(gu)
    check("good file: no diagnostics", d == [], d)

    bad = text_of("bad.okay")
    bu = uri_of("bad.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": bu, "languageId": "okayscript", "version": 1, "text": bad}})
    d = s.diagnostics(bu)
    want = pos(bad, "missing")
    check("bad file: one diagnostic", d is not None and len(d) == 1, d)
    if d:
        check("bad file: code OS2001", d[0].get("code") == "OS2001" and d[0].get("severity") == 1, d)
        check("bad file: message", d[0].get("message") == "unknown name `missing`", d)
        check("bad file: range covers the word", d[0]["range"]["start"] == want and
              d[0]["range"]["end"] == {"line": want["line"], "character": want["character"] + len("missing")}, d)

    def hover(needle, nth=0, offset=0):
        return hover_text(s.request("textDocument/hover", {"textDocument": {"uri": gu}, "position": pos(good, needle, nth, offset)}))

    h = hover("total", 1)
    check("hover local", "int total" in h and "local of main" in h, h)
    h = hover("small", 1)
    check("hover local of a two-word type", "unsigned char small" in h and "local of main" in h, h)
    h = hover("label", 1)
    check("hover local string_view", "string_view label" in h, h)
    h = hover("unsigned char small")
    check("hover type word: unsigned", "unsigned char" in h and "8-bit unsigned integer" in h, h)
    h = hover("char small")
    check("hover type word: char of unsigned char", "unsigned char" in h and "8-bit unsigned integer" in h, h)
    h = hover("int total")
    check("hover type word: int", "32-bit signed integer" in h, h)
    h = hover("area(b)")
    check("hover call: signature", "function area(Shape s) -> int" in h, h)
    h = hover("Sum()", 1)
    check("hover method call", "function Point.Sum() -> int" in h, h)
    h = hover("x = 3")
    check("hover struct literal field", "int Point.x" in h, h)
    h = hover("LIMIT", 1)
    check("hover constant: value", "const int LIMIT = 40" in h, h)
    h = hover("Point p")
    check("hover struct: fields", "struct Point {" in h and "int x" in h and "int y" in h and "8 bytes" in h, h)
    h = hover("Box(2", 0)
    check("hover enum case", "Shape.Box(int w, int h)" in h, h)
    h = hover("w * h", 0)
    check("hover match binding", "int w" in h, h)
    h = hover("PI)")
    check("hover module constant", "const PI = 3.14" in h and "no type" in h, h)
    h = hover("math.PI")
    check("hover module alias", "module okay.math" in h, h)
    h = hover("x + y")
    check("hover field inside a method", "int" in h and "x" in h, h)
    h = hover("Node m")
    check("hover class: fields and object size", "class Node {" in h and "weak Node up" in h
          and "a reference (8 bytes) to an object of 32 bytes" in h, h)
    h = hover("m.depth", 0, 2)
    check("hover class field", "int Node.depth" in h, h)
    h = hover("rr.slots", 0)
    check("hover local of a const generic", "Ring<long, 4> rr" in h, h)
    h = hover("Ring<T, const", 0)
    check("hover const generic: its declaration", "struct Ring<T, const unsigned long N> {" in h and "T[N] slots" in h, h)
    # design note 123: the copy a typed declaration names, with its fields as laid out
    h = hover("Ring<long, 4> rr", 0)
    check("hover const generic copy: laid-out fields",
          "struct Ring<long, 4> {   // a copy of Ring<T, const unsigned long N>" in h
          and "long[4] slots   // offset 0, 32 bytes" in h and "}   // 32 bytes" in h, h)
    h = hover("Pair<int, 3> pp", 0)
    check("hover copy with a default and a bool: padding shown",
          "struct Pair<int, 3, true> {" in h and "bool on   // offset 0, 1 bytes" in h
          and "int[3] items   // offset 4, 12 bytes" in h and "}   // 16 bytes" in h, h)
    h = hover("{\n    public int x", 0)
    check("hover on nothing is null", h == "", h)

    def definition(needle, nth=0):
        r = s.request("textDocument/definition", {"textDocument": {"uri": gu}, "position": pos(good, needle, nth)})
        return (r or {}).get("result")

    loc = definition("area(b)")
    check("definition of a function", loc and loc["uri"] == gu and loc["range"]["start"] == pos(good, "area(Shape"), loc)
    loc = definition("total", 1)
    check("definition of a local", loc and loc["range"]["start"] == pos(good, "total"), loc)
    loc = definition("s)", 1)
    check("definition of a parameter", loc and loc["range"]["start"] == pos(good, "s)"), loc)
    loc = definition("Point p")
    check("definition of a struct", loc and loc["range"]["start"] == pos(good, "Point {"), loc)
    loc = definition("Sum()", 1)
    check("definition of a method", loc and loc["range"]["start"] == pos(good, "Sum()"), loc)
    loc = definition("y = 4")
    check("definition of a field", loc and loc["range"]["start"] == pos(good, "y\n"), loc)
    loc = definition("LIMIT", 1)
    check("definition of a constant", loc and loc["range"]["start"] == pos(good, "LIMIT"), loc)
    loc = definition("Box(2")
    check("definition of an enum case", loc and loc["range"]["start"] == pos(good, "Box(int"), loc)
    loc = definition("PI)")
    std_math = os.path.normpath(os.path.join(HERE, "../../../okay/math.okay"))
    check("definition in the standard library", loc and loc["uri"].endswith("/okay/math.okay")
          and os.path.exists(loc["uri"][len("file://"):]) and os.path.samefile(loc["uri"][len("file://"):], std_math), loc)

    def complete(text, needle, offset, uri=gu):
        return s.request("textDocument/completion", {"textDocument": {"uri": uri}, "position": pos(text, needle, 0, offset)})

    c = labels(complete(good, "p.Sum", 2))
    check("completion after value.", {"x", "y", "Sum"} <= c and "main" not in c, sorted(c))
    c = labels(complete(good, "g.Level", 2))
    check("completion hides private members, offers properties (design note 75)",
          "Level" in c and "raw" not in c and "Hidden" not in c, sorted(c))
    c = labels(complete(good, "math.PI", 5))
    check("completion after module alias.", {"PI", "TAU", "Sqrt"} <= c and "total" not in c, sorted(c)[:40])
    c = labels(complete(good, "Shape.Box", 6))
    check("completion after Enum.", c == {"Dot", "Box"}, sorted(c))
    c = labels(complete(good, "total + area", 7))
    check("completion in scope", {"total", "p", "b", "area", "Point", "LIMIT", "math", "print", "int", "unsigned int", "string_view", "string", "while"} <= c, sorted(c)[:60])
    c = labels(complete(good, "otal + area", 0))
    check("completion filters by the typed prefix", "total" in c and "p" not in c, sorted(c))
    c = labels(complete(good, "import okay.math", 12))
    check("completion after import okay.", {"math", "text", "collections"} <= c, sorted(c))

    r = s.request("textDocument/documentSymbol", {"textDocument": {"uri": gu}})
    syms = (r or {}).get("result") or []
    names = {x["name"]: x for x in syms}
    check("symbols: top level", {"Point", "Shape", "area", "main", "LIMIT"} <= set(names), syms)
    if "Point" in names:
        kids = {k["name"] for k in names["Point"].get("children", [])}
        check("symbols: struct children", kids == {"x", "y", "Sum"} and names["Point"]["kind"] == 23, names["Point"])
    if "Node" in names:
        kids = {k["name"]: k for k in names["Node"].get("children", [])}
        check("symbols: class", names["Node"]["kind"] == 5 and names["Node"]["detail"] == "class"
              and kids.get("up", {}).get("detail") == "weak Node", names["Node"])
        check("symbols: constructor and destructor", kids.get("constructor", {}).get("kind") == 9
              and kids.get("constructor", {}).get("detail") == "Node.constructor(int d)"
              and kids.get("destructor", {}).get("detail") == "Node.destructor()" and "Init" not in kids, names["Node"])
    if "area" in names:
        check("symbols: function", names["area"]["kind"] == 12 and names["area"]["selectionRange"]["start"] == pos(good, "area("), names["area"])

    # A change that breaks the file: its diagnostic, then hover still works from the last clean version.
    broken = good.replace("print(total + area(b))", "print(total + aera(b))")
    s.notify("textDocument/didChange", {"textDocument": {"uri": gu, "version": 2}, "contentChanges": [{"text": broken}]})
    d = s.diagnostics(gu)
    check("didChange: diagnostic", d and len(d) == 1 and d[0]["message"] == "unknown name `aera`\ndid you mean `area`?"
          and d[0]["range"]["start"] == pos(broken, "aera"), d)
    h = hover("total", 1)
    check("hover while the file has a mistake", "int total" in h, h)
    s.notify("textDocument/didChange", {"textDocument": {"uri": gu, "version": 3}, "contentChanges": [{"text": good}]})
    d = s.diagnostics(gu)
    check("didChange: fixed again", d == [], d)

    # Typed errors (design note 35): `throws` in hover, the catch name, and an ignored error as a diagnostic.
    errs = text_of("errors.okay")
    eu = uri_of("errors.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": eu, "languageId": "okayscript", "version": 1, "text": errs}})
    d = s.diagnostics(eu)
    check("errors file: no diagnostics", d == [], d)
    def ehover(needle, nth=0):
        return hover_text(s.request("textDocument/hover", {"textDocument": {"uri": eu}, "position": pos(errs, needle, nth)}))
    h = ehover("Twice(\"7\")")
    check("hover: a function that throws", "function Twice(string_view s) -> int throws ReadError" in h, h)
    h = ehover("problem)", 1)
    check("hover: the catch name", "ReadError problem" in h, h)
    loc = s.request("textDocument/definition", {"textDocument": {"uri": eu}, "position": pos(errs, "problem)", 1)})
    loc = (loc or {}).get("result")
    check("definition of the catch name", loc and loc["range"]["start"] == pos(errs, "problem)"), loc)
    c = labels(s.request("textDocument/completion", {"textDocument": {"uri": eu}, "position": pos(errs, "print(Parse", 0, 6)}))
    check("completion: the error words", {"try", "catch", "throw", "throws"} <= c, sorted(c)[:60])
    ignored = errs.replace("print(Parse(\"\") catch 0)", "print(Parse(\"\"))")
    s.notify("textDocument/didChange", {"textDocument": {"uri": eu, "version": 2}, "contentChanges": [{"text": ignored}]})
    d = s.diagnostics(eu)
    check("ignored error: OS2090 at the call", d and len(d) == 1 and d[0]["code"] == "OS2090"
          and d[0]["range"]["start"] == pos(ignored, "Parse(\"\")"), d)
    s.notify("textDocument/didClose", {"textDocument": {"uri": eu}})

    # A mistake in an imported file: shown in that file and at the import.
    lib_dir = os.path.join(HERE, "imports")
    main_text = text_of("imports/main.okay")
    mu = "file://" + os.path.join(lib_dir, "main.okay")
    lu = "file://" + os.path.join(lib_dir, "helper.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": mu, "languageId": "okayscript", "version": 1, "text": main_text}})
    first = s.diagnostics(mu)
    lib = s.diagnostics(lu)
    check("imported file mistake: at the import", first and len(first) == 1 and first[0]["code"] == "OS2002"
          and first[0]["range"]["start"] == pos(main_text, "import"), first)
    check("imported file mistake: in that file", lib and len(lib) == 1 and lib[0]["code"] == "OS2002", lib)
    s.notify("textDocument/didClose", {"textDocument": {"uri": mu}})
    cleared = [s.diagnostics(mu), s.diagnostics(lu)]
    check("didClose clears diagnostics", cleared == [[], []], cleared)

    # A program file (no `module` line, design note 65): the native compiler's checks, hover, definition and outline;
    # the generated `main` is not in the outline.
    prog = text_of("program.okay")
    pu = uri_of("program.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": pu, "languageId": "okayscript", "version": 1, "text": prog}})
    d = s.diagnostics(pu)
    check("program file: no diagnostics", d == [], d)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": pu}, "position": pos(prog, "result", 1)}))
    check("program file: hover on a top-level variable", "int result" in h and "top-level variable" in h, h)
    r = s.request("textDocument/definition", {"textDocument": {"uri": pu}, "position": pos(prog, "Add", 1)})
    loc = (r or {}).get("result") or {}
    check("program file: definition of a function", loc.get("range", {}).get("start") == pos(prog, "Add"), r)
    r = s.request("textDocument/documentSymbol", {"textDocument": {"uri": pu}})
    names = [x.get("name") for x in (r or {}).get("result") or []]
    check("program file: outline without the generated main", names == ["Add"], names)
    pb = text_of("program_bad.okay")
    pbu = uri_of("program_bad.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": pbu, "languageId": "okayscript", "version": 1, "text": pb}})
    d = s.diagnostics(pbu)
    check("program file: OS2112", d and len(d) == 1 and d[0].get("code") == "OS2112" and
          d[0]["range"]["start"] == pos(pb, "count", 1), d)

    # A script file (no `module` line) in an engine project (a project.okayproj in its folder): the script language's
    # checks and completion.
    script = text_of("engine/script.okay")
    su = uri_of("engine/script.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": su, "languageId": "okayscript", "version": 1, "text": script}})
    d = s.diagnostics(su)
    check("script file: no diagnostics", d == [], d)
    c = labels(complete(script, "twice(count)", 2, su))
    check("script file: completion", "twice" in c, sorted(c))
    s.notify("textDocument/didChange", {"textDocument": {"uri": su, "version": 2},
                                         "contentChanges": [{"text": "function f( {\n"}]})
    d = s.diagnostics(su)
    check("script file: syntax error", d and d[0]["severity"] == 1, d)

    # The client's setting okayscript.fileKind = "script" (initializationOptions): a file without `module` is a script,
    # so program_bad.okay's top-level `count` is the script's global and nothing is reported.
    s2 = Server(exe)
    s2.request("initialize", {"processId": None, "rootUri": None, "capabilities": {},
                              "initializationOptions": {"fileKind": "script"}})
    s2.notify("initialized", {})
    s2.notify("textDocument/didOpen", {"textDocument": {"uri": pbu, "languageId": "okayscript", "version": 1, "text": pb}})
    d = s2.diagnostics(pbu)
    check("fileKind script: the script checks", d == [], d)
    s2.request("shutdown", None)
    s2.notify("exit", None)
    try:
        s2.p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        s2.p.kill()

    r = s.request("textDocument/moniker", {"textDocument": {"uri": gu}, "position": {"line": 0, "character": 0}})
    check("unknown method", r and r.get("error", {}).get("code") == -32601, r)

    # textDocument/formatting: one edit with `okayscript fmt`'s layout (Format.hpp); none when already formatted
    check("initialize: formatting and rename", caps.get("documentFormattingProvider") is True
          and caps.get("renameProvider", {}).get("prepareProvider") is True, caps)
    mu = uri_of("messy_format.okay")  # only open in the editor
    s.notify("textDocument/didOpen", {"textDocument": {"uri": mu, "languageId": "okayscript", "version": 1,
                                                       "text": "function main() {\nprint(1+2)\n}\n"}})
    s.diagnostics(mu)
    r = s.request("textDocument/formatting", {"textDocument": {"uri": mu}, "options": {"tabSize": 4, "insertSpaces": True}})
    res = (r or {}).get("result") or []
    check("formatting: one edit with the layout", len(res) == 1
          and res[0]["newText"] == "function main() {\n    print(1 + 2)\n}\n"
          and res[0]["range"]["start"] == {"line": 0, "character": 0}, r)
    s.notify("textDocument/didChange", {"textDocument": {"uri": mu, "version": 2},
                                         "contentChanges": [{"text": "function main() {\n    print(1 + 2)\n}\n"}]})
    s.diagnostics(mu)
    r = s.request("textDocument/formatting", {"textDocument": {"uri": mu}, "options": {"tabSize": 4, "insertSpaces": True}})
    check("formatting: nothing to change", r and r.get("result") == [], r)
    s.notify("textDocument/didChange", {"textDocument": {"uri": mu, "version": 3},
                                         "contentChanges": [{"text": "print(\"open\n"}]})
    s.diagnostics(mu)
    r = s.request("textDocument/formatting", {"textDocument": {"uri": mu}, "options": {"tabSize": 4, "insertSpaces": True}})
    check("formatting: refused for a file the lexer refuses", r and "not formatted" in r.get("error", {}).get("message", ""), r)

    # Rename (textDocument/prepareRename, textDocument/rename) across rename/app.okay and rename/geometry.okay
    app = text_of("rename/app.okay")
    au = uri_of("rename/app.okay")
    geo = text_of("rename/geometry.okay")
    geu = uri_of("rename/geometry.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": au, "languageId": "okayscript", "version": 1, "text": app}})
    d = s.diagnostics(au)
    check("rename: app checks", d == [], d)

    def prepare(text, needle, nth=0, offset=0):
        return s.request("textDocument/prepareRename", {"textDocument": {"uri": au}, "position": pos(text, needle, nth, offset)})

    def rename(needle, new, nth=0, offset=0):
        return s.request("textDocument/rename", {"textDocument": {"uri": au}, "position": pos(app, needle, nth, offset),
                                                 "newName": new})

    def starts(reply, uri):
        try:
            return sorted((e["range"]["start"]["line"], e["range"]["start"]["character"], e["newText"])
                          for e in reply["result"]["changes"].get(uri, []))
        except (KeyError, TypeError):
            return None

    def at(text, needle, nth=0, new=""):
        p = pos(text, needle, nth)
        return (p["line"], p["character"], new)

    r = prepare(app, "Area(corner", 0, 2)
    res = (r or {}).get("result") or {}
    check("prepareRename: a function", res.get("placeholder") == "Area"
          and res.get("range", {}).get("start") == pos(app, "Area(corner"), r)
    r = prepare(app, "Area in a comment")
    check("prepareRename: a word in a comment is refused", r and r.get("error", {}).get("code") == -32803, r)
    r = prepare(app, "print(Twice")
    check("prepareRename: a built-in (print) is refused", r and "can't be renamed" in r.get("error", {}).get("message", ""), r)
    r = rename("Area(corner", "Surface")
    check("rename: a function, in both files", starts(r, au) == [at(app, "Area(corner", 0, "Surface")]
          and starts(r, geu) == [at(geo, "Area(Point", 0, "Surface")] and len(r["result"]["changes"]) == 2, r)
    r = rename("doubled = n", "twice")
    check("rename: a local, only its function", starts(r, au) == [at(app, "doubled", 0, "twice"), at(app, "doubled", 1, "twice")]
          and len(r["result"]["changes"]) == 1, r)
    r = rename("x = geometry", "left")
    check("rename: a field, every use", starts(r, au) == [at(app, "x = geometry", 0, "left"), at(app, "x))", 0, "left")]
          and starts(r, geu) == [at(geo, "x\n", 0, "left"), at(geo, "x * p", 0, "left")], r)
    r = rename("Point {", "Spot")
    check("rename: a struct", starts(r, au) == [at(app, "Point {", 0, "Spot")]
          and starts(r, geu) == [at(geo, "Point {", 0, "Spot"), at(geo, "Point p", 0, "Spot")], r)
    r = rename("SIDE", "EDGE")
    check("rename: a constant", starts(r, au) == [at(app, "SIDE", 0, "EDGE")] and starts(r, geu) == [at(geo, "SIDE", 0, "EDGE")], r)
    r = rename("x = geometry", "y")
    check("rename: a field name that clashes is refused", r and "already" in r.get("error", {}).get("message", ""), r)
    r = rename("Twice(int", "corner")
    check("rename: a function name that clashes is refused", r and "already" in r.get("error", {}).get("message", ""), r)
    r = rename("doubled = n", "n")
    check("rename: a local name that clashes is refused", r and "already" in r.get("error", {}).get("message", ""), r)
    r = rename("doubled = n", "while")
    check("rename: a keyword is refused", r and "not a name" in r.get("error", {}).get("message", ""), r)
    r = rename("doubled = n", "2x")
    check("rename: not a name is refused", r and "not a name" in r.get("error", {}).get("message", ""), r)

    # Syntax of design note 116: a loop's name (hover, and definition from `break name` / `continue name`), the bit
    # assignments.
    news = text_of("newsyntax.okay")
    nu = uri_of("newsyntax.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": nu, "languageId": "okayscript", "version": 1, "text": news}})
    d = s.diagnostics(nu)
    check("new syntax file: no diagnostics", d == [], d)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": nu}, "position": pos(news, "rows", 2)}))
    check("hover: a loop's name in `break`", "rows: loop" in h, h)
    for nth, what in ((1, "continue"), (2, "break")):
        r = s.request("textDocument/definition", {"textDocument": {"uri": nu}, "position": pos(news, "rows", nth)})
        loc = (r or {}).get("result") or {}
        check("definition: `%s rows` goes to the loop's name" % what,
              loc.get("range", {}).get("start") == pos(news, "rows"), r)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": nu}, "position": pos(news, "at <<=")}))
    check("hover: the place of a bit assignment", "int at" in h, h)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": nu}, "position": pos(news, "Id n")}))
    check("hover: a type alias where it is used", "type Id = unsigned long" in h, h)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": nu}, "position": pos(news, "Many<Id> seen")}))
    check("hover: a generic type alias", "type Many<T> = c.List<T>" in h, h)
    r = s.request("textDocument/definition", {"textDocument": {"uri": nu}, "position": pos(news, "Id n")})
    loc = (r or {}).get("result") or {}
    check("definition: a type alias", loc.get("range", {}).get("start") == pos(news, "Id = "), r)
    r = s.request("textDocument/documentSymbol", {"textDocument": {"uri": nu}})
    names = {x["name"]: x for x in (r or {}).get("result") or []}
    check("symbols: type aliases", names.get("Id", {}).get("detail") == "type Id = unsigned long"
          and names.get("Many", {}).get("kind") == 26, names)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": nu}, "position": pos(news, "WIDTH % 4")}))
    check("hover: a constant inside `const assert`", "WIDTH" in h, h)
    wrong = news.replace("WIDTH = 8", "WIDTH = 6")
    s.notify("textDocument/didChange", {"textDocument": {"uri": nu, "version": 2}, "contentChanges": [{"text": wrong}]})
    d = s.diagnostics(nu)
    check("a `const assert` that fails: diagnostic", d and len(d) == 1
          and d[0]["message"] == "const assert failed: WIDTH is a multiple of 4", d)
    wrong = news.replace("break rows", "break cols")
    s.notify("textDocument/didChange", {"textDocument": {"uri": nu, "version": 3}, "contentChanges": [{"text": wrong}]})
    d = s.diagnostics(nu)
    check("a `break` of an unknown loop name: diagnostic", d and len(d) == 1 and "named `cols`" in d[0]["message"]
          and d[0]["range"]["start"] == pos(wrong, "cols"), d)
    s.notify("textDocument/didClose", {"textDocument": {"uri": nu}})
    s.diagnostics(nu)
    # ---- Design note 117: several diagnostics per file, warnings, "did you mean" and its quick fix, incremental sync,
    # a module file checked as a module, hover in a file that has a mistake and on library functions, references,
    # highlights, signature help and workspace symbols. The documents are only open in the editor (not on disk).
    check("initialize: the new capabilities", caps.get("referencesProvider") is True
          and caps.get("documentHighlightProvider") is True and caps.get("workspaceSymbolProvider") is True
          and "(" in caps.get("signatureHelpProvider", {}).get("triggerCharacters", [])
          and "quickfix" in caps.get("codeActionProvider", {}).get("codeActionKinds", []), caps)
    dt = ("module diagnostics\n"
          "import okay.math\n"
          "import okay.text\n"
          "\n"
          "function Add(int count, int step) -> int {\n"
          "    return count + step\n"
          "}\n"
          "\n"
          "function main() {\n"
          "    int total = Add(1, 2)\n"
          "    int spare = 3\n"
          "    print(math.Sqrt(2.0))\n"
          "    print(math.Abs(-3))\n"
          "    print(text.Trim(\" x \"))\n"
          "    print(totl)\n"
          "    bool wrong = 5\n"
          "    print(total)\n"
          "}\n")
    du = uri_of("diag/diagnostics.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": du, "languageId": "okayscript", "version": 1, "text": dt}})
    d = s.diagnostics(du)
    codes = [(x.get("code"), x.get("severity")) for x in d or []]
    check("several diagnostics: two mistakes and a warning", codes == [("OS2001", 1), ("OS2002", 1), ("OS3001", 2)], d)
    if d and len(d) == 3:
        check("several diagnostics: did you mean, as a second line",
              d[0]["message"] == "unknown name `totl`\ndid you mean `total`?" and d[0]["range"]["start"] == pos(dt, "totl"), d[0])
        check("several diagnostics: the second mistake", d[1]["message"] == "expected bool, found int"
              and d[1]["range"]["start"] == pos(dt, "5\n"), d[1])
        check("several diagnostics: the warning", "`spare` is never used" in d[2]["message"]
              and d[2]["range"]["start"] == pos(dt, "spare"), d[2])

    def dreq(method, needle, nth=0, offset=0, extra=None):
        params = {"textDocument": {"uri": du}, "position": pos(dt, needle, nth, offset)}
        params.update(extra or {})
        return (s.request(method, params) or {}).get("result")

    # hover, definition and completion work although the file has mistakes (the checker goes on after them)
    h = hover_text({"result": dreq("textDocument/hover", "total)")})
    check("hover in a file with mistakes: a local", "int total" in h, h)
    h = hover_text({"result": dreq("textDocument/hover", "Add(1")})
    check("hover in a file with mistakes: a function", "function Add(int count, int step) -> int" in h, h)
    loc = dreq("textDocument/definition", "total)")
    check("definition in a file with mistakes", loc and loc["range"]["start"] == pos(dt, "total = Add"), loc)
    c = labels({"result": dreq("textDocument/completion", "print(totl)", 0, 6)})
    check("completion in a file with mistakes", {"total", "spare", "Add"} <= c, sorted(c)[:40])
    # library functions: one declared in the library, a method of a library type, and okay.math's Sqrt (the compiler's own)
    h = hover_text({"result": dreq("textDocument/hover", "Abs")})
    check("hover: a library function", "function Abs" in h and "okay.math" in h, h)
    h = hover_text({"result": dreq("textDocument/hover", "Trim")})
    check("hover: another library function", "function Trim(string_view s) -> string_view" in h and "okay.text" in h, h)
    h = hover_text({"result": dreq("textDocument/hover", "Sqrt")})
    check("hover: math.Sqrt", "function Sqrt(double x) -> double" in h and "okay.math" in h, h)

    # the quick fix of the "did you mean": only on the line asked about
    line = pos(dt, "totl")
    r = s.request("textDocument/codeAction", {"textDocument": {"uri": du}, "range": {"start": line, "end": line},
                                              "context": {"diagnostics": []}})
    acts = (r or {}).get("result") or []
    edits = acts[0]["edit"]["changes"][du] if len(acts) == 1 else None
    check("code action: change totl to total", edits and acts[0]["kind"] == "quickfix"
          and acts[0]["title"] == "Change `totl` to `total`" and edits[0]["newText"] == "total"
          and edits[0]["range"] == {"start": line, "end": {"line": line["line"], "character": line["character"] + 4}}, r)
    r = s.request("textDocument/codeAction", {"textDocument": {"uri": du}, "range": {"start": pos(dt, "wrong"), "end": pos(dt, "wrong")},
                                              "context": {"diagnostics": []}})
    check("code action: none where nothing is suggested", r and r.get("result") == [], r)

    # references (with and without the declaration), highlights, signature help
    refs = dreq("textDocument/references", "total)", 0, 0, {"context": {"includeDeclaration": True}})
    check("references: a local, with its declaration", refs and sorted(x["range"]["start"]["line"] for x in refs) ==
          [pos(dt, "total = Add")["line"], pos(dt, "total)")["line"]] and all(x["uri"] == du for x in refs), refs)
    refs = dreq("textDocument/references", "total)", 0, 0, {"context": {"includeDeclaration": False}})
    check("references: without the declaration", refs and len(refs) == 1
          and refs[0]["range"]["start"] == pos(dt, "total)"), refs)
    refs = dreq("textDocument/references", "Add(1", 0, 0, {"context": {"includeDeclaration": True}})
    check("references: a function", refs and sorted((x["range"]["start"]["line"], x["range"]["start"]["character"]) for x in refs)
          == [(4, 9), (9, 16)], refs)
    refs = dreq("textDocument/references", "print(totl", 0, 0, {"context": {"includeDeclaration": True}})
    check("references: nothing for a word that is no name of the program", refs == [], refs)
    hl = dreq("textDocument/documentHighlight", "count +")
    check("highlights: a parameter", hl and [x["range"]["start"] for x in hl] == [pos(dt, "count,"), pos(dt, "count +")]
          and all(x["kind"] == 1 for x in hl), hl)
    sh = dreq("textDocument/signatureHelp", "Add(1, 2", 0, 4)
    check("signature help: the first argument", sh and sh["signatures"][0]["label"] == "function Add(int count, int step) -> int"
          and [x["label"] for x in sh["signatures"][0]["parameters"]] == ["int count", "int step"]
          and sh["activeParameter"] == 0, sh)
    sh = dreq("textDocument/signatureHelp", "Add(1, 2", 0, 7)
    check("signature help: the second argument", sh and sh["activeParameter"] == 1, sh)
    sh = dreq("textDocument/signatureHelp", "math.Abs(", 0, 9)
    check("signature help: a library function", sh and "function Abs" in sh["signatures"][0]["label"]
          and len(sh["signatures"][0]["parameters"]) == 1, sh)
    sh = dreq("textDocument/signatureHelp", "int total")
    check("signature help: none outside a call", sh is None, sh)

    # workspace symbols: the open documents' names that contain the query, whatever the capitals
    r = s.request("workspace/symbol", {"query": "ADD"})
    syms = (r or {}).get("result") or []
    mine = [x for x in syms if x["location"]["uri"] == du]
    check("workspace symbols", len(mine) == 1 and mine[0]["name"] == "Add" and mine[0]["kind"] == 12
          and mine[0]["containerName"] == "diagnostics" and mine[0]["location"]["range"]["start"] == pos(dt, "Add("), r)
    r = s.request("workspace/symbol", {"query": "no_such_name_anywhere"})
    check("workspace symbols: none", r and r.get("result") == [], r)

    # incremental sync: one change with a range fixes the misspelt word, a second one removes the wrong line
    a = pos(dt, "totl")
    s.notify("textDocument/didChange", {"textDocument": {"uri": du, "version": 2}, "contentChanges": [
        {"range": {"start": a, "end": {"line": a["line"], "character": a["character"] + 4}}, "text": "total"}]})
    d = s.diagnostics(du)
    check("incremental change: one mistake left", [x.get("code") for x in d or []] == ["OS2002", "OS3001"], d)
    b = pos(dt, "    bool wrong")
    s.notify("textDocument/didChange", {"textDocument": {"uri": du, "version": 3}, "contentChanges": [
        {"range": {"start": b, "end": {"line": b["line"] + 1, "character": 0}}, "text": ""},
        {"range": {"start": pos(dt, "spare = 3", 0, 9), "end": pos(dt, "spare = 3", 0, 9)}, "text": "\n    print(spare)"}]})
    d = s.diagnostics(du)
    check("incremental change: two changes in one message, clean", d == [], d)
    fixed = dt.replace("totl", "total").replace("    bool wrong = 5\n", "").replace("spare = 3", "spare = 3\n    print(spare)")
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": du}, "position": pos(fixed, "print(spare)", 0, 6)}))
    check("incremental change: the text the server has is the edited one", "int spare" in h, h)
    s.notify("textDocument/didChange", {"textDocument": {"uri": du, "version": 4}, "contentChanges": [{"text": dt}]})
    d = s.diagnostics(du)
    check("a change without a range is the whole text", len(d or []) == 3, d)
    s.notify("textDocument/didClose", {"textDocument": {"uri": du}})

    # a module file (`module name`, no `main`) is checked as a module: nothing to run is not a mistake there
    mo = "module helpers\n\npublic function Twice(int v) -> int {\n    return v * 2\n}\n"
    mou = uri_of("diag/helpers.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": mou, "languageId": "okayscript", "version": 1, "text": mo}})
    d = s.diagnostics(mou)
    check("a module file without main: no diagnostics", d == [], d)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": mou}, "position": pos(mo, "Twice")}))
    check("a module file without main: hover", "function Twice(int v) -> int" in h, h)
    s.notify("textDocument/didChange", {"textDocument": {"uri": mou, "version": 2},
                                        "contentChanges": [{"text": mo.replace("v * 2", "w * 2")}]})
    d = s.diagnostics(mou)
    check("a module file without main: its mistakes are still found",
          d and [x.get("code") for x in d] == ["OS2001", "OS3002"] and d[0]["message"] == "unknown name `w`", d)
    s.notify("textDocument/didClose", {"textDocument": {"uri": mou}})
    # hover on a field of a generic struct's own declaration (it has no laid-out fields; this once stopped the server)
    ge = "module boxes\n\npublic struct Crate<T> {\n    public T item\n}\n"
    geu2 = uri_of("diag/boxes.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": geu2, "languageId": "okayscript", "version": 1, "text": ge}})
    s.diagnostics(geu2)
    h = hover_text(s.request("textDocument/hover", {"textDocument": {"uri": geu2}, "position": pos(ge, "item")}))
    check("hover: a generic struct's field", "T Crate.item" in h, h)
    s.notify("textDocument/didClose", {"textDocument": {"uri": geu2}})
    # a program file with no statements and no main still has nothing to run
    pu = uri_of("diag/empty_program.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": pu, "languageId": "okayscript", "version": 1,
                                                       "text": "function Unused() {\n}\n"}})
    d = s.diagnostics(pu)
    check("a program file with nothing to run: OS2014", d and d[0].get("code") == "OS2014", d)
    s.notify("textDocument/didClose", {"textDocument": {"uri": pu}})

    # step 13 (2026-12-12): semantic tokens, inlay hints, folding ranges and code lenses
    tk = ("module tokens\n\nimport okay.math\n\nconst int LIMIT = 4\n\nstruct Point {\n    public int x\n\n"
          "    public function Twice() -> int {\n        return x * 2\n    }\n}\n\n// two comment\n// lines\n"
          "function Scale(int by) -> int {\n    var p = Point { x = by }\n    Point q = p\n    var total = q.Twice() + LIMIT\n"
          "    foreach (v in [1, 2]) {\n        total += v\n    }\n    return total + math.Abs(-1)\n}\n\n"
          "function main() {\n    print(Scale(2))\n}\n")
    tku = uri_of("diag/tokens.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": tku, "languageId": "okayscript", "version": 1, "text": tk}})
    d = s.diagnostics(tku)
    check("tokens file: no diagnostics", d == [], d)
    r = s.request("textDocument/semanticTokens/full", {"textDocument": {"uri": tku}})
    legend = caps.get("semanticTokensProvider", {}).get("legend", {})
    names, mods = legend.get("tokenTypes", []), legend.get("tokenModifiers", [])
    data = ((r or {}).get("result") or {}).get("data") or []
    got, line, ch, lines = {}, 0, 0, tk.split("\n")
    for i in range(0, len(data) - 4, 5):
        dl, ds, ln, ty, md = data[i:i + 5]
        line += dl
        ch = ds if dl else ch + ds
        got[(line, ch)] = (lines[line][ch:ch + ln], names[ty] if ty < len(names) else ty,
                           sorted(m for b, m in enumerate(mods) if md & (1 << b)))
    def tok(needle, nth=0, offset=0):
        p0 = pos(tk, needle, nth, offset)
        return got.get((p0["line"], p0["character"]))
    check("semantic tokens: the legend", "parameter" in names and "property" in names and "declaration" in mods, legend)
    check("semantic tokens: a parameter, declared and used", tok("by)") == ("by", "parameter", ["declaration"])
          and tok("by }") == ("by", "parameter", []), [tok("by)"), tok("by }")])
    check("semantic tokens: a constant", tok("LIMIT =") == ("LIMIT", "variable", ["declaration", "readonly"])
          and tok("LIMIT\n") == ("LIMIT", "variable", ["readonly"]), [tok("LIMIT ="), tok("LIMIT\n")])
    check("semantic tokens: a struct, its field and its method", tok("Point {") == ("Point", "struct", ["declaration"])
          and tok("x\n") == ("x", "property", ["declaration"]) and tok("x * 2") == ("x", "property", [])
          and tok("Twice()") == ("Twice", "method", ["declaration"]) and tok("Twice() +") == ("Twice", "method", []),
          [tok("Point {"), tok("x\n"), tok("x * 2"), tok("Twice()"), tok("Twice() +")])
    check("semantic tokens: locals, a module and its function", tok("p =") == ("p", "variable", ["declaration"])
          and tok("p\n") == ("p", "variable", []) and tok("math.Abs") == ("math", "namespace", [])
          and tok("Abs") == ("Abs", "function", []) and tok("v in") == ("v", "variable", ["declaration"]),
          [tok("p ="), tok("p\n"), tok("math.Abs"), tok("Abs"), tok("v in")])
    check("semantic tokens: keywords, numbers, built-in types", tok("foreach") == ("foreach", "keyword", [])
          and tok("var p") == ("var", "keyword", []) and tok("4\n") == ("4", "number", [])
          and tok("int by") == ("int", "type", ["defaultLibrary"]), [tok("foreach"), tok("var p"), tok("4\n"), tok("int by")])
    check("semantic tokens: nothing for a comment", tok("// two") is None, tok("// two"))
    r = s.request("textDocument/semanticTokens/full", {"textDocument": {"uri": uri_of("diag/not_open.okay")}})
    check("semantic tokens: none for a document that is not open", r and r.get("result") == {"data": []}, r)
    r = s.request("textDocument/inlayHint", {"textDocument": {"uri": tku}, "range": {"start": {"line": 0, "character": 0},
                                                                                      "end": {"line": 40, "character": 0}}})
    hints = sorted((x["position"]["line"], x["position"]["character"], x["label"]) for x in (r or {}).get("result") or [])
    check("inlay hints: the type of each var and foreach item, none where the type is written",
          hints == [(pos(tk, "p =")["line"], pos(tk, "p =")["character"] + 1, ": Point"),
                    (pos(tk, "total =")["line"], pos(tk, "total =")["character"] + 5, ": int"),
                    (pos(tk, "v in")["line"], pos(tk, "v in")["character"] + 1, ": int")], hints)
    r = s.request("textDocument/inlayHint", {"textDocument": {"uri": tku}, "range": {"start": {"line": 0, "character": 0},
                                                                                      "end": {"line": 5, "character": 0}}})
    check("inlay hints: none outside the range asked about", r and r.get("result") == [], r)
    r = s.request("textDocument/foldingRange", {"textDocument": {"uri": tku}})
    folds = sorted((x["startLine"], x["endLine"], x.get("kind")) for x in (r or {}).get("result") or [])
    check("folding ranges: blocks and a comment run",
          (pos(tk, "struct Point")["line"], pos(tk, "}\n}")["line"], None) in folds
          and (pos(tk, "// two")["line"], pos(tk, "// lines")["line"], "comment") in folds
          and (pos(tk, "foreach")["line"], pos(tk, "total += v")["line"], None) in folds
          and all(a < b for a, b, _ in folds), folds)
    r = s.request("textDocument/codeLens", {"textDocument": {"uri": tku}})
    lenses = (r or {}).get("result") or []
    starts = sorted((x["range"]["start"]["line"], x["range"]["start"]["character"]) for x in lenses)
    check("code lenses: one per function, struct and method (not main)",
          starts == sorted((pos(tk, n)["line"], pos(tk, n)["character"]) for n in ("Point {", "Twice()", "Scale(int")), starts)
    titles = {}
    for lens in lenses:
        rr = s.request("codeLens/resolve", lens)
        titles[lens["range"]["start"]["line"]] = ((rr or {}).get("result") or {}).get("command", {}).get("title")
    check("code lenses: resolved to reference counts", titles.get(pos(tk, "Scale(int")["line"]) == "1 reference"
          and titles.get(pos(tk, "Point {")["line"]) == "2 references", titles)
    s.notify("textDocument/didClose", {"textDocument": {"uri": tku}})
    # a file that never parsed: tokens still come from the lexer; no lenses (there is no tree to list them from)
    bp = "module broken\n\nfunction F( -> int {\n    return 1\n}\n"
    bpu = uri_of("diag/broken.okay")
    s.notify("textDocument/didOpen", {"textDocument": {"uri": bpu, "languageId": "okayscript", "version": 1, "text": bp}})
    s.diagnostics(bpu)
    r = s.request("textDocument/semanticTokens/full", {"textDocument": {"uri": bpu}})
    check("semantic tokens: a file that does not parse still has its keywords",
          len(((r or {}).get("result") or {}).get("data") or []) >= 15, r)
    r = s.request("textDocument/codeLens", {"textDocument": {"uri": bpu}})
    check("code lenses: none for a file that does not parse", r and r.get("result") == [], r)
    r = s.request("textDocument/inlayHint", {"textDocument": {"uri": bpu}, "range": {"start": {"line": 0, "character": 0},
                                                                                      "end": {"line": 9, "character": 0}}})
    check("inlay hints: none for a file that never checked", r and r.get("result") == [], r)
    s.notify("textDocument/didClose", {"textDocument": {"uri": bpu}})

    r = s.request("shutdown", None)
    check("shutdown", r is not None and "result" in r and r["result"] is None, r)
    s.notify("exit", None)
    try:
        code = s.p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        s.p.kill()
        code = None
    check("exit code 0 after shutdown", code == 0, code)

    total = PASSES + len(FAILS)
    if FAILS:
        print("FAIL: lsp %d of %d checks failed" % (len(FAILS), total))
        return 1
    print("PASS: lsp %d checks" % total)
    return 0


if __name__ == "__main__":
    sys.exit(main())
