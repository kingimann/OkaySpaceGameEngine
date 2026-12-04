// The Metal backend of the RHI (RHI.hpp), Objective-C++ with ARC. WRITTEN, NOT COMPILED: there is no Mac here; it is built
// only into the iOS app library (platform/ios/CMakeLists.txt, -DOKAY_BUILD_IOS=ON on an iOS toolchain) and has never run.
// Every decision that does not need Metal is in MetalTables.hpp and tested on Linux; this file only calls Metal.
//
//   Buffers       MTLBuffer, shared storage (Apple GPUs share memory with the CPU), UpdateBuffer copies into contents.
//   Textures      MTLTexture 2D: colour textures in shared storage (so ReadTexture can getBytes), depth in private
//                 storage (Depth32Float); RGBA16F uploaded as halves (MetalTables UploadBytes).
//   Samplers      MTLSamplerState.
//   Shaders       the description's MSL (ValidateMslDesc first) compiled with newLibraryWithSource:, kMslPrelude in
//                 front; entry points rhiVertex / rhiFragment.
//   Pipelines     the description is kept; an MTLRenderPipelineState is made per (pipeline, colour format, depth) on
//                 first use in a pass (Metal needs the attachment formats), plus one MTLDepthStencilState per depth setting.
//   Passes        MTLRenderPassDescriptor + a render command encoder.
//   Swap chains   BackBuffer() is an ordinary RGBA8 texture; Present draws it into the layer's next drawable the right way
//                 up (MetalTables.hpp kPresentMsl explains why) and presents that.
//   Uniforms      SetUniforms blocks go into a per-frame upload buffer (3 frames in flight, 256-byte aligned offsets,
//                 MetalTables UniformRing), bound at buffer 0 for both stages; vertex data at kMslVertexBuffer.
//   Transitions   ignored: Metal tracks hazards for the resources it made (MTLHazardTrackingModeDefault).
//   Present       the copy pass into nextDrawable, presentDrawable:, commit.
//
// Written from Apple's Metal documentation (MTLDevice, MTLCommandQueue, MTLCommandBuffer, MTLRenderCommandEncoder,
// MTLRenderPassDescriptor, MTLRenderPipelineDescriptor, MTLVertexDescriptor, MTLDepthStencilDescriptor,
// MTLSamplerDescriptor, MTLTextureDescriptor, newLibraryWithSource:options:error:, "Setting resource storage modes",
// "Synchronizing CPU and GPU work") and QuartzCore's CAMetalLayer (nextDrawable, drawableSize, pixelFormat,
// framebufferOnly). No code from MoltenVK, bgfx, sokol or any other project.
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include "okay/Render/RHI/MetalDevice.hpp"
#include "BackendTables.hpp"
#include "MetalTables.hpp"

