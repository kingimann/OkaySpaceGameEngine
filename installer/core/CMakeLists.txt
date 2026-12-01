# OkayInstaller's installation core (docs/engine/okayinstaller_plan.md, stage 1): a library with no engine, launcher or
# editor link. It uses only header-only files from engine/include (okay/Crypto/Sha256.hpp, okay/Core/Json.hpp,
# okay/Core/Utf8.hpp, okay/Core/StringUtil.hpp, and on Linux okay/Platform/OwnHttp*.hpp) and shared/ (ProjectVersion.hpp,
# ProjectCreate.hpp, ProjectDelete.hpp, LongPathForm.hpp); the installer_core_no_engine test checks the includes.
add_library(okayinstall_core STATIC
    src/Common.cpp
    src/LongPath.cpp
    src/Manifest.cpp
    src/SafePath.cpp
    src/Durable.cpp
    src/Platform.cpp
    src/InstallLog.cpp
    src/Transaction.cpp
    src/Detect.cpp
    src/Preflight.cpp
    src/Download.cpp
    src/HttpTransfer.cpp
    src/Operations.cpp
    src/Verify.cpp
    ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp   # the file lock (okayinstall::FileLock wraps it; the launcher and OkayConsole use it too)
)
target_include_directories(okayinstall_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(okayinstall_core PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/shared)
target_compile_features(okayinstall_core PUBLIC cxx_std_17)
if(WIN32)
    target_link_libraries(okayinstall_core PUBLIC shell32 ole32 advapi32 uuid)   # uuid: the FOLDERID_* known-folder ids
elseif(OKAY_OWN_HTTP AND NOT APPLE AND NOT EMSCRIPTEN)
    # The download transfer is our own HTTP client (header-only; libssl is loaded at run time for https).
    target_compile_definitions(okayinstall_core PRIVATE OKAY_INSTALLER_OWN_HTTP=1 OKAY_OWN_HTTP=1)
    target_link_libraries(okayinstall_core PUBLIC ${CMAKE_DL_LIBS})
endif()
add_library(okayinstall::core ALIAS okayinstall_core)

# SystemFacts from okay::hw: compiles okay::hw's three source files on their own (they need nothing else from the engine).
add_library(okayinstall_hw STATIC
    src/HardwareFacts.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Platform/Hardware.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Platform/HardwareModel.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Platform/HardwareGpu.cpp
)
target_include_directories(okayinstall_hw PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(okayinstall_hw PUBLIC okayinstall_core)
add_library(okayinstall::hw ALIAS okayinstall_hw)

if(OKAY_BUILD_TESTS AND NOT WIN32)
    find_package(Threads REQUIRED)
    # Round trips, rollback after a failure at every step, a crash at every step then recovery, safe-path refusals,
    # install / repair / modify / update / uninstall, detection, preflight, the download queue (fake transfer).
    add_executable(test_installer_core tests/test_installer_core.cpp)
    target_link_libraries(test_installer_core PRIVATE okayinstall_core okayinstall_hw)
    add_test(NAME installer_core COMMAND test_installer_core)
    set_tests_properties(installer_core PROPERTIES TIMEOUT 300)
    if(OKAY_OWN_HTTP AND NOT APPLE)
        # Pause, resume and retry against a local HTTP server on 127.0.0.1 (no outside host), and a hash mismatch refused.
        add_executable(test_installer_download tests/test_installer_download.cpp)
        target_link_libraries(test_installer_download PRIVATE okayinstall_core Threads::Threads)
        add_test(NAME installer_download COMMAND test_installer_download)
        set_tests_properties(installer_download PROPERTIES TIMEOUT 120)
    endif()
    # Stage 6 hardening: two bugs it found, CheckFiles / RepairFiles (the repair without a record the launcher's Verify files
    # runs on) with a crash at every point, long paths and unusual names, fuzzing of the manifest, record, list of installs
    # and journal, and a soak test of install / update / modify / repair / uninstall with random crashes.
    add_executable(test_installer_hardening tests/test_installer_hardening.cpp)
    target_link_libraries(test_installer_hardening PRIVATE okayinstall_core)
    target_include_directories(test_installer_hardening PRIVATE ${PROJECT_SOURCE_DIR}/shared)   # LongPathForm.hpp: the shared helper the core wraps
    add_test(NAME installer_hardening COMMAND test_installer_hardening)
    set_tests_properties(installer_hardening PROPERTIES TIMEOUT 600)
    # The core includes nothing from the engine but the header-only files listed at the top of this file.
    add_test(NAME installer_core_no_engine
             COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_no_engine.cmake)
endif()
