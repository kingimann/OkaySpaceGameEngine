// okay::js (our own JavaScript engine): spec behaviours, conformance, hostile input and fuzz.
//
// Standalone (only engine/src/JavaScript/Js*.cpp), so it also builds under sanitizers:
//   g++ -std=c++17 -fsanitize=address,undefined -Iengine/include -Itests \
//       -DOKAY_SOURCE_DIR='"."' tests/test_js_core.cpp engine/src/JavaScript/Js*.cpp
// OKAY_JS_FUZZ_ITERS=20000 runs a longer fuzz. The conformance script is
// tests/javascript/conformance.js (checks written from ECMA-262, section by section).
#include "test_framework.hpp"
#include "okay/JavaScript/JavaScript.hpp"
#include <chrono>
#include <ctime>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

using namespace okay::js;

#ifndef OKAY_SOURCE_DIR
#define OKAY_SOURCE_DIR "."
#endif

namespace {

std::string FileText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

struct Options {
    bool stress = false;                 ///< collect at every safe point
    std::uint64_t budget = 50'000'000;
    std::size_t memory = 0;              ///< 0 = the default limit
};

// Everything a script printed (one line per console.log), then "ERROR: <message>" when it failed.
std::string Run(const std::string& src, Options o = {}) {
    Runtime rt;
    rt.gcStress = o.stress;
    rt.SetBudget(o.budget);
    if (o.memory) rt.memoryLimit = o.memory;
    std::string printed;
    rt.printSink = [&printed](const std::string& line) { printed += line + "\n"; };
    std::string why;
    if (!rt.Run(src, "t.js", &why)) printed += "ERROR: " + why + "\n";
    return printed;
}
std::string Run(const std::string& src, bool stress, std::uint64_t budget = 50'000'000, std::size_t memLimit = 0) {
    Options o;
    o.stress = stress;
    o.budget = budget;
    o.memory = memLimit;
    return Run(src, o);
}

// The script prints exactly `want` (lines joined with \n).
void Expect(const std::string& src, const std::string& want) {
    const std::string got = Run(src, Options{});
    const bool same = got == want + "\n";
    if (!same) std::cerr << "  script: " << src << "\n  printed: " << got << "  expected: " << want << "\n";
    CHECK(same);
}
// The script fails with an error that says `part`.
void ExpectError(const std::string& src, const std::string& part) {
    const std::string got = Run(src, Options{});
    const bool ok = got.find("ERROR: ") != std::string::npos && got.find(part) != std::string::npos;
    if (!ok) std::cerr << "  script: " << src << "\n  printed: " << got << "  expected an error saying: " << part << "\n";
    CHECK(ok);
}

void ConformanceScript(bool stress) {
    std::string src = FileText(std::string(OKAY_SOURCE_DIR) + "/tests/javascript/conformance.js");
    CHECK(!src.empty());
    Runtime rt;
    rt.gcStress = stress;
    rt.SetBudget(200'000'000);
    std::string out;
    rt.printSink = [&](const std::string& s) { out += s + "\n"; };
    std::string err;
    bool ok = rt.Run(src, "conformance.js", &err);
    if (!ok) std::cerr << "  conformance error: " << err << "\n";
    CHECK(ok);
    Value after = rt.GetGlobal("afterJobs");
    CHECK(rt.IsCallable(after));
    if (rt.IsCallable(after)) CHECK(rt.CallHost(after, Value(), {}, nullptr, &err));
    if (out.find("FAIL") != std::string::npos || out.find("failures 0") == std::string::npos) std::cerr << out;
    CHECK(out.find("FAIL") == std::string::npos);
    CHECK(out.find("conformance checks") != std::string::npos);
    CHECK(out.find("async checks done, failures 0") != std::string::npos);
}

// 13.6-13.13: precedence and associativity, 7.1 / 7.2: conversions and comparisons
void Operators() {
    Expect("console.log(1 + 2 * 3 - 4 / 2, 2 ** 3 ** 2, (-2) ** 2, 7 % -3, -7 % 3)", "5 512 4 1 -1");
    Expect("console.log(1 < 2 < 3, 3 > 2 > 1, 1 == '1', 1 === '1', null == undefined, null === undefined)",
           "true false true false true false");
    Expect("console.log(1 + '2', '3' - 1, '4' * '2', [] + [], [] + {}, true + 1, null + 1, undefined + 1)",
           "12 2 8  [object Object] 2 1 NaN");
    Expect("console.log(5 & 3 | 8 ^ 2, ~0, -1 >>> 0, 1 << 33, -16 >> 2)", "11 -1 4294967295 2 -4");
    Expect("console.log(typeof 1, typeof 'a', typeof {}, typeof null, typeof undefined, typeof (() => 1), typeof Symbol())",
           "number string object object undefined function symbol");
    Expect("let a = 0; const r = a || 'x'; const s = a ?? 'y'; const t = a && 'z'; console.log(r, s, t)", "x 0 0");
    Expect("console.log(0.1 + 0.2, 1 / 3, 100 / 3, 2 ** 53, 2 ** 53 + 1, 1e21, 1e-7, 123e-20, -0, 0 / 0)",
           "0.30000000000000004 0.3333333333333333 33.333333333333336 9007199254740992 9007199254740992 1e+21 1e-7 1.23e-18 0 NaN");
    Expect("console.log(Number.MAX_SAFE_INTEGER, Number.MIN_VALUE, Number.MAX_VALUE, Number.EPSILON)",
           "9007199254740991 5e-324 1.7976931348623157e+308 2.220446049250313e-16");
    Expect("console.log((1234.5678).toFixed(2), (0.000001234).toPrecision(2), (1e21).toFixed(2), (-1.5).toFixed(0), (255).toString(36))",
           "1234.57 0.0000012 1e+21 -2 73");
    Expect("console.log('b' > 'a', 'B' > 'a', '2' > '10', 2 > '10', [2] > 1, null >= 0, undefined == 0)",
           "true false true false true true false");
}

// 15.2 closures, 9.1 scopes, 14.7.4.4 per-iteration bindings
void Closures() {
    Expect("const f = []; for (let i = 0; i < 3; i++) f.push(() => i); console.log(f.map(g => g()).join())", "0,1,2");
    Expect("const f = []; for (var i = 0; i < 3; i++) f.push(() => i); console.log(f.map(g => g()).join())", "3,3,3");
    Expect("function mk() { let n = 0; return [() => ++n, () => n]; } const [inc, get] = mk(); inc(); inc(); console.log(get())", "2");
    Expect("let x = 'outer'; { let x = 'inner'; console.log(x); } console.log(x)", "inner\nouter");
    Expect("function f() { return typeof g; function g() {} } console.log(f())", "function");
    Expect("const a = (function () { let s = 0; for (let i = 0; i < 5; i++) { let j = i * 2; s += (() => j)(); } return s; })(); console.log(a)", "20");
    ExpectError("{ console.log(z); let z = 1; }", "ReferenceError: 'z' is used before it is initialized");
    ExpectError("const c = 1; c = 2;", "TypeError: assignment to the constant 'c'");
    ExpectError("undeclaredThing = 1;", "ReferenceError: 'undeclaredThing' is not defined");
    ExpectError("let dup = 1; let dup = 2;", "SyntaxError");
}

// 10.1 ordinary objects, prototypes, this binding (10.2.1.2 OrdinaryCallBindThis)
void Prototypes() {
    Expect("function P(x) { this.x = x; } P.prototype.get = function () { return this.x; }; const p = new P(4);"
           "console.log(p.get(), p instanceof P, Object.getPrototypeOf(p) === P.prototype, p.constructor === P)",
           "4 true true true");
    Expect("class A { constructor() { this.v = 1; } m() { return 'A' + this.v; } static s() { return 'S'; } }"
           "class B extends A { constructor() { super(); this.v = 2; } m() { return 'B' + super.m(); } }"
           "const b = new B(); console.log(b.m(), B.s(), b instanceof A, Object.keys(b).join())",
           "BA2 S true v");
    Expect("const o = { name: 'o', f() { return this.name; }, g: () => typeof this }; const h = o.f;"
           "console.log(o.f(), o.g(), h.call({name: 'c'}))", "o undefined c");
    Expect("const base = { hi() { return 'hi ' + this.n; } }; const d = Object.create(base); d.n = 'd'; console.log(d.hi(), 'hi' in d, d.hasOwnProperty('hi'))",
           "hi d true false");
    Expect("const o = {}; Object.defineProperty(o, 'x', { get() { return 7; }, enumerable: false }); console.log(o.x, Object.keys(o).length, JSON.stringify(Object.getOwnPropertyDescriptor(o, 'x')))",
           "7 0 {\"enumerable\":false,\"configurable\":false}");
    Expect("class C { #p = 1; p() { return this.#p; } } console.log(new C().p())", "1");   // #private members (15.7) work since round 2
    Expect("class Q { a = 1; b = this.a + 1; static c = 3; } const q = new Q(); console.log(q.a, q.b, Q.c)", "1 2 3");
    Expect("class V { get len() { return 3; } set len(v) { this._l = v; } } const v = new V(); v.len = 9; console.log(v.len, v._l)", "3 9");
}

// 22.1 strings, 23.1 arrays, 25.5 JSON, 24.1 Map / 24.2 Set
void Library() {
    Expect("console.log([3, 1, 10, 2].sort().join(), [3, 1, 10, 2].sort((a, b) => a - b).join(), [1, 2, 3].reverse().join())",
           "1,10,2,3 1,2,3,10 3,2,1");
    Expect("const a = [1, 2, 3, 4, 5]; console.log(a.splice(1, 2).join(), a.join(), a.slice(-2).join(), a.indexOf(4), a.includes(9))",
           "2,3 1,4,5 4,5 1 false");
    Expect("console.log([1, [2, [3]]].flat(Infinity).join(), Array.from('abc').join('-'), Array.of(1, 2).length, [..."
           "new Set([1, 1, 2])].join())", "1,2,3 a-b-c 2 1,2");
    Expect("console.log('  Abc  '.trim().toUpperCase(), 'a-b-c'.split('-').length, 'x'.padStart(3, '.'), 'ab'.repeat(2), 'hello'.at(-1))",
           "ABC 3 ..x abab o");
    Expect("console.log('aXbXc'.replaceAll('X', '_'), 'abc'.replace('b', m => m.toUpperCase()), 'abc'.indexOf('c'), 'abc'.slice(1, 2))",
           "a_b_c aBc 2 b");
    Expect("const t = JSON.stringify({a: [1, {b: 'c'}], d: null, e: undefined}); console.log(t, JSON.parse(t).a[1].b)",
           "{\"a\":[1,{\"b\":\"c\"}],\"d\":null} c");
    Expect("console.log(JSON.stringify([new Map(), 'é\\u0001'], null, 1))", "[\n {},\n \"é\\u0001\"\n]");
    Expect("const m = new Map(); m.set('a', 1).set('b', 2); m.delete('a'); console.log(m.size, [...m].join(';'), m.get('b'))",
           "1 b,2 2");
    Expect("console.log(Math.max(1, 3, 2), Math.min(), Math.round(-0.5), Math.sign(-0), Math.trunc(9.9), Math.hypot(5, 12))",
           "3 Infinity 0 0 9 13");
    Expect("console.log(parseInt('101', 2), parseInt('  12abc'), parseFloat('.5e1'), Number('0o17'), Number('12px'), isNaN('x'))",
           "5 12 5 15 NaN true");
    Expect("console.log(String(Symbol('s')), Symbol.for('a') === Symbol.for('a'), Object(1) instanceof Number)", "Symbol(s) true true");
}

// 14.15 exceptions with stack information and lines
void Exceptions() {
    Expect("try { null.f; } catch (e) { console.log(e instanceof TypeError, e.message); }", "true can not read 'f' of null");
    Expect("function a() { b(); } function b() { throw new Error('deep'); }\ntry { a(); } catch (e) { console.log(e.stack.split('\\n').slice(0, 3).join('|')); }",
           "Error: deep|  in b at t.js:1|  in a at t.js:1");
    Expect("try { throw 1; } catch (e) { console.log('c', e); } finally { console.log('f'); }", "c 1\nf");
    Expect("function f() { try { return 'a'; } finally { console.log('fin'); } } console.log(f())", "fin\na");
    Expect("function g() { for (const x of [1, 2, 3]) { try { if (x === 2) return x; } finally { console.log('f' + x); } } } console.log(g())",
           "f1\nf2\n2");
    ExpectError("\n\nfunction f() {\n  return undefined.x;\n}\nf();", "t.js:4: TypeError: can not read 'x' of undefined");
    ExpectError("let o = {}; o.method();", "TypeError: 'o.method' is undefined, not a function");
    ExpectError("throw new RangeError('out');", "t.js:1: RangeError: out");
    ExpectError("throw 'a string';", "uncaught a string");
    Expect("class E extends Error { constructor(m) { super(m); this.name = 'E'; } } try { throw new E('x'); } catch (e) { console.log(String(e), e instanceof E, e instanceof Error); }",
           "E: x true true");
}

// 27.5 generators, 27.2 promises and 27.7 async functions
void Generators() {
    Expect("function* g() { const x = yield 1; console.log('got', x); yield x * 2; } const it = g(); console.log(it.next().value); console.log(it.next(5).value); console.log(it.next().done)",
           "1\ngot 5\n10\ntrue");
    Expect("function* inner() { yield 'a'; return 'r'; } function* outer() { const v = yield* inner(); yield v; } console.log([...outer()].join())", "a,r");
    Expect("function* g() { try { yield 1; yield 2; } finally { console.log('closed'); } } for (const v of g()) { console.log(v); break; }",
           "1\nclosed");
    Expect("async function f() { console.log('a'); await null; console.log('c'); return 'd'; } f().then(console.log); console.log('b');",
           "a\nb\nc\nd");
    Expect("Promise.all([1, Promise.resolve(2), new Promise(r => r(3))]).then(v => console.log(v.join()));", "1,2,3");
    Expect("(async () => { try { await Promise.reject(new Error('no')); } catch (e) { console.log('caught', e.message); } })();", "caught no");
    Expect("const order = []; Promise.resolve().then(() => order.push(1)); queueMicrotask(() => order.push(2)); order.push(0); Promise.resolve().then(() => console.log(order.join()));",
           "0,1,2");
}

// 12 and 13-16: syntax errors carry the line and column
void SyntaxErrors() {
    Runtime rt;
    auto first = [&](const std::string& src) {
        auto e = rt.CheckSyntax(src, "s");
        return e.empty() ? SyntaxError{} : e[0];
    };
    SyntaxError e = first("let a = 1;\nlet b = = 2;");
    CHECK(e.line == 2);
    CHECK(e.column == 9);
    e = first("function f( {");
    CHECK(e.line == 1 && !e.message.empty());
    e = first("'abc");
    CHECK(e.message.find("never closed") != std::string::npos);
    e = first("x = /(re/;");
    CHECK(e.message.find("bad regular expression") != std::string::npos);
    CHECK(rt.CheckSyntax("const r = /a\\/b[/]c/gi, q = 4 / 2 / 1;", "s").empty());   // a regex and two divisions
    e = first("a ?? b || c");
    CHECK(e.message.find("??") != std::string::npos);
    e = first("-2 ** 2");
    CHECK(e.message.find("**") != std::string::npos);
    e = first("with (a) {}");
    CHECK(e.message.find("strict") != std::string::npos);
    e = first("break;");
    CHECK(e.message.find("break") != std::string::npos);
    e = first("function f(a, a) {}");
    CHECK(e.message.find("twice") != std::string::npos);
    e = first("({a = 1});");
    CHECK(e.message.find("destructuring") != std::string::npos);
    e = first("let x = 010;");
    CHECK(e.message.find("octal") != std::string::npos);
    CHECK(rt.CheckSyntax("const ok = [1, 2].map(x => x * 2);\nexport default class A { m() { return ok; } }", "s").empty());
    CHECK(rt.CheckSyntax("let a = 1, b = 2;\na\n++b", "s").empty());   // ASI: a; ++b;
    CHECK(rt.CheckSyntax("let r = a\n(b)", "s").empty());              // no ASI before '(' (a call)
}

// Constructs real web pages' scripts use (the site check's JavaScript causes), each from its ECMA-262 rule.
// 14.7.5: a for-in / for-of head's `in` exclusion ends at the head: the right side ([+In] Expression) and the
// loop body may use the `in` operator again.
void ForInHeads() {
    Expect("var o = {a: 1}, r = []; for (var k in o) if (k in o) r.push(k); console.log(r.join())", "a");
    Expect("var o = {a: 1, b: 2}, n = 0, c; for (c in n = 5, o) { if ('a' in o && c in o) n++; } console.log(n)", "7");
    Expect("const seen = []; for (const n of ['x', 'y']) if (n in {x: 1}) seen.push(n); console.log(seen.join())", "x");
    Expect("let r = 0; for (const k in {p: 1}) { const f = () => k in {p: 2}; r = f(); } console.log(r)", "true");
    Expect("for (var f = function (o) { return 'a' in o; }, i = 0; i < 1; i++) console.log(f({a: 1}))", "true");
    Expect("for (var C = class { static t = 'a' in {a: 1}; }, i = 0; i < 1; i++) console.log(C.t)", "true");
    Expect("for (var i = 0, j = ('a' in {a: 1}) ? 1 : 0; i < j; i++) console.log('in-paren', i)", "in-paren 0");
    Runtime rt;
    CHECK(!rt.CheckSyntax("for (var i = 0 in {}; ;) {}", "s").empty());   // 14.7.4: `in` is still excluded in a plain for head
}

// B.3.1 `__proto__: value` in object literals and B.2.2.1 Object.prototype.__proto__
void ProtoLiteral() {
    Expect("const b = {hi() { return 'hi'; }}; const o = {__proto__: b, x: 1}; console.log(o.hi(), Object.getPrototypeOf(o) === b, Object.keys(o).join())",
           "hi true x");
    Expect("const o = {'__proto__': null}; console.log(Object.getPrototypeOf(o), 'toString' in o)", "null false");
    Expect("const o = {__proto__: 5}; console.log(Object.getPrototypeOf(o) === Object.prototype)", "true");
    Expect("const __proto__ = 7; const o = {__proto__}; console.log(o.hasOwnProperty('__proto__'), Object.getPrototypeOf(o) === Object.prototype)",
           "true true");
    Expect("const o = {['__proto__']: 1}; console.log(Object.getPrototypeOf(o) === Object.prototype, Object.keys(o).join())",
           "true __proto__");
    Expect("const p = {a: 1}; const o = {}; o.__proto__ = p; console.log(o.a, o.__proto__ === p, ({}).__proto__ === Object.prototype)",
           "1 true true");
    ExpectError("({__proto__: 1, __proto__: 2})", "SyntaxError");
    ExpectError("const a = {}; const b = {__proto__: a}; a.__proto__ = b;", "TypeError");
}

// 21.4 Date: time values, the spec's day / year / month arithmetic, UTC and local time, parse and the strings.
void Dates() {
    Expect("const d = new Date(Date.UTC(2020, 1, 29, 13, 45, 30, 250)); console.log(d.toISOString(), d.getTime(), d.getUTCDay(), d.getUTCMonth(), d.getUTCDate())",
           "2020-02-29T13:45:30.250Z 1582983930250 6 1 29");
    Expect("console.log(new Date(0).toISOString(), new Date(-1).toISOString(), new Date(-62198755200000).toISOString())",
           "1970-01-01T00:00:00.000Z 1969-12-31T23:59:59.999Z -000001-01-01T00:00:00.000Z");
    Expect("console.log(new Date(8.64e15).toISOString(), new Date(8.64e15 + 1).getTime(), String(new Date(NaN)), new Date(253402300800000).toISOString())",
           "+275760-09-13T00:00:00.000Z NaN Invalid Date +010000-01-01T00:00:00.000Z");
    Expect("console.log(Date.UTC(99, 11, 31), Date.UTC(2000, 12, 1) === Date.UTC(2001, 0, 1), Date.UTC(2021, 0, 0) === Date.UTC(2020, 11, 31), Date.UTC(2020))",
           "946598400000 true true 1577836800000");
    Expect("console.log(Date.parse('2020-01-02'), Date.parse('2020-01-02T03:04:05.678Z'), Date.parse('2020-01-02T03:04:05+01:30'), Date.parse('+002020-01'), Date.parse('2020'))",
           "1577923200000 1577934245678 1577928845000 1577836800000 1577836800000");
    Expect("console.log(Date.parse('2021-02-30'), Date.parse('2020-13-01'), Date.parse('-000000-01-01'), Date.parse('junk'), Date.parse('2020-01-02T25:00Z'))",
           "NaN NaN NaN NaN NaN");
    Expect("console.log(Date.parse('Thu, 01 Jan 1970 00:00:00 GMT'), Date.parse('Jan 2, 2020 10:00:00 GMT+0100'), Date.parse('Wed Jan 01 2020 00:00:00 GMT+0000 (Coordinated Universal Time)'))",
           "0 1577955600000 1577836800000");
    Expect("const d = new Date(2020, 0, 15, 10, 30, 5, 7); console.log(d.getFullYear(), d.getMonth(), d.getDate(), d.getHours(), d.getMinutes(), d.getSeconds(), d.getMilliseconds(), d.getDay(),"
           "d.getTime() - Date.UTC(2020, 0, 15, 10, 30, 5, 7) === d.getTimezoneOffset() * 60000)", "2020 0 15 10 30 5 7 3 true");
    Expect("const d = new Date(2020, 0, 31); d.setMonth(1); console.log(d.getMonth(), d.getDate()); d.setDate(0); console.log(d.getMonth(), d.getDate());"
           "d.setHours(25); console.log(d.getDate(), d.getHours()); console.log(d.setFullYear(2021, 5, 6) === d.getTime(), d.getFullYear(), d.getMonth(), d.getDate())",
           "2 2\n1 29\n1 1\ntrue 2021 5 6");
    Expect("const d = new Date(NaN); console.log(d.setHours(1), d.setFullYear(2000) === new Date(2000, 0, 1).getTime(), new Date(NaN).getDay())",
           "NaN true NaN");
    Expect("const d = new Date(Date.UTC(2020, 5, 1)); d.setUTCHours(48, 30); console.log(d.toISOString(), d.setUTCMilliseconds(5), d.getUTCMilliseconds())",
           "2020-06-03T00:30:00.000Z 1591144200005 5");
    Expect("const d = new Date(2000, 0, 1); console.log(d.getYear(), new Date(d.getTime()) - d, typeof (d + 1), typeof (d - 1), d.valueOf() === +d, new Date(d).getTime() === d.getTime())",
           "100 0 string number true true");
    Expect("console.log(new Date(Date.UTC(2020, 0, 1)).toUTCString(), Date.prototype.toGMTString === Date.prototype.toUTCString)",
           "Wed, 01 Jan 2020 00:00:00 GMT true");
    Expect("const s = new Date(2020, 0, 2, 3, 4, 5).toString(); console.log(/^Thu Jan 02 2020 03:04:05 GMT[+-]\\d{4}/.test(s), Date.parse(s) === new Date(2020, 0, 2, 3, 4, 5).getTime())",
           "true true");
    Expect("console.log(JSON.stringify({d: new Date(0), n: new Date(NaN)}), new Date(0).toJSON(), Object.prototype.toString.call(new Date()))",
           "{\"d\":\"1970-01-01T00:00:00.000Z\",\"n\":null} 1970-01-01T00:00:00.000Z [object Date]");
    Expect("const t0 = Date.now(); const t1 = new Date().getTime(); console.log(typeof Date(), t1 >= t0, t0 > 1.6e12, Number.isInteger(t0))",
           "string true true true");
    Expect("class D extends Date { year() { return this.getUTCFullYear(); } } const d = new D(0); console.log(d.year(), d instanceof Date)", "1970 true");
    Expect("const d = new Date(2020, 0, 2, 15, 4, 5); console.log(d.toLocaleDateString(), d.toLocaleTimeString(), d.toLocaleString())",
           "1/2/2020 3:04:05 PM 1/2/2020, 3:04:05 PM");
    ExpectError("new Date(NaN).toISOString()", "RangeError");
    ExpectError("Date.prototype.getTime.call({})", "TypeError");
    Expect("console.log(new Date(Date.parse('2020-01-02T03:04')).getHours(), new Date('2020/03/04').getDate(), new Date('3/4/2020').getMonth(), new Date('March 7, 2021').getDate())",
           "3 4 2 7");
#ifndef _WIN32
    // the local time zone through the C runtime, with a POSIX rule (no time zone database): US Eastern with DST
    const char* oldTz = std::getenv("TZ");
    std::string saved = oldTz ? oldTz : "";
    setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
    tzset();
    Expect("const w = new Date(2021, 0, 15, 12), s = new Date(2021, 6, 15, 12); console.log(w.getTimezoneOffset(), s.getTimezoneOffset(), w.toISOString(), s.toISOString())",
           "300 240 2021-01-15T17:00:00.000Z 2021-07-15T16:00:00.000Z");
    Expect("console.log(new Date(2021, 2, 14, 3, 30).getHours(), new Date(Date.parse('2021-07-01T00:00')).toISOString(), String(new Date(Date.UTC(2021, 6, 1))))",
           "3 2021-07-01T04:00:00.000Z Wed Jun 30 2021 20:00:00 GMT-0400");
    if (oldTz) setenv("TZ", saved.c_str(), 1);
    else unsetenv("TZ");
    tzset();
#endif
}

// 19.2.6 encodeURI / encodeURIComponent / decodeURI / decodeURIComponent (UTF-8) and B.2.1 escape / unescape
void UriFunctions() {
    Expect("console.log(encodeURIComponent('a b&c=d/é€😀'), encodeURI('http://x.y/a b?q=1&r=é#h'))",
           "a%20b%26c%3Dd%2F%C3%A9%E2%82%AC%F0%9F%98%80 http://x.y/a%20b?q=1&r=%C3%A9#h");
    Expect("console.log(encodeURIComponent(\"-_.!~*'()\"), encodeURIComponent(';/?:@&=+$,#'))", "-_.!~*'() %3B%2F%3F%3A%40%26%3D%2B%24%2C%23");
    Expect("console.log(decodeURIComponent('a%20b%26%C3%A9%e2%82%ac%F0%9F%98%80'), decodeURI('%3B%2f%41%20%23'))", "a b&é€😀 %3B%2fA %23");
    Expect("const s = 'x\\u00ff\\u0800\\uffff\\ud800\\udc00'; console.log(decodeURIComponent(encodeURIComponent(s)) === s)", "true");
    ExpectError("encodeURIComponent('\\ud800')", "URIError");
    ExpectError("encodeURIComponent('\\udc00x')", "URIError");
    ExpectError("decodeURIComponent('%')", "URIError");
    ExpectError("decodeURIComponent('%zz')", "URIError");
    ExpectError("decodeURIComponent('%C0%80')", "URIError");   // overlong
    ExpectError("decodeURIComponent('%ED%A0%80')", "URIError");   // a surrogate
    ExpectError("decodeURIComponent('%F4%90%80%80')", "URIError");   // past U+10FFFF
    ExpectError("decodeURIComponent('%E2%82')", "URIError");   // cut short
    Expect("try { decodeURI('%'); } catch (e) { console.log(e instanceof URIError, e.name); }", "true URIError");
    Expect("console.log(escape('a b+é\\u0100'), unescape('%u0100%E9%zz%'))", "a%20b+%E9%u0100 \xc4\x80" "é%zz%");
}

// 24.3 WeakMap, 24.4 WeakSet, 26.1 WeakRef, 26.2 FinalizationRegistry: the API, and that the collector drops
// what only weak references hold while it keeps WeakMap values whose keys live (ephemerons).
void WeakCollections() {
    Expect("const k = {}, s = Symbol('s'), wm = new WeakMap([[k, 1]]); wm.set(s, 2); console.log(wm.get(k), wm.get(s), wm.has({}), wm.delete(k), wm.has(k), wm.get(1))",
           "1 2 false true false undefined");
    Expect("const o = {}, ws = new WeakSet([o]); console.log(ws.has(o), ws.add(o) === ws, ws.delete(o), ws.has(o), String(ws), Object.prototype.toString.call(new WeakMap()))",
           "true true true false [object WeakSet] [object WeakMap]");
    Expect("const o = {a: 1}; const r = new WeakRef(o); console.log(r.deref() === o, r.deref().a)", "true 1");
    Expect("const f = new FinalizationRegistry(() => {}); const t = {}, tok = {}; f.register(t, 'held', tok); console.log(f.unregister(tok), f.unregister(tok))",
           "true false");
    Expect("class M extends WeakMap { set(k, v) { return super.set(k, v * 2); } } const k = {}; const m = new M([[k, 2]]); console.log(m.get(k), m instanceof WeakMap)",
           "4 true");
    ExpectError("new WeakMap().set(1, 2)", "TypeError");
    ExpectError("new WeakSet().add(Symbol.for('r'))", "TypeError");
    ExpectError("WeakMap()", "TypeError");
    ExpectError("new WeakRef(1)", "TypeError");
    ExpectError("WeakMap.prototype.get.call(new Map(), {})", "TypeError");
    // weakness, with a collection between two scripts
    Runtime rt;
    std::string out, err;
    rt.printSink = [&](const std::string& line) { out += line + "\n"; };
    bool ran = rt.Run("globalThis.wm = new WeakMap(); globalThis.k1 = {};\n"
                      "{ const k2 = {name: 'k2'}; wm.set(k1, k2); wm.set(k2, {v: 42}); }\n"   // a chain: k1 -> k2 -> value
                      "{ const dead = {}, val = {}; wm.set(dead, val); globalThis.deadRef = new WeakRef(dead); globalThis.valRef = new WeakRef(val); }\n"
                      "{ const s = {}; globalThis.ws = new WeakSet([s]); globalThis.sRef = new WeakRef(s); }\n"
                      "globalThis.liveRef = new WeakRef(k1);", "w1.js", &err);
    if (!ran) std::cerr << "  weak: " << err << "\n";
    CHECK(ran);
    rt.Collect();
    ran = rt.Run("console.log(wm.get(wm.get(k1)).v, deadRef.deref(), valRef.deref(), sRef.deref(), liveRef.deref() === k1)", "w2.js", &err);
    if (!ran) std::cerr << "  weak: " << err << "\n";
    CHECK(out == "42 undefined undefined undefined true\n");
    if (out != "42 undefined undefined undefined true\n") std::cerr << "  weak printed: " << out;
    // a long ephemeron chain is marked in one pass (no quadratic rescans) and survives a collection at every safe point
    const char* chain = "const wm = new WeakMap(); const head = {}; let k = head; const keys = [];"
                        "for (let i = 0; i < 20000; i++) keys.push({i}); for (let i = keys.length - 1; i >= 0; i--) wm.set(i ? keys[i - 1] : head, keys[i]);"
                        "keys.length = 0; let n = 0; for (let x = wm.get(head); x; x = wm.get(x)) n++; console.log(n)";
    Expect(chain, "20000");
    CHECK(Run("const m = new WeakMap(); const ks = []; for (let i = 0; i < 300; i++) { const k = {i}; ks.push(k); m.set(k, {v: i}); }"
              "let s = 0; for (const k of ks) s += m.get(k).v; console.log(s)", true) == "44850\n");
}

// 13.3.11 tagged templates, 13.2.8.4 GetTemplateObject, 12.9.6 the raw strings, 22.1.2.4 String.raw
void TaggedTemplates() {
    Expect("function tag(s, ...v) { return s.join('|') + '#' + v.join(',') + '#' + s.raw.join('|'); } console.log(tag`a${1}b${'x'}c`, tag`plain`)",
           "a|b|c#1,x#a|b|c plain##plain");
    Expect("const t = s => s; const a = []; for (let i = 0; i < 2; i++) a.push(t`x${i}y`); console.log(a[0] === a[1], t`x` === t`x`, Object.isFrozen(a[0]), Object.isFrozen(a[0].raw), Object.keys(a[0]).join())",
           "true false true true 0,1");
    Expect("const t = s => [s[0], s.raw[0]]; const r = t`\\n\\u0041\\x`; console.log(r[0], r[1], String.raw`a\\nb${1 + 1}\\t` )",
           "undefined \\n\\u0041\\x a\\nb2\\t");
    Expect("const o = { n: 'o', tag(s) { return this.n + s[0]; } }; console.log(o.tag`!`, o['tag']`?`)", "o! o?");
    Expect("console.log(String.raw({raw: ['a', 'b', 'c']}, 1, 2, 3), String.raw({raw: 'xyz'}, '-', '+'), String.raw({raw: []}))", "a1b2c x-y+z ");
    Expect("function C(s) { return function D() { this.v = s[0]; }; } console.log(new C`hi`().v)", "hi");   // new (C`hi`)()
    Expect("const t = (s, ...v) => v.length; console.log(t`${1}${2}${3}`, t``)", "3 0");
    ExpectError("const f = null; f?.g`x`", "SyntaxError");
    ExpectError("`\\u{zz}`", "SyntaxError");   // a bad escape is still an error in an untagged template
    ExpectError("String.raw()", "TypeError");
}

// 6.1.6.2 the BigInt type, 12.9.3 BigInt literals, 7.1.13-7.1.15 conversions, 7.2.13-7.2.14 comparisons, 21.2 BigInt
void BigInts() {
    Expect("console.log(typeof 1n, 0x1fn, 0o17n, 0b101n, 1_000n, String(-0n), 12345678901234567890123n * 98765432109876543210n)",
           "bigint 31n 15n 5n 1000n 0 1219326311370217952249611949260778341714830n");
    Expect("console.log(2n ** 100n, (2n ** 64n) / 3n, -(2n ** 64n) / 3n, -7n % 3n, 7n % -3n, -7n / 2n)",
           "1267650600228229401496703205376n 6148914691236517205n -6148914691236517205n -1n 1n -3n");
    Expect("console.log(5n & 3n, -5n & 3n, -5n | 3n, -5n ^ 3n, ~5n, ~-1n, 1n << 70n, -1n >> 3n, -9n >> 2n, 9n >> -2n, 255n >> 4n)",
           "1n 3n -5n -8n -6n 0n 1180591620717411303424n -1n -3n 36n 15n");
    Expect("console.log(1n < 2, 2n > 1.5, 1n == 1, 1n === 1, 1n == '1', 0n == '', 10n > '9', 2n ** 64n > 1.8446744073709552e19, 3n < NaN, 3n > -Infinity)",
           "true true true false true true true false false true");
    Expect("console.log(BigInt(42), BigInt('0x10'), BigInt(' -12 '), BigInt(true), BigInt(Number.MAX_SAFE_INTEGER) + 2n, BigInt(1e21), BigInt(''))",
           "42n 16n -12n 1n 9007199254740993n 1000000000000000000000n 0n");
    Expect("console.log(Number(2n ** 64n), Number(-(2n ** 53n) - 1n), Number(2n ** 1100n), (255n).toString(16), (-255n).toString(2), (2n ** 70n).toString(36))",
           "18446744073709552000 -9007199254740992 Infinity ff -11111111 6x5kxtvuwilukg");
    Expect("console.log(BigInt.asIntN(8, 255n), BigInt.asUintN(8, -1n), BigInt.asIntN(64, 2n ** 63n), BigInt.asUintN(64, -1n), BigInt.asIntN(3, 4n), BigInt.asUintN(0, 5n))",
           "-1n 255n -9223372036854775808n 18446744073709551615n -4n 0n");
    Expect("console.log(`${10n}`, 10n + 'x', [1n, 2n].join(), Object(3n) + 1n, typeof Object(3n), new Map([[1n, 'a']]).get(1n), [0n].includes(0n), Object.is(0n, -0n))",
           "10 10x 1,2 4n object a true true");
    Expect("let x = 5n; x++; x += 2n; console.log(x, x--, x, -x, !!0n, !!1n, 0n ? 'y' : 'n')", "8n 8n 7n -7n false true n");
    Expect("console.log((1234567n).toLocaleString(), BigInt.prototype.toString.call(Object(7n)), 10n ** 0n, 0n ** 0n, (-2n) ** 3n)",
           "1,234,567 7 1n 1n -8n");
    Expect("console.log((10n ** 50n + 12345n) / (10n ** 20n + 7n), (10n ** 50n + 12345n) % (10n ** 20n + 7n), (2n ** 128n - 1n) % (2n ** 64n + 7n))",
           "999999999999999999930000000000n 490000012345n 48n");
    // identities over pseudo-random values exercise long division (Knuth's Algorithm D) and the two's complement forms
    Expect("let s = 7; const r = () => Math.floor(Math.abs(Math.sin(++s * 12.9898)) * 2147483648);"
           "const rb = () => { let x = 0n; for (let i = r() % 12; i > 0; i--) x = (x << 31n) + BigInt(r()); if (r() % 5 === 0) x = (x << 64n) - 1n; return r() % 2 ? -x : x; };"
           "let bad = 0; for (let i = 0; i < 300; i++) { const a = rb(), b = rb(), k = BigInt(r() % 90);"
           "if (b !== 0n && (a / b) * b + a % b !== a) bad++; if (b !== 0n && (a * b) / b !== a) bad++; if (((a << k) >> k) !== a) bad++;"
           "if ((a ^ b ^ b) !== a || (a & b) + (a | b) !== a + b || ~~a !== a) bad++; if (BigInt('0x' + (a < 0n ? -a : a).toString(16)) !== (a < 0n ? -a : a)) bad++;"
           "if (b !== 0n && a % b === 0n && a / b * b !== a) bad++; } console.log('bad', bad)", "bad 0");
    ExpectError("(5n).toString(Infinity)", "RangeError");
    ExpectError("(5).toString(-Infinity)", "RangeError");
    ExpectError("String.raw({raw: {length: 1e15}}, 1)", "budget");
    ExpectError("1n + 1", "TypeError");
    ExpectError("+1n", "TypeError");
    ExpectError("1n >>> 0n", "TypeError");
    ExpectError("1n / 0n", "RangeError");
    ExpectError("BigInt(1.5)", "RangeError");
    ExpectError("BigInt('1.5')", "SyntaxError");
    ExpectError("new BigInt(1)", "TypeError");
    ExpectError("Math.max(1n)", "TypeError");
    ExpectError("JSON.stringify({a: 1n})", "TypeError");
    ExpectError("2n ** -1n", "RangeError");
    ExpectError("1.5n", "SyntaxError");
    Expect("BigInt.prototype.toJSON = function () { return this.toString(); }; console.log(JSON.stringify({a: 12n}))", "{\"a\":\"12\"}");
    // hostile sizes stop with a RangeError or the budget, never hang or eat the memory
    ExpectError("10n ** 10n ** 10n", "RangeError");
    ExpectError("1n << 100000000n", "RangeError");
    ExpectError("let x = 3n; for (;;) x *= x;", "RangeError");
    ExpectError("const x = 7n ** 300000n; for (;;) x.toString();", "budget");
    ExpectError("const x = 3n ** 600000n; for (;;) x * x;", "");
    Runtime rt;
    CHECK(!rt.CheckSyntax(std::string("x = 1") + std::string(20001, '0') + "n;", "s").empty());
    // compiling a long literal does not charge the budget: a runtime whose budget ran out still compiles (and the
    // run then stops cleanly) instead of a budget stop escaping from Compile
    rt.SetBudget(1000);
    std::string err;
    CHECK(!rt.Run("for (;;) {}", "spin.js", &err));
    bool threw = false;
    try {
        rt.Run(std::string("const big = 1") + std::string(19000, '7') + "n;", "lit.js", &err);
    } catch (...) {
        threw = true;
    }
    CHECK(!threw);
}

// 22.2.2.4 lookbehind (?<= ) / (?<! ): the body matches right to left, ending where the assertion stands
// (its captures, backreferences and nested lookarounds included); and 12.9.5: a '/' after a block's '}' starts a
// regular expression literal, after an object literal's '}' it divides.
void RegexLookbehind() {
    Expect("console.log(/(?<=\\$)\\d+/.exec('cost $42')[0], /(?<!\\$)\\b\\d+/.exec('$4 7')[0], JSON.stringify(/(?<=(\\d+)(\\d+))$/.exec('1053')))",
           "42 7 [\"\",\"1\",\"053\"]");
    Expect("console.log(/(?<=\\1(a))b/.exec('aab').index, 'x,x,yx'.replace(/(?<=^|,)x/g, 'Z'), 'a1b2'.replace(/(?<=[a-z])\\d/g, '#'))",
           "2 Z,Z,yx a#b#");
    Expect("console.log(/(?<=😀)x/u.exec('😀x').index, 'a|b\\\\|c'.replace(/(?<!\\\\)\\|/g, '\\\\|'), /(?<=a(?=b)b)c/.test('abc'), /(?<!ab)c/.test('abc'), /(?<!ab)c/.test('xbc'))",
           "2 a\\|b\\|c true false true");
    Expect("console.log(JSON.stringify('abcdef'.match(/(?<=(?<pre>b)c)d/).groups), /(?<=\\d{2,3})x/.exec('12345x').index, /(?<=a+)b/.exec('aaab').index, /(?<=[a-c]+?)d/i.test('ABCD'))",
           "{\"pre\":\"b\"} 5 3 true");
    Expect("console.log(JSON.stringify(/(?<=(a+))b/.exec('aaab')), JSON.stringify(/(?<=(a+?))b/.exec('aaab')))", "[\"b\",\"aaa\"] [\"b\",\"a\"]");
    ExpectError("/(?<=a)+b/", "SyntaxError");
    ExpectError("/(?<=^(a+)+)b/.test('x' + 'a'.repeat(40) + 'b')", "budget");   // backtracking inside a lookbehind is budgeted too
    Expect("function f() {} /x/.test('x') && console.log('regex after a block'); const h = 4 / 2 / 1; console.log(h, {} / 1, (function () { return 6; })() / 3)",
           "regex after a block\n2 NaN 2");
    Expect("if (true) {}\n/a/g.test('a') && console.log('ok'); const o = {a: 1}\n/2/1; console.log(typeof o)", "ok\nnumber");
    Expect("const n = {onClick: 1}; let c = 0; for (const e in n) /^on[A-Z]/.test(e) && c++; if (c) /x/.test('x') && console.log('after a head', c); const d = (8) / 2 / (2); console.log(d)",
           "after a head 1\n2");
    // 13.5.1.2: delete on an optional chain, also when it stops early
    Expect("const v = {a: {b: 1}}; console.log(delete v?.a?.b, JSON.stringify(v), delete v?.z?.q, delete v?.a, JSON.stringify(v))", "true {\"a\":{}} true true {}");
    // \p{...} and the v flag need Unicode data this engine does not carry: a clear SyntaxError, and without u, \p is a plain p
    ExpectError("new RegExp('\\\\p{L}', 'u')", "Unicode property escapes");
    ExpectError("new RegExp('a', 'v')", "v flag");
    Expect("console.log(/\\p{L}/.test('p{L}'))", "true");
}

// 15.7.11 static blocks, 14.7.5 for await, and newer library methods real pages use (23.1.3.35 toSpliced,
// 23.1.3.39 with, 20.1.2.12 Object.groupBy, 24.1.2.1 Map.groupBy, 27.2.4.9 Promise.withResolvers, 22.1.3.10 /
// 22.1.3.31 isWellFormed / toWellFormed, B.2.2.15-16 trimLeft / trimRight, 21.1.2.12-13 Number.parseInt / parseFloat)
void NewerSyntaxAndLibrary() {
    Expect("class A { static x = 1; static { this.y = this.x + 1; var t = 5; A.z = t; } static w = this.y * 10; } console.log(A.x, A.y, A.z, A.w, typeof t)",
           "1 2 5 20 undefined");
    Expect("class A { static x = 1; } class B extends A { static { console.log('B block', super.x, this === B); } static s = super.x + 1; } console.log(B.s)",
           "B block 1 true\n2");
    Expect("const log = []; async function main() {"
           "for await (const v of [1, Promise.resolve(2), 3]) log.push(v);"
           "const ai = { [Symbol.asyncIterator]() { let i = 0; return { next() { i++; return Promise.resolve({ value: i * 10, done: i > 3 }); } }; } };"
           "for await (const v of ai) log.push(v);"
           "for await (const v of [4, 5, 6]) { if (v === 5) break; log.push(v); }"
           "let w; for await (w of new Set(['a'])) log.push(w);"
           "try { for await (const v of [Promise.reject(new Error('rej'))]) log.push(v); } catch (e) { log.push(e.message); }"
           "console.log(log.join()); } main(); console.log('sync first');",
           "sync first\n1,2,3,10,20,30,4,a,rej");
    ExpectError("for await (const x of []) {}", "async");
    ExpectError("async function f() { for await (const k in {}) {} }", "SyntaxError");
    Expect("async function f() { let x; for await (x of { [Symbol.asyncIterator]: 1 }) {} } f().catch(e => console.log(e.name))", "TypeError");
    Expect("console.log([1, 2, 3].with(-1, 9).join(), [1, 2, 3, 4].toSpliced(1, 2, 'a', 'b', 'c').join(), [1, 2].toSpliced(1).join(), [1, 2].toSpliced().join())",
           "1,2,9 1,a,b,c,4 1 1,2");
    Expect("const g = Object.groupBy([1, 2, 3, 4, 5], x => x % 2 ? 'odd' : 'even'); console.log(JSON.stringify(g), Object.getPrototypeOf(g));"
           "const mg = Map.groupBy(['a', 'bb', 'cc'], s => s.length); console.log(mg.get(2).join(), mg.size)",
           "{\"odd\":[1,3,5],\"even\":[2,4]} null\nbb,cc 2");
    Expect("const { promise, resolve } = Promise.withResolvers(); promise.then(v => console.log('resolved', v)); resolve(7);", "resolved 7");
    Expect("console.log('a\\uD800b'.isWellFormed(), 'ab'.isWellFormed(), 'a\\uD800'.toWellFormed() === 'a\\uFFFD', '  x '.trimLeft() + '|', ''.trimRight === ''.trimEnd)",
           "false true true x | true");
    Expect("console.log(Number.parseInt === parseInt, Number.parseFloat('1.5x'), typeof Symbol.species, String(Symbol.matchAll))",
           "true 1.5 symbol Symbol(Symbol.matchAll)");
    ExpectError("[1].with(5, 0)", "RangeError");
}

// ECMA-402 (partial, en-US only): NumberFormat, DateTimeFormat, PluralRules, RelativeTimeFormat, ListFormat,
// Collator, and Number / Date toLocale*String with options. The expected texts are en-US conventions.
void IntlBasics() {
    Expect("const nf = new Intl.NumberFormat('en-US'); console.log(nf.format(1234567.891), nf.format(-0), nf.format(0.0005), nf.format(1e21), (1234.5).toLocaleString())",
           "1,234,567.891 -0 0.001 1,000,000,000,000,000,000,000 1,234.5");
    Expect("console.log(new Intl.NumberFormat('en-US', {style: 'currency', currency: 'USD'}).format(-1234.5), new Intl.NumberFormat('en', {style: 'currency', currency: 'EUR'}).format(3))",
           "-$1,234.50 \xE2\x82\xAC" "3.00");
    Expect("console.log(new Intl.NumberFormat('en', {style: 'percent'}).format(0.256), new Intl.NumberFormat('en', {maximumFractionDigits: 1}).format(2.25), new Intl.NumberFormat('en', {minimumFractionDigits: 2}).format(5))",
           "26% 2.3 5.00");
    Expect("const c = new Intl.NumberFormat('en', {notation: 'compact'}); console.log(c.format(1234), c.format(12345), c.format(1500000), c.format(999999), c.format(999))",
           "1.2K 12K 1.5M 1M 999");
    Expect("console.log(new Intl.NumberFormat('en', {useGrouping: false}).format(12345.6), new Intl.NumberFormat('en', {minimumIntegerDigits: 3}).format(5), [1, 22].map(new Intl.NumberFormat().format).join('|'), new Intl.NumberFormat('en', {signDisplay: 'always'}).format(3))",
           "12345.6 005 1|22 +3");
    const std::string d = "const d = new Date(Date.UTC(2020, 0, 2, 15, 4, 5)); const u = {timeZone: 'UTC'};";
    Expect(d + "console.log(new Intl.DateTimeFormat('en-US', u).format(d), d.toLocaleDateString('en-US', {timeZone: 'UTC', year: 'numeric', month: 'long', day: 'numeric'}), d.toLocaleDateString('en-US', {timeZone: 'UTC', weekday: 'long', year: 'numeric', month: 'long', day: 'numeric'}))",
           "1/2/2020 January 2, 2020 Thursday, January 2, 2020");
    Expect(d + "console.log(d.toLocaleString('en-US', u), d.toLocaleTimeString('en-US', u), d.toLocaleTimeString('en-US', {timeZone: 'UTC', hour: '2-digit', minute: '2-digit'}), d.toLocaleDateString('en-US', {timeZone: 'UTC', month: 'short', day: 'numeric'}))",
           "1/2/2020, 3:04:05 PM 3:04:05 PM 03:04 PM Jan 2");
    Expect(d + "console.log(d.toLocaleDateString('en-US', {timeZone: 'UTC', month: 'long', year: 'numeric'}), d.toLocaleDateString(undefined, {timeZone: 'UTC', month: '2-digit', day: '2-digit', year: 'numeric'}), d.toLocaleTimeString('en-US', {timeZone: 'UTC', hour12: false}))",
           "January 2020 01/02/2020 15:04:05");
    Expect(d + "for (const ds of ['full', 'long', 'medium', 'short']) console.log(new Intl.DateTimeFormat('en-US', {timeZone: 'UTC', dateStyle: ds}).format(d), '|', new Intl.DateTimeFormat('en-US', {timeZone: 'UTC', dateStyle: ds, timeStyle: 'short'}).format(d))",
           "Thursday, January 2, 2020 | Thursday, January 2, 2020 at 3:04 PM\nJanuary 2, 2020 | January 2, 2020 at 3:04 PM\n"
           "Jan 2, 2020 | Jan 2, 2020, 3:04 PM\n1/2/20 | 1/2/20, 3:04 PM");
    Expect(d + "console.log(new Intl.DateTimeFormat('en-US', {timeZone: 'UTC', timeStyle: 'medium'}).format(d), new Intl.DateTimeFormat('en-US', {timeZone: 'UTC', hour: 'numeric'}).format(d), JSON.stringify(new Intl.DateTimeFormat('en-US', {timeZone: 'UTC', month: 'short', day: 'numeric'}).formatToParts(d)))",
           "3:04:05 PM 3 PM [{\"type\":\"month\",\"value\":\"Jan\"},{\"type\":\"literal\",\"value\":\" \"},{\"type\":\"day\",\"value\":\"2\"}]");
    Expect("const pr = new Intl.PluralRules('en-US'); const po = new Intl.PluralRules('en-US', {type: 'ordinal'});"
           "console.log(pr.select(1), pr.select(0), pr.select(2), pr.select(1.5), [1, 2, 3, 4, 11, 12, 13, 21, 22, 23, 101].map(n => po.select(n)).join())",
           "one other other other one,two,few,other,other,other,other,one,two,few,one");
    Expect("const rtf = new Intl.RelativeTimeFormat('en', {numeric: 'auto'}); const rtf2 = new Intl.RelativeTimeFormat('en');"
           "console.log(rtf.format(-1, 'day'), rtf.format(1, 'day'), rtf.format(0, 'day'), rtf.format(-3, 'hours'), rtf.format(2, 'week'), rtf.format(-1, 'year'), rtf2.format(-1, 'day'), rtf2.format(5, 'minutes'), rtf.format(0, 'second'))",
           "yesterday tomorrow today 3 hours ago in 2 weeks last year 1 day ago in 5 minutes now");
    Expect("console.log(new Intl.ListFormat('en', {type: 'conjunction'}).format(['a', 'b', 'c']), new Intl.ListFormat('en', {type: 'disjunction'}).format(['a', 'b']), new Intl.ListFormat('en').format(['x']), new Intl.ListFormat('en', {style: 'short', type: 'unit'}).format(['1', '2']))",
           "a, b, and c a or b x 1, 2");
    Expect("console.log(['b', 'a', 'B', 'A', 'item10', 'item2'].sort(new Intl.Collator('en', {numeric: true}).compare).join(), new Intl.Collator('en', {sensitivity: 'base'}).compare('a', 'A'), Object.prototype.toString.call(new Intl.NumberFormat()))",
           "a,A,b,B,item2,item10 0 [object Intl.NumberFormat]");
    Expect("console.log(new Intl.NumberFormat().resolvedOptions().locale, Intl.DateTimeFormat.supportedLocalesOf(['fr', 'en-GB']).join(), typeof Intl.DateTimeFormat().resolvedOptions().timeZone)",
           "en-US en-GB string");
    ExpectError("new Intl.NumberFormat('en', {style: 'currency'})", "TypeError");
    ExpectError("new Intl.NumberFormat('en', {style: 'bogus'})", "RangeError");
    ExpectError("new Intl.DateTimeFormat('en', {dateStyle: 'long', year: 'numeric'})", "TypeError");
    ExpectError("new Intl.DateTimeFormat().format(new Date(NaN))", "RangeError");
    ExpectError("new Intl.NumberFormat('en', {maximumFractionDigits: 101})", "RangeError");
}

// 15.2.5 a named function expression binds its name in a scope of its own, outside the body: the body may declare
// the same name (a real site: `(function sidebar() { const sidebar = ...; })()`)
void NamedFunctionExpressions() {
    Expect("const r = (function sidebar() { const sidebar = 'el'; return sidebar; })(); console.log(r)", "el");
    Expect("console.log((function f() { var f; return typeof f; })(), (function g() { return typeof g; })(), (function h() { let h = 1; return h; })())",
           "undefined function 1");
    Expect("const k = function fact(n) { return n <= 1 ? 1 : n * fact(n - 1); }; console.log(k(5), typeof fact)", "120 undefined");
    Expect("console.log((function c() { const get = () => c; return get() === c; })(), (function d() { const d = 2; return () => d; })()())", "true 2");
    ExpectError("(function t() { t; const t = 1; })()", "ReferenceError");   // the body's const shadows the name from the start
}

// 13.3.10 import(): a promise; with no host loader it is rejected with a TypeError so the rest of the script runs
void DynamicImport() {
    Expect("(async () => { try { await import('./x.js'); } catch (e) { console.log(e.name); } })()", "TypeError");
    Expect("import('a', {with: {}}).catch(e => console.log(e instanceof TypeError)); console.log('parsed')", "parsed\ntrue");
    ExpectError("import x from 'y';", "SyntaxError");
    Runtime rt;
    std::string out, err;
    rt.printSink = [&](const std::string& line) { out += line + "\n"; };
    rt.importHook = [](Runtime& r, const std::string& spec) {
        Object* ns = r.NewObject();
        r.DefineData(ns, r.Intern("name"), Value::Str(r.NewStringUtf8(spec)));
        return Value::Obj(ns);
    };
    CHECK(rt.Run("import('mod-' + 1).then(m => console.log(m.name));", "i.js", &err));
    CHECK(out == "mod-1\n");
}

// 25.1 ArrayBuffer, 25.2 SharedArrayBuffer, 23.2 TypedArray objects with 10.4.5 the integer-indexed exotic
// object rules, 25.3 DataView, 25.4 Atomics (no waiting), and the WHATWG Encoding standard's TextEncoder / TextDecoder.
void TypedArrays() {
    Expect("const b = new ArrayBuffer(8); const u = new Uint8Array(b); u[0] = 257; u[1] = -1; u[9] = 5;"
           "console.log(b.byteLength, u.length, u[0], u[1], u[9], u['9'], 9 in u, '1' in u, Object.keys(u).length)",
           "8 8 1 255 undefined undefined false true 8");
    Expect("const i = new Int8Array([127, 128, -129, 1.9, -1.9, NaN]); console.log(i.join())", "127,-128,127,1,-1,0");
    Expect("const c = new Uint8ClampedArray([300, -5, 1.5, 2.5, 0.5, NaN, 254.5]); console.log(c.join())", "255,0,2,2,0,0,254");
    Expect("const f = new Float32Array([1.1, 1e40, -1e40]); console.log(f[0] === Math.fround(1.1), f[1], f[2])",
           "true Infinity -Infinity");
    Expect("const a = new Int16Array(4); a.set([1, 2], 1); console.log(a.join(), a.byteLength, Int16Array.BYTES_PER_ELEMENT, a.BYTES_PER_ELEMENT)",
           "0,1,2,0 8 2 2");
    Expect("const u = new Uint32Array([1, 2, 3, 4]); const s = u.subarray(1, 3); s[0] = 9; console.log(u.join(), s.length, s.byteOffset, s.buffer === u.buffer)",
           "1,9,3,4 2 4 true");
    Expect("const u = Uint8Array.from([3, 1, 2]); console.log(u.slice(1).join(), u.map(x => x * 2).join(), u.filter(x => x > 1).join(),"
           "[...u.sort()].join(), u.reverse().join(), u.indexOf(2), u.includes(3), u.at(-1), u.fill(7, 1).join(), Uint8Array.of(1, 2).join())",
           "1,2 6,2,4 3,2 1,2,3 3,2,1 1 true 1 3,7,7 1,2");
    Expect("const u = new Uint8Array([5, 1, 4]); console.log(u.toSorted().join(), u.join(), u.with(0, 9).join(), u.toReversed().join(),"
           "u.reduce((a, b) => a + b), u.findLast(x => x < 5), Object.prototype.toString.call(u), u[Symbol.toStringTag], String(u))",
           "1,4,5 5,1,4 9,1,4 4,1,5 10 4 [object Uint8Array] Uint8Array 5,1,4");
    Expect("const b = new BigInt64Array(2); b[0] = -1n; b[1] = 2n ** 64n + 5n; const u = new BigUint64Array(b.buffer); console.log(b[0], b[1], u[0], typeof u[1])",
           "-1n 5n 18446744073709551615n bigint");
    ExpectError("new BigInt64Array(1)[0] = 1", "TypeError");
    ExpectError("new Uint8Array(1)[0] = 1n", "TypeError");
    Expect("const d = new DataView(new ArrayBuffer(24), 2); d.setUint16(0, 0x1234); d.setUint16(2, 0x1234, true); d.setFloat64(4, Math.PI);"
           "d.setBigInt64(12, -2n, true); const u = new Uint8Array(d.buffer);"
           "console.log(u[2], u[3], u[4], u[5], d.getUint16(0, true).toString(16), d.getFloat64(4) === Math.PI, d.getBigInt64(12, true), d.getInt8(0), d.byteOffset, d.byteLength)",
           "18 52 52 18 3412 true -2n 18 2 22");
    ExpectError("new DataView(new ArrayBuffer(4)).getUint32(1)", "RangeError");
    ExpectError("new DataView(new ArrayBuffer(4), 5)", "RangeError");
    ExpectError("new Uint32Array(new ArrayBuffer(6))", "RangeError");    // not a multiple of the element size
    ExpectError("new Uint32Array(new ArrayBuffer(8), 2)", "RangeError"); // offset not aligned
    ExpectError("new Uint8Array(-1)", "RangeError");
    ExpectError("new ArrayBuffer(1e12)", "RangeError");                  // over our allocation limit, checked before allocating
    ExpectError("Uint8Array(2)", "TypeError");
    // detach: transfer moves the bytes; the old buffer and its views have length 0 and reads give undefined, writes do nothing
    Expect("const b = new ArrayBuffer(4); const u = new Uint8Array(b); u[0] = 7; const c = b.transfer(); console.log(b.detached, b.byteLength, u.length, u[0],"
           "new Uint8Array(c)[0], c.byteLength); u[0] = 1; console.log(u[0], 0 in u, u.byteOffset, Object.keys(u).length)",
           "true 0 0 undefined 7 4\nundefined false 0 0");
    ExpectError("const b = new ArrayBuffer(4); b.transfer(); new Uint8Array(b)", "TypeError");
    ExpectError("const b = new ArrayBuffer(4); const u = new Uint8Array(b); b.transfer(); u.fill(1)", "TypeError");
    ExpectError("const b = new ArrayBuffer(4); const d = new DataView(b); b.transfer(); d.getInt8(0)", "TypeError");
    ExpectError("const b = new ArrayBuffer(4); b.transfer(); b.slice(0)", "TypeError");
    // a comparator or a valueOf that detaches the buffer in the middle of a method must not touch freed memory
    Expect("const b = new ArrayBuffer(8); const u = new Uint8Array(b); u.set([5, 4, 3, 2, 1]); u.sort((x, y) => { if (!b.detached) b.transfer(); return x - y; });"
           "console.log(u.length)", "0");
    ExpectError("const b = new ArrayBuffer(8); const u = new Uint8Array(b); u.fill({valueOf() { b.transfer(); return 3; }})", "TypeError");
    Expect("const b = new ArrayBuffer(8); const u = new Uint8Array(b); u.set([1, 2, 3]); const r = u.map((x, i) => { if (i === 1) b.transfer(); return x; });"
           "console.log(r.join())", "1,2,0,0,0,0,0,0");
    Expect("const b = new ArrayBuffer(4), u = new Uint8Array(b); u[0] = 9; console.log(b.slice(0, 2).byteLength, new Uint8Array(b.slice(0, 1))[0], ArrayBuffer.isView(u), ArrayBuffer.isView(b))",
           "2 9 true false");
    Expect("const s = new SharedArrayBuffer(4); const i = new Int32Array(s); i[0] = 5; console.log(Atomics.add(i, 0, 2), Atomics.load(i, 0), Atomics.compareExchange(i, 0, 7, 1), i[0],"
           "Object.prototype.toString.call(s), s.growable, Atomics.notify(i, 0))",
           "5 7 7 1 [object SharedArrayBuffer] false 0");
    Expect("const e = new TextEncoder().encode('h\\u00e9\\u20ac\\u{1F600}'); console.log(e.length, e.join(), new TextDecoder().decode(e) === 'h\\u00e9\\u20ac\\u{1F600}', new TextEncoder().encoding)",
           "10 104,195,169,226,130,172,240,159,152,128 true utf-8");
    Expect("console.log(new TextDecoder().decode(new Uint8Array([0xEF, 0xBB, 0xBF, 0x41, 0xC3, 0x28, 0xF0, 0x9F])) === 'A\\uFFFD(\\uFFFD', new TextDecoder().decode())",
           "true ");
    ExpectError("new TextDecoder('utf-8', {fatal: true}).decode(new Uint8Array([0xFF]))", "TypeError");
    Expect("const d = new TextDecoder(); const a = d.decode(new Uint8Array([0xE2, 0x82]), {stream: true}); console.log(a.length, a + d.decode(new Uint8Array([0xAC])) === '\\u20ac', d.decode(new Uint8Array([0xE2])) === '\\uFFFD')",
           "0 true true");
    Expect("const r = new TextEncoder().encodeInto('ab\\u20ac', new Uint8Array(4)); console.log(r.read, r.written)", "2 2");
    Expect("const u = new Uint8Array([1, 2, 3]); let s = 0; for (const x of u) s += x; const [a, ...rest] = u; console.log(s, a, rest.join(), Array.from(u.entries()).join('|'), JSON.stringify(u))",
           "6 1 2,3 0,1|1,2|2,3 {\"0\":1,\"1\":2,\"2\":3}");
    Expect("class MyU8 extends Uint8Array { sum() { return this.reduce((a, b) => a + b, 0); } } const m = new MyU8([1, 2]); console.log(m.sum(), m instanceof Uint8Array, m.map(x => x).constructor === MyU8)",
           "3 true true");
    Expect("const u = new Uint8Array(4); console.log(Object.getOwnPropertyDescriptor(u, '0').writable, Reflect.defineProperty(u, '0', {value: 3}), u[0],"
           "Reflect.defineProperty(u, '0', {value: 1, writable: false}), Reflect.defineProperty(u, '9', {value: 1}), Reflect.deleteProperty(u, 0), Reflect.deleteProperty(u, 9), u['-0'], u['1.5'])",
           "true true 3 false false false true undefined undefined");
    Expect("const u = new Uint8Array(2); u.foo = 1; console.log(Reflect.ownKeys(u).join(), Object.getPrototypeOf(Uint8Array) === Object.getPrototypeOf(Int8Array))",
           "0,1,foo true");
    // hostile sizes: huge lengths are refused before any allocation; the budget stops long loops
    ExpectError("new Float64Array(2 ** 31)", "RangeError");
    ExpectError("new Uint8Array({length: 2 ** 40})", "RangeError");
    CHECK(Run("const u = new Uint8Array(1 << 20); for (;;) u.fill(1);", false, 2'000'000).find("budget") != std::string::npos);
    CHECK(Run("const b = new ArrayBuffer(1 << 20); for (let i = 0; i < 100; i++) b.slice(0); console.log('ok')", false, 50'000'000, 16u << 20)
              .find("ERROR") == std::string::npos);
    // collected and rooted
    CHECK(Run("let t = 0; for (let i = 0; i < 300; i++) { const u = new Uint16Array([i, i + 1]); const d = new DataView(u.buffer); t += d.getUint16(0, true) + u.subarray(1)[0]; } console.log(t)", true) ==
          "90000\n");
}

// 10.5 proxy exotic objects (every trap and its invariant checks), 28.2 Proxy, 28.1 Reflect
// 27.1.3 Iterator, 27.1.4 Iterator.prototype and 27.1.2 the iterator helper objects (expected values worked out by hand)
void IteratorHelpers() {
    // a hand-made iterator that counts how often it was closed
    const std::string counter = R"JS(
        let closed = 0;
        function counting(limit) {
          let i = 0;
          return { next() { return i < limit ? { value: i++, done: false } : { value: undefined, done: true }; },
                   return() { closed++; return {}; }, __proto__: Iterator.prototype };
        }
    )JS";
    Expect("console.log(typeof Iterator, typeof Iterator.from, Iterator.length, Iterator.from.length, Iterator.name)", "function function 0 1 Iterator");
    Expect("console.log(Iterator.prototype === Object.getPrototypeOf(Object.getPrototypeOf([].values())), Object.getPrototypeOf(Iterator.prototype) === Object.prototype,"
           "Object.getPrototypeOf(Object.getPrototypeOf(new Map().keys())) === Iterator.prototype, Iterator.prototype.constructor === Iterator,"
           "Iterator.prototype[Symbol.toStringTag])", "true true true true Iterator");
    Expect("function* g() { yield 1; } console.log(Object.getPrototypeOf(Object.getPrototypeOf(Object.getPrototypeOf(g()))) === Iterator.prototype, g() instanceof Iterator, [].values() instanceof Iterator)",
           "true true true");
    // the abstract constructor (27.1.3.1)
    ExpectError("new Iterator()", "TypeError");
    ExpectError("Iterator()", "TypeError");
    Expect("class A extends Iterator { next() { return { done: true }; } } const a = new A(); console.log(a instanceof Iterator, a instanceof A, [...a].length)", "true true 0");
    // the weak accessors on Iterator.prototype (27.1.4.1, 27.1.4.14, SetterThatIgnoresPrototypeProperties)
    Expect("const o = Object.create(Iterator.prototype); o.constructor = 5; o[Symbol.toStringTag] = 'mine';"
           "console.log(Object.hasOwn(o, 'constructor'), o.constructor, o[Symbol.toStringTag], Iterator.prototype.constructor === Iterator, Iterator.prototype[Symbol.toStringTag])",
           "true 5 mine true Iterator");
    ExpectError("Iterator.prototype.constructor = 1", "TypeError");
    ExpectError("Iterator.prototype[Symbol.toStringTag] = 'x'", "TypeError");
    // map / filter with the counter
    Expect("console.log([1, 2, 3].values().map(x => x * 2).toArray().join(), ['a', 'b'].values().map((v, i) => v + i).toArray().join(),"
           "[1, 2, 3, 4].values().filter(x => x % 2 === 0).toArray().join(), [5, 6, 7].values().filter((v, i) => i !== 1).toArray().join())",
           "2,4,6 a0,b1 2,4 5,7");
    Expect("console.log(Object.prototype.toString.call([].values().map(x => x)), typeof [].values().map(x => x).next, [1].values().map(x => x).next().value,"
           "JSON.stringify([1].values().map(x => x + 1).next()), Object.getPrototypeOf(Object.getPrototypeOf([].values().map(x => x))) === Iterator.prototype)",
           "[object Iterator Helper] function 1 {\"value\":2,\"done\":false} true");
    // take / drop
    Expect("console.log([1, 2, 3, 4, 5].values().take(2).toArray().join(), [1, 2, 3, 4, 5].values().drop(3).toArray().join(), [1, 2].values().take(9).toArray().join(),"
           "[1, 2].values().drop(9).toArray().length, [1, 2, 3].values().take(Infinity).toArray().length, [1, 2, 3].values().take(1.9).toArray().join(), [1, 2, 3].values().drop(0).toArray().length)",
           "1,2 4,5 1,2 0 3 1 3");
    Expect(counter + "const t = counting(10).take(2); console.log(t.next().value, t.next().value, t.next().done, closed, t.next().done, closed)", "0 1 true 1 true 1");
    Expect(counter + "const t = counting(10).take(0); console.log(t.next().done, closed)", "true 1");
    ExpectError("[].values().take(-1)", "RangeError");
    ExpectError("[].values().take(NaN)", "RangeError");
    ExpectError("[].values().take('x')", "RangeError");
    ExpectError("[].values().drop(-1)", "RangeError");
    ExpectError("[].values().drop(undefined)", "RangeError");
    // flatMap
    Expect("console.log([1, 2].values().flatMap(x => [x, x * 10]).toArray().join(), [1, 2].values().flatMap(x => [].values()).toArray().length,"
           "[1, 2].values().flatMap((x, i) => new Set([x + i])).toArray().join())", "1,10,2,20 0 1,3");
    ExpectError("[1].values().flatMap(x => 'ab').toArray()", "TypeError");   // strings are rejected
    ExpectError("[1].values().flatMap(x => 5).toArray()", "TypeError");
    Expect("let ci = 0, co = 0;"
           "const outer = { i: 0, next() { return { value: this.i++, done: false }; }, return() { co++; return {}; }, __proto__: Iterator.prototype };"
           "const inner = { next() { return { value: 7, done: false }; }, return() { ci++; return {}; }, [Symbol.iterator]() { return this; } };"
           "const h = outer.flatMap(() => inner); console.log(h.next().value, h.next().value, ci, co); h.return(); console.log(ci, co); console.log(h.next().done)",
           "7 7 0 0\n1 1\ntrue");
    // reduce, forEach, some, every, find, toArray
    Expect("console.log([1, 2, 3].values().reduce((a, b) => a + b), [1, 2, 3].values().reduce((a, b) => a + b, 10), ['a', 'b', 'c'].values().reduce((acc, v, i) => acc + i, 0),"
           "[].values().reduce((a, b) => a + b, 'z'))", "6 16 3 z");
    ExpectError("[].values().reduce((a, b) => a + b)", "TypeError");
    Expect("const seen = []; const r = [4, 5].values().forEach((v, i) => seen.push(v + ':' + i)); console.log(seen.join(), r)", "4:0,5:1 undefined");
    Expect(counter + "console.log(counting(10).some(x => x === 3), closed, counting(2).some(x => x === 9), closed)", "true 1 false 1");
    Expect(counter + "console.log(counting(10).every(x => x < 2), closed, counting(2).every(x => true), closed)", "false 1 true 1");
    Expect(counter + "console.log(counting(10).find(x => x > 4), closed, counting(2).find(x => x > 4), closed)", "5 1 undefined 1");
    Expect("console.log([1, 2].values().some((v, i) => i === 1), [1, 2].values().every((v, i) => i < 5), [7, 8].values().find((v, i) => i === 1))", "true true 8");
    Expect("console.log(Iterator.prototype.toArray.call({ next() { return { done: true }; } }).length)", "0");
    // closing on errors and bad arguments
    Expect(counter + "try { counting(5).map(x => { throw new Error('boom'); }).next(); } catch (e) { console.log(e.message, closed); }", "boom 1");
    Expect(counter + "try { counting(5).forEach(x => { throw new Error('f'); }); } catch (e) { console.log(e.message, closed); }", "f 1");
    Expect(counter + "try { counting(5).map(1); } catch (e) { console.log(e instanceof TypeError, closed); }"
                     "try { counting(5).take(-1); } catch (e) { console.log(e instanceof RangeError, closed); }"
                     "try { counting(5).reduce(null); } catch (e) { console.log(e instanceof TypeError, closed); }",
           "true 1\ntrue 2\ntrue 3");
    ExpectError("Iterator.prototype.map.call(5, x => x)", "TypeError");
    ExpectError("Iterator.prototype.map.call(undefined, x => x)", "TypeError");
    ExpectError("Iterator.prototype.toArray.call({ next() { return 5; } })", "TypeError");
    // helper objects: return() before the first step, after the end, and re-entry
    Expect(counter + "const h = counting(5).map(x => x); const r = h.return(); console.log(JSON.stringify(r), closed, h.next().done, h.return().done, closed)", "{\"done\":true} 1 true true 1");
    Expect(counter + "const h = counting(5).map(x => x); h.next(); h.return(); console.log(closed, h.next().done)", "1 true");
    Expect("let h; h = [1, 2].values().map(x => h.next()); try { h.next(); } catch (e) { console.log(e instanceof TypeError); }", "true");
    ExpectError("[1].values().map(x => x).next.call({})", "TypeError");
    // the built-in iterators, generators and for-of
    Expect("function* g() { yield 1; yield 2; yield 3; } console.log(g().map(x => x + 1).toArray().join(), new Map([[1, 2]]).entries().map(([k, v]) => k + v).toArray().join(),"
           "new Set([4, 5]).values().drop(1).toArray().join(), 'a\\u{1F600}b'[Symbol.iterator]().map(c => c.length).toArray().join(), [...[1, 2, 3].values().map(x => -x)].join())",
           "2,3,4 3 5 1,2,1 -1,-2,-3");
    Expect("let fin = 0; function* nat() { try { let i = 0; while (true) yield i++; } finally { fin++; } }"
           "console.log(nat().map(x => x * x).take(3).toArray().join(), fin)", "0,1,4 1");
    Expect(counter + "for (const x of counting(9).map(x => x * 2)) { if (x > 2) break; } console.log(closed)", "1");
    Expect("console.log([3, 1, 2].values().map(x => x * 2).filter(x => x > 2).drop(1).take(5).toArray().join())", "4");
    // Iterator.from (27.1.3.2.1): iterables, plain iterators wrapped, strings accepted, the rest refused
    Expect("console.log(Iterator.from([1, 2]).toArray().join(), Iterator.from('ab').toArray().join(), Iterator.from(new Set([3])).map(x => x + 1).toArray().join())", "1,2 a,b 4");
    Expect("const it = [1].values(); console.log(Iterator.from(it) === it)", "true");
    Expect("let n = 0; const plain = { next() { return n < 2 ? { value: n++, done: false } : { done: true }; } };"
           "const w = Iterator.from(plain); console.log(w !== plain, w instanceof Iterator, Object.getPrototypeOf(w) !== Iterator.prototype, w.toArray().join(), JSON.stringify(w.return()))",
           "true true true 0,1 {\"done\":true}");
    Expect("let r = 0; const plain = { next() { return { done: true }; }, return() { r++; return { value: 'bye', done: true }; } };"
           "const w = Iterator.from(plain); console.log(w.return().value, r, w.next().done)", "bye 1 true");
    ExpectError("Iterator.from(5)", "TypeError");
    ExpectError("Iterator.from(null)", "TypeError");
    ExpectError("Iterator.from({ [Symbol.iterator]() { return 1; } })", "TypeError");
    Expect("console.log(typeof Iterator.prototype.map, Iterator.prototype.map.length, Iterator.prototype.reduce.length, Iterator.prototype.take.name, Iterator.prototype.toArray.length,"
           "Object.keys(Iterator.prototype).length, typeof Iterator.prototype[Symbol.iterator])", "function 1 1 take 0 0 function");
}

