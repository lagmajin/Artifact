module;
#include <array>
#include <utility>
#include <QVector3D>
#include <QVector4D>
#include <QMatrix4x4>
#include <QQuaternion>
#include <QFont>
#include <QFontDatabase>
#include <QRectF>
#include <QString>
#include <wobjectimpl.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>

module Artifact.Widgets.Gizmo3D;

import Math.Vec;
import Settings.Accessibility;

namespace Artifact {

W_OBJECT_IMPL(Artifact3DGizmo)

namespace {

constexpr float kIntersectionEpsilon = 1e-6f;
constexpr float kPlaneHandleInsetScale = 0.22f;
constexpr float kPlaneHandleSizeScale = 0.14f;
constexpr float kMinPlaneHandleInset = 6.0f;
constexpr float kMinPlaneHandleSize = 4.0f;
constexpr float kAxisHitThresholdScale = 0.11f;
constexpr float kMinAxisHitThreshold = 8.0f;
constexpr float kAxisTipRadiusScale = 0.055f;
constexpr float kMinAxisTipRadius = 5.0f;
constexpr float kMinimumScale = 0.01f;
constexpr float kScaleDivisionEpsilon = 1e-3f;
constexpr float kScaleHandleLength = 0.92f;
constexpr float kRotateAxisRadiusScale = 0.78f;
constexpr float kRotateScreenRadiusScale = 0.96f;
constexpr float kUniformScaleRadiusScale = 0.60f;
// Dedicated Rotate stays comparable in footprint to the Move/Scale handles.
// Blender and Unity use the full object-space ring size; clarity comes from
// isolating the mode and reducing visual weight, not shrinking the target.
constexpr float kDedicatedRotateAxisRadiusScale = 0.78f;
constexpr float kDedicatedRotateScreenRadiusScale = 0.96f;
constexpr float kRotate2DRadiusPixels = 85.0f;
constexpr float kRotate2DHitPixels = 10.0f;
constexpr float kMoveArrowSizeScale = 0.18f;
constexpr float kMoveCenterHalfSizeScale = 0.065f;
// AnchorPoint handle: a fixed-pixel crosshair like AE's anchor point.  The
// pick radius is deliberately larger than the drawn core so the target stays
// grabbable at low zoom without inflating the visual.
constexpr float kAnchorHandleHitPixels = 11.0f;
constexpr float kAnchorHandleHalfSizePixels = 7.0f;
constexpr float kDedicatedScaleCubeHalfScale = 0.052f;
constexpr float kDedicatedScaleCenterHitScale = 0.13f;
constexpr float kTranslationSnap = 1.0f;
constexpr ArtifactCore::Units::Degrees kRotationSnapDegrees{15.0f};
constexpr float kScaleSnap = 0.1f;

float snapInteractionValue(float value, float increment, bool enabled) {
    if (!enabled || !(increment > 0.0f) || !std::isfinite(value)) {
        return value;
    }
    return std::round(value / increment) * increment;
}

ArtifactCore::Units::Degrees snapInteractionValue(
    ArtifactCore::Units::Degrees value,
    ArtifactCore::Units::Degrees increment, bool enabled) {
    return {snapInteractionValue(value.value, increment.value, enabled)};
}

Ray legacyRayFromWorldRay(const WorldRay& ray) noexcept {
    return {QVector3D(ray.origin.x, ray.origin.y, ray.origin.z),
            QVector3D(ray.direction.x, ray.direction.y, ray.direction.z)};
}

} // namespace

struct Artifact3DGizmo::Impl {
    QVector3D position;
    QVector3D rotation;
    QVector3D scale = QVector3D(1, 1, 1);
    ArtifactCore::Coordinates::WorldVector3 localAxisX{1.0f, 0.0f, 0.0f};
    ArtifactCore::Coordinates::WorldVector3 localAxisY{0.0f, -1.0f, 0.0f};
    ArtifactCore::Coordinates::WorldVector3 localAxisZ{0.0f, 0.0f, 1.0f};
    ArtifactCore::Coordinates::WorldVector3 viewAxisX{1.0f, 0.0f, 0.0f};
    ArtifactCore::Coordinates::WorldVector3 viewAxisY{0.0f, -1.0f, 0.0f};
    ArtifactCore::Coordinates::WorldVector3 viewAxisZ{0.0f, 0.0f, 1.0f};
    bool hasLocalBasis = false;
    float currentScale = 1.0f;
    float displayScale = 1.0f;

    WorldRay dragStartRay;
    QVector3D dragStartPosition;
    QVector3D dragStartInteractionCenter;
    QVector3D dragStartRotation;
    QVector3D dragStartScale;
    QVector3D dragOffset;
    QVector3D dragStartHitPoint;
    QVector3D dragAxisDirection;
    QVector3D dragPlaneNormal;
    QVector3D dragScaleAxes;
    QVector3D dragScaleSigns{1.0f, 1.0f, 1.0f};
    QVector3D dragStartBoundingBoxHandlePoint;
    // World-space offset produced by an AnchorPoint drag, published for the
    // controller to convert into layer-local anchor coordinates.
    ArtifactCore::Coordinates::WorldVector3 anchorDragDelta{};
    bool boundingBoxDrag = false;
    float dragReferenceScale = 1.0f;
    ArtifactCore::Units::Degrees dragStartAngle{};
    bool firstDrag = true;
    bool numericInputActive = false;
    float numericInput = 0.0f;
    bool numericPlanarScale = false;
    // Full mode recursively draws the three transform modes. Keep shared
    // bounding geometry to the Scale pass rather than emitting it three times.
    bool drawingFullOverlay = false;
    bool testingFullOverlay = false;
    
    // Intersection helpers
    float rayLineDistance(const QVector3D& rayOrigin, const QVector3D& rayDir, 
                          const QVector3D& p1, const QVector3D& p2, float& t) {
        QVector3D u = rayDir;
        QVector3D v = p2 - p1;
        QVector3D w = rayOrigin - p1;
        float a = QVector3D::dotProduct(u, u);
        float b = QVector3D::dotProduct(u, v);
        float c = QVector3D::dotProduct(v, v);
        float d = QVector3D::dotProduct(u, w);
        float e = QVector3D::dotProduct(v, w);
        float D = a * c - b * b;
        float sc, tc;

        if (D < kIntersectionEpsilon) { // Lines are parallel
            sc = 0.0f;
            tc = (b > c ? d / b : e / c);
        } else {
            sc = (b * e - c * d) / D;
            tc = (a * e - b * d) / D;
        }

        tc = std::clamp(tc, 0.0f, 1.0f);
        t = tc;
        QVector3D closestPointOnRay = rayOrigin + u * sc;
        QVector3D closestPointOnSegment = p1 + v * tc;
        return (closestPointOnRay - closestPointOnSegment).length();
    }

