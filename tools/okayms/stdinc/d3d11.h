// okay-ms own header <d3d11.h>: the Direct3D 11 interfaces, structures and constants the engine's Direct3D 11 renderer
// uses (engine/src/Render/D3D11Renderer.cpp, Render/RHI/D3D11Device.cpp), and what those need. Written in our own words
// from Microsoft's public Direct3D 11 reference (learn.microsoft.com, "d3d11.h header" and the page of each interface,
// structure, enumeration and function named here), and from our knowledge of the documented API for the order of the
// methods in each interface's table, which the reference pages list alphabetically. No text from the Windows SDK, MinGW
// or Wine headers (CLAUDE.md rule 24e).
//
// What is complete: ID3D11Device and ID3D11DeviceContext are written whole, every method in its slot (a call through a
// later slot needs every earlier one), and so is each small interface the engine names. The structures the engine fills
// are written whole, member for member; structures only passed by pointer to a method the engine never calls (the
// unordered-access, query, counter, class-instance and 1D/3D texture descriptions) are only declared.
// tests/test_com.cpp checks the slot of every method the engine calls, the interface identifiers and the structure
// sizes against numbers written by hand.
//
// Differences from the SDK's header, on purpose: the array parameters of the documented signatures (`const FLOAT
// ColorRGBA[4]`) are written as pointers, which is the same parameter in C++ ([dcl.fct] 5); the helper classes of the
// SDK's C++ part (CD3D11_BUFFER_DESC and the like) are not written; the identifiers are constants of each file
// (okay_win32/com.h).
#pragma once
#include <windows.h>
#include "okay_win32/com.h"
#include <dxgi.h>
#include <d3dcommon.h>

#define D3D11_SDK_VERSION 7
#define D3D11_FLOAT32_MAX 3.402823466e+38f
#define D3D11_DEFAULT_SAMPLE_MASK 0xffffffff
#define D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE 16
#define D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT 8
#define D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT 14
#define D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT 128
#define D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT 16
#define D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT 32
#define D3D11_APPEND_ALIGNED_ELEMENT 0xffffffff

// D3D11CreateDevice's flags (D3D11_CREATE_DEVICE_FLAG).
#define D3D11_CREATE_DEVICE_SINGLETHREADED 0x1
#define D3D11_CREATE_DEVICE_DEBUG 0x2
#define D3D11_CREATE_DEVICE_BGRA_SUPPORT 0x20

typedef D3D_PRIMITIVE_TOPOLOGY D3D11_PRIMITIVE_TOPOLOGY;
typedef D3D_SRV_DIMENSION D3D11_SRV_DIMENSION;
typedef RECT D3D11_RECT;

typedef enum D3D11_USAGE {
    D3D11_USAGE_DEFAULT = 0,
    D3D11_USAGE_IMMUTABLE = 1,
    D3D11_USAGE_DYNAMIC = 2,
    D3D11_USAGE_STAGING = 3
} D3D11_USAGE;

typedef enum D3D11_BIND_FLAG {
    D3D11_BIND_VERTEX_BUFFER = 0x1,
    D3D11_BIND_INDEX_BUFFER = 0x2,
    D3D11_BIND_CONSTANT_BUFFER = 0x4,
    D3D11_BIND_SHADER_RESOURCE = 0x8,
    D3D11_BIND_STREAM_OUTPUT = 0x10,
    D3D11_BIND_RENDER_TARGET = 0x20,
    D3D11_BIND_DEPTH_STENCIL = 0x40,
    D3D11_BIND_UNORDERED_ACCESS = 0x80
} D3D11_BIND_FLAG;

typedef enum D3D11_CPU_ACCESS_FLAG { D3D11_CPU_ACCESS_WRITE = 0x10000, D3D11_CPU_ACCESS_READ = 0x20000 } D3D11_CPU_ACCESS_FLAG;

typedef enum D3D11_RESOURCE_MISC_FLAG {
    D3D11_RESOURCE_MISC_GENERATE_MIPS = 0x1,
    D3D11_RESOURCE_MISC_SHARED = 0x2,
    D3D11_RESOURCE_MISC_TEXTURECUBE = 0x4
} D3D11_RESOURCE_MISC_FLAG;

typedef enum D3D11_MAP {
    D3D11_MAP_READ = 1,
    D3D11_MAP_WRITE = 2,
    D3D11_MAP_READ_WRITE = 3,
    D3D11_MAP_WRITE_DISCARD = 4,
    D3D11_MAP_WRITE_NO_OVERWRITE = 5
} D3D11_MAP;

typedef enum D3D11_CLEAR_FLAG { D3D11_CLEAR_DEPTH = 0x1, D3D11_CLEAR_STENCIL = 0x2 } D3D11_CLEAR_FLAG;

typedef enum D3D11_RESOURCE_DIMENSION {
    D3D11_RESOURCE_DIMENSION_UNKNOWN = 0,
    D3D11_RESOURCE_DIMENSION_BUFFER = 1,
    D3D11_RESOURCE_DIMENSION_TEXTURE1D = 2,
    D3D11_RESOURCE_DIMENSION_TEXTURE2D = 3,
    D3D11_RESOURCE_DIMENSION_TEXTURE3D = 4
} D3D11_RESOURCE_DIMENSION;

typedef enum D3D11_RTV_DIMENSION {
    D3D11_RTV_DIMENSION_UNKNOWN = 0,
    D3D11_RTV_DIMENSION_BUFFER = 1,
    D3D11_RTV_DIMENSION_TEXTURE1D = 2,
    D3D11_RTV_DIMENSION_TEXTURE1DARRAY = 3,
    D3D11_RTV_DIMENSION_TEXTURE2D = 4,
    D3D11_RTV_DIMENSION_TEXTURE2DARRAY = 5,
    D3D11_RTV_DIMENSION_TEXTURE2DMS = 6,
    D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY = 7,
    D3D11_RTV_DIMENSION_TEXTURE3D = 8
} D3D11_RTV_DIMENSION;

typedef enum D3D11_DSV_DIMENSION {
    D3D11_DSV_DIMENSION_UNKNOWN = 0,
    D3D11_DSV_DIMENSION_TEXTURE1D = 1,
    D3D11_DSV_DIMENSION_TEXTURE1DARRAY = 2,
    D3D11_DSV_DIMENSION_TEXTURE2D = 3,
    D3D11_DSV_DIMENSION_TEXTURE2DARRAY = 4,
    D3D11_DSV_DIMENSION_TEXTURE2DMS = 5,
    D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY = 6
} D3D11_DSV_DIMENSION;

