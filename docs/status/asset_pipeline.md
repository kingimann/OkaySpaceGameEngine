# Asset pipeline: where we stand and what comes first

Internal record. Owner's request of 2026-12-14: Unity's asset workflows as the functional reference, in twelve areas
(listed in order below). This page is the one tracker for it; `docs/status/unity_parity.md` rows AS-1..AS-75, RN-*, MT-*
and BL-* stay the detail for single settings, and rows here name them instead of copying them.

How this was made (2026-12-14): by reading code, tests, `unity_parity.md`, `UNFINISHED.md`, the feature map (1.11, 1.12,
1.20, 3.6), `THIRD_PARTY.md` and `docs/content/model_readers.md`. **Nothing was built or run.** A status here is what the
code and its tests say; "tested" means a test exists that reads that kind of file, not that it was run today.

Statuses: **Done** (works, in the editor where it applies, saves and loads, a test checks the real result), **Partial**,
**Missing**, **Broken**. Our code = written by us (rule 19a). Every file reader below is our own code: Assimp and ufbx are
deleted (`THIRD_PARTY.md:52-53`); bimg's decoders are not compiled (`third_party/bgfx/README.okay.md:39-42`).

## The short version

- We already have the bones of Unity's pipeline: an asset database with GUIDs in `.okaymeta` files, move tracking,
  a dependency graph, versioned import settings, Apply/Revert, a background first index, an OS file watch (Linux and
  Windows), thumbnails, a build that ships only what scenes use, and about 50 model readers, 10 image readers and 4
  audio decoders, all our own.
- What is missing is the middle: **there is no import step**. Every model, sound and picture is parsed from the
  source file each time it is loaded, in the editor and in the built game (AS-17, BL-23). The only generated artifact
  is the block-compressed texture copy, kept in a `.okaycache/` folder *inside the source folder*
  (`engine/src/Render/GpuTexture.cpp:83-87`). So there is no import cache, no import queue, no import progress or
  cancel, no importer version, and no cooked build data.
- The file-type list exists five times (rule 19c): `engine/src/Core/ImportSettings.cpp:19-43`,
  `editor/ProjectBrowser.cpp:188-198`, `editor/AssetManagerWindow.cpp:26-35`, `engine/src/Render/ModelImport.cpp:93`
  and `BuildPipeline::KindOf`. The asset database's own table knows only 5 of our ~50 model formats (no `stl`, `ply`,
  `blend`, `3ds`...), and no `webp`, `svg`, `csv`, `xml` or `.okay` (OkayScript). Those files are type "Other": no
  import settings, no model thumbnail, not counted as models.
- First work (foundation plan at the end): one importer registry, an import key, an import cache outside the source
  folders, an importer interface, importer-reported dependencies, a background import queue with progress and cancel,
  watch-driven reimport, and automation commands. Formats come after.

## 1. Asset pipeline core

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| AP-1 | Automatic discovery | `AssetDatabase::Scan` (`engine/include/okay/Core/AssetDatabase.hpp:198`); editor indexes on a worker thread (`editor/ProjectBrowser.cpp:571-617`) | Done | Only types in the extension table get a kind (see AP-17) |
| AP-2 | Persistent unique IDs | `Guid`, `.okaymeta` (`AssetDatabase.hpp:25-37,191`); tests `asset_guid_stable`, `asset_database` | Partial | The editor scans with `createMetas=false` (`editor/ProjectBrowser.cpp:517-518`): an asset with no settings or tags has a path-derived ID only, which changes when moved outside the editor (AS-1, AS-3) |
| AP-3 | Asset database | `AssetDatabase` (1543 + 705 + 134 lines), search, labels, counts | Done | Not thread-safe (`AssetDatabase.hpp:11`); the background index copies a whole database (`TakeIndexFrom`) |
| AP-4 | Dependency tracking | `AssetDatabaseDeps.cpp:338-345` extractors (scenes, prefabs, `.okaymat`, text assets, glTF text, OBJ/MTL/DAE/ASCII FBX); `DependenciesOf`, `UsedBy`, `BuildClosure` | Partial | No edges from binary models (FBX, GLB, `.blend`) (AS-7); `.okaymat` extractor reads only `texture` (`AssetDatabaseDeps.cpp:261`); scenes store paths, not GUIDs (AS-4) |
| AP-5 | Background importing | Only the first index runs on a worker | Missing | Models are imported on the main thread every time they are placed (`editor/ProjectPanel.cpp:2128`, `editor/main.cpp:1354,7465,9709`) |
| AP-6 | Auto reimport on source change | `ReimportEvent` (`AssetDatabase.hpp:63-69`), `Browser::TakeChangedFiles` (`editor/ProjectBrowser.cpp:988-1002`) | Partial | Pictures reload in place; a changed model is not reloaded into the open scene; audio reload unchecked (AS-16) |
| AP-7 | Incremental importing | Scan rehashes only changed files; settings fingerprint (`ImportSettings::Fingerprint`) | Partial | Nothing to make incremental yet: no import artifacts except the texture DDS copy |
| AP-8 | Import cache | `gputex::CompressedCachePath` (`GpuTexture.cpp:83`): `<folder>/.okaycache/<file>.dds`; thumbnails `.okay/thumbs` | Partial | Only textures; lives inside the source folder; key has no encoder version and hashes the whole meta, so a new tag rebuilds it (`GpuTexture.cpp:110-117`); no cache for models or audio (AS-17) |
| AP-9 | File change monitoring | `StartWatch`/`PollWatch` (`AssetDatabase.cpp:1386-1397`, inotify, ReadDirectoryChangesW); used by `ProjectBrowser.cpp:620-631`; test `dir_watch` | Partial | macOS and web build without a watch (`AssetDatabase.cpp:20`); rescans after a heard change run on the main thread (`DoScan`, `ProjectBrowser.cpp:542`); feature map 1.12 "Open" still says there is no OS watcher (stale) |
| AP-10 | Missing reference detection | `FindMissing`, `FindStaleReferences`, Broken References list (AS-5) | Done | - |
| AP-11 | Missing reference repair | `FixStaleReferences` (`AssetDatabaseDeps.cpp:639`) for moved files | Partial | No "point this missing reference at that file" remap; Fix rewrites source model files (`.obj`, `.mtl`, `.dae`, ASCII `.fbx`, `.gltf`) in place (see Conflicts C-4) |
| AP-12 | Previews and thumbnails | `Core/ThumbnailCache` with generators registered by the editor (`ProjectBrowser.cpp:1069-1076`) | Partial | Main thread only, one size, no font or data tiles, no Inspector preview with play/orbit/scrub (AS-12, AS-13) |
| AP-13 | Import progress and cancel | Automation jobs have progress and cancel (`docs/engine/automation.md:67-79`, `Core/Jobs.hpp:31`); `AssetManager::Progress` for loads | Missing | No import queue, so nothing to show or cancel |
| AP-14 | Presets | Fixed built-in presets only | Missing | `.okaypreset` and per-folder defaults (AS-64) |
| AP-15 | Versioned metadata | `ImportSettings::CurrentVersion`, `Migrate`, `fromNewerVersion` (`ImportSettings.hpp:83-123`); unknown meta lines kept | Done | The version is the settings layout, not the importer code: add an importer version for the cache key (foundation step 2) |
| AP-16 | Source separate from generated | Sources under `Assets/`; thumbnails under `.okay/` | Partial | Generated files written next to sources: `.okaycache/` (AP-8), embedded model images extracted beside the model (`Render/Gltf.hpp:11-14`, AS-48), the DDS tool's `.dds` (`OkayUIEditorPanels.cpp` "Writes a .dds next to the picture") |
| AP-17 | One format table | Five copies (see "The short version") | Broken | One importer registry; delete the copies (foundation step 1) |