    // Intersects ray with a plane
    bool intersectRayPlane(const Ray& ray, const QVector3D& planePos, const QVector3D& planeNormal, QVector3D& hitPoint, float* tOut = nullptr) {
        float denom = QVector3D::dotProduct(planeNormal, ray.direction);
        if (std::abs(denom) < kIntersectionEpsilon) return false;
        float t = QVector3D::dotProduct(planePos - ray.origin, planeNormal) / denom;
        if (t < 0) return false;
        if (tOut) {
            *tOut = t;
        }
        hitPoint = ray.origin + ray.direction * t;
        return true;
    }
};

namespace {

QVector3D worldAxisDirectionFor(GizmoAxis axis) {
    switch (axis) {
    case GizmoAxis::X:
        return QVector3D(1, 0, 0);
    case GizmoAxis::Y:
        // Viewport coordinates are Y-down, but gizmo axes should read as Y-up
        // so the Move handle matches the conventional editor feel.
        return QVector3D(0, -1, 0);
    case GizmoAxis::Z:
        return QVector3D(0, 0, 1);
    default:
        return QVector3D();
    }
}

struct GizmoBasis {
    QVector3D x{1.0f, 0.0f, 0.0f};
    QVector3D y{0.0f, -1.0f, 0.0f};
    QVector3D z{0.0f, 0.0f, 1.0f};
};

struct BoundingBoxGeometry {
    std::array<QVector3D, 8> corners{};
    std::array<QVector3D, 12> edgeCenters{};
    std::array<QVector3D, 6> faceCenters{};
};

struct BoundingBoxHit {
    GizmoAxis axis = GizmoAxis::None;
    QVector3D scaleAxes;
    QVector3D scaleSigns{1.0f, 1.0f, 1.0f};
};

QVector3D transformBoundingBoxPoint(const QVector3D& localPoint,
                                    const QVector3D& position,
                                    const QVector3D& scale,
                                    const GizmoBasis& basis) {
    return position + basis.x * (localPoint.x() * scale.x()) +
           basis.y * (localPoint.y() * scale.y()) +
           basis.z * (localPoint.z() * scale.z());
}

BoundingBoxGeometry boundingBoxGeometryFor(const QVector3D& minBounds,
                                           const QVector3D& maxBounds,
                                           const QVector3D& position,
                                           const QVector3D& scale,
                                           const GizmoBasis& basis) {
    const QVector3D localCenter = (minBounds + maxBounds) * 0.5f;
    const QVector3D localHalf = (maxBounds - minBounds) * 0.5f;
    const std::array<QVector3D, 8> localCorners = {
        QVector3D(minBounds.x(), minBounds.y(), minBounds.z()),
        QVector3D(maxBounds.x(), minBounds.y(), minBounds.z()),
        QVector3D(maxBounds.x(), maxBounds.y(), minBounds.z()),
        QVector3D(minBounds.x(), maxBounds.y(), minBounds.z()),
        QVector3D(minBounds.x(), minBounds.y(), maxBounds.z()),
        QVector3D(maxBounds.x(), minBounds.y(), maxBounds.z()),
        QVector3D(maxBounds.x(), maxBounds.y(), maxBounds.z()),
        QVector3D(minBounds.x(), maxBounds.y(), maxBounds.z())};

    BoundingBoxGeometry geometry;
    for (std::size_t i = 0; i < localCorners.size(); ++i) {
        geometry.corners[i] = transformBoundingBoxPoint(
            localCorners[i], position, scale, basis);
    }

    static constexpr int edgeIndices[][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
        {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (std::size_t i = 0; i < 12; ++i) {
        const auto& edge = edgeIndices[i];
        geometry.edgeCenters[i] =
            (geometry.corners[edge[0]] + geometry.corners[edge[1]]) * 0.5f;
    }

    const std::array<QVector3D, 6> localFaces = {
        localCenter + QVector3D(localHalf.x(), 0.0f, 0.0f),
        localCenter - QVector3D(localHalf.x(), 0.0f, 0.0f),
        localCenter + QVector3D(0.0f, localHalf.y(), 0.0f),
        localCenter - QVector3D(0.0f, localHalf.y(), 0.0f),
        localCenter + QVector3D(0.0f, 0.0f, localHalf.z()),
        localCenter - QVector3D(0.0f, 0.0f, localHalf.z())};
    for (std::size_t i = 0; i < localFaces.size(); ++i) {
        geometry.faceCenters[i] = transformBoundingBoxPoint(
            localFaces[i], position, scale, basis);
    }
    return geometry;
}

QVector3D boundingBoxHandlePointFor(const QVector3D& minBounds,
                                   const QVector3D& maxBounds,
                                   const QVector3D& position,
                                   const QVector3D& scale,
                                   const GizmoBasis& basis,
                                   const QVector3D& scaleAxes,
                                   const QVector3D& scaleSigns) {
    const QVector3D localCenter = (minBounds + maxBounds) * 0.5f;
    const QVector3D localHalf = (maxBounds - minBounds) * 0.5f;
    QVector3D localPoint = localCenter;
    if (scaleAxes.x() > 0.5f) {
        localPoint.setX(localCenter.x() + localHalf.x() * scaleSigns.x());
    }
    if (scaleAxes.y() > 0.5f) {
        localPoint.setY(localCenter.y() + localHalf.y() * scaleSigns.y());
    }
    if (scaleAxes.z() > 0.5f) {
        localPoint.setZ(localCenter.z() + localHalf.z() * scaleSigns.z());
    }
    return transformBoundingBoxPoint(localPoint, position, scale, basis);
}

QVector3D interactionCenterFor(const QVector3D& minBounds,
                               const QVector3D& maxBounds,
                               bool boundingBoxEnabled,
                               const QVector3D& position,
                               const QVector3D& scale,
                               const GizmoBasis& basis) {
    if (!boundingBoxEnabled) {
        return position;
    }
    return transformBoundingBoxPoint((minBounds + maxBounds) * 0.5f,
                                     position, scale, basis);
}

BoundingBoxGeometry boundingBoxGeometryFor(
    ArtifactCore::Coordinates::LayerLocalPoint3 minBounds,
    ArtifactCore::Coordinates::LayerLocalPoint3 maxBounds,
    const QVector3D& position, const QVector3D& scale,
    const GizmoBasis& basis) {
    return boundingBoxGeometryFor(
        ArtifactCore::Coordinates::toQVector3D(minBounds),
        ArtifactCore::Coordinates::toQVector3D(maxBounds), position, scale,
        basis);
}

QVector3D boundingBoxHandlePointFor(
    ArtifactCore::Coordinates::LayerLocalPoint3 minBounds,
    ArtifactCore::Coordinates::LayerLocalPoint3 maxBounds,
    const QVector3D& position, const QVector3D& scale,
    const GizmoBasis& basis, const QVector3D& scaleAxes,
    const QVector3D& scaleSigns) {
    return boundingBoxHandlePointFor(
        ArtifactCore::Coordinates::toQVector3D(minBounds),
        ArtifactCore::Coordinates::toQVector3D(maxBounds), position, scale,
        basis, scaleAxes, scaleSigns);
}

QVector3D interactionCenterFor(
    ArtifactCore::Coordinates::LayerLocalPoint3 minBounds,
    ArtifactCore::Coordinates::LayerLocalPoint3 maxBounds,
    bool boundingBoxEnabled, const QVector3D& position,
    const QVector3D& scale, const GizmoBasis& basis) {
    return interactionCenterFor(
        ArtifactCore::Coordinates::toQVector3D(minBounds),
        ArtifactCore::Coordinates::toQVector3D(maxBounds),
        boundingBoxEnabled, position, scale, basis);
}

BoundingBoxHit hitBoundingBoxHandle(const Ray& ray,
                                    const BoundingBoxGeometry& geometry,
                                    float handleThreshold,
                                    bool depthEnabled) {
    BoundingBoxHit result;
    float bestDistance = std::numeric_limits<float>::max();
    float bestDepth = std::numeric_limits<float>::max();

    const auto consider = [&](const QVector3D& point, GizmoAxis axis,
                              const QVector3D& scaleAxes,
                              const QVector3D& scaleSigns) {
        const float rayDepth = QVector3D::dotProduct(point - ray.origin,
                                                     ray.direction);
        if (rayDepth < 0.0f) {
            return;
        }
        const QVector3D closest = ray.origin + ray.direction * rayDepth;
        const float distance = (closest - point).length();
        if (distance > handleThreshold ||
            (distance > bestDistance && rayDepth >= bestDepth)) {
            return;
        }
        bestDistance = distance;
        bestDepth = rayDepth;
        result.axis = axis;
        result.scaleAxes = scaleAxes;
        result.scaleSigns = scaleSigns;
    };

    // Corners drive all three dimensions with a uniform factor.
    const float cornerSigns[][3] = {
        {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f},
        {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, -1.0f},
        {-1.0f, -1.0f, 1.0f}, {1.0f, -1.0f, 1.0f},
        {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f}};
    for (std::size_t i = 0; i < geometry.corners.size(); ++i) {
        const auto& signs = cornerSigns[i];
        consider(geometry.corners[i], GizmoAxis::Screen,
                 QVector3D(1.0f, 1.0f, 1.0f),
                 QVector3D(signs[0], signs[1], signs[2]));
    }

    // Edge centers scale two dimensions at once. The edge direction is the
    // dimension that remains unchanged.
    const GizmoAxis edgeAxes[] = {
        GizmoAxis::YZ, GizmoAxis::XZ, GizmoAxis::YZ, GizmoAxis::XZ,
        GizmoAxis::YZ, GizmoAxis::XZ, GizmoAxis::YZ, GizmoAxis::XZ,
        GizmoAxis::XY, GizmoAxis::XY, GizmoAxis::XY, GizmoAxis::XY};
    const QVector3D edgeMasks[] = {
        {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f},
        {1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f},
        {1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}};
    const QVector3D edgeSigns[] = {
        {1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, -1.0f},
        {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, -1.0f},
        {1.0f, -1.0f, 1.0f}, {1.0f, 1.0f, 1.0f},
        {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f},
        {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f},
        {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f}};
    for (int i = 0; i < 12; ++i) {
        consider(geometry.edgeCenters[static_cast<std::size_t>(i)],
                 edgeAxes[i], edgeMasks[i], edgeSigns[i]);
    }

    const GizmoAxis faceAxes[] = {GizmoAxis::X, GizmoAxis::X,
                                  GizmoAxis::Y, GizmoAxis::Y,
                                  GizmoAxis::Z, GizmoAxis::Z};
    const QVector3D faceMasks[] = {{1.0f, 0.0f, 0.0f},
                                   {1.0f, 0.0f, 0.0f},
                                   {0.0f, 1.0f, 0.0f},
                                   {0.0f, 1.0f, 0.0f},
                                   {0.0f, 0.0f, 1.0f},
                                   {0.0f, 0.0f, 1.0f}};
    const float faceSigns[] = {1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f};
    for (int i = 0; i < 6; ++i) {
        if (!depthEnabled && faceAxes[i] == GizmoAxis::Z) {
            continue;
        }
        consider(geometry.faceCenters[static_cast<std::size_t>(i)],
                 faceAxes[i], faceMasks[i],
                 QVector3D(i < 2 ? faceSigns[i] : 1.0f,
                           i >= 2 && i < 4 ? faceSigns[i] : 1.0f,
                           i >= 4 ? faceSigns[i] : 1.0f));
    }
    return result;
}

GizmoBasis gizmoBasisFor(const QVector3D& rotation, GizmoSpace space,
                         const QVector3D& localAxisX,
                         const QVector3D& localAxisY,
                         const QVector3D& localAxisZ,
                         bool hasLocalBasis,
                         const QVector3D& viewAxisX,
                         const QVector3D& viewAxisY,
                         const QVector3D& viewAxisZ) {
    if (space == GizmoSpace::View) {
        return {viewAxisX.normalized(), viewAxisY.normalized(),
                viewAxisZ.normalized()};
    }
    if (space != GizmoSpace::Local) {
        return {};
    }

    if (hasLocalBasis) {
        return {localAxisX, localAxisY, localAxisZ};
    }

    const QQuaternion orientation = QQuaternion::fromEulerAngles(rotation);
    return {orientation.rotatedVector(worldAxisDirectionFor(GizmoAxis::X)).normalized(),
            orientation.rotatedVector(worldAxisDirectionFor(GizmoAxis::Y)).normalized(),
            orientation.rotatedVector(worldAxisDirectionFor(GizmoAxis::Z)).normalized()};
}

GizmoBasis gizmoBasisFor(
    const QVector3D& rotation, GizmoSpace space,
    ArtifactCore::Coordinates::WorldVector3 localAxisX,
    ArtifactCore::Coordinates::WorldVector3 localAxisY,
    ArtifactCore::Coordinates::WorldVector3 localAxisZ,
    bool hasLocalBasis,
    ArtifactCore::Coordinates::WorldVector3 viewAxisX,
    ArtifactCore::Coordinates::WorldVector3 viewAxisY,
    ArtifactCore::Coordinates::WorldVector3 viewAxisZ) {
    return gizmoBasisFor(
        rotation, space,
        ArtifactCore::Coordinates::toQVector3D(localAxisX),
        ArtifactCore::Coordinates::toQVector3D(localAxisY),
        ArtifactCore::Coordinates::toQVector3D(localAxisZ), hasLocalBasis,
        ArtifactCore::Coordinates::toQVector3D(viewAxisX),
        ArtifactCore::Coordinates::toQVector3D(viewAxisY),
        ArtifactCore::Coordinates::toQVector3D(viewAxisZ));
}

QVector3D axisDirectionFor(GizmoAxis axis, const GizmoBasis& basis) {
    switch (axis) {
    case GizmoAxis::X: return basis.x;
    case GizmoAxis::Y: return basis.y;
    case GizmoAxis::Z: return basis.z;
    default: return {};
    }
}

GizmoOperation operationForMode(GizmoMode mode) {
    switch (mode) {
    case GizmoMode::Move: return GizmoOperation::Translate;
    case GizmoMode::Rotate: return GizmoOperation::Rotate;
    case GizmoMode::Scale: return GizmoOperation::Scale;
    case GizmoMode::AnchorPoint: return GizmoOperation::Anchor;
    case GizmoMode::Full: break;
    }
    return GizmoOperation::None;
}

bool isPlaneHandle(GizmoAxis axis) {
    return axis == GizmoAxis::XY || axis == GizmoAxis::YZ || axis == GizmoAxis::XZ;
}

struct PlaneHandleFrame {
    QVector3D u;
    QVector3D v;
    QVector3D normal;
};

PlaneHandleFrame planeHandleFrameFor(GizmoAxis axis, const GizmoBasis& basis) {
    switch (axis) {
    case GizmoAxis::XY: {
        const QVector3D u = axisDirectionFor(GizmoAxis::X, basis);
        const QVector3D v = axisDirectionFor(GizmoAxis::Y, basis);
        return {u, v, QVector3D::crossProduct(u, v).normalized()};
    }
    case GizmoAxis::XZ: {
        const QVector3D u = axisDirectionFor(GizmoAxis::X, basis);
        const QVector3D v = axisDirectionFor(GizmoAxis::Z, basis);
        return {u, v, QVector3D::crossProduct(u, v).normalized()};
    }
    case GizmoAxis::YZ: {
        const QVector3D u = axisDirectionFor(GizmoAxis::Y, basis);
        const QVector3D v = axisDirectionFor(GizmoAxis::Z, basis);
        return {u, v, QVector3D::crossProduct(u, v).normalized()};
    }
    default:
        return {QVector3D(), QVector3D(), QVector3D()};
    }
}

struct PlaneHandleGeometry {
    PlaneHandleFrame frame;
    QVector3D corner;
    float size = 0.0f;
};

PlaneHandleGeometry planeHandleGeometryFor(GizmoAxis axis, const QVector3D& center,
                                           float scale, const GizmoBasis& basis) {
    const PlaneHandleFrame frame = planeHandleFrameFor(axis, basis);
    const float inset = std::max(scale * kPlaneHandleInsetScale,
                                 kMinPlaneHandleInset);
    const float size = std::max(scale * kPlaneHandleSizeScale,
                                kMinPlaneHandleSize);
    return {frame, center + frame.u * inset + frame.v * inset, size};
}

bool hitPlaneHandle(const Ray& ray,
                    GizmoAxis axis,
                    const QVector3D& center,
                    float scale,
                    const GizmoBasis& basis,
                    QVector3D& hitPoint,
                    float& depthOut) {
    const PlaneHandleGeometry geom = planeHandleGeometryFor(axis, center, scale, basis);
    if (geom.frame.normal.isNull()) {
        return false;
    }

    const float denom = QVector3D::dotProduct(geom.frame.normal, ray.direction);
    if (std::abs(denom) < kIntersectionEpsilon) {
        return false;
    }

    const float t = QVector3D::dotProduct(center - ray.origin, geom.frame.normal) / denom;
    if (t < 0.0f) {
        return false;
    }

    hitPoint = ray.origin + ray.direction * t;
    const QVector3D rel = hitPoint - geom.corner;
    const float u = QVector3D::dotProduct(rel, geom.frame.u);
    const float v = QVector3D::dotProduct(rel, geom.frame.v);
    if (u < 0.0f || v < 0.0f || u > geom.size || v > geom.size) {
        return false;
    }

    depthOut = t;
    return true;
}

FloatColor planeBaseColorFor(GizmoAxis axis) {
    switch (axis) {
    case GizmoAxis::XY:
        return {0.28f, 0.48f, 1.0f, 1.0f};
    case GizmoAxis::XZ:
        return {0.30f, 0.82f, 0.32f, 1.0f};
    case GizmoAxis::YZ:
        return {0.92f, 0.22f, 0.18f, 1.0f};
    default:
        return {1.0f, 1.0f, 1.0f, 1.0f};
    }
}

FloatColor axisBaseColorFor(GizmoAxis axis) {
    switch (axis) {
    case GizmoAxis::X:
        return {0.92f, 0.22f, 0.18f, 1.0f};
    case GizmoAxis::Y:
        return {0.30f, 0.82f, 0.32f, 1.0f};
    case GizmoAxis::Z:
        return {0.28f, 0.48f, 1.0f, 1.0f};
    default:
        return {1.0f, 1.0f, 1.0f, 1.0f};
    }
}

QVector3D cameraForwardForView(const QMatrix4x4& view) {
    bool invertible = false;
    const QMatrix4x4 inverse = view.inverted(&invertible);
    if (!invertible) {
        return QVector3D(0.0f, 0.0f, 1.0f);
    }
    QVector3D forward(inverse(0, 2), inverse(1, 2), inverse(2, 2));
    if (forward.lengthSquared() < 1.0e-6f) {
        return QVector3D(0.0f, 0.0f, 1.0f);
    }
    return forward.normalized();
}

std::pair<QVector3D, QVector3D> ringBasisForNormal(const QVector3D& normal) {
    QVector3D n = normal.normalized();
    if (n.lengthSquared() < 1.0e-6f) {
        n = QVector3D(0.0f, 0.0f, 1.0f);
    }
    QVector3D reference = std::abs(n.y()) < 0.85f
        ? QVector3D(0.0f, 1.0f, 0.0f)
        : QVector3D(1.0f, 0.0f, 0.0f);
    QVector3D tangent = QVector3D::crossProduct(reference, n);
    if (tangent.lengthSquared() < 1.0e-6f) {
        tangent = QVector3D::crossProduct(QVector3D(0.0f, 0.0f, 1.0f), n);
    }
    tangent.normalize();
    return {tangent, QVector3D::crossProduct(n, tangent).normalized()};
}

float rayPointDistance(const Ray &ray, const QVector3D &point) {
    const float t = QVector3D::dotProduct(point - ray.origin, ray.direction);
    const QVector3D closest = ray.origin + ray.direction * t;
    return (closest - point).length();
}

// World-space tolerance that corresponds to a fixed screen-pixel radius.
// The gizmo scale is the single source of truth for handle size: draw() sizes
// it from the projection (ortho: zoom in proj, perspective: distance * 0.14),
// so converting a pixel radius through the same factor keeps picking and
// drawing in agreement without a second size model.
float anchorHandleWorldRadius(float gizmoScale) {
    if (gizmoScale <= 0.0f) {
        return kAnchorHandleHitPixels;
    }
    return gizmoScale * (kAnchorHandleHitPixels / 64.0f);
}

QVector3D axisHandleEndFor(GizmoAxis axis, const QVector3D& center, float scale,
                          const GizmoBasis& basis) {
    const QVector3D dir = axisDirectionFor(axis, basis);
    const float length = axis == GizmoAxis::Z ? scale * 1.12f : scale * 1.16f;
    return center + dir * length;
}

QVector3D scaleAxisHandleEndFor(GizmoAxis axis, const QVector3D& center, float scale,
                               const GizmoBasis& basis) {
    const QVector3D dir = axisDirectionFor(axis, basis);
    return center + dir * (scale * kScaleHandleLength);
}

// One geometry definition for the compact Full presentation and picking.
struct FullHandleGeometry {
    QVector3D direction, tip, scalePoint, corner, elbowA, elbowB;
};
FullHandleGeometry fullHandleFor(GizmoAxis axis, const QVector3D& center,
                                 float size, const GizmoBasis& basis) {
    const QVector3D direction = axisDirectionFor(axis, basis);
    const QVector3D u = axisDirectionFor(axis == GizmoAxis::X ? GizmoAxis::Y : GizmoAxis::X, basis);
    const QVector3D v = axisDirectionFor(axis == GizmoAxis::Z ? GizmoAxis::Y : GizmoAxis::Z, basis);
    const float cage = size * 0.55f;
    const QVector3D corner = center + (u + v) * cage;
    return {direction, center + direction * size * 1.24f,
            center + direction * size * 0.82f, corner,
            corner - u * size * 0.11f, corner - v * size * 0.11f};
}
FloatColor fullAxisColor(GizmoAxis axis, float alpha = 1.0f) {
    if (axis == GizmoAxis::X) return FloatColor{0.62f,0.86f,0.30f,alpha};
    if (axis == GizmoAxis::Y) return FloatColor{0.95f,0.34f,0.60f,alpha};
    return FloatColor{0.28f,0.70f,0.96f,alpha};
}

float axisHandleHitThreshold(float scale) {
    return std::max(scale * kAxisHitThresholdScale,
                    kMinAxisHitThreshold);
}

float axisHandleTipRadius(float scale) {
    return std::max(scale * kAxisTipRadiusScale, kMinAxisTipRadius);
}

} // namespace

Artifact3DGizmo::Artifact3DGizmo(QObject* parent)
    : QObject(parent), impl_(std::make_unique<Impl>()) {
}

Artifact3DGizmo::~Artifact3DGizmo() = default;

void Artifact3DGizmo::setMode(GizmoMode mode) {
    if (mode_ == mode) {
        return;
    }
    mode_ = mode;
    activeAxis_ = GizmoAxis::None;
    hoverAxis_ = GizmoAxis::None;
    activeOperation_ = GizmoOperation::None;
    hoverOperation_ = GizmoOperation::None;
    hoverAxisDirectionSign_ = 1.0f;
    hoverScaleAxes_ = QVector3D();
    hoverScaleSigns_ = QVector3D(1.0f, 1.0f, 1.0f);
    fullModeDrag_ = false;
}

void Artifact3DGizmo::setTranslationSnapIncrement(float increment) {
    translationSnapIncrement_ = std::isfinite(increment) && increment > 0.0f
        ? std::clamp(increment, 0.0001f, 1000000.0f)
        : kTranslationSnap;
}

void Artifact3DGizmo::setDisplayScale(float scale) {
    if (!std::isfinite(scale) || scale <= 0.0f) {
        return;
    }
    const float clamped = std::clamp(scale, 0.05f, 20.0f);
    if (impl_->displayScale == clamped) {
        return;
    }
    impl_->displayScale = clamped;
    // currentScale is recomputed from the projection on every draw(), so the
    // next frame already picks up the new display size for drawing and picking.
}

float Artifact3DGizmo::displayScale() const {
    return impl_->displayScale;
}

void Artifact3DGizmo::setTransform(
    ArtifactCore::Coordinates::WorldPoint3 position,
    ArtifactCore::Units::EulerDegrees3 rotationDegrees) {
    const QVector3D positionVector =
        ArtifactCore::Coordinates::toQVector3D(position);
    const QVector3D rotation =
        ArtifactCore::Units::toQVector3D(rotationDegrees);
    const auto finiteOr = [](float value, float fallback) {
        return std::isfinite(value) ? value : fallback;
    };
    impl_->position = QVector3D(
        finiteOr(positionVector.x(), 0.0f),
        finiteOr(positionVector.y(), 0.0f),
        finiteOr(positionVector.z(), 0.0f));
    impl_->rotation = QVector3D(
        finiteOr(rotation.x(), 0.0f), finiteOr(rotation.y(), 0.0f),
        finiteOr(rotation.z(), 0.0f));
}

void Artifact3DGizmo::resetState() {
    impl_->position = {};
    impl_->rotation = QVector3D();
    impl_->scale = QVector3D(1.0f, 1.0f, 1.0f);
    impl_->localAxisX = {1.0f, 0.0f, 0.0f};
    impl_->localAxisY = {0.0f, -1.0f, 0.0f};
    impl_->localAxisZ = {0.0f, 0.0f, 1.0f};
    impl_->viewAxisX = {1.0f, 0.0f, 0.0f};
    impl_->viewAxisY = {0.0f, -1.0f, 0.0f};
    impl_->viewAxisZ = {0.0f, 0.0f, 1.0f};
    impl_->hasLocalBasis = false;
    impl_->currentScale = 1.0f;
    impl_->boundingBoxDrag = false;
    impl_->numericInputActive = false;
    impl_->numericPlanarScale = false;
    impl_->drawingFullOverlay = false;
    impl_->testingFullOverlay = false;
    activeAxis_ = GizmoAxis::None;
    hoverAxis_ = GizmoAxis::None;
    activeOperation_ = GizmoOperation::None;
    hoverOperation_ = GizmoOperation::None;
    hoverAxisDirectionSign_ = 1.0f;
    hoverScaleAxes_ = QVector3D();
    hoverScaleSigns_ = QVector3D(1.0f, 1.0f, 1.0f);
    fullModeDrag_ = false;
    clearBoundingBox();
}

void Artifact3DGizmo::setLocalBasis(
    ArtifactCore::Coordinates::WorldVector3 worldXAxis,
    ArtifactCore::Coordinates::WorldVector3 worldYAxis,
    ArtifactCore::Coordinates::WorldVector3 worldZAxis) {
    const QVector3D xAxis =
        ArtifactCore::Coordinates::toQVector3D(worldXAxis);
    const QVector3D yAxis =
        ArtifactCore::Coordinates::toQVector3D(worldYAxis);
    const QVector3D zAxis =
        ArtifactCore::Coordinates::toQVector3D(worldZAxis);
    if (xAxis.lengthSquared() < kIntersectionEpsilon ||
        yAxis.lengthSquared() < kIntersectionEpsilon ||
        zAxis.lengthSquared() < kIntersectionEpsilon) {
        impl_->hasLocalBasis = false;
        return;
    }
    impl_->localAxisX = ArtifactCore::Coordinates::worldVectorFromQVector3D(
        xAxis.normalized());
    impl_->localAxisY = ArtifactCore::Coordinates::worldVectorFromQVector3D(
        yAxis.normalized());
    impl_->localAxisZ = ArtifactCore::Coordinates::worldVectorFromQVector3D(
        zAxis.normalized());
    impl_->hasLocalBasis = true;
}

void Artifact3DGizmo::setViewBasis(
    ArtifactCore::Coordinates::WorldVector3 worldXAxis,
    ArtifactCore::Coordinates::WorldVector3 worldYAxis,
    ArtifactCore::Coordinates::WorldVector3 worldZAxis) {
    const QVector3D xAxis =
        ArtifactCore::Coordinates::toQVector3D(worldXAxis);
    const QVector3D yAxis =
        ArtifactCore::Coordinates::toQVector3D(worldYAxis);
    const QVector3D zAxis =
        ArtifactCore::Coordinates::toQVector3D(worldZAxis);
    const auto normalizedOr = [](const QVector3D& axis,
                                 const QVector3D& fallback) {
        return axis.lengthSquared() > kIntersectionEpsilon
            ? axis.normalized()
            : fallback;
    };
    impl_->viewAxisX = ArtifactCore::Coordinates::worldVectorFromQVector3D(
        normalizedOr(xAxis, QVector3D(1.0f, 0.0f, 0.0f)));
    impl_->viewAxisY = ArtifactCore::Coordinates::worldVectorFromQVector3D(
        normalizedOr(yAxis, QVector3D(0.0f, -1.0f, 0.0f)));
    impl_->viewAxisZ = ArtifactCore::Coordinates::worldVectorFromQVector3D(
        normalizedOr(zAxis, QVector3D(0.0f, 0.0f, 1.0f)));
}

ArtifactCore::Coordinates::WorldVector3 Artifact3DGizmo::dragAxisDirection() const {
    const QVector3D direction =
        isDragging() ? impl_->dragAxisDirection : QVector3D{};
    return ArtifactCore::Coordinates::worldVectorFromQVector3D(direction);
}

ArtifactCore::Coordinates::WorldPoint3 Artifact3DGizmo::position() const {
    return ArtifactCore::Coordinates::worldPoint3FromQVector3D(
        impl_->position);
}

ArtifactCore::Units::EulerDegrees3 Artifact3DGizmo::rotation() const {
    return ArtifactCore::Units::eulerDegreesFromQVector3D(impl_->rotation);
}

void Artifact3DGizmo::setScale(ArtifactCore::Units::Scale3 scale) {
    const QVector3D scaleVector = ArtifactCore::Units::toQVector3D(scale);
    const auto sanitizeScale = [](float value) {
        if (!std::isfinite(value)) return 1.0f;
        if (std::abs(value) >= kMinimumScale) return value;
        return (value < 0.0f ? -1.0f : 1.0f) * kMinimumScale;
    };
    impl_->scale = QVector3D(sanitizeScale(scaleVector.x()),
                             sanitizeScale(scaleVector.y()),
                             sanitizeScale(scaleVector.z()));
}

ArtifactCore::Units::Scale3 Artifact3DGizmo::scale() const {
    return ArtifactCore::Units::scale3FromQVector3D(impl_->scale);
}

void Artifact3DGizmo::setBoundingBox(
    ArtifactCore::Coordinates::LayerLocalPoint3 minBounds,
    ArtifactCore::Coordinates::LayerLocalPoint3 maxBounds) {
    const QVector3D minBoundsVector =
        ArtifactCore::Coordinates::toQVector3D(minBounds);
    const QVector3D maxBoundsVector =
        ArtifactCore::Coordinates::toQVector3D(maxBounds);
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!finite(minBoundsVector.x()) || !finite(minBoundsVector.y()) ||
        !finite(minBoundsVector.z()) || !finite(maxBoundsVector.x()) ||
        !finite(maxBoundsVector.y()) || !finite(maxBoundsVector.z()) ||
        maxBoundsVector.x() <= minBoundsVector.x() ||
        maxBoundsVector.y() <= minBoundsVector.y() ||
        maxBoundsVector.z() <= minBoundsVector.z()) {
        clearBoundingBox();
        return;
    }
    boundingBoxMin_ = minBounds;
    boundingBoxMax_ = maxBounds;
    boundingBoxEnabled_ = true;
}

void Artifact3DGizmo::clearBoundingBox() {
    boundingBoxEnabled_ = false;
    boundingBoxMin_ = {};
    boundingBoxMax_ = {};
    hoverAxisDirectionSign_ = 1.0f;
    hoverScaleAxes_ = QVector3D();
    hoverScaleSigns_ = QVector3D(1.0f, 1.0f, 1.0f);
}

GizmoAxis Artifact3DGizmo::hitTest(const WorldRay& worldRay, const QMatrix4x4& view, const QMatrix4x4& proj) {
    const Ray ray = legacyRayFromWorldRay(worldRay);
    (void)proj;

    // AnchorPoint owns exactly one handle, so it must bypass every axis /
    // plane / bounding-box test below: those paths would otherwise claim the
    // press on the layer center or on an axis shaft.
    if (mode_ == GizmoMode::AnchorPoint) {
        hoverAxis_ = GizmoAxis::None;
        hoverOperation_ = GizmoOperation::None;
        hoverAxisDirectionSign_ = 1.0f;
        hoverScaleAxes_ = QVector3D();
        hoverScaleSigns_ = QVector3D(1,1,1);
        // The handle is a screen-space disc, so the world tolerance has to be
        // derived from the same scale the draw pass uses.
        const float anchorRadius = anchorHandleWorldRadius(impl_->currentScale);
        if (QVector3D::dotProduct(impl_->position - ray.origin, ray.direction) < 0) {
            return hoverAxis_;
        }
        const float distance = rayPointDistance(ray, impl_->position);
        if (distance > anchorRadius) {
            return hoverAxis_;
        }
        hoverAxis_ = GizmoAxis::Anchor;
        hoverOperation_ = GizmoOperation::Anchor;
        return hoverAxis_;
    }

    if (mode_ == GizmoMode::Full) {
        const GizmoBasis basis = gizmoBasisFor(impl_->rotation, space_,
            impl_->localAxisX, impl_->localAxisY, impl_->localAxisZ, impl_->hasLocalBasis,
            impl_->viewAxisX, impl_->viewAxisY, impl_->viewAxisZ);
        const QVector3D center = interactionCenterFor(boundingBoxMin_, boundingBoxMax_,
            boundingBoxEnabled_, impl_->position, impl_->scale, basis);
        hoverAxis_ = GizmoAxis::None;
        hoverOperation_ = GizmoOperation::None;
        hoverAxisDirectionSign_ = 1.0f;
        hoverScaleAxes_ = QVector3D();
        hoverScaleSigns_ = QVector3D(1,1,1);
        const float tolerance = impl_->currentScale * 0.095f;
        float best = tolerance;
        const auto check = [&](const QVector3D& point, GizmoAxis axis, GizmoOperation operation) {
            if (QVector3D::dotProduct(point-ray.origin,ray.direction) < 0) return;
            const float distance = rayPointDistance(ray,point);
            if (distance < best) { best=distance; hoverAxis_=axis; hoverOperation_=operation; }
        };
        check(center,GizmoAxis::Screen,GizmoOperation::Scale);
        const GizmoAxis axes[] = {GizmoAxis::X,GizmoAxis::Y,GizmoAxis::Z};
        for (const auto axis : axes) {
            const auto g = fullHandleFor(axis,center,impl_->currentScale,basis);
            if (depthEnabled_ || axis != GizmoAxis::Z) {
                check(g.scalePoint,axis,GizmoOperation::Scale);
                check(g.tip,axis,GizmoOperation::Translate);
            }
            if (depthEnabled_ || axis == GizmoAxis::Z) {
                check(g.corner,axis,GizmoOperation::Rotate);
                check(g.elbowA,axis,GizmoOperation::Rotate);
                check(g.elbowB,axis,GizmoOperation::Rotate);
            }
        }
        // Shafts translate only when a discrete handle was not picked.
        if (hoverAxis_ == GizmoAxis::None) {
            for (const auto axis : axes) {
                if (!depthEnabled_ && axis == GizmoAxis::Z) continue;
                const auto g = fullHandleFor(axis,center,impl_->currentScale,basis);
                if (QVector3D::dotProduct(g.tip-ray.origin,ray.direction) < 0) continue;
                float t=0;
                const float distance=impl_->rayLineDistance(ray.origin,ray.direction,
                    center+g.direction*impl_->currentScale*0.18f,g.tip,t);
                if (distance < best) { best=distance; hoverAxis_=axis; hoverOperation_=GizmoOperation::Translate; }
            }
        }
        return hoverAxis_;
    }

    float threshold = 0.12f * impl_->currentScale;
    float minDistance = std::numeric_limits<float>::max();
    GizmoAxis result = GizmoAxis::None;
    const GizmoBasis basis = gizmoBasisFor(
        impl_->rotation, space_, impl_->localAxisX, impl_->localAxisY,
        impl_->localAxisZ, impl_->hasLocalBasis, impl_->viewAxisX,
        impl_->viewAxisY, impl_->viewAxisZ);
    const QVector3D interactionCenter = interactionCenterFor(
        boundingBoxMin_, boundingBoxMax_, boundingBoxEnabled_, impl_->position,
        impl_->scale, basis);

    hoverAxisDirectionSign_ = 1.0f;
    hoverScaleAxes_ = QVector3D();
    hoverScaleSigns_ = QVector3D(1.0f, 1.0f, 1.0f);
    if (boundingBoxEnabled_ && mode_ == GizmoMode::Scale) {
        const BoundingBoxGeometry geometry = boundingBoxGeometryFor(
            boundingBoxMin_, boundingBoxMax_, impl_->position, impl_->scale,
            basis);
        const BoundingBoxHit boxHit = hitBoundingBoxHandle(
            ray, geometry,
            std::max(impl_->currentScale * 0.075f, 7.0f), depthEnabled_);
        if (boxHit.axis != GizmoAxis::None) {
            hoverAxis_ = boxHit.axis;
            hoverOperation_ = GizmoOperation::Scale;
            hoverScaleAxes_ = boxHit.scaleAxes;
            hoverScaleSigns_ = boxHit.scaleSigns;
            hoverAxisDirectionSign_ = boxHit.scaleSigns.x();
            return boxHit.axis;
        }
    }

    if (mode_ == GizmoMode::Move) {
        const bool dedicatedMoveHit =
            !impl_->testingFullOverlay && !fullModeDrag_;
        auto checkPlane = [&](GizmoAxis axis) {
            if (result != GizmoAxis::None) {
                return;
            }
            if (!depthEnabled_ && axis != GizmoAxis::XY) {
                return;
            }
            QVector3D hit;
            float depth = std::numeric_limits<float>::max();
            if (hitPlaneHandle(ray, axis, interactionCenter, impl_->currentScale,
                               basis, hit, depth)) {
                result = axis;
                minDistance = depth;
            }
        };

        checkPlane(GizmoAxis::XY);
        checkPlane(GizmoAxis::XZ);
        checkPlane(GizmoAxis::YZ);

        if (result == GizmoAxis::None) {
            if (dedicatedMoveHit) {
                const float centerDist =
                    rayPointDistance(ray, interactionCenter);
                const float centerHitRadius = std::max(
                    axisHandleTipRadius(impl_->currentScale),
                    impl_->currentScale * 0.12f);
                if (centerDist < centerHitRadius) {
                    minDistance = centerDist;
                    result = GizmoAxis::Screen;
                }
            }
            auto checkAxis = [&](const QVector3D& axisDir, GizmoAxis axis) {
                Q_UNUSED(axisDir);
                if (result != GizmoAxis::None) {
                    return;
                }
                if (!depthEnabled_ && axis == GizmoAxis::Z) {
                    return;
                }
                float t;
                const QVector3D end = axisHandleEndFor(
                    axis, interactionCenter, impl_->currentScale, basis);
                const float lineDist = impl_->rayLineDistance(ray.origin, ray.direction,
                                                              interactionCenter, end, t);
                const float tipDist = rayPointDistance(ray, end);
                const float dist = std::min(lineDist, tipDist);
                if (dist < axisHandleHitThreshold(impl_->currentScale) && dist < minDistance) {
                    minDistance = dist;
                    result = axis;
                }
            };

            checkAxis(axisDirectionFor(GizmoAxis::X, basis), GizmoAxis::X);
            checkAxis(axisDirectionFor(GizmoAxis::Y, basis), GizmoAxis::Y);
            checkAxis(axisDirectionFor(GizmoAxis::Z, basis), GizmoAxis::Z);

            if (!dedicatedMoveHit) {
                const float centerDist =
                    rayPointDistance(ray, interactionCenter);
                const float centerHitRadius = std::max(
                    axisHandleTipRadius(impl_->currentScale),
                    impl_->currentScale * 0.12f);
                if (centerDist < centerHitRadius && centerDist < minDistance) {
                    minDistance = centerDist;
                    result = GizmoAxis::Screen;
                }
            }
        }
    } else if (mode_ == GizmoMode::Scale) {
        const bool dedicatedScaleHit =
            !impl_->testingFullOverlay && !fullModeDrag_;
        auto checkPlane = [&](GizmoAxis axis) {
            if (result != GizmoAxis::None) {
                return;
            }
            if (!depthEnabled_ && axis != GizmoAxis::XY) {
                return;
            }
            QVector3D hit;
            float depth = std::numeric_limits<float>::max();
            if (hitPlaneHandle(ray, axis, interactionCenter, impl_->currentScale,
                               basis, hit, depth)) {
                result = axis;
                minDistance = depth;
            }
        };

        checkPlane(GizmoAxis::XY);
        checkPlane(GizmoAxis::XZ);
        checkPlane(GizmoAxis::YZ);

        if (result == GizmoAxis::None && dedicatedScaleHit) {
            const float centerDist = rayPointDistance(ray, interactionCenter);
            if (centerDist < std::max(
                    impl_->currentScale * kDedicatedScaleCenterHitScale,
                    kMinAxisTipRadius)) {
                minDistance = centerDist;
                result = GizmoAxis::Screen;
            }
        }

        auto checkAxis = [&](const QVector3D& axisDir, GizmoAxis axis) {
            Q_UNUSED(axisDir);
            if (result != GizmoAxis::None) {
                return;
            }
            if (!depthEnabled_ && axis == GizmoAxis::Z) {
                return;
            }
            float t;
            const QVector3D end = scaleAxisHandleEndFor(
                axis, interactionCenter, impl_->currentScale, basis);
            const float lineDist = impl_->rayLineDistance(ray.origin, ray.direction,
                                                          interactionCenter, end, t);
            const float tipDist = rayPointDistance(ray, end);
            const float dist = std::min(lineDist, tipDist);
            if (dist < axisHandleHitThreshold(impl_->currentScale) && dist < minDistance) {
                minDistance = dist;
                result = axis;
            }
        };

        checkAxis(axisDirectionFor(GizmoAxis::X, basis), GizmoAxis::X);
        checkAxis(axisDirectionFor(GizmoAxis::Y, basis), GizmoAxis::Y);
        checkAxis(axisDirectionFor(GizmoAxis::Z, basis), GizmoAxis::Z);

        QVector3D scaleRingHit;
        const QVector3D cameraForward = cameraForwardForView(view);
        if (!dedicatedScaleHit && result == GizmoAxis::None &&
            impl_->intersectRayPlane(ray, interactionCenter,
                                     cameraForward, scaleRingHit)) {
            const float ringDistance = (scaleRingHit - interactionCenter).length();
            if (std::abs(ringDistance - impl_->currentScale * kUniformScaleRadiusScale) <
                    axisHandleHitThreshold(impl_->currentScale)) {
                result = GizmoAxis::Screen;
            }
        }
    }
    else if (mode_ == GizmoMode::Rotate) {
        const bool dedicatedRotateHit =
            !impl_->testingFullOverlay && !fullModeDrag_;
        auto checkRing = [&](const QVector3D& planeNormal, GizmoAxis axis) {
            if (!depthEnabled_ && (axis == GizmoAxis::X || axis == GizmoAxis::Y)) {
                return;
            }
            QVector3D hit;
            float rayDepth = std::numeric_limits<float>::max();
            if (impl_->intersectRayPlane(ray, interactionCenter, planeNormal, hit,
                                         &rayDepth)) {
                float distToCenter = (hit - interactionCenter).length();
                const float ringRadius = impl_->currentScale *
                    (axis == GizmoAxis::Screen
                         ? (dedicatedRotateHit
                                ? kDedicatedRotateScreenRadiusScale
                                : kRotateScreenRadiusScale)
                         : (dedicatedRotateHit
                                ? kDedicatedRotateAxisRadiusScale
                                : kRotateAxisRadiusScale));
                const float ringThreshold = !depthEnabled_ && dedicatedRotateHit
                    ? ringRadius * (kRotate2DHitPixels / kRotate2DRadiusPixels)
                    : threshold;
                if (std::abs(distToCenter - ringRadius) < ringThreshold) {
                    if (rayDepth < minDistance) {
                        minDistance = rayDepth;
                        result = axis;
                    }
                }
            }
        };
        checkRing(axisDirectionFor(GizmoAxis::X, basis), GizmoAxis::X);
        checkRing(axisDirectionFor(GizmoAxis::Y, basis), GizmoAxis::Y);
        checkRing(axisDirectionFor(GizmoAxis::Z, basis), GizmoAxis::Z);
        if (depthEnabled_ && !impl_->testingFullOverlay) {
            checkRing(cameraForwardForView(view), GizmoAxis::Screen);
        }
    }

    hoverAxis_ = result;
    hoverOperation_ = result == GizmoAxis::None ? GizmoOperation::None
                                                : operationForMode(mode_);
    return result;
}

void Artifact3DGizmo::beginDrag(GizmoAxis axis, const WorldRay& worldRay,
                                 float axisDirectionSign) {
    const Ray ray = legacyRayFromWorldRay(worldRay);
    impl_->numericInputActive = false;
    impl_->numericPlanarScale = false;
    impl_->boundingBoxDrag = false;
    impl_->dragScaleAxes = QVector3D();
    impl_->dragScaleSigns = QVector3D(1.0f, 1.0f, 1.0f);
    if (mode_ == GizmoMode::Full) {
        fullModeDrag_ = true;
        switch (hoverOperation_) {
        case GizmoOperation::Rotate: mode_ = GizmoMode::Rotate; break;
        case GizmoOperation::Scale: mode_ = GizmoMode::Scale; break;
        case GizmoOperation::Translate: mode_ = GizmoMode::Move; break;
        case GizmoOperation::None:
        default:
            mode_ = GizmoMode::Move;
            break;
        }
    } else {
        fullModeDrag_ = false;
    }
    activeAxis_ = axis;
    activeOperation_ = axis == GizmoAxis::None ? GizmoOperation::None
                                               : operationForMode(mode_);
    impl_->dragStartRay = worldRay;
    impl_->dragStartPosition = impl_->position;
    impl_->dragStartRotation = impl_->rotation;
    impl_->dragStartScale = impl_->scale;
    impl_->dragReferenceScale = std::max(
        impl_->currentScale, kScaleDivisionEpsilon);
    impl_->firstDrag = true;

    const GizmoBasis basis = gizmoBasisFor(
        impl_->dragStartRotation, space_, impl_->localAxisX,
        impl_->localAxisY, impl_->localAxisZ, impl_->hasLocalBasis,
        impl_->viewAxisX, impl_->viewAxisY, impl_->viewAxisZ);
    impl_->dragStartInteractionCenter = interactionCenterFor(
        boundingBoxMin_, boundingBoxMax_, boundingBoxEnabled_,
        impl_->dragStartPosition, impl_->dragStartScale, basis);

    QVector3D viewDir = (ray.origin - impl_->dragStartInteractionCenter).normalized();
    if (viewDir.lengthSquared() < 0.01f) {
        viewDir = QVector3D(0.0f, 0.0f, 1.0f);
    }
    impl_->dragPlaneNormal = viewDir;
    QVector3D axisDir = axis == GizmoAxis::Screen
        ? viewDir
        : axisDirectionFor(axis, basis);

    // The anchor lives in the layer plane, so it is dragged on the camera-facing
    // plane through the anchor itself rather than along an axis.  Recording the
    // plane normal and the start hit here lets updateDrag() stay a pure delta
    // computation shared with the other modes.
    if (mode_ == GizmoMode::AnchorPoint) {
        impl_->dragAxisDirection = QVector3D();
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->position,
                                     impl_->dragPlaneNormal, hit)) {
            impl_->dragStartHitPoint = hit;
        } else {
            impl_->dragStartHitPoint = impl_->position;
        }
        return;
    }

