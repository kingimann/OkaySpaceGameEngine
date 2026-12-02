# platform/: Our own replacements for platform code and tools

> **What this is:** the list of pages in `docs/platform/`, one line each. Our own replacements for platform code and tools: the platform layer (SDL2), build tool, compilers, crypto, HTTP, Xbox and web exports.
>
> **Status:** index, made 2026-11-20 when the docs were sorted into folders. Back to the [start page](../README.md).
>
> **Last checked:** 2026-11-29 (every page listed exists; the one-line descriptions against the pages' current state).

- [OkayConsole](okayconsole.md): Internal design note for the full-screen TV program; "System services" (power, start at sign-in, the boot-loop guard, return to the desktop, notifications) is feature map 17.22.
- [Browser plan](browser_plan.md): Internal design note for our own browser (feature map 17.18): step 1 page engine done, native OkaySpace web games next.
- [Our own crypto (okay::crypto): stage 1, side by side, off by default](crypto.md): **UNREVIEWED. NOT THE DEFAULT.** This code was written from the RFCs by the engine team.
- [okay::crypto: package for an outside security review](crypto_review_package.md): **Status: UNREVIEWED, off by default.** This is what a reviewer needs to work from.
- [Asking for an outside review of our own cryptography](crypto_review_request.md): **Update (2026-11-14): the owner decided not to hire a reviewer.** libsodium stays the default and `okay::crypto` stays off by default.
- [Own build tool (okay-build): internal plan](own_build_plan.md): Internal note, not a guide. Owner, 2026-11-17: start, do not replace CMake tomorrow.
- [okay-cc](own_compiler_plan.md): Internal note. Not a user guide. It stays off by default: not in the engine CMake, not in CI, and not in releases.
- [Own HTTP client](own_http.md): Our own HTTP client and how ready it is to replace curl.
- [OkayBackend: one backend layer, Supabase today, our own backend beside it](okay_backend.md): Design and rounds for the layer every program will use for online services; Supabase stays production. Rounds 1 to 6 are built.
- [OkayBackend audit: every place we talk to Supabase today](okay_backend_audit.md): The audit done before any change: 330 call sites, the schema, secrets (names only) and security findings.
- [okay-ms](own_msvc_plan.md): Internal note for issue #992. Not a user guide.
- [The platform layer (`okay::platform`) and our own backend](platform_layer.md): The platform layer; our own backend is the only one since SDL2 left on 2026-11-27. The rounds on the page are history.
- [Getting the programs off SDL2: the plan and where it ended](sdl_removal_plan.md): SDL2 left the desktop programs and the web player on 2026-11-27; the plan below that is history.
- [SHA-256: three copies compared, one kept](sha256_comparison.md): Owner decision 2026-11-15: "Yes merge duplicates, but make sure to compare and see which one is better" (found by Grok, issue #888).
- [Web & mobile builds](web_mobile.md): Mostly outdated: the web player runs on our own web backend now; the SDL2 mobile notes no longer apply.
- [Xbox One export (experimental)](xbox_uwp.md): The experimental Xbox One (UWP, Developer Mode) export, its audit, and where our own code is used in it.
- [iOS platform code](ios.md): The iOS port written against Apple's frameworks (not compiled, not exported): what each part is and whether it was compiled on Linux, written only, or needs a device.
