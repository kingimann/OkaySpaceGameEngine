// OkayRenderer's C interface (okay/Render/OkayRenderer/OkayRendererC.h): a thin wrapper over okr::OkayRenderer and
// okr::Device. On the software renderer (no device) every device call does nothing and returns none.
#include "okay/Render/OkayRenderer/OkayRendererC.h"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"

#include <cstring>
#include <string>
#include <vector>

using namespace okay::okr;

struct okr_renderer {
    std::unique_ptr<OkayRenderer> r;
    std::string error;
};

namespace {
Device* Dev(okr_renderer* r) { return r && r->r ? r->r->GetDevice() : nullptr; }
const Device* Dev(const okr_renderer* r) { return r && r->r ? const_cast<OkayRenderer*>(r->r.get())->GetDevice() : nullptr; }
VertexLayout Layout(const okr_vertex_layout* l) {
    VertexLayout out;
    if (!l) return out;
    for (int i = 0; i < l->count && i < 8; ++i)
        out.Add((Attrib)(l->attrib[i] < (std::uint8_t)Attrib::Count ? l->attrib[i] : 0), l->floats[i]);
    return out;
}
SamplerDesc Sampler(int linear, int clamp, int compare) {
    SamplerDesc s; s.linear = linear != 0; s.clamp = clamp != 0; s.compareLessEqual = compare != 0; return s;
}
} // namespace