// 23.1.2.2 Array.fromAsync
void ArrayFromAsync() {
    Expect("console.log(typeof Array.fromAsync, Array.fromAsync.length, Array.fromAsync([]) instanceof Promise);"
           "Array.fromAsync([1, Promise.resolve(2), 3]).then(a => console.log(a.join())); console.log('sync')",
           "function 1 true\nsync\n1,2,3");
    Expect("async function* g() { yield 1; yield 2; } Array.fromAsync(g()).then(a => console.log(Array.isArray(a), a.join()))", "true 1,2");
    Expect("Array.fromAsync([1, 2], async x => x * 2).then(a => { console.log(a.join());"
           "return Array.fromAsync(['a', 'b'], function (v, k) { return v + k + this.s; }, { s: '!' }); }).then(a => console.log(a.join()))", "2,4\na0!,b1!");
    Expect("Array.fromAsync({ length: 2, 0: Promise.resolve('x'), 1: 'y' }).then(a => { console.log(a.join(), a.length);"
           "return Array.fromAsync({ length: 2, 0: 1, 1: 2 }, x => x + 1); }).then(a => console.log(a.join()))", "x,y 2\n2,3");
    Expect("Array.fromAsync([]).then(a => { console.log(a.length); return Array.fromAsync('ab'); }).then(a => console.log(a.join()))", "0\na,b");
    Expect("Array.fromAsync([], 1).then(() => console.log('no'), e => console.log(e instanceof TypeError))"
           ".then(() => Array.fromAsync(null)).then(() => console.log('no'), e => console.log(e instanceof TypeError))"
           ".then(() => Array.fromAsync([Promise.reject(new Error('x'))])).then(() => console.log('no'), e => console.log(e.message))", "true\ntrue\nx");
    Expect("class C extends Array {} C.fromAsync([1, 2]).then(a => { console.log(a instanceof C, a.length, a[1]);"
           "return Array.fromAsync.call(function () { return { custom: 1 }; }, [5]); }).then(a => console.log(a.custom, a[0], a.length))", "true 2 2\n1 5 1");
    Expect("let r = 0; const src = { [Symbol.asyncIterator]() { let n = 0; return { next() { return Promise.resolve({ value: n++, done: n > 3 }); },"
           "return() { r++; return Promise.resolve({}); } }; } };"
           "Array.fromAsync(src).then(a => { console.log(a.join(), r); return Array.fromAsync(src, () => { throw new Error('boom'); }); })"
           ".catch(e => console.log(e.message, r))", "0,1,2 0\nboom 1");
    Expect("const order = []; Array.fromAsync([1, 2], x => { order.push('map' + x); return x; }).then(() => console.log(order.join()));"
           "order.push('after'); ", "after,map1,map2");
    Expect("const slow = { [Symbol.asyncIterator]() { let n = 0; return { next() { return new Promise(res => queueMicrotask(() => res({ value: n, done: n++ >= 2 }))); } }; } };"
           "Array.fromAsync(slow).then(a => console.log(a.join()))", "0,1");
    Expect("Array.fromAsync({ [Symbol.iterator]() { throw new RangeError('it'); } }).catch(e => console.log(e.name))", "RangeError");
}

