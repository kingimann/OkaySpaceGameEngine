cmake_minimum_required(VERSION 3.16)
project(OkaySpaceGameEngine
    VERSION 2.904.1
    DESCRIPTION "A modern C++ game engine"
    LANGUAGES C CXX)   # C enabled for any C sources in the build

# Stamp the version into binaries (used by the editor's self-updater).
# The version string is only compiled into the editor and launcher (their targets
# add OKAY_ENGINE_VERSION), so a version bump doesn't change every file's compile
# flags and the release build's compiler cache keeps hitting.
include(${CMAKE_SOURCE_DIR}/cmake/OkayWinVersion.cmake)   # okay_win_version(): Windows exe name / version / manifest
set(OKAY_VERSION_DEFINE OKAY_ENGINE_VERSION="${PROJECT_VERSION}")
# The build's place on main (scripts/main_position.sh: git rev-list --count of the main commit it was built from), so the launcher can tell
# whether a release holds anything a running test build does not (launcher/UpdaterCore.hpp DecideOffer). release.yml and dev-build.yml set
# the OKAY_MAIN_COUNT environment variable; anything else (a local build) is 0 = not known. Only the launcher gets it.
set(OKAY_MAIN_COUNT "$ENV{OKAY_MAIN_COUNT}" CACHE STRING "This build's place on main (git rev-list --count); 0 = not known")
if(NOT OKAY_MAIN_COUNT MATCHES "^[0-9]+$")
    set(OKAY_MAIN_COUNT 0 CACHE STRING "This build's place on main (git rev-list --count); 0 = not known" FORCE)
endif()
set(OKAY_MAIN_DEFINE OKAY_MAIN_COUNT=${OKAY_MAIN_COUNT}ULL)

# ---- Global settings --------------------------------------------------
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(OKAY_BUILD_SANDBOX  "Build the sandbox demo game"       ON)
option(OKAY_BUILD_TESTS    "Build the unit tests"              ON)
option(OKAY_BUILD_LAUNCHER "Build the self-updating launcher"  ON)
option(OKAY_BUILD_EDITOR   "Build the desktop GUI editor" OFF)
option(OKAY_BUILD_INSTALLER "Build OkayInstaller's installation core (installer/core: a library and its tests; no engine link; docs/engine/okayinstaller_plan.md)" ON)
option(OKAY_ENABLE_TEST_HOOKS "Compile scripted input and screenshots (OKAY_TEST_SCRIPT, shared/TestHooks.hpp) into the launcher and editor for headless test runs. Never for a release." OFF)
option(OKAY_BUILD_PLAYER   "Build the standalone game player runtime" OFF)
option(OKAY_USE_SODIUM     "Authenticated packet encryption via libsodium"     ON)
option(OKAY_REQUIRE_SODIUM "RELEASE builds: configuring FAILS unless libsodium is found and OKAY_OWN_CRYPTO is OFF (never silently fall back to our own unreviewed crypto; CLAUDE.md rule 18)" OFF)
if(OKAY_ENABLE_TEST_HOOKS AND OKAY_REQUIRE_SODIUM)
    message(FATAL_ERROR "OKAY_ENABLE_TEST_HOOKS (scripted input) must never be on in a release build (OKAY_REQUIRE_SODIUM marks one)")
