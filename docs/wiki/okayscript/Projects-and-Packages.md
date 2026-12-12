# Projects and Packages

A **project** is a folder with an `okayscript.toml` file. Inside a project, `okayscript build`, `run`, `check`, `test`,
`bench` and `doc` need no file name: they work on the whole project. A **package** is a library project that other
projects use as a dependency. This page covers `okayscript new` (project templates), the project file, the project
commands, `okayscript bench` (benchmarks), the package commands (`add`, `fetch`, `pack`, `publish`), the lock file, and
`okayscript repl` (the interactive prompt). Every output shown was copied from a run of the compiler built from this
repository on 2026-12-12.

Status of each part (the full list with the reasons is in the repository's `docs/design/okayscript_workflow.md`):

| Part | Status |
|---|---|
| `okayscript new` with the templates `cli`, `library`, `server`, `game-server`, `website`, `embedded` | **Implemented** (Linux x86-64 tested; Windows unverified) |
| Templates `webapp`, `desktop`, `mobile`, `game`, `system` | **Planned**: each waits on a capability (below) |
| The project file and the project commands | **Implemented** (Linux x86-64 tested; Windows unverified) |
| `okayscript bench` and `okay.bench` | **Implemented** (Linux x86-64 tested; Windows unverified) |
| Dependencies by path, by archive and from a folder registry; versions; `okayscript.lock` with SHA-256 | **Implemented** (Linux x86-64 tested; Windows unverified). SHA-256 comes from libsodium, loaded while the command runs; without libsodium the lock falls back to CRC-32, which is not a security check |
| A hosted registry | **Planned**: our own storage (never GitHub); waits on the owner's go-ahead |
| `okayscript repl` | **Experimental**: on the script VM, not the native compiler |

**Contents**

- [A first project](#a-first-project)
- [okayscript new: the templates](#okayscript-new-the-templates)
- [The project file: okayscript.toml](#the-project-file-okayscripttoml)
- [Commands in a project](#commands-in-a-project)
- [Workspaces: several projects in one tree](#workspaces-several-projects-in-one-tree)
- [Where imports are found in a project](#where-imports-are-found-in-a-project)
- [Libraries outside the program's folder](#libraries-outside-the-programs-folder-okayscript_path-and-library_paths)
- [okayscript bench: benchmarks](#okayscript-bench-benchmarks)
- [Packages: add, fetch and the lock file](#packages-add-fetch-and-the-lock-file)
- [Versions and requirements](#versions-and-requirements)
- [okayscript pack and publish: registries](#okayscript-pack-and-publish-registries)
- [okayscript repl](#okayscript-repl)
- [Exit codes](#exit-codes)
- [Not done yet](#not-done-yet)

## A first project

```text
$ okayscript new cli hello
made hello (cli, 5 files)
$ cd hello
$ okayscript run Ada
Hello, Ada!
$ okayscript test
tests/greeting_test.okay
  pass  SaysHello
1 test: 1 passed, 0 failed
$ okayscript build
built build/hello
$ ./build/hello
Hello, world!
```

The folder it made:

```text
hello/
  okayscript.toml          the project file
  src/main.okay            the program (project.main)
  src/greeting.okay        a module the program imports (`import greeting`)
  tests/greeting_test.okay a test of it
  .gitignore               build/ and .okayscript/ (what the commands write)
```

## okayscript new: the templates

```text
okayscript new <template> <name> [--path <folder>]
okayscript new --list
```

Makes the folder `<name>` (or `--path`) with the template's files, the name put in. A name is a lower-case letter, then
lower-case letters, digits and `_`, because it is also a module name; `okay` and `engine` are taken by the standard
library and the engine. A folder that exists and is not empty is refused.

Every template builds and its tests pass today (the repository's `tests/project/run_project.sh` makes each one, runs
its tests, builds it and runs it):

| Template | What it makes | `okayscript run` |
|---|---|---|
| `cli` | a command-line tool: a program with arguments, a module, a test | runs it with the arguments given |
| `library` | a library others add as a package: modules, tests, a benchmark | refused (a library has no program); `build` makes an object file |
| `server` | a TCP server (okay.net): one request line in, one reply line out; the protocol is a module with its own tests | listens on 127.0.0.1:7070 (`-- <port> [--count n] [--public]`) |
| `game-server` | a dedicated game server: a 20-ticks-a-second loop over UDP; players join, move and leave; every tick each player gets the state | listens on 127.0.0.1:7777 (`-- <port> [--ticks n] [--public]`) |
| `website` | a static website: the program writes HTML pages (text escaped by a tested module) into `public/` | writes `public/index.html`, `about.html`, `style.css` |
| `embedded` | code for a device with no operating system (`--freestanding`, entry `Start`): the logic is a module tested on this machine | refused (there is no operating system to run it on); `build` makes a freestanding ELF |

The servers listen only on this machine (127.0.0.1) unless `--public` is given: a safe default.

The application types that have no template yet, and what each waits on:

| Template | Waits on |
|---|---|
| `webapp` | an HTTP server library and a development server for OkayScript |
| `desktop` | a desktop UI library for OkayScript programs |
| `mobile` | Android and iOS packaging of OkayScript programs |
| `game` | 2D/3D rendering, audio and input for standalone OkayScript programs (games made in OkayEngine use the editor) |
| `system` | boot code and linker scripts for kernels; device code works today with `embedded` |

Asking for one says so:

```text
$ okayscript new desktop notes
okayscript: no `desktop` template yet: it waits on a desktop UI library for OkayScript programs
```

## The project file: okayscript.toml

A TOML file (read by [okay.toml](Standard-Library-Reference#okaytoml)'s reader). Unknown tables and keys are refused,
so a misspelt key is found at once.

```text
[project]
name = "shapes"            # required: a lower-case letter, then lower-case letters, digits and _
version = "0.1.0"          # MAJOR.MINOR.PATCH (default 0.1.0)
kind = "cli"               # cli, library, server, game-server, website, embedded (a package must be "library")
main = "src/main.okay"     # the program; none for a library
description = "..."

[build]                    # the defaults of build and run; options on the command line win
release = false            # --release
target = "linux-x64"       # --target (linux-x64, linux-arm64, windows-x64)
output = "build/shapes"    # -o (default build/<name>, .exe for windows-x64, .o for a library)
freestanding = false       # --freestanding (no operating system)
entry = "Start"            # --entry, with freestanding
library_paths = ["../shared/lib"]   # more folders searched for imports (relative to this file)

[registry]
folder = "../registry"     # where version requirements are looked up (else OKAYSCRIPT_REGISTRY)

[dependencies]
geometry = "^0.1"                           # from the registry
mathx = { path = "../mathx" }               # a library project folder
blob = { archive = "vendor/blob-1.0.0.tar" }  # a package archive
```

## Commands in a project

The project is the nearest folder, from the current one upward, that has an `okayscript.toml`.

| Command | In a project, with no file named |
|---|---|
| `okayscript build` | builds `project.main` to `build/<name>` with `[build]`'s options; a library: `src/<name>.okay` as an object, `build/<name>.o` |
| `okayscript run [args...]` | builds and runs `project.main`; the words after it are the program's arguments (`--` before one that starts with `-`) |
| `okayscript check` | checks `project.main` (a library: its main module) |
| `okayscript test` | the tests in `src/` and `tests/` ([okayscript test](Compiler-Commands-and-Options#okayscript-test)) |
| `okayscript bench` | the benchmarks in `src/` and `bench/` (below) |
| `okayscript doc` | reference pages of `src/` into `build/doc/` ([okayscript doc](Compiler-Commands-and-Options#okayscript-doc)) |

Before each one, the dependencies are resolved (and unpacked when they are archives), as `okayscript fetch` does. With a
file named (`okayscript run tools/x.okay`), the file is used, and its imports still see the project's packages.

## Workspaces: several projects in one tree

**Status: Implemented** 2026-12-12 (Linux x86-64 tested; Windows unverified).

A workspace is a folder whose `okayscript.toml` lists member projects instead of being one itself, for example a game
whose server, tools and shared library live side by side:

```text
[workspace]
members = ["server/lib", "server/app", "tools"]   # folders, each with its own okayscript.toml

[registry]                                        # optional: the registry every member uses (a member's own wins)
folder = "../registry"
```

At the workspace's folder, `okayscript build`, `check`, `test`, `bench`, `doc` and `fetch` run in each member, in the
listed order; every member runs, the output says which member is which (`== server/lib`), and the exit code is the
first failure's. `run`, `add` and `remove` belong to one member and are refused at the root. Inside a member, the
workspace's library members are imported by their names (`import warlib`) without a dependency line; a dependency of the
same name in the member's own file wins. A `[workspace]` file has only `[workspace]` and `[registry]`.

```text
$ okayscript test
== server/lib
...
2 tests: 2 passed, 0 failed
== server/app
...
3 tests: 3 passed, 0 failed
== tools
...
1 test: 1 passed, 0 failed
workspace: 3 members, 0 failed
```

## Where imports are found in a project

`import a.b` is looked for (each step only if the one before found nothing):

1. beside the importing file, then beside the program (as outside a project);
2. in the project's `src/` folder: a test in `tests/` imports `greeting` (`src/greeting.okay`) by its plain name; then in
   each folder of `[build] library_paths`, then in each folder of `OKAYSCRIPT_PATH` (below);
3. when `a` is a package (a dependency, or the project itself): `a` is `<package>/src/a.okay` and `a.b.c` is
   `<package>/src/b/c.okay`. A library's main module is `src/<name>.okay` (`module geometry`), and its other modules say
   `module geometry.stats` in `src/stats.okay`;
4. the standard library (`okay.*`).

### Libraries outside the program's folder: OKAYSCRIPT_PATH and library_paths

**Status: Implemented** 2026-12-12 (Linux x86-64 tested, native and script VM; Windows unverified).

A program can use modules from a folder that is not its own, for example a game whose `server/` and `tools/` programs
share `server/lib/`. Three ways, from the most to the least formal:

- make the folder a library project and add it as a dependency (`okayscript add lib --path ../server/lib`): its modules
  are then `import lib` and `import lib.x`;
- list the folder in the project file, `[build] library_paths = ["server/lib"]`: its files are found by their plain
  names (`import mathy` is `server/lib/mathy.okay`);
- without a project, the environment variable `OKAYSCRIPT_PATH`: folders separated by `:` (`;` on Windows). An entry
  `name=folder` makes `import name.x` (native) and `import "name/x.okay"` (script VM) mean `folder/x.okay`; a plain
  folder is searched for any import.

The script VM (`okayscript script`) reads `OKAYSCRIPT_PATH` too, for `import "file.okay" as name` when the file is not
beside the importing one. Inside a project, `okayscript script` sets it to the project's `src/`, its `library_paths` and
its dependencies' folders, so a game script finds the same shared files.

```text
$ OKAYSCRIPT_PATH=$PWD/shared/lib okayscript run game/server/main.okay
42
$ OKAYSCRIPT_PATH=vmlib=$PWD/shared/vmlib okayscript script game/server/tool2.okay
named!
```

## okayscript bench: benchmarks

```text
okayscript bench [file.okay | folder]... [--filter text] [--time ms] [--runs n] [--debug]
```

A benchmark is a function marked `@bench` (an attribute of okay.bench) with no parameters and no result, in a module
file that imports `okay.bench`. `bench.Keep(x)` (a `long`) and `bench.KeepDouble(x)` use a result, so the optimizer
cannot remove the work that made it.

```okayscript obj
module sum_bench
import okay.bench

@bench
function SumToAThousand() {
    long s = 0
    for i in 0..1000 {
        s += i
    }
    bench.Keep(s)
}
```

How it measures: each file is built once, as a release build (`--debug` measures the debug build). Each benchmark then
runs in its own process: once, to see how long one call takes; then with more calls until a run lasts a tenth of
`--time` (200 ms by default); then `--runs` times (5 by default) with enough calls to fill `--time`. It reports the
median time per call, the number of calls per run and the fastest run. A benchmark that panics fails, and the others
still run.

```text
$ okayscript bench --runs 3
bench/sum_bench.okay
  bench  SumOfAThousand  4.45 us per call  (median of 3 runs of 45027 calls; fastest 4.44 us)
1 benchmark: 1 ran, 0 failed
```

The time includes the loop that calls the function (one compare and one add per call). Times are wall-clock times on a
shared machine: compare them on the same machine, close together.

## Packages: add, fetch and the lock file

```text
okayscript add <name> --path <folder> | --archive <file.tar> | --version <requirement>
okayscript remove <name>
okayscript fetch [--update]
```

`add` writes the dependency into `[dependencies]` (replacing the line when the dependency is there), then fetches. When
the dependency cannot be used (no such folder, no version that fits, not a library), `okayscript.toml` is left as it
was. A dependency must be a library (`kind = "library"`), and the name it is added under must be its `project.name`.
`remove` takes the dependency's line out and writes the lock again without it.

`fetch` resolves every dependency and the dependencies of those, unpacks archives into `.okayscript/packages/
<name>-<version>/`, and writes `okayscript.lock`:

```text
$ okayscript add geometry --version "^0.1"
added geometry = "^0.1"
$ cat okayscript.lock
# Written by `okayscript fetch`; keep it with the project so every build gets the same packages.
# sha256 (libsodium) is each archive's checksum; crc32, written only where libsodium was missing,
# catches an archive that changed by accident and is not a security check.
version = 1

[[package]]
name = "geometry"
version = "0.1.0"
source = "registry:../registry"
size = 4096
sha256 = "63c4cd4e53a4add3d14ac7a126115749b7d32b364704708f0775c5bf2a71c569"
$ okayscript fetch
shapes 0.1.0
  geometry 0.1.0  registry:../registry
```

Keep `okayscript.lock` with the project. While a locked version still meets the requirement it is used again, even
when the registry has a newer one; `okayscript fetch --update` picks the newest allowed versions. An archive whose size
or SHA-256 is not what the lock recorded is refused:

```text
okayscript: package geometry 0.2.0 is not the archive okayscript.lock recorded (... changed: size 4097, sha256 ...;
locked size 4096, sha256 ...)
```

The SHA-256 comes from libsodium (the vetted library the engine uses too), loaded while the command runs, the way
[okay.crypto](Standard-Library-Reference) loads it; OkayScript has no cryptography of its own. Where libsodium is not
installed (Linux: `libsodium.so.26` or `.so.23`; Windows: `libsodium.dll` beside the program or on `PATH`), the lock
records CRC-32 instead and the command warns: CRC-32 catches an archive that changed by accident, but **not** one changed
on purpose. A lock that records a SHA-256 is never checked with anything weaker: without libsodium such a project's
command stops and says to install it. A lock written with CRC-32 is checked with CRC-32 and gets SHA-256 the next time it
is written with libsodium present. Packages are not signed yet, so use registries and archives you trust.

A package that comes from a registry or an archive may only depend on registry packages (a path in it would mean
nothing on another machine). The same package asked for by path in one place and from the registry in another is
refused. Paths in the lock file are written relative to the project, so the lock means the same on another machine.

## Versions and requirements

A version is `MAJOR.MINOR.PATCH`, optionally with pre-release identifiers and build metadata
([Semantic Versioning 2.0.0](https://semver.org)): `1.0.0`, `1.0.0-beta.2`, `1.0.0+build.7`. Versions are ordered by
their numbers; a pre-release comes before its release (`1.0.0-beta.11` < `1.0.0`); pre-releases are ordered identifier by
identifier, numbers by value (`beta.2` < `beta.11`) and below words; build metadata does not count. A requirement is one
or more comparisons separated by commas, all of which must hold:

| Requirement | Allows |
|---|---|
| `^1.2.3` or `1.2.3` | `>=1.2.3, <2.0.0` (on `0.x`: `^0.2.3` is `<0.3.0`, `^0.0.3` is `<0.0.4`) |
| `^1.2` | `>=1.2.0, <2.0.0` |
| `~1.2.3` | `>=1.2.3, <1.3.0` |
| `=1.2.3` | exactly 1.2.3 |
| `>=1.0, <2.0` | both comparisons (also `>`, `<=`) |
| `*` | any version |
| `>=1.0.0-beta.1` | 1.0.0-beta.1 and later, pre-releases of 1.0.0 included |

A pre-release is only picked by a requirement that names a pre-release of the same `MAJOR.MINOR.PATCH`: `^0.2` never
picks `0.3.0-beta.1`, and `>=1.0.0-beta.1` picks `1.0.0-beta.2` but not `1.1.0-alpha`. So publishing a beta never
changes what other projects get, until they ask for it.

When several projects in the tree ask for the same package, one version is picked that meets every requirement (the
newest such); when there is none, the message lists every requirement and who asked:

```text
okayscript: no version of package p_library in the registry ../reg meets ^0.2 (p_mid), =0.1.0 (app); it has 0.1.0, 0.2.0
```

## okayscript pack and publish: registries

```text
okayscript pack [-o <file.tar>]
okayscript publish [--registry <folder>] [--dry-run]
```

`pack` writes a library's package archive, `build/<name>-<version>.tar`: `okayscript.toml`, everything in `src/`, and
the `README*` and `LICENSE*` files at the top. It is a POSIX ustar file (any tar program can list it) with no times or
owners in it, so the same files always give the same bytes. When an archive is unpacked, a file named outside its folder
(an absolute path or `..`) or an entry that is not a file or folder is refused.

`publish` packs the library and puts it in a registry folder as `<name>/<name>-<version>.tar`. A version already there is
never replaced (raise `project.version` instead). The registry is `--registry`, else `[registry] folder`, else the
`OKAYSCRIPT_REGISTRY` environment variable. A registry is a folder today: on this machine, or a shared folder.

```text
$ okayscript publish --registry ../registry
published geometry 0.1.0 to ../registry/geometry/geometry-0.1.0.tar
```

A hosted registry, on our own storage (never GitHub), is planned and waits on the owner's go-ahead.

## okayscript repl

```text
okayscript repl [--max-instructions N] [--max-memory N] [--max-depth N]
```

An interactive prompt on the script VM (the way `okayscript script` runs programs): each line runs as it is typed, and
an expression's value is printed (text in quotes). Variables, functions and imports stay until `:reset`. A line that
leaves a bracket `(`, `[` or `{` open continues on the next. A mistake prints its message and the prompt comes back.
`:help` lists the commands; `:quit` or the end of the input leaves; `exit(n)` leaves with exit code n.

```text
$ okayscript repl
OkayScript 0.2.0 (the script VM). :help for commands, :quit or end of input to leave.
> var x = 6 * 7
> x + 1
43
> function Twice(int n) -> int {
...     return n * 2
... }
> Twice(x)
84
> import okay.math
> math.Sqrt(16.0)
4.0
> nope
error: unknown name `nope`: nothing called that is declared here (declare it first, such as `var nope = 0`)
```

The prompts are written only when the input is a terminal, so `okayscript repl < file` prints only the values. The REPL
runs the script VM, not the native compiler: what differs between the two is on [Scripts and
Programs](Scripts-and-Programs#what-works-where).

## Exit codes

| Code | Meaning |
|---|---|
| 0 | done |
| 1 | `bench`: a benchmark failed; `test`: a test failed |
| 2 | a mistake in a project file, a lock file, an archive, or a dependency that cannot be resolved |
| 64 | usage: an unknown option or template, a bad name, `run` of a library or a freestanding project, no project found |
| 66 | a file named by the project cannot be read |
| 73 | a file or folder cannot be written; the folder for `new` is not empty; a version already published |

## Not done yet

- Signed packages (libsodium signatures, after a hosted registry).
- A hosted registry (waits on the owner's go-ahead), and with it `okayscript search`.
- The templates in the second table above.
- Running `okayscript bench` and the package commands on Windows (unverified).

## Sources

Written from the code and its tests: `okayscript/native/src/Project.hpp` and `Project.cpp` (projects, templates,
packages, the lock file, the archive), `okayscript/native/src/Test.cpp` (`test` and `bench`), `okayscript/okay/bench.okay`,
`okayscript/templates/` (the templates), `okayscript/cli/main.cpp` (`RunRepl`), `okayscript/native/src/Frontend.cpp` (the
import search), and `okayscript/native/tests/project/run_project.sh` (the checks every statement above is tested by).
