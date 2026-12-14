/* ---------------------------------------------------------------------------------------------------------------------
 * OkayRenderer's C interface: handles and plain structs only, for OkayScript (later) and any other language that can call
 * C (docs/rendering/okay_renderer.md, "The C interface"). No C++ type, no bgfx type: a binding needs only this file.
 *
 * It wraps okay::okr::OkayRenderer and okay::okr::Device one to one. Every call is made from the thread that created the
 * renderer. Handles are 16-bit ids in small structs (0xffff = none); okr_*_valid tells them apart from none.
 * --------------------------------------------------------------------------------------------------------------------- */
#ifndef OKAY_RENDERER_C_H
#define OKAY_RENDERER_C_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct okr_renderer okr_renderer;

typedef enum okr_backend {
    OKR_BACKEND_AUTO = 0,
    OKR_BACKEND_D3D11 = 1,
    OKR_BACKEND_D3D12 = 2,
    OKR_BACKEND_VULKAN = 3,
    OKR_BACKEND_OPENGL = 4,
    OKR_BACKEND_METAL = 5,
    OKR_BACKEND_SOFTWARE = 6,
    OKR_BACKEND_NOOP = 7
} okr_backend;

typedef enum okr_attrib { OKR_ATTRIB_POSITION = 0, OKR_ATTRIB_NORMAL, OKR_ATTRIB_TANGENT, OKR_ATTRIB_COLOR0,
                          OKR_ATTRIB_TEXCOORD0, OKR_ATTRIB_TEXCOORD1 } okr_attrib;
typedef enum okr_uniform_type { OKR_UNIFORM_VEC4 = 0, OKR_UNIFORM_MAT4, OKR_UNIFORM_SAMPLER, OKR_UNIFORM_SHADOW_SAMPLER } okr_uniform_type;
typedef enum okr_language { OKR_LANG_NONE = 0, OKR_LANG_GLSL430, OKR_LANG_HLSL5, OKR_LANG_SPIRV, OKR_LANG_MSL } okr_language;

typedef struct okr_vertex_buffer { uint16_t id; } okr_vertex_buffer;
typedef struct okr_index_buffer  { uint16_t id; } okr_index_buffer;
typedef struct okr_texture       { uint16_t id; } okr_texture;
typedef struct okr_target        { uint16_t id; } okr_target;
typedef struct okr_program       { uint16_t id; } okr_program;
typedef struct okr_uniform       { uint16_t id; } okr_uniform;

typedef struct okr_caps {
    okr_backend backend;
    okr_language language;
    int32_t homogeneous_depth;      /* 1: clip z is -w..w */
    int32_t origin_bottom_left;     /* 1: row 0 of a rendered picture is its bottom */
    int32_t index32;
    int32_t software_rasterizer;
    uint32_t max_texture_size;
    uint32_t max_views;
    char renderer_name[32];
} okr_caps;

typedef struct okr_vertex_layout {
    uint8_t count;
    uint8_t attrib[8];              /* okr_attrib */
    uint8_t floats[8];              /* 1..4 floats each */
} okr_vertex_layout;

/* A program is .okayshader text (a file that says `program;`, docs/rendering/okay_renderer_shaders.md), compiled for the
 * device's backend when it is made; `surface` (may be null) is a surface spliced in at `surface;`. On failure the program
 * id is 0xffff and okr_last_error says why (with the line and column of a source error). */
typedef struct okr_program_desc {
    const char* name;
    const char* okayshader;
    const char* surface;
} okr_program_desc;

typedef struct okr_target_desc {
    int32_t width, height;
    int32_t color;                  /* RGBA8 colour */
    int32_t depth;                  /* 24-bit depth */
    int32_t depth_sampled;          /* the depth can be read as a shadow map */
    int32_t read_back;
} okr_target_desc;

typedef struct okr_view {
    okr_target target;              /* id 0xffff: the device's own back buffer */
    int32_t x, y, width, height;
    int32_t clear_color;
    float clear[4];
    int32_t clear_depth;
    float clear_depth_value;
} okr_view;

typedef struct okr_state {
    int32_t depth_test;             /* 0 off, 1 less, 2 less-or-equal */
    int32_t depth_write;
    int32_t color_write;
    int32_t alpha_blend;
    int32_t cull;                   /* 0 none, 1 back (clockwise), 2 front */
} okr_state;

/* Start a renderer: `want` as OKAY_RENDERER would ask (auto picks per OS); falls back to the software renderer.
 * `why` (optional, `why_cap` bytes) receives the one-line report. Never NULL. */
okr_renderer* okr_create(okr_backend want, char* why, uint32_t why_cap);
void okr_destroy(okr_renderer* r);
okr_backend okr_active_backend(const okr_renderer* r);
/* 0 on the software renderer (it has no device), else 1 and `out` filled. */
int okr_get_caps(const okr_renderer* r, okr_caps* out);
/* The last error of the device (empty when none). */
const char* okr_last_error(const okr_renderer* r);