    if ((mode_ == GizmoMode::Move || mode_ == GizmoMode::Scale) &&
        axisDirectionSign < 0.0f) {
        axisDir = -axisDir;
    }
    impl_->dragAxisDirection = axisDir;

    if (isPlaneHandle(axis)) {
        const auto frame = planeHandleFrameFor(axis, basis);
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                     frame.normal, hit)) {
            impl_->dragStartHitPoint = hit;
        } else {
            impl_->dragStartHitPoint = impl_->dragStartInteractionCenter;
        }
        return;
    }

    if (mode_ == GizmoMode::Move && axis == GizmoAxis::Screen) {
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                     impl_->dragPlaneNormal, hit)) {
            impl_->dragStartHitPoint = hit;
        } else {
            impl_->dragStartHitPoint = impl_->dragStartInteractionCenter;
        }
        return;
    }

    if (mode_ == GizmoMode::Rotate) {
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                     axisDir, hit)) {
            QVector3D dir = (hit - impl_->dragStartInteractionCenter).normalized();
            const auto [tangent, bitangent] = ringBasisForNormal(axisDir);
            
            float x = QVector3D::dotProduct(dir, tangent);
            float y = QVector3D::dotProduct(dir, bitangent);
            impl_->dragStartAngle = ArtifactCore::Units::toDegrees(
                ArtifactCore::Units::Radians{std::atan2(y, x)});
        }
    } else {
        QVector3D planeNormal;
        if (mode_ == GizmoMode::Scale && axis == GizmoAxis::Screen) {
            planeNormal = impl_->dragPlaneNormal;
        } else {
            planeNormal = QVector3D::crossProduct(
                QVector3D::crossProduct(impl_->dragPlaneNormal, axisDir),
                axisDir).normalized();
            if (planeNormal.lengthSquared() < 0.01f) {
                QVector3D other = (std::abs(axisDir.y()) > 0.9f) ? QVector3D(1, 0, 0) : QVector3D(0, 1, 0);
                planeNormal = QVector3D::crossProduct(axisDir, other).normalized();
            }
        }
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                     planeNormal, hit)) {
            impl_->dragStartHitPoint = hit;
            if (mode_ == GizmoMode::Scale && axis != GizmoAxis::Screen) {
                const QVector3D referenceOrigin = fullModeDrag_
                    ? impl_->dragStartPosition
                    : impl_->dragStartInteractionCenter;
                impl_->dragReferenceScale = std::max(
                    std::abs(QVector3D::dotProduct(
                        hit - referenceOrigin, axisDir)),
                    kScaleDivisionEpsilon);
            }
        } else {
            impl_->dragStartHitPoint = impl_->dragStartInteractionCenter;
        }
    }
}

