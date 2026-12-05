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

typedef struct okr_uniform_decl { const char* name; okr_uniform_type type; uint16_t count; } okr_uniform_decl;
typedef struct okr_source { okr_language language; const char* vertex; const char* fragment; } okr_source;

typedef struct okr_program_desc {
    const char* name;
    const okr_source* sources;      uint32_t source_count;
    const okr_uniform_decl* uniforms; uint32_t uniform_count;
    const uint8_t* attribs;         uint32_t attrib_count;   /* okr_attrib */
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
