#pragma once
// ---------------------------------------------------------------------------
// The part of the Vulkan API the RHI's Vulkan device uses (RHI/VulkanDevice.cpp), typed by us.
//
// Source: the public Vulkan specification (Khronos, "Vulkan 1.0 Core API" chapters and its API
// reference pages: the function names and parameter lists, the structure members and their order,
// the enumerant values and flag bits). These are interface facts: they must match the specification
// for a driver to understand the calls, the same way rule 24e lets okay-ms type the DirectX COM
// headers from Microsoft's documentation. No Khronos header (vulkan_core.h, vk_platform.h) was
// opened, copied or downloaded; only what the device uses is here, in our own layout and names
// where the specification leaves a choice (everything lives in okay::vk; enumerants are plain
// constants). Recorded in docs/status/THIRD_PARTY.md ("Vulkan API declarations").
//
// No link-time dependency: the Vulkan loader (libvulkan.so.1, vulkan-1.dll) is opened at run time
// (VulkanDevice.cpp, LoadVulkan) and every function comes from vkGetInstanceProcAddr /
// vkGetDeviceProcAddr. A machine without the loader, or without a driver, reports "no Vulkan".
//
// Handles: dispatchable ones (instance, physical device, device, queue, command buffer) are
// pointers; the others are 64-bit values on every platform (the specification's
// non-dispatchable handles: a pointer on 64-bit platforms, a uint64_t on 32-bit ones, the same
// 8 bytes either way).
// ---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>

#if defined(_WIN32) && !defined(_WIN64)
#define OKAY_VKAPI __stdcall   // the 32-bit Windows calling convention the specification names for its entry points
#else
#define OKAY_VKAPI
#endif

