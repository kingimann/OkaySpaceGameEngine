# OkaySpace Editor: the desktop editor. Its sources are written in Dear ImGui's names and compiled only against OkayUI's compatibility
# layer (okayui/probe first on the include path: "imgui.h" and "ImGuiPainterRenderer.hpp" are OkayUI's), so no Dear ImGui is in it
# (2026-11-27, docs/ui/own_ui_toolkit.md section 33). Input: shared/ImGuiPlatformFeed.hpp; drawing: OkayUI's frame through the window's
# okay::platform::Painter; the window, events, audio and gamepads are our own okay::platform backend (no SDL). Enable from the top
# level with -DOKAY_BUILD_EDITOR=ON.
if(NOT TARGET okay_ui OR NOT TARGET okay_ui_screens OR NOT TARGET okay_ui_soft)
    message(WARNING "okay-editor needs OkayUI; skipping.")
    return()
endif()

add_executable(okay-editor main.cpp FpHandsWindow.cpp
    AutomationClaudeCode.cpp                                           # the AI agent's Claude Code backend (starts a program, so not in okay_editor_core)
    AutomationPanel.cpp                                                # the Connect to Claude panel (View > Automation Link)
    HangWatchdog.cpp                                                   # the hang watchdog: a stuck main loop is reported (okay_hang.txt) and, on Windows, Wait / Close is offered
    BuildStamp.cpp                                                     # __DATE__ " " __TIME__ for the crash handler, out of main.cpp so ccache can reuse main.cpp
    UIGalleryWindow.cpp                                                # the UI Gallery window (search every UI part, preview it, add it)
    AnimatorWindow.cpp                                                 # the Animator window (state-machine graph)
    TimelineWindow.cpp                                                 # the Timeline window (cutscene sequences)
    NavigationWindow.cpp                                               # the Navigation window (navmesh bake + overlays)
    BuildSettingsWindow.cpp                                            # the Build Settings window: page list + search, Game and Advanced pages, summary, checks, history
    BuildGame.cpp                                                      # Build Game: export the game, Web / Android / Xbox data, the dedicated server (builder::)
    AndroidBuild.cpp AndroidBuildPage.cpp                              # Build Settings > Android: the APK build, Build and Run, Debug (platform/android, docs/platform/android.md)
    Updater.cpp                                                        # the self-updater and runtime fetcher (updater::): check, download with checksums, install
    ScriptAssist.cpp                                                   # Scripting Reference window; the Script Editor's completion, signatures, docs, C# members, palette
    ScriptAssistBindings.cpp                                           # Script assist from the engine's binding table: component members, argument hints, docs
    FindInFiles.cpp                                                    # Find in Files: search every project script, open a hit in the Script Editor
    ScriptEditorAppHost.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeApp.cpp   # the Script Editor window: the Script Editor program's app
    ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppScene.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppNav.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppWork.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppEdit.cpp
    ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppView.cpp   # its scene scripts, New Script, find, navigation, edits, the view and the disk
    ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppRun.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppSide.cpp ${CMAKE_SOURCE_DIR}/shared/ChildProcess.cpp   # Run and the Output panel, the sidebar, the child process
    ${CMAKE_SOURCE_DIR}/shared/ScriptIdeRunKinds.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeLanguageServer.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeAppCompiled.cpp   # game scripts, programs and modules; okayscript lsp's checks, completion and hover
    VisualScriptAppHost.cpp ${CMAKE_SOURCE_DIR}/shared/VisualScriptApp.cpp   # the Visual Script window: the Visual Script program's app
    ${CMAKE_SOURCE_DIR}/shared/VisualScriptAppCanvas.cpp   # its canvas and Add Block list
    ${CMAKE_SOURCE_DIR}/shared/VisualScriptAppAids.cpp ${CMAKE_SOURCE_DIR}/shared/VisualScriptAppFields.cpp ${CMAKE_SOURCE_DIR}/shared/VisualScriptAppWork.cpp   # its aids, panels and fields
    ${CMAKE_SOURCE_DIR}/shared/VisualScriptAppBuilder.cpp   # "Build it for me": OkayBuilder's page
    ScriptIde.cpp                                                      # the Script Editor's workspace model: Quick Open, symbol index, rename, find/replace, quick fixes, local history
    PluginRegistry.cpp                                                 # editor plugins: the commands and providers they add to the Script Editor
    PluginScriptApi.cpp                                                # editor plugins: the script_* builtins (commands, lint, completion, formatter, hover, snippets, panels)
    AssetManagerWindow.cpp                                             # the Asset Manager window: Marketplace downloads listed by type, imported into the project
    PluginsWindow.cpp                                                  # editor plugins (OkayScript): editor_* builtins, Plugins menu, Plugin Manager
    AnimationTab.cpp                                                   # the Animation tab: the window, imported-model clips, the Object Animator timeline
    AnimationTabCharacter.cpp                                          # the Animation tab: live preview, shared timeline widgets, Character clip editor, 3D preview
    ActionsTable.cpp                                                   # the Actions op table's helpers, OkayScript to Actions, the Inspector's UI anchor fields, collider fitting
    ProjectWindows.cpp                                                 # Services, the data asset editor, the Save Manager, the Material editor, Stats
    SceneUIEdit.cpp                                                    # the UI overlay and UI widget editing in the Scene view
    ActionsEditor.cpp                                                  # the Actions editors, component headers, ease / particle / IK / script-field widgets
    PanelLayout.cpp                                                    # panel tabs, layouts, the panel switcher; the Audio Mixer, Crash Log and History panels
    ProjectPanel.cpp                                                   # the Project panel: its state, asset import, folder tree, colour labels, thumbnails, DrawProject
    ModelingWindow.cpp                                                 # the 3D Modeling window (DrawModeling) and the UV Editor
    SceneViews.cpp                                                     # the 2D and 3D Scene views, the "add here" menu, overlays, light and camera gizmos
    EditorSelfTest.cpp                                                 # the headless --selftest (RunSelfTest): the editor's model logic with no window
    DialogueWindow.cpp                                                 # the Dialogue window (dialogue graphs + quests)
    BehaviorTreeWindow.cpp                                             # the Behavior Tree window (NPC AI trees)
    LevelTools.cpp                                                     # foliage brush, terrain layers, decals, cables, measuring tool, orthographic views
    SplineTools.cpp                                                    # splines: Scene-view editing, inspectors, lines / trails
    WindTools.cpp                                                      # wind: zones and arrows in the Scene view, inspector rows, menus, Lighting > Wind
    VolumeTools.cpp                                                    # volumes: Scene-view shapes, handles, draw tool, inspector, menus
    EditorWidgets.cpp                                                  # shared widgets (accent, icons, search field)
    ConsolePanel.cpp                                                   # ConsoleLog + Console panel
    OkayPanels.cpp                                                     # the panels drawn by OkayUI's own screens (Crash Log, Audio Mixer, History, Problems, ...)
    ScriptEditorCodeEdit.cpp                                           # the script editor's adapter over OkayUI::CodeEdit (no ImGui)
    ProblemsPanel.cpp                                                  # Problems panel + project diagnostics
    ProjectDiagRunner.cpp                                              # when the Problems checks run: the project-wide one on a worker
    WorkerCall.cpp                                                     # one call on its own thread, collected on a later frame (update check, Problems pass)
    SceneManagerPanel.cpp                                              # Scene Manager window
    NetSimPanel.cpp                                                    # net simulator + traffic panel
    MobileSettingsPanel.cpp                                           # Project Settings > Mobile (okay/Platform/MobileSettings.hpp)
    RendererSettingsPanel.cpp                                         # Lighting > Graphics features (okay/Core/DisplaySettings.hpp)
    DeviceEmulator.cpp DeviceEmulatorModel.cpp DeviceFrameDraw.cpp     # the device simulator (Game view + View > Simulator): UI, model (devices, touch, sensors, lifecycle, settings), device pictures
    AntiCheatSetupUi.cpp                                               # easy anti-cheat setup: presets, Add Anti-Cheat, checklist
    UIInspectorLayout.cpp                                              # flex / mask / list view inspectors
    UIInspectorOverlay.cpp                                             # modal / context menu / keybind inspectors
    UIInspectorWidgetsMore.cpp                                         # search, date, files, accordion, crumbs, pages, skeleton, sheet
    InspectorPanel.cpp                                                 # Inspector / Hierarchy: reference fields, generic component card, filter, drag-drop logic
    UIPreviewPainter.cpp                                               # engine UI renderer -> the UI's draw list
    ExampleScenes.cpp                                                  # File > Examples scenes saved into the project
    UIRuntimeTools.cpp                                                 # UI themes, runtime UI widgets, File > Examples > UI Gallery
    LocalizationWindow.cpp                                             # the Localization window (string table)
    WeaponEditor.cpp                                                   # the Weapons window (weapon definitions)
    LocalizationTools.cpp                                              # grid, check, scan and preview the window draws (ImGui-free)
    ModelingEasyUi.cpp                                                 # beginner view of the Modeling window (logic in ModelingEasy*.hpp)
    ModelingSidebarUi.cpp                                              # the Modeling window's page list (icons + names, folds to icons)
    GuidedPanel.cpp                                                    # Guided page of the Modeling window (templates, parts, regeneration)
    ContentEditors.cpp                                                 # Items, Loot & Recipes (.okayitems, .okayloot, .okayrecipes)
    ProjectPanelUI.cpp                                                 # the Project panel: name prompt / delete confirm / import settings (its model is in okay_editor_core)
    ProjectMenuDraw.cpp                                                # drawing of the Project panel's right-click menus and the Properties rows (ImGui only; drawn headless for the screenshots)
    LaunchFile.cpp                                                     # open a file with the system's program, in a text editor, or show it in the file manager (no shell; never a program or script)
    WebRun.cpp                                                         # Build Settings > Web: web build sizes and the local Run in browser server (127.0.0.1 only)
    ${CMAKE_SOURCE_DIR}/launcher/VersionsManager.cpp                  # the version list reader + download plan (checksums required), shared with the launcher updater
    ${CMAKE_SOURCE_DIR}/shared/ProgramLink.cpp                        # the launcher's note hand-off (VersionsManager's --versions note)
    ${CMAKE_SOURCE_DIR}/shared/FileLock.cpp                           # the file lock the notes are written under
    UnityImportUI.cpp                                                  # File > Import Unity Project... (the conversion is the engine's Scene/UnityFiles)
    ProjectUpgradeUI.cpp                                               # the project version question, File > Project Upgrade... (the upgrade itself is in okay_editor_core)
    VsGraphShot.cpp                                                    # --vs-shot: screenshots of example graphs
    ${CMAKE_SOURCE_DIR}/shared/PlatformDisplays.cpp                    # monitor list and display-mode changes (okay::platform, shared with the player)
    ${CMAKE_SOURCE_DIR}/shared/FileDialog.cpp                          # open / save / folder dialogs: system dialogs or the built-in browser (model)
    ${CMAKE_SOURCE_DIR}/shared/FileDialogUI.cpp)                       # the built-in browser's window