void Artifact3DGizmo::beginDrag(GizmoAxis axis, const WorldRay& ray,
                                const QVector3D& scaleSigns) {
    beginDrag(axis, ray, 1.0f);
    const Ray legacyRay = legacyRayFromWorldRay(ray);
    // The controller uses this overload for every 3D hit. Enter the legacy
    // bounding-box resize path only when hitTest() actually selected one of
    // its handles; dedicated Scale axes keep hoverScaleAxes_ empty and must
    // use the regular axis/plane drag math initialized above.
    if (!boundingBoxEnabled_ || mode_ != GizmoMode::Scale ||
        hoverScaleAxes_.lengthSquared() < kIntersectionEpsilon) {
        return;
    }

    QVector3D scaleAxes = hoverScaleAxes_;
    switch (axis) {
    case GizmoAxis::X:
        scaleAxes = QVector3D(1.0f, 0.0f, 0.0f);
        break;
    case GizmoAxis::Y:
        scaleAxes = QVector3D(0.0f, 1.0f, 0.0f);
        break;
    case GizmoAxis::Z:
        scaleAxes = QVector3D(0.0f, 0.0f, 1.0f);
        break;
    case GizmoAxis::XY:
        scaleAxes = QVector3D(1.0f, 1.0f, 0.0f);
        break;
    case GizmoAxis::YZ:
        scaleAxes = QVector3D(0.0f, 1.0f, 1.0f);
        break;
    case GizmoAxis::XZ:
        scaleAxes = QVector3D(1.0f, 0.0f, 1.0f);
        break;
    case GizmoAxis::Screen:
        if (hoverAxis_ != GizmoAxis::Screen ||
            hoverOperation_ != GizmoOperation::Scale ||
            scaleAxes.lengthSquared() < kIntersectionEpsilon) {
            scaleAxes = QVector3D(1.0f, 1.0f, 1.0f);
        }
        break;
    case GizmoAxis::None:
        return;
    }
    if (scaleAxes.lengthSquared() < kIntersectionEpsilon) {
        return;
    }

    const GizmoBasis basis = gizmoBasisFor(
        impl_->dragStartRotation, space_, impl_->localAxisX,
        impl_->localAxisY, impl_->localAxisZ, impl_->hasLocalBasis,
        impl_->viewAxisX, impl_->viewAxisY, impl_->viewAxisZ);
    impl_->boundingBoxDrag = true;
    impl_->dragScaleAxes = scaleAxes;
    impl_->dragScaleSigns = scaleSigns;
    impl_->dragStartBoundingBoxHandlePoint = boundingBoxHandlePointFor(
        boundingBoxMin_, boundingBoxMax_, impl_->dragStartPosition,
        impl_->dragStartScale, basis, scaleAxes, scaleSigns);
    impl_->dragPlaneNormal = (legacyRay.origin -
                              impl_->dragStartBoundingBoxHandlePoint)
                                 .normalized();
    if (impl_->dragPlaneNormal.lengthSquared() < 0.01f) {
        impl_->dragPlaneNormal = QVector3D(0.0f, 0.0f, 1.0f);
    }
    QVector3D hit;
    if (impl_->intersectRayPlane(legacyRay,
                                 impl_->dragStartBoundingBoxHandlePoint,
                                 impl_->dragPlaneNormal, hit)) {
        impl_->dragStartHitPoint = hit;
    } else {
        impl_->dragStartHitPoint = impl_->dragStartBoundingBoxHandlePoint;
    }
}

