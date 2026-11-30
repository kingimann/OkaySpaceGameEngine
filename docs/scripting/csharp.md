# C# scripts (our own interpreter)

C# game scripts (language id `csharp`, files `.cs`) run on our own interpreter: the typed OkayScript pipeline in
`engine/src/Script/` (lexer, parser, checker, interpreter) reading C#. There is no .NET, Mono, Roslyn, IL or any other
runtime or compiler underneath. Feature map row 13.10. Old scenes that name the removed Mono backend (`csharp` or `cs`)
load and run here; a script the interpreter can't run yet says why, with a line and a column.

## Where it came from

Written from the **C# language specification (ECMA-334)** in our own words and structure, and from the engine's own
binding table (`docs/engine_api.md`). No code from Roslyn, Mono, .NET, Unity, Godot or any other project was used,
ported or followed (CLAUDE.md rule 19a). The names a game script uses (`MonoBehaviour`, `KeyCode.Space`,
`WaitForSeconds`, `OnTriggerEnter`) are API names, kept so pasted scripts read the same; what they do here is ours.

| File | Written from |
| --- | --- |
| `engine/src/Script/Lexer.cpp` (the `csharp` parts) | ECMA-334 6.4 (lexical structure): `#region` / `#pragma` lines (6.5), verbatim `@"..."` text, `d` / `m` number suffixes, `@name` |
| `engine/src/Script/Parser.cpp` (the `cs_` parts) | ECMA-334 14 (namespaces, `using` directives), 15.2-15.7 (class members, modifiers, fields, methods, properties and auto-properties, expression-bodied members), 13.15 (the yield statement) |
| `engine/src/Script/CheckerCSharp.cpp` | ECMA-334 8 (types: the `System` names map to ours), 15.7 (accessors, `value`), 15.15 (iterators: `IEnumerator` methods); our own rules for coroutines, events, `KeyCode` and the "not supported yet" errors |
| `engine/src/Script/Interpreter.cpp` (coroutines) | ECMA-334 15.15 (an iterator runs to its next `yield return` each time it moves on); our own design: an explicit stack of the statements that hold a yield, so no threads and no copying of the C++ stack |
| `engine/src/Script/EngineApi_CSharp.cpp` | the engine's own APIs (`Random`, `GameObject`, `Transform`, `Mathf`, `Vec3`, `MeshRenderer`, `SpriteRenderer`, `Scene`): the binding table plus `Random`, `Collider`, `SetActive`, `CompareTag`, `Deg2Rad`, `transform.rotation`, `Renderer` / `Material` colours, the C# `Mathf` and `Vector3` members, `FindGameObjectsWithTag`, what `AddComponent<T>()` can add |
| `engine/src/Script/EngineApi_CSharpValues.cpp` (round 2) | ECMA-334 and the documented behaviour of the members of string, int, float, bool and char and of the standard and custom number format strings (what each returns), written in our own code; `Vector2`, `Quaternion` and `Color` are the engine's own `Vec2`, `Quat` and `Color` maths |
| `engine/src/Script/CheckerCSharpMore.cpp` (round 2) | ECMA-334 12.6.2 (argument lists: `out`, `ref`), 15.6.2 (value, reference, output and parameter-array parameters, optional parameters), 13.10 (throw), 13.11 (try), 21 (exceptions), 12.8.23 (nameof); our own rules for Instantiate, Invoke and AddComponent |
| `engine/src/Script/Interpreter.cpp` (round 2: try / catch, out / ref, Invoke timers, Vector2 / Quaternion / Color values) | ECMA-334 13.11 and 21.4 (how an exception finds its catch, finally always runs); our own design: a script exception is the interpreter's runtime error carrying the exception object, so a runtime error (a null object, an index outside an array) is caught as the matching C# exception; out / ref copy the value back when the method returns |
| `engine/src/Script/CSharpScriptVM.cpp`, `engine/include/okay/Scripting/CSharpScriptVM.hpp` | the engine's `IScriptVM` interface; the keyword list from ECMA-334 6.4.4 |

## A script

```csharp
using UnityEngine;
using System.Collections;

public class Spinner : MonoBehaviour
{
    [Header("Turning")]
    [Range(0, 360)] public float degreesPerSecond = 90f;
    [SerializeField] private float bobHeight = 0.5f;

    public float Height => Mathf.Sin(Time.time) * bobHeight;

    IEnumerator Start()
    {
        Debug.Log($"{gameObject.name} starts");
        yield return new WaitForSeconds(1f);
        Debug.Log("a second later");
    }

    void Update()
    {
        transform.Rotate(0, degreesPerSecond * Time.deltaTime, 0);
        if (Input.GetKeyDown(KeyCode.Space)) StartCoroutine(Jump());
    }

    IEnumerator Jump() { yield return null; }

    void OnTriggerEnter(Collider other)
    {
        if (other.CompareTag("Coin")) Destroy(other.gameObject);
    }
}
```

