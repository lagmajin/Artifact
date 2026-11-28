#pragma once

#include "HeightFogDeviceDepthConstants.hpp"
#include "LocalFogConstants.hpp"

#include <GraphicsTypes.h>
#include <QMatrix4x4>
#include <QVector4D>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Artifact {

// Use the same matrices that produced the sampled depth attachment.
inline bool setHeightFogPerspectiveCamera(HeightFogDeviceDepthConstants& constants,
                                          const QMatrix4x4& view,
                                          const QMatrix4x4& projection,
                                          const Diligent::NDCAttribs& ndc)
{
    if (projection(3, 3) != 0.f || projection(3, 2) == 0.f ||
        !std::isfinite(ndc.ZtoDepthScale) || !std::isfinite(ndc.YtoVScale) ||
        !std::isfinite(ndc.MinZ) || ndc.ZtoDepthScale == 0.f || ndc.YtoVScale == 0.f)
        return false;

    bool invertible = false;
    const auto inverse = (projection * view).inverted(&invertible);
    if (!invertible)
        return false;
    const auto cameraToWorld = view.inverted(&invertible);
    if (!invertible)
        return false;
    const auto origin = cameraToWorld.column(3);
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(inverse.constData()[i]))
            return false;
    }
    if (!std::isfinite(origin.x()) || !std::isfinite(origin.y()) ||
        !std::isfinite(origin.z()) || origin.w() != 1.f)
        return false;

    std::memcpy(constants.inverse, inverse.constData(), sizeof(constants.inverse));
    constants.camera[0] = origin.x();
    constants.camera[1] = origin.y();
    constants.camera[2] = origin.z();
    constants.scale = 1.f / ndc.ZtoDepthScale;
    constants.bias = ndc.MinZ;
    constants.vToClipScale = 1.f / ndc.YtoVScale;
    return true;
}

inline bool setLocalFogCamera(LocalFogConstants& constants,
                              const QMatrix4x4& view,
                              const QMatrix4x4& projection,
                              const Diligent::NDCAttribs& ndc,
                              float clearDepth,
                              float& maximumRayOriginOffset)
{
    const bool perspective = projection(3, 3) == 0.f &&
                             projection(3, 2) != 0.f;
    const bool orthographic = projection(3, 3) != 0.f &&
                              projection(3, 2) == 0.f;
    if ((!perspective && !orthographic) ||
        !std::isfinite(clearDepth) || clearDepth < 0.f || clearDepth > 1.f ||
        !std::isfinite(ndc.ZtoDepthScale) || ndc.ZtoDepthScale == 0.f ||
        !std::isfinite(ndc.YtoVScale) || ndc.YtoVScale == 0.f ||
        !std::isfinite(ndc.MinZ))
        return false;

    bool invertible = false;
    const auto inverseViewProjection = (projection * view).inverted(&invertible);
    if (!invertible)
        return false;

    const auto cameraToWorld = view.inverted(&invertible);
    if (!invertible)
        return false;
    const auto cameraOrigin = cameraToWorld.column(3);
    if (!std::isfinite(cameraOrigin.x()) ||
        !std::isfinite(cameraOrigin.y()) ||
        !std::isfinite(cameraOrigin.z()) || cameraOrigin.w() != 1.f)
        return false;
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(inverseViewProjection.constData()[i]))
            return false;
    }

    std::memcpy(constants.inverseViewProjection,
                inverseViewProjection.constData(),
                sizeof(constants.inverseViewProjection));
    constants.cameraPosition[0] = cameraOrigin.x();
    constants.cameraPosition[1] = cameraOrigin.y();
    constants.cameraPosition[2] = cameraOrigin.z();
    constants.cameraDepthToClip[0] = 1.f / ndc.YtoVScale;
    constants.cameraDepthToClip[1] = 1.f / ndc.ZtoDepthScale;
    constants.cameraDepthToClip[2] = ndc.MinZ;
    constants.cameraDepthToClip[3] = clearDepth;
    constants.useDeviceDepth = 1;

    maximumRayOriginOffset = 0.f;
    constants.orthographic = orthographic ? 1u : 0u;
    if (orthographic) {
        // Orthographic rays start at a different point on the near plane for
        // each pixel. Bound their distance from the camera center so the CPU
        // ray limit cannot clip a ray before it exits the fog volume.
        for (int y = 0; y < 2; ++y) {
            const float uvY = static_cast<float>(y);
            for (int x = 0; x < 2; ++x) {
                const float uvX = static_cast<float>(x);
                const QVector4D clipPosition(
                    2.f * uvX - 1.f,
                    (uvY - 0.5f) * constants.cameraDepthToClip[0],
                    constants.cameraDepthToClip[2], 1.f);
                const QVector4D worldPosition =
                    inverseViewProjection * clipPosition;
                if (!std::isfinite(worldPosition.x()) ||
                    !std::isfinite(worldPosition.y()) ||
                    !std::isfinite(worldPosition.z()) ||
                    !std::isfinite(worldPosition.w()) ||
                    std::abs(worldPosition.w()) < 1e-8f)
                    return false;
                const float dx = worldPosition.x() / worldPosition.w() -
                                 constants.cameraPosition[0];
                const float dy = worldPosition.y() / worldPosition.w() -
                                 constants.cameraPosition[1];
                const float dz = worldPosition.z() / worldPosition.w() -
                                 constants.cameraPosition[2];
                const float offset = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!std::isfinite(offset))
                    return false;
                maximumRayOriginOffset =
                    std::max(maximumRayOriginOffset, offset);
            }
        }
    }
    return true;
}

} // namespace Artifact