target_compile_definitions(okay-editor PRIVATE ${OKAY_VERSION_DEFINE} OKAY_UI_DEFAULT_BACKEND_OKAYUI=1)
# The Android build starts the SDK tools through okay's one process starter (tools/okay-cli/Process.cpp). It comes with
# okay_cli_lib when the okay program is built; otherwise the editor compiles it itself.
target_sources(okay-editor PRIVATE $<$<NOT:$<TARGET_EXISTS:okay_cli_lib>>:${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp>)
target_compile_definitions(okay-editor PRIVATE OKAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")   # AndroidBuild.cpp: the checkout to compile the Android player from
target_compile_features(okay-editor PRIVATE cxx_std_17)
target_include_directories(okay-editor BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)   # "imgui.h" is OkayUI's
target_include_directories(okay-editor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/launcher   # editor/: shared/ScriptIdeApp.hpp includes ScriptIde.hpp
    ${CMAKE_SOURCE_DIR}/okayui/include ${CMAKE_SOURCE_DIR}/okayui/screens ${CMAKE_SOURCE_DIR}/okayui/soft ${CMAKE_SOURCE_DIR}/tools/okay-cli)
# The editor's model (EditorState, automation, menus' actions, Inspector model, Project panel model, upgrade, autosave): the
# okay_editor_core library (top CMakeLists.txt), shared with the okay program, the tests and the mobile app.
target_link_libraries(okay-editor PRIVATE okay_editor_core okay::engine okay_ui okay_ui_screens okay_ui_soft)
# View > Panels > Command Line (shared/CommandLinePanel.hpp): okay's commands run inside the editor. okay_cli_panel is made after
# this folder (top CMakeLists.txt, with okay_cli_lib), so it is named through generator expressions; without it the panel is absent.
target_link_libraries(okay-editor PRIVATE $<TARGET_NAME_IF_EXISTS:okay_cli_panel>)
target_compile_definitions(okay-editor PRIVATE $<$<TARGET_EXISTS:okay_cli_panel>:OKAY_HAVE_CLI_PANEL=1>)
# File > Game Installer... (OkayInstaller stage 4, docs/engine/okayinstaller_app.md section 10): its own window file, on the
# installer's library and its look (installer/app, added before this folder). Without OkayInstaller (OKAY_BUILD_INSTALLER=OFF)
# a stub keeps the menu item and says so.
if(TARGET okayinstall_app_ui)
    target_sources(okay-editor PRIVATE InstallerBuilderModel.cpp InstallerBuilderPanel.cpp)
    set_source_files_properties(InstallerBuilderPanel.cpp PROPERTIES COMPILE_DEFINITIONS OKAY_INSTBUILD_IN_EDITOR=1)
    target_link_libraries(okay-editor PRIVATE okayinstall_app_ui)
else()
    target_sources(okay-editor PRIVATE InstallerBuilderStub.cpp)
endif()
if(WIN32)
    # Embed the OkaySpace app icon so OkayEngine.exe shows a real taskbar /
    # Explorer / shortcut icon (same icon as the launcher, so they match).
    enable_language(RC)
    target_sources(okay-editor PRIVATE okayspace.rc)
    okay_win_version(okay-editor "OkaySpace Editor" "OkayEngine.exe")
    target_link_libraries(okay-editor PRIVATE comdlg32 ole32 shell32 user32)
    # dbghelp: the crash handler resolves each backtrace frame to a function name
    # (and file:line where available) so okay_crash.txt is human-readable.
    target_link_libraries(okay-editor PRIVATE dbghelp)
    # Keep DWARF line info in the shipped editor so a crash's module+offset backtrace
    # resolves to exact source lines (addr2line) and dbghelp can report file:line.
    # Debug info lives in a separate part of the PE and doesn't slow the code.
    target_compile_options(okay-editor PRIVATE -g)
    target_link_options(okay-editor PRIVATE -g)
endif()
set_target_properties(okay-editor PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME "OkayEngine")    # the name the launcher looks for

# On Windows, build the editor as a GUI app so no console window opens behind it
# (it's launched from the launcher). The headless --selftest is CI-only (Linux).
if(WIN32)
    set_target_properties(okay-editor PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# Headless self-test of the editor's (non-GUI) logic for CI.
if(OKAY_BUILD_TESTS)
    add_test(NAME editor COMMAND okay-editor --selftest)
endif()

# EXPERIMENTAL Xbox One Developer Mode (UWP) export entry in File > Build Settings. OFF unless -DOKAY_BUILD_XBOX_UWP=ON
# (docs/platform/xbox_uwp.md). Header-only: nothing to link.
if(OKAY_BUILD_XBOX_UWP)
    target_compile_definitions(okay-editor PRIVATE OKAY_XBOX_UWP_EXPORT=1)   # only the File > Build Settings export entry: NEVER OKAY_XBOX_UWP, which makes the engine headers act as the Xbox app (no WinHTTP, Xbox IPC and sign-in)
    target_include_directories(okay-editor PRIVATE ${CMAKE_SOURCE_DIR}/platform/xbox_uwp)
endif()

if(OKAY_ENABLE_TEST_HOOKS)   # scripted input for headless runs (shared/TestHooks.hpp); off in every normal and release build
    target_compile_definitions(okay-editor PRIVATE OKAY_ENABLE_TEST_HOOKS=1)
endif()
