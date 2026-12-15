# Engine C interface (okay/CApi/okay.h, docs/feature_map/41-build-tools-infra.md 41.17): one static library, okay_c, that
# other languages link to run on the engine (the Rust library in rust/ is the first user). On in every build that has its
# parts (rule 17): the engine, OkayUI's software painter and OkayInstaller's core (Verify files and the Versions page use it).
# In the browser (Emscripten, OKAY_BUILD_WEB_APP) and in a phone app (iOS: okay-ios-app) there are no installs: OkayInstaller's
# core is not built there, and the Versions page, Verify files and the download queue answer "not on this device" (Launcher.cpp,
# OKAY_CAPI_NO_INSTALLS).
# A browser page and a phone app (iOS, Android) install no editor versions: no OkayInstaller core there (OKAY_CAPI_NO_INSTALLS).
set(_okay_c_installs ON)
if(EMSCRIPTEN OR OKAY_IOS OR ANDROID)
    set(_okay_c_installs OFF)
endif()
if(NOT TARGET okay_engine OR NOT TARGET okay_ui_soft OR (_okay_c_installs AND NOT TARGET okayinstall_core))
    message(STATUS "Engine C interface (okay_c): not built, it needs okay_engine, okay_ui_soft and okayinstall_core in the build")
    return()
endif()

