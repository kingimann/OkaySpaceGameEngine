# OkayInstaller, the program (docs/engine/okayinstaller_plan.md stage 3; docs/engine/okayinstaller_app.md): the window drawn
# with OkayUI on okay::platform, the unattended command line, offline payloads and online installs, on top of the core
# (installer/core) and the Windows backend (installer/windows). Built whenever OkayUI is (rule 17); scripts/build-windows-dist.sh
# ships OkayInstaller.exe and the offline installer next to the NSIS Setup, which stays the published Setup until the owner
# approves the switch (plan section 7).
#
#   okayinstall_app     the command line, the payload container, the source, the job (Session), the page model, the program glue:
#                       no OkayUI (tests and a headless build use it alone)
#   okayinstall_app_ui  the pages drawn with OkayUI, and the folder browser (shared/FileDialog*)
#   okay-installer      the program (OkayInstaller.exe on Windows)
add_library(okayinstall_app STATIC
    src/Args.cpp
    src/Container.cpp
    src/Source.cpp
    src/Session.cpp
    src/Model.cpp
    src/Program.cpp
    src/Branding.cpp        # stage 4: a game's branding (name, colours, logo, background, shortcuts, online address)
    src/GameInstaller.cpp   # stage 4: the installer builder for exported games (the editor's Game Installer window)
    src/ToolsModel.cpp
)
target_include_directories(okayinstall_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(okayinstall_app PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(okayinstall_app PUBLIC okayinstall_windows okayinstall_sdk okayinstall_hw)
target_compile_features(okayinstall_app PUBLIC cxx_std_17)
target_compile_definitions(okayinstall_app PRIVATE OKAY_INSTALLER_VERSION="${PROJECT_VERSION}")
find_package(Threads)
if(TARGET Threads::Threads)
    target_link_libraries(okayinstall_app PUBLIC Threads::Threads)   # okay::thr (shared/OkayThreads.hpp) on POSIX
endif()
if(OKAY_BUILD_TESTS AND NOT WIN32)
    # The end-to-end test stops the Linux program at a journal point as a power cut would (OKAY_INSTALLER_FAULT). Never in a
    # Windows or release build: those are configured with OKAY_BUILD_TESTS=OFF and are WIN32.
    target_compile_definitions(okayinstall_app PRIVATE OKAY_INSTALLER_TEST_HOOKS=1)
endif()
add_library(okayinstall::app ALIAS okayinstall_app)

if(NOT TARGET okay_ui_soft OR NOT TARGET okay::engine)
    return()   # no OkayUI in this build: the library and its tests only
endif()

add_library(okayinstall_app_ui STATIC
    ui/InstallerUI.cpp
    ui/BrandLook.cpp                                 # stage 4: a game's header, colours and pictures (also the editor's preview)
    ${PROJECT_SOURCE_DIR}/shared/FileDialog.cpp      # Browse...: the system's folder dialog
    ${PROJECT_SOURCE_DIR}/shared/FileDialogUI.cpp)   # ...or our own built-in folder browser
target_include_directories(okayinstall_app_ui BEFORE PRIVATE ${PROJECT_SOURCE_DIR}/okayui/probe)   # "imgui.h" is OkayUI's (FileDialogUI)
target_include_directories(okayinstall_app_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(okayinstall_app_ui PRIVATE ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/okayui/include)
target_link_libraries(okayinstall_app_ui PUBLIC okayinstall_app okay_ui okay::engine)   # okay::DecodeImage for a game's pictures
if(WIN32)
    target_link_libraries(okayinstall_app_ui PUBLIC shell32 comdlg32 ole32 user32)
endif()

add_executable(okay-installer main.cpp)
target_include_directories(okay-installer PRIVATE ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(okay-installer PRIVATE okayinstall_app_ui okay_ui_soft okay::engine)
target_compile_features(okay-installer PRIVATE cxx_std_17)
# The version resource and the manifest that says "asInvoker" (cmake/okayspace.exe.manifest): the program runs with the
# rights of the person who started it, so Windows' installer detection does not ask for administrator rights because the
# name says "Install". Only an install for everyone asks, once, through the elevated copy (installer/windows Elevation.hpp).
okay_win_version(okay-installer "OkaySpace Installer" "OkayInstaller.exe" ICON "${PROJECT_SOURCE_DIR}/launcher/okayspace.ico")
set_target_properties(okay-installer PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(WIN32)
    set_target_properties(okay-installer PROPERTIES OUTPUT_NAME "OkayInstaller" WIN32_EXECUTABLE TRUE)
endif()

# okay-game-installer (stage 4): the editor's installer builder on the command line (GameInstaller.hpp), with the engine's PNG
# decoder and DEFLATE encoder. The end-to-end test runs it; a game's own build script can too. Not shipped yet.
add_executable(okay-game-installer tools/game_installer_tool.cpp)
target_include_directories(okay-game-installer PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(okay-game-installer PRIVATE okayinstall_app okay::engine)
set_target_properties(okay-game-installer PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(OKAY_BUILD_TESTS AND NOT WIN32)
    # Stage 4, installers for games: the branding and settings round trips and refusals, PNG checks, patterns, a fake game
    # packed (offline, deflated, and the online stub with its tree), read back as the program reads itself, the page model
    # with the branding, an install with components chosen, Modify, Uninstall, a pinned manifest refused, a signed container.
    add_executable(test_installer_game tests/test_installer_game.cpp)
    target_include_directories(test_installer_game PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/installer/core/tests)
    target_link_libraries(test_installer_game PRIVATE okayinstall_app okay::engine)
    add_test(NAME installer_game COMMAND test_installer_game)
    set_tests_properties(installer_game PROPERTIES TIMEOUT 300)

    # Stage 4 end to end: okay-game-installer builds <Game>-Setup from a fake exported game on the real okay-installer, then the
    # produced Setup installs it with --quiet (components chosen), lists, verifies, uninstalls through its maintenance copy; the
    # online stub installs from a server on 127.0.0.1; a JPEG logo is refused.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME installer_game_e2e
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/installer_game_e2e.py
                         $<TARGET_FILE:okay-installer> $<TARGET_FILE:okay-game-installer> ${PROJECT_SOURCE_DIR}/installer/windows/probe/range_server.py)
        set_tests_properties(installer_game_e2e PROPERTIES TIMEOUT 300)
    endif()

    # Stage 4, the editor's File > Game Installer... window model (editor/InstallerBuilderModel.cpp), without the editor.
    add_executable(test_installer_builder_model tests/test_installer_builder_model.cpp ${PROJECT_SOURCE_DIR}/editor/InstallerBuilderModel.cpp)
    target_include_directories(test_installer_builder_model PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared
                                                                    ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/installer/core/tests)
    target_link_libraries(test_installer_builder_model PRIVATE okayinstall_app okay::engine)
    add_test(NAME installer_builder_model COMMAND test_installer_builder_model)
    set_tests_properties(installer_builder_model PROPERTIES TIMEOUT 120)
endif()

if(OKAY_BUILD_TESTS AND NOT WIN32)
    # The command line, the payload container, the page model, and whole jobs through Session on a fake platform: install,
    # modify, repair, verify, update, uninstall, pause / resume / cancel, a crash then recovery, offline and online payloads.
    add_executable(test_installer_app tests/test_installer_app.cpp)
    target_include_directories(test_installer_app PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/installer/core/tests
                                                          ${PROJECT_SOURCE_DIR}/shared)
    target_link_libraries(test_installer_app PRIVATE okayinstall_app)
    add_test(NAME installer_app COMMAND test_installer_app)
    set_tests_properties(installer_app PROPERTIES TIMEOUT 300)

    # Stage 6 hardening: the OKPK container and sdks.json readers fuzzed (damaged, truncated, huge sizes and offsets).
    add_executable(test_installer_fuzz_formats tests/test_installer_fuzz_formats.cpp)
    target_include_directories(test_installer_fuzz_formats PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/installer/core/tests)
    target_link_libraries(test_installer_fuzz_formats PRIVATE okayinstall_app)
    add_test(NAME installer_fuzz_formats COMMAND test_installer_fuzz_formats)
    set_tests_properties(installer_fuzz_formats PROPERTIES TIMEOUT 300)

    # The program itself, end to end, on a fake release folder with its own HOME: install, modify, repair, verify, uninstall,
    # a crash then recovery (finish and undo), an offline payload appended to the program, a payload made by
    # scripts/okayinstaller_pack.py (deflated), and an online install from a server on 127.0.0.1 (no outside host).
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME installer_program_e2e
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/installer_program_e2e.py
                         $<TARGET_FILE:okay-installer> ${PROJECT_SOURCE_DIR}/scripts/okayinstaller_pack.py)
        set_tests_properties(installer_program_e2e PROPERTIES TIMEOUT 300)
        # --sdks (stage 5): the development tools check's text and JSON, a MinGW-w64 GCC on a PATH it is given, the mobile
        # tools' sdks.json (none, good, another version, damaged) and the saved choice of targets.
        add_test(NAME installer_sdks_cli
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/installer_sdks_cli.py $<TARGET_FILE:okay-installer>)
        set_tests_properties(installer_sdks_cli PROPERTIES TIMEOUT 120)
    endif()

    # The real window starts with a payload folder, draws a few frames on the Welcome page and ends by itself, on a private
    # Xvfb display (skipped without Xvfb).
    add_test(NAME installer_program_window_starts
             COMMAND sh ${PROJECT_SOURCE_DIR}/tests/run_under_xvfb.sh $<TARGET_FILE:okay-installer> --frames 5
                     --payload ${CMAKE_CURRENT_SOURCE_DIR}/tests/window_payload)
    set_tests_properties(installer_program_window_starts PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 ENVIRONMENT "OKAY_OWN_PAINTER=software;HOME=${CMAKE_CURRENT_BINARY_DIR}/window_home;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/window_home/data"
                         PASS_REGULAR_EXPRESSION "\\[okayinstaller\\] page welcome, source payload folder")

    if(OKAY_BUILD_OKAYUI_TESTS AND TARGET okay_ui_render)
        # Every page drawn headless with OkayUI's software renderer (each must draw something, and the buttons lead where
        # they should). OKAY_INSTALLER_SHOTS=<folder> also saves a picture of each page there.
        add_executable(test_installer_app_ui tests/test_installer_app_ui.cpp)
        target_include_directories(test_installer_app_ui PRIVATE ${PROJECT_SOURCE_DIR}/okayui/tests ${PROJECT_SOURCE_DIR}/installer/core/tests)
        target_link_libraries(test_installer_app_ui PRIVATE okayinstall_app_ui okay_ui_render)
        add_test(NAME installer_app_ui COMMAND test_installer_app_ui)
        set_tests_properties(installer_app_ui PROPERTIES TIMEOUT 300)

        # Stage 4 headless: the branded Welcome page of the real window and the editor's Game Installer window with its live
        # preview (editor/InstallerBuilderPanel.cpp compiled here without the editor). OKAY_INSTALLER_SHOTS=<folder> saves them.
        add_executable(test_installer_brand_ui tests/test_installer_brand_ui.cpp
                       ${PROJECT_SOURCE_DIR}/editor/InstallerBuilderModel.cpp ${PROJECT_SOURCE_DIR}/editor/InstallerBuilderPanel.cpp)
        target_include_directories(test_installer_brand_ui PRIVATE ${PROJECT_SOURCE_DIR}/okayui/tests ${PROJECT_SOURCE_DIR}/installer/core/tests
                                                                   ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
        target_link_libraries(test_installer_brand_ui PRIVATE okayinstall_app_ui okay_ui_render)
        add_test(NAME installer_brand_ui COMMAND test_installer_brand_ui)
        set_tests_properties(installer_brand_ui PROPERTIES TIMEOUT 300)
    endif()
endif()
