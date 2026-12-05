# Engine systems written in OkayScript (docs/status/okayscript_migration.md).
#
# The engine's own C++ build compiles OkayScript's native compiler (okayscript/native/build.sh --compiler-only, with
# the host's C++ compiler, also when the engine itself is cross-compiled for Windows) and then each migrated system's
# .okay file into an object linked into the engine. The C++ version of every migrated system stays in the engine as
# its fallback until the tracker marks it "Original C++ implementation retired":
#   -DOKAY_OKAYSCRIPT_SYSTEMS=OFF          every system uses its C++ version
#   -DOKAY_OKAYSCRIPT_<NAME>=OFF           one system uses its C++ version
# A build where OkayScript cannot be compiled (no bash or host g++, or a target OkayScript does not write yet: MSVC,
# macOS, iOS, Android, the web) uses the C++ versions and says so once.
#
# okay_okayscript_system(<target> NAME <NAME> SOURCE <file.okay> [NEEDS <OTHER>...])
#   compiles <file.okay> (with --release: overflow wraps as C++ unsigned arithmetic does; bounds checks stay; and
#   --panic-hook: a failed check is logged by engine/src/Core/OkayScriptHost.cpp before the process ends; <target>
#   links okay_okayscript_host, which holds it) for the build's target and adds it to <target>; defines OKAY_OKAYSCRIPT_<NAME>=1 on <target> (PUBLIC) so the system's C++
#   header calls the OkayScript functions instead of its C++ fallback. NEEDS names systems whose C functions it calls.

option(OKAY_OKAYSCRIPT_SYSTEMS "Build engine systems written in OkayScript (their C++ versions stay as the fallback)" ON)