// the helpers keep what they hold across callbacks: the same scripts with a collection at every safe point give the same output
void IteratorStress() {
    const char* const scripts[] = {
        "const r = [1, 2, 3, 4].values().map(x => ({ v: [x, String(x)] })).filter(o => o.v[0] % 2 === 0).flatMap(o => [o.v[1], { k: o }]).toArray(); console.log(JSON.stringify(r))",
        "console.log(JSON.stringify([1, 2, 3].values().reduce((acc, x) => ({ sum: acc.sum + x, list: [...acc.list, 'v' + x] }), { sum: 0, list: [] })))",
        "function* g() { for (let i = 0; i < 20; i++) yield { i, s: 'n' + i }; } console.log(g().drop(3).take(5).map(o => o.s + o.i).toArray().join())",
        "const w = Iterator.from({ i: 0, next() { return this.i < 5 ? { value: { n: this.i++ }, done: false } : { done: true }; } }); console.log(w.map(o => o.n * 2).toArray().join(), w.next().done)",
        "console.log([1, 2, 3].values().some(x => { const junk = new Array(50).fill(x); return junk[0] === 3; }), [5, 6].values().find(x => [x].length && x === 6))",
        "Array.fromAsync([1, 2, 3].map(x => Promise.resolve({ x })), o => ({ y: o.x + 1 })).then(a => console.log(JSON.stringify(a)))",
        "async function* ag() { yield 'a'; yield 'b'; } Array.fromAsync(ag(), s => s + s).then(a => console.log(a.join()))",
        "Array.fromAsync({ length: 3, 0: 'p', 1: Promise.resolve('q'), 2: 'r' }, async s => s.toUpperCase()).then(a => console.log(a.join()))",
    };
    for (const char* src : scripts) {
        Options stress;
        stress.stress = true;
        const std::string plain = Run(src, Options{});
        const std::string got = Run(src, stress);
        const bool same = got == plain && plain.find("ERROR") == std::string::npos && !plain.empty();
        if (!same) std::cerr << "  script: " << src << "\n  plain: " << plain << "  stress: " << got << "\n";
        CHECK(same);
    }
}

