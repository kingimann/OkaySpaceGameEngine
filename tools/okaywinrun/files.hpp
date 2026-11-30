#pragma once
// okay-winrun's file handles: what kernel32's file functions (kernel32_files.cpp), WriteFile (kernel32.cpp) and
// msvcrt's _get_osfhandle / _open_osfhandle (msvcrt_io.cpp) share. A file handle names a FileObject in the handle table
// (handles.hpp) that holds a Linux file descriptor. Our own design.
#include "handles.hpp"

#include <string>

namespace okaywinrun {

// GetStdHandle's console handles: small values that name descriptors 0, 1 and 2 (kernel32.cpp makes them).
constexpr uintptr_t kConsoleHandleBase = 0x100;

struct FileObject : KernelObject {
    int fd = -1;
    bool owns = true;           // closes fd when the last handle goes (false for msvcrt's _get_osfhandle view)
    bool deleteOnClose = false;  // FILE_FLAG_DELETE_ON_CLOSE: the file is removed when the handle closes
    std::string path;            // the Linux path it was opened with (for delete-on-close and information calls)
    uint64_t shareToken = 0;     // its entry in the sharing table (share.hpp), removed when it closes
    bool Signalled() const override { return true; }  // a file handle is always signalled, as on Windows
    ~FileObject() override;
};

// The Linux descriptor behind a handle (a console handle or a FileObject); -1 when it is neither.
int FdOfHandle(void* h);
// A new handle for an open descriptor; `owns` decides whether closing the handle closes the descriptor.
void* NewFileHandle(int fd, bool owns, const std::string& path = std::string());

// GlobalAlloc / LocalAlloc memory blocks (kernel32_files.cpp), for other DLL files that hand the program such blocks
// (the clipboard, HDROP): fixed memory, so the handle is the pointer. `flags` 0x40 zero-fills. FreeBlock returns null.
void* AllocBlock(uint32_t flags, uint64_t bytes);
void* FreeBlock(void* block);
uint64_t BlockSize(void* block);

}  // namespace okaywinrun