typedef enum D3D11_FILTER {
    D3D11_FILTER_MIN_MAG_MIP_POINT = 0x0,
    D3D11_FILTER_MIN_MAG_POINT_MIP_LINEAR = 0x1,
    D3D11_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT = 0x4,
    D3D11_FILTER_MIN_POINT_MAG_MIP_LINEAR = 0x5,
    D3D11_FILTER_MIN_LINEAR_MAG_MIP_POINT = 0x10,
    D3D11_FILTER_MIN_LINEAR_MAG_POINT_MIP_LINEAR = 0x11,
    D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT = 0x14,
    D3D11_FILTER_MIN_MAG_MIP_LINEAR = 0x15,
    D3D11_FILTER_ANISOTROPIC = 0x55,
    D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT = 0x80,
    D3D11_FILTER_COMPARISON_MIN_MAG_POINT_MIP_LINEAR = 0x81,
    D3D11_FILTER_COMPARISON_MIN_POINT_MAG_LINEAR_MIP_POINT = 0x84,
    D3D11_FILTER_COMPARISON_MIN_POINT_MAG_MIP_LINEAR = 0x85,
    D3D11_FILTER_COMPARISON_MIN_LINEAR_MAG_MIP_POINT = 0x90,
    D3D11_FILTER_COMPARISON_MIN_LINEAR_MAG_POINT_MIP_LINEAR = 0x91,
    D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT = 0x94,
    D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR = 0x95,
    D3D11_FILTER_COMPARISON_ANISOTROPIC = 0xd5
} D3D11_FILTER;

typedef enum D3D11_TEXTURE_ADDRESS_MODE {
    D3D11_TEXTURE_ADDRESS_WRAP = 1,
    D3D11_TEXTURE_ADDRESS_MIRROR = 2,
    D3D11_TEXTURE_ADDRESS_CLAMP = 3,
    D3D11_TEXTURE_ADDRESS_BORDER = 4,
    D3D11_TEXTURE_ADDRESS_MIRROR_ONCE = 5
} D3D11_TEXTURE_ADDRESS_MODE;

typedef enum D3D11_COMPARISON_FUNC {
    D3D11_COMPARISON_NEVER = 1,
    D3D11_COMPARISON_LESS = 2,
    D3D11_COMPARISON_EQUAL = 3,
    D3D11_COMPARISON_LESS_EQUAL = 4,
    D3D11_COMPARISON_GREATER = 5,
    D3D11_COMPARISON_NOT_EQUAL = 6,
    D3D11_COMPARISON_GREATER_EQUAL = 7,
    D3D11_COMPARISON_ALWAYS = 8
} D3D11_COMPARISON_FUNC;

typedef enum D3D11_DEPTH_WRITE_MASK { D3D11_DEPTH_WRITE_MASK_ZERO = 0, D3D11_DEPTH_WRITE_MASK_ALL = 1 } D3D11_DEPTH_WRITE_MASK;

typedef enum D3D11_STENCIL_OP {
    D3D11_STENCIL_OP_KEEP = 1,
    D3D11_STENCIL_OP_ZERO = 2,
    D3D11_STENCIL_OP_REPLACE = 3,
    D3D11_STENCIL_OP_INCR_SAT = 4,
    D3D11_STENCIL_OP_DECR_SAT = 5,
    D3D11_STENCIL_OP_INVERT = 6,
    D3D11_STENCIL_OP_INCR = 7,
    D3D11_STENCIL_OP_DECR = 8
} D3D11_STENCIL_OP;

typedef enum D3D11_BLEND {
    D3D11_BLEND_ZERO = 1,
    D3D11_BLEND_ONE = 2,
    D3D11_BLEND_SRC_COLOR = 3,
    D3D11_BLEND_INV_SRC_COLOR = 4,
    D3D11_BLEND_SRC_ALPHA = 5,
    D3D11_BLEND_INV_SRC_ALPHA = 6,
    D3D11_BLEND_DEST_ALPHA = 7,
    D3D11_BLEND_INV_DEST_ALPHA = 8,
    D3D11_BLEND_DEST_COLOR = 9,
    D3D11_BLEND_INV_DEST_COLOR = 10,
    D3D11_BLEND_SRC_ALPHA_SAT = 11,
    D3D11_BLEND_BLEND_FACTOR = 14,
    D3D11_BLEND_INV_BLEND_FACTOR = 15,
    D3D11_BLEND_SRC1_COLOR = 16,
    D3D11_BLEND_INV_SRC1_COLOR = 17,
    D3D11_BLEND_SRC1_ALPHA = 18,
    D3D11_BLEND_INV_SRC1_ALPHA = 19
} D3D11_BLEND;

typedef enum D3D11_BLEND_OP {
    D3D11_BLEND_OP_ADD = 1,
    D3D11_BLEND_OP_SUBTRACT = 2,
    D3D11_BLEND_OP_REV_SUBTRACT = 3,
    D3D11_BLEND_OP_MIN = 4,
    D3D11_BLEND_OP_MAX = 5
} D3D11_BLEND_OP;

typedef enum D3D11_COLOR_WRITE_ENABLE {
    D3D11_COLOR_WRITE_ENABLE_RED = 1,
    D3D11_COLOR_WRITE_ENABLE_GREEN = 2,
    D3D11_COLOR_WRITE_ENABLE_BLUE = 4,
    D3D11_COLOR_WRITE_ENABLE_ALPHA = 8,
    D3D11_COLOR_WRITE_ENABLE_ALL = 15
} D3D11_COLOR_WRITE_ENABLE;

typedef enum D3D11_FILL_MODE { D3D11_FILL_WIREFRAME = 2, D3D11_FILL_SOLID = 3 } D3D11_FILL_MODE;
typedef enum D3D11_CULL_MODE { D3D11_CULL_NONE = 1, D3D11_CULL_FRONT = 2, D3D11_CULL_BACK = 3 } D3D11_CULL_MODE;
typedef enum D3D11_INPUT_CLASSIFICATION {
    D3D11_INPUT_PER_VERTEX_DATA = 0,
    D3D11_INPUT_PER_INSTANCE_DATA = 1
} D3D11_INPUT_CLASSIFICATION;
typedef enum D3D11_DEVICE_CONTEXT_TYPE {
    D3D11_DEVICE_CONTEXT_IMMEDIATE = 0,
    D3D11_DEVICE_CONTEXT_DEFERRED = 1
} D3D11_DEVICE_CONTEXT_TYPE;
typedef enum D3D11_COUNTER_TYPE {
    D3D11_COUNTER_TYPE_FLOAT32 = 0,
    D3D11_COUNTER_TYPE_UINT16 = 1,
    D3D11_COUNTER_TYPE_UINT32 = 2,
    D3D11_COUNTER_TYPE_UINT64 = 3
} D3D11_COUNTER_TYPE;
typedef enum D3D11_FEATURE {
    D3D11_FEATURE_THREADING = 0,
    D3D11_FEATURE_DOUBLES = 1,
    D3D11_FEATURE_FORMAT_SUPPORT = 2,
    D3D11_FEATURE_FORMAT_SUPPORT2 = 3,
    D3D11_FEATURE_D3D10_X_HARDWARE_OPTIONS = 4,
    D3D11_FEATURE_D3D11_OPTIONS = 5
} D3D11_FEATURE;