set(OKAY_OKAYSCRIPT_TARGET "")
set(OKAY_OKAYSCRIPT_WHY_NOT "")
if(OKAY_OKAYSCRIPT_SYSTEMS)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _oks_cpu)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND _oks_cpu MATCHES "^(x86_64|amd64)$")
        set(OKAY_OKAYSCRIPT_TARGET linux-x64)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND _oks_cpu MATCHES "^(aarch64|arm64)$")
        set(OKAY_OKAYSCRIPT_TARGET linux-arm64)
    elseif(WIN32 AND MINGW AND _oks_cpu MATCHES "^(x86_64|amd64)$")
        set(OKAY_OKAYSCRIPT_TARGET windows-x64)
    else()
        set(OKAY_OKAYSCRIPT_WHY_NOT "OkayScript does not write objects for ${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR} with ${CMAKE_CXX_COMPILER_ID} yet")
    endif()
    if(OKAY_OKAYSCRIPT_TARGET)
        find_program(OKAY_OKAYSCRIPT_BASH bash)
        if(CMAKE_CROSSCOMPILING OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            find_program(OKAY_OKAYSCRIPT_HOST_CXX NAMES g++ c++)
        else()
            set(OKAY_OKAYSCRIPT_HOST_CXX "${CMAKE_CXX_COMPILER}")
        endif()
        if(NOT CMAKE_HOST_UNIX OR NOT OKAY_OKAYSCRIPT_BASH OR NOT OKAY_OKAYSCRIPT_HOST_CXX)
            set(OKAY_OKAYSCRIPT_WHY_NOT "building the OkayScript compiler needs bash and a host g++")
            set(OKAY_OKAYSCRIPT_TARGET "")
        endif()
    endif()
else()
    set(OKAY_OKAYSCRIPT_WHY_NOT "OKAY_OKAYSCRIPT_SYSTEMS is OFF")
endif()

if(OKAY_OKAYSCRIPT_TARGET)
    message(STATUS "OkayScript engine systems: on (${OKAY_OKAYSCRIPT_TARGET})")
    set(OKAY_OKAYSCRIPT_OUT "${CMAKE_BINARY_DIR}/okayscript-native")
    set(OKAY_OKAYSCRIPT_COMPILER "${OKAY_OKAYSCRIPT_OUT}/okayscript")
    # Everything the compiler is built from: build.sh rebuilds only what changed.
    file(GLOB_RECURSE _oks_compiler_inputs CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/okayscript/native/src/*"
        "${CMAKE_SOURCE_DIR}/okayscript/okay/*.okay"
        "${CMAKE_SOURCE_DIR}/okayscript/src/*.cpp"
        "${CMAKE_SOURCE_DIR}/okayscript/include/*"
        "${CMAKE_SOURCE_DIR}/okayscript/cli/main.cpp"
        "${CMAKE_SOURCE_DIR}/tools/okaycodegen/*.cpp"
        "${CMAKE_SOURCE_DIR}/tools/okaycodegen/*.hpp"
        "${CMAKE_SOURCE_DIR}/tools/okaycodegen/build.sh"
        "${CMAKE_SOURCE_DIR}/tools/okayms/src/*.cpp"
        "${CMAKE_SOURCE_DIR}/tools/okayms/include/okayms/*.hpp")
    cmake_host_system_information(RESULT _oks_cores QUERY NUMBER_OF_PHYSICAL_CORES)
    if(NOT _oks_cores OR _oks_cores LESS 1)
        set(_oks_cores 2)
    endif()
    add_custom_command(
        OUTPUT "${OKAY_OKAYSCRIPT_COMPILER}"
        COMMAND ${CMAKE_COMMAND} -E env "CXX=${OKAY_OKAYSCRIPT_HOST_CXX}" "JOBS=${_oks_cores}"
                "OKAYSCRIPT_OUT=${OKAY_OKAYSCRIPT_OUT}"
                "${OKAY_OKAYSCRIPT_BASH}" "${CMAKE_SOURCE_DIR}/okayscript/native/build.sh" --compiler-only
        DEPENDS ${_oks_compiler_inputs} "${CMAKE_SOURCE_DIR}/okayscript/native/build.sh"
        COMMENT "Building the OkayScript compiler (host tool)"
        VERBATIM)
    add_custom_target(okayscript_native_compiler DEPENDS "${OKAY_OKAYSCRIPT_COMPILER}")
    # The compiler's own inputs, for the system objects below: they are made in other folders (engine/), where a
    # Makefile generator cannot see this folder's rule for the compiler file, so they depend on the target (order) and
    # on these sources (rebuild when the compiler changes) instead of on the compiler file.
    set(OKAY_OKAYSCRIPT_COMPILER_INPUTS ${_oks_compiler_inputs} "${CMAKE_SOURCE_DIR}/okayscript/native/build.sh")
    # The engine's OkayScript files import each other and okay.*: any change rebuilds every system object (they are small).
    file(GLOB_RECURSE OKAY_OKAYSCRIPT_ENGINE_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/okayscript/engine/*.okay")
else()
    message(STATUS "OkayScript engine systems: off, the C++ versions are used (${OKAY_OKAYSCRIPT_WHY_NOT})")
endif()

function(okay_okayscript_system target)
    cmake_parse_arguments(OKS "" "NAME;SOURCE" "NEEDS" ${ARGN})
    if(NOT OKS_NAME OR NOT OKS_SOURCE)
        message(FATAL_ERROR "okay_okayscript_system(${target}): NAME and SOURCE are required")
    endif()
    option(OKAY_OKAYSCRIPT_${OKS_NAME} "Use the OkayScript version of ${OKS_NAME} (OFF: its C++ version)" ON)
    if(NOT OKAY_OKAYSCRIPT_TARGET OR NOT OKAY_OKAYSCRIPT_${OKS_NAME})
        return()
    endif()
    # NEEDS: other OkayScript systems whose C functions this one calls; without them its C++ version is used.
    foreach(need IN LISTS OKS_NEEDS)
        if(NOT OKAY_OKAYSCRIPT_${need})
            message(STATUS "OkayScript ${OKS_NAME}: needs ${need} (OKAY_OKAYSCRIPT_${need} is OFF), its C++ version is used")
            return()
        endif()
    endforeach()
    get_filename_component(src "${OKS_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    string(TOLOWER "${OKS_NAME}" lower)
    set(obj "${CMAKE_BINARY_DIR}/okayscript-objects/${lower}.o")
    add_custom_command(
        OUTPUT "${obj}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/okayscript-objects"
        COMMAND "${OKAY_OKAYSCRIPT_COMPILER}" build --release --panic-hook --target ${OKAY_OKAYSCRIPT_TARGET} --emit obj
                "${src}" -o "${obj}"
        DEPENDS okayscript_native_compiler ${OKAY_OKAYSCRIPT_COMPILER_INPUTS} ${OKAY_OKAYSCRIPT_ENGINE_SOURCES}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "OkayScript: ${OKS_NAME} (${OKS_SOURCE})"
        VERBATIM)
    set_source_files_properties("${obj}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(${target} PRIVATE "${obj}")
    add_dependencies(${target} okayscript_native_compiler)
    target_compile_definitions(${target} PUBLIC OKAY_OKAYSCRIPT_${OKS_NAME}=1)
endfunction()
