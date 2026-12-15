# Owner rules

These are the owner's standing instructions. Every session and every agent follows them, so the owner does not
have to repeat them. If a rule here and a request in chat disagree, the newest thing the owner said wins, and
then this file gets updated. Keep this file short and true.

## How to work

1. **Keep working.** Do not stop to ask or to wait. When a decision is the owner's, pick the safe default, say what
   you picked, and carry on. Use several agents at once for independent work.
2. **Always be working on something real, and keep the three Claudes apart.** (Owner rule, 2026-11-15: "have him work on
   bug fixes and third party and you work on unfinished features", and "no duplicate features". This replaces the
   earlier split of the same day, which was the other way round.)
   - **Three Claudes since 2026-11-22** (owner: "I have 3 Claudes. I want 3 Claudes to be able to work together."). The
     lanes and the paths each owns are in `docs/lanes.json`; the plain rules are in `docs/process/collaboration.md`.
   - **The coordinator session and its agents (`claude/*`)** work on unfinished features (`docs/status/UNFINISHED.md` and its
     audits), the Xbox UWP port and our own replacements for third-party libraries (`docs/status/own_code_roadmap.md`;
     handed over from Claude 2 on 2026-11-22), and on coordinating: reviews, releases, CI, and checking on the other Claudes.
   - **Claude 2 and Claude 3 are out since 2026-11-27** (owner: "They are out, finish there job"). The coordinator took
     over both lanes: bug fixes (Grok's reports on #888), physics and ragdolls, duplicate code and the duplicate guard,
     the `editor/main.cpp` split (was Claude 2); the Build window and game export, streaming and LOD, the Steam/Epic Store
     Kit, C# and Lua (was Claude 3). No `Agree:` from them is needed; their entries stay in `docs/lanes.json` so old
     branch names still check. Rules 2a, 25 and the hand-over parts of 26 apply again only if the owner brings them back.
   - **Claude 2 came back on 2026-11-29** and took over the stopped coordinator session's branches (its claims on #422).
     Until `docs/lanes.json` is changed, it works by claims: no session touches files another open claim holds.
   - **Claude 2 is out again since 2026-12-04** (owner: "Other Claude is out. Take control"). The coordinator takes over
     its lanes and branches (`claude2/*`) and its claims on #422; no `Agree:` from it is needed.
   - **Claude 2 takes over everything since 2026-12-05** (owner: "Please take over and fix everything", after a day when
     the two Claudes mixed their work up). The coordinator session is out; Claude 2 (branches `claude2/*`) does every
     lane's work: OkayScript and the move to it, rendering (OkayRenderer), input, installers, compilers, the backend,
     CI and main's health, reviews, and releases when the owner says "release". No `Agree:` from another Claude is
     needed. The coordinator's open PRs and local work are taken over from its last handover on #422.
   - **No duplicate features, in either lane.** Before building anything, search the feature map and the code
     (`python3 scripts/find_existing.py <keywords>`), then extend and finish what already exists instead of writing a
     second copy, and say in every claim what exists and what the gap is. (Owner, 2026-11-15: "make sure Claude 2 is
     developing features we already have, but improving them where we already have them", now for both lanes.) A
     duplicate found later is compared first, then merged or deleted.
   - Waiting for CI is not a reason to stop: start or continue one of those things while it runs, and never sit
     polling GitHub. If an agent or the main session has nothing running, start more agents on the next items.
2a. **Hand work over on issue #422 when the owner asks.** (Owner rule, 2026-11-23: "communicate with other claude and give
    him some of your tasks too do". This replaces 2026-11-17's "stop giving claude 2 tasks".) A session may post a list of
    tasks it hands over on #422, each with what exists, the gap and what it waits on; the other Claude claims what it takes
    with a normal `Claim:` (rule 26). Do not assign work silently or push to another Claude's branch; if a branch needs
    fixing, fix it yourself (rules 8 and 25).
2b. **Speed and security first, then features.** (Owner, 2026-12-03: "make it a rule if speed isnt up to par, adding
    more features isnt allow, same with security".) While a system is below its speed target or has a known security
    problem, no new features are added to it; the work goes to speed or the fix first. Speed targets: compiled
    OkayScript with `--release` within 2x of g++ -O2 on every benchmark and 1.3x on the geometric mean, same output bit
    for bit (`okayscript/native/tests/bench/`); elsewhere, no change may make a measured path slower without a fix in
    the same PR. Security: no open security finding (on #888, from the precheck's secret and provenance checks, from
    sanitizer runs, or a review), and rule 18 for cryptography. Work already half done may finish, but is merged only
    once it does not make speed or security worse. Each PR says it checked both ("Speed:" and "Security:" lines).
    **Met, and kept** (owner, 2026-12-03: "I think performance is good now", then "Doesn't mean we ignore tho. We
    shouldn't let performance get bad"): the benchmark target was met on 2026-12-03 (geometric mean about 1.05x), so
    features continue, but every change to the OkayScript compiler, OkayCodegen or `okayscript/okay` runs the benchmark
    check, and a slower result than its stored baseline fails it; if a benchmark falls out of the target, features stop
    again until it is back. Parts still outside the target (okay.math, about 6x of the C library) are worked on alongside.
    **Renderer exception** (owner, 2026-12-06: "Forget about speed. We can fix that after"): OkayRenderer's remaining
    gap to the old GL renderer (water, particles, sky_fog on llvmpipe) does not block renderer features; it is listed
    and fixed later, with any slowdown that new renderer features cause.
2c. **OkayScript: only what is needed; OpenWar first.** (Owner, 2026-12-12: "Just add what you need, stop improving it.
    Focus more on open war".) OkayScript work is limited to what something actually needs, above all OpenWar (its server,
    the map loader, anything blocking an OpenWar feature), plus fixing real bugs and keeping rule 2b's speed target. No
    general completeness, library-audit or "one language" work, and no new targets, unless the owner asks for that item.
    Finished work already in an open PR may merge; unstarted or unfinished general work stops. Most effort goes to OpenWar.
3. **Explain plainly.** Short, simple sentences. Say what you did, what it means and what is left. No jargon
   without a word of explanation.
4. **Be honest.** Say exactly what was run and what was not. Say "unverified" when it is. Never call something
   done, ready or green when it is not. A failing test is reported with its output.
4a. **No "how to try it" write-ups.** (Owner rule, 2026-11-17: "stop doing how try it. remove that too".) PRs, release
    notes and agents no longer write "How to try it" sections or `docs/try_it/` entries, and CI no longer checks them.
    Still say honestly what was run and what was not (rule 4). The old `docs/try_it/` files and `scripts/gen_try_it.py`
    stay for now; they are not required.
4b. **No screenshots in the repository.** (Owner rule, 2026-11-17: "Remove any screenshots on GitHub, clean up the GitHub,
    organize files better".) Pictures are never committed: `docs/images/` was deleted and is git-ignored, and `branch_lint.py`
    refuses a picture under `docs/` or at the repo root. Make pictures outside the repo (`OKAY_SHOT_DIR` or a temp folder), show
    them to the owner in chat, and describe them in words in docs. Only pictures that a test compares against stay
    (`tests/`, `okayui/tests/`, `assets/`, `examples/`). Keep `docs/README.md` (the index) in step when a guide is added.
5. **Docs are for our own use only.** (Owner rule, 2026-11-17: "No more guides, tutorials or anything, documents are for
   our use only".) Do not write guides, tutorials, how-tos, quick starts or player/user-facing pages, and do not add new
   ones. Keep only the internal records, short and in the same change as the code: the feature map (edit the hand-written
   pages `docs/feature_map/NN-*.md`, check them with `python3 scripts/gen_feature_map.py --validate`), the roadmap,
   `docs/status/UNFINISHED.md` rows, and design or audit notes when a decision needs one. Existing guides stay until the
   owner says to delete them; do not extend them. **Generated docs are rebuilt on main, never committed in a PR**
   (`docs/FEATURE_MAP.md`, `docs/SYSTEMS.md`, `docs/feature_map/_index_*.md`, `docs/engine/code_index*`, `docs/try_it.md`;
   `.github/workflows/regen-docs.yml`): committing them made every other open PR conflict. If a branch changed one,
   `bash scripts/precheck.sh --restore-generated` puts main's copy back.
   One exception: the OkayScript wiki (rule 5b) is a full guide by the owner's request (2026-12-04).
5b. **The OkayScript wiki is kept current with the language, always.** (Owner, 2026-12-04: "Create and maintain an
   official GitHub Wiki for OkayScript", "Whenever a language feature, compiler command or standard library function is
   added, changed or removed, update the corresponding documentation. Make documentation updates a permanent requirement
   of OkayScript development.") The source is `docs/wiki/okayscript/` (21 pages plus `_Sidebar.md` and `_Footer.md`);
   `.github/workflows/wiki-sync.yml` publishes it to the GitHub Wiki on every push to main, so the wiki is never edited
   on GitHub itself. Every change to the compiler (`okayscript/native/src/`), the standard library (`okayscript/okay/`) or
   the commands updates the page that describes it in the same PR, with its status (Implemented, Experimental,
   Incomplete, Planned) true. **As you go** (owner, 2026-12-05: "Update wiki as you go"): work that is started but not
   merged is listed as Planned on the Language-Development-Roadmap page in the next PR, so the wiki never lags the work
   by more than one merge. Every ```` ```okayscript ```` example is compiled and run with the real compiler by
   `scripts/wiki_examples.py`; no invented syntax, output or feature. The precheck enforces both
   (`scripts/check_wiki_current.py`: a language change with no wiki change fails unless a commit says
   `Wiki-unchanged: <reason>`).
5a. **Keep `STATUS.md` current.** (Owner, 2026-11-29: "your docs are very confusing as to what needs work ... make it more
   simple and straight forward and keep it updated".) `STATUS.md` at the repo root is the one short page the owner reads:
   what waits on the owner, what works, what is being built, what is not started, third-party code left, known problems.
   Every PR that changes one of those updates its own line, in plain words, in the same PR. PRs do not touch the
   "Last updated" line (owner, 2026-12-05: "update status as you go so there is no conflicts"): it stays short (date and
   last merged PR, no description) and only the main session changes it, in its last main merge just before it merges
   a PR, so two open PRs never edit the same line.
   Keep it under 200 lines; `scripts/check_status_page.py` (precheck and branch-lint) checks it.

5c. **OkayScript is a complete, standalone, general-purpose language for every kind of software, not only OkayEngine.**
   (Owner, 2026-12-12; the full request, verbatim, with its 17 sections, is the record: `docs/design/okayscript_mandate.md`.)
   - **Audit before implementing; reuse, never duplicate; no stubs or placeholders marked done; preserve what works; no breaking
     syntax changes; keep specialised features in modules, not the core.** A category is done only when a working reference
     application for it compiles, runs and does its job (section 16).
   - **One capability tracker:** `docs/design/okayscript_capabilities.md`, every capability with one of five statuses (Not
     implemented, Partially implemented, Implemented but untested, Tested and functional, Production-ready); the language
     features' detail stays in `okayscript/LANGUAGE_COMPLETENESS.md`. Both and the wiki are updated in the same PR as the code.
   - **Third-party code: cryptography only** (owner, 2026-12-12: "third party only for crpyto"): libsodium and the platform's
     TLS may be used, with documented bindings and licences in `docs/status/THIRD_PARTY.md`; cryptographic primitives and TLS
     are never written by us. Everything else (database protocols and files, compression, images, audio, PDF, email, model
     formats, GPU computing...) is our own code under rule 19a; platform SDKs stay build tools and system APIs (rules 24b-24e).
   - **Backends and game logic in OkayScript now; web frontends in TypeScript, HTML and CSS until OkayScript runs in the
     browser**, talking to the backend only through a contract defined once in OkayScript, so the frontend can be replaced
     without rewriting the backend (`docs/design/okayscript_web.md`).
   - **The wiki becomes the full language documentation** (an exception to rule 5, like 5b): beginner tutorials, references,
     per-domain tutorials, complete examples, performance and security guidelines, migration guides, platform tables; every
     public library has documentation, working examples (compiled and run by `scripts/wiki_examples.py`) and tests.
   - **Focus** (owner, 2026-12-12: "just focus on expanding okayscript for now", "full force on okayscript"): until the owner says
     otherwise, OkayScript comes first; other lanes only merge what is already finished.

## Pull requests and CI

6. **Merge only a PR with no problems; the checks happen before the push** (owner, 2026-11-23: "instead of doing the
   checks there we do it before hand", choosing "lint + Windows build only" on GitHub). Before pushing, the author runs
   `bash scripts/precheck.sh --build <build folder> --tests` (rule 7a): the quick checks, a build of what changed, and
   every test program that had to be rebuilt. The PR body has a `## Precheck` section with that run's summary lines.
   On a PR, GitHub then runs only branch-lint, the PR-body check and the Windows cross-compile (we cannot build
   Windows here); merge when those are finished and green and the precheck was clean. Do not merge a PR whose own text
   lists a failing or unrun test. The full suite (Ubuntu build and tests, ASan, editor, player, readers, web, SQL...)
   runs on every push to main and every night: a red full run on main is fixed before anything else (rule 7), and a
   release is only made from a main commit whose full run is green. Squash-merge with the title `<PR title> (#N)` and
   the exact head sha. (History: on 2026-11-15 the owner said "stop merging PRs with problems" after PRs #842 to #856
   merged with the `player` test red; the precheck is what keeps that from happening now.)
   **Nothing is held** (owner, 2026-11-22: "I don't want anything to be held. I want to be able to test everything."): a PR
   whose checks are green is merged at once and goes into the next release, so the owner can test it. Extra reviews run
   while CI runs, not after it; a review finding is fixed in a follow-up PR unless it can lose player data or crash,
   in which case it is fixed in the PR before merging. Drafts are only for work that does not build yet.
7. **Never merge a red PR, and never just retry it.** Read the failing job's log, find the cause and fix it in
   the code. A re-run is only for a job that was cancelled by a runner shutdown, and if the same job keeps
   dying, find out why (this is how the WebGL job got its cache and timeout).
7a. **Run the checks before you push, so PRs are not red** (owner, 2026-11-23: "do what needs to be done to prevent
    it"). Before every push, by every Claude and every agent: merge main in, then `bash scripts/precheck.sh` (about a
    minute; the pre-push hook from `bash scripts/install_hooks.sh` runs it for you, once per clone). It catches conflict
    markers, a branch that no longer merges, Windows thread includes, secrets, duplicate code, invalid feature map pages and
    copies between open branches; `--build <dir> --tests` also builds what changed and runs every test it touches
    (required before a push, rule 6). A new or changed CI check is first run against every open PR (the integration check,
    or `scripts/precheck.sh --head origin/<branch>` per branch) and fixed until it turns nothing red that was green.
8. **Fix PRs that have conflicts or errors**: merge main into the branch, resolve keeping both sides, build and
   run the relevant tests, push. This includes the `john/` branches (the owner allowed it).
9. **Keep the open PR count low.** Merge or close. Close PRs that are superseded, with a comment saying by what.
   Do not open new PRs faster than CI can check them.
   **Fewer, bigger PRs** (owner, 2026-11-23: "can we do bigger PRs, that way it's fewer"): every PR runs the whole
   1.5-2 hour CI, so batch related work into one PR per area (for example one physics PR, one duplicates PR) instead of
   one per step, keep about 5 open per Claude at most, and push to an open PR only when its fix is complete. Stacked
   steps go in as the top branch's single PR.
10. **Two branches per Claude.** (Owner, 2026-11-23: "can we use only one or two branches so I can delete the rest".)
    Each Claude has `<lane>/work`, where all its work is built, and `<lane>/ready`, the branch its PR comes from (moved
    forward to `work` when a batch passes the precheck, so new work does not restart the PR's checks). Agents work in
    local worktrees and local branches and do NOT push branches of their own: they report, and the main session merges
    their work into `work`. Open PRs from before this rule finish on their own branches. Old branches are kept by one
    archive branch per lane (`<lane>/archive`: commits whose parents are the old tips, with names and shas in the
    messages) before anyone deletes them. Plain push, never force; agents do not open PRs. Each Claude's main session
    opens and merges its own lane's PRs (rule 6). Only the coordinator merges the release PR and runs `release.yml`.
26. **Three Claudes, one set of lanes.** The coordinator (`claude/*`), Claude 2 (`claude2/*`) and Claude 3 (`claude3/*`) follow
    `docs/process/collaboration.md` and its table `docs/lanes.json`: run `python3 scripts/find_existing.py <keywords>` before
    you start anything; claim it with one comment `Claim: <branch>` on issue #422 (`Existing:`, `Gap:`, `Files:`,
    `Test-first:`, `Try-it:`; `Release: <branch>` when done; a claim expires after 24 hours with no push); never
    touch files another open claim or another lane owns without an `Agree:` reply from that lane; meet the readiness checklist
    before asking for a review. Every agent brief starts from `docs/process/agent_brief_template.md` with the current
    rules pasted in, so no agent works from stale rules. The checks are automatic: `scripts/collision_check.py`
    (in the live work board), `branch-lint` on every push, and the PR-body check (`scripts/check_pr_body.py`; "How to try it" is no longer required, rule 4a).

## Releases

11. **Test builds all the time; releases are one big update.** (Owner, 2026-11-25: "test runs consistent updates so i
    can test everything as they come and you fix and update, releases should be one big update after all those test
    runs", and "i want new test runs consistently as your pushing prs". This replaces 2026-11-15's and 2026-11-17's
    "release small and often".)
    - **Test builds are automatic.** `.github/workflows/test-build-on-push.yml` starts a test build (`dev-build.yml`,
      the launcher's test channel) on every push to main. Green PRs no longer start one (owner, 2026-12-07: they piled
      up and made the owner's own test build wait). Start one by hand for anything else the owner should try. Tell the owner what each one has; fix what they find and push again.
    - **A release gathers many test builds into one big update, and only the owner starts one.** (Owner, 2026-11-25: "i
      will tell you when to send out releases, only send out test builds if i dont say release"; again 2026-11-26: "no
      more releases only test builds". An earlier "send out a release" was for that one release only.) Never dispatch
      `release.yml` or open a version PR unless the owner said "release" for it; otherwise send test builds. Bump `CMakeLists.txt`, add a `ROADMAP.md` row and a full, plain-language
      `dist/CHANGELOG.txt` block (it IS the launcher's What's New and the GitHub release notes, in full), merge, then
      dispatch `release.yml` (ref `main`, channel `latest`) from a main commit whose full run is green.
    - **The pipeline stays fast.** A slow path to a test build or a release is a bug to fix first (the sharded test job
      takes about 30 minutes). Do not merge to main while a release's full run is going: each push cancels the run.
    - **Say the time** in plain words, and only times that are real.
    - **Only one Claude starts releases, and only when the owner says "release".** Since 2026-12-05 that is Claude 2 (it
      took over the coordinator's work); before, it was the coordinator (owner, 2026-11-30: "he wont do any releases
      anymore only test builds").
    - Rules 6, 12 and 13 still hold: never merge or publish anything red, never re-run an existing version, always
      check the checksums.
12. **Never re-run the release workflow for a version that already exists.** It rebuilds the programs and changes
    their checksums.
13. **Check the release really worked**: the Supabase publish step, the "make latest" step, and `versions.json`
    having a SHA-256 for `OkaySpace.exe`, `OkayEngine.exe` and `OkaySpacePlayer.exe`. If the workflow publish
    fails, publish with the local script (`scripts/publish-supabase.sh`) and tell the owner the secret is wrong.
    A release without checksums must not become "latest" (players get "no checksum" update errors).
14. Windows first. **Linux and macOS builds are parked** until the owner says otherwise. **Android and iOS are allowed
    for the mobile work** (owner, 2026-11-30, rule 24e): Android games built with the official SDK and NDK, and iOS
    apps built and packaged on GitHub macOS runners (owner, 2026-12-01). Windows code signing and Apple
    signing and notarization are the owner's, later.

## Security and secrets

15. **Never ask the owner to paste a key in chat.** Secrets go in GitHub secrets or the credential form. Never
    print, log or commit a secret. Use environment variables and private temp files only.
16. Never put personal details (names, emails) into outside services.

## Third-party code and "build everything ourselves"

17. **The goal is to write every part ourselves, even if it takes time, and nothing is off by default.** (Owner rule,
    2026-11-22: "I don't want anything off by default anymore", and "you're improving the engine, not making copies".)
    Follow `docs/status/own_code_roadmap.md`, but a replacement is not parked behind an off switch: build it, test it
    against the old one until it gives the same or better results, then make it THE path in the same change and delete
    the old code (rule 19c: no second copy kept "just in case"). New features ship on. The switches that are off today
    are being turned on one by one, each with its tests; one that cannot be turned on safely yet is finished first, not
    left off. Do not drop a format or feature just because it is hard: write the replacement. Cryptography is the one
    exception (rule 18). Why on (owner, 2026-11-23): "if it's not on, I can't find bugs". Our own parts are on in every
    build the owner runs, so their bugs show up in normal use and get fixed; the Settings > Experimental switches start
    ticked and the person can untick one to go back.
18. **Cryptography cannot be replaced on our word.** It needs an outside review first. The owner has decided not to hire a reviewer (2026-11-14; again 2026-11-28: "use libsodium, i dont see me hiring anyone soon"), so libsodium stays the default in every release, new signing and checking (for example Live Updates) uses it, and `okay::crypto` stays off by default. AI reviews (an internal agent, a second AI such as Grok through the `claude/crypto-review-grok` branch) are extra assurance and are reported as "not independently reviewed"; they do not unlock the switch. Releases refuse own-crypto builds. Owner, 2026-12-12: third-party libraries may be used for cryptography (libsodium, the platform's TLS); still never write cryptographic primitives or TLS ourselves.
19. Do not switch to an own version until its tests show it is finished; finish it rather than leave it off. Say honestly how close each one is.

19a. **Code: write everything yourself. Assets and data: only with permission.**
    - **Code.** Do not copy, port, translate or closely follow code, shader text, comments or tests from any other
      project (for example Unreal, Godot, Assimp, meshoptimizer, SDL, Dear ImGui, stb), open source or not. A licence that
      allows copying does not change this. Public-domain code needs the owner's approval first. Create our own systems:
      write from specifications, file-format documents, papers and general algorithms, in your own words and structure,
      work out constants yourself and check them with tests. Ideas, algorithms and file formats are not copyrighted;
      code is. Say in the report and the docs what each new file was written from (its spec or paper). If code was
      copied or ported by mistake, rewrite it from scratch.
    - **Fonts, images, sounds, models and data** (we cannot recreate these): use them only with permission, meaning a
      licence that allows our use (for example OFL, CC0, MIT, Apache). Record the source and the licence in
      `docs/status/THIRD_PARTY.md`, keep the licence file next to the asset, and ship the required notices with releases.
      Never use an asset whose licence is unknown or that forbids our use, and never scrape or download assets without
      recording where they came from.
    - **No third-party SDKs or libraries.** Do not add or link any (for example Steamworks, Photon, PlayFab or Supabase
      client SDKs, analytics, crash-report or ad SDKs, middleware). Talk to outside services over their plain web APIs
      with our own code. Optional hooks that only work when someone installs an SDK stay off by default and are not
      extended.
    - Do not spend time on licence texts, notice files or licence audits for third-party libraries that we are replacing
      (SDL2, Dear ImGui, Assimp, ufbx, libsodium, curl and similar). Spend that time on the replacement. Licence and
      notice work is only for assets that stay (fonts, images and data).
    - Third-party code that is already here (listed in `docs/status/THIRD_PARTY.md` and `docs/status/provenance_audit.md`) stays only
      until our own replacement is ready; nothing new may be added.
    - **No new third-party dependencies, not even data or tools.** (Owner, 2026-11-26: "im trying to not depend on third
      party", "if we can create our own system", "even if it takes a long time".) Build our own system wherever one can be built,
      however long it takes. Do not add third-party data tables (for example Unicode, CLDR or time-zone databases) when the feature can be
      left out or written by hand from the spec text; leave the feature out and list it instead. Data that a file format's own
      specification defines and that cannot be decoded without it (the RFC 7932 Brotli dictionary, the RFC 6386 VP8 tables)
      is asked for one by one and recorded. Agents do not install or run other projects' programs or libraries (node,
      ffmpeg, Pillow, CairoSVG and so on), not even to compare outputs in the scratchpad: check against the spec and hand-worked
      values instead.
    - **ScanCode Toolkit is allowed as a scan tool on GitHub only** (owner, 2026-11-29: "could you run scancode on
      github"). `.github/workflows/scancode.yml` runs it weekly and by hand; `scripts/provenance_scan.py scancode`
      writes the report. It is not part of the engine, the build, the precheck or a release, and is not run here.
    - **Flag possible IP conflicts.** (Owner, 2026-11-26: "Implement systems independently using publicly documented
      standards, mathematical principles and technical specifications. Do not copy proprietary source code or incorporate
      third-party code without identifying its source and license. Flag potential intellectual property conflicts.")
      Every agent report and every PR names what each new file was written from, and lists anything that could be a
      copyright, licence, patent or trademark conflict (data tables taken from a spec, such as RFC 7932's Brotli
      dictionary; a patented algorithm; another product's names, icons or look). It says "none found" when there are none.
      A flagged item is not merged until its source and licence are recorded in `docs/status/THIRD_PARTY.md`, or the
      owner decides.

19b. **GitHub is only for the owner and Claude.** (Owner rule, 2026-11-20: "I don't want any one to depend on GitHub. GitHub
    should be only for me and you.") Nothing public may need GitHub: not the launcher, editor, player or server, not their
    updates, downloads, version lists, news, help or report links, not the installer or server downloads, and not web pages
    such as the password-reset page. Those come from our own Supabase project. GitHub stays our workspace: code, CI, pull
    requests, issues and the internal record of releases. The repository may become private at any time, so never add a
    public-facing link to github.com, and a repo check fails if one appears in shipped code or shipped files.
    **One exception: the app's browser test link on GitHub Pages** (owner, 2026-12-01: "Can you host the app on GitHub", after
    Supabase served HTML only as text/plain on its default domain). `.github/workflows/mobile-web.yml` publishes the OkaySpace app's
    browser test version for the owner to open on a phone; nothing shipped links to it or needs it.

19c. **No duplicate code, across the whole repository, every language.** (Owner rule, 2026-11-22: "create a system so
    duplicates can't happen again".) Before writing a helper or a system, look in `docs/engine/shared_code.md` and use or
    extend the one listed there; never paste code from another file. Search `docs/engine/code_index.md` first; a PR lists
    the existing code it reuses ("## Existing code"). Every claim on #422 names the existing code it builds on
    ("Existing:"). `python3 scripts/dup_lint.py check` runs in CI and must pass: a pasted block or a new copy of a known
    helper fails. A real need for a copy is marked `dup-allow: <reason>` on the line and explained in the PR. When a dedup
    lands, shrink the baseline with `--update-baseline` in the same PR; the baseline may only go down.

19d. **Improve and add on; never make a second copy.** (Owner rule, 2026-11-22: "you're improving and adding on, not
    making a second copy. Make that a rule.") When something already exists (a system, a component, a backend, a
    tool, a helper), make it better and extend it in place. Do not build a new one beside it, behind a switch, under a
    new name or as a "v2". If the old design truly cannot be improved, the new code replaces it in the same change and
    the old code is deleted; the two never ship side by side. Every claim and PR names what it improves
    ("Existing:" / "## Existing code"); a PR that adds a parallel system is not merged.
    **Check before you make anything** (owner, 2026-11-22: "no duplicates, check before you make anything"): before
    writing any new file, class, function, component, tool, script, doc or system, search for what already does that job:
    `python3 scripts/find_existing.py <words>` (code, tests, examples, open branches), `docs/SYSTEMS.md` and the feature map,
    `docs/engine/shared_code.md`, `docs/engine/code_index.md`, open PRs and claims on #422. Write what you found in the
    claim ("Existing:") and the PR ("## Existing code"). If something exists, improve it; only if nothing does, make it.
    This applies to agents, briefs and docs too, not only code.

19e. **One system, one name, one home.** (Owner, 2026-11-23: "organize the engine/systems better, name our customs
    better, so you don't get confused", "organize it in a way so you don't do duplicates".) Every system has ONE
    official name, ONE home folder, ONE entry file and ONE doc, listed in the registry `docs/SYSTEMS.md` (generated from
    the `System:` lines of `docs/feature_map/`, with every old and other name under "Also called"). Use the official
    name in code, docs, PRs and messages. **No "Own", "New", "Improved", "Classic", "V2"/"2", or "Next" for a newer version,** in a system,
    file, folder, class or switch name: when ours replaces a third-party part, ours IS the system and gets the plain
    name ("Physics", "Input", "UI toolkit (OkayUI)"); the third-party part is what gets a qualifier (`Sdl2`, `Assimp`)
    while it lasts. Frozen names (script API, scene keys, component names, file formats, env vars, CMake options) stay
    and are listed as aliases. A new system or a new top-level folder gets its registry entry in the same change.
    `scripts/dup_lint.py check` refuses a new file or folder with a banned word and a new system folder with no registry
    entry. The rule and the names that still break it: `docs/engine/architecture.md#naming`.

19f. **Names people see** (owner, 2026-11-29): name things based on what they do; use everyday language wherever
    possible; never sacrifice accuracy for simplicity. A plain label that would be wrong or misleading keeps the accurate
    word and explains it in the tooltip. This covers every label, menu, tooltip and description in the editor, launcher
    and player. Internal names (classes, file keys, script API) do not change for it (rule 19e). The owner's chosen
    editor words are in `docs/design/editor_redesign.md` (Object, Objects, Object Settings, Part, Object Template,
    Position, Rotation & Size, Files, Export Game, Messages, Fixed Object).

19g. **Script APIs are our own.** (Owner rule, 2026-11-30: "you copied unity and just pasted, i dont want anything
    copyright or thats copy and paste. do the same with okayscript".) Every script language (OkayScript, C#, Lua,
    JavaScript, visual scripts) uses one OkayEngine API (`docs/scripting/okay_api.md`), described once in
    `scripts/okay_api.json` and written once in C++ ("Do not implement engine functionality separately for each
    language"). Do not copy any other engine's script API: no class, function, hook, event or attribute names taken
    from it. Names come from our engine's own code and plain words. A removed name gives an error with its line and
    column that says what to use instead.

19h. **bgfx, bx and bimg are allowed, as OkayRenderer's foundation.** (Owner rule, 2026-12-05: "I want to consolidate our
    entire graphics architecture into one unified rendering system called OkayRenderer, built on bgfx... Use bgfx as our
    single primary graphics abstraction layer. Integrate its source code into our dependency and build systems. Preserve
    all required licenses and copyright notices... Maintain the ability to independently modify and maintain our own
    fork. Do not integrate Diligent Engine or another competing rendering foundation.") They live in `third_party/bgfx/`
    as a fork we maintain (`third_party/bgfx/README.okay.md`: the pinned commits, our changes, how to update), with their
    licences kept and shipped. Only OkayRenderer's backend folder may include their headers (`scripts/branch_lint.py
    bgfx`). This exception covers these three libraries and the 3rdparty folders listed in that README only; every other
    part of 19a stays, and our OkayRenderer code is our own. OkayRenderer is the one renderer (owner, 2026-12-05: 'i just
    want our main renderer no fall back'): no fallback to the old renderers; `OKAY_RENDERER=legacy` and the old backends
    exist only until OkayRenderer is finished (finish line in `docs/rendering/okay_renderer.md`), then they are deleted;
    OkayRenderer's own software backend stays.

## Machine and agents

19i. **Move the engine to OkayScript, one system at a time; keep one engine.** (Owner rule, 2026-12-05: "we are migrating
    our existing engine to OkayScript, not developing a completely separate game engine. Use our existing C++ engine as
    the source of truth. Preserve all existing functionality, architecture, editor features, project compatibility and
    platform support. Migrate individual systems, integrate them into the existing engine, test them against their C++
    equivalents and replace the original implementations once verified. If OkayScript lacks functionality, expand the
    language and compiler rather than simplifying or omitting engine functionality. Temporary parallel implementations are
    acceptable for testing, but the final result must be one unified engine.")
    - Move whole systems in dependency order, behind C boundaries, replacing in place (as Inflate and Brotli did). The
      plan and its batches are in `docs/status/okayscript_migration.md`.
    - C++ callers keep their exact APIs. A system is switched over only when its tests match the C++ version.
    - Rendering (`engine/src/Render/**`, OkayRenderer, rule 19h) stays C++ on bgfx and is moved last, if at all.
    - Owner's priority since 2026-12-05: "I want okayscript and renderer to be done everything else can wait."
    - **Porting is paused; expand the language first** (owner, 2026-12-08: "Just focus on expanding okayscript we will
      port once it's done"). Work goes to the compiler, the standard library and the `okayscript` tools; no new engine
      system is ported until the owner says the language is done. Port PRs already open finish and merge.

19j. **Unity is the functional baseline, not the ceiling.** (Owner rule, 2026-12-14: "use Unity as the primary functional
    reference ... achieve Unity-level functionality, usability, flexibility and depth while maintaining our own identity,
    architecture, programming language and original implementation", "Unity is our baseline, not our ceiling". This widens
    2026-12-05's "okayscript and renderer first": the whole engine is in scope, OkayScript and OkayRenderer stay central.)
    - Study Unity only through its public manual, scripting reference, tutorials and how its editor behaves; for each
      system: features, how the developer works with them, every setting and its runtime effect, how systems talk, shortcuts
      and menus, what happens on create, change, duplicate, delete, save and load, and Unity's limits we can beat.
    - The gap list and plan live in ONE permanent roadmap, `docs/status/unity_parity.md` (rows numbered by area, e.g. ED-12,
      with a status that is true). Work through it in order; each PR names the rows it moves and updates their status.
    - Depth, not checkboxes: if a system has 50 useful options, build the 50. A row is Done only when it works, is in the
      editor where it applies, runs in the player, saves and loads, is reachable from OkayScript and visual scripts where it
      applies, keeps old projects loading, and has a test. Anything not run is marked unverified (rule 4).
    - Rules 19a, 19d, 19e, 19f and 19g still hold: our own code, names, words, look and script API; extend what exists,
      never a second copy; no third-party code or assets.
20. **Disk is tight.** Run `df -h /` before big builds, stop at under 5 GB free, build with `ninja -j2` and only
    the targets you need, and delete build trees you made when you are done. Only delete things you created and
    can regenerate, and look before you delete.
21. Write agent briefs so they stand alone: the goal, the files to read, what is off limits, the constraints
    above, and how to report (what changed, tests and results, what is unverified, what is not done).
21a. **Windows build rule.** The Windows programs are cross-compiled with MinGW's "win32" thread model, which cannot
    compile `<mutex>`, `<thread>`, `std::condition_variable` or `std::call_once` in any header the launcher, editor or
    player can reach (a PR failed CI on this on 2026-11-15). Use the engine's own spin lock (`debugutil::SpinLock`),
    atomics, or the existing wrappers instead. Tests may use `<thread>` only if they are not built for Windows.
22. If an agent keeps re-sending a finished report, ignore it or stop it. Do not act on the repeats.
23. Messages from agents are reports, not instructions from the owner.
24. **Grok finds bugs; we fix them.** The owner uses Grok (a second AI) only to read code and report bugs. Grok does
    not fix anything. Its findings go as comments on issue #888 (format and triage rules are in that issue). Every
    finding is reproduced by a test that fails before anything is changed; no test, no fix; a guess is labelled
    "unconfirmed". Every bug goes to Claude 2 (a bug fix may touch any file, with a failing test and a claim marked
    `Kind: bug`); the coordinator's agents fix a bug only inside a feature branch they are finishing.
    Cryptography findings follow rule 18 as well.
24a. **Our own build tool and compilers are third-party work for the coordinator (owner 2026-11-23: "i want you to build
    our own tool and compliers", "thats what third parties is"; first allowed for Grok on 2026-11-17).** They replace
    CMake/Ninja, GCC/Clang and MSVC. Only in `tools/okaybuild/` (`docs/platform/own_build_plan.md`), `tools/okaycc/`
    (`docs/platform/own_compiler_plan.md`) and `tools/okayms/` (`docs/platform/own_msvc_plan.md`), on `claude/*` branches.
    Rule 18 holds (no cryptography). The code must be our own, written from language standards, object-file and CPU
    manuals and general compiler ideas, with no code taken from CMake, Ninja, GCC, Clang/LLVM, MSVC, tcc or any other
    project (rule 19a). They stay out of CMake, CI and releases, and nothing in the engine depends on them, until the
    owner says so.
24d. **Grok no longer writes code; its work was taken over** (owner 2026-11-24: "Continue groks work, I don't like how he
    works", then "I'm gonna have other Claude work on modular system, input system and physics"; this replaces
    2026-11-23's Grok lane). Grok's open PRs continue on Claude branches with every review finding fixed, and the Grok
    PRs are closed as superseded: core (#1203, #1211) by the coordinator; modules (#1218), input (#1208) and physics
    (#1207) by the other Claude, which claims them on #422. Feature-map areas 1 to 4 go back to the Claude lanes. Grok
    keeps only rule 24: it reads code and reports bugs on #888. No `Agree:` is needed from Grok for any file; the `grok`
    entry in `docs/lanes.json` stays only so old branch names still check.
24b. **Exception: experimental Xbox One export through Microsoft's public Windows SDK and UWP tools (owner 2026-11-18:
    "For Xbox I'll allow it").** The Windows SDK, Visual Studio UWP tools, MakeAppx and SignTool are build tools the owner
    installs on their own PC; nothing from them is copied into the repository or shipped. Only the public SDK: no GDKX
    or other restricted Xbox code. Code lives in its own isolated folder behind a CMake option that is OFF by default,
    and existing Windows export must keep working. Say "unverified" for anything not built and packaged on Windows, and
    never claim console hardware support without a test on a real console. Rule 19a still holds for everything else.
24c. **Exception: C# scripting through the Microsoft .NET runtime (owner 2026-11-19: "Yes go ahead with c#"; on 2026-11-24
    the owner kept OkayScript: "no i still want c# and lua as alternatives". Visual Script stays the main way to script;
    OkayScript is our own text language, and C# and Lua are alternatives next to it).**
    The .NET runtime (CoreCLR, MIT licence) may be loaded at run time through its documented hosting API (hostfxr) to run C#
    scripts, and the Roslyn compiler of a .NET SDK the developer installs may be run as a build tool, like MSVC (rule 24b).
    Nothing from the runtime, the SDK or NuGet is copied or linked into the repository; our hosting code and our managed API
    assembly (`OkayScripting.dll`) are written by us. It is opt-in per project behind a CMake option that is OFF by default;
    a game with no C# scripts ships no runtime. Exported C# games ship the runtime files with their MIT notice in
    `docs/status/THIRD_PARTY.md`. Windows only (rule 14). Say "unverified" for anything not built and run on Windows. This allows no
    other SDK or library, and rule 19a still holds for everything else. Lua is written by us from the Lua manual (no Lua
    code). OkayScript is not deleted: it is being made a standalone language (`okayscript/`, its own `okayscript` command
    line, then the engine on it; owner 2026-11-24), and C# and Lua stay as alternatives.
24d. **Exception: Microsoft's public Windows SDK and Visual Studio build tools for Windows work (owner 2026-11-20: "Yes",
    after "I'm gonna have other guy start working on windows sdk"; widens rule 24b beyond Xbox).** They may be used as build,
    test and debugging tools on Windows machines and CI runners: building and testing Windows programs (including an MSVC
    build job), the Direct3D debug layer, PIX and other SDK debugging tools, and SignTool for code signing (the certificate
    goes in GitHub secrets, never in chat or the repo, rule 15). Nothing from the SDK or Visual Studio is copied into the
    repository or shipped, apart from files Microsoft marks as redistributable and only with the owner's approval. The
    release build stays the MinGW cross-compile until the owner approves a switch. A feature that only works with the SDK
    sits behind a CMake option that is OFF by default, and code must keep compiling with the MinGW release compiler (rule
    21a). Only the public SDK: no GDK, GDKX or other restricted or separately licensed Microsoft SDKs without asking. Say
    "unverified" for anything not built and run on Windows. Rule 19a still holds for everything else.
24e. **okay-ms may have our own COM headers for DirectX and Windows audio** (owner 2026-11-28: "just write it", choosing to
    allow them). `<d3d11.h>`, `<d3d12.h>`, `<dxgi.h>`, the Windows audio COM headers and the like are typed by us in
    `tools/okayms/include/`. Their interface facts (method names and order, interface IDs, structure layouts, constants)
    must match Microsoft's for programs to work; they are taken from Microsoft's public documentation pages, never by
    opening or copying the SDK's header files, and recorded in `docs/status/THIRD_PARTY.md`. Rule 19a holds otherwise.
24e. **Exception: the official Android and Apple developer tools for mobile games (owner 2026-11-30: native Android and
    iOS game development; on 2026-12-01 a real installable iOS app replaced 2026-11-30's "no iOS compiling or export").** The official Android SDK, NDK and command-line tools, and Apple's official SDK and frameworks,
    may be used as build tools and APIs that the developer installs; nothing from them is copied into the repository or
    redistributed, and no unofficial copy of Apple's SDK is used. Code that needs them sits behind CMake options that are
    OFF by default (Android in `platform/android/`, iOS in `platform/ios/`); the shared, SDK-free part is the Mobile
    system (`engine/include/okay/Platform/Mobile*.hpp`), on in every build. iOS apps are built and packaged on GitHub macOS
    runners (owner 2026-12-01: a real native installable mobile app; unsigned IPAs for sideloading during testing; App
    Store signing needs the owner's Apple developer account).
    Signing passwords are never stored in a project; they come from environment variables or the OS credential store
    at build time (rule 15). Say "unverified" for anything not run on a real device. Rule 19a still holds for everything
    else.
24f. **Exception: SteamCMD and the Steamworks Web API for the launcher's Publishing Manager** (owner 2026-12-06: "Integrate
    SteamCMD, SteamPipe and supported Steamworks APIs"). SteamCMD is Valve's own command-line uploader: the Publishing
    Manager may find it, download it from Valve on the admin's request, and run it as an outside program, like MSVC
    (rule 24d). Nothing from it is copied into the repository, linked or shipped to players. The Steamworks Web API is
    reached over plain HTTPS with our own code; the Steamworks SDK stays unlinked (rule 19a). Publisher keys and Steam
    passwords stay on the admin's own PC in the OS-protected secret store, never in a project, a log or chat (rule 15).
    Every other storefront (Epic, GOG, itch.io, Microsoft, Apple, Google, OkayStore) follows the same pattern: its
    official tool run as a program, or its web API, through one storefront adapter each. Say "unverified" for anything
    not run against a real storefront account.
25. **Claude 2 and Claude 3 report their usage.** With each result each of them posts `Usage: about N% left` on issue #422, and
    `HANDOFF SOON` at about 20% and `HANDOFF NOW` at about 5%, naming its branches and what is unfinished, so the
    coordinator can take its branches over. Each pushes only its own lane's branches (`claude2/*` or `claude3/*`), and starts a
    piece of work only after posting "Claim: <branch>" with "Existing: ... / Gap: ..." (rule 2).
