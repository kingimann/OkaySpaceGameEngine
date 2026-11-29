// okay-ms own header <dxgi.h>: the DXGI types the Direct3D headers use. Written in our own words from Microsoft's public
// pages "DXGI_SAMPLE_DESC structure (dxgicommon.h)" and "DXGI_RATIONAL structure". The DXGI interfaces (IDXGIFactory,
// IDXGIAdapter, IDXGISwapChain, ...) are only declared: the engine files that include this header call none of them
// (the swap chain lives elsewhere). No text from the Windows SDK, MinGW or Wine headers.
#pragma once
#include <windows.h>
#include "okay_win32/com.h"
#include <dxgiformat.h>

typedef struct DXGI_SAMPLE_DESC {
    UINT Count;
    UINT Quality;
} DXGI_SAMPLE_DESC;

typedef struct DXGI_RATIONAL {
    UINT Numerator;
    UINT Denominator;
} DXGI_RATIONAL;

struct IDXGIAdapter;
struct IDXGIFactory;
struct IDXGISwapChain;
