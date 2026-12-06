#!/usr/bin/env python3
"""Rewrites OkayScript source to the current syntax, in five steps (each leaves already rewritten source as it is),
and, opt-in, a sixth that shortens programs.

Step 1, the C++-style type names (owner, 2026-12-04):

    i8 -> signed char      i16 -> short           i32 -> int             i64 -> long
    u8 -> unsigned char    u16 -> unsigned short  u32 -> unsigned int    u64 -> unsigned long
    f32 -> float           f64 -> double          str -> string_view     String -> string
    isize -> long          usize -> unsigned long (every target is 64-bit: the same sizes)
    sbyte, byte, ushort, uint, ulong (the old alias words) -> their C++-style names

bool, void, var and char keep their names. The program's meaning, layout and generated code do not change: only the
spelling of the type names does.

What is rewritten, and where:
  * code: every identifier token that is one of the old names (outside strings and character literals); the code
    inside `{...}` holes of interpolated strings ($"...") is code too.
  * comments: the old names that cannot be ordinary words (i8 .. u64, f32, f64, isize, usize) as whole words, and any
    old name written in `backticks` (`str`, `String`, ...).
  * --messages (expected-output files such as .err): the same rule as comments, for compiler messages and code excerpts.
  * --markdown: the code of ```okayscript blocks and of `inline code` spans; prose outside them is left alone.

Step 2, declarations (owner, 2026-12-05: "function Name(...) -> type", "constructor and destructor"):

    long Add(long a, long b) { .. }        -> function Add(long a, long b) -> long { .. }
    void Run() { .. }                      -> function Run() { .. }
    ref T At(ref this, long i)             -> function At(ref this, long i) -> ref T
    T Max<T: Ordered>(T a, T b) throws E   -> function Max<T: Ordered>(T a, T b) -> T throws E
    void Init(ref this, long h) { .. }     -> constructor(long h) { .. }     (module files: in a struct or a class)
    void Cleanup(ref this) { .. }          -> destructor() { .. }
    public P(int h) { .. }                 -> public constructor(int h) { .. }   (script files: in class P)
    int Hp() { .. } / void Update() { .. } -> function Hp() -> int { .. } / function Update() { .. }   (script files)
    update(dt) { .. }                      -> function update(dt) { .. }   (script files: no word before the name)

  Only declarations change: at the top of a file, in `when`, `namespace` and `extern "C"` blocks, and directly in
  struct, class, interface and `extend` bodies; prefixes (public, unsafe, static, export "C" ...) stay in front.
  A file is a module file when it starts with `module name`, else a script file; in --markdown, ```okayscript vm
  blocks are script files and the other blocks module files. --cpp: the OkayScript scripts inside the string
  literals of a C++ file, raw R"(...)" and "..." ones (test sources; review the result: a string may hold another
  language, and a class's constructor in a literal of its own is not seen as one). A file that contains the words "okayscript-migrate: keep" (in --cpp: a line that does) is left as it is: the tests
  of the refused old forms (in --markdown: the ```okayscript error=OS2100 and error=OS2101 blocks). --scene: the `script "okayscript" "..."` sources of .okayscene files.

Step 3, module names (owner, 2026-12-05: "instead of std.core can we do okay.core, i dont want to use std"):

    import std.math            -> import okay.math        (every library module: std.core, std.os.layer, std.arch.* ..)
    okayscript/std/math.okay   -> okayscript/okay/math.okay   (the library's folder, in paths)
    std/os/linux.okay          -> okay/os/linux.okay      (a library file as the compiler names it in messages)
    Tools/std                  -> Tools/okay              (the test build's copy of the library)

  Everywhere in the text (code, comments, strings, messages, prose), as whole names: `GLSL.std.450`, `std::` and the
  like are not touched. Unlike steps 1 and 2 it also rewrites the files marked "okayscript-migrate: keep" (their old
  forms are type names and declarations, not modules). What it leaves as written are the tests of the refused `std.`
  names: a code or messages file that names OS2102, a line that does (--cpp, --text, and prose in --markdown) and the
  ```okayscript error=OS2102 blocks. --text: step 3 only, on any text file (scripts, workflows, C++ compiler sources).

  A file without a `module` line is a script file for step 2, unless --native says the files are for the native
  compiler (a program file, design note 65, has no `module` line either).

Step 4, the wrapping operators (owner default of the expressiveness plan, round E1, 2026-12-05: one spelling):

    math.WrappingAdd(a, b)     -> a +% b       (math.WrappingSub: -%, math.WrappingMul: *%)
    h = math.WrappingMul(h, k) -> h *%= k      (the whole right side, the same place on both sides)
    math.WrappingAdd(a, b) + 1 -> (a +% b) + 1 (parentheses where the operator would bind differently; an argument
                                                with an operator of its own is put in parentheses too)

  In code files and the code of ```okayscript blocks (--markdown). A file, or a Markdown block, that names OS2109 (the
  error for the old calls) is left as it is: the tests of the refused calls.

Step 5, generic maths (owner default of the expressiveness plan, round E2, 2026-12-05: one generic math.Abs etc. for
every number type, the old F32 names refused with OS2120):

    math.SinF32(x)             -> math.Sin(x)              (every okay.math name ending in F32: Abs, Min, Max, Clamp ..)
    math.SinF32(0.5)           -> math.Sin<float>(0.5)     (only literals: the type is written, else it would be double)
    math.BitsF32(x)            -> math.Bits(x)             (math.FromBitsF32(1065353216): the literal gets `as unsigned int`)
    float t = math.PI_F32      -> float t = math.PI        (PI, TAU, E, INF, NAN take the type where they are used)
    math.PI_F32 * r            -> (math.PI as float) * r   (elsewhere the old type is kept with `as float`)

  and a module's private copies of Clamp (one-line or block form, with bounds as parameters or as constants), and of
  Min, Max and Abs on whole numbers, are deleted and their calls become math.Clamp / math.Min / math.Max / math.Abs
  (`import okay.math` is added when missing). Copies on float or double whose rule differs from okay.math's are kept
  and listed (`a < b ? a : b` lets a NaN second argument through and keeps +0 for (-0, +0), where math.Min follows
  IEEE 754 minimumNumber; `n < 0 ? -n : n` keeps -0 and a NaN's sign, where math.Abs clears them). In code files and
  ```okayscript blocks; a file or block that names OS2120 is left as it is (the tests of the refused names).

Step 6, opt-in with --toplevel (alone; owner, 2026-12-05: no mandatory `main` or `module` for a program, design note
65): a program written as `module name` + `function main()` becomes a program file:

    module add                                  function Add(int a, int b) -> int {
    function Add(int a, int b) -> int {             return a + b
        return a + b                            }
    }                                     ->    int result = Add(10, 20)
    function main() {                           print(result)
        int result = Add(10, 20)
        print(result)
    }

  The `module` line goes, and `main` is replaced by its body (one level less indented) where it was written. Only a
  file that starts with `module`, has a `function main()` with statements at the top level (not in `when`), declares
  no module variable (a top-level variable of a program file is a local of its `main`; `const`, `threadlocal` and
  `extern "C"` ones stay) and is not imported by another file given is rewritten; the others stay as they are. The
  program's functions are then named after the file (`add.Add`, or `program.Add`), not the old module, in traces.
  --markdown: the ```okayscript run and panic blocks that no ```okayscript file= block goes with.

Step 7, opt-in with --text-tools (alone; owner default 10 of the expressiveness plan, round E5: interpolation and
okay.text's names):

    s.find(t) / s.startsWith(t) / s.endsWith(t)    -> s.Find(t) / s.StartsWith(t) / s.EndsWith(t)
    line.Append("frame ")                            line.Append($"frame {i} hp={hp},{y}")
    line.AppendU64(i)
    line.Append(" hp=")                       ->
    line.AppendI64(hp)
    line.PushByte(44)
    line.AppendU64(y)

  A run of two or more lines, one after another at the same indentation, each `R.Append(x)`, `R.AppendU64(x)`,
  `R.AppendI64(x)`, `R.Push(x)` or `R.PushByte(N)` on the same R (a name or a field chain) and nothing else on the line,
  with at least one AppendU64, AppendI64, PushByte or Append of a string literal (calls only a string has: a List has
  Push too), becomes one `R.Append($"..")`: a string literal's text goes in as written (braces doubled), PushByte of a printable
  ASCII code, tab or line feed as that character, and any other value as a hole `{x}` (the compiler appends a hole of
  that type with the same call, design note 69, so the program's text and its code stay the same). AppendF64/F32 are
  left alone (a float widened to double prints differently as a hole), and so is a value with a ':' outside brackets
  and quotes (it would read as format marks). In code files; a file with "okayscript-migrate: keep" (the hand-written
  side of tests/same_code/interp_append) or that names OS2153 (the test of the old names) is left as it is.

Step 8, opt-in with --loops (alone; round E6, design note 70: `foreach` over a List, ranges):

    for (unsigned long i = 0; i < units.Length(); i++) {      foreach (unit in units) {
        total += units[i].hp                            ->        total += unit.hp
    }                                                         }
    for (int i = 0; i < 8; i++) { .. }                  ->    for i in 0..8 { .. }

  An index loop becomes a foreach only when the loop is written exactly so (index from 0, `<` the collection's
  `.Length()` or `.length`, `++`, a brace at the end of the line and the closing brace at the loop's indentation), the
  collection is a name or a field chain, and in the body the index appears only as `xs[i]` (or `xs.Get(i)`), the
  collection only there, and nothing is assigned through `xs[i]` or calls a method on it (a foreach's item is read
  only, and the collection cannot change while it is walked). The item takes the collection's name without its last
  `s` (`units` -> `unit`) when that word is not used in the file, else `item`. A loop over a constant count becomes
  `for i in 0..N` when its index is an `int` (the type a range of literals has) that the body does not change, and
  `for (T i = 0; i < n; i++)` becomes `for i in 0..n` when n is a local or a parameter of type T declared in the file
  that the body does not change (or `xs.length` of an array or slice, or `xs.Length()` of a List the body only reads
  or changes items of, with T `unsigned long`). Both
  compile to the loop they replace, without the per-item bounds checks of `xs[i]` (tests/same_code/queries.okay).
  In code files; a file with "okayscript-migrate: keep", the benchmarks (tests/compare, whose text bench_check.py
  scales) and the tests whose expected output names columns (bad/, panic/) are left as they are.

Step 9, opt-in with --visibility (alone; owner point 3, design note 74: a member of a struct or class with no
visibility word is private to its type):

    public struct P {              public struct P {
        long x              ->         public long x        (x is read outside P: from another module, or by top-level
        constructor(long a)            public constructor(long a)   code or a function outside P in the same module)
    }                              }

  The compiler finds them: `okayscript check --visibility-list FILE` lists each declaration a use needs made visible
  ("file:line:col: public", or `internal` for a member of the library used by its own module outside its type), and
  the methods that implement an interface (which must be public). The word goes before the declaration (after its
  attributes); an `internal` or `private` written there is replaced by a wider word, never by a narrower one. Code
  files: every .okay file given is checked as a program (a folder NAME/ with NAME/main.okay: main.okay); --markdown:
  every ```okayscript block (not vm) with the `file=` blocks before it beside it. The tests of the refusals (a test
  whose NAME.err, or a block whose `error=`, is OS2190 or OS2192) are left as they are. The library's files
  (okayscript/okay/*.okay) are inside the compiler: the step edits them and says so; build the compiler again
  (okayscript/native/build.sh) and run the step again until it changes nothing. --okayscript PATH names the compiler
  (default okayscript/native/build/okayscript). `okayscript migrate` has the same step for a person's own project
  (okayscript/src/Migrate.cpp, step 9; the words and the refusal codes are MigrateRules.inc's [visibility] and refused).

  okayscript_migrate_types.py [--check] [--types-only|--declarations-only|--modules-only|--wrapping-only|--maths-only|
                              --toplevel|--text-tools|--loops|--visibility] [--native] [--messages|--markdown|--cpp|--scene|--text] FILE_OR_DIR...
                                                         rewrite in place (--check: only list; --types-only: step 1;
                                                         --declarations-only: step 2, for the tests of refused type
                                                         names; --modules-only: step 3; --wrapping-only: step 4;
                                                         --maths-only: step 5; with none, all five; --toplevel: step 6
                                                         only; --text-tools: step 7 only; --loops: step 8 only;
                                                         --visibility [--okayscript PATH]: step 9 only)
  okayscript_migrate_types.py --self-test

Exit code 0 when done (with --check: 0 when nothing needs rewriting, 1 when something does), 2 on usage problems.
"""
import os
import re
import sys

RULES_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "okayscript", "src", "MigrateRules.inc")