A script is one class that extends `MonoBehaviour` (or `Behaviour`). Its `public` fields and `[SerializeField]`
private fields are the Inspector settings; the engine calls `Awake`, `OnEnable`, `Start`, `Update`, `FixedUpdate`,
`LateUpdate`, `OnDisable`, `OnDestroy` and the events by name.

## What works

- `using` lines (UnityEngine, System, System.Collections, System.Collections.Generic, System.Linq...: accepted and do
  nothing; an unknown namespace is a warning), `namespace X { }` and `namespace X;`, `#region` / `#endregion` / `#pragma`.
- Classes: the `MonoBehaviour` class, plain classes beside it or inside it (`[System.Serializable] public class Item`),
  constructors, `new`, `this`, `null`, enums (also `enum State : int`).
- Members: fields with `public`, `private`, `protected`, `internal` (the last two act as private: no inheritance yet),
  `static`, `const`, `readonly`; properties `{ get; set; }`, `{ get; private set; }`, `{ get; }`, `=> expr`,
  `{ get { ... } set { ... } }` and `{ get => ...; set => ...; }`; methods with `=> expr` bodies; static methods.
- Types: `int`, `float`, `double` (stored as a 32-bit float, see below), `bool`, `string`, `char` (a one-letter string:
  `'a' == "a"`, `s[i]`, `char.IsDigit(c)`), `var`, `Vector3`, `Vector2`, `Quaternion`, `Color`, arrays,
  `List<T>`, `Dictionary<K, V>`, `KeyValuePair`, `Func<...>`, `Action<...>`, `IEnumerator`, `Coroutine`, every engine
  type in `docs/engine_api.md` (`GameObject`, `Transform`, `Rigidbody`, `NavMeshAgent`...), `Collider` / `Collision`
  (and their `2D` names).
- Statements and expressions: `if`, `for`, `foreach`, `while`, `do`, `switch`, `break`, `continue`, `return`, `+=` and
  the other compound assignments, `++`, casts, `?:`, `??`, `?.`, `$"..."` with `{x:F2}`, `@"..."`, lambdas and the
  LINQ-style list methods (`Where`, `Select`, `Find`, `Any`, `OrderBy`...).
- Engine: `transform`, `gameObject`, `GetComponent<T>()`, `Destroy(obj)`, `Time`, `Input` (with `KeyCode.X`),
  `Debug.Log` (and `print`), `Mathf` (with `Deg2Rad`, `Rad2Deg`, `Repeat`, `PingPong`), `Random.Range` (int and float)
  and `Random.value`, `gameObject.SetActive`, `activeSelf`, `CompareTag`, `GameObject.Find`.