#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay {
namespace rhi {
namespace {

using namespace metal;

MTLPixelFormat Mtl(PixelFormat f) {
    switch (f) {
        case PixelFormat::RGBA8Unorm: return MTLPixelFormatRGBA8Unorm;
        case PixelFormat::RGBA16Float: return MTLPixelFormatRGBA16Float;
        case PixelFormat::RGBA32Float: return MTLPixelFormatRGBA32Float;
        case PixelFormat::Depth32Float: return MTLPixelFormatDepth32Float;
        case PixelFormat::BGRA8Unorm: return MTLPixelFormatBGRA8Unorm;
    }
    return MTLPixelFormatRGBA8Unorm;
}
MTLVertexFormat Mtl(VertexFormatM f) {
    switch (f) {
        case VertexFormatM::Float: return MTLVertexFormatFloat;
        case VertexFormatM::Float2: return MTLVertexFormatFloat2;
        case VertexFormatM::Float3: return MTLVertexFormatFloat3;
        case VertexFormatM::Float4: return MTLVertexFormatFloat4;
        case VertexFormatM::UChar4Normalized: return MTLVertexFormatUChar4Normalized;
    }
    return MTLVertexFormatFloat3;
}
MTLBlendFactor Mtl(BlendFactorM b) {
    switch (b) {
        case BlendFactorM::Zero: return MTLBlendFactorZero;
        case BlendFactorM::One: return MTLBlendFactorOne;
        case BlendFactorM::SourceColor: return MTLBlendFactorSourceColor;
        case BlendFactorM::OneMinusSourceColor: return MTLBlendFactorOneMinusSourceColor;
        case BlendFactorM::DestinationColor: return MTLBlendFactorDestinationColor;
        case BlendFactorM::OneMinusDestinationColor: return MTLBlendFactorOneMinusDestinationColor;
        case BlendFactorM::SourceAlpha: return MTLBlendFactorSourceAlpha;
        case BlendFactorM::OneMinusSourceAlpha: return MTLBlendFactorOneMinusSourceAlpha;
        case BlendFactorM::DestinationAlpha: return MTLBlendFactorDestinationAlpha;
        case BlendFactorM::OneMinusDestinationAlpha: return MTLBlendFactorOneMinusDestinationAlpha;
    }
    return MTLBlendFactorOne;
}
MTLCompareFunction Mtl(CompareM c) {
    switch (c) {
        case CompareM::Never: return MTLCompareFunctionNever;
        case CompareM::Less: return MTLCompareFunctionLess;
        case CompareM::Equal: return MTLCompareFunctionEqual;
        case CompareM::LessEqual: return MTLCompareFunctionLessEqual;
        case CompareM::Greater: return MTLCompareFunctionGreater;
        case CompareM::NotEqual: return MTLCompareFunctionNotEqual;
        case CompareM::GreaterEqual: return MTLCompareFunctionGreaterEqual;
        case CompareM::Always: return MTLCompareFunctionAlways;
    }
    return MTLCompareFunctionLessEqual;
}
MTLCullMode Mtl(CullM c) { return c == CullM::Back ? MTLCullModeBack : c == CullM::Front ? MTLCullModeFront : MTLCullModeNone; }
MTLLoadAction Mtl(LoadM l) { return l == LoadM::Clear ? MTLLoadActionClear : l == LoadM::DontCare ? MTLLoadActionDontCare : MTLLoadActionLoad; }
MTLSamplerMinMagFilter Mtl(FilterM f) { return f == FilterM::Nearest ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear; }
MTLSamplerAddressMode Mtl(AddressM a) { return a == AddressM::Repeat ? MTLSamplerAddressModeRepeat : MTLSamplerAddressModeClampToEdge; }
MTLColorWriteMask WriteMask(std::uint8_t m) {
    MTLColorWriteMask w = MTLColorWriteMaskNone;
    if (m & 1) w |= MTLColorWriteMaskRed;
    if (m & 2) w |= MTLColorWriteMaskGreen;
    if (m & 4) w |= MTLColorWriteMaskBlue;
    if (m & 8) w |= MTLColorWriteMaskAlpha;
    return w;
}
MTLViewport Mtl(const ViewportM& v) {
    MTLViewport m;
    m.originX = v.originX; m.originY = v.originY; m.width = v.width; m.height = v.height; m.znear = v.znear; m.zfar = v.zfar;
    return m;
}
NSString* Ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()]; }
std::string Str(NSString* s) { return s ? std::string([s UTF8String]) : std::string(); }

struct MBuffer { id<MTLBuffer> buf; std::size_t size = 0; BufferUsage usage = BufferUsage::Vertex; };
struct MTexture { id<MTLTexture> tex; int w = 0, h = 0; Format fmt = Format::RGBA8; std::uint32_t swap = 0; };   // swap != 0: a swap chain's back buffer
struct MSampler { id<MTLSamplerState> s; };
struct MShader { id<MTLFunction> vs, fs; };
struct MPipeline {
    PipelineDesc desc;
    id<MTLDepthStencilState> depth;
    std::unordered_map<PipelineKey, id<MTLRenderPipelineState>, PipelineKeyHash> states;
};
struct MSwap { std::uint32_t tex = 0; int w = 0, h = 0; };