add_library(okay_c STATIC
    Common.cpp      # errors, strings, the version
    Engine.cpp      # the scene runtime, objects, input, the frame loop, pictures, Automation commands
    Ui.cpp          # a window drawn by OkayUI
    Editor.cpp      # okay_editor_open: the editor's state and Automation host, no window
    Editor2D.cpp    # the touch editor's 2D part: sprites with their pictures, tile maps painted by finger, layers, one-tap physics
    Launcher.cpp    # the launcher's data and actions, through the launcher's own code below
    Account.cpp     # sign-in, profile, friends, invites, notifications and deleting the account (the account service's code)
    Social.cpp      # messages, reports and blocks (the launcher's social code)
    ChatExtras.cpp  # Messages extras: the list's typing and receipts, playing a voice message
    Forums.cpp      # the forums: sections, threads, replies, votes, joining, edits, moderation
    Servers.cpp     # the game server list, favourites and history (servers.cfg), pings and who is playing
    Marketplace.cpp # the Marketplace, the Community showcase and public profiles (okay::Workshop, okay::Profiles)
    Cloud.cpp       # projects backed up to the account (ProjectSync) and games shared to test (TestSessions)
    Updates.cpp     # the app's own updates: its versions list on our server and its content through Live Updates
    Profile.cpp     # your profile, profile colours, online status, public profiles, the showcase (okay::Friends, okay::Profiles)
    Settings.cpp    # privacy, blocked people, password/email/username, Download my data, appearance, notification permission
    Achievements.cpp   # your achievements on this device, points and level (okay::Achievements)
    # The editor's ImGui-free state and Automation commands, as the okay command line builds them for `okay mcp --headless`:
    ${CMAKE_SOURCE_DIR}/editor/EditorState.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationEditor.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationVs.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModeling.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelBuild.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelInspect.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelMaterial.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelOrganic.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelGameReady.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelRecipe.cpp      # (these four are in okay_editor_core's list too; AutomationModeling.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelModifiers.cpp   #  calls them, so test_capi did not link without them)
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelCurves.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationModelGeometry.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationOps.cpp
    ${CMAKE_SOURCE_DIR}/editor/MenuActions.cpp
    ${CMAKE_SOURCE_DIR}/editor/InspectorModel.cpp
    ${CMAKE_SOURCE_DIR}/editor/AutomationClaudeCode.cpp   # the AI Agent's Claude Code backend (AutomationEditor.cpp refers to it)
    ${CMAKE_SOURCE_DIR}/shared/FileDialog.cpp             # EditorState closes a file picker it may have open
    # The launcher's logic files, compiled here as the tests and OkayConsole compile them (one copy of the code, rule 19c):
    ${CMAKE_SOURCE_DIR}/shared/CoverArt.cpp       # game covers and the no-cover art (the launcher's and OkayConsole's)
    ${CMAKE_SOURCE_DIR}/shared/GameLibrary.cpp
    ${CMAKE_SOURCE_DIR}/shared/DownloadQueue.cpp
    ${CMAKE_SOURCE_DIR}/shared/FileLock.cpp
    ${CMAKE_SOURCE_DIR}/shared/ChatSeen.cpp       # which chat messages were read (chat_seen_<account>.cfg, the launcher's file)
    ${CMAKE_SOURCE_DIR}/shared/ChatEmoji.cpp      # the chat's emoji drawings and reaction palette (the launcher's)
    ${CMAKE_SOURCE_DIR}/shared/ProgramLink.cpp
    ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
if(_okay_c_installs)   # installed versions and Verify files: a desktop's (OkayInstaller's core)
    target_sources(okay_c PRIVATE
        ${CMAKE_SOURCE_DIR}/launcher/VersionsManager.cpp
        ${CMAKE_SOURCE_DIR}/launcher/VersionsInstall.cpp
        ${CMAKE_SOURCE_DIR}/launcher/VersionsNet.cpp
        ${CMAKE_SOURCE_DIR}/launcher/InstallVerify.cpp)
    target_link_libraries(okay_c PUBLIC okayinstall_core)
else()
    target_compile_definitions(okay_c PRIVATE OKAY_CAPI_NO_INSTALLS=1)
endif()
# The update key(s) the app versions list and the app's content must be signed with (the launcher's key, CMakeLists.txt).
if(OKAY_UPDATE_TRUSTED_KEYS)
    target_compile_definitions(okay_c PRIVATE OKAY_UPDATE_TRUSTED_KEYS="${OKAY_UPDATE_TRUSTED_KEYS}")
endif()
target_include_directories(okay_c PUBLIC ${CMAKE_SOURCE_DIR}/engine/include)
target_include_directories(okay_c BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)   # "imgui.h" is OkayUI's (shared/CoverArt is in those names)
target_include_directories(okay_c PRIVATE
    ${CMAKE_SOURCE_DIR}/shared
    ${CMAKE_SOURCE_DIR}/launcher
    ${CMAKE_SOURCE_DIR}/editor
    ${CMAKE_SOURCE_DIR}/tools/okay-cli
    ${CMAKE_SOURCE_DIR}/engine/src/Render)   # InstallVerify.cpp's zip reader uses the engine's inflate header there
target_compile_features(okay_c PUBLIC cxx_std_17)
target_link_libraries(okay_c PUBLIC okay::engine okay_ui_soft okay_ui okay::crypto)
find_package(Threads)
if(TARGET Threads::Threads)
    target_link_libraries(okay_c PUBLIC Threads::Threads)
endif()
if(WIN32)
    target_link_libraries(okay_c PUBLIC shell32 comdlg32 ole32 user32 ws2_32 winhttp)
endif()

# The link line a program outside CMake needs (the Rust library's build.rs reads it): every static library and object file
# okay_c brings in, then the system libraries, one per line, in ${CMAKE_BINARY_DIR}/okay_c_link.txt. Worked out here by
# walking the targets' link properties, so it stays right when a library is added to the engine.
function(_okay_c_link_closure root out_var)
    set(_seen "")
    set(_items "")
    set(_queue ${root})
    while(_queue)
        list(GET _queue 0 _t)
        list(REMOVE_AT _queue 0)
        string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" _t "${_t}")
        if(_t STREQUAL "" OR _t IN_LIST _seen)
            continue()
        endif()
        list(APPEND _seen "${_t}")
        if(TARGET ${_t})
            get_target_property(_alias ${_t} ALIASED_TARGET)
            if(_alias)
                list(APPEND _queue ${_alias})
                continue()
            endif()
            get_target_property(_type ${_t} TYPE)
            get_target_property(_imported ${_t} IMPORTED)
            if(_type STREQUAL "STATIC_LIBRARY" AND NOT _imported)
                list(APPEND _items "$<TARGET_FILE:${_t}>")
            elseif(_imported AND NOT _type STREQUAL "INTERFACE_LIBRARY")
                list(APPEND _items "$<TARGET_FILE:${_t}>")
            endif()
            if(NOT _type STREQUAL "INTERFACE_LIBRARY")
                get_target_property(_libs ${_t} LINK_LIBRARIES)
                if(_libs)
                    list(APPEND _queue ${_libs})
                endif()
            endif()
            get_target_property(_ilibs ${_t} INTERFACE_LINK_LIBRARIES)
            if(_ilibs)
                list(APPEND _queue ${_ilibs})
            endif()
            get_target_property(_isrc ${_t} INTERFACE_SOURCES)   # the engine's input host object (engine/CMakeLists.txt)
            if(_isrc)
                foreach(_s IN LISTS _isrc)
                    if(_s MATCHES "TARGET_OBJECTS")
                        list(APPEND _items "${_s}")
                    endif()
                endforeach()
            endif()
        elseif(NOT _t MATCHES "^\\$<")
            list(APPEND _items "${_t}")   # a system library ("dl", "-pthread")
        else()
            list(APPEND _items "${_t}")   # a generator expression: file(GENERATE) works it out
        endif()
    endwhile()
    set(${out_var} "${_items}" PARENT_SCOPE)
endfunction()
_okay_c_link_closure(okay_c _okay_c_link)
string(REPLACE ";" "\n" _okay_c_link_text "${_okay_c_link}")
# A multi-config generator (Visual Studio, Ninja Multi-Config) gives every configuration its own library paths, so one
# file per configuration there (okay_c_link_Debug.txt...); one file for the same content twice is a CMake error.
get_property(_okay_c_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_okay_c_multi)
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/okay_c_link_$<CONFIG>.txt" CONTENT "${_okay_c_link_text}\n")
else()
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/okay_c_link.txt" CONTENT "${_okay_c_link_text}\n")
endif()
