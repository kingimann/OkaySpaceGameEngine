# Working Code Examples

Fourteen complete OkayScript programs, from a few lines to about a hundred. Each one is a module file that the wiki
checker compiles with `okayscript build` and runs; the output shown under it is what it printed. Copy one into a file
(for example `example.okay`) and run it with `okayscript run example.okay`, or build it with `okayscript build
example.okay -o example` and run `./example`. Every program works on linux-x64, linux-arm64 and windows-x64 (build
for another target with `--target`): when this page was written (2026-12-04), each was also built for linux-arm64 and
run in the project's ARM64 simulator, and built for windows-x64 and run with the Linux stand-ins of the Windows
functions, and gave the same output. Real ARM64 and Windows machines were not used.

Each program says which parts of the language it uses, with links to the pages that explain them.

## Contents

1. [FizzBuzz](#1-fizzbuzz)
2. [Primes with a sieve](#2-primes-with-a-sieve)
3. [Word frequencies](#3-word-frequencies)
4. [Caesar cipher on UTF-8 text](#4-caesar-cipher-on-utf-8-text)
5. [Parsing CSV lines with typed errors](#5-parsing-csv-lines-with-typed-errors)
6. [A reverse-Polish calculator](#6-a-reverse-polish-calculator)
7. [An expression parser and evaluator](#7-an-expression-parser-and-evaluator)
8. [Generic binary search and sort](#8-generic-binary-search-and-sort)
9. [2D vectors with operators](#9-2d-vectors-with-operators)
10. [Conway's Game of Life](#10-conways-game-of-life)
11. [Shapes through an interface](#11-shapes-through-an-interface)
12. [A file log with std.fs](#12-a-file-log-with-stdfs)
13. [Counting primes on several threads](#13-counting-primes-on-several-threads)
14. [A scene graph of classes](#14-a-scene-graph-of-classes)

## 1. FizzBuzz

Loops, `if`/`else`, `%`, `print`. See [Functions and Control Flow](Functions-and-Control-Flow).

```okayscript run
module main

void main() {
    for (i32 i = 1; i <= 15; i++) {
        if (i % 15 == 0) {
            print("FizzBuzz")
        } else if (i % 3 == 0) {
            print("Fizz")
        } else if (i % 5 == 0) {
            print("Buzz")
        } else {
            print(i)
        }
    }
}
```

```output
1
2
Fizz
4
Buzz
Fizz
7
8
Fizz
Buzz
11
Fizz
13
14
FizzBuzz
```

## 2. Primes with a sieve

A `List<bool>` of 100,000 entries, nested loops, a `String` built from numbers. See
[Arrays and Collections](Arrays-and-Collections#list).

```okayscript run
module main

List<bool> Sieve(u64 limit) {
    List<bool> composite = List<bool>()
    composite.Reserve(limit + 1)
    for (u64 i = 0; i <= limit; i++) {
        composite.Push(false)
    }
    for (u64 p = 2; p * p <= limit; p++) {
        if (!composite[p]) {
            for (u64 m = p * p; m <= limit; m += p) {
                composite[m] = true
            }
        }
    }
    return composite
}

void main() {
    u64 limit = 100000
    List<bool> composite = Sieve(limit)
    u64 count = 0
    u64 last = 0
    String first = String("")
    for (u64 n = 2; n <= limit; n++) {
        if (!composite[n]) {
            count++
            last = n
            if (count <= 10) {
                first.AppendU64(n)
                first.Push(' ')
            }
        }
    }
    print(first.AsStr())
    print(count)
    print(last)
}
```

```output
2 3 5 7 11 13 17 19 23 29 
9592
99991
```

## 3. Word frequencies

Text processing: splitting a `str` into words by bytes, lower-casing ASCII letters, counting with a `Map<String, i64>`,
then sorting the entries with `SortBy` (by count, then alphabetically). See
[Arrays and Collections](Arrays-and-Collections#map).

```okayscript run
module main

struct Entry {
    String word
    i64 count
}

bool IsLetter(u8 b) {
    return (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || b == 39
}

u8 Lower(u8 b) {
    if (b >= 65 && b <= 90) {
        return b + 32
    }
    return b
}

bool Before(Entry a, Entry b) {
    if (a.count != b.count) {
        return a.count > b.count
    }
    str x = a.word.AsStr()
    str y = b.word.AsStr()
    u64 n = x.length
    if (y.length < n) {
        n = y.length
    }
    for (u64 i = 0; i < n; i++) {
        if (x[i] != y[i]) {
            return x[i] < y[i]
        }
    }
    return x.length < y.length
}

void main() {
    str text = "The quick brown fox jumps over the lazy dog. The dog sleeps; the fox runs. A fox is quick!"
    Map<String, i64> counts = Map<String, i64>()
    String word = String("")
    for (u64 i = 0; i <= text.length; i++) {
        if (i < text.length && IsLetter(text[i])) {
            word.PushByte(Lower(text[i]))
        } else if (word.Length() > 0) {
            if (counts.Has(word)) {
                counts[word] += 1
            } else {
                counts.Set(String(word.AsStr()), 1)
            }
            word.Clear()
        }
    }
    List<Entry> entries = List<Entry>()
    for (u64 s = 0; s < counts.Slots(); s++) {
        if (counts.Filled(s)) {
            entries.Push(Entry { word = String(counts.KeyAt(s).AsStr()), count = counts.ValueAt(s) })
        }
    }
    entries.SortBy(Before)
    print(entries.Length())
    for (u64 i = 0; i < 5; i++) {
        String line = String(entries[i].word.AsStr())
        line.Append(": ")
        line.AppendI64(entries[i].count)
        print(line.AsStr())
    }
}
```

```output
12
the: 4
fox: 3
dog: 2
quick: 2
a: 1
```

## 4. Caesar cipher on UTF-8 text

`char` values, `foreach` over the characters of a `str`, conversions between `char` and `u32`, building a `String`
with `Push`. Letters outside A-Z and a-z (like `é`) are kept as they are. See
[Data Types and Variables](Data-Types-and-Variables).

```okayscript run
module main

char Shift(char c, u32 by) {
    u32 code = c as u32
    if (code >= 65 && code <= 90) {
        return (65 + (code - 65 + by) % 26) as char
    }
    if (code >= 97 && code <= 122) {
        return (97 + (code - 97 + by) % 26) as char
    }
    return c
}

String Encode(str text, u32 by) {
    String out = String("")
    foreach (c in text) {
        out.Push(Shift(c, by))
    }
    return out
}

void main() {
    str message = "Hello, Wörld! Zebra crossing."
    String secret = Encode(message, 3)
    print(secret.AsStr())
    String back = Encode(secret.AsStr(), 23)
    print(back.AsStr())
    print(back.AsStr() == message)
    print(message.length)
}
```

```output
Khoor, Zöuog! Cheud furvvlqj.
Hello, Wörld! Zebra crossing.
true
30
```

## 5. Parsing CSV lines with typed errors

Each line is `name,score`. A line that is wrong gives an error value (`throws`), which the caller handles per line
with `try { } catch`, so one bad line does not stop the rest. Uses `ParseF64`, `str` ranges and `match` on the error.
See [Functions and Control Flow](Functions-and-Control-Flow).

```okayscript run
module main

enum CsvError {
    MissingComma(i32 line),
    BadNumber(i32 line),
    EmptyName(i32 line),
}

struct Row {
    str name
    f64 score
}

Row ParseLine(str line, i32 number) throws CsvError {
    i64 comma = line.find(",")
    if (comma < 0) {
        throw CsvError.MissingComma(number)
    }
    u64 at = comma as u64
    if (at == 0) {
        throw CsvError.EmptyName(number)
    }
    f64 score = 0.0
    if (!ParseF64(line[at + 1..], ref score)) {
        throw CsvError.BadNumber(number)
    }
    return Row { name = line[..at], score = score }
}

void main() {
    str[6] lines = ["ann,91.5", "bob,78", "cy;88", ",70", "dee,ninety", "eve,100"]
    f64 total = 0.0
    i32 good = 0
    foreach (i, line in lines) {
        i32 number = (i + 1) as i32
        try {
            Row r = try ParseLine(line, number)
            total += r.score
            good++
            print(r.name)
        } catch (CsvError e) {
            match (e) {
                MissingComma(n) => print("line has no comma:")
                BadNumber(n) => print("line has a bad number:")
                EmptyName(n) => print("line has no name:")
            }
            print(number)
        }
    }
    print(good)
    print(total / (good as f64))
}
```

```output
ann
bob
line has no comma:
3
line has no name:
4
line has a bad number:
5
eve
3
89.83333333333333
```

## 6. A reverse-Polish calculator

A stack (`List<f64>`) and an error enum. Tokens are separated by spaces; `+ - * /` pop two numbers and push the result.
Every way it can fail is a case of `CalcError`, and `Eval(...) catch` gives a fallback value.

```okayscript run
module main

enum CalcError {
    StackEmpty,
    DivideByZero,
    BadToken,
    LeftOver,
}

f64 Pop(ref List<f64> stack) throws CalcError {
    if (stack.Length() == 0) {
        throw CalcError.StackEmpty
    }
    return stack.Pop()
}

f64 Apply(u8 op, f64 a, f64 b) throws CalcError {
    switch (op) {
        case 43: return a + b
        case 45: return a - b
        case 42: return a * b
        default: {
            if (b == 0.0) {
                throw CalcError.DivideByZero
            }
            return a / b
        }
    }
}

f64 Eval(str text) throws CalcError {
    List<f64> stack = List<f64>()
    u64 start = 0
    for (u64 i = 0; i <= text.length; i++) {
        if (i < text.length && text[i] != 32) {
            continue
        }
        if (i > start) {
            str tok = text[start..i]
            f64 n = 0.0
            if (tok.length == 1 && (tok[0] == 43 || tok[0] == 45 || tok[0] == 42 || tok[0] == 47)) {
                f64 b = try Pop(ref stack)
                f64 a = try Pop(ref stack)
                stack.Push(try Apply(tok[0], a, b))
            } else if (ParseF64(tok, ref n)) {
                stack.Push(n)
            } else {
                throw CalcError.BadToken
            }
        }
        start = i + 1
    }
    f64 result = try Pop(ref stack)
    if (stack.Length() != 0) {
        throw CalcError.LeftOver
    }
    return result
}

str Describe(str text) {
    try {
        try Eval(text)
        return "ok"
    } catch (CalcError e) {
        match (e) {
            StackEmpty => return "not enough numbers"
            DivideByZero => return "division by zero"
            BadToken => return "unknown word"
            LeftOver => return "numbers left over"
        }
    }
}

void main() {
    print(Eval("3 4 + 2 *") catch -1.0)
    print(Eval("5 1 2 + 4 * + 3 -") catch -1.0)
    print(Eval("2 0.5 /") catch -1.0)
    print(Describe("1 +"))
    print(Describe("1 0 /"))
    print(Describe("1 x +"))
    print(Describe("1 2"))
    print(Describe("10 2 /"))
}
```

```output
14.0
14.0
4.0
not enough numbers
division by zero
unknown word
numbers left over
ok
```

## 7. An expression parser and evaluator

A tokenizer and a recursive-descent parser that build a tree (an enum with data, children in `Box`es), then evaluate
it with `match`. Shows owned values moving into enum cases, `ref` parameters for the position, and recursion. See
[Structures and Objects](Structures-and-Objects#enums-with-data) and [Memory Management](Memory-Management#box).

```okayscript run
module main

enum Token {
    Number(i64 value),
    Op(u8 symbol),
    Open,
    Close,
}

enum Expr {
    Num(i64 value),
    Bin(u8 op, Box<Expr> left, Box<Expr> right),
}

List<Token> Tokenize(str s) {
    List<Token> out = List<Token>()
    u64 i = 0
    while (i < s.length) {
        u8 b = s[i]
        if (b >= 48 && b <= 57) {
            i64 v = 0
            while (i < s.length && s[i] >= 48 && s[i] <= 57) {
                v = v * 10 + ((s[i] - 48) as i64)
                i++
            }
            out.Push(Token.Number(v))
            continue
        }
        if (b == 40) {
            out.Push(Token.Open)
        } else if (b == 41) {
            out.Push(Token.Close)
        } else if (b != 32) {
            out.Push(Token.Op(b))
        }
        i++
    }
    return out
}

i32 Precedence(u8 op) {
    if (op == 42 || op == 47) {
        return 2
    }
    return 1
}

Expr Primary(List<Token> toks, ref u64 at) {
    match (toks[at]) {
        Number(v) => {
            at++
            return Expr.Num(v)
        }
        Open => {
            at++
            Expr inner = Parse(toks, ref at, 1)
            at++                                   // the Close
            return inner
        }
        _ => return Expr.Num(0)
    }
}

Expr Parse(List<Token> toks, ref u64 at, i32 minPrec) {
    Expr left = Primary(toks, ref at)
    while (at < toks.Length()) {
        u8 op = 0
        match (toks[at]) {
            Op(s) => op = s
            _ => return left
        }
        if (Precedence(op) < minPrec) {
            return left
        }
        at++
        Expr right = Parse(toks, ref at, Precedence(op) + 1)
        left = Expr.Bin(op, Box<Expr>(left), Box<Expr>(right))
    }
    return left
}

i64 Eval(Expr e) {
    match (e) {
        Num(v) => return v
        Bin(op, l, r) => {
            i64 a = Eval(l.Get())
            i64 b = Eval(r.Get())
            if (op == 43) return a + b
            if (op == 45) return a - b
            if (op == 42) return a * b
            return a / b
        }
    }
}

i64 Calc(str s) {
    List<Token> toks = Tokenize(s)
    u64 at = 0
    Expr tree = Parse(toks, ref at, 1)
    return Eval(tree)
}

void main() {
    print(Calc("1 + 2 * 3"))
    print(Calc("(1 + 2) * 3"))
    print(Calc("100 / 7 - 2 * (3 - 10)"))
    print(Calc("2 * 3 * 4 - 20 / 5 / 2"))
    print(LiveBlocks())
}
```

```output
7
9
28
22
0
```

## 8. Generic binary search and sort

Generic functions with type inference and slices: one `Search<T>` for numbers and for chars, and a generic insertion
sort on a slice of an array. See [Structures and Objects](Structures-and-Objects#generics).

```okayscript run
module main

void InsertionSort<T>(T[] items) {
    for (u64 i = 1; i < items.length; i++) {
        T v = items[i]
        u64 j = i
        while (j > 0 && items[j - 1] > v) {
            items[j] = items[j - 1]
            j--
        }
        items[j] = v
    }
}

i64 Search<T>(T[] sorted, T want) {
    u64 lo = 0
    u64 hi = sorted.length
    while (lo < hi) {
        u64 mid = lo + (hi - lo) / 2
        if (sorted[mid] < want) {
            lo = mid + 1
        } else {
            hi = mid
        }
    }
    if (lo < sorted.length && sorted[lo] == want) {
        return lo as i64
    }
    return -1
}

void main() {
    i32[8] nums = [42, 7, 19, -3, 88, 7, 0, 23]
    InsertionSort(nums)
    foreach (n in nums) {
        print(n)
    }
    print(Search(nums, 23))
    print(Search(nums, 5))
    char[5] letters = ['q', 'a', 'z', 'm', 'c']
    InsertionSort(letters)
    print(Search(letters, 'm'))
    print(letters[0])
    f64[3] values = [2.5, -1.0, 0.25]
    InsertionSort(values[1..])
    print(values[1])
}
```

```output
-3
0
7
7
19
23
42
88
5
-1
2
a
-1.0
```

## 9. 2D vectors with operators

A value struct with operator methods (`+`, `-`, `*`, unary `-`, `==`) used for a small physics step: a ball falling
under gravity and bouncing off the floor. See [Structures and Objects](Structures-and-Objects#operators).

```okayscript run
module main
import std.math

struct Vec2 {
    f64 x
    f64 y
    Vec2 Plus(this, Vec2 o) { return Vec2 { x = x + o.x, y = y + o.y } }
    Vec2 Minus(this, Vec2 o) { return Vec2 { x = x - o.x, y = y - o.y } }
    Vec2 Times(this, f64 s) { return Vec2 { x = x * s, y = y * s } }
    Vec2 Negate(this) { return Vec2 { x = -x, y = -y } }
    bool Equals(this, Vec2 o) { return x == o.x && y == o.y }
    f64 Length(this) { return math.Sqrt(x * x + y * y) }
}

struct Ball {
    Vec2 pos
    Vec2 vel
}

void Step(ref Ball b, f64 dt) {
    Vec2 gravity = Vec2 { x = 0.0, y = -9.8 }
    b.vel += gravity * dt
    b.pos += b.vel * dt
    if (b.pos.y < 0.0) {
        b.pos.y = -b.pos.y
        b.vel.y = -b.vel.y * 0.5          // loses half its speed in the bounce
    }
}

void main() {
    Ball b = Ball { pos = Vec2 { x = 0.0, y = 10.0 }, vel = Vec2 { x = 2.0, y = 0.0 } }
    i32 bounces = 0
    f64 lastVy = 0.0
    for (i32 i = 0; i < 400; i++) {
        Step(ref b, 0.01)
        if (lastVy < 0.0 && b.vel.y > 0.0) {
            bounces++
        }
        lastVy = b.vel.y
    }
    print(bounces)
    print(math.Round(b.pos.x * 100.0) / 100.0)
    print(b.pos.y > 0.0)
    Vec2 a = Vec2 { x = 3.0, y = 4.0 }
    print(a.Length())
    print(-a == Vec2 { x = -3.0, y = -4.0 })
    print((a - a).Length())
}
```

```output
4
8.0
true
5.0
true
0.0
```

## 10. Conway's Game of Life

A grid in a fixed array inside a struct, copied whole for each generation (arrays are values), and `ref` to change it.
A glider moves one cell down and to the right every 4 generations.

```okayscript run
module main

const W = 8
const H = 8

struct Grid {
    bool[64] cells

    bool Get(this, i32 x, i32 y) {
        i32 cx = (x + W) % W
        i32 cy = (y + H) % H
        return cells[cy * W + cx]
    }
    void Set(ref this, i32 x, i32 y, bool v) {
        cells[y * W + x] = v
    }
}

Grid Next(Grid g) {
    Grid out = g
    for (i32 y = 0; y < H; y++) {
        for (i32 x = 0; x < W; x++) {
            i32 n = 0
            for (i32 dy = -1; dy <= 1; dy++) {
                for (i32 dx = -1; dx <= 1; dx++) {
                    if ((dx != 0 || dy != 0) && g.Get(x + dx, y + dy)) {
                        n++
                    }
                }
            }
            bool alive = g.Get(x, y)
            out.Set(x, y, n == 3 || (alive && n == 2))
        }
    }
    return out
}

void Show(Grid g) {
    for (i32 y = 0; y < 5; y++) {
        String row = String("")
        for (i32 x = 0; x < 6; x++) {
            if (g.Get(x, y)) {
                row.Push('#')
            } else {
                row.Push('.')
            }
        }
        print(row.AsStr())
    }
}

void main() {
    Grid g = Grid()
    g.Set(1, 0, true)
    g.Set(2, 1, true)
    g.Set(0, 2, true)
    g.Set(1, 2, true)
    g.Set(2, 2, true)
    Show(g)
    print("")
    for (i32 i = 0; i < 4; i++) {
        g = Next(g)
    }
    Show(g)
}
```

```output
.#....
..#...
###...
......
......

......
..#...
...#..
.###..
......
```

## 11. Shapes through an interface

A `List` of interface values holding different structs, dynamic dispatch, `is` to find one kind, and a generic
function with a constraint for static dispatch. See [Structures and Objects](Structures-and-Objects#interfaces).

```okayscript run
module main
import std.math

interface Shape {
    f64 Area(this)
    str Name(this)
}

struct Circle : Shape {
    f64 r
    f64 Area(this) { return math.PI * r * r }
    str Name(this) { return "circle" }
}

struct Rect : Shape {
    f64 w
    f64 h
    f64 Area(this) { return w * h }
    str Name(this) { return "rect" }
}

struct Triangle : Shape {
    f64 base
    f64 height
    f64 Area(this) { return base * height / 2.0 }
    str Name(this) { return "triangle" }
}

f64 Twice<T: Shape>(T s) {
    return s.Area() * 2.0
}

void main() {
    List<Shape> shapes = List<Shape>()
    shapes.Push(Circle { r = 1.0 })
    shapes.Push(Rect { w = 2.0, h = 3.0 })
    shapes.Push(Triangle { base = 4.0, height = 5.0 })
    shapes.Push(Rect { w = 1.5, h = 1.5 })
    f64 total = 0.0
    i32 rects = 0
    u64 biggest = 0
    for (u64 i = 0; i < shapes.Length(); i++) {
        total += shapes[i].Area()
        if (shapes[i] is Rect) {
            rects++
        }
        if (shapes[i].Area() > shapes[biggest].Area()) {
            biggest = i
        }
    }
    print(math.Round(total * 1000.0) / 1000.0)
    print(rects)
    print(shapes[biggest].Name())
    print(Twice(Rect { w = 1.0, h = 4.0 }))
}
```

```output
21.392
2
triangle
8.0
```

## 12. A file log with std.fs

Makes a folder, appends lines to a log file, reads it back and counts lines, writes a summary file, lists the folder
(sorted), and removes everything. Each file operation can fail with `os.IoError`; this program passes every error up
with `try` to one `catch` in `main`. It works inside the folder named by the environment variable `OKAY_TEST_DIR`
when it is set (the wiki checker sets it), else in the current folder. See
[Standard Library Reference](Standard-Library-Reference#stdfs).

```okayscript run
module main
import std.os
import std.fs

void Log(str path, str message, i64 n) throws os.IoError {
    String line = String(message)
    line.Append(" #")
    line.AppendI64(n)
    line.Push('\n')
    try fs.Append(path, line.AsStr())
}

i64 CountLines(str text) {
    i64 lines = 0
    for (u64 i = 0; i < text.length; i++) {
        if (text[i] == 10) {
            lines++
        }
    }
    return lines
}

void Run(str base) throws os.IoError {
    String dir = fs.Join(base, "logs")
    try fs.MakeDirs(dir.AsStr())
    String log = fs.Join(dir.AsStr(), "app.log")
    for (i64 i = 1; i <= 5; i++) {
        try Log(log.AsStr(), "started job", i)
    }
    try Log(log.AsStr(), "finished all", 5)
    String text = try fs.ReadAll(log.AsStr())
    print(CountLines(text.AsStr()))
    print(text.Slice(0, 14))

    String summary = String("lines: ")
    summary.AppendI64(CountLines(text.AsStr()))
    summary.Append("\nbytes: ")
    summary.AppendU64(text.Length())
    summary.Push('\n')
    try fs.WriteAll(fs.Join(dir.AsStr(), "summary.txt").AsStr(), summary.AsStr())

    List<String> names = try fs.ListDir(dir.AsStr())
    for (u64 i = 0; i < names.Length(); i++) {
        String path = fs.Join(dir.AsStr(), names[i].AsStr())
        fs.Info info = try fs.Stat(path.AsStr())
        String line = String(names[i].AsStr())
        line.Append(" ")
        line.AppendI64(info.size)
        print(line.AsStr())
    }
    String again = try fs.ReadAll(fs.Join(dir.AsStr(), "summary.txt").AsStr())
    os.Write(1, again.AsStr())
    try fs.RemoveAll(dir.AsStr())
    print(fs.Exists(dir.AsStr()))
    try fs.ReadAll(log.AsStr())
}

void main() {
    String base = String("")
    if (!os.Env("OKAY_TEST_DIR", ref base)) {
        base.Append(".")
    }
    try {
        try Run(base.AsStr())
    } catch (os.IoError e) {
        String msg = String("stopped: ")
        msg.Append(os.ErrorText(e))
        print(msg.AsStr())
    }
}
```

```output
6
started job #1
app.log 91
summary.txt 19
lines: 6
bytes: 91
false
stopped: no such file or folder
```

## 13. Counting primes on several threads

`thread.ParallelFor` splits 0..200,000 into 8 ranges, each on its own thread; each range counts its primes by trial
division and adds the count to an `Atomic`. Then the same with explicit `spawn` and `Join`, and a check that both agree
with one thread. See [Multithreading and Async](Multithreading-and-Async).

```okayscript run
module main
import std.thread
import std.sync

bool IsPrime(u64 n) {
    if (n < 2) {
        return false
    }
    if (n % 2 == 0) {
        return n == 2
    }
    for (u64 d = 3; d * d <= n; d += 2) {
        if (n % d == 0) {
            return false
        }
    }
    return true
}

u64 CountRange(u64 first, u64 end) {
    u64 c = 0
    for (u64 n = first; n < end; n++) {
        if (IsPrime(n)) {
            c++
        }
    }
    return c
}

struct PrimeJob {
    sync.Atomic<u64> found

    void Run(this, u64 first, u64 end) {
        found.Add(CountRange(first, end), sync.Order.Relaxed)
    }
}

void main() {
    u64 limit = 200000
    var job = sync.Shared<PrimeJob>(PrimeJob { found = sync.Atomic<u64>(0) })
    thread.ParallelFor(job.Clone(), limit, 8 as u64)
    u64 parallel = job.Get().found.Load(sync.Order.SeqCst)
    print(parallel)

    List<thread.Handle<u64>> handles = List<thread.Handle<u64>>()
    u64 step = limit / 4
    for (u64 i = 0; i < 4; i++) {
        handles.Push(spawn CountRange(i * step, (i + 1) * step))
    }
    u64 total = 0
    while (handles.Length() > 0) {
        total += handles.Pop().Join()
    }
    print(total)
    print(total == CountRange(0, limit))
}
```

```output
17984
17984
true
```

## 14. A scene graph of classes

Class objects that share children, `weak` parent links (so the tree has no cycles of strong references), walking the
tree, moving a node to a new parent, removing a subtree, and `mem.LiveObjects()` to show every object was cleaned up.
See [Memory Management](Memory-Management#classes-shared-objects-with-reference-counts).

```okayscript run
module main
import std.mem

class Node {
    str name
    weak Node parent
    List<Node> children

    void Init(ref this, str n) {
        name = n
    }
    void Add(Node child) {
        Detach(child)
        children.Push(child)
        child.parent = this
    }
}

void Detach(Node child) {
    match (child.parent) {
        Has(p) => {
            for (u64 i = 0; i < p.children.Length(); i++) {
                if (p.children[i] == child) {
                    p.children.RemoveAt(i)
                    break
                }
            }
        }
        None => {}
    }
    child.parent = Optional<Node>.None
}

i64 Count(Node n) {
    i64 c = 1
    for (u64 i = 0; i < n.children.Length(); i++) {
        c += Count(n.children[i])
    }
    return c
}

void PrintTree(Node n, i32 depth) {
    String line = String("")
    for (i32 i = 0; i < depth; i++) {
        line.Append("  ")
    }
    line.Append(n.name)
    print(line.AsStr())
    for (u64 i = 0; i < n.children.Length(); i++) {
        PrintTree(n.children[i], depth + 1)
    }
}

str PathOf(Node n) {
    match (n.parent) {
        Has(p) => return p.name
        None => return "(root)"
    }
}

void Build() {
    Node world = Node("world")
    Node house = Node("house")
    Node tree = Node("tree")
    Node door = Node("door")
    Node lamp = Node("lamp")
    world.Add(house)
    world.Add(tree)
    house.Add(door)
    house.Add(lamp)
    PrintTree(world, 0)
    print(Count(world))
    tree.Add(lamp)                 // move the lamp from the house to the tree
    print(PathOf(lamp))
    PrintTree(world, 0)
    Detach(house)                  // the house and its door leave the world
    print(Count(world))
    print(mem.LiveObjects())       // still 5: the local variables hold them
}

void main() {
    Build()
    print(mem.LiveObjects())
    print(mem.LiveBlocks())
}
```

```output
world
  house
    door
    lamp
  tree
5
tree
world
  house
    door
  tree
    lamp
3
5
0
0
```
