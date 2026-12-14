# Multithreading and Async

Compiled OkayScript programs can run code on several threads at once. `thread.Gather`, `thread.Each` and
`thread.Scope` run lambdas on threads that all end before the call returns, so the lambdas may read the caller's
variables in place (structured threads). `spawn F(args)` or `spawn () => ..` starts a thread that may outlive the code
that started it and gives a handle; `Join()` waits for it and gives its result. Threads share data only through the tools of
`okay.sync`: atomics, mutexes, channels and `Shared`. The compiler checks, before the program runs, that no two threads
can touch the same memory without one of those tools (a **data race**), and refuses the program otherwise.
`async function` and `await` run work as **tasks** on `okay.async`'s pool of worker threads, without a thread per task
(see [async and await](#async-and-await)).

Threads are **Implemented** on linux-x64, linux-arm64 and windows-x64, in executables and in objects for C or C++
programs (`--emit obj`, see [Threads in objects for C and C++](#threads-in-objects-for-c-and-c)). This page is about module files (`okayscript build`); the script VM
(`okayscript file.okay`) has no threads, but it has `async` and `await` on a scheduler of its own (see
[async and await in the script VM](#async-and-await-in-the-script-vm)).

## Contents

- [Which one to use](#which-one-to-use)
- [Starting a thread: spawn and Join](#starting-a-thread-spawn-and-join)
- [What may go to a thread: Transferable and Shareable](#what-may-go-to-a-thread-transferable-and-shareable)
- [Atomics](#atomics)
- [Mutex](#mutex)
- [Channel](#channel)
- [Shared](#shared)
- [Structured threads: Gather, Each and Scope](#structured-threads-gather-each-and-scope)
- [Thread-local variables](#thread-local-variables)
- [Shareable classes](#shareable-classes)
- [Data races on module variables](#data-races-on-module-variables)
- [Panics in threads](#panics-in-threads)
- [What the compiler refuses (OS2080 to OS2088, OS2170 to OS2175)](#what-the-compiler-refuses-os2080-to-os2088-os2170-to-os2175)
- [Threads in objects for C and C++](#threads-in-objects-for-c-and-c)
- [How it works and what it costs](#how-it-works-and-what-it-costs)
- [async and await](#async-and-await)
  - [async and await in the script VM](#async-and-await-in-the-script-vm)
  - [Tasks in engine scripts](#tasks-in-engine-scripts)
- [Not done yet](#not-done-yet)
- [Sources](#sources)

## Which one to use

| You want to | Use | Where it works |
|---|---|---|
| split heavy work over a big list across the CPU cores, and have every part done before going on | `thread.Each` or `thread.Gather` ([structured threads](#structured-threads-gather-each-and-scope)) | compiled programs |
| start a few different jobs side by side that all end in one block | `thread.Scope` | compiled programs |
| keep a worker running beside the program (a logger, a loop that serves requests) | `spawn` and a `Channel` | compiled programs |
| run many small jobs that mostly wait (timers, other tasks), more jobs than threads | `async function` and `await` | compiled programs and game scripts |
| wait in a game script ("hop every second", "open the door after 2 seconds") | `async function` with `await delay(ms)` (game time) | game scripts |
| serve many network connections | one thread with a `net.Poller`, or a thread per connection (`async` cannot wait on a socket yet) | compiled programs |

Threads cost an OS thread each (a stack, a start-up of some microseconds); a task costs one heap block and runs on a
worker that is already there. A task that blocks (a `Mutex`, a `Channel` read, a file read) holds its worker until it
returns, so heavy blocking work belongs on a thread. Game scripts have no threads.

## Starting a thread: spawn and Join

**Status: Implemented** on all three targets.

- `spawn F(args)` runs the function `F` on a new thread. It needs `import okay.thread` (OS2080).
- It gives a `thread.Handle<R>`, where `R` is `F`'s result type. `h.Join()` waits until the thread ends and gives the
  result; a `void` function gives `thread.NoResult`. `Join` takes the handle (`own`), so a thread is joined once.
- A handle that ends without `Join` **waits for its thread** at that point, so a thread never outlives the values it
  was given. `spawn Work(1)` written as a statement starts the thread and waits for it at the end of the statement.
- `h.Number()` is the thread's number (1 for the first thread started, 2 for the next); `thread.Current()` is the
  number of the thread that runs it (0 for `main`).
- `spawn` takes a call of a named function of the program, possibly generic, or a lambda written there:
  `spawn () => body` (round E7). The lambda keeps its **own copies** of what it uses (as an `own` lambda: a `List` moves
  in, numbers are copied), so its thread may outlive the code that started it; each must be Transferable (OS2082).
  Spawning a method (OS2080: write a function that takes the value with `own`) or a function value kept in a variable
  is not done.
- The arguments are **moved** into the thread. Each must be Transferable (next section). A `ref` parameter, or a read
  parameter of a type that needs cleanup, cannot be lent to a thread (OS2081): give the thread its own value with
  `own`, or share it through `okay.sync`.
- The function a thread starts cannot throw an error (OS2095): catch errors inside it.

```okayscript run
import okay.thread

function SumRange(long from, long to) -> long {
    long s = 0
    for (long i = from; i < to; i++) {
        s += i
    }
    return s
}

function Greeting(own string name, long times) -> string {
    string out = string("")
    for (long i = 0; i < times; i++) {
        out.Append("hi ")
    }
    out.Append(name.AsStr())
    return out
}

function Work(int n) {
    print(n)
}

var a = spawn SumRange(0, 500000)
var b = spawn SumRange(500000, 1000000)
print(a.Join() + b.Join())
var g = spawn Greeting(string("Ann"), 2)
print(g.Number())
string text = g.Join()
print(text.AsStr())
spawn Work(7)          // the handle ends here: this waits for the thread
print("after Work")
print(thread.Current())
```

```output
499999500000
3
hi hi Ann
7
after Work
0
```

```okayscript run
import okay.thread

function Start(long k) -> thread.Handle<long> {
    List<long> xs = List<long>()
    xs.Push(4)
    xs.Push(5)
    return spawn () => {
        long t = 0
        foreach (x in xs) {
            t += x
        }
        return t * k
    }
}

var h = Start(10)
print(h.Join())
```

```output
90
```

Two threads that both print can interleave their lines in any order. The examples on this page print only from one
thread at a time, so their output is the same on every run.

## What may go to a thread: Transferable and Shareable

**Status: Implemented** (compile-time checks).

The compiler works out two properties of every type from its fields:

- **Transferable**: may be **moved** to another thread (a `spawn` argument, an item sent through a `Channel`, the data
  in a `Mutex`). Numbers, `bool`, `char`, enums, `string_view` **literals**, arrays and structs of Transferable values,
  `string`, `List`, `Map` and `Box` of Transferable values, the `okay.sync` types, and `shareable class` references.
  **Not** Transferable: raw pointers (`ptr<T>`), a `string_view` that is not a literal (it may point into a `string` that ends),
  and ordinary `class` references (their count is not atomic).
- **Shareable**: may be **read by several threads at once** (what a `Shared<T>` holds, the fields of a
  `shareable class`). `Atomic`, `Mutex`, `Channel`, `Shared`, shareable classes, and immutable plain data.

A `spawn` argument that is not Transferable is OS2082; the contents of `Mutex<T>` and `Channel<T>` must be
Transferable (OS2082); what `Shared<T>` holds must be Shareable (OS2083).

```okayscript error=OS2082
module main
import okay.thread

function Len(string_view s) -> long {
    return s.Length() as long
}

function main() {
    string text = string("hello")
    var h = spawn Len(text.AsStr())
    print(h.Join())
}
```

```text
main.okay:10:23: error OS2082: a string_view cannot go to another thread (`s` of Len): a string_view may point into a string that ends while the thread runs (send a string, or a literal "...")
        var h = spawn Len(text.AsStr())
                          ^
```

## Atomics

**Status: Implemented** on all three targets.

`sync.Atomic<T>` is one value that threads read and change without a lock, with single CPU instructions. `T` is a
whole number of 1, 2, 4 or 8 bytes, `bool`, `char`, a plain enum or a raw pointer (OS2086 otherwise; use a `Mutex`).

| Method | What it does |
|---|---|
| `sync.Atomic<T>(start)` | makes one |
| `Load(order)` | reads (`Release` and `AcqRel` are refused while compiling when written as a constant, OS2086; a value worked out while running panics) |
| `Store(v, order)` | writes (`Acquire` and `AcqRel`: the same, OS2086 or a panic) |
| `Exchange(v, order)` | writes `v`; gives the value before |
| `CompareExchange(expected, desired, order)` | if the value is `expected`, it becomes `desired`; gives the value before |
| `Add(v, order)`, `Sub(v, order)` | wrapping add/subtract; gives the value before |
| `And(v, order)`, `Or(v, order)`, `Xor(v, order)` | bitwise; gives the value before |

`sync.Order` is the memory order, with the meanings of C11 and C++11: `Relaxed` (only this value is atomic),
`Acquire` (later reads and writes stay after this load), `Release` (earlier reads and writes stay before this store),
`AcqRel`, `SeqCst` (one order that every thread agrees on). Every operation does at least what its order asks; the
read-modify-write operations are always sequentially consistent. `sync.Fence(order)` is a fence on its own.

An `Atomic` is changed through a read borrow (its methods take `this`), so it can sit in a module variable that every
thread uses, in a struct inside `Shared`, or in a `shareable class`.

```okayscript run
module main
import okay.thread
import okay.sync

sync.Atomic<long> hits
sync.Atomic<bool> ready

function Count(long n) {
    for (long i = 0; i < n; i++) {
        hits.Add(1, sync.Order.Relaxed)
    }
}

function main() {
    var a = spawn Count(100000)
    var b = spawn Count(100000)
    var c = spawn Count(100000)
    Count(100000)
    a.Join()
    b.Join()
    c.Join()
    print(hits.Load(sync.Order.SeqCst))
    print(ready.CompareExchange(false, true, sync.Order.SeqCst))
    print(ready.Load(sync.Order.Acquire))
    print(hits.Exchange(0, sync.Order.SeqCst))
    print(hits.Load(sync.Order.Relaxed))
}
```

```output
400000
false
true
400000
0
```

## Mutex

**Status: Implemented** on all three targets.

`sync.Mutex<T>` holds its data **inside** the lock, so the data cannot be reached without locking. `m.Lock()` waits
until no other thread holds the lock and gives a `sync.Guard<T>`; `g.At()` changes the data and `g.Get()` reads it
(each inside one statement). The lock is let go when the Guard ends (its destructor): at the end of its block, or
earlier if the Guard is put in a smaller `{ }` block.

A Guard cannot leave the function that locked: it cannot be returned, stored in a field or put in a List (OS2088).
The Mutex must outlive its Guard (design note 30.6), so these are refused with OS2088 too: `Lock()` on a temporary
Mutex (`Make().Lock()`: keep the Mutex in a variable first), `Lock()` on a Mutex inside an object of a class that is
not `shareable` (another reference could replace it), replacing, moving or lending with `ref` a variable while a Guard
of a Mutex inside it lives (end the Guard first, in a block of its own), and replacing a module variable's Mutex at all
(any function or thread may hold a Guard of it).

```okayscript error=OS2088
module main
import okay.sync

function main() {
    var m = sync.Mutex<long>(1)
    var g = m.Lock()
    m = sync.Mutex<long>(2)
    print(g.Get())
}
```

```text
main.okay:7:5: error OS2088: `m` is replaced, moved or lent with `ref` while the Guard `g` (line 6) holds the lock of a Mutex inside it: the Guard would unlock and reach a Mutex that is gone; end the Guard first (lock in a block of its own)
        m = sync.Mutex<long>(2)
        ^
```

A module variable may be a `Mutex` only of data that needs no cleanup (`sync.Mutex<long>`); a `Mutex<List<T>>` is shared
through `sync.Shared` or a field of a `shareable class` (OS2060 for a module variable).

A Mutex (like an Atomic or a Channel) is never copied: a function that takes it as a plain parameter
(`function Bump(sync.Mutex<long> m)`) gets the caller's own Mutex, lent; `var b = a` moves it; taking it out of a
field or a module variable is refused (OS2058). `spawn F(m)` cannot lend it to a new thread (OS2081). (Before
2026-12-06 a plain parameter got a copy, and the function locked that copy instead: see [Common Errors and
Solutions](Common-Errors-and-Solutions#a-mutex-an-atomic-or-a-channel-is-never-copied).)

```okayscript run
module main
import okay.thread
import okay.sync

sync.Mutex<long> total

function Add(long n, long step) {
    for (long i = 0; i < n; i++) {
        var g = total.Lock()
        g.At() += step
    }
}

function Collect(own sync.Shared<sync.Mutex<List<long>>> seen, long n) -> long {
    for (long i = 0; i < n; i++) {
        var g = seen.Get().Lock()
        g.At().Push(i)
    }
    var g = seen.Get().Lock()
    return g.Get().Length() as long
}

function main() {
    var a = spawn Add(50000, 1)
    var b = spawn Add(50000, 2)
    Add(50000, 3)
    a.Join()
    b.Join()
    {
        var g = total.Lock()
        print(g.Get())
    }
    var seen = sync.Shared<sync.Mutex<List<long>>>(sync.Mutex<List<long>>(List<long>()))
    var c = spawn Collect(seen.Clone(), 1000)
    var d = spawn Collect(seen.Clone(), 1000)
    long most = c.Join()
    long other = d.Join()
    if (other > most) {
        most = other               // the thread that finished last saw all 2000 items
    }
    var g = seen.Get().Lock()
    print(g.Get().Length())
    print(most)
}
```

```output
300000
2000
2000
```

Locks are a 32-bit word with three states (free, held, held with waiters); a thread that waits sleeps in the
operating system (`futex` on Linux; an SRW lock and condition variable on Windows). There is no recursive locking:
locking a Mutex twice on one thread waits forever. Since 2026-12-06 `okay.sync` also has timed waits
(`Mutex.LockFor(ms)`, `TryLock()`; check the Guard's `Held()`), `Condition` (`Wait`, `WaitFor`, `NotifyAll`,
`NotifyOne`), `Once`, `WaitGroup` and `RwLock<T>` (many readers or one writer), and `okay.thread` has `Pool` (fixed
worker threads with `pool.Gather` and `pool.Each`, the same lambda rules as `thread.Gather` and `thread.Each`). See
[Standard Library Reference](Standard-Library-Reference#okaysync).

## Channel

**Status: Implemented** on all three targets.

`sync.Channel<T>(capacity)` is a bounded queue between threads, for any number of senders and receivers.

- `Send(value)` waits while the channel is full; it gives `false` (and cleans the value up) after `Close`.
- `Receive(ref out)` waits while the channel is empty, then moves the next item into `out` (cleaning up `out`'s old
  value); it gives `false` once the channel is closed and empty.
- `Close()` ends sending; receivers still get the items left. Items still in a channel when it ends are cleaned up.
- A capacity of 0 panics (`a Channel needs room for at least 1 item`).

Threads reach one channel through a `sync.Shared<sync.Channel<T>>` (each thread gets a `Clone()`), or through a field
of a `shareable class`.

```okayscript run
import okay.thread
import okay.sync

function Produce(own sync.Shared<sync.Channel<string>> ch, long n) {
    for (long i = 1; i <= n; i++) {
        string s = string("item ")
        s.AppendI64(i)
        ch.Get().Send(s)
    }
    ch.Get().Close()
}

function Consume(own sync.Shared<sync.Channel<string>> ch) -> long {
    long bytes = 0
    string got = string("")
    while (ch.Get().Receive(ref got)) {
        bytes += got.Length() as long
    }
    return bytes
}

var ch = sync.Shared<sync.Channel<string>>(sync.Channel<string>(4))
var c = spawn Consume(ch.Clone())
var p = spawn Produce(ch.Clone(), 100)
p.Join()
print(c.Join())
```

```output
692
```

**Without waiting, or waiting a limited time** (design note 118, **Implemented** on all three targets; on linux-arm64 in
the project's simulator, on windows-x64 through the stand-ins):

- `TrySend(value)` sends only if there is room now; `SendFor(value, ms)` waits at most `ms` milliseconds for room. Both
  give `false` when they did not send (full, or closed), and the value is cleaned up then, as `Send` does after
  `Close`: keep a copy if it must be sent again.
- `TryReceive(ref out)` takes an item only if one is there now; `ReceiveFor(ref out, ms)` waits at most `ms`
  milliseconds. Both give `false` when nothing came (`Closed()` tells an empty open channel from a closed one).
- `Length()` is how many items wait now (others change it at once: for reports, not decisions).

```okayscript run
import okay.sync

sync.Channel<long> c = sync.Channel<long>(1)
print($"{c.TrySend(1)} {c.TrySend(2)} {c.SendFor(3, 10)}")
long v = 0
print($"{c.TryReceive(ref v)} {v} {c.ReceiveFor(ref v, 10)} {c.Closed()}")
c.Close()
print($"{c.ReceiveFor(ref v, 60000)} {c.Closed()}")
```

```output
true false false
true 1 false false
false true
```

**Waiting on several channels at once: `sync.Select`** (design note 120, **Implemented** on all three targets; on
linux-arm64 in the project's simulator, on windows-x64 through the stand-ins). A select receives from whichever channel
has an item first. Each case is a call, `sel.Receive(channel, ref out)`, inside a `while (sel.Next())` loop:

- Each round tries the cases in the order they are written; the first channel that has an item moves it into its `out`
  and ends the select. A case's `Receive` gives `true` for that one case (write the cases as `if` / `else if`).
- When no case had an item, `Next()` sleeps until any channel gets an item or is closed, then the loop tries the cases
  again. Cases are not taken in turn: when several channels have items, the first written wins.
- `sync.Select()` waits as long as it takes; `sync.Select(ms)` waits at most `ms` milliseconds; `sync.Select(0)` only
  looks once (the "default" branch: no channel had an item).
- After the loop: `Which()` is the case that received (0 for the first written) or -1; `TimedOut()` says the time ran
  out (or, with 0, that nothing was there); `AllClosed()` says every case's channel was closed and empty.
- Channels of different item types can be cases of one select. A `Send` pays one extra load while no select waits.

It is a library type, not new syntax: a case is an ordinary method call on an ordinary `Channel<T>`, so no grammar was
needed and the thread checker treats it as it treats `TryReceive`.

```okayscript run
import okay.thread
import okay.sync

function Numbers(own sync.Shared<sync.Channel<long>> ch) {
    for (long i = 1; i <= 100; i++) {
        ch.Get().Send(i)
    }
    ch.Get().Close()
}

var nums = sync.Shared<sync.Channel<long>>(sync.Channel<long>(4))
sync.Channel<string> words = sync.Channel<string>(4)
words.Send(string("hi"))
words.Close()
var p = spawn Numbers(nums.Clone())
long sum = 0
long n = 0
string w = string("")
while (true) {
    sync.Select sel = sync.Select(60000)
    while (sel.Next()) {
        if (sel.Receive(nums.Get(), ref n)) {
            sum += n
        } else if (sel.Receive(words, ref w)) {
            print($"word: {w.AsStr()}")
        }
    }
    if (sel.AllClosed() || sel.TimedOut()) {
        break
    }
}
p.Join()
print(sum)

sync.Select look = sync.Select(0)
while (look.Next()) {
    if (look.Receive(words, ref w)) {
        print("not reached")
    }
}
print($"{look.Which()} {look.TimedOut()} {look.AllClosed()}")
```

```output
word: hi
5050
-1 false true
```

## Shared

**Status: Implemented** on all three targets.

`sync.Shared<T>(value)` puts one value on the heap for several threads to **read**. It is a generic `shareable class`:
`Clone()` (or a copy) is another owner, counted atomically, and the value ends with its last owner. `Get()` lends the
value to read only; changing it through `Get()` is refused (OS2006). Change things only through what it holds (an
`Atomic`, a `Mutex`, a `Channel`). What it holds must be Shareable (OS2083).

```okayscript run
import okay.thread
import okay.sync

function SumPart(own sync.Shared<List<long>> data, unsigned long first, unsigned long end) -> long {
    long s = 0
    for (unsigned long i = first; i < end; i++) {
        s += data.Get().Get(i)
    }
    return s
}

List<long> l = List<long>()
for (long i = 0; i < 100000; i++) {
    l.Push(i * 3)
}
var data = sync.Shared<List<long>>(l)
var a = spawn SumPart(data.Clone(), 0, 50000)
var b = spawn SumPart(data.Clone(), 50000, 100000)
print(a.Join() + b.Join())
```

```output
14999850000
```

```okayscript error=OS2006
module main
import okay.sync

function main() {
    var data = sync.Shared<List<long>>(List<long>())
    data.Get().Push(5)
}
```

```text
main.okay:6:5: error OS2006: `Shared<List<long>>.Get` lends this place to be read only (it has no `ref` parameter)
        data.Get().Push(5)
        ^
```

## Structured threads: Gather, Each and Scope

**Status: Implemented** on all three targets (round E7, design note 71).

Every thread these three calls start has ended before the call returns. So the lambda they run may **read the
caller's local variables in place**: no `Shared`, no copies, no reference counts. The compiler keeps that safe where
the lambda is written:

- what the lambda uses from outside can be **read, not changed** while the threads run (OS2171). Results come back
  through `Gather`, or go into an `okay.sync` `Atomic`, `Mutex` or `Channel` (they change through their methods);
- what it uses must be **Shareable** (OS2172): no raw pointer, no class object whose count is not atomic. A
  `string_view` or a slice is fine: what it looks into belongs to the caller, which waits;
- the lambda is written at the call, or is a function's name (OS2170): a function value kept in a variable could use
  names the compiler cannot see there;
- every function the lambda can reach is searched for module variables used without synchronization (OS2084), as for
  `spawn`.

The calling thread runs the last task itself, so `n` tasks start `n - 1` threads. A lambda given to these calls is
compiled into a copy of the call made for it (round E6), so calling it costs a direct call, not a call through a
function value.

**`thread.Gather(count, (i) => value)`** runs the lambda for `i` in `0..count`, each on its own thread, and gives the
results as a `List`, in order of `i`.

```okayscript run
import okay.thread

List<long> weights = List<long>()
for i in 0..10 {
    weights.Push((i as long) * 3)
}
unsigned long step = 3
List<long> sums = thread.Gather(3, (p) => {
    long s = 0
    for (unsigned long k = p; k < weights.Length(); k += step) {
        s += weights[k]
    }
    return s
})
print(sums)
```

```output
[54, 36, 45]
```

**`thread.Each(count, parts, (first, end) => ..)`** cuts `0..count` into `parts` ranges of nearly equal length and runs
the lambda on each, one thread per range. `parts` of 0 counts as 1; more parts than items are cut down to `count`.

```okayscript run
import okay.thread
import okay.sync

sync.Atomic<long> total = sync.Atomic<long>(0)
thread.Each(1000000, 8, (first, end) => {
    long s = 0
    for i in first..end {
        s += i as long
    }
    total.Add(s, sync.Order.Relaxed)
})
print(total.Load(sync.Order.SeqCst))
```

```output
499999500000
```

**`thread.Scope((s) => { .. })`** runs its lambda on this thread; `s.Start(() => ..)` starts a task on a thread of its
own. Every task has ended when `Scope` returns. The Scope's own lambda runs beside its tasks, so it too can only read
the variables they may read. A task may not use a variable declared inside the Scope's lambda, nor `s` itself
(OS2173): that lambda returns before the Scope waits for the tasks. Declare such variables before `thread.Scope`.

```okayscript run
import okay.thread
import okay.sync

long[8] cells = [1, 2, 3, 4, 5, 6, 7, 8]
sync.Atomic<long> sum = sync.Atomic<long>(0)
thread.Scope((s) => {
    s.Start(() => {
        for i in 0..4 {
            sum.Add(cells[i], sync.Order.Relaxed)
        }
    })
    s.Start(() => {
        for i in 4..8 {
            sum.Add(cells[i], sync.Order.Relaxed)
        }
    })
    sum.Add(100, sync.Order.Relaxed)
})
print(sum.Load(sync.Order.SeqCst))
```

```output
136
```

**Errors.** A lambda that throws (`try Load(i)` inside it) makes the call throw too, so it needs `try` or `catch` like
any call that can fail. Every task has ended before the error comes out. It is the first error in task order: by
index for `Gather` and `Each`; for `Scope`, the Scope's own lambda's error, else the first failing task in the order
they were started. The other errors are cleaned up. A task that can fail is started only directly in the Scope's
lambda, outside any `try` block, and all of a Scope's errors are one type (OS2174).

```okayscript run
import okay.thread

enum LoadError {
    TooBig(unsigned long at),
}

function Load(unsigned long i) -> long throws LoadError {
    if (i > 5) {
        throw LoadError.TooBig(i)
    }
    return (i * 10) as long
}

try {
    List<long> r = try thread.Gather(9, (i) => try Load(i))
    print(r)
} catch (LoadError e) {
    print(e)
}
```

```output
TooBig(6)
```

**Panics.** A panic in a task ends the whole program with exit code 70 and prints the task's thread number, message
and trace, as for any thread (see [Panics in threads](#panics-in-threads)).

A refused change of a borrowed variable:

```okayscript error=OS2171
import okay.thread

long count = 0
List<long> r = thread.Gather(4, (i) => {
    count += 1
    return count
})
```

```text
main.okay:5:5: error OS2171: `count` may be read by other threads at the same time (a lambda given to thread.Gather, thread.Each, thread.Scope or Start uses it): it can be read, not changed, while they run (give each task's result back through thread.Gather, or keep it in an okay.sync Atomic or Mutex)
        count += 1
        ^
```

`thread.ParallelFor` and its job struct were removed in round E7: `thread.Each` does the same with a lambda.

## Thread-local variables

**Status: Implemented** on all three targets (executables only).

`threadlocal T name = value` is a module variable with one copy per thread. Each thread's copy starts from the
starting value, whatever other threads did to theirs. A threadlocal cannot hold a value that needs cleanup (OS2085:
nothing would clean it up when the thread ends) and cannot be `const` (OS2085).

```okayscript run
import okay.thread

threadlocal long counter = 5

function Bump(long n) -> long {
    for (long i = 0; i < n; i++) {
        counter++
    }
    return counter
}

counter = 100
var a = spawn Bump(1000)
var b = spawn Bump(2000)
print(a.Join())
print(b.Join())
print(counter)
```

```output
1005
2005
100
```

## Shareable classes

**Status: Implemented** on all three targets.

An ordinary `class` counts its references with plain (non-atomic) operations, so its objects cannot go to another
thread (OS2082, OS2083). A `shareable class` counts with atomic operations and may: as a `spawn` argument, through a
`Channel`, inside a `Mutex` or `Shared`. In exchange:

- every field must be Shareable (OS2097): numbers, `Atomic`, `Mutex`, `Channel`, `Shared`, other shareable classes;
- fields are set only in the constructor and by starting values, then only read (OS2098); what changes goes through an `Atomic`
  or `Mutex` field.

```okayscript run
import okay.thread
import okay.sync

shareable class Stats {
    public sync.Atomic<long> hits
    public sync.Mutex<List<long>> seen
    long limit

    public constructor(long l) {
        limit = l
        hits = sync.Atomic<long>(0)
        seen = sync.Mutex<List<long>>(List<long>())
    }
    public function Record(long v) {
        if (v < limit) {
            hits.Add(1, sync.Order.Relaxed)
            var g = seen.Lock()
            g.At().Push(v)
        }
    }
}

function Work(own Stats stats, long from, long to) -> long {
    long sum = 0
    for (long i = from; i < to; i++) {
        stats.Record(i)
        sum += i
    }
    return sum
}

Stats stats = Stats(1500)
var h1 = spawn Work(stats, 0, 1000)
var h2 = spawn Work(stats, 1000, 2000)
print(h1.Join() + h2.Join())
print(stats.hits.Load(sync.Order.SeqCst))
var g = stats.seen.Lock()
print(g.Get().Length())
```

```output
1999000
1500
1500
```

```okayscript error=OS2098
module main

shareable class Config {
    long level

    function Raise(ref this) {
        level += 1
    }
}

function main() {
    Config c = Config { level = 1 }
    c.Raise()
}
```

```text
main.okay:7:9: error OS2098: `level` is a field of the shareable class Config: it is set by the constructor and then only read, as several threads may read it at once (keep what changes in an Atomic or a Mutex field)
            level += 1
            ^
```

## Data races on module variables

**Status: Implemented** (compile-time check, OS2084).

The checker follows every function a spawned function can call. A module variable used there outside `unsafe` is
refused unless it is `threadlocal` or synchronized (an `Atomic`, a `Mutex`, a `Channel`, or arrays and structs of
them), and a synchronized one may not be assigned as a whole (only through its methods).

```okayscript error=OS2084
module main
import okay.thread

long counter

function Bump() {
    counter++
}

function main() {
    var h = spawn Bump()
    h.Join()
}
```

```text
main.okay:7:5: error OS2084: `counter` is a module variable that every thread shares, and `Bump` runs on the thread `spawn Bump` starts (main.okay:11) and uses it without synchronization (a data race): make it `threadlocal`, an Atomic or a Mutex, or give the thread its own value
        counter++
        ^
```

The walk follows direct calls, calls through function values and lambdas, calls through an interface value (the
method of every type in the program that implements the interface), and the destructors that the values of each
function it reaches run when they end (a struct's own, and those of what it holds: fields, List and Box items, every
type that implements an interface it holds). `unsafe` code is trusted.

A **constant array** (`const T[N] NAME = ..`) is not a data race: nothing changes it after the program starts, so any
number of threads may read it (2026-12-12, design note 210). This is what lets the standard library run on threads:
its tables (float printing and `ParseF64`, okay.math's Log, Exp, trigonometry, Erfc, LogGamma, Gamma, okay.json's
number reading, okay.base64's decoding tables, okay.checksum's CRC-32 table) are constant arrays, lent to their helpers
as read-only slices (`const T[]`), and okay.net's DNS query counter is `threadlocal`. `run/thread_stdlib_shared` parses
and prints numbers (`ParseF64`, `ParseF64Status`), calls okay.math, reads and writes JSON, encodes and decodes Base64,
takes a CRC-32 and looks up `localhost` on four threads at once (linux-x64; windows-x64 through the kernel32
stand-ins, not on a real Windows PC).

An interface value goes to another thread (spawn, a Channel, Shared, a lambda thread.Gather runs) only when every type
in the program that implements the interface could go itself; otherwise the error names the type (OS2082, OS2083). A
type the checker meets later (a generic struct's instance) is checked against those earlier uses.

## Panics in threads

**Status: Implemented** on all three targets.

A panic on any thread prints `panic in thread N: message` and that thread's stack trace (it stops at the thread's
entry function), then ends the **whole process** with exit code 70. If a second thread panics at the same time, it
waits, so the two traces are never mixed. A panic is not passed to `Join`; there is no way to catch it.

```okayscript panic
import okay.thread

function Divide(long a, long b) -> long {
    return a / b
}

function Worker(long n) -> long {
    return Divide(100, n)
}

var h = spawn Worker(0)
print(h.Join())
```

```text
panic in thread 1: division by zero
  at program.Divide (main.okay:4:14)
  at program.Worker (main.okay:8:12)
```

A thread that recurses past its 1 MiB stack ends the process with a segmentation fault (exit status 139 on Linux),
with no message.

## What the compiler refuses (OS2080 to OS2088, OS2170 to OS2175)

| Code | Meaning | Start of the message |
|---|---|---|
| OS2080 | `spawn` misused: no `import okay.thread`, not a call, a method, a lambda | "spawn needs import okay.thread (its Handle is the value of a spawn)" |
| OS2081 | a value lent to a thread (`ref`, or a read parameter of a type that needs cleanup) | "spawn cannot lend l to another thread (ref parameter of Count)" |
| OS2082 | not Transferable (a raw pointer, a non-literal `string_view`, a plain class) as a `spawn` argument or in a `Mutex`/`Channel` | "a ptr<long> cannot go to another thread" |
| OS2083 | not Shareable inside `Shared<T>` | "Shared<Node>: several threads read what it holds at once, and a Node cannot be shared" |
| OS2084 | a data race on a module variable | "counter is a module variable that every thread shares" |
| OS2085 | `threadlocal` on a constant, or on a value that needs cleanup | "a threadlocal variable cannot hold a string" |
| OS2086 | `Atomic<T>` of a type that is not a 1, 2, 4 or 8-byte number, bool, char, plain enum or pointer; a constant order a Load or Store cannot take | "Atomic<string>: an Atomic holds a whole number, bool, char, plain enum or raw pointer"; "an Atomic load cannot take Order.Release" |
| OS2087 | `sys.SetThreadPointer` in an object for C or C++ (`--emit obj`), or `sys.StartThread`/`sys.EndThread` in a Linux one: the C library owns the thread pointer and the threads there | "`sys.SetThreadPointer` is not for an object for a C or C++ program (--emit obj)" |
| OS2088 | a `Guard` that would leave the function that locked (a result, a field, a List item), or outlive its Mutex (a temporary Mutex, a Mutex in a class that is not `shareable`, a Mutex variable replaced while its Guard lives, a module variable's Mutex replaced) | "the result of Get cannot hold a Guard<long>"; "`Lock()` on a temporary Mutex" |
| OS2170 | `Gather`, `Each`, `Scope` or `Start` given a function value from a variable, or an `own` lambda | "thread.Gather takes a lambda written here or a function's name" |
| OS2171 | a structured task (or a Scope's own lambda) changes a variable it borrows | "count may be read by other threads at the same time" |
| OS2172 | a structured task uses a value that is not Shareable (a raw pointer, a plain class object) | "the lambda given to thread.Gather uses c, which threads would read at the same time" |
| OS2173 | a task started with `Start` uses a variable of the Scope's own lambda (or `s`) | "a task started with Start uses mine, a variable of the Scope's own lambda" |
| OS2174 | a task that can fail started inside a `try` block, or a Scope with two error types | "a task that can fail (Bad) is started only in the Scope's own lambda" |
| OS2175 | a `Gather` result that cannot come back from a thread (a `string_view`) | "each task's result comes back from its thread to the caller of thread.Gather" |

(The real messages put names in backticks; they are left out here.)

Related codes: OS2095 (the spawned function throws), OS2097 and OS2098 (shareable class fields), OS2060 (a module
variable holding a class reference in a program with threads). The full first line of each refusal is in the
repository's `okayscript/native/tests/bad/thread_*.err` and `class_*.err` files.

```okayscript error=OS2080
module main

function Work() {
}

function main() {
    var h = spawn Work()
}
```

```text
main.okay:7:19: error OS2080: `spawn` needs `import okay.thread` (its Handle is the value of a spawn)
        var h = spawn Work()
                      ^
```

```okayscript error=OS2086
module main
import okay.sync

sync.Atomic<double> level

function main() {
}
```

```text
main.okay:4:1: error OS2086: Atomic<double>: an Atomic holds a whole number, bool, char, plain enum or raw pointer of 1, 2, 4 or 8 bytes (use a Mutex for anything else)
    sync.Atomic<double> level
    ^
```

## Threads in objects for C and C++

Status: **Implemented** (2026-12-07, design note 96) on linux-x64 and windows-x64 objects; linux-arm64 objects are built
but not run here (unverified). An object built with `--emit obj` (or `--shared-runtime`, `--emit runtime`) may use
`spawn`, `thread.Gather`/`Each`/`Scope`, `okay.sync`, `threadlocal` variables, `okay.async` and `okay.net`, and its
`export "C"` functions may be called from several of the C or C++ program's own threads at once.

```cpp
// C++: call into OkayScript from four std::threads; the OkayScript code starts threads of its own too
extern "C" long long os_spawn(long long n, long long parts);
std::thread t[4];
for (auto& x : t) x = std::thread([] { os_spawn(1000, 4); });
for (auto& x : t) x.join();
```

What is different from an executable:

- **The C library owns the threads.** In an executable OkayScript sets the thread pointer itself; in an object the C or
  C++ program's C library already does. So on Linux `spawn` starts the thread with the C library's `pthread_create`
  (the program's C library, nothing new is linked), and on Windows with `CreateThread` as in programs. The thread's
  stack is the C library's (8 MiB on Linux, the program's default on Windows).
- **`threadlocal` variables are the platform's thread-local data**: each one is an ELF `.tdata` item (Linux) or a COFF
  `.tls$` item (Windows) that the C library or Windows loader copies for every thread, the C++ program's threads too.
  Each such thread starts with the variable's starting value.
- **The heap is locked from the start**: the C++ program may call in from any thread, whether or not the object starts
  threads itself. This costs one compare-exchange per allocation and per free in objects only; executables are as before.
- **`thread.Current()`** is 0 on a thread the C or C++ program started (and on its main thread), and 1, 2, ... on threads
  `spawn` started.
- A panic on any thread prints its message (and calls the `--panic-hook` hook) and ends the process, as in programs.
- `okay.async`'s worker, timer and reactor threads start the first time they are needed and run until the process ends.
  An object in a shared library that is unloaded while they run is not supported.

## How it works and what it costs

- **Starting a thread.** Linux: a 1 MiB stack from `mmap` with a 1 MiB no-access guard below it, then the `clone`
  system call. Windows: `CreateThread` (Windows gives the stack and guard page). No C library and no pthreads.
- **Thread-local storage.** Each thread has one block that holds its `threadlocal` variables, reached through the
  thread pointer (`fs` on x86-64 Linux, `TPIDR_EL0` on ARM64, a TLS slot on Windows).
- **Atomics** are single instructions (`lock xadd`, `lock cmpxchg`, `xchg`, `mfence` on x86-64; `LDAR`, `STLR`,
  `LDAXR`/`STLXR` loops and `DMB ISH` on ARM64).
- **The heap** takes a spin lock once a program has started a thread. **A program that starts no thread pays nothing**:
  the compiler knows the whole program and removes the locking code (design note 30.4 measured the same instruction
  counts as before threads existed).
- **Tests.** 16 thread programs were run 1,000 times each on linux-x64, on windows-x64 with Linux stand-ins of the
  Windows calls (real threads), and on linux-arm64 in the project's simulator with 1,000 different interleavings: 0
  failures (design note 30.5). The simulator interleaves threads but does not model the reordering of a weakly ordered
  ARM machine, so the ARM64 barriers are checked against the Arm manual, not on hardware here. Real Windows and real
  ARM64 runs are done by the `okaycodegen-run` workflow.

## async and await

**Status: Implemented** (design note 73, `docs/scripting/okayscript_systems_design.md`) on linux-x64, linux-arm64 and
windows-x64 executables. Our own design, written from compiler texts on stackless coroutines and work queues, not from
another compiler or runtime. Async code can also wait on sockets, files and other programs without holding a thread
([Waiting on sockets, files and programs](#waiting-on-sockets-files-and-programs)).

- `async function F(..) -> T` is a function whose call does not run it at once: the call gives a **task**,
  `async.Task<T>` (or `async.TaskThrows<T, E>` when F `throws E`), and F's body runs on one of `okay.async`'s worker
  threads. A program that uses `async` imports `okay.async` (OS2200).
- `await t` waits for the task `t` and gives its result. It only works inside an `async function` (OS2202), and only as
  a whole statement, a variable's value, the value of `=`, or a `return` (OS2203). While it waits, the worker thread
  runs other tasks: a task that waits holds no thread.
- Outside an async function, `t.Wait()` blocks the calling thread until the task ends and gives its result; `t.Done()`
  tells whether it has ended. A task dropped without being awaited is waited for at the end of its variable's life, as
  a thread's handle is.
- Errors work as for calls (design note 35): `try await t` passes the task's error on, `await t catch v` gives `v`
  instead. Dropping a task whose function throws, without awaiting it, is refused (OS2209).
- A task runs on another thread, so what goes in and comes out follows the thread rules: parameters are values
  (`own` for those that need cleanup) and must be Transferable, and so must the result (OS2205, OS2206). An async
  function is a root of the [race walk](#data-races-on-module-variables).
- `async.Delay(ms)` is a task that ends after `ms` milliseconds; `await async.Delay(ms)` waits without holding a thread.

```okayscript run
import okay.async

async function Square(long x) -> long {
    return x * x
}

async function SumSquares(long n) -> long {
    long total = 0
    for (long i = 1; i <= n; i++) {
        long s = await Square(i)
        total += s
    }
    return total
}

var t = SumSquares(10)
print(t.Wait())
```

```output
385
```

Many tasks at once, and errors:

```okayscript run
import okay.async

enum LoadError {
    Missing(long id),
}

async function Load(long id) -> long throws LoadError {
    if (id < 0) {
        throw LoadError.Missing(id)
    }
    await async.Delay(1)
    return id * 10
}

async function Total(long count) -> long throws LoadError {
    List<async.TaskThrows<long, LoadError>> tasks = List<async.TaskThrows<long, LoadError>>()
    for (long i = 1; i <= count; i++) {
        tasks.Push(Load(i))
    }
    long total = 0
    while (tasks.Length() > 0) {
        var t = tasks.Pop()
        long v = try await t
        total += v
    }
    return total
}

async function Safe(long id) -> long {
    long v = await Load(id) catch -1
    return v
}

var all = Total(100)
print(all.Wait() catch -2)
var bad = Safe(-5)
print(bad.Wait())
```

```output
50500
-1
```

What the compiler refuses:

```okayscript error=OS2202
import okay.async

async function Five() -> long {
    return 5
}

function Plain() -> long {
    long v = await Five()
    return v
}

print(Plain())
```

```text
main.okay:8:14: error OS2202: `await` is only inside an `async function` (elsewhere `t.Wait()` waits for a task, and this thread sleeps meanwhile)
```

| Code | Refused |
|---|---|
| OS2200 | `async function` without `import okay.async` |
| OS2201 | `async` on `main`, a method, or a C function |
| OS2202 | `await` outside an async function |
| OS2203 | `await` inside a larger expression or a condition (write `var v = await t` first) |
| OS2204 | `await` of something that is not a task |
| OS2205 | a `ref`, borrowed or view parameter, or a `ref` result, on an async function |
| OS2206 | a parameter or result that may not go to another thread (not Transferable) |
| OS2207 | an async function used as a function value, or with `spawn` |
| OS2208 | `try` on the call of an async function (the error comes with `try await`) |
| OS2209 | a task of a throwing async function dropped without being awaited |

**How it works.** The compiler turns an async function into a resume function and a heap block (design note 73):
the block holds a 64-byte header (state number, done and failed flags, a lock word, the waiting task, the queue link),
the result, the error, the parameters and every local variable. Each `await` is a numbered stop: the values that are
still needed after it are saved in the block, the function returns, and when the awaited task ends the waiting task is
queued again and the resume function jumps back to the stop with those values restored. `okay.async` runs the queue on
a pool of worker threads (one per CPU, at least 2 and at most 64), started the first time a task is; a worker blocked
in `Wait()` or by a dropped task makes the pool one larger so the others go on. Timers are kept by one timer thread.
No C library and no OS thread per task.

**Limits.** An async method (OS2201) and `await` inside an expression (OS2203) are not done. The timer thread looks
every millisecond, so a delay ends up to about 1 ms late. The worker threads run until the program ends. A task that
blocks a worker in another way (a `Mutex`, a `Channel` read, a plain `fs.ReadAll`) holds that worker until it returns:
use the async calls below, or `await async.Offload()` first.

### Waiting on sockets, files and programs

**Status: Implemented** 2026-12-06 (design note 73.7) on linux-x64, linux-arm64 and windows-x64 (tested in our
simulator and with stand-ins of the Windows calls; not yet on a real Windows PC or ARM64 machine).

- **Sockets** (`okay.net`): `s.ReadAsync(max)` gives up to `max` bytes as a `string` (`""` when the other end has
  closed), `s.WriteAsync(data)` writes all of it, `listener.AcceptAsync()` gives the next connection and
  `net.ConnectAsync(address)` a new one. Each gives a task (`TaskThrows<.., NetError>`); `try await` it. A task that
  waits for a socket is parked with **one reactor thread** that waits on a `net.Poller` for all such sockets of the
  program (epoll on Linux, `WSAPoll` on Windows) and puts the task back on the run queue when its socket is ready: a
  thousand waiting connections cost no threads of their own. Blocking `Read`, `Write` and `Accept` still work on the
  same socket afterwards.
- **Files** (`okay.async`): `async.ReadFile(path)`, `async.WriteFile(path, data)` and `async.AppendFile(path, data)`.
  Linux's epoll cannot watch ordinary files, so these run on okay.async's **blocking pool** (threads apart from the
  workers, up to 64): the waiting task holds a pool thread, and the workers go on with other tasks.
- **Your own blocking code**: `await async.Offload()` moves the rest of an async function onto the blocking pool until
  its next `await` (which brings it back to the workers) or its end.
- **Programs** (`okay.process`): `process.Start(program, args, process.kInput | process.kOutput)` starts a program
  without waiting; `p.Write`, `p.CloseInput()`, `p.Read`, `p.ReadError`, `p.Wait()`, `p.WaitTimeout(ms, ref code)`,
  `p.Kill()` (exit code 137 on every system), and the tasks `p.WaitAsync()`, `p.ReadAsync(max)`,
  `p.ReadErrorAsync(max)`, `p.WriteAsync(data)` (on the blocking pool).

An echo server and its clients in one program (each connection a task of its own):

```okayscript run
import okay.async
import okay.net

async function Serve(own net.TcpStream s) -> long throws net.NetError {
    long bytes = 0
    while (true) {
        string got = try await s.ReadAsync(256)
        if (got.Length() == 0) {
            return bytes
        }
        bytes += got.Length() as long
        try await s.WriteAsync(got.AsStr())
    }
    return bytes
}

async function Server(own net.TcpListener l, long clients) -> long throws net.NetError {
    List<async.TaskThrows<long, net.NetError>> served = List<async.TaskThrows<long, net.NetError>>()
    for (long i = 0; i < clients; i++) {
        net.TcpStream s = try await l.AcceptAsync()
        served.Push(Serve(s))
    }
    long total = 0
    while (served.Length() > 0) {
        var t = served.Pop()
        long n = try await t
        total += n
    }
    return total
}

async function Ask(net.Address at, own string text) -> string throws net.NetError {
    net.TcpStream c = try await net.ConnectAsync(at)
    try await c.WriteAsync(text.AsStr())
    string back = try await c.ReadAsync(256)
    return back
}

try {
    net.TcpListener l = try net.Listen(net.Loopback4(0))
    net.Address at = try l.LocalAddress()
    var server = Server(l, 2)
    var a = Ask(at, string("hello"))
    var b = Ask(at, string("async world"))
    print(try a.Wait())
    print(try b.Wait())
} catch (net.NetError e) {
    print(net.ErrorText(e))
}
```

```output
hello
async world
```

(The server task ends when both clients have closed; the program does not wait for it here. A complete server that
stops on request is the shipped example `examples/okayscript_async/async_echo_server.okay`.)

Files and a program from tasks:

```okayscript run
import okay.async
import okay.os
import okay.process

async function Copy() -> long throws os.IoError {
    try await async.WriteFile("async_wiki.txt", "line one\n")
    try await async.AppendFile("async_wiki.txt", "line two\n")
    string text = try await async.ReadFile("async_wiki.txt")
    return text.Length() as long
}

async function Blocking() -> long {
    await async.Offload()   // from here on a pool thread
    os.SleepMs(5)           // blocks it, not a worker
    return 5
}

var c = Copy()
print(c.Wait() catch -1)
var b = Blocking()
print(b.Wait())
try {
    List<string> args = List<string>()
    args.Push(string("-c"))
    args.Push(string("echo from a child"))
    process.Process p = try process.Start("sh", args, process.kOutput)
    var out = p.ReadAsync(100)
    print((try out.Wait()).AsStr().Trim())
    var code = p.WaitAsync()
    print(try code.Wait())
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
18
5
from a child
0
```

**Limits.** No I/O completion ports (Windows) or io_uring (Linux) yet: files and programs hold a pool thread while
they wait. The async socket calls have no time limit of their own (the socket's `SetTimeout` is for the blocking
calls), there are no UDP async calls, and a parked task cannot be cancelled. On Windows before Windows 10 version 2004,
`WSAPoll` does not report a refused connection, so `ConnectAsync` would keep waiting there. No TLS (encrypted
connections): encryption stays with libsodium.

### async and await in the script VM

The script VM (`okayscript script file.okay`, and the engine's scripts) has the same words, run by a scheduler of its
own on the script's thread: a queue of ready tasks, each run until it ends or stops at an `await` of a task that has
not ended. A call of an `async function` gives a task; `await t` inside an async function waits for it without holding
up the others; at the top level, `t.Wait()` runs the tasks until `t` ends (an engine script may also write `await t`
there; `okayscript script` refuses it, OS2202, as natively since 2026-12-12, design note 238). `delay(ms)` is a
task that ends after `ms` milliseconds; `t.done()` tells whether `t` has ended; `x is task` tests for a task. An error
thrown in a task is thrown again by `await` (so `try`/`catch` around it works); one that nobody awaits stops the
program when its tasks are run, so it is never lost. A task that is never awaited still runs: the tasks go on when the
top level ends, and the `okayscript` command waits for every task and delay before it exits.

Since 2026-12-12 (design note 233) `okayscript script` also has `import okay.async` with `async.Delay(ms)` and
`async.Offload()` (a task that ends at once: a script has one thread, so there is no pool to move to), `t.Wait()` and
`t.Done()` as natively, and `await F(x) catch v` gives v when the awaited task fails. Since design note 239 a task may
call `t.Wait()` (it runs the other tasks until t ends), and `import okay.sync` gives `sync.Atomic<T>`, `sync.Order` and
`sync.Fence` with the native answers (a script has one thread, so the orders change nothing else). Not in scripts:
okay.async's file tasks (ReadFile, WriteFile, AppendFile) and okay.sync's Mutex, Channel and the kinds that wait.

```okayscript vm
async function Step(name, n) {
    for (var i = 0; i < n; i++) {
        print(name + " " + i)
        await delay(0)
    }
    return name
}
async function Fails() {
    await delay(1)
    throw "could not load"
}
var a = Step("a", 2)
var b = Step("b", 2)
print(a.Wait() + b.Wait())
try {
    Fails().Wait()
} catch (e) {
    print("caught: " + e)
}
```

```output
a 0
b 0
a 1
b 1
ab
caught: could not load
```

In the VM, `await` may stand anywhere in an expression (`total += await Square(i)`), but not in a plain function or a
lambda (a syntax error), and an async function cannot `yield`. A host that keeps a script running calls
`Interpreter::RunTasks(false)` once a frame to move its tasks on.

### Tasks in engine scripts

The engine runs a script's tasks once a frame: after `on_update` (and the timers and coroutines), before
`on_late_update`. There `delay(ms)` counts **game time**: it stops while the game is paused and follows the time
scale. A task's error that nobody awaits shows in the Console as `OkayScript task: line N: message`, with the object
and the script file. When Play stops, the scene unloads or the script is reloaded, its tasks end. A top-level `await`
or `wait()` of a delay is refused in the engine (it would stop the game): await inside an async function instead.
This script, on a cube, hops it one unit to the right every second and raises an event each time it lands (the
shipped example `examples/okayscript_async/hopper.okayscene`):

```text
event Landed
var hops = 0

function OnLanded(n) { print("landed: hop " + n) }

async function Hop() {
    while (true) {
        await delay(1000)
        Okay.Transform.move_by(vec3(1, 0, 0))
        hops += 1
        emit Landed(hops)
    }
}

function on_start() {
    Landed += OnLanded
    Hop()
}
```

(It is a `text` block because `okayscript script` has no scene: `Okay.Transform` exists only in the engine. The
engine test `test_scripting_examples` plays the shipped scene.)

## Not done yet

- `spawn` of a method or of a function value kept in a variable (design note 30.7).
- A structured task that changes its own part of a borrowed List or slice (each task its range): today results go
  through `Gather`, an `Atomic` or a `Mutex`.
- `async` tasks reusing the `Scope` shape (owner default 11 of the expressiveness plan); async methods; `await` inside
  a larger expression in compiled code; I/O completion ports and io_uring (async files and programs use a blocking
  pool), timeouts and UDP for the async socket calls.
- Starting a structured task costs a new OS thread each time (a stack from `mmap`); `thread.Pool` reuses its workers,
  but `Scope` does not use a pool.
- A `Mutex` or `RwLock` passed to a function as a plain parameter is copied (the function locks its own copy): use a
  module variable, a `Shared`, or the lock from a lambda of `Gather`, `Each`, `Scope` or a Pool.
- Thread-local variables that need cleanup.
- In objects: stopping okay.async's threads (they run until the process ends); a shared library loaded with `dlopen`
  that uses `threadlocal` relies on the C library's spare static TLS room (initial-exec model, design note 96); real
  ARM64 and Windows runs of the object tests.
- `sync.Select` sending cases (a case that sends when there is room) and taking ready cases in turn (today the first
  written wins).
- A message when a thread runs off its stack.
- A heap lock that sleeps (it spins; with more threads than cores a waiting thread waits out the holder's time slice).
- A Guard and a Mutex in a struct field: the checker ties a Guard to the variable its Mutex is in, so replacing another
  Mutex field of the same variable while the Guard lives is refused too (safe, but stricter than needed).

## Sources

- Design: `docs/scripting/okayscript_systems_design.md` section 5 (concurrency and async plan), 11 (stage 14), 30
  (threads as built), 38 (shareable classes), 71 (structured threads), 73 (async, await and events as built), 74 (script tasks in the engine, once a frame).
- Standard library: `okayscript/okay/thread.okay`, `okayscript/okay/sync.okay`, `okayscript/okay/async.okay`.
- Compiler: `okayscript/native/src/Check.cpp` (`spawn`, Transferable/Shareable, the race walk, OS2080 to OS2088),
  `okayscript/native/src/ModuleParser.cpp` (`async`, `await`), `okayscript/native/src/Lower.cpp` (thread entry,
  thread pointer, the async state machine). Script VM: `okayscript/include/okayscript/detail/Eval.ipp` (the scheduler),
  `okayscript/include/okayscript/detail/Vm.ipp` (Op::Await).
- Tests: `okayscript/native/tests/run/thread_*.okay`, `class_threads.okay`, `class_shared_weak.okay`,
  `tests/panic/thread_panic.okay`, `tests/panic/thread_gather_panic.okay`, `tests/bad/thread_*.okay`, `tests/thread_stress.sh` (the 1,000-run test);
  `tests/run/async_*.okay`, `tests/bad/async_*.okay`; VM: `tests/okayscript_cli/async_*.okay`,
  `okayscript/tests/test_language.cpp`.