## 2. Models

### Formats

| ID | Format | Reader (all our code) | Tested with real files | Malformed-input tests | Missing in it |
|---|---|---|---|---|---|
| MF-1 | FBX 6.x-7.x, binary and ASCII | `okay::fbx` (`engine/src/Render/FbxReader.cpp`, `FbxScene.cpp`, `FbxSceneClips.cpp`) | `tests/assets/fbx/*.fbx`, corpus (`fbx_corpus_expected.txt`); `fbx_reader`, `fbx_exact*` | `fbx_hostile`, `fbx_import_limits` | FBX 5 and older refused; one UV set used (engine `Mesh` has one); tangents, smoothing groups ignored; no bump, specular, opacity, metal/rough/emission textures; cameras, lights, NURBS ignored; first skin deformer only; in-between blend shapes not blended (`docs/content/model_readers.md:847-860`) |
| MF-2 | OBJ + MTL | `MeshObj.cpp`, `ReadObjBuffer` (`ModelReaders.cpp:139`), `ParseMtl` (`ModelReaders.cpp:101-133`) | `tests/data/models/cube.obj` + `cube.mtl`, `plain.obj`; `obj_texture_roots` | `model_readers_fuzz`, `loaders_robust` | MTL texture paths ARE read (`map_Kd`, `map_bump`/`bump`/`norm`, `map_Ks`, `map_Ns`); not read: `d`/`Tr` opacity, `map_d`, `map_Ke`, `map_Pr`, `map_Pm`, `Ka`, texture options `-s -o` are skipped not applied (`ModelReaders.cpp:72-98`); one UV channel |
| MF-3 | glTF 2.0 / GLB (and `.vrm`) | `Render/Gltf.hpp` (713 lines), scene path `ModelImport.cpp:1706-1800` | Synthetic files and generated rigs (`tests/assets/rigs/*.glb`, `tools/make_test_rigs.py`); `gltf_import`, `gltf_pbr_maps`, `gltf_cubicspline` | `loaders_robust` | Draco and meshopt refused with a message (`ModelImport.cpp:1762-1768`); only `TEXCOORD_0` (`Gltf.hpp:352`), no `COLOR_0`, no `TANGENT`; no `KHR_texture_transform`, `KHR_lights_punctual`, `KHR_texture_basisu`, `KHR_materials_variants`, cameras; few real exporter files in tests |
| MF-4 | glTF 1.0 | `Gltf1Reader.cpp` | `examples/own_readers/box_v1.*`; `own_gltf1_samples` | `gltf1_hostile` | Off by default (`OKAY_OWN_GLTF1`, `ModelImport.cpp:1757`) |
| MF-5 | STL ascii + binary | `ReadStlBuffer` (`ModelReaders.cpp:379`) | `cube_ascii.stl`, `cube_binary.stl`, `two_solids.stl` | `model_readers_fuzz` | Colour attributes not read; STL has no unit (unit guess `ModelImport.cpp:370-404`, unverified for STL); not an `AssetType::Model` (AP-17) |
| MF-6 | PLY ascii, binary LE/BE | `ReadPlyBuffer` (`ModelReaders.cpp:542`) | `cube_ascii.ply`, `cube_le.ply`, `cube_be.ply`, `tetra_plain.ply` | `model_readers_fuzz` | Vertex colours (`red/green/blue`) not read (`ModelReaders.cpp:633-639`); `TextureFile` comment, tristrips, edges not read; not an `AssetType::Model` |
| MF-7 | Blender `.blend` 2.4x-4.x | `BlendReader.cpp`, `BlendReaderBuild.cpp`, `BlendModifiers` (DNA-driven) | `tests/data/models/blend_*.blend`; `blend_reader`, `blend_modifiers` | `blend_hostile` | **On by default** (`CMakeLists.txt:62` `OKAY_OWN_BLEND ON`), so AS-73 "`.blend` is not read" is stale. Only Mirror and Subdivision modifiers applied; animation checked on a synthetic file only (`model_readers.md:560`); Blender 5.x unseen; not an `AssetType::Model` |
| MF-8 | USD / USDA / USDC / USDZ | none (`grep usd` finds nothing) | - | - | Missing entirely; see "Hard formats" |
| MF-9 | ~40 more (DAE, 3DS, 3MF, AMF, X3D, DXF, LWO, MD2/3/5, MS3D, B3D, X, AC, IQM, PMX, OGEX, BVH, BSP...) | `ModelImport.cpp:750-799` slot table, one file each in `engine/src/Render/` | `tests/data/models/`, `examples/own_readers/`, `model_corpus` | `model_readers_fuzz`, `batchd_hostile` | Per-format gaps listed in `docs/content/model_readers.md`; only DAE is an `AssetType::Model` |