// Structures, member for member as their reference pages give them (sizes in tests/test_com.cpp).
typedef struct D3D11_BUFFER_DESC {
    UINT ByteWidth;
    D3D11_USAGE Usage;
    UINT BindFlags;
    UINT CPUAccessFlags;
    UINT MiscFlags;
    UINT StructureByteStride;
} D3D11_BUFFER_DESC;

typedef struct D3D11_TEXTURE2D_DESC {
    UINT Width;
    UINT Height;
    UINT MipLevels;
    UINT ArraySize;
    DXGI_FORMAT Format;
    DXGI_SAMPLE_DESC SampleDesc;
    D3D11_USAGE Usage;
    UINT BindFlags;
    UINT CPUAccessFlags;
    UINT MiscFlags;
} D3D11_TEXTURE2D_DESC;

typedef struct D3D11_SUBRESOURCE_DATA {
    const void* pSysMem;
    UINT SysMemPitch;
    UINT SysMemSlicePitch;
} D3D11_SUBRESOURCE_DATA;

typedef struct D3D11_MAPPED_SUBRESOURCE {
    void* pData;
    UINT RowPitch;
    UINT DepthPitch;
} D3D11_MAPPED_SUBRESOURCE;

typedef struct D3D11_BOX {
    UINT left;
    UINT top;
    UINT front;
    UINT right;
    UINT bottom;
    UINT back;
} D3D11_BOX;

typedef struct D3D11_VIEWPORT {
    FLOAT TopLeftX;
    FLOAT TopLeftY;
    FLOAT Width;
    FLOAT Height;
    FLOAT MinDepth;
    FLOAT MaxDepth;
} D3D11_VIEWPORT;

typedef struct D3D11_INPUT_ELEMENT_DESC {
    LPCSTR SemanticName;
    UINT SemanticIndex;
    DXGI_FORMAT Format;
    UINT InputSlot;
    UINT AlignedByteOffset;
    D3D11_INPUT_CLASSIFICATION InputSlotClass;
    UINT InstanceDataStepRate;
} D3D11_INPUT_ELEMENT_DESC;

typedef struct D3D11_SAMPLER_DESC {
    D3D11_FILTER Filter;
    D3D11_TEXTURE_ADDRESS_MODE AddressU;
    D3D11_TEXTURE_ADDRESS_MODE AddressV;
    D3D11_TEXTURE_ADDRESS_MODE AddressW;
    FLOAT MipLODBias;
    UINT MaxAnisotropy;
    D3D11_COMPARISON_FUNC ComparisonFunc;
    FLOAT BorderColor[4];
    FLOAT MinLOD;
    FLOAT MaxLOD;
} D3D11_SAMPLER_DESC;

typedef struct D3D11_RASTERIZER_DESC {
    D3D11_FILL_MODE FillMode;
    D3D11_CULL_MODE CullMode;
    BOOL FrontCounterClockwise;
    INT DepthBias;
    FLOAT DepthBiasClamp;
    FLOAT SlopeScaledDepthBias;
    BOOL DepthClipEnable;
    BOOL ScissorEnable;
    BOOL MultisampleEnable;
    BOOL AntialiasedLineEnable;
} D3D11_RASTERIZER_DESC;

typedef struct D3D11_DEPTH_STENCILOP_DESC {
    D3D11_STENCIL_OP StencilFailOp;
    D3D11_STENCIL_OP StencilDepthFailOp;
    D3D11_STENCIL_OP StencilPassOp;
    D3D11_COMPARISON_FUNC StencilFunc;
} D3D11_DEPTH_STENCILOP_DESC;

typedef struct D3D11_DEPTH_STENCIL_DESC {
    BOOL DepthEnable;
    D3D11_DEPTH_WRITE_MASK DepthWriteMask;
    D3D11_COMPARISON_FUNC DepthFunc;
    BOOL StencilEnable;
    UINT8 StencilReadMask;
    UINT8 StencilWriteMask;
    D3D11_DEPTH_STENCILOP_DESC FrontFace;
    D3D11_DEPTH_STENCILOP_DESC BackFace;
} D3D11_DEPTH_STENCIL_DESC;

typedef struct D3D11_RENDER_TARGET_BLEND_DESC {
    BOOL BlendEnable;
    D3D11_BLEND SrcBlend;
    D3D11_BLEND DestBlend;
    D3D11_BLEND_OP BlendOp;
    D3D11_BLEND SrcBlendAlpha;
    D3D11_BLEND DestBlendAlpha;
    D3D11_BLEND_OP BlendOpAlpha;
    UINT8 RenderTargetWriteMask;
} D3D11_RENDER_TARGET_BLEND_DESC;

typedef struct D3D11_BLEND_DESC {
    BOOL AlphaToCoverageEnable;
    BOOL IndependentBlendEnable;
    D3D11_RENDER_TARGET_BLEND_DESC RenderTarget[8];
} D3D11_BLEND_DESC;

