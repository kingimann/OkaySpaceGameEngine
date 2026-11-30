# okay-input-cli: the OkayInput stage 6 test tool (docs/engine/input_plan.md section 13.5), until stage 7's app. okay_input
# plus okay::platform for the controllers. On Windows it sends through SendInput when --virtual-output is given; elsewhere
# it only prints (a fake sink). Added from the top-level CMakeLists.txt after engine/, which makes okay_platform.
# Shipped in the Windows release's Tools folder (scripts/build-windows-dist.sh).
add_executable(okay-input-cli main.cpp)
target_link_libraries(okay-input-cli PRIVATE okay_input okay_platform)
set_target_properties(okay-input-cli PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(OKAY_BUILD_TESTS)
    # Runs a profile on a capture through the fake sink: the tool's own path (dry run and --virtual-output on Linux).
    add_test(NAME okay_input_cli_replay
             COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:okay-input-cli> -DDIR=${PROJECT_SOURCE_DIR}/okayinput/tests/data
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_replay.cmake)
endif()
