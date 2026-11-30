# OkayInstaller stage 5: the SDK and dependency manager (docs/engine/okayinstaller_plan.md stage 5 and section 8;
# docs/engine/okayinstaller_app.md section 11). Providers detect the Windows SDK, Visual Studio's C++ tools (vswhere), MinGW-w64,
# Emscripten and (detected / not detected only) the Microsoft GDK, and read the mobile tools' sdks.json. Detection only: it
# never downloads, redistributes or installs an SDK. Reuses platform/xbox_uwp's header-only Xbox SDK check and vswhere parser.
add_library(okayinstall_sdk STATIC
    src/Sdk.cpp
    src/Providers.cpp
    src/MobileSeam.cpp
    src/Host.cpp
)
target_include_directories(okayinstall_sdk PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/platform/xbox_uwp)
target_include_directories(okayinstall_sdk PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(okayinstall_sdk PUBLIC okayinstall_windows)
target_compile_features(okayinstall_sdk PUBLIC cxx_std_17)
find_package(Threads)
if(TARGET Threads::Threads)
    target_link_libraries(okayinstall_sdk PUBLIC Threads::Threads)   # XboxAsyncProbe.hpp (pulled in by XboxSdkProbe.hpp) on POSIX
endif()
add_library(okayinstall::sdk ALIAS okayinstall_sdk)

if(OKAY_BUILD_TESTS AND NOT WIN32)
    # Every provider with a fake registry snapshot, a fake folder tree, a fake PATH and fake vswhere JSON (found, missing, too
    # old, several versions, broken data); the sdks.json reader (good, unknown version, damaged); the report and its JSON.
    add_executable(test_installer_sdk tests/test_installer_sdk.cpp)
    target_include_directories(test_installer_sdk PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/installer/core/tests)
    target_link_libraries(test_installer_sdk PRIVATE okayinstall_sdk)
    add_test(NAME installer_sdk COMMAND test_installer_sdk)
    set_tests_properties(installer_sdk PROPERTIES TIMEOUT 120)
endif()