class MetalDevice final : public Device {
public:
    MetalDevice(id<MTLDevice> dev, CAMetalLayer* layer) : dev_(dev), layer_(layer) {
        queue_ = [dev_ newCommandQueue];
        caps_ = QueryMetalCaps((__bridge void*)dev_);
        for (int i = 0; i < kFramesInFlight; ++i) upload_[i] = [dev_ newBufferWithLength:ring_.Capacity() options:MTLResourceStorageModeShared];
        if (layer_) {
            layer_.device = dev_;
            layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
            layer_.framebufferOnly = YES;   // only Present's copy pass draws into the drawable
            NSError* e = nil;
            id<MTLLibrary> lib = [dev_ newLibraryWithSource:Ns(std::string("#include <metal_stdlib>\nusing namespace metal;\n") + kPresentMsl)
                                                    options:[MTLCompileOptions new] error:&e];
            MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = [lib newFunctionWithName:@"presentVertex"];
            pd.fragmentFunction = [lib newFunctionWithName:@"presentFragment"];
            pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            present_ = (pd.vertexFunction && pd.fragmentFunction) ? [dev_ newRenderPipelineStateWithDescriptor:pd error:&e] : nil;
            MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
            sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
            presentSampler_ = [dev_ newSamplerStateWithDescriptor:sd];
        }
    }
    ~MetalDevice() override {
        for (int i = 0; i < kFramesInFlight; ++i) if (lastCmd_[i]) [lastCmd_[i] waitUntilCompleted];
        ReleaseAllDeferred();
    }

    const Caps& GetCaps() const override { return caps_; }

    BufferHandle CreateBuffer(const BufferDesc& d) override {
        if (d.size == 0) { SetError("CreateBuffer: size 0"); return {}; }
        MBuffer b; b.size = d.size; b.usage = d.usage;
        b.buf = d.initialData ? [dev_ newBufferWithBytes:d.initialData length:d.size options:MTLResourceStorageModeShared]
                              : [dev_ newBufferWithLength:d.size options:MTLResourceStorageModeShared];
        if (!b.buf) { SetError("CreateBuffer: the device refused"); return {}; }
        if (d.debugName && d.debugName[0]) b.buf.label = Ns(d.debugName);
        const std::uint32_t id = NextId(); buffers_[id] = b; return BufferHandle{id};
    }

