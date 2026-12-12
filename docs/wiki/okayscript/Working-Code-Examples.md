# Working Code Examples

Twenty-one complete OkayScript programs, from a few lines to about a hundred, after the two shortest ones. Examples
15 to 20 (2026-12-06) show the newer parts: async tasks, events, JSON, `defer`, queries and networking; example 21 is a
game script for the script VM. Each one is
a program file (no `module` line and no `main`: its top-level statements run in order, design note 65) that the wiki
checker compiles with `okayscript build` and runs; the output shown under it is what it printed. Copy one into a file
(for example `example.okay`) and run it with `okayscript run example.okay`, or build it with `okayscript build
example.okay -o example` and run `./example`. Every program works on linux-x64, linux-arm64 and windows-x64 (build
for another target with `--target`): when this page was written (2026-12-04; examples 15 to 20 on 2026-12-06), each
was also built for linux-arm64 and
run in the project's ARM64 simulator, and built for windows-x64 and run with the Linux stand-ins of the Windows
functions, and gave the same output. Real ARM64 and Windows machines were not used.

Each program says which parts of the language it uses, with links to the pages that explain them, and whether it works
only in compiled programs or also in game scripts ([Scripts and Programs](Scripts-and-Programs)).

## The shortest programs

A program needs nothing around its statements. This is a whole program:

```okayscript run
print("Hello World")
```

```output
Hello World
```

And a function with code after it:

```okayscript run
function Add(int a, int b) -> int {
    return a + b
}
int result = Add(10, 20)
print(result)
```

```output
30
```

The same program written the older way, as a module file with `function main()`, still works and compiles to the same
machine code:

```okayscript run
module add

function Add(int a, int b) -> int {
    return a + b
}

function main() {
    int result = Add(10, 20)
    print(result)
}
```