endif()
option(OKAY_OWN_CRYPTO    "Network encryption via our OWN okay::crypto instead of libsodium (UNREVIEWED; keep OFF in shipped builds)" OFF)
# The launcher and the editor are drawn by OkayUI only (our own UI toolkit; Dear ImGui left the repository on 2026-11-27).
option(OKAY_BUILD_OKAYUI_TESTS "Build the headless OkayUI software backend, its tests (behaviour, golden images, fuzz) and demo (small; needs OKAY_BUILD_TESTS)" ON)
# Our own model readers are the DEFAULT since 2026-11-17 (owner: "start switching them so i can test them out") and the ONLY
# model readers since 2026-11-24: Assimp was removed (branch claude/no-assimp-1; ufbx on 2026-11-23). A file our reader refuses
# fails the import with the reader's reason. OKAY_OWN_<FMT>=0 switches one format off (it is then not read). NDO stays OFF:
# that reader is a seam that refuses every file (.ndo is not supported: docs/content/model_readers.md, section Nendo). An existing build folder keeps the old OFF values in its CMakeCache.txt: configure a fresh one.
# Since 2026-11-23 (owner: "i want our stuff to be on by default, all of them") the last four readers (glTF 1.0, OpenGEX, MDL,
# Q3BSP), our own WAV decoder (since then the only WAV reader, no switch) and our own HTTP client (Linux; Windows uses WinHTTP) are ON by default too. Still OFF: NDO (a seam
# that refuses every file), OKAY_OWN_CRYPTO (owner rule 18) and OKAY_OWN_STACK (a dogfood switch releases refuse). The launcher and
# the editor are OkayUI only (2026-11-27; docs/ui/own_ui_toolkit.md sections 31 and 33).
option(OKAY_OWN_COLLADA   "Read .dae with our own Collada reader (OFF: .dae is not read; run-time env OKAY_OWN_COLLADA=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_3DS       "Read .3ds with our own 3DS reader (OFF: .3ds is not read; run-time env OKAY_OWN_3DS=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_BVH       "Read .bvh motion capture with our own BVH reader (OFF: the format is not read; run-time env OKAY_OWN_BVH=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_OFF       "Read .off meshes with our own OFF reader (OFF: the format is not read; run-time env OKAY_OWN_OFF=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_SMD       "Read .smd (Valve Studiomdl Data) with our own SMD reader (OFF: the format is not read; run-time env OKAY_OWN_SMD=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_MD5       "Read .md5mesh / .md5anim (id Tech 4 / Doom 3) with our own MD5 reader (OFF: the format is not read; run-time env OKAY_OWN_MD5=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_MS3D       "Read .ms3d (MilkShape 3D) with our own MS3D reader (OFF: the format is not read; run-time env OKAY_OWN_MS3D=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_ASE       "Read .ase (3ds Max ASCII Scene Export) with our own ASE reader (OFF: the format is not read; run-time env OKAY_OWN_ASE=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_BLEND     "Read .blend with our own Blender reader (OFF: .blend is not read; run-time env OKAY_OWN_BLEND=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_HTTP      "Our own HTTP/1.1 client (system OpenSSL loaded at run time): THE HTTP client on Linux (Windows uses WinHTTP). OFF leaves a Linux build with no HTTP client at all; no program starts curl (docs/platform/own_http.md)" ON)
option(OKAY_OWN_3MF       "Read .3mf with our own 3MF reader (OFF: the format is not read; run-time env OKAY_OWN_3MF=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_AMF       "Read .amf with our own AMF reader (OFF: the format is not read; run-time env OKAY_OWN_AMF=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_X3D       "Read .x3d with our own X3D reader (OFF: the format is not read; run-time env OKAY_OWN_X3D=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_DXF       "Read .dxf with our own DXF reader (OFF: the format is not read; run-time env OKAY_OWN_DXF=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_LWO       "Read .lwo with our own LWO reader (OFF: the format is not read; run-time env OKAY_OWN_LWO=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_MD2       "Read .md2 (Quake II models) with our own MD2 reader (OFF: the format is not read; run-time env OKAY_OWN_MD2=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_MD3       "Read .md3 (Quake III Arena models) with our own MD3 reader (OFF: the format is not read; run-time env OKAY_OWN_MD3=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_IRRMESH   "Read .irrmesh (Irrlicht meshes) with our own IRRMESH reader (OFF: the format is not read; run-time env OKAY_OWN_IRRMESH=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_B3D       "Read .b3d (Blitz3D models) with our own B3D reader (OFF: the format is not read; run-time env OKAY_OWN_B3D=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_X         "Read .x (DirectX models) with our own X reader (OFF: the format is not read; run-time env OKAY_OWN_X=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_AC3D     "Read .ac / .acc / .ac3d (AC3D models) with our own AC3D reader (OFF: the format is not read; run-time env OKAY_OWN_AC3D=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_OGRE     "Read .mesh.xml (OGRE XML meshes) with our own OGRE reader (OFF: the format is not read; run-time env OKAY_OWN_OGRE=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_XGL      "Read .xgl / .zgl (XGL scenes) with our own XGL reader (OFF: the format is not read; run-time env OKAY_OWN_XGL=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_IRR      "Read .irr (Irrlicht scenes) with our own IRR reader (OFF: the format is not read; run-time env OKAY_OWN_IRR=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_NFF      "Read .nff / .enff (Neutral File Format) with our own NFF reader (OFF: the format is not read; run-time env OKAY_OWN_NFF=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_IQM      "Read .iqm (Inter-Quake Models) with our own IQM reader (OFF: the format is not read; run-time env OKAY_OWN_IQM=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_COB      "Read .cob (Caligari trueSpace) with our own COB reader (OFF: the format is not read; run-time env OKAY_OWN_COB=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_NDO      "Read .ndo (Nendo; the reader is a header-only seam and refuses every file) with our own NDO reader (OFF: the format is not read; run-time env OKAY_OWN_NDO=0/1 and SetImportBackend override the build value)" OFF)
option(OKAY_OWN_MDC      "Read .mdc (Return to Castle Wolfenstein models) with our own MDC reader (OFF: the format is not read; run-time env OKAY_OWN_MDC=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_SIB      "Read .sib (Nevercenter Silo; worked out from one sample file) with our own SIB reader (OFF: the format is not read; run-time env OKAY_OWN_SIB=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_HMP      "Read .hmp (3D GameStudio HMP4, HMP5 and HMP7 terrain) with our own HMP reader (OFF: the format is not read; run-time env OKAY_OWN_HMP=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_CSM      "Read .csm (Character Studio motion capture) with our own CSM reader (OFF: the format is not read; run-time env OKAY_OWN_CSM=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_TER      "Read .ter (Terragen terrain) with our own Terragen reader (OFF: the format is not read; run-time env OKAY_OWN_TER=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_Q3D      "Read .q3o / .q3s (Quick3D) with our own Q3D reader (OFF: the format is not read; run-time env OKAY_OWN_Q3D=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_RAW      "Read .raw (plain triangle text) with our own RAW reader (OFF: the format is not read; run-time env OKAY_OWN_RAW=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_PMX      "Read .pmx (MikuMikuDance models) with our own PMX reader (OFF: the format is not read; run-time env OKAY_OWN_PMX=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_OGREBIN  "Read .mesh (OGRE binary meshes) with our own OGRE binary reader (OFF: the format is not read; run-time env OKAY_OWN_OGREBIN=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_ZAE      "Read .zae (COLLADA in a ZIP archive) with our own ZAE reader (OFF: the format is not read; run-time env OKAY_OWN_ZAE=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_XML      "Read .xml (an Irrlicht scene or mesh, COLLADA, XGL or OGRE XML, told apart by the root element) with our own readers (OFF: the format is not read; run-time env OKAY_OWN_XML=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_LXO      "Read .lxo (Modo objects) with our own LWO reader (OFF: the format is not read; run-time env OKAY_OWN_LXO=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_OPENGEX  "Read .ogex (Open Game Engine Exchange) with our own OpenGEX reader (OFF: the format is not read; run-time env OKAY_OWN_OPENGEX=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_MDL      "Read .mdl (Quake 1, Half-Life 1 and 3D GameStudio MDL3 / MDL4 / MDL5 / MDL7 models) with our own MDL reader (OFF: the format is not read; run-time env OKAY_OWN_MDL=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_Q3BSP    "Read .bsp / .pk3 (Quake III Arena maps) with our own Q3BSP reader (OFF: the format is not read; run-time env OKAY_OWN_Q3BSP=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_OWN_GLTF1    "Read glTF 1.0 files (.gltf / .glb of version 1) with our own glTF 1.0 reader (OFF: the format is not read; without it they are refused; run-time env OKAY_OWN_GLTF1=0/1 and SetImportBackend(\".gltf1\") override the build value)" ON)
option(OKAY_OWN_LWS      "Read .lws / .mot (LightWave scenes and motions) with our own LWS reader (OFF: the format is not read; run-time env OKAY_OWN_LWS=0/1 and SetImportBackend override the build value)" ON)
option(OKAY_BUILD_PLATFORM_SELFTEST "Build okay-platform-selftest: tries the own okay::platform backend (window, input, audio, pad, clipboard) and prints what worked. OFF by default" OFF)
option(OKAY_BUILD_TOOLS    "Build developer tools (texture generator, ...)"    OFF)
option(OKAY_BUILD_ANDROID "Android (platform/android, docs/platform/android.md): the APK packer okay-apk and its tests on the host; with the NDK's toolchain file (CMAKE_SYSTEM_NAME Android) the game library libokayplayer.so. Needs the Android SDK and NDK only for that; OFF by default" OFF)
if(ANDROID)
    # The NDK's toolchain: build only what goes into the APK (the engine, OkayUI's software painter, the player as a library).
    set(OKAY_BUILD_ANDROID ON CACHE BOOL "" FORCE)
    foreach(_okay_off OKAY_BUILD_TESTS OKAY_BUILD_LAUNCHER OKAY_BUILD_SANDBOX OKAY_BUILD_EDITOR OKAY_BUILD_PLAYER OKAY_BUILD_CLI
                      OKAY_BUILD_CONTENT_TOOL OKAY_BUILD_ACRULES_TOOL OKAY_BUILD_TOOLS OKAY_BUILD_XBOX_UWP OKAY_BUILD_PLATFORM_SELFTEST)
        set(${_okay_off} OFF CACHE BOOL "" FORCE)
    endforeach()
endif()
option(OKAY_BUILD_IOS "iOS (platform/ios, docs/platform/ios.md): on the host the IPA packer okay-ipa and the pure headers' tests; with CMake's iOS toolchain (CMAKE_SYSTEM_NAME iOS, Xcode on a Mac or a GitHub macOS runner) the app library and the player as an iOS app executable. OFF by default" OFF)
# CMake's own iOS support (-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos|iphonesimulator -DCMAKE_OSX_ARCHITECTURES=arm64;
# platform/ios/tools/build_ios.sh): build only what goes into the app (the engine, OkayUI's software painter, the player), as on
# Android. libsodium is off there too (no iOS build of it here). OKAY_PLATFORM_IOS tells the engine (Paths, the GL header) it is iOS.
set(OKAY_IOS FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(OKAY_IOS TRUE)
    set(OKAY_BUILD_IOS ON CACHE BOOL "" FORCE)
    set(CMAKE_MACOSX_BUNDLE OFF)   # CMake makes every iOS executable a bundle by default; okay-ipa builds the .app itself
    foreach(_okay_off OKAY_BUILD_TESTS OKAY_BUILD_LAUNCHER OKAY_BUILD_SANDBOX OKAY_BUILD_EDITOR OKAY_BUILD_PLAYER OKAY_BUILD_CLI
                      OKAY_BUILD_CONTENT_TOOL OKAY_BUILD_ACRULES_TOOL OKAY_BUILD_TOOLS OKAY_BUILD_XBOX_UWP OKAY_BUILD_PLATFORM_SELFTEST
                      OKAY_BUILD_INSTALLER OKAY_BUILD_OKAYUI_TESTS OKAY_USE_SODIUM)
        set(${_okay_off} OFF CACHE BOOL "" FORCE)
    endforeach()
    add_compile_definitions(OKAY_PLATFORM_IOS=1)
endif()
option(OKAY_BUILD_XBOX_UWP "EXPERIMENTAL, UNVERIFIED Xbox One Developer Mode (UWP) export: its tests, the editor entry and (on a UWP toolchain) the app. platform/xbox_uwp, docs/platform/xbox_uwp.md" OFF)

# ---- One switch to dogfood the whole own stack (docs/status/own_stack_rollout.md) -------------------------------------
# -DOKAY_OWN_STACK=ON marks a developer or CI dogfood build (OKAY_OWN_STACK_BUILD) and forces the model reader options in the
# list below ON, even when a cache says OFF. Our own okay::platform backend and OkayUI need no switch: since 2026-11-27 they are
# the only ones (SDL2 and Dear ImGui left the repository), and every OKAY_OWN_<FMT> reader is ON by default anyway. It changes
# only build DEFAULTS; the run-time variables (OKAY_OWN_<FMT>=0) still win. NOT turned on, ever, by this switch: our own
# cryptography (owner rule: needs an outside review first). OKAY_OWN_STACK_CRYPTO_TEST=ON (or that variable set to 1 in the environment at
# configure time) additionally turns on OKAY_OWN_CRYPTO, for TEST builds and the CI own-stack job only. Releases refuse both
# (scripts/check_release_own_stack.sh, called by scripts/build-windows-dist.sh and release.yml).
option(OKAY_OWN_STACK "Developer/CI dogfood build: marks the build and forces the model reader options ON (never crypto; see docs/status/own_stack_rollout.md). NEVER for releases" OFF)
option(OKAY_OWN_STACK_CRYPTO_TEST "With OKAY_OWN_STACK: ALSO use our own UNREVIEWED crypto (OKAY_OWN_CRYPTO). Test builds and CI only; releases refuse it" OFF)
if(NOT OKAY_OWN_STACK_CRYPTO_TEST AND "$ENV{OKAY_OWN_STACK_CRYPTO_TEST}" STREQUAL "1")
    set(OKAY_OWN_STACK_CRYPTO_TEST ON)
endif()
if(OKAY_OWN_STACK_CRYPTO_TEST AND NOT OKAY_OWN_STACK)
    message(FATAL_ERROR "OKAY_OWN_STACK_CRYPTO_TEST needs OKAY_OWN_STACK=ON (it is a test-build extra of the dogfood switch)")
endif()
if(OKAY_OWN_STACK)
    foreach(_f COLLADA 3DS BVH OFF SMD MD5 MS3D ASE BLEND 3MF AMF X3D DXF LWO MD2 MD3 IRRMESH B3D X)
        set(OKAY_OWN_${_f} ON)
    endforeach()
    if(OKAY_OWN_STACK_CRYPTO_TEST)
        set(OKAY_OWN_CRYPTO ON)
        message(WARNING "OkaySpace: OKAY_OWN_STACK_CRYPTO_TEST=ON uses our own UNREVIEWED crypto. Test build only: do not ship it")
    endif()
    message(STATUS "OkaySpace: OKAY_OWN_STACK=ON (dogfood build: model reader options forced ON; crypto ${OKAY_OWN_CRYPTO})")
endif()

if(MSVC)
    add_compile_options(/W4 /permissive- /bigobj)
    # Windows headers must not define min/max macros (Tween.hpp uses std::numeric_limits<T>::max()).
    add_compile_definitions(NOMINMAX)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
    # No fused multiply-add contraction: on a compiler or CPU target with FMA, GCC fuses a*b+c differently in the scalar and
    # the SSE code of the software renderer (TriangleSpan.hpp), so the two paths stop being bit for bit equal. Plain IEEE
    # float arithmetic keeps every path (and every machine) giving the same pixels.
    add_compile_options(-ffp-contract=off)
endif()

# Sanitizer build (GCC/Clang), used by CI's sanitizer job. Off by default, e.g.
#   cmake -DOKAY_SANITIZE=address,undefined,float-cast-overflow ...
# Findings abort instead of printing and carrying on. GCC's "undefined" group
# leaves out float-cast-overflow (1e30 cast to an int), so name it explicitly.
set(OKAY_SANITIZE "" CACHE STRING "Build with -fsanitize=<list> (e.g. address,undefined); empty = off")
if(OKAY_SANITIZE AND NOT MSVC)
    add_compile_options(-fsanitize=${OKAY_SANITIZE} -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${OKAY_SANITIZE} -fno-sanitize-recover=all)
endif()

# ---- OkayLink: our own linker for the MinGW cross build (opt-in, OFF; releases refuse it) ------------------------------
# -DOKAY_USE_OKAYLINK=ON links every program of a MinGW cross build with okay-link (tools/okayms, docs/platform/okaylink.md)
# instead of GNU ld: g++ is given -B<build>/okaylink-driver/, where a link named collect2 points at okay-link, and okay-link
# takes GNU ld's command line under that name. A developer test switch only, until the owner approves the switch (CLAUDE.md
# rules 17 and 19): a release build (OKAY_REQUIRE_SODIUM=ON) stops here, and scripts/check_release_own_stack.sh refuses it.
# Build okay-link first: sh tools/okayms/build.sh (or point OKAY_OKAYLINK_PATH at one).
option(OKAY_USE_OKAYLINK "MinGW cross build: link with our own linker OkayLink instead of GNU ld (developer test; releases refuse it)" OFF)
set(OKAY_OKAYLINK_PATH "${CMAKE_SOURCE_DIR}/tools/okayms/build/okay-link" CACHE FILEPATH "The okay-link program OKAY_USE_OKAYLINK uses")
if(OKAY_USE_OKAYLINK)
    if(NOT MINGW)
        message(FATAL_ERROR "OKAY_USE_OKAYLINK works only in the MinGW cross build (cmake/mingw-w64-x86_64.toolchain.cmake)")
    endif()
    if(OKAY_REQUIRE_SODIUM)
        message(FATAL_ERROR "OKAY_USE_OKAYLINK must never be on in a release build (OKAY_REQUIRE_SODIUM marks one): releases link with GNU ld")
    endif()
    if(NOT EXISTS "${OKAY_OKAYLINK_PATH}")
        message(FATAL_ERROR "OKAY_USE_OKAYLINK: ${OKAY_OKAYLINK_PATH} does not exist; build it with: sh tools/okayms/build.sh")
    endif()
    set(_okay_okaylink_dir "${CMAKE_BINARY_DIR}/okaylink-driver")
    file(MAKE_DIRECTORY "${_okay_okaylink_dir}")
    file(REMOVE "${_okay_okaylink_dir}/collect2")
    file(CREATE_LINK "${OKAY_OKAYLINK_PATH}" "${_okay_okaylink_dir}/collect2" SYMBOLIC)
    add_link_options("-B${_okay_okaylink_dir}/")
    message(WARNING "OkaySpace: OKAY_USE_OKAYLINK=ON links with our own linker (${OKAY_OKAYLINK_PATH}). Developer test build only: do not ship it")
endif()

# Enable testing up front so subdirectories (editor, tests) can register tests.
if(OKAY_BUILD_TESTS)
    enable_testing()
endif()

# ---- Baked-in account server -----------------------------------------
# The default account server URL + publishable API key are compiled into every binary so a shipped build is online by
# default with no key file on disk. They live in ONE plain file, config/public-account.json (see config/README.md: the
# publishable key is public by design; Supabase row-level security is what protects the data). Order, first one wins:
#   1. cmake -DOKAY_DEFAULT_ACCOUNT_URL=... -DOKAY_DEFAULT_ACCOUNT_KEY=...
#   2. the environment variables of the same names (CI sets them only from the optional repository variables)
#   3. config/public-account.json
# If none gives a value (file removed) the build still works, with no online features until a server is set through
# OKAY_ACCOUNT_SERVER / OKAY_ACCOUNT_API_KEY or account_server.txt / account_apikey.txt. Values are never printed.
set(OKAY_DEFAULT_ACCOUNT_URL "" CACHE STRING "Default account server URL compiled into builds (empty = from config/public-account.json)")
set(OKAY_DEFAULT_ACCOUNT_KEY "" CACHE STRING "Default account API key compiled into builds (empty = from config/public-account.json)")
set(_okay_acct_file "${CMAKE_CURRENT_SOURCE_DIR}/config/public-account.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_okay_acct_file}")
set(_okay_acct_url "")
set(_okay_acct_key "")
if(EXISTS "${_okay_acct_file}")
    file(READ "${_okay_acct_file}" _okay_acct_json)
    if(_okay_acct_json MATCHES "\"url\"[ \t\r\n]*:[ \t\r\n]*\"([^\"]*)\"")
        set(_okay_acct_url "${CMAKE_MATCH_1}")
    endif()
    if(_okay_acct_json MATCHES "\"key\"[ \t\r\n]*:[ \t\r\n]*\"([^\"]*)\"")
        set(_okay_acct_key "${CMAKE_MATCH_1}")
    endif()
endif()
set(_okay_acct_from "none")
if(OKAY_DEFAULT_ACCOUNT_URL OR OKAY_DEFAULT_ACCOUNT_KEY)
    set(_okay_acct_from "-D option")
elseif(NOT "$ENV{OKAY_DEFAULT_ACCOUNT_URL}" STREQUAL "" OR NOT "$ENV{OKAY_DEFAULT_ACCOUNT_KEY}" STREQUAL "")
    set(OKAY_DEFAULT_ACCOUNT_URL "$ENV{OKAY_DEFAULT_ACCOUNT_URL}")
    set(OKAY_DEFAULT_ACCOUNT_KEY "$ENV{OKAY_DEFAULT_ACCOUNT_KEY}")
    set(_okay_acct_from "environment")
elseif(_okay_acct_url OR _okay_acct_key)
    set(OKAY_DEFAULT_ACCOUNT_URL "${_okay_acct_url}")
    set(OKAY_DEFAULT_ACCOUNT_KEY "${_okay_acct_key}")
    set(_okay_acct_from "config/public-account.json")
endif()
if(OKAY_DEFAULT_ACCOUNT_URL)
    add_compile_definitions(OKAY_DEFAULT_ACCOUNT_URL="${OKAY_DEFAULT_ACCOUNT_URL}")
endif()
if(OKAY_DEFAULT_ACCOUNT_KEY)
    add_compile_definitions(OKAY_DEFAULT_ACCOUNT_KEY="${OKAY_DEFAULT_ACCOUNT_KEY}")
endif()
# Say what was set and where from (never a value).
if(OKAY_DEFAULT_ACCOUNT_URL)
    message(STATUS "Account server baked in: yes (from ${_okay_acct_from})")
else()
    message(STATUS "Account server baked in: NO (no default server; set OKAY_ACCOUNT_SERVER or account_server.txt at run time)")
endif()
if(OKAY_DEFAULT_ACCOUNT_URL AND NOT OKAY_DEFAULT_ACCOUNT_KEY)
    message(STATUS "Account API key baked in: NO")
endif()
# The updater reads releases ONLY from <account server>/storage/v1/object/public/releases/ (the programs never use GitHub,
# owner decision 2026-11-20). A release build (OKAY_REQUIRE_SODIUM=ON marks one) without that address would never update,
# so it stops here. scripts/check_no_github_runtime.py checks this guard is in place.
if(OKAY_REQUIRE_SODIUM AND NOT OKAY_DEFAULT_ACCOUNT_URL MATCHES "^https://[a-z0-9]+\\.supabase\\.co/?$")
    message(FATAL_ERROR "No update server for this release build: OKAY_DEFAULT_ACCOUNT_URL must be the https://<project>.supabase.co address "
                        "(config/public-account.json or the OKAY_DEFAULT_ACCOUNT_URL variable). Without it the programs could never update.")
endif()
# ---- Backend services switch (the move to AWS, docs/platform/okay_backend.md section 20) --------------------------
# config/backend.json says where each online service is served from ("supabase", "aws" or "both") and holds the PUBLIC AWS
# addresses (region, bucket names, the CloudFront address; never a key, config/README.md). Its values are baked in as one text,
# OKAY_DEFAULT_BACKEND_SERVICES ("storage=both;region=...;cdn=..."), read by okay::backend::LoadServices. Only plain characters
# are accepted (letters, digits, - . _ : /). Nothing is baked while every service is "supabase" and no AWS value is set, so the
# programs are exactly as before until the owner flips a switch.
set(_okay_backend_file "${CMAKE_CURRENT_SOURCE_DIR}/config/backend.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_okay_backend_file}")
set(_okay_backend_text "")
if(EXISTS "${_okay_backend_file}")
    file(READ "${_okay_backend_file}" _okay_backend_json)
    foreach(_k storage functions database auth region publicBucket privateBucket avatarsBucket cdn presignFunction)
        if(_okay_backend_json MATCHES "\"${_k}\"[ \t\r\n]*:[ \t\r\n]*\"([A-Za-z0-9._:/-]*)\"")
            set(_v "${CMAKE_MATCH_1}")
            if(NOT _v STREQUAL "" AND NOT _v STREQUAL "supabase")
                string(APPEND _okay_backend_text "${_k}=${_v};")
            endif()
        endif()
    endforeach()
endif()
if(_okay_backend_text)
    add_compile_definitions(OKAY_DEFAULT_BACKEND_SERVICES="${_okay_backend_text}")
    message(STATUS "Backend services baked in from config/backend.json: ${_okay_backend_text}")
else()
    message(STATUS "Backend services: every service on Supabase (config/backend.json)")
endif()
# Hosted password-reset page (supabase/auth-pages/reset-password, docs/online/password-reset.md).
# Empty = not configured; the launcher then says so when it sends a reset email.
set(OKAY_DEFAULT_PASSWORD_RESET_URL "" CACHE STRING "URL of the hosted password-reset page, sent to Supabase as redirect_to")
if(OKAY_DEFAULT_PASSWORD_RESET_URL)
    add_compile_definitions(OKAY_DEFAULT_PASSWORD_RESET_URL="${OKAY_DEFAULT_PASSWORD_RESET_URL}")
endif()
# Default voice server for launcher calls ("host" or "host:port" of a running
# okayspace-relay; see docs/online/relay.md). Empty = players set one in Settings > Chat.
set(OKAY_DEFAULT_VOICE_RELAY "" CACHE STRING "Default voice relay (host[:port]) compiled into the launcher")
if(OKAY_DEFAULT_VOICE_RELAY)
    add_compile_definitions(OKAY_DEFAULT_VOICE_RELAY="${OKAY_DEFAULT_VOICE_RELAY}")
endif()
# Anti-cheat (opt-in, docs/online/anticheat.md): the ed25519 PUBLIC keys accepted on a
# build's Data/manifest.json, as hex, comma-separated (e.g. the release key, then
# the dev key). Public keys only; the private keys never go near CMake. Empty =
# none built in (a signature is checked but not its signer).
#  * OKAY_AC_TRUSTED_KEYS: the launcher's, which it applies to the official game.
#  * OKAY_AC_PLAYER_TRUSTED_KEYS: the player's. A player with keys refuses every
#    game not signed by them, so the general runtime (which runs anyone's
#    games) has none; set it only for a player that ships your own signed games.
set(OKAY_AC_TRUSTED_KEYS "" CACHE STRING "Anti-cheat: the launcher's trusted ed25519 public keys (hex, comma-separated)")
set(OKAY_AC_PLAYER_TRUSTED_KEYS "" CACHE STRING "Anti-cheat: the player's trusted ed25519 public keys (only for a player of your own signed games)")
include(${CMAKE_SOURCE_DIR}/cmake/OkayAntiCheatKeys.cmake)
okay_ac_check_trusted_keys("${OKAY_AC_TRUSTED_KEYS}")          # exactly 64 hex digits per key, or configure fails
okay_ac_check_trusted_keys("${OKAY_AC_PLAYER_TRUSTED_KEYS}")
# OkayAntiCheat rule packs (docs/online/okay_anticheat.md section 12.2): the ed25519 PUBLIC keys a remotely updated rule pack
# must be signed with. Empty = none built in: every pack is refused (the built-in rules stay), except that a build with none
# takes OKAY_AC_RULES_KEY from the environment (a developer build). Release: the repository variable OKAY_AC_RULES_KEYS.
set(OKAY_AC_RULES_KEYS "" CACHE STRING "Anti-cheat: ed25519 public keys (hex, comma-separated) that rule packs must be signed with")
okay_ac_check_trusted_keys("${OKAY_AC_RULES_KEYS}")
# Signed releases (docs/release/updater.md): the ed25519 PUBLIC keys that must have signed
# the release index (versions.json.sig) before the launcher or editor will install
# anything from it: the current key, and during a rotation the next one too.
# Empty = none built in: an unsigned index is accepted (the transition for feeds
# nobody has signed yet; set it once the first signed publish is out).
set(OKAY_UPDATE_TRUSTED_KEYS "" CACHE STRING "Updater: ed25519 public keys (hex, comma-separated) that must sign versions.json (empty = unsigned feeds still accepted)")
okay_ac_check_trusted_keys("${OKAY_UPDATE_TRUSTED_KEYS}")      # same rule: exactly 64 hex digits per key, or configure fails
# The salt of the anti-cheat hardware hash (engine/include/okay/AntiCheat/AntiCheatHardware.hpp): give your
# deployment its own so its hashes can't be matched with another's. Not a secret.
set(OKAY_AC_HW_SALT "" CACHE STRING "Anti-cheat: hardware hash salt (empty = the built-in default)")
if(OKAY_AC_HW_SALT)
    string(FIND "${OKAY_AC_HW_SALT}" "\"" _okay_ac_q)
    string(FIND "${OKAY_AC_HW_SALT}" "\\" _okay_ac_b)
    if(NOT _okay_ac_q EQUAL -1 OR NOT _okay_ac_b EQUAL -1)
        message(FATAL_ERROR "OKAY_AC_HW_SALT can't contain quotes or backslashes")
    endif()
    add_compile_definitions(OKAY_AC_HW_SALT="${OKAY_AC_HW_SALT}")
endif()

# ---- The engine library ----------------------------------------------
# Engine modules (docs/design/modular_gameplay_contracts.md): read engine/modules/*/module.okaymodule. Stage 0 only groups
# files and labels tests (ctest -L module:<name>); the build itself is unchanged.
# ---- OkayScript: the engine-independent scripting language (library, CLI, tests) ----
# Before the engine: the engine's OkayScriptVM links okayscript_lang (its lexer lives there).
# Test shards (-DOKAY_TEST_SHARD=K/N, CI only): included before the first folder that adds tests. Empty (default): does nothing.
include(${CMAKE_SOURCE_DIR}/cmake/OkayTestShard.cmake)
add_subdirectory(okayscript)
# ---- OkayInstaller: the installation core (manifest, journal and transactions, detection, preflight, downloads) ----
# Independent of the engine, launcher and editor (docs/engine/okayinstaller_plan.md).
if(OKAY_BUILD_INSTALLER AND NOT EMSCRIPTEN)   # (the web build has no installs)
    add_subdirectory(installer/core)
    # The Windows backend (stage 2): pure decisions on every platform, Win32 calls on Windows only.
    add_subdirectory(installer/windows)
    # The SDK and dependency manager (stage 5): providers that detect development tools and point to their official pages.
    add_subdirectory(installer/sdk)
    # OkayConsole's system services (docs/platform/okayconsole.md "System services"): power, start at sign-in, the
    # boot-loop guard, the escape holds and notifications. Builds on the installer's registry and command-line code.
    add_subdirectory(console/system)
endif()

# ---- OkayInput core: the input library with no engine link (docs/engine/input_plan.md section 7, stage 4) ----
# Before the engine: okay_engine links okay_input PUBLIC and fills in its seams (storage, accessibility, controllers).
add_subdirectory(okayinput)
include(${CMAKE_SOURCE_DIR}/cmake/OkayModules.cmake)
# Engine systems written in OkayScript, each with its C++ version kept as the fallback (docs/status/okayscript_migration.md).
include(${CMAKE_SOURCE_DIR}/cmake/OkayScriptSystems.cmake)
okay_modules_read()
# OkayRenderer's foundation: bgfx, bx and bimg, our maintained fork (third_party/bgfx/README.okay.md). Off on the web,
# Android and iOS builds until their settings are compiled and tried there (docs/rendering/okay_renderer.md).
if(EMSCRIPTEN OR ANDROID OR OKAY_IOS OR APPLE)
    set(_okay_bgfx_default OFF)
else()
    set(_okay_bgfx_default ON)
endif()
option(OKAY_RENDERER_BGFX "OkayRenderer's GPU backends (bgfx: Direct3D 11/12, Vulkan, OpenGL, Metal). OFF: OkayRenderer has the software renderer only" ${_okay_bgfx_default})
if(OKAY_RENDERER_BGFX)
    add_subdirectory(third_party/bgfx)
endif()
add_subdirectory(engine)
# OkayInput's test tool okay-input-cli (stage 6): needs okay_platform, which engine/ makes.
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(tools/okay-input-cli)
endif()

# ---- OkayUI (our own immediate-mode UI toolkit) -----------------------
# Added before the editor and tests so both can link okay::ui.
# Skip OkayUI on Emscripten/WebGL: the web player links only okay::engine, and the
# toolkit includes a Direct3D 11 backend that can't compile to WASM.
# The OkaySpace app's browser test version (OKAY_BUILD_WEB_APP, Emscripten only; web/app/, scripts/build-web-app.sh) is the one
# web build that takes OkayUI: its Direct3D 11 files compile to nothing off Windows, and it draws with the OpenGL painter on
# WebGL 2.
option(OKAY_BUILD_WEB_APP "Emscripten: build OkayUI and the Engine C interface (okay_c) for the app's browser test version" OFF)
if(((OKAY_BUILD_EDITOR OR OKAY_BUILD_PLAYER OR OKAY_BUILD_LAUNCHER OR OKAY_BUILD_TESTS OR ANDROID OR OKAY_IOS) AND NOT EMSCRIPTEN)
   OR (EMSCRIPTEN AND OKAY_BUILD_WEB_APP))
    add_subdirectory(okayui)
endif()

# ---- okay_editor_core: the editor's model without a window or ImGui (docs/feature_map/09-editor.md) ----
# One library for the editor's state and the code around it that draws nothing: the scene, selection, undo, Play and Stop,
# prefab mode, the editor's automation commands, the menus' shared actions, the Inspector's model, the Project panel's
# file operations, the project upgrade, autosave and recovery. The desktop editor, the okay program, the tests and (later)
# the mobile app link it instead of each listing the files. No ImGui, no <thread>/<mutex> in its headers, and nothing that
# starts another program: the Claude Code backend (AutomationClaudeCode.cpp), Build Game, Git and the Android build stay
# with the programs that use them. A host that shows file dialogs hands EditorState::onObjectsRebuilt their cancel.
add_library(okay_editor_core STATIC
    editor/EditorState.cpp editor/AutomationEditor.cpp editor/AutomationVs.cpp editor/AutomationOps.cpp
    editor/AutomationModeling.cpp editor/AutomationModelBuild.cpp editor/AutomationModelInspect.cpp
    editor/AutomationModelMaterial.cpp editor/AutomationModelOrganic.cpp editor/AutomationModelGameReady.cpp editor/AutomationModelRecipe.cpp editor/AutomationModelModifiers.cpp editor/AutomationModelCurves.cpp editor/AutomationModelGeometry.cpp
    editor/MenuActions.cpp editor/InspectorModel.cpp editor/PrefabEdit.cpp editor/ProjectBrowser.cpp editor/ProjectUpgrade.cpp
    # header-only parts, listed so they show with the library: the template table, the Visual Script model, the Scene
    # view's maths, the toolbar, the scene's undo commands, recovery, autosave
    editor/TemplateTable.hpp editor/VisualScriptModel.hpp editor/SceneViewCore.hpp editor/ToolbarModel.hpp editor/ToolbarState.hpp
    editor/SceneUndo.hpp editor/DocRecovery.hpp editor/AutosaveModel.hpp)
target_include_directories(okay_editor_core PUBLIC ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
target_link_libraries(okay_editor_core PUBLIC okay::engine okayscript::lang)
target_compile_features(okay_editor_core PUBLIC cxx_std_17)
if(EMSCRIPTEN OR ANDROID)   # nothing links it there yet (the mobile app will): not built by default, so those builds stay as they were
    set_target_properties(okay_editor_core PROPERTIES EXCLUDE_FROM_ALL ON)
endif()

# ---- Sample game ------------------------------------------------------
if(OKAY_BUILD_SANDBOX)
    add_subdirectory(sandbox)
endif()

# ---- Self-updating launcher ------------------------------------------
if(OKAY_BUILD_LAUNCHER)
    add_subdirectory(launcher)
    add_subdirectory(console)   # OkayConsole: the fullscreen, controller-first home for a TV, shipped beside the launcher
    if(OKAY_AC_TRUSTED_KEYS AND TARGET okayspace-launcher)
        target_compile_definitions(okayspace-launcher PRIVATE OKAY_AC_TRUSTED_KEYS="${OKAY_AC_TRUSTED_KEYS}")
    endif()
    if(OKAY_UPDATE_TRUSTED_KEYS AND TARGET okayspace-launcher)
        target_compile_definitions(okayspace-launcher PRIVATE OKAY_UPDATE_TRUSTED_KEYS="${OKAY_UPDATE_TRUSTED_KEYS}")
    endif()
endif()

# ---- Feature examples -------------------------------------------------
if(OKAY_BUILD_SANDBOX)
    add_subdirectory(examples)
endif()

# ---- OkayInstaller, the program ----------------------------------------
# OkayInstaller.exe (docs/engine/okayinstaller_plan.md stage 3): the window on OkayUI and the unattended command line, over the
# core and the Windows backend above. After OkayUI, which its window needs (without OkayUI only its library and tests build), and
# before the editor, whose File > Game Installer... builds games' installers with it (stage 4).
if(OKAY_BUILD_INSTALLER AND NOT EMSCRIPTEN)
    add_subdirectory(installer/app)
endif()

# ---- Desktop GUI editor ----------------------------------------------
if(OKAY_BUILD_EDITOR)
    add_subdirectory(editor)
    if(OKAY_UPDATE_TRUSTED_KEYS AND TARGET okay-editor)
        target_compile_definitions(okay-editor PRIVATE OKAY_UPDATE_TRUSTED_KEYS="${OKAY_UPDATE_TRUSTED_KEYS}")
    endif()
endif()

# ---- Browser program --------------------------------------------------
# Our own browser (system "Browser", docs/platform/browser_plan.md): pages with our page engine and OkaySpace web games
# run natively by the player. On whenever OkayUI is built (it returns quietly otherwise).
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(browser)
    add_subdirectory(tools/sitecheck)   # Site check (okay-sitecheck): real sites through our own browser, failures ranked
endif()

# ---- Script Editor program --------------------------------------------
# The script editor in a window of its own (system "Script Editor", shared/ScriptIdeApp: the editor shows the same one). On
# whenever OkayUI is built (it returns quietly otherwise).
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(scripteditor)
endif()

# ---- OkayInput.exe, the controller app ---------------------------------
# OkayInput stage 7 (docs/engine/input_plan.md section 13.6): the model and its tests always; the window whenever OkayUI is
# built (it returns quietly otherwise). After okayinput/ and engine/ (okay_input, okay_platform).
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(okayinputapp)
endif()

# ---- Visual Script program --------------------------------------------
# The Visual Script editor in a window of its own (system "Visual Script", shared/VisualScriptApp: the editor shows the same one).
# On whenever OkayUI is built (it returns quietly otherwise).
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(visualscript)
endif()

# ---- Standalone game player ------------------------------------------
# The editor's "Build Game" ships this runtime, so build it alongside the editor.
if(OKAY_BUILD_PLAYER OR OKAY_BUILD_EDITOR)
    add_subdirectory(player)
    if(OKAY_AC_PLAYER_TRUSTED_KEYS AND TARGET okay_player_run)   # the game run (player/PlayerRun.cpp) checks the keys
        target_compile_definitions(okay_player_run PRIVATE OKAY_AC_TRUSTED_KEYS="${OKAY_AC_PLAYER_TRUSTED_KEYS}")
    elseif(OKAY_AC_PLAYER_TRUSTED_KEYS AND TARGET okay-player)   # the web player compiles it into itself
        target_compile_definitions(okay-player PRIVATE OKAY_AC_TRUSTED_KEYS="${OKAY_AC_PLAYER_TRUSTED_KEYS}")
    endif()
endif()

# ---- Content delivery tool (docs/release/content_delivery.md) ----------------
# okay-content: make-manifest / verify / sync / status / rollback for the signed game content that an exported game can download.
# Tiny (crypto + our own HTTP layer only); it is what scripts/publish-content.sh calls and what the owner uses to test a content folder.
option(OKAY_BUILD_CONTENT_TOOL "Build the okay-content command-line tool" ON)
if(OKAY_BUILD_CONTENT_TOOL AND NOT EMSCRIPTEN)
    add_executable(okay-content tools/okay-content/main.cpp)
    target_compile_features(okay-content PRIVATE cxx_std_17)
    target_include_directories(okay-content PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(okay-content PRIVATE okay::crypto)
    if(WIN32)
        target_link_libraries(okay-content PRIVATE winhttp ws2_32)
    elseif(OKAY_OWN_HTTP AND NOT APPLE)
        target_compile_definitions(okay-content PRIVATE OKAY_OWN_HTTP=1)
        find_package(Threads REQUIRED)
        target_link_libraries(okay-content PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    endif()
    set_target_properties(okay-content PROPERTIES OUTPUT_NAME "okay-content")
endif()

# ---- okayac-rules: build, sign and check OkayAntiCheat rule packs (docs/online/okay_anticheat.md section 12.2) ----
# Linked to the engine only for its Ed25519 (libsodium in every release, rule 18); the rest is header-only.
option(OKAY_BUILD_ACRULES_TOOL "Build the okayac-rules command-line tool" ON)
if(OKAY_BUILD_ACRULES_TOOL AND NOT EMSCRIPTEN)
    add_executable(okayac-rules tools/okayac-rules/main.cpp)
    target_compile_features(okayac-rules PRIVATE cxx_std_17)
    target_include_directories(okayac-rules PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(okayac-rules PRIVATE okay::engine)
    set_target_properties(okayac-rules PROPERTIES OUTPUT_NAME "okayac-rules")
endif()

# ---- okay: the engine's command line (tools/okay-cli) -------------------------
# new / open / play / run / build / export / test / info / doctor, project / scene / script / vs / asset (wrapping the
# engine's and editor's own code: Content.cpp), completion, okay engine build (the editor, launcher and player from an
# engine checkout), and version control with the person's own git underneath
# (okay vc ...; scenes and prefabs merge and diff through SceneMerge / SceneDiff as git's drivers). Built by default.
# okay_cli_lib holds everything but main() so tests/test_okay_cli.cpp checks the same code.
option(OKAY_BUILD_CLI "Build the okay command-line program" ON)
if(OKAY_BUILD_CLI AND NOT EMSCRIPTEN)
    add_library(okay_cli_lib STATIC tools/okay-cli/Cli.cpp tools/okay-cli/CommandTable.cpp tools/okay-cli/Vc.cpp tools/okay-cli/Engine.cpp tools/okay-cli/Content.cpp
                tools/okay-cli/Backend.cpp   # okay backend status / migrate (OkayBackend's provider switch, the move to AWS)
                tools/okay-cli/Git.cpp tools/okay-cli/Process.cpp
                tools/okay-cli/CommandInput.cpp tools/okay-cli/CommandJob.cpp   # typed lines (shared with the launcher's page) and okay run inside a window
                tools/okay-cli/AutomationCli.cpp)   # the automation commands that are okay commands (project, assets, checks, build)
    target_include_directories(okay_cli_lib PUBLIC ${CMAKE_SOURCE_DIR}/tools/okay-cli
                               PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(okay_cli_lib PUBLIC okay_editor_core okay::engine)   # the editor's own import and project upgrade, no copy
    target_compile_definitions(okay_cli_lib PRIVATE ${OKAY_VERSION_DEFINE})
    # okay mcp / okay automation (tools/okay-cli/Automation.cpp) run the automation commands on the editor's own state with
    # no window, so the program also builds the editor's EditorState and its automation commands (the editor links them itself).
    add_executable(okay_cli tools/okay-cli/main.cpp tools/okay-cli/Automation.cpp
                   editor/AutomationClaudeCode.cpp)   # the AI agent's Claude Code backend (starts a program: not in okay_editor_core)
    target_include_directories(okay_cli PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(okay_cli PRIVATE okay_cli_lib okay_editor_core)
    if(WIN32)
        okay_win_version(okay_cli "OkaySpace command line" "okay.exe")
    endif()
    # bin/: beside the editor and the player, where build-windows-dist.sh copies it from and the editor's Connect to Claude looks.
    set_target_properties(okay_cli PROPERTIES OUTPUT_NAME "okay" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    # The Command Line panel (shared/CommandLinePanel.hpp): okay typed into a window, run inside the program (CommandJob.hpp),
    # drawn with OkayUI. The editor links it (View > Panels > Command Line); tests/test_command_line_panel.cpp checks it.
    if(TARGET okay_ui)
        add_library(okay_cli_panel STATIC shared/CommandLinePanel.cpp)
        target_include_directories(okay_cli_panel PUBLIC ${CMAKE_SOURCE_DIR}/shared)
        target_link_libraries(okay_cli_panel PUBLIC okay_cli_lib okay_ui)
        target_compile_features(okay_cli_panel PUBLIC cxx_std_17)
    endif()
endif()

# ---- Developer tools (opt-in) ----------------------------------------
if(OKAY_BUILD_PLATFORM_SELFTEST AND NOT EMSCRIPTEN)
    add_subdirectory(tools/platform_selftest)
endif()
if(OKAY_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

# ---- Reference relay (NAT traversal) ---------------------------------
# A tiny console UDP forwarder; no graphics deps, always built — except on
# Emscripten/WebGL, where raw UDP sockets don't exist in the browser sandbox.
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(relay)
endif()

# ---- okay-texture: command line texture tool (mips, atlas, compress), no graphics deps -----
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(tools/okaytexture)
endif()

# ---- okay-render-bench: the renderer benchmark (docs/rendering/benchmarks.md) -------------------------------------------
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)
    add_subdirectory(tools/render_bench)
endif()

# ---- Xbox One Developer Mode export (experimental, OFF by default) -----
# iOS: always added so its pure, Apple-free headers are tested on Linux; the Objective-C++ app and the player only on an iOS toolchain.
add_subdirectory(platform/ios)
if(OKAY_BUILD_XBOX_UWP)
    add_subdirectory(platform/xbox_uwp)
endif()

# ---- Android (OFF by default; on with the NDK's toolchain file) -----------
if(OKAY_BUILD_ANDROID)
    add_subdirectory(platform/android)
    # The Android game library compiles player/main.cpp (main renamed to okay_player_main); the game run it calls is
    # player/PlayerRun.cpp (split out of main.cpp), so it is compiled into the library here too.
    if(TARGET okay-android-player)
        target_sources(okay-android-player PRIVATE ${CMAKE_SOURCE_DIR}/player/PlayerRun.cpp)
    endif()
endif()

# ---- Engine C interface (okay_c: okay/CApi/okay.h) -----------------------
# What programs in other languages link to run on the engine (the Rust library in rust/). Built whenever its parts are.
add_subdirectory(engine/src/CApi)

# ---- Tests ------------------------------------------------------------
if(OKAY_BUILD_TESTS)
    add_subdirectory(tests)
endif()