void Proxies() {
    Expect("const log = []; const t = {a: 1}; const p = new Proxy(t, { get(o, k, r) { log.push('get ' + String(k)); return k === 'b' ? 42 : Reflect.get(o, k, r); },"
           "set(o, k, v, r) { log.push('set ' + k); o[k] = v * 2; return true; }, has(o, k) { return k === 'z' || k in o; },"
           "deleteProperty(o, k) { log.push('del ' + k); return delete o[k]; } });"
           "p.c = 5; console.log(p.a, p.b, t.c, 'z' in p, 'q' in p, delete p.a, t.a, log.join())",
           "1 42 10 true false true undefined set c,get a,get b,del a");
    Expect("const p = new Proxy({x: 1, y: 2}, { ownKeys() { return ['y', 'x', 'w']; }, getOwnPropertyDescriptor(t, k) { return k === 'w' ? undefined : Reflect.getOwnPropertyDescriptor(t, k); } });"
           "const keys = []; for (const k in p) keys.push(k); console.log(Object.keys(p).join(), keys.join(), JSON.stringify(p), JSON.stringify({...p}), Reflect.ownKeys(p).join())",
           "y,x y,x {\"y\":2,\"x\":1} {\"y\":2,\"x\":1} y,x,w");
    Expect("const f = new Proxy(function (a, b) { return a + b; }, { apply(t, th, args) { return t(...args) * 10; }, construct(t, args, nt) { return {made: args[0], nt: nt === P}; } });"
           "const P = f; console.log(typeof f, f(1, 2), new f(7).made, new f(7).nt, typeof new Proxy({}, {}), f.call(null, 2, 3), Reflect.apply(f, null, [1, 1]))",
           "function 30 7 true object 50 20");
    Expect("class A {} const p = new Proxy({}, { getPrototypeOf() { return A.prototype; } }); console.log(p instanceof A, Object.getPrototypeOf(p) === A.prototype, A.prototype.isPrototypeOf(p))",
           "true true true");
    Expect("const t = {}; const log = []; const p = new Proxy(t, { defineProperty(o, k, d) { log.push(k + ':' + d.value); return Reflect.defineProperty(o, k, d); } });"
           "p.a = 1; Object.defineProperty(p, 'b', {value: 2, configurable: true}); console.log(log.join(), t.a, t.b)", "a:1,b:2 1 2");
    Expect("const p = new Proxy({}, {}); p.x = 1; Object.preventExtensions(p); console.log(Object.isExtensible(p), Reflect.set(p, 'y', 2), p.x, Reflect.setPrototypeOf(p, null), Array.isArray(new Proxy([], {})), Array.isArray(p))",
           "false false 1 false true false");
    Expect("const proto = new Proxy({}, { get(t, k, r) { return k === 'who' ? r.name : undefined; } }); const o = Object.create(proto); o.name = 'kid'; console.log(o.who, o.nope)",
           "kid undefined");
    Expect("const o = {}; const r = {}; Reflect.set(o, 'x', 1, r); const g = {get v() { return this.n; }}; console.log(o.x, r.x, Reflect.get(g, 'v', {n: 9}), Reflect.has({a: 1}, 'a'),"
           "Reflect.ownKeys({b: 1, 1: 2, [Symbol.iterator]: 3}).length, Reflect.construct(function () { this.nt = new.target; }, [], Array).nt === Array,"
           "Reflect.getOwnPropertyDescriptor({q: 1}, 'q').writable, Reflect.set(Object.freeze({z: 1}), 'z', 2))",
           "undefined 1 9 true 3 true true false");
    Expect("const {proxy, revoke} = Proxy.revocable(function () {}, {}); revoke(); revoke(); console.log(typeof proxy); try { proxy.x; } catch (e) { console.log(e.name); }"
           "try { proxy(); } catch (e) { console.log(e.name); } try { Array.isArray(proxy); } catch (e) { console.log(e.name); }",
           "function\nTypeError\nTypeError\nTypeError");
    // the invariants of 10.5 (a trap that lies about the target is a TypeError)
    const char* frozen = "const t = {}; Object.defineProperty(t, 'k', {value: 1}); ";
    ExpectError(std::string(frozen) + "new Proxy(t, { get() { return 2; } }).k", "TypeError");
    ExpectError(std::string(frozen) + "new Proxy(t, { has() { return false; } }); 'k' in new Proxy(t, { has() { return false; } })", "TypeError");
    ExpectError(std::string(frozen) + "Object.keys(new Proxy(t, { ownKeys() { return []; } }))", "TypeError");
    ExpectError("Reflect.ownKeys(new Proxy({}, { ownKeys() { return ['a', 'a']; } }))", "TypeError");
    ExpectError("Reflect.ownKeys(new Proxy({}, { ownKeys() { return [1]; } }))", "TypeError");
    ExpectError(std::string(frozen) + "new Proxy(t, { deleteProperty() { return true; } }); delete new Proxy(t, { deleteProperty() { return true; } }).k", "TypeError");
    ExpectError(std::string(frozen) + "new Proxy(t, { set() { return true; } }).k = 5", "TypeError");
    ExpectError(std::string(frozen) + "Object.getOwnPropertyDescriptor(new Proxy(t, { getOwnPropertyDescriptor() { return undefined; } }), 'k')", "TypeError");
    ExpectError("Object.isExtensible(new Proxy({}, { isExtensible() { return false; } }))", "TypeError");
    ExpectError("Object.preventExtensions(new Proxy({}, { preventExtensions() { return true; } }))", "TypeError");
    ExpectError("Object.getPrototypeOf(new Proxy(Object.preventExtensions({}), { getPrototypeOf() { return Array.prototype; } }))", "TypeError");
    ExpectError("Object.defineProperty(new Proxy(Object.preventExtensions({}), { defineProperty() { return true; } }), 'n', {value: 1})", "TypeError");
    ExpectError("new (new Proxy(function () {}, { construct() { return 1; } }))()", "TypeError");
    ExpectError("new Proxy({}, { get: 5 }).x", "TypeError");
    ExpectError("Proxy({}, {})", "TypeError");
    ExpectError("new Proxy(1, {})", "TypeError");
    ExpectError("new (new Proxy({}, {}))()", "TypeError");
    ExpectError("(new Proxy({}, {}))()", "TypeError");
    // hostile: long proxy chains, a trap that recurses into its own proxy, a trap loop, all stop with an error
    ExpectError("let p = {}; for (let i = 0; i < 100000; i++) p = new Proxy(p, {}); p.x", "RangeError");
    ExpectError("let p = Object.create(null); for (let i = 0; i < 100000; i++) p = Object.create(new Proxy(p, {})); 'x' in p", "RangeError");
    ExpectError("const p = new Proxy({}, { get(t, k, r) { return r[k]; } }); p.x", "RangeError");
    ExpectError("const p = new Proxy({}, { ownKeys() { return Reflect.ownKeys(p); } }); Object.keys(p)", "RangeError");
    ExpectError("let f = function () {}; for (let i = 0; i < 100000; i++) f = new Proxy(f, {}); f()", "RangeError");
    CHECK(Run("const p = new Proxy({}, { get() { return 1; } }); let s = 0; for (;;) s += p.x;", false, 2'000'000).find("budget") != std::string::npos);
    CHECK(Run("const h = {}; const p = new Proxy({}, h); let n = 0; for (let i = 0; i < 300; i++) { h.get = (t, k) => ({k}); n += p['a' + i].k.length; } console.log(n)", true) == "1090\n");
}

