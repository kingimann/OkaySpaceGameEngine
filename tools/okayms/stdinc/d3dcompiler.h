// okay-ms own header <d3dcompiler.h>: D3DCompile, the run-time HLSL compiler in d3dcompiler_47.dll, and its flags.
// Written in our own words from Microsoft's public pages "D3DCompile function (d3dcompiler.h)" and "D3DCOMPILE
// Constants" (the D3DCOMPILE_ bits). No text from the Windows SDK, MinGW or Wine headers.
#pragma once
#include <d3dcommon.h>

#define D3DCOMPILE_DEBUG (1 << 0)
#define D3DCOMPILE_SKIP_VALIDATION (1 << 1)
#define D3DCOMPILE_SKIP_OPTIMIZATION (1 << 2)
#define D3DCOMPILE_PACK_MATRIX_ROW_MAJOR (1 << 3)
#define D3DCOMPILE_PACK_MATRIX_COLUMN_MAJOR (1 << 4)
#define D3DCOMPILE_ENABLE_STRICTNESS (1 << 11)
#define D3DCOMPILE_OPTIMIZATION_LEVEL0 (1 << 14)
#define D3DCOMPILE_OPTIMIZATION_LEVEL1 0
#define D3DCOMPILE_OPTIMIZATION_LEVEL3 (1 << 15)
#define D3DCOMPILE_WARNINGS_ARE_ERRORS (1 << 18)

OKAY_WIN32_IMPORT HRESULT D3DCompile(LPCVOID src_data, SIZE_T src_size, LPCSTR source_name, const D3D_SHADER_MACRO* defines,
                                     ID3DInclude* include, LPCSTR entry_point, LPCSTR target, UINT flags1, UINT flags2,
                                     ID3DBlob** code, ID3DBlob** error_messages);