    TextureHandle CreateTexture(const TextureDesc& d) override {
        if (d.width <= 0 || d.height <= 0 || d.width > caps_.maxTextureSize || d.height > caps_.maxTextureSize) { SetError("CreateTexture: bad size"); return {}; }
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Mtl(ToPixelFormat(d.format))
                                                                                     width:(NSUInteger)d.width height:(NSUInteger)d.height mipmapped:NO];
        MTLTextureUsage use = 0;
        if (d.sampled) use |= MTLTextureUsageShaderRead;
        if (d.renderTarget || IsDepth(d.format)) use |= MTLTextureUsageRenderTarget;
        td.usage = use;
        td.storageMode = IsDepth(d.format) ? MTLStorageModePrivate : MTLStorageModeShared;
        MTexture t; t.w = d.width; t.h = d.height; t.fmt = d.format;
        t.tex = [dev_ newTextureWithDescriptor:td];
        if (!t.tex) { SetError("CreateTexture: the device refused"); return {}; }
        if (d.debugName && d.debugName[0]) t.tex.label = Ns(d.debugName);
        const std::uint32_t id = NextId(); textures_[id] = t;
        if (d.initialData && !IsDepth(d.format)) UpdateTexture(TextureHandle{id}, d.initialData);
        return TextureHandle{id};
    }

    SamplerHandle CreateSampler(const SamplerDesc& d) override {
        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.minFilter = Mtl(ToFilter(d.minFilter)); sd.magFilter = Mtl(ToFilter(d.magFilter));
        sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
        sd.sAddressMode = Mtl(ToAddress(d.wrapU)); sd.tAddressMode = Mtl(ToAddress(d.wrapV));
        MSampler s; s.s = [dev_ newSamplerStateWithDescriptor:sd];
        if (!s.s) { SetError("CreateSampler: the device refused"); return {}; }
        const std::uint32_t id = NextId(); samplers_[id] = s; return SamplerHandle{id};
    }

    ShaderHandle CreateShader(const ShaderDesc& d) override {
        std::string err = ValidateShaderDesc(d);
        if (err.empty()) err = ValidateMslDesc(d);
        if (!err.empty()) { SetError("CreateShader (" + std::string(d.debugName) + "): " + err); return {}; }
        MShader s;
        s.vs = Compile(d.mslVertex, @"rhiVertex", d.debugName, err);
        if (s.vs) s.fs = Compile(d.mslFragment, @"rhiFragment", d.debugName, err);
        if (!s.vs || !s.fs) { SetError(err); return {}; }
        const std::uint32_t id = NextId(); shaders_[id] = s; return ShaderHandle{id};
    }

    PipelineHandle CreatePipeline(const PipelineDesc& d) override {
        if (!CheckPipeline(d, shaders_.count(d.shader.id) != 0)) return {};
        MPipeline p; p.desc = d;
        const std::uint32_t dk = DepthKey(d.depth);
        auto it = depthStates_.find(dk);
        if (it == depthStates_.end()) {
            MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
            dd.depthCompareFunction = d.depth.test ? Mtl(ToCompare(d.depth.compare)) : MTLCompareFunctionAlways;
            dd.depthWriteEnabled = d.depth.test && d.depth.write;   // like OpenGL: no writes while the test is off
            it = depthStates_.emplace(dk, [dev_ newDepthStencilStateWithDescriptor:dd]).first;
        }
        p.depth = it->second;
        const std::uint32_t id = NextId(); pipelines_[id] = p; return PipelineHandle{id};
    }

    SwapChainHandle CreateSwapChain(int width, int height) override {
        if (!layer_ || !present_) { SetError("CreateSwapChain: this device has no CAMetalLayer (or its present pipeline failed)"); return {}; }
        if (width <= 0 || height <= 0) { SetError("CreateSwapChain: bad size"); return {}; }
        layer_.drawableSize = CGSizeMake(width, height);
        const std::uint32_t sid = NextId();
        const std::uint32_t tid = MakeBackBuffer(width, height, sid);
        if (!tid) return {};
        swaps_[sid] = MSwap{tid, width, height};
        return SwapChainHandle{sid};
    }

    bool UpdateBuffer(BufferHandle b, std::size_t offset, const void* data, std::size_t bytes) override {
        auto it = buffers_.find(b.id);
        if (it == buffers_.end() || offset + bytes > it->second.size) { SetError("UpdateBuffer: unknown buffer or out of range"); return false; }
        // A dynamic buffer may still be read by a frame in flight: wait for the device first (simple and safe; the
        // uniform data, which changes every draw, has its own per-frame ring instead).
        WaitIdle();
        std::memcpy((std::uint8_t*)[it->second.buf contents] + offset, data, bytes);
        return true;
    }

    bool UpdateTexture(TextureHandle t, const void* pixels) override {
        auto it = textures_.find(t.id);
        if (it == textures_.end() || IsDepth(it->second.fmt)) { SetError("UpdateTexture: not an uploadable texture"); return false; }
        const MTexture& m = it->second;
        WaitIdle();
        const std::vector<std::uint8_t> bytes = UploadBytes(m.fmt, pixels, m.w, m.h);
        [m.tex replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)m.w, (NSUInteger)m.h) mipmapLevel:0
                   withBytes:bytes.data() bytesPerRow:(NSUInteger)(m.w * GpuBytesPerPixel(m.fmt))];
        return true;
    }

    bool ReadTexture(TextureHandle t, std::vector<std::uint8_t>& out) override {
        auto it = textures_.find(t.id);
        if (it == textures_.end()) { SetError("ReadTexture: unknown texture"); return false; }
        const MTexture& m = it->second;
        if (IsDepth(m.fmt)) { SetError("ReadTexture: depth textures cannot be read on Metal (private storage)"); return false; }
        WaitIdle();
        std::vector<std::uint8_t> raw((std::size_t)m.w * (std::size_t)m.h * (std::size_t)GpuBytesPerPixel(m.fmt));
        [m.tex getBytes:raw.data() bytesPerRow:(NSUInteger)(m.w * GpuBytesPerPixel(m.fmt))
             fromRegion:MTLRegionMake2D(0, 0, (NSUInteger)m.w, (NSUInteger)m.h) mipmapLevel:0];
        out = ReadbackBytes(ToPixelFormat(m.fmt), raw.data(), m.w, m.h);
        return true;
    }

    bool TextureSize(TextureHandle t, int& w, int& h) const override { return table::TextureSize(textures_, t.id, w, h); }

    TextureHandle BackBuffer(SwapChainHandle s) override {
        auto it = swaps_.find(s.id);
        return it == swaps_.end() ? TextureHandle{} : TextureHandle{it->second.tex};
    }
    bool ResizeSwapChain(SwapChainHandle s, int width, int height) override {
        auto it = swaps_.find(s.id);
        if (it == swaps_.end() || width <= 0 || height <= 0) { SetError("ResizeSwapChain: unknown swap chain or bad size"); return false; }
        WaitIdle();
        layer_.drawableSize = CGSizeMake(width, height);
        textures_.erase(it->second.tex);
        const std::uint32_t tid = MakeBackBuffer(width, height, s.id);   // a new id: handles to the old one are now stale
        if (!tid) return false;
        it->second = MSwap{tid, width, height};
        return true;
    }
    bool Present(SwapChainHandle s) override {
        auto it = swaps_.find(s.id);
        if (it == swaps_.end()) { SetError("Present: unknown swap chain"); return false; }
        id<CAMetalDrawable> drawable = [layer_ nextDrawable];
        if (!drawable) { SetError("Present: no drawable (the app is in the background?)"); return false; }
        id<MTLCommandBuffer> cmd = [queue_ commandBuffer];
        MTLRenderPassDescriptor* pd = [MTLRenderPassDescriptor renderPassDescriptor];
        pd.colorAttachments[0].texture = drawable.texture;
        pd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
        pd.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pd];
        [enc setRenderPipelineState:present_];
        [enc setFragmentTexture:textures_[it->second.tex].tex atIndex:0];
        [enc setFragmentSamplerState:presentSampler_ atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        [cmd presentDrawable:drawable];
        [cmd commit];
        lastCmd_[ring_.Slot()] = cmd;
        return true;
    }

    bool Submit(const CommandList& list) override {
        if (!list.Error().empty()) { SetError("Submit: " + list.Error()); return false; }
        BeginFrameIfNew();
        id<MTLCommandBuffer> cmd = [queue_ commandBuffer];
        id<MTLRenderCommandEncoder> enc = nil;
        PipelineKey key;
        MPipeline* pipe = nullptr;
        id<MTLBuffer> indexBuf = nil; IndexType indexType = IndexType::U16; std::uint32_t indexOffset = 0;
        std::uint8_t* upload = (std::uint8_t*)[upload_[ring_.Slot()] contents];
        auto fail = [&](const std::string& e) { if (enc) [enc endEncoding]; SetError("Submit: " + e); return false; };
        for (const CommandList::Command& c : list.Commands()) {
            switch (c.op) {
                case CommandList::Op::BeginPass: {
                    const RenderPassDesc& rp = list.Pass(c.a);
                    MTLRenderPassDescriptor* pd = [MTLRenderPassDescriptor renderPassDescriptor];
                    int w = 0, h = 0;
                    key = PipelineKey{};
                    key.hasColor = (bool)rp.color;
                    if (rp.color) {
                        auto t = textures_.find(rp.color.id);
                        if (t == textures_.end()) return fail("a pass's colour texture was destroyed");
                        key.color = ToPixelFormat(t->second.fmt);
                        pd.colorAttachments[0].texture = t->second.tex;
                        pd.colorAttachments[0].loadAction = Mtl(ToLoad(rp.colorLoad));
                        pd.colorAttachments[0].storeAction = MTLStoreActionStore;
                        pd.colorAttachments[0].clearColor = MTLClearColorMake(rp.clearColor[0], rp.clearColor[1], rp.clearColor[2], rp.clearColor[3]);
                        w = t->second.w; h = t->second.h;
                    }
                    if (rp.depth) {
                        auto t = textures_.find(rp.depth.id);
                        if (t == textures_.end()) return fail("a pass's depth texture was destroyed");
                        pd.depthAttachment.texture = t->second.tex;
                        pd.depthAttachment.loadAction = Mtl(ToLoad(rp.depthLoad));
                        pd.depthAttachment.storeAction = MTLStoreActionStore;
                        pd.depthAttachment.clearDepth = rp.clearDepth;
                        key.hasDepth = true;
                        if (!rp.color) { w = t->second.w; h = t->second.h; }
                    }
                    enc = [cmd renderCommandEncoderWithDescriptor:pd];
                    if (!enc) return fail("the device refused a render pass");
                    [enc setFrontFacingWinding:kFrontFaceClockwise ? MTLWindingClockwise : MTLWindingCounterClockwise];
                    const ViewportM v = ToViewport(0, 0, w, h);
                    [enc setViewport:Mtl(v)];
                    pipe = nullptr; indexBuf = nil;
                    ++m_stats.passes;
                    break;
                }
                case CommandList::Op::EndPass:
                    [enc endEncoding]; enc = nil;
                    break;
                case CommandList::Op::Viewport: {
                    const ViewportM v = ToViewport((int)c.a, (int)c.b, (int)c.c, (int)c.d);
                    [enc setViewport:Mtl(v)];
                    break;
                }
                case CommandList::Op::Pipeline: {
                    auto it = pipelines_.find(c.a);
                    if (it == pipelines_.end()) return fail("unknown pipeline");
                    pipe = &it->second;
                    key.pipeline = c.a;
                    id<MTLRenderPipelineState> st = StateFor(*pipe, key);
                    if (!st) return fail(LastError());
                    [enc setRenderPipelineState:st];
                    [enc setDepthStencilState:pipe->depth];
                    [enc setCullMode:Mtl(ToCull(pipe->desc.cull))];
                    ++m_stats.pipelineBinds;
                    break;
                }
                case CommandList::Op::VertexBuffer: {
                    auto it = buffers_.find(c.a);
                    if (it == buffers_.end()) return fail("unknown vertex buffer");
                    [enc setVertexBuffer:it->second.buf offset:c.b atIndex:(NSUInteger)kMslVertexBuffer];
                    break;
                }
                case CommandList::Op::IndexBuffer: {
                    auto it = buffers_.find(c.a);
                    if (it == buffers_.end()) return fail("unknown index buffer");
                    indexBuf = it->second.buf; indexType = (IndexType)c.b; indexOffset = c.c;
                    break;
                }
                case CommandList::Op::Texture: {
                    if (!c.b) { [enc setFragmentTexture:nil atIndex:c.a]; break; }
                    auto t = textures_.find(c.b);
                    auto s = samplers_.find(c.c);
                    if (t == textures_.end() || s == samplers_.end()) return fail("unknown texture or sampler");
                    [enc setFragmentTexture:t->second.tex atIndex:c.a];
                    [enc setFragmentSamplerState:s->second.s atIndex:c.a];
                    break;
                }
                case CommandList::Op::Uniforms: {
                    const std::uint32_t at = ring_.Place(c.b);
                    if (at == UINT32_MAX) return fail("the frame's uniform memory is full (it grows for the next frame)");
                    std::memcpy(upload + at, list.UniformData(c.a), c.b);
                    [enc setVertexBuffer:upload_[ring_.Slot()] offset:at atIndex:0];
                    [enc setFragmentBuffer:upload_[ring_.Slot()] offset:at atIndex:0];
                    break;
                }
                case CommandList::Op::Draw:
                    if (c.d > 1) return fail("instanced draws are not in the Metal backend yet (Caps::instancing false)");
                    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:c.b vertexCount:c.a];
                    ++m_stats.draws; m_stats.trianglesIn += c.a / 3;
                    break;
                case CommandList::Op::DrawIndexed: {
                    if (!indexBuf) return fail("DrawIndexed without an index buffer");
                    if (c.d > 1) return fail("instanced draws are not in the Metal backend yet (Caps::instancing false)");
                    const NSUInteger off = indexOffset + (NSUInteger)c.b * IndexBytes(indexType);
                    const MTLIndexType it = ToIndex(indexType) == IndexM::UInt16 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32;
                    [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:c.a indexType:it indexBuffer:indexBuf
                             indexBufferOffset:off instanceCount:1 baseVertex:(NSInteger)(std::int32_t)c.c baseInstance:0];
                    ++m_stats.draws; m_stats.trianglesIn += c.a / 3;
                    break;
                }
                case CommandList::Op::Transition:
                    ++m_stats.transitions;   // Metal tracks hazards itself
                    break;
            }
        }
        if (enc) [enc endEncoding];
        [cmd commit];
        lastCmd_[ring_.Slot()] = cmd;
        ++m_stats.submits;
        return true;
    }

    std::size_t LiveResources() const override { return table::Count(buffers_, textures_, samplers_, shaders_, pipelines_, swaps_); }

