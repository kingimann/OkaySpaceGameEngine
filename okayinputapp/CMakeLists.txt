# OkayInput.exe, the controller app (OkayInput stage 7, docs/engine/input_plan.md sections 8, 11 and 13.6).
#
#   okay_input_app   the app's model, its tray decisions and the watchdog's logic: no window, no OkayUI, no engine (okay_input
#                    and the header-only shared/TrayIcon.hpp). The tests link it alone, with fake devices and the fake sink.
#   okay-input-app   the program (OkayInput.exe on Windows): the window on OkayUI (built whenever OkayUI is), the tray icon
#                    (shared/TrayWin32.cpp, the launcher's), the OS parts (AppHost.cpp). Shipped in the release's Tools folder
#                    (scripts/build-windows-dist.sh); nothing starts it, and "Start with Windows" is off until ticked.
#
# Not under okayinput/: that folder is the input core, whose include rule (scripts/branch_lint.py okayinput) allows no
# engine or OkayUI header; the window needs OkayUI, and OkayUI links the engine.
add_library(okay_input_app STATIC AppModel.cpp Watchdog.cpp)
target_include_directories(okay_input_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(okay_input_app PUBLIC okay_input)
target_compile_features(okay_input_app PUBLIC cxx_std_17)

if(OKAY_BUILD_TESTS)
    # The model with fake controllers and the fake sink: the device list (maker, model, bus, battery), the live view,
    # profiles (choose, new, edit with the remapping editor, save, load), virtual output off by default, on, off, the
    # panic hotkey, sleep / lock / sign-out releases, the held file, Start with Windows (a fake Run value), the settings.
    add_executable(test_okayinput_app_model tests/test_okayinput_app_model.cpp)
    target_include_directories(test_okayinput_app_model PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_link_libraries(test_okayinput_app_model PRIVATE okay_input_app)
    add_test(NAME okayinput_app_model COMMAND test_okayinput_app_model ${CMAKE_CURRENT_BINARY_DIR}/model_tmp)
    set_tests_properties(okayinput_app_model PROPERTIES TIMEOUT 120)
    # The tray: the menu, what each item does, the tip, hide to tray only with an icon, the icon lost, through a fake shell.
    add_executable(test_okayinput_app_tray tests/test_okayinput_app_tray.cpp)
    target_include_directories(test_okayinput_app_tray PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_link_libraries(test_okayinput_app_tray PRIVATE okay_input_app)
    add_test(NAME okayinput_app_tray COMMAND test_okayinput_app_tray)
    set_tests_properties(okayinput_app_tray PROPERTIES TIMEOUT 60)
    # The watchdog: the held file (format, safe write, damaged files), the release list, the loop over a fake process, and
    # the sleep / lock / sign-out message classification.
    add_executable(test_okayinput_watchdog tests/test_okayinput_watchdog.cpp)
    target_include_directories(test_okayinput_watchdog PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_link_libraries(test_okayinput_watchdog PRIVATE okay_input_app)
    add_test(NAME okayinput_watchdog COMMAND test_okayinput_watchdog ${CMAKE_CURRENT_BINARY_DIR}/watchdog_tmp)
    set_tests_properties(okayinput_watchdog PROPERTIES TIMEOUT 60)
endif()

if(NOT TARGET okay_ui_soft OR NOT TARGET okay::engine)
    return()   # no OkayUI in this build: the model and its tests only
endif()

add_executable(okay-input-app main.cpp AppUI.cpp AppHost.cpp)
if(WIN32)
    target_sources(okay-input-app PRIVATE ${PROJECT_SOURCE_DIR}/shared/TrayWin32.cpp)   # the launcher's tray icon, shared
endif()
target_include_directories(okay-input-app BEFORE PRIVATE ${PROJECT_SOURCE_DIR}/okayui/probe)   # "imgui.h" is OkayUI's (ControllersPageUI.hpp)
target_include_directories(okay-input-app PRIVATE ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/okayui/include ${PROJECT_SOURCE_DIR}/okayui/screens)
target_link_libraries(okay-input-app PRIVATE okay_input_app okay_ui_soft okay::engine)
target_compile_features(okay-input-app PRIVATE cxx_std_17)
okay_win_version(okay-input-app "OkayInput" "OkayInput.exe" ICON "${PROJECT_SOURCE_DIR}/launcher/okayspace.ico")
set_target_properties(okay-input-app PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin OUTPUT_NAME "okay-input")
if(WIN32)
    set_target_properties(okay-input-app PROPERTIES OUTPUT_NAME "OkayInput" WIN32_EXECUTABLE TRUE)
    target_link_libraries(okay-input-app PRIVATE shell32 user32 advapi32 wtsapi32)
endif()

if(OKAY_BUILD_TESTS AND NOT WIN32)
    # The watchdog process for real: a stand-in for the app is killed with keys "held"; the watchdog releases them (fake sink,
    # printed) and removes the held file; a clean exit (no file) releases nothing.
    add_test(NAME okayinput_watchdog_process
             COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/watchdog_process.sh $<TARGET_FILE:okay-input-app> ${CMAKE_CURRENT_BINARY_DIR}/watchdog_proc)
    set_tests_properties(okayinput_watchdog_process PROPERTIES TIMEOUT 60)
    # The window starts with its own settings folder, draws a few frames and ends by itself, on a private Xvfb display
    # (skipped without Xvfb).
    add_test(NAME okayinput_program_window_starts
             COMMAND sh ${PROJECT_SOURCE_DIR}/tests/run_under_xvfb.sh $<TARGET_FILE:okay-input-app> --frames 5
                     --data ${CMAKE_CURRENT_BINARY_DIR}/window_data/)
    set_tests_properties(okayinput_program_window_starts PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
                         ENVIRONMENT "OKAY_OWN_PAINTER=software;HOME=${CMAKE_CURRENT_BINARY_DIR}/window_home;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/window_home/data"
                         PASS_REGULAR_EXPRESSION "\\[okayinput\\] window ready: data .*window_data/, 1 profile\\(s\\), profile Default, virtual output off")
endif()
