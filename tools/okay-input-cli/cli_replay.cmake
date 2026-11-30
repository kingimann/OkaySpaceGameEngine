# Test okay_input_cli_replay (OkayInput stage 6): okay-input-cli runs okayinput/tests/data/virtual_output.okayremap on the
# capture virtual_output.okaypadcap through the fake sink (a dry run, then --virtual-output, which on Linux is the fake
# sink too). Expected lines worked out by hand from the capture: A presses Space, A+B keeps it (two owners, one press),
# B alone keeps it, nothing releases it; X is the left mouse button; the right stick fully right at 1200 px/s and
# 1/120 s a frame moves 10 px a frame for 20 frames; everything is released at the end.
function(run_cli out)
    execute_process(COMMAND ${CLI} --map ${DIR}/virtual_output.okayremap --replay ${DIR}/virtual_output.okaypadcap ${ARGN}
                    OUTPUT_VARIABLE o ERROR_VARIABLE e RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "okay-input-cli ${ARGN} exited with ${rc}:\n${o}\n${e}")
    endif()
    set(${out} "${o}" PARENT_SCOPE)
endfunction()
function(expect_count text pattern n what)
    string(REGEX MATCHALL "${pattern}" m "${text}")
    list(LENGTH m got)
    if(NOT got EQUAL n)
        message(FATAL_ERROR "${what}: expected ${n} of \"${pattern}\", got ${got}:\n${text}")
    endif()
endfunction()

run_cli(dry)
expect_count("${dry}" "Dry run: virtual output is OFF" 1 "dry run")
expect_count("${dry}" "virtual output ON" 0 "dry run says nothing is on")
expect_count("${dry}" "would send: key down space \\(scan 0x39\\)" 1 "dry run")
expect_count("${dry}" "would send: key up space" 1 "dry run")
expect_count("${dry}" "would send: button down left" 1 "dry run")
expect_count("${dry}" "would send: button up left" 1 "dry run")
expect_count("${dry}" "would send: move \\+10 \\+0" 20 "dry run")
expect_count("${dry}" "sent: " 0 "dry run sends nothing")
expect_count("${dry}" "events printed: 24" 1 "dry run total")

run_cli(on --virtual-output)
expect_count("${on}" "virtual output ON \\(the --virtual-output flag" 1 "--virtual-output")
expect_count("${on}" "nothing is sent outside this program" 1 "--virtual-output on Linux")
expect_count("${on}" "would send: key down space" 1 "--virtual-output")
expect_count("${on}" "would send: key up space" 1 "--virtual-output")
expect_count("${on}" "virtual output OFF \\(okay-input-cli finished\\)" 1 "--virtual-output")
expect_count("${on}" "events printed: 24" 1 "--virtual-output total")

# A broken profile is refused with its line number, and nothing runs.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/bad_virtual_output.okayremap "okayremap 1\nkeyboard-map pause a\n")
execute_process(COMMAND ${CLI} --map ${CMAKE_CURRENT_BINARY_DIR}/bad_virtual_output.okayremap OUTPUT_VARIABLE o RESULT_VARIABLE rc)
if(rc EQUAL 0 OR NOT o MATCHES "line 2: Pause is part of the panic hotkey")
    message(FATAL_ERROR "a profile naming Pause must be refused:\n${o}")
endif()
message(STATUS "okay-input-cli replay: dry run and --virtual-output (fake sink) as expected")
