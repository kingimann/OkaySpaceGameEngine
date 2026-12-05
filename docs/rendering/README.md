# rendering/: How things look

> **What this is:** the list of pages in `docs/rendering/`, one line each. How things look: renderers, lighting, terrain and water, particles, textures.
>
> **Status:** index, made 2026-11-20 when the docs were sorted into folders. Back to the [start page](../README.md).
>
> **Last checked:** 2026-12-05 (page list against the folder; `okay_renderer.md`, `benchmarks.md` and `renderer_inventory.md` added).

- [Lighting](lighting.md): Lights, shadows, the lighting upgrade record and the day / night cycle.
- [Our own texture library (`okay::tex`)](own_texture_library.md): Mipmaps, atlases, format conversion, block compression and a streaming planner, written by us.
- [OkayRenderer](okay_renderer.md): The one rendering system on our fork of bgfx: architecture, backend choice and fallback, isolation, shaders, the audit of what bgfx needs per platform and the plan by stage.
- [Particles, lines, and trails](particles.md): Particle systems, line renderers, and trail renderers are built on the CPU and drawn by the editor and the player on top of the 3D image.
- [Renderer benchmarks (okay-render-bench)](benchmarks.md): The same scenes, frames and camera path on any renderer by name: FPS, CPU and GPU frame times, memory, draw calls, shader builds, a picture per scene; the comparison script and the baseline numbers.
- [Renderer inventory](renderer_inventory.md): Every rendering backend and feature, with files, line counts, platforms, state and tests, and the OkayRenderer migration matrix.
- [RHI](rhi.md): Design record of the rendering hardware interface: the API, how each backend maps onto it, how OkayShader feeds it and the order features move onto it.
- [OkayShader: custom surface shaders](shaders.md): Our own surface-shader language (`.okayshader` files) and the Custom shader mode on the Mesh Renderer: how each renderer runs it, what was tested, what is not done.
- [Rendering](rendering.md): How a frame is drawn: post-processing, sky, fog, weather, and the honest status of each renderer (software, OpenGL, Direct3D 11, Direct3D 12).
- [Texture system](textures.md): One shared texture asset per picture for every renderer: handles, hot reload, per-texture settings, our own mip chains, memory count and budget.
- [Terrain and water](terrain_water.md): Heightmap and voxel terrain, water surfaces, floating things and the boat, the terrain audit and the voxel digging speed work.