// The views' descriptions: a format, a dimension, then the part of the union the dimension names.
typedef struct D3D11_BUFFER_SRV {
    union {
        UINT FirstElement;
        UINT ElementOffset;
    };
    union {
        UINT NumElements;
        UINT ElementWidth;
    };
} D3D11_BUFFER_SRV;
typedef struct D3D11_TEX1D_SRV { UINT MostDetailedMip; UINT MipLevels; } D3D11_TEX1D_SRV;
typedef struct D3D11_TEX1D_ARRAY_SRV { UINT MostDetailedMip; UINT MipLevels; UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX1D_ARRAY_SRV;
typedef struct D3D11_TEX2D_SRV { UINT MostDetailedMip; UINT MipLevels; } D3D11_TEX2D_SRV;
typedef struct D3D11_TEX2D_ARRAY_SRV { UINT MostDetailedMip; UINT MipLevels; UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX2D_ARRAY_SRV;
typedef struct D3D11_TEX2DMS_SRV { UINT UnusedField_NothingToDefine; } D3D11_TEX2DMS_SRV;
typedef struct D3D11_TEX2DMS_ARRAY_SRV { UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX2DMS_ARRAY_SRV;
typedef struct D3D11_TEX3D_SRV { UINT MostDetailedMip; UINT MipLevels; } D3D11_TEX3D_SRV;
typedef struct D3D11_TEXCUBE_SRV { UINT MostDetailedMip; UINT MipLevels; } D3D11_TEXCUBE_SRV;
typedef struct D3D11_TEXCUBE_ARRAY_SRV { UINT MostDetailedMip; UINT MipLevels; UINT First2DArrayFace; UINT NumCubes; } D3D11_TEXCUBE_ARRAY_SRV;
typedef struct D3D11_BUFFEREX_SRV { UINT FirstElement; UINT NumElements; UINT Flags; } D3D11_BUFFEREX_SRV;

typedef struct D3D11_SHADER_RESOURCE_VIEW_DESC {
    DXGI_FORMAT Format;
    D3D11_SRV_DIMENSION ViewDimension;
    union {
        D3D11_BUFFER_SRV Buffer;
        D3D11_TEX1D_SRV Texture1D;
        D3D11_TEX1D_ARRAY_SRV Texture1DArray;
        D3D11_TEX2D_SRV Texture2D;
        D3D11_TEX2D_ARRAY_SRV Texture2DArray;
        D3D11_TEX2DMS_SRV Texture2DMS;
        D3D11_TEX2DMS_ARRAY_SRV Texture2DMSArray;
        D3D11_TEX3D_SRV Texture3D;
        D3D11_TEXCUBE_SRV TextureCube;
        D3D11_TEXCUBE_ARRAY_SRV TextureCubeArray;
        D3D11_BUFFEREX_SRV BufferEx;
    };
} D3D11_SHADER_RESOURCE_VIEW_DESC;

typedef struct D3D11_BUFFER_RTV {
    union {
        UINT FirstElement;
        UINT ElementOffset;
    };
    union {
        UINT NumElements;
        UINT ElementWidth;
    };
} D3D11_BUFFER_RTV;
typedef struct D3D11_TEX1D_RTV { UINT MipSlice; } D3D11_TEX1D_RTV;
typedef struct D3D11_TEX1D_ARRAY_RTV { UINT MipSlice; UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX1D_ARRAY_RTV;
typedef struct D3D11_TEX2D_RTV { UINT MipSlice; } D3D11_TEX2D_RTV;
typedef struct D3D11_TEX2D_ARRAY_RTV { UINT MipSlice; UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX2D_ARRAY_RTV;
typedef struct D3D11_TEX2DMS_RTV { UINT UnusedField_NothingToDefine; } D3D11_TEX2DMS_RTV;
typedef struct D3D11_TEX2DMS_ARRAY_RTV { UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX2DMS_ARRAY_RTV;
typedef struct D3D11_TEX3D_RTV { UINT MipSlice; UINT FirstWSlice; UINT WSize; } D3D11_TEX3D_RTV;

typedef struct D3D11_RENDER_TARGET_VIEW_DESC {
    DXGI_FORMAT Format;
    D3D11_RTV_DIMENSION ViewDimension;
    union {
        D3D11_BUFFER_RTV Buffer;
        D3D11_TEX1D_RTV Texture1D;
        D3D11_TEX1D_ARRAY_RTV Texture1DArray;
        D3D11_TEX2D_RTV Texture2D;
        D3D11_TEX2D_ARRAY_RTV Texture2DArray;
        D3D11_TEX2DMS_RTV Texture2DMS;
        D3D11_TEX2DMS_ARRAY_RTV Texture2DMSArray;
        D3D11_TEX3D_RTV Texture3D;
    };
} D3D11_RENDER_TARGET_VIEW_DESC;

typedef struct D3D11_TEX1D_DSV { UINT MipSlice; } D3D11_TEX1D_DSV;
typedef struct D3D11_TEX1D_ARRAY_DSV { UINT MipSlice; UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX1D_ARRAY_DSV;
typedef struct D3D11_TEX2D_DSV { UINT MipSlice; } D3D11_TEX2D_DSV;
typedef struct D3D11_TEX2D_ARRAY_DSV { UINT MipSlice; UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX2D_ARRAY_DSV;
typedef struct D3D11_TEX2DMS_DSV { UINT UnusedField_NothingToDefine; } D3D11_TEX2DMS_DSV;
typedef struct D3D11_TEX2DMS_ARRAY_DSV { UINT FirstArraySlice; UINT ArraySize; } D3D11_TEX2DMS_ARRAY_DSV;

typedef struct D3D11_DEPTH_STENCIL_VIEW_DESC {
    DXGI_FORMAT Format;
    D3D11_DSV_DIMENSION ViewDimension;
    UINT Flags;
    union {
        D3D11_TEX1D_DSV Texture1D;
        D3D11_TEX1D_ARRAY_DSV Texture1DArray;
        D3D11_TEX2D_DSV Texture2D;
        D3D11_TEX2D_ARRAY_DSV Texture2DArray;
        D3D11_TEX2DMS_DSV Texture2DMS;
        D3D11_TEX2DMS_ARRAY_DSV Texture2DMSArray;
    };
} D3D11_DEPTH_STENCIL_VIEW_DESC;

// Only passed by pointer to methods the engine does not call.
struct D3D11_TEXTURE1D_DESC;
struct D3D11_TEXTURE3D_DESC;
struct D3D11_UNORDERED_ACCESS_VIEW_DESC;
struct D3D11_SO_DECLARATION_ENTRY;
struct D3D11_QUERY_DESC;
struct D3D11_COUNTER_DESC;
struct D3D11_COUNTER_INFO;
struct D3D11_CLASS_INSTANCE_DESC;

struct ID3D11Device;
struct ID3D11ClassLinkage;

// ID3D11DeviceChild: slots 3 to 6, after IUnknown's.
OKAY_COM_INTERFACE(ID3D11DeviceChild, "1841e5c8-16b0-489b-bcc8-44cfb0d5deae") : public IUnknown {
    virtual void STDMETHODCALLTYPE GetDevice(ID3D11Device** device) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid, UINT* data_size, void* data) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid, UINT data_size, const void* data) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID guid, const IUnknown* data) = 0;
};

// The pipeline state objects (one GetDesc each, slot 7).
OKAY_COM_INTERFACE(ID3D11DepthStencilState, "03823efb-8d8f-4e1c-9aa2-f64bb2cbfdf1") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_DEPTH_STENCIL_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11BlendState, "75b68faa-347d-4159-8f45-a0640f01cd9a") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_BLEND_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11RasterizerState, "9bb4ab81-ab1a-4d8f-b506-fc04200b6ee7") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_RASTERIZER_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11SamplerState, "da6fea51-564c-4487-9810-f0d0f9b4e3a5") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_SAMPLER_DESC* desc) = 0;
};

// Resources (slots 7 to 9), then each kind's GetDesc (slot 10).
OKAY_COM_INTERFACE(ID3D11Resource, "dc8e63f3-d12b-4952-b47b-5e45026a862d") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetType(D3D11_RESOURCE_DIMENSION* dimension) = 0;
    virtual void STDMETHODCALLTYPE SetEvictionPriority(UINT priority) = 0;
    virtual UINT STDMETHODCALLTYPE GetEvictionPriority() = 0;
};
OKAY_COM_INTERFACE(ID3D11Buffer, "48570b85-d1ee-4fcd-a250-eb350722b037") : public ID3D11Resource {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_BUFFER_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11Texture1D, "f8fb5c27-c6b3-4f75-a4c8-439af2ef564c") : public ID3D11Resource {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_TEXTURE1D_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11Texture2D, "6f15aaf2-d208-4e89-9ab4-489535d34f9c") : public ID3D11Resource {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_TEXTURE2D_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11Texture3D, "037e866e-f56d-4357-a8af-9dabbe6e250e") : public ID3D11Resource {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_TEXTURE3D_DESC* desc) = 0;
};

