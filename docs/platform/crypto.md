# Our own crypto (okay::crypto): stage 1, side by side, off by default

> **What this is:** **UNREVIEWED. NOT THE DEFAULT.** This code was written from the RFCs by the engine team.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (`OKAY_OWN_CRYPTO` OFF and `OKAY_USE_SODIUM` ON in `CMakeLists.txt`; SHA-256 is the header-only `Crypto/Sha256.hpp`; the rest was not re-checked).

> **UNREVIEWED. NOT THE DEFAULT.** This code was written from the RFCs by the engine team. No outside
> cryptographer has reviewed it. It must **not** become the default, and libsodium must **not** be removed,
> until an outside expert has reviewed it (see `docs/status/own_code_roadmap.md`, libsodium row). Do not ship a build
> with `OKAY_OWN_CRYPTO=ON` to players.

## What it is

`okay::crypto` (`engine/include/okay/Crypto/Crypto.hpp`, one `.cpp` per primitive in `engine/src/Crypto/`) holds
exactly the primitives the network layer uses today, plus their direct building blocks:

| Primitive | Spec | Used by |
|---|---|---|
| XChaCha20-Poly1305 (IETF) with ChaCha20, HChaCha20, Poly1305 (also plain ChaCha20-Poly1305) | RFC 8439, draft-irtf-cfrg-xchacha | `SecureChannel::Seal/Open` |
| X25519 | RFC 7748 | key pairs |
| Kx session keys (X25519, then BLAKE2b-512 of `q || client_pk || server_pk`, split into rx and tx) | same construction as libsodium's `crypto_kx` | `SecureChannel::Establish` |
| BLAKE2b | RFC 7693 | Kx |
| Ed25519 (detached, strict like libsodium: S < L, no small-order R or key, canonical key) | RFC 8032 | session tickets, host identity (`engine/include/okay/AntiCheat/AntiCheatCrypto.hpp`) |
| SHA-256 (header-only `Crypto/Sha256.hpp`, the engine's only SHA-256), HMAC-SHA256, PBKDF2-HMAC-SHA256 | FIPS 180-4, RFC 2104 / 4231, RFC 8018 / 7914 | file checksums (updater, anti-cheat manifest), local account passwords, anti-cheat clock tag, voice room key, ticket key binding |
| SHA-512 | FIPS 180-4 | Ed25519 |
| `RandomBytes` (getrandom, getentropy, BCryptGenRandom; aborts if the OS has none), `MemZero`, `ConstantTimeEqual` | | everywhere |

No custom random generator. No assembly. Field arithmetic mod 2^255-19 comes in two interchangeable versions with the same
interface (`engine/src/Crypto/Fe25519.hpp` picks one): five 51-bit limbs with a 128-bit product (`Fe25519_64.hpp`, used when the
compiler has `__int128`: GCC and Clang on 64-bit) and the original sixteen 16-bit limbs in `int64_t` (`Fe25519_16.hpp`, the
portable fallback for MSVC, WebAssembly and 32-bit; `-DOKAY_CRYPTO_FE16` forces it, and a ctest runs the whole primitive test
on it so it cannot rot). Scalars modulo the group order use a Barrett reduction on 32-bit limbs (`Scalar25519.hpp`); Ed25519
signing and key generation use a precomputed table of base-point multiples read with a constant-time lookup (all eight entries
of a window are read, masks pick one); verification works on public data only and is variable time on purpose (one interleaved double-scalar multiplication over non-adjacent forms, with a precomputed table of base-point multiples). Constant time by construction:
fixed loops, masks, no secret-dependent branch or table index, fixed-length ladder for X25519. Two measurements back the
design (valgrind, and a statistical timing test; see the review package, section 4), and they found something: clang compiled
two mask selects into branches, now guarded by a value barrier (`ct::Barrier`). That is still evidence from the compilers,
flags and CPU we ran, not a guarantee.

SHA-256, HMAC-SHA256 and PBKDF2-HMAC-SHA256 are the exception: they are one header (`Crypto/Sha256.hpp`) with no link needed, and they are NOT behind `OKAY_OWN_CRYPTO`: they were always the engine's own code (checksums, account passwords, anti-cheat tag) and libsodium is not used for them. Until `claude/one-sha256` there were three separate copies; `docs/platform/sha256_comparison.md` says how the best one was chosen and how all outputs were checked to be byte-identical.

Speed only (2026-11-16, branch `claude2/own-http-sha-fast`): the SHA-256 block function was made faster, and on x86 CPUs with the SHA extensions those instructions are used (picked once at run time; `OKAY_SHA256_PORTABLE=1` forces the portable function). Every digest is the same as before (FIPS 180-4 vectors, 100,000 random messages in random pieces against Python hashlib with both block functions, the crypto suites including the libsodium cross-checks, ASan and UBSan). Nothing else in `okay::crypto` changed, and nothing changed about which library is used for anything: libsodium stays the default for everything it does, and `okay::crypto` is still not a default replacement for it (rule 18).

`okay::crypto` is its own static library (`okay_crypto`, `okay::crypto` in CMake), so code that must not link the engine can use it:
`engine/include/okay/AntiCheat/AntiCheatCrypto.hpp` (Ed25519, SHA-512, key vetting; now a thin wrapper with no crypto code of its own) goes to it whenever libsodium is not used (no libsodium in the build, or `-DOKAY_OWN_CRYPTO`; SHA-512 always), and the crypto tests, fuzz
targets and benchmark link only it.

## Releases must have libsodium (the guard)

Without libsodium in the build, Ed25519 (update signatures, the anti-cheat manifest, the host identity) silently goes to
`okay::crypto`. For a developer build that is allowed (and tested: CI job "Anti-cheat crypto without libsodium"). For a
release it is not: `-DOKAY_REQUIRE_SODIUM=ON` makes CMake fail if libsodium is missing or `OKAY_OWN_CRYPTO` is on, the
libsodium MinGW download is pinned by SHA-256 (trust on first use, not checked against the project's signature), and
`scripts/check_release_own_stack.sh` checks the built result (and, where the program can run, its own startup line:
`crypto=libsodium`). The startup line says `crypto=own(no libsodium)` when the fallback is in use. Details and what is not
verified: `docs/status/own_stack_rollout.md` section 3.3.

## Switching it on

```
cmake -DOKAY_OWN_CRYPTO=ON ...     # the net layer, session tickets and the host identity use okay::crypto
```

Default is `OFF` and the engine then uses libsodium exactly as before. With `ON`, libsodium is not linked at all
(`OKAY_HAVE_SODIUM` is not defined); the primitives themselves are compiled and tested in every build. The seam is
`engine/include/okay/Net/NetCrypto.hpp`; `SecureChannel`, `SessionTicket` and the relay call only that. The wire
format is identical, so a client built one way talks to a server built the other (tested: both directions).

## How it is tested

| Test (ctest name) | What it proves |
|---|---|
| `crypto` | every published vector: RFC 8439 (A.1 to A.5 and 2.x), the XChaCha draft (HChaCha20 and the AEAD vector), RFC 7748 (5.2, 6.1, iterated 1 and 1000; 1,000,000 with `OKAY_CRYPTO_SLOW=1`), RFC 8032 section 7.1 (all five), RFC 7693 (`abc` and the appendix E self-test); streaming equals one-shot at every split; every bit of the tag and ciphertext, the AAD, the nonce and the key flipped must fail; Ed25519 malleability, small-order and non-canonical cases |
| `crypto_wycheproof` | every vector (1,927) of the Project Wycheproof files for X25519, Ed25519, ChaCha20-Poly1305, XChaCha20-Poly1305, HMAC and HKDF (built on our SHA-2) and the ChaCha20 counter boundaries, copied unmodified into `tests/wycheproof/` (Apache-2.0); "acceptable" results are pinned and, with libsodium installed, compared with it vector by vector (no differences). Found one defect, fixed: `ChaCha20Xor` wrapped its 32-bit counter silently, it now refuses. The decisions where we are stricter or looser than a vector file are in `docs/platform/crypto_review_package.md` section 3.1. `OKAY_WYCHEPROOF_DIR` selects another copy |
| `crypto_difftest_smoke` | `tests/crypto_difftest.cpp`, the large differential test against libsodium on random and structured edge-case inputs (values near p and L, small-order and non-canonical encodings, every bit flip, every AEAD truncation); the ctest is a 1,500-case smoke, `OKAY_DIFF_N=1000000` is the 33-million-comparison run quoted in the review package |
| `crypto_sodium_xcheck` | against the system libsodium, thousands of random cases per primitive, both directions (ours seals and theirs opens, theirs seals and ours opens), including accept/reject agreement on malformed Ed25519 inputs and small-order X25519 points. `OKAY_CRYPTO_XCHECK_N` sets the count |
| `crypto_python_xcheck` | the same against Python `cryptography` (OpenSSL) and `hashlib`; skipped when that module is missing |
| `net_crypto_own`, `net_crypto_sodium` | the existing `test_net_crypto.cpp` compiled once per backend in the same build |
| `crypto_fuzz_smoke`, `crypto_fuzz_net_smoke` | the fuzz targets (`tests/fuzz_crypto.cpp`: the primitives; `tests/fuzz_net_crypto.cpp`: key exchange with any peer key, sealed-message open and the replay window, session tickets, mutated valid signatures and AEAD messages) for a few hundred iterations; `-DOKAY_CRYPTO_LIBFUZZER=ON` builds the real libFuzzer binaries (clang). `scripts/crypto_fuzz_sanitized.sh` runs both under ASan and UBSan with the built-in mutator |
| `crypto_field` | the 51-bit and the 16-bit field against each other (edge values, 3000 random pairs, 200 long random operation chains), the inversion and square-root chains against bit-by-bit powers, the Barrett scalar reduction and multiply-add against a bit-by-bit reference |
| `crypto_fe16` | `tests/test_crypto.cpp` again, compiled with the portable field forced on |
| `crypto_ct_valgrind` | the constant-time audit, method 1: every secret marked undefined memory under valgrind, two deliberately leaky controls that must be reported (`scripts/crypto_ct_matrix.sh` runs it for every installed compiler, -O0 to -Ofast, both fields) |
| `crypto_timing_smoke` | the constant-time audit, method 2 (`tests/crypto_timing.cpp`) is a statistical timing test that needs a quiet machine and millions of measurements; the ctest only checks that it runs |
| `anticheat_integrity_ownlib`, `anticheat_integrity_fallback` | `tests/test_anticheat_integrity.cpp` compiled without the engine: once against `okay::crypto` alone with `-DOKAY_OWN_CRYPTO`, once with neither the define nor libsodium (the no-libsodium fallback, also `okay::crypto`; the TweetNaCl-derived port that used to be tested here is deleted); the RFC 8032 vectors, S < L, small-order R and key, canonical key |
| `anticheat_golden`, `anticheat_golden_engine` | `tests/test_anticheat_golden.cpp`: a transcript of Ed25519 (public keys, signatures, verdicts on valid and tampered inputs, weak keys, S >= L) and SHA-512 on about 8,000 deterministic checks; the hash of the whole transcript was recorded from the old TweetNaCl-derived port before it was deleted, so the replacement is pinned to the old answers. Built once against `okay::crypto` alone and once against the engine (libsodium when the build has it) |
| `bench_crypto` (not a test) | microseconds per operation next to libsodium when it is installed |
| the whole `net*` family, `anticheat*`, `dedicated_server` | run under whichever backend the build was configured with; `scripts/test_crypto_backends.sh` builds and runs them under both |

## Not done (stage 1)

- No outside review, and none is planned: the owner decided not to hire a reviewer (2026-11-14). `okay::crypto` therefore stays off by default and libsodium stays the default in every release (`CLAUDE.md` rule 18). Only AI reviews (an internal agent and a second AI) are planned; they are not independent and do not change that.
- Timing: measured with valgrind (secret-dependent branches and addresses) and a statistical timing test, on one machine (Linux, one Intel Xeon core, GCC and Clang, x86-64). Not measured on Windows (MinGW, MSVC), macOS or WebAssembly, on other CPUs, or with other flags than the matrix in the review package; the generated machine code was inspected only through those tools.
- Real Windows: since #849 only two tests, `anticheat_golden` and `anticheat_integrity_fallback` (our Ed25519 and SHA-512 without libsodium), run there (built with MSVC in CI job "Windows updater restart"). The random source `BCryptGenRandom`, the AEAD, X25519, BLAKE2b, the Kx code and the timing runs have not. Not run on macOS or WebAssembly, and not built with MinGW; the code avoids platform extensions, but otherwise only Linux (GCC and Clang) has run.
- Speed: X25519, public-key derivation and verification are at libsodium's speed (verification about 10 percent faster); `Ed25519Sign` takes about 1.9 times as long because it recomputes the public key from the seed instead of trusting the copy stored in the secret key (`Ed25519SignTrustedPk` is the libsodium-speed variant for keys made by `Ed25519SeedKeypair`; numbers and the reasoning in the review package, section 4.2); the 16-bit fallback is still slow.
- CI today: the `own-stack` job builds and tests with `OKAY_OWN_CRYPTO=ON` (shown as `crypto=own(test)`; not required), job "Anti-cheat crypto without libsodium" runs the no-libsodium Ed25519 and SHA-512 tests, and "Windows updater restart" runs two of them on real Windows. Still no libFuzzer, sanitizer or valgrind job for these tests on main (they exist on branch `claude/thirdparty-followups2`, not merged). libFuzzer itself could not be run where this was written (the clang here has no fuzzer runtime); only the built-in mutating driver under ASan and UBSan ran.
- No SIMD, no batch verification, no Ed25519ph/ctx, no Argon2, no secretbox, no sign-open (combined) API: nothing uses them.
- libsodium's other primitives the engine does not call today are not reimplemented (by design, only what is used).
