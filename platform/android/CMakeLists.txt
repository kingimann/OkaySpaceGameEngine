# Android (OFF by default: -DOKAY_BUILD_ANDROID=ON). docs/platform/android.md.
#
# On the host (Linux or Windows): okay-apk (builds, signs, installs and starts an APK with the official SDK tools) and the
# tests of the pure parts. With the NDK's toolchain file (CMAKE_SYSTEM_NAME Android): libokayplayer.so, the game library
# that goes into the APK: the player (player/main.cpp, compiled here with main renamed; no copy) on our own backend
# (cmake/OkayPlatform.cmake adds platform/android/native to okay_platform), and with -DOKAY_ANDROID_RUST_LIB=<libokay.a>
# libokayapp.so, the OkaySpace app (the Rust app in rust/).
# The SDK and NDK are the developer's own install (tools/get_android_sdk.sh downloads them from Google into a cache outside
# the repository); nothing from them is in the repository or shipped by us.

add_library(okay_android INTERFACE)
add_library(okay::android ALIAS okay_android)
target_include_directories(okay_android INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

if(ANDROID)
    add_library(okay-android-player SHARED ${CMAKE_SOURCE_DIR}/player/main.cpp ${CMAKE_SOURCE_DIR}/shared/PlatformDisplays.cpp)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/player/main.cpp PROPERTIES COMPILE_DEFINITIONS "main=okay_player_main")
    target_include_directories(okay-android-player PRIVATE ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(okay-android-player PRIVATE okay::engine okay_ui okay_ui_soft)
    target_compile_definitions(okay-android-player PRIVATE OKAY_HAVE_OKAYUI=1)
    # ANativeActivity_onCreate lives in the static okay_platform library: keep it (nothing in the library refers to it).
    target_link_options(okay-android-player PRIVATE "-Wl,-u,ANativeActivity_onCreate" "-Wl,-z,max-page-size=16384")
    set_target_properties(okay-android-player PROPERTIES OUTPUT_NAME "okayplayer" LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # The OkaySpace app (the Rust app in rust/: Home, Games, Projects, Editor, Profile) as the NativeActivity library libokayapp.so
    # (okay-apk --lib puts it in the APK under the activity's library name). native/AndroidAppMain.cpp gives the glue's game thread
    # the Rust app instead of the player. The Rust crate comes in as a static library built by cargo for the ABI's target
    # (tools/build_android.sh --app); okay_c (engine/src/CApi, added after this folder) is the C interface it calls.
    set(OKAY_ANDROID_RUST_LIB "" CACHE FILEPATH "The Rust app as an Android static library (libokay.a from cargo rustc --crate-type staticlib); empty = no okay-android-app")
    if(OKAY_ANDROID_RUST_LIB)
        add_library(okay-android-app SHARED native/AndroidAppMain.cpp)
        target_link_libraries(okay-android-app PRIVATE okay_c okay::engine okay_ui okay_ui_soft "${OKAY_ANDROID_RUST_LIB}" log dl)
        target_link_options(okay-android-app PRIVATE "-Wl,-u,ANativeActivity_onCreate" "-Wl,-z,max-page-size=16384")
        set_target_properties(okay-android-app PROPERTIES OUTPUT_NAME "okayapp" LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    endif()
    return()
endif()

# okay-apk: the command line packer (and what the editor's Build window runs). okaycli::Child / Run start the SDK tools.
add_executable(okay-apk tool/okay_apk.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
target_include_directories(okay-apk PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tools/okay-cli ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(okay-apk PRIVATE cxx_std_17)
target_link_libraries(okay-apk PRIVATE okay::engine)   # the PNG writer (Core/ImageWrite) for the OkaySpace app's launcher icons
if(WIN32)
    target_link_libraries(okay-apk PRIVATE shell32 ole32)
endif()
set_target_properties(okay-apk PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(OKAY_BUILD_TESTS)
    add_executable(test_android tests/test_android.cpp)
    target_include_directories(test_android PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_android PRIVATE okay::engine)   # the PNG writer and reader for the launcher icon checks
    add_test(NAME android COMMAND test_android)
endif()