okr_vertex_buffer okr_create_vertex_buffer(okr_renderer* r, const okr_vertex_layout* layout, const void* data, uint32_t vertex_count);
okr_index_buffer  okr_create_index_buffer(okr_renderer* r, const uint32_t* indices, uint32_t count);
/* `rgba`: width*height RGBA8, rows top-down. */
okr_texture       okr_create_texture(okr_renderer* r, int32_t width, int32_t height, const void* rgba, int32_t linear, int32_t clamp);
okr_target        okr_create_target(okr_renderer* r, const okr_target_desc* desc);

/* ---- textures of any colour format, 2D or cube (okr::Device::CreateTextureLevels) ----
 * The format numbers are okr::TextureFormat's: RGBA8 4 bytes a texel, RGBA16F 8 (half floats), BC1 / BC4 8 bytes a 4 x 4
 * block, BC2 / BC3 / BC5 / BC6H (unsigned half floats) / BC7 16. A cube has six square faces (+X, -X, +Y, -Y, +Z, -Z), each
 * with its levels, one after the other in `levels`. */
typedef enum okr_format { OKR_FORMAT_RGBA8 = 0, OKR_FORMAT_RGBA16F = 1, OKR_FORMAT_BC1 = 4, OKR_FORMAT_BC2 = 5, OKR_FORMAT_BC3 = 6,
                          OKR_FORMAT_BC4 = 7, OKR_FORMAT_BC5 = 8, OKR_FORMAT_BC6H = 9, OKR_FORMAT_BC7 = 10 } okr_format;
typedef struct okr_texture_desc {
    int32_t width, height;
    int32_t format;                 /* okr_format */
    int32_t cube;                   /* 1: six faces (width == height) */
    int32_t linear, clamp;          /* the default sampling (as okr_create_texture) */
} okr_texture_desc;
typedef struct okr_texture_level { const void* data; uint32_t bytes; } okr_texture_level;
/* `level_count` levels per face: 1, or the whole chain down to 1 x 1; `levels` holds level_count (2D) or 6 * level_count
 * (cube) entries, each exactly okr_texture_level_bytes long. Invalid (okr_last_error says why) for a wrong count or size, a
 * cube that is not square, a block format whose size is not a multiple of 4, or a format the device cannot take. */
okr_texture       okr_create_texture_levels(okr_renderer* r, const okr_texture_desc* desc, const okr_texture_level* levels,
                                            int32_t level_count);
/* 1 when the device takes textures of `format` (natively or decoded by bgfx at creation); `cube`: as a cube texture. */
int32_t           okr_format_usable(const okr_renderer* r, int32_t format, int32_t cube);
/* Bytes of one width x height level of `format` (0 for a bad format or size). */
uint32_t          okr_texture_level_bytes(int32_t format, int32_t width, int32_t height);
okr_texture       okr_target_color(okr_renderer* r, okr_target t);
okr_program       okr_create_program(okr_renderer* r, const okr_program_desc* desc);
okr_uniform       okr_find_uniform(okr_renderer* r, okr_program p, const char* name);
void okr_destroy_vertex_buffer(okr_renderer* r, okr_vertex_buffer h);
void okr_destroy_index_buffer(okr_renderer* r, okr_index_buffer h);
void okr_destroy_texture(okr_renderer* r, okr_texture h);
void okr_destroy_target(okr_renderer* r, okr_target h);
void okr_destroy_program(okr_renderer* r, okr_program h);

void okr_set_view(okr_renderer* r, uint16_t view, const okr_view* v);
void okr_set_uniform(okr_renderer* r, okr_uniform u, const float* values, uint16_t count);
void okr_set_texture(okr_renderer* r, uint8_t stage, okr_uniform sampler, okr_texture t, int32_t linear, int32_t clamp, int32_t compare);
void okr_set_vertex_buffer(okr_renderer* r, okr_vertex_buffer vb);
int  okr_set_transient_vertices(okr_renderer* r, const okr_vertex_layout* layout, const void* data, uint32_t vertex_count);
void okr_set_index_buffer(okr_renderer* r, okr_index_buffer ib, uint32_t first, uint32_t count);
void okr_set_state(okr_renderer* r, const okr_state* s);
void okr_submit(okr_renderer* r, uint16_t view, okr_program p);
void okr_frame(okr_renderer* r);
/* width*height*4 bytes, rows top-down. 1 on success. */
int  okr_read_target(okr_renderer* r, okr_target t, uint8_t* rgba);
/* Draws submitted in the last finished frame. */
uint32_t okr_last_frame_draws(const okr_renderer* r);

#ifdef __cplusplus
}
#endif

#endif /* OKAY_RENDERER_C_H */