// Views (GetResource, slot 7), then each kind's GetDesc (slot 8).
OKAY_COM_INTERFACE(ID3D11View, "839d1216-bb2e-412b-b7f4-a9dbebe08ed1") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetResource(ID3D11Resource** resource) = 0;
};
OKAY_COM_INTERFACE(ID3D11ShaderResourceView, "b0e06fe0-8192-4e1a-b1ca-36d7414710b2") : public ID3D11View {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_SHADER_RESOURCE_VIEW_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11RenderTargetView, "dfdba067-0b8d-4865-875b-d7b4516cc164") : public ID3D11View {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_RENDER_TARGET_VIEW_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11DepthStencilView, "9fdac92a-1876-48c3-afad-25b94f84a9b6") : public ID3D11View {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_DEPTH_STENCIL_VIEW_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11UnorderedAccessView, "28acf509-7f5c-48f6-8611-f316010a6380") : public ID3D11View {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_UNORDERED_ACCESS_VIEW_DESC* desc) = 0;
};

// Shaders and the input layout: no methods of their own.
OKAY_COM_INTERFACE(ID3D11VertexShader, "3b301d64-d678-4289-8897-22f8928b72f3") : public ID3D11DeviceChild {};
OKAY_COM_INTERFACE(ID3D11HullShader, "8e5c6061-628a-4c8e-8264-bbe45cb3d5dd") : public ID3D11DeviceChild {};
OKAY_COM_INTERFACE(ID3D11DomainShader, "f582c508-0f36-490c-9977-31eece268cfa") : public ID3D11DeviceChild {};
OKAY_COM_INTERFACE(ID3D11GeometryShader, "38325b96-effb-4022-ba02-2e795b70275c") : public ID3D11DeviceChild {};
OKAY_COM_INTERFACE(ID3D11PixelShader, "ea82e40d-51dc-4f33-93d4-db7c9125ae8c") : public ID3D11DeviceChild {};
OKAY_COM_INTERFACE(ID3D11ComputeShader, "4f5b196e-c2bd-495e-bd01-1fded38e4969") : public ID3D11DeviceChild {};
OKAY_COM_INTERFACE(ID3D11InputLayout, "e4819ddc-4cf0-4025-bd26-5de82a3e07b7") : public ID3D11DeviceChild {};

// Queries, predicates and counters (slot 7 GetDataSize, slot 8 GetDesc).
OKAY_COM_INTERFACE(ID3D11Asynchronous, "4b35d0cd-1e15-4258-9c98-1b1333f6dd3b") : public ID3D11DeviceChild {
    virtual UINT STDMETHODCALLTYPE GetDataSize() = 0;
};
OKAY_COM_INTERFACE(ID3D11Query, "d6c00747-87b7-425e-b84d-44d108560afd") : public ID3D11Asynchronous {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_QUERY_DESC* desc) = 0;
};
OKAY_COM_INTERFACE(ID3D11Predicate, "9eb576dd-9f77-4d86-81aa-8bab5fe490e2") : public ID3D11Query {};
OKAY_COM_INTERFACE(ID3D11Counter, "6e8c49fb-a371-4770-b440-29086022b741") : public ID3D11Asynchronous {
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_COUNTER_DESC* desc) = 0;
};

// Dynamic shader linkage.
OKAY_COM_INTERFACE(ID3D11ClassInstance, "a6cd7faa-b0b7-4a2f-9436-8662a65797cb") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE GetClassLinkage(ID3D11ClassLinkage** linkage) = 0;
    virtual void STDMETHODCALLTYPE GetDesc(D3D11_CLASS_INSTANCE_DESC* desc) = 0;
    virtual void STDMETHODCALLTYPE GetInstanceName(LPSTR instance_name, SIZE_T* buffer_length) = 0;
    virtual void STDMETHODCALLTYPE GetTypeName(LPSTR type_name, SIZE_T* buffer_length) = 0;
};
OKAY_COM_INTERFACE(ID3D11ClassLinkage, "ddf57cba-9543-46e4-a12b-f207a0fe7fed") : public ID3D11DeviceChild {
    virtual HRESULT STDMETHODCALLTYPE GetClassInstance(LPCSTR class_instance_name, UINT instance_index,
                                                       ID3D11ClassInstance** instance) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateClassInstance(LPCSTR class_type_name, UINT constant_buffer_offset,
                                                          UINT constant_vector_offset, UINT texture_offset,
                                                          UINT sampler_offset, ID3D11ClassInstance** instance) = 0;
};

OKAY_COM_INTERFACE(ID3D11CommandList, "a24bc4d1-769e-43f7-8013-98ff566c18e2") : public ID3D11DeviceChild {
    virtual UINT STDMETHODCALLTYPE GetContextFlags() = 0;
};

