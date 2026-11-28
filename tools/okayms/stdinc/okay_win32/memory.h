// okay-ms own Win32 header, part of <windows.h>: global memory blocks (used by the clipboard), virtual memory and the
// process heap. Written in our own words from Microsoft's public Win32 documentation of GlobalAlloc, GlobalLock,
// VirtualAlloc, VirtualProtect, GetProcessHeap and HeapAlloc (flags and protection constants), and of GetProcessHeaps,
// HeapLock, HeapUnlock, HeapWalk and the PROCESS_HEAP_ENTRY structure (members in the order the reference page lists
// them; Round 39, Memory.cpp's HeapInUseBytes).
#pragma once
#include "base.h"

#define GMEM_FIXED 0x0000
#define GMEM_MOVEABLE 0x0002
#define GMEM_ZEROINIT 0x0040
#define GHND (GMEM_MOVEABLE | GMEM_ZEROINIT)
#define GPTR (GMEM_FIXED | GMEM_ZEROINIT)
OKAY_WIN32_IMPORT HGLOBAL GlobalAlloc(UINT flags, SIZE_T bytes);
OKAY_WIN32_IMPORT LPVOID GlobalLock(HGLOBAL memory);
OKAY_WIN32_IMPORT BOOL GlobalUnlock(HGLOBAL memory);
OKAY_WIN32_IMPORT HGLOBAL GlobalFree(HGLOBAL memory);
OKAY_WIN32_IMPORT SIZE_T GlobalSize(HGLOBAL memory);
OKAY_WIN32_IMPORT HLOCAL LocalFree(HLOCAL memory);

#define MEM_COMMIT 0x00001000
#define MEM_RESERVE 0x00002000
#define MEM_DECOMMIT 0x00004000
#define MEM_RELEASE 0x00008000
#define PAGE_NOACCESS 0x01
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
#define PAGE_EXECUTE 0x10
#define PAGE_EXECUTE_READ 0x20
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_GUARD 0x100
OKAY_WIN32_IMPORT LPVOID VirtualAlloc(LPVOID address, SIZE_T size, DWORD allocation_type, DWORD protect);
OKAY_WIN32_IMPORT BOOL VirtualFree(LPVOID address, SIZE_T size, DWORD free_type);
OKAY_WIN32_IMPORT BOOL VirtualProtect(LPVOID address, SIZE_T size, DWORD new_protect, PDWORD old_protect);

#define HEAP_ZERO_MEMORY 0x00000008
OKAY_WIN32_IMPORT HANDLE GetProcessHeap(void);
OKAY_WIN32_IMPORT LPVOID HeapAlloc(HANDLE heap, DWORD flags, SIZE_T bytes);
OKAY_WIN32_IMPORT LPVOID HeapReAlloc(HANDLE heap, DWORD flags, LPVOID memory, SIZE_T bytes);
OKAY_WIN32_IMPORT BOOL HeapFree(HANDLE heap, DWORD flags, LPVOID memory);
#define PROCESS_HEAP_REGION 0x0001
#define PROCESS_HEAP_UNCOMMITTED_RANGE 0x0002
#define PROCESS_HEAP_ENTRY_BUSY 0x0004
#define PROCESS_HEAP_SEG_ALLOC 0x0008
#define PROCESS_HEAP_ENTRY_MOVEABLE 0x0010
#define PROCESS_HEAP_ENTRY_DDESHARE 0x0020
typedef struct _PROCESS_HEAP_ENTRY {
    PVOID lpData;
    DWORD cbData;
    BYTE cbOverhead;
    BYTE iRegionIndex;
    WORD wFlags;
    union {
        struct {
            HANDLE hMem;
            DWORD dwReserved[3];
        } Block;
        struct {
            DWORD dwCommittedSize;
            DWORD dwUnCommittedSize;
            LPVOID lpFirstBlock;
            LPVOID lpLastBlock;
        } Region;
    };
} PROCESS_HEAP_ENTRY, *LPPROCESS_HEAP_ENTRY, *PPROCESS_HEAP_ENTRY;
OKAY_WIN32_IMPORT DWORD GetProcessHeaps(DWORD count, PHANDLE heaps);
OKAY_WIN32_IMPORT BOOL HeapLock(HANDLE heap);
OKAY_WIN32_IMPORT BOOL HeapUnlock(HANDLE heap);
OKAY_WIN32_IMPORT BOOL HeapWalk(HANDLE heap, LPPROCESS_HEAP_ENTRY entry);

OKAY_WIN32_IMPORT BOOL ReadProcessMemory(HANDLE process, LPCVOID address, LPVOID buffer, SIZE_T size, SIZE_T* read);