def load_rules(path=RULES_FILE):
    """The migration rules (okayscript/src/MigrateRules.inc, the one copy `okayscript migrate` reads too): section ->
    {"pairs": [(old, new)], "words": [word]}. The first and last lines (the C++ string's ends) are skipped."""
    rules, section = {}, None
    lines = open(path, encoding="utf-8").read().split("\n")
    for raw in lines[1:]:
        if raw.startswith(")OKAYMIGRATE"):
            break
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            section = rules.setdefault(line[1:-1], {"pairs": [], "words": [], "lines": []})
            continue
        section["lines"].append(line)
        if " = " in line:
            old, new = line.split(" = ", 1)
            section["pairs"].append((old.strip(), new.strip()))
        else:
            section["words"].extend(line.split())
    return rules


RULES = load_rules()
MAP = dict(RULES["types"]["pairs"])
# Words that can only mean a type, so they are safe to rewrite in prose (comments, messages).
PROSE_SAFE = set(RULES["prose_types"]["words"])
WORD = re.compile(r"\b(" + "|".join(sorted(PROSE_SAFE, key=len, reverse=True)) + r")\b")
TICKED = re.compile(r"`([^`\n]*)`")
IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def prose(text):
    """Comments and messages: whole-word safe names, and code inside backticks."""
    text = TICKED.sub(lambda m: "`" + code(m.group(1)) + "`", text)
    return WORD.sub(lambda m: MAP[m.group(1)], text)


def code(src):
    """OkayScript code: rewrite identifier tokens outside strings, characters and comments."""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if c == "/" and i + 1 < n and src[i + 1] == "/":
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(prose(src[i:j]))
            i = j
        elif c == "/" and i + 1 < n and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(prose(src[i:j]))
            i = j
        elif c == "$" and i + 1 < n and src[i + 1] == '"':
            j, piece = interp(src, i + 1)
            out.append("$" + piece)
            i = j
        elif c == '"' or c == "'":
            j = i + 1
            while j < n and src[j] != c and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(src[i:j])
            i = j
        elif (c.isascii() and c.isalpha()) or c == "_":  # a non-ASCII letter is not a name start
            m = IDENT.match(src, i)
            w = m.group(0)
            out.append(MAP.get(w, w))
            i = m.end()
        elif c.isdigit():  # a number (with its suffix letters, if any) is not a name
            j = i
            while j < n and (src[j].isalnum() or src[j] in "._"):
                j += 1
            out.append(src[i:j])
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def interp(src, q):
    """$"..." starting at the quote q: text kept, the {...} holes rewritten as code. Returns (end, rewritten)."""
    out, i, n = ['"'], q + 1, len(src)
    while i < n and src[i] != '"' and src[i] != "\n":
        if src[i] == "\\":
            out.append(src[i:i + 2])
            i += 2
        elif src.startswith("{{", i):  # a brace as text, not a hole
            out.append("{{")
            i += 2
        elif src[i] == "{":
            depth, j = 1, i + 1
            while j < n and depth and src[j] != "\n":
                if src[j] == '"':  # a string inside the hole
                    k = j + 1
                    while k < n and src[k] != '"' and src[k] != "\n":
                        k += 2 if src[k] == "\\" else 1
                    j = k + 1
                    continue
                depth += {"{": 1, "}": -1}.get(src[j], 0)
                j += 1
            out.append("{" + code(src[i + 1:j - 1]) + "}")
            i = j
        else:
            out.append(src[i])
            i += 1
    if i < n and src[i] == '"':
        out.append('"')
        i += 1
    return i, "".join(out)


# ---- step 2 (2026-12-05): function, method, constructor and destructor declarations
#
#   long Add(long a, long b) { .. }           -> function Add(long a, long b) -> long { .. }
#   void Run() { .. }                         -> function Run() { .. }
#   ref T At(ref this, long i) { .. }         -> function At(ref this, long i) -> ref T { .. }
#   T Max<T: Ordered>(T a, T b) throws E      -> function Max<T: Ordered>(T a, T b) -> T throws E
#   void Init(ref this, long h) { .. }        -> constructor(long h) { .. }      (in a struct or a class)
#   void Cleanup(ref this) { .. }             -> destructor() { .. }
#   script files: `public P(int h) { .. }`    -> `public constructor(int h) { .. }` (a class's constructor)
#
# Only declarations are rewritten: at the top of a file, in `when` and `extern "C"` blocks, and directly inside struct,
# class, interface and `extend` bodies. Function bodies, expressions, strings and comments are left alone.