- Round 2, engine: `Instantiate(prefab)`, `Instantiate(prefab, position, rotation)` and the forms with a parent
  `Transform` (the prefab is any GameObject, usually a `public GameObject` field set in the Inspector: the Inspector
  stores the object's name and the script finds it when it starts, switched off objects too, so a hidden template
  works); `Destroy(obj, seconds)` (the scene's own delayed destroy); `Invoke("Method", t)`,
  `InvokeRepeating("Method", t, every)`, `CancelInvoke()` / `CancelInvoke("Method")`, `IsInvoking(...)` (a method of
  this script with no parameters, named in quotes or with `nameof(Method)`; the calls run with the coroutines after
  Update and pause while the object is off); `AddComponent<T>()` for `Rigidbody`, `SpriteRenderer` and `LineRenderer`;
  `GameObject.FindWithTag` / `FindGameObjectWithTag` / `FindGameObjectsWithTag` (an array); `transform.rotation` and
  `localRotation` (Quaternions), `transform.parent`, `childCount`, `GetChild(i)`, `TransformPoint`,
  `InverseTransformPoint`, `TransformDirection`, `Rotate(axis, angle)`, `RotateAround`, `LookAt(target)`;
  `GetComponent<Renderer>()` (also `MeshRenderer`, `SpriteRenderer`) with `.material.color`, `.enabled`, and
  `SpriteRenderer.color`; `Debug.LogException(e)`.
- Round 2, value types: `Vector2` (`x`, `y`, `+ - * /`, `magnitude`, `normalized`, `zero`... `Distance`, `Dot`, `Lerp`,
  `MoveTowards`, `Angle`, `SmoothDamp`...; it turns into a Vector3 and back by itself), `Quaternion` (`Euler`,
  `AngleAxis`, `LookRotation`, `Slerp`, `Lerp`, `Inverse`, `Angle`, `RotateTowards`, `FromToRotation`, `identity`,
  `eulerAngles`, `q * q`, `q * vector3`), `Color` (`r g b a`, `red`... `clear`, `Lerp`, `+ - *`), and the `Vector3` and
  `Mathf` members scripts use most (`Angle`, `Project`, `Reflect`, `ClampMagnitude`, `Slerp`, `SmoothDamp(..., ref v,
  t)`, `FloorToInt`, `RoundToInt`, `InverseLerp`, `DeltaAngle`, `LerpAngle`, `Approximately`, `Mathf.Max(1, 2)` as an int...).
- Round 2, text: `Length`, `Substring`, `IndexOf`, `LastIndexOf`, `Contains`, `StartsWith`, `EndsWith`, `ToUpper`,
  `ToLower`, `Trim`, `TrimStart`, `TrimEnd`, `Split`, `Replace`, `Insert`, `Remove`, `PadLeft`, `PadRight`, `s[i]`,
  `string.Format` (`{0}`, `{0:F2}`, `{0,5}`), `string.Join`, `string.Concat`, `string.IsNullOrEmpty`,
  `IsNullOrWhiteSpace`, `string.Empty`; `ToString()` on every value and `ToString("F2")` on numbers; number formats
  `F`, `N`, `D`, `P`, `E`, `X`, `G` and patterns like `0.00` and `#,##0` (also in `$"{x:N0}"`); `int.Parse`,
  `float.Parse`, `bool.Parse`, `int.TryParse(s, out int n)` and the others. Text counts bytes, so it is exact for
  ASCII; `ToUpper` / `ToLower` and the `char.Is...` tests know A to Z only. Number text is written the invariant way
  (a point for decimals, `P` gives "25 %").
- Round 2, language: `try` / `catch (Type e)` / `catch` / `finally`, `throw new X("...")`, `throw;` in a catch, and the
  exception types `Exception`, `SystemException`, `ArgumentException`, `ArgumentNullException`,
  `ArgumentOutOfRangeException`, `InvalidOperationException`, `NullReferenceException`, `IndexOutOfRangeException`,
  `DivideByZeroException`, `KeyNotFoundException`, `FormatException`, `NotImplementedException`,
  `NotSupportedException`, `OverflowException`, `TimeoutException` (with `e.Message`). A runtime error is caught as the
  matching exception (a null object is a `NullReferenceException`, an index outside an array an
  `IndexOutOfRangeException`, `int.Parse("x")` a `FormatException`); an endless loop or endless recursion can't be
  caught. An exception nobody catches is reported like any runtime error, with its line. Optional parameters
  (`int count = 1`), `params int[] xs`, `out` and `ref` parameters and arguments (`out var x`, `out int x`, `out _`;
  the value is copied back when the method returns), `nameof(...)`.
- Inspector attributes: `[SerializeField]`, `[Header]`, `[Tooltip]`, `[Range]`, `[HideInInspector]`, `[NonSerialized]`;
  `[Space]`, `[TextArea]`, `[Min]` are accepted (the field works; the Inspector does not draw them differently yet).
- Coroutines: `IEnumerator` methods with `yield return null`, `new WaitForSeconds(s)`, `new WaitForSecondsRealtime(s)`,
  `new WaitUntil(() => ...)`, `new WaitWhile(() => ...)`, `new WaitForFixedUpdate()`, `new WaitForEndOfFrame()` (resumes
  after this frame's LateUpdate), `yield return StartCoroutine(Other())` (waits for it), `yield break`;
  `StartCoroutine(Routine())` and `StartCoroutine("Routine")`, `StopCoroutine`, `StopAllCoroutines`; `IEnumerator Start()`.
  Switching the object off stops its coroutines. A `yield` may sit inside `if`, loops, `foreach` and `switch`.
- Events: `OnTriggerEnter/Stay/Exit(Collider other)`, `OnCollisionEnter/Stay/Exit(Collision c)` and the `2D` names (the
  parameter may be left out); `other.gameObject`, `other.transform`, `other.name`, `other.tag`, `other.CompareTag(...)`.
- Errors: every problem has a line and a column; the editor shows all of them while you type. Runtime errors (a null
  object, an index outside a list, an endless loop) name the line and the method, and the script keeps running next frame.

## Not supported yet (each is an error that says so)

`struct`, `interface`, inheritance between classes (`override`, `virtual`, `abstract`, `base`, your own exception
classes), `static class` and static members of plain classes, generic classes and methods, `async` / `await`,
`delegate` / `event`, `is` / `as`, `typeof`, `default(...)`, `long` and the other integer sizes, `decimal` (as decimal),
`object` / `dynamic`, operator overloading, `#if` / `#define`, local `const`, `using (...)` blocks, named arguments,
`in` arguments, `catch ... when`, `throw` inside an expression (`x ?? throw ...`), a `yield` inside `try` / `catch` /
`finally`, `foreach` over text, char arithmetic (`c - 'a'`), default values on constructors, `FindObjectOfType`,
`SendMessage`, `GetComponentInChildren`, `DontDestroyOnLoad`, `Vector4`, `Color32`, `Rect`, `Ray`. A component type the
binding table doesn't have (`Camera`, `Light`...) is an error naming what `GetComponent<T>()` can get, and
`AddComponent<T>()` names what it can add.

These the pipeline could not take on cleanly this round, and why: inheritance (`virtual` / `override` / `base`) and
interfaces need a method table per class and objects whose fields come from several classes - the interpreter today
calls a plain class's methods by index with no lookup by type; structs need value copies of a class's fields on every
assignment and argument; static classes need static fields outside the MonoBehaviour class (statics are stored per
script today); `is` / `as` only become useful together with inheritance.

**double stays a 32-bit float.** A 64-bit `double` would be a new kind of value in the interpreter's value type, which
OkayScript, C#, the binding table (every engine call takes and gives 32-bit floats) and the Inspector share; it needs
promotion rules for every operator (int, float, double), conversions at every engine call and new constant folding.
That would change the other languages too, so this round keeps `double` as a float and says so here.

## Script Editor

- New C# Script: Add Component > Scripts > New C# Script..., the Project browser's Create > C# Script, and the Script
  Editor's New Script with Language "C# (.cs)" (templates: Behaviour, Empty, Trigger zone, Mover, Coroutine).
- `.cs` files open as C#: keyword colours, completion of the engine names (and of members after `transform.`,
  `KeyCode.`, `Random.`, `other.`), hover docs and signature help, live errors and warnings with line and column, the
  Script Language menu shows C#. Play runs the script.
- Round 2: completion, hover and signature help cover every new name (they come from the C# binding table:
  `Quaternion.`, `Vector2.`, `Color.`, `string.`, `int.`, `float.`, `char.`, `Mathf.SmoothDamp`, `Instantiate`,
  `InvokeRepeating`, `AddComponent`, `nameof`, the exception types, `try` / `catch` / `finally` / `throw`, `out` / `ref` /
  `params`). New Insert > Snippets for C#: Spawn a Copy, Turn with a Quaternion, Invoke Repeating, try / catch, Parse a
  Number, Format Text.
- Inspector: a `public GameObject` field is a slot you drag an object onto (it stores the object's name); `Vector2`
  fields show three number boxes (z is ignored); `Color` and `Quaternion` fields show text: type
  `new Color(1, 0, 0, 1)` or `new Quaternion(0, 0, 0, 1)`. A colour picker for Color fields is not done yet.
- Inspector: the class's public and `[SerializeField]` fields, with `[Header]`, `[Tooltip]` and `[Range]`.

## Try it

Open `examples/csharp/csharp_scripts.okayscene` and press Play: the red cube turns and bobs (Spinner.cs), the
yellow cube grows and shrinks every second and logs each step (Pulser.cs, `IEnumerator Start()`), the blue ball moves
with W A S D and jumps on Space (PlayerMover.cs, a coroutine). The grey block in front (Spawner.cs, round 2) turns
with `transform.rotation *= Quaternion.AngleAxis(...)` and every second makes a copy of the hidden "Coin" object with
`Instantiate(coinPrefab, place, turn)`, colours it from yellow to red through `GetComponent<Renderer>().material.color`
and destroys it three seconds later; the Console says "Spawner made Coin 1 at 0 degrees" and so on. Select Spawner
and type a word into Max Coins before Play: the `try` / `catch (FormatException e)` around `int.Parse` catches it and
the Console warns that it makes 3 instead. The four `.cs` files are beside the scene.

## Tests

`csharp_script` (tests/test_csharp_script.cpp): the language, every "not supported yet" error with its line and
column, Inspector settings and overrides, coroutines (frames, seconds, WaitUntil, nested, stop, errors), events, the
example scripts and scene, the New Script templates and C# snippets, completion data, a mutation fuzz; round 2:
Vector2 / Quaternion / Color and the Mathf / Vector3 members, text members and number formats, parsing, optional /
params / out / ref parameters, try / catch / finally / throw (runtime errors caught as exceptions, an uncaught one
reported with its line, an endless loop not catchable), Instantiate / Destroy with a delay / Invoke / InvokeRepeating /
CancelInvoke / AddComponent / FindGameObjectsWithTag / material colours, and each misuse's error with line and column. Also
`script_removed_langs`, `starter_script`, `script_ide`, `project_context_model`, `examples_work`.
