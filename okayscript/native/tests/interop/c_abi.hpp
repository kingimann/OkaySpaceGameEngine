#pragma once
// OKAY_C: the calling convention of the functions the interop tests share with OkayScript, written before each of
// their declarations. Empty: the platform's own C convention (System V on Linux, the Microsoft x64 one with MinGW on
// Windows). run_interop.sh's stand-in run defines it as __attribute__((ms_abi)), so g++ on Linux calls a windows-x64
// object's code (built with --windows-stand-ins) with the Microsoft x64 convention (design note section 33). Our own code.
#ifndef OKAY_C
#define OKAY_C
#endif
