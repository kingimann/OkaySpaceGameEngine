#pragma once
// The Metal backend of the RHI (iOS). Declared here with no Apple header, so engine code and tests can name it on every
// platform; defined only in engine/src/Render/RHI/MetalDevice.mm, which is compiled only into the iOS app library
// (platform/ios/CMakeLists.txt: -DOKAY_BUILD_IOS=ON on an iOS toolchain). WRITTEN, NOT COMPILED: there is no Mac here, and
// nothing calls these on other platforms (do not call them outside platform/ios: they do not link there).
//
// How it maps the RHI (RHI.hpp) onto Metal: docs/platform/ios.md, "Metal". The Apple-free decisions are in
// engine/src/Render/RHI/MetalTables.hpp, tested on Linux (tests/test_rhi_metal_tables.cpp).
#include "okay/Render/RHI/RHI.hpp"

#include <memory>

namespace okay {
namespace rhi {

/// A Metal device. `mtlDevice` = an id<MTLDevice> (null: MTLCreateSystemDefaultDevice()), `metalLayer` = the view's
/// CAMetalLayer (null: no on-screen swap chain, off-screen textures only). Both as void* (bridged, not retained by the
/// caller's ARC). Null when Metal is not available.
std::unique_ptr<Device> CreateMetalDevice(void* mtlDevice, void* metalLayer);

/// The caps a Metal device reports (what CreateMetalDevice fills).
Caps QueryMetalCaps(void* mtlDevice);

} // namespace rhi
} // namespace okay