// 15.7 class definitions with #private fields, methods and accessors, static privates, `#x in obj` (13.10.1), and
// the early errors of 15.7.1 (an undeclared #name, a duplicate, delete of a private reference)
void PrivateMembers() {
    Expect("class C { #n = 1; #m() { return this.#n * 10; } get #v() { return this.#n; } set #v(x) { this.#n = x; }"
           "bump() { this.#v = this.#v + 1; this.#n += 5; this.#n++; return this.#m(); } static has(o) { return #n in o; } }"
           "const c = new C(); console.log(c.bump(), C.has(c), C.has({}), Object.keys(c).length, JSON.stringify(c), Reflect.ownKeys(c).length)",
           "80 true false 0 {} 0");
    Expect("class S { static #count = 0; static #inc() { return ++S.#count; } static next() { return S.#inc(); } } S.next(); console.log(S.next(), Object.getOwnPropertyNames(S).includes('#count'))",
           "2 false");
    Expect("class A { #x = 'a'; static read(o) { return o.#x; } } class B { #x = 'b'; static read(o) { return o.#x; } }"
           "const a = new A(); console.log(A.read(a)); try { B.read(a); } catch (e) { console.log(e.name); } try { A.read(new Proxy(a, {})); } catch (e) { console.log(e.name); }",
           "a\nTypeError\nTypeError");
    Expect("class P { #v; constructor(v) { this.#v = v; } equals(o) { return #v in o && this.#v === o.#v; } } console.log(new P(1).equals(new P(1)), new P(1).equals(new P(2)), new P(1).equals({}))",
           "true false false");
    Expect("class M { #f() { return 1; } same(o) { return this.#f === o.#f; } } console.log(new M().same(new M()))", "true");
    Expect("class Base { #b = 1; get b() { return this.#b; } } class D extends Base { #d = 2; sum() { return this.b + this.#d; } } console.log(new D().sum())", "3");
    Expect("class F { #x = 1; m() { const g = () => this.#x; return g() + (() => this?.#x)(); } } console.log(new F().m())", "2");
    Expect("class O { #x = 5; static get(o) { return o?.#x; } } console.log(O.get(null), O.get(new O()))", "undefined 5");
    Expect("class Fr { #x = 1; set(v) { this.#x = v; return this.#x; } } const f = Object.freeze(new Fr()); console.log(f.set(7), Object.isFrozen(f))", "7 true");
    Expect("class D { #a; #b; swap(o) { [this.#a, this.#b] = [1, 2]; ({ q: this.#a } = { q: 3 }); return this.#a + this.#b; } } console.log(new D().swap())", "5");
    Expect("class N { static #s = 'st'; static { N.got = N.#s; } #m = () => this; check() { return this.#m() === this; } } console.log(N.got, new N().check())", "st true");
    Expect("class Outer { #o = 1; inner() { const self = this; return new (class { #i = 2; sum() { return self.#o + this.#i; } })().sum(); } } console.log(new Outer().inner())",
           "3");
    ExpectError("class C { #m() {} x() { this.#m = 1; } } new C().x()", "TypeError");
    ExpectError("class C { get #g() { return 1; } x() { this.#g = 1; } } new C().x()", "TypeError");
    ExpectError("class C { set #s(v) {} x() { return this.#s; } } new C().x()", "TypeError");
    ExpectError("class C { #x; static m(o) { return #x in o; } } C.m(1)", "TypeError");
    ExpectError("class C { m() { return this.#nope; } }", "SyntaxError");
    ExpectError("this.#x", "SyntaxError");
    ExpectError("class C { #a; #a; }", "SyntaxError");
    ExpectError("class C { #a; m() { delete this.#a; } }", "SyntaxError");
    ExpectError("class C { #constructor() {} }", "SyntaxError");
    ExpectError("class C { get #a() {} static set #a(v) {} }", "SyntaxError");
    Expect("class C { get #a() { return 1; } set #a(v) {} m() { return this.#a; } } console.log(new C().m())", "1");
    // a class whose constructor returns another object installs its fields there; doing it twice is a TypeError
    ExpectError("class Base { constructor(o) { return o; } } class Stamp extends Base { #s = 1; static has(o) { return #s in o; } } const o = {}; new Stamp(o); console.log(Stamp.has(o)); new Stamp(o);",
                "TypeError");
    Expect("class Base { constructor(o) { return o; } } class Stamp extends Base { #s = 1; static has(o) { return #s in o; } } const o = Object.preventExtensions({}); new Stamp(o); console.log(Stamp.has(o))",
           "true");
    CHECK(Run("class K { #v; constructor(i) { this.#v = {i}; } get v() { return this.#v.i; } } let s = 0; for (let i = 0; i < 300; i++) s += new K(i).v; console.log(s)", true) == "44850\n");
}

