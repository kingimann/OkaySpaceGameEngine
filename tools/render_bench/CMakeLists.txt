# okay-render-bench: the renderer benchmark (docs/rendering/benchmarks.md). The same fixed scenes, frames, camera path and
# size on any renderer by name; results.json plus a picture per scene; compare_runs.py diffs two runs. Built with the
# engine (no extra dependencies); Windows builds ship it as Tools\okay-render-bench.exe beside the examples it loads.
add_executable(okay_render_bench main.cpp RenderBenchScenes.cpp RenderBenchBackends.cpp RenderBenchOkayRenderer.cpp)
set_target_properties(okay_render_bench PROPERTIES OUTPUT_NAME okay-render-bench RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
target_compile_features(okay_render_bench PRIVATE cxx_std_17)
target_link_libraries(okay_render_bench PRIVATE okay::engine okay::platform)
target_compile_definitions(okay_render_bench PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(WIN32)
    target_link_libraries(okay_render_bench PRIVATE psapi)   # GetProcessMemoryInfo
endif()