void Artifact3DGizmo::updateDrag(const WorldRay& worldRay) {
    const Ray ray = legacyRayFromWorldRay(worldRay);
    if (activeAxis_ == GizmoAxis::None) return;
    const QVector3D localBoundsMin =
        ArtifactCore::Coordinates::toQVector3D(boundingBoxMin_);
    const QVector3D localBoundsMax =
        ArtifactCore::Coordinates::toQVector3D(boundingBoxMax_);

    // AnchorPoint moves the anchor within the camera-facing plane captured at
    // beginDrag.  The delta is measured from the recorded start hit, not
    // accumulated, so a frame that drops a pointer sample cannot drift.  The
    // controller converts it into layer-local anchor coordinates; the gizmo
    // itself keeps position untouched because the anchor is not the origin.
    if (activeAxis_ == GizmoAxis::Anchor) {
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartHitPoint,
                                     impl_->dragPlaneNormal, hit)) {
            impl_->anchorDragDelta =
                ArtifactCore::Coordinates::worldVectorFromQVector3D(
                    hit - impl_->dragStartHitPoint);
        } else {
            impl_->anchorDragDelta = {};
        }
        impl_->firstDrag = false;
        return;
    }

    const QVector3D axisDir = impl_->dragAxisDirection;

    const auto applyBoundingBoxScale = [&](const QVector3D& delta,
                                           bool numericInput,
                                           float numericFactor) {
        const GizmoBasis basis = gizmoBasisFor(
            impl_->dragStartRotation, space_, impl_->localAxisX,
            impl_->localAxisY, impl_->localAxisZ, impl_->hasLocalBasis,
            impl_->viewAxisX, impl_->viewAxisY, impl_->viewAxisZ);
        const QVector3D basisAxes[] = {basis.x, basis.y, basis.z};
        const float startDimensions[] = {
            std::abs((localBoundsMax.x() - localBoundsMin.x()) *
                     impl_->dragStartScale.x()),
            std::abs((localBoundsMax.y() - localBoundsMin.y()) *
                     impl_->dragStartScale.y()),
            std::abs((localBoundsMax.z() - localBoundsMin.z()) *
                     impl_->dragStartScale.z())};
        QVector3D factors(1.0f, 1.0f, 1.0f);
        for (int i = 0; i < 3; ++i) {
            if (impl_->dragScaleAxes[i] <= 0.5f) {
                continue;
            }
            const QVector3D axis = basisAxes[i].normalized();
            const float halfDimension = std::max(
                startDimensions[i] * 0.5f, kScaleDivisionEpsilon);
            float factor = numericInput
                ? numericFactor
                : 1.0f + QVector3D::dotProduct(
                    delta, axis * impl_->dragScaleSigns[i]) / halfDimension;
            if (!numericInput && fineAdjustment_) {
                factor = 1.0f + (factor - 1.0f) * 0.1f;
            }
            factors[i] = std::max(kMinimumScale, factor);
        }

        // Corners scale uniformly; Shift also keeps edge dimensions proportional.
        const bool cornerHandle = impl_->dragScaleAxes.x() > 0.5f &&
            impl_->dragScaleAxes.y() > 0.5f && impl_->dragScaleAxes.z() > 0.5f;
        if (!numericInput && (cornerHandle || fineAdjustment_) &&
            impl_->dragScaleAxes.x() + impl_->dragScaleAxes.y() +
                    impl_->dragScaleAxes.z() > 1.5f) {
            float uniformFactor = 1.0f;
            float largestDelta = -1.0f;
            for (int i = 0; i < 3; ++i) {
                if (impl_->dragScaleAxes[i] <= 0.5f) continue;
                const float distance = std::abs(factors[i] - 1.0f);
                if (distance > largestDelta) {
                    largestDelta = distance;
                    uniformFactor = factors[i];
                }
            }
            for (int i = 0; i < 3; ++i) {
                if (impl_->dragScaleAxes[i] > 0.5f) factors[i] = uniformFactor;
            }
        }

        const QVector3D localCenter = (localBoundsMin + localBoundsMax) * 0.5f;
        const QVector3D localHalf = (localBoundsMax - localBoundsMin) * 0.5f;
        QVector3D newScale = impl_->dragStartScale;
        QVector3D centerShift;
        for (int i = 0; i < 3; ++i) {
            if (impl_->dragScaleAxes[i] <= 0.5f) continue;
            const float start = impl_->dragStartScale[i];
            float resolved = start * factors[i];
            if (snapEnabled_) {
                resolved = snapInteractionValue(resolved, kScaleSnap, true);
            }
            const float sign = std::abs(resolved) > kMinimumScale
                ? (resolved < 0.0f ? -1.0f : 1.0f)
                : (start < 0.0f ? -1.0f : 1.0f);
            newScale[i] = sign * std::max(kMinimumScale, std::abs(resolved));
            // Keep the opposite local face fixed. This also handles meshes
            // whose bounds are not centered around the layer transform origin.
            const float fixedLocal = localCenter[i] -
                localHalf[i] * impl_->dragScaleSigns[i];
            centerShift += basisAxes[i].normalized() *
                (fixedLocal * (start - newScale[i]));
        }
        impl_->position = impl_->dragStartPosition + centerShift;
        impl_->scale = newScale;
    };

    if (impl_->numericInputActive) {
        const float value = impl_->numericInput;
        if (mode_ == GizmoMode::Move) {
            QVector3D direction = axisDir;
            if (activeAxis_ == GizmoAxis::Screen) {
                direction = impl_->position - impl_->dragStartPosition;
                if (direction.lengthSquared() <= kIntersectionEpsilon) {
                    const GizmoBasis basis = gizmoBasisFor(
                        impl_->dragStartRotation, space_, impl_->localAxisX,
                        impl_->localAxisY, impl_->localAxisZ,
                        impl_->hasLocalBasis, impl_->viewAxisX,
                        impl_->viewAxisY, impl_->viewAxisZ);
                    direction = basis.x;
                }
                direction.normalize();
            }
            impl_->position = impl_->dragStartPosition + direction * value;
        } else if (mode_ == GizmoMode::Rotate) {
            impl_->rotation = impl_->dragStartRotation;
            if (activeAxis_ == GizmoAxis::X) {
                impl_->rotation.setX(impl_->dragStartRotation.x() + value);
            } else if (activeAxis_ == GizmoAxis::Y) {
                impl_->rotation.setY(impl_->dragStartRotation.y() + value);
            } else if (activeAxis_ == GizmoAxis::Z) {
                impl_->rotation.setZ(impl_->dragStartRotation.z() + value);
            } else {
                impl_->rotation += axisDir * value;
            }
            if (boundingBoxEnabled_ && axisDir.lengthSquared() >
                    kIntersectionEpsilon) {
                const ArtifactCore::Units::Degrees numericDelta{value};
                const ArtifactCore::Units::Degrees pivotDelta = snapEnabled_
                    ? snapInteractionValue(numericDelta, kRotationSnapDegrees,
                                           true)
                    : numericDelta;
                const QQuaternion pivotRotation =
                    QQuaternion::fromAxisAndAngle(axisDir.normalized(),
                                                  pivotDelta.value);
                impl_->position = impl_->dragStartInteractionCenter +
                    pivotRotation.rotatedVector(
                        impl_->dragStartPosition - impl_->dragStartInteractionCenter);
            }
        } else if (mode_ == GizmoMode::Scale) {
            if (impl_->boundingBoxDrag) {
                applyBoundingBoxScale(QVector3D(), true, value);
                return;
            }
            const auto scaled = [value](float start) {
                const float result = start * value;
                if (std::abs(result) >= kMinimumScale) return result;
                return (result < 0.0f ? -1.0f : 1.0f) * kMinimumScale;
            };
            impl_->scale = impl_->dragStartScale;
            if (activeAxis_ == GizmoAxis::X) {
                impl_->scale.setX(scaled(impl_->dragStartScale.x()));
            } else if (activeAxis_ == GizmoAxis::Y) {
                impl_->scale.setY(scaled(impl_->dragStartScale.y()));
            } else if (activeAxis_ == GizmoAxis::Z) {
                impl_->scale.setZ(scaled(impl_->dragStartScale.z()));
            } else {
                impl_->scale.setX(scaled(impl_->dragStartScale.x()));
                impl_->scale.setY(scaled(impl_->dragStartScale.y()));
                if (depthEnabled_ && !impl_->numericPlanarScale) {
                    impl_->scale.setZ(scaled(impl_->dragStartScale.z()));
                }
            }
        }
        return;
    }

    if (impl_->boundingBoxDrag && mode_ == GizmoMode::Scale) {
        QVector3D hit;
        if (impl_->intersectRayPlane(
                ray, impl_->dragStartBoundingBoxHandlePoint,
                impl_->dragPlaneNormal, hit)) {
            applyBoundingBoxScale(hit - impl_->dragStartHitPoint, false, 1.0f);
        }
        return;
    }

    if (isPlaneHandle(activeAxis_)) {
        const GizmoBasis basis = gizmoBasisFor(
            impl_->dragStartRotation, space_, impl_->localAxisX,
            impl_->localAxisY, impl_->localAxisZ, impl_->hasLocalBasis,
            impl_->viewAxisX, impl_->viewAxisY, impl_->viewAxisZ);
        const auto frame = planeHandleFrameFor(activeAxis_, basis);
        QVector3D hit;
        if (!impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                      frame.normal, hit)) {
            return;
        }

        const QVector3D delta = hit - impl_->dragStartHitPoint;
        const QVector3D adjustedDelta = fineAdjustment_ ? delta * 0.1f : delta;
        if (mode_ == GizmoMode::Scale) {
            const float factorU = std::max(
                kMinimumScale,
                1.0f + QVector3D::dotProduct(adjustedDelta, frame.u) /
                           std::max(impl_->currentScale, kScaleDivisionEpsilon));
            const float factorV = std::max(
                kMinimumScale,
                1.0f + QVector3D::dotProduct(adjustedDelta, frame.v) /
                           std::max(impl_->currentScale, kScaleDivisionEpsilon));
            QVector3D newScale = impl_->dragStartScale;
            if (activeAxis_ == GizmoAxis::XY) {
                newScale.setX(std::max(kMinimumScale, impl_->dragStartScale.x() * factorU));
                newScale.setY(std::max(kMinimumScale, impl_->dragStartScale.y() * factorV));
            } else if (activeAxis_ == GizmoAxis::XZ) {
                newScale.setX(std::max(kMinimumScale, impl_->dragStartScale.x() * factorU));
                newScale.setZ(std::max(kMinimumScale, impl_->dragStartScale.z() * factorV));
            } else if (activeAxis_ == GizmoAxis::YZ) {
                newScale.setY(std::max(kMinimumScale, impl_->dragStartScale.y() * factorU));
                newScale.setZ(std::max(kMinimumScale, impl_->dragStartScale.z() * factorV));
            }
            if (snapEnabled_) {
                newScale.setX(std::max(kMinimumScale, snapInteractionValue(newScale.x(), kScaleSnap, true)));
                newScale.setY(std::max(kMinimumScale, snapInteractionValue(newScale.y(), kScaleSnap, true)));
                newScale.setZ(std::max(kMinimumScale, snapInteractionValue(newScale.z(), kScaleSnap, true)));
            }
            impl_->scale = newScale;
        } else {
            impl_->position = impl_->dragStartPosition
                            + frame.u * QVector3D::dotProduct(adjustedDelta, frame.u)
                            + frame.v * QVector3D::dotProduct(adjustedDelta, frame.v);
            if (snapEnabled_) {
                impl_->position.setX(snapInteractionValue(
                    impl_->position.x(), translationSnapIncrement_, true));
                impl_->position.setY(snapInteractionValue(
                    impl_->position.y(), translationSnapIncrement_, true));
                impl_->position.setZ(snapInteractionValue(
                    impl_->position.z(), translationSnapIncrement_, true));
            }
        }
        return;
    }

    if (mode_ == GizmoMode::Move && activeAxis_ == GizmoAxis::Screen) {
        QVector3D hit;
        if (!impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                      impl_->dragPlaneNormal, hit)) {
            return;
        }
        const QVector3D delta = fineAdjustment_ ? (hit - impl_->dragStartHitPoint) * 0.1f
                                                : (hit - impl_->dragStartHitPoint);
        impl_->position = impl_->dragStartPosition + delta;
        if (snapEnabled_) {
            impl_->position.setX(snapInteractionValue(
                impl_->position.x(), translationSnapIncrement_, true));
            impl_->position.setY(snapInteractionValue(
                impl_->position.y(), translationSnapIncrement_, true));
            impl_->position.setZ(snapInteractionValue(
                impl_->position.z(), translationSnapIncrement_, true));
        }
        return;
    }

    if (mode_ == GizmoMode::Move) {
        if (axisDir.isNull()) {
            return;
        }
        if (!depthEnabled_ && activeAxis_ == GizmoAxis::Z) {
            return;
        }
        const QVector3D viewDir = impl_->dragPlaneNormal;
        QVector3D planeNormal = QVector3D::crossProduct(
            QVector3D::crossProduct(viewDir, axisDir), axisDir).normalized();
        if (planeNormal.lengthSquared() < 0.01f) {
            QVector3D other = (std::abs(axisDir.y()) > 0.9f) ? QVector3D(1, 0, 0) : QVector3D(0, 1, 0);
            planeNormal = QVector3D::crossProduct(axisDir, other).normalized();
        }
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                     planeNormal, hit)) {
            float projectT = QVector3D::dotProduct(hit - impl_->dragStartHitPoint, axisDir);
            if (fineAdjustment_) projectT *= 0.1f;
            impl_->position = impl_->dragStartPosition + axisDir * projectT;
            if (snapEnabled_) {
                impl_->position.setX(snapInteractionValue(
                    impl_->position.x(), translationSnapIncrement_, true));
                impl_->position.setY(snapInteractionValue(
                    impl_->position.y(), translationSnapIncrement_, true));
                impl_->position.setZ(snapInteractionValue(
                    impl_->position.z(), translationSnapIncrement_, true));
            }
        }
    }
    else if (mode_ == GizmoMode::Rotate) {
        QVector3D hit;
        if (impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                     axisDir, hit)) {
            QVector3D dir = (hit - impl_->dragStartInteractionCenter).normalized();
            const auto [tangent, bitangent] = ringBasisForNormal(axisDir);
            
            float x = QVector3D::dotProduct(dir, tangent);
            float y = QVector3D::dotProduct(dir, bitangent);
            const ArtifactCore::Units::Degrees currentAngle =
                ArtifactCore::Units::toDegrees(
                    ArtifactCore::Units::Radians{std::atan2(y, x)});
            ArtifactCore::Units::Degrees delta =
                currentAngle - impl_->dragStartAngle;
            if (fineAdjustment_) delta = delta * 0.1f;
            const float deltaDegrees = delta.value;
            
            QVector3D rot = impl_->dragStartRotation;
            if (activeAxis_ == GizmoAxis::X) rot.setX(rot.x() + deltaDegrees);
            else if (activeAxis_ == GizmoAxis::Y) rot.setY(rot.y() + deltaDegrees);
            else if (activeAxis_ == GizmoAxis::Z) rot.setZ(rot.z() + deltaDegrees);
            else if (activeAxis_ == GizmoAxis::Screen) rot += axisDir * deltaDegrees;
            if (snapEnabled_) {
                rot.setX(snapInteractionValue(
                             ArtifactCore::Units::Degrees{rot.x()},
                             kRotationSnapDegrees, true).value);
                rot.setY(snapInteractionValue(
                             ArtifactCore::Units::Degrees{rot.y()},
                             kRotationSnapDegrees, true).value);
                rot.setZ(snapInteractionValue(
                             ArtifactCore::Units::Degrees{rot.z()},
                             kRotationSnapDegrees, true).value);
            }
            impl_->rotation = rot;
            if (boundingBoxEnabled_ && axisDir.lengthSquared() >
                    kIntersectionEpsilon) {
                const ArtifactCore::Units::Degrees pivotDelta = snapEnabled_
                    ? snapInteractionValue(delta, kRotationSnapDegrees, true)
                    : delta;
                const QQuaternion pivotRotation =
                    QQuaternion::fromAxisAndAngle(axisDir.normalized(),
                                                  pivotDelta.value);
                impl_->position = impl_->dragStartInteractionCenter +
                    pivotRotation.rotatedVector(
                        impl_->dragStartPosition - impl_->dragStartInteractionCenter);
            }
        }
    } else if (mode_ == GizmoMode::Scale) {
        if (!depthEnabled_ && activeAxis_ == GizmoAxis::Z) {
            return;
        }
        const QVector3D viewDir = impl_->dragPlaneNormal;
        QVector3D planeNormal = (activeAxis_ == GizmoAxis::Screen)
            ? viewDir
            : QVector3D::crossProduct(
                  QVector3D::crossProduct(viewDir, axisDir), axisDir).normalized();
        if (planeNormal.lengthSquared() < 0.01f) {
            QVector3D fallback = (std::abs(viewDir.y()) > 0.9f) ? QVector3D(1, 0, 0) : QVector3D(0, 1, 0);
            planeNormal = (activeAxis_ == GizmoAxis::Screen)
                ? viewDir
                : QVector3D::crossProduct(axisDir, fallback).normalized();
        }

        QVector3D hit;
        if (!impl_->intersectRayPlane(ray, impl_->dragStartInteractionCenter,
                                      planeNormal, hit)) {
            return;
        }

        QVector3D newScale = impl_->dragStartScale;
        const auto clampSignedScale = [](float value, float fallbackSign) {
            if (std::abs(value) >= kMinimumScale) {
                return value;
            }
            const float sign = std::abs(value) > kScaleDivisionEpsilon
                ? (value < 0.0f ? -1.0f : 1.0f)
                : (fallbackSign < 0.0f ? -1.0f : 1.0f);
            return sign * kMinimumScale;
        };
        if (activeAxis_ == GizmoAxis::X) {
            const float delta = QVector3D::dotProduct(hit - impl_->dragStartHitPoint, axisDir);
            const float factor = 1.0f +
                (fineAdjustment_ ? delta * 0.1f : delta) /
                    impl_->dragReferenceScale;
            newScale.setX(clampSignedScale(
                impl_->dragStartScale.x() * factor,
                impl_->dragStartScale.x()));
            if (snapEnabled_) newScale.setX(clampSignedScale(
                snapInteractionValue(newScale.x(), kScaleSnap, true),
                impl_->dragStartScale.x()));
        } else if (activeAxis_ == GizmoAxis::Y) {
            const float delta = QVector3D::dotProduct(hit - impl_->dragStartHitPoint, axisDir);
            const float factor = 1.0f +
                (fineAdjustment_ ? delta * 0.1f : delta) /
                    impl_->dragReferenceScale;
            newScale.setY(clampSignedScale(
                impl_->dragStartScale.y() * factor,
                impl_->dragStartScale.y()));
            if (snapEnabled_) newScale.setY(clampSignedScale(
                snapInteractionValue(newScale.y(), kScaleSnap, true),
                impl_->dragStartScale.y()));
        } else if (activeAxis_ == GizmoAxis::Z) {
            const float delta = QVector3D::dotProduct(hit - impl_->dragStartHitPoint, axisDir);
            const float factor = 1.0f +
                (fineAdjustment_ ? delta * 0.1f : delta) /
                    impl_->dragReferenceScale;
            newScale.setZ(clampSignedScale(
                impl_->dragStartScale.z() * factor,
                impl_->dragStartScale.z()));
            if (snapEnabled_) newScale.setZ(clampSignedScale(
                snapInteractionValue(newScale.z(), kScaleSnap, true),
                impl_->dragStartScale.z()));
        } else if (activeAxis_ == GizmoAxis::Screen) {
            float rawFactor = 1.0f;
            if (!fullModeDrag_) {
                const auto [screenRight, screenUp] =
                    ringBasisForNormal(viewDir);
                const QVector3D dragDirection =
                    (screenRight + screenUp).normalized();
                const float dragDistance = QVector3D::dotProduct(
                    hit - impl_->dragStartHitPoint, dragDirection);
                rawFactor = 1.0f + dragDistance /
                    std::max(impl_->currentScale, kScaleDivisionEpsilon);
            } else {
                const QVector3D startVector =
                    impl_->dragStartHitPoint - impl_->dragStartPosition;
                const QVector3D currentVector =
                    hit - impl_->dragStartPosition;
                const float startLengthSquared = std::max(
                    startVector.lengthSquared(),
                    kScaleDivisionEpsilon * kScaleDivisionEpsilon);
                rawFactor =
                    QVector3D::dotProduct(currentVector, startVector) /
                    startLengthSquared;
            }
            const float factor = fineAdjustment_
                ? 1.0f + (rawFactor - 1.0f) * 0.1f
                : rawFactor;
            newScale.setX(clampSignedScale(
                impl_->dragStartScale.x() * factor,
                impl_->dragStartScale.x()));
            newScale.setY(clampSignedScale(
                impl_->dragStartScale.y() * factor,
                impl_->dragStartScale.y()));
            if (depthEnabled_) {
                newScale.setZ(clampSignedScale(
                    impl_->dragStartScale.z() * factor,
                    impl_->dragStartScale.z()));
            }
            if (snapEnabled_) {
                newScale.setX(clampSignedScale(
                    snapInteractionValue(newScale.x(), kScaleSnap, true),
                    impl_->dragStartScale.x()));
                newScale.setY(clampSignedScale(
                    snapInteractionValue(newScale.y(), kScaleSnap, true),
                    impl_->dragStartScale.y()));
                if (depthEnabled_) {
                    newScale.setZ(clampSignedScale(
                        snapInteractionValue(newScale.z(), kScaleSnap, true),
                        impl_->dragStartScale.z()));
                }
            }
        } else {
            return;
        }
        impl_->scale = newScale;
    }
}

