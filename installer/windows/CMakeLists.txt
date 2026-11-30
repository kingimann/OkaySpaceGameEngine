# OkayInstaller's Windows backend (docs/engine/okayinstaller_plan.md, stage 2): Apps & features entries, shortcuts,
# elevation, WinHTTP downloads, the Restart Manager, WinVerifyTrust and taking over an NSIS Setup install. The decisions
# are pure code built on every platform (and tested on Linux with a fake registry and a fake shell); the Win32 calls are
# only built on Windows. Like the core, it links nothing of the engine (installer_windows_no_engine checks the includes).
add_library(okayinstall_windows STATIC
    src/Registry.cpp
    src/CommandLine.cpp
    src/AppsEntry.cpp
    src/Shortcuts.cpp
    src/WindowsSteps.cpp
    src/Elevation.cpp
    src/HttpRange.cpp
    src/FileLocks.cpp
    src/Signature.cpp
    src/Takeover.cpp
)
if(WIN32)
    target_sources(okayinstall_windows PRIVATE
        src/RegistryWin32.cpp
        src/ShellWin32.cpp
        src/ElevationWin32.cpp
        src/WinHttpTransfer.cpp
        src/RestartManagerWin32.cpp
        src/SignatureWin32.cpp
    )
    target_link_libraries(okayinstall_windows PUBLIC advapi32 shell32 ole32 uuid winhttp rstrtmgr wintrust)
endif()
target_include_directories(okayinstall_windows PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(okayinstall_windows PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(okayinstall_windows PUBLIC okayinstall_core)
add_library(okayinstall::windows ALIAS okayinstall_windows)

if(OKAY_BUILD_TESTS AND NOT WIN32)
    # The registry value set, the shortcut plan, elevation, Restart Manager answers, ranges and signatures, the adopt
    # plan, and whole installs / updates / uninstalls / NSIS takeovers through the core with a fake registry and shell,
    # including a failure and a crash at every step.
    add_executable(test_installer_windows tests/test_installer_windows.cpp)
    target_include_directories(test_installer_windows PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/installer/core/tests)
    target_link_libraries(test_installer_windows PRIVATE okayinstall_windows)
    add_test(NAME installer_windows COMMAND test_installer_windows)
    set_tests_properties(installer_windows PROPERTIES TIMEOUT 300)
    add_test(NAME installer_windows_no_engine
             COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR} -P ${PROJECT_SOURCE_DIR}/installer/core/tests/check_no_engine.cmake)
endif()