protected:
    void Release(Kind k, std::uint32_t id) override {
        auto none = [](auto&) {};
        switch (k) {
            case Kind::Buffer: table::Erase(buffers_, id, none); break;
            case Kind::Texture: table::Erase(textures_, id, none); break;
            case Kind::Sampler: table::Erase(samplers_, id, none); break;
            case Kind::Shader: table::Erase(shaders_, id, none); break;
            case Kind::Pipeline: table::Erase(pipelines_, id, none); break;
            case Kind::SwapChain: {
                auto it = swaps_.find(id);
                if (it != swaps_.end()) { textures_.erase(it->second.tex); swaps_.erase(it); }
                break;
            }
        }
    }

private:
    std::uint32_t MakeBackBuffer(int w, int h, std::uint32_t swap) {
        TextureDesc d; d.width = w; d.height = h; d.format = Format::RGBA8; d.renderTarget = true; d.sampled = true; d.debugName = "back buffer";
        const TextureHandle t = CreateTexture(d);
        if (!t) return 0;
        textures_[t.id].swap = swap;
        return t.id;
    }

    id<MTLFunction> Compile(const std::string& body, NSString* entry, const char* name, std::string& err) {
        NSError* e = nil;
        MTLCompileOptions* opt = [MTLCompileOptions new];
        id<MTLLibrary> lib = [dev_ newLibraryWithSource:Ns(std::string(kMslPrelude) + body) options:opt error:&e];
        if (!lib) { err = "CreateShader (" + std::string(name) + "): " + Str(e.localizedDescription); return nil; }
        id<MTLFunction> f = [lib newFunctionWithName:entry];
        if (!f) err = "CreateShader (" + std::string(name) + "): no function " + Str(entry);
        return f;
    }

    id<MTLRenderPipelineState> StateFor(MPipeline& p, const PipelineKey& key) {
        auto it = p.states.find(key);
        if (it != p.states.end()) return it->second;
        auto sh = shaders_.find(p.desc.shader.id);
        if (sh == shaders_.end()) { SetError("the pipeline's shader was destroyed"); return nil; }
        MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = sh->second.vs;
        d.fragmentFunction = sh->second.fs;
        MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
        for (const VertexAttribute& a : p.desc.layout.attributes) {
            vd.attributes[(NSUInteger)a.location].format = Mtl(ToVertexFormat(a.format));
            vd.attributes[(NSUInteger)a.location].offset = a.offset;
            vd.attributes[(NSUInteger)a.location].bufferIndex = (NSUInteger)kMslVertexBuffer;
        }
        vd.layouts[(NSUInteger)kMslVertexBuffer].stride = p.desc.layout.stride;
        vd.layouts[(NSUInteger)kMslVertexBuffer].stepFunction = MTLVertexStepFunctionPerVertex;
        d.vertexDescriptor = vd;
        if (key.hasColor) {
            MTLRenderPipelineColorAttachmentDescriptor* ca = d.colorAttachments[0];
            ca.pixelFormat = Mtl(key.color);
            const BlendState& b = p.desc.blend;
            ca.blendingEnabled = b.enable;
            ca.rgbBlendOperation = MTLBlendOperationAdd; ca.alphaBlendOperation = MTLBlendOperationAdd;
            ca.sourceRGBBlendFactor = Mtl(ToBlendFactor(b.srcColor)); ca.destinationRGBBlendFactor = Mtl(ToBlendFactor(b.dstColor));
            ca.sourceAlphaBlendFactor = Mtl(ToBlendFactor(b.srcAlpha)); ca.destinationAlphaBlendFactor = Mtl(ToBlendFactor(b.dstAlpha));
            ca.writeMask = WriteMask(b.writeMask);
        }
        if (key.hasDepth) d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        if (p.desc.debugName && p.desc.debugName[0]) d.label = Ns(p.desc.debugName);
        NSError* e = nil;
        id<MTLRenderPipelineState> st = [dev_ newRenderPipelineStateWithDescriptor:d error:&e];
        if (!st) { SetError("pipeline '" + std::string(p.desc.debugName) + "': " + Str(e.localizedDescription)); return nil; }
        p.states.emplace(key, st);
        return st;
    }

    /// A new frame (Device::EndFrame moved FrameIndex on): wait until the GPU finished the frame that last used this
    /// frame's upload buffer, then start filling it from 0 (and grow it if the last frame ran out).
    void BeginFrameIfNew() {
        if (FrameIndex() == curFrame_ && started_) return;
        started_ = true;
        curFrame_ = FrameIndex();
        ring_.Begin(curFrame_);
        const int s = ring_.Slot();
        if (lastCmd_[s]) { [lastCmd_[s] waitUntilCompleted]; lastCmd_[s] = nil; }
        if (ring_.WantedCapacity()) {
            WaitIdle();
            ring_.Grow();
            for (int i = 0; i < kFramesInFlight; ++i) upload_[i] = [dev_ newBufferWithLength:ring_.Capacity() options:MTLResourceStorageModeShared];
        }
    }
    void WaitIdle() {
        for (int i = 0; i < kFramesInFlight; ++i) if (lastCmd_[i]) [lastCmd_[i] waitUntilCompleted];
    }

    id<MTLDevice> dev_;
    CAMetalLayer* layer_;
    id<MTLCommandQueue> queue_;
    id<MTLRenderPipelineState> present_;
    id<MTLSamplerState> presentSampler_;
    id<MTLBuffer> upload_[kFramesInFlight];
    id<MTLCommandBuffer> lastCmd_[kFramesInFlight];
    UniformRing ring_;
    std::uint64_t curFrame_ = 0;
    bool started_ = false;
    Caps caps_;
    std::unordered_map<std::uint32_t, MBuffer> buffers_;
    std::unordered_map<std::uint32_t, MTexture> textures_;
    std::unordered_map<std::uint32_t, MSampler> samplers_;
    std::unordered_map<std::uint32_t, MShader> shaders_;
    std::unordered_map<std::uint32_t, MPipeline> pipelines_;
    std::unordered_map<std::uint32_t, MSwap> swaps_;
    std::unordered_map<std::uint32_t, id<MTLDepthStencilState>> depthStates_;
};

} // namespace