// 16.2 modules: import / export (named, default, namespace, re-exports, export * and export * as), live bindings,
// cycles, the namespace exotic object (10.4.6), import.meta, top-level await, dynamic import() through the
// host loader (Runtime::modules), and the early and link errors. The host here is a map of file names to sources.
std::string RunModules(const std::vector<std::pair<std::string, std::string>>& files, const std::string& mainKey, std::uint64_t budget = 50'000'000,
                       bool stress = false) {
    Runtime rt;
    rt.SetBudget(budget);
    rt.gcStress = stress;
    std::string printed;
    rt.printSink = [&printed](const std::string& line) { printed += line + "\n"; };
    std::unordered_map<std::string, std::string> srcs(files.begin(), files.end());
    rt.modules.resolve = [](const std::string& spec, const std::string&, std::string& key, std::string& why) {
        if (spec.rfind("./", 0) == 0) { key = spec.substr(2); return true; }
        why = "only ./ specifiers here";
        return false;
    };
    rt.modules.fetch = [&srcs](const std::string& key, std::string& source, std::string& why) {
        auto it = srcs.find(key);
        if (it == srcs.end()) { why = "no file " + key; return false; }
        source = it->second;
        return true;
    };
    std::string why;
    if (!rt.RunModule(srcs[mainKey], mainKey, &why)) printed += "ERROR: " + why + "\n";
    return printed;
}
void ExpectModules(const std::vector<std::pair<std::string, std::string>>& files, const std::string& want) {
    const std::string got = RunModules(files, "main.js");
    const bool same = got == want + "\n";
    if (!same) std::cerr << "  modules: " << files.back().second << "\n  printed: " << got << "  expected: " << want << "\n";
    CHECK(same);
}
void ExpectModuleError(const std::vector<std::pair<std::string, std::string>>& files, const std::string& part) {
    const std::string got = RunModules(files, "main.js");
    const bool ok = got.find("ERROR: ") != std::string::npos && got.find(part) != std::string::npos;
    if (!ok) std::cerr << "  modules: " << files.back().second << "\n  printed: " << got << "  expected an error saying: " << part << "\n";
    CHECK(ok);
}

void Modules() {
    const std::pair<std::string, std::string> a = {"a.js", "export let count = 0; export function inc() { count++; } export default 'def'; export const PI = 3;"};
    ExpectModules({a, {"main.js", "import def, {count, inc, PI as pi} from './a.js'; import * as A from './a.js'; inc(); inc();"
                                  "console.log(def, count, pi, A.count, Object.keys(A).join(), A[Symbol.toStringTag], Object.isExtensible(A), Object.getPrototypeOf(A))"}},
                  "def 2 3 2 PI,count,default,inc Module false null");
    ExpectModules({a, {"b.js", "export * from './a.js'; export { PI as tau } from './a.js'; export * as ns from './a.js'; export const own = 1;"},
                   {"main.js", "import {count, tau, ns, own} from './b.js'; import * as B from './b.js'; console.log(count, tau, ns.PI, own, 'default' in B, Object.keys(B).join())"}},
                  "0 3 3 1 false PI,count,inc,ns,own,tau");
    ExpectModules({{"c1.js", "import {two} from './c2.js'; export function one() { return 1; } export const fromTwo = () => two();"},
                   {"c2.js", "import {one} from './c1.js'; export function two() { return one() + 1; }"},
                   {"main.js", "import {fromTwo} from './c1.js'; console.log(fromTwo())"}},
                  "2");
    ExpectModules({{"d1.js", "import './d2.js'; export let x = 1;"},
                   {"d2.js", "import {x} from './d1.js'; try { x; } catch (e) { console.log(e.name); }"},
                   {"main.js", "import {x} from './d1.js'; console.log(x)"}},
                  "ReferenceError\n1");
    ExpectModules({{"w.js", "export let v = 'before'; console.log('w start'); await null; v = 'after'; console.log('w end');"},
                   {"main.js", "import {v} from './w.js'; console.log(v); const x = await Promise.resolve(5); console.log(x);"}},
                  "w start\nw end\nafter\n5");
    ExpectModules({{"main.js", "console.log(import.meta.url, typeof import.meta, import.meta === import.meta, (() => import.meta.url)())"}},
                  "main.js object true main.js");
    ExpectModules({a, {"main.js", "import * as A from './a.js'; const d = Object.getOwnPropertyDescriptor(A, 'count');"
                                  "console.log(d.value, d.writable, d.enumerable, d.configurable, Reflect.set(A, 'count', 1), Reflect.deleteProperty(A, 'count'), Reflect.deleteProperty(A, 'zz'), Reflect.ownKeys(A).length)"}},
                  "0 true true false false false true 5");
    ExpectModules({a, {"p.js", "console.log('p ran'); export const q = 1;"},
                   {"main.js", "import('./p.js').then(m => console.log('got', m.q)); console.log('sync'); const m = await import('./a.js'); console.log(m.PI, m.default);"
                               "try { await import('./nope.js'); } catch (e) { console.log(e.name); }"}},
                  "sync\np ran\ngot 1\n3 def\nTypeError");
    ExpectModules({{"e.js", "throw new Error('boom');"},
                   {"main.js", "try { await import('./e.js'); } catch (e) { console.log('1', e.message); } try { await import('./e.js'); } catch (e) { console.log('2', e.message); }"}},
                  "1 boom\n2 boom");
    ExpectModules({{"g.js", "export default function () { return 'anon'; } export class K { static k() { return 'k'; } }"},
                   {"h.js", "export default class { static who() { return 'h'; } }"},
                   {"main.js", "import f, {K} from './g.js'; import H from './h.js'; console.log(f(), f.name, K.k(), H.who(), H.name)"}},
                  "anon default k h default");
    ExpectModules({{"s.js", "const a = 1, b = 2; export { a as 'with space', b as default };"},
                   {"main.js", "import { 'with space' as x, default as y } from './s.js'; export { x }; console.log(x, y)"}},
                  "1 2");
    // errors: link errors are SyntaxErrors; a missing file is the host's message; a module that throws fails the run
    ExpectModuleError({a, {"main.js", "import {nope} from './a.js';"}}, "SyntaxError");
    ExpectModuleError({{"main.js", "import x from './missing.js';"}}, "no file missing.js");
    ExpectModuleError({{"x.js", "export const v = 1;"}, {"y.js", "export const v = 2;"}, {"z.js", "export * from './x.js'; export * from './y.js';"},
                       {"main.js", "import {v} from './z.js';"}}, "SyntaxError");
    ExpectModuleError({a, {"main.js", "import {count} from './a.js'; count = 5;"}}, "TypeError");
    ExpectModuleError({{"main.js", "export const a = 1; export {a};"}}, "SyntaxError");
    ExpectModuleError({{"main.js", "export {notDeclared};"}}, "SyntaxError");
    ExpectModuleError({{"main.js", "return 1;"}}, "SyntaxError");
    ExpectModuleError({{"main.js", "import {a} from './a.js'; import {a} from './a.js';"}, a}, "SyntaxError");
    ExpectModuleError({{"e.js", "throw new Error('boom');"}, {"main.js", "import './e.js'; console.log('not reached');"}}, "boom");
    ExpectModuleError({a, {"main.js", "import * as A from './a.js'; A.count = 1;"}}, "TypeError");
    ExpectError("export {a} from 'x';", "SyntaxError");   // a classic script has no import or export lists
    // hostile: long import chains and re-export chains, star cycles, a huge graph: errors or results, never a crash or a hang
    {
        std::vector<std::pair<std::string, std::string>> chain;
        for (int i = 0; i < 3000; ++i) chain.push_back({"m" + std::to_string(i) + ".js", "import {v} from './m" + std::to_string(i + 1) + ".js'; export const w" + std::to_string(i) + " = v;"});
        chain.push_back({"m3000.js", "export const v = 7; export const w3000 = 0;"});
        for (int i = 0; i < 3000; ++i) chain[(std::size_t)i].second = "export * from './m" + std::to_string(i + 1) + ".js';";
        chain.push_back({"main.js", "import {v} from './m0.js'; console.log(v)"});
        CHECK(RunModules(chain, "main.js").find("ERROR: ") != std::string::npos);   // 3000 star re-exports deep: too deep, an error
        std::vector<std::pair<std::string, std::string>> flat;
        for (int i = 0; i < 2000; ++i) flat.push_back({"n" + std::to_string(i) + ".js", "import './n" + std::to_string(i + 1) + ".js'; export const n = " + std::to_string(i) + ";"});
        flat.push_back({"n2000.js", "globalThis.deepest = 1;"});
        flat.push_back({"main.js", "import {n} from './n0.js'; console.log(n, globalThis.deepest)"});
        CHECK(RunModules(flat, "main.js") == "0 1\n");   // a 2000-long import chain loads, links and runs (no deep recursion)
    }
    ExpectModuleError({{"s1.js", "export * from './s2.js';"}, {"s2.js", "export * from './s1.js';"}, {"main.js", "import {nope} from './s1.js';"}}, "SyntaxError");
    ExpectModules({{"s1.js", "export * from './s2.js'; export const one = 1;"}, {"s2.js", "export * from './s1.js'; export const two = 2;"},
                   {"main.js", "import * as S from './s1.js'; console.log(Object.keys(S).join())"}},
                  "one,two");
    ExpectModules({{"main.js", "import * as self from './main.js'; export let x = 1; console.log(self.x, self.x === x);"}}, "1 true");   // a module may import itself
    CHECK(RunModules({{"p.js", "export const q = 1;"}, {"main.js", "for (;;) await import('./p.js');"}}, "main.js", 2'000'000)
              .find("budget") != std::string::npos);
    // a collection at every safe point: the module records, their cells, namespaces and waiting evaluations stay alive
    CHECK(RunModules({a, {"w.js", "export const list = []; for (let i = 0; i < 200; i++) list.push({i}); await null; list.push({i: 200});"},
                      {"main.js", "import {list} from './w.js'; import * as A from './a.js'; const m = await import('./a.js'); let s = 0; for (const o of list) s += o.i;"
                                  "console.log(s, m === A, A.PI)"}},
                     "main.js", 50'000'000, true) == "20100 true 3\n");
    // mutated module graphs: syntax errors, link errors or results, never a crash (ASan / UBSan run this too)
    std::mt19937 rng(777);
    const char* mods[] = {"export let v = 1; export function f() { return v++; } export default class { #p = 1; }",
                          "export * from './a.js'; export { v as w } from './a.js'; import * as ns from './a.js'; export { ns };",
                          "import d, {f, v} from './a.js'; import {w, ns} from './b.js'; await null; f(); console.log(v, w, typeof d, ns.v, import.meta.url);"};
    int ran = 0;
    for (int i = 0; i < 300; ++i) {
        std::string srcs[3] = {mods[0], mods[1], mods[2]};
        std::string& t = srcs[rng() % 3];
        for (int k = 0, n = 1 + (int)(rng() % 3); k < n && !t.empty(); ++k) {
            const std::size_t at = rng() % t.size();
            if (rng() % 2) t.erase(at, 1 + rng() % 4);
            else t.insert(at, std::string(1, "{}();,*'.#\n"[rng() % 11]));
        }
        RunModules({{"a.js", srcs[0]}, {"b.js", srcs[1]}, {"main.js", srcs[2]}}, "main.js", 2'000'000);
        ++ran;
    }
    CHECK(ran == 300);
}

// structuredClone (HTML Standard 2.7.3 StructuredSerializeInternal / 2.7.6 StructuredDeserialize, 2.7.4 with transfer)
// over the engine's own types; shared references and cycles are kept; what can not be cloned is a DataCloneError.
void StructuredClone() {
    Expect("const o = {a: 1, b: [1, 2, {c: 'x'}], d: new Date(5), r: /x/gi, m: new Map([[1, {z: 1}]]), s: new Set([1, 'a']), n: null, u: undefined, big: 10n}; o.self = o;"
           "const c = structuredClone(o); console.log(c !== o, c.self === c, c.b[2].c, c.d.getTime(), c.r.source, c.r.flags, c.m.get(1).z, c.s.has('a'), c.n, c.u, c.big, 'u' in c, c.d instanceof Date)",
           "true true x 5 x gi 1 true null undefined 10n true true");
    Expect("const x = {}; const c = structuredClone({p: x, q: x}); console.log(c.p === c.q, c.p !== x)", "true true");
    // object keys and values in a Map push new frames while the Map's frame is read (ASan found a dangling reference here)
    Expect("const m = new Map(); for (let i = 0; i < 50; i++) m.set({i}, [i]); const c = structuredClone(m); let s = 0; for (const [k, v] of c) s += k.i + v[0]; console.log(s, c.size)",
           "2450 50");
    Expect("const b = new ArrayBuffer(4); const u = new Uint8Array(b); u[0] = 9; const v = new Uint16Array(b, 2, 1); const c = structuredClone({u, v});"
           "console.log(c.u[0], c.u.buffer === c.v.buffer, c.v.byteOffset, c.u.buffer !== b, c.u instanceof Uint8Array, new DataView(c.u.buffer).getUint8(0))",
           "9 true 2 true true 9");
    Expect("const b = new ArrayBuffer(8); new Uint8Array(b)[1] = 3; const c = structuredClone(b, {transfer: [b]}); console.log(b.detached, b.byteLength, c.byteLength, new Uint8Array(c)[1])",
           "true 0 8 3");
    Expect("const e = new RangeError('bad'); e.extra = 1; const c = structuredClone(e); console.log(c instanceof RangeError, c.message, c.name, c.extra, c !== e)",
           "true bad RangeError undefined true");
    Expect("console.log(structuredClone(1), structuredClone('s'), structuredClone(new String('w')) instanceof String, typeof structuredClone(Object(1n)), 1 / structuredClone(-0), structuredClone())",
           "1 s true object -Infinity undefined");
    Expect("class P { constructor() { this.x = 1; } get y() { return 2; } } const c = structuredClone(new P()); console.log(c instanceof P, c.x, c.y, Object.getPrototypeOf(c) === Object.prototype)",
           "false 1 undefined true");
    Expect("const a = [1, , 3]; a.k = 'v'; const c = structuredClone(a); console.log(c.length, 1 in c, c[2], c.k, Array.isArray(c))", "3 false 3 v true");
    Expect("const log = []; const o = { get a() { log.push('a'); return {get b() { log.push('b'); return 1; }}; }, get c() { log.push('c'); return 2; } }; structuredClone(o); console.log(log.join())",
           "a,b,c");   // depth first, as serialization reads them
    ExpectError("structuredClone(() => 1)", "DataCloneError");
    ExpectError("structuredClone({a: Symbol('s')})", "DataCloneError");
    ExpectError("structuredClone(new Proxy({}, {}))", "DataCloneError");
    ExpectError("structuredClone(new WeakMap())", "DataCloneError");
    ExpectError("structuredClone(Promise.resolve(1))", "DataCloneError");
    ExpectError("const b = new ArrayBuffer(2); b.transfer(); structuredClone(b)", "DataCloneError");
    ExpectError("const b = new ArrayBuffer(2); structuredClone(1, {transfer: [b, b]})", "DataCloneError");
    ExpectError("structuredClone(1, {transfer: [{}]})", "DataCloneError");
    ExpectError("structuredClone(new SharedArrayBuffer(2))", "DataCloneError");
    ExpectError("structuredClone({get a() { throw new TypeError('from a getter'); }})", "from a getter");
    // hostile: very deep nesting is cloned without native recursion; an endless cloning loop stops at the budget
    Expect("let a = []; for (let i = 0; i < 100000; i++) a = [a]; const c = structuredClone(a); let d = 0; for (let x = c; x.length; x = x[0]) d++; console.log(d)", "100000");
    CHECK(Run("const o = {a: [1, 2, 3], m: new Map([[1, 2]])}; for (;;) structuredClone(o);", false, 2'000'000).find("budget") != std::string::npos);
    CHECK(Run("let s = 0; for (let i = 0; i < 200; i++) { const c = structuredClone({i, l: [i, {i}], m: new Map([[i, new Set([i])]]), t: new Int32Array([i])}); s += c.l[1].i + c.t[0]; } console.log(s)", true) ==
          "39800\n");
}