// ID3D11DeviceContext: 108 methods of its own, slots 7 to 114.
OKAY_COM_INTERFACE(ID3D11DeviceContext, "c0bfa96c-e089-44fb-8eaf-26f8796190da") : public ID3D11DeviceChild {
    virtual void STDMETHODCALLTYPE VSSetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers) = 0;
    virtual void STDMETHODCALLTYPE PSSetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView* const* views) = 0;
    virtual void STDMETHODCALLTYPE PSSetShader(ID3D11PixelShader* shader, ID3D11ClassInstance* const* instances, UINT instance_count) = 0;
    virtual void STDMETHODCALLTYPE PSSetSamplers(UINT start_slot, UINT count, ID3D11SamplerState* const* samplers) = 0;
    virtual void STDMETHODCALLTYPE VSSetShader(ID3D11VertexShader* shader, ID3D11ClassInstance* const* instances, UINT instance_count) = 0;
    virtual void STDMETHODCALLTYPE DrawIndexed(UINT index_count, UINT start_index, INT base_vertex) = 0;
    virtual void STDMETHODCALLTYPE Draw(UINT vertex_count, UINT start_vertex) = 0;
    virtual HRESULT STDMETHODCALLTYPE Map(ID3D11Resource* resource, UINT subresource, D3D11_MAP map_type, UINT map_flags,
                                          D3D11_MAPPED_SUBRESOURCE* mapped) = 0;
    virtual void STDMETHODCALLTYPE Unmap(ID3D11Resource* resource, UINT subresource) = 0;
    virtual void STDMETHODCALLTYPE PSSetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers) = 0;
    virtual void STDMETHODCALLTYPE IASetInputLayout(ID3D11InputLayout* layout) = 0;
    virtual void STDMETHODCALLTYPE IASetVertexBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers,
                                                      const UINT* strides, const UINT* offsets) = 0;
    virtual void STDMETHODCALLTYPE IASetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) = 0;
    virtual void STDMETHODCALLTYPE DrawIndexedInstanced(UINT index_count_per_instance, UINT instance_count, UINT start_index,
                                                        INT base_vertex, UINT start_instance) = 0;
    virtual void STDMETHODCALLTYPE DrawInstanced(UINT vertex_count_per_instance, UINT instance_count, UINT start_vertex,
                                                 UINT start_instance) = 0;
    virtual void STDMETHODCALLTYPE GSSetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers) = 0;
    virtual void STDMETHODCALLTYPE GSSetShader(ID3D11GeometryShader* shader, ID3D11ClassInstance* const* instances, UINT instance_count) = 0;
    virtual void STDMETHODCALLTYPE IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY topology) = 0;
    virtual void STDMETHODCALLTYPE VSSetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView* const* views) = 0;
    virtual void STDMETHODCALLTYPE VSSetSamplers(UINT start_slot, UINT count, ID3D11SamplerState* const* samplers) = 0;
    virtual void STDMETHODCALLTYPE Begin(ID3D11Asynchronous* async) = 0;
    virtual void STDMETHODCALLTYPE End(ID3D11Asynchronous* async) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetData(ID3D11Asynchronous* async, void* data, UINT data_size, UINT flags) = 0;
    virtual void STDMETHODCALLTYPE SetPredication(ID3D11Predicate* predicate, BOOL value) = 0;
    virtual void STDMETHODCALLTYPE GSSetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView* const* views) = 0;
    virtual void STDMETHODCALLTYPE GSSetSamplers(UINT start_slot, UINT count, ID3D11SamplerState* const* samplers) = 0;
    virtual void STDMETHODCALLTYPE OMSetRenderTargets(UINT count, ID3D11RenderTargetView* const* targets,
                                                      ID3D11DepthStencilView* depth) = 0;
    virtual void STDMETHODCALLTYPE OMSetRenderTargetsAndUnorderedAccessViews(UINT rtv_count, ID3D11RenderTargetView* const* targets,
                                                                             ID3D11DepthStencilView* depth, UINT uav_start_slot,
                                                                             UINT uav_count,
                                                                             ID3D11UnorderedAccessView* const* uavs,
                                                                             const UINT* uav_initial_counts) = 0;
    virtual void STDMETHODCALLTYPE OMSetBlendState(ID3D11BlendState* state, const FLOAT* blend_factor, UINT sample_mask) = 0;
    virtual void STDMETHODCALLTYPE OMSetDepthStencilState(ID3D11DepthStencilState* state, UINT stencil_ref) = 0;
    virtual void STDMETHODCALLTYPE SOSetTargets(UINT count, ID3D11Buffer* const* targets, const UINT* offsets) = 0;
    virtual void STDMETHODCALLTYPE DrawAuto() = 0;
    virtual void STDMETHODCALLTYPE DrawIndexedInstancedIndirect(ID3D11Buffer* args, UINT aligned_offset) = 0;
    virtual void STDMETHODCALLTYPE DrawInstancedIndirect(ID3D11Buffer* args, UINT aligned_offset) = 0;
    virtual void STDMETHODCALLTYPE Dispatch(UINT groups_x, UINT groups_y, UINT groups_z) = 0;
    virtual void STDMETHODCALLTYPE DispatchIndirect(ID3D11Buffer* args, UINT aligned_offset) = 0;
    virtual void STDMETHODCALLTYPE RSSetState(ID3D11RasterizerState* state) = 0;
    virtual void STDMETHODCALLTYPE RSSetViewports(UINT count, const D3D11_VIEWPORT* viewports) = 0;
    virtual void STDMETHODCALLTYPE RSSetScissorRects(UINT count, const D3D11_RECT* rects) = 0;
    virtual void STDMETHODCALLTYPE CopySubresourceRegion(ID3D11Resource* dst, UINT dst_subresource, UINT dst_x, UINT dst_y,
                                                         UINT dst_z, ID3D11Resource* src, UINT src_subresource,
                                                         const D3D11_BOX* src_box) = 0;
    virtual void STDMETHODCALLTYPE CopyResource(ID3D11Resource* dst, ID3D11Resource* src) = 0;
    virtual void STDMETHODCALLTYPE UpdateSubresource(ID3D11Resource* dst, UINT dst_subresource, const D3D11_BOX* dst_box,
                                                     const void* src, UINT src_row_pitch, UINT src_depth_pitch) = 0;
    virtual void STDMETHODCALLTYPE CopyStructureCount(ID3D11Buffer* dst, UINT dst_aligned_offset, ID3D11UnorderedAccessView* src) = 0;
    virtual void STDMETHODCALLTYPE ClearRenderTargetView(ID3D11RenderTargetView* target, const FLOAT* color_rgba) = 0;
    virtual void STDMETHODCALLTYPE ClearUnorderedAccessViewUint(ID3D11UnorderedAccessView* uav, const UINT* values) = 0;
    virtual void STDMETHODCALLTYPE ClearUnorderedAccessViewFloat(ID3D11UnorderedAccessView* uav, const FLOAT* values) = 0;
    virtual void STDMETHODCALLTYPE ClearDepthStencilView(ID3D11DepthStencilView* view, UINT clear_flags, FLOAT depth, UINT8 stencil) = 0;
    virtual void STDMETHODCALLTYPE GenerateMips(ID3D11ShaderResourceView* view) = 0;
    virtual void STDMETHODCALLTYPE SetResourceMinLOD(ID3D11Resource* resource, FLOAT min_lod) = 0;
    virtual FLOAT STDMETHODCALLTYPE GetResourceMinLOD(ID3D11Resource* resource) = 0;
    virtual void STDMETHODCALLTYPE ResolveSubresource(ID3D11Resource* dst, UINT dst_subresource, ID3D11Resource* src,
                                                      UINT src_subresource, DXGI_FORMAT format) = 0;
    virtual void STDMETHODCALLTYPE ExecuteCommandList(ID3D11CommandList* list, BOOL restore_state) = 0;
    virtual void STDMETHODCALLTYPE HSSetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView* const* views) = 0;
    virtual void STDMETHODCALLTYPE HSSetShader(ID3D11HullShader* shader, ID3D11ClassInstance* const* instances, UINT instance_count) = 0;
    virtual void STDMETHODCALLTYPE HSSetSamplers(UINT start_slot, UINT count, ID3D11SamplerState* const* samplers) = 0;
    virtual void STDMETHODCALLTYPE HSSetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers) = 0;
    virtual void STDMETHODCALLTYPE DSSetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView* const* views) = 0;
    virtual void STDMETHODCALLTYPE DSSetShader(ID3D11DomainShader* shader, ID3D11ClassInstance* const* instances, UINT instance_count) = 0;
    virtual void STDMETHODCALLTYPE DSSetSamplers(UINT start_slot, UINT count, ID3D11SamplerState* const* samplers) = 0;
    virtual void STDMETHODCALLTYPE DSSetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers) = 0;
    virtual void STDMETHODCALLTYPE CSSetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView* const* views) = 0;
    virtual void STDMETHODCALLTYPE CSSetUnorderedAccessViews(UINT start_slot, UINT count, ID3D11UnorderedAccessView* const* uavs,
                                                             const UINT* initial_counts) = 0;
    virtual void STDMETHODCALLTYPE CSSetShader(ID3D11ComputeShader* shader, ID3D11ClassInstance* const* instances, UINT instance_count) = 0;
    virtual void STDMETHODCALLTYPE CSSetSamplers(UINT start_slot, UINT count, ID3D11SamplerState* const* samplers) = 0;
    virtual void STDMETHODCALLTYPE CSSetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer* const* buffers) = 0;
    virtual void STDMETHODCALLTYPE VSGetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers) = 0;
    virtual void STDMETHODCALLTYPE PSGetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView** views) = 0;
    virtual void STDMETHODCALLTYPE PSGetShader(ID3D11PixelShader** shader, ID3D11ClassInstance** instances, UINT* instance_count) = 0;
    virtual void STDMETHODCALLTYPE PSGetSamplers(UINT start_slot, UINT count, ID3D11SamplerState** samplers) = 0;
    virtual void STDMETHODCALLTYPE VSGetShader(ID3D11VertexShader** shader, ID3D11ClassInstance** instances, UINT* instance_count) = 0;
    virtual void STDMETHODCALLTYPE PSGetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers) = 0;
    virtual void STDMETHODCALLTYPE IAGetInputLayout(ID3D11InputLayout** layout) = 0;
    virtual void STDMETHODCALLTYPE IAGetVertexBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers, UINT* strides,
                                                      UINT* offsets) = 0;
    virtual void STDMETHODCALLTYPE IAGetIndexBuffer(ID3D11Buffer** buffer, DXGI_FORMAT* format, UINT* offset) = 0;
    virtual void STDMETHODCALLTYPE GSGetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers) = 0;
    virtual void STDMETHODCALLTYPE GSGetShader(ID3D11GeometryShader** shader, ID3D11ClassInstance** instances, UINT* instance_count) = 0;
    virtual void STDMETHODCALLTYPE IAGetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY* topology) = 0;
    virtual void STDMETHODCALLTYPE VSGetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView** views) = 0;
    virtual void STDMETHODCALLTYPE VSGetSamplers(UINT start_slot, UINT count, ID3D11SamplerState** samplers) = 0;
    virtual void STDMETHODCALLTYPE GetPredication(ID3D11Predicate** predicate, BOOL* value) = 0;
    virtual void STDMETHODCALLTYPE GSGetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView** views) = 0;
    virtual void STDMETHODCALLTYPE GSGetSamplers(UINT start_slot, UINT count, ID3D11SamplerState** samplers) = 0;
    virtual void STDMETHODCALLTYPE OMGetRenderTargets(UINT count, ID3D11RenderTargetView** targets, ID3D11DepthStencilView** depth) = 0;
    virtual void STDMETHODCALLTYPE OMGetRenderTargetsAndUnorderedAccessViews(UINT rtv_count, ID3D11RenderTargetView** targets,
                                                                             ID3D11DepthStencilView** depth, UINT uav_start_slot,
                                                                             UINT uav_count, ID3D11UnorderedAccessView** uavs) = 0;
    virtual void STDMETHODCALLTYPE OMGetBlendState(ID3D11BlendState** state, FLOAT* blend_factor, UINT* sample_mask) = 0;
    virtual void STDMETHODCALLTYPE OMGetDepthStencilState(ID3D11DepthStencilState** state, UINT* stencil_ref) = 0;
    virtual void STDMETHODCALLTYPE SOGetTargets(UINT count, ID3D11Buffer** targets) = 0;
    virtual void STDMETHODCALLTYPE RSGetState(ID3D11RasterizerState** state) = 0;
    virtual void STDMETHODCALLTYPE RSGetViewports(UINT* count, D3D11_VIEWPORT* viewports) = 0;
    virtual void STDMETHODCALLTYPE RSGetScissorRects(UINT* count, D3D11_RECT* rects) = 0;
    virtual void STDMETHODCALLTYPE HSGetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView** views) = 0;
    virtual void STDMETHODCALLTYPE HSGetShader(ID3D11HullShader** shader, ID3D11ClassInstance** instances, UINT* instance_count) = 0;
    virtual void STDMETHODCALLTYPE HSGetSamplers(UINT start_slot, UINT count, ID3D11SamplerState** samplers) = 0;
    virtual void STDMETHODCALLTYPE HSGetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers) = 0;
    virtual void STDMETHODCALLTYPE DSGetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView** views) = 0;
    virtual void STDMETHODCALLTYPE DSGetShader(ID3D11DomainShader** shader, ID3D11ClassInstance** instances, UINT* instance_count) = 0;
    virtual void STDMETHODCALLTYPE DSGetSamplers(UINT start_slot, UINT count, ID3D11SamplerState** samplers) = 0;
    virtual void STDMETHODCALLTYPE DSGetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers) = 0;
    virtual void STDMETHODCALLTYPE CSGetShaderResources(UINT start_slot, UINT count, ID3D11ShaderResourceView** views) = 0;
    virtual void STDMETHODCALLTYPE CSGetUnorderedAccessViews(UINT start_slot, UINT count, ID3D11UnorderedAccessView** uavs) = 0;
    virtual void STDMETHODCALLTYPE CSGetShader(ID3D11ComputeShader** shader, ID3D11ClassInstance** instances, UINT* instance_count) = 0;
    virtual void STDMETHODCALLTYPE CSGetSamplers(UINT start_slot, UINT count, ID3D11SamplerState** samplers) = 0;
    virtual void STDMETHODCALLTYPE CSGetConstantBuffers(UINT start_slot, UINT count, ID3D11Buffer** buffers) = 0;
    virtual void STDMETHODCALLTYPE ClearState() = 0;
    virtual void STDMETHODCALLTYPE Flush() = 0;
    virtual D3D11_DEVICE_CONTEXT_TYPE STDMETHODCALLTYPE GetType() = 0;
    virtual UINT STDMETHODCALLTYPE GetContextFlags() = 0;
    virtual HRESULT STDMETHODCALLTYPE FinishCommandList(BOOL restore_deferred_state, ID3D11CommandList** list) = 0;
};