Caps QueryMetalCaps(void* mtlDevice) {
    Caps c;
    id<MTLDevice> dev = mtlDevice ? (__bridge id<MTLDevice>)mtlDevice : MTLCreateSystemDefaultDevice();
    if (!dev) return c;
    c.backend = Backend::Metal;
    c.deviceName = Str(dev.name);
    c.version = [dev supportsFamily:MTLGPUFamilyApple7] ? "Apple GPU family 7+" : "Apple GPU family < 7";
    c.vendor = "Apple";
    c.maxTextureSize = [dev supportsFamily:MTLGPUFamilyApple3] ? 16384 : 8192;   // Metal feature set tables
    c.floatRenderTargets = true;
    c.depthTextures = true;
    c.indexU32 = true;
    c.drawBaseVertex = true;
    c.instancing = false;   // per-instance streams and instance counts are not written for Metal yet (refused at the draw)
    c.needsBarriers = false;
    c.framesInFlight = kFramesInFlight;
    return c;
}

std::unique_ptr<Device> CreateMetalDevice(void* mtlDevice, void* metalLayer) {
    id<MTLDevice> dev = mtlDevice ? (__bridge id<MTLDevice>)mtlDevice : MTLCreateSystemDefaultDevice();
    if (!dev) return nullptr;
    CAMetalLayer* layer = metalLayer ? (__bridge CAMetalLayer*)metalLayer : nil;
    return std::unique_ptr<Device>(new MetalDevice(dev, layer));
}

} // namespace rhi
} // namespace okay
