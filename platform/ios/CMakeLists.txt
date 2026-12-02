# iOS platform code (docs/platform/ios.md lists every part and its state). Owner, 2026-12-01: a real native, installable iOS app,
# built and packed on GitHub macOS runners (.github/workflows/ios-build.yml); unsigned .ipa files for sideloading while testing.
#
# On every host: the pure headers (no Apple headers) are an interface library, and with OKAY_BUILD_TESTS their tests run:
#   ios                the pure pieces over a fake host, the Info.plist and the .app / .ipa plans (tests/test_ios.cpp)
#   ios_sources        every Apple-free header compiles with -fsyntax-only, and the Objective-C++ files include only Apple
#                      system frameworks, the C / C++ standard library and our own headers (tests/check_ios_sources.py)
# With -DOKAY_BUILD_IOS=ON on a host (Linux, Windows, macOS): okay-ipa, the packer (tool/okay_ipa.cpp: <Name>.app and the .ipa).
# With CMake's iOS toolchain (CMAKE_SYSTEM_NAME iOS; tools/build_ios.sh): the Objective-C++ app library okay_ios (app/*.mm and
# the Metal RHI backend engine/src/Render/RHI/MetalDevice.mm), okay-ios-player, the player as an iOS app executable, and with
# -DOKAY_IOS_RUST_LIB=<libokay.a> okay-ios-app, the OkaySpace app (the Rust app in rust/) as an iOS app executable.

add_library(okay_ios_headers INTERFACE)
add_library(okay::ios_headers ALIAS okay_ios_headers)
target_include_directories(okay_ios_headers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

if(OKAY_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(test_ios tests/test_ios.cpp)
    target_link_libraries(test_ios PRIVATE okay::engine okay::platform okay::ios_headers)
    add_test(NAME ios COMMAND test_ios)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME ios_sources COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_ios_sources.py
                 ${CMAKE_SOURCE_DIR} ${CMAKE_CXX_COMPILER})
    endif()
endif()

if(OKAY_BUILD_IOS)
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        enable_language(OBJCXX)
        add_library(okay_ios STATIC
            app/IosAppDelegate.mm
            app/IosViewController.mm
            app/IosHost.mm
            app/IosAudio.mm
            app/IosGamepads.mm
            app/IosServices.mm
            ${CMAKE_SOURCE_DIR}/engine/src/Render/RHI/MetalDevice.mm)
        add_library(okay::ios ALIAS okay_ios)
        target_include_directories(okay_ios PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/app)
        target_link_libraries(okay_ios PUBLIC okay::engine okay::ios_headers)
        # Paths and the engine pick the iOS rules with it (Core/Paths.cpp: Apple's TargetConditionals would need an Apple header
        # there). The top-level CMakeLists.txt also sets it for every target of an iOS build.
        target_compile_definitions(okay_ios PUBLIC OKAY_PLATFORM_IOS=1)
        target_compile_options(okay_ios PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
        target_link_libraries(okay_ios PUBLIC
            "-framework UIKit" "-framework Foundation" "-framework QuartzCore" "-framework Metal" "-framework GameController"
            "-framework AudioToolbox" "-framework AVFoundation" "-framework CoreHaptics" "-framework UserNotifications"
            "-framework CoreLocation" "-framework Photos" "-framework PhotosUI" "-framework CoreMotion" "-framework Network" "-framework CoreBluetooth" "-framework Security"
            "-framework CoreFoundation" "-framework CoreGraphics" "-framework OpenGLES")   # OpenGLES: the GL renderer's types (it never starts on iOS)

        # The player as the iOS app's executable: player/main.cpp with main renamed (no copy), app/IosMain.mm's main() runs it
        # inside the shell. A plain executable: okay-ipa (built on the host) makes the .app around it.
        add_executable(okay-ios-player app/IosMain.mm ${CMAKE_SOURCE_DIR}/player/main.cpp ${CMAKE_SOURCE_DIR}/player/PlayerRun.cpp
                       ${CMAKE_SOURCE_DIR}/shared/PlatformDisplays.cpp)   # PlayerRun.cpp: the game run main.cpp calls
        set_source_files_properties(${CMAKE_SOURCE_DIR}/player/main.cpp PROPERTIES COMPILE_DEFINITIONS "main=okay_player_main")
        target_include_directories(okay-ios-player PRIVATE ${CMAKE_SOURCE_DIR}/shared)
        target_link_libraries(okay-ios-player PRIVATE okay::ios okay::engine okay_ui okay_ui_soft)
        target_compile_definitions(okay-ios-player PRIVATE OKAY_HAVE_OKAYUI=1)
        target_compile_options(okay-ios-player PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
        set_target_properties(okay-ios-player PROPERTIES MACOSX_BUNDLE OFF OUTPUT_NAME "OkaySpacePlayer"
                              RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

        # The OkaySpace app (Home, Games, Projects, Editor, Profile: rust/src/launcher_app) as the iOS app's executable "OkaySpace":
        # app/IosAppMain.mm starts the Rust app and runs one frame per display-link tick. The Rust crate comes in as a static
        # library built by cargo for this SDK's target (tools/build_ios.sh app: aarch64-apple-ios or aarch64-apple-ios-sim), and
        # okay_c (engine/src/CApi, added after this folder; CMake resolves the name when it generates) is the C interface it calls.
        set(OKAY_IOS_RUST_LIB "" CACHE FILEPATH "The Rust app as an iOS static library (libokay.a from cargo rustc --crate-type staticlib); empty = no okay-ios-app")
        if(OKAY_IOS_RUST_LIB)
            add_executable(okay-ios-app app/IosAppMain.mm)
            target_link_libraries(okay-ios-app PRIVATE okay::ios okay_c okay::engine okay_ui okay_ui_soft "${OKAY_IOS_RUST_LIB}")
            target_compile_options(okay-ios-app PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
            set_target_properties(okay-ios-app PROPERTIES MACOSX_BUNDLE OFF OUTPUT_NAME "OkaySpace"
                                  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
        endif()
    else()
        # okay-ipa: the packer (like okay-apk for Android). It needs no Apple tool, so it runs where the engine builds.
        add_executable(okay-ipa tool/okay_ipa.cpp)
        target_link_libraries(okay-ipa PRIVATE okay::engine okay::ios_headers)
        set_target_properties(okay-ipa PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    endif()
endif()
