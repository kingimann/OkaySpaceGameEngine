# The okayscript_bench test: counts the instructions of OkayScript hot loops (bench_okayscript --count), read from the
# CPU's own counter of retired user-space instructions around OkayScriptVM::Load only (the script itself; perf_event_open,
# okayscript/native/tests/bench/instruction_counter.hpp), and fails when a case gets more than 10% slower than its
# stored baseline in tests/okayscript_bench_baseline.txt ("case instructions" per line).
#   cmake -DBENCH=<bench_okayscript> -DBASELINE=<file> -P okayscript_bench.cmake
# Without a hardware counter (perf_event_paranoid above 2, a virtual machine or runner without one) it prints
# "okayscript_bench skipped" and ctest counts it as skipped. Release builds on Linux only (the baseline is for
# optimised code).
# The baseline's "counter" line says what took its numbers. "counter perf" is this counter: the numbers are compared.
# "counter callgrind" is the old valgrind count (third-party, CLAUDE.md rule 19a), close to this counter's but not
# equal, so nothing is compared: the test prints this machine's counts as ready baseline lines and is skipped, so a
# different way of counting never fails it. Re-take the baseline on a machine with a counter: paste those lines into
# the baseline file and change its counter line to "counter perf".
file(STRINGS "${BASELINE}" lines REGEX "^[a-z]+ [0-9]+")
file(STRINGS "${BASELINE}" counter_line REGEX "^counter [a-z]+")
string(REGEX REPLACE "^counter " "" counter "${counter_line}")
if(NOT counter STREQUAL "perf" AND NOT counter STREQUAL "callgrind")
    message(FATAL_ERROR "okayscript_bench: ${BASELINE} has no \"counter perf\" or \"counter callgrind\" line")
endif()
set(failed OFF)
set(retake "")
foreach(line IN LISTS lines)
    string(REGEX MATCH "^([a-z]+) ([0-9]+)" _ "${line}")
    set(name "${CMAKE_MATCH_1}")
    set(base "${CMAKE_MATCH_2}")
    execute_process(COMMAND "${BENCH}" --count "${name}"
                    RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
    string(STRIP "${err}" err)
    if(rc EQUAL 125)
        message("okayscript_bench skipped: ${err}")
        return()
    endif()
    string(REGEX MATCH "bench_okayscript: ([0-9]+) instructions" _ "${err}")
    set(got "${CMAKE_MATCH_1}")
    if(NOT rc EQUAL 0 OR got STREQUAL "")
        message("${name}: bench_okayscript failed (${rc}): ${err}")
        set(failed ON)
        continue()
    endif()
    string(APPEND retake "${name} ${got}\n")
    math(EXPR limit "${base} + ${base} / 10")
    if(NOT counter STREQUAL "perf")
        message("${name}: ${got} instructions (old callgrind baseline ${base}, not compared)")
    elseif(got GREATER limit)
        message("${name}: ${got} instructions, more than 10% over the baseline ${base} (limit ${limit})")
        set(failed ON)
    else()
        message("${name}: ${got} instructions (baseline ${base}, limit ${limit})")
    endif()
endforeach()
if(failed)
    message(FATAL_ERROR "okayscript_bench: a hot loop got slower or did not run")
endif()
if(NOT counter STREQUAL "perf")
    message("okayscript_bench skipped: the baseline is from callgrind; re-take it with these lines and \"counter perf\":\n${retake}")
endif()
