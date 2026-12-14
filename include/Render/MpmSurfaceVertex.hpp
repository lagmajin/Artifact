#pragma once

namespace Artifact {

// MPM density-surface vertex: position, coverage alpha and per-vertex
// shading multipliers (1 = unshaded). Kept in its own header so shading
// tweaks do not invalidate every TU that includes RenderCommandBuffer.
struct MpmSurfaceVertex {
    float x = 0.0f;
    float y = 0.0f;
    float a = 0.0f;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
};

} // namespace Artifact