// Classic page scripts are sloppy code where assigning an undeclared name makes a global (ECMA-262 6.2.5.6 PutValue
// step 5.b; React's streaming markup does `$RB=[]`). Runtime::sloppyScripts turns that on (the browser); game scripts
// keep the default (everything strict). "use strict" and class bodies stay strict either way.
void SloppyGlobals() {
    auto runSloppy = [](const std::string& src) {
        Runtime rt;
        rt.sloppyScripts = true;
        std::string printed, why;
        rt.printSink = [&printed](const std::string& line) { printed += line + "\n"; };
        if (!rt.Run(src, "page.js", &why)) printed += "ERROR: " + why + "\n";
        return printed;
    };
    CHECK(runSloppy("$RB = []; $RB.push(1); function f() { made = 2; } f(); console.log($RB.length, made, globalThis.made, typeof $RB)") ==
          "1 2 2 object\n");
    CHECK(runSloppy("for (k = 0; k < 2; k++) {} console.log(k)") == "2\n");
    CHECK(runSloppy("'use strict'; x = 1;").find("ReferenceError") != std::string::npos);
    CHECK(runSloppy("function g() { 'use strict'; y = 1; } g();").find("ReferenceError") != std::string::npos);
    CHECK(runSloppy("function g() { 'use strict'; return () => { z = 1; }; } g()();").find("ReferenceError") != std::string::npos);
    CHECK(runSloppy("class C { m() { w = 1; } } new C().m();").find("ReferenceError") != std::string::npos);
    CHECK(runSloppy("('use strict'); q = 3; console.log(q)") == "3\n");   // a parenthesized string is not a directive
    // the default (game scripts): still strict
    ExpectError("undeclaredGlobal = 1;", "ReferenceError");
}

// Runtime::Run reports every failure as a false return: a memory stop while compiling (a script run from inside a
// host function, with the heap full) used to escape as a JsTerminate exception.
void RunNeverThrows() {
    Runtime rt;
    std::string outerErr, innerErr;
    bool innerOk = true, escaped = false;
    struct Ctx { std::string* err; bool* ok; bool* escaped; };
    Ctx ctx{&innerErr, &innerOk, &escaped};
    rt.userData = &ctx;
    std::string big = "const a = [";
    for (int i = 0; i < 40000; ++i) big += "'s" + std::to_string(i) + "',";
    big += "];";
    static std::string s_big;
    s_big = big;
    rt.SetGlobal("runInner", Value::Obj(rt.NewNative([](Runtime& r, CallArgs&) {
        Ctx* c = static_cast<Ctx*>(r.userData);
        try {
            *c->ok = r.Run(s_big, "inner.js", c->err);
        } catch (...) {
            *c->escaped = true;
        }
        return Value();
    }, "runInner", 0)));
    rt.memoryLimit = rt.BytesInUse() + (256u << 10);
    bool ok = false;
    try {
        ok = rt.Run("runInner();", "outer.js", &outerErr);
    } catch (...) {
        escaped = true;
    }
    (void)ok;
    CHECK(!escaped);
    CHECK(!innerOk);
    if (innerErr.find("memory") == std::string::npos) std::cerr << "  inner error: " << innerErr << "\n";
    CHECK(innerErr.find("memory") != std::string::npos);
}

struct Hostile {
    const char* src;
    const char* want;   ///< part of the error, "" for any error, "OK" when it must finish without one
};

// Hostile one-liners: each stops within the budget with a clear error, never freezes or crashes.
void HostileOneLiners() {
    static const char deep[] =
        "x = ((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((("
        "((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((1)))))"
        "))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))"
        "))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))";
    const Hostile cases[] = {
        {"while (1) {}", "instruction budget"},
        {"for (;;) { try { throw 1; } catch (e) {} }", "instruction budget"},
        {"for (;;) { try { null.x; } catch (e) {} }", "instruction budget"},
        {"let s = 'x'; while (true) s += s;", ""},
        {"'x'.repeat(1e9)", "RangeError"},
        {"'ab'.repeat(2 ** 27)", ""},
        {"let a = []; while (1) a.push(a.length);", ""},
        {"[].concat.apply([], new Array(1e8))", "RangeError"},
        {"new Array(2 ** 31).join('x')", "instruction budget"},
        {"let a = new Array(5e6).fill(0); a.sort((x, y) => x - y)", "instruction budget"},
        {"function f() { f(); } f()", "RangeError"},
        {"function f() { return [1].map(f); } f()", "RangeError"},
        {"let o = {}; o.o = o; JSON.stringify(o)", "TypeError"},
        {"JSON.parse('['.repeat(100000))", "SyntaxError"},
        {"eval('1')", "EvalError"},
        {"Function('return 1')()", "EvalError"},
        {"let p = Promise.resolve(); (function g() { p = p.then(g); })()", "instruction budget"},
        {"async function f() { while (1) await 0; } f()", "instruction budget"},
        {"function* g() { while (1) yield; } for (const x of g());", "instruction budget"},
        {"let s = ''; for (let i = 0; i < 1e9; i++) s += 'ab'", ""},
        {"new Array(1e7).fill(1).map(x => x)", "instruction budget"},
        {"let a = [1]; for (;;) a = [a]", ""},
        {"'x'.padStart(2 ** 30)", "RangeError"},
        {"Array.from({length: 1e9})", "RangeError"},
        {"[...Array(1e8).keys()]", "instruction budget"},
        {"let m = new Map(); for (let i = 0; ; i++) m.set(i, i)", ""},
        {"let o = {}; for (let i = 0; ; i++) o['k' + i] = i", ""},
        {"const a = []; a.length = 4294967295; a.sort();", "RangeError"},
        {"let a = []; a[0] = a; a.flat(Infinity)", "RangeError"},
        {"let a = []; a[0] = a; String(a) + JSON.stringify([a.join()])", "OK"},
        {deep, "nested too deeply"},
        {"Object.defineProperty(Array.prototype, 0, { get() { return 1; } }); [,].sort()", "TypeError"},
        {"class A extends null {} new A()", "TypeError"},
        {"const big = 'x'.repeat(1 << 20); let arr = []; for (;;) arr.push(big + arr.length)", ""},
        {"let s = 'a'.repeat(1 << 16); for (;;) s = s.split('').reverse().join('')", "instruction budget"},
        {"Array.prototype[Symbol.iterator] = function* () { while (1) yield 1; }; [...[1]]", "instruction budget"},
        {"const o = { get x() { return this.x; } }; o.x", "RangeError"},
        {"const o = { valueOf() { return o + 1; } }; o + 1", "RangeError"},
        {"let a = [1, 2, 3]; a.sort(() => { a.push(1); return 1; })", "OK"},
        {"/(a+)+$/.test('a'.repeat(40) + 'b')", "instruction budget"},              // catastrophic backtracking
        {"/(x|x)*y/.test('x'.repeat(60))", "instruction budget"},
        {"/(a*)*b/.test('a'.repeat(5000))", ""},                                  // empty-loop check, then budget or a result
        {"'ab'.repeat(1e6).replace(/(a)(b)/g, '$2$1').length", "OK"},
        {"'x'.repeat(1 << 16).split(/(?:)/).length", "OK"},
        {"new RegExp('('.repeat(5000))", "SyntaxError"},
        {"new RegExp('a{1,100000}'.repeat(10))", "SyntaxError"},
        {"let r = /a/g; for (;;) r.exec('aaaa')", "instruction budget"},
        {"Promise.resolve().then(function f() { return Promise.resolve().then(f); })", ""},   // budget or memory, whichever first
    };
    for (const Hostile& h : cases) {
        auto t0 = std::chrono::steady_clock::now();
        std::string out = Run(h.src, false, 2'000'000, 64u << 20);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        bool okRun = std::string(h.want) == "OK";
        bool stopped = okRun ? out.find("ERROR") == std::string::npos : out.find("ERROR: ") != std::string::npos;
        bool right = okRun || !*h.want || out.find(h.want) != std::string::npos;
        if (!stopped || !right || ms > 10000) std::cerr << "  hostile: " << h.src << "\n    -> " << out << "    (" << ms << " ms)\n";
        CHECK(stopped);
        CHECK(right);
        CHECK(ms < 10000);
    }
}

// The memory limit stops a script that keeps everything it makes.
void MemoryLimit() {
    std::string out = Run("const keep = []; for (;;) keep.push(new Array(1000).fill(keep.length));", false, 0, 24u << 20);
    if (out.find("more memory than allowed") == std::string::npos) std::cerr << "  memory: " << out;
    CHECK(out.find("more memory than allowed") != std::string::npos);
    // garbage that is not kept is collected, so the same work with nothing kept finishes
    out = Run("let n = 0; for (let i = 0; i < 20000; i++) { const a = new Array(1000).fill(i); n += a.length; } console.log(n)", false, 0, 24u << 20);
    if (out != "20000000\n") std::cerr << "  memory 2: " << out;
    CHECK(out == "20000000\n");
}

// The collector at every safe point, with library calls that call back while they hold values (the class of
// bug the Lua review found in table.sort): sort, map, reduce, JSON revivers, Map.forEach, getters, spread.
// A heap that stays close to its limit must not make the collector run at every safe point (each run walks the
// whole heap): a page with ~14.7 MB of live data under a 16 MB limit used to collect on every loop turn and seemed hung.
void NearFullHeap() {
    Runtime rt;
    rt.memoryLimit = 16u << 20;
    rt.SetBudget(50'000'000);
    std::string err;
    bool ok = rt.Run("const keep = []; for (let i = 0; i < 460; i++) keep.push('x'.repeat(16000) + i);"   // ~14.7 MB of UTF-16
                     "let n = 0; for (let i = 0; i < 20000; i++) { const o = {i}; n += o.i & 1; } globalThis.n = n;", "full.js", &err);
    if (!ok) std::cerr << "  near full: " << err << "\n";
    CHECK(ok);
    if (rt.Collections() >= 200) std::cerr << "  near full: " << rt.Collections() << " collections\n";
    CHECK(rt.Collections() < 200);
    // over the limit, the host can still make values between calls (no exception escapes); the next call stops
    bool threw = false;
    try {
        for (int i = 0; i < 200; ++i) rt.NewStringUtf8(std::string(20000, 'h'));
        rt.NewObject();
    } catch (...) {
        threw = true;
    }
    CHECK(!threw);
    CHECK(!rt.Run("const more = 'y'.repeat(100000) + 'z';", "after.js", &err));
    CHECK(err.find("more memory than allowed") != std::string::npos);
}

void Rooting() {
    const char* src =
        "const a = []; for (let i = 0; i < 200; i++) a.push({v: (i * 37) % 101, s: 'x' + i});\n"
        "a.sort((x, y) => { const junk = [x.s + y.s, {t: 1}]; if (junk.length > 5) a.length = 0; return x.v - y.v; });\n"
        "let okSort = true; for (let i = 1; i < a.length; i++) if (a[i - 1].v > a[i].v) okSort = false;\n"
        "const m = a.map(o => ({w: o.s + '!'})).filter(o => o.w.length > 2).reduce((s, o) => s + o.w.length, 0);\n"
        "const j = JSON.parse(JSON.stringify(a), (k, v) => typeof v === 'string' ? v + '?' : v);\n"
        "const mp = new Map(a.map(o => [o.s, o])); let cnt = 0; mp.forEach((v, k) => { mp.delete(k); cnt++; if (cnt < 300) mp.set(k + 'n', {}); });\n"
        "const g = { get big() { return Array.from({length: 50}, (_, i) => 'g' + i); } }; const sp = [...g.big, ...'abc'];\n"
        "function* gen() { for (let i = 0; i < 50; i++) yield {i, s: String(i)}; } const gs = [...gen()].map(o => o.s).join('');\n"
        "console.log(okSort, a.length, m, j[0].s.endsWith('?'), cnt, sp.length, gs.length);\n";
    std::string normal = Run(src, false);
    std::string stressed = Run(src, true);
    if (normal != stressed || normal.find("ERROR") != std::string::npos) std::cerr << "  normal: " << normal << "  stress: " << stressed;
    CHECK(normal == stressed);
    CHECK(normal.find("true 200") == 0);
}

// The host API: CallHost, refs, globals, host classes with get / set hooks.
double g_boxValue = 1;
void HostApi() {
    Runtime rt;
    std::string out, err;
    rt.printSink = [&](const std::string& s) { out += s + "\n"; };
    HostClass box;
    box.name = "Box";
    box.get = [](Runtime&, HostObj*, String* k, Value& o) {
        if (Utf16To8(k->s) != "v") return false;
        o = Value::Num(g_boxValue);
        return true;
    };
    box.set = [](Runtime& rt, HostObj*, String* k, const Value& v) {
        if (Utf16To8(k->s) != "v") rt.ThrowType("Box has only v");
        g_boxValue = rt.ToNumber(v);
        return true;
    };
    std::uint32_t cls = rt.AddHostClass(box);
    rt.SetGlobal("box", Value::Obj(rt.NewHost(cls)));
    Value exported;
    bool ran = rt.Run("box.v = box.v + 41; console.log(box.v, `${box.v}`);\n"
                      "export default function twice(x) { return x * 2; }", "h.js", &err, &exported);
    if (!ran) std::cerr << "  host: " << err << "\n";
    CHECK(ran);
    CHECK(g_boxValue == 42);
    CHECK(out == "42 42\n");
    CHECK(rt.IsCallable(exported));
    int ref = rt.Ref(exported);
    rt.Collect();
    Value r;
    CHECK(rt.CallHost(rt.GetRef(ref), Value(), {Value::Num(21)}, &r, &err));
    CHECK(r.IsNum() && r.n == 42);
    // values the host makes between calls do not pile up: 2000 calls with a fresh 2 KB string each
    rt.Collect();
    const std::size_t before = rt.BytesInUse();
    for (int i = 0; i < 2000; ++i) {
        Value arg = Value::Str(rt.NewStringUtf8(std::string(1000, 'x')));
        rt.CallHost(rt.GetRef(ref), Value(), {arg}, nullptr, &err);
    }
    rt.Collect();
    CHECK(rt.BytesInUse() < before + (512u << 10));
    CHECK(!rt.Run("box.w = 1;", "h3.js", &err));
    CHECK(err.find("Box has only v") != std::string::npos);
    rt.Unref(ref);
    // a budget stop is reported and the runtime keeps working afterwards
    rt.SetBudget(10000);
    CHECK(!rt.Run("for (;;) {}", "h4.js", &err));
    CHECK(err.find("instruction budget") != std::string::npos);
    rt.SetBudget(10000);
    CHECK(rt.Run("console.log('after');", "h5.js", &err));
    CHECK(out.find("after") != std::string::npos);
}