PUNCT3 = ("...", "<<=", ">>=", "??=")
PUNCT2 = ("=>", "->", "==", "!=", "<=", ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", "??", "?.", "::")
NOT_A_TYPE = set(RULES["not_a_type"]["words"])
# Words a script file accepted where a result type goes that are not types: `func on_start() { }` -> no result.
NOT_RESULT = set(RULES["not_result"]["words"])
# Words a script file's statement starts with (`foreach (x in xs) { .. }`), never a function's name.
BARE_NOT = set(RULES["bare_not"]["words"])
MODIFIERS = set(RULES["modifiers"]["words"])


def tokens(src):
    """Significant tokens of OkayScript source: (kind, text, start, end, line). kind: id, num, str, p (punctuation)."""
    out, i, n, line = [], 0, len(src), 1

    def skip_string(j, quote):  # j at the opening quote; returns the index after the closing one
        j += 1
        while j < n and src[j] != quote and src[j] != "\n":
            j += 2 if src[j] == "\\" else 1
        return min(j + 1, n)

    while i < n:
        c = src[i]
        if c == "\n":
            line += 1
            i += 1
        elif c.isspace():
            i += 1
        elif src.startswith("//", i):
            j = src.find("\n", i)
            i = n if j < 0 else j
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            line += src.count("\n", i, j)
            i = j
        elif src.startswith('"""', i) or src.startswith('$"""', i):
            k = i + (4 if c == "$" else 3)
            j = src.find('"""', k)
            j = n if j < 0 else j + 3
            out.append(("str", src[i:j], i, j, line))
            line += src.count("\n", i, j)
            i = j
        elif src.startswith('@"', i):
            j = i + 2
            while j < n:
                if src[j] == '"':
                    if j + 1 < n and src[j + 1] == '"':
                        j += 2
                        continue
                    j += 1
                    break
                j += 1
            out.append(("str", src[i:j], i, j, line))
            line += src.count("\n", i, j)
            i = j
        elif src.startswith('$"', i):
            j, depth = i + 2, 0
            while j < n and src[j] != "\n":
                ch = src[j]
                if ch == "\\":
                    j += 2
                    continue
                if depth and ch == '"':
                    j = skip_string(j, '"')
                    continue
                if not depth and src.startswith(("{{", "}}"), j):  # a brace as text
                    j += 2
                    continue
                if ch == "{":
                    depth += 1
                elif ch == "}" and depth:
                    depth -= 1
                elif ch == '"' and not depth:
                    j += 1
                    break
                j += 1
            out.append(("str", src[i:j], i, j, line))
            i = j
        elif c == '"' or c == "'":
            j = skip_string(i, c)
            out.append(("str", src[i:j], i, j, line))
            i = j
        elif (c.isascii() and c.isalpha()) or c == "_":
            m = IDENT.match(src, i)
            out.append(("id", m.group(0), i, m.end(), line))
            i = m.end()
        elif c.isdigit():
            j = i
            while j < n and (src[j].isalnum() or src[j] in "._"):
                j += 1
            out.append(("num", src[i:j], i, j, line))
            i = j
        else:
            for p in PUNCT3 + PUNCT2:
                if src.startswith(p, i):
                    out.append(("p", p, i, i + len(p), line))
                    i += len(p)
                    break
            else:
                out.append(("p", c, i, i + 1, line))
                i += 1
    out.append(("end", "", n, n, line + 1))
    return out


class _Decls:
    """Finds the declarations of one file and the edits that rewrite them (start, end, new text)."""

    def __init__(self, src, script, strict=False):
        self.src, self.t, self.script, self.strict = src, tokens(src), script, strict
        self.edits = []

    def at(self, i):
        return self.t[min(i, len(self.t) - 1)]

    def is_(self, i, kind, text=None):
        tk = self.at(i)
        return tk[0] == kind and (text is None or tk[1] == text)

    def match(self, i, open_, close):
        """i at an opening bracket: the index of its closing one (or the end)."""
        depth = 0
        while self.t[i][0] != "end":
            if self.is_(i, "p", open_):
                depth += 1
            elif self.is_(i, "p", close):
                depth -= 1
                if depth == 0:
                    return i
            i += 1
        return i

    def angle(self, i):
        """i at '<' of a generic: the index after its '>' (>> closes two), or None when it is not one."""
        depth, j = 0, i
        while True:
            k, x = self.t[j][0], self.t[j][1]
            if k == "end" or self.t[j][4] != self.t[i][4]:
                return None
            if x == "<":
                depth += 1
            elif x == ">":
                depth -= 1
            elif x == ">>":
                depth -= 2
            elif not (k in ("id", "num") or x in (",", "[", "]", ".", "?", ":", "+", "(", ")", "=>")):
                return None
            j += 1
            if depth <= 0:
                return j if depth == 0 else None

    def type_end(self, i):
        """The index after a type that starts at i, or None."""
        tk = self.at(i)
        if tk[0] == "id" and tk[1] == "extern" and self.is_(i + 1, "str") and self.is_(i + 2, "p", "("):
            i += 2
            tk = self.at(i)
        if tk[0] == "p" and tk[1] == "(":  # a function type `(T, U) => R`
            j = self.match(i, "(", ")")
            if not self.is_(j + 1, "p", "=>"):
                return None
            return self.type_end(j + 2)
        if tk[0] != "id" or tk[1] in NOT_A_TYPE or tk[1] in MODIFIERS:
            return None
        j = i + 1
        if (tk[1] in ("unsigned", "signed") and self.is_(j, "id") and self.at(j)[4] == tk[4] and
                self.at(j)[1] in ("char", "short", "int", "long")):
            j += 1
        while self.is_(j, "p", ".") and self.is_(j + 1, "id"):
            j += 2
        if self.is_(j, "p", "<") and self.at(j)[4] == tk[4]:
            k = self.angle(j)
            if k is None:
                return None
            j = k
        if self.is_(j, "p", "?") and self.at(j)[4] == tk[4]:
            j += 1
        while self.is_(j, "p", "[") and self.at(j)[4] == tk[4]:
            j = self.match(j, "[", "]") + 1
        return j

    def text(self, a, b):
        """The source of tokens [a, b)."""
        return self.src[self.t[a][2]:self.t[b - 1][3]]

    # A declaration at token i (a statement start in a declaration context). Returns the index to go on from.
    def decl(self, i, ctx, cls):
        j = i
        while self.is_(j, "id") and (self.at(j)[1] in MODIFIERS or self.at(j)[1] == "export"):
            if self.at(j)[1] in ("extern", "export") and self.is_(j + 1, "str"):
                if self.is_(j + 2, "p", "("):
                    break  # `extern "C" (T) => R`: a C function pointer type
                j += 2
            else:
                j += 1
        if self.at(j)[0] == "id" and self.at(j)[1] in ("function", "constructor", "destructor"):
            return None
        if self.at(j)[0] == "p" and self.at(j)[1] == "{":
            return None
        if self.script and cls and self.is_(j, "id", cls) and self.is_(j + 1, "p", "(") and self.at(j + 1)[4] == self.at(j)[4]:
            # a script class's constructor, named like the class: `public P(int h) { .. }`
            close = self.match(j + 1, "(", ")")
            if self.at(close)[0] != "end" and self.is_(close + 1, "p", "{"):
                self.edits.append((self.t[j][2], self.t[j][3], "constructor"))
                return close + 1
            return None
        if (self.script and self.is_(j, "id") and self.at(j)[1] not in NOT_A_TYPE and self.at(j)[1] not in BARE_NOT
                and self.is_(j + 1, "p", "(") and self.at(j + 1)[4] == self.at(j)[4]):
            # a script file's function with no word before it: `update(dt) { .. }`
            close = self.match(j + 1, "(", ")")
            if self.at(close)[0] != "end" and self.is_(close + 1, "p", "{"):
                self.edits.append((self.t[j][2], self.t[j][2], "function "))
                return close + 1
            return None
        start = j
        is_ref = self.is_(j, "id", "ref") and self.is_(j + 1, "id")
        if is_ref:
            j += 1
        tstart = j
        if self.is_(j, "id", "void"):
            tend = j + 1
        else:
            tend = self.type_end(j)
            if tend is None:
                return None
        name = tend
        if not self.is_(name, "id") or self.at(name)[4] != self.at(tstart)[4] or self.at(name)[1] in NOT_A_TYPE:
            return None
        k = name + 1
        if self.is_(k, "p", "<") and self.at(k)[4] == self.at(name)[4]:
            k2 = self.angle(k)
            if k2 is None:
                return None
            k = k2
        if not self.is_(k, "p", "(") or self.at(k)[4] != self.at(name)[4]:
            return None
        close = self.match(k, "(", ")")
        if self.at(close)[0] == "end":
            return None
        after = close + 1
        # a script file's call statement such as `foo bar(1)` is not valid code; a declaration has a body, `;`, the end
        # of its line, or `throws` next.
        nxt = self.at(after)
        if self.strict and not self.is_(after, "p", "{"):
            return None  # a C++ string: only a declaration with its body is taken for one (not prose such as "any tag (e.g. x)")
        if not (self.is_(after, "p", "{") or self.is_(after, "p", ";") or self.is_(after, "id", "throws") or
                nxt[4] != self.at(close)[4] or nxt[0] == "end" or (self.script and self.is_(after, "p", "=>"))):
            return None
        tname = self.at(name)[1]
        rtype = self.text(tstart, tend)
        void = rtype == "void" or (self.script and rtype in NOT_RESULT)
        if (not self.script and ctx == "body" and void and not is_ref and tname in ("Init", "Cleanup")
                and self.is_(k + 1, "id", "ref") and self.is_(k + 2, "id", "this")):
            # the constructor or the destructor: `ref this` goes (it is implied)
            first = k + 3
            if self.is_(first, "p", ","):
                end_this = self.t[first + 1][2]
            else:
                end_this = self.t[first][2]
            self.edits.append((self.t[start][2], self.t[name][3], "constructor" if tname == "Init" else "destructor"))
            self.edits.append((self.t[k + 1][2], end_this, ""))
            return after
        self.edits.append((self.t[start][2], self.t[name][2], "function "))
        if not void:
            self.edits.append((self.t[close][3], self.t[close][3], " -> " + ("ref " if is_ref else "") + rtype))
        return after

    def run(self):
        t = self.t
        stack = [("top", None)]  # ("top"|"body"|"block", the class's name in a body)
        i, prev_line, last, depth = 0, 0, None, 0
        pending = None  # the context the next '{' opens
        while t[i][0] != "end":
            kind, x, s, e, line = t[i]
            ctx, cls = stack[-1]
            if kind == "p" and x == "{":
                stack.append(pending if pending is not None and depth == 0 else ("block", None))
                pending = None
                i, last, prev_line = i + 1, "{", line
                continue
            if kind == "p" and x == "}":
                if len(stack) > 1:
                    stack.pop()
                i, last, prev_line = i + 1, "}", line
                continue
            if ctx == "block":
                i, last, prev_line = i + 1, x, line
                continue
            starts = depth == 0 and (last is None or last in ("{", "}", ";") or line > prev_line)
            if kind == "p" and x in ("(", "["):
                depth += 1
            elif kind == "p" and x in (")", "]"):
                depth = max(0, depth - 1)
            if depth == 0 and kind == "id" and x in ("struct", "class", "interface", "extend") and self.is_(i + 1, "id"):
                pending = ("body", self.at(i + 1)[1])
                i, last, prev_line = i + 1, x, line
                continue
            if starts and kind == "id" and x in ("when", "namespace", "else"):
                pending = (ctx, cls)
                i, last, prev_line = i + 1, x, line
                continue
            if starts and kind == "id" and x in ("extern", "export") and self.is_(i + 1, "str") and self.is_(i + 2, "p", "{"):
                pending = (ctx, cls)
                i, last, prev_line = i + 2, "str", line
                continue
            j = self.decl(i, ctx, cls) if starts else None
            if j is not None and kind == "p" and x == "(":
                depth -= 1  # the `(` of a function type that starts a declaration: decl() read it
            if j is None:
                i, last, prev_line = i + 1, x, line
                continue
            i, last, prev_line = j, ")", t[j - 1][4]
        return self.edits


NATIVE = [False]  # --native: every code file is for the native compiler (module grammar), with or without `module`


def declarations(src, script=None, strict=False):
    """Rewrites the declarations of OkayScript source (module file, or script file when script is True; None: decide by
    a `module` line). strict: only declarations with a body (C++ string literals, which are mostly not code)."""
    if script is None and NATIVE[0]:
        script = False
    if script is None:
        script = not re.match(r"\s*(//[^\n]*\n\s*)*module\s+\w", src)
    edits = _Decls(src, script, strict).run()
    for s, e, new in sorted(edits, reverse=True):
        src = src[:s] + new + src[e:]
    return src


FENCE = re.compile(r"^```okayscript\b.*$")
DECL_REFUSED = dict(RULES["refused"]["pairs"])["declarations"].split()  # OS2100, OS2101: the old type names and declarations


def markdown(text, steps=2):
    lines, out, inside, script, keep = text.split("\n"), [], False, False, False
    block = []

    def both(src, as_script):
        src = code(src) if steps != 3 else src
        return declarations(src, as_script) if steps > 1 else src

    for line in lines:
        if not inside and FENCE.match(line):
            inside, block, script = True, [], " vm" in line or line.rstrip().endswith("vm")
            keep = any("error=" + c in line for c in DECL_REFUSED)  # an example of a refused old form
            out.append(line)
        elif inside and line.startswith("```"):
            out.append("\n".join(block) if keep else both("\n".join(block), script))
            out.append(line)
            inside = False
        elif inside:
            block.append(line)
        elif any(c in line for c in DECL_REFUSED):
            out.append(line)  # prose about a refused old form quotes it
        else:
            out.append(TICKED.sub(lambda m: "`" + both(m.group(1), False) + "`", line))
    if inside:
        out.append(both("\n".join(block), script))
    return "\n".join(out)


def cpp(text, steps=2):
    """The OkayScript scripts in the string literals of a C++ file: raw strings R"(...)" and ordinary "..." strings
    (their escapes undone first and put back after). A literal is a script file unless it starts with `module`."""
    def migrate(body):
        body = code(body) if steps != 3 else body
        return declarations(body, None, True) if steps > 1 else body

    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(text[i:j])
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(text[i:j])
            i = j
        elif c == "R" and text.startswith('R"', i) and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            k = text.find("(", i + 2)
            delim = text[i + 2:k]
            close = ")" + delim + '"'
            j = text.find(close, k + 1)
            if k < 0 or j < 0 or len(delim) > 16:
                out.append(c)
                i += 1
                continue
            out.append('R"' + delim + "(" + migrate(text[k + 1:j]) + close)
            i = j + len(close)
        elif c == "'" and not (i > 0 and text[i - 1].isdigit()):  # a character literal (L'x' too; not 1'000)
            j = i + 1
            while j < n and text[j] != "'" and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif c == '"':
            j = i + 1
            while j < n and text[j] != '"' and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            raw = text[i + 1:j]
            line_start = text.rfind("\n", 0, i) + 1
            line_end = text.find("\n", j)
            if KEEP in text[line_start:n if line_end < 0 else line_end]:
                out.append(text[i:j + 1])  # a test of a refused old form
            elif "\\" in raw.replace("\\n", "").replace('\\"', "").replace("\\\\", "").replace("\\t", ""):
                out.append(text[i:j + 1])  # other escapes (\x.., \u....): left alone
            else:
                src = raw.replace("\\\\", "\0").replace("\\n", "\n").replace('\\"', '"').replace("\\t", "\t")
                new = migrate(src)
                if new != src:
                    raw = new.replace("\\", "\\\\").replace("\0", "\\\\").replace("\n", "\\n").replace('"', '\\"').replace("\t", "\\t")
                out.append('"' + raw + '"')
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


SCENE_SCRIPT = re.compile(r'script "okayscript" "')


def scene(text, steps=2):
    """The OkayScript sources of a scene or prefab file: `script "okayscript" "..."` (\\" and \\\\ inside)."""
    out, i = [], 0
    for m in SCENE_SCRIPT.finditer(text):
        if m.start() < i:
            continue
        j = m.end()
        while j < len(text) and text[j] != '"':
            j += 2 if text[j] == "\\" else 1
        src = text[m.end():j].replace("\\\\", "\0").replace('\\"', '"')
        new = code(src) if steps != 3 else src
        new = declarations(new, True) if steps > 1 else new
        if new != src:
            new = new.replace("\\", "\\\\").replace("\0", "\\\\").replace('"', '\\"')
        else:
            new = text[m.end():j]
        out.append(text[i:m.end()] + new)
        i = j
    out.append(text[i:])
    return "".join(out)


# ---- step 3 (2026-12-05): the library's modules are okay.*, not std.*

# The library's modules, and the ones the design notes plan (std.io, std.net ..; std.x is "any module x" in prose).
LIB_MODULES = tuple(RULES["library_modules"]["words"])
MODULE_NAME = re.compile(r"(?<![\w.:])std\.(" + "|".join(LIB_MODULES) + r")\b(?!::)")
LIB_FOLDER = re.compile(r"\b(okayscript|Tools)/std\b(?![:.\w-])")   # okayscript/std, Tools/std (the folder)
LIB_FILE = re.compile(r"(?<![\w./-])std/(?=(?:[a-z_]+/)*(?:[a-z_]+\.okay|\*|[`'\s)\]]|$))")  # std/core.okay, std/os/
REFUSED = dict(RULES["refused"]["pairs"])["modules"]  # the error for an import of a std. name: its tests keep the old names


def module_line(line):
    if REFUSED in line:
        return line
    line = MODULE_NAME.sub(r"okay.\1", line)
    line = LIB_FOLDER.sub(r"\1/okay", line)
    return LIB_FILE.sub("okay/", line)


def modules(text, kind="code"):
    """Step 3 on a whole file of the given kind."""
    if kind in ("code", "messages", "scene") and REFUSED in text:
        return text
    if kind != "markdown":
        return "\n".join(module_line(l) for l in text.split("\n"))
    out, keep = [], False
    for line in text.split("\n"):
        if FENCE.match(line):
            keep = REFUSED in line
        elif line.startswith("```"):
            keep = False
        out.append(line if keep else module_line(line))
    return "\n".join(out)


KEEP = RULES["keep"]["lines"][0]


# ---- step 4 (2026-12-05, expressiveness round E1): math.WrappingAdd/Sub/Mul(a, b) are the operators +% -% *%

WRAP_CALL = re.compile(r"(?<![\w.])math\.Wrapping(Add|Sub|Mul)\(")
WRAP_OP = dict(RULES["wrapping"]["pairs"])
WRAP_REFUSED = dict(RULES["refused"]["pairs"])["wrapping"]


def _args_of_call(text, i):
    """text[i] is just after an opening '('. Returns ([argument texts], index after the closing ')') or None."""
    depth, args, start, j, n = 0, [], i, i, len(text)
    while j < n:
        c = text[j]
        if c in "\"'":
            j += 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                args.append(text[start:j])
                return args, j + 1
            depth -= 1
        elif c == "," and depth == 0:
            args.append(text[start:j])
            start = j + 1
        j += 1
    return None


def _simple(arg):
    """An operand that needs no parentheses beside +% or *%: names, numbers, calls, indexes, `as` casts, unary minus."""
    flat, depth = "", 0
    for c in arg:
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif depth == 0:
            flat += c
    return re.fullmatch(r"\s*-?[\w.\s]*", flat) is not None and (" as " in f" {flat} " or not re.search(r"\w\s+\w", flat.strip()))


def wrapping_code(src):
    """Step 4 on OkayScript code."""
    out, pos = [], 0
    while True:
        m = WRAP_CALL.search(src, pos)
        if not m:
            out.append(src[pos:])
            return "".join(out)
        got = _args_of_call(src, m.end())
        if not got or len(got[0]) != 2:
            out.append(src[pos:m.end()])
            pos = m.end()
            continue
        (a, b), end = got
        a, b = wrapping_code(a.strip()), wrapping_code(b.strip())
        op = WRAP_OP[m.group(1)]
        pa = a if _simple(a) else f"({a})"
        pb = b if _simple(b) else f"({b})"
        before = src[pos:m.start()]
        line_start = before.rfind("\n") + 1
        head = before[line_start:]
        after = src[end:]
        rest = after.split("\n", 1)[0]
        tail_ok = re.fullmatch(r"\s*(//.*)?", rest) is not None
        # `x = math.WrappingMul(x, k)` on a line of its own: `x *%= k`
        assign = re.fullmatch(r"(\s*)([\w.\[\]]+)\s*=\s*", head)
        if assign and tail_ok and assign.group(2) == a and "[" not in a:
            out.append(before[:line_start] + f"{assign.group(1)}{a} {op}= {b}")
            pos = end
            continue
        prev = head.rstrip()
        safe_before = prev == "" or prev[-1] in "=(,[{" or re.search(r"\breturn$", prev) is not None
        safe_after = re.match(r"[ \t]*([),\]};]|//|\n|$)", after) is not None
        expr = f"{pa} {op} {pb}"
        out.append(before + (expr if safe_before and safe_after else f"({expr})"))
        pos = end


MATH_FUNCS = tuple(RULES["math_functions"]["words"])
MATH_OLD_CALL = re.compile(r"(?<![\w.])math\.(" + "|".join(MATH_FUNCS + tuple(RULES["math_bits"]["words"])) + r")F32\(")
MATH_OLD_CONST = re.compile(r"(?<![\w.])math\.(" + "|".join(RULES["math_constants"]["words"]) + r")_F32\b")
MATH_REFUSED = dict(RULES["refused"]["pairs"])["maths"]
NUMBER_LITERAL = re.compile(r"\s*-?\s*(\d[\d_]*(\.[\d_]+)?([eE][-+]?\d+)?|0x[0-9a-fA-F_]+)\s*")
WHOLE_TYPES = ("signed char", "short", "int", "long", "unsigned char", "unsigned short", "unsigned int", "unsigned long")
FLOAT_TYPES = ("float", "double")
PRIVATE_FN = re.compile(r"^function (\w+)\(([^()]*)\) -> ([\w ]+?) \{", re.M)
MATHS_KEPT = []  # (file, name, why): private copies step 5 leaves (printed by main)
CURRENT = [""]  # the file being rewritten (for that list)


def _function_end(src, brace):
    """src[brace] is the '{' of a function body: the index after its closing '}' (strings and comments skipped)."""
    depth, j, n = 0, brace, len(src)
    while j < n:
        c = src[j]
        if c == "/" and src.startswith("//", j):
            j = src.find("\n", j)
            j = n if j < 0 else j
            continue
        if c in "\"'":
            j += 1
            while j < n and src[j] != c and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return j + 1
        j += 1
    return n


def _flat(body):
    """A body without comments and spaces, `{ return a }` and `return a` alike, for comparing shapes."""
    body = re.sub(r"//[^\n]*", "", body)
    return re.sub(r"\s+", "", body)


def _private_copy(name, params, result, body):
    """What step 5 does with a private function: ("clamp", lo, hi) with lo/hi None for parameters, ("min"/"max"/"abs",)
    for the whole-number copies, ("keep", why) for float copies with another rule, or None (not a copy)."""
    ps = [p.strip().rsplit(" ", 1) for p in params.split(",")] if params.strip() else []
    if any(len(p) != 2 for p in ps) or any(p[0] != result for p in ps):
        return None
    names = [p[1] for p in ps]
    b = _flat(body)
    num = r"(-?[\d.]+)"
    if len(names) == 3:
        v, lo, hi = names
        shapes = [f"if({v}<{lo}){{return{lo}}}if({v}>{hi}){{return{hi}}}return{v}",
                  f"if({v}<{lo}){{return{lo}}}returnif({v}>{hi}){hi}else{v}",
                  f"returnif({v}<{lo}){lo}elseif({v}>{hi}){hi}else{v}"]
        if b in shapes:
            return ("clamp", None, None)
        return None
    if len(names) == 1:
        v = re.escape(names[0])
        for shape in (rf"if\({v}<{num}\){{return\1}}if\({v}>{num}\){{return\2}}return{v}",
                      rf"returnif\({v}<{num}\)\1elseif\({v}>{num}\)\2else{v}"):
            m = re.fullmatch(shape, b)
            if m and float(m.group(1)) <= float(m.group(2)):
                return ("clamp", m.group(1), m.group(2))
        if re.fullmatch(rf"(if\({v}<0(\.0)?\){{return-{v}}}return{v}|returnif\({v}<0(\.0)?\)-{v}else{v})", b):
            if result in WHOLE_TYPES:
                return ("abs",)
            if result in FLOAT_TYPES:
                return ("keep", "`n < 0 ? -n : n` keeps -0 and a NaN's sign; math.Abs clears them")
        return None
    if len(names) == 2:
        a, c = (re.escape(n) for n in names)
        for kind, shapes in (("min", (rf"returnif\({a}<{c}\){a}else{c}", rf"if\({a}<{c}\){{return{a}}}return{c}",
                                      rf"returnif\({c}<{a}\){c}else{a}", rf"if\({c}<{a}\){{return{c}}}return{a}")),
                             ("max", (rf"returnif\({a}>{c}\){a}else{c}", rf"if\({a}>{c}\){{return{a}}}return{c}",
                                      rf"returnif\({a}<{c}\){c}else{a}", rf"if\({a}<{c}\){{return{c}}}return{a}"))):
            if any(re.fullmatch(sh, b) for sh in shapes):
                if result in WHOLE_TYPES:
                    return (kind,)
                if result in FLOAT_TYPES:
                    return ("keep", "a comparison and a choice give a NaN argument, or the sign of two zeros, "
                                    "differently from math." + kind.capitalize() + ", which follows IEEE 754 " +
                                    kind + "imumNumber")
        return None
    return None


def _replace_calls(src, name, make):
    """Every call `name(args)` of a module's own function (not `x.name(`, not `math.name(`) becomes make(args)."""
    call = re.compile(r"(?<![\w.])" + re.escape(name) + r"\(")
    out, pos = [], 0
    while True:
        m = call.search(src, pos)
        if not m:
            out.append(src[pos:])
            return "".join(out)
        got = _args_of_call(src, m.end())
        if not got:
            out.append(src[pos:m.end()])
            pos = m.end()
            continue
        args, end = got
        out.append(src[pos:m.start()] + make([_maths_code(a.strip()) for a in args]))
        pos = end


def _maths_code(src):
    """The old okay.math names in a piece of code."""
    out, pos = [], 0
    while True:
        m = MATH_OLD_CALL.search(src, pos)
        if not m:
            break
        got = _args_of_call(src, m.end())
        if not got:
            out.append(src[pos:m.end()])
            pos = m.end()
            continue
        args, end = got
        args = [_maths_code(a.strip()) for a in args]
        name = m.group(1)
        literal = all(NUMBER_LITERAL.fullmatch(a) for a in args)
        if name in ("Bits", "FromBits") and literal:
            args = [f"{args[0]} as {'float' if name == 'Bits' else 'unsigned int'}"]
            out.append(src[pos:m.start()] + f"math.{name}({args[0]})")
        elif literal:
            out.append(src[pos:m.start()] + f"math.{name}<float>({', '.join(args)})")
        else:
            out.append(src[pos:m.start()] + f"math.{name}({', '.join(args)})")
        pos = end
    out.append(src[pos:])
    src = "".join(out)

    def const(m):
        line_start = src.rfind("\n", 0, m.start()) + 1
        line_end = src.find("\n", m.end())
        head = src[line_start:m.start()]
        tail = src[m.end():len(src) if line_end < 0 else line_end]
        if (re.fullmatch(r"(\s*(const\s+)?|.*[(,]\s*)float \w+\s*=\s*", head) and
                re.fullmatch(r"\s*([),].*|//.*)?", tail)):
            return f"math.{m.group(1)}"
        return f"(math.{m.group(1)} as float)"
    return MATH_OLD_CONST.sub(const, src)


def maths_code(src, copies=True):
    """Step 5 on OkayScript code: the old names, then (copies) the module's private copies of Clamp, Min, Max and Abs."""
    if MATH_REFUSED in src:
        return src
    src = _maths_code(src)
    changed = copies and KEEP not in src  # a test that writes its own copy on purpose (`okayscript-migrate: keep`) keeps it
    while changed:
        changed = False
        for m in PRIVATE_FN.finditer(src):
            name, params, result = m.group(1), m.group(2), m.group(3)
            end = _function_end(src, m.end() - 1)
            what = _private_copy(name, params, result, src[m.end():end - 1])
            if not what:
                continue
            if what[0] == "keep":
                if (CURRENT[0], name, what[1]) not in MATHS_KEPT:
                    MATHS_KEPT.append((CURRENT[0], name, what[1]))
                continue
            start = m.start()
            # the comment lines right above it go with it
            while True:
                prev = src.rfind("\n", 0, start - 1) + 1 if start > 0 else 0
                if start > 0 and src[prev:start].lstrip().startswith("//"):
                    start = prev
                else:
                    break
            stop = end + 1 if src[end:end + 1] == "\n" else end
            src = src[:start] + src[stop:]
            if what[0] == "clamp" and what[1] is not None:
                lo, hi = what[1], what[2]
                src = _replace_calls(src, name, lambda a, lo=lo, hi=hi: f"math.Clamp({a[0]}, {lo}, {hi})")
            else:
                fn = {"clamp": "Clamp", "min": "Min", "max": "Max", "abs": "Abs"}[what[0]]
                src = _replace_calls(src, name, lambda a, fn=fn: f"math.{fn}({', '.join(a)})")
            if not re.search(r"^import okay\.math\b", src, re.M):
                mod = re.search(r"^module [\w.]+[^\n]*\n", src, re.M)
                at = mod.end() if mod else 0
                imports = list(re.finditer(r"^import [^\n]*\n", src, re.M))
                at = imports[-1].end() if imports else at
                src = src[:at] + "import okay.math\n" + src[at:]
            changed = True
            break
    return src


def maths(text, kind="code"):
    """Step 5 on a whole file of the given kind (code, or the ```okayscript blocks of Markdown)."""
    if kind == "code":
        return maths_code(text)
    if kind != "markdown":
        return text
    out, block, keep = [], None, False
    for line in text.split("\n"):
        if block is None and FENCE.match(line):
            block, keep = [], MATH_REFUSED in line
            out.append(line)
        elif block is not None and line.startswith("```"):
            body = "\n".join(block)
            # in the wiki a private helper is an example of its own (of visibility, of a function): only the names
            out.extend((body if keep else maths_code(body, False)).split("\n") if block else [])
            out.append(line)
            block = None
        elif block is not None:
            block.append(line)
        else:
            out.append(line)
    if block is not None:
        out.extend(block)
    return "\n".join(out)


def wrapping(text, kind="code"):
    """Step 4 on a whole file of the given kind (code, or the ```okayscript blocks of Markdown)."""
    if kind == "code":
        return text if WRAP_REFUSED in text else wrapping_code(text)
    if kind != "markdown":
        return text
    out, block, keep = [], None, False
    for line in text.split("\n"):
        if block is None and FENCE.match(line):
            block, keep = [], WRAP_REFUSED in line
            out.append(line)
        elif block is not None and line.startswith("```"):
            body = "\n".join(block)
            out.extend((body if keep or WRAP_REFUSED in body else wrapping_code(body)).split("\n") if block else [])
            out.append(line)
            block = None
        elif block is not None:
            block.append(line)
        else:
            out.append(line)
    if block is not None:
        out.extend(block)
    return "\n".join(out)


# ---- step 6: `module` + `main` to a program file (design note 65)
DECL_WORDS = {"module", "import", "function", "struct", "class", "shareable", "enum", "interface", "extend", "const",
              "public", "unsafe", "threadlocal", "extern", "export", "when", "else"}


def toplevel(src):
    """Step 6 on one module file; returns it unchanged when it cannot be a program file (see the docstring)."""
    if KEEP in src or '"""' in src:
        return src
    t = tokens(src)
    if not (t[0][:2] == ("id", "module") and t[1][0] == "id" and t[1][4] == t[0][4]):
        return src
    # the top-level items: each starts with the first token of a line outside every bracket, except `when` blocks
    stack, word, main_at, prev_line = [], None, None, 0
    for k, tk in enumerate(t):
        kind, x, line = tk[0], tk[1], tk[4]
        top = all(stack_kind == "when" for stack_kind in stack)
        if kind == "end":
            break
        if top and line > prev_line and x != "}":
            if kind != "id" or x not in DECL_WORDS:
                return src  # a module variable, or something step 6 does not know: left as it is
            word = x
            if x == "function" and not stack and t[k + 1][:2] == ("id", "main") and t[k + 2][1] == "(":
                main_at = k
        prev_line = line
        if kind != "p":
            if top and x == "else":
                word = "when"
            continue
        if x in "([{":
            stack.append("when" if (x == "{" and top and word == "when") else x)
        elif x in ")]}" and stack:
            stack.pop()
    if main_at is None or t[main_at + 3][1] != ")":
        return src
    # main's body: the first `{` after its parameters, to the matching `}`
    k = main_at + 3
    while t[k][1] != "{" and t[k][0] != "end":
        k += 1
    if t[k][0] == "end":
        return src
    depth, close = 0, k
    while t[close][0] != "end":
        if t[close][:2] == ("p", "{"):
            depth += 1
        elif t[close][:2] == ("p", "}"):
            depth -= 1
            if depth == 0:
                break
        close += 1
    if t[close][0] == "end" or close == k + 1:
        return src  # no statements in it: `main` stays
    open_end, close_start = t[k][3], t[close][2]
    body = src[open_end:close_start]
    if "\n" in body:
        body = body[body.index("\n") + 1:] if not body[:body.index("\n")].strip() else body
        lines = body.rstrip().split("\n")
        indent = min((len(l) - len(l.lstrip(" ")) for l in lines if l.strip()), default=0)
        body = "\n".join(l[indent:] if l.strip() else "" for l in lines)
    else:
        body = body.strip()
    line_start = src.rfind("\n", 0, t[main_at][2]) + 1
    line_end = src.find("\n", t[close][3])
    line_end = len(src) if line_end < 0 else line_end
    src = src[:line_start] + body + src[line_end:]
    # the `module` line (and a blank line right after it, when it was the first line)
    m_start = src.rfind("\n", 0, t[0][2]) + 1
    m_end = src.find("\n", t[1][3])
    m_end = len(src) if m_end < 0 else m_end + 1
    if m_start == 0 and src[m_end:m_end + 1] == "\n":
        m_end += 1
    return src[:m_start] + src[m_end:]


def toplevel_markdown(text):
    """Step 6 on the ```okayscript run and panic blocks of a Markdown page that no file= block goes with."""
    lines, out, inside, block, convert_it, files = text.split("\n"), [], False, [], False, False
    for line in lines:
        if not inside and FENCE.match(line):
            words = line.split()[1:]
            inside, block, convert_it = True, [], False
            if any(w.startswith("file=") for w in words):
                files = True  # saved beside the next run/check/error/panic block, which imports it
            elif any(w in ("run", "panic", "check", "obj") or w.startswith("error=") for w in words):
                convert_it = ("run" in words or "panic" in words) and not files
                files = False
            out.append(line)
        elif inside and line.startswith("```"):
            src = "\n".join(block)
            out.append(toplevel(src + "\n")[:-1] if convert_it else src)
            out.append(line)
            inside = False
        elif inside:
            block.append(line)
        else:
            out.append(line)
    return "\n".join(out)


def imported_modules(paths):
    """The module names the given files import (step 6 leaves those modules as they are)."""
    names = set()
    for f in files(paths, "code"):
        for m in re.finditer(r"^\s*import\s+([\w.]+)", open(f, encoding="utf-8").read(), re.M):
            names.add(m.group(1))
    return names


# ---- step 7 (round E5): okay.text's names and interpolation
TEXT_NAMES = dict(RULES["text_renames"]["pairs"])
TEXT_RENAME = re.compile(r"\.(" + "|".join(TEXT_NAMES) + r")\(")
TEXT_REFUSED = dict(RULES["refused"]["pairs"])["text"]
APPEND_LINE = re.compile(r"^([ \t]*)([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*)\.(Append|AppendU64|AppendI64|Push|PushByte)\((.*)\)[ \t]*$")
TEXT_STATS = {"lines_before": 0, "lines_after": 0, "runs": 0}


def _balanced_args(arg):
    """The argument text when it is one balanced expression (no ',' at the top level), else None."""
    depth, quote, i = 0, None, 0
    while i < len(arg):
        c = arg[i]
        if quote:
            if c == "\\":
                i += 1
            elif c == quote:
                quote = None
        elif c in "\"'":
            quote = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth < 0:
                return None
        elif c == "," and depth == 0:
            return None
        i += 1
    return arg.strip() if depth == 0 and quote is None and arg.strip() else None


def _has_top_colon(expr):
    depth, quote = 0, None
    for i, c in enumerate(expr):
        if quote:
            if c == quote and expr[i - 1] != "\\":
                quote = None
        elif c in "\"'":
            quote = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif c == ":" and depth == 0:
            return True
    return False


def _piece(method, arg):
    """The interpolated-string text of one append, or None when it cannot be one."""
    if method == "Append":
        m = re.fullmatch(r'"((?:[^"\\]|\\.)*)"', arg)
        if m:  # braces doubled, but not those of a \u{..} escape
            parts = re.split(r"(\\u\{[0-9A-Fa-f]+\})", m.group(1))
            return "".join(p if k % 2 else p.replace("{", "{{").replace("}", "}}") for k, p in enumerate(parts))
    if method == "PushByte":
        if not re.fullmatch(r"\d+", arg):
            return None
        n = int(arg)
        if n == 10:
            return "\\n"
        if n == 9:
            return "\\t"
        if n < 32 or n > 126:
            return None
        c = chr(n)
        return {"\\": "\\\\", '"': '\\"', "{": "{{", "}": "}}"}.get(c, c)
    if method == "Push":
        m = re.fullmatch(r"'(.)'", arg)
        if m and m.group(1) not in "\\'":
            c = m.group(1)
            return {'"': '\\"', "{": "{{", "}": "}}"}.get(c, c)
    if "\n" in arg or '"""' in arg or "$\"" in arg or _has_top_colon(arg):
        return None
    return "{" + arg + "}"


def text_tools(src):
    """Step 7 on one code file."""
    if KEEP in src or TEXT_REFUSED in src:
        return src
    src = TEXT_RENAME.sub(lambda m: "." + TEXT_NAMES[m.group(1)] + "(", src)
    lines = src.split("\n")
    out = []
    i = 0
    while i < len(lines):
        m = APPEND_LINE.match(lines[i])
        run = []
        j = i
        while j < len(lines):
            mj = APPEND_LINE.match(lines[j])
            if not mj or (run and (mj.group(1) != m.group(1) or mj.group(2) != m.group(2))):
                break
            arg = _balanced_args(mj.group(4))
            piece = _piece(mj.group(3), arg) if arg is not None else None
            if piece is None:
                break
            run.append(piece)
            j += 1
        # only a run that is surely on a string: one of its lines is a call only okay.text's string has (a List has
        # Push too, and a type of the program's own may have Append)
        surely = any(APPEND_LINE.match(lines[k]).group(3) in ("AppendU64", "AppendI64", "PushByte") or
                     (APPEND_LINE.match(lines[k]).group(3) == "Append" and
                      re.fullmatch(r'"(?:[^"\\]|\\.)*"', (_balanced_args(APPEND_LINE.match(lines[k]).group(4)) or "")))
                     for k in range(i, j))
        if len(run) >= 2 and surely:
            out.append(f'{m.group(1)}{m.group(2)}.Append($"{"".join(run)}")')
            TEXT_STATS["lines_before"] += len(run)
            TEXT_STATS["lines_after"] += 1
            TEXT_STATS["runs"] += 1
            i = j
        else:
            out.append(lines[i])
            i += 1
    return "\n".join(out)


LOOP_HEAD = re.compile(r"^(\s*)for \((?:unsigned long|long|int|unsigned int) (\w+) = 0; \2 < "
                       r"((?:this\.)?\w+(?:\.\w+)*)\.(Length\(\)|length); \2\+\+\) \{\s*$")
COUNT_HEAD = re.compile(r"^(\s*)for \(int (\w+) = 0; \2 < (\d+); \2\+\+\) \{\s*$")
BOUND_HEAD = re.compile(r"^(\s*)for \(((?:unsigned )?(?:long|int)) (\w+) = 0; \3 < "
                        r"(\w+|(?:this\.)?\w+(?:\.\w+)*\.(?:Length\(\)|length)); \3\+\+\) \{\s*$")
LOOP_STATS = {"foreach": 0, "range": 0, "seen": 0}
ASSIGN_AFTER = re.compile(r"^(?:\.\w+|\[[^\]]*\])*\s*(?:=(?!=)|\+=|-=|\*=|/=|%=|&=|\|=|\^=|<<=|>>=|\+\+|--|\+%=|-%=|\*%=)")
CALL_AFTER = re.compile(r"^(?:\.\w+)*\.\w+\s*\(")


def _closing_brace(lines, i, indent):
    """The index of the line that closes the loop opened on line i (the first line at `indent` that is `}`), or -1."""
    for j in range(i + 1, len(lines)):
        if lines[j].strip() and not lines[j].startswith(indent + " ") and lines[j] != indent + "}":
            return -1
        if lines[j] == indent + "}":
            return j
    return -1


def _changes(name, body):
    return re.search(r"(?<![\w.])" + re.escape(name) + r"\s*(?:=(?!=)|\+=|-=|\*=|/=|%=|\+%=|-%=|\*%=|\+\+|--)|"
                     r"(?:\+\+|--)\s*" + re.escape(name) + r"\b|ref\s+" + re.escape(name) + r"\b", body)


def _bound_range(lines, i, b, src):
    """`for (T i = 0; i < n; i++)` -> `for i in 0..n` when n is a local or a parameter of type T in this file that the
    body does not change, or a length (`xs.length`, `xs.Length()` with T unsigned long) the body cannot change; the
    index itself unchanged. Rewrites line i and says whether it did."""
    indent, ty, idx, bound = b.group(1), b.group(2), b.group(3), b.group(4)
    end = _closing_brace(lines, i, indent)
    if end < 0:
        return False
    body = "\n".join(lines[i + 1:end])
    if _changes(idx, body):
        return False
    if "." not in bound:
        # a local with a value (`T n = ..`) or a parameter (`(T n`, `, T n`), of the index's own type; not a field
        decl = re.search(r"(?:^|[(,]\s*|\n\s*)" + re.escape(ty) + r"\s+" + re.escape(bound) + r"\s*(?:=(?!=)|[,)])", src)
        if not decl or _changes(bound, body) or re.search(r"=>[^\n]*\b" + re.escape(bound) + r"\b", src):
            return False
    else:
        if ty != "unsigned long":
            return False
        coll = bound.rsplit(".", 1)[0]
        list_bound = bound.endswith("Length()")
        if list_bound:
            if not re.search(r"List<[^\n=]*>\s+" + re.escape(coll.split(".")[-1]) + r"\b", src):
                return False  # a string's or a view's length: left alone
            # the List is only read, or its items changed, in the body: its length stays
            for u in re.finditer(r"(?<![\w.])" + re.escape(coll) + r"\b(.?)(\w*)", body):
                nxt, word = u.group(1), u.group(2)
                if not (nxt == "[" or (nxt == "." and word in ("Get", "At", "Length"))):
                    return False
            if re.search(r"(?<![\w.])" + re.escape(coll) + r"\s*(?:=(?!=))", body):
                return False
        elif not re.search(r"\w+\[\w*\]\s+" + re.escape(coll.split(".")[-1]) + r"\b", src):
            return False  # `.length` of an array or slice declared here (their length cannot change)
    lines[i] = f"{indent}for {idx} in 0..{bound} {{"
    return True


def loops(src):
    """Step 8 on one code file."""
    if KEEP in src:
        return src
    lines = src.split("\n")
    words = set(IDENT.findall(src))
    i = 0
    while i < len(lines):
        m = LOOP_HEAD.match(lines[i])
        c = None if m else COUNT_HEAD.match(lines[i])
        if not m and not c:
            b = BOUND_HEAD.match(lines[i])
            if b and _bound_range(lines, i, b, src):
                LOOP_STATS["seen"] += 1
                LOOP_STATS["range"] += 1
            elif b:
                LOOP_STATS["seen"] += 1
            i += 1
            continue
        LOOP_STATS["seen"] += 1
        indent = (m or c).group(1)
        end = _closing_brace(lines, i, indent)
        if end < 0:
            i += 1
            continue
        body = "\n".join(lines[i + 1:end])
        idx = (m or c).group(2)
        if c:
            # `for (int i = 0; i < 8; i++)`: a range of an int the body does not change
            n = int(c.group(3))
            changed = re.search(r"\b" + idx + r"\s*(?:=(?!=)|\+=|-=|\*=|/=|%=|\+\+|--)|(?:\+\+|--)\s*" + idx + r"\b|ref\s+" + idx + r"\b", body)
            if n < 2 ** 31 and not changed:
                lines[i] = f"{indent}for {idx} in 0..{n} {{"
                LOOP_STATS["range"] += 1
            i += 1
            continue
        coll = m.group(3)
        uses = [re.escape(coll) + r"\[" + idx + r"\]", re.escape(coll) + r"\.Get\(" + idx + r"\)"]
        use = re.compile("(?:" + "|".join(uses) + ")")
        ok = True
        for u in use.finditer(body):
            rest = body[u.end():]
            if ASSIGN_AFTER.match(rest) or CALL_AFTER.match(rest) or body[:u.start()].rstrip().endswith("ref"):
                ok = False
        stripped = use.sub("", body)
        if re.search(r"\b" + idx + r"\b", stripped):
            ok = False  # the index is used for something else
        root = coll.split(".")[-1]
        if re.search(r"(?<![\w.])" + re.escape(coll) + r"\b", stripped) or re.search(r"\b" + re.escape(root) + r"\b", stripped):
            ok = False  # the collection is used otherwise (it cannot change while foreach walks it)
        if not use.search(body):
            ok = False
        # only a List, an array or a slice declared in this file (`List<T> xs`, `int[4] xs`, `long[] xs`): a string
        # or a string_view would be walked by character, not by byte
        if not re.search(r"(?:List<[^\n=]*>|\w+\[\w*\])\s+" + re.escape(root) + r"\b", src):
            ok = False
        if '"' in body and re.search(r'\$"[^"]*\{[^}]*' + re.escape(coll), body):
            ok = False  # inside an interpolated string's hole: left to a person
        if not ok:
            b = BOUND_HEAD.match(lines[i])
            if b and _bound_range(lines, i, b, src):
                LOOP_STATS["range"] += 1  # not a foreach, but a range over the length
            i += 1
            continue
        single = root[:-1] if root.endswith("s") and len(root) > 3 else ""
        name = single if single and single not in words and single != idx else "item"
        if name in words:
            i += 1
            continue
        words.add(name)
        lines[i] = f"{indent}foreach ({name} in {coll}) {{"
        for k in range(i + 1, end):
            lines[k] = use.sub(name, lines[k])
        LOOP_STATS["foreach"] += 1
        i = end + 1
    return "\n".join(lines)


def convert(text, kind, steps=2):
    if steps == 9:  # --loops
        return loops(text) if kind == "code" else text
    if steps == 8:  # --text-tools
        return text_tools(text) if kind == "code" else text
    if steps == 7:  # --toplevel
        return toplevel_markdown(text) if kind == "markdown" else toplevel(text) if kind == "code" else text
    if steps == 6:
        return maths(text, kind)
    if steps == 5:
        return wrapping(text, kind)
    if steps == 4 or kind == "text":
        return modules(text, kind)
    text = maths(wrapping(modules(text, kind), kind), kind)
    if KEEP in text and kind != "cpp":
        return text  # a test of a refused old form: kept as it is written
    if kind == "messages":
        return prose(text)
    if kind == "markdown":
        return markdown(text, steps)
    if kind == "cpp":
        return cpp(text, steps)
    if kind == "scene":
        return scene(text, steps)
    text = code(text) if steps != 3 else text
    return declarations(text) if steps > 1 else text


def upgrade(text, kind="code", native=False):
    """A person's file as `okayscript migrate` upgrades it (okayscript/src/Migrate.cpp, Convert): steps 1 to 5, then for
    a module file (or every code file with native) steps 7 and 8; the passes repeat until nothing changes (a later step
    can make work for an earlier one: `f32 Clamp1(f32 v)` is a private copy for step 5 only once step 2 wrote it as a
    function), at most four. kind: "code" or "scene". tests/scripts/test_okayscript_migrate_cmd.py checks that the
    command gives the same text."""
    saved, NATIVE[0] = NATIVE[0], native
    try:
        for _ in range(4):
            start = text
            text = convert(text, kind, 2)
            if kind == "code" and (native or re.match(r"\s*(//[^\n]*\n\s*)*module\s+\w", text)):
                text = loops(text_tools(text))
            if text == start:
                break
        return text
    finally:
        NATIVE[0] = saved


def self_test():
    cases = [
        ("i32 x = 5", "int x = 5"),
        ("é i32", "é int"),
        ("u64[4] a", "unsigned long[4] a"),
        ("List<u8> b = List<u8>()", "List<unsigned char> b = List<unsigned char>()"),
        ("f64 y = x as f64", "double y = x as double"),
        ('str s = "i32 stays in a string"', 'string_view s = "i32 stays in a string"'),
        ("char c = 'i'", "char c = 'i'"),
        ("String t = String(\"\")", "string t = string(\"\")"),
        ("// an i32 that wraps; the str word stays", "// an int that wraps; the str word stays"),
        ("// a `str` in backticks", "// a `string_view` in backticks"),
        ("/* u8 bytes */ u8 b", "/* unsigned char bytes */ unsigned char b"),
        ('print($"{x as i64} and i64")', 'print($"{x as long} and i64")'),
        ('s.Append($"{{\\"id\\":{i as u64}")', 's.Append($"{{\\"id\\":{i as unsigned long}")'),  # {{ is a brace, not a hole
        ("usize n = 3", "unsigned long n = 3"),
        ("ulong a; uint b; byte c; sbyte d; ushort e", "unsigned long a; unsigned int b; unsigned char c; signed char d; unsigned short e"),
        ("bool ok; void F(); var v = 1", "bool ok; void F(); var v = 1"),
        ("i32 x = 10_000 // big", "int x = 10_000 // big"),
        ("mystr i32x stringly", "mystr i32x stringly"),
    ]
    bad = 0
    for src, want in cases:
        got = code(src)
        if got != want:
            bad += 1
            print(f"FAIL code: {src!r}\n  want {want!r}\n  got  {got!r}")
    m = prose("main.okay:3:9: error OS2002: expected f64, found i32 in `str s`")
    if m != "main.okay:3:9: error OS2002: expected double, found int in `string_view s`":
        bad += 1
        print(f"FAIL messages: {m!r}")
    md = markdown("A `u8` here, str in prose.\n```okayscript run\ni32 x\n```\n```output\ni32\n```")
    if md != "A `unsigned char` here, str in prose.\n```okayscript run\nint x\n```\n```output\ni32\n```":
        bad += 1
        print(f"FAIL markdown: {md!r}")
    # step 2: declarations (module files, script files, C++ strings, scenes, Markdown)
    decl_cases = [
        ("module m\nlong Add(long a, long b) { return a + b }\n", "module m\nfunction Add(long a, long b) -> long { return a + b }\n", None),
        ("module m\nvoid main() { }\n", "module m\nfunction main() { }\n", None),
        ("module m\npublic unsafe ref long At(ref List<long> l) throws E { }\n",
         "module m\npublic unsafe function At(ref List<long> l) -> ref long throws E { }\n", None),
        ("module m\nT Max<T: Ordered>(T a, T b) { }\n", "module m\nfunction Max<T: Ordered>(T a, T b) -> T { }\n", None),
        ("module m\n(int) => int Adder(int k) { }\n", "module m\nfunction Adder(int k) -> (int) => int { }\n", None),
        ("module m\nList<List<long>> Grid() { }\n", "module m\nfunction Grid() -> List<List<long>> { }\n", None),
        ("module m\nunsigned long Big() { }\n", "module m\nfunction Big() -> unsigned long { }\n", None),
        ("module m\nextern \"C\" {\n    int abs(int x)\n}\nexport \"C\" long Twice(long x) { }\n",
         "module m\nextern \"C\" {\n    function abs(int x) -> int\n}\nexport \"C\" function Twice(long x) -> long { }\n", None),
        ("module m\nextern \"C\" (int) => int cb = F\nlong count = 0\n", "module m\nextern \"C\" (int) => int cb = F\nlong count = 0\n", None),
        ("module m\nstruct P : I {\n    long hp\n    (long) => long f\n    void Init(ref this, long h) { hp = h }\n"
         "    void Cleanup(ref this) { }\n    long Get(this) { return hp }\n}\n",
         "module m\nstruct P : I {\n    long hp\n    (long) => long f\n    constructor(long h) { hp = h }\n"
         "    destructor() { }\n    function Get(this) -> long { return hp }\n}\n", None),
        ("module m\ninterface I {\n    double Area(this)\n}\n", "module m\ninterface I {\n    function Area(this) -> double\n}\n", None),
        ("module m\nwhen os == linux {\n    void F() { }\n} else {\n    void F() { }\n}\n",
         "module m\nwhen os == linux {\n    function F() { }\n} else {\n    function F() { }\n}\n", None),
        ("module m\nvoid main() {\n    long x = F(1)\n    var f = (long y) => {\n        long z = y\n    }\n}\n",
         "module m\nfunction main() {\n    long x = F(1)\n    var f = (long y) => {\n        long z = y\n    }\n}\n", None),
        ("class P {\n    public P(int h) { }\n    public int Hp() { return 1 }\n    static void Make() { }\n}\n",
         "class P {\n    public constructor(int h) { }\n    public function Hp() -> int { return 1 }\n    static function Make() { }\n}\n", True),
        ("update(dt) {\n}\nfunc on_start() { }\nforeach (x in xs) { }\nrepeat until (i == 3) { }\n",
         "function update(dt) {\n}\nfunction on_start() { }\nforeach (x in xs) { }\nrepeat until (i == 3) { }\n", True),
        ("// void F() in a comment\nvar s = \"int G() { }\"\n", "// void F() in a comment\nvar s = \"int G() { }\"\n", True),
    ]
    for src, want, script in decl_cases:
        got = declarations(src, script)
        if got != want or declarations(got, script) != got:
            bad += 1
            print(f"FAIL declarations: {src!r}\n  want {want!r}\n  got  {got!r}")
    c = cpp('Run("int F() { return 1 }\\nprint(\\"x\\")"); Fail("any tag (e.g. Player)"); char q = L\'"\';\n'
            'CHECK(Err("int G() { }"));   // okayscript-migrate: keep\n')
    if c != ('Run("function F() -> int { return 1 }\\nprint(\\"x\\")"); Fail("any tag (e.g. Player)"); char q = L\'"\';\n'
             'CHECK(Err("int G() { }"));   // okayscript-migrate: keep\n'):
        bad += 1
        print(f"FAIL cpp: {c!r}")
    sc = scene('script "okayscript" "var n = 1\nvoid on_start() { Okay.log(\\"hi\\") }"\n')
    if sc != 'script "okayscript" "var n = 1\nfunction on_start() { Okay.log(\\"hi\\") }"\n':
        bad += 1
        print(f"FAIL scene: {sc!r}")
    md = markdown("```okayscript run\nmodule m\nvoid main() { }\n```\n```okayscript error=OS2101\nmodule m\nvoid main() { }\n```\n"
                  "Old: `void Run()` is OS2101.\nNew: `long Get(this)`.")
    if md != ("```okayscript run\nmodule m\nfunction main() { }\n```\n```okayscript error=OS2101\nmodule m\nvoid main() { }\n```\n"
              "Old: `void Run()` is OS2101.\nNew: `function Get(this) -> long`."):
        bad += 1
        print(f"FAIL markdown declarations: {md!r}")
    # step 3: module names
    mod_cases = [
        ("module m\nimport std.math\nimport std.os.layer as layer\n", "module m\nimport okay.math\nimport okay.os.layer as layer\n", "code"),
        ("import std.dynamic\nimport std.dylib\n", "import okay.dynamic\nimport okay.dylib\n", "code"),
        ("module std.core\n// std.core's PanicSite; std::vector and GLSL.std.450 stay\n",
         "module okay.core\n// okay.core's PanicSite; std::vector and GLSL.std.450 stay\n", "code"),
        ("import std.arch.linux_x64 as sys\nvar s = \"std.math\"\n", "import okay.arch.linux_x64 as sys\nvar s = \"okay.math\"\n", "code"),
        ("module m\n// OS2102: the old name\nimport std.math\n", "module m\n// OS2102: the old name\nimport std.math\n", "code"),
        ("module m // okayscript-migrate: keep\nimport std.text\nvoid main() { }\n",
         "module m // okayscript-migrate: keep\nimport okay.text\nvoid main() { }\n", "code"),
        ("okay/core.okay:12:5: panic in std.core\nstd/os/linux.okay:3:1\n", "okay/core.okay:12:5: panic in okay.core\nokay/os/linux.okay:3:1\n", "messages"),
        ("a.okay:1:8: error OS2102: `std.math` is now `okay.math`: write `import okay.math`\n",
         "a.okay:1:8: error OS2102: `std.math` is now `okay.math`: write `import okay.math`\n", "messages"),
        ("`okayscript/std/math.okay`, `okayscript/std/`, Tools/std/ and `std/` beside it; mystd/x.okay\n"
         "```okayscript error=OS2102\nimport std.fs\n```\n```okayscript run\nimport std.fs\n```\nOS2102 refuses `import std.fs`.\n",
         "`okayscript/okay/math.okay`, `okayscript/okay/`, Tools/okay/ and `okay/` beside it; mystd/x.okay\n"
         "```okayscript error=OS2102\nimport std.fs\n```\n```okayscript run\nimport okay.fs\n```\nOS2102 refuses `import std.fs`.\n",
         "markdown"),
        ('if (m.compare(0, 4, "std.") == 0) Fail("std.core has no Optional");  // std::string stays\n',
         'if (m.compare(0, 4, "std.") == 0) Fail("okay.core has no Optional");  // std::string stays\n', "text"),
        ("for f in $(cd okayscript/std && find .); cp -r okayscript/std/. Tools/std/\n",
         "for f in $(cd okayscript/okay && find .); cp -r okayscript/okay/. Tools/okay/\n", "text"),
    ]
    for src, want, kind in mod_cases:
        got = convert(src, kind, 4)
        if got != want or convert(got, kind, 4) != got:
            bad += 1
            print(f"FAIL modules ({kind}): {src!r}\n  want {want!r}\n  got  {got!r}")
    # step 4: the wrapping operators
    wrap_cases = [
        ("h = math.WrappingMul(h, kSpread)\n", "h *%= kSpread\n", "code"),
        ("    x.y = math.WrappingAdd(x.y, 1) // count\n", "    x.y +%= 1 // count\n", "code"),
        ("long v = math.WrappingSub(a, b)\n", "long v = a -% b\n", "code"),
        ("return math.WrappingMul(h ^ (s[i] as unsigned long), k)\n", "return (h ^ (s[i] as unsigned long)) *% k\n", "code"),
        ("v = math.WrappingAdd(math.WrappingMul(a, 3), b + 1) + 2\n", "v = ((a *% 3) +% (b + 1)) + 2\n", "code"),
        ("F(math.WrappingSub(0 as unsigned long, v as unsigned long))\n", "F(0 as unsigned long -% v as unsigned long)\n", "code"),
        ("t = math.WrappingSub(T(), v)\n", "t = T() -% v\n", "code"),
        ("x = math.WrappingAdd(math.WrappingMul(h, 3), 7)\ny = 1\n", "x = (h *% 3) +% 7\ny = 1\n", "code"),
        ("s[i] = math.WrappingAdd(s[i], 1)\n", "s[i] = s[i] +% 1\n", "code"),
        ("// OS2109\nx = math.WrappingAdd(x, 1)\n", "// OS2109\nx = math.WrappingAdd(x, 1)\n", "code"),
        ("In prose math.WrappingAdd(a, b) stays.\n```okayscript run\nx = math.WrappingAdd(y, 1)\n```\n"
         "```okayscript error=OS2109\nx = math.WrappingAdd(y, 1)\n```\n",
         "In prose math.WrappingAdd(a, b) stays.\n```okayscript run\nx = y +% 1\n```\n"
         "```okayscript error=OS2109\nx = math.WrappingAdd(y, 1)\n```\n", "markdown"),
    ]
    for src, want, kind in wrap_cases:
        got = convert(src, kind, 5)
        if got != want or convert(got, kind, 5) != got:
            bad += 1
            print(f"FAIL wrapping ({kind}): {src!r}\n  want {want!r}\n  got  {got!r}")
    # step 5: generic maths
    maths_cases = [
        ("float a = math.AbsF32(x) + math.SinF32(y * 2.0)\n", "float a = math.Abs(x) + math.Sin(y * 2.0)\n", "code"),
        ("float h = math.SinF32(0.5)\nunsigned int b = math.BitsF32(1.5)\nfloat f = math.FromBitsF32(1065353216)\n",
         "float h = math.Sin<float>(0.5)\nunsigned int b = math.Bits(1.5 as float)\n"
         "float f = math.FromBits(1065353216 as unsigned int)\n", "code"),
        ("print(math.BitsF32(math.MinF32(a, math.ClampF32(b, 0.0, 1.0))))\n",
         "print(math.Bits(math.Min(a, math.Clamp(b, 0.0, 1.0))))\n", "code"),
        ("float t = math.PI_F32\nfloat u = math.PI_F32 * r\nvar w = math.INF_F32\n",
         "float t = math.PI\nfloat u = (math.PI as float) * r\nvar w = (math.INF as float)\n", "code"),
        ("function F(float a, float m = math.INF_F32) -> float { }\n", "function F(float a, float m = math.INF) -> float { }\n",
         "code"),
        ("module m\nimport okay.math\n// clamped\nfunction Clamp1(float v) -> float {\n    if (v < -1.0) { return -1.0 }\n"
         "    if (v > 1.0) { return 1.0 }\n    return v\n}\nfunction F(float x) -> float { return Clamp1(x * 2.0) + G.Clamp1(x) }\n",
         "module m\nimport okay.math\nfunction F(float x) -> float { return math.Clamp(x * 2.0, -1.0, 1.0) + G.Clamp1(x) }\n",
         "code"),
        ("module m\nfunction Clamp01(float v) -> float { return if (v < 0.0) 0.0 else if (v > 1.0) 1.0 else v }\n"
         "function Lim(long v, long lo, long hi) -> long {\n    if (v < lo) {\n        return lo\n    }\n"
         "    if (v > hi) {\n        return hi\n    }\n    return v\n}\nfunction MinI(long a, long b) -> long { return if (a < b) a else b }\n"
         "function F(float t) -> float { return Clamp01(t) + Lim(1, 2, 3) + MinI(4, 5) }\n",
         "module m\nimport okay.math\nfunction F(float t) -> float { return math.Clamp(t, 0.0, 1.0) + math.Clamp(1, 2, 3) + math.Min(4, 5) }\n",
         "code"),
        ("module m\nfunction Min(float a, float b) -> float { return if (a < b) a else b }\n"
         "function Abs(float n) -> float {\n    if (n < 0.0) { return -n }\n    return n\n}\n",
         "module m\nfunction Min(float a, float b) -> float { return if (a < b) a else b }\n"
         "function Abs(float n) -> float {\n    if (n < 0.0) { return -n }\n    return n\n}\n", "code"),
        ("// OS2120\nfloat a = math.AbsF32(x)\n", "// OS2120\nfloat a = math.AbsF32(x)\n", "code"),
        ("Prose math.AbsF32(x) stays.\n```okayscript run\nfloat a = math.AbsF32(x)\n```\n"
         "```okayscript error=OS2120\nfloat a = math.AbsF32(x)\n```\n```okayscript\nfunction Abs(int v) -> int { return if (v < 0) -v else v }\n```\n",
         "Prose math.AbsF32(x) stays.\n```okayscript run\nfloat a = math.Abs(x)\n```\n"
         "```okayscript error=OS2120\nfloat a = math.AbsF32(x)\n```\n```okayscript\nfunction Abs(int v) -> int { return if (v < 0) -v else v }\n```\n", "markdown"),
    ]
    for src, want, kind in maths_cases:
        got = convert(src, kind, 6)
        if got != want or convert(got, kind, 6) != got:
            bad += 1
            print(f"FAIL maths ({kind}): {src!r}\n  want {want!r}\n  got  {got!r}")
    # step 6: module + main to a program file
    top_cases = [
        ("module add\nfunction Add(int a, int b) -> int {\n    return a + b\n}\nfunction main() {\n    int r = Add(1, 2)\n"
         "    print(r)\n}\n",
         "function Add(int a, int b) -> int {\n    return a + b\n}\nint r = Add(1, 2)\nprint(r)\n"),
        ("// a note\nmodule m\nimport okay.math\n\nfunction main() -> int throws E {\n    if (x) {\n        return 3\n    }\n"
         "    return 0\n}\n\nstruct P {\n    int x\n}\n",
         "// a note\nimport okay.math\n\nif (x) {\n    return 3\n}\nreturn 0\n\nstruct P {\n    int x\n}\n"),
        ("module m\nfunction main() { print(1) }\n", "print(1)\n"),
        ("module m\nconst int N = 3\nthreadlocal long t = 0\nwhen os == linux {\n    function F() { }\n} else {\n"
         "    function F() { }\n}\nfunction main() {\n    F()\n}\n",
         "const int N = 3\nthreadlocal long t = 0\nwhen os == linux {\n    function F() { }\n} else {\n    function F() { }\n}\n"
         "F()\n"),
        # left as they are: a module variable, no main, an empty main, main inside `when`, a kept file, a script file
        ("module m\nint count = 0\nfunction main() {\n    print(count)\n}\n", None),
        ("module m\nfunction F() { }\n", None),
        ("module m\nfunction main() {\n}\n", None),
        ("module m\nwhen os == linux {\n    function main() {\n        print(1)\n    }\n}\n", None),
        ("module m // okayscript-migrate: keep\nfunction main() {\n    print(1)\n}\n", None),
        ("function main() {\n    print(1)\n}\n", None),
    ]
    for src, want in top_cases:
        want = src if want is None else want
        got = toplevel(src)
        if got != want or toplevel(got) != got:
            bad += 1
            print(f"FAIL toplevel: {src!r}\n  want {want!r}\n  got  {got!r}")
    md = toplevel_markdown("```okayscript run\nmodule m\nfunction main() {\n    print(1)\n}\n```\n"
                           "```okayscript file=util.okay\nmodule util\nfunction main() {\n    print(2)\n}\n```\n"
                           "```okayscript run\nmodule m\nimport util\nfunction main() {\n    print(3)\n}\n```\n"
                           "```okayscript vm\nmodule m\nfunction main() {\n    print(4)\n}\n```")
    if md != ("```okayscript run\nprint(1)\n```\n"
              "```okayscript file=util.okay\nmodule util\nfunction main() {\n    print(2)\n}\n```\n"
              "```okayscript run\nmodule m\nimport util\nfunction main() {\n    print(3)\n}\n```\n"
              "```okayscript vm\nmodule m\nfunction main() {\n    print(4)\n}\n```"):
        bad += 1
        print(f"FAIL toplevel markdown: {md!r}")
    NATIVE[0] = True
    if declarations("function Add(int a) -> int { }\nRun()\nprint(1)\n") != "function Add(int a) -> int { }\nRun()\nprint(1)\n":
        bad += 1
        print("FAIL --native declarations")
    NATIVE[0] = False
    text_cases = [
        ('    line.Append("frame ")\n    line.AppendU64(i)\n    line.Append(" hp=")\n    line.AppendI64(x as long - 1)\n'
         '    line.PushByte(44)\n    line.Push(c)\n',
         '    line.Append($"frame {i} hp={x as long - 1},{c}")\n'),
        ('out.Append("{")\nout.Append(name)\nout.PushByte(125)\n', 'out.Append($"{{{name}}}")\n'),
        ('s.Append("a")\nprint(1)\ns.Append("b")\n', 's.Append("a")\nprint(1)\ns.Append("b")\n'),
        ('s.Append("a")\nt.Append("b")\n', 's.Append("a")\nt.Append("b")\n'),
        ('s.Append("a")\n  s.Append("b")\n', 's.Append("a")\n  s.Append("b")\n'),
        ('s.Append("x")\ns.AppendF64(d)\n', 's.Append("x")\ns.AppendF64(d)\n'),
        ('s.PushByte(10)\ns.PushByte(7)\n', 's.PushByte(10)\ns.PushByte(7)\n'),
        ('s.Append("\\t\\"q\\"")\ns.PushByte(92)\n', 's.Append($"\\t\\"q\\"\\\\")\n'),
        ('s.Append(F(a, b))\ns.Append("!")\n', 's.Append($"{F(a, b)}!")\n'),
        ('l.Push(1)\nl.Push(2)\n', 'l.Push(1)\nl.Push(2)\n'),
        ('l.Push(1.0)\nl.Push("x")\n', 'l.Push(1.0)\nl.Push("x")\n'),
        ('l.Append(a)\nl.Append(b)\n', 'l.Append(a)\nl.Append(b)\n'),
        ('s.Append("\\u{263A} {")\ns.Append(x)\n', 's.Append($"\\u{263A} {{{x}")\n'),
        ('if (v.startsWith("a") && v.find("b") > 0 && v.endsWith("c")) {}\n',
         'if (v.StartsWith("a") && v.Find("b") > 0 && v.EndsWith("c")) {}\n'),
        ('// okayscript-migrate: keep\ns.Append("a")\ns.Append("b")\n', '// okayscript-migrate: keep\ns.Append("a")\ns.Append("b")\n'),
    ]
    for src, want in text_cases:
        got = text_tools(src)
        if got != want:
            bad += 1
            print(f"FAIL text_tools: {src!r}\n  want {want!r}\n  got  {got!r}")
    loop_cases = [
        ('List<Unit> units = List<Unit>()\nfor (unsigned long i = 0; i < units.Length(); i++) {\n    total += units[i].hp\n}\n',
         'List<Unit> units = List<Unit>()\nforeach (unit in units) {\n    total += unit.hp\n}\n'),
        ('long[4] a\nfor (unsigned long i = 0; i < a.length; i++) {\n    print(a[i])\n}\n',
         'long[4] a\nforeach (item in a) {\n    print(item)\n}\n'),
        # changed through the item, a method called on it, the index used otherwise: not a foreach, a range
        ('List<P> ps = List<P>()\nfor (unsigned long i = 0; i < ps.Length(); i++) {\n    ps[i].hp = 0\n}\n',
         'List<P> ps = List<P>()\nfor i in 0..ps.Length() {\n    ps[i].hp = 0\n}\n'),
        ('List<string> ws = List<string>()\nfor (unsigned long i = 0; i < ws.Length(); i++) {\n    ws[i].Append("!")\n}\n',
         'List<string> ws = List<string>()\nfor i in 0..ws.Length() {\n    ws[i].Append("!")\n}\n'),
        ('long[4] a\nfor (unsigned long i = 0; i < a.length; i++) {\n    print(a[i] * i)\n}\n',
         'long[4] a\nfor i in 0..a.length {\n    print(a[i] * i)\n}\n'),
        ('List<long> xs = List<long>()\nfor (unsigned long i = 0; i < xs.Length(); i++) {\n    xs.Push(xs[i])\n}\n', None),
        # a string_view is walked by character: an index loop over its bytes stays
        ('string_view s = "ab"\nfor (unsigned long i = 0; i < s.length; i++) {\n    print(s[i])\n}\n', None),
        ('for (int i = 0; i < 8; i++) {\n    print(i)\n}\n', 'for i in 0..8 {\n    print(i)\n}\n'),
        ('for (int i = 0; i < 8; i++) {\n    i += 1\n}\n', None),
        ('for (long i = 0; i < 8; i++) {\n    print(i)\n}\n', None),
        ('long n = 5\nfor (long i = 0; i < n; i++) {\n    print(i)\n}\n', 'long n = 5\nfor i in 0..n {\n    print(i)\n}\n'),
        ('long n = 5\nfor (long i = 0; i < n; i++) {\n    n--\n}\n', None),
        ('int n = 5\nfor (long i = 0; i < n; i++) {\n    print(i)\n}\n', None),
        ('List<long> xs = List<long>()\nfor (unsigned long i = 0; i < xs.Length(); i++) {\n    xs[i] = xs[i] * i\n}\n',
         'List<long> xs = List<long>()\nfor i in 0..xs.Length() {\n    xs[i] = xs[i] * i\n}\n'),
        ('List<long> xs = List<long>()\nfor (unsigned long i = 0; i < xs.Length(); i++) {\n    xs.Push(i)\n}\n', None),
        ('struct S {\n    long count\n    function F(this) {\n        for (long i = 0; i < count; i++) {\n'
         '            print(i)\n        }\n    }\n}\n', None),
    ]
    for src, want in loop_cases:
        got = loops(src)
        if got != (want if want is not None else src):
            bad += 1
            print(f"FAIL loops: {src!r}\n  want {want!r}\n  got  {got!r}")
    # step 9: where the word goes (the compiler finds the places; the tool only writes the word there)
    vis_cases = [
        (["    long x"], 1, 5, "public", ["    public long x"]),
        (["    @json(skip) long x"], 1, 17, "public", ["    @json(skip) public long x"]),
        (["    internal long x"], 1, 5, "public", ["    public long x"]),
        (["    public long x"], 1, 5, "internal", ["    public long x"]),  # never narrower
        (["struct P { long a; long b }"], 1, 20, "public", ["struct P { long a; public long b }"]),
    ]
    for lines, line, col, word, want in vis_cases:
        got = list(lines)
        _vis_apply(got, line, col, word)
        if got != want:
            bad += 1
            print(f"FAIL visibility: {lines!r} {line}:{col} {word}\n  want {want!r}\n  got  {got!r}")
    print(f"okayscript_migrate_types self-test: {'ok' if not bad else str(bad) + ' failed'}")
    return 1 if bad else 0


# ---- step 9: visibility (design note 74)
VIS_RANK = {w: i for i, w in enumerate(RULES["visibility"]["words"])}  # narrowest first
VIS_LINE = re.compile(r"^(.+):(\d+):(\d+): (public|internal)$")


def _vis_list(ok, path, cwd, extra=None):
    """The compiler's list for one program: [(file as printed, line, col, word)]. A test's NAME.flags (its target,
    `--emit obj`) goes with it."""
    import subprocess
    extra = list(extra or [])
    flags = os.path.join(cwd, path[:-5] + ".flags") if path.endswith(".okay") else ""
    if flags and os.path.exists(flags):
        words = open(flags, encoding="utf-8").read().split()
        for i, w in enumerate(words):
            if w in ("--emit", "--target") and i + 1 < len(words):
                extra += [w, words[i + 1]]
    r = subprocess.run([ok, "check", "--visibility-list", path] + extra, cwd=cwd, capture_output=True, text=True)
    if r.returncode != 0 and "--emit obj" in r.stderr and "--emit" not in extra:  # a file for C to link (interop)
        r = subprocess.run([ok, "check", "--visibility-list", path, "--emit", "obj"] + extra, cwd=cwd,
                           capture_output=True, text=True)
    out = []
    for line in r.stdout.splitlines():
        m = VIS_LINE.match(line)
        if m:
            out.append((m.group(1), int(m.group(2)), int(m.group(3)), m.group(4)))
    return out


def _vis_apply(lines, line, col, word):
    """Put `word` before the declaration at line:col (1-based) of `lines`; True when the text changed."""
    i, c = line - 1, col - 1
    if i < 0 or i >= len(lines):
        return False
    text = lines[i]
    rest = text[c:]
    m = re.match(r"(public|internal|private)\b\s*", rest)
    if m:
        if VIS_RANK[m.group(1)] >= VIS_RANK[word]:
            return False
        lines[i] = text[:c] + word + " " + rest[m.end():]
        return True
    lines[i] = text[:c] + word + " " + rest
    return True


def _vis_where(printed, cwd, root):
    """A file the compiler printed: the library's (`okay/...`) or one relative to where it ran."""
    if printed.startswith("okay/"):
        return os.path.join(root, "okayscript", printed)
    return os.path.normpath(os.path.join(cwd, printed))


VIS_REFUSALS = tuple(dict(RULES["refused"]["pairs"])["visibility"].split())  # their tests keep their missing words


def _vis_entries(paths):
    """The programs to check: each .okay file, or a test folder's main.okay; not the tests whose expected error (NAME.err)
    is one of the visibility refusals."""
    for f in files(paths, "code"):
        d = os.path.dirname(f)
        if os.path.exists(os.path.join(d, "main.okay")) and os.path.basename(f) != "main.okay":
            continue  # a module of a test folder: checked through its main.okay
        err = f[:-5] + ".err"
        if os.path.exists(err) and any(c in open(err, encoding="utf-8").read() for c in VIS_REFUSALS):
            continue
        yield f


def visibility(paths, kind, ok, check=False):
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    edits = {}  # file -> {(line, col): word}
    library = os.path.join(root, "okayscript", "okay")

    def note(path, line, col, word):
        # the library's own uses outside a type need only `internal`; everywhere else `public` (what a program shares)
        if not path.startswith(library + os.sep) and word == "internal":
            word = "public"
        cur = edits.setdefault(path, {}).get((line, col))
        if cur is None or VIS_RANK[word] > VIS_RANK[cur]:
            edits[path][(line, col)] = word

    md_blocks = {}  # temporary file -> (markdown file, first body line, 1-based)
    tmp = None
    if kind == "markdown":
        import tempfile
        tmp = tempfile.mkdtemp(prefix="okvis")
        for page in files(paths, "markdown"):
            lines = open(page, encoding="utf-8").read().split("\n")
            pending = []
            i = 0
            while i < len(lines):
                m = re.match(r"^```okayscript\b(.*)$", lines[i])
                if not m:
                    i += 1
                    continue
                info = m.group(1).split()
                start = i + 2
                j = i + 1
                while j < len(lines) and not lines[j].startswith("```"):
                    j += 1
                body = "\n".join(lines[i + 1:j]) + "\n"
                i = j + 1
                if "vm" in info or any(w in ("error=" + c for c in VIS_REFUSALS) for w in info):
                    pending = [] if "vm" not in info else pending  # a refusal's blocks keep their missing words
                    continue
                name = next((w.split("=", 1)[1] for w in info if w.startswith("file=")), None)
                d = os.path.join(tmp, f"b{len(md_blocks)}")
                if name:
                    pending.append((name, body, start))
                    continue
                os.makedirs(d)
                for (n, b, st) in pending:
                    fp = os.path.join(d, n)
                    open(fp, "w", encoding="utf-8").write(b)
                    md_blocks[fp] = (page, st)
                pending = []
                fp = os.path.join(d, "example.okay")
                open(fp, "w", encoding="utf-8").write(body)
                md_blocks[fp] = (page, start)
                extra = [x for w in info if w.startswith("target=") for x in ("--target", w.split("=", 1)[1])] + \
                    (["--emit", "obj"] if "obj" in info else [])
                for (f, line, col, word) in _vis_list(ok, "example.okay", d, extra):
                    where = _vis_where(f, d, root)
                    if where in md_blocks:
                        pg, st = md_blocks[where]
                        note(pg, st + line - 1, col, word)
                    elif where.startswith(library + os.sep):
                        note(where, line, col, word)
    else:
        for f in _vis_entries(paths):
            d = os.path.dirname(os.path.abspath(f))
            for (pf, line, col, word) in _vis_list(ok, os.path.basename(f), d):
                note(_vis_where(pf, d, root), line, col, word)
    changed = []
    for path, marks in sorted(edits.items()):
        if not os.path.exists(path):
            continue
        lines = open(path, encoding="utf-8").read().split("\n")
        any_change = False
        # right to left on a line, so an earlier column stays where it was
        for (line, col), word in sorted(marks.items(), key=lambda kv: (kv[0][0], -kv[0][1])):
            any_change = _vis_apply(lines, line, col, word) or any_change
        if any_change:
            changed.append(path)
            if not check:
                open(path, "w", encoding="utf-8").write("\n".join(lines))
    if tmp:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)
    lib = [c for c in changed if c.startswith(library + os.sep)]
    for c in changed:
        print(f"{'needs rewriting' if check else 'made visible'}: {os.path.relpath(c, root)}")
    if lib and not check:
        print("okayscript_migrate_types: --visibility changed the library: build the compiler again "
              "(okayscript/native/build.sh) and run this step again")
    print(f"okayscript_migrate_types: --visibility: {sum(len(v) for v in edits.values())} declaration(s) looked at, "
          f"{len(changed)} file(s) {'need rewriting' if check else 'rewritten'}")
    return 1 if (check and changed) else 0