namespace okay {
namespace vk {

// ---- Basic types ----
using Bool32 = std::uint32_t;
using DeviceSize = std::uint64_t;
using Flags = std::uint32_t;
using Result = std::int32_t;
using Format = std::uint32_t;
using StructureType = std::uint32_t;
using ImageLayout = std::uint32_t;

struct Instance_T; struct PhysicalDevice_T; struct Device_T; struct Queue_T; struct CommandBuffer_T;
using Instance = Instance_T*;
using PhysicalDevice = PhysicalDevice_T*;
using Device = Device_T*;
using Queue = Queue_T*;
using CommandBuffer = CommandBuffer_T*;
using Handle64 = std::uint64_t;
using Buffer = Handle64; using Image = Handle64; using ImageView = Handle64; using DeviceMemory = Handle64;
using Fence = Handle64; using Semaphore = Handle64; using ShaderModule = Handle64; using Pipeline = Handle64;
using PipelineLayout = Handle64; using PipelineCache = Handle64; using Sampler = Handle64; using DescriptorSetLayout = Handle64;
using DescriptorPool = Handle64; using DescriptorSet = Handle64; using Framebuffer = Handle64; using RenderPass = Handle64;
using CommandPool = Handle64; using BufferView = Handle64;

constexpr std::uint32_t kApiVersion10 = 1u << 22;          // version 1.0.0 (major << 22 | minor << 12 | patch)
constexpr std::uint32_t kQueueFamilyIgnored = ~0u;
constexpr DeviceSize kWholeSize = ~0ull;

// ---- Results ----
constexpr Result kSuccess = 0, kNotReady = 1, kTimeout = 2, kIncomplete = 5;
constexpr Result kErrorOutOfPoolMemory = -1000069000, kErrorFragmentedPool = -12;
constexpr Result kErrorOutOfHostMemory = -1, kErrorOutOfDeviceMemory = -2, kErrorInitializationFailed = -3, kErrorDeviceLost = -4,
                 kErrorIncompatibleDriver = -9;

// ---- Structure types ----
enum : StructureType {   // dup-allow: Vulkan's numbers (interface facts), only shaped like another enum list
    kStApplicationInfo = 0, kStInstanceCreateInfo = 1, kStDeviceQueueCreateInfo = 2, kStDeviceCreateInfo = 3, kStSubmitInfo = 4,
    kStMemoryAllocateInfo = 5, kStMappedMemoryRange = 6, kStFenceCreateInfo = 8, kStBufferCreateInfo = 12, kStImageCreateInfo = 14,
    kStImageViewCreateInfo = 15, kStShaderModuleCreateInfo = 16, kStPipelineShaderStageCreateInfo = 18,
    kStPipelineVertexInputStateCreateInfo = 19, kStPipelineInputAssemblyStateCreateInfo = 20, kStPipelineViewportStateCreateInfo = 22,
    kStPipelineRasterizationStateCreateInfo = 23, kStPipelineMultisampleStateCreateInfo = 24, kStPipelineDepthStencilStateCreateInfo = 25,
    kStPipelineColorBlendStateCreateInfo = 26, kStPipelineDynamicStateCreateInfo = 27, kStGraphicsPipelineCreateInfo = 28,
    kStPipelineLayoutCreateInfo = 30, kStSamplerCreateInfo = 31, kStDescriptorSetLayoutCreateInfo = 32, kStDescriptorPoolCreateInfo = 33,
    kStDescriptorSetAllocateInfo = 34, kStWriteDescriptorSet = 35, kStFramebufferCreateInfo = 37, kStRenderPassCreateInfo = 38,
    kStCommandPoolCreateInfo = 39, kStCommandBufferAllocateInfo = 40, kStCommandBufferBeginInfo = 42, kStRenderPassBeginInfo = 43,
    kStBufferMemoryBarrier = 44, kStImageMemoryBarrier = 45, kStMemoryBarrier = 46
};

// ---- Formats ----
enum : Format {
    kFormatR8G8B8A8Unorm = 37, kFormatR16G16B16A16Sfloat = 97, kFormatR32Sfloat = 100, kFormatR32G32Sfloat = 103,
    kFormatR32G32B32Sfloat = 106, kFormatR32G32B32A32Sfloat = 109, kFormatD32Sfloat = 126, kFormatD24UnormS8Uint = 129
};
// Format features (VkFormatFeatureFlagBits).
constexpr Flags kFeatSampledImage = 0x1, kFeatColorAttachment = 0x80, kFeatColorAttachmentBlend = 0x100, kFeatDepthStencilAttachment = 0x200,
                kFeatSampledImageFilterLinear = 0x1000;

// ---- Image layouts ----
enum : ImageLayout {
    kLayoutUndefined = 0, kLayoutGeneral = 1, kLayoutColorAttachment = 2, kLayoutDepthStencilAttachment = 3,
    kLayoutShaderReadOnly = 5, kLayoutTransferSrc = 6, kLayoutTransferDst = 7
};

// ---- Flags and enumerants ----
constexpr Flags kQueueGraphics = 0x1;
constexpr Flags kMemDeviceLocal = 0x1, kMemHostVisible = 0x2, kMemHostCoherent = 0x4, kMemHostCached = 0x8;
constexpr Flags kBufTransferSrc = 0x1, kBufTransferDst = 0x2, kBufUniform = 0x10, kBufIndex = 0x40, kBufVertex = 0x80;
constexpr Flags kImgTransferSrc = 0x1, kImgTransferDst = 0x2, kImgSampled = 0x4, kImgColorAttachment = 0x10, kImgDepthStencilAttachment = 0x20;
constexpr Flags kAspectColor = 0x1, kAspectDepth = 0x2, kAspectStencil = 0x4;
constexpr std::uint32_t kSampleCount1 = 0x1;
constexpr std::uint32_t kImageType2D = 1, kImageViewType2D = 1, kTilingOptimal = 0, kSharingExclusive = 0, kSwizzleIdentity = 0;
constexpr Flags kStageVertex = 0x1, kStageFragment = 0x10;
constexpr std::uint32_t kInputRateVertex = 0, kInputRateInstance = 1;
constexpr std::uint32_t kTopologyTriangleList = 3;
constexpr std::uint32_t kPolygonFill = 0;
constexpr Flags kCullNone = 0, kCullFront = 0x1, kCullBack = 0x2;
constexpr std::uint32_t kFrontCounterClockwise = 0, kFrontClockwise = 1;
// Compare ops (NEVER 0, LESS 1, EQUAL 2, LESS_OR_EQUAL 3, GREATER 4, NOT_EQUAL 5, GREATER_OR_EQUAL 6, ALWAYS 7: the RHI's
// CompareOp order) and blend factors (ZERO 0, ONE 1, SRC_COLOR 2, ONE_MINUS_SRC_COLOR 3, DST_COLOR 4, ONE_MINUS_DST_COLOR 5,
// SRC_ALPHA 6, ONE_MINUS_SRC_ALPHA 7, DST_ALPHA 8, ONE_MINUS_DST_ALPHA 9: the RHI's BlendFactor order).
constexpr std::uint32_t kCompareNever = 0, kCompareAlways = 7;
constexpr std::uint32_t kBlendOpAdd = 0;
constexpr Flags kColorR = 0x1, kColorG = 0x2, kColorB = 0x4, kColorA = 0x8;
constexpr std::uint32_t kDynamicViewport = 0, kDynamicScissor = 1;
constexpr std::uint32_t kFilterNearest = 0, kFilterLinear = 1, kMipmapNearest = 0;
constexpr std::uint32_t kAddressRepeat = 0, kAddressClampToEdge = 2;
constexpr std::uint32_t kBorderTransparentBlack = 0;
constexpr std::uint32_t kDescCombinedImageSampler = 1, kDescUniformBuffer = 6;
constexpr std::uint32_t kLoadLoad = 0, kLoadClear = 1, kLoadDontCare = 2, kStoreStore = 0, kStoreDontCare = 1;
constexpr std::uint32_t kBindGraphics = 0;
constexpr Flags kPoolResetCommandBuffer = 0x2, kPoolTransient = 0x1;
constexpr std::uint32_t kLevelPrimary = 0;
constexpr Flags kUsageOneTimeSubmit = 0x1;
constexpr std::uint32_t kContentsInline = 0;
constexpr std::uint32_t kIndexU16 = 0, kIndexU32 = 1;
constexpr Flags kFenceSignaled = 0x1;
// Access flags (VkAccessFlagBits).
constexpr Flags kAccIndexRead = 0x2, kAccVertexRead = 0x4, kAccUniformRead = 0x8, kAccShaderRead = 0x20, kAccColorRead = 0x80,
                kAccColorWrite = 0x100, kAccDepthRead = 0x200, kAccDepthWrite = 0x400, kAccTransferRead = 0x800,
                kAccTransferWrite = 0x1000, kAccHostRead = 0x2000, kAccHostWrite = 0x4000;
// Pipeline stages (VkPipelineStageFlagBits).
constexpr Flags kPipeTop = 0x1, kPipeVertexInput = 0x4, kPipeVertexShader = 0x8, kPipeFragmentShader = 0x80, kPipeEarlyTests = 0x100,
                kPipeLateTests = 0x200, kPipeColorOutput = 0x400, kPipeTransfer = 0x1000, kPipeBottom = 0x2000, kPipeHost = 0x4000;
constexpr std::uint32_t kDeviceTypeIntegrated = 1, kDeviceTypeDiscrete = 2, kDeviceTypeVirtual = 3, kDeviceTypeCpu = 4;

// ---- Structures (members in the specification's order) ----
struct AllocationCallbacks;   // never used: every call passes null (the driver's own allocator)

struct ApplicationInfo {
    StructureType sType = kStApplicationInfo; const void* pNext = nullptr;
    const char* pApplicationName = nullptr; std::uint32_t applicationVersion = 0;
    const char* pEngineName = nullptr; std::uint32_t engineVersion = 0; std::uint32_t apiVersion = 0;
};
struct InstanceCreateInfo {
    StructureType sType = kStInstanceCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    const ApplicationInfo* pApplicationInfo = nullptr;
    std::uint32_t enabledLayerCount = 0; const char* const* ppEnabledLayerNames = nullptr;
    std::uint32_t enabledExtensionCount = 0; const char* const* ppEnabledExtensionNames = nullptr;
};
struct Extent2D { std::uint32_t width, height; };
struct Extent3D { std::uint32_t width, height, depth; };
struct Offset2D { std::int32_t x, y; };
struct Offset3D { std::int32_t x, y, z; };
struct Rect2D { Offset2D offset; Extent2D extent; };

struct PhysicalDeviceLimits {
    std::uint32_t maxImageDimension1D, maxImageDimension2D, maxImageDimension3D, maxImageDimensionCube, maxImageArrayLayers;
    std::uint32_t maxTexelBufferElements, maxUniformBufferRange, maxStorageBufferRange, maxPushConstantsSize;
    std::uint32_t maxMemoryAllocationCount, maxSamplerAllocationCount;
    DeviceSize bufferImageGranularity, sparseAddressSpaceSize;
    std::uint32_t maxBoundDescriptorSets, maxPerStageDescriptorSamplers, maxPerStageDescriptorUniformBuffers;
    std::uint32_t maxPerStageDescriptorStorageBuffers, maxPerStageDescriptorSampledImages, maxPerStageDescriptorStorageImages;
    std::uint32_t maxPerStageDescriptorInputAttachments, maxPerStageResources, maxDescriptorSetSamplers;
    std::uint32_t maxDescriptorSetUniformBuffers, maxDescriptorSetUniformBuffersDynamic, maxDescriptorSetStorageBuffers;
    std::uint32_t maxDescriptorSetStorageBuffersDynamic, maxDescriptorSetSampledImages, maxDescriptorSetStorageImages;
    std::uint32_t maxDescriptorSetInputAttachments, maxVertexInputAttributes, maxVertexInputBindings;
    std::uint32_t maxVertexInputAttributeOffset, maxVertexInputBindingStride, maxVertexOutputComponents;
    std::uint32_t maxTessellationGenerationLevel, maxTessellationPatchSize, maxTessellationControlPerVertexInputComponents;
    std::uint32_t maxTessellationControlPerVertexOutputComponents, maxTessellationControlPerPatchOutputComponents;
    std::uint32_t maxTessellationControlTotalOutputComponents, maxTessellationEvaluationInputComponents;
    std::uint32_t maxTessellationEvaluationOutputComponents, maxGeometryShaderInvocations, maxGeometryInputComponents;
    std::uint32_t maxGeometryOutputComponents, maxGeometryOutputVertices, maxGeometryTotalOutputComponents;
    std::uint32_t maxFragmentInputComponents, maxFragmentOutputAttachments, maxFragmentDualSrcAttachments;
    std::uint32_t maxFragmentCombinedOutputResources, maxComputeSharedMemorySize, maxComputeWorkGroupCount[3];
    std::uint32_t maxComputeWorkGroupInvocations, maxComputeWorkGroupSize[3];
    std::uint32_t subPixelPrecisionBits, subTexelPrecisionBits, mipmapPrecisionBits, maxDrawIndexedIndexValue, maxDrawIndirectCount;
    float maxSamplerLodBias, maxSamplerAnisotropy;
    std::uint32_t maxViewports, maxViewportDimensions[2];
    float viewportBoundsRange[2];
    std::uint32_t viewportSubPixelBits;
    std::size_t minMemoryMapAlignment;
    DeviceSize minTexelBufferOffsetAlignment, minUniformBufferOffsetAlignment, minStorageBufferOffsetAlignment;
    std::int32_t minTexelOffset; std::uint32_t maxTexelOffset; std::int32_t minTexelGatherOffset; std::uint32_t maxTexelGatherOffset;
    float minInterpolationOffset, maxInterpolationOffset;
    std::uint32_t subPixelInterpolationOffsetBits, maxFramebufferWidth, maxFramebufferHeight, maxFramebufferLayers;
    Flags framebufferColorSampleCounts, framebufferDepthSampleCounts, framebufferStencilSampleCounts, framebufferNoAttachmentsSampleCounts;
    std::uint32_t maxColorAttachments;
    Flags sampledImageColorSampleCounts, sampledImageIntegerSampleCounts, sampledImageDepthSampleCounts, sampledImageStencilSampleCounts;
    Flags storageImageSampleCounts;
    std::uint32_t maxSampleMaskWords;
    Bool32 timestampComputeAndGraphics;
    float timestampPeriod;
    std::uint32_t maxClipDistances, maxCullDistances, maxCombinedClipAndCullDistances, discreteQueuePriorities;
    float pointSizeRange[2], lineWidthRange[2], pointSizeGranularity, lineWidthGranularity;
    Bool32 strictLines, standardSampleLocations;
    DeviceSize optimalBufferCopyOffsetAlignment, optimalBufferCopyRowPitchAlignment, nonCoherentAtomSize;
};
struct PhysicalDeviceSparseProperties {
    Bool32 residencyStandard2DBlockShape, residencyStandard2DMultisampleBlockShape, residencyStandard3DBlockShape;
    Bool32 residencyAlignedMipSize, residencyNonResidentStrict;
};
struct PhysicalDeviceProperties {
    std::uint32_t apiVersion, driverVersion, vendorID, deviceID, deviceType;
    char deviceName[256];
    std::uint8_t pipelineCacheUUID[16];
    PhysicalDeviceLimits limits;
    PhysicalDeviceSparseProperties sparseProperties;
};
struct QueueFamilyProperties { Flags queueFlags; std::uint32_t queueCount; std::uint32_t timestampValidBits; Extent3D minImageTransferGranularity; };
struct MemoryType { Flags propertyFlags; std::uint32_t heapIndex; };
struct MemoryHeap { DeviceSize size; Flags flags; };
struct PhysicalDeviceMemoryProperties {
    std::uint32_t memoryTypeCount; MemoryType memoryTypes[32];
    std::uint32_t memoryHeapCount; MemoryHeap memoryHeaps[16];
};
struct FormatProperties { Flags linearTilingFeatures, optimalTilingFeatures, bufferFeatures; };

struct DeviceQueueCreateInfo {
    StructureType sType = kStDeviceQueueCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t queueFamilyIndex = 0; std::uint32_t queueCount = 0; const float* pQueuePriorities = nullptr;
};
struct DeviceCreateInfo {
    StructureType sType = kStDeviceCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t queueCreateInfoCount = 0; const DeviceQueueCreateInfo* pQueueCreateInfos = nullptr;
    std::uint32_t enabledLayerCount = 0; const char* const* ppEnabledLayerNames = nullptr;
    std::uint32_t enabledExtensionCount = 0; const char* const* ppEnabledExtensionNames = nullptr;
    const void* pEnabledFeatures = nullptr;   // VkPhysicalDeviceFeatures: none asked for
};
struct SubmitInfo {
    StructureType sType = kStSubmitInfo; const void* pNext = nullptr;
    std::uint32_t waitSemaphoreCount = 0; const Semaphore* pWaitSemaphores = nullptr; const Flags* pWaitDstStageMask = nullptr;
    std::uint32_t commandBufferCount = 0; const CommandBuffer* pCommandBuffers = nullptr;
    std::uint32_t signalSemaphoreCount = 0; const Semaphore* pSignalSemaphores = nullptr;
};
struct MemoryAllocateInfo { StructureType sType = kStMemoryAllocateInfo; const void* pNext = nullptr; DeviceSize allocationSize = 0; std::uint32_t memoryTypeIndex = 0; };
struct MappedMemoryRange { StructureType sType = kStMappedMemoryRange; const void* pNext = nullptr; DeviceMemory memory = 0; DeviceSize offset = 0; DeviceSize size = 0; };
struct MemoryRequirements { DeviceSize size; DeviceSize alignment; std::uint32_t memoryTypeBits; };
struct FenceCreateInfo { StructureType sType = kStFenceCreateInfo; const void* pNext = nullptr; Flags flags = 0; };
struct BufferCreateInfo {
    StructureType sType = kStBufferCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    DeviceSize size = 0; Flags usage = 0; std::uint32_t sharingMode = kSharingExclusive;
    std::uint32_t queueFamilyIndexCount = 0; const std::uint32_t* pQueueFamilyIndices = nullptr;
};
struct ImageCreateInfo {
    StructureType sType = kStImageCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t imageType = kImageType2D; Format format = 0; Extent3D extent{0, 0, 1};
    std::uint32_t mipLevels = 1; std::uint32_t arrayLayers = 1; std::uint32_t samples = kSampleCount1; std::uint32_t tiling = kTilingOptimal;
    Flags usage = 0; std::uint32_t sharingMode = kSharingExclusive;
    std::uint32_t queueFamilyIndexCount = 0; const std::uint32_t* pQueueFamilyIndices = nullptr; ImageLayout initialLayout = kLayoutUndefined;
};
struct ComponentMapping { std::uint32_t r = kSwizzleIdentity, g = kSwizzleIdentity, b = kSwizzleIdentity, a = kSwizzleIdentity; };
struct ImageSubresourceRange { Flags aspectMask = 0; std::uint32_t baseMipLevel = 0, levelCount = 1, baseArrayLayer = 0, layerCount = 1; };
struct ImageViewCreateInfo {
    StructureType sType = kStImageViewCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    Image image = 0; std::uint32_t viewType = kImageViewType2D; Format format = 0; ComponentMapping components; ImageSubresourceRange subresourceRange;
};
struct ShaderModuleCreateInfo {
    StructureType sType = kStShaderModuleCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::size_t codeSize = 0; const std::uint32_t* pCode = nullptr;   // codeSize in bytes
};
struct PipelineShaderStageCreateInfo {
    StructureType sType = kStPipelineShaderStageCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    Flags stage = 0; ShaderModule module = 0; const char* pName = "main"; const void* pSpecializationInfo = nullptr;
};
struct VertexInputBindingDescription { std::uint32_t binding, stride, inputRate; };
struct VertexInputAttributeDescription { std::uint32_t location, binding; Format format; std::uint32_t offset; };
struct PipelineVertexInputStateCreateInfo {
    StructureType sType = kStPipelineVertexInputStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t vertexBindingDescriptionCount = 0; const VertexInputBindingDescription* pVertexBindingDescriptions = nullptr;
    std::uint32_t vertexAttributeDescriptionCount = 0; const VertexInputAttributeDescription* pVertexAttributeDescriptions = nullptr;
};
struct PipelineInputAssemblyStateCreateInfo {
    StructureType sType = kStPipelineInputAssemblyStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t topology = kTopologyTriangleList; Bool32 primitiveRestartEnable = 0;
};
struct Viewport { float x, y, width, height, minDepth, maxDepth; };
struct PipelineViewportStateCreateInfo {
    StructureType sType = kStPipelineViewportStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t viewportCount = 1; const Viewport* pViewports = nullptr; std::uint32_t scissorCount = 1; const Rect2D* pScissors = nullptr;
};
struct PipelineRasterizationStateCreateInfo {
    StructureType sType = kStPipelineRasterizationStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    Bool32 depthClampEnable = 0; Bool32 rasterizerDiscardEnable = 0; std::uint32_t polygonMode = kPolygonFill; Flags cullMode = kCullNone;
    std::uint32_t frontFace = kFrontCounterClockwise; Bool32 depthBiasEnable = 0;
    float depthBiasConstantFactor = 0, depthBiasClamp = 0, depthBiasSlopeFactor = 0, lineWidth = 1.0f;
};
struct PipelineMultisampleStateCreateInfo {
    StructureType sType = kStPipelineMultisampleStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t rasterizationSamples = kSampleCount1; Bool32 sampleShadingEnable = 0; float minSampleShading = 0;
    const std::uint32_t* pSampleMask = nullptr; Bool32 alphaToCoverageEnable = 0; Bool32 alphaToOneEnable = 0;
};
struct StencilOpState { std::uint32_t failOp = 0, passOp = 0, depthFailOp = 0, compareOp = kCompareAlways, compareMask = 0, writeMask = 0, reference = 0; };
struct PipelineDepthStencilStateCreateInfo {
    StructureType sType = kStPipelineDepthStencilStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    Bool32 depthTestEnable = 0; Bool32 depthWriteEnable = 0; std::uint32_t depthCompareOp = kCompareAlways;
    Bool32 depthBoundsTestEnable = 0; Bool32 stencilTestEnable = 0; StencilOpState front, back;
    float minDepthBounds = 0.0f, maxDepthBounds = 1.0f;
};
struct PipelineColorBlendAttachmentState {
    Bool32 blendEnable = 0; std::uint32_t srcColorBlendFactor = 1, dstColorBlendFactor = 0, colorBlendOp = kBlendOpAdd;
    std::uint32_t srcAlphaBlendFactor = 1, dstAlphaBlendFactor = 0, alphaBlendOp = kBlendOpAdd; Flags colorWriteMask = 0xF;
};
struct PipelineColorBlendStateCreateInfo {
    StructureType sType = kStPipelineColorBlendStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    Bool32 logicOpEnable = 0; std::uint32_t logicOp = 0; std::uint32_t attachmentCount = 0;
    const PipelineColorBlendAttachmentState* pAttachments = nullptr; float blendConstants[4] = {0, 0, 0, 0};
};
struct PipelineDynamicStateCreateInfo {
    StructureType sType = kStPipelineDynamicStateCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t dynamicStateCount = 0; const std::uint32_t* pDynamicStates = nullptr;
};
struct GraphicsPipelineCreateInfo {
    StructureType sType = kStGraphicsPipelineCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t stageCount = 0; const PipelineShaderStageCreateInfo* pStages = nullptr;
    const PipelineVertexInputStateCreateInfo* pVertexInputState = nullptr;
    const PipelineInputAssemblyStateCreateInfo* pInputAssemblyState = nullptr;
    const void* pTessellationState = nullptr;
    const PipelineViewportStateCreateInfo* pViewportState = nullptr;
    const PipelineRasterizationStateCreateInfo* pRasterizationState = nullptr;
    const PipelineMultisampleStateCreateInfo* pMultisampleState = nullptr;
    const PipelineDepthStencilStateCreateInfo* pDepthStencilState = nullptr;
    const PipelineColorBlendStateCreateInfo* pColorBlendState = nullptr;
    const PipelineDynamicStateCreateInfo* pDynamicState = nullptr;
    PipelineLayout layout = 0; RenderPass renderPass = 0; std::uint32_t subpass = 0;
    Pipeline basePipelineHandle = 0; std::int32_t basePipelineIndex = -1;
};
struct PipelineLayoutCreateInfo {
    StructureType sType = kStPipelineLayoutCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t setLayoutCount = 0; const DescriptorSetLayout* pSetLayouts = nullptr;
    std::uint32_t pushConstantRangeCount = 0; const void* pPushConstantRanges = nullptr;
};
struct SamplerCreateInfo {
    StructureType sType = kStSamplerCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t magFilter = kFilterLinear, minFilter = kFilterLinear, mipmapMode = kMipmapNearest;
    std::uint32_t addressModeU = kAddressClampToEdge, addressModeV = kAddressClampToEdge, addressModeW = kAddressClampToEdge;
    float mipLodBias = 0; Bool32 anisotropyEnable = 0; float maxAnisotropy = 1.0f; Bool32 compareEnable = 0; std::uint32_t compareOp = kCompareNever;
    float minLod = 0, maxLod = 0; std::uint32_t borderColor = kBorderTransparentBlack; Bool32 unnormalizedCoordinates = 0;
};
struct DescriptorSetLayoutBinding {
    std::uint32_t binding = 0; std::uint32_t descriptorType = 0; std::uint32_t descriptorCount = 1; Flags stageFlags = 0;
    const Sampler* pImmutableSamplers = nullptr;
};
struct DescriptorSetLayoutCreateInfo {
    StructureType sType = kStDescriptorSetLayoutCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t bindingCount = 0; const DescriptorSetLayoutBinding* pBindings = nullptr;
};
struct DescriptorPoolSize { std::uint32_t type, descriptorCount; };
struct DescriptorPoolCreateInfo {
    StructureType sType = kStDescriptorPoolCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t maxSets = 0; std::uint32_t poolSizeCount = 0; const DescriptorPoolSize* pPoolSizes = nullptr;
};
struct DescriptorSetAllocateInfo {
    StructureType sType = kStDescriptorSetAllocateInfo; const void* pNext = nullptr;
    DescriptorPool descriptorPool = 0; std::uint32_t descriptorSetCount = 0; const DescriptorSetLayout* pSetLayouts = nullptr;
};
struct DescriptorImageInfo { Sampler sampler; ImageView imageView; ImageLayout imageLayout; };
struct DescriptorBufferInfo { Buffer buffer; DeviceSize offset; DeviceSize range; };
struct WriteDescriptorSet {
    StructureType sType = kStWriteDescriptorSet; const void* pNext = nullptr;
    DescriptorSet dstSet = 0; std::uint32_t dstBinding = 0; std::uint32_t dstArrayElement = 0; std::uint32_t descriptorCount = 0;
    std::uint32_t descriptorType = 0; const DescriptorImageInfo* pImageInfo = nullptr; const DescriptorBufferInfo* pBufferInfo = nullptr;
    const BufferView* pTexelBufferView = nullptr;
};
struct FramebufferCreateInfo {
    StructureType sType = kStFramebufferCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    RenderPass renderPass = 0; std::uint32_t attachmentCount = 0; const ImageView* pAttachments = nullptr;
    std::uint32_t width = 0, height = 0, layers = 1;
};
struct AttachmentDescription {
    Flags flags = 0; Format format = 0; std::uint32_t samples = kSampleCount1;
    std::uint32_t loadOp = kLoadLoad, storeOp = kStoreStore, stencilLoadOp = kLoadDontCare, stencilStoreOp = kStoreDontCare;
    ImageLayout initialLayout = kLayoutUndefined, finalLayout = kLayoutUndefined;
};
struct AttachmentReference { std::uint32_t attachment; ImageLayout layout; };
struct SubpassDescription {
    Flags flags = 0; std::uint32_t pipelineBindPoint = kBindGraphics;
    std::uint32_t inputAttachmentCount = 0; const AttachmentReference* pInputAttachments = nullptr;
    std::uint32_t colorAttachmentCount = 0; const AttachmentReference* pColorAttachments = nullptr;
    const AttachmentReference* pResolveAttachments = nullptr; const AttachmentReference* pDepthStencilAttachment = nullptr;
    std::uint32_t preserveAttachmentCount = 0; const std::uint32_t* pPreserveAttachments = nullptr;
};
struct RenderPassCreateInfo {
    StructureType sType = kStRenderPassCreateInfo; const void* pNext = nullptr; Flags flags = 0;
    std::uint32_t attachmentCount = 0; const AttachmentDescription* pAttachments = nullptr;
    std::uint32_t subpassCount = 0; const SubpassDescription* pSubpasses = nullptr;
    std::uint32_t dependencyCount = 0; const void* pDependencies = nullptr;
};
struct CommandPoolCreateInfo { StructureType sType = kStCommandPoolCreateInfo; const void* pNext = nullptr; Flags flags = 0; std::uint32_t queueFamilyIndex = 0; };
struct CommandBufferAllocateInfo {
    StructureType sType = kStCommandBufferAllocateInfo; const void* pNext = nullptr;
    CommandPool commandPool = 0; std::uint32_t level = kLevelPrimary; std::uint32_t commandBufferCount = 0;
};
struct CommandBufferBeginInfo { StructureType sType = kStCommandBufferBeginInfo; const void* pNext = nullptr; Flags flags = 0; const void* pInheritanceInfo = nullptr; };
union ClearColorValue { float float32[4]; std::int32_t int32[4]; std::uint32_t uint32[4]; };
struct ClearDepthStencilValue { float depth; std::uint32_t stencil; };
union ClearValue { ClearColorValue color; ClearDepthStencilValue depthStencil; };
struct RenderPassBeginInfo {
    StructureType sType = kStRenderPassBeginInfo; const void* pNext = nullptr;
    RenderPass renderPass = 0; Framebuffer framebuffer = 0; Rect2D renderArea{{0, 0}, {0, 0}};
    std::uint32_t clearValueCount = 0; const ClearValue* pClearValues = nullptr;
};
struct BufferCopy { DeviceSize srcOffset, dstOffset, size; };
struct ImageSubresourceLayers { Flags aspectMask; std::uint32_t mipLevel, baseArrayLayer, layerCount; };
struct BufferImageCopy {
    DeviceSize bufferOffset; std::uint32_t bufferRowLength, bufferImageHeight;
    ImageSubresourceLayers imageSubresource; Offset3D imageOffset; Extent3D imageExtent;
};
struct GlobalBarrier {   // VkMemoryBarrier (not named MemoryBarrier: a Windows header macro)
    StructureType sType = kStMemoryBarrier; const void* pNext = nullptr; Flags srcAccessMask = 0, dstAccessMask = 0; };
struct BufferMemoryBarrier {
    StructureType sType = kStBufferMemoryBarrier; const void* pNext = nullptr; Flags srcAccessMask = 0, dstAccessMask = 0;
    std::uint32_t srcQueueFamilyIndex = kQueueFamilyIgnored, dstQueueFamilyIndex = kQueueFamilyIgnored;
    Buffer buffer = 0; DeviceSize offset = 0; DeviceSize size = kWholeSize;
};
struct ImageMemoryBarrier {
    StructureType sType = kStImageMemoryBarrier; const void* pNext = nullptr; Flags srcAccessMask = 0, dstAccessMask = 0;
    ImageLayout oldLayout = kLayoutUndefined, newLayout = kLayoutUndefined;
    std::uint32_t srcQueueFamilyIndex = kQueueFamilyIgnored, dstQueueFamilyIndex = kQueueFamilyIgnored;
    Image image = 0; ImageSubresourceRange subresourceRange;
};

// Sizes the specification's layout gives on 64-bit platforms (checked so a mistyped member is caught at compile time).
static_assert(sizeof(void*) != 8 || sizeof(PhysicalDeviceLimits) == 504, "VkPhysicalDeviceLimits layout");
static_assert(sizeof(void*) != 8 || sizeof(PhysicalDeviceProperties) == 824, "VkPhysicalDeviceProperties layout");
static_assert(sizeof(PhysicalDeviceMemoryProperties) == 520, "VkPhysicalDeviceMemoryProperties layout");
static_assert(sizeof(QueueFamilyProperties) == 24, "VkQueueFamilyProperties layout");
static_assert(sizeof(void*) != 8 || sizeof(GraphicsPipelineCreateInfo) == 144, "VkGraphicsPipelineCreateInfo layout");
static_assert(sizeof(void*) != 8 || sizeof(ImageMemoryBarrier) == 72, "VkImageMemoryBarrier layout");
static_assert(sizeof(BufferImageCopy) == 56, "VkBufferImageCopy layout");

// ---- Entry points ----
using PFN_VoidFunction = void (OKAY_VKAPI*)();
using PFN_GetInstanceProcAddr = PFN_VoidFunction (OKAY_VKAPI*)(Instance, const char*);
using PFN_GetDeviceProcAddr = PFN_VoidFunction (OKAY_VKAPI*)(Device, const char*);

/// Every Vulkan function the device calls. The macro lists them once: name, return type, parameters.
#define OKAY_VK_INSTANCE_FUNCS(X) \
    X(DestroyInstance, void, (Instance, const AllocationCallbacks*)) \
    X(EnumeratePhysicalDevices, Result, (Instance, std::uint32_t*, PhysicalDevice*)) \
    X(GetPhysicalDeviceProperties, void, (PhysicalDevice, PhysicalDeviceProperties*)) \
    X(GetPhysicalDeviceQueueFamilyProperties, void, (PhysicalDevice, std::uint32_t*, QueueFamilyProperties*)) \
    X(GetPhysicalDeviceMemoryProperties, void, (PhysicalDevice, PhysicalDeviceMemoryProperties*)) \
    X(GetPhysicalDeviceFormatProperties, void, (PhysicalDevice, Format, FormatProperties*)) \
    X(CreateDevice, Result, (PhysicalDevice, const DeviceCreateInfo*, const AllocationCallbacks*, Device*)) \
    X(GetDeviceProcAddr, PFN_VoidFunction, (Device, const char*))

#define OKAY_VK_DEVICE_FUNCS(X) \
    X(DestroyDevice, void, (Device, const AllocationCallbacks*)) \
    X(GetDeviceQueue, void, (Device, std::uint32_t, std::uint32_t, Queue*)) \
    X(QueueSubmit, Result, (Queue, std::uint32_t, const SubmitInfo*, Fence)) \
    X(DeviceWaitIdle, Result, (Device)) \
    X(AllocateMemory, Result, (Device, const MemoryAllocateInfo*, const AllocationCallbacks*, DeviceMemory*)) \
    X(FreeMemory, void, (Device, DeviceMemory, const AllocationCallbacks*)) \
    X(MapMemory, Result, (Device, DeviceMemory, DeviceSize, DeviceSize, Flags, void**)) \
    X(UnmapMemory, void, (Device, DeviceMemory)) \
    X(InvalidateMappedMemoryRanges, Result, (Device, std::uint32_t, const MappedMemoryRange*)) \
    X(FlushMappedMemoryRanges, Result, (Device, std::uint32_t, const MappedMemoryRange*)) \
    X(BindBufferMemory, Result, (Device, Buffer, DeviceMemory, DeviceSize)) \
    X(BindImageMemory, Result, (Device, Image, DeviceMemory, DeviceSize)) \
    X(GetBufferMemoryRequirements, void, (Device, Buffer, MemoryRequirements*)) \
    X(GetImageMemoryRequirements, void, (Device, Image, MemoryRequirements*)) \
    X(CreateFence, Result, (Device, const FenceCreateInfo*, const AllocationCallbacks*, Fence*)) \
    X(DestroyFence, void, (Device, Fence, const AllocationCallbacks*)) \
    X(ResetFences, Result, (Device, std::uint32_t, const Fence*)) \
    X(GetFenceStatus, Result, (Device, Fence)) \
    X(WaitForFences, Result, (Device, std::uint32_t, const Fence*, Bool32, std::uint64_t)) \
    X(CreateBuffer, Result, (Device, const BufferCreateInfo*, const AllocationCallbacks*, Buffer*)) \
    X(DestroyBuffer, void, (Device, Buffer, const AllocationCallbacks*)) \
    X(CreateImage, Result, (Device, const ImageCreateInfo*, const AllocationCallbacks*, Image*)) \
    X(DestroyImage, void, (Device, Image, const AllocationCallbacks*)) \
    X(CreateImageView, Result, (Device, const ImageViewCreateInfo*, const AllocationCallbacks*, ImageView*)) \
    X(DestroyImageView, void, (Device, ImageView, const AllocationCallbacks*)) \
    X(CreateShaderModule, Result, (Device, const ShaderModuleCreateInfo*, const AllocationCallbacks*, ShaderModule*)) \
    X(DestroyShaderModule, void, (Device, ShaderModule, const AllocationCallbacks*)) \
    X(CreateGraphicsPipelines, Result, (Device, PipelineCache, std::uint32_t, const GraphicsPipelineCreateInfo*, const AllocationCallbacks*, Pipeline*)) \
    X(DestroyPipeline, void, (Device, Pipeline, const AllocationCallbacks*)) \
    X(CreatePipelineLayout, Result, (Device, const PipelineLayoutCreateInfo*, const AllocationCallbacks*, PipelineLayout*)) \
    X(DestroyPipelineLayout, void, (Device, PipelineLayout, const AllocationCallbacks*)) \
    X(CreateSampler, Result, (Device, const SamplerCreateInfo*, const AllocationCallbacks*, Sampler*)) \
    X(DestroySampler, void, (Device, Sampler, const AllocationCallbacks*)) \
    X(CreateDescriptorSetLayout, Result, (Device, const DescriptorSetLayoutCreateInfo*, const AllocationCallbacks*, DescriptorSetLayout*)) \
    X(DestroyDescriptorSetLayout, void, (Device, DescriptorSetLayout, const AllocationCallbacks*)) \
    X(CreateDescriptorPool, Result, (Device, const DescriptorPoolCreateInfo*, const AllocationCallbacks*, DescriptorPool*)) \
    X(DestroyDescriptorPool, void, (Device, DescriptorPool, const AllocationCallbacks*)) \
    X(ResetDescriptorPool, Result, (Device, DescriptorPool, Flags)) \
    X(AllocateDescriptorSets, Result, (Device, const DescriptorSetAllocateInfo*, DescriptorSet*)) \
    X(UpdateDescriptorSets, void, (Device, std::uint32_t, const WriteDescriptorSet*, std::uint32_t, const void*)) \
    X(CreateFramebuffer, Result, (Device, const FramebufferCreateInfo*, const AllocationCallbacks*, Framebuffer*)) \
    X(DestroyFramebuffer, void, (Device, Framebuffer, const AllocationCallbacks*)) \
    X(CreateRenderPass, Result, (Device, const RenderPassCreateInfo*, const AllocationCallbacks*, RenderPass*)) \
    X(DestroyRenderPass, void, (Device, RenderPass, const AllocationCallbacks*)) \
    X(CreateCommandPool, Result, (Device, const CommandPoolCreateInfo*, const AllocationCallbacks*, CommandPool*)) \
    X(DestroyCommandPool, void, (Device, CommandPool, const AllocationCallbacks*)) \
    X(ResetCommandPool, Result, (Device, CommandPool, Flags)) \
    X(AllocateCommandBuffers, Result, (Device, const CommandBufferAllocateInfo*, CommandBuffer*)) \
    X(BeginCommandBuffer, Result, (CommandBuffer, const CommandBufferBeginInfo*)) \
    X(EndCommandBuffer, Result, (CommandBuffer)) \
    X(CmdBindPipeline, void, (CommandBuffer, std::uint32_t, Pipeline)) \
    X(CmdSetViewport, void, (CommandBuffer, std::uint32_t, std::uint32_t, const Viewport*)) \
    X(CmdSetScissor, void, (CommandBuffer, std::uint32_t, std::uint32_t, const Rect2D*)) \
    X(CmdBindDescriptorSets, void, (CommandBuffer, std::uint32_t, PipelineLayout, std::uint32_t, std::uint32_t, const DescriptorSet*, std::uint32_t, const std::uint32_t*)) \
    X(CmdBindIndexBuffer, void, (CommandBuffer, Buffer, DeviceSize, std::uint32_t)) \
    X(CmdBindVertexBuffers, void, (CommandBuffer, std::uint32_t, std::uint32_t, const Buffer*, const DeviceSize*)) \
    X(CmdDraw, void, (CommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t)) \
    X(CmdDrawIndexed, void, (CommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t)) \
    X(CmdCopyBuffer, void, (CommandBuffer, Buffer, Buffer, std::uint32_t, const BufferCopy*)) \
    X(CmdCopyBufferToImage, void, (CommandBuffer, Buffer, Image, ImageLayout, std::uint32_t, const BufferImageCopy*)) \
    X(CmdCopyImageToBuffer, void, (CommandBuffer, Image, ImageLayout, Buffer, std::uint32_t, const BufferImageCopy*)) \
    X(CmdPipelineBarrier, void, (CommandBuffer, Flags, Flags, Flags, std::uint32_t, const GlobalBarrier*, std::uint32_t, const BufferMemoryBarrier*, std::uint32_t, const ImageMemoryBarrier*)) \
    X(CmdBeginRenderPass, void, (CommandBuffer, const RenderPassBeginInfo*, std::uint32_t)) \
    X(CmdEndRenderPass, void, (CommandBuffer))

/// The loaded entry points. Global ones come from the loader's vkGetInstanceProcAddr with a null instance, instance ones
/// with the instance, device ones from vkGetDeviceProcAddr (no loader dispatch per call).
struct Functions {
    PFN_GetInstanceProcAddr GetInstanceProcAddr = nullptr;
    Result (OKAY_VKAPI* CreateInstance)(const InstanceCreateInfo*, const AllocationCallbacks*, Instance*) = nullptr;
#define OKAY_VK_MEMBER(name, ret, params) ret (OKAY_VKAPI* name) params = nullptr;
    OKAY_VK_INSTANCE_FUNCS(OKAY_VK_MEMBER)
    OKAY_VK_DEVICE_FUNCS(OKAY_VK_MEMBER)
#undef OKAY_VK_MEMBER
};

} // namespace vk
} // namespace okay
