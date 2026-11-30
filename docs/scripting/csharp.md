# C# scripts (our own interpreter)

> **Status (2026-11-30, branch `claude2/csharp-okay-1`, unfinished):** built on Linux; `csharp_script` was run once.
> Passing up to the cross-language part: registry, basics, hooks, settings, and the engine areas (transform, objects,
> physics, audio, animation, UI, camera, store, inventory, timers, C# to Lua / JavaScript / visual script). Failing:
> Lua calling back into C# (`Okay.Scripts.call("take_hit", ...)` from Lua's `on_start` gives 0), and the run then
> crashes (segfault) later in the suite, so the removed-name, language-feature, debugger, hot-reload, example and
> editor tests have **not** run yet. The language features below are written and compile; they are unverified.

C# game scripts (language id `csharp`, files `.cs`) run on our own interpreter: the typed OkayScript pipeline in
`engine/src/Script/` (lexer, parser, checker, interpreter) reading C#. There is no .NET, Mono, Roslyn, IL or any other
runtime or compiler underneath. A script reaches the engine only through the **OkayEngine script API**
(`Okay.<Area>.<Function>(...)`, [okay_api.md](okay_api.md)), the same API every script language uses. Feature map row
13.10. Old scenes that name the removed Mono backend (`csharp` or `cs`) load and run here.

## Where it came from

Written from the **C# language specification (ECMA-334)** in our own words and structure, and from the OkayEngine
script API (`docs/scripting/okay_api.md`, `scripts/okay_api.json`). No code or text from Roslyn, Mono, .NET, Unity,
Godot or any other project was used, ported or followed (CLAUDE.md rule 19a). The other engine's script names
(its base class, logging and clock names, lifecycle and collision method names, inspector attributes, coroutine
waits) are **not** part of C# here: using one is an error at its line and column that names the OkayEngine way.

| File | Written from |
| --- | --- |
| `engine/src/Script/Lexer.cpp` (the `csharp` parts) | ECMA-334 6.4 (lexical structure): `#region` / `#pragma` lines (6.5), verbatim `@"..."` text, char literals (6.4.5.5), `d` / `m` number suffixes, `@name` |
| `engine/src/Script/Parser.cpp` (the `cs_` parts) | ECMA-334 14 (namespaces, `using`), 15 (classes: members, modifiers, constructors with `: base` / `: this`, properties), 16 (structs), 18 (interfaces), 15.2.3 / 15.6.1 (type parameters, `where`), 20 (delegates), 15.8 (events), 12.6.2 (named, `out` and `ref` arguments), 15.6.2 (optional and `params` parameters), 13.10 / 13.11 (throw, try), 12.12.12 / 12.12.13 (`is`, `as`) |
| `engine/src/Script/CheckerCSharpClasses.cpp` | ECMA-334 15.3 (inheritance), 15.6.4 (virtual, override, abstract), 16, 18, 12.6.3 (type inference for generic methods); our own design: generic code is checked once with its type parameters as types of their own, and each use replaces them |
| `engine/src/Script/CheckerCSharpLang.cpp` | ECMA-334 13.10, 13.11, 21 (exceptions), 12.12.12, 12.12.13, 12.8.18 (`typeof`), 12.8.21 (`default`), 12.8.23 (`nameof`), 20.6 (method groups as delegates) |
| `engine/src/Script/CheckerCSharp.cpp` | ECMA-334 8 (the `System` type names), 15.7 (properties); the OkayEngine API's hook table in C#'s PascalCase |
| `engine/src/Script/EngineApi_CSharpText.cpp` | ECMA-334 8.2.5 (string), 8.3.6 (char); the general idea of standard numeric format strings (a letter for the kind, a number for the precision) and custom ones of `0 # , .`; our own code |
| `engine/src/Script/Interpreter.cpp` (the C# parts) | ECMA-334 15.6.4 (an override runs for every object of the derived class), 16.4 (struct values are copied), 13.11 (finally runs on every way out), 20.5 (`+=` / `-=` on delegates keep a list of handlers); the call frames and debugger target are our own |
| `engine/src/Script/EngineApi_CSharp.cpp` | the engine's own table: the shared typed table (with the `Okay.<Area>` types) plus C#'s value types |
| `engine/src/Script/CSharpScriptVM.cpp`, `engine/include/okay/Scripting/CSharpScriptVM.hpp` | the engine's `IScriptVM` interface; the keyword list from ECMA-334 6.4.4; the setting line of okay_api.md |

## A script

```csharp
using Okay;

public class Spinner : Script
{
    // setting group="Turning" range=0..360 unit="deg/s" tip="How fast it turns"
    public float degreesPerSecond = 90f;

    void OnStart()
    {
        Okay.Log($"{Okay.Objects.Name()} starts spinning");
        Okay.Timer.After(1f, () => Okay.Log("a second later"));
    }

    void OnUpdate(float dt)
    {
        Okay.Transform.TurnBy(new Vector3(0, degreesPerSecond * dt, 0));
        if (Okay.Input.KeyPressed("space")) Okay.Physics.Kick(new Vector3(0, 5, 0));
    }

    void OnOverlapBegin(GameObject other)
    {
        if (Okay.Objects.HasTag("Coin", other)) Okay.Objects.Remove(other);
    }

    public void Hurt(int amount) { Okay.Log("ouch " + amount); }   // other scripts can call it, in any language
}
```

- A script is a class derived from **`Script`** (`Okay.Script`; with `using Okay;` it is written `Script`). The file
  may hold more classes, structs, interfaces, enums and delegates beside it.
- **Hooks**: the engine calls these by name (okay_api.md, "Hooks"): `OnCreate()`, `OnStart()`, `OnUpdate(float dt)`,
  `OnStep(float dt)` (every physics step), `OnAfterUpdate(float dt)`, `OnSwitchOn()`, `OnSwitchOff()`, `OnRemove()`,
  `OnHitBegin / OnHitContinue / OnHitEnd(GameObject other)`, `OnOverlapBegin / OnOverlapContinue /
  OnOverlapEnd(GameObject other)`, `OnPointerEnter / OnPointerLeave / OnPointerOver / OnPointerPress /
  OnPointerRelease()`, `OnClick()`, `OnAnimationMark()`. `dt` and `other` may be left out.
- **Settings**: the script class's public fields are its Inspector settings. A `// setting` line right above a field
  describes it: `group="..."`, `label="..."`, `tip="..."`, `unit="..."`, `range=low..high` (every word optional). A
  private field with a setting line is a setting too.
- **The engine**: `Okay.Log`, `Okay.Warn`, `Okay.Error` and `Okay.<Area>.<Function>(...)` for the areas `Time`,
  `Objects`, `Transform`, `Physics`, `Input`, `Audio`, `Animation`, `UI`, `Camera`, `Net`, `Timer`, `Events`, `Store`,
  `Scripts`, `Scenes`, `Save`, `Inventory`, `Math`; names in PascalCase (`move_by` is `MoveBy`). The object a call acts
  on is the last value and may be left out (then it is the script's own object). The list is
  [okay_api.md](okay_api.md) and `scripts/okay_api.json`. An object can be given by its name (`"Door"`); a call that
  gives a list of objects (`Okay.Objects.AllTagged`, `Okay.Physics.OverlapSphere`) gives a `List<GameObject>`; a value of
  any kind (`Okay.Store.Get`, `Okay.Scripts.Call`) is turned into what you need with a cast, `(int)Okay.Store.Get("coins", 0)`.
- **Waiting**: `Okay.Timer.After(2f, "Explode")` runs this object's public `Explode()` in two seconds;
  `Okay.Timer.After(2f, () => ...)` and `Okay.Timer.Every(0.5f, Blink)` take a lambda or a method too. They run on
  the scene's scheduler and stop with the object.
- **Talking to other scripts, in any language**: `Okay.Events.Send("hurt", 10, enemy)` runs `Hurt(10)` (or a Lua /
  JavaScript / OkayScript `hurt`) on the scripts of `enemy`; `Okay.Events.Announce` / `Listen`; `Okay.Store.Set` /
  `Get` for values every script shares; `Okay.Scripts.Call("open", "red key", door)` calls another script's public
  function and gives its answer. Other scripts reach a C# script's **public** methods; `take_hit` and `takeHit` both
  reach `TakeHit`.

## Names that are gone

`MonoBehaviour`, `Debug.Log`, `print`, `Time.deltaTime`, `Input.GetKey`, `KeyCode`, `Mathf`, `Random.Range`,
`GetComponent<T>()`, `Instantiate`, `Destroy`, `gameObject`, `transform`, `[SerializeField]`, `[Header]`, `[Range]`,
`[Tooltip]`, `StartCoroutine`, `WaitForSeconds`, `IEnumerator` coroutines, and the old hook names (`Start`, `Update`,
`FixedUpdate`, `OnTriggerEnter`, `OnCollisionEnter`...) are not part of the OkayEngine API. Each is an error at its
line and column: "'Debug.Log' is not part of the OkayEngine API; use 'Okay.Log'". The list is the `removed` section
of `scripts/okay_api.json`, shared by every language.

## The language

Written from ECMA-334 (the C# language specification). What a script can use:

- **Classes** with fields, properties (auto, `=>`, `get` / `set` code), methods, constructors (`: base(...)`,
  `: this(...)`), nested classes, `static` and `const` members, `readonly` fields, `public`, `private`,
  `protected` (the class and the classes derived from it) and `internal` (the same as public in one game).
- **Inheritance**: `class Square : Shape`, `virtual` / `override` / `abstract` / `sealed` methods and properties,
  `base.Method()` and `base.Property`, `abstract class`. A derived object has every field of its bases.
- **Interfaces**: `interface IDamageable { void Hit(int n); int Health { get; } }`, a class implements several,
  an interface may extend others; a field or auto-property can implement an interface property.
- **Structs**: `struct Point { ... }` are values: assigning, passing and returning one copies it; `default` and
  `new Point()` give a struct of zeros.
- **Static classes**: `static class Util` with static fields, methods and properties, used as `Util.Max(...)`.
- **Generics**: your own generic classes and interfaces (`class Box<T>`, `class Pair<A, B>`), generic methods
  (`T Pick<T>(T a, T b)`, called `Pick(1, 2)` or `Pick<int>(1, 2)`; the type comes from the values, also from a
  lambda's result), `where T : IShape` (members of the interface or class on `T`), `default(T)`.
- **Type tests**: `x is Shape`, `x is Square s` (declares `s`), `x is null`, `x is not null`, `x as Square`,
  casts between classes (`(Square)shape`, an `InvalidCastException` when it isn't one), `typeof(T)`,
  `x.GetType().Name`, `nameof(x)`.
- **Delegates and events**: `delegate int Op(int a, int b);`, `Action<...>` / `Func<...>`, lambdas, a method as a
  value (`Op add = Add;`, `button.Clicked += OnClicked;`), `+=` and `-=` on any delegate, `event Action<int> Hit;`
  (other classes can only `+=` and `-=`; only its class raises it), `Hit?.Invoke(5)`.
- **Calls**: named arguments (`Greet(punct: "?", who: "Ann")`), default values (`int count = 1`), `params int[]`,
  `out` (also `out var x` / `out int x`) and `ref` (the value is copied back when the method returns).
- **Exceptions**: `try` / `catch (Type e)` / `catch` / `finally`, `throw new X("...")`, `throw;` inside a catch, your
  own exception classes (`class OutOfAmmo : Exception`). Every script has `Exception`, `SystemException`,
  `ArgumentException`, `ArgumentNullException`, `ArgumentOutOfRangeException`, `InvalidOperationException`,
  `NotSupportedException`, `NotImplementedException`, `NullReferenceException`, `IndexOutOfRangeException`,
  `KeyNotFoundException`, `InvalidCastException`, `FormatException`, `ArithmeticException`, `DivideByZeroException`,
  `OverflowException` and `TimeoutException`, each with `Message` and `StackTrace`. Errors while running are these
  exceptions: dividing by zero is a `DivideByZeroException`, a null object a `NullReferenceException`, a list index
  outside the list an `ArgumentOutOfRangeException`. An endless loop or endless recursion stops the script; no catch
  can hold that.
- **Text**: `s.Length`, `s[i]` (a char), `ToUpper`, `ToLower`, `Trim`, `TrimStart`, `TrimEnd`, `Substring`,
  `Contains`, `StartsWith`, `EndsWith`, `IndexOf`, `LastIndexOf`, `Replace`, `Split`, `Insert`, `Remove`, `PadLeft`,
  `PadRight`, `Equals`, `CompareTo`, `string.Join`, `string.Format("{0} {1:F2}", ...)` (up to four values),
  `string.IsNullOrEmpty`, `string.IsNullOrWhiteSpace`, `string.Empty`, `foreach (char c in s)`. Text is UTF-8 bytes
  here: a letter outside ASCII counts as its bytes in `Length` and `s[i]`.
- **Numbers**: `int.Parse`, `int.TryParse(s, out int n)`, `float.Parse` / `TryParse`, `bool.Parse` / `TryParse`,
  `int.MaxValue`, `float.NaN`, `float.IsNaN`, `x.ToString("F2")`, and the formats in `$"..."`, `ToString(...)` and
  `string.Format`: `F2` (fixed decimals), `N0` (with thousands commas), `D3` (zero-padded whole number), `P1` (a
  percentage, `25%`), `E2`, `X` (hex), `G`, and patterns of `0`, `#`, `,` and `.` (`0.00`, `#,##0`). `Math.Abs`,
  `Max`, `Min`, `Clamp`, `Sign`, `Sqrt`, `Pow`, `Floor`, `Ceiling`, `Round`, `Truncate`, `Sin`, `Cos`, `Tan`,
  `Asin`, `Acos`, `Atan`, `Atan2`, `Exp`, `Log`, `Log10`, `Math.PI`, `Math.E`. `double` is a 32-bit float here.
- **char**: `'a'`, escapes `'\n'`, `(int)'A'` is 65, `(char)66` is `'B'`, `c + 1` is an int, `char.IsDigit`,
  `IsLetter`, `IsLetterOrDigit`, `IsWhiteSpace`, `IsUpper`, `IsLower`, `IsPunctuation`, `char.ToUpper`, `ToLower`.
- The rest of what was there before: `if`, `for`, `foreach`, `while`, `do`, `switch` (int, string, enum, char),
  `break`, `continue`, `return`, `?:`, `??`, `??=`, `?.`, `$"..."`, `@"..."`, enums, arrays, `List<T>`,
  `Dictionary<K, V>`, lambdas and the LINQ-style list methods (`Where`, `Select`, `OrderBy`, `Sum`...).

### Not supported yet (each is an error with its line and column)

`async` / `await`, operator overloading, conversion operators, indexers (`this[int i]`), `new T()`, generic
delegates, generic methods used as delegates, `object` / `dynamic`, `long` and the other integer sizes, `decimal`
as decimal, nullable value types (`int?`), `switch` expressions and patterns other than `is T`, `is null`,
`is not`, `catch ... when`, `yield` inside `try`, `using (...)` blocks, `lock`, `goto`, `checked`, bit operators
(`<<`, `&`, `|`, `^`, `~`), object initializers (`new Box { x = 1 }`), `==` on structs, local functions,
tuples, `#if` / `#define`. Methods can't share a name inside one class (no overloading yet).

## Errors and debugging

- Every problem the checker finds has a line and a column; the Script Editor shows them while you type.
- A runtime error (an exception nobody catches) names the script file, the hook and line, and the calls it went
  through: `Script on 'Player' (Assets/Scripts/Player.cs), OnUpdate() line 12: OutOfAmmo: need 3` and then
  `at T.Fire() line 30`, `at T.OnUpdate() line 12`. The script keeps running next frame.
- **Debugger** (`okay/Scripting/ScriptDebug.hpp`): breakpoints by file and line, step into / over / out, pause, the
  call stack (`Player.Fire()`, `Gun constructor`, `Enemy.Health (get)`, `lambda in Player`), each frame's locals,
  the object's fields and the static fields as globals, and watches (a name with `.field`, `.Count`, `.Length`,
  `.x` and `[index]` steps). A runtime error that nothing will catch stops at its line first, with the faulting
  frame's locals.
- **Hot reload** (`okay/Scripting/ScriptHotReload.hpp`): saving a `.cs` file while the game runs swaps the new version
  in; every field whose name and type are the same keeps its value (numbers, text, vectors, objects, enums, and lists,
  arrays and dictionaries of them). A field of one of the script's own classes starts again, and so do timers the old
  version started. A version with an error keeps the old one running.

## Script Editor

- New C# Script: Add Component > Scripts > New C# Script..., the Project browser's Create > C# Script, and the Script
  Editor's New Script with Language "C# (.cs)".
- `.cs` files open as C#: keyword colours, completion of the API and the hooks, hover docs, live errors and warnings
  with line and column. Play runs the script.

## Try it

Open `examples/csharp/csharp_scripts.okayscene` and press Play: the red cube turns and bobs (Spinner.cs), the
yellow cube grows and shrinks every second and logs each step (Pulser.cs, `Okay.Timer.Every`), the blue ball moves
with W A S D and jumps on Space (PlayerMover.cs). The `.cs` files are beside the scene.

## Tests

`csharp_script` (tests/test_csharp_script.cpp): each language feature, each engine area checked against real engine
state after Play frames, messages to and from other languages, the removed names with line and column, settings,
the debugger and hot reload, the example scene, the New Script templates, a mutation fuzz. Also
`script_removed_langs`, `starter_script`, `script_ide`, `examples_work`.
