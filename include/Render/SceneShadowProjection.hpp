#pragma once

#include <QMatrix4x4>
#include <QVector3D>

#include <algorithm>
#include <cmath>

namespace Artifact {

inline bool buildSceneShadowProjection(QMatrix4x4& result,
                                       const QVector3D& position,
                                       QVector3D direction, bool spot,
                                       float coneAngle, float coneLength)
{
    if (direction.lengthSquared() < 1.0e-6f)
        return false;
    direction.normalize();
    const QVector3D up = std::abs(QVector3D::dotProduct(direction, QVector3D(0, 1, 0)))
        > 0.98f ? QVector3D(0, 0, 1) : QVector3D(0, 1, 0);
    QMatrix4x4 view;
    QMatrix4x4 projection;
    if (spot) {
        view.lookAt(position, position + direction, up);
        projection.perspective(std::clamp(coneAngle, 1.f, 175.f), 1.f,
                               0.05f, std::max(1.f, coneLength));
    } else {
        constexpr float extent = 2048.f;
        view.lookAt(-direction * extent, QVector3D(), up);
        projection.ortho(-extent, extent, -extent, extent, 0.1f, extent * 4.f);
    }
    projection(1, 1) = -projection(1, 1);
    result = projection * view;
    return true;
}

} // namespace Artifact
