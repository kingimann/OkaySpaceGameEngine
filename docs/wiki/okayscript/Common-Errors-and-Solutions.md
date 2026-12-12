# Common Errors and Solutions

When the OkayScript compiler refuses a program, it prints each mistake with a code, and when a compiled program finds
a bug while it runs, it *panics*. This page explains how to read both, lists every error code with its real message
pattern, shows the most common mistakes with the exact compiler output and a fixed program, lists the warnings, and
lists every runtime panic message. Every refused example below is compiled by the real compiler and must give the code shown; every fixed
example is built and run.

Contents

- [Reading a compile error](#reading-a-compile-error)
- [Exit codes of the okayscript command](#exit-codes-of-the-okayscript-command)
- [All error codes](#all-error-codes)
- [Warnings](#warnings)
- [Common mistakes and fixes](#common-mistakes-and-fixes)
- [Runtime panics](#runtime-panics)
- [Other messages](#other-messages)

## Reading a compile error

```text
file.okay:LINE:COLUMN: error CODE: message
    the source line
    ^ (a caret under the column)
```

- One run reports **every independent mistake** it finds (since 2026-12-09), each in this form, the first one found
  first and the others in file order; at most 20, then a line that says how many more. A mistake that only follows
  from an earlier one is not reported: a variable whose declaration failed is not "unknown" where it is used. While
  the file does not parse, only its syntax mistakes are listed (since 2026-12-12 every broken statement of a function,
  not only the first). So fix what is listed and compile again; there may be more behind a mistake in a declaration.
- A line `did you mean \`name\`?` under the caret is the compiler's guess for an unknown name, type, field, method,
  enum case, named argument or module, or for a misspelt keyword at the start of a statement or declaration
  (`retrun`, `whiel`, `strcut`): the one known word that is close to what was written. It is only a guess.
- `--report json` prints the same as one line of JSON per mistake, for tools
  ([Compiler Commands and Options](Compiler-Commands-and-Options#how-mistakes-are-reported)).
- A line with `warning` instead of `error` (codes `OS3xxx`) does not stop the build: see [Warnings](#warnings).
- `LINE` and `COLUMN` start at 1. The column points at the token the error is about (an operator, a name, the start
  of a value).
- The file is the one with the mistake, which can be an imported module, not the file you built.
- The **code** is stable; the message text may get clearer over time. `OS1xxx` codes come from reading the text
  (lexer and parser), `OS2xxx` codes from the checker (names, types, rules), `OS3xxx` codes are warnings.
- `okayscript lsp` reports the same errors and warnings to an editor while you type.

## Exit codes of the okayscript command

| Code | Meaning |
|---|---|
| 0 | done (`check`: the program is correct, with or without warnings; `build`: the file was written) |
| 2 | the source has a mistake (every mistake found is printed), or it has a warning and `--warnings-as-errors` was given |
| 64 | usage mistake: unknown option, no file, a bad `--target` |
| 66 | the source file cannot be read (`okayscript: can't read FILE`) |
| 70 | an internal failure of the compiler (please report it with the program) |
| 73 | the output file cannot be written (`okayscript: can't write FILE`) |

`okayscript run` ends with the program's own exit code instead (70 for a panic). A compiled program's exit code is
what `main` returns (0 for `void main`), the number given to `os.Exit`, or 70 after a panic.

## All error codes

The message patterns are the compiler's own words; *X*, *T*, *N* stand for the names, types and numbers of your
program. Codes not in this list are not used.

| Code | Kind of mistake | Typical messages |
|---|---|---|
| OS1001 | the lexer refused a character, number or literal | `unexpected character '@'`; `number out of range`; `0x12G4 is not a number: 'G' is not a base-16 digit`; `an empty character literal`; `a character literal holds exactly one character`; `unknown escape \q in a character literal`; `` `\x` needs two hex digits ``; `\u{D800} is not a valid character` |
| OS1002 | syntax | `expected ')', found '}'`; `expected the end of the statement, found '='`; `expected an expression, found '~'`; `expected \`while (condition)\` after the body of \`do\`, found 'print'`; `nested too deeply: more than 512 levels of brackets, blocks or operators in one place` |
| OS1003 | an imported file without a `module` line | `an imported file starts with \`module <name>\` (this file is imported as \`util\`); a file without \`module\` is a program and cannot be imported` |
| OS2001 | unknown name or type | `unknown name \`y\``; `unknown type \`goto\`` |
| OS2002 | wrong type | `expected int, found bool`; `\`N\` is a number (a \`const\` type parameter, here 2), not a type`; `expected Fixed<int, 4>, found Fixed<int, 3>`; `\`print\` takes a number, a bool, a char or a string_view, found S`; `the type of \`a\` is not known here: write it` |
| OS2003 | a literal does not fit its type | `256 does not fit in unsigned char`; `3.5e38 does not fit in float`; `1114112 is not a valid character` |
| OS2004 | defined twice | `\`x\` is already defined (line 3)`; `\`x\` is already a field of P (line 4)`; `the name \`geo\` is already used by another import`; `\`Get\` is already defined in P (line 5)` (an `extend` method the type has); `A extends itself (through the interfaces it extends)`; `method \`Area\` is already in Solid (from Shape)` |
| OS2005 | wrong number of arguments | `\`f\` takes 1 argument, got 2`; `\`Add\` takes 1 to 3 arguments, got 0`; `\`Shape.Rect\` carries 2 values: write Shape.Rect(..)` |
| OS2006 | a read-only value changed | `\`n\` is a parameter: it can be read, not changed (\`ref\` lends it to be changed)`; `this method borrows \`this\` to read: write \`ref this\` to change it`; `\`x\` is a \`foreach\` name: it can be read, not changed` |
| OS2007 | used before set | `\`x\` is used before it is set` |
| OS2008 | missing return | `\`f\` can reach its end without returning a value` |
| OS2009 | needs `unsafe` | `\`&\` needs an \`unsafe\` block`; `calling the unsafe function \`poke\` needs an \`unsafe\` block` |
| OS2010 | unknown or missing field, method or case | `Vec2 has no field \`z\``; `field \`y\` of Vec2 is not set (and has no starting value)`; `P has no method \`Grow\``; `Color has no case \`Blue\` (its cases: Red, Green)` |
| OS2011 | not in the language yet (planned), or not in module files | `a number suffix is not in the language: ...`; `returning a slice is not in the language yet (stage 5: borrows)` (only in a function type, `(long[]) => long[]`; a function may return a slice since round E6); `\`ptr<void>\` is not in the language yet (stage 5)`; `` `Id` cannot be used as a value: it is generic ``. (Methods with their own type parameters, `extend` of a generic type and interfaces with several bases were OS2011 before round E6; `const` type parameters and a constraint on an interface's type parameter before 2026-12-10.) |
| OS2012 | operator not allowed for these types | `\`+\` mixes int and unsigned int: convert one side with \`as\``; `\`%\` needs integers, found double`; `\`<\` cannot compare bool values`; `\`foreach\` needs an array, a slice, a string_view or a dynamic, found List<string>`; `\`switch\` needs an integer, a char or a plain enum, found bool` |
| OS2013 | a statement that does nothing | `this statement does nothing` |
| OS2014 | nothing to run, or a wrong `main` | `nothing to run: write statements at the top of the file, or a \`function main()\``; `\`main\` takes no parameters`; `\`main\` returns int or nothing`; `a top-level \`return\` gives the exit code: an int, found long` |
| OS2015 | constant division by zero, shift past the width | `division by zero`; `shift by 32 is past the width of int` |
| OS2016 | conversion not allowed with `as` | `cannot convert int to bool with \`as\``; `cannot convert char to unsigned char with \`as\`: go through unsigned int first`; `cannot convert long to Color with \`as\`: name one of its cases` |
| OS2017 | a `return` value where none is allowed | `\`f\` returns nothing: \`return\` takes no value here` |
| OS2018 | a type contains itself | `struct Node contains itself`; `enum List contains itself` |
| OS2019 | not assignable | `this cannot be assigned to`; `a string_view cannot be changed: it is read-only`; `\`length\` cannot be changed` |
| OS2020 | not a constant | `\`n\` is not a constant: an array size is known while compiling`; `a module variable starts with a value known while compiling`; `\`A\` is worked out from itself` |
| OS2021 | bad array size | `an array needs at least 1 element, not 0`; `an array of N T is too large (the limit is 1 MiB)` |
| OS2022 | a constant changed | `\`LIMIT\` is a constant: it cannot be changed`; `\`N\` is a \`const\` type parameter (here 1): it cannot be changed` |
| OS2023 | constant index or range out of range | `the index 3 is out of range for int[3]`; `the range 3..1 runs backwards` |
| OS2024 | `break`/`continue` outside a loop | `\`break\` is only allowed inside a loop or a switch`; `\`continue\` is only allowed inside a loop` |
| OS2025 | duplicate `case` or `default` | `the case 1 is already used (line 6)`; `this switch already has a \`default\`` |
| OS2026 | empty `case` | `this case has no statements (cases do not fall through: write \`case 1, 2:\` to share one, or \`{}\` to do nothing)` |
| OS2027 | module not found | `cannot find module \`x\` (looked for x.okay beside this file)` |
| OS2028 | import cycle | `import cycle: a -> b -> a` |
| OS2029 | module name does not match the import | `this file is imported as \`x\` but says \`module y\`` |
| OS2030 | private name used from another module | `\`Abs\` is private to module \`geo\`: add \`public\` to use it from another module` |
| OS2031 | a system call the target does not have | `system call OPEN does not exist on target linux-arm64 (arm64 has only openat)`; `system call CLOSE is not done yet on target windows-x64 ...` |
| OS2040 | `extern`/`export` used wrongly | `\`extern "C"\` functions are linked in by a C or C++ program: build an object with \`--emit obj\``; `only "C"`; `\`...\` is only for an \`extern "C"\` function` |
| OS2041 | a type that cannot cross the C boundary | `string_view cannot cross the C boundary: use numbers, bool, pointers, or structs of them` |
| OS2042 | a C symbol name defined twice | `the C name \`x\` is already used (...)` |
| OS2045 | a constructor or a destructor called by hand | `the destructor runs by itself when the owner of the value ends; it is not called by hand`; `the constructor runs when the value is made (\`P(..)\`); it is not called by hand` |
| OS2046 | a constructor or a destructor of the wrong shape or place | `a constructor has no result type: it fills in the value being made`; `a destructor takes no parameters: \`destructor() { ... }\``; `the destructor belongs in the declaration of P, not in \`extend\``; `an interface has no constructor: the types that implement it do` |
| OS2048 | `ref`/`own` missing or wrong at a call | `\`Inc\` changes this argument: write \`ref\` before it`; `this parameter of \`Show\` is not \`ref\`: leave \`ref\` out` |
| OS2049 | a value lent to change used again in the call | `\`a\` is lent to be changed twice in this call` |
| OS2050 | `match` misses values | `this \`match\` does not cover Shape.Rect`; `... does not cover every other value (add \`_ =>\`)` |
| OS2051 | an arm never reached | `this arm is never reached: an arm above already takes every value` |
| OS2052 | a pattern that does not fit | `Shape has no case \`Square\``; `\`Shape.Rect\` carries 2 values, the pattern has 1`; `this pattern is a string_view, the value is an int` |
| OS2053 | type arguments cannot be worked out | `cannot tell what \`T\` is for \`Zero\`: write Zero<T>(..)` |
| OS2054 | a type that cannot start as zeros | `Level cannot start as zeros: no case of Level is 0`; `an interface value has no zero` |
| OS2055 | `this` misused | `\`this\` is a parameter of methods only (functions written inside a struct)` |
| OS2056 | wrong number or kind of type arguments | `\`Pair\` takes 2 type arguments (Pair<A, B>), got 1`; `\`Twice\` takes no type arguments`; `\`T\` of \`Fixed\` is a type parameter: give a type here, not a number`; `\`N\` of \`Fixed\` is a \`const unsigned long\`: give a whole number known while compiling, not the type \`long\``; `a \`const\` type parameter is a whole number (...), not a double` |
| OS2057 | move out of a lent value | `\`l\` is only lent here (a parameter without \`own\`): its value cannot move out of it` |
| OS2058 | move out of a field, element or `ref` result | `a string cannot move out of a field, an element or a place a call lends` |
| OS2059 | use after move, move in a loop | `\`a\` was moved on line 7: it cannot be used until it is set again`; `\`s\` moves out here inside a loop ...` |
| OS2060 | a module variable that needs cleanup | `a module variable cannot hold a List<int>: it needs cleanup ...` |
| OS2061 | a `ref` result not inside a parameter | `\`x\` is a local: it ends when the function returns, so a \`ref\` result cannot point into it` |
| OS2062 | not an interface it implements, unmet constraint, a bad `extend` | `expected Shape, found Rock, which does not implement it (write \`struct Rock : Shape\`)`; `\`Color\` is not an interface`; `only a struct or a class can be extended, not \`Color\`` |
| OS2063 | interface method missing or of the wrong shape, a default body that reaches past its interface | `Bad does not have \`Area\`, which Shape needs`; `\`Bad.Area\` does not match Shape.Area: it must be written \`function Area(this) -> double\``; `an interface method returns a \`ref\` place only in an interface whose methods take or give Self`; `a default body of Named sees only Named's methods, not \`label\` of the struct` |
| OS2064 | a borrowing lambda kept too long | `this lambda borrows \`k\`: it can only be passed to a parameter or kept in a local variable, not kept longer (write \`own (..) => ..\` to keep copies)` |
| OS2065 | an operator method misused | `\`P.Equals\` cannot be the \`==\` operator: it must return bool`; `\`as Tag\` would copy a value that needs cleanup` |
| OS2066 | a default value misused | `\`b\` needs a default value too: the parameters with default values come last`; `a \`ref\` parameter cannot have a default value` |
| OS2080 | `spawn` misused | `\`spawn\` needs \`import okay.thread\``; `\`spawn\` takes a call of a function`; `\`spawn\` of a method is not done yet` |
| OS2081 | lending to a thread | `\`spawn\` cannot lend \`l\` to another thread` |
| OS2082 | not Transferable (cannot go to another thread) | `a string_view cannot go to another thread ...`; `Channel<Node>: ... Node is a class whose reference count is not atomic` |
| OS2083 | not Shareable | `Shared<Holder>: several threads read what it holds at once, and a Holder cannot be shared` |
| OS2084 | data race on a module variable | `\`counter\` is a module variable that every thread shares, and \`Bump\` runs on the thread ... (a data race)` |
| OS2085 | `threadlocal` misused | `\`threadlocal\` goes with a module variable, not a constant`; `a threadlocal variable cannot hold a string` |
| OS2086 | `Atomic` of a wrong type, or an order its Load or Store cannot take | `Atomic<Pair>: an Atomic holds a whole number, bool, char, plain enum or raw pointer of 1, 2, 4 or 8 bytes`; `an Atomic load cannot take Order.Release (a load only acquires)` |
| OS2087 | setting the thread pointer (or, on Linux, starting or ending a thread by hand) in `--emit obj` | `` `sys.SetThreadPointer` is not for an object for a C or C++ program (--emit obj): the C library owns the thread pointer and the threads there `` |
| OS2088 | a `Guard` kept outside its function, or that would outlive its Mutex | `List<Guard<long>> cannot hold a Guard<long>: a Guard points into its Mutex`; `` `Lock()` on a temporary Mutex ``; `` `m` is replaced, moved or lent with `ref` while the Guard `g` (line 6) holds the lock of a Mutex inside it `` |
| OS2089 | `try`/`catch` not on a call | `\`try\` goes before a call of a function that can fail: try F(x)`; `a call has \`try\` or \`catch\`, not both` |
| OS2090 | an error ignored | `\`Get\` can fail with E, and the error cannot be ignored: write \`try Get(..)\` ... or \`Get(..) catch value\` ...` |
| OS2091 | `try` or `throw` where nothing takes the error | `\`Get\` gives an error E, but nothing here takes it: write \`throws E\` after the parameters of \`Twice\`, or handle it with \`catch\``; `... this lambda does not throw (it throws only where a function type \`(..) => R throws E\` is wanted) ...` |
| OS2092 | another error type | `\`Read\` gives an error Low, but \`Load\` throws High`; `\`Parse\` gives an error ParseError, but the top-level code throws ReadError` |
| OS2093 | not a usable error type | `an error type is an enum whose cases say what went wrong, found int`; `the error type E has a 64-bit number: give it 32 bits or fewer (\`enum E : int\`)` (errors of any size, and errors that own something, are allowed since 2026-12-04) |
| OS2094 | nothing can fail there | `this call cannot fail (its function does not throw): remove \`try\``; `nothing in this \`try\` block can fail with E` |
| OS2095 | a function that cannot throw, or an implementation that disagrees | `\`okay_get\` cannot throw: an \`export "C"\` function is called by C ...`; `an \`extern "C"\` function cannot throw: C returns no error of ours`; `\`P.constructor\` cannot throw: ...`; `\`P.destructor\` cannot throw: ...`; `\`W\` throws E, and a thread has no caller to pass it to: spawn a function that catches it`; `\`Count.Next\` does not throw, but Source.Next throws E: they must say the same` |
| OS2096 | `weak` or `class` misused | `\`weak\` goes with a reference to a class`; `a method of the class Node cannot take \`own this\`` |
| OS2097 | a field of a `shareable class` not safe for threads | `a field of the shareable class Log must be safe to use from several threads at once, and string_view is not` |
| OS2098 | a `shareable class` field changed after its constructor | `\`level\` is a field of the shareable class Config: it is set by the constructor and then only read` |
| OS2099 | a `when` condition that is not a build constant | `\`platform\` is not a build constant: \`when\` tests \`os\`, \`arch\`, \`release\`, \`debug\`, \`panic_hook\`, \`object\` or \`freestanding\``; `\`linxu\` is not a value of \`os\` (linux, windows or web)`; `\`import\` goes at the top of the file, not inside \`when\`` |
| OS2100 | a type name OkayScript does not have | `\`i32\` is not a type in OkayScript any more: write \`int\``; `\`signed\` alone is not a type in OkayScript: write \`signed char\` (8 bits), or \`short\`, \`int\` or \`long\` (they are signed)`; `\`long long\` is not a type in OkayScript: write \`long\` (64 bits on every target)` |
| OS2101 | a declaration in the form OkayScript had before 2026-12-05 | `a function is written \`function Name(parameters) -> result\`: write \`function Add(...) -> long\``; `a constructor is written \`constructor(parameters) { ... }\` (no \`function\`, no \`this\`); \`Init\` is not a method name any more`; `leave out \`-> void\`: a function with nothing after its parameters returns nothing` |
| OS2102 | a library module under its old `std` name | `\`std.math\` is now \`okay.math\`: write \`import okay.math\``; `\`std\` is now \`okay\`: the library's modules are \`okay.<name>\` (write \`import okay.math\`, then \`math.Sqrt\`)` |
| OS2103 | an `if` used as a value without `else` | `an \`if\` that gives a value needs \`else\` with the value for the other case: if (c) a else b` |
| OS2104 | a pattern after `is` that names a value outside a condition, or on a value that ends too soon | `a pattern after \`is\` names a value only in the condition of \`if\` or \`while\` (alone or joined with \`&&\`) ...`; `this \`is\` test names a value inside a new value that needs cleanup, and it is not the first test of the condition: put the value in a variable first` |
| OS2105 | `throw` (or `return`, `break`, `continue`) where a value is wanted | `\`throw\` gives no value: it can stand as a branch of an \`if\` or an arm of a \`match\` used as a value, after \`??\`, or after \`catch\`` |
| OS2106 | a `from` case misused | `two cases of AppError are made from ParseError: \`First\` and \`Second\``; `a case written with \`from\` carries one value, the error it is made from` |
| OS2107 | `with` misused | `C is a class (its values refer to one shared object): \`with\` copies only struct values`; `\`parent\` is a \`weak\` field: set it with \`=\` after the copy` (the script VM gives the class message too, while running, since 2026-12-10) |
| OS2108 | a branch's value looks into a value that ends with the branch | `this branch gives a string_view that looks into a new value made here, which ends with the branch: keep that value in a variable before the \`if\`, \`match\` or \`??\`` |
| OS2109 | a removed library call | `\`math.WrappingAdd(a, b)\` is now the operator \`a +% b\` (and \`+%=\`); scripts/okayscript_migrate_types.py rewrites the calls` |
| OS2110 | a program file with both `function main()` and top-level statements | `this file has \`function main()\` and statements at the top level: put the statements inside \`main\`, or delete \`main\` (the top-level statements are then the program)` |
| OS2111 | a statement at the top level of a module file | `a module file holds declarations only; statements at the top level are for a program file (no \`module\` line): move this into a function` |
| OS2112 | a function uses a variable of the top-level code | `\`count\` is a variable of the program's top-level code; a function cannot use it: pass it as a parameter, or make it a \`const\`` |
| OS2113 | top-level statements in an object for C or C++ (`--emit obj`) | `an object for a C or C++ program has no main of its own, so top-level statements would never run: put them in an \`export "C"\` function` |
| OS2120 | an okay.math name before round E2 | `\`math.AbsF32\` is now \`math.Abs\`: one name for float and double (and, where it means something, every number type); scripts/okayscript_migrate_types.py rewrites the calls`; `\`math.PI_F32\` is now \`math.PI\`, which takes the type where it is used` |
| OS2121 | `Self` outside a type | `\`Self\` is the type a method belongs to: it can be written in an interface and in the methods of a struct or class, not here` |
| OS2122 | a constraint used as a value's type | `Joinable is a constraint only (its methods take or give \`Self\`, the type that implements it): write a generic, \`function F<T: Joinable>(T x)\``; `expected Ordered, found int: Ordered is a constraint only` |
| OS2123 | `when T == type` outside a generic | `\`T\` is not a type parameter here: \`when T == float\` chooses by type only in a generic function or struct that has the type parameter \`T\`` |
| OS2124 | an operation a type parameter's constraints do not give | `\`%\` on \`T\` needs \`T: math.Integer\``; `a number literal where a T is wanted needs \`T: math.Number\`` |
| OS2125 | a struct that lists math.Number, math.Integer or math.Floating | `only the built-in number types are math.Number: Money cannot list it (a struct can be Ordered, with a method \`function Compare(this, Money other) -> int\`)` |
| OS2130 | an attribute misused | `unknown attribute \`@fastest\`: the compiler's own are @packed, @align(n), @c_layout and @zeroable; a module declares others with \`attribute fastest\``; `\`name\` of the @c_layout struct Named cannot be a string: a string owns its bytes on the heap; keep ptr<unsigned char> and a length`; `\`@c_layout\` and \`@packed\` do not go together`; `\`@packed\` changes a struct's layout: it goes before a struct (not a class, a field or a function)`; `\`@align(n)\` takes one whole number, a power of two from 1 to 16`; `an attribute cannot stand before a statement` |
| OS2131 | okay.meta misused | `\`f\` stands for a field while compiling, not a value: what it gives is f.name, f.index, f.Get(value), ...`; `meta.Fields walks the fields of a struct or class, not an E (an enum's cases: meta.Cases)`; `meta.Fields<T>() is walked while compiling: \`when foreach (f in meta.Fields<T>()) { ... }\``; `\`f.Get(v)\` reads a value of one case: v must be a parameter tested with \`if (c.Is(v))\` around this loop` |
| OS2132 | a field (or a case's value) that cannot take part in what its type lists | `Equality's \`Equals\` is made field by field, and the field \`p\` (Plain) of Key cannot take part: \`==\` on Plain needs a method \`Equals\` ...`; `\`==\` on Item is made case by case, and the value \`p\` (Plain) of the case \`Thing\` of Item cannot take part: ...` |
| OS2133 | math.Fieldwise on a struct whose fields are not all of its number type | `the field \`count\` of V is an int: math.Fieldwise<float> works on structs whose fields are all float` |
| OS2134 | enum reflection on the wrong kind of enum | `\`Shape.Cases\` is for a plain enum; Shape's cases carry values (use meta.Cases<Shape> to walk them)`; `an array indexed by Code needs a plain enum whose cases are numbered 0, 1, 2 ... in order (Code sets other numbers)` |
| OS2135 | a `T[E]` array indexed by something other than E | `float[Stat] is indexed by a value of Stat, not an int (write Stat.Case, or walk it with foreach)` |
| OS2140 | a library refused a type while compiling (`meta.Refuse`): a field okay.json or okay.binary has no form for | `JSON has no form for this type: it takes bool, the numbers, char, string, List, Map<string, T>, T?, plain enums and structs that list json.Fields (in the copy for the field \`onClick\` (() => int) of Button)`; `a string_view field cannot be read: it would point into the JSON text (make the field a string) (in the copy for the field \`text\` (string_view) of Name)` |
| OS2141 | a word an attribute does not take | `\`@json\` takes the words skip, required, names and strict, not \`skp\`` |
| OS2150 | an interpolation hole whose value has no text form, or no value | `` `{p}` is a Point, which has no text form: a hole takes numbers, bool, char, string_view, string, enums, arrays of those and types with Text ... `` |
| OS2151 | an interpolated string written wrongly: format marks not in the set, an empty hole, a hole with no `}`, more than one value in a hole | `` `>8` is not a format: the format marks are, in this order: x or X (hex), + ..., 0 ..., a width, .N ... `` |
| OS2152 | a format mark that does not fit the value | `` `x` writes a whole number in hex, and `{d}` is a double `` |
| OS2153 | an okay.text name from before round E5 | `` `find` is now `Find`: okay.text's names, like every name of the library (round E5) `` |
| OS2154 | an interpolated string where a value is needed while compiling (a module variable's or constant's value) | `an interpolated string is made while the program runs: it cannot be a module variable's or a constant's value` |
| OS2155 | a view of a string used after the string changed, moved or was lent to be changed (also in the next round of a loop, while a `foreach` walks it, or in a call that changes it) | `` `v` looks into `s`, which was changed, moved or lent to be changed on line 5: a view cannot be used after its string changes ... `` |
| OS2156 | a view kept longer than its string (a shallower variable, the caller's place, a class object, a module variable, a new string of the statement, a string inside a class object) | `` `v` lives longer than `s` (declared in a block inside), so it would keep a view of it after it ends ... `` |
| OS2157 | a function returns a view of its own string, or of a new one | `` this returns a view of `s`, which ends with this function: return a string (string(..)) instead ... `` |
| OS2158 | a function value that looks into a local string given away with `own` | `` this function value looks into `s` and is given away (`own`): it could run after that changed ... `` |
| OS2160 | a method's own type parameters or `extend` of a generic type written wrongly: an interface method with type parameters, `extend List<long>`, an interface value passed on as its second base | `` `extend List<long>`: an extend names type parameters (`extend List<T>`), and its methods serve every instance ... `` |
| OS2161 | `ref` misused: a `ref` local of a new value or of a class object's field, `foreach (ref ..)` over text; a range kept as a value; a slice in a class | `` `ref` names a place that already exists (a variable, a field, an item, or a call with a `ref` result ...) `` |
| OS2162 | a tuple misused: an item read by name, `var (a, b)` with the wrong count or on a value that is not a tuple, more than 4 items | `` a tuple's items have no names: take it apart with `var (a, b) = ..`, or use a struct ... `` |
| OS2163 | `foreach` names that do not fit what it walks: a Map with one name, a range with an index, a query that gives two values per turn | `` a Map gives a key and a value: write `foreach (key, value in m)` `` |
| OS2164 | a lambda in a query that is not one expression, takes the wrong number of values, or is not a function | `` a lambda given to `Keep` is one expression (`(x) => x.hp > 0`): put longer work in a function ... `` |
| OS2165 | a query used wrongly: a view kept in a variable, `Reversed()` after another step, `Iterate` with nothing that ends it, a query at module level | `` a query view is walked where it is written: walk it with `foreach (x in ..)`, or end it with a result ... `` |
| OS2170 | `thread.Gather`, `Each`, `Scope` or `Start` given a function value kept in a variable, or an `own` lambda | `` `thread.Gather` takes a lambda written here or a function's name: it runs on other threads ... `` |
| OS2171 | a lambda that runs beside other threads (a structured task, or a Scope's own lambda) changes a variable it borrows | `` `count` may be read by other threads at the same time ...: it can be read, not changed, while they run ... `` |
| OS2172 | a structured task uses a value several threads cannot read at once (a raw pointer, a class object whose count is not atomic) | `` the lambda given to thread.Gather uses `c`, which threads would read at the same time, and a C cannot be shared ... `` |
| OS2173 | a task started with `Start` uses a variable of the Scope's own lambda, or the Scope's `s` | `` a task started with Start uses `mine`, a variable of the Scope's own lambda, which ends before the Scope waits ... `` |
| OS2174 | a task that can fail is started inside a `try` block or outside the Scope's own lambda, or a Scope's tasks fail with two error types | `` a task that can fail (Bad) is started only in the Scope's own lambda, outside any `try` block ... `` |
| OS2175 | a `thread.Gather` result type that cannot come back from a thread (a `string_view`) | `` each task's result comes back from its thread to the caller of thread.Gather, and a string_view cannot ... `` |
| OS2180 | an `export "C"` list names something that is not a function or method of its module, has a prefix that is not the start of a C name, or no entries | `` `okay_sub = Sub`: no function `Sub` in this module ... `` |
| OS2181 | an `export "C"` list's target cannot be a C function: generic, a constructor or destructor, a C function already, it throws, or it has a `ref` or slice result | `` `okay_get = Get`: `Get` throws E, which C cannot see ... `` |
| OS2183 | a `defer` not directly in a block, or a declaration or `defer` as its statement | `` `defer` goes directly in a block (`{ .. }`): here it would run at once `` |
| OS2184 | a `return`, `throw`, `break`, `continue` or a `try`'s error would leave a deferred statement | `` `return` would leave the `defer`: a `defer` runs while its block is being left ... `` |
| OS2185 | a variable a `defer` uses is moved before its block ends, a `defer` moves a variable, or a view parameter it uses is set | `` `l` is used by the `defer` on line 3, which runs when its block ends: its value cannot move out before then `` |
| OS2186 | a `defer` uses a view, a name pointing into another variable, or a lambda that borrows names | `` this `defer` uses `v`, which is a view (string_view), and what it looks into may change before the `defer` runs ... `` |
| OS2190 | a member used where it is not visible: a private field, method, constructor or accessor outside its type, an internal one outside its module (also through a struct literal, `with`, `P(a, b)` made from the fields, `meta.Make`) | `` the field `cents` is private to Account: only Account's own code may use it (add `public` before its declaration, bank.okay:4:5) `` |
| OS2191 | `protected` | `` `protected` would mean "seen by the types that inherit from this one", and OkayScript types do not inherit ... `` |
| OS2192 | a visibility word where it has no meaning or is too wide: twice, on a destructor, in an interface, on `extend`, an accessor wider than its property; an interface method implemented without `public` | `` a destructor has no visibility: it runs wherever the value ends, called by nobody; leave out `public` `` |
| OS2193 | a named argument (or a field name in `P(name: v)`) that is not a parameter | `` `Box` has no parameter `depth` (its parameters: width, height) `` |
| OS2194 | an argument given twice (by position and by name, or by name twice) | `` `width` is given twice in the call of `Box` (argument 1 is its value, by position) `` |
| OS2195 | a positional argument after a named one | `` a value without a name cannot follow a named one (in the call of `Box`): name it too, or put it before the named ones `` |
| OS2196 | a parameter with no default value left out by named arguments; names given to a function value or a built-in | `` the call of `Box` gives no value for `height`, which has no default value `` |
| OS2197 | named arguments that call something, written in an order other than the parameters' | `` `first` comes before `second` in `Pair`, so its value is worked out first, though it is written after: both call something ... `` |
| OS2198 | a property used in a way it cannot be: set without `set`, read without `get`, lent with `ref`, called with `()`, `x.P += v` where the code before `.P` calls something | `` the property `Area` of Rect has no `set`: it can only be read `` |
| OS2199 | a property written wrongly: no accessor, `{ get; set; }` without bodies, `set => ..`, an accessor twice, the name of a field or method | `` a property's accessors are `get { .. }`, `get => value` and `set { .. }` (a property without bodies is a field: write `T name`) `` |
| OS2200 | `async function` in a program that does not import okay.async | `` calling an `async function` needs `import okay.async` (its Task is the value of the call) `` |
| OS2201 | `async` on `main`, a method or a C function | `` an async method is not done yet: write an `async function` that takes the value with `own` `` |
| OS2202 | `await` outside an async function | `` `await` is only inside an `async function` (elsewhere `t.Wait()` waits for a task, ... `` |
| OS2203 | `await` inside a larger expression or a condition | `` `await` stands on its own: as a statement (`await t`), a variable's value (`var x = await ... `` |
| OS2204 | `await` of a value that is not a task | `` `await` takes a task (the value of a call of an async function, or async.Delay(ms)), not ... `` |
| OS2205 | a `ref`, borrowed or view parameter, or a `ref` result, on an async function | `` an async function cannot return a `ref` place: its task outlives the call `` |
| OS2206 | an async function's parameter or result that cannot go to another thread | `` ... cannot go to an async function (`p`): its task ... `` |
| OS2207 | an async function used as a function value, or with `spawn` | `` `Work` is an async function: call it without `spawn` ... `` |
| OS2208 | `try` on the call of an async function | `` a call of an async function gives its task at once and cannot fail here: the error ... `` |
| OS2209 | the task of a throwing async function dropped without being awaited | `` `Load` can fail with LoadError, and its task is thrown away here, ... `` |
| OS2220 | `emit` of something that is not an event, or without parentheses | `` `emit` raises an event; `Show` is (int) => void ... `` |
| OS2221 | `emit` with the wrong number of arguments | `` this event takes 2 arguments (Event<(int, int) => void>), got 1 `` |
| OS2222 | `ref`, `own` or `borrow` on an event's parameter or on an emit's argument | `` an event's parameters are read only: its handlers get the values lent ... `` |
| OS2223 | an event with a result | `` an event gives no result: its handlers return nothing ... `` |
| OS2224 | an event reached other than through a name or fields of one | `` `emit` raises an event named by a name or a field (`emit player.Died(5)`) `` |
| OS2225 to OS2229 | not used: kept free for events (the compiler's source names the range OS2220 to OS2229 for them, and only OS2220 to OS2224 exist) | none |
| OS2240 | a generic function that calls itself with a type nested one level deeper each time (it would be made for ever more types; design note 112) | `` `Deep` would be made for a type nested more than 32 levels deep (Deep<int> -> Deep<W<int>> -> ...) ``; also a struct whose method names a bigger copy of the struct (design note 122): `` `Fixed` would be made for ever bigger type arguments (now Fixed<int, 262144>) `` |
| OS2241 | a `--freestanding` program's call that reaches the operating system: `print`, files, the heap (`List`, `string` growth), threads, time (design note 123) | `` a --freestanding program has no operating system layer: this reaches `okay.core.PrintI64`, then `okay.core.WriteAll`, which makes the `write` system call (writing, files, the heap, threads and time need the operating system) `` |
| OS2242 | a `--freestanding` executable with no `--entry`, an entry that is not a function of the file, or one with parameters or a result | `` `Start` is the entry point of a --freestanding program: nothing calls it but the start code, so it takes no parameters and returns nothing (`function Start()`) `` |
| OS2250 | a constructor reads a field that has no value yet, uses `this` before then, or does not set it on every path | `` `file` is used before the constructor sets it: it cannot start as zeros ... `` |
| OS2260 | a loop name that is wrong: no loop of that name around a `break name` / `continue name`, two nested loops with one name, or a name before something that is not a loop | ``no loop around this `break` is named `cols` (a loop is named with `cols: for ..` before it)``; ``a loop around this one is already named `rows`: give this loop another name``; `` `block:` names a loop: `for`, `foreach`, `while`, `do` or `repeat` comes after it, found 'if'`` |
| OS2261 | a type alias that cannot be: it names itself, has the name of a type of the language, is written inside a function, or gives its parameter a constraint | ``the type alias `A` names itself (A -> B -> A): an alias is another name for a type that exists without it``; `` `int` is a type of the language: give the alias another name``; `a type alias is declared in the module, outside functions` |
| OS2262 | a `const assert` that is false, or whose condition is not known while compiling | `const assert failed: LIMIT must be a multiple of 8`; `const assert failed: Small takes values of at most 8 bytes (in Small<Big>)`; `` `const assert` is checked while compiling, and `n` is a variable: its value is only known when the program runs (use constants, or `if` and `panic`)`` |
| OS2263 | something done through a `ptr<void>` that needs the pointed-at type: `*p`, `p[i]`, `p[a..b]`, `p + n`, `q - p` | ``reading or writing through it (`*p`) needs to know what the pointer points at, and a `ptr<void>` does not say: convert it first (`p as ptr<T>`)`` |
| OS2264 | an `export "C"` or `extern "C"` function on wasm32 whose parameter or result is not one value or a `string_view` (a struct, array, `string` or class object), that takes more than six parameters or C's `...`, or a JavaScript function that gives back a `string_view` | `on wasm32 only numbers, bool, char, plain enums, pointers and string_view cross to JavaScript (Point does not); pass a ptr<T> and read the memory` |
| OS2265 | `import okay.web` in a build for a target other than wasm32 (the module is the web page a browser program runs in) | `okay.web is the web page a program built with --target wasm32 runs in; this build is for linux-x64` |

## Warnings

**Status: Implemented** (2026-12-09; `okayscript/native/tests/warn/`).

A warning is printed like an error, with the word `warning`, after the errors of the same run. It does not stop the
build and does not change the exit code. `--warnings-as-errors` makes a warning stop the build (exit code 2);
`--no-warnings` prints none ([Compiler Commands and Options](Compiler-Commands-and-Options#warnings---warnings-as-errors---no-warnings)).

| Code | Warns about | Message |
|---|---|---|
| OS3001 | a local variable that is never used | ``the variable `x` is never used (remove it, or name it `_x`)`` |
| OS3002 | a parameter that is never used | ``the parameter `x` is never used (name it `_x` if that is meant)`` |
| OS3003 | an import whose name is never written | ``` `import okay.fs` is never used: nothing in this file is written `fs.name` ``` |
| OS3004 | code that is never reached | ``this code is never reached: the `return` before it always leaves`` (also `break`, `continue`, `throw`, `panic`) |
| OS3005 | a local variable that is given values and never read | ``` `x` is given a value that is never read ``` |
| OS3006 | a comparison that is always true or always false | `this comparison is always true: an unsigned int is never below 0` |
| OS3007 | a local or parameter that hides a function, a type or `print` | ``the variable `Count` hides the function `Count` (line 1) here (rename it, or name it `_Count`)`` |
| OS3008 | a dropped result of a call that changes nothing | ``the result of `Doubled` is not used, and the call changes nothing (`Doubled` only works out a value): use the result, or remove the call`` |

Two ways to say "this is meant": start the name with `_` (variables and parameters), or put the comment
`// allow(OS3002)` on the line the warning points at (any code; several as `// allow(OS3001, OS3005)`).

### OS3001 and OS3005: a variable that is not used

```okayscript warning=OS3001
function Work(int a) -> int {
    var never = a * 2
    return a + 1
}

print(Work(1))
```

```text
main.okay:2:9: warning OS3001: the variable `never` is never used (remove it, or name it `_never`)
        var never = a * 2
            ^
```

OS3005 is the same for a variable that is only ever set (`var last = 0`, then `last = a`, and nothing reads `last`).
Not reported: a variable whose type has cleanup. A `string`, a `List`, a file or a lock's guard does something when
it ends, so holding one is a use.

```okayscript warning=OS3005
function Work(int a) -> int {
    var last = 0
    last = a
    return a + 1
}

print(Work(1))
```

Fixed: remove the variable, or use it.

```okayscript run
function Work(int a) -> int {
    var twice = a * 2
    return twice + 1
}

print(Work(1))
```

```output
3
```

### OS3002: a parameter that is not used

```okayscript warning=OS3002
function Scale(int value, int factor) -> int {
    return value * 2
}

print(Scale(2, 3))
```

Fix it by using the parameter, removing it (and the argument at every call), or naming it `_factor` when the function
must keep its shape (it is given to something that calls it with those arguments). Not reported: a `ref` parameter
that is only set (setting it is its use); a method of a type that lists an interface and an interface's own methods;
`export "C"` and `extern "C"` functions; property accessors; a lambda's parameters; a parameter whose type is a
generic function's own type parameter (`Kind<T>(T x)`: it may be there only to say the type).

### OS3003: an import that is not used

```okayscript warning=OS3003
import okay.math
import okay.fs

print(math.Abs(-2))
```

Remove the line. Not reported: `import okay.thread` and `import okay.async` (`spawn` and `async` need them and never
write their names), an import of a module that adds `extend` methods, attributes or C functions (importing it is
using it), and the imports of the standard library's own files.

### OS3004: code that is never reached

```okayscript warning=OS3004
function Sign(int v) -> int {
    if (v < 0) {
        return -1
        print("negative")
    }
    return 1
}

print(Sign(-5))
```

Reported once per block, at the first statement after a `return`, `break`, `continue`, `throw` or `panic(..)` in the
same block. Code that cannot be reached for another reason (after an `if` whose both sides return, after an endless
loop) is not reported.

### OS3006: a comparison that is always true or always false

```okayscript warning=OS3006
unsigned int count = 3
if (count >= 0) {
    print("always")
}
```

An unsigned value is never below 0, so `u < 0` and `0 > u` are always false, and `u >= 0` and `0 <= u` always true.
Usually the variable was meant to be signed, or the test was meant to be `> 0`. Only a literal `0` beside a value
that is not a constant is reported, and not inside a generic function (where the same line is right for signed
types).

### OS3007: a name that hides a function or a type

```okayscript warning=OS3007
struct Point {
    public int x
}

int Point = 3
print(Point)
```

A local variable or a parameter with the name of a function or a type of the module (or of a prelude function, or
`print`) hides it from there on: `Point { x = 1 }` or `Point(..)` below it would mean the variable, and the error
would be hard to read. Rename the variable. A local that hides another local, a parameter, a field or a module
variable is not a warning but a mistake (OS2004).

### OS3008: a result that is dropped

```okayscript warning=OS3008
struct Money {
    public long cents

    public function Plus(long more) -> Money {
        return Money { cents = cents + more }
    }
}

Money m = Money { cents = 100 }
m.Plus(50)
print(m.cents)
```

`Plus` gives a new value and cannot change `m`, so the call does nothing: it was meant as `m = m.Plus(50)`. Only
reported where the compiler can see the call changes nothing (a method of a plain struct that takes `this` to read and
is one `return` of a value worked out from it); a call that may print, write a file or change memory is never
reported.

## Common mistakes and fixes

Each mistake shows a refused program, the compiler's exact output, and a fixed program with its output.

### OS1002: a syntax error

Often a missing bracket, a `?:` or a C operator OkayScript does not have (`x++` inside an expression, `**`, `??=`).

```okayscript error=OS1002
module syntax

function main() {
    int a = 4
    print(a > 3 ? 1 : 2)
}
```

```text
syntax.okay:5:17: error OS1002: expected ')', found '?'
        print(a > 3 ? 1 : 2)
                    ^
```

Fix: there is no `?:`; use `if`/`else`.

```okayscript run
int a = 4
int r = 2
if (a > 3) {
    r = 1
}
print(r)
```

```output
1
```

### OS1003: an imported file without a module line

A file that another file imports must start with `module` and its name, so it holds only declarations and importing
it never runs anything. A file without a `module` line is a program file: it can be built and run, not imported.
(The file you build needs no `module` line: see [Language Reference](Language-Reference#program-files).)

```okayscript file=util.okay
public function Twice(int n) -> int {
    return n * 2
}
```

```okayscript error=OS1003
import util

print(util.Twice(4))
```

```text
util.okay:1:1: error OS1003: an imported file starts with `module <name>` (this file is imported as `util`); a file without `module` is a program and cannot be imported
    public function Twice(int n) -> int {
    ^
```

Fix: start the imported file with `module util`.

### OS2001: unknown name

A typo, a name used outside the block it was declared in, or a name from another module without its alias.

```okayscript error=OS2001
module scope

function main() {
    for (int i = 0; i < 3; i++) {
    }
    print(i)
}
```

```text
scope.okay:6:11: error OS2001: unknown name `i`
        print(i)
              ^
```

Fix: declare the variable before the loop when it is needed after it.

```okayscript run
int i = 0
for (; i < 3; i++) {
}
print(i)
```

```output
3
```

### OS2002: wrong type

A value of one type where another is needed. There are few automatic conversions: only widening to a wider integer
of the same signedness, and `float` to `double`.

```okayscript error=OS2002
module narrowing

function main() {
    long big = 7
    int small = big
    print(small)
}
```

```text
narrowing.okay:5:17: error OS2002: expected int, found long
        int small = big
                    ^
```

Fix: convert with `as` (it keeps the low bits).

```okayscript run
long big = 7
int small = big as int
print(small)
```

```output
7
```

### OS2003: a literal does not fit

A literal takes the type of where it goes, including the other side of an operator.

```okayscript error=OS2003
module fits

function main() {
    unsigned char a = 200
    long b = a + 1000
    print(b)
}
```

```text
fits.okay:5:18: error OS2003: 1000 does not fit in unsigned char
        long b = a + 1000
                     ^
```

Fix: convert the variable first, so the literal becomes a `long`.

```okayscript run
unsigned char a = 200
long b = a as long + 1000
print(b)
```

```output
1200
```

### OS2004: defined twice

There is no shadowing: an inner block cannot reuse a name, and there is no function overloading.

```okayscript error=OS2004
module twice

function Area(int side) -> int {
    return side * side
}

function Area(int w, int h) -> int {
    return w * h
}

function main() {
    print(Area(2))
}
```

```text
twice.okay:7:10: error OS2004: `Area` is already defined (line 3)
    function Area(int w, int h) -> int {
             ^
```

Fix: give the functions different names, or use a default value.

```okayscript run
function Area(int w, int h = -1) -> int {
    if (h < 0) {
        return w * w
    }
    return w * h
}

print(Area(2))
print(Area(2, 5))
```

```output
4
10
```

### OS2005: wrong number of arguments

```okayscript error=OS2005
module count

function Add(int a, int b) -> int {
    return a + b
}

function main() {
    print(Add(1, 2, 3))
}
```

```text
count.okay:8:11: error OS2005: `Add` takes 2 arguments, got 3
        print(Add(1, 2, 3))
              ^
```

Fix: pass exactly the parameters (or give the last ones default values). `print` takes any number of values and
writes them with a space between them (`print("hp", hp)`).

### OS2006: changing a parameter

A parameter without `ref` is only lent to be read.

```okayscript error=OS2006
module param

function Reset(int n) {
    n = 0
}

function main() {
    int x = 5
    Reset(x)
}
```

```text
param.okay:4:5: error OS2006: `n` is a parameter: it can be read, not changed (`ref` lends it to be changed)
        n = 0
        ^
```

Fix: make it `ref` and write `ref` at the call.

```okayscript run
function Reset(ref int n) {
    n = 0
}

int x = 5
Reset(ref x)
print(x)
```

```output
0
```

The same rule for methods: a method that changes its struct takes `ref this` (`this method borrows \`this\` to read:
write \`ref this\` to change it`).

### OS2007: used before it is set

```okayscript error=OS2007
module unset

function main() {
    int total
    for (int i = 0; i < 3; i++) {
        total += i
    }
    print(total)
}
```

```text
unset.okay:6:9: error OS2007: `total` is used before it is set
            total += i
            ^
```

Fix: start it with a value.

```okayscript run
int total = 0
for (int i = 0; i < 3; i++) {
    total += i
}
print(total)
```

```output
3
```

### OS2008: missing return

The compiler checks every path. See [Functions and Control Flow](Functions-and-Control-Flow#results-and-return).

### OS2009: needs unsafe

Taking an address, reading through a pointer, raw system calls and C calls need an `unsafe` block.

```okayscript error=OS2009
module address

function main() {
    int x = 1
    ptr<int> p = &x
}
```

```text
address.okay:5:18: error OS2009: `&` needs an `unsafe` block
        ptr<int> p = &x
                     ^
```

Fix: put the pointer code in `unsafe { }` (and keep it as short as possible).

```okayscript run
int x = 1
unsafe {
    ptr<int> p = &x
    *p = 5
}
print(x)
```

```output
5
```

### OS2010: a field missing in a struct literal

A struct literal must set every field that has no starting value.

```okayscript error=OS2010
module literal

struct Vec2 {
    public int x
    int y
}

function main() {
    var v = Vec2 { x = 1 }
    print(v.x)
}
```

```text
literal.okay:9:13: error OS2010: field `y` of Vec2 is not set (and has no starting value)
        var v = Vec2 { x = 1 }
                ^
```

Fix: set the field, or give it a starting value in the struct (`int y = 0`).

```okayscript run
struct Vec2 {
    public int x
    public int y = 0
}

var v = Vec2 { x = 1 }
print(v.y)
```

```output
0
```

### OS2011: not in the language yet

The feature is planned but not built, or is not part of module files. The message names the stage or the reason.
Common ones: number suffixes (`5L`, `1.0f`),
a slice in a function type's parameters or result, `ptr<void>` in the old places. (`do`-`while`, `extend`, interface
default bodies and generic interfaces were OS2011 before 2026-12-03; methods with their own type parameters, `extend`
of a generic type and several bases before round E6; `const` type parameters and a constraint on an interface's type
parameter before 2026-12-10. They are in the language now.)

```okayscript error=OS2011
module suffix

function main() {
    print(5L)
}
```

```text
suffix.okay:4:11: error OS2011: a number suffix is not in the language: the type comes from where the number is used, or write `as`
        print(5L)
              ^
```

Fix: write the type where the value goes (`long n = 5`) or use `as` (`5 as long`).

### OS2012: mixed types in an operator

```okayscript error=OS2012
module mix

function main() {
    int count = 3
    double total = 10.0
    print(total / count)
}
```

```text
mix.okay:6:17: error OS2012: `/` mixes double and int: convert one side with `as`
        print(total / count)
                    ^
```

Fix: convert the integer to a float with `as`.

```okayscript run
int count = 3
double total = 10.0
print(total / (count as double))
```

```output
3.3333333333333335
```

The same code OS2012 is used for `+` on strings (build a `string` instead), `<` on `string_view`, `foreach` over a `List`
(use an index loop), `switch` on a `bool` (use `if` or `match`), and `==` on a struct without an `Equals` method.

### OS2013: a statement that does nothing

```okayscript error=OS2013
module nothing

function main() {
    int x = 1
    x + 1
}
```

```text
nothing.okay:5:5: error OS2013: this statement does nothing
        x + 1
        ^
```

Fix: you probably meant `x += 1` or `x = x + 1`.

### OS2014: nothing to run, or a wrong main

A program is its top-level statements, or an explicit `main`: `function main()` or `function main() -> int`, with no
parameters. Arguments come from `os.Args()` (`import okay.os`). A file with neither has nothing to run:

```okayscript error=OS2014
function Helper() -> int {
    return 1
}
```

```text
helper.okay:1:1: error OS2014: nothing to run: write statements at the top of the file, or a `function main()`
    function Helper() -> int {
    ^
```

A top-level `return` gives the exit code, so its value is an `int`:

```okayscript error=OS2014
long n = 3
return n
```

```text
exit.okay:2:8: error OS2014: a top-level `return` gives the exit code: an int, found long
    return n
           ^
```

Fix: `return n as int`. An explicit `main` must take nothing and return nothing or an `int`:

```okayscript error=OS2014
module wrongmain

function main() -> long {
    return 0
}
```

```text
wrongmain.okay:3:10: error OS2014: `main` returns int or nothing
    function main() -> long {
             ^
```

### OS2016: conversion not allowed

```okayscript error=OS2016
module toBool

function main() {
    int n = 1
    bool b = n as bool
    print(b)
}
```

```text
toBool.okay:5:16: error OS2016: cannot convert int to bool with `as`
        bool b = n as bool
                   ^
```

Fix: compare instead: `bool b = n != 0`. For characters, go through `unsigned int` (`c as unsigned int`, `v as char`).

### OS2019 and OS2022: changing what cannot change

`string_view` values, `.length`, and constants are read-only.

```okayscript error=OS2022
module constant

const LIMIT = 10

function main() {
    LIMIT = 20
}
```

```text
constant.okay:6:5: error OS2022: `LIMIT` is a constant: it cannot be changed
        LIMIT = 20
        ^
```

Fix: use a module variable (`int limit = 10`) when it has to change.

### OS2020: not a constant

Array sizes, `case` values and the starting values of module variables must be known while compiling.

```okayscript error=OS2020
module arraysize

function main() {
    int n = 4
    int[n] cells
}
```

```text
arraysize.okay:5:9: error OS2020: `n` is not a constant: an array size is known while compiling
        int[n] cells
            ^
```

Fix: use a `const`, or a `List<int>` when the size is only known while running.

```okayscript run
const N = 4

int[N] cells
cells[3] = 9
print(cells[3])
List<int> grow = List<int>()
for (int i = 0; i < 6; i++) {
    grow.Push(i)
}
print(grow.Length())
```

```output
9
6
```

### OS2024 and OS2026: break and switch cases

`case` bodies do not fall through, so an empty case is refused:

```okayscript error=OS2026
module emptycase

function main() {
    int v = 1
    switch (v) {
        case 1:
        case 2:
            print("one or two")
        default:
            print("other")
    }
}
```

```text
emptycase.okay:6:9: error OS2026: this case has no statements (cases do not fall through: write `case 1, 2:` to share one, or `{}` to do nothing)
            case 1:
            ^
```

Fix: list the values in one case.

```okayscript run
int v = 1
switch (v) {
    case 1, 2:
        print("one or two")
    default:
        print("other")
}
```

```output
one or two
```

### OS2027: module not found

`import x.y` looks for `x/y.okay` beside the importing file, then beside the main file, then in the standard library.

```okayscript error=OS2027
module lost
import helpers

function main() {
}
```

```text
lost.okay:2:1: error OS2027: cannot find module `helpers` (looked for helpers.okay beside this file)
    import helpers
    ^
```

Fix: put `helpers.okay` (starting with `module helpers`) beside the file, or correct the name.

### OS2030: a private name from another module

```okayscript file=shop.okay
module shop

function Price() -> int {
    return 5
}
```

```okayscript error=OS2030
module buyer
import shop

function main() {
    print(shop.Price())
}
```

```text
buyer.okay:5:16: error OS2030: `Price` is private to module `shop`: add `public` to use it from another module
        print(shop.Price())
                   ^
```

Fix: write `public function Price() -> int` in `shop.okay`.

### OS2048 and OS2049: ref at the call

A `ref` parameter needs `ref` at the call (OS2048), and one call cannot lend the same value twice to be changed
(OS2049). Different parts of one value are fine: different fields (`Basis(c.n, ref c.t1, ref c.t2)`, which also reads
a third field), array items at different constant indexes, and two items of one List (`Apply(ref xs[i], ref xs[j])`,
checked while the program runs: a panic when i == j). Still refused: the same field twice, the same index expression
twice (`ref xs[i], ref xs[i]`), an item with its whole List (`Grow(ref xs[0], ref xs)`: Grow could move the items), two
`ref m.At(k)` of a Map (At may grow it), and a `ref` local that may be the same item as another argument. A new struct,
array or tuple literal that only reads the lent value is a copy, so `s.items.Push(Item { n = s.count })` is fine;
`xs.Push(xs[0])` (an item of the List being pushed to, passed by its address) is not.

```okayscript error=OS2049
module twiceLent

function Swap(ref int a, ref int b) {
    int t = a
    a = b
    b = t
}

function main() {
    int x = 1
    Swap(ref x, ref x)
}
```

```text
twiceLent.okay:11:21: error OS2049: `x` is lent to be changed twice in this call
        Swap(ref x, ref x)
                        ^
```

### OS2050: match does not cover every value

```okayscript error=OS2050
module cover

function main() {
    int n = 3
    match (n) {
        0 => print("zero")
        1 => print("one")
    }
}
```

```text
cover.okay:5:5: error OS2050: this `match` does not cover every other value (add `_ =>`)
        match (n) {
        ^
```

Fix: add an arm for the rest.

```okayscript run
int n = 3
match (n) {
    0 => print("zero")
    1 => print("one")
    _ => print("more")
}
```

```output
more
```

### OS2053: type arguments cannot be worked out

```okayscript error=OS2053
module infer

function Zero<T>() -> T {
    T v
    return v
}

function main() {
    print(Zero())
}
```

```text
infer.okay:9:11: error OS2053: cannot tell what `T` is for `Zero`: write Zero<T>(..)
        print(Zero())
              ^
```

Fix: write the type argument: `Zero<int>()`.

### OS2057 and OS2059: moves

A value that needs cleanup (`string`, `List`, ...) moves when it is assigned to another variable, passed to an `own`
parameter or put in a collection. The old variable cannot be used until it is set again.

```okayscript error=OS2059
module moved

function main() {
    string a = string("hello")
    string b = a
    print(a.AsStr())
}
```

```text
moved.okay:6:11: error OS2059: `a` was moved on line 5: it cannot be used until it is set again
        print(a.AsStr())
              ^
```

Fix: use the new owner, or set the old variable again. To share without moving, pass it to a read parameter (no
word), which only lends it. See [Memory Management](Memory-Management).

```okayscript run
function Show(string s) {
    print(s.AsStr())
}

string a = string("hello")
Show(a)
string b = a
print(b.AsStr())
a = string("again")
print(a.AsStr())
```

```output
hello
hello
again
```

### OS2060: a module variable that needs cleanup

```okayscript error=OS2060
module globallist

List<int> items

function main() {
}
```

```text
globallist.okay:3:11: error OS2060: a module variable cannot hold a List<int>: it needs cleanup, and only a reference to a class object (`T?`) can be a module variable (keep this in a function and lend it with `ref`)
    List<int> items
              ^
```

Fix: keep the list in `main` and lend it to the functions that need it with `ref`.

```okayscript run
function Add(ref List<int> items, int v) {
    items.Push(v)
}

List<int> items = List<int>()
Add(ref items, 4)
Add(ref items, 5)
print(items.Length())
```

```output
2
```

### OS2063: an interface method is missing

A struct that says `: Shape` must have every method of Shape that has no default body, written with the same `this`
mode, parameters and result. Methods with a default body may be left out.

```okayscript error=OS2063
module missingmethod

interface Shape {
    function Area(this) -> double
    function Name(this) -> string_view {
        return "shape"
    }
}

struct Ring : Shape {
    double r
}

function main() {
    Ring g = Ring { r = 1.0 }
    print(g.Name())
}
```

```text
missingmethod.okay:10:15: error OS2063: Ring does not have `Area`, which Shape needs
    struct Ring : Shape {
                  ^
```

Fix: write the method (`Name` keeps its default).

```okayscript run
interface Shape {
    function Area(this) -> double
    function Name(this) -> string_view {
        return "shape"
    }
}

struct Ring : Shape {
    public double r
    public function Area(this) -> double {
        return 3.0 * r * r
    }
}

Ring g = Ring { r = 1.0 }
print(g.Name())
print(g.Area())
```

```output
shape
3.0
```

A default body may use only the interface's own methods; reading a field of the struct in it is OS2063 too (see
[Default method bodies](Structures-and-Objects#default-method-bodies)).

### OS2064: a lambda kept too long

See [Functions and Control Flow](Functions-and-Control-Flow#function-values-and-lambdas): write `own (..) => ..` to
make a lambda that keeps copies and can be returned or stored.

### OS2080 to OS2084: threads

`spawn` needs `import okay.thread` (OS2080). What goes to another thread must be Transferable (OS2082), and a module
variable used by a spawned function must be `threadlocal` or synchronized (OS2084).

```okayscript error=OS2084
module race
import okay.thread

long counter

function Bump() {
    counter += 1
}

function main() {
    var h = spawn Bump()
    h.Join()
}
```

```text
race.okay:7:5: error OS2084: `counter` is a module variable that every thread shares, and `Bump` runs on the thread `spawn Bump` starts (race.okay:11) and uses it without synchronization (a data race): make it `threadlocal`, an Atomic or a Mutex, or give the thread its own value
        counter += 1
        ^
```

Fix: make the counter an `Atomic` (or a `threadlocal` when each thread needs its own). See
[Multithreading and Async](Multithreading-and-Async).

```okayscript run
module racefixed
import okay.thread
import okay.sync

sync.Atomic<long> counter

function Bump() {
    counter.Add(1, sync.Order.SeqCst)
}

function main() {
    var h = spawn Bump()
    h.Join()
    print(counter.Load(sync.Order.SeqCst))
}
```

```output
1
```

### OS2090 to OS2095: typed errors

Every call of a function that `throws` needs `try` (pass the error on) or `catch value` (use a value instead).
See [Functions and Control Flow](Functions-and-Control-Flow#typed-errors-throws-try-catch).

```okayscript error=OS2091
module passon

enum E { Bad }

function Get(int v) -> int throws E {
    if (v < 0) {
        throw E.Bad
    }
    return v
}

function Twice(int v) -> int {
    return try Get(v) * 2
}

function main() {
    print(Twice(2))
}
```

```text
passon.okay:13:16: error OS2091: `Get` gives an error E, but nothing here takes it: write `throws E` after the parameters of `Twice`, or handle it with `catch`
        return try Get(v) * 2
                   ^
```

Fix: say that `Twice` can fail too, and handle the error where it ends.

```okayscript run
enum E { Bad }

function Get(int v) -> int throws E {
    if (v < 0) {
        throw E.Bad
    }
    return v
}

function Twice(int v) -> int throws E {
    return try Get(v) * 2
}

print(Twice(2) catch 0)
print(Twice(-1) catch 0)
```

```output
4
0
```

### OS2099: when tests only build constants

A `when` condition may use only `os` (`linux`, `windows`), `arch` (`x64`, `arm64`), `release`, `debug`, `panic_hook`,
`object` and `freestanding`. See
[when](Functions-and-Control-Flow#when-choices-made-while-compiling).

```okayscript error=OS2099
module whenconst

function main() {
    when platform == linux {
        print(1)
    }
}
```

```text
whenconst.okay:4:10: error OS2099: `platform` is not a build constant: `when` tests `os`, `arch`, `release`, `debug`, `panic_hook`, `object` or `freestanding`
        when platform == linux {
             ^
```

Fix:

```okayscript run
when os == linux {
    print(1)
} else {
    print(2)
}
```

```output
1
```

### OS2100: not a type name in OkayScript

Since 2026-12-04 the built-in types have the C++ names, with fixed sizes: `signed char`, `short`, `int`, `long`,
`unsigned char`, `unsigned short`, `unsigned int`, `unsigned long`, `float`, `double`, `bool`, `char`, and the text
types `string_view` and `string`. Every other spelling is refused with OS2100, at the line and column where it is
written, and the message says what to write. See [Data Types and Variables](Data-Types-and-Variables#integers).

A name from before 2026-12-04 (`i8` `i16` `i32` `i64` `u8` `u16` `u32` `u64` `isize` `usize` `f32` `f64` `str`
`String`, and the alias words `sbyte` `byte` `ushort` `uint` `ulong`):

```okayscript error=OS2100
module oldnames

function Twice(i64 x) -> i64 {
    return x * 2
}

function main() {
    print(Twice(21))
}
```

```text
oldnames.okay:3:26: error OS2100: `i64` is not a type in OkayScript any more: write `long`
    function Twice(i64 x) -> i64 {
                             ^
```

```okayscript error=OS2100
module oldtext

function main() {
    String s = String("hi")
    print(s.AsStr())
}
```

```text
oldtext.okay:4:5: error OS2100: `String` is not a type in OkayScript any more: write `string`
        String s = String("hi")
        ^
```

`signed` or `unsigned` alone (in C++ they mean `int` and `unsigned int`; OkayScript asks for the full name):

```okayscript error=OS2100
module signedalone

function main() {
    signed n = -3
    print(n)
}
```

```text
signedalone.okay:4:5: error OS2100: `signed` alone is not a type in OkayScript: write `signed char` (8 bits), or `short`, `int` or `long` (they are signed)
        signed n = -3
        ^
```

A C++ spelling with more words than the OkayScript name (`long long`, `long int`, `short int`, `signed int`,
`unsigned long long`, `long double`):

```okayscript error=OS2100
module longlong

function main() {
    long long big = 9000000000
    print(big)
}
```

```text
longlong.okay:4:5: error OS2100: `long long` is not a type in OkayScript: write `long` (64 bits on every target)
        long long big = 9000000000
        ^
```

Fix: write the name the message gives. `long` is 64 bits on every target (also on Windows, where C++'s `long` is 32
bits), so `long long` is not needed. To change old source files all at once, run
`python3 scripts/okayscript_migrate_types.py FILE_OR_FOLDER` (it rewrites the type names in `.okay` files and leaves
everything else alone).

```okayscript run
function Twice(long x) -> long {
    return x * 2
}

print(Twice(21))
string s = string("hi")
print(s.AsStr())
int n = -3
print(n)
long big = 9000000000
print(big)
List<unsigned char> bytes = List<unsigned char>()
bytes.Push(200)
print(bytes[0] as unsigned long)
```

```output
42
hi
-3
9000000000
200
```

### OS2101: a declaration in the old form

Since 2026-12-05 every named function and method is written `function Name(parameters) -> result` (nothing after the
parameters for no result), a constructor `constructor(parameters) { ... }` and a destructor `destructor() { ... }`
(both inside the struct or class, without `function` and without `this`). The old forms are refused with OS2101 at
their first word, and the message says what to write. See [Functions and Control Flow](Functions-and-Control-Flow#functions)
and [Structures and Objects](Structures-and-Objects#constructor-making-a-value).

The result type first:

```okayscript error=OS2101
module oldfunction

long Twice(long x) {
    return x * 2
}

function main() {
    print(Twice(21))
}
```

```text
oldfunction.okay:3:1: error OS2101: a function is written `function Name(parameters) -> result`: write `function Twice(...) -> long`
    long Twice(long x) {
    ^
```

A method named `Init` (the constructor before 2026-12-05):

```okayscript error=OS2101
module oldinit

struct P {
    long hp
    function Init(long h) { hp = h }
}

function main() {
    P p = P(3)
}
```

```text
oldinit.okay:5:14: error OS2101: a constructor is written `constructor(parameters) { ... }` (no `function`, no `this`); `Init` is not a method name any more
        function Init(long h) { hp = h }
                 ^
```

Fix: write what the message says. To change old source files all at once, run
`python3 scripts/okayscript_migrate_types.py FILE_OR_FOLDER`: it rewrites the type names and then the declarations
(functions, methods, `Init` and `Cleanup` methods) of `.okay` files, and leaves the rest alone.

```okayscript run
struct P {
    long hp
    public constructor(long h) { hp = h }
    destructor() { print(0) }
    public function Twice(this) -> long { return hp * 2 }
}

P p = P(21)
print(p.Twice())
```

```output
42
0
```

### OS2102: a library module under its old std name

Since 2026-12-05 the library's modules are `okay.<name>` (`okay.core`, `okay.math`, `okay.os.cmdline`, ...; the files
in `okayscript/okay/`), not `std.<name>`. The old names are refused with OS2102 at the module name, in an `import`, a
`module` line, a type (`std.collections.List<long>`) or an expression (`std.math.Sqrt(x)`), and the message names the
new module. See [Standard Library Reference](Standard-Library-Reference#how-to-read-this-page).

```okayscript error=OS2102
module oldimport

import std.math

function main() {
    print(math.Sqrt(16.0))
}
```

```text
oldimport.okay:3:8: error OS2102: `std.math` is now `okay.math`: write `import okay.math`
    import std.math
           ^
```

Fix: write `okay` for `std`. `python3 scripts/okayscript_migrate_types.py FILE_OR_FOLDER` does it for whole files
(its step 3 renames the modules in code, comments, messages and paths).

```okayscript run
import okay.math

print(math.Sqrt(16.0))
```

```output
4.0
```

### OS2103 to OS2109: expressions (round E1)

The forms of expressiveness round E1 (2026-12-05; native compiler only): `if` and `match` as values, optionals with
`??`, `?.` and `is Has(v)`, structs made from their fields and `with`, leaving on an error, `from` cases, the wrapping
operators. Their own refusals:

- **OS2103**: `if (c) a` where a value is wanted: write the `else` value too.
- **OS2104**: `x is Has(v)` names `v` only as a test of an `if` or `while` condition (alone or joined with `&&`); inside
  `!`, `||` or an argument, use `_` (`x is Has(_)`) or move the test into the condition. A later test of a chain may not
  name parts of a new value that needs cleanup: put that value in a variable first.
- **OS2105**: `throw E.Case` (and `return`, `break`, `continue` after `catch`) gives no value: it stands as a branch of
  an `if` or an arm of a `match` used as a value, after `??` or after `catch`.
- **OS2106**: a case `Case(from E e)` carries exactly that one value, and one case per error type.
- **OS2107**: `with` copies struct values; a class value is a reference to a shared object (make a new one).
- **OS2108**: a branch gives a `string_view` (or slice) of a value made in the branch, which ends with it.
- **OS2109**: `math.WrappingAdd/Sub/Mul` are the operators `+%`, `-%`, `*%`.

Also new with round E1: OS2059 for a pattern's name used after the variable it points into was changed
("`v` points into `s`, which was changed, moved or lent on line 8"), for `is` and for `match` arms.

```okayscript error=OS2103
module noelse

function main() {
    long x = 3
    long y = if (x > 2) 10
}
```

```text
noelse.okay:5:14: error OS2103: an `if` that gives a value needs `else` with the value for the other case: if (c) a else b
        long y = if (x > 2) 10
                 ^
```

```okayscript error=OS2104
module notname

function main() {
    long? h = 4
    if (!(h is Has(v))) {
        print(0)
    }
}
```

```okayscript error=OS2109
module oldwrap

import okay.math

function main() {
    unsigned int h = 7
    print(math.WrappingMul(h, 3))
}
```

Fix for OS2109: `print(h *% 3)`; `python3 scripts/okayscript_migrate_types.py FILE_OR_FOLDER` rewrites the calls (its
step 4).

```okayscript run
module newwrap

function main() {
    unsigned int h = 4000000000
    print(h *% 3)
}
```

```output
3410065408
```

### OS2110: both main and top-level statements

A program file is either its top-level statements or an explicit `function main()`, so the program has one start.
With both, it is not clear which one is the program:

```okayscript error=OS2110
print("top")

function main() {
    print("main")
}
```

```text
both.okay:1:1: error OS2110: this file has `function main()` and statements at the top level: put the statements inside `main`, or delete `main` (the top-level statements are then the program)
    print("top")
    ^
```

Fix: move the statements into `main`, or delete `main` and keep its body at the top level.

### OS2111: a statement in a module file

A module file (one that starts with `module name`) is for reusable code: declarations only. Importing it must not run
anything, so statements at its top level are refused:

```okayscript error=OS2111
module tools

public function Helper() -> int {
    return 1
}

print(Helper())
```

```text
tools.okay:7:1: error OS2111: a module file holds declarations only; statements at the top level are for a program file (no `module` line): move this into a function
    print(Helper())
    ^
```

Fix: put the statements in a function (or in `function main()` when this is the program), or delete the `module`
line when the file is the program itself.

### OS2112: a function uses a top-level variable

The variables of a program file's top-level code belong to that code (they are locals of the program's `main`, kept in
registers and cleaned up at the end). A function cannot see them:

```okayscript error=OS2112
int count = 5

function Show() {
    print(count)
}

Show()
```

```text
count.okay:4:11: error OS2112: `count` is a variable of the program's top-level code; a function cannot use it: pass it as a parameter, or make it a `const`
        print(count)
              ^
```

Fix: pass it as a parameter, or make it a `const` when it never changes:

```okayscript run
const int count = 5

function Show(int extra) {
    print(count + extra)
}

Show(1)
```

```output
6
```

A program that needs a variable shared by its functions (a counter every function changes, an `Atomic` the threads
share) keeps the module form: `module name`, the module variable, and `function main()`.

### OS2113: top-level statements in an object file

`okayscript build --emit obj` makes an object for a C or C++ program, whose own `main` runs; nothing would run the
top-level statements:

```okayscript error=OS2113 flags=--emit,obj
export "C" function Add(int a, int b) -> int {
    return a + b
}

print(Add(1, 2))
```

```text
add.okay:5:1: error OS2113: an object for a C or C++ program has no main of its own, so top-level statements would never run: put them in an `export "C"` function
    print(Add(1, 2))
    ^
```

Fix: delete the statements, or move them into an `export "C"` function the C or C++ program calls.

### OS2120 to OS2125: generic maths (round E2)

Round E2 (2026-12-05; native compiler only) made okay.math one generic library (`math.Abs(x)` for every number type),
gave generics the constraints the built-in types meet (`Ordered`, `math.Number`, `math.Integer`, `math.Floating`),
a choice by type (`when T == float`) and `Self` ([Language Reference](Language-Reference#generics-and-constraints)).
Their refusals:

- **OS2120**: an okay.math name ending in `F32` (`math.SinF32`, `math.BitsF32`) or `PI_F32` and the other float
  constants. Write the name without `F32`; the type comes from the argument (`math.Sin<float>(0.5)` when only literals
  are given). `python3 scripts/okayscript_migrate_types.py FILE_OR_FOLDER` rewrites them (its step 5).
- **OS2121**: `Self` in a plain function or a type: it names the type in an interface and in a struct's methods only.
- **OS2122**: a value of an interface whose methods take `Self` (`Ordered`, or your own): such an interface is a
  constraint, `function F<T: Ordered>(T x)`.
  `okayscript script` refuses OS2121 and OS2122 the same way, while reading the script (since 2026-12-12).
- **OS2123**: `when T == float` in code that has no type parameter `T`.
- **OS2124**: inside a generic, an operator, a literal or an `as` that the constraints of `T` do not give: `+` needs
  `math.Number`, `%` and the bit operators `math.Integer`, a float literal `math.Floating`, `<` `Ordered`.
- **OS2125**: `struct S : math.Number` (or `Integer`, `Floating`): only the built-in number types are those. A struct
  can be `Ordered`, with `function Compare(this, S other) -> int`.

A type argument that does not meet a constraint is OS2062, which names the types that do: `math.Sin(3)` gives "int
does not implement math.Floating (float and double), which Sin needs of `T`".

```okayscript error=OS2120
module oldmath
import okay.math

function main() {
    float x = -2.5
    print(math.AbsF32(x))
}
```

Fix for OS2120: `print(math.Abs(x))`.

```okayscript error=OS2124
module needint
import okay.math

function Odd<T: math.Number>(T x) -> bool {
    return x % 2 == 1
}

function main() {}
```

Fix for OS2124: `function Odd<T: math.Integer>(T x) -> bool` (a float has no `%`).

### OS2130 to OS2135: attributes, okay.meta, made methods and enum reflection (round E3)

Round E3 (2026-12-05; native compiler only) added attributes (`@packed`, `@align(n)`, declared ones), okay.meta (a type's
fields and cases walked while compiling), the methods okay.core's Equality, Hashing, Ordered, Copying and Text make from
a type's fields, `math.Fieldwise`, and enum reflection (`e.Name()`, `E.Count`, `E.Cases()`, `E.FromValue(n)`, `T[E]`).
Their refusals:

- **OS2130**: an attribute nobody declared (declare it with `attribute name`), `@packed`/`@align` anywhere but before a
  struct, `@align` with something other than a power of two from 1 to 16, an attribute before a statement or `extend`.
- **OS2131**: okay.meta misused: the loop's name used as a value (use `f.name`, `f.Get(v)` ...), `meta.Fields` of a
  type that is not a struct (an enum: `meta.Cases`), `meta.Fields<T>()` outside `when foreach`, `f.Get(v)` over a case's
  values where nothing tested `c.Is(v)`.
- **OS2132**: a struct lists Equality (or Hashing, Ordered, Copying, Text), and one of its fields has a type without that
  method: give that type the interface too, or write the method by hand. The error is at the field. The same for `==`,
  Hash, Compare, Copy or print of an enum with values, at the case's value.
- **OS2133**: `math.Fieldwise<T>` on a struct with a field that is not a T.
- **OS2134**: `E.Cases()` or `E.FromValue(n)` on an enum whose cases carry values; `T[E]` with an E whose cases are not
  numbered 0, 1, 2 ... in order.
- **OS2135**: a `T[E]` array indexed by a number: index it with `E.Case`, or walk it with `foreach`.

```okayscript error=OS2132
struct Plain {
    public int x
}
struct Key : Equality {
    public int id
    public Plain p
}
print(Key { id = 1, p = Plain { x = 2 } } == Key { id = 1, p = Plain { x = 2 } })
```

Fix for OS2132: `struct Plain : Equality { int x }` (Plain gets its own `Equals`), or write `Key`'s `Equals` by hand.

```okayscript error=OS2135
enum Stat { Health, Mana }
float[Stat] s = [1.0, 2.0]
print(s[0])
```

Fix for OS2135: `print(s[Stat.Health])`.

### OS2140 and OS2141: a type a library does not take, a word an attribute does not take (round E4)

Round E4 (2026-12-05; native compiler only) added typed JSON and binary ([okay.json](Standard-Library-Reference#okayjson),
[okay.binary](Standard-Library-Reference#okaybinary)), written field by field while compiling.

- **OS2140**: a library's generic code reached `meta.Refuse("why")` for a type it does not take. From okay.json and
  okay.binary it is shown at the field and names it: a field whose type JSON (or the binary form) has no form for (a
  function value, a class, a pointer, an enum with values, a `Map` whose keys are not `string`, a `dynamic` in binary), or
  a `string_view` field read from text. Fix: give the field a type the module takes (`string` for text, a struct that
  lists `json.Fields`, a plain enum), or mark it `@json(skip)` / `@binary(skip)`.
- **OS2141**: an attribute that lists the words it takes (`attribute json(skip, required, names, strict)`) was given
  another word, often a misspelling. Fix: one of the listed words.

```okayscript error=OS2140
import okay.json

struct Button : json.Fields {
    public string label
    public () => int onClick
}

print(json.Write(Button { label = string("ok"), onClick = () => 1 }))
```

Fix for OS2140: `@json(skip) () => int onClick` (the field is neither written nor read), or keep the action out of the
saved struct.

```okayscript error=OS2141
import okay.json

struct Cookie : json.Fields {
    string name
    @json(skp) bool persistent = false
}

print(json.Write(Cookie()))
```

Fix for OS2141: `@json(skip)`.

```okayscript error=OS2122
module ordvalue

function main() {
    Ordered o = 5
}
```

Fix for OS2122: take the value as a type parameter, `function Show<T: Ordered>(T o)`.

### OS2150 to OS2154: interpolated strings and okay.text's names (round E5)

Round E5 (2026-12-05; native compiler) added interpolated strings with our own format marks ([Language
Reference](Language-Reference#interpolated-strings)) and okay.text's text tools.

- **OS2150**: a hole's value has no text form (a struct that does not list `Text`, a pointer, a function value), or no
  value (a call of a function that returns nothing). Fix: list `Text` on the struct (`struct Point : Text`), or write
  the fields you want (`{p.x},{p.y}`).
- **OS2151**: the interpolated string is written wrongly: format marks outside our set (`{n:>8}`: write `{n:8}`), an
  empty hole (`{}`: write `{{` for a brace), a hole with no `}`, or two values in one hole.
- **OS2152**: a format mark that does not fit the value: `x`/`X` takes whole numbers, `.N` float and double, `+` and
  `0` numbers. Fix: cast (`{d as long:x}`) or drop the mark.
- **OS2153**: `find`, `startsWith` and `endsWith` are now `Find`, `StartsWith` and `EndsWith` (the migration tool's
  `--text-tools` step renames them).
- **OS2154**: `$"..."` is made while the program runs; a module variable's or constant's value is worked out while
  compiling. Fix: make the string in a function.

```okayscript error=OS2150
struct Point {
    public long x
    public long y
}
Point p = Point(1, 2)
print($"at {p}")
```

Fix for OS2150: `struct Point : Text { ... }` (then `at Point { x = 1, y = 2 }`), or `$"at {p.x},{p.y}"`.

```okayscript error=OS2152
double d = 1.5
print($"{d:x}")
```

Fix for OS2152: `{d:.3}` for digits after the point, or `{math.Bits(d):x}` for the bits.

### OS2155 to OS2158: the view rule (round E5)

A `string_view` taken from a `string` points into its bytes ([Memory Management](Memory-Management#views-of-strings)).

- **OS2155**: the view is used after its string changed, moved or was lent with `ref`; or it is read in a loop whose
  string changes in it; or the string changes while a `foreach` walks it (or its `Split` pieces); or one call is given
  the view and lent the string to change. Fix: take the view again after the change (`v = s.AsStr()`), take it inside
  the loop, collect the changes and make them after the loop, or keep a copy (`string(v)`).
- **OS2156**: the view would outlive its string: kept in a variable declared outside the string's block, in the
  caller's place (`ref` parameter, `this`) when the string is this function's own, in a class object or a module
  variable, or taken from a new string of the statement (`Make().AsStr()`) or from a string inside a class object.
  Fix: keep a `string` (a copy) there instead, or keep the string in a variable as long as the view.
- **OS2157**: the function returns a view of its own string or of a new one. Fix: return a `string`, or take the text
  as a parameter and return a view of that.
- **OS2158**: a function value that looks into a local string is given away with `own` (it could run later). Fix:
  capture a copy (`string(v)`).

```okayscript error=OS2155
string s = string("x")
string_view v = s.AsStr()
for (int i = 0; i < 3; i++) {
    print(v)
    s.Append("y")
}
```

Fix for OS2155: take the view inside the loop (`string_view v = s.AsStr()` as the loop's first line), or append to
another string.

```okayscript error=OS2156
function Make() -> string {
    return string("made")
}
string_view v = Make().AsStr()
print(v)
```

Fix for OS2156: `string m = Make()` then `string_view v = m.AsStr()`, or keep the string: `string v = Make()`.

Round E6 (design note 70) made a slice (`T[]`) a view too: the same three codes stop a slice of a List being used after
the List changes (OS2155: `long[] v = l.Items()`, then `l.Push(..)`, then `v[0]`; take the slice again after the
change), a slice kept longer than its array (OS2156), and a function returning a slice of its own array (OS2157: return
a List with `.ToList()`, or take the items as a parameter). Changing an array's items does not end its slices.

### OS2160 to OS2165: round E6 (methods' type parameters, ref locals, tuples, foreach, queries)

- **OS2160**: an interface method with type parameters of its own (a call through an interface value cannot pick a
  copy: make it a function, or a method of the types), `extend List<long>` (write `extend List<T>`), or an interface
  value passed on as its second base (`interface C : A, B`, then `B b = c`: make the B from the struct).
- **OS2161**: `ref var x = 5` (a `ref` local names a place that exists; write `var x = 5`), a `ref` to a class object's
  field, `foreach (ref c in text)` (text is read only), a range kept as a value (`var r = (0..10)`: walk it), a slice in
  a class object (keep a List).
- **OS2162**: `t.item0` on a tuple (take it apart with `var (a, b) = t`), `var (a, b) = (1, 2, 3)` (name each item, or
  `_`), a tuple of more than 4 items (use a struct).
- **OS2163**: `foreach (v in map)` (write `foreach (k, v in map)`), `foreach (i, n in 0..3)` (a range gives one number),
  `foreach (x in xs.Indexed())` (write `foreach (i, x in ..)`).
- **OS2164**: a lambda in a query with statements (`(x) => { long y = x * 2  return y > 3 }`: write
  `(x) => x * 2 > 3`, or call a function), or with the wrong number of parameters for the step.
- **OS2165**: `var big = xs.Keep(..)` (a view is walked where it is written: end it with `.ToList()` to keep the
  items, or walk it with foreach), `xs.Keep(..).Reversed()` (write Reversed first), `Iterate(..)` without `First(n)` or
  a result that stops.

```okayscript error=OS2164
List<long> xs = List<long>()
print(xs.Keep((x) => {
    long y = x * 2
    return y > 3
}).Total())
```

Fix for OS2164: `xs.Keep((x) => x * 2 > 3).Total()`.

### OS2170 to OS2175: structured threads (round E7)

`thread.Gather`, `thread.Each` and `thread.Scope` let their lambdas read the caller's variables in place, because every
thread has ended before the call returns. What makes that safe is checked where the lambda is written:

- **OS2170**: give the call a lambda written there, or a function's name, not a variable holding a function value or
  an `own` lambda.
- **OS2171**: a task (or the Scope's own lambda) changes a borrowed variable: `count += 1`, `xs.Push(..)`, `ref x`,
  `foreach (ref ..)`. Give each task's result back through `Gather`, or keep the variable in an `okay.sync` `Atomic`,
  `Mutex` or `Channel`, which change through their methods.
- **OS2172**: a raw pointer or a plain class object used by a task: make the class `shareable class`, or pass numbers.
- **OS2173**: declare the variable before `thread.Scope`; a task cannot start other tasks with `s` (use a Scope inside
  the task).
- **OS2174**: start a task that can fail directly in the Scope's lambda, outside `try`; a Scope throws one error type.
- **OS2175**: return a `string` (or another owning value) from a Gather task, not a `string_view`.

```okayscript error=OS2173
import okay.thread

thread.Scope((s) => {
    long mine = 3
    s.Start(() => { print(mine) })
})
```

Fix for OS2173: write `long mine = 3` before `thread.Scope((s) => { .. })`.

### OS2180 and OS2181: export "C" lists (round E8)

An `export "C" "prefix_" { name = Target }` list makes C functions from this module's functions and methods
([Native Library Interoperability](Native-Library-Interoperability#export-c-lists-a-c-interface-written-once)).

- **OS2180**: the target is not a function or a struct's method of this module (to export another module's function,
  write a function here that calls it, and list that), the prefix has a character a C name cannot have, or the list is
  empty.
- **OS2181**: the target has no one C form: a generic (list a function with fixed types that calls it), a constructor
  or destructor (list a function that makes or ends the value), a C function already, one that throws (catch inside
  and return a number), one with a `ref` or slice result (return a pointer, or a count and fill a slice C gives).
- A parameter or result type C cannot take is OS2041, shown at the entry (a `string_view`, a class, a function value).

```okayscript error=OS2180
import okay.math
export "C" "okay_" {
    sqrt = math.Sqrt
}
```

Fix for OS2180: `function Sqrt(double x) -> double { return math.Sqrt(x) }` in this module, then `sqrt = Sqrt`.

### OS2183 to OS2186: defer (round E8)

`defer statement` runs the statement when its block is left ([Memory
Management](Memory-Management#defer-code-that-runs-when-a-block-is-left)). The rules keep what it uses there until it
runs:

- **OS2183**: write `defer` directly in a block (`if (c) { defer f() }`, not `if (c) defer f()`), and declare
  variables before it, not in it.
- **OS2184**: the deferred statement cannot `return`, `throw`, `break` or `continue` out of itself, nor pass a `try`
  call's error out (catch it with a `try { } catch` inside the `defer`).
- **OS2185**: a variable the `defer` uses keeps its value until the block ends: pass it without `own`, or move it in a
  block of its own whose `defer`s have run.
- **OS2186**: copy what a view or a `match` name stands for into a variable of its own before the `defer`
  (`string name = string(v)`), and use that.

```okayscript error=OS2186
string s = string("abc")
string_view v = s.AsStr()
defer print(v)
s.Append("d")
```

Fix for OS2186: `string kept = string(v)` before the `defer`, then `defer print(kept)`.
### OS2190 to OS2192: visibility (owner point 3, design note 75)

A member with no visibility word is private to its type: only the type's own code (its methods, constructor,
destructor, accessors, the lambdas in them and the same module's `extend` methods) may use it. OS2190 says which member,
of which type, and where it is declared:

```okayscript error=OS2190
struct Account {
    long cents = 5
}
var a = Account()
print(a.cents)
```

Fix: write `public` before the declaration (`public long cents = 5`) when other code should use it, or `internal` for
the code of its own module; or use it through a public method or property. A constructor is a member too: `P(args)`
needs `public constructor(..)`. The migration tool writes the words a whole program needs:
`python3 scripts/okayscript_migrate_types.py --visibility FILE_OR_FOLDER` (it asks the compiler,
`okayscript check --visibility-list`). OS2191 is `protected` (there is no inheritance: use `private`, `internal` or
`public`); OS2192 a word where it means nothing (twice, on a destructor or in an interface, an accessor wider than its
property) or a method that implements an interface's method without `public`.

### OS2193 to OS2197: named arguments (owner point 8, design note 75)

`F(1, height: 4)` names the argument of `height`. OS2193 is a name that is not a parameter (the message lists them),
OS2194 an argument given twice, OS2195 a positional argument after a named one, OS2196 a parameter without a default
value left out (or names given to a function value or a built-in, which have no parameter names). OS2197: the arguments
are worked out in the parameters' order, so two named arguments that call something cannot be written in another order:

```okayscript error=OS2197
function Pair(long first, long second) -> long {
    return first * 10 + second
}
function One() -> long {
    return 1
}
function Two() -> long {
    return 2
}
print(Pair(second: Two(), first: One()))
```

Fix: `Pair(first: One(), second: Two())`, or `long s = Two()` first.

### OS2198 and OS2199: properties (owner point 9, design note 75)

OS2198 is a property used as it cannot be: set when it has no `set` (or read without `get`), lent with `ref` (it has no
place: put the value in a variable), called like a method (`r.Area()`: write `r.Area`), or `x.P += v` where the code
before `.P` calls something (it would run twice). OS2199 is a property written wrongly:

```okayscript error=OS2199
struct Rect {
    public double Width { get; set; }
}
```

Fix: a field (`public double width`), or accessors with bodies (`get => w`, `set { w = value }`).

### OS2241: a freestanding program reaches the operating system

A `--freestanding` build (design note 123; [Compiler Commands and Options](Compiler-Commands-and-Options#no-operating-system---freestanding))
has no operating system layer. A call in the program's own code that reaches a system call is refused at its place,
with the path it takes: `print`, files, the heap (a `List` that grows, `string` building), threads and clocks.

```okayscript error=OS2241 flags=--freestanding,--entry,Start
module kernel

function Start() {
    print(42)
}
```

```text
kernel.okay:4:5: error OS2241: a --freestanding program has no operating system layer: this reaches `okay.core.PrintI64`, then `okay.core.WriteAll`, which makes the `write` system call (writing, files, the heap, threads and time need the operating system)
    print(42)
    ^
```

Fix: keep results in variables or write them where the machine expects them (a device's memory through a pointer, in
`unsafe`), or build an ordinary program. **OS2242** is a freestanding executable without `--entry NAME`, or whose entry
is not a function of the file with no parameters and no result.

### OS2250: a constructor field that has no value yet

A new value starts as zeros, then its constructor runs. A field whose type needs cleanup and has a constructor of its
own (an `fs.File`, a class reference, a function value) has no value of its type until the constructor sets it: its
zero bytes are not a File (handle 0 is standard input on Linux). So the constructor must set such a field on every path,
and must not read it, or call a method of `this`, before it has. The first `=` cleans up nothing; a later one cleans up
the value it replaces.

```okayscript error=OS2250
import okay.fs

struct Log {
    public fs.File file
    public long lines

    public constructor(string_view path, bool open) {
        lines = 0
        if (open) {
            file = fs.Create(path) catch fs.File()
        }
    }
}

var l = Log("log.txt", false)
print(l.lines)
```

Fix: set the field on every path (`else { file = fs.File() }`), or give it a starting value in the struct
(`fs.File file = fs.File()`).

```okayscript run
import okay.fs

struct Log {
    public fs.File file
    public long lines

    public constructor(string_view path, bool open) {
        lines = 0
        if (open) {
            file = fs.Create(path) catch fs.File()
        } else {
            file = fs.File()
        }
    }
}

var l = Log("log.txt", false)
print(l.file.IsOpen())
```

```output
false
```

### A Mutex, an Atomic or a Channel is never copied

An okay.sync value is shared state that threads use through its address, so it is lent or moved, never copied. A
plain parameter (`function Bump(sync.Mutex<long> m)`) lends the caller's own Mutex. `var b = a` moves it (OS2059 if `a`
is used again), and a field, a module variable or a plain parameter cannot give it away (OS2058, OS2057). `spawn F(m)`
with a plain parameter is refused (OS2081): share it through a module variable, `sync.Shared`, or a lambda of
`thread.Scope`, `Gather` or `Each`.

```okayscript error=OS2059
import okay.sync

sync.Mutex<long> a = sync.Mutex<long>(0)
var b = a
var g = a.Lock()
print(g.Get())
```

```okayscript run
import okay.sync

function Bump(sync.Mutex<long> m, long step) {
    var g = m.Lock()
    g.At() += step
}

sync.Mutex<long> m = sync.Mutex<long>(0)
Bump(m, 5)
Bump(m, 6)
var g = m.Lock()
print(g.Get())
```

```output
11
```

## Runtime panics

A panic ends the program with exit code 70. The first line on standard error is `panic: <message>` (or
`panic in thread N: <message>` on a thread other than main), then one `  at function (file:line:col)` line per call,
innermost first. Panics cannot be caught.

| Message | Cause | Also with `--release` |
|---|---|---|
| `index out of bounds (index I, length N)` | `a[i]` on an array, slice, `string_view`, `List`, or `CheckIndex` with `i >= n` (or negative) | yes |
| `slice range out of bounds (range A..B, length N)` | `a[A..B]` outside the array, slice or `string_view` | yes |
| `string slice not on a character boundary (range A..B, length N)` | a `string_view` slice that cuts a UTF-8 character | yes |
| `division by zero`, `remainder by zero` | `/` or `%` by an integer zero | yes |
| `integer overflow in T division` | the smallest signed value divided by `-1` | yes |
| `shift past the width of T (count N)` | `<<` or `>>` by the width or more, or a negative count | yes |
| `integer overflow in T addition` (`subtraction`, `multiplication`, `negation`) | `+ - *`, unary `-`, `++`, `--`, `+= -= *=` overflow | no: wraps |
| `invalid character value (value N)` | `unsigned int as char` with a surrogate or a value above `0x10FFFF` | yes |
| `Pop on an empty List`, `RemoveLast on an empty List` | `List.Pop()` or `List.RemoveLast()` with no items | yes |
| `the Map has no such key` | `Map.Get(key)`, `map[key]` or `map[key] += v` for a missing key (`map[key] = v` adds it) | yes |
| `this slot of the Map is empty` | `KeyAt`/`ValueAt` on an empty slot | yes |
| `out of memory` | the heap could not get memory from the operating system | yes |
| `a place inside this object is replaced while a call, match or foreach uses it (the object is reached twice)` | a class object changed through another reference while it is borrowed | yes |
| `the constructor of X did not set \`f\` (a reference to a class object is never empty)` | a class's constructor left a class-reference field unset; since 2026-12-06 the checker refuses this first (OS2250), so the panic is a last guard | yes |
| `a thread could not be started`, `out of memory for a thread's stack`, `a thread's guard page could not be made` | `spawn` failed in the operating system | yes |
| `stack overflow: the calls went too deep (does a function call itself without end?)` | a call needed more stack than was left, usually a function that calls itself without end (linux-x64 only; elsewhere the system ends the program, exit status 139 on Linux); see [Memory Management](Memory-Management#what-panics) | yes |
| `a Channel needs room for at least 1 item` | `Channel` made with size 0 | yes |
| `an Atomic load cannot take Order.Release or Order.AcqRel`, `an Atomic store cannot take Order.Acquire or Order.AcqRel` | a wrong memory order | yes |
| `the same List item is given twice to one call that changes it with \`ref\`` | `F(ref xs[i], ref xs[j])` (or `At`, or a field of an item) with i == j; the checker allows two items of one List only with this check | yes |
| `okay_x: \`p\` is a null pointer` (`... with a count above 0` for a slice) | C gave a function of an `export "C"` list a null pointer for a `ref` parameter, a `ref this` or a slice with items (round E8) | yes |
| your own text | `panic("text")`, or any text such as `panic($"id {id} is over the limit")` | yes |

```okayscript panic
int a = 2147483647
a++
```

```text
panic: integer overflow in int addition
  at main (main.okay:2:2)
```

How to fix panics: check the index against `.length` or `Length()` first; test `Map.Has(key)` before `Get`; check a
divisor for zero; use a wider type, `as long`, or the wrapping operators `+%`, `-%`, `*%` when wrap-around is wanted.

```okayscript panic
Map<string_view, int> ages = Map<string_view, int>()
ages.Set("ada", 36)
print(ages.Get("ada"))
print(ages.Get("bob"))
```

```output
36
```

```text
panic: the Map has no such key
  at okay.collections.Map<string_view,int>.Get (okay/collections.okay:339:13)
  at main (main.okay:4:12)
```

```okayscript run
Map<string_view, int> ages = Map<string_view, int>()
ages.Set("ada", 36)
if (ages.Has("bob")) {
    print(ages.Get("bob"))
} else {
    print("no bob")
}
```

```output
no bob
```

## Other messages

| Message | Meaning |
|---|---|
| `okayscript: no source file` and the usage text | `build`, `check` or `run` without a file (exit 64) |
| `okayscript: unknown option --x` | a misspelt option (exit 64) |
| `okayscript: unknown target X (the targets are linux-x64, linux-arm64, windows-x64)` | a bad `--target` (exit 64) |
| `` `run` runs linux-x64 programs on this machine; build a ... program with `okayscript build --target ...` and run it there `` | `okayscript run --target X file.okay` with a target other than the machine's (exit 64). Note: for `run`, options go **before** the file; everything after the file is passed to the program |
| `okayscript: can't read FILE` | the source file does not exist or cannot be read (exit 66) |
| `FILE:LINE:COL: parse error: ...` | a module file given to the script VM (`okayscript file.okay`); build it with `okayscript build` or `run` instead |

Sources: `okayscript/native/src/Diag.hpp` (the code list), `okayscript/native/src/ModuleParser.cpp` and
`okayscript/native/src/Check.cpp` (every message), `okayscript/native/src/Driver.cpp` (exit codes, command messages),
`okayscript/native/src/Lower.cpp` and `okayscript/okay/core.okay` (`PanicSite`, panic texts), `okayscript/okay/`
(library panics), `okayscript/native/tests/bad/*.err` and `okayscript/native/tests/panic/*.err` (the exact messages).
