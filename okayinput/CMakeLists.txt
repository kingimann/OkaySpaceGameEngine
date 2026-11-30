# OkayInput core (docs/engine/input_plan.md sections 7 and 13.4, stage 4): the input library with no engine link. The device
# model, the pad set, the capture and replay format, remapping profiles and the remapping engine, Input (the state),
# actions and bindings, gestures, haptics requests and the recorder. It uses only these header-only files from
# engine/include: okay/Math/Mathf.hpp, okay/Math/Vec2.hpp, okay/Core/StringUtil.hpp, okay/Core/StringId.hpp and
# okay/Platform/Gamepad.hpp (the controller interface); scripts/branch_lint.py (check "okayinput") checks it.
# What it used to take from the engine is in okay/Input/InputHost.hpp (storage, accessibility, the controller source, the
# toast); okay_engine links this library PUBLIC and fills those in (engine/src/Input/EngineInputHost.cpp), so engine,
# editor, launcher, player and test code use the same headers (okay/Input/...) as before.
add_library(okay_input STATIC
    src/InputHost.cpp
    src/Input.cpp
    src/InputRecorder.cpp
    src/InputDebug.cpp
    src/Haptics.cpp
    src/GamepadInfo.cpp
    src/DeviceModel.cpp
    src/PadCapture.cpp
    src/PadRemap.cpp
    src/PadRemapEditor.cpp
    src/ControllerMapping.cpp
    src/PadProfiles.cpp
    src/ActionSet.cpp
    src/InputAsset.cpp
    src/PlayerInput.cpp
    src/InputRuntime.cpp
    src/ActionEditor.cpp
    src/InputActions.cpp
    src/GestureRecognizer.cpp
    src/Gestures.cpp
    src/RemapModel.cpp
)
# PUBLIC engine/include: the core's headers include the header-only files listed above (nothing there is linked).
target_include_directories(okay_input PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_features(okay_input PUBLIC cxx_std_17)
add_library(okay::input ALIAS okay_input)

if(OKAY_BUILD_TESTS AND NOT EMSCRIPTEN)
    # The link test: a program built against okay_input alone (no okay_engine, no okay_platform) that runs the core with
    # its default seams, a fake controller source, a remapping profile and a capture.
    add_executable(test_okay_input_alone tests/test_okay_input_alone.cpp)
    target_include_directories(test_okay_input_alone PRIVATE ${PROJECT_SOURCE_DIR}/tests)   # test_framework.hpp (header-only)
    target_link_libraries(test_okay_input_alone PRIVATE okay_input)
    add_test(NAME okay_input_alone COMMAND test_okay_input_alone)
endif()
# The core includes nothing from the engine but the header-only files listed at the top of this file: the include rule of
# scripts/branch_lint.py (check "okayinput"), run as a test too, so the list lives in one place.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(OKAY_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME okay_input_no_engine
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/branch_lint.py okayinput --root ${PROJECT_SOURCE_DIR})
endif()