// ID3D11Device: 40 methods of its own, slots 3 to 42.
OKAY_COM_INTERFACE(ID3D11Device, "db6f6ddb-ac77-4e88-8253-819df9bbf140") : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateBuffer(const D3D11_BUFFER_DESC* desc, const D3D11_SUBRESOURCE_DATA* initial,
                                                   ID3D11Buffer** buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateTexture1D(const D3D11_TEXTURE1D_DESC* desc, const D3D11_SUBRESOURCE_DATA* initial,
                                                      ID3D11Texture1D** texture) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateTexture2D(const D3D11_TEXTURE2D_DESC* desc, const D3D11_SUBRESOURCE_DATA* initial,
                                                      ID3D11Texture2D** texture) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateTexture3D(const D3D11_TEXTURE3D_DESC* desc, const D3D11_SUBRESOURCE_DATA* initial,
                                                      ID3D11Texture3D** texture) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateShaderResourceView(ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc,
                                                               ID3D11ShaderResourceView** view) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateUnorderedAccessView(ID3D11Resource* resource, const D3D11_UNORDERED_ACCESS_VIEW_DESC* desc,
                                                                ID3D11UnorderedAccessView** view) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateRenderTargetView(ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* desc,
                                                             ID3D11RenderTargetView** view) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateDepthStencilView(ID3D11Resource* resource, const D3D11_DEPTH_STENCIL_VIEW_DESC* desc,
                                                             ID3D11DepthStencilView** view) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC* elements, UINT count,
                                                        const void* bytecode_with_input_signature, SIZE_T bytecode_length,
                                                        ID3D11InputLayout** layout) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateVertexShader(const void* bytecode, SIZE_T length, ID3D11ClassLinkage* linkage,
                                                         ID3D11VertexShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateGeometryShader(const void* bytecode, SIZE_T length, ID3D11ClassLinkage* linkage,
                                                           ID3D11GeometryShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateGeometryShaderWithStreamOutput(const void* bytecode, SIZE_T length,
                                                                           const D3D11_SO_DECLARATION_ENTRY* declaration,
                                                                           UINT entry_count, const UINT* buffer_strides,
                                                                           UINT stride_count, UINT rasterized_stream,
                                                                           ID3D11ClassLinkage* linkage,
                                                                           ID3D11GeometryShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreatePixelShader(const void* bytecode, SIZE_T length, ID3D11ClassLinkage* linkage,
                                                        ID3D11PixelShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateHullShader(const void* bytecode, SIZE_T length, ID3D11ClassLinkage* linkage,
                                                       ID3D11HullShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateDomainShader(const void* bytecode, SIZE_T length, ID3D11ClassLinkage* linkage,
                                                         ID3D11DomainShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateComputeShader(const void* bytecode, SIZE_T length, ID3D11ClassLinkage* linkage,
                                                          ID3D11ComputeShader** shader) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateClassLinkage(ID3D11ClassLinkage** linkage) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateBlendState(const D3D11_BLEND_DESC* desc, ID3D11BlendState** state) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC* desc,
                                                              ID3D11DepthStencilState** state) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateRasterizerState(const D3D11_RASTERIZER_DESC* desc, ID3D11RasterizerState** state) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSamplerState(const D3D11_SAMPLER_DESC* desc, ID3D11SamplerState** state) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateQuery(const D3D11_QUERY_DESC* desc, ID3D11Query** query) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreatePredicate(const D3D11_QUERY_DESC* desc, ID3D11Predicate** predicate) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCounter(const D3D11_COUNTER_DESC* desc, ID3D11Counter** counter) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateDeferredContext(UINT context_flags, ID3D11DeviceContext** context) = 0;
    virtual HRESULT STDMETHODCALLTYPE OpenSharedResource(HANDLE resource, REFIID riid, void** object) = 0;
    virtual HRESULT STDMETHODCALLTYPE CheckFormatSupport(DXGI_FORMAT format, UINT* support) = 0;
    virtual HRESULT STDMETHODCALLTYPE CheckMultisampleQualityLevels(DXGI_FORMAT format, UINT sample_count, UINT* quality_levels) = 0;
    virtual void STDMETHODCALLTYPE CheckCounterInfo(D3D11_COUNTER_INFO* info) = 0;
    virtual HRESULT STDMETHODCALLTYPE CheckCounter(const D3D11_COUNTER_DESC* desc, D3D11_COUNTER_TYPE* type, UINT* active_counters,
                                                   LPSTR name, UINT* name_length, LPSTR units, UINT* units_length,
                                                   LPSTR description, UINT* description_length) = 0;
    virtual HRESULT STDMETHODCALLTYPE CheckFeatureSupport(D3D11_FEATURE feature, void* data, UINT data_size) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid, UINT* data_size, void* data) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid, UINT data_size, const void* data) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID guid, const IUnknown* data) = 0;
    virtual D3D_FEATURE_LEVEL STDMETHODCALLTYPE GetFeatureLevel() = 0;
    virtual UINT STDMETHODCALLTYPE GetCreationFlags() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceRemovedReason() = 0;
    virtual void STDMETHODCALLTYPE GetImmediateContext(ID3D11DeviceContext** context) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetExceptionMode(UINT raise_flags) = 0;
    virtual UINT STDMETHODCALLTYPE GetExceptionMode() = 0;
};

// d3d11.dll.
OKAY_WIN32_IMPORT HRESULT D3D11CreateDevice(IDXGIAdapter* adapter, D3D_DRIVER_TYPE driver_type, HMODULE software, UINT flags,
                                            const D3D_FEATURE_LEVEL* feature_levels, UINT feature_level_count,
                                            UINT sdk_version, ID3D11Device** device, D3D_FEATURE_LEVEL* feature_level,
                                            ID3D11DeviceContext** context);

OKAY_COM_GUID(IID_ID3D11DeviceChild, 0x1841e5c8, 0x16b0, 0x489b, 0xbc, 0xc8, 0x44, 0xcf, 0xb0, 0xd5, 0xde, 0xae);
OKAY_COM_GUID(IID_ID3D11Resource, 0xdc8e63f3, 0xd12b, 0x4952, 0xb4, 0x7b, 0x5e, 0x45, 0x02, 0x6a, 0x86, 0x2d);
OKAY_COM_GUID(IID_ID3D11Buffer, 0x48570b85, 0xd1ee, 0x4fcd, 0xa2, 0x50, 0xeb, 0x35, 0x07, 0x22, 0xb0, 0x37);
OKAY_COM_GUID(IID_ID3D11Texture2D, 0x6f15aaf2, 0xd208, 0x4e89, 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c);
OKAY_COM_GUID(IID_ID3D11Device, 0xdb6f6ddb, 0xac77, 0x4e88, 0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40);
OKAY_COM_GUID(IID_ID3D11DeviceContext, 0xc0bfa96c, 0xe089, 0x44fb, 0x8e, 0xaf, 0x26, 0xf8, 0x79, 0x61, 0x90, 0xda);
