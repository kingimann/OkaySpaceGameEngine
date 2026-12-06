// batch_planner.okay's C layouts of a draw item and the planner's options (its DrawItem has no transform), shared by
// the comparison tests that pass them (optimize_compare, mesh_compare). Our own code.
#pragma once
#include <cstdint>
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Vec3.hpp"

struct CDrawItem {
    uint64_t stateKey;
    int32_t id, meshId, materialId;
    bool isStatic, transparent, skinned;
    okay::Bounds bounds;
    int32_t vertexCount, triangleCount;
};
struct CBatchOptions {
    bool enableInstancing;
    int32_t minInstances, maxInstancesPerBatch;
    bool mergeStatic;
    int32_t staticVertexBudget, minMergeItems, staticInstancingThreshold;
    okay::Vec3 cameraPosition;
    float shaderChangeCost, materialChangeCost, meshChangeCost;
};