extern "C" {

okr_renderer* okr_create(okr_backend want, char* why, uint32_t why_cap) {
    Config cfg;
    cfg.backend = (Backend)(want <= OKR_BACKEND_NOOP ? (int)want : 0);
    cfg.readEnvironment = want == OKR_BACKEND_AUTO;
    auto* r = new okr_renderer();
    r->r = OkayRenderer::Create(cfg);
    if (why && why_cap) {
        const std::string s = r->r->GetChoice().Summary();
        std::strncpy(why, s.c_str(), why_cap - 1);
        why[why_cap - 1] = '\0';
    }
    return r;
}

void okr_destroy(okr_renderer* r) { delete r; }

okr_backend okr_active_backend(const okr_renderer* r) { return r && r->r ? (okr_backend)r->r->ActiveBackend() : OKR_BACKEND_SOFTWARE; }

int okr_get_caps(const okr_renderer* r, okr_caps* out) {
    const Device* d = Dev(r);
    if (!d || !out) return 0;
    const Caps& c = d->GetCaps();
    std::memset(out, 0, sizeof *out);
    out->backend = (okr_backend)c.backend;
    out->language = (okr_language)c.shaderLanguage;
    out->homogeneous_depth = c.homogeneousDepth;
    out->origin_bottom_left = c.originBottomLeft;
    out->index32 = c.index32;
    out->software_rasterizer = c.softwareRasterizer;
    out->max_texture_size = c.maxTextureSize;
    out->max_views = c.maxViews;
    std::strncpy(out->renderer_name, c.rendererName.c_str(), sizeof out->renderer_name - 1);
    return 1;
}

const char* okr_last_error(const okr_renderer* r) {
    if (r && !r->error.empty()) return r->error.c_str();   // the last program's source error
    const Device* d = Dev(r);
    return d ? d->LastError().c_str() : "";
}

okr_vertex_buffer okr_create_vertex_buffer(okr_renderer* r, const okr_vertex_layout* layout, const void* data, uint32_t n) {
    Device* d = Dev(r);
    return okr_vertex_buffer{d ? d->CreateVertexBuffer(Layout(layout), data, n).id : (std::uint16_t)0xffff};
}
okr_index_buffer okr_create_index_buffer(okr_renderer* r, const uint32_t* idx, uint32_t n) {
    Device* d = Dev(r);
    return okr_index_buffer{d ? d->CreateIndexBuffer(idx, n).id : (std::uint16_t)0xffff};
}
okr_texture okr_create_texture(okr_renderer* r, int32_t w, int32_t h, const void* rgba, int32_t linear, int32_t clamp) {
    Device* d = Dev(r);
    if (!d) return okr_texture{0xffff};
    TextureDesc td; td.width = w; td.height = h; td.sampler = Sampler(linear, clamp, 0);
    return okr_texture{d->CreateTexture(td, rgba).id};
}
namespace {
static_assert(OKR_FORMAT_RGBA8 == (int)TextureFormat::RGBA8 && OKR_FORMAT_RGBA16F == (int)TextureFormat::RGBA16F &&
              OKR_FORMAT_BC1 == (int)TextureFormat::BC1 && OKR_FORMAT_BC7 == (int)TextureFormat::BC7 &&
              OKR_FORMAT_BC6H == (int)TextureFormat::BC6H, "okr_format follows okr::TextureFormat");
// A colour format number (okr_format), false for depth formats and anything else.
bool ColorFormat(int32_t f, TextureFormat& out) {
    if (f != OKR_FORMAT_RGBA8 && f != OKR_FORMAT_RGBA16F && (f < OKR_FORMAT_BC1 || f > OKR_FORMAT_BC7)) return false;
    out = (TextureFormat)f;
    return true;
}
} // namespace

okr_texture okr_create_texture_levels(okr_renderer* r, const okr_texture_desc* desc, const okr_texture_level* levels, int32_t count) {
    Device* d = Dev(r);
    if (!d || !desc) return okr_texture{0xffff};
    r->error.clear();
    TextureDesc td;
    if (!ColorFormat(desc->format, td.format)) { r->error = "not a texture format"; return okr_texture{0xffff}; }
    if (count < 1 || count > 16 || !levels) { r->error = "1 to 16 levels"; return okr_texture{0xffff}; }
    td.width = desc->width; td.height = desc->height;
    td.cube = desc->cube != 0;
    td.sampler = Sampler(desc->linear, desc->clamp, 0);
    std::vector<TextureLevel> lv((std::size_t)count * (td.cube ? 6u : 1u));
    for (std::size_t i = 0; i < lv.size(); ++i) lv[i] = TextureLevel{levels[i].data, levels[i].bytes};
    const TextureHandle t = d->CreateTextureLevels(td, lv.data(), count);
    if (!t.Valid()) r->error = d->LastError();
    return okr_texture{t.id};
}

int32_t okr_format_usable(const okr_renderer* r, int32_t format, int32_t cube) {
    const Device* d = Dev(r);
    TextureFormat f;
    return d && ColorFormat(format, f) && TextureFormatUsable(d->GetCaps(), f, cube != 0) ? 1 : 0;
}

uint32_t okr_texture_level_bytes(int32_t format, int32_t w, int32_t h) {
    TextureFormat f;
    return ColorFormat(format, f) ? TextureLevelBytes(f, w, h) : 0u;
}

okr_target okr_create_target(okr_renderer* r, const okr_target_desc* desc) {
    Device* d = Dev(r);
    if (!d || !desc) return okr_target{0xffff};
    RenderTargetDesc rd;
    rd.width = desc->width; rd.height = desc->height;
    rd.color = desc->color != 0; rd.depth = desc->depth != 0; rd.depthSampled = desc->depth_sampled != 0; rd.readBack = desc->read_back != 0;
    return okr_target{d->CreateRenderTarget(rd).id};
}
okr_texture okr_target_color(okr_renderer* r, okr_target t) {
    Device* d = Dev(r);
    return okr_texture{d ? d->RenderTargetColor(RenderTargetHandle{t.id}).id : (std::uint16_t)0xffff};
}
okr_program okr_create_program(okr_renderer* r, const okr_program_desc* desc) {
    Device* d = Dev(r);
    if (!d || !desc || !desc->okayshader) return okr_program{0xffff};
    ShaderTarget t;
    if (!ShaderTargetFor(d->GetCaps().backend, t)) return okr_program{0xffff};
    okay::oshader::ProgramOptions o;
    if (desc->surface) o.surface = desc->surface;
    const std::string name = desc->name ? desc->name : "okr_c_program";
    const ProgramBinaries b = BuildProgram(desc->okayshader, o, t, name);
    r->error = b.ok ? std::string() : b.error;
    if (!b.ok) return okr_program{0xffff};
    ProgramDesc pd = ToProgramDesc(b);
    pd.name = name;
    return okr_program{d->CreateProgram(pd).id};
}
okr_uniform okr_find_uniform(okr_renderer* r, okr_program p, const char* name) {
    Device* d = Dev(r);
    return okr_uniform{d && name ? d->FindUniform(ProgramHandle{p.id}, name).id : (std::uint16_t)0xffff};
}
void okr_destroy_vertex_buffer(okr_renderer* r, okr_vertex_buffer h) { if (Device* d = Dev(r)) d->Destroy(VertexBufferHandle{h.id}); }
void okr_destroy_index_buffer(okr_renderer* r, okr_index_buffer h) { if (Device* d = Dev(r)) d->Destroy(IndexBufferHandle{h.id}); }
void okr_destroy_texture(okr_renderer* r, okr_texture h) { if (Device* d = Dev(r)) d->Destroy(TextureHandle{h.id}); }
void okr_destroy_target(okr_renderer* r, okr_target h) { if (Device* d = Dev(r)) d->Destroy(RenderTargetHandle{h.id}); }
void okr_destroy_program(okr_renderer* r, okr_program h) { if (Device* d = Dev(r)) d->Destroy(ProgramHandle{h.id}); }

void okr_set_view(okr_renderer* r, uint16_t view, const okr_view* v) {
    Device* d = Dev(r);
    if (!d || !v) return;
    ViewDesc vd;
    vd.target = RenderTargetHandle{v->target.id};
    vd.x = v->x; vd.y = v->y; vd.width = v->width; vd.height = v->height;
    vd.clearColor = v->clear_color != 0;
    for (int i = 0; i < 4; ++i) vd.clear[i] = v->clear[i];
    vd.clearDepth = v->clear_depth != 0;
    vd.clearDepthValue = v->clear_depth_value;
    d->SetView(view, vd);
}
void okr_set_uniform(okr_renderer* r, okr_uniform u, const float* v, uint16_t n) { if (Device* d = Dev(r)) d->SetUniform(UniformHandle{u.id}, v, n); }
void okr_set_texture(okr_renderer* r, uint8_t stage, okr_uniform s, okr_texture t, int32_t linear, int32_t clamp, int32_t compare) {
    if (Device* d = Dev(r)) d->SetTexture(stage, UniformHandle{s.id}, TextureHandle{t.id}, Sampler(linear, clamp, compare));
}
void okr_set_vertex_buffer(okr_renderer* r, okr_vertex_buffer vb) { if (Device* d = Dev(r)) d->SetVertexBuffer(VertexBufferHandle{vb.id}); }
int okr_set_transient_vertices(okr_renderer* r, const okr_vertex_layout* l, const void* data, uint32_t n) {
    Device* d = Dev(r);
    return d && d->SetTransientVertices(Layout(l), data, n) ? 1 : 0;
}
void okr_set_index_buffer(okr_renderer* r, okr_index_buffer ib, uint32_t first, uint32_t count) {
    if (Device* d = Dev(r)) d->SetIndexBuffer(IndexBufferHandle{ib.id}, first, count);
}
void okr_set_state(okr_renderer* r, const okr_state* s) {
    Device* d = Dev(r);
    if (!d || !s) return;
    RenderState st;
    st.depth = s->depth_test == 0 ? RenderState::Depth::Off : s->depth_test == 2 ? RenderState::Depth::LessEqual : RenderState::Depth::Less;
    st.depthWrite = s->depth_write != 0;
    st.colorWrite = st.alphaWrite = s->color_write != 0;
    st.alphaBlend = s->alpha_blend != 0;
    st.cull = s->cull == 1 ? RenderState::Cull::Back : s->cull == 2 ? RenderState::Cull::Front : RenderState::Cull::None;
    d->SetState(st);
}
void okr_submit(okr_renderer* r, uint16_t view, okr_program p) { if (Device* d = Dev(r)) d->Submit(view, ProgramHandle{p.id}); }
void okr_frame(okr_renderer* r) { if (Device* d = Dev(r)) d->Frame(); }
int okr_read_target(okr_renderer* r, okr_target t, uint8_t* rgba) {
    Device* d = Dev(r);
    return d && d->ReadRenderTarget(RenderTargetHandle{t.id}, rgba) ? 1 : 0;
}
uint32_t okr_last_frame_draws(const okr_renderer* r) { const Device* d = Dev(r); return d ? d->LastFrame().draws : 0; }

} // extern "C"
