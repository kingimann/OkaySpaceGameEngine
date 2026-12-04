#!/usr/bin/env python3
"""Rewrites OkayScript source to the C++-style type names (owner, 2026-12-04).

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

  okayscript_migrate_types.py [--check] [--messages|--markdown] FILE_OR_DIR...   rewrite in place (--check: only list)
  okayscript_migrate_types.py --self-test

Exit code 0 when done (with --check: 0 when nothing needs rewriting, 1 when something does), 2 on usage problems.
"""
import os
import re
import sys

MAP = {
    "i8": "signed char", "i16": "short", "i32": "int", "i64": "long",
    "u8": "unsigned char", "u16": "unsigned short", "u32": "unsigned int", "u64": "unsigned long",
    "f32": "float", "f64": "double", "str": "string_view", "String": "string",
    "isize": "long", "usize": "unsigned long",
    "sbyte": "signed char", "byte": "unsigned char", "ushort": "unsigned short", "uint": "unsigned int",
    "ulong": "unsigned long",
}
# Words that can only mean a type, so they are safe to rewrite in prose (comments, messages).
PROSE_SAFE = {"i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "f32", "f64", "isize", "usize"}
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


FENCE = re.compile(r"^```okayscript\b.*$")


def markdown(text):
    lines, out, inside = text.split("\n"), [], False
    block = []
    for line in lines:
        if not inside and FENCE.match(line):
            inside, block = True, []
            out.append(line)
        elif inside and line.startswith("```"):
            out.append(code("\n".join(block)))
            out.append(line)
            inside = False
        elif inside:
            block.append(line)
        else:
            out.append(TICKED.sub(lambda m: "`" + code(m.group(1)) + "`", line))
    if inside:
        out.append(code("\n".join(block)))
    return "\n".join(out)


def convert(text, kind):
    if kind == "messages":
        return prose(text)
    if kind == "markdown":
        return markdown(text)
    return code(text)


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
    print(f"okayscript_migrate_types self-test: {'ok' if not bad else str(bad) + ' failed'}")
    return 1 if bad else 0


def files(paths, kind):
    exts = {"code": (".okay",), "messages": (".err", ".out"), "markdown": (".md",)}[kind]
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
    check = "--check" in argv
    kind = "messages" if "--messages" in argv else "markdown" if "--markdown" in argv else "code"
    paths = [a for a in argv if not a.startswith("--")]
    if not paths:
        print(__doc__)
        return 2
    changed = 0
    for f in files(paths, kind):
        text = open(f, encoding="utf-8").read()
        new = convert(text, kind)
        if new != text:
            changed += 1
            if check:
                print(f"needs rewriting: {f}")
            else:
                open(f, "w", encoding="utf-8").write(new)
    print(f"okayscript_migrate_types: {changed} file(s) {'need rewriting' if check else 'rewritten'}")
    return 1 if (check and changed) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
