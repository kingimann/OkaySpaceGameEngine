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
| `engine/src/Script/EngineApi_CSharp.cpp` | the engine's own APIs (`Random`, `GameObject`, `Mathf`): the binding table plus `Random`, `Collider`, `SetActive`, `CompareTag`, `Deg2Rad` |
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
- Types: `int`, `float`, `double` (stored as a 32-bit float for now), `bool`, `string`, `var`, `Vector3`, arrays,
  `List<T>`, `Dictionary<K, V>`, `KeyValuePair`, `Func<...>`, `Action<...>`, `IEnumerator`, `Coroutine`, every engine
  type in `docs/engine_api.md` (`GameObject`, `Transform`, `Rigidbody`, `NavMeshAgent`...), `Collider` / `Collision`
  (and their `2D` names).
- Statements and expressions: `if`, `for`, `foreach`, `while`, `do`, `switch`, `break`, `continue`, `return`, `+=` and
  the other compound assignments, `++`, casts, `?:`, `??`, `?.`, `$"..."` with `{x:F2}`, `@"..."`, lambdas and the
  LINQ-style list methods (`Where`, `Select`, `Find`, `Any`, `OrderBy`...).
- Engine: `transform`, `gameObject`, `GetComponent<T>()`, `Destroy(obj)`, `Time`, `Input` (with `KeyCode.X`),
  `Debug.Log` (and `print`), `Mathf` (with `Deg2Rad`, `Rad2Deg`, `Repeat`, `PingPong`), `Random.Range` (int and float)
  and `Random.value`, `gameObject.SetActive`, `activeSelf`, `CompareTag`, `GameObject.Find`.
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

`try` / `catch` / `throw`, `struct`, `interface`, inheritance between scripts (`override`, `virtual`, `abstract`,
`base`), generic classes and methods, `async` / `await`, `delegate` / `event`, `is` / `as`, `typeof`, `nameof`,
`default(...)`, `ref` / `out` / `params` / default parameter values, `char`, `long` and the other integer sizes,
`decimal` (as decimal), `object` / `dynamic`, operator overloading, `#if` / `#define`, local `const`, `using (...)`
blocks, string members (`Length`, `ToUpper`, `Substring`... - join text with `+` and `$"..."`), `Quaternion`, `Vector2`,
`Color`, `Instantiate`, `Invoke` / `InvokeRepeating` (use a coroutine), `Destroy(obj, delay)`, `FindObjectOfType`,
`SendMessage`, `GetComponentInChildren`, `AddComponent`, `DontDestroyOnLoad`. A component type the binding table doesn't
have (`Renderer`, `Camera`, `Light`...) is an error naming what `GetComponent<T>()` can get.

## Script Editor

- New C# Script: Add Component > Scripts > New C# Script..., the Project browser's Create > C# Script, and the Script
  Editor's New Script with Language "C# (.cs)" (templates: Behaviour, Empty, Trigger zone, Mover, Coroutine).
- `.cs` files open as C#: keyword colours, completion of the engine names (and of members after `transform.`,
  `KeyCode.`, `Random.`, `other.`), hover docs and signature help, live errors and warnings with line and column, the
  Script Language menu shows C#. Play runs the script.
- Inspector: the class's public and `[SerializeField]` fields, with `[Header]`, `[Tooltip]` and `[Range]`.

## Try it

Open `examples/csharp/csharp_scripts.okayscene` and press Play: the red cube turns and bobs (Spinner.cs), the
yellow cube grows and shrinks every second and logs each step (Pulser.cs, `IEnumerator Start()`), the blue ball moves
with W A S D and jumps on Space (PlayerMover.cs, a coroutine). The three `.cs` files are beside the scene.

## Tests

`csharp_script` (tests/test_csharp_script.cpp): the language, every "not supported yet" error with its line and
column, Inspector settings and overrides, coroutines (frames, seconds, WaitUntil, nested, stop, errors), events, the
example scripts and scene, the New Script templates and C# snippets, completion data, a mutation fuzz. Also
`script_removed_langs`, `starter_script`, `script_ide`, `project_context_model`, `examples_work`.