def files(paths, kind):
    exts = {"code": (".okay",), "messages": (".err", ".out"), "markdown": (".md",), "cpp": (".cpp", ".hpp"),
            "scene": (".okayscene", ".okayprefab"), "text": ("",)}[kind]
    for p in paths:
        if os.path.isdir(p):
            for root, _, names in os.walk(p):
                for name in sorted(names):
                    if name.endswith(exts):
                        yield os.path.join(root, name)
        else:
            yield p


def main(argv):
    if "--self-test" in argv:
        return self_test()
    if "--visibility" in argv:  # step 9: the compiler lists what to make visible
        ok = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "okayscript", "native", "build", "okayscript")
        if "--okayscript" in argv:
            ok = os.path.abspath(argv[argv.index("--okayscript") + 1])
        rest = [a for i, a in enumerate(argv) if not a.startswith("--") and (i == 0 or argv[i - 1] != "--okayscript")]
        if not rest:
            print(__doc__)
            return 2
        return visibility(rest, "markdown" if "--markdown" in argv else "code", ok, "--check" in argv)
    check = "--check" in argv
    kind = ("messages" if "--messages" in argv else "markdown" if "--markdown" in argv else "cpp" if "--cpp" in argv
            else "scene" if "--scene" in argv else "text" if "--text" in argv else "code")
    steps = (1 if "--types-only" in argv else 3 if "--declarations-only" in argv else 4 if "--modules-only" in argv
             else 5 if "--wrapping-only" in argv else 6 if "--maths-only" in argv else 7 if "--toplevel" in argv
             else 8 if "--text-tools" in argv else 9 if "--loops" in argv else 2)
    NATIVE[0] = "--native" in argv
    paths = [a for a in argv if not a.startswith("--")]
    if not paths:
        print(__doc__)
        return 2
    changed = 0
    imported = imported_modules(paths) if steps == 7 and kind == "code" else set()
    for f in files(paths, kind):
        CURRENT[0] = f
        text = open(f, encoding="utf-8").read()
        name = re.match(r"\s*module\s+([\w.]+)", text)
        if name and name.group(1) in imported:
            continue  # step 6: a module another file imports stays a module
        new = convert(text, kind, steps)
        if new != text:
            changed += 1
            if check:
                print(f"needs rewriting: {f}")
            else:
                open(f, "w", encoding="utf-8").write(new)
    for f, name, why in MATHS_KEPT:
        print(f"okayscript_migrate_types: {f}: kept the private `{name}`: {why}")
    if steps == 8:
        print(f"okayscript_migrate_types: --text-tools: {TEXT_STATS['runs']} run(s) of appends, "
              f"{TEXT_STATS['lines_before']} lines -> {TEXT_STATS['lines_after']} "
              f"({TEXT_STATS['lines_before'] - TEXT_STATS['lines_after']} fewer)")
    if steps == 9:
        print(f"okayscript_migrate_types: --loops: {LOOP_STATS['seen']} index loop(s) of the shapes looked at, "
              f"{LOOP_STATS['foreach']} became foreach, {LOOP_STATS['range']} became `for i in 0..N`")
    print(f"okayscript_migrate_types: {changed} file(s) {'need rewriting' if check else 'rewritten'}")
    return 1 if (check and changed) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
