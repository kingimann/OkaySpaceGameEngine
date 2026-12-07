# OkayUI — a tiny immediate-mode UI toolkit. It builds each frame as plain draw data; okay::platform::Painter
# (okayui/soft's FrameDrawer) or a render backend (okayui/render) draws it. No third-party code.

# The Direct3D 11 backend (src/OkayUI_D3D11.cpp) is guarded by #if defined(_WIN32),
# so it compiles to nothing off Windows and never affects the Linux build.
add_library(okay_ui STATIC src/OkayUI.cpp src/OkayUI_Context.cpp src/OkayUI_FontAtlas.cpp src/OkayUI_Tooltips.cpp src/OkayUI_DrawList.cpp src/OkayUI_Tables.cpp src/OkayUI_Menus.cpp src/OkayUI_Windows.cpp src/OkayUI_Basic.cpp src/OkayUI_Style.cpp src/OkayUI_Design.cpp src/OkayUI_Capture.cpp src/OkayUI_Toolkit.cpp src/OkayUI_DragDrop.cpp src/OkayUI_Trees.cpp src/OkayUI_Tabs.cpp src/OkayUI_D3D11.cpp src/OkayUICodeEdit.cpp src/OkayUIDock.cpp src/OkayUIDockLayout.cpp src/OkayUIDockBuilder.cpp src/OkayUIDockNodes.cpp src/OkayUIColor.cpp src/OkayUIPlots.cpp src/OkayUIText.cpp src/OkayUICompat.cpp src/OkayUI_Touch.cpp)
target_include_directories(okay_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# The launcher look's font: Roboto (shared/RobotoFont.h) baked with the engine's own
# TrueType rasterizer (Graphics/TtfRaster).
target_include_directories(okay_ui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../shared)
# okay::engine provides the 8x8 bitmap font used for button labels.
target_link_libraries(okay_ui PUBLIC okay::engine)
target_compile_features(okay_ui PUBLIC cxx_std_17)
# Direct3D 11 backend needs the D3D runtime + the HLSL compiler (Windows targets).
if(WIN32)
    target_link_libraries(okay_ui PUBLIC d3d11 d3dcompiler)
endif()

add_library(okay::ui ALIAS okay_ui)

# The real screens the launcher and the editor host as the opt-in OkayUI backend (What's New, Console). Plain functions
# over OkayUI and the engine's console model; no SDL and no Dear ImGui in them, so the headless tests drive them as is.
add_library(okay_ui_screens STATIC screens/OkayUIScreens.cpp screens/OkayUIPanels.cpp screens/OkayUIEditorPanels.cpp screens/BrowserView.cpp)
target_include_directories(okay_ui_screens PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/screens)
target_include_directories(okay_ui_screens PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../shared)    # ConsoleScriptLink.hpp, EditorPanelModels.hpp (in the public header)
target_link_libraries(okay_ui_screens PUBLIC okay_ui)
target_link_libraries(okay_ui_screens PUBLIC okay_browser)   # BrowserView: the Browser's page engine (engine/include/okay/Browser/)
add_library(okay::ui_screens ALIAS okay_ui_screens)

# Standalone Direct3D 11 demo — a real DX11 app that renders an OkayUI panel.
# Windows only (GUI subsystem). Lets you verify the DirectX backend on its own.
if(WIN32)
    add_executable(okayui_d3d11_demo WIN32 d3d11_demo/main.cpp)
    target_link_libraries(okayui_d3d11_demo PRIVATE okay_ui d3d11)
    set_target_properties(okayui_d3d11_demo PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()

# Backend check tools: write the render-test scenes as draw data plus the software reference picture, and (Windows, or Wine) draw
# them with the Direct3D 11 backend and compare. See docs/ui/own_ui_toolkit.md, the render interface section.
if(WIN32)
    add_executable(okayui_render_d3d11_check tools/okayui_render_d3d11_check.cpp)
    target_link_libraries(okayui_render_d3d11_check PRIVATE okay_ui_render d3d11)
endif()

# ---- Headless harness: software backend, tests, demo ---------------------------------------
# OkayUI's draw list (OkayUI::GetDrawData) rasterised on the CPU into an RGBA bitmap, so the toolkit
# is tested with no window, GPU or display: behaviour tests (synthetic mouse, keys and text fed to
# OkayUI::BeginFrame), golden images, a fuzz test. See docs/ui/own_ui_toolkit.md.
# The software side is always built (it is small): the draw-list rasteriser the tests use and the software
# okay::platform::Painter the player draws with on the own platform backend (own code, not ready, off by default).
add_library(okay_ui_soft STATIC soft/OkayUI_Soft.cpp soft/OkayUI_SoftPainter.cpp)
target_include_directories(okay_ui_soft PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/soft)
target_link_libraries(okay_ui_soft PUBLIC okay_ui okay_ui_screens)

# ---- Render interface and backends (OkayUIRender.hpp): own code ----------------------------------------
# One interface from OkayUI's draw data to a backend, a validator for it, and the backends: software (the reference),
# okay::platform::Painter, OpenGL 3.3 core / ES 3.0 (entry points through a get-proc function, no link-time GL), Direct3D 11
# (Windows).
add_library(okay_ui_render STATIC render/OkayUIRender.cpp render/OkayUIRender_Soft.cpp render/OkayUIRender_Painter.cpp
            render/OkayUIRender_GL.cpp render/OkayUIRender_D3D11.cpp)
target_link_libraries(okay_ui_render PUBLIC okay_ui_soft)

if(OKAY_BUILD_OKAYUI_TESTS AND OKAY_BUILD_TESTS)

    # What the tests need: the shared test framework header and the committed golden images.
    foreach(t okayui_soft okayui_behaviour okayui_golden okayui_drawlist okayui_fuzz okayui_painter okayui_values okayui_codeedit okayui_codeedit_fuzz okayui_dock okayui_dock_fuzz okayui_compose okayui_windows okayui_windows_fuzz okayui_color okayui_widgets okayui_tables okayui_render okayui_render_gl okayui_render_bench okayui_screens okayui_host okayui_compat okayui_scopes okayui_internals okayui_dockbuilder okayui_panels okayui_itemedit okayui_calls okayui_names okayui_host_platform okayui_docknodes okayui_channels okayui_host_shapes okayui_fonts okayui_dockaware okayui_imvector okayui_numfmt okayui_editor_panels okayui_hierarchy okayui_imcompat okayui_capture okayui_frame_budget okayui_browser okayui_design okayui_gamepad_nav okayui_touch)
        add_executable(test_${t} tests/test_${t}.cpp)
        target_link_libraries(test_${t} PRIVATE okay_ui_render)
        target_include_directories(test_${t} PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/shared)
        target_compile_definitions(test_${t} PRIVATE OKAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
        add_test(NAME ${t} COMMAND test_${t})
    endforeach()
    # The window-mode frame loop (shared/OkayUIFrameLoop.hpp): it opens and closes a phone's keyboard through okay::mobile (the engine).
    if(TARGET okay::engine)
        add_executable(test_okayui_frameloop tests/test_okayui_frameloop.cpp)
        target_link_libraries(test_okayui_frameloop PRIVATE okay_ui_render okay::engine)
        target_include_directories(test_okayui_frameloop PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/shared)
        target_compile_definitions(test_okayui_frameloop PRIVATE OKAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
        add_test(NAME okayui_frameloop COMMAND test_okayui_frameloop)
    endif()
    # Several contexts (okayui/src/OkayUI_Context.cpp): behaviour, and with nm that every data symbol of okay_ui is listed for a
    # context or shared on purpose (the launcher's chat window is a second context).
    add_executable(test_okayui_contexts tests/test_okayui_contexts.cpp)
    target_link_libraries(test_okayui_contexts PRIVATE okay_ui_render)
    target_include_directories(test_okayui_contexts PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/shared)
    target_compile_definitions(test_okayui_contexts PRIVATE OKAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
    if(CMAKE_NM AND NOT WIN32)
        target_compile_definitions(test_okayui_contexts PRIVATE OKAYUI_NM="${CMAKE_NM}" OKAYUI_LIB_PATH="$<TARGET_FILE:okay_ui>")
    endif()
    add_test(NAME okayui_contexts COMMAND test_okayui_contexts)
    # Browser round 3: the page corpus (tests/data/browser_pages) drawn through the browser view and compared with goldens.
    add_executable(test_okayui_browser_pages tests/test_okayui_browser_pages.cpp)
    target_link_libraries(test_okayui_browser_pages PRIVATE okay_ui_render)
    target_include_directories(test_okayui_browser_pages PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/shared)
    target_compile_definitions(test_okayui_browser_pages PRIVATE OKAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
                               OKAY_BROWSER_PAGES_DIR="${CMAKE_SOURCE_DIR}/tests/data/browser_pages")
    add_test(NAME okayui_browser_pages COMMAND test_okayui_browser_pages)
    # The whole browser (shared/BrowserApp.cpp), shared by the browser program and the launcher's Browser page, with its tab host
    # (fetches, images, games: the engine's HTTP seam, decoders and threads) and okay's one place that starts a program.
    if(TARGET okay::engine)
        add_executable(test_okayui_browser_app tests/test_okayui_browser_app.cpp
            ${CMAKE_SOURCE_DIR}/shared/BrowserApp.cpp ${CMAKE_SOURCE_DIR}/shared/BrowserHost.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
        target_link_libraries(test_okayui_browser_app PRIVATE okay_ui_render okay_browser okay::engine)
        target_include_directories(test_okayui_browser_app PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests
            ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/tools/okay-cli)
        target_compile_definitions(test_okayui_browser_app PRIVATE OKAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
        add_test(NAME okayui_browser_app COMMAND test_okayui_browser_app)
    endif()
    # The OpenGL and performance tests make a GL context with EGL through dlopen (no link-time GL).
    target_link_libraries(test_okayui_render_gl PRIVATE ${CMAKE_DL_LIBS})
    target_link_libraries(test_okayui_render_bench PRIVATE ${CMAKE_DL_LIBS})
    # Port probe, run: editor panels written for Dear ImGui, compiled against OkayUI through the stand-in imgui.h in probe/ and drawn headless
    # (docs/ui/own_ui_toolkit.md 6.14). The probe directory comes FIRST so no real imgui.h is used. Fake engine state, stubs for what main.cpp gives.
    function(okayui_port_test name)
        add_executable(test_${name} tests/test_${name}.cpp ${ARGN})
        target_include_directories(test_${name} BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/probe)
        target_include_directories(test_${name} PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_CURRENT_SOURCE_DIR}/screens)
        target_link_libraries(test_${name} PRIVATE okay_ui_render)
        target_compile_definitions(test_${name} PRIVATE OKAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
        add_test(NAME ${name} COMMAND test_${name})
    endfunction()
    okayui_port_test(okayui_port_console ../editor/ConsolePanel.cpp ../editor/EditorWidgets.cpp)
    # The device simulator's pictures (editor/DeviceFrameDraw.cpp: generic bezels, status bar, cut-outs, app screens) and a golden image.
    okayui_port_test(okayui_port_devframe ../editor/DeviceFrameDraw.cpp ../editor/DeviceEmulatorModel.cpp)
    target_include_directories(test_okayui_port_devframe PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
    # editor/ModalGuard.hpp's OkayUI part (the editor built on OkayUI): one question at a time, undrawn modals closed, the trail.
    okayui_port_test(okayui_port_modalguard)
    # The Inspector's Add Part browser (editor/main.cpp "AddComponent"): rows in a child of the popup add a part when clicked (owner, 2026-12-06).
    okayui_port_test(okayui_port_addpart)
    okayui_port_test(okayui_port_versions ../launcher/VersionsUI.cpp ../launcher/VersionsManager.cpp ../shared/ProgramLink.cpp ../shared/FileLock.cpp ../launcher/VersionsInstall.cpp
                     ../launcher/VersionsNet.cpp ../launcher/InstallVerify.cpp ../launcher/VerifyFilesJob.cpp)   # VersionsUI.cpp uses "Verify files" (#1458)
    target_link_libraries(test_okayui_port_versions PRIVATE okayinstall_core)   # Verify files and installing go through OkayInstaller's core
    # OkayConsole's home screen drawn headless (console/src/HomeDraw.cpp): three screen sizes, the menu, options and Settings, mouse clicks, pad families.
    if(TARGET okay::engine)
        okayui_port_test(okayui_port_okayconsole ../console/src/HomeDraw.cpp ../console/src/PagesDraw.cpp ${CMAKE_SOURCE_DIR}/shared/CoverArt.cpp)
        target_include_directories(test_okayui_port_okayconsole PRIVATE ${CMAKE_SOURCE_DIR}/console/src ${CMAKE_SOURCE_DIR}/engine/include)
        target_link_libraries(test_okayui_port_okayconsole PRIVATE okay::engine)
    endif()
    # Build Settings > Android (editor/AndroidBuildPage.cpp, editor/AndroidBuild.cpp over platform/android): no SDK, then a stand-in SDK.
    if(TARGET okay::engine)
        okayui_port_test(okayui_port_android ../editor/AndroidBuildPage.cpp ../editor/AndroidBuild.cpp ../editor/EditorWidgets.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)   # EditorWidgets: oked::UiPx
        target_include_directories(test_okayui_port_android PRIVATE ${CMAKE_SOURCE_DIR}/tools/okay-cli ${CMAKE_SOURCE_DIR}/engine/include)
        target_link_libraries(test_okayui_port_android PRIVATE okay::engine)
    endif()
    okayui_port_test(okayui_port_project ../editor/ProjectPanelUI.cpp ../editor/ProjectMenuDraw.cpp ../editor/ProjectBrowser.cpp ../editor/EditorWidgets.cpp)   # EditorWidgets: oked::UiPx
    okayui_port_test(okayui_port_project2 ../editor/ProjectPanelUI.cpp ../editor/ProjectMenuDraw.cpp ../editor/ProjectBrowser.cpp ../editor/EditorWidgets.cpp)   # EditorWidgets: oked::UiPx
    # The Scene Manager panel over a small stand-in EditorState (tests/shadow/EditorState.hpp, switched on by the macro; the real class owns the engine's scene and play loop).
    # (Window mode, OKAY_UI_HOST=okayui, and its tests okayui_hostmode, hoststate, hostpanels, hostobjects, hostmenu, hostdialogs and hostviews were
    # deleted on 2026-11-27: the whole editor is drawn by OkayUI now, so the second, OkayUI-owned editor window was a copy. docs/ui/own_ui_toolkit.md 33.)
    okayui_port_test(okayui_frametick)   # the editor's game step (editor/EditorFrameTick.hpp) with a fake editor state
    okayui_port_test(okayui_port_scenemanager ../editor/SceneManagerPanel.cpp ../editor/ConsolePanel.cpp ../editor/EditorWidgets.cpp)
    # The editor's AI chat (editor/AutomationPanel.cpp: Connect to Claude > AI Agent) against a fake streaming Messages API: a question, a
    # follow-up with a code block, Allow on a change, the Settings page (docs/editor/ai_assistant.md). OKAY_AI_CHAT_SHOTS=<folder> saves pictures.
    if(TARGET okay::engine AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT OKAY_IOS)   # okay_editor_core: made after this folder (the root CMakeLists.txt)
        okayui_port_test(okayui_port_ai_chat ../editor/AutomationPanel.cpp ../editor/EditorWidgets.cpp)   # EditorWidgets: oked::UiPx
        target_include_directories(test_okayui_port_ai_chat PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/tools/okay-cli)
        target_link_libraries(test_okayui_port_ai_chat PRIVATE okay_editor_core okay::engine okayscript::lang)
        set_tests_properties(okayui_port_ai_chat PROPERTIES TIMEOUT 120)
    endif()
    target_compile_definitions(test_okayui_port_scenemanager PRIVATE OKAYUI_PORT_STAND_IN_EDITORSTATE)

    # A real okay::Scene rendered by the engine's software renderer through editor/SceneViewCore.hpp (headless pictures of a scene).
    add_executable(test_okayui_sceneview tests/test_okayui_sceneview.cpp)
    target_include_directories(test_okayui_sceneview PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/editor)
    target_link_libraries(test_okayui_sceneview PRIVATE okay_engine)
    add_test(NAME okayui_sceneview COMMAND test_okayui_sceneview)

    # The script editor's adapter over CodeEdit (editor/ScriptEditorCodeEdit.cpp: no ImGui, no SDL).
    add_executable(test_okayui_script_adapter tests/test_okayui_script_adapter.cpp ../editor/ScriptEditorCodeEdit.cpp)
    target_link_libraries(test_okayui_script_adapter PRIVATE okay_ui_soft)
    target_include_directories(test_okayui_script_adapter PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
    add_test(NAME okayui_script_adapter COMMAND test_okayui_script_adapter)
endif()

if(OKAY_BUILD_OKAYUI_TESTS AND OKAY_BUILD_TESTS)
    # Renders a window of widgets to a PNG: okayui_headless_demo [out.png] [classic|launcher]
    add_executable(okayui_render_dump tools/okayui_render_dump.cpp)
    target_link_libraries(okayui_render_dump PRIVATE okay_ui_render)
    target_include_directories(okayui_render_dump PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    add_executable(okayui_headless_demo demo/okayui_headless_demo.cpp)
    target_link_libraries(okayui_headless_demo PRIVATE okay_ui_soft)
    target_include_directories(okayui_headless_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
endif()
