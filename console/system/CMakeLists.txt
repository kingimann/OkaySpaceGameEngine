# OkayConsole system services (docs/platform/okayconsole.md "System services"): power, start at sign-in, the boot-loop
# guard, the escape holds and notifications, for OkayConsole.exe (console/). Pure decisions on every platform (tested on
# Linux: tests/test_okayconsole_system.cpp); the Win32 calls (SystemHostWin32.cpp) only on Windows. Reuses OkayInstaller's
# Windows backend for the registry and command lines and its core for durable writes; links nothing of the engine (it
# uses only the header-only okay/Input/TapHold.hpp and shared/NotificationFeed.hpp).
add_library(okayconsole_system STATIC
    src/Power.cpp
    src/Startup.cpp
    src/Escape.cpp
    src/Notifications.cpp
    ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp   # notifications.cfg is written under the lock the launcher takes too
)
if(WIN32)
    target_sources(okayconsole_system PRIVATE src/SystemHostWin32.cpp)
    target_link_libraries(okayconsole_system PUBLIC powrprof user32 advapi32)
else()
    target_sources(okayconsole_system PRIVATE src/SystemHostNone.cpp)
endif()
target_include_directories(okayconsole_system PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                           ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/shared)
target_compile_features(okayconsole_system PUBLIC cxx_std_17)
target_link_libraries(okayconsole_system PUBLIC okayinstall_windows)
add_library(okay::console::system ALIAS okayconsole_system)
