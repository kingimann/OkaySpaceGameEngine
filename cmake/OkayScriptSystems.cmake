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
# One OkayScript runtime per program (design note 78 of docs/scripting/okayscript_systems_design.md): the standard
# library (okay.core, the okay.mem heap, ...) is compiled once, into the runtime object, and every system object is built
# with --shared-runtime, so it holds only its own module and calls the runtime (and the systems it imports) for the
# rest. A block one system allocates may be freed by another, and one system may `import engine.<module>` another and
# call it directly. The systems may sit in different libraries (okay_brotli, okay_engine) and a program may link one or
# both: the runtime is in the one library they all link (okay_okayscript_host), so a program has it once.
#
# okay_okayscript_runtime(<host target>)
#   once, on the library every target with OkayScript systems links (okay_okayscript_host, engine/CMakeLists.txt):
#   adds the runtime object, written by `okayscript build --emit runtime <every system's file>`. The list of systems is
#   read when the build files are generated (a target property each okay_okayscript_system call adds to), so systems
#   added later in other folders are in it.
# okay_okayscript_system(<target> NAME <NAME> SOURCE <file.okay> [DEFAULT_OFF])
#   DEFAULT_OFF: the system is built in only with -DOKAY_OKAYSCRIPT_<NAME>=ON (integrated and tested, but slower than
#   its C++ version on a measured path, so the engine keeps the C++ until it is not: docs/status/okayscript_migration.md).
#   Otherwise it compiles <file.okay> (with --release: overflow wraps as C++ unsigned arithmetic does; bounds checks stay;
#   --panic-hook: a failed check is logged by engine/src/Core/OkayScriptHost.cpp before the process ends; and
#   --shared-runtime) for the build's target and adds it to <target>, which must link the host target; defines
#   OKAY_OKAYSCRIPT_<NAME>=1 on <target> (PUBLIC) so the system's C++ header calls the OkayScript functions instead of
#   its C++ fallback. A system that imports another system's module needs nothing more: when that other system is
#   switched off (-DOKAY_OKAYSCRIPT_<OTHER>=OFF), its module is compiled into the runtime instead.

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