// Mutation fuzz: random edits of valid snippets must parse or fail cleanly, and run within the budget.
void Fuzz() {
    const char* seeds[] = {
        "let a = [1, 2, 3].map(x => x * 2).filter(x => x > 2); console.log(a.join());",
        "class A { constructor(x) { this.x = x; } get y() { return this.x + 1; } } const o = new A(1); o.y;",
        "function* g() { yield 1; yield* [2, 3]; } for (const v of g()) { if (v > 2) break; }",
        "const {a, b: [c, ...d] = [], ...e} = {a: 1, b: [2, 3, 4], f: 5}; `${a}${c}${d}`;",
        "try { JSON.parse('{\"x\": [1, 2, {\"y\": null}]}'); } catch (e) { } finally { 1; }",
        "async function f() { await 1; return 2; } f().then(v => v + 1);",
        "switch (3) { case 1: break; case 3: { let q = 1; } default: ; } outer: for (;;) { break outer; }",
        "const m = new Map([[1, 'a']]); m.set({}, []).forEach((v, k) => { typeof k; });",
        "let s = 'abc'.split('').reverse().join('').padStart(5).toUpperCase(); s.at(-1) ?? s?.x?.y;",
        "const m = 'a1b22'.replace(/(\\d+)/g, '<$1>').match(/<(?<n>\\d)+>/g); /^(?:a|b(?=c))*?[^x-z]{1,3}$/iu.test('abc');",
        "new RegExp('(\\\\w+)\\\\s*=\\\\s*(\\\\d+)', 'g').exec('x = 12; y=3').slice(1).join().split(/,|;/);",
        "class P { #x = 1; static #s = 2; #m() { return this.#x; } get #g() { return P.#s; } t(o) { return #x in o && o.#m() + this.#g; } } new P().t(new P());",
        "const b = new ArrayBuffer(8), u = new Uint16Array(b, 2, 2), d = new DataView(b); u[1] = 7; d.setInt8(0, -1); b.transfer(); u.fill(1, 0); u[0];",
        "const p = new Proxy({a: 1}, { get(t, k, r) { return Reflect.get(t, k, r); }, ownKeys: t => Reflect.ownKeys(t) }); Object.keys(p); p.a; 'a' in p;",
    };
    const char* frag[] = {"(", ")", "{", "}", "[", "]", "=>", "yield", "await", "...", "`${", "'", "\"", "/", "*", ",",
                          ";", "\n", "class", "function", "new", "super", "this", "?.", "??", "#", "\\u", "0x", "1e"};
    int iters = 400;
    if (const char* e = std::getenv("OKAY_JS_FUZZ_ITERS")) iters = std::atoi(e);
    std::mt19937 rng(12345);
    int ran = 0, failed = 0;
    for (int i = 0; i < iters; ++i) {
        std::string s = seeds[rng() % (sizeof(seeds) / sizeof(seeds[0]))];
        int edits = 1 + (int)(rng() % 4);
        for (int k = 0; k < edits && !s.empty(); ++k) {
            std::size_t at = rng() % s.size();
            switch (rng() % 4) {
                case 0: s.erase(at, 1 + rng() % 3); break;
                case 1: s.insert(at, frag[rng() % (sizeof(frag) / sizeof(frag[0]))]); break;
                case 2: s.insert(at, s.substr(rng() % s.size(), rng() % 8)); break;
                default: s[at] = (char)(32 + rng() % 95); break;
            }
        }
        std::string out = Run(s, i % 7 == 0, 200'000, 32u << 20);
        ++ran;
        if (out.find("ERROR") != std::string::npos) ++failed;
    }
    CHECK(ran == iters);
    std::cout << "  fuzz: " << ran << " runs, " << failed << " ended in an error (expected for broken input)\n";
    // Recombined programs: random lines of the conformance script (most of them call its helpers), which reach
    // the library and the machine with values the hand-written cases never combine.
    std::string conf = FileText(std::string(OKAY_SOURCE_DIR) + "/tests/javascript/conformance.js");
    std::vector<std::string> lines;
    std::string helpers;
    for (std::size_t at = 0, n = 0; at < conf.size(); ++n) {
        std::size_t e = conf.find('\n', at);
        if (e == std::string::npos) e = conf.size();
        std::string line = conf.substr(at, e - at);
        if (n < 20) helpers += line + "\n";   // the eq / ok / throws helpers at the top
        else if (line.find_first_not_of(" ") != std::string::npos) lines.push_back(line);
        at = e + 1;
    }
    int combos = iters / 4;
    for (int i = 0; i < combos && !lines.empty(); ++i) {
        std::string prog = helpers;
        int count = 5 + (int)(rng() % 40);
        for (int k = 0; k < count; ++k) prog += lines[rng() % lines.size()] + "\n";
        Run(prog, i % 5 == 0, 300'000, 32u << 20);
    }
    std::cout << "  recombined: " << combos << " programs ran\n";
}

// 15.5.5 yield* (throw and return forwarding), 14.7.5.7 / 7.4.x IteratorClose on an exception, 8.6.2 / 13.15.5.5
// (array patterns close the iterator), 15.7.10 computed field names, 13.3.7.1 super() in arrows, 13.15.2 super.x op=,
// 22.2.7.8 RegExp indices. Expected values are worked out by hand from the spec.
void LanguageGaps() {
    const std::string it = "const mk = (log, thr) => ({ [Symbol.iterator]() { return this; }, next() { return { value: log.u ? undefined : 1, done: false }; },"
                           " return() { log.push('ret'); if (thr) throw new Error('retfail'); return {}; } });\n";
    // yield*: throw reaches the inner iterator's throw
    Expect("function* inner() { try { yield 1; } catch (e) { console.log('inner caught', e); yield 'x'; } return 'r'; }"
           "function* outer() { const r = yield* inner(); console.log('r', r); }"
           "const g = outer(); g.next(); console.log(g.throw('boom').value); console.log(g.next().done);",
           "inner caught boom\nx\nr r\ntrue");
    // yield*: return reaches the inner iterator (finally blocks run, inside out)
    Expect("function* inner() { try { yield 1; } finally { console.log('inner fin'); } }"
           "function* outer() { try { yield* inner(); } finally { console.log('outer fin'); } }"
           "const g = outer(); g.next(); console.log(JSON.stringify(g.return(7)));",
           "inner fin\nouter fin\n{\"value\":7,\"done\":true}");
    // yield*: an inner iterator with no throw method is closed, then a TypeError
    Expect("const inner = { [Symbol.iterator]() { return this; }, next() { return { value: 1, done: false }; }, return() { console.log('closed'); return {}; } };"
           "function* outer() { yield* inner; } const g = outer(); g.next();"
           "try { g.throw(new Error('e')); } catch (e) { console.log(e instanceof TypeError); } console.log(g.next().done);",
           "closed\ntrue\ntrue");
    // yield*: a throw the inner generator does not catch comes out of it, and the outer can catch it
    Expect("function* inner() { yield 1; } function* outer() { try { yield* inner(); } catch (e) { console.log('outer caught', e); } yield 'after'; }"
           "const g = outer(); g.next(); console.log(g.throw('t').value);",
           "outer caught t\nafter");
    // yield*: a plain iterator's throw result is used (done: true ends the yield*)
    Expect("const inner = { [Symbol.iterator]() { return this; }, next() { return { value: 1, done: false }; }, throw(e) { return { value: 'thrown ' + e, done: true }; } };"
           "function* outer() { const v = yield* inner; console.log('v', v); yield 'z'; } const g = outer(); g.next(); console.log(g.throw('q').value);",
           "v thrown q\nz");

    // for-of: an exception in the body calls return, the body's exception wins over a throwing return
    Expect(it + "const log = []; try { for (const x of mk(log)) throw new Error('body'); } catch (e) { console.log(e.message, log.join()); }",
           "body ret");
    Expect(it + "const log = []; try { for (const x of mk(log, true)) throw new Error('body'); } catch (e) { console.log(e.message, log.join()); }",
           "body ret");
    // break: a throwing return is the error that comes out
    Expect(it + "const log = []; try { for (const x of mk(log, true)) break; } catch (e) { console.log(e.message, log.join()); }",
           "retfail ret");
    // for-of over a generator: the finally block runs when the body throws
    Expect("function* g() { try { yield 1; yield 2; } finally { console.log('fin'); } }"
           "try { for (const x of g()) throw new Error('b'); } catch (e) { console.log(e.message); }",
           "fin\nb");
    // an exception from next itself does not call return
    Expect("const log = []; const bad = { [Symbol.iterator]() { return this; }, next() { throw new Error('nx'); }, return() { log.push('ret'); return {}; } };"
           "try { for (const x of bad) {} } catch (e) { console.log(e.message, log.length); }",
           "nx 0");
    // an exception the body catches itself does not close
    Expect(it + "const log = []; let n = 0; for (const x of mk(log)) { try { throw 1; } catch (e) { n++; } if (n == 3) break; } console.log(n, log.join());",
           "3 ret");
    // nested loops: the exception closes both, inner first
    Expect("const log = []; const m = (n) => ({ [Symbol.iterator]() { return this; }, next() { return { value: 1, done: false }; }, return() { log.push(n); return {}; } });"
           "try { for (const a of m('o')) for (const b of m('i')) throw 0; } catch (e) { console.log(log.join()); }",
           "i,o");
    // for head with an outer variable
    Expect(it + "const log = []; let q; try { for (q of mk(log)) throw new Error('b'); } catch (e) { console.log(e.message, log.join()); }",
           "b ret");
    // a return that is not callable is a TypeError on break
    Expect("const o = { [Symbol.iterator]() { return this; }, next() { return { value: 1, done: false }; }, return: 5 };"
           "try { for (const x of o) break; } catch (e) { console.log(e instanceof TypeError); }",
           "true");
    // a return that gives a non-object is a TypeError after a break, but the body's exception still wins
    Expect("const o = { [Symbol.iterator]() { return this; }, next() { return { value: 1, done: false }; }, return() { return 1; } };"
           "try { for (const x of o) break; } catch (e) { console.log(e instanceof TypeError); }"
           "try { for (const x of o) throw new Error('b'); } catch (e) { console.log(e.message); }",
           "true\nb");
    // for await closes with the exception too
    Expect("const log = []; const o = { [Symbol.asyncIterator]() { return this; }, next() { return Promise.resolve({ value: 1, done: false }); }, return() { log.push('aret'); return Promise.resolve({}); } };"
           "(async () => { try { for await (const x of o) throw new Error('b'); } catch (e) { console.log(e.message, log.join()); } })();",
           "b aret");

    // array destructuring closes an iterator that is not used up, and one whose default throws
    Expect(it + "const log = []; const [a] = mk(log); console.log(a, log.join());", "1 ret");
    Expect(it + "const log = []; log.u = true; try { const [a, b = (() => { throw new Error('d'); })()] = mk(log); } catch (e) { console.log(e.message, log.join()); }",
           "d ret");
    // ... and the throwing return does not hide the original error
    Expect(it + "const log = []; log.u = true; try { const [a, b = (() => { throw new Error('d'); })()] = mk(log, true); } catch (e) { console.log(e.message, log.join()); }",
           "d ret");
    // an assignment pattern whose target throws closes the iterator too
    Expect(it + "const log = []; const o = { set p(v) { throw new Error('set'); } }; try { [o.p] = mk(log); } catch (e) { console.log(e.message, log.join()); }",
           "set ret");
    // a rest element drains the iterator: no close; an iterator that reports done is not closed
    Expect("const log = []; const o = { [Symbol.iterator]() { return this; }, i: 0, next() { return this.i < 2 ? { value: this.i++, done: false } : { done: true }; }, return() { log.push('ret'); return {}; } };"
           "const [x, ...r] = o; console.log(x, r.join(), log.length); o.i = 0; const [p, q, s] = o; console.log(p, q, s, log.length);",
           "0 1 0\n0 1 undefined 0");
    // a function parameter pattern closes as well
    Expect(it + "const log = []; (function ([a]) { console.log(a, log.join()); })(mk(log));", "1 ret");

    // computed class field names: evaluated once, at definition time, in order with the other computed keys
    Expect("const log = []; const k = (n) => { log.push('k' + n); return 'f' + n; };"
           "class A { [k(1)] = 1; static [k(2)] = 2; [k(3)] = log.push('init3'); m() {} [k(4)]() {} }"
           "console.log(log.join()); const a = new A(); console.log(a.f1, A.f2, a.f3, log.join()); new A(); console.log(log.length);",
           "k1,k2,k3,k4\n1 2 5 k1,k2,k3,k4,init3\n6");
    // the key is converted with ToPropertyKey once (not per instance)
    Expect("let n = 0; const key = { toString() { n++; return 'kk'; } }; class A { [key] = 7; } new A(); new A(); const a = new A(); console.log(n, a.kk);",
           "1 7");
    // symbols, numbers
    Expect("const s = Symbol('s'); class A { [s] = 1; [1 + 1] = 'two'; static [s] = 9; } const a = new A(); console.log(a[s], a[2], A[s], Object.keys(a).join());",
           "1 two 9 2");
    // a computed key may not use the class's own binding (TDZ)
    Expect("try { class C { [C.name] = 1; } } catch (e) { console.log(e.name); }", "ReferenceError");
    // a computed key throwing stops the definition
    Expect("try { class C { [(() => { throw new Error('k'); })()] = 1; } } catch (e) { console.log(e.message); }", "k");
    // the instance field value sees this; the static value sees the class as this; fields keep definition order
    Expect("class A { ['a' + 'b'] = this.constructor.name; static ['s' + 1] = this.name; ['c'] = 3; } const a = new A(); console.log(a.ab, A.s1, Object.keys(a).join());",
           "A A ab,c");
    // an anonymous function value takes the computed key as its name
    Expect("const k = 'fn'; class A { [k] = function () {}; static [k + 's'] = () => {}; } console.log(new A().fn.name, A.fns.name);", "fn fns");
    // computed fields beside private fields and computed accessors
    Expect("const k = 'v'; class A { #p = 1; [k] = this.#p + 1; get [k + 'g']() { return this[k] * 10; } } console.log(new A().vg);", "20");

    // super() inside an arrow in a derived constructor
    Expect("class B { constructor() { this.b = 1; this.nt = new.target.name; } } class D extends B { constructor() { const f = () => super(); f(); this.d = 2; } }"
           "const d = new D(); console.log(d.b, d.d, d.nt);",
           "1 2 D");
    Expect("class B { constructor(x) { this.x = x; } } class D extends B { constructor() { const f = () => () => super(41); f()(); this.y = this.x + 1; } }"
           "console.log(new D().y);",
           "42");
    Expect("class B {} class D extends B { constructor() { const f = () => { super(); return this; }; const g = () => this; const r = f(); console.log(r === g()); } } new D();",
           "true");
    // calling it twice is a ReferenceError (this is already bound); using this before is one too
    Expect("class B {} class D extends B { constructor() { const f = () => super(); f(); try { f(); } catch (e) { console.log(e.name); } } } new D();",
           "ReferenceError");
    Expect("class B {} class D extends B { constructor() { const f = () => this; try { f(); } catch (e) { console.log(e.name); } super(); } } new D();",
           "ReferenceError");
    // a constructor that never calls super is still an error
    Expect("class B {} class D extends B { constructor() { const f = () => super(); } } try { new D(); } catch (e) { console.log(e.name); }",
           "ReferenceError");
    Expect("class B { constructor() { this.z = 3; } } class D extends B { constructor() { (() => super())(); } } console.log(new D().z, new D() instanceof D);",
           "3 true");
    // super() outside a derived constructor is a syntax error
    ExpectError("class B {} class D extends B { m() { const f = () => super(); } }", "super");
    ExpectError("function f() { return () => super(); }", "super");

    // super.x with compound assignment and update, through getters and setters (receiver is this)
    Expect("class P { get x() { return this._x; } set x(v) { this._x = v; this.setBy = 'P'; } }"
           "class C extends P { m() { super.x = 5; super.x += 3; const r = super.x++; return [this._x, r, this.setBy, Object.hasOwn(this, 'x')]; } }"
           "console.log(new C().m().join());",
           "9,8,P,false");
    Expect("class P { get x() { return this._x; } set x(v) { this._x = v; } }"
           "class C extends P { m() { this._x = 2; const a = ++super.x; const b = super.x--; const c = (super.x *= 7); const d = (super.x **= 2); return [a, b, c, d, this._x]; } }"
           "console.log(new C().m().join());",
           "3,3,14,196,196");
    // a data property on the prototype is read through it and written on the receiver
    Expect("class P {} P.prototype.y = 10; class C extends P { m() { super.y += 1; return [this.y, P.prototype.y, Object.hasOwn(this, 'y')]; } }"
           "console.log(new C().m().join());",
           "11,10,true");
    // computed key evaluated once; logical assignments short-circuit
    Expect("const log = []; class P { get v() { log.push('get'); return 0; } set v(x) { log.push('set' + x); } } const key = () => { log.push('key'); return 'v'; };"
           "class C extends P { m() { super[key()] += 5; super[key()] ||= 7; super[key()] &&= 1; super[key()] ??= 9; } } new C().m(); console.log(log.join());",
           "key,get,set5,key,get,set7,key,get,key,get");
    // static methods: super is the parent class
    Expect("class P { static get s() { return this._s; } static set s(v) { this._s = v; } } class C extends P { static m() { this._s = 1; super.s += 4; return this._s; } }"
           "console.log(C.m(), Object.hasOwn(C, '_s'), Object.hasOwn(P, '_s'));",
           "5 true false");
    // object literal methods: super is the object's prototype, this the object
    Expect("const base = { get g() { return this.q; }, set g(v) { this.q = v; } }; const o = { __proto__: base, q: 1, m() { super.g += 10; return this.q; } }; console.log(o.m());",
           "11");
    // inside an arrow in a method
    Expect("class P { get x() { return this._x; } set x(v) { this._x = v; } } class C extends P { m() { this._x = 3; const f = () => { super.x += 1; return super.x++; }; return [f(), this._x]; } }"
           "console.log(new C().m().join());",
           "4,5");
    // a read-only data property on the prototype: the set is a TypeError in strict code
    Expect("class P {} Object.defineProperty(P.prototype, 'r', { value: 1, writable: false }); class C extends P { m() { try { super.r += 1; } catch (e) { console.log(e.name); } } } new C().m();",
           "TypeError");

    // RegExp d flag
    Expect("const m = /a(b)?(?<n>c)/d.exec('xac'); console.log(JSON.stringify(m.indices), m.indices.groups.n.join(), Array.isArray(m.indices), m.index);",
           "[[1,3],null,[2,3]] 2,3 true 1");
    Expect("const m = /a(b)/.exec('ab'); console.log(m.indices, /a/d.hasIndices, /a/.hasIndices, /a/gd.flags, /a/dgimsuy.flags);",
           "undefined true false dg dgimsuy");
    Expect("const m = /(a)/d.exec('a'); console.log('groups' in m.indices, m.indices.groups, m.indices.length);", "true undefined 2");
    Expect("const m = /(?<x>a)|(?<y>b)/d.exec('b'); console.log(JSON.stringify(m.indices), m.indices.groups.x, m.indices.groups.y.join(), Object.keys(m.indices.groups).join());",
           "[[0,1],null,[0,1]] undefined 0,1 x,y");
    Expect("const r = /(?<=x)(\\w)/dg; r.lastIndex = 2; const m = r.exec('axbxc'); console.log(JSON.stringify(m.indices), r.lastIndex);",
           "[[2,3],[2,3]] 3");
    Expect("const m = /()/d.exec('ab'); console.log(JSON.stringify(m.indices));", "[[0,0],[0,0]]");
    Expect("const m = /(\\u{1F600})(b)/du.exec('x\\u{1F600}b'); console.log(JSON.stringify(m.indices), m.index);", "[[1,4],[1,3],[3,4]] 1");
    Expect("const re = /(?<w>b+)/dg; const all = [...'abbcb'.matchAll(re)].map(m => JSON.stringify(m.indices) + m.indices.groups.w.join('-')); console.log(all.join(' '));",
           "[[1,3],[1,3]]1-3 [[4,5],[4,5]]4-5");
    Expect("const m = /(?<n>a)/d.exec('a'); console.log(Object.getPrototypeOf(m.indices.groups), Object.getPrototypeOf(m.indices) === Array.prototype, Object.keys(m).join());",
           "null true 0,1,index,input,groups,indices");
    Expect("console.log(RegExp.prototype.hasIndices); try { Object.getOwnPropertyDescriptor(RegExp.prototype, 'hasIndices').get.call({}); } catch (e) { console.log(e.name); }",
           "undefined\nTypeError");
    Expect("console.log(/a/d.exec('b'));", "null");
}

} // namespace

int main() {
    RUN_SUITE("js_core");
    Operators();
    Closures();
    Prototypes();
    Library();
    Exceptions();
    Generators();
    LanguageGaps();
    SyntaxErrors();
    ForInHeads();
    ProtoLiteral();
    Dates();
    UriFunctions();
    WeakCollections();
    TypedArrays();
    IteratorHelpers();
    ArrayFromAsync();
    IteratorStress();
    Proxies();
    PrivateMembers();
    Modules();
    StructuredClone();
    TaggedTemplates();
    BigInts();
    RegexLookbehind();
    NewerSyntaxAndLibrary();
    IntlBasics();
    NamedFunctionExpressions();
    DynamicImport();
    SloppyGlobals();
    RunNeverThrows();
    ConformanceScript(false);
    ConformanceScript(true);
    HostileOneLiners();
    MemoryLimit();
    NearFullHeap();
    Rooting();
    HostApi();
    Fuzz();
    TEST_MAIN_RESULT();
}