### Model features

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| MD-1 | Scale and unit conversion | `ModelImportSettings::scale`, unit guess `ModelImport.cpp:370-404` | Done | Show the file's unit (AS-36) |
| MD-2 | Axis conversion | Each reader turns Z-up to Y-up (AS-37) | Done | - |
| MD-3 | Normals | `normals` Import/Calculate/Flat, `smoothingAngle` (`ModelImport.cpp:2134`) | Done | - |
| MD-4 | Tangents | None stored in `Mesh` (`Render/Mesh.hpp:41-89`) | Missing | `tangents` option and a tangent stream (AS-44) |
| MD-5 | UV channels | One channel (`Mesh::uvs`) | Partial | Second channel for lightmaps (AS-46); readers already parse more sets (FBX) |
| MD-6 | Mesh optimisation and compression | Not in import settings | Missing | Weld, vertex-cache order, quantise, 16-bit indices (AS-40, AS-42) |
| MD-7 | Material extraction | Materials per part; embedded images written beside the model | Partial | Extract to `.okaymat` and remap table in the meta (AS-48); see AP-16 |
| MD-8 | Texture assignment | `Render/TexturePath.hpp` (safe path search, #753) | Partial | Packed PBR maps for FBX (AS-49); OBJ opacity maps (MF-2) |
| MD-9 | Skeleton, bone hierarchy, skin weights | FBX, glTF, DAE, Blender, SMD, MD5, MS3D, IQM readers; `model_import_rig` | Done | Rig type and bone map not stored in the meta (AS-50) |
| MD-10 | Animation clips | Takes become clips; Split window `editor/AnimationTab.cpp:314` | Partial | Clip ranges not stored in the meta, lost on reimport (AS-53) |
| MD-11 | Blend shapes | `Components/BlendShapes`, glTF `weights` (`ModelImport.cpp:289,2024`), `blend_shapes` test | Partial | Always on; FBX in-betweens (MF-1); no normals option (AS-45) |
| MD-12 | LOD generation | `generateLods`, `lodMinTriangles` (`Core/ImportSidecar.hpp:106-123`, `ModelImport.cpp:2166`) | Partial | Not in the Import Settings panel; `_LODn` names not grouped (AS-47) |
| MD-13 | Collision generation | `model.collision` (`editor/AutomationModelGameReady.cpp:109`) | Partial | Not an import setting (no "generate colliders" box per model) |
| MD-14 | Import settings | `DrawImportSettings` (`okayui/screens/OkayUIEditorPanels.cpp:902-995`): scale, normals, smoothing, animations | Partial | Only 4 model settings; formats outside the 5-entry table get none |
| MD-15 | Cameras and lights in files | Become empty nodes (`ModelImport.cpp:1130`) | Missing | AS-38 |
| MD-16 | Import report | `ModelReport`, `DescribeModelImportProblem` (AS-74) | Done | - |

## 3. Textures

### Formats

| ID | Format | Reader (our code) | Real-file tests | Malformed tests | Missing in it |
|---|---|---|---|---|---|
| TF-1 | PNG | `ImageDecode.cpp:88` | `tests/data/images/png_*` (~90 files, every colour type, Adam7, filters); `image_decoder` | `image_decoder` | 16-bit reduced to 8 (`ImageDecode.hpp:6`): a 16-bit heightmap or normal map loses precision; gamma/ICC ignored |
| TF-2 | JPEG | `ImageDecodeJpeg.cpp` | `jpg_*` (~60 files: baseline, progressive, restart, Adobe) | yes (12-bit, arithmetic, CMYK rejection files) | CMYK/YCCK, arithmetic, 12-bit refused; EXIF orientation not applied (not found) |
| TF-3 | TGA | `ImageDecode.cpp:444` | `tga_*` (raw, RLE, palette, origins) | `image_decoder` | - |
| TF-4 | BMP | `ImageDecode.cpp:278` | `bmp_*` | `bmp_rle8_reject.bmp` | RLE and embedded JPEG/PNG refused |
| TF-5 | TIFF | none | - | - | Missing |
| TF-6 | DDS | `Texture/Dds.cpp` (BC1-5 read/write, BC6H/BC7 passed through) | `tex_dds_load`, `gl_dds_upload` | `tex_dds_load` | No CPU decode of BC6H/BC7: needs the BPTC tables, which wait on the owner (`Texture/Dds.hpp:9-11`); no volumes or arrays |
| TF-7 | HDR (Radiance) | `ImageDecode.cpp:528` | `hdr_*.hdr` (3 files) | `image_decoder` | Tone-mapped to 8-bit (`ImageDecode.hpp:13`): no float output, so no real HDR sky or light probe from a `.hdr` file |
| TF-8 | EXR | none | - | - | Missing; see "Hard formats" |
| TF-9 | KTX / KTX2 | none (bimg's `image.cpp` can parse KTX but only the renderer backend may include it, rule 19h) | - | - | Missing |
| TF-10 | Also read: GIF, PSD (flattened), WebP, SVG, PNM | `ImageDecode*.cpp` | `gif_*`, `psd_*`, `image_webp`, `image_svg` | yes | WebP and SVG are not `AssetType::Texture` (AP-17); PNM off by default |

### Texture features

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| TX-1 | Compression | Our BC1-BC5 encoder (`Texture/Bc.hpp`), `compress` setting, cached DDS | Partial | No BC6H/BC7/ASTC/ETC2 encoders; no quality slider (AS-29) |
| TX-2 | Mipmaps | `Texture/Mip` (box, Kaiser, Lanczos, coverage keeping) | Partial | Coverage and mip bias not in the panel (AS-23) |
| TX-3 | Normal maps | "Kind: Normal map" in the panel; `TextureSettings::normalMap` | Partial | No "create from greyscale"; 16-bit PNG source loses precision (TF-1) |
| TX-4 | Colour space | `sRGB` (AS-19) | Done | - |
| TX-5 | Transparency | "Cut-out" kind keeps coverage | Partial | Alpha source and edge bleed (AS-20) |
| TX-6 | Sprite slicing | Grid cut dialog (`editor/main.cpp:7348`) | Partial | Slice window, 9-slice, sprite settings in the meta (AS-31, AS-32) |
| TX-7 | Atlases | `Texture/Atlas.hpp` packer | Partial | No atlas asset packed at build (AS-33) |
| TX-8 | Per-platform optimisation | Not found | Missing | Per-platform blocks in `.okaymeta`, mobile encoders (AS-30) |
| TX-9 | Resolution overrides | `maxSize` (AS-27) | Partial | Per platform (TX-8) |
| TX-10 | Shapes: cube, array, 3D | DDS cube read; no import option | Missing | AS-34 |

## 4. Materials and shaders

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| MS-1 | Material import from models | Materials made per part by every reader | Partial | Not written as `.okaymat` assets (AS-48) |
| MS-2 | PBR conversion | glTF PBR and `KHR_materials_*` read (`Gltf.hpp:529-640`); MTL `Pr`/`Pm`; FBX colours | Partial | FBX Phong to PBR and its PBR textures (MF-1, AS-49) |
| MS-3 | Automatic texture mapping | `TexturePath` search; MTL maps; Blender image nodes | Partial | No name-based guessing (`_normal`, `_rough`) when a file names no textures (not found) |
| MS-4 | Material asset format | `Render/Material.hpp`: one `texture`, colour, emissive, specular, shader keys | Partial | `.okaymat` holds one texture; normal and other maps live on `MeshRenderer` (`Components/MeshRenderer.hpp:133`), so a material asset is not the whole material |
| MS-5 | Shader compilation | `OkayRenderer/ShaderCompile.cpp`, `.okayshader`, `docs/rendering/okay_renderer_shaders.md` | Partial | Direct3D, Vulkan, Metal unverified on real machines (`okay_renderer.md:731`) |
| MS-6 | Shader caching | `OkayRenderer/ShaderCache.cpp` (`.okrs` files, hashed, hot reload) | Done | - |
| MS-7 | Variants | Fixed `SKINNED`, `INSTANCED`, `CLUSTERED`; custom surfaces spliced into `lit` | Partial | No user keywords or variant stripping at build |
| MS-8 | Dependency tracking | `.okaymat` -> its one texture (`AssetDatabaseDeps.cpp:255-265`) | Partial | Shader and other maps not tracked |
| MS-9 | Material previews | Material thumbnails (AS-12) | Partial | No interactive preview sphere |
| MS-10 | Missing shader handling | Not found (no error shader by grep) | Missing | A visible "missing shader" material and a Problems entry |

## 5. Animation

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| AN-1 | Skeleton validation | Humanoid detection (`Animation/HumanoidBones.hpp`) | Partial | No bone map editor with checks (AS-50) |
| AN-2 | Humanoid bone mapping | `HumanoidBones.hpp`; "Apply to Humanoid Retarget" (`OkayUIEditorPanels.cpp:2222`) | Partial | Map not stored in the meta |
| AN-3 | Extraction | Clips from takes; Split window | Partial | AS-53 |
| AN-4 | Retargeting | `Components/HumanoidRetarget.hpp` | Partial | Generic (non-humanoid) retarget not found |
| AN-5 | Root motion | `ClipGraph` state `rootMotion` (`Animation/ClipGraph.hpp:150,175`) | Partial | Per-clip bake options at import (AS-54) |
| AN-6 | Compression | Not found | Missing | Keyframe reduction with error limits (AS-56) |
| AN-7 | Masks | Layer masks in `AnimStateMachine.hpp:177,766`; `Character` bone masks (`Character.hpp:602`) | Partial | No mask asset at import (AS-57) |
| AN-8 | Blend shape animation | `weights.<n>` tracks (`AnimationClip.hpp:197-218`) | Done | FBX in-betweens (MF-1) |
| AN-9 | Events | `AnimationClip::events` | Partial | Not kept in the meta across reimport (AS-55) |
| AN-10 | Previews | Animation tab scrub | Partial | No Inspector preview (AS-13) |

## 6. Audio

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| AF-1 | WAV | `Audio/WavDecoder.cpp` (PCM 8-32, float, A-law, mu-law, MS and IMA ADPCM) | Done | Tests `own_wav`, `wav`, `wav_playback` |
| AF-2 | MP3 | `Audio/Mp3Decoder.cpp` (MPEG-1/2/2.5 Layer III, LAME gapless) | Partial | Free-format bitrate and Layers I/II refused (`Mp3Decoder.cpp:242-245`); real files `tests/data/audio/mp3/` (20) |
| AF-3 | OGG Vorbis | `Audio/VorbisDecoder.cpp` | Done | 30 real files; 46 malformed checks. Ogg Opus not read |
| AF-4 | FLAC | `Audio/FlacDecoder.cpp` | Partial | Native FLAC only, not FLAC in Ogg; tests `flac_import`, `flac_hostile` |
| AU-1 | Compression | `quality` stored, not applied (`ImportSettings.hpp:72`) | Missing | No encoder of our own (AS-61) |
| AU-2 | Streaming | `loadMode` Stream, `AudioStream` | Partial | No "compressed in memory" mode (AS-58) |
| AU-3 | Sample rate conversion | `AudioClip::Resampled` linear (`AudioClip.hpp:101`) | Partial | Linear only; no per-asset override (AS-61) |
| AU-4 | Spatial settings | `SpatialFx`, AudioSource | Done | Per-component, not per asset (Unity is the same) |
| AU-5 | Per-platform encoding | Not found | Missing | Needs AU-1 first |

## 7. Other importers

| ID | Kind | Existing code | Status | Gap |
|---|---|---|---|---|
| OI-1 | Fonts TTF/OTF/TTC | `Graphics/TtfRaster.hpp:7-18` (glyf and CFF outlines), `TtfFont.cpp` | Partial | No import settings (AS-63); no hinting, GPOS/GSUB, variable fonts; WOFF2 only in the browser path |
| OI-2 | SVG | `ImageDecodeSvg.cpp` | Partial | Not an asset type; text, images, filters, masks, patterns not drawn (`ImageDecode.hpp:17-18`) |
| OI-3 | JSON | `Core/Json.hpp` (shared, RFC 8259) | Partial | `.json` is `Data` but has no importer that turns it into typed data |
| OI-4 | CSV | Only inside localisation (`Core/LocTable.hpp`, RFC 4180) | Missing | `.csv` is "Other"; no table importer |
| OI-5 | XML | Two parsers: `Render/XmlLite.hpp` (X3D, AMF, SVG...) and a private `ParseXml` in `ColladaReader.cpp:177` | Partial | Not an asset type; the second parser is a duplicate to fold (rule 19c) |
| OI-6 | Video | None (bgfx's `h264.h` is compiled but unused) | Missing | See "Hard formats" |
| OI-7 | Terrain heightmaps | `Terrain::ImportHeightmap` PNG only (`Components/Terrain.hpp:194`) | Partial | 8-bit only (TF-1); no RAW 16-bit or EXR |
| OI-8 | Tilemaps | Tilemap component; no file importer (no Tiled `.tmx`/`.tmj`, no LDtk) | Missing | - |
| OI-9 | Localisation files | `.okayloc`, CSV, JSON (`LocTable.hpp:5-10`), test `localization` | Partial | No PO or XLIFF |
| OI-10 | Custom data | `Core/DataAsset`, `RegisterLoader<T>` | Partial | See area 10 |

## 8. Rendering pipeline (OkayRenderer on bgfx)

Detail lives in `docs/rendering/okay_renderer.md` and parity rows RN-1..RN-54. Only the summary is here.

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| RP-1 | Modular architecture | `okr::Device` / `SceneRenderer` / bgfx backend (`okay_renderer.md:38-62`) | Partial | Old renderers still present until the finish line (`okay_renderer.md:3508`) |
| RP-2 | Configurable passes | Fixed numbered views in `SceneRenderer` | Missing | RN-43: a project "render step" hook |
| RP-3 | Forward | Clustered forward (`okay_renderer.md:717-731`) | Done | Real-GPU backends other than GL unverified |
| RP-4 | Deferred | No G-buffer path found | Missing | Decide if needed; clustered forward covers many lights |
| RP-5 | Shadows | Cascades, local light tiles, cache, contact shadows | Done | (doc sections Stage 3, Shadows) |
| RP-6 | Lighting | PBR, probes, sky, GI options | Done | LT-* rows hold the rest |
| RP-7 | Post-processing | `PostPasses.cpp`, `ScreenEffects.cpp` | Partial | Per-camera on/off and volume masks (RN-17) |
| RP-8 | Render targets | Device targets; render textures | Partial | RN-14 unverified, RN-15 missing |
| RP-9 | GPU resource management | Texture budgets, mesh upload stats | Partial | - |
| RP-10 | Custom extensions | `okr_*` C interface; custom surfaces | Partial | RN-43, RN-44 |
| RP-11 | Platform profiles | Settings spread over three places | Partial | RN-3, RN-5 |

## 9. Build and export

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| BX-1 | Asset cooking | Only `gputex::ShipCompressedCopy` (`editor/BuildGame.cpp:385`) | Partial | Models, audio and pictures ship as source files and are parsed at run time (BL-23) |
| BX-2 | Platform conversion | BC only | Missing | Needs TX-8 encoders |
| BX-3 | Dependency collection | `bp::WalkAssets` with the database's extractors (`BuildPipeline.cpp:361`) | Partial | Misses textures named inside binary models (AP-4) |
| BX-4 | Unused stripping | `FindUnshipped` (BL-19) | Done | - |
| BX-5 | Bundles / content packs | `DataPack` obfuscation only; web `game.okaypack` | Missing | AS-69 |
| BX-6 | Content-only updates | `tools/okay-content` (signed manifest, delta publish, groups, rollback) | Partial | No editor publish window (AS-70, BL-39) |
| BX-7 | Incremental builds | Shader cache; `cleanOutput` | Partial | BL-22 |
| BX-8 | Validation | Visual-script and Problems gate (BL-45); `tests/export/verify.sh` | Partial | BL-31 |
| BX-9 | Compression | Zip deflate (`BuildPipeline.hpp:204-218`) | Partial | BL-24 |
| BX-10 | Reports | Build report per file (BL-20) | Done | - |
| BX-11 | Packaging | Folder / Compact / Zip, installers, Android, iOS, web, Xbox | Partial | BL-30..38 |

## 10. Custom importer framework

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| CI-1 | Register a format from C++ | `AssetManager::RegisterLoader<T>` (`AssetManager.hpp:138`, load-time), `AssetDatabase::RegisterExtractor` (deps) | Partial | No importer interface (settings + artifacts + deps), and the type table is fixed (`ImportSettings.cpp:19`) |
| CI-2 | From OkayScript | Not found | Missing | Needs CI-1 and a C boundary |
| CI-3 | From visual scripts | Not found | Missing | Needs CI-2 |
| CI-4 | Postprocess hooks | `SetReimportCallback` (C++ only) | Partial | AS-65 |

## 11. Editor integration per importer

| ID | Item | Existing code | Status | Gap |
|---|---|---|---|---|
| EI-1 | Editable settings | `DrawImportSettings` (texture, model, audio) | Partial | Fonts, data, every model format outside the table |
| EI-2 | Interactive preview | Thumbnails only | Missing | AS-13 |
| EI-3 | Apply / Revert | Buttons `OkayUIEditorPanels.cpp:992-995` | Done | - |
| EI-4 | Reimport | Project panel Reimport, Reimport All in Folder (`ProjectBrowser.cpp:1003`) | Partial | Model not reloaded in the open scene (AS-16) |
| EI-5 | Warnings and errors | Model report; Broken References list | Partial | No per-asset import messages kept with the asset |
| EI-6 | Batch editing | Single asset only | Missing | AS-15 |
| EI-7 | Presets | - | Missing | AP-14 |
| EI-8 | Dependency info | Show Dependencies, Find References (AS-6) | Done | - |

## 12. Automation and MCP

| ID | Command | Existing code | Status | Gap |
|---|---|---|---|---|
| AM-1 | Import | `asset.import` (`tools/okay-cli/AutomationCli.cpp:221`): copies into Assets with a meta | Partial | Copy only, no import step to report on |
| AM-2 | Inspect settings | Not found (`okay asset` has list, find, used-by, uses, import: `CommandTable.cpp:119-123`) | Missing | `asset.settings` get |
| AM-3 | Change settings | Not found | Missing | `asset.settings` set (through `AssetDatabase::SetSettings`) |
| AM-4 | Find problems | `scene.validate`; `ProjectDiagnostics` `asset.missing` (`Debug/ProjectDiagnostics.cpp`) | Partial | `asset.problems`: missing, stale, failed imports |
| AM-5 | Reimport | Not found | Missing | `asset.reimport` as a job with progress and cancel |
| AM-6 | Visually verify | `viewport.screenshot`, `model.views`, `model.inspect` | Partial | `asset.preview` (thumbnail or orbit picture of any asset) |
| AM-7 | Dependencies | `asset.used_by`, `asset.uses` | Done | - |

## Hard formats: what reading them ourselves involves

| Format | Size of the job | Notes |
|---|---|---|
| USD / USDZ | Very large | USDA is text; USDC is the binary "crate" format (integer and float compression, LZ4 blocks); USDZ is an uncompressed zip with 64-byte alignment (our zip reader exists). The hard part is composition: sublayers, references, payloads, variants, inherits, specializes. Plan: USDZ + USDC/USDA geometry, transforms, UsdPreviewSurface, skeletons first; composition arcs after. Pixar's spec is public; no Pixar code. |
| EXR | Large | Container, channels, half floats and NONE, RLE, ZIP(S) are simple (our Inflate exists). PIZ (wavelet + Huffman), PXR24, B44, DWAA/DWAB (DCT) are the work; tiled, multipart and deep images after. Needs a float image type (TF-7 has the same need). |
| KTX2 / Basis | Large | KTX2 container and Zstandard supercompression (RFC 8878) are writable from specs. Basis ETC1S and UASTC transcoding need their published specs and tables (ask per rule 19a, as for RFC 7932). |
| BC6H / BC7 | Medium | Decoder needs the BPTC partition and anchor tables from the format spec; waits on the owner (`Texture/Dds.hpp:9-11`). |
| ASTC / ETC2 | Medium-large | Khronos specs public; needed for per-platform textures (TX-8). |
| MP3 | Done | Our decoder exists; patents expired. |
| TIFF | Small-medium | Baseline (strips, PackBits, LZW, Deflate) from the TIFF 6.0 spec; LZW patent expired. |
| Video | Very large | VP8 in WebM: we already have a VP8 decoder for lossy WebP (RFC 6386, tables approved), so WebM/VP8 + Vorbis is the cheapest path. H.264/H.265/AAC have patent pools (flag below). VP9 and AV1 are royalty-free but each is a large decoder. |
| Opus | Medium-large | RFC 6716 is public and includes reference code: write from the text only. |

## Conflicts with CLAUDE.md and other flags

- **C-1 Third-party libraries.** The owner's request says "evaluate mature libraries for complex formats". Rules 5c
  and 19a (2026-12-12) allow third-party code only for cryptography. Safe default: write our own and say how long the
  hard formats take; ask the owner before any library. bimg's KTX and BC6H/BC7 code is in the tree but rule 19h limits
  it to OkayRenderer's backend folder; using it for import would widen 19h, which only the owner can do.
- **C-2 Blender as an outside program.** No rule covers running the user's installed Blender. Rule 24f (SteamCMD) is
  the model: an official tool run as an outside program, nothing copied, linked or shipped. Our own `.blend` reader is
  already the default, so this is only needed for what the reader cannot do (most modifiers, geometry nodes).
  Proposed rule text for the owner: "Blender may be run as an outside program the developer installed, to export a
  `.blend` to a format we read; off by default; our own reader stays the default."
- **C-3 Priority.** Rules 2c and 5c say OkayScript and OpenWar first; rule 19j (2026-12-14) widens to the whole engine.
  This request is newer than both, so it wins (CLAUDE.md "newest thing the owner said"). CLAUDE.md should get a line.
- **C-4 "Never modify original files without authorisation."** `FixStaleReferences` rewrites paths inside `.obj`,
  `.mtl`, `.dae`, `.gltf` and ASCII `.fbx` sources (`AssetDatabaseDeps.cpp:340-345`, `:639`). It runs only when the
  user presses Fix, so it is asked for, but the button does not say that source models will be edited. A move in the
  Project panel does the same (`editor/ProjectBrowser.cpp:1311`). Generated files written into source folders: AP-16.
  Decision (2026-12-14): not switched off yet, because the model readers read a texture path literally: a skipped
  rewrite would leave the moved model without its textures. Step 5 makes the importers resolve the paths a model names
  through the asset database (which follows moves); once that is in, Fix and a move stop editing original model files
  and the redirect does the work. Until then this conflict stays open.
- **C-5 Patents and trademarks.** H.264, H.265 and AAC (patent pools): do not write without the owner. ASTC is
  royalty-free from Arm. "USD" and "FBX" are names of other companies' formats; using them as format names is fine,
  their logos and look are not.
- **C-6 Stale records found.** AS-73 says `.blend` is not read (it is, ON by default). Feature map 1.12 "Open" says
  there is no OS watcher (there is). The audio row says `quality` exists but is not applied (true; keep).

## Work in progress (2026-12-14)

- Two parallel batches on the existing importers, not merged yet: model import (AS-38 cameras and lights from files, AS-44
  tangents, AS-48 material extract and remap, AS-16 models reloaded in the open scene) and picture import (AS-20 alpha
  source and colour bleed, AS-21 power-of-two, AS-31 sprite settings on the picture, AS-64 presets and folder rules).
  Their rows here change when they merge.

- Foundation steps 1 and 2 written (branch `claude/tender-tesla-e2zje2`, tests written, not yet run): one file-type table in
  `ImportSettings.cpp` read by the Project panel's filters, the Asset Manager's categories and the build report's kinds
  (their own copies deleted); every model reader's extension is a Model by name except names other formats share; `webp`,
  `svg`, `pnm`, `okay`, `csv`, `xml`, `ttc`, `fnt` added. `ImporterVersion` and `ImportKey` (content hash, settings,
  importer version, platform; not labels). `ModelImport.cpp`'s advertised list stays the list of readers; a test keeps the
  two in step.

## Foundation plan: the first 8 steps, in dependency order

Rule for every step: extend what is named, delete what it replaces in the same PR (rules 19c, 19d). Each test runs
headless on Linux with files under a temp folder.

**Step 1. One importer registry.** Extend `engine/include/okay/Core/ImportSettings.hpp` / `ImportSettings.cpp`: the
`kExtensions` table (`ImportSettings.cpp:19-43`) becomes a registry of rows {extensions, `AssetType`, importer name,
importer version, sniff function}, filled by each reader family (model readers from the `OwnSlot` table at
`ModelImport.cpp:750`, images from `ImageFormat`, audio from `AudioDecode.cpp`). `AssetTypeFromExtension` reads it.
Delete the copies in `editor/ProjectBrowser.cpp:188-198`, `editor/AssetManagerWindow.cpp:26-35` and the advertised list
at `ModelImport.cpp:93`. Test: every extension `ModelImport` can read is `AssetType::Model` (`.stl`, `.ply`, `.blend`,
`.3ds`...), `.webp`/`.svg` are textures, `.okay` is a script; unknown stays Other; `asset_database` still passes.

**Step 2. The import key.** Add `importerVersion` to `AssetRecord` (`AssetDatabase.hpp:45`) and the meta. Key = FNV-1a
of (content hash `AssetRecord::hash`, `ImportSettings::Fingerprint()`, importer name + version, target platform).
Labels are not in it. Test: changing a setting or the importer version changes the key; adding a tag does not;
the meta round-trips the version; an older meta without it reads as version 0.

**Step 3. The import cache.** Generalise `gputex`'s cache (`GpuTexture.cpp:83-140`) into one cache under the project's
`.okay/import/` (beside `.okay/thumbs`): `<guid>/<key>.<artifact>`, written to a temp name and renamed, with a hash
footer; lookup, store, prune of keys no longer current. Move the DDS copies into it and delete the `.okaycache/` path
(old folders cleaned by the project tidy, `editor/ProjectUpgrade.cpp`). Test: `tex_dds_load` and `gl_dds_upload` pass
on the new path; nothing is written under `Assets/`; a corrupted artifact is rebuilt; a restart hits the cache.

**Step 4. The importer interface.** In Core: `Importer::Import(context) -> {artifacts, dependencies, messages}`,
registered on the step 1 rows. First three importers wrap what exists: texture (decode, `ApplyTextureImportSettings`,
mips, BC through `okay::tex`), model (`ImportModelScene`'s `ImportedModel` serialised to a binary artifact), audio
(decoded PCM for `Decode` mode). Loaders (`AssetManager::RegisterLoader`, `ImportModelScene`) read the artifact when
its key matches. Test: import `tests/assets/fbx/cube_zup_cm_bin.fbx` once; the second load does not call the FBX reader
(a counter); changing `scale` re-imports; the artifact gives the same mesh as a direct read (counts, bounds).

**Step 5. Dependencies from importers.** The importer's `dependencies` feed `AssetDatabase` edges next to the text
extractors (`AssetDatabaseDeps.cpp:338`), marked "packed" so Fix never splices into a binary file. A dependency change
re-imports the dependant. Test: a binary FBX naming `cube_zup_cm_bin_tex0.png` lists it in `DependenciesOf`; removing
the picture shows in `FindMissing`; `BuildClosure` ships it (closes AS-7, BX-3).

**Step 6. Background import queue with progress and cancel.** An `ImportQueue` on `EngineJobs()` (`Core/Jobs.hpp`, its
cancel states exist): priority, one worker job per asset, a read-only snapshot of the settings (the database stays
single-threaded, as `IndexJob` does in `ProjectBrowser.cpp:561`), results applied by a main-thread `Pump`. Progress =
done / total and the current file; cancel leaves no partial artifact. Test: queue 40 imports from `tests/data/models`;
progress only rises; cancel at 20 leaves 20 artifacts and no temp files; resuming finishes the rest; a failing file
gives a message and does not stop the queue.

**Step 7. Watch-driven reimport.** Move the poll policy out of `Browser::Poll` (`ProjectBrowser.cpp:619-640`) into Core
so the editor and a headless `okay asset watch` share it: watch event -> incremental scan (on a worker) ->
`ReimportEvent` -> queue. Debounce bursts. Reload models in place in the open scene (AS-16). Test: like `dir_watch`:
rewrite a PNG and an OBJ under a watched temp project; within the poll the queue re-imports both and the artifact keys
change; a settings-only change re-imports without a scan.

**Step 8. Automation and CLI.** Add `asset.settings` (get/set through `SetSettings`), `asset.reimport` (a job: progress
via `job.status`, `job.cancel`), `asset.problems` (missing, stale, failed imports with messages), `asset.preview`
(thumbnail picture returned as an image) to `tools/okay-cli/AutomationCli.cpp:208` and the `okay asset` table
(`CommandTable.cpp:119`). Test: an automation test sets `maxSize` on a picture, reimports, reads the new size from the
artifact, and lists a deliberately missing reference.

After these eight: cooked builds from the cache (BX-1, BL-23), presets (AP-14), the remaining model and texture settings,
then new formats in this order: TIFF, float HDR, 16-bit PNG, KTX2, EXR, USDZ, video.
