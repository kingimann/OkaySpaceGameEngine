# OkayConsole (OkayConsole.exe; system "OkayConsole", docs/feature_map/17-launcher-platform.md 17.21): the fullscreen,
# controller-first home for a TV, its own program beside the launcher. Drawn by OkayUI on our own platform layer through the same
# frame loop as the browser and OkayInstaller (shared/OkayUIFrameLoop.hpp). It shares the launcher's library, covers and sign-in
# code (shared/GameLibrary.cpp, shared/CoverArt.cpp, shared/AccountSetup.hpp): no second copy. Built with the launcher.
if(NOT TARGET okay_ui OR NOT TARGET okay_ui_soft OR NOT TARGET okay::engine OR NOT TARGET okayconsole_system)
    return()
endif()

add_executable(okayconsole
    main.cpp
    src/HomeDraw.cpp                                 # the home screen drawn (its model is src/Home.hpp, tested by okayconsole_home)
    src/PagesDraw.cpp                                # Friends, Messages, Store, the keyboard, the toasts drawn (models: src/Pages.hpp, okayconsole_pages)
    src/SocialSync.cpp                               # the account server's lists on a worker (okay::Friends / Messages / Workshop)
    ${CMAKE_SOURCE_DIR}/shared/DownloadQueue.cpp     # the download queue: Store's Get and the install queue (the launcher's)
    ${CMAKE_SOURCE_DIR}/shared/ChatSeen.cpp          # which messages were read (the launcher's chat_seen file)
    ${CMAKE_SOURCE_DIR}/shared/ProgramLink.cpp       # one copy of each program and the hand-off with the launcher
    ${CMAKE_SOURCE_DIR}/shared/FileLock.cpp          # the lock both programs write their shared files under
    ${CMAKE_SOURCE_DIR}/shared/GameLibrary.cpp       # the game library, play history and playtime (the launcher's)
    ${CMAKE_SOURCE_DIR}/shared/CoverArt.cpp          # covers and the no-cover art (the launcher's)
    ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)  # okay's one place that starts a program (the player; no shell)
target_include_directories(okayconsole BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)   # "imgui.h" is OkayUI's
target_include_directories(okayconsole PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/shared
    ${CMAKE_SOURCE_DIR}/launcher
    ${CMAKE_SOURCE_DIR}/editor
    ${CMAKE_SOURCE_DIR}/tools/okay-cli
    ${CMAKE_SOURCE_DIR}/engine/include
    ${CMAKE_SOURCE_DIR}/okayui/include)
target_link_libraries(okayconsole PRIVATE okay_ui okay_ui_soft okay::engine okayconsole_system)   # console/system: power, start at sign-in, escape holds
target_compile_features(okayconsole PRIVATE cxx_std_17)
target_compile_definitions(okayconsole PRIVATE ${OKAY_VERSION_DEFINE})
if(OKAY_ENABLE_TEST_HOOKS)   # scripted input and pictures for headless runs (shared/TestHooks.hpp); never in a release
    target_compile_definitions(okayconsole PRIVATE OKAY_ENABLE_TEST_HOOKS=1)
endif()
okay_win_version(okayconsole "OkayConsole" "OkayConsole.exe" ICON "${CMAKE_SOURCE_DIR}/launcher/okayspace.ico")
set_target_properties(okayconsole PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(WIN32)
    set_target_properties(okayconsole PROPERTIES OUTPUT_NAME "OkayConsole" WIN32_EXECUTABLE TRUE)
    target_link_libraries(okayconsole PRIVATE winhttp)
else()
    set_target_properties(okayconsole PROPERTIES OUTPUT_NAME "OkayConsole")
endif()