function(okay_okayscript_runtime host)
    if(NOT OKAY_OKAYSCRIPT_TARGET)
        return()
    endif()
    set_property(GLOBAL PROPERTY OKAY_OKAYSCRIPT_RUNTIME_HOST ${host})
    set(dir "${CMAKE_BINARY_DIR}/okayscript-objects")
    set(obj "${dir}/okayscript_runtime.o")
    # The systems, one per line; rewritten only when the list changes, so the runtime is rebuilt when a system is
    # switched on or off (Makefile generators do not rerun a command whose arguments changed).
    set(list "${dir}/okayscript_runtime.systems")
    file(GENERATE OUTPUT "${list}" CONTENT "$<JOIN:$<TARGET_PROPERTY:${host},OKAY_OKAYSCRIPT_SOURCES>,\n>\n")
    add_custom_command(
        OUTPUT "${obj}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}"
        COMMAND "${OKAY_OKAYSCRIPT_COMPILER}" build --emit runtime --release --panic-hook --target ${OKAY_OKAYSCRIPT_TARGET}
                "$<TARGET_PROPERTY:${host},OKAY_OKAYSCRIPT_SOURCES>" -o "${obj}"
        DEPENDS okayscript_native_compiler ${OKAY_OKAYSCRIPT_COMPILER_INPUTS} ${OKAY_OKAYSCRIPT_ENGINE_SOURCES} "${list}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "OkayScript: the runtime the engine's systems share"
        COMMAND_EXPAND_LISTS
        VERBATIM)
    set_source_files_properties("${obj}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(${host} PRIVATE "${obj}")
    add_dependencies(${host} okayscript_native_compiler)
endfunction()

function(okay_okayscript_system target)
    cmake_parse_arguments(OKS "DEFAULT_OFF" "NAME;SOURCE" "" ${ARGN})
    if(NOT OKS_NAME OR NOT OKS_SOURCE)
        message(FATAL_ERROR "okay_okayscript_system(${target}): NAME and SOURCE are required")
    endif()
    set(_oks_default ON)
    if(OKS_DEFAULT_OFF)
        set(_oks_default OFF)
    endif()
    option(OKAY_OKAYSCRIPT_${OKS_NAME} "Use the OkayScript version of ${OKS_NAME} (OFF: its C++ version)" ${_oks_default})
    if(NOT OKAY_OKAYSCRIPT_TARGET OR NOT OKAY_OKAYSCRIPT_${OKS_NAME})
        return()
    endif()
    get_property(host GLOBAL PROPERTY OKAY_OKAYSCRIPT_RUNTIME_HOST)
    if(NOT host)
        message(FATAL_ERROR "okay_okayscript_system(${target}): call okay_okayscript_runtime(<host library>) first")
    endif()
    get_filename_component(src "${OKS_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    set_property(TARGET ${host} APPEND PROPERTY OKAY_OKAYSCRIPT_SOURCES "${src}")
    string(TOLOWER "${OKS_NAME}" lower)
    set(obj "${CMAKE_BINARY_DIR}/okayscript-objects/${lower}.o")
    add_custom_command(
        OUTPUT "${obj}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/okayscript-objects"
        COMMAND "${OKAY_OKAYSCRIPT_COMPILER}" build --release --panic-hook --shared-runtime --target ${OKAY_OKAYSCRIPT_TARGET}
                --emit obj "${src}" -o "${obj}"
        DEPENDS okayscript_native_compiler ${OKAY_OKAYSCRIPT_COMPILER_INPUTS} ${OKAY_OKAYSCRIPT_ENGINE_SOURCES}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "OkayScript: ${OKS_NAME} (${OKS_SOURCE})"
        VERBATIM)
    set_source_files_properties("${obj}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(${target} PRIVATE "${obj}")
    add_dependencies(${target} okayscript_native_compiler)
    target_compile_definitions(${target} PUBLIC OKAY_OKAYSCRIPT_${OKS_NAME}=1)
endfunction()

# okay.math's own code in the script VM (design note 235 of docs/scripting/okayscript_systems_design.md): the native
# compiler built above writes okayscript/src/MathKernels.okay (export "C" functions that call okay.math) as an object
# for the build's target, and okayscript_lang links it, so `okayscript script` gives a program's bits for math.Sin and
# the rest. Where OkayScript cannot write objects (OKAY_OKAYSCRIPT_TARGET is empty: MSVC, macOS, the web,
# OKAY_OKAYSCRIPT_SYSTEMS=OFF), okayscript_lang is built with OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE: those functions use
# the C library as before (they can be 1 ulp from okay.math), so the engine's and players' scripts still run. Only the
# bootstrap compiler inside okayscript/native/build.sh has no table at all (OKAYSCRIPT_NO_MATH_KERNELS).
function(okay_okayscript_math_kernels lib)
    if(NOT OKAY_OKAYSCRIPT_TARGET)
        target_compile_definitions(${lib} PRIVATE OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE)
        message(STATUS "okay.math in scripts: the C library (${OKAY_OKAYSCRIPT_WHY_NOT}); math.Sin and the like can differ "
                       "from a compiled program's by 1 ulp in this build")
    else()
        set(obj "${CMAKE_BINARY_DIR}/okayscript-objects/okayscript_math_kernels.o")
        add_custom_command(
            OUTPUT "${obj}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/okayscript-objects"
            COMMAND "${OKAY_OKAYSCRIPT_COMPILER}" build --release --target ${OKAY_OKAYSCRIPT_TARGET} --emit obj
                    "${CMAKE_SOURCE_DIR}/okayscript/src/MathKernels.okay" -o "${obj}"
            DEPENDS okayscript_native_compiler ${OKAY_OKAYSCRIPT_COMPILER_INPUTS} "${CMAKE_SOURCE_DIR}/okayscript/src/MathKernels.okay"
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            COMMENT "OkayScript: okay.math for the script VM"
            VERBATIM)
        # okayscript_lang is made in another folder (okayscript/), where this folder's rule for the object is not seen: a
        # target here makes it, and every program that links okayscript_lang links the object (by its path)
        add_custom_target(okayscript_math_kernels DEPENDS "${obj}")
        add_dependencies(${lib} okayscript_math_kernels)
        target_link_libraries(${lib} INTERFACE "${obj}")
        message(STATUS "okay.math in scripts: okay.math's own compiled code (${OKAY_OKAYSCRIPT_TARGET})")
    endif()
    # The check that one way was chosen, and never the bootstrap's: with the object linked there is no define, without
    # it OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE (a build with neither would not link; one with NO_MATH_KERNELS would stop
    # every script at math.Sin)
    get_target_property(defs ${lib} COMPILE_DEFINITIONS)
    get_target_property(links ${lib} INTERFACE_LINK_LIBRARIES)
    if(NOT defs)
        set(defs "")
    endif()
    if(NOT links)
        set(links "")
    endif()
    set(has_obj OFF)
    if(links MATCHES "okayscript_math_kernels")
        set(has_obj ON)
    endif()
    set(unavailable OFF)
    if("OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE" IN_LIST defs)
        set(unavailable ON)
    endif()
    if("OKAYSCRIPT_NO_MATH_KERNELS" IN_LIST defs OR has_obj STREQUAL unavailable)
        message(FATAL_ERROR "okay.math in scripts: ${lib} must link the compiled okay.math (OkayScript target "
                            "'${OKAY_OKAYSCRIPT_TARGET}') or be built with OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE, one of the two "
                            "(defines: ${defs}; links: ${links})")
    endif()
endfunction()
okay_okayscript_math_kernels(okayscript_lang)