```output
30
```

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
12. [A file log with okay.fs](#12-a-file-log-with-okayfs)
13. [Counting primes on several threads](#13-counting-primes-on-several-threads)
14. [A scene graph of classes](#14-a-scene-graph-of-classes)
15. [Loading assets in the background with async tasks](#15-loading-assets-in-the-background-with-async-tasks)
16. [A score counter with events](#16-a-score-counter-with-events)
17. [Saving and loading a game with okay.json](#17-saving-and-loading-a-game-with-okayjson)
18. [Cleaning up with defer](#18-cleaning-up-with-defer)
19. [A sales report with queries and interpolation](#19-a-sales-report-with-queries-and-interpolation)
20. [A request and reply protocol over TCP](#20-a-request-and-reply-protocol-over-tcp)
21. [A game script: waves of enemies](#21-a-game-script-waves-of-enemies)

## 1. FizzBuzz

Loops, `if`/`else`, `%`, `print`. See [Functions and Control Flow](Functions-and-Control-Flow).

```okayscript run
for (int i = 1; i <= 15; i++) {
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

A `List<bool>` of 100,000 entries, nested loops, a `string` built from numbers. See
[Arrays and Collections](Arrays-and-Collections#list).

```okayscript run
function Sieve(unsigned long limit) -> List<bool> {
    List<bool> composite = List<bool>()
    composite.Reserve(limit + 1)
    for (unsigned long i = 0; i <= limit; i++) {
        composite.Push(false)
    }
    for (unsigned long p = 2; p * p <= limit; p++) {
        if (!composite[p]) {
            for (unsigned long m = p * p; m <= limit; m += p) {
                composite[m] = true
            }
        }
    }
    return composite
}

unsigned long limit = 100000
List<bool> composite = Sieve(limit)
unsigned long count = 0
unsigned long last = 0
string first = string("")
for (unsigned long n = 2; n <= limit; n++) {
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
```

```output
2 3 5 7 11 13 17 19 23 29 
9592
99991
```

## 3. Word frequencies

Text processing: splitting a `string_view` into words by bytes, lower-casing ASCII letters, counting with a `Map<string, long>`,
then sorting the entries with `SortBy` (by count, then alphabetically). See
[Arrays and Collections](Arrays-and-Collections#map).

```okayscript run
struct Entry {
    public string word
    public long count
}

function IsLetter(unsigned char b) -> bool {
    return (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || b == 39
}

function Lower(unsigned char b) -> unsigned char {
    if (b >= 65 && b <= 90) {
        return b + 32
    }
    return b
}

function Before(Entry a, Entry b) -> bool {
    if (a.count != b.count) {
        return a.count > b.count
    }
    string_view x = a.word.AsStr()
    string_view y = b.word.AsStr()
    unsigned long n = x.length
    if (y.length < n) {
        n = y.length
    }
    for (unsigned long i = 0; i < n; i++) {
        if (x[i] != y[i]) {
            return x[i] < y[i]
        }
    }
    return x.length < y.length
}

string_view text = "The quick brown fox jumps over the lazy dog. The dog sleeps; the fox runs. A fox is quick!"
Map<string, long> counts = Map<string, long>()
string word = string("")
for (unsigned long i = 0; i <= text.length; i++) {
    if (i < text.length && IsLetter(text[i])) {
        word.PushByte(Lower(text[i]))
    } else if (word.Length() > 0) {
        if (counts.Has(word)) {
            counts[word] += 1
        } else {
            counts.Set(string(word.AsStr()), 1)
        }
        word.Clear()
    }
}
List<Entry> entries = List<Entry>()
for (unsigned long s = 0; s < counts.Slots(); s++) {
    if (counts.Filled(s)) {
        entries.Push(Entry { word = string(counts.KeyAt(s).AsStr()), count = counts.ValueAt(s) })
    }
}
entries.SortBy(Before)
print(entries.Length())
for (unsigned long i = 0; i < 5; i++) {
    string line = string(entries[i].word.AsStr())
    line.Append(": ")
    line.AppendI64(entries[i].count)
    print(line.AsStr())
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

`char` values, `foreach` over the characters of a `string_view`, conversions between `char` and `unsigned int`, building a `string`
with `Push`. Letters outside A-Z and a-z (like `é`) are kept as they are. See
[Data Types and Variables](Data-Types-and-Variables).

```okayscript run
function Shift(char c, unsigned int by) -> char {
    unsigned int code = c as unsigned int
    if (code >= 65 && code <= 90) {
        return (65 + (code - 65 + by) % 26) as char
    }
    if (code >= 97 && code <= 122) {
        return (97 + (code - 97 + by) % 26) as char
    }
    return c
}

function Encode(string_view text, unsigned int by) -> string {
    string out = string("")
    foreach (c in text) {
        out.Push(Shift(c, by))
    }
    return out
}

string_view message = "Hello, Wörld! Zebra crossing."
string secret = Encode(message, 3)
print(secret.AsStr())
string back = Encode(secret.AsStr(), 23)
print(back.AsStr())
print(back.AsStr() == message)
print(message.length)
```

```output
Khoor, Zöuog! Cheud furvvlqj.
Hello, Wörld! Zebra crossing.
true
30
```

## 5. Parsing CSV lines with typed errors

Each line is `name,score`. A line that is wrong gives an error value (`throws`), which the caller handles per line
with `try { } catch`, so one bad line does not stop the rest. Uses `ParseF64`, `string_view` ranges and `match` on the error.
See [Functions and Control Flow](Functions-and-Control-Flow).

```okayscript run
enum CsvError {
    MissingComma(int line),
    BadNumber(int line),
    EmptyName(int line),
}

struct Row {
    public string_view name
    public double score
}

function ParseLine(string_view line, int number) -> Row throws CsvError {
    long comma = line.Find(",")
    if (comma < 0) {
        throw CsvError.MissingComma(number)
    }
    unsigned long at = comma as unsigned long
    if (at == 0) {
        throw CsvError.EmptyName(number)
    }
    double score = 0.0
    if (!ParseF64(line[at + 1..], ref score)) {
        throw CsvError.BadNumber(number)
    }
    return Row { name = line[..at], score = score }
}

string_view[6] lines = ["ann,91.5", "bob,78", "cy;88", ",70", "dee,ninety", "eve,100"]
double total = 0.0
int good = 0
foreach (i, line in lines) {
    int number = (i + 1) as int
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
print(total / (good as double))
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

A stack (`List<double>`) and an error enum. Tokens are separated by spaces; `+ - * /` pop two numbers and push the result.
Every way it can fail is a case of `CalcError`, and `Eval(...) catch` gives a fallback value.

```okayscript run
enum CalcError {
    StackEmpty,
    DivideByZero,
    BadToken,
    LeftOver,
}

function Pop(ref List<double> stack) -> double throws CalcError {
    if (stack.Length() == 0) {
        throw CalcError.StackEmpty
    }
    return stack.Pop()
}

function Apply(unsigned char op, double a, double b) -> double throws CalcError {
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

function Eval(string_view text) -> double throws CalcError {
    List<double> stack = List<double>()
    unsigned long start = 0
    for (unsigned long i = 0; i <= text.length; i++) {
        if (i < text.length && text[i] != 32) {
            continue
        }
        if (i > start) {
            string_view tok = text[start..i]
            double n = 0.0
            if (tok.length == 1 && (tok[0] == 43 || tok[0] == 45 || tok[0] == 42 || tok[0] == 47)) {
                double b = try Pop(ref stack)
                double a = try Pop(ref stack)
                stack.Push(try Apply(tok[0], a, b))
            } else if (ParseF64(tok, ref n)) {
                stack.Push(n)
            } else {
                throw CalcError.BadToken
            }
        }
        start = i + 1
    }
    double result = try Pop(ref stack)
    if (stack.Length() != 0) {
        throw CalcError.LeftOver
    }
    return result
}

function Describe(string_view text) -> string_view {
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

print(Eval("3 4 + 2 *") catch -1.0)
print(Eval("5 1 2 + 4 * + 3 -") catch -1.0)
print(Eval("2 0.5 /") catch -1.0)
print(Describe("1 +"))
print(Describe("1 0 /"))
print(Describe("1 x +"))
print(Describe("1 2"))
print(Describe("10 2 /"))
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
enum Token {
    Number(long value),
    Op(unsigned char symbol),
    Open,
    Close,
}

enum Expr {
    Num(long value),
    Bin(unsigned char op, Box<Expr> left, Box<Expr> right),
}

function Tokenize(string_view s) -> List<Token> {
    List<Token> out = List<Token>()
    unsigned long i = 0
    while (i < s.length) {
        unsigned char b = s[i]
        if (b >= 48 && b <= 57) {
            long v = 0
            while (i < s.length && s[i] >= 48 && s[i] <= 57) {
                v = v * 10 + ((s[i] - 48) as long)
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

function Precedence(unsigned char op) -> int {
    if (op == 42 || op == 47) {
        return 2
    }
    return 1
}

function Primary(List<Token> toks, ref unsigned long at) -> Expr {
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

function Parse(List<Token> toks, ref unsigned long at, int minPrec) -> Expr {
    Expr left = Primary(toks, ref at)
    while (at < toks.Length()) {
        unsigned char op = 0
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

function Eval(Expr e) -> long {
    match (e) {
        Num(v) => return v
        Bin(op, l, r) => {
            long a = Eval(l.Get())
            long b = Eval(r.Get())
            if (op == 43) return a + b
            if (op == 45) return a - b
            if (op == 42) return a * b
            return a / b
        }
    }
}

function Calc(string_view s) -> long {
    List<Token> toks = Tokenize(s)
    unsigned long at = 0
    Expr tree = Parse(toks, ref at, 1)
    return Eval(tree)
}

print(Calc("1 + 2 * 3"))
print(Calc("(1 + 2) * 3"))
print(Calc("100 / 7 - 2 * (3 - 10)"))
print(Calc("2 * 3 * 4 - 20 / 5 / 2"))
print(LiveBlocks())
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
function InsertionSort<T>(T[] items) {
    for (unsigned long i = 1; i < items.length; i++) {
        T v = items[i]
        unsigned long j = i
        while (j > 0 && items[j - 1] > v) {
            items[j] = items[j - 1]
            j--
        }
        items[j] = v
    }
}

function Search<T>(T[] sorted, T want) -> long {
    unsigned long lo = 0
    unsigned long hi = sorted.length
    while (lo < hi) {
        unsigned long mid = lo + (hi - lo) / 2
        if (sorted[mid] < want) {
            lo = mid + 1
        } else {
            hi = mid
        }
    }
    if (lo < sorted.length && sorted[lo] == want) {
        return lo as long
    }
    return -1
}

int[8] nums = [42, 7, 19, -3, 88, 7, 0, 23]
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
double[3] values = [2.5, -1.0, 0.25]
InsertionSort(values[1..])
print(values[1])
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
import okay.math

struct Vec2 {
    public double x
    public double y
    public function Plus(this, Vec2 o) -> Vec2 { return Vec2 { x = x + o.x, y = y + o.y } }
    public function Minus(this, Vec2 o) -> Vec2 { return Vec2 { x = x - o.x, y = y - o.y } }
    public function Times(this, double s) -> Vec2 { return Vec2 { x = x * s, y = y * s } }
    public function Negate(this) -> Vec2 { return Vec2 { x = -x, y = -y } }
    public function Equals(this, Vec2 o) -> bool { return x == o.x && y == o.y }
    public function Length(this) -> double { return math.Sqrt(x * x + y * y) }
}

struct Ball {
    public Vec2 pos
    public Vec2 vel
}

function Step(ref Ball b, double dt) {
    Vec2 gravity = Vec2 { x = 0.0, y = -9.8 }
    b.vel += gravity * dt
    b.pos += b.vel * dt
    if (b.pos.y < 0.0) {
        b.pos.y = -b.pos.y
        b.vel.y = -b.vel.y * 0.5          // loses half its speed in the bounce
    }
}

Ball b = Ball { pos = Vec2 { x = 0.0, y = 10.0 }, vel = Vec2 { x = 2.0, y = 0.0 } }
int bounces = 0
double lastVy = 0.0
for (int i = 0; i < 400; i++) {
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
const W = 8
const H = 8

struct Grid {
    bool[64] cells

    public function Get(this, int x, int y) -> bool {
        int cx = (x + W) % W
        int cy = (y + H) % H
        return cells[cy * W + cx]
    }
    public function Set(ref this, int x, int y, bool v) {
        cells[y * W + x] = v
    }
}

function Next(Grid g) -> Grid {
    Grid out = g
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int n = 0
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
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

function Show(Grid g) {
    for (int y = 0; y < 5; y++) {
        string row = string("")
        for (int x = 0; x < 6; x++) {
            if (g.Get(x, y)) {
                row.Push('#')
            } else {
                row.Push('.')
            }
        }
        print(row.AsStr())
    }
}

Grid g = Grid()
g.Set(1, 0, true)
g.Set(2, 1, true)
g.Set(0, 2, true)
g.Set(1, 2, true)
g.Set(2, 2, true)
Show(g)
print("")
for (int i = 0; i < 4; i++) {
    g = Next(g)
}
Show(g)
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
import okay.math

interface Shape {
    function Area(this) -> double
    function Name(this) -> string_view
}

struct Circle : Shape {
    public double r
    public function Area(this) -> double { return math.PI * r * r }
    public function Name(this) -> string_view { return "circle" }
}

struct Rect : Shape {
    public double w
    public double h
    public function Area(this) -> double { return w * h }
    public function Name(this) -> string_view { return "rect" }
}

struct Triangle : Shape {
    public double base
    public double height
    public function Area(this) -> double { return base * height / 2.0 }
    public function Name(this) -> string_view { return "triangle" }
}

function Twice<T: Shape>(T s) -> double {
    return s.Area() * 2.0
}

List<Shape> shapes = List<Shape>()
shapes.Push(Circle { r = 1.0 })
shapes.Push(Rect { w = 2.0, h = 3.0 })
shapes.Push(Triangle { base = 4.0, height = 5.0 })
shapes.Push(Rect { w = 1.5, h = 1.5 })
double total = 0.0
int rects = 0
unsigned long biggest = 0
for (unsigned long i = 0; i < shapes.Length(); i++) {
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
```

```output
21.392
2
triangle
8.0
```

## 12. A file log with okay.fs

Makes a folder, appends lines to a log file, reads it back and counts lines, writes a summary file, lists the folder
(sorted), and removes everything. Each file operation can fail with `os.IoError`; this program passes every error up
with `try` to one `catch` in the top-level code. It works inside the folder named by the environment variable `OKAY_TEST_DIR`
when it is set (the wiki checker sets it), else in the current folder. See
[Standard Library Reference](Standard-Library-Reference#okayfs).

```okayscript run
import okay.os
import okay.fs

function Log(string_view path, string_view message, long n) throws os.IoError {
    string line = string(message)
    line.Append(" #")
    line.AppendI64(n)
    line.Push('\n')
    try fs.Append(path, line.AsStr())
}

function CountLines(string_view text) -> long {
    long lines = 0
    for (unsigned long i = 0; i < text.length; i++) {
        if (text[i] == 10) {
            lines++
        }
    }
    return lines
}

function Run(string_view base) throws os.IoError {
    string dir = fs.Join(base, "logs")
    try fs.MakeDirs(dir.AsStr())
    string log = fs.Join(dir.AsStr(), "app.log")
    for (long i = 1; i <= 5; i++) {
        try Log(log.AsStr(), "started job", i)
    }
    try Log(log.AsStr(), "finished all", 5)
    string text = try fs.ReadAll(log.AsStr())
    print(CountLines(text.AsStr()))
    print(text.Slice(0, 14))

    string summary = string("lines: ")
    summary.AppendI64(CountLines(text.AsStr()))
    summary.Append("\nbytes: ")
    summary.AppendU64(text.Length())
    summary.Push('\n')
    try fs.WriteAll(fs.Join(dir.AsStr(), "summary.txt").AsStr(), summary.AsStr())

    List<string> names = try fs.ListDir(dir.AsStr())
    for (unsigned long i = 0; i < names.Length(); i++) {
        string path = fs.Join(dir.AsStr(), names[i].AsStr())
        fs.Info info = try fs.Stat(path.AsStr())
        string line = string(names[i].AsStr())
        line.Append(" ")
        line.AppendI64(info.size)
        print(line.AsStr())
    }
    string again = try fs.ReadAll(fs.Join(dir.AsStr(), "summary.txt").AsStr())
    os.Write(1, again.AsStr())
    try fs.RemoveAll(dir.AsStr())
    print(fs.Exists(dir.AsStr()))
    try fs.ReadAll(log.AsStr())
}

string base = string("")
if (!os.Env("OKAY_TEST_DIR", ref base)) {
    base.Append(".")
}
try {
    try Run(base.AsStr())
} catch (os.IoError e) {
    string msg = string("stopped: ")
    msg.Append(os.ErrorText(e))
    print(msg.AsStr())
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

`thread.Each` splits 0..200,000 into 8 ranges, each on its own thread; each range counts its primes by trial
division and adds the count to an `Atomic` it reads in place. Then `thread.Gather` gives four counts back as a List,
and a check that both agree with one thread. See [Multithreading and Async](Multithreading-and-Async).

```okayscript run
import okay.thread
import okay.sync

function IsPrime(unsigned long n) -> bool {
    if (n < 2) {
        return false
    }
    if (n % 2 == 0) {
        return n == 2
    }
    for (unsigned long d = 3; d * d <= n; d += 2) {
        if (n % d == 0) {
            return false
        }
    }
    return true
}

function CountRange(unsigned long first, unsigned long end) -> unsigned long {
    unsigned long c = 0
    for (unsigned long n = first; n < end; n++) {
        if (IsPrime(n)) {
            c++
        }
    }
    return c
}

unsigned long limit = 200000
sync.Atomic<unsigned long> found = sync.Atomic<unsigned long>(0)
thread.Each(limit, 8, (first, end) => {
    found.Add(CountRange(first, end), sync.Order.Relaxed)
})
print(found.Load(sync.Order.SeqCst))

unsigned long step = limit / 4
List<unsigned long> counts = thread.Gather(4, (i) => CountRange(i * step, (i + 1) * step))
unsigned long total = counts.Total()
print(total)
print(total == CountRange(0, limit))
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
import okay.mem

class Node {
    public string name  // its own copy: a class object cannot keep a view of its caller's text (the view rule)
    public weak Node parent
    public List<Node> children

    public constructor(string_view n) {
        name = string(n)
    }
    public function Add(Node child) {
        Detach(child)
        children.Push(child)
        child.parent = this
    }
}

function Detach(Node child) {
    match (child.parent) {
        Has(p) => {
            for (unsigned long i = 0; i < p.children.Length(); i++) {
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

function Count(Node n) -> long {
    long c = 1
    for (unsigned long i = 0; i < n.children.Length(); i++) {
        c += Count(n.children[i])
    }
    return c
}

function PrintTree(Node n, int depth) {
    string line = string("")
    for (int i = 0; i < depth; i++) {
        line.Append("  ")
    }
    line.Append(n.name)
    print(line.AsStr())
    for (unsigned long i = 0; i < n.children.Length(); i++) {
        PrintTree(n.children[i], depth + 1)
    }
}

function PathOf(Node n) -> string {
    match (n.parent) {
        Has(p) => return p.name.Copy()  // a copy: a view of an object's text cannot leave the function
        None => return string("(root)")
    }
}

function Build() {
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

Build()
print(mem.LiveObjects())
print(mem.LiveBlocks())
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

## 15. Loading assets in the background with async tasks

Three "loads" start at once as async tasks; each waits a different time (`async.Delay`), and one fails with a typed
error. `LoadAll` collects them in the order they were asked for, whatever order they finish in, and turns the failed
one into a placeholder with `catch`. Three rules show up here: a task may outlive the call that started it, so its
parameters are taken with `own` (a borrowed `string` or `List` is OS2205); a `foreach` name is only lent, so the name
is copied with `string(n)` before it goes into the task; and a task is taken out of the List (`RemoveAt`) before it is
awaited, because a task cannot be awaited where it sits in a List (OS2058). Outside an async function, `.Wait()` waits
for the result. Works only in compiled programs; game scripts have their own `async` (example 20). See
[Multithreading and Async](Multithreading-and-Async#async-and-await).

```okayscript run
import okay.async

enum LoadError {
    Missing(string name),
}

struct Asset {
    public string name
    public long bytes
}

// Pretend to load a file: wait a little, then give its size, or fail for a name that does not exist.
async function Load(own string name, long waitMs) -> Asset throws LoadError {
    await async.Delay(waitMs)
    if (name.AsStr() == "missing.png") {
        throw LoadError.Missing(name)
    }
    long size = name.Length() as long * 1000
    return Asset { name = name, bytes = size }
}

// Start every load at once, then collect them in the order they were asked for.
async function LoadAll(own List<string> names) -> long {
    List<async.TaskThrows<Asset, LoadError>> tasks = List<async.TaskThrows<Asset, LoadError>>()
    long wait = 30
    foreach (n in names) {
        tasks.Push(Load(string(n), wait))
        wait -= 10
    }
    long total = 0
    while (tasks.Length() > 0) {
        var t = tasks.RemoveAt(0)           // the first one asked for comes out first
        Asset a = await t catch Asset { name = string("(failed)"), bytes = 0 }
        print($"{a.name}: {a.bytes} bytes")
        total += a.bytes
    }
    return total
}

List<string> names = List<string>()
names.Push(string("hero.png"))
names.Push(string("missing.png"))
names.Push(string("theme.ogg"))
print($"total {LoadAll(names).Wait()}")
```

```output
hero.png: 8000 bytes
(failed): 0 bytes
theme.ogg: 9000 bytes
total 17000
```

`missing.png` failed (it would have finished first, after 10 ms), and the program went on.

## 16. A score counter with events

A class raises two events: `Changed` on every change and `Milestone` when the score passes a hundred. A plain
function and two lambdas listen (a kept lambda is written `own (..) => ..`, OS2064 otherwise). The second milestone
handler unlocks an achievement and clears the event while the event is being raised: the handlers of that emit that
have already run are not affected, and nothing is called twice. `-=` removes a handler; `Count()` tells how many are
left. Works in compiled programs and, with `new` and untyped parameters, in game scripts. See
[Structures and Objects](Structures-and-Objects).

```okayscript run
// A score counter that raises events; an achievement that removes itself once it has fired.
class Score {
    long points
    public event Changed(long total)
    public event Milestone(long total)

    public function Add(ref this, long n) {
        long before = points
        points += n
        emit Changed(points)
        if (before / 100 != points / 100) {
            emit Milestone(points)
        }
    }
}

function ShowScore(long total) {
    print($"score {total}")
}

Score s = Score()
Score same = s
s.Changed += ShowScore
s.Milestone += own (total) => print($"milestone at {total}")
s.Milestone += own (total) => {
    print("first milestone: achievement unlocked")
    same.Milestone.Clear()
}
s.Add(40)
s.Add(70)
s.Add(150)
s.Changed -= ShowScore
s.Add(10)
print($"handlers left: {s.Changed.Count()} and {s.Milestone.Count()}")
```

```output
score 40
score 110
milestone at 110
first milestone: achievement unlocked
score 260
handlers left: 0 and 0
```

## 17. Saving and loading a game with okay.json

A struct that lists `json.Fields` is written to JSON and read back from its fields, with no code written by hand:
an enum by its name (`@json(names)`), a List of structs, a Map, and a field left out (`@json(skip)`). Reading checks
everything: a value of the wrong kind is an error that says the line, the column and the place in the document
(`bag[0].count`), never a crash. Compiled programs only. See
[Standard Library Reference](Standard-Library-Reference#okayjson).

```okayscript run
// Save a game's state as JSON and load it back; a damaged save is reported with its place.
import okay.json

@json(names) enum Difficulty { Easy, Normal, Hard }

struct Item : json.Fields {
    public string name
    public int count = 1
}

struct SaveGame : json.Fields {
    int version = 2
    public string player
    public Difficulty difficulty = Difficulty.Normal
    public List<Item> bag
    public Map<string, int> flags
    @json(skip) bool dirty = false
}

SaveGame g = SaveGame()
g.player = string("Ada")
g.bag.Push(Item { name = string("rope"), count = 2 })
g.bag.Push(Item { name = string("lamp") })
g.flags.Set(string("door_open"), 1)
string text = json.Write(g)
print(text)

try {
    SaveGame back = try json.Read<SaveGame>(text.AsStr())
    print($"{back.player} has {back.bag.Length()} kinds of item, {back.bag.Total((i) => i.count)} in all")
    print(back.difficulty)
    SaveGame broken = try json.Read<SaveGame>("{\"player\": \"Bo\", \"bag\": [{\"name\": \"rope\", \"count\": \"two\"}]}")
} catch (json.ReadError e) {
    print($"could not load: {json.Describe(e)}")
}
```

```output
{"version":2,"player":"Ada","difficulty":"Normal","bag":[{"name":"rope","count":2},{"name":"lamp","count":1}],"flags":{"door_open":1}}
Ada has 2 kinds of item, 3 in all
Normal
could not load: line 1, column 52, at bag[0].count: expected a number, found a string
```

## 18. Cleaning up with defer

`defer` runs a statement when its block ends, on every way out: the normal end, a `return`, or a thrown error. Several
`defer`s run the latest first. Here the "close" always happens, also when the save fails, and the "write done" line
only runs for the save that got past the size check (a `defer` counts only once its line has been reached). Compiled
programs only. See [Memory Management](Memory-Management).

```okayscript run
// defer runs a statement when its block ends, on every way out: the end, a return, a thrown error.
enum SaveError {
    DiskFull(long needed),
}

struct Slot {
    public long id
}

function Save(Slot slot, long size) -> long throws SaveError {
    print($"open slot {slot.id}")
    defer print($"close slot {slot.id}")
    if (size > 100) {
        throw SaveError.DiskFull(size)
    }
    defer print("write done")
    print($"write {size} bytes")
    return size
}

long a = Save(Slot { id = 1 }, 40) catch 0
print($"saved {a}")
long b = Save(Slot { id = 2 }, 500) catch -1
print($"saved {b}")
```

```output
open slot 1
write 40 bytes
write done
close slot 1
saved 40
open slot 2
close slot 2
saved -1
```

## 19. A sales report with queries and interpolation

A List of structs, asked questions with queries: `Total`, `CountOf`, `Keep`, `LargestBy`, `SortedBy`. Each query is
compiled into the plain loop you would write by hand, so it costs nothing extra. `$"..."` puts values into text;
`{x:02}` pads with zeros and `{x:8}` to a width of 8 (right-aligned). `?? sales[0]` gives a value when the list could
be empty. Compiled programs only (game scripts have `map`, `filter` and `reduce` on lists). See
[Arrays and Collections](Arrays-and-Collections) and [Language Reference](Language-Reference#interpolated-strings).

```okayscript run
// A sales report: a List of structs, queries compiled into loops, interpolation with widths.
struct Sale {
    public string_view region
    public string_view item
    public long units
    public long cents
}

List<Sale> sales = List<Sale>()
sales.Push(Sale { region = "north", item = "lamp", units = 3, cents = 1999 })
sales.Push(Sale { region = "south", item = "desk", units = 1, cents = 15000 })
sales.Push(Sale { region = "north", item = "desk", units = 2, cents = 15000 })
sales.Push(Sale { region = "east", item = "lamp", units = 7, cents = 1999 })
sales.Push(Sale { region = "south", item = "chair", units = 4, cents = 4500 })

long revenue = sales.Total((s) => s.units * s.cents)
print($"revenue: {revenue / 100}.{revenue % 100:02}")
print($"big orders: {sales.CountOf((s) => s.units * s.cents >= 20000)}")
print($"lamps sold: {sales.Keep((s) => s.item == "lamp").Total((s) => s.units)}")
var best = sales.LargestBy((s) => s.units * s.cents) ?? sales[0]
print($"best sale: {best.units} x {best.item} in {best.region}")
foreach (s in sales.SortedBy((s) => s.units)) {
    print($"{s.item:8}|{s.units:3}")
}
```

```output
revenue: 829.90
big orders: 1
lamps sold: 10
best sale: 2 x desk in north
    desk|  1
    desk|  2
    lamp|  3
   chair|  4
    lamp|  7
```

## 20. A request and reply protocol over TCP

A server and a client on this machine (`127.0.0.1`, a port the system picks), both in one thread: the system keeps
what one end writes in its buffers until the other end reads it. The client sends three commands and closes its
sending side (`ShutdownWrite`), so the server's `Read` gives 0 at the end; the server answers each line, and the
client reads until the server closes too. Nothing leaves the machine. A real server serving many clients uses a
`net.Poller` (example `examples/okayscript_net/net_echo.okay`). Compiled programs only; game scripts have no network.
See [Standard Library Reference](Standard-Library-Reference#okaynet).

```okayscript run
// A tiny line protocol over TCP on this machine (127.0.0.1): the client sends commands, the server answers each one.
// One thread plays both ends: the system keeps what was written in its buffers until the other end reads it.
import okay.net

function Answer(string_view line) -> string {
    string reply = string("")
    if (line.StartsWith("ADD ")) {
        long sum = 0
        foreach (w in line[4..].Split(" ")) {
            sum += w.ParseLong() catch 0
        }
        reply.Append($"= {sum}\n")
    } else if (line.StartsWith("UPPER ")) {
        reply.Append($"{line[6..].ToUpper()}\n")
    } else {
        reply.Append($"? {line}\n")
    }
    return reply
}

try {
    net.TcpListener server = try net.Listen(net.Loopback4(0))
    net.TcpStream client = try net.Connect(try server.LocalAddress())
    net.TcpStream conn = try server.Accept()

    try client.Write("ADD 1 2 39\nUPPER hello\nPING\n")
    try client.ShutdownWrite()          // no more requests: the server's Read gives 0 at the end

    string requests = string("")
    while (try conn.Read(ref requests, 4096) > 0) {
    }
    foreach (line in requests.AsStr().Lines()) {
        try conn.Write(Answer(line).AsStr())
    }
    try conn.ShutdownWrite()

    string replies = string("")
    while (try client.Read(ref replies, 4096) > 0) {
    }
    foreach (line in replies.AsStr().Lines()) {
        print(line)
    }
} catch (net.NetError e) {
    print($"network error: {net.ErrorText(e)}")
}
```

```output
= 42
HELLO
? PING
```

## 21. A game script: waves of enemies

This one is a **game script**, run on the script VM with `okayscript script waves.okay` (the wiki checker runs it
that way). Values have no declared types, objects are made with `new`, members are private unless `public`, and
`await` may stand inside an expression (`spawned += await Wave(..)`); the top level waits with `t.Wait()`, and a
function gets what it uses as a parameter (a top-level variable is the top level's own: OS2112). `delay(ms)` needs no
import. On the command line
`delay` counts real milliseconds; in the engine it counts game time, so the waves stop while the game is paused. In a
real game script, `print` becomes `Okay.log`, and `Level()` would be started from `on_start()`. See
[Scripts and Programs](Scripts-and-Programs) and [Tasks in engine scripts](Multithreading-and-Async#tasks-in-engine-scripts).

```okayscript vm
// A game script: enemies come in waves, one every few milliseconds, and an event reports each one.
class Spawner {
    public event Spawned
    public var alive = 0
    public function Spawn(kind) {
        alive += 1
        emit Spawned(kind, alive)
    }
}

var spawner = new Spawner()
spawner.Spawned += (kind, n) => print($"{kind} appears ({n} alive)")

async function Wave(spawner, name, count, gapMs) {
    for (var i = 0; i < count; i++) {
        await delay(gapMs)
        spawner.Spawn(name)
    }
    return count
}

async function Level(spawner) {
    var spawned = await Wave(spawner, "slime", 2, 1)
    spawned += await Wave(spawner, "bat", 1, 1)
    print($"level done: {spawned} enemies")
}

Level(spawner).Wait()
```

```output
slime appears (1 alive)
slime appears (2 alive)
bat appears (3 alive)
level done: 3 enemies
```