void Artifact3DGizmo::constrainDrag(GizmoAxis axis, const WorldRay& currentRay) {
    if (activeAxis_ == GizmoAxis::None || axis == GizmoAxis::None ||
        axis == activeAxis_) {
        return;
    }
    const WorldRay originalStartRay = impl_->dragStartRay;
    const QVector3D originalStartPosition = impl_->dragStartPosition;
    const QVector3D originalStartRotation = impl_->dragStartRotation;
    const QVector3D originalStartScale = impl_->dragStartScale;
    const QVector3D originalScaleSigns = hoverScaleSigns_;
    const bool preserveBoundingBoxScale = impl_->boundingBoxDrag;
    impl_->position = originalStartPosition;
    impl_->rotation = originalStartRotation;
    impl_->scale = originalStartScale;
    activeAxis_ = GizmoAxis::None;
    activeOperation_ = GizmoOperation::None;
    if (preserveBoundingBoxScale) {
        beginDrag(axis, originalStartRay, originalScaleSigns);
    } else {
        beginDrag(axis, originalStartRay);
    }
    updateDrag(currentRay);
}

void Artifact3DGizmo::setNumericInput(ArtifactCore::Units::WorldLength value) {
    if (mode_ != GizmoMode::Move || !std::isfinite(value.value)) return;
    impl_->numericInput = value.value;
    impl_->numericInputActive = true;
    impl_->numericPlanarScale = false;
}

void Artifact3DGizmo::setNumericInput(ArtifactCore::Units::Degrees value) {
    if (mode_ != GizmoMode::Rotate || !std::isfinite(value.value)) return;
    impl_->numericInput = value.value;
    impl_->numericInputActive = true;
    impl_->numericPlanarScale = false;
}

void Artifact3DGizmo::setNumericInput(ArtifactCore::Units::ScaleFactor factor) {
    if (mode_ != GizmoMode::Scale || !std::isfinite(factor.value)) return;
    impl_->numericInput = factor.value;
    impl_->numericInputActive = true;
    impl_->numericPlanarScale = false;
}

void Artifact3DGizmo::setNumericPlanarScaleInput(
    ArtifactCore::Units::ScaleFactor factor) {
    if (mode_ != GizmoMode::Scale || !std::isfinite(factor.value)) return;
    impl_->numericInput = factor.value;
    impl_->numericInputActive = true;
    impl_->numericPlanarScale = true;
}

void Artifact3DGizmo::clearNumericInput() {
    impl_->numericInputActive = false;
    impl_->numericPlanarScale = false;
}

bool Artifact3DGizmo::isBoundingBoxDragging() const {
    return impl_->boundingBoxDrag;
}

void Artifact3DGizmo::endDrag() {
    impl_->numericInputActive = false;
    impl_->numericPlanarScale = false;
    impl_->boundingBoxDrag = false;
    impl_->dragScaleAxes = QVector3D();
    impl_->dragScaleSigns = QVector3D(1.0f, 1.0f, 1.0f);
    impl_->anchorDragDelta = {};
    activeAxis_ = GizmoAxis::None;
    activeOperation_ = GizmoOperation::None;
    if (fullModeDrag_) {
        mode_ = GizmoMode::Full;
        fullModeDrag_ = false;
    }
}

ArtifactCore::Coordinates::WorldVector3 Artifact3DGizmo::anchorDragDelta() const {
    return impl_->anchorDragDelta;
}

