# The installation core may include from the engine only these header-only files (no engine link): fails otherwise.
# cmake -DDIR=<installer/core> -P check_no_engine.cmake
set(allowed
    "okay/Crypto/Sha256.hpp" "okay/Core/Json.hpp" "okay/Core/StringUtil.hpp" "okay/Core/FileCopy.hpp" "okay/Platform/OwnHttpDownload.hpp"
    "okay/Platform/Hardware.hpp" "ProjectCreate.hpp" "ProjectDelete.hpp" "ProjectVersion.hpp" "LongPathForm.hpp"
    "FileLock.hpp" "ChangedFiles.hpp")   # okay/Core/FileCopy.hpp: copy over an existing file (standard library only); shared/ChangedFiles.hpp: which files an update changes (standard library only); shared/FileLock.hpp: the file lock (no engine; it uses shared/OkayThreads.hpp for its short sleeps)
file(GLOB_RECURSE sources "${DIR}/src/*.cpp" "${DIR}/include/*.hpp")
set(bad "")
foreach(f ${sources})
    file(STRINGS "${f}" lines REGEX "^[ \t]*#[ \t]*include[ \t]*\"")
    foreach(l ${lines})
        string(REGEX REPLACE "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\".*" "\\1" inc "${l}")
        if(inc MATCHES "^okayinstall/")
            continue()
        endif()
        list(FIND allowed "${inc}" at)
        if(at EQUAL -1)
            list(APPEND bad "${f}: ${inc}")
        endif()
    endforeach()
    # okay::hw is only for the okayinstall_hw adapter.
    if(NOT f MATCHES "HardwareFacts\\.cpp$")
        file(STRINGS "${f}" hw REGEX "^[ \t]*#[ \t]*include[ \t]*\"okay/Platform/Hardware\\.hpp\"")
        if(hw)
            list(APPEND bad "${f}: okay/Platform/Hardware.hpp outside HardwareFacts.cpp")
        endif()
    endif()
endforeach()
if(bad)
    string(REPLACE ";" "\n  " text "${bad}")
    message(FATAL_ERROR "installer core includes outside its allowed list:\n  ${text}")
endif()
message(STATUS "installer core: includes OK (${CMAKE_CURRENT_LIST_FILE})")
