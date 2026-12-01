# iOS platform code. WRITTEN, NOT COMPILED HERE (owner, 2026-11-30: "i dont want ios to be compiled, i want to be able to add ios
# features into the engine"; no export, no Xcode project, no packaging). docs/platform/ios.md lists every part and its state.
#
# On every host: the pure headers (no Apple headers) are an interface library, and with OKAY_BUILD_TESTS their tests run:
#   ios                the pure pieces over a fake host (tests/test_ios.cpp)
#   ios_sources        every Apple-free header compiles with -fsyntax-only, and the Objective-C++ files include only Apple
#                      system frameworks, the C / C++ standard library and our own headers (tests/check_ios_sources.py)
# Only with -DOKAY_BUILD_IOS=ON AND an iOS toolchain (CMAKE_SYSTEM_NAME iOS, i.e. a Mac with Xcode): the Objective-C++ app
# library okay_ios (app/*.mm and the Metal RHI backend engine/src/Render/RHI/MetalDevice.mm). Never built so far.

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
        # Paths and the engine pick the iOS rules with it (Core/Paths.cpp: Apple's TargetConditionals would need an Apple header there).
        target_compile_definitions(okay_ios PUBLIC OKAY_PLATFORM_IOS=1)
        target_compile_options(okay_ios PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
        target_link_libraries(okay_ios PUBLIC
            "-framework UIKit" "-framework Foundation" "-framework QuartzCore" "-framework Metal" "-framework GameController"
            "-framework AudioToolbox" "-framework AVFoundation" "-framework CoreHaptics" "-framework UserNotifications"
            "-framework CoreLocation" "-framework Photos" "-framework CoreMotion" "-framework Network" "-framework CoreBluetooth" "-framework Security")
    else()
        message(STATUS "OKAY_BUILD_IOS is ON, but this is not an iOS toolchain (CMAKE_SYSTEM_NAME ${CMAKE_SYSTEM_NAME}): the iOS app "
                       "library is written, not compiled here. Only its pure headers' tests are built.")
    endif()
endif()