void Artifact3DGizmo::draw(ArtifactIRenderer* renderer, const QMatrix4x4& view, const QMatrix4x4& proj, float viewportWidth, float viewportHeight) {
    if (!renderer) return;

    const bool compactFull = mode_ == GizmoMode::Full || fullModeDrag_;

    const QVector4D viewPos = view * QVector4D(impl_->position, 1.0f);
    const float distance = std::abs(viewPos.z());
    const bool orthographic = std::abs(proj(3, 3) - 1.0f) < 0.001f;
    // The front orthographic camera carries zoom in its projection, not
    // its view basis. Compensate the viewport zoom to keep handles fixed-size.
    const float zoom = std::max(renderer->getZoom(), 0.001f);
    const float contrastScale = Accessibility::contrastScale();
    // Keep the manipulator compact while preserving its existing world-space
    // hit-test contract. Orthographic view compensates for viewport zoom;
    // perspective view already derives its screen-space size from distance.
    impl_->currentScale = (orthographic
        ? 72.0f / zoom
        : std::max(distance * 0.14f, 0.1f)) * std::max(impl_->displayScale, 0.05f);

    const bool rotate2D = !depthEnabled_ && mode_ == GizmoMode::Rotate &&
        !compactFull && !impl_->drawingFullOverlay;
    if (rotate2D && viewportHeight > 0.0f) {
        // Projection-derived world units per pixel: independent of layer scale
        // and of whether zoom lives in the view or projection matrix.
        const QVector4D clip = proj * viewPos;
        const float pixelsPerUnit = std::abs(proj(1, 1)) * viewportHeight * 0.5f /
            std::max(std::abs(clip.w()), 0.0001f);
        if (pixelsPerUnit > 0.0001f) {
            impl_->currentScale = kRotate2DRadiusPixels /
                (kDedicatedRotateAxisRadiusScale * pixelsPerUnit);
        }
    }

    const float s = impl_->currentScale;

    // Gizmos own only the 3D primitive camera, not the canvas input mapping.
    renderer->setGizmoCameraMatrices(view, proj);

    auto clamp01 = [](float v) {
        return std::clamp(v, 0.0f, 1.0f);
    };
    auto tintColor = [&](const FloatColor& baseColor, float boost, float alpha) {
        return FloatColor{
            clamp01(baseColor.r() * boost + 0.04f),
            clamp01(baseColor.g() * boost + 0.04f),
            clamp01(baseColor.b() * boost + 0.04f),
            clamp01(alpha)
        };
    };
    auto getAxisCoreColor = [&](GizmoAxis axis, const FloatColor& baseColor) {
        if (activeAxis_ == axis || hoverAxis_ == axis) {
            return FloatColor{1.0f, 0.72f, 0.12f, 1.0f};
        }
        if (activeAxis_ != GizmoAxis::None) {
            return tintColor(baseColor, 0.58f, 0.42f);
        }
        return tintColor(baseColor, 0.96f, 0.96f);
    };
    auto getAxisShadowColor = [&](GizmoAxis axis, const FloatColor& baseColor) {
        if (activeAxis_ == axis) {
            return FloatColor{0.0f, 0.0f, 0.0f, 0.56f};
        }
        if (hoverAxis_ == axis) {
            return FloatColor{0.0f, 0.0f, 0.0f, 0.42f};
        }
        if (activeAxis_ != GizmoAxis::None) {
            return FloatColor{0.0f, 0.0f, 0.0f, 0.24f};
        }
        (void)baseColor;
        return FloatColor{0.0f, 0.0f, 0.0f, 0.34f};
    };

    const GizmoBasis basis = gizmoBasisFor(
        impl_->rotation, space_, impl_->localAxisX, impl_->localAxisY,
        impl_->localAxisZ, impl_->hasLocalBasis, impl_->viewAxisX,
        impl_->viewAxisY, impl_->viewAxisZ);
    const QVector3D interactionCenter = interactionCenterFor(
        boundingBoxMin_, boundingBoxMax_, boundingBoxEnabled_, impl_->position,
        impl_->scale, basis);
    const Detail::float3 center = {interactionCenter.x(), interactionCenter.y(),
                                   interactionCenter.z()};
    const QVector3D axisX = axisDirectionFor(GizmoAxis::X, basis);
    const QVector3D axisY = axisDirectionFor(GizmoAxis::Y, basis);
    const QVector3D axisZ = axisDirectionFor(GizmoAxis::Z, basis);
    const QVector3D cameraForward = cameraForwardForView(view);
    const auto [cameraRight, cameraUp] = ringBasisForNormal(cameraForward);
    const bool dedicatedMovePass =
        mode_ == GizmoMode::Move && !impl_->drawingFullOverlay &&
        !fullModeDrag_;
    const bool dedicatedRotatePass =
        mode_ == GizmoMode::Rotate && !impl_->drawingFullOverlay &&
        !fullModeDrag_;
    const bool dedicatedScalePass =
        mode_ == GizmoMode::Scale && !impl_->drawingFullOverlay &&
        !fullModeDrag_;

    auto toFloat3 = [](const QVector3D& v) -> Detail::float3 {
        return {v.x(), v.y(), v.z()};
    };

    // AnchorPoint draws one crosshair and nothing else.  Returning here keeps
    // the axis / plane / ring code below unreachable for this mode, so the
    // anchor can never be confused with a translation handle.
    if (mode_ == GizmoMode::AnchorPoint) {
        const bool active = activeAxis_ == GizmoAxis::Anchor;
        const bool hovered = hoverAxis_ == GizmoAxis::Anchor;
        const FloatColor core = active
            ? FloatColor{1.0f, 0.72f, 0.12f, 1.0f}
            : (hovered ? FloatColor{1.0f, 0.90f, 0.55f, 1.0f}
                       : FloatColor{0.90f, 0.94f, 1.0f, 0.96f});
        const FloatColor halo = active
            ? FloatColor{0.0f, 0.0f, 0.0f, 0.60f}
            : FloatColor{0.0f, 0.0f, 0.0f, 0.34f};
        const float half = s * (kAnchorHandleHalfSizePixels / 64.0f);
        const float gap = half * 0.42f;
        // The renderer exposes no point primitive, so the anchor core is a
        // degenerate pair of quads; arms are short lines drawn halo-then-core
        // so the crosshair stays readable over any backdrop.
        const QVector3D centerPoint = impl_->position;
        const auto arm = [&](const QVector3D& dir) {
            renderer->draw3DLine(toFloat3(centerPoint + dir * gap),
                                 toFloat3(centerPoint + dir * half), halo);
            renderer->draw3DLine(toFloat3(centerPoint + dir * gap),
                                 toFloat3(centerPoint + dir * half), core);
        };
        arm(cameraRight);
        arm(cameraUp);
        const float dot = half * 0.18f;
        renderer->draw3DQuad(
            toFloat3(centerPoint - cameraRight * dot - cameraUp * dot),
            toFloat3(centerPoint + cameraRight * dot - cameraUp * dot),
            toFloat3(centerPoint + cameraRight * dot + cameraUp * dot),
            toFloat3(centerPoint - cameraRight * dot + cameraUp * dot), core);
        return;
    }

    auto drawScaleSquare = [&](const QVector3D& point, float half, const FloatColor& color, bool selected) {
        const auto quad = [&](float size, const FloatColor& fill) {
            renderer->draw3DQuad(toFloat3(point - cameraRight*size - cameraUp*size),
                toFloat3(point + cameraRight*size - cameraUp*size),
                toFloat3(point + cameraRight*size + cameraUp*size),
                toFloat3(point - cameraRight*size + cameraUp*size), fill);
        };
        quad(half * 1.22f, selected ? FloatColor{0.96f,0.97f,1.0f,1.0f} : FloatColor{0.08f,0.09f,0.11f,0.85f});
        quad(half, color);
    };

    auto drawPlaneHandle = [&](GizmoAxis axis) {
        if (!depthEnabled_ && axis != GizmoAxis::XY) {
            return;
        }
        const PlaneHandleGeometry geom =
            planeHandleGeometryFor(axis, interactionCenter, s, basis);
        if (geom.frame.normal.isNull()) {
            return;
        }

        const FloatColor baseColor = planeBaseColorFor(axis);
        const FloatColor shadowColor = getAxisShadowColor(axis, baseColor);
        const FloatColor coreColor = getAxisCoreColor(axis, baseColor);
        const FloatColor fillColor{
            clamp01(baseColor.r() * 0.72f + 0.10f),
            clamp01(baseColor.g() * 0.72f + 0.10f),
            clamp01(baseColor.b() * 0.72f + 0.10f),
            activeAxis_ == axis
                ? 0.42f
                : (hoverAxis_ == axis ? 0.34f
                                      : ((dedicatedMovePass || dedicatedScalePass)
                                             ? 0.17f
                                             : 0.24f))
        };

        const QVector3D shadowCorner = geom.corner - geom.frame.u * std::max(geom.size * 0.11f, 1.0f) - geom.frame.v * std::max(geom.size * 0.11f, 1.0f);
        const float shadowSize = geom.size * 1.08f;
        const QVector3D shadowP1 = shadowCorner + geom.frame.u * shadowSize;
        const QVector3D shadowP2 = shadowP1 + geom.frame.v * shadowSize;
        const QVector3D shadowP3 = shadowCorner + geom.frame.v * shadowSize;

        const QVector3D coreP0 = geom.corner;
        const QVector3D coreP1 = coreP0 + geom.frame.u * geom.size;
        const QVector3D coreP2 = coreP1 + geom.frame.v * geom.size;
        const QVector3D coreP3 = coreP0 + geom.frame.v * geom.size;

        renderer->draw3DQuad(toFloat3(shadowCorner), toFloat3(shadowP1), toFloat3(shadowP2), toFloat3(shadowP3), shadowColor);
        renderer->draw3DQuad(toFloat3(coreP0), toFloat3(coreP1), toFloat3(coreP2), toFloat3(coreP3), fillColor);
        const float outlineThickness =
            ((dedicatedMovePass || dedicatedScalePass) ? 0.82f : 1.0f) *
            contrastScale;
        renderer->drawGizmoLine(toFloat3(coreP0), toFloat3(coreP1), coreColor, outlineThickness);
        renderer->drawGizmoLine(toFloat3(coreP1), toFloat3(coreP2), coreColor, outlineThickness);
        renderer->drawGizmoLine(toFloat3(coreP2), toFloat3(coreP3), coreColor, outlineThickness);
        renderer->drawGizmoLine(toFloat3(coreP3), toFloat3(coreP0), coreColor, outlineThickness);
    };

    auto drawAxisArrow = [&](GizmoAxis axis,
                             const Detail::float3& start,
                             const Detail::float3& end,
                             float size) {
        const FloatColor baseColor = axisBaseColorFor(axis);
        const FloatColor shadowColor = getAxisShadowColor(axis, baseColor);
        const FloatColor coreColor = getAxisCoreColor(axis, baseColor);
        renderer->drawGizmoArrow(start, end, shadowColor, size * 1.18f * contrastScale);
        renderer->drawGizmoArrow(start, end, coreColor, size * contrastScale);
    };
    auto drawMoveCenterHandle = [&]() {
        const float halfSize = s * kMoveCenterHalfSizeScale;
        const float shadowHalfSize = halfSize * 1.18f;
        const auto corner = [&](float right, float up) {
            return interactionCenter + cameraRight * right + cameraUp * up;
        };
        const QVector3D shadow0 = corner(-shadowHalfSize, -shadowHalfSize);
        const QVector3D shadow1 = corner(shadowHalfSize, -shadowHalfSize);
        const QVector3D shadow2 = corner(shadowHalfSize, shadowHalfSize);
        const QVector3D shadow3 = corner(-shadowHalfSize, shadowHalfSize);
        const QVector3D core0 = corner(-halfSize, -halfSize);
        const QVector3D core1 = corner(halfSize, -halfSize);
        const QVector3D core2 = corner(halfSize, halfSize);
        const QVector3D core3 = corner(-halfSize, halfSize);
        const FloatColor baseColor{0.94f, 0.94f, 0.96f, 0.96f};
        const FloatColor coreColor =
            getAxisCoreColor(GizmoAxis::Screen, baseColor);
        const FloatColor fillColor{
            coreColor.r(), coreColor.g(), coreColor.b(),
            activeAxis_ == GizmoAxis::Screen
                ? 0.92f
                : (hoverAxis_ == GizmoAxis::Screen ? 0.82f : 0.68f)};
        renderer->draw3DQuad(toFloat3(shadow0), toFloat3(shadow1),
                             toFloat3(shadow2), toFloat3(shadow3),
                             FloatColor{0.0f, 0.0f, 0.0f, 0.48f});
        renderer->draw3DQuad(toFloat3(core0), toFloat3(core1),
                             toFloat3(core2), toFloat3(core3), fillColor);
        renderer->drawGizmoLine(toFloat3(core0), toFloat3(core1), coreColor,
                                0.9f * contrastScale);
        renderer->drawGizmoLine(toFloat3(core1), toFloat3(core2), coreColor,
                                0.9f * contrastScale);
        renderer->drawGizmoLine(toFloat3(core2), toFloat3(core3), coreColor,
                                0.9f * contrastScale);
        renderer->drawGizmoLine(toFloat3(core3), toFloat3(core0), coreColor,
                                0.9f * contrastScale);
    };
    auto drawAxisRing = [&](GizmoAxis axis,
                            const Detail::float3& centerPos,
                            const Detail::float3& normal,
                            float radius,
                            const FloatColor& baseColor,
                            float thickness = 1.0f) {
        const FloatColor shadowColor = getAxisShadowColor(axis, baseColor);
        const FloatColor coreColor = getAxisCoreColor(axis, baseColor);
        renderer->drawGizmoRing(centerPos, normal, radius * 1.02f, shadowColor, thickness * 1.30f * contrastScale);
        renderer->drawGizmoRing(centerPos, normal, radius, coreColor, thickness * contrastScale);
    };

    bool angleBadge = false;
    QVector3D badgeWorld;
    float displayedAngle = 0.0f;
    auto drawRotateRing = [&](GizmoAxis axis,
                              const Detail::float3& centerPos,
                              const Detail::float3& normal,
                              float radius,
                              const FloatColor& baseColor) {
        const bool active = activeAxis_ == axis;
        const bool hovered = hoverAxis_ == axis;
        const QVector3D n = active ? impl_->dragAxisDirection.normalized()
                                  : QVector3D(normal.x, normal.y, normal.z).normalized();
        const QVector3D origin = active ? impl_->dragStartInteractionCenter
                                       : QVector3D(centerPos.x, centerPos.y, centerPos.z);
        const auto [u, v] = ringBasisForNormal(n);
        const auto point = [&](float radians) {
            return origin + radius * (u * std::cos(radians) + v * std::sin(radians));
        };
        const int segments = rotate2D ? 128 : 96;
        constexpr float tau = 6.28318530718f;
        const float pixel = radius / kRotate2DRadiusPixels;
        const auto stroke2D = [&](const QVector3D& a, const QVector3D& b,
                                  const FloatColor& color, float width) {
            const QVector3D side = QVector3D::crossProduct(n, b - a).normalized()
                * (width * pixel * 0.5f);
            renderer->draw3DQuad(toFloat3(a - side), toFloat3(a + side),
                                toFloat3(b + side), toFloat3(b - side), color);
        };
        const auto disc2D = [&](const QVector3D& center, float size,
                                const FloatColor& color) {
            for (int j = 0; j < 32; ++j) {
                const float a = tau * j / 32, b = tau * (j + 1) / 32;
                const QVector3D p0 = center + size * pixel * (u * std::cos(a) + v * std::sin(a));
                const QVector3D p1 = center + size * pixel * (u * std::cos(b) + v * std::sin(b));
                renderer->draw3DQuad(toFloat3(center), toFloat3(p0), toFloat3(p1),
                                    toFloat3(center), color);
            }
        };
        for (int i = 0; i < segments; ++i) {
            const float a = tau * i / segments, b = tau * (i + 1) / segments;
            const QVector3D p0 = point(a), p1 = point(b);
            const bool rear = (view * QVector4D((p0 + p1) * 0.5f, 1)).z()
                            < (view * QVector4D(origin, 1)).z();
            const float alpha = rear ? 0.24f : (activeAxis_ != GizmoAxis::None && !active ? 0.38f : 0.95f);
            const FloatColor color{baseColor.r(), baseColor.g(), baseColor.b(), alpha};
            if (rotate2D) {
                // Annular quads share endpoints; no hairline rasterization or
                // gaps between independent world-width line segments.
                const QVector3D r0 = (p0 - origin).normalized();
                const QVector3D r1 = (p1 - origin).normalized();
                const auto band = [&](float width, const FloatColor& c) {
                    const float half = width * pixel * 0.5f;
                    renderer->draw3DQuad(toFloat3(p0 - r0 * half), toFloat3(p0 + r0 * half),
                                        toFloat3(p1 + r1 * half), toFloat3(p1 - r1 * half), c);
                };
                band(5.0f * contrastScale, FloatColor{0.025f, 0.035f, 0.05f, 0.95f});
                band((active || hovered ? 3.5f : 3.0f) * contrastScale,
                     FloatColor{0.16f, active || hovered ? 0.66f : 0.52f, 1.0f, 1.0f});
            } else {
                renderer->drawGizmoLine(toFloat3(p0), toFloat3(p1), color,
                                        (active ? 2.2f : hovered ? 1.9f : 1.15f) * contrastScale);
            }
        }
        if (rotate2D) {
            const FloatColor white{0.94f, 0.96f, 1.0f, 1.0f};
            stroke2D(origin - u * pixel * 5, origin + u * pixel * 5, white, 1.5f);
            stroke2D(origin - v * pixel * 5, origin + v * pixel * 5, white, 1.5f);
            if (!active) {
                const QVector3D grip = point(-tau * 0.25f);
                disc2D(grip, hovered ? 7.0f : 6.0f,
                       hovered ? white : FloatColor{0.025f, 0.035f, 0.05f, 1.0f});
                disc2D(grip, 4.5f, FloatColor{0.16f, 0.58f, 1.0f, 1.0f});
            }
        }
        if (!active) return;
        const QVector3D difference = impl_->rotation - impl_->dragStartRotation;
        displayedAngle = axis == GizmoAxis::X ? difference.x()
                       : axis == GizmoAxis::Y ? difference.y()
                       : axis == GizmoAxis::Z ? difference.z()
                       : QVector3D::dotProduct(difference, n);
        const float start = impl_->dragStartAngle.value * tau / 360.0f;
        const float sweep = std::clamp(displayedAngle, -360.0f, 360.0f) * tau / 360.0f;
        const FloatColor fill{baseColor.r(), baseColor.g(), baseColor.b(), 0.10f};
        for (int i = 0; i < segments; ++i) {
            const QVector3D p0 = point(start + sweep * i / segments);
            const QVector3D p1 = point(start + sweep * (i + 1) / segments);
            renderer->draw3DQuad(toFloat3(origin), toFloat3(p0), toFloat3(p1), toFloat3(origin), fill);
        }
        const QVector3D begin = point(start);
        const QVector3D end = point(start + displayedAngle * tau / 360.0f);
        const FloatColor guide{0.92f, 0.94f, 0.98f, 0.85f};
        const auto guideLine = [&](const QVector3D& a, const QVector3D& b) {
            if (rotate2D) stroke2D(a, b, guide, 1.2f);
            else renderer->drawGizmoLine(toFloat3(a), toFloat3(b), guide, 0.8f);
        };
        guideLine(origin, begin);
        guideLine(origin, end);
        for (int i = 0; i < 24; ++i) {
            const QVector3D radial = point(tau * i / 24) - origin;
            guideLine(origin + radial * 0.97f, origin + radial * 1.03f);
        }
        if (rotate2D) {
            disc2D(end, 6.5f, FloatColor{0.025f, 0.035f, 0.05f, 1.0f});
            disc2D(end, 5.0f, FloatColor{0.97f, 0.98f, 1.0f, 1.0f});
        } else {
            renderer->drawGizmoRing(toFloat3(end), toFloat3(cameraForward), radius * 0.045f, guide, 1.4f);
        }
        badgeWorld = end;
        angleBadge = true;
    };

    if (compactFull) {
        const GizmoAxis axes[] = {GizmoAxis::X,GizmoAxis::Y,GizmoAxis::Z};
        const auto selected = [&](GizmoAxis axis,GizmoOperation op) {
            return (activeAxis_ == axis && activeOperation_ == op) ||
                (activeAxis_ == GizmoAxis::None && hoverAxis_ == axis && hoverOperation_ == op);
        };
        for (const auto axis : axes) {
            const auto g=fullHandleFor(axis,interactionCenter,s,basis);
            const auto color=fullAxisColor(axis,activeAxis_ == GizmoAxis::None || activeAxis_ == axis ? 0.95f : 0.32f);
            if (depthEnabled_ || axis != GizmoAxis::Z) {
                const QVector3D base=g.tip-g.direction*s*0.09f;
                renderer->drawGizmoLine(center,toFloat3(base),color,1.5f*contrastScale);
                QVector3D wing=QVector3D::crossProduct(g.direction,cameraForward).normalized()*s*0.035f;
                if (wing.isNull()) wing=cameraRight*s*0.035f;
                renderer->draw3DQuad(toFloat3(g.tip),toFloat3(base+wing),toFloat3(base-wing),toFloat3(g.tip),color);
                if (selected(axis,GizmoOperation::Translate)) {
                    const FloatColor white{0.97f,0.98f,1,1};
                    renderer->drawGizmoLine(toFloat3(g.tip),toFloat3(base+wing),white,1.1f);
                    renderer->drawGizmoLine(toFloat3(g.tip),toFloat3(base-wing),white,1.1f);
                }
                drawScaleSquare(g.scalePoint,s*0.038f,color,selected(axis,GizmoOperation::Scale));
            }
            if (depthEnabled_ || axis == GizmoAxis::Z) {
                const QVector3D u=(g.corner-g.elbowA).normalized();
                const QVector3D v=(g.corner-g.elbowB).normalized();
                renderer->drawGizmoLine(toFloat3(interactionCenter+u*s*0.55f),toFloat3(g.elbowB),color,1.2f);
                renderer->drawGizmoLine(toFloat3(interactionCenter+v*s*0.55f),toFloat3(g.elbowA),color,1.2f);
                const bool highlight=selected(axis,GizmoOperation::Rotate);
                // Rounded quadratic elbow: a localized rotation target, not a full ring.
                for (int i=0;i<16;++i) {
                    const auto point=[&](float t) { return g.elbowA*(1-t)*(1-t)+g.corner*(2*t*(1-t))+g.elbowB*t*t; };
                    const auto a=point(i/16.0f),b=point((i+1)/16.0f);
                    if(highlight) renderer->drawGizmoLine(toFloat3(a),toFloat3(b),FloatColor{0.96f,0.97f,1,1},7.0f*contrastScale);
                    renderer->drawGizmoLine(toFloat3(a),toFloat3(b),color,4.5f*contrastScale);
                }
                if(activeAxis_ == axis && activeOperation_ == GizmoOperation::Rotate) {
                    const auto delta=impl_->rotation-impl_->dragStartRotation;
                    displayedAngle=axis == GizmoAxis::X ? delta.x() : axis == GizmoAxis::Y ? delta.y() : delta.z();
                    badgeWorld=g.corner;angleBadge=true;
                }
            }
        }
        drawScaleSquare(interactionCenter,s*0.06f,FloatColor{0.91f,0.93f,0.96f,1},
            selected(GizmoAxis::Screen,GizmoOperation::Scale));
    }

    if (!compactFull && boundingBoxEnabled_ && mode_ == GizmoMode::Scale) {
        const BoundingBoxGeometry geometry = boundingBoxGeometryFor(
            boundingBoxMin_, boundingBoxMax_, impl_->position, impl_->scale,
            basis);
        static constexpr int edges[][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
            {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        const FloatColor edgeColor{0.62f, 0.78f, 0.96f, 0.86f};
        const FloatColor edgeShadow{0.02f, 0.03f, 0.04f, 0.74f};
        for (const auto& edge : edges) {
            const QVector3D& start = geometry.corners[edge[0]];
            const QVector3D& end = geometry.corners[edge[1]];
            // View-depth cue, not a mesh occlusion query: rear-half edges
            // remain visible as subdued dashes through the volume.
            const bool rear = (view * QVector4D((start + end) * 0.5f, 1.0f)).z() <
                (view * QVector4D(interactionCenter, 1.0f)).z();
            if (rear) {
                for (int dash = 0; dash < 20; dash += 2) {
                    renderer->drawGizmoLine(
                        toFloat3(start + (end - start) * (dash / 20.0f)),
                        toFloat3(start + (end - start) * ((dash + 1) / 20.0f)),
                        FloatColor{0.48f, 0.60f, 0.74f, 0.42f}, 1.0f);
                }
            } else {
                renderer->drawGizmoLine(toFloat3(start), toFloat3(end),
                                        edgeShadow, 2.2f);
                renderer->drawGizmoLine(toFloat3(start), toFloat3(end),
                                        edgeColor, 1.2f);
            }
        }

        if (mode_ == GizmoMode::Scale || mode_ == GizmoMode::Full) {
            const float handleHalf = std::max(s * 0.045f, 2.5f);
            const auto drawBoxHandle = [&](const QVector3D& point,
                                           GizmoAxis axis,
                                           const QVector3D& signs) {
                const FloatColor baseColor = axis == GizmoAxis::Screen
                    ? FloatColor{0.96f, 0.96f, 0.98f, 0.96f}
                    : axis == GizmoAxis::XY
                          ? FloatColor{0.92f, 0.78f, 0.18f, 0.96f}
                          : axis == GizmoAxis::YZ
                                ? FloatColor{0.22f, 0.84f, 0.86f, 0.96f}
                                : axis == GizmoAxis::XZ
                                      ? FloatColor{0.82f, 0.30f, 0.88f, 0.96f}
                                      : axisBaseColorFor(axis);
                const FloatColor shadowColor = getAxisShadowColor(axis, baseColor);
                const bool signMatches =
                    (signs - hoverScaleSigns_).lengthSquared() < 0.01f;
                const bool activeSignMatches =
                    impl_->boundingBoxDrag &&
                    (signs - impl_->dragScaleSigns).lengthSquared() < 0.01f;
                const FloatColor coreColor =
                    (activeSignMatches || (hoverAxis_ == axis && signMatches))
                        ? FloatColor{1.0f, 0.72f, 0.12f, 1.0f}
                        : (activeAxis_ != GizmoAxis::None
                               ? tintColor(baseColor, 0.58f, 0.42f)
                               : tintColor(baseColor, 0.96f, 0.96f));
                // A world-aligned cube becomes a ragged diamond at oblique
                // camera angles.  A camera-facing quad remains a crisp square
                // and reduces each two-pass handle from 72 to 12 vertices.
                const auto drawBillboardSquare = [&](float halfExtent,
                                                      const FloatColor& color) {
                    const QVector3D p0 = point - cameraRight * halfExtent -
                                         cameraUp * halfExtent;
                    const QVector3D p1 = point + cameraRight * halfExtent -
                                         cameraUp * halfExtent;
                    const QVector3D p2 = point + cameraRight * halfExtent +
                                         cameraUp * halfExtent;
                    const QVector3D p3 = point - cameraRight * halfExtent +
                                         cameraUp * halfExtent;
                    renderer->draw3DQuad(toFloat3(p0), toFloat3(p1),
                                         toFloat3(p2), toFloat3(p3), color);
                };
                drawBillboardSquare(handleHalf * 1.18f, shadowColor);
                drawBillboardSquare(handleHalf, coreColor);
            };

            const float cornerSigns[][3] = {
                {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f},
                {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, -1.0f},
                {-1.0f, -1.0f, 1.0f}, {1.0f, -1.0f, 1.0f},
                {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f}};
            for (std::size_t i = 0; i < geometry.corners.size(); ++i) {
                const auto& signs = cornerSigns[i];
                drawBoxHandle(geometry.corners[i], GizmoAxis::Screen,
                              QVector3D(signs[0], signs[1], signs[2]));
            }

            const GizmoAxis edgeAxes[] = {
                GizmoAxis::YZ, GizmoAxis::XZ, GizmoAxis::YZ, GizmoAxis::XZ,
                GizmoAxis::YZ, GizmoAxis::XZ, GizmoAxis::YZ, GizmoAxis::XZ,
                GizmoAxis::XY, GizmoAxis::XY, GizmoAxis::XY, GizmoAxis::XY};
            const QVector3D edgeSigns[] = {
                {1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, -1.0f},
                {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, -1.0f},
                {1.0f, -1.0f, 1.0f}, {1.0f, 1.0f, 1.0f},
                {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f},
                {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f},
                {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f}};
            for (int i = 0; i < 12; ++i) {
                drawBoxHandle(geometry.edgeCenters[static_cast<std::size_t>(i)],
                              edgeAxes[i], edgeSigns[i]);
            }

            const GizmoAxis faceAxes[] = {GizmoAxis::X, GizmoAxis::X,
                                          GizmoAxis::Y, GizmoAxis::Y,
                                          GizmoAxis::Z, GizmoAxis::Z};
            const float faceSigns[] = {1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f};
            for (int i = 0; i < 6; ++i) {
                if (!depthEnabled_ && faceAxes[i] == GizmoAxis::Z) {
                    continue;
                }
                drawBoxHandle(geometry.faceCenters[static_cast<std::size_t>(i)],
                              faceAxes[i],
                              QVector3D(i < 2 ? faceSigns[i] : 1.0f,
                                        i >= 2 && i < 4 ? faceSigns[i] : 1.0f,
                                        i >= 4 ? faceSigns[i] : 1.0f));
            }
        }
    }

    if (!compactFull && mode_ == GizmoMode::Move) {
        const QVector3D endX =
            axisHandleEndFor(GizmoAxis::X, interactionCenter, s, basis);
        const QVector3D endY =
            axisHandleEndFor(GizmoAxis::Y, interactionCenter, s, basis);
        const QVector3D endZ =
            axisHandleEndFor(GizmoAxis::Z, interactionCenter, s, basis);
        drawPlaneHandle(GizmoAxis::XY);
        drawPlaneHandle(GizmoAxis::XZ);
        drawPlaneHandle(GizmoAxis::YZ);

        drawAxisArrow(GizmoAxis::X,
                      center,
                      {endX.x(), endX.y(), endX.z()},
                      s * (dedicatedMovePass ? kMoveArrowSizeScale : 0.28f));
        drawAxisArrow(GizmoAxis::Y,
                      center,
                      {endY.x(), endY.y(), endY.z()},
                      s * (dedicatedMovePass ? kMoveArrowSizeScale : 0.28f));
        if (depthEnabled_) {
            drawAxisArrow(GizmoAxis::Z,
                          center,
                          {endZ.x(), endZ.y(), endZ.z()},
                          s * (dedicatedMovePass ? kMoveArrowSizeScale : 0.28f));
        }
        if (dedicatedMovePass) {
            drawMoveCenterHandle();
        } else {
            drawAxisRing(GizmoAxis::Screen, center, toFloat3(cameraForward),
                         s * 0.085f, FloatColor{1.0f, 1.0f, 1.0f, 0.96f}, 1.4f);
        }
    } 
    else if (!compactFull && mode_ == GizmoMode::Rotate) {
        const float axisRadiusScale = dedicatedRotatePass
            ? kDedicatedRotateAxisRadiusScale
            : kRotateAxisRadiusScale;
        if (depthEnabled_) {
            drawRotateRing(GizmoAxis::X, center, toFloat3(axisX),
                           s * axisRadiusScale, axisBaseColorFor(GizmoAxis::X));
            drawRotateRing(GizmoAxis::Y, center, toFloat3(axisY),
                           s * axisRadiusScale, axisBaseColorFor(GizmoAxis::Y));
        }
        drawRotateRing(GizmoAxis::Z, center, toFloat3(axisZ),
                       s * axisRadiusScale, axisBaseColorFor(GizmoAxis::Z));
        if (depthEnabled_ && !impl_->drawingFullOverlay) {
            drawRotateRing(GizmoAxis::Screen, center, toFloat3(cameraForward),
                           s * (dedicatedRotatePass ? kDedicatedRotateScreenRadiusScale : kRotateScreenRadiusScale),
                           FloatColor{0.86f, 0.88f, 0.92f, 0.75f});
        }
    } else if (!compactFull && mode_ == GizmoMode::Scale) {
      if (!boundingBoxEnabled_ || dedicatedScalePass) {
        drawPlaneHandle(GizmoAxis::XY);
        drawPlaneHandle(GizmoAxis::XZ);
        drawPlaneHandle(GizmoAxis::YZ);

        auto drawScaleAxis = [&](GizmoAxis axis,
                                 const Detail::float3& start,
                                 const Detail::float3& tipPos,
                                 float cubeHalf) {
            const FloatColor base = axisBaseColorFor(axis);
            const bool selected = activeAxis_ == axis || hoverAxis_ == axis;
            const bool uniform = activeAxis_ == GizmoAxis::Screen;
            const FloatColor color{base.r(), base.g(), base.b(),
                activeAxis_ != GizmoAxis::None && !selected && !uniform ? 0.38f : 0.96f};
            renderer->drawGizmoLine(start, tipPos, color, (selected || uniform ? 2.0f : 1.1f)*contrastScale);
            drawScaleSquare(QVector3D(tipPos.x, tipPos.y, tipPos.z), cubeHalf, color, selected);
        };

        const float cubeHalf = s * (dedicatedScalePass
            ? kDedicatedScaleCubeHalfScale
            : 0.065f);
        const QVector3D scaleEndX =
            scaleAxisHandleEndFor(GizmoAxis::X, interactionCenter, s, basis);
        const QVector3D scaleEndY =
            scaleAxisHandleEndFor(GizmoAxis::Y, interactionCenter, s, basis);
        const QVector3D scaleEndZ =
            scaleAxisHandleEndFor(GizmoAxis::Z, interactionCenter, s, basis);
        drawScaleAxis(GizmoAxis::X, center,
                      {scaleEndX.x(), scaleEndX.y(), scaleEndX.z()},
                      cubeHalf);
        drawScaleAxis(GizmoAxis::Y, center,
                      {scaleEndY.x(), scaleEndY.y(), scaleEndY.z()},
                      cubeHalf);
        if (depthEnabled_) {
            drawScaleAxis(GizmoAxis::Z, center,
                          {scaleEndZ.x(), scaleEndZ.y(), scaleEndZ.z()},
                          cubeHalf);
        }
        if (dedicatedScalePass) {
            drawScaleSquare(interactionCenter, cubeHalf * 1.08f,
                FloatColor{0.94f,0.95f,0.98f,1.0f},
                activeAxis_ == GizmoAxis::Screen || hoverAxis_ == GizmoAxis::Screen);
        } else {
            drawAxisRing(GizmoAxis::Screen, center, toFloat3(cameraForward),
                         s * 0.50f,
                         FloatColor{1.0f, 1.0f, 1.0f, 0.62f}, 1.0f);
            drawAxisRing(GizmoAxis::Screen, center, toFloat3(cameraForward),
                         s * 0.68f,
                         FloatColor{1.0f, 1.0f, 1.0f, 0.86f}, 1.3f);
        }
      }
    }

    if (mode_ == GizmoMode::Scale && isDragging() && boundingBoxEnabled_) {
        const auto startBasis = gizmoBasisFor(impl_->dragStartRotation, space_,
            impl_->localAxisX, impl_->localAxisY, impl_->localAxisZ, impl_->hasLocalBasis,
            impl_->viewAxisX, impl_->viewAxisY, impl_->viewAxisZ);
        const auto box = boundingBoxGeometryFor(boundingBoxMin_, boundingBoxMax_,
            impl_->dragStartPosition, impl_->dragStartScale, startBasis);
        constexpr int edges[][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};
        for (const auto& edge : edges) {
            const auto a = box.corners[edge[0]], b = box.corners[edge[1]];
            for (int dash = 0; dash < 16; dash += 2)
                renderer->drawGizmoLine(toFloat3(a+(b-a)*(dash/16.0f)),
                    toFloat3(a+(b-a)*((dash+1)/16.0f)), FloatColor{0.7f,0.72f,0.76f,0.38f}, 0.8f);
        }
    }

    // PrimitiveRenderer3D submits its queued vertices with the camera matrices
    // that are active at flush time. Flush before restoring them; otherwise
    // the whole gizmo is projected with identity matrices and disappears.
    renderer->flushGizmo3D();
    renderer->setUseExternalMatrices(false);
    renderer->resetGizmoCameraMatrices();
    if (!compactFull && mode_ == GizmoMode::Rotate && !impl_->drawingFullOverlay && viewportWidth > 80 && viewportHeight > 60) {
        const GizmoAxis axes[] = {GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z};
        for (const auto axis : axes) {
            if (!depthEnabled_ && axis != GizmoAxis::Z) continue;
            const auto [u, v] = ringBasisForNormal(axisDirectionFor(axis, basis));
            const float offset = axis == GizmoAxis::X ? 0.4f : axis == GizmoAxis::Y ? 2.5f : 4.5f;
            const QVector3D labelWorld = interactionCenter + s * kRotateAxisRadiusScale * 1.13f *
                (u * std::cos(offset) + v * std::sin(offset));
            const QVector4D clip = proj * view * QVector4D(labelWorld, 1);
            if (clip.w() <= 0.0001f) continue;
            const auto canvas = renderer->viewportToCanvas({
                (clip.x()/clip.w()+1)*0.5f*viewportWidth,
                (1-clip.y()/clip.w())*0.5f*viewportHeight});
            const float invZoom = 1.0f / std::max(0.001f, renderer->getZoom());
            QFont font; font.setPixelSize(12);
            renderer->drawText(QRectF(canvas.x, canvas.y, 18*invZoom, 18*invZoom),
                axis == GizmoAxis::X ? QStringLiteral("X") : axis == GizmoAxis::Y ? QStringLiteral("Y") : QStringLiteral("Z"),
                font, axisBaseColorFor(axis));
        }
    }
    if (mode_ == GizmoMode::Scale && isDragging() && viewportWidth > 240 && viewportHeight > 100) {
        const QVector3D anchor = activeAxis_ == GizmoAxis::X || activeAxis_ == GizmoAxis::Y || activeAxis_ == GizmoAxis::Z
            ? (compactFull ? fullHandleFor(activeAxis_,interactionCenter,s,basis).scalePoint : scaleAxisHandleEndFor(activeAxis_, interactionCenter, s, basis)) : interactionCenter;
        const QVector4D clip = proj * view * QVector4D(anchor, 1);
        if (clip.w() > 0.0001f) {
            const float px = std::clamp((clip.x()/clip.w()+1)*0.5f*viewportWidth+16, 8.0f, viewportWidth-228);
            const float py = std::clamp((1-clip.y()/clip.w())*0.5f*viewportHeight-26, 8.0f, viewportHeight-80);
            const auto canvas = renderer->viewportToCanvas({px, py});
            const float iz = 1.0f/std::max(0.001f,renderer->getZoom());
            QString text;
            const auto append = [&](const QString& axis, float value, float start) {
                if (!text.isEmpty()) text += QStringLiteral("\n");
                text += axis + QStringLiteral(" ") + (std::abs(start) > kScaleDivisionEpsilon
                    ? QString::number(value/start*100.0f,'f',1)+QStringLiteral("%") : QStringLiteral("—"));
            };
            if (activeAxis_ != GizmoAxis::Y && activeAxis_ != GizmoAxis::Z && activeAxis_ != GizmoAxis::YZ)
                append(QStringLiteral("X"),impl_->scale.x(),impl_->dragStartScale.x());
            if (activeAxis_ != GizmoAxis::X && activeAxis_ != GizmoAxis::Z && activeAxis_ != GizmoAxis::XZ)
                append(QStringLiteral("Y"),impl_->scale.y(),impl_->dragStartScale.y());
            if (depthEnabled_ && activeAxis_ != GizmoAxis::X && activeAxis_ != GizmoAxis::Y && activeAxis_ != GizmoAxis::XY)
                append(QStringLiteral("Z"),impl_->scale.z(),impl_->dragStartScale.z());
            renderer->drawOverlayPanel(canvas.x,canvas.y,220*iz,70*iz,
                FloatColor{0.10f,0.11f,0.13f,0.95f},FloatColor{0.28f,0.29f,0.32f,0.8f});
            QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);font.setPixelSize(12);
            renderer->drawText(QRectF(canvas.x+8*iz,canvas.y+4*iz,204*iz,40*iz),text,font,
                FloatColor{0.965f,0.776f,0.435f,1},Qt::AlignLeft|Qt::AlignTop);
            const QString space = space_ == GizmoSpace::Local ? QStringLiteral("Local")
                : space_ == GizmoSpace::World ? QStringLiteral("World") : QStringLiteral("View");
            renderer->drawText(QRectF(canvas.x+8*iz,canvas.y+48*iz,204*iz,18*iz),
                space+(snapEnabled_ ? QStringLiteral(" · Snap") : QStringLiteral(" · Free")),font,
                FloatColor{0.70f,0.72f,0.76f,1});
        }
    }
    if (angleBadge && viewportWidth > 160 && viewportHeight > 80) {
        const QVector4D clip = proj * view * QVector4D(badgeWorld, 1);
        if (clip.w() > 0.0001f) {
            const float px = std::clamp((clip.x()/clip.w() + 1)*0.5f*viewportWidth + 14, 8.0f, viewportWidth - 148);
            const float py = std::clamp((1 - clip.y()/clip.w())*0.5f*viewportHeight - 24, 8.0f, viewportHeight - 58);
            const auto canvas = renderer->viewportToCanvas({px, py});
            const float invZoom = 1.0f / std::max(0.001f, renderer->getZoom());
            renderer->drawOverlayPanel(canvas.x, canvas.y, 140*invZoom, 50*invZoom,
                FloatColor{0.10f, 0.11f, 0.13f, 0.95f}, FloatColor{0.28f, 0.29f, 0.32f, 0.8f});
            QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont); font.setPixelSize(13);
            const QString axis = activeAxis_ == GizmoAxis::X ? QStringLiteral("X")
                : activeAxis_ == GizmoAxis::Y ? QStringLiteral("Y")
                : activeAxis_ == GizmoAxis::Z ? QStringLiteral("Z") : QStringLiteral("View");
            renderer->drawText(QRectF(canvas.x+8*invZoom, canvas.y+4*invZoom, 124*invZoom, 22*invZoom),
                QStringLiteral("%1  %2°").arg(axis).arg(displayedAngle, 0, 'f', 1), font,
                FloatColor{0.965f, 0.776f, 0.435f, 1});
            const QString space = space_ == GizmoSpace::Local ? QStringLiteral("Local")
                : space_ == GizmoSpace::World ? QStringLiteral("World") : QStringLiteral("View");
            renderer->drawText(QRectF(canvas.x+8*invZoom, canvas.y+27*invZoom, 124*invZoom, 18*invZoom),
                space + (snapEnabled_ ? QStringLiteral(" · Snap 15°") : QStringLiteral(" · Free")), font,
                FloatColor{0.70f, 0.72f, 0.76f, 1});
        }
    }
}

} // namespace Artifact
