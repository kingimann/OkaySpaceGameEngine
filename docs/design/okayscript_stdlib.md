# OkayScript standard library: breadth audit and plan (owner's section 10)

Internal record. The owner's request (2026-12-12, `docs/design/okayscript_mandate.md` section 10): "Mathematics.
Collections. Strings and text processing. Regular expressions. Dates, times and time zones. File systems. Networking.
JSON, XML, CSV and other common formats. Compression. Archives. Cryptography using vetted implementations. Unicode.
Localization. Configuration. Error handling. Logging. Testing. Random number generation. Image manipulation. Audio
manipulation. PDF and document generation. Email protocols. Geographical calculations. Concurrency. Process management.
Avoid putting every specialized feature directly into the language core. Use a well-organized module system to prevent
naming conflicts, unnecessary dependencies and bloated executables."

Branch: `claude/okayscript-stdlib` (claim on #422, 2026-12-12). The per-feature detail stays in
[okayscript/LANGUAGE_COMPLETENESS.md](../../okayscript/LANGUAGE_COMPLETENESS.md) section "Standard library (L)"; the public
names are on the wiki page [Standard-Library-Reference](../wiki/okayscript/Standard-Library-Reference.md). This page is the
one status per section-10 capability and the order the gaps are filled in.

## How a status is given

The owner's five words (mandate section 17), applied strictly:

| Status | Meaning here |
|---|---|
| **Not implemented** | No module or function does it. |
| **Partially implemented** | Some of it works; named parts are missing. |
| **Implemented but untested** | Code exists and compiles, but no positive and negative test was seen to pass. |
| **Tested and functional** | Positive and negative tests pass on linux-x64, the ARM64 simulator and the Windows stand-ins (or the targets the capability claims). |
| **Production-ready** | Tested and functional, and also run on the real targets it claims (real Windows, real ARM64), fuzzed or checked against a reference where one exists, and used by a real program. |

"VM" is the script VM (`okayscript script`); its side of the library is being unified by `claude/okayscript-unify`.
New modules here are native; a module the VM does not have says so.

## Module organisation (the "no bloat" rule)

The library is already one file per module under `okayscript/okay/`, imported by name (`import okay.zip`). Only the
prelude (`core`, `mem`, `collections`, `text`, `hash`) is in every program; everything else is linked only when imported,
and functions nothing calls are left out of the executable (design note 115). New capabilities therefore go into new
modules, never into the prelude, and a module imports only what it uses (for example the CRC table is in
`okay.checksum`, not `okay.hash`, so that it is not in every program). Names are always qualified by the module
(`zip.Read`, `tar.Read`), so two modules cannot clash.

## Audit (2026-12-12, main f4053864f)

| Capability | Status | What exists | Gaps |
|---|---|---|---|
| Mathematics | Tested and functional | `okay.math`: exact basics (0 ulp vs `<cmath>`), transcendentals within 1 ulp (Log10 2), Payne-Hanek reduction, `Expm1`...`Erf`, checked and saturating integers, float bits (L-44..L-49) | (L-50: `okay.bigint` and `okay.decimal` came with #1754; Karatsuba, PowMod, Sqrt, ToDouble and bases 2-36 added to it 2026-12-12); speed: some functions still 2-6x the C library (2026-12-12: the float Sinh, Cosh, Tanh, Asinh, Acosh, Atanh now compute in plain double instead of double-double, 1.5-4.5x faster, accuracy unchanged on 1,000,000 inputs each; Atanh float now faster than the C library; the float logarithm and Log1p now use the double logarithm's tables, no division: Log1p 2.5x, the others up to 1.2x, see the speed log); VM is float32 in the engine |
| Collections | Tested and functional | List, Map, Set, Deque, PriorityQueue, SortedMap/SortedSet, sorting (stable and partial), binary search, query adaptors (L-52..L-60) | hash not randomised (hash flooding); no custom allocators (L-68); no lazy zip/chunks |
| Strings and text processing | Tested and functional | `string`, `string_view`, search, split, replace, trim, align, case (ASCII), parse and format numbers, hex and percent encoding (L-26..L-41, L-93) | no run-time format strings; Unicode case mapping waits on data tables (rule 19a) |
| Regular expressions | Tested and functional | `okay.regex`, linear time (L-95) | back-references and look-arounds (impossible in linear time), named groups, flags, Unicode classes |
| Dates and times | Tested and functional | `okay.time`: UTC calendar, ISO 8601 / RFC 3339 both ways (offsets too), HTTP dates, `Format` and `ParseFormat`, `Duration`, adding days, months and years, ISO week dates (L-11; `run/time_calendar`) | the VM lacks the 2026-12-12 additions |
| Time zones | Tested and functional (Linux) | `okay.zone`: the OS's TZif files (RFC 8536) and POSIX TZ rules read at run time, nothing bundled; local time both ways with gaps and repeated hours (L-12; `run/time_zone`) | Windows reads no registry zones (POSIX rules only); leap-second files |
| File systems | Tested and functional | `okay.fs`: files, handles, seek, folders, walk, temp files, paths (L-19..L-25) | permissions, symbolic links, file locks, watching for changes |
| Networking | Tested and functional | `okay.net`: TCP, UDP, poller, addresses, DNS; `okay.http` client and server (L-79..L-84) | TLS/HTTPS and Unix sockets (claude/okayscript-systems); WebSockets (claude/okayscript-web); multicast |
| JSON | Tested and functional | `okay.json` typed, `okay.dynamic` (L-87..L-89) | VM's dynamic JSON is lenient |
| XML | Tested and functional (without a DTD) | `okay.xml` reads XML 1.0 without a DTD (L-92); writes and builds documents (2026-12-12, `run/xml_write`: read back the same, escapes, refusals) | DTD, namespaces, other encodings |
| CSV, INI, TOML | Tested and functional | `okay.csv` (RFC 4180), `okay.ini`, `okay.toml` (1.0.0) read and write (L-92) | - |
| Other common formats | Tested and functional | `okay.base64`, `okay.binary` (own format), `okay.checksum`, `okay.cbor` (RFC 8949), `okay.msgpack` (L-121) | YAML; MessagePack ext; a bytes kind in `dynamic` |
| Compression | Tested and functional | `okay.compress`: DEFLATE, zlib, gzip both ways with an output limit; the engine's inflate and deflate moved in (one copy; interop tests vs the C++ pass) (L-96) | streaming; Brotli is still an engine port; LZMA, Zstandard |
| Archives | Tested and functional | `okay.zip` (read, extract, write, ZIP64), `okay.tar` (ustar, pax, `.tar.gz`), safe extraction (`fs.JoinInside`) (L-118) | ZIP encryption; GNU tar long-name records |
| Cryptography | Not implemented in the library | libsodium in the engine (rule 18) | owned by `claude/okayscript-systems` (vetted third-party code allowed for cryptography only, owner 2026-12-12) |
| Unicode | Tested and functional | UTF-8 in okay.text; `okay.unicode`: UTF-16/32 bytes, byte-order marks, Latin-1, repair (moved from `engine.core.utf8`); `okay.unicode.chars`: categories, properties, full case mapping and folding; `okay.unicode.normal`: NFC/NFD/NFKC/NFKD (UCD 18.0.0, owner approval #422) (L-29, L-30, L-122) | collation (UCA), segmentation (UAX #29), line breaking, bidi, scripts |
| Localization | Tested and functional | `okay.locale`: PO catalogs, fallback chains, BCP 47 tags, named placeholders; `okay.locale.formats` with CLDR 49: every language's plural rules, number marks, month and day names, date patterns (L-114) | collation, other calendars, time-zone names, currencies, units |
| Configuration | Tested and functional | `okay.config`: defaults, TOML/INI/JSON files, environment, `--key=value`, typed and required getters, where each value came from (L-115) | - |
| Error handling | Tested and functional | typed errors (enums, `throws`, `try`, `catch`), panics with stack traces, `Optional<T>` (L-63, L-100, L-101) | VM differs (any value can be thrown) |
| Logging | Tested and functional | `okay.log` (levels, UTC times, rotation) (L-102) | structured (key=value / JSON) lines |
| Testing | Tested and functional (linux-x64) | `okay.test`, `okayscript test` (L-103) | test runner work belongs to `claude/okayscript-workflow` |
| Random number generation | Tested and functional | `okay.random.Rng` (PCG32), the engine's generator (L-94) | random numbers from the OS for secrets (cryptography lane) |
| Image manipulation | Tested and functional | `okay.image`: crop, flip, turn, resize, convert, blend; Netpbm, BMP, TGA, PNG read and write; GIF (all frames) and JPEG (baseline and progressive) read, on branch `claude/okayscript-stdlib`, not merged (L-119) | GIF and JPEG writing; CMYK, arithmetic and lossless JPEG; colour spaces |
| Audio manipulation | Tested and functional | `okay.audio` (WAV both ways, mixing, gain, fades, resampling) and `okay.audio.flac` (decoder), both moved from the engine ports (L-120) | Ogg, MP3; FLAC writing; sinc resampling |
| PDF and document generation | Tested and functional | `okay.pdf`: a PDF 1.7 writer (standard fonts with their real widths from Adobe's Core14 AFM metrics, text measuring and wrapping, paths, images, info, exact xref, FlateDecode streams; L-116) | kerning, embedded fonts |
| Email protocols | Partially implemented | `okay.mime` (build and parse RFC 5322/MIME messages), `okay.smtp` (RFC 5321 client) and `okay.smtps` (STARTTLS and implicit TLS through okay.tls, tested against real TLS on Linux) (L-117); reading mail on branch `claude/okayscript-stdlib` (not merged): `okay.pop3` (RFC 1939) with `okay.pop3s`, `okay.imap` (RFC 9051, RFC 3501 servers too) with `okay.imaps`, tested against scripted servers and real TLS on Linux | STARTTLS not yet run on real Windows (okay.tls's SChannel); never run against a real mail server; no APOP, IDLE, APPEND, MOVE |
| Geographical calculations | Tested and functional | `okay.geo`: haversine, bearings, Vincenty on WGS 84, DMS, geohash, Web Mercator, boxes (L-113) | UTM |
| Concurrency | Tested and functional (native) | threads, atomics, Mutex, Channel, RwLock, Condition, Once, WaitGroup, Semaphore, Barrier, pool, async/await (L-70..L-78) | async cancellation and select; the VM is single-threaded |
| Process management | Partially implemented | `os.Run`, `RunCapture`, `okay.process` with pipes, wait, time limits, a working folder and environment for the child, `Stop` and `Kill` (L-16, L-17) | signals on Windows (L-18: Linux signal watching came with #1754); nothing run on real Windows since the 2026-12-12 changes |

## Order of work (dependency order)

Most other categories need compression (archives, PNG, PDF streams, HTTP bodies) and dates (archives' times, email
dates, logs), so they come first:

1. `okay.compress` (the engine's inflate and deflate moved in), then `okay.zip` and `okay.tar`.
2. `okay.time` calendar arithmetic and time zones from the OS's TZif files.
3. `okay.unicode` (the engine's UTF-8/16/32 helpers moved in, byte-order marks).
4. `okay.image` and `okay.audio` (moving the engine's WAV and PNG pieces in).
5. `okay.pdf`, `okay.mime`, `okay.smtp`.
6. `okay.geo`, `okay.locale`, `okay.config`.
7. Speed: `okay.math` toward the C library.

Data tables (rule 19a): the owner allowed the Unicode Character Database, CLDR and Adobe's Core14 AFM metrics on
2026-12-12 (#422); all three are in (okay.unicode.chars and okay.unicode.normal, okay.locale.formats, okay.pdf's widths).
Waiting on another lane: TLS (STARTTLS for SMTP is written on top of #1757, held until it merges), cryptography.

## Progress

Each row above is updated in the PR that changes it; the wiki page and LANGUAGE_COMPLETENESS's L-rows in the same PR.

### Speed log (okay.math, `tests/math/run_math.sh --bench`, linux-x64, `--release`, ns per call, the same quiet machine)

| Function (float) | Before | After | C library |
|---|---|---|---|
| Sinh | 63.9 | 21.9 | 18.3 |
| Cosh | 53.1 | 16.1 | 9.4 |
| Tanh | 51.9 | 18.2 | 14.7 |
| Asinh | 71.8 | 35.7 | 7.2 |
| Acosh | 67.8 | 43.3 | 7.6 |
| Atanh | 63.3 | 15.0 | 16.4 |

Each still within 1 ulp of the C library's answer and correctly rounded in every sampled case ("true-err ours 0.500"),
1,000,000 inputs each, on linux-x64; the 20,000-input check also passes in the ARM64 simulator and the Windows stand-ins.
Float logarithm (2026-12-12): Log2FloatCore now uses LogCore's 128-interval tables (LOG_INVC, LOG_C_HI, LOG_C_LO) and a
degree-5 polynomial instead of a division and a 13th-degree series, and the float Log1p uses it too (1 + x is exact in
double for a float x). The harness above adds about 5 ns to every call (AbsF32 costs 6.3 ns there against 1.5 in C),
so these were timed in a loop of 10,000,000 dependent calls over moderate inputs (`--release`, median of 3 runs; the
results' sums identical before and after). Both columns are on main with #1786 (OkayCodegen's fix for float conversions'
false dependency), which by itself made the old code much faster: before #1786 the old float Log took 13.0 ns, Log1p
21.6 and Acosh 42.1, so most of the gain first measured here was that fix's, not this change's.

| Function (float) | Before | After |
|---|---|---|
| Log | 7.4 | 6.4 |
| Log2 | 6.7 | 5.7 |
| Log10 | 6.9 | 6.6 |
| Log1p | 16.4 | 6.5 |
| Pow | 12.5 | 12.5 |
| Asinh | 7.3 | 7.1 |
| Acosh | 9.0 | 7.6 |
| Atanh | 7.0 | 5.8 |

All still correctly rounded on 1,000,000 inputs each (run_math.sh: true-err 0.500, never worse than `<cmath>`).
Float Erf, Erfc and Gamma (2026-12-12): plain double instead of hi + lo. Erf and Erfc use ErfcCore's fitted h
polynomials with e^(-x^2) by the double Exp (x^2 is exact for a float x); Gamma (0 < x < 36) shifts to y >= 10 and uses
Stirling's series with LogGammaBig's coefficients. Same kind of loop, 5,000,000 calls, median of 5 runs on main with
#1786, results' sums identical; the double Erf and Gamma, whose code did not change, timed in the same runs:

| Function | Before | After |
|---|---|---|
| Erf (float) | 27.8 | 22.1 |
| Erfc (float) | 32.6 | 21.8 |
| Gamma (float) | 52.1 | 29.1 |
| Erf (double) | 26.3 | 26.2 |
| Gamma (double) | 50.8 | 49.8 |

ErfF32, ErfcF32 and GammaF32 correctly rounded on 1,000,000 inputs each. LogGamma float is unchanged: in plain double
it would lose too much next to its zeros at 1 and 2. Next here: Asinh's small-argument path.
