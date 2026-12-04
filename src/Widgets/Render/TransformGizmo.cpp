module;
#include <utility>
#include <QDebug>
#include <QApplication>
#include <QFont>
#include <QFontMetrics>
#include <QLoggingCategory>
#include <QPointF>
#include <QRectF>
#include <QCursor>
#include <QTransform>
#include <QString>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <QGuiApplication>
#include <QVector3D>
#include <array>

module Artifact.Widgets.TransformGizmo;

import Artifact.Render.IRenderer;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Construction;
import Artifact.Layer.Shape;
import Artifact.Layer.Solid2D;
import Artifact.Layers.SolidImage;
import Artifact.Layer.Text;
import Undo.UndoManager;
import Event.Bus;
import Artifact.Event.Layer.Change.Types;
import Color.Float;
import Time.Rational;
import Animation.Transform3D;
import Artifact.Service.Project;
import Artifact.Project;
import Widgets.Utils.CSS;
import ArtifactCore.Utils.PerformanceProfiler;
import Configuration.LayeredConfigStore;
import Memory.SharedPtr;
import Settings.Accessibility;

namespace Artifact {

namespace {
Q_LOGGING_CATEGORY(transformGizmoLog, "artifact.transformgizmo")

constexpr float kPi = 3.14159265358979323846f;

float rotationSnapStepDegrees() {
 const float configured = static_cast<float>(
     ArtifactCore::LayeredConfigStore::instance().valueDouble(
         std::string_view("Viewport/RotationSnapDegrees"), 45.0));
 constexpr std::array<float, 4> kAllowedSteps{15.0f, 30.0f, 45.0f, 90.0f};
 float closest = kAllowedSteps.front();
 float closestDistance = std::abs(configured - closest);
 for (const float candidate : kAllowedSteps) {
  const float distance = std::abs(configured - candidate);
  if (distance < closestDistance) {
   closest = candidate;
   closestDistance = distance;
  }
 }
 return closest;
}

struct GizmoVisualStyle {
 static constexpr float scaleAxisThickness = 1.25f;
 static constexpr float scaleCornerThickness = 1.05f;
 static constexpr float scaleHandleBoost = 1.30f;
 static constexpr float scaleHandleOutset = 9.0f;
 static constexpr float scaleHandleSize = 1.18f;
 static constexpr float scaleOverlayBoost = 1.22f;
 static constexpr float rotateRingPadding = 18.0f;
 static constexpr float rotateRingThickness = 3.0f;
 static constexpr float rotateRingInnerScale = 1.65f;
 static constexpr float rotateRingShadowBoost = 1.65f;
 static constexpr float rotateRingHitBoost = 2.2f;
 static constexpr float rotateGripPadding = 7.0f;
 static constexpr float rotateGripSize = 4.0f;
 static constexpr float rotateTickMinor = 24.0f;
 static constexpr float rotateTickMajor = 15.0f;
 static constexpr float rotateCardinalStep = 90.0f;
 static constexpr float rotateArcStep = 8.0f;
 static constexpr float centerMarkRadius = 3.5f;
};

QRectF expandedCanvasBounds(const QRectF& bbox, float zoom)
{
 const float safeZoom = zoom > 0.0001f ? zoom : 1.0f;
 const float pad = 12.0f / safeZoom;
 QRectF out = bbox;
 out.adjust(-pad, -pad, pad, pad);
 return out;
}

QRectF handleRectForViewport(const QPointF& viewportPos, float handleSize)
{
 return QRectF(viewportPos.x() - handleSize * 0.5, viewportPos.y() - handleSize * 0.5, handleSize, handleSize);
}

QRectF adjustedResizeBox(const QRectF& startBox, const QPointF& delta, TransformGizmo::HandleType handle)
{
 QRectF box = startBox;
 const double minSize = 1.0;

 switch (handle) {
 case TransformGizmo::HandleType::Scale_TL:
  box.setLeft(box.left() + delta.x());
  box.setTop(box.top() + delta.y());
  break;
 case TransformGizmo::HandleType::Scale_TR:
  box.setRight(box.right() + delta.x());
  box.setTop(box.top() + delta.y());
  break;
 case TransformGizmo::HandleType::Scale_BL:
  box.setLeft(box.left() + delta.x());
  box.setBottom(box.bottom() + delta.y());
  break;
 case TransformGizmo::HandleType::Scale_BR:
  box.setRight(box.right() + delta.x());
  box.setBottom(box.bottom() + delta.y());
  break;
 case TransformGizmo::HandleType::Scale_L:
  box.setLeft(box.left() + delta.x());
  break;
 case TransformGizmo::HandleType::Scale_R:
  box.setRight(box.right() + delta.x());
  break;
 case TransformGizmo::HandleType::Scale_T:
  box.setTop(box.top() + delta.y());
  break;
 case TransformGizmo::HandleType::Scale_B:
  box.setBottom(box.bottom() + delta.y());
  break;
 case TransformGizmo::HandleType::Scale_Center:
  box.translate(delta);
  break;
 default:
  break;
 }

 if (box.width() < minSize) {
  if (handle == TransformGizmo::HandleType::Scale_L ||
      handle == TransformGizmo::HandleType::Scale_TL ||
      handle == TransformGizmo::HandleType::Scale_BL) {
   box.setLeft(box.right() - minSize);
  } else {
   box.setRight(box.left() + minSize);
  }
 }

 if (box.height() < minSize) {
  if (handle == TransformGizmo::HandleType::Scale_T ||
      handle == TransformGizmo::HandleType::Scale_TL ||
      handle == TransformGizmo::HandleType::Scale_TR) {
   box.setTop(box.bottom() - minSize);
  } else {
   box.setBottom(box.top() + minSize);
  }
 }

 return box.normalized();
}

QRectF unionCanvasBoundingRect(const std::vector<ArtifactAbstractLayerPtr>& layers)
{
 QRectF out;
 bool hasRect = false;
 for (const auto& layer : layers) {
  if (!layer || !layer->isVisible()) {
   continue;
  }
  const QRectF bounds = layer->transformedBoundingBox();
  if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0) {
   continue;
  }
  if (!hasRect) {
   out = bounds;
   hasRect = true;
  } else {
   out = out.united(bounds);
  }
 }
 return hasRect ? out : QRectF();
}

QRectF enforceResizeMinSize(QRectF box, const TransformGizmo::HandleType handle,
                           const double minWidth, const double minHeight)
{
 if (box.width() < minWidth) {
  if (handle == TransformGizmo::HandleType::Scale_L ||
      handle == TransformGizmo::HandleType::Scale_TL ||
      handle == TransformGizmo::HandleType::Scale_BL) {
   box.setLeft(box.right() - minWidth);
  } else {
   box.setRight(box.left() + minWidth);
  }
 }

 if (box.height() < minHeight) {
  if (handle == TransformGizmo::HandleType::Scale_T ||
      handle == TransformGizmo::HandleType::Scale_TL ||
      handle == TransformGizmo::HandleType::Scale_TR) {
   box.setTop(box.bottom() - minHeight);
  } else {
   box.setBottom(box.top() + minHeight);
  }
 }

 return box.normalized();
}

bool handleAffectsWidth(const TransformGizmo::HandleType handle)
{
 switch (handle) {
 case TransformGizmo::HandleType::Scale_TL:
 case TransformGizmo::HandleType::Scale_TR:
 case TransformGizmo::HandleType::Scale_BL:
 case TransformGizmo::HandleType::Scale_BR:
 case TransformGizmo::HandleType::Scale_L:
 case TransformGizmo::HandleType::Scale_R:
  return true;
 default:
  return false;
 }
}

bool handleAffectsHeight(const TransformGizmo::HandleType handle)
{
 switch (handle) {
 case TransformGizmo::HandleType::Scale_TL:
 case TransformGizmo::HandleType::Scale_TR:
 case TransformGizmo::HandleType::Scale_BL:
 case TransformGizmo::HandleType::Scale_BR:
 case TransformGizmo::HandleType::Scale_T:
 case TransformGizmo::HandleType::Scale_B:
  return true;
 default:
  return false;
 }
}

bool isCornerScaleHandle(const TransformGizmo::HandleType handle)
{
 return handle == TransformGizmo::HandleType::Scale_TL ||
        handle == TransformGizmo::HandleType::Scale_TR ||
        handle == TransformGizmo::HandleType::Scale_BL ||
        handle == TransformGizmo::HandleType::Scale_BR;
}

QPointF fixedPointForHandle(const QRectF& rect, const TransformGizmo::HandleType handle)
{
 switch (handle) {
 case TransformGizmo::HandleType::Scale_TL:
  return rect.bottomRight();
 case TransformGizmo::HandleType::Scale_TR:
  return rect.bottomLeft();
 case TransformGizmo::HandleType::Scale_BL:
  return rect.topRight();
 case TransformGizmo::HandleType::Scale_BR:
  return rect.topLeft();
 case TransformGizmo::HandleType::Scale_L:
  return QPointF(rect.right(), rect.center().y());
 case TransformGizmo::HandleType::Scale_R:
  return QPointF(rect.left(), rect.center().y());
 case TransformGizmo::HandleType::Scale_T:
  return QPointF(rect.center().x(), rect.bottom());
 case TransformGizmo::HandleType::Scale_B:
  return QPointF(rect.center().x(), rect.top());
 default:
  return rect.center();
 }
}

struct SnapGuideSet {
 std::vector<SnapGuideCoordinate> vertical;
 std::vector<SnapGuideCoordinate> horizontal;
};

struct SpacingGuideSet {
 std::vector<float> vertical;
 std::vector<float> horizontal;
};

GuideType guideTypeForEdgeLabel(const QString& edgeLabel,
                                const GuideType baseType)
{
 if (baseType != GuideType::LayerEdge && baseType != GuideType::LayerCenter) {
  return baseType;
 }
 return (edgeLabel == QStringLiteral("X") || edgeLabel == QStringLiteral("Y"))
            ? GuideType::LayerCenter
            : GuideType::LayerEdge;
}

int snapPriorityForType(const std::array<int, 7>& priorities,
                        const GuideType type)
{
 const auto index = static_cast<std::size_t>(type);
 return index < priorities.size() ? priorities[index]
                                  : static_cast<int>(priorities.size());
}

void appendSnapCoordinate(SnapGuideSet& guides, const float x, const float y,
                          const GuideType type)
{
 guides.vertical.push_back({x, type});
 guides.horizontal.push_back({y, type});
}

void appendBoundsToSnapGuides(const QRectF& bounds, SnapGuideSet& guides,
                              const bool edgesEnabled,
                              const bool centersEnabled)
{
 if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0) {
  return;
 }
 if (edgesEnabled) {
  appendSnapCoordinate(guides, static_cast<float>(bounds.left()),
                       static_cast<float>(bounds.top()), GuideType::LayerEdge);
  appendSnapCoordinate(guides, static_cast<float>(bounds.right()),
                       static_cast<float>(bounds.bottom()), GuideType::LayerEdge);
 }
 if (centersEnabled) {
  appendSnapCoordinate(guides, static_cast<float>(bounds.center().x()),
                       static_cast<float>(bounds.center().y()), GuideType::LayerCenter);
 }
}

void appendSpacingBounds(const QRectF& bounds, SpacingGuideSet& guides)
{
 if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0) {
  return;
 }
 guides.vertical.push_back(static_cast<float>(bounds.left()));
 guides.vertical.push_back(static_cast<float>(bounds.right()));
 guides.horizontal.push_back(static_cast<float>(bounds.top()));
 guides.horizontal.push_back(static_cast<float>(bounds.bottom()));
}

SnapGuideSet buildSnapGuides(const ArtifactCompositionPtr& comp,
                             const std::vector<ArtifactAbstractLayerPtr>& ignoredLayers,
                             const bool layerEdgesEnabled,
                             const bool layerCentersEnabled,
                             const bool compEdgesEnabled,
                             const bool compCentersEnabled,
                             const bool customGuidesEnabled,
                             const bool safeAreasEnabled)
{
 SnapGuideSet guides;
 if (!comp) {
  return guides;
 }

 const QSize sz = comp->settings().compositionSize();
 const float width = static_cast<float>(sz.width());
 const float height = static_cast<float>(sz.height());
 if (compEdgesEnabled) {
  appendSnapCoordinate(guides, 0.0f, 0.0f, GuideType::CompEdge);
  appendSnapCoordinate(guides, width, height, GuideType::CompEdge);
 }
 if (compCentersEnabled) {
  appendSnapCoordinate(guides, width * 0.5f, height * 0.5f,
                       GuideType::CompCenter);
 }

 for (const auto& other : comp->allLayerRef()) {
   const bool isDraggedLayer = other && std::any_of(
       ignoredLayers.cbegin(), ignoredLayers.cend(), [&other](const auto& dragged) {
        return dragged && dragged->id() == other->id();
       });
   if (!other || !other->isVisible() || isDraggedLayer ||
      other->isLocked() || other->isTransformLocked() ||
      (other->hasAudio() && !other->hasVideo())) {
   continue;
  }
  appendBoundsToSnapGuides(other->transformedBoundingBox(), guides,
                           layerEdgesEnabled, layerCentersEnabled);
 }

  if (customGuidesEnabled) {
   for (const auto& layer : comp->allLayerRef()) {
    const bool isDraggedLayer = layer && std::any_of(
        ignoredLayers.cbegin(), ignoredLayers.cend(), [&layer](const auto& dragged) {
         return dragged && dragged->id() == layer->id();
        });
    if (!layer || !layer->isVisible() || isDraggedLayer ||
        !layer->isConstructionLayer()) {
    continue;
   }
   const auto constructionLayer =
       ArtifactCore::dynamicPointerCast<ArtifactConstructionLayer>(layer);
   if (!constructionLayer) {
    continue;
   }
   const auto transform = layer->getGlobalTransform4x4();
   for (const auto& point : constructionLayer->constructionSnapPoints()) {
    const auto world = transform.map(
        QVector3D(static_cast<float>(point.x()), static_cast<float>(point.y()), 0.0f));
    if (!std::isfinite(world.x()) || !std::isfinite(world.y())) {
     continue;
    }
    appendSnapCoordinate(guides, world.x(), world.y(), GuideType::CustomGuide);
   }
  }
  // Project-level guides are single-axis by definition, so each one feeds
  // only the axis it belongs to. Without this the CustomGuide target exists
  // but has no supplier and viewport-authored guides would never attract.
  if (auto* projectService = ArtifactProjectService::instance();
      projectService && projectService->hasProject()) {
   if (const auto project = projectService->getCurrentProjectSharedPtr()) {
    for (const auto& guide : project->guideSet().enabledGuides()) {
     const float position = static_cast<float>(guide.position);
     if (!std::isfinite(position)) {
      continue;
     }
     if (guide.orientation == GuideOrientation::Vertical) {
      guides.vertical.push_back({position, GuideType::CustomGuide});
     } else if (guide.orientation == GuideOrientation::Horizontal) {
      guides.horizontal.push_back({position, GuideType::CustomGuide});
     }
    }
   }
  }
 }

 if (safeAreasEnabled) {
  for (const float ratio : {0.9f, 0.8f}) {
   const float insetX = (1.0f - ratio) * 0.5f * width;
   const float insetY = (1.0f - ratio) * 0.5f * height;
   guides.vertical.push_back({insetX, GuideType::SafeArea});
   guides.vertical.push_back({width - insetX, GuideType::SafeArea});
   guides.horizontal.push_back({insetY, GuideType::SafeArea});
   guides.horizontal.push_back({height - insetY, GuideType::SafeArea});
  }
 }
 return guides;
}

SpacingGuideSet buildSpacingGuides(const ArtifactCompositionPtr& comp,
                                   const std::vector<ArtifactAbstractLayerPtr>& ignoredLayers)
{
 SpacingGuideSet guides;
 if (!comp) {
  return guides;
 }

 const QSize sz = comp->settings().compositionSize();
 guides.vertical.push_back(0.0f);
 guides.vertical.push_back(static_cast<float>(sz.width()));
 guides.horizontal.push_back(0.0f);
 guides.horizontal.push_back(static_cast<float>(sz.height()));

 for (const auto& other : comp->allLayerRef()) {
   const bool isDraggedLayer = other && std::any_of(
       ignoredLayers.cbegin(), ignoredLayers.cend(), [&other](const auto& dragged) {
        return dragged && dragged->id() == other->id();
       });
   if (!other || !other->isVisible() || isDraggedLayer ||
      other->isLocked() || other->isTransformLocked() ||
      (other->hasAudio() && !other->hasVideo())) {
   continue;
  }
  appendSpacingBounds(other->transformedBoundingBox(), guides);
 }
 auto normalize = [](std::vector<float>& values) {
  std::sort(values.begin(), values.end());
  values.erase(std::unique(values.begin(), values.end(),
                           [](const float a, const float b) {
                            return std::abs(a - b) < 0.5f;
                           }),
               values.end());
 };
 normalize(guides.vertical);
 normalize(guides.horizontal);
 return guides;
}

bool snapValueToGuides(float& value,
                       const std::vector<SnapGuideCoordinate>& guides,
                       const float threshold, const bool isVertical,
                       const std::array<int, 7>& priorities,
                       const float releaseMultiplier,
                       const SnapLine* heldSnapLine,
                       std::vector<SnapLine>& activeSnapLines)
{
 if (heldSnapLine && heldSnapLine->isVertical == isVertical) {
  for (const auto& guide : guides) {
   if (guide.value == heldSnapLine->position &&
       guide.type == heldSnapLine->type &&
       std::abs(value - guide.value) <= threshold * releaseMultiplier) {
    value = guide.value;
    activeSnapLines.push_back(*heldSnapLine);
    return true;
   }
  }
 }

 float bestDist = threshold;
 int bestPriority = static_cast<int>(priorities.size());
 float bestValue = value;
 GuideType bestType = GuideType::LayerEdge;
 bool snapped = false;
 for (const auto& guide : guides) {
  const float dist = std::abs(value - guide.value);
  const int priority = snapPriorityForType(priorities, guide.type);
  if (dist <= threshold &&
      (!snapped || priority < bestPriority ||
       (priority == bestPriority && dist < bestDist))) {
   bestDist = dist;
   bestPriority = priority;
   bestValue = guide.value;
   bestType = guide.type;
   snapped = true;
  }
 }
 if (snapped) {
  value = bestValue;
  activeSnapLines.push_back({isVertical, bestValue, bestType});
 }
 return snapped;
}

bool snapBoundingBoxAxis(QRectF& box,
                         const std::vector<SnapGuideCoordinate>& guides,
                         const float threshold, const bool snapVertical,
                         const std::array<int, 7>& priorities,
                         const float releaseMultiplier,
                         const SnapLine* heldSnapLine,
                         int* selectedPriority,
                         std::vector<SnapLine>& activeSnapLines,
                         std::vector<SnapLabel>* activeSnapLabels)
{
 if (guides.empty()) {
  return false;
 }
 const float left = static_cast<float>(box.left());
 const float center = static_cast<float>(box.center().x());
 const float right = static_cast<float>(box.right());
 const float top = static_cast<float>(box.top());
 const float middle = static_cast<float>(box.center().y());
 const float bottom = static_cast<float>(box.bottom());

 float bestDist = threshold;
 float bestDelta = 0.0f;
 float bestLine = 0.0f;
 float bestValue = 0.0f;
 GuideType bestGuideType = GuideType::LayerEdge;
 int bestPriority = static_cast<int>(priorities.size());
 QString bestEdgeLabel;
 bool snapped = false;

 const auto trySnap = [&](const float value, const QString& edgeLabel,
                          const bool heldOnly) {
  for (const auto& guide : guides) {
   const float dist = std::abs(value - guide.value);
   const GuideType effectiveType = guideTypeForEdgeLabel(edgeLabel, guide.type);
   if (heldOnly &&
       (!heldSnapLine || heldSnapLine->position != guide.value ||
        heldSnapLine->type != effectiveType)) {
    continue;
   }
   const float limit = heldOnly ? threshold * releaseMultiplier : threshold;
   const int priority = snapPriorityForType(priorities, effectiveType);
   const bool betterCandidate =
       !snapped ||
       (heldOnly ? dist < bestDist
                 : priority < bestPriority ||
                       (priority == bestPriority && dist < bestDist));
   if (dist <= limit && betterCandidate) {
    bestDist = dist;
    bestDelta = guide.value - value;
    bestLine = guide.value;
    bestValue = value;
    bestGuideType = guide.type;
    bestPriority = priority;
    bestEdgeLabel = edgeLabel;
    snapped = true;
   }
  }
 };

 if (heldSnapLine) {
  bestDist = threshold * releaseMultiplier;
  if (snapVertical) {
   trySnap(left, QStringLiteral("Left"), true);
   trySnap(center, QStringLiteral("X"), true);
   trySnap(right, QStringLiteral("Right"), true);
  } else {
   trySnap(top, QStringLiteral("Top"), true);
   trySnap(middle, QStringLiteral("Y"), true);
   trySnap(bottom, QStringLiteral("Bottom"), true);
  }
 }
 if (!snapped) {
  bestDist = threshold;
  bestPriority = static_cast<int>(priorities.size());
  if (snapVertical) {
   trySnap(left, QStringLiteral("Left"), false);
   trySnap(center, QStringLiteral("X"), false);
   trySnap(right, QStringLiteral("Right"), false);
  } else {
   trySnap(top, QStringLiteral("Top"), false);
   trySnap(middle, QStringLiteral("Y"), false);
   trySnap(bottom, QStringLiteral("Bottom"), false);
  }
 }
 if (!snapped) {
  return false;
 }

 if (selectedPriority) {
  *selectedPriority =
      snapPriorityForType(priorities,
                          guideTypeForEdgeLabel(bestEdgeLabel, bestGuideType));
 }
 if (snapVertical) {
  box.translate(bestDelta, 0.0);
 } else {
  box.translate(0.0, bestDelta);
 }
 const GuideType guideType = guideTypeForEdgeLabel(bestEdgeLabel, bestGuideType);
 activeSnapLines.push_back({snapVertical, bestLine, guideType});
 if (activeSnapLabels) {
  activeSnapLabels->push_back(
      {snapVertical,
       snapVertical ? QPointF(bestLine, static_cast<float>(box.center().y()))
                    : QPointF(static_cast<float>(box.center().x()), bestLine),
       QStringLiteral("%1 %2 px")
           .arg(bestEdgeLabel)
           .arg(static_cast<int>(std::lround(std::abs(bestLine - bestValue))))});
 }
 return snapped;
}

bool snapBoxBetweenGuides(QRectF& box, const std::vector<float>& guides,
                          const float threshold, const bool snapVertical,
                           const SnapLine* heldFirst,
                           const SnapLine* heldSecond,
                           const float releaseMultiplier,
                          std::vector<SnapLine>& activeSnapLines,
                          std::vector<SnapLabel>* activeSnapLabels)
{
 if (guides.size() < 2) {
  return false;
 }

 const float currentStart = snapVertical ? static_cast<float>(box.left())
                                          : static_cast<float>(box.top());
 const float span = snapVertical ? static_cast<float>(box.width())
                                 : static_cast<float>(box.height());

  if (heldFirst && heldSecond && heldFirst->isVertical == snapVertical &&
      heldSecond->isVertical == snapVertical &&
      heldFirst->type == GuideType::Spacing &&
      heldSecond->type == GuideType::Spacing) {
   for (std::size_t i = 0; i + 1 < guides.size(); ++i) {
    const float a = guides[i];
    const float b = guides[i + 1];
    if (a != heldFirst->position || b != heldSecond->position ||
        b - a <= span + 1.0f) {
     continue;
    }
    const float targetStart = a + (b - a - span) * 0.5f;
    const float bestDelta = targetStart - currentStart;
    if (std::abs(bestDelta) > threshold * releaseMultiplier) {
     break;
    }
    box.translate(snapVertical ? bestDelta : 0.0,
                  snapVertical ? 0.0 : bestDelta);
    activeSnapLines.push_back(*heldFirst);
    activeSnapLines.push_back(*heldSecond);
    if (activeSnapLabels) {
     activeSnapLabels->push_back(
         {snapVertical,
          snapVertical ? QPointF((a + b) * 0.5f,
                                 static_cast<float>(box.center().y()))
                       : QPointF(static_cast<float>(box.center().x()),
                                 (a + b) * 0.5f),
          QStringLiteral("%1 px").arg(static_cast<int>(std::lround(b - a)))});
    }
    return true;
   }
  }

 float bestDist = threshold;
 float bestDelta = 0.0f;
 float leftGuide = 0.0f;
 float rightGuide = 0.0f;
 bool snapped = false;

 for (std::size_t i = 0; i + 1 < guides.size(); ++i) {
  const float a = guides[i];
  const float b = guides[i + 1];
  const float gap = b - a;
  if (gap <= span + 1.0f) {
   continue;
  }
  const float targetStart = a + (gap - span) * 0.5f;
  const float dist = std::abs(currentStart - targetStart);
  if (dist <= threshold && (!snapped || dist < bestDist)) {
   bestDist = dist;
   bestDelta = targetStart - currentStart;
   leftGuide = a;
   rightGuide = b;
   snapped = true;
  }
 }

 if (snapped) {
  box.translate(snapVertical ? bestDelta : 0.0, snapVertical ? 0.0 : bestDelta);
  activeSnapLines.push_back({snapVertical, leftGuide, GuideType::Spacing});
  activeSnapLines.push_back({snapVertical, rightGuide, GuideType::Spacing});
  if (activeSnapLabels) {
   const float gap = rightGuide - leftGuide;
   activeSnapLabels->push_back(
       {snapVertical,
        snapVertical ? QPointF((leftGuide + rightGuide) * 0.5f,
                               static_cast<float>(box.center().y()))
                     : QPointF(static_cast<float>(box.center().x()),
                               (leftGuide + rightGuide) * 0.5f),
        QStringLiteral("%1 px")
            .arg(static_cast<int>(std::lround(gap)))});
  }
 }
 return snapped;
}

bool snapResizePointToGuides(QPointF& point, const TransformGizmo::HandleType handle,
                             const SnapGuideSet& guides, const float threshold,
                              const std::array<int, 7>& priorities,
                              const float releaseMultiplier,
                              const SnapLine* heldVertical,
                              const SnapLine* heldHorizontal,
                             std::vector<SnapLine>& activeSnapLines)
{
 bool snapped = false;
 const bool snapX = handle == TransformGizmo::HandleType::Scale_Center ||
                    handle == TransformGizmo::HandleType::Scale_L ||
                    handle == TransformGizmo::HandleType::Scale_R ||
                    handle == TransformGizmo::HandleType::Scale_TL ||
                    handle == TransformGizmo::HandleType::Scale_TR ||
                    handle == TransformGizmo::HandleType::Scale_BL ||
                    handle == TransformGizmo::HandleType::Scale_BR;
 const bool snapY = handle == TransformGizmo::HandleType::Scale_Center ||
                    handle == TransformGizmo::HandleType::Scale_T ||
                    handle == TransformGizmo::HandleType::Scale_B ||
                    handle == TransformGizmo::HandleType::Scale_TL ||
                    handle == TransformGizmo::HandleType::Scale_TR ||
                    handle == TransformGizmo::HandleType::Scale_BL ||
                    handle == TransformGizmo::HandleType::Scale_BR;

 if (snapX) {
  float snappedX = static_cast<float>(point.x());
  snapped |= snapValueToGuides(snappedX, guides.vertical, threshold, true,
                                priorities, releaseMultiplier, heldVertical,
                               activeSnapLines);
  point.setX(snappedX);
 }
 if (snapY) {
  float snappedY = static_cast<float>(point.y());
  snapped |= snapValueToGuides(snappedY, guides.horizontal, threshold, false,
                                priorities, releaseMultiplier, heldHorizontal,
                               activeSnapLines);
  point.setY(snappedY);
 }
 return snapped;
}

float textEffectMargin(const ArtifactTextLayer& textLayer)
{
 return 24.0f +
        (textLayer.isStrokeEnabled() ? textLayer.strokeWidth() : 0.0f) +
        (textLayer.isShadowEnabled() ? textLayer.shadowBlur() * 2.0f : 0.0f);
}

void drawTransformedLine(ArtifactIRenderer* renderer,
                         const QTransform& transform,
                         const QPointF& localA,
                         const QPointF& localB,
                         const FloatColor& color,
                         const float thickness)
{
 const QPointF a = transform.map(localA);
 const QPointF b = transform.map(localB);
 renderer->drawSolidLine({static_cast<float>(a.x()), static_cast<float>(a.y())},
                         {static_cast<float>(b.x()), static_cast<float>(b.y())},
                         color, thickness);
}

void drawTransformedDashedLine(ArtifactIRenderer* renderer,
                               const QTransform& transform,
                               const QPointF& localA,
                               const QPointF& localB,
                               const FloatColor& color,
                               const float thickness,
                               const float dashLength,
                               const float gapLength)
{
 const QPointF a = transform.map(localA);
 const QPointF b = transform.map(localB);
 renderer->drawDashedLineLocal({static_cast<float>(a.x()), static_cast<float>(a.y())},
                               {static_cast<float>(b.x()), static_cast<float>(b.y())},
                               thickness, dashLength, gapLength, color);
}

void drawTransformedRect(ArtifactIRenderer* renderer,
                         const QTransform& transform,
                         const QRectF& localRect,
                         const FloatColor& color,
                         const float thickness)
{
 if (!localRect.isValid() || localRect.width() <= 0.0 || localRect.height() <= 0.0) {
  return;
 }

 drawTransformedLine(renderer, transform, localRect.topLeft(), localRect.topRight(),
                     color, thickness);
 drawTransformedLine(renderer, transform, localRect.topRight(), localRect.bottomRight(),
                     color, thickness);
 drawTransformedLine(renderer, transform, localRect.bottomRight(), localRect.bottomLeft(),
                     color, thickness);
 drawTransformedLine(renderer, transform, localRect.bottomLeft(), localRect.topLeft(),
                     color, thickness);
}

void drawTransformedDashedRect(ArtifactIRenderer* renderer,
                               const QTransform& transform,
                               const QRectF& localRect,
                               const FloatColor& color,
                               const float thickness,
                               const float dashLength,
                               const float gapLength)
{
 if (!localRect.isValid() || localRect.width() <= 0.0 || localRect.height() <= 0.0) {
  return;
 }

 drawTransformedDashedLine(renderer, transform, localRect.topLeft(), localRect.topRight(),
                           color, thickness, dashLength, gapLength);
 drawTransformedDashedLine(renderer, transform, localRect.topRight(), localRect.bottomRight(),
                           color, thickness, dashLength, gapLength);
 drawTransformedDashedLine(renderer, transform, localRect.bottomRight(), localRect.bottomLeft(),
                           color, thickness, dashLength, gapLength);
 drawTransformedDashedLine(renderer, transform, localRect.bottomLeft(), localRect.topLeft(),
                           color, thickness, dashLength, gapLength);
}

QPointF applyScaleRotateToVector(const QPointF& v, const float scaleX, const float scaleY, const float rotationDegrees)
{
 const double radians = rotationDegrees * (kPi / 180.0f);
 const double cosA = std::cos(radians);
 const double sinA = std::sin(radians);
 const double sx = v.x() * scaleX;
 const double sy = v.y() * scaleY;
 return QPointF(sx * cosA - sy * sinA, sx * sinA + sy * cosA);
}

FloatColor brighten(const FloatColor& color, const float factor)
{
 return {
  std::clamp(color.r() * factor, 0.0f, 1.0f),
  std::clamp(color.g() * factor, 0.0f, 1.0f),
  std::clamp(color.b() * factor, 0.0f, 1.0f),
  color.a()
 };
}

float pointDistance(const QPointF& a, const QPointF& b)
{
 const float dx = static_cast<float>(a.x() - b.x());
 const float dy = static_cast<float>(a.y() - b.y());
 return std::sqrt(dx * dx + dy * dy);
}

float pointDistance(const QPointF& a, const Detail::float2& b)
{
 return pointDistance(a, QPointF(b.x, b.y));
}

float pointDistance(const Detail::float2& a, const QPointF& b)
{
 return pointDistance(QPointF(a.x, a.y), b);
}

struct RotateRingGeometry {
 QPointF centerWorld;
 float baseRadius = 0.0f;
 float ringRadius = 0.0f;
 float innerRadius = 0.0f;
 float outerRadius = 0.0f;
 float ringThickness = 0.0f;
 float hitRadius = 0.0f;
 float hitThickness = 0.0f;
 float gripRadius = 0.0f;
 float gripSize = 0.0f;
};

RotateRingGeometry makeVisualRotateRingGeometry(const RotateRingGeometry& geo)
{
 RotateRingGeometry visual = geo;
 visual.ringRadius = std::max(12.0f, geo.ringRadius * 0.5f);
 visual.ringThickness = std::max(2.2f, geo.ringThickness * 0.82f);
 visual.innerRadius = std::max(1.0f,
                               visual.ringRadius - visual.ringThickness * GizmoVisualStyle::rotateRingInnerScale);
 visual.outerRadius = visual.ringRadius + visual.ringThickness * GizmoVisualStyle::rotateRingShadowBoost;
 visual.gripRadius = visual.ringRadius + std::max(GizmoVisualStyle::rotateGripPadding * 0.5f, 4.0f);
 visual.gripSize = std::max(GizmoVisualStyle::rotateGripSize * 0.75f, 3.0f);
 return visual;
}

RotateRingGeometry computeRotateRingGeometry(const QRectF& localRect,
                                            const QTransform& globalTransform,
                                            float invZoom)
{
 RotateRingGeometry geo;
 geo.centerWorld = globalTransform.map(localRect.center());

 const QPointF tl = globalTransform.map(localRect.topLeft());
 const QPointF tr = globalTransform.map(localRect.topRight());
 const QPointF bl = globalTransform.map(localRect.bottomLeft());
 const QPointF br = globalTransform.map(localRect.bottomRight());

 geo.baseRadius = std::max({pointDistance(geo.centerWorld, tl),
                            pointDistance(geo.centerWorld, tr),
                            pointDistance(geo.centerWorld, bl),
                            pointDistance(geo.centerWorld, br)});
 geo.ringRadius = geo.baseRadius + std::max(GizmoVisualStyle::rotateRingPadding * invZoom, 14.0f);
 geo.ringThickness = std::max(GizmoVisualStyle::rotateRingThickness * invZoom, 2.2f);
 geo.innerRadius = std::max(1.0f, geo.ringRadius - geo.ringThickness * GizmoVisualStyle::rotateRingInnerScale);
 geo.outerRadius = geo.ringRadius + geo.ringThickness * GizmoVisualStyle::rotateRingShadowBoost;
 geo.hitRadius = geo.ringRadius;
 geo.hitThickness = std::max(geo.ringThickness * GizmoVisualStyle::rotateRingHitBoost, 9.0f * invZoom);
 geo.gripRadius = geo.ringRadius + std::max(GizmoVisualStyle::rotateGripPadding * invZoom, 7.0f);
 geo.gripSize = std::max(GizmoVisualStyle::rotateGripSize * invZoom, 4.0f);
 return geo;
}

float angleDegreesAround(const QPointF& center, const QPointF& point)
{
 return static_cast<float>(std::atan2(point.y() - center.y(), point.x() - center.x()) *
                           180.0 / kPi);
}

float normalizeAngleDeltaDegrees(float deltaDegrees)
{
 while (deltaDegrees > 180.0f) {
  deltaDegrees -= 360.0f;
 }
 while (deltaDegrees < -180.0f) {
  deltaDegrees += 360.0f;
 }
 return deltaDegrees;
}

QPointF pointOnCircle(const QPointF& center, float radius, float angleDegrees)
{
 const float radians = angleDegrees * (kPi / 180.0f);
 return QPointF(center.x() + std::cos(radians) * radius,
                center.y() + std::sin(radians) * radius);
}

void drawArc(ArtifactIRenderer* renderer,
             const QPointF& center,
             float radius,
             float startAngleDegrees,
             float sweepDegrees,
             const FloatColor& color,
             float thickness)
{
 if (!renderer || radius <= 0.0f || std::abs(sweepDegrees) <= 0.01f) {
  return;
 }

 const int segments = std::max(12, static_cast<int>(std::ceil(std::abs(sweepDegrees) / GizmoVisualStyle::rotateArcStep)));

 // thread_local バッファを再利用してヒープアロケーションを排除
 static thread_local std::vector<Detail::float2> points;
 points.resize(segments + 1);

 const float angleStep = sweepDegrees / segments;
 const float radStep = angleStep * (kPi / 180.0f);
 const float radStart = startAngleDegrees * (kPi / 180.0f);

 for (int i = 0; i <= segments; ++i) {
  const float angle = radStart + i * radStep;
  points[i] = { static_cast<float>(center.x() + std::cos(angle) * radius),
                static_cast<float>(center.y() + std::sin(angle) * radius) };
 }

 renderer->drawPolyline(points, color, thickness);
}

void drawEllipse(ArtifactIRenderer* renderer,
                 const QPointF& center,
                 float radiusX,
                 float radiusY,
                 float rotationDegrees,
                 const FloatColor& color,
                 float thickness)
{
 if (!renderer || radiusX <= 0.0f || radiusY <= 0.0f) {
  return;
 }

 constexpr int segments = 48;
 static thread_local std::vector<Detail::float2> points;
 points.resize(segments + 1);

 const float rot = rotationDegrees * (kPi / 180.0f);
 const float c = std::cos(rot);
 const float s = std::sin(rot);
 for (int i = 0; i <= segments; ++i) {
  const float a = (static_cast<float>(i) / static_cast<float>(segments)) * kPi * 2.0f;
  const float x = std::cos(a) * radiusX;
  const float y = std::sin(a) * radiusY;
  points[i] = {
      static_cast<float>(center.x() + x * c - y * s),
      static_cast<float>(center.y() + x * s + y * c)};
 }
 renderer->drawPolyline(points, color, thickness);
}

void drawRotateTickMarks(ArtifactIRenderer* renderer,
                         const RotateRingGeometry& geo,
                         const FloatColor& minorColor,
                         const FloatColor& majorColor,
                         float invZoom)
{
 if (!renderer) {
  return;
 }

 const float minorLength = std::max(5.0f * invZoom, 4.0f);
 const float majorLength = std::max(9.0f * invZoom, 6.0f);
 const float minorThickness = std::max(0.9f, 0.8f * invZoom);
 const float majorThickness = std::max(1.15f, 1.0f * invZoom);

 for (int step = 0; step < 24; ++step) {
  const float angle = -90.0f + static_cast<float>(step) * GizmoVisualStyle::rotateTickMajor;
  const bool isMajor = (step % 6) == 0;
  const float tickLength = isMajor ? majorLength : minorLength;
  const QPointF outer = pointOnCircle(geo.centerWorld, geo.outerRadius + tickLength, angle);
  const QPointF inner = pointOnCircle(geo.centerWorld, geo.outerRadius + std::max(1.4f * invZoom, 1.0f), angle);
  const FloatColor color = isMajor ? majorColor : minorColor;
  renderer->drawSolidLine({static_cast<float>(inner.x()), static_cast<float>(inner.y())},
                          {static_cast<float>(outer.x()), static_cast<float>(outer.y())},
                          color, isMajor ? majorThickness : minorThickness);
 }
}

void drawRotateLeader(ArtifactIRenderer* renderer,
                      const QPointF& center,
                      const QPointF& grip,
                      const FloatColor& color,
                      float invZoom)
{
 if (!renderer) {
  return;
 }

 const float leaderThickness = std::max(1.8f, 1.35f * invZoom);
 renderer->drawSolidLine({static_cast<float>(center.x()), static_cast<float>(center.y())},
                         {static_cast<float>(grip.x()), static_cast<float>(grip.y())},
                         color, leaderThickness);

 const QPointF dir = grip - center;
 const float len = std::max(1.0f, static_cast<float>(std::sqrt(dir.x() * dir.x() + dir.y() * dir.y())));
 const QPointF n(dir.x() / len, dir.y() / len);
 const QPointF t(-n.y(), n.x());
 const float arrowLen = std::max(7.0f * invZoom, 5.0f);
 const QPointF tip = grip;
 const QPointF back = tip - n * arrowLen;
 renderer->drawSolidLine({static_cast<float>(back.x() + t.x() * arrowLen * 0.45f),
                          static_cast<float>(back.y() + t.y() * arrowLen * 0.45f)},
                         {static_cast<float>(tip.x()),
                          static_cast<float>(tip.y())},
                         color, leaderThickness);
 renderer->drawSolidLine({static_cast<float>(back.x() - t.x() * arrowLen * 0.45f),
                          static_cast<float>(back.y() - t.y() * arrowLen * 0.45f)},
                         {static_cast<float>(tip.x()),
                          static_cast<float>(tip.y())},
                         color, leaderThickness);
}

void drawRotateCardinalMarks(ArtifactIRenderer* renderer,
                             const RotateRingGeometry& geo,
                             const FloatColor& majorColor,
                             const FloatColor& minorColor,
                             float invZoom)
{
 if (!renderer) {
  return;
 }

 const float majorLength = std::max(12.0f * invZoom, 8.0f);
 const float minorLength = std::max(6.0f * invZoom, 4.5f);
 const float majorThickness = std::max(1.4f, 1.2f * invZoom);
 const float minorThickness = std::max(1.0f, 0.9f * invZoom);

 for (int i = 0; i < 4; ++i) {
  const float angle = -90.0f + static_cast<float>(i) * GizmoVisualStyle::rotateCardinalStep;
  const bool isMajor = (i % 2) == 0;
  const float outLength = geo.outerRadius + (isMajor ? majorLength : minorLength);
  const QPointF inner = pointOnCircle(geo.centerWorld, geo.outerRadius + std::max(1.0f, 0.8f * invZoom), angle);
  const QPointF outer = pointOnCircle(geo.centerWorld, outLength, angle);
  const FloatColor color = isMajor ? majorColor : minorColor;
  renderer->drawSolidLine({static_cast<float>(inner.x()), static_cast<float>(inner.y())},
                          {static_cast<float>(outer.x()), static_cast<float>(outer.y())},
                          color, isMajor ? majorThickness : minorThickness);
 }
}

void drawArrowHead(ArtifactIRenderer* renderer,
                   const QPointF& tip,
                   const QPointF& dir,
                   const FloatColor& color,
                   float invZoom)
{
 if (!renderer) {
  return;
 }

 const float len = std::max(1.0f, static_cast<float>(std::sqrt(dir.x() * dir.x() + dir.y() * dir.y())));
 const QPointF n(dir.x() / len, dir.y() / len);
 const QPointF t(-n.y(), n.x());
 const float arrowLen = std::max(12.0f * invZoom, 8.0f);
 const float arrowHalf = arrowLen * 0.50f;
 const QPointF base = tip - n * arrowLen;
 const QPointF p0{static_cast<float>(tip.x()), static_cast<float>(tip.y())};
 const QPointF pL{static_cast<float>(base.x() + t.x() * arrowHalf),
                  static_cast<float>(base.y() + t.y() * arrowHalf)};
 const QPointF pR{static_cast<float>(base.x() - t.x() * arrowHalf),
                  static_cast<float>(base.y() - t.y() * arrowHalf)};
 // 塗り潰し三角形で矢印を描画
 renderer->drawSolidTriangleLocal(
     {static_cast<float>(p0.x()), static_cast<float>(p0.y())},
     {static_cast<float>(pL.x()), static_cast<float>(pL.y())},
     {static_cast<float>(pR.x()), static_cast<float>(pR.y())},
     color);
}

void drawMoveArrow(ArtifactIRenderer* renderer,
                   const QPointF& center,
                   const QPointF& tip,
                   const FloatColor& color,
                   float invZoom,
                   bool active)
{
 if (!renderer) {
  return;
 }

  const QPointF dir = tip - center;
  const float len = std::max(1.0f, static_cast<float>(std::sqrt(dir.x() * dir.x() + dir.y() * dir.y())));
  const QPointF n(dir.x() / len, dir.y() / len);
  const float arrowLen = std::max(13.5f * invZoom, 9.0f);
  const QPointF shaftEnd = tip - n * arrowLen;
  const FloatColor shadow{0.0f, 0.0f, 0.0f, active ? 0.42f : 0.30f};
  renderer->drawSolidLine({static_cast<float>(center.x() + 1.0f * invZoom),
                           static_cast<float>(center.y() + 1.0f * invZoom)},
                          {static_cast<float>(shaftEnd.x() + 1.0f * invZoom),
                           static_cast<float>(shaftEnd.y() + 1.0f * invZoom)},
                          shadow, std::max(1.75f, 1.40f * invZoom));
  renderer->drawSolidLine({static_cast<float>(center.x()), static_cast<float>(center.y())},
                          {static_cast<float>(shaftEnd.x()), static_cast<float>(shaftEnd.y())},
                          brighten(color, active ? 1.08f : 0.96f),
                          std::max(1.75f, 1.40f * invZoom));
   renderer->drawSolidLine({static_cast<float>(center.x() - 0.35f * invZoom),
                            static_cast<float>(center.y() - 0.35f * invZoom)},
                           {static_cast<float>(shaftEnd.x() - 0.35f * invZoom),
                            static_cast<float>(shaftEnd.y() - 0.35f * invZoom)},
                           brighten(color, 1.18f), std::max(1.2f, 1.0f * invZoom));
   drawArrowHead(renderer, tip, dir, color, invZoom);
}

void drawAxisLabel(ArtifactIRenderer* renderer,
                   const QPointF& tip,
                   const QPointF& dir,
                   const QString& text,
                   const FloatColor& color,
                   bool active)
{
 if (!renderer || text.isEmpty()) {
  return;
 }

 const float dirLen = static_cast<float>(std::sqrt(dir.x() * dir.x() + dir.y() * dir.y()));
 const QPointF n = dirLen > 0.001f ? QPointF(dir.x() / dirLen, dir.y() / dirLen) : QPointF(1.0, 0.0);
 const QPointF perp(-n.y(), n.x());
 const float zoom = std::max(0.001f, renderer->getZoom());
 const float invZoom = 1.0f / zoom;
 const QPointF labelPos = tip + n * (13.0f * invZoom) + perp * (4.0f * invZoom);
 const float half = std::clamp(4.4f * invZoom, 2.6f, 8.0f);
 const float shadowOffset = std::max(0.8f, 0.75f * invZoom);
 const float thickness = std::max(1.0f, 1.35f * invZoom);
 const FloatColor main = brighten(color, active ? 1.20f : 1.05f);
 const FloatColor shadow{0.0f, 0.0f, 0.0f, active ? 0.70f : 0.52f};

 auto stroke = [&](const QPointF& a, const QPointF& b, const FloatColor& c, float offset) {
  renderer->drawSolidLine(
      {static_cast<float>(a.x() + offset), static_cast<float>(a.y() + offset)},
      {static_cast<float>(b.x() + offset), static_cast<float>(b.y() + offset)},
      c, thickness);
 };
 auto drawStroke = [&](const QPointF& a, const QPointF& b) {
  stroke(a, b, shadow, shadowOffset);
  stroke(a, b, main, 0.0f);
 };

 if (text == QStringLiteral("X")) {
  drawStroke(labelPos + QPointF(-half, -half), labelPos + QPointF(half, half));
  drawStroke(labelPos + QPointF(-half, half), labelPos + QPointF(half, -half));
 } else if (text == QStringLiteral("Y")) {
  drawStroke(labelPos + QPointF(-half, -half), labelPos);
  drawStroke(labelPos + QPointF(half, -half), labelPos);
  drawStroke(labelPos, labelPos + QPointF(0.0, half));
 }
}

void drawCanvasRectOutline(ArtifactIRenderer* renderer,
                           const QRectF& rect,
                           const FloatColor& color,
                           const float thickness = 1.0f)
{
 if (!renderer || !rect.isValid() || rect.width() <= 0.0 || rect.height() <= 0.0) {
  return;
 }
 const Detail::float2 tl{static_cast<float>(rect.left()), static_cast<float>(rect.top())};
 const Detail::float2 tr{static_cast<float>(rect.right()), static_cast<float>(rect.top())};
 const Detail::float2 br{static_cast<float>(rect.right()), static_cast<float>(rect.bottom())};
 const Detail::float2 bl{static_cast<float>(rect.left()), static_cast<float>(rect.bottom())};
 renderer->drawSolidLine(tl, tr, color, thickness);
 renderer->drawSolidLine(tr, br, color, thickness);
 renderer->drawSolidLine(br, bl, color, thickness);
 renderer->drawSolidLine(bl, tl, color, thickness);
}

void drawBoxHandle(ArtifactIRenderer* renderer,
                   const QPointF& center,
                   float size,
                   const FloatColor& fill,
                   const FloatColor& outline,
                   float invZoom,
                   bool active = false);

void drawScaleCenterHandle(ArtifactIRenderer* renderer,
                           const QPointF& center,
                           const QPointF& xAxisDir,
                           float invZoom,
                           bool active)
{
 if (!renderer) {
  return;
 }

 // Note (2026-09-04): The previous Y+ axis line + tip handle drew a vertical
 // stroke through the layer and a handle outside the bounding box on tall
 // layers. That double-cross visual was the "X 線ノイズ" reported in
 // docs/technical/GIZMO_IMPLEMENTATION_STATUS_2026-04-10.md. The X+ axis
 // handle is kept for accessibility / X-axis nudge, but the Y+ line is
 // removed because it added visual noise without adding interactive value
 // (uniform / aspect scale lives on corner handles, not on this center
 // handle). Aspect lock behavior is preserved on corner handles; see
 // isCornerScaleHandle() in the drag handler.
   const float shaftLen = std::max(14.0f, 32.0f * invZoom);
 const float handleSize = std::clamp(8.0f + 5.0f * invZoom, 8.0f, 15.0f);
 const FloatColor xColor = active ? FloatColor{1.0f, 0.38f, 0.15f, 1.0f}
                                  : FloatColor{0.98f, 0.18f, 0.06f, 1.0f};
 const FloatColor outline = active ? FloatColor{1.0f, 1.0f, 1.0f, 1.0f}
                                   : FloatColor{0.12f, 0.12f, 0.12f, 1.0f};

 const QPointF xTip = center + xAxisDir * shaftLen;
 const FloatColor xShadow{0.0f, 0.0f, 0.0f, active ? 0.42f : 0.30f};
 const float lineThickness = std::max(1.4f, 1.15f * invZoom);

 renderer->drawSolidLine({static_cast<float>(center.x() + 1.0f * invZoom),
                          static_cast<float>(center.y() + 1.0f * invZoom)},
                         {static_cast<float>(xTip.x() + 1.0f * invZoom),
                          static_cast<float>(xTip.y() + 1.0f * invZoom)},
                         xShadow, lineThickness);
 renderer->drawSolidLine({static_cast<float>(center.x()), static_cast<float>(center.y())},
                         {static_cast<float>(xTip.x()), static_cast<float>(xTip.y())},
                         brighten(xColor, active ? 1.06f : 0.98f), lineThickness);
 drawBoxHandle(renderer, xTip, handleSize, brighten(xColor, 1.08f), outline, invZoom, active);

 drawBoxHandle(renderer, center, std::clamp(handleSize * 1.08f, 8.0f, 16.0f),
               active ? FloatColor{1.0f, 0.92f, 0.35f, 1.0f}
                      : FloatColor{0.95f, 0.95f, 0.98f, 0.96f},
               outline, invZoom, active);
}

float distanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
 const QPointF ab = b - a;
 const QPointF ap = p - a;
 const float abLenSq = static_cast<float>(ab.x() * ab.x() + ab.y() * ab.y());
 if (abLenSq <= 0.0001f) {
  return pointDistance(p, a);
 }
 float t = static_cast<float>((ap.x() * ab.x() + ap.y() * ab.y()) / abLenSq);
 t = std::clamp(t, 0.0f, 1.0f);
 const QPointF proj = a + ab * t;
 return pointDistance(p, proj);
}

void drawBoxHandle(ArtifactIRenderer* renderer,
                   const QPointF& center,
                   float size,
                   const FloatColor& fill,
                   const FloatColor& outline,
                   float invZoom,
                   bool active)
{
 if (!renderer) {
  return;
 }

 const float half = size * 0.5f;
 const float glowPad = active ? std::max(2.2f, 2.0f * invZoom) : std::max(1.0f, 0.8f * invZoom);
 const float shadowShift = std::max(1.0f, 0.9f * invZoom);
 const float innerInset = std::clamp(size * 0.16f, 1.0f, 2.4f);
 const float coreInset = std::clamp(size * 0.28f, 1.4f, 3.0f);
 const FloatColor shadow = {0.0f, 0.0f, 0.0f, active ? 0.42f : 0.28f};
 const FloatColor glow = {fill.r(), fill.g(), fill.b(), active ? 0.26f : 0.12f};

 renderer->drawSolidRect(static_cast<float>(center.x() - half - glowPad),
                         static_cast<float>(center.y() - half - glowPad),
                         size + glowPad * 2.0f,
                         size + glowPad * 2.0f,
                         glow, 1.0f);
 renderer->drawSolidRect(static_cast<float>(center.x() - half + shadowShift),
                         static_cast<float>(center.y() - half + shadowShift),
                         size, size,
                         shadow, 1.0f);
 renderer->drawSolidRect(static_cast<float>(center.x() - half),
                         static_cast<float>(center.y() - half),
                         size, size,
                         brighten(fill, active ? 1.14f : 1.08f), 1.0f);
 renderer->drawSolidRect(static_cast<float>(center.x() - half + innerInset),
                         static_cast<float>(center.y() - half + innerInset),
                         std::max(1.0f, size - innerInset * 2.0f),
                         std::max(1.0f, size - innerInset * 2.0f),
                         brighten(fill, active ? 1.32f : 1.18f), 1.0f);
 renderer->drawSolidRect(static_cast<float>(center.x() - half + coreInset),
                         static_cast<float>(center.y() - half + coreInset),
                         std::max(1.0f, size - coreInset * 2.0f),
                         std::max(1.0f, size - coreInset * 2.0f),
                         brighten(fill, active ? 0.92f : 0.98f), 1.0f);
 drawCanvasRectOutline(
     renderer, QRectF(center.x() - half, center.y() - half, size, size),
     active ? FloatColor{1.0f, 1.0f, 1.0f, 1.0f} : outline);
 drawCanvasRectOutline(
     renderer,
     QRectF(center.x() - half + innerInset, center.y() - half + innerInset,
            std::max(1.0f, size - innerInset * 2.0f),
            std::max(1.0f, size - innerInset * 2.0f)),
     FloatColor{1.0f, 1.0f, 1.0f, active ? 0.82f : 0.56f});
}

QPointF offsetPointAwayFromCenter(const QPointF& center, const QPointF& point, float amount)
{
 const QPointF delta = point - center;
 const float len = std::max(1.0f, static_cast<float>(std::sqrt(delta.x() * delta.x() + delta.y() * delta.y())));
 return point + QPointF(delta.x() / len * amount, delta.y() / len * amount);
}

QPointF offsetPointAwayFromCenter(const QPointF& center, const Detail::float2& point, float amount)
{
 return offsetPointAwayFromCenter(center, QPointF(point.x, point.y), amount);
}

QPointF resizeBadgeAnchorForHandle(const QRectF& box, const TransformGizmo::HandleType handle)
{
 switch (handle) {
 case TransformGizmo::HandleType::Scale_TL:
  return box.topLeft();
 case TransformGizmo::HandleType::Scale_TR:
  return box.topRight();
 case TransformGizmo::HandleType::Scale_BL:
  return box.bottomLeft();
 case TransformGizmo::HandleType::Scale_BR:
  return box.bottomRight();
 case TransformGizmo::HandleType::Scale_T:
  return QPointF(box.center().x(), box.top());
 case TransformGizmo::HandleType::Scale_B:
  return QPointF(box.center().x(), box.bottom());
 case TransformGizmo::HandleType::Scale_L:
  return QPointF(box.left(), box.center().y());
 case TransformGizmo::HandleType::Scale_R:
  return QPointF(box.right(), box.center().y());
 case TransformGizmo::HandleType::Scale_Center:
  return box.bottomRight();
 default:
  return box.topLeft();
 }
}

void updateResizeBadgeLines(std::vector<QString>& lines,
                            const QRectF& startBox,
                            const QRectF& currentBox,
                            const bool anchorCenter)
{
 if (!startBox.isValid() || !currentBox.isValid() ||
     startBox.width() <= 0.0 || startBox.height() <= 0.0) {
  lines.clear();
  return;
 }

 const int width = std::max(1, static_cast<int>(std::lround(currentBox.width())));
 const int height = std::max(1, static_cast<int>(std::lround(currentBox.height())));
 const int deltaWidth = static_cast<int>(
     std::lround(currentBox.width() - startBox.width()));
 const int deltaHeight = static_cast<int>(
     std::lround(currentBox.height() - startBox.height()));
 const double scaleX = currentBox.width() / startBox.width() * 100.0;
 const double scaleY = currentBox.height() / startBox.height() * 100.0;

 lines.clear();
 lines.reserve(anchorCenter ? 4 : 3);
 lines.push_back(QStringLiteral("%1 × %2 px").arg(width).arg(height));
 lines.push_back(QStringLiteral("Scale X %1%  Y %2%")
                     .arg(QString::number(scaleX, 'f', 1))
                     .arg(QString::number(scaleY, 'f', 1)));
 lines.push_back(QStringLiteral("ΔW %1%2 px  ΔH %3%4 px")
                     .arg(deltaWidth >= 0 ? QStringLiteral("+") : QString())
                     .arg(deltaWidth)
                     .arg(deltaHeight >= 0 ? QStringLiteral("+") : QString())
                     .arg(deltaHeight));
 if (anchorCenter) {
  lines.push_back(QStringLiteral("Anchor Center"));
 }
}

void drawResizeBadge(ArtifactIRenderer* renderer,
                     const QRectF& box,
                     const QPointF& anchor,
                     const std::vector<QString>& lines,
                     const QColor& accentColor,
                     float invZoom)
{
 if (!renderer || !box.isValid() || lines.empty()) {
  return;
 }

 QFont badgeFont = QApplication::font();
 badgeFont.setPointSizeF(std::max(10.0, static_cast<double>(badgeFont.pointSizeF()) + 1.0));
 badgeFont.setBold(true);
 const QFontMetrics fm(badgeFont);
 float textW = 0.0f;
 for (const auto& line : lines) {
  textW = std::max(textW, static_cast<float>(fm.horizontalAdvance(line.trimmed())));
 }
 textW += 28.0f;
 const float lineH = static_cast<float>(fm.height());
 const float lineGap = 3.0f;
 const float textH = static_cast<float>(lines.size()) * lineH +
                     std::max(0.0f, static_cast<float>(lines.size() - 1) * lineGap) +
                     16.0f;
 const float gap = std::max(12.0f, 14.0f * invZoom);
 const float margin = std::max(8.0f, 10.0f * invZoom);

 const QPointF outward = anchor - box.center();
 QPointF pos(anchor.x() + (outward.x() >= 0.0 ? gap : -gap - textW),
             anchor.y() + (outward.y() >= 0.0 ? gap : -gap - textH));

 auto clampToBounds = [&](const float minX, const float minY, const float maxX, const float maxY) {
  pos.setX(std::clamp(static_cast<float>(pos.x()), minX, maxX));
  pos.setY(std::clamp(static_cast<float>(pos.y()), minY, maxY));
 };

 auto comp = ArtifactProjectService::instance()->currentComposition().lock();
 if (comp) {
  const auto size = comp->settings().compositionSize();
  const float compW = static_cast<float>(size.width() > 0 ? size.width() : 1920);
  const float compH = static_cast<float>(size.height() > 0 ? size.height() : 1080);
  const float maxX = std::max(margin, compW - margin - textW);
  const float maxY = std::max(margin, compH - margin - textH);
  clampToBounds(margin, margin, maxX, maxY);
 }

 const QRectF textRect(pos.x(), pos.y(), textW, textH);
 renderer->drawOverlayPanel(static_cast<float>(textRect.left()),
                            static_cast<float>(textRect.top()),
                            static_cast<float>(textRect.width()),
                            static_cast<float>(textRect.height()),
                            FloatColor{0.04f, 0.05f, 0.07f, 0.86f},
                            FloatColor{0.96f, 0.54f, 0.18f, 0.92f});

 for (size_t i = 0; i < lines.size(); ++i) {
  const QString line = lines[i].trimmed();
  if (line.isEmpty()) {
   continue;
  }
  const QRectF lineRect(textRect.left() + 12.0f,
                        textRect.top() + 8.0f + static_cast<float>(i) * (lineH + lineGap),
                        textRect.width() - 24.0f,
                        lineH);
  renderer->drawText(lineRect, line, badgeFont,
                     FloatColor{0.97f, 0.98f, 1.0f, 1.0f},
                     Qt::AlignLeft | Qt::AlignVCenter);
 }
}

struct TransformSnapshot {
 int64_t frame = 0;
 int64_t timeScale = 24;
 bool hasPositionKey = false;
 bool hasRotationKey = false;
 bool hasScaleKey = false;
 bool positionAnimated = false;
 bool rotationAnimated = false;
 bool scaleAnimated = false;
 bool hasTextBoxState = false;
 float positionX = 0.0f;
 float positionY = 0.0f;
 float rotation = 0.0f;
 float scaleX = 1.0f;
 float scaleY = 1.0f;
 float anchorX = 0.0f;
 float anchorY = 0.0f;
 float anchorZ = 0.0f;
 float textBoxWidth = 0.0f;
 float textBoxHeight = 0.0f;
};

TransformSnapshot captureTransformSnapshot(const ArtifactAbstractLayerPtr& layer,
                                            const ArtifactCore::RationalTime& time)
{
 TransformSnapshot snapshot;
 if (!layer) {
  snapshot.frame = time.value();
  snapshot.timeScale = time.scale();
  return snapshot;
 }

 const auto& t3d = layer->transform3D();
 // Persist the time in the transform's own keyframe storage domain. Callers
 // build times with the composition-level scale, so keeping the caller's
 // scale here would let undo/redo and cancel address a different frame than
 // the one AnimatableTransform3D actually wrote to.
 snapshot.timeScale = layer->keyframeTimeScale();
 snapshot.frame = time.toFrameCount(snapshot.timeScale);
 snapshot.hasPositionKey = t3d.hasPositionKeyFrameAt(time);
 snapshot.hasRotationKey = t3d.hasRotationKeyFrameAt(time);
 snapshot.hasScaleKey = t3d.hasScaleKeyFrameAt(time);
 snapshot.positionAnimated = t3d.getPositionKeyFrameCount() > 0;
 snapshot.rotationAnimated = t3d.getRotationKeyFrameCount() > 0;
 snapshot.scaleAnimated = t3d.getScaleKeyFrameCount() > 0;
 const auto evaluated = t3d.snapshotAt(time);
 snapshot.positionX = evaluated.positionX;
 snapshot.positionY = evaluated.positionY;
 snapshot.rotation = evaluated.rotation;
 snapshot.scaleX = evaluated.scaleX;
 snapshot.scaleY = evaluated.scaleY;
 snapshot.anchorX = evaluated.anchorX;
 snapshot.anchorY = evaluated.anchorY;
 snapshot.anchorZ = evaluated.anchorZ;

 if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
  snapshot.hasTextBoxState = true;
  snapshot.textBoxWidth = textLayer->maxWidth();
  snapshot.textBoxHeight = textLayer->boxHeight();
 }

 return snapshot;
}

void setAbsolutePosition(ArtifactCore::AnimatableTransform3D& t3d,
                         const ArtifactCore::RationalTime& time,
                         float x, float y)
{
 const float initialX = t3d.snapshotAt(time).positionX - t3d.positionXAt(time);
 const float initialY = t3d.snapshotAt(time).positionY - t3d.positionYAt(time);
 t3d.setPosition(time, x - initialX, y - initialY);
}

void syncAnimatedProperty(const ArtifactAbstractLayerPtr& layer,
                          const QString& propertyPath,
                          const ArtifactCore::RationalTime& time,
                          const QVariant& value)
{
 if (!layer) {
  return;
 }
 const auto property = layer->getProperty(propertyPath);
 if (property && property->isAnimatable() && property->hasKeyFrames()) {
  property->addKeyFrame(time, value);
 }
}

void syncAnimatedPositionProperties(const ArtifactAbstractLayerPtr& layer,
                                    const ArtifactCore::RationalTime& time,
                                    float x, float y)
{
 syncAnimatedProperty(layer, QStringLiteral("transform.position.x"), time, x);
 syncAnimatedProperty(layer, QStringLiteral("transform.position.y"), time, y);
}

void applyPositionSnapshot(ArtifactCore::AnimatableTransform3D& t3d,
                           const ArtifactCore::RationalTime& time,
                           const TransformSnapshot& snapshot)
{
 if (snapshot.hasPositionKey) {
  setAbsolutePosition(t3d, time, snapshot.positionX, snapshot.positionY);
 } else {
  t3d.removePositionKeyFrameAt(time);
  if (!snapshot.positionAnimated) {
   t3d.setInitialPosition(time, snapshot.positionX, snapshot.positionY);
  }
 }
}

void applyRotationSnapshot(ArtifactCore::AnimatableTransform3D& t3d,
                           const ArtifactCore::RationalTime& time,
                           const TransformSnapshot& snapshot)
{
 if (snapshot.hasRotationKey) {
  // setRotation stores the initial-rotation-relative key value, so the
  // absolute evaluated angle has to be converted here.
  t3d.setRotation(time, snapshot.rotation - t3d.initialRotation());
 } else {
  t3d.removeRotationKeyFrameAt(time);
  if (!snapshot.rotationAnimated) {
   t3d.setInitialRotation(time, snapshot.rotation);
  }
 }
}

void applyScaleSnapshot(ArtifactCore::AnimatableTransform3D& t3d,
                        const ArtifactCore::RationalTime& time,
                        const TransformSnapshot& snapshot)
{
 if (snapshot.hasScaleKey) {
  t3d.setScale(time, snapshot.scaleX, snapshot.scaleY);
 } else {
  t3d.removeScaleKeyFrameAt(time);
  if (!snapshot.scaleAnimated) {
   t3d.setInitialScale(time, snapshot.scaleX, snapshot.scaleY);
  }
 }
}

// Authoring times must address the same frame domain that
// AnimatableTransform3D writes into. The layer owns that domain, so ask it
// instead of re-deriving the scale and risking a 24/30fps split between the
// key the drag writes and the key the timeline shows.
ArtifactCore::RationalTime transformKeyframeTimeAtFrame(const ArtifactAbstractLayer* layer,
                                                        const int64_t frame)
{
 return layer ? layer->keyframeTimeAtFrame(frame)
              : ArtifactCore::RationalTime(frame, 24);
}

class TransformUndoCommand final : public UndoCommand {
public:
 TransformUndoCommand(ArtifactAbstractLayerPtr layer, int64_t frame, TransformSnapshot before, TransformSnapshot after)
     : layer_(layer), layerId_(layer ? layer->id().toString() : QString()),
       frame_(frame), before_(before), after_(after) {}

 void undo() override { lastOperationSucceeded_ = apply(before_); }
 void redo() override { lastOperationSucceeded_ = apply(after_); }
 bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
 QString label() const override { return QStringLiteral("Transform Layer"); }
 QStringList collaborationTargetLayerIds() const override {
   return layerId_.isEmpty() ? QStringList{} : QStringList{layerId_};
 }

 private:
 bool apply(const TransformSnapshot& snapshot) {
   auto layer = layer_.lock();
   if (!layer) {
    return false;
  }

  const ArtifactCore::RationalTime time(snapshot.frame, snapshot.timeScale);
  auto& t3d = layer->transform3D();
  const TransformSnapshot current = captureTransformSnapshot(layer, time);
  const bool alreadyMatches =
      current.hasPositionKey == snapshot.hasPositionKey &&
      current.hasRotationKey == snapshot.hasRotationKey &&
      current.hasScaleKey == snapshot.hasScaleKey &&
      current.positionAnimated == snapshot.positionAnimated &&
      current.rotationAnimated == snapshot.rotationAnimated &&
      current.scaleAnimated == snapshot.scaleAnimated &&
      current.hasTextBoxState == snapshot.hasTextBoxState &&
      std::abs(current.positionX - snapshot.positionX) <= 0.0001f &&
      std::abs(current.positionY - snapshot.positionY) <= 0.0001f &&
      std::abs(current.rotation - snapshot.rotation) <= 0.0001f &&
      std::abs(current.scaleX - snapshot.scaleX) <= 0.0001f &&
      std::abs(current.scaleY - snapshot.scaleY) <= 0.0001f &&
      std::abs(current.anchorX - snapshot.anchorX) <= 0.0001f &&
      std::abs(current.anchorY - snapshot.anchorY) <= 0.0001f &&
      std::abs(current.anchorZ - snapshot.anchorZ) <= 0.0001f &&
      std::abs(current.textBoxWidth - snapshot.textBoxWidth) <= 0.0001f &&
      std::abs(current.textBoxHeight - snapshot.textBoxHeight) <= 0.0001f;
   if (alreadyMatches) {
    return true;
  }

  applyPositionSnapshot(t3d, time, snapshot);
  applyRotationSnapshot(t3d, time, snapshot);
  applyScaleSnapshot(t3d, time, snapshot);
  t3d.setAnchor(time, snapshot.anchorX, snapshot.anchorY, snapshot.anchorZ);
  if (snapshot.hasTextBoxState) {
   if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
    textLayer->setMaxWidth(snapshot.textBoxWidth);
    textLayer->setBoxHeight(snapshot.textBoxHeight);
   }
   layer->setDirty(LayerDirtyFlag::Source);
  }
  layer->setDirty(LayerDirtyFlag::Transform);
  layer->changed();
  if (auto* comp = static_cast<ArtifactAbstractComposition*>(layer->composition())) {
   ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
       LayerChangedEvent{comp->id().toString(), layer->id().toString(),
                         LayerChangedEvent::ChangeType::Modified});
  }
   if (auto* mgr = UndoManager::instance()) {
    mgr->notifyAnythingChanged();
   }
   return true;
  }

 ArtifactAbstractLayerWeak layer_;
 QString layerId_;
 int64_t frame_ = 0;
 TransformSnapshot before_;
 TransformSnapshot after_;
 bool lastOperationSucceeded_ = true;
};

struct MultiTransformEntry {
 ArtifactAbstractLayerWeak layer;
 TransformSnapshot before;
 TransformSnapshot after;
};

class MultiTransformUndoCommand final : public UndoCommand {
public:
 MultiTransformUndoCommand(int64_t frame, std::vector<MultiTransformEntry> entries)
     : frame_(frame), entries_(std::move(entries)) {}

 void undo() override { lastOperationSucceeded_ = apply(true); }
 void redo() override { lastOperationSucceeded_ = apply(false); }
 bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
 QString label() const override { return QStringLiteral("Transform Layers"); }
 QStringList collaborationTargetLayerIds() const override {
  QStringList ids;
  for (const auto& entry : entries_) {
   const auto layer = entry.layer.lock();
   if (!layer) continue;
   const QString id = layer->id().toString();
   if (!id.isEmpty() && !ids.contains(id)) ids.append(id);
  }
  return ids;
 }

 private:
 bool apply(bool useBefore) {
  bool succeeded = true;
   for (auto &entry : entries_) {
    auto layer = entry.layer.lock();
    if (!layer) {
     succeeded = false;
     continue;
   }
   const TransformSnapshot &snapshot = useBefore ? entry.before : entry.after;
   const ArtifactCore::RationalTime time(snapshot.frame, snapshot.timeScale);
   auto &t3d = layer->transform3D();
   applyPositionSnapshot(t3d, time, snapshot);
   applyRotationSnapshot(t3d, time, snapshot);
   applyScaleSnapshot(t3d, time, snapshot);
   t3d.setAnchor(time, snapshot.anchorX, snapshot.anchorY, snapshot.anchorZ);
   if (snapshot.hasTextBoxState) {
    if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer)) {
     textLayer->setMaxWidth(snapshot.textBoxWidth);
     textLayer->setBoxHeight(snapshot.textBoxHeight);
    }
    layer->setDirty(LayerDirtyFlag::Source);
   }
   layer->setDirty(LayerDirtyFlag::Transform);
   layer->changed();
  }
   if (auto *mgr = UndoManager::instance()) {
    mgr->notifyAnythingChanged();
   }
   return succeeded;
  }

 int64_t frame_ = 0;
 std::vector<MultiTransformEntry> entries_;
 bool lastOperationSucceeded_ = true;
};

void drawEmphasizedLine(ArtifactIRenderer* renderer,
                        const Detail::float2& a,
                        const Detail::float2& b,
                        const FloatColor& color,
                        const float thickness,
                        const float invZoom,
                        const bool active)
{
 const float shadowShift = std::max(0.7f, 0.65f * invZoom);
 const float shadowThickness = thickness + std::max(active ? 0.9f : 0.65f, 0.55f * invZoom);
 const float mainThickness = std::max(1.0f, thickness + std::max(active ? 0.55f : 0.28f, 0.18f * invZoom));
 const float highlightThickness = std::max(1.0f, mainThickness * (active ? 0.42f : 0.28f));
 const FloatColor shadow = {0.0f, 0.0f, 0.0f, active ? 0.34f : 0.22f};
 const FloatColor mainColor = brighten(color, active ? 1.10f : 1.02f);
 const FloatColor highlight = brighten(color, active ? 1.34f : 1.18f);
 renderer->drawSolidLine({a.x + shadowShift, a.y + shadowShift},
                         {b.x + shadowShift, b.y + shadowShift},
                         shadow, shadowThickness);
 renderer->drawSolidLine(a, b, mainColor, mainThickness);
 renderer->drawSolidLine(a, b, highlight, highlightThickness);
}

void drawEmphasizedRect(ArtifactIRenderer* renderer,
                        const QRectF& rect,
                        const FloatColor& fill,
                        const float outlinePad,
                        const float invZoom,
                        const bool active)
{
 const QPointF offset(std::max(1.0f, 0.9f * invZoom), std::max(1.0f, 0.9f * invZoom));
 const QRectF shadowRect = rect.translated(offset);
 const QRectF innerRect = rect.adjusted(outlinePad, outlinePad, -outlinePad, -outlinePad);

 renderer->drawSolidRect((float)shadowRect.left(), (float)shadowRect.top(),
                         (float)shadowRect.width(), (float)shadowRect.height(),
                         {0.0f, 0.0f, 0.0f, active ? 0.42f : 0.30f}, 1.0f);
 renderer->drawSolidRect((float)innerRect.left(), (float)innerRect.top(),
                         (float)innerRect.width(), (float)innerRect.height(),
                         brighten(fill, active ? 1.12f : 1.02f), 1.0f);
 drawCanvasRectOutline(renderer, rect,
                       active ? FloatColor{1.0f, 1.0f, 1.0f, 1.0f}
                              : FloatColor{0.10f, 0.10f, 0.10f, 1.0f});
}
} // namespace

struct TransformGizmo::MultiDragState {
 int64_t timeScale = 24;
 std::vector<TransformSnapshot> before;
 std::vector<QPointF> worldAnchors;
 std::vector<QTransform> parentWorldInverses;
 std::vector<bool> parentWorldInvertible;
 std::vector<bool> transformRoot;
 QPointF pivotWorld;
};

TransformGizmo::TransformGizmo() : multiDragState_(new MultiDragState()) {}
TransformGizmo::~TransformGizmo() {
 delete multiDragState_;
 multiDragState_ = nullptr;
}

QRectF TransformGizmo::currentCanvasBoundingRect() const {
 if (!layer_) return QRectF();
 if (targetLayers_.size() > 1) {
  return unionCanvasBoundingRect(targetLayers_);
 }
 const QRectF localRect = layer_->localBounds();
 if (!localRect.isValid() || localRect.width() <= 0.0 || localRect.height() <= 0.0) {
  return QRectF();
 }
 return layer_->getGlobalTransform().mapRect(localRect);
}

void TransformGizmo::setLayer(ArtifactAbstractLayerPtr layer) {
  if (layer_ == layer) {
    return;
  }
  if (isDragging_) {
    cancelInteraction();
  }
  layer_ = std::move(layer);
  targetLayers_.clear();
  hoverHandle_ = HandleType::None;
  if (layer_) {
    targetLayers_.push_back(layer_);
  }
  // レイヤーが変更されたらキャッシュを無効化
  geometryCacheValid_ = false;
  if (!isDragging_) {
    activeHandle_ = HandleType::None;
  }
}

void TransformGizmo::setTargetLayers(std::vector<ArtifactAbstractLayerPtr> layers) {
  if (isDragging_) {
    cancelInteraction();
  }
  std::vector<ArtifactAbstractLayerPtr> normalizedLayers;
  normalizedLayers.reserve(layers.size());
  for (auto& candidate : layers) {
    if (!candidate) {
      continue;
    }
    const auto duplicate = std::any_of(
        normalizedLayers.cbegin(), normalizedLayers.cend(),
        [&candidate](const auto& existing) {
          return existing && existing->id() == candidate->id();
        });
    if (!duplicate) {
      normalizedLayers.push_back(std::move(candidate));
    }
  }
  targetLayers_ = std::move(normalizedLayers);
  hoverHandle_ = HandleType::None;
  layer_ = targetLayers_.empty() ? ArtifactAbstractLayerPtr{} : targetLayers_.front();
  geometryCacheValid_ = false;
  if (!isDragging_) {
    activeHandle_ = HandleType::None;
  }
}

const std::vector<ArtifactAbstractLayerPtr>& TransformGizmo::targetLayers() const {
  return targetLayers_;
}

void TransformGizmo::setGuideSnappingEnabled(bool enabled)
{
 guideSnappingEnabled_ = enabled;
 if (!enabled) {
  activeSnapLines_.clear();
  activeSnapLabels_.clear();
 }
}

bool TransformGizmo::guideSnappingEnabled() const
{
 return guideSnappingEnabled_;
}

void TransformGizmo::setSnapTargetEnabled(GuideType type, bool enabled)
{
 bool* target = nullptr;
 switch (type) {
 case GuideType::LayerEdge: target = &snapLayerEdgesEnabled_; break;
 case GuideType::LayerCenter: target = &snapLayerCentersEnabled_; break;
 case GuideType::CompEdge: target = &snapCompEdgesEnabled_; break;
 case GuideType::CompCenter: target = &snapCompCentersEnabled_; break;
 case GuideType::Spacing: target = &snapSpacingEnabled_; break;
 case GuideType::CustomGuide: target = &snapCustomGuidesEnabled_; break;
 case GuideType::SafeArea: target = &snapSafeAreasEnabled_; break;
 }
 if (!target || *target == enabled) {
  return;
 }
 *target = enabled;
 if (!enabled) {
  activeSnapLines_.clear();
  activeSnapLabels_.clear();
 }
}

bool TransformGizmo::snapTargetEnabled(GuideType type) const
{
 switch (type) {
 case GuideType::LayerEdge: return snapLayerEdgesEnabled_;
 case GuideType::LayerCenter: return snapLayerCentersEnabled_;
 case GuideType::CompEdge: return snapCompEdgesEnabled_;
 case GuideType::CompCenter: return snapCompCentersEnabled_;
 case GuideType::Spacing: return snapSpacingEnabled_;
 case GuideType::CustomGuide: return snapCustomGuidesEnabled_;
 case GuideType::SafeArea: return snapSafeAreasEnabled_;
 }
 return false;
}

void TransformGizmo::setSnapPriority(GuideType type, int priority)
{
 const auto index = static_cast<std::size_t>(type);
 if (index >= snapPriorities_.size()) {
  return;
 }
 snapPriorities_[index] = std::clamp(priority, 0,
                                     static_cast<int>(snapPriorities_.size()) - 1);
 activeSnapLines_.clear();
 activeSnapLabels_.clear();
}

int TransformGizmo::snapPriority(GuideType type) const
{
 const auto index = static_cast<std::size_t>(type);
 return index < snapPriorities_.size()
            ? snapPriorities_[index]
            : static_cast<int>(snapPriorities_.size());
}

void TransformGizmo::setSnapSensitivity(float screenPixels)
{
 if (std::isfinite(screenPixels) && screenPixels >= 0.0f) {
  snapSensitivity_ = std::clamp(screenPixels, 0.0f, 50.0f);
  activeSnapLines_.clear();
  activeSnapLabels_.clear();
 }
}

float TransformGizmo::snapSensitivity() const
{
 return snapSensitivity_;
}

void TransformGizmo::setSnapReleaseMultiplier(float multiplier)
{
 if (std::isfinite(multiplier)) {
  snapReleaseMultiplier_ = std::clamp(multiplier, 1.0f, 3.0f);
  activeSnapLines_.clear();
  activeSnapLabels_.clear();
 }
}

float TransformGizmo::snapReleaseMultiplier() const
{
 return snapReleaseMultiplier_;
}

void TransformGizmo::setGridSnapFunction(
    std::function<QPointF(QPointF)> snapFunction)
{
 gridSnapFunction_ = std::move(snapFunction);
}

void TransformGizmo::setSnapGuideColor(GuideType type, const FloatColor& color)
{
 const auto index = static_cast<std::size_t>(type);
 if (index < snapGuideColors_.size()) {
  snapGuideColors_[index] = color;
 }
}

void TransformGizmo::setSnapDistanceLabelsEnabled(bool enabled)
{
 snapDistanceLabelsEnabled_ = enabled;
}

bool TransformGizmo::snapDistanceLabelsEnabled() const
{
 return snapDistanceLabelsEnabled_;
}

void TransformGizmo::updateGeometryCache(const QTransform& globalTransform, const QRectF& localRect, float zoom) {
  // バウンディングボックスの4頂点と中心・上下左右のポイントを事前計算
  cachedPoints_.tl = Detail::float2((float)globalTransform.map(localRect.topLeft()).x(), (float)globalTransform.map(localRect.topLeft()).y());
  cachedPoints_.tr = Detail::float2((float)globalTransform.map(localRect.topRight()).x(), (float)globalTransform.map(localRect.topRight()).y());
  cachedPoints_.bl = Detail::float2((float)globalTransform.map(localRect.bottomLeft()).x(), (float)globalTransform.map(localRect.bottomLeft()).y());
  cachedPoints_.br = Detail::float2((float)globalTransform.map(localRect.bottomRight()).x(), (float)globalTransform.map(localRect.bottomRight()).y());

  cachedPoints_.center = globalTransform.map(localRect.center());
  cachedPoints_.top = globalTransform.map(QPointF(localRect.center().x(), localRect.top()));
  cachedPoints_.bottom = globalTransform.map(QPointF(localRect.center().x(), localRect.bottom()));
  cachedPoints_.left = globalTransform.map(QPointF(localRect.left(), localRect.center().y()));
  cachedPoints_.right = globalTransform.map(QPointF(localRect.right(), localRect.center().y()));

  cachedZoom_ = zoom;
  cachedLayerTransform_ = globalTransform;
  cachedLocalRect_ = localRect;
  geometryCacheValid_ = true;
}

void TransformGizmo::setMode(Mode mode) {
 if (mode_ == mode) {
  return;
 }
 qDebug() << "[TransformGizmo] setMode:" << static_cast<int>(mode_) << "->" << static_cast<int>(mode);
 mode_ = mode;
 hoverHandle_ = HandleType::None;
 if (!allowsHandle(activeHandle_)) {
  activeHandle_ = HandleType::None;
  isDragging_ = false;
 }
}

TransformGizmo::Mode TransformGizmo::mode() const {
 return mode_;
}

static constexpr double HANDLE_SIZE = 8.0;
static constexpr double ROTATE_HANDLE_DISTANCE = 28.0;
static constexpr double GIZMO_OFFSET = 0.0;  // was 15.0; handles use offsetPointAwayFromCenter so no border expansion needed

int64_t currentTransformAuthoringFrame(const ArtifactAbstractLayer* layer)
{
 if (!layer) {
  return 0;
 }
 if (auto* composition = static_cast<ArtifactAbstractComposition*>(layer->composition())) {
  return composition->framePosition().framePosition();
 }
 return layer->currentFrame() + layer->inPoint().framePosition() -
        layer->startTime().framePosition();
}

void TransformGizmo::draw(ArtifactIRenderer* renderer) {
 // 5. 不要時の描画スキップ: 早期リターンで無駄な計算を防止
 if (!layer_ || !renderer) {
  return;
 }

 // レイヤーが非表示ならギズモも描画しない
 if (!layer_->isVisible()) {
  return;
 }

 // 選択されていない時でもドラッグ中は残す
 if (!isSelected_ && !isDragging_) {
  return;
 }

 ArtifactCore::ProfileScope _profGizmoDraw(
     "TransformGizmoDraw", ArtifactCore::ProfileCategory::Render);

 const float zoom = renderer->getZoom();
 const float invZoom = zoom > 0.0001f ? 1.0f / zoom : 1.0f;
 const float contrastScale = Accessibility::contrastScale();
 const float lineThickness = std::clamp(3.0f * invZoom * contrastScale, 1.65f, 5.4f * contrastScale);
  const float handleSize = std::clamp(HANDLE_SIZE * 1.62f * 1.5f * invZoom * contrastScale, 11.0f, 28.0f * contrastScale);

 const bool multiTarget = targetLayers_.size() > 1;
 const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer_);
 const bool isTextLayer = !multiTarget && static_cast<bool>(textLayer);

 QRectF localRect = multiTarget ? unionCanvasBoundingRect(targetLayers_)
                                : layer_->localBounds();
 if (!localRect.isValid() || localRect.width() <= 0.0 || localRect.height() <= 0.0) {
  return;
 }
 const QRectF sourceLocalRect = localRect;

 // Apply visual offset
 localRect.adjust(-GIZMO_OFFSET, -GIZMO_OFFSET, GIZMO_OFFSET, GIZMO_OFFSET);

 const QTransform globalTransform = multiTarget ? QTransform()
                                                : layer_->getGlobalTransform();
 const QColor themeAccent = QColor(ArtifactCore::currentDCCTheme().accentColor);
 FloatColor gizmoColor{themeAccent.redF() * 0.88f,
                       themeAccent.greenF() * 0.88f,
                       themeAccent.blueF() * 0.96f,
                       1.0f};
 if (isDragging_) gizmoColor = {1.0f, 0.88f, 0.22f, 1.0f};
 const bool isActive = isDragging_ || activeHandle_ != HandleType::None;

 const bool showMove = mode_ == Mode::Move;
 const bool showScale = mode_ == Mode::All || mode_ == Mode::Scale;
 const bool showRotate = mode_ == Mode::Rotate;
 const bool showAnchor = !multiTarget &&
     (mode_ == Mode::AnchorPoint || activeHandle_ == HandleType::Anchor);
 // Bounding box outline is drawn for all modes except None (provides selection feedback)
 const bool showBBox = showScale || mode_ == Mode::None;

 // 1. ジオメトリキャッシュ: 毎フレーム再生成していた計算結果をキャッシュ
 // ズーム値やレイヤー変更に伴ってキャッシュを更新
 const bool needsGeometryUpdate = !geometryCacheValid_ ||
                                   cachedZoom_ != zoom ||
                                   cachedLayerTransform_ != globalTransform ||
                                   cachedLocalRect_ != localRect;

 if (needsGeometryUpdate) {
  updateGeometryCache(globalTransform, localRect, zoom);
 }

 // キャッシュからポイントを使用
 const Detail::float2 tl_c = cachedPoints_.tl;
 const Detail::float2 tr_c = cachedPoints_.tr;
 const Detail::float2 bl_c = cachedPoints_.bl;
 const Detail::float2 br_c = cachedPoints_.br;
 const QPointF centerPoint = cachedPoints_.center;
 const QPointF topPoint = cachedPoints_.top;
 const QPointF bottomPoint = cachedPoints_.bottom;
 const QPointF leftPoint = cachedPoints_.left;
 const QPointF rightPoint = cachedPoints_.right;
 const float bboxOutset = std::max(1.25f, lineThickness * 0.62f);
 const Detail::float2 tl_bbox(
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, tl_c, bboxOutset).x()),
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, tl_c, bboxOutset).y()));
 const Detail::float2 tr_bbox(
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, tr_c, bboxOutset).x()),
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, tr_c, bboxOutset).y()));
 const Detail::float2 bl_bbox(
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, bl_c, bboxOutset).x()),
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, bl_c, bboxOutset).y()));
 const Detail::float2 br_bbox(
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, br_c, bboxOutset).x()),
     static_cast<float>(offsetPointAwayFromCenter(centerPoint, br_c, bboxOutset).y()));

 if (showMove) {
  ArtifactCore::ProfileScope _profMove(
      "TransformGizmoMove", ArtifactCore::ProfileCategory::Render);
  // X (red) and Y (green) axis arrows originating at the layer's visual center.
  const QPointF moveCenterW = globalTransform.map(localRect.center());
  const bool moveActive = activeHandle_ == HandleType::Move;

  // Compute local X (+right) and visual Y (+up = canvas -Y) directions in world space.
  const QPointF mapOrigin = globalTransform.map(QPointF(0.0, 0.0));
  QPointF xAxisRaw = globalTransform.map(QPointF(1.0, 0.0)) - mapOrigin;
  const float xALen = static_cast<float>(
      std::sqrt(xAxisRaw.x() * xAxisRaw.x() + xAxisRaw.y() * xAxisRaw.y()));
  const QPointF xAxisDir = xALen > 0.001f ? xAxisRaw / xALen : QPointF(1.0, 0.0);
  QPointF yAxisRaw = globalTransform.map(QPointF(0.0, -1.0)) - mapOrigin;
  const float yALen = static_cast<float>(
      std::sqrt(yAxisRaw.x() * yAxisRaw.x() + yAxisRaw.y() * yAxisRaw.y()));
  const QPointF yAxisDir = yALen > 0.001f ? yAxisRaw / yALen : QPointF(0.0, -1.0);

  const float arrowCanvasLen = 50.0f * invZoom;
  const QPointF xTip = moveCenterW + xAxisDir * arrowCanvasLen;
  const QPointF yTip = moveCenterW + yAxisDir * arrowCanvasLen;

  const FloatColor xColor = moveActive ? FloatColor{1.0f, 0.38f, 0.15f, 1.0f}
                                       : FloatColor{0.98f, 0.18f, 0.06f, 1.0f};
  const FloatColor yColor = moveActive ? FloatColor{0.25f, 1.0f, 0.38f, 1.0f}
                                       : FloatColor{0.08f, 0.86f, 0.22f, 1.0f};
  drawMoveArrow(renderer, moveCenterW, xTip, xColor, invZoom, moveActive);
  drawMoveArrow(renderer, moveCenterW, yTip, yColor, invZoom, moveActive);
  drawAxisLabel(renderer, xTip, xAxisDir, QStringLiteral("X"), xColor, moveActive);
  drawAxisLabel(renderer, yTip, yAxisDir, QStringLiteral("Y"), yColor, moveActive);

  // Dark filled dot at origin
  const float dotRadius = std::max(4.5f, 4.0f * invZoom);
  renderer->drawCircle((float)moveCenterW.x() + std::max(1.0f, 0.9f * invZoom),
                       (float)moveCenterW.y() + std::max(1.0f, 0.9f * invZoom),
                       dotRadius, {0.0f, 0.0f, 0.0f, moveActive ? 0.45f : 0.35f}, 0.0f, true);
  renderer->drawCircle((float)moveCenterW.x(), (float)moveCenterW.y(), dotRadius,
                       moveActive ? FloatColor{1.0f, 0.82f, 0.28f, 1.0f}
                                  : FloatColor{0.20f, 0.20f, 0.22f, 0.94f},
                       0.0f, true);
 }

 // Bounding box edges — always draw when showBBox (selection feedback even with no-tool mode)
 if (showBBox) {
  ArtifactCore::ProfileScope _profScale(
      "TransformGizmoScale", ArtifactCore::ProfileCategory::Render);
  const bool scaleDragging = activeHandle_ >= HandleType::Scale_TL &&
                             activeHandle_ <= HandleType::Scale_Center;
  if (scaleDragging) {
   const float dash = std::max(5.0f, 8.0f * invZoom);
   const float gap = std::max(3.0f, 5.0f * invZoom);
   const double pulseSeconds =
       std::chrono::duration<double>(
           std::chrono::steady_clock::now().time_since_epoch())
           .count();
   const float pulse =
       0.5f + 0.5f * static_cast<float>(std::sin(pulseSeconds * 8.0));
   const FloatColor pulsingColor{
       gizmoColor.r(), gizmoColor.g(), gizmoColor.b(),
       0.28f + pulse * 0.68f};
   drawTransformedDashedRect(renderer, globalTransform, sourceLocalRect, pulsingColor,
                             lineThickness, dash, gap);
  } else {
   drawEmphasizedLine(renderer, tl_bbox, tr_bbox, gizmoColor, lineThickness, invZoom, isActive);
   drawEmphasizedLine(renderer, tr_bbox, br_bbox, gizmoColor, lineThickness, invZoom, isActive);
   drawEmphasizedLine(renderer, br_bbox, bl_bbox, gizmoColor, lineThickness, invZoom, isActive);
   drawEmphasizedLine(renderer, bl_bbox, tl_bbox, gizmoColor, lineThickness, invZoom, isActive);
  }
  if (isTextLayer) {
   const float margin = std::max(0.0f, textEffectMargin(*textLayer));
   const QRectF paragraphRect =
       sourceLocalRect.adjusted(margin, margin, -margin, -margin);
   if (paragraphRect.isValid() && paragraphRect.width() > 1.0 &&
       paragraphRect.height() > 1.0) {
    const bool textScaleActive = activeHandle_ >= HandleType::Scale_TL &&
                                 activeHandle_ <= HandleType::Scale_Center;
    const FloatColor paragraphColor = textScaleActive
        ? FloatColor{0.42f, 0.92f, 1.0f, 0.96f}
        : FloatColor{0.34f, 0.78f, 0.96f, 0.78f};
    const FloatColor guideColor = textScaleActive
        ? FloatColor{0.62f, 0.96f, 1.0f, 0.42f}
        : FloatColor{0.58f, 0.86f, 0.98f, 0.26f};
    const float guideThickness = std::max(1.0f, lineThickness * 0.46f);
    drawTransformedRect(renderer, globalTransform, paragraphRect, paragraphColor,
                        guideThickness);
    drawTransformedLine(renderer, globalTransform,
                        QPointF(paragraphRect.left(), paragraphRect.center().y()),
                        QPointF(paragraphRect.right(), paragraphRect.center().y()),
                        guideColor, std::max(1.0f, guideThickness * 0.82f));
    drawTransformedLine(renderer, globalTransform,
                        QPointF(paragraphRect.center().x(), paragraphRect.top()),
                        QPointF(paragraphRect.center().x(), paragraphRect.bottom()),
                        guideColor, std::max(1.0f, guideThickness * 0.82f));
   }
  }
 }

 if (showScale) {
    const float handleSizeScale =
        std::clamp(handleSize * GizmoVisualStyle::scaleHandleSize * 1.16f *
                       GizmoVisualStyle::scaleOverlayBoost,
                   14.0f, 34.0f);
    const FloatColor cornerFill = isTextLayer
        ? FloatColor{0.80f, 0.94f, 1.0f, 0.98f}
        : FloatColor{0.94f, 0.96f, 0.98f, 0.96f};
    const FloatColor axisFill = isTextLayer
        ? FloatColor{0.72f, 0.90f, 1.0f, 0.97f}
        : FloatColor{0.90f, 0.94f, 0.96f, 0.95f};
    const auto handleFill = [&](const HandleType handle,
                                const FloatColor& normal) {
      if (isDragging_ && activeHandle_ == handle) {
        return FloatColor{1.0f, 0.48f, 0.16f, 1.0f};
      }
      if (!isDragging_ && hoverHandle_ == handle) {
        return FloatColor{0.40f, 0.78f, 1.0f, 1.0f};
      }
      return normal;
    };
   const FloatColor boxOutline = activeHandle_ != HandleType::None
        ? FloatColor{1.0f, 1.0f, 1.0f, 1.0f}
        : FloatColor{0.12f, 0.12f, 0.12f, 1.0f};

   const float cornerOutward = handleSizeScale * 0.5f;
   const float edgeHandleSize = handleSizeScale * 0.96f;
   const float edgeOutward = edgeHandleSize * 0.5f;
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, tl_c, cornerOutward), handleSizeScale, handleFill(HandleType::Scale_TL, cornerFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_TL);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, tr_c, cornerOutward), handleSizeScale, handleFill(HandleType::Scale_TR, cornerFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_TR);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, bl_c, cornerOutward), handleSizeScale, handleFill(HandleType::Scale_BL, cornerFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_BL);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, br_c, cornerOutward), handleSizeScale, handleFill(HandleType::Scale_BR, cornerFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_BR);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, topPoint, edgeOutward), edgeHandleSize, handleFill(HandleType::Scale_T, axisFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_T);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, bottomPoint, edgeOutward), edgeHandleSize, handleFill(HandleType::Scale_B, axisFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_B);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, leftPoint, edgeOutward), edgeHandleSize, handleFill(HandleType::Scale_L, axisFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_L);
   drawBoxHandle(renderer, offsetPointAwayFromCenter(centerPoint, rightPoint, edgeOutward), edgeHandleSize, handleFill(HandleType::Scale_R, axisFill), boxOutline, invZoom, activeHandle_ == HandleType::Scale_R);

  if (mode_ == Mode::Scale) {
   const QPointF mapOrigin = globalTransform.map(QPointF(0.0, 0.0));
   QPointF xAxisRaw = globalTransform.map(QPointF(1.0, 0.0)) - mapOrigin;
   const float xALen = static_cast<float>(
       std::sqrt(xAxisRaw.x() * xAxisRaw.x() + xAxisRaw.y() * xAxisRaw.y()));
   const QPointF xAxisDir = xALen > 0.001f ? xAxisRaw / xALen : QPointF(1.0, 0.0);
   drawScaleCenterHandle(renderer, centerPoint, xAxisDir, invZoom, activeHandle_ == HandleType::Scale_Center);
  }
  }

 if (mode_ == Mode::Scale) {
  const Detail::float2 center_c((float)globalTransform.map(localRect.center()).x(), (float)globalTransform.map(localRect.center()).y());
  const float centerHandleSize = std::max(10.5f, handleSize * GizmoVisualStyle::scaleHandleBoost);
  const QRectF centerRect(center_c.x - centerHandleSize * 0.5f,
                          center_c.y - centerHandleSize * 0.5f,
                          centerHandleSize, centerHandleSize);
  drawEmphasizedRect(renderer, centerRect,
                     activeHandle_ == HandleType::Scale_Center ? FloatColor{1.0f, 0.92f, 0.35f, 1.0f}
                                                                : (isTextLayer ? FloatColor{0.80f, 0.94f, 1.0f, 1.0f}
                                                                               : FloatColor{0.96f, 0.96f, 0.96f, 1.0f}),
                     std::max(1.0f, 0.75f * invZoom), invZoom,
                     activeHandle_ != HandleType::None);
 }

 const auto& t3d = layer_->transform3D();

 if (showRotate) {
  ArtifactCore::ProfileScope _profRotate(
      "TransformGizmoRotate", ArtifactCore::ProfileCategory::Render);
  // showRotate が false の場合は計算コストを完全にスキップ
  const RotateRingGeometry rotateGeo =
      computeRotateRingGeometry(localRect, globalTransform, invZoom);
  const RotateRingGeometry visualRotateGeo = makeVisualRotateRingGeometry(rotateGeo);
  const bool rotateActive = activeHandle_ == HandleType::Rotate;
  const bool rotateModeSelected = mode_ == Mode::Rotate;
  const bool rotateEmphasis = rotateActive || rotateModeSelected;
  const FloatColor ringShadow =
      FloatColor{0.0f, 0.0f, 0.0f, rotateEmphasis ? 0.28f : 0.16f};
  const FloatColor ringBase = rotateEmphasis
      ? FloatColor{0.18f, 0.20f, 0.24f, rotateActive ? 0.96f : 0.84f}
      : FloatColor{0.18f, 0.20f, 0.23f, 0.52f};
  const FloatColor ringInner = rotateEmphasis
      ? FloatColor{0.12f, 0.13f, 0.16f, rotateActive ? 0.72f : 0.52f}
      : FloatColor{0.10f, 0.11f, 0.13f, 0.34f};
  const FloatColor horizontalColor = rotateEmphasis
      ? FloatColor{1.0f, 0.44f, 0.18f, rotateActive ? 0.96f : 0.84f}
      : FloatColor{0.62f, 0.38f, 0.28f, 0.58f};
  const FloatColor verticalColor = rotateEmphasis
      ? FloatColor{0.26f, 0.84f, 0.52f, rotateActive ? 0.96f : 0.84f}
      : FloatColor{0.28f, 0.56f, 0.42f, 0.58f};
  const FloatColor gripAccent =
      rotateEmphasis ? FloatColor{1.0f, 0.90f, 0.34f, 1.0f}
                     : FloatColor{0.88f, 0.90f, 0.94f, 0.82f};
  const float shadowOffset = std::max(1.2f, 1.0f * invZoom);
  // Note (2026-09-04): Reduced axis-segment sweep from 68° to 36° to keep the
  // X/Y color hint visible at the cardinal axes while letting the rest of the
  // ring read as a single color. The wider 68° span produced a 4-axis rainbow
  // effect that competed with the drag arc / leader.
  const float segmentSweep = 36.0f;

  // Note (2026-09-04): Removed the redundant rotated ellipse pair (X-axis red
  // / Y-axis green ellipses projected from transform3D.rotation). The ring
  // already conveys the rotation pivot, and these extra ellipses added visual
  // noise (four-axis crossings) without improving interaction. X/Y axis
  // color information is still preserved by the cardinal-axis arc segments
  // drawn below.
  renderer->drawCircle(visualRotateGeo.centerWorld.x() + shadowOffset,
                       visualRotateGeo.centerWorld.y() + shadowOffset,
                       visualRotateGeo.ringRadius,
                       ringShadow,
                       visualRotateGeo.ringThickness + std::max(0.8f, 0.65f * invZoom),
                       false);
  renderer->drawCircle(visualRotateGeo.centerWorld.x(),
                       visualRotateGeo.centerWorld.y(),
                       visualRotateGeo.ringRadius,
                       ringBase,
                       visualRotateGeo.ringThickness,
                       false);
  renderer->drawCircle(visualRotateGeo.centerWorld.x(),
                       visualRotateGeo.centerWorld.y(),
                       visualRotateGeo.innerRadius,
                       ringInner,
                       std::max(0.6f, 0.55f * invZoom),
                       false);

  // 2D rotate ring: color the horizontal and vertical directions separately
  // so the handle reads like a DCC-style axis-aware ring instead of a white halo.
  drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius,
          -segmentSweep * 0.5f, segmentSweep, horizontalColor,
          visualRotateGeo.ringThickness);
  drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius,
          180.0f - segmentSweep * 0.5f, segmentSweep, horizontalColor,
          visualRotateGeo.ringThickness);
  drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius,
          90.0f - segmentSweep * 0.5f, segmentSweep, verticalColor,
          visualRotateGeo.ringThickness);
  drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius,
          270.0f - segmentSweep * 0.5f, segmentSweep, verticalColor,
          visualRotateGeo.ringThickness);

  const float restAngle = rotateActive
      ? dragStartPointerAngle_ + std::remainder(dragAccumulatedRotationDelta_, 360.0f)
      : -90.0f;
  const QPointF gripCenter = pointOnCircle(visualRotateGeo.centerWorld, visualRotateGeo.gripRadius, restAngle);
  drawRotateLeader(renderer, visualRotateGeo.centerWorld, gripCenter,
                   gripAccent,
                   invZoom);
  renderer->drawCircle(static_cast<float>(gripCenter.x()) + shadowOffset,
                       static_cast<float>(gripCenter.y()) + shadowOffset,
                       visualRotateGeo.gripSize + std::max(0.8f * invZoom, 0.7f),
                       FloatColor{0.0f, 0.0f, 0.0f, 0.30f},
                       0.0f, true);
  renderer->drawCircle(static_cast<float>(gripCenter.x()),
                       static_cast<float>(gripCenter.y()),
                       visualRotateGeo.gripSize + std::max(0.7f * invZoom, 0.6f),
                       rotateEmphasis ? FloatColor{1.0f, 0.72f, 0.18f, 0.90f}
                                      : FloatColor{0.28f, 0.34f, 0.38f, 0.78f},
                       0.0f, true);
  renderer->drawCircle(static_cast<float>(gripCenter.x()),
                       static_cast<float>(gripCenter.y()),
                       std::max(visualRotateGeo.gripSize * 0.40f, 2.0f),
                       FloatColor{1.0f, 0.92f, 0.74f, rotateEmphasis ? 0.92f : 0.72f},
                       0.0f, true);
  if (rotateEmphasis) {
   const float arcSweep = rotateActive ? std::remainder(dragAccumulatedRotationDelta_, 360.0f) : 42.0f;
   drawArc(renderer, visualRotateGeo.centerWorld,
           visualRotateGeo.ringRadius + std::max(0.6f, 0.45f * invZoom),
           -90.0f, arcSweep,
           FloatColor{1.0f, 0.68f, 0.16f, rotateActive ? 0.96f : 0.70f},
           std::max(2.4f, 1.8f * invZoom));
  }

  if (rotateActive) {
   const float arcSweep =
       std::remainder(dragAccumulatedRotationDelta_, 360.0f);
   const float currentAngle = dragStartPointerAngle_ + arcSweep;
   const QPointF startPoint =
       pointOnCircle(visualRotateGeo.centerWorld, visualRotateGeo.ringRadius, dragStartPointerAngle_);
   const QPointF currentPoint =
       pointOnCircle(visualRotateGeo.centerWorld, visualRotateGeo.ringRadius, currentAngle);
   const FloatColor arcColor{1.0f, 0.74f, 0.24f, 0.96f};
   const FloatColor arcGlow{1.0f, 0.88f, 0.42f, 0.34f};
   const FloatColor startLineColor{1.0f, 1.0f, 1.0f, 0.34f};
   const FloatColor currentLineColor{1.0f, 0.84f, 0.34f, 0.90f};
   const FloatColor baseSweepColor{1.0f, 0.66f, 0.18f, 0.18f};

   drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius,
           dragStartPointerAngle_, arcSweep, arcGlow,
           std::max(visualRotateGeo.ringThickness * 2.1f, 4.8f * invZoom));
   drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius,
           dragStartPointerAngle_, arcSweep, arcColor,
           std::max(2.6f * invZoom, 2.0f));
   drawArc(renderer, visualRotateGeo.centerWorld, visualRotateGeo.ringRadius * 0.965f,
           -90.0f, arcSweep, baseSweepColor,
           std::max(1.3f, 1.05f * invZoom));
   drawRotateLeader(renderer, visualRotateGeo.centerWorld, currentPoint,
                    FloatColor{1.0f, 0.84f, 0.34f, 0.95f}, invZoom);
   renderer->drawSolidLine({static_cast<float>(visualRotateGeo.centerWorld.x()),
                            static_cast<float>(visualRotateGeo.centerWorld.y())},
                           {static_cast<float>(startPoint.x()),
                            static_cast<float>(startPoint.y())},
                           startLineColor, std::max(1.1f, 1.2f * invZoom));
   renderer->drawSolidLine({static_cast<float>(visualRotateGeo.centerWorld.x()),
                            static_cast<float>(visualRotateGeo.centerWorld.y())},
                           {static_cast<float>(currentPoint.x()),
                            static_cast<float>(currentPoint.y())},
                           currentLineColor, std::max(1.6f, 1.8f * invZoom));
   renderer->drawCircle(static_cast<float>(currentPoint.x()),
                        static_cast<float>(currentPoint.y()),
                        visualRotateGeo.gripSize + std::max(0.8f * invZoom, 0.8f),
                        FloatColor{0.98f, 0.62f, 0.14f, 0.28f},
                        0.0f, true);
   renderer->drawCircle(static_cast<float>(currentPoint.x()),
                        static_cast<float>(currentPoint.y()),
                        std::max(handleSize * 0.22f, 3.8f),
                        arcColor, 0.0f, true);
  }
 }

 // Anchor point: crosshair at anchor position
 const QPointF anchorWorld = globalTransform.map(QPointF(t3d.anchorX(), t3d.anchorY()));
 if (showAnchor) {
  ArtifactCore::ProfileScope _profAnchor(
      "TransformGizmoAnchor", ArtifactCore::ProfileCategory::Render);
  const FloatColor outer = activeHandle_ == HandleType::Anchor
      ? FloatColor{0.95f, 0.95f, 0.95f, 1.0f}
      : FloatColor{0.0f, 0.0f, 0.0f, 1.0f};
  const FloatColor inner = activeHandle_ == HandleType::Anchor
      ? FloatColor{1.0f, 1.0f, 1.0f, 1.0f}
      : FloatColor{1.0f, 0.82f, 0.18f, 1.0f};
  renderer->drawCrosshair((float)anchorWorld.x() + std::max(1.0f, 0.9f * invZoom),
                           (float)anchorWorld.y() + std::max(1.0f, 0.9f * invZoom),
                           handleSize * 2.45f, {0.0f, 0.0f, 0.0f, activeHandle_ == HandleType::Anchor ? 0.50f : 0.36f});
  renderer->drawCrosshair((float)anchorWorld.x(),
                           (float)anchorWorld.y(),
                           handleSize * 2.0f, outer);
 renderer->drawCrosshair((float)anchorWorld.x() - std::max(1.0f, 0.4f * invZoom),
                           (float)anchorWorld.y() - std::max(1.0f, 0.4f * invZoom),
                           handleSize * 1.32f, inner);

  if (isDragging_ && activeHandle_ == HandleType::Anchor) {
   QFont anchorFont = QApplication::font();
   anchorFont.setPointSizeF(std::max(10.0, static_cast<double>(anchorFont.pointSizeF()) + 1.0));
   anchorFont.setBold(true);
   const QString anchorText =
       QStringLiteral("OVR:ANCHOR  X: %1  Y: %2")
           .arg(QString::number(t3d.anchorX(), 'f', 1))
           .arg(QString::number(t3d.anchorY(), 'f', 1));
   const QFontMetrics anchorMetrics(anchorFont);
   const float anchorTextWidth =
       static_cast<float>(anchorMetrics.horizontalAdvance(anchorText)) + 28.0f;
   const float anchorTextHeight = static_cast<float>(anchorMetrics.height()) + 14.0f;
   const QPointF anchorLabelPosition(
       anchorWorld.x() + std::max(20.0f, handleSize * 1.8f),
       anchorWorld.y() - std::max(24.0f, handleSize * 1.6f));
   const QRectF anchorRect(anchorLabelPosition.x() - anchorTextWidth * 0.5f,
                           anchorLabelPosition.y() - anchorTextHeight * 0.5f,
                           anchorTextWidth, anchorTextHeight);
   renderer->drawOverlayPanel(static_cast<float>(anchorRect.left()),
                              static_cast<float>(anchorRect.top()),
                              static_cast<float>(anchorRect.width()),
                              static_cast<float>(anchorRect.height()),
                              FloatColor{0.04f, 0.05f, 0.07f, 0.88f},
                              FloatColor{0.96f, 0.78f, 0.24f, 0.94f});
   renderer->drawText(anchorRect, anchorText, anchorFont,
                      FloatColor{1.0f, 0.98f, 0.88f, 1.0f}, Qt::AlignCenter);
  }
 }

 // Draw Smart Guides (Snapping Lines)
 if (!activeSnapLines_.empty()) {
  ArtifactCore::ProfileScope _profSnap(
      "TransformGizmoSnapGuides", ArtifactCore::ProfileCategory::Render);
  auto comp = ArtifactProjectService::instance()->currentComposition().lock();
  if (comp) {
   const auto size = comp->settings().compositionSize();
   const float w = static_cast<float>(size.width() > 0 ? size.width() : 1920);
   const float h = static_cast<float>(size.height() > 0 ? size.height() : 1080);
 for (const auto& sl : activeSnapLines_) {
    const auto colorIndex = static_cast<std::size_t>(sl.type);
    FloatColor snapColor = colorIndex < snapGuideColors_.size()
        ? snapGuideColors_[colorIndex]
        : FloatColor{themeAccent.redF(), themeAccent.greenF(),
                     themeAccent.blueF(), 0.58f};
    float snapThickness = std::max(1.0f, 1.5f * invZoom);
    if (sl.type == GuideType::CompCenter) {
     snapThickness = std::max(1.35f, 2.1f * invZoom);
    } else if (sl.type == GuideType::CompEdge) {
     snapThickness = std::max(1.15f, 1.75f * invZoom);
    } else if (sl.type == GuideType::LayerCenter) {
     snapThickness = std::max(1.15f, 1.75f * invZoom);
    } else if (sl.type == GuideType::Spacing) {
     snapThickness = std::max(1.0f, 1.55f * invZoom);
    }
    if (sl.isVertical) {
     renderer->drawSolidLine({sl.position, 0.0f}, {sl.position, h}, snapColor, snapThickness);
    } else {
     renderer->drawSolidLine({0.0f, sl.position}, {w, sl.position}, snapColor, snapThickness);
    }
   }
   if (!activeSnapLabels_.empty()) {
    QFont labelFont = QApplication::font();
    labelFont.setPointSizeF(std::max(8.0, static_cast<double>(labelFont.pointSizeF())));
    const QFontMetrics fm(labelFont);
    for (const auto& label : activeSnapLabels_) {
     const QString text = label.text.trimmed();
     if (text.isEmpty()) {
      continue;
     }
     const float textW = static_cast<float>(fm.horizontalAdvance(text) + 18);
     const float textH = static_cast<float>(fm.height() + 10);
     QPointF pos = label.position;
     if (label.isVertical) {
      pos.ry() -= 18.0f;
     } else {
      pos.rx() += 18.0f;
     }
     const QRectF textRect(pos.x() - textW * 0.5f, pos.y() - textH * 0.5f,
                           textW, textH);
     renderer->drawOverlayPanel(static_cast<float>(textRect.left()),
                                 static_cast<float>(textRect.top()),
                                 static_cast<float>(textRect.width()),
                                 static_cast<float>(textRect.height()),
                                 FloatColor{0.05f, 0.06f, 0.08f, 0.82f},
                                 FloatColor{0.88f, 0.34f, 0.78f, 0.90f});
     renderer->drawText(textRect,
                        QStringLiteral("OVR:SNP %1").arg(text),
                        labelFont,
                        FloatColor{0.94f, 0.97f, 0.99f, 1.0f},
                        Qt::AlignCenter);
    }
   }
  }
 }

  if (isDragging_ && resizeBadgeVisible_ &&
      (activeHandle_ >= HandleType::Scale_TL && activeHandle_ <= HandleType::Scale_Center)) {
    ArtifactCore::ProfileScope _profResizeBadge(
        "TransformGizmoResizeBadge", ArtifactCore::ProfileCategory::Render);
    if (dragStartLocalBounds_.isValid() && dragStartLocalBounds_.width() > 0.0 &&
        dragStartLocalBounds_.height() > 0.0) {
     const FloatColor startRectColor{0.52f, 0.78f, 0.88f, 0.52f};
     const float startDash = std::max(5.0f, 7.0f * invZoom);
     const float startGap = std::max(3.0f, 5.0f * invZoom);
     drawTransformedDashedRect(renderer,
                               dragStartGlobalTransform_,
                               dragStartLocalBounds_,
                               startRectColor,
                               std::max(1.0f, lineThickness * 0.9f),
                               startDash,
                               startGap);
    }
    drawResizeBadge(renderer,
                    resizeBadgeBox_.isValid() ? resizeBadgeBox_ : currentCanvasBoundingRect(),
                    resizeBadgeAnchor_,
                    resizeBadgeLines_,
                    themeAccent,
                   invZoom);
  }

  if (isDragging_ && activeHandle_ == HandleType::Rotate) {
   ArtifactCore::ProfileScope _profRotateOverlay(
       "TransformGizmoRotateOverlay", ArtifactCore::ProfileCategory::Render);
   QFont badgeFont = QApplication::font();
   badgeFont.setPointSizeF(std::max(16.0, static_cast<double>(badgeFont.pointSizeF()) + 5.0));
   badgeFont.setBold(true);
   const QString line = QStringLiteral("OVR:ROT %1 deg")
                            .arg(QString::number(dragStartRotation_ +
                                                     dragAccumulatedRotationDelta_,
                                                 'f', 1));
   const QFontMetrics fm(badgeFont);
   const float textW = static_cast<float>(fm.horizontalAdvance(line)) + 32.0f;
   const float textH = static_cast<float>(fm.height()) + 18.0f;
   auto comp = ArtifactProjectService::instance()->currentComposition().lock();
   const auto compSize =
       comp ? comp->settings().compositionSize() : QSize(1920, 1080);
   const float compW =
       static_cast<float>(compSize.width() > 0 ? compSize.width() : 1920);
   const float compH =
       static_cast<float>(compSize.height() > 0 ? compSize.height() : 1080);
   const QRectF textRect((compW - textW) * 0.5f, (compH - textH) * 0.5f,
                         textW, textH);
   renderer->drawOverlayPanel(static_cast<float>(textRect.left()),
                              static_cast<float>(textRect.top()),
                              static_cast<float>(textRect.width()),
                              static_cast<float>(textRect.height()),
                              FloatColor{0.04f, 0.05f, 0.07f, 0.88f},
                              FloatColor{0.93f, 0.62f, 0.28f, 0.94f});
   renderer->drawText(textRect, line, badgeFont,
                      FloatColor{0.96f, 0.98f, 1.0f, 1.0f},
                      Qt::AlignCenter);
  }

  if (isDragging_ && moveBadgeVisible_ && activeHandle_ == HandleType::Move) {
   ArtifactCore::ProfileScope _profMoveBadge(
       "TransformGizmoMoveBadge", ArtifactCore::ProfileCategory::Render);
   if (dragStartLocalBounds_.isValid() && dragStartLocalBounds_.width() > 0.0 &&
       dragStartLocalBounds_.height() > 0.0) {
    drawTransformedDashedRect(renderer,
                              dragStartGlobalTransform_,
                              dragStartLocalBounds_,
                              FloatColor{0.36f, 0.80f, 1.0f, 0.56f},
                              std::max(1.0f, lineThickness * 0.85f),
                              std::max(5.0f, 7.0f * invZoom),
                              std::max(3.0f, 5.0f * invZoom));
   }
   QFont badgeFont = QApplication::font();
   badgeFont.setPointSizeF(std::max(13.0, static_cast<double>(badgeFont.pointSizeF()) + 3.0));
   badgeFont.setBold(true);
   const QFontMetrics fm(badgeFont);
   float textW = 0.0f;
   for (const auto& line : moveBadgeLines_) {
    textW = std::max(textW, static_cast<float>(fm.horizontalAdvance(line.trimmed())));
   }
   textW += 34.0f;
   const float lineH = static_cast<float>(fm.height());
   const float lineGap = 5.0f;
   const float textH = static_cast<float>(moveBadgeLines_.size()) * lineH +
                       std::max(0.0f, static_cast<float>(moveBadgeLines_.size() - 1) * lineGap) + 18.0f;
   const float margin = std::max(10.0f, 12.0f * invZoom);
   const QRectF box = moveBadgeBox_.isValid() ? moveBadgeBox_ : currentCanvasBoundingRect();
   QPointF pos(box.right() + 4.0f, box.bottom() + 4.0f);
   auto comp = ArtifactProjectService::instance()->currentComposition().lock();
   if (comp) {
    const auto size = comp->settings().compositionSize();
    const float compW = static_cast<float>(size.width() > 0 ? size.width() : 1920);
    const float compH = static_cast<float>(size.height() > 0 ? size.height() : 1080);
    pos.setX(std::clamp(static_cast<float>(pos.x()), margin, compW - margin - textW));
    pos.setY(std::clamp(static_cast<float>(pos.y()), margin, compH - margin - textH));
   }
   const QRectF textRect(pos.x(), pos.y(), textW, textH);
   renderer->drawOverlayPanel(static_cast<float>(textRect.left()),
                               static_cast<float>(textRect.top()),
                               static_cast<float>(textRect.width()),
                               static_cast<float>(textRect.height()),
                               FloatColor{0.04f, 0.05f, 0.07f, 0.86f},
                               FloatColor{0.20f, 0.84f, 0.46f, 0.92f});
   for (size_t i = 0; i < moveBadgeLines_.size(); ++i) {
    const QRectF lineRect(textRect.left() + 8.0f,
                          textRect.top() + 6.0f + static_cast<float>(i) * (lineH + lineGap),
                          textW - 16.0f, lineH);
    const QString line =
        i == 0 ? QStringLiteral("OVR:MOVE %1").arg(moveBadgeLines_[i])
               : moveBadgeLines_[i];
    renderer->drawText(lineRect, line, badgeFont,
                       FloatColor{0.94f, 0.97f, 0.99f, 1.0f}, Qt::AlignLeft | Qt::AlignVCenter);
   }
  }
}

TransformGizmo::HandleType TransformGizmo::hitTest(const QPointF& viewportPos, ArtifactIRenderer* renderer) const {
 if (!layer_ || !renderer) return HandleType::None;

 const bool multiTarget = targetLayers_.size() > 1;
 QRectF localRect = multiTarget ? unionCanvasBoundingRect(targetLayers_)
                                : layer_->localBounds();
 if (!localRect.isValid() || localRect.width() <= 0.0 || localRect.height() <= 0.0) return HandleType::None;

 // Apply visual offset to match draw()
 localRect.adjust(-GIZMO_OFFSET, -GIZMO_OFFSET, GIZMO_OFFSET, GIZMO_OFFSET);

 const QTransform globalTransform = multiTarget ? QTransform()
                                                : layer_->getGlobalTransform();
 const float zoom = renderer->getZoom();
 const float invZoom = zoom > 0.0001f ? 1.0f / zoom : 1.0f;
 auto mouseCanvas = renderer->viewportToCanvas({(float)viewportPos.x(), (float)viewportPos.y()});
 const QPointF mousePos(mouseCanvas.x, mouseCanvas.y);
 // 1. Check handles first (they should have priority over the body)
 auto checkLocalPoint = [&](const QPointF& localPoint) {
  QPointF worldPoint = globalTransform.map(localPoint);
  auto vPos = renderer->canvasToViewport({(float)worldPoint.x(), (float)worldPoint.y()});
  // The handle itself is a viewport overlay.  Keep its hit target in the same
  // screen space as the drawn handle, rather than deriving it from a scaled
  // layer-local rectangle.  This makes a resize handle equally usable after
  // a layer has been enlarged or reduced.
  const float contrastScale = Accessibility::contrastScale();
  const float handleSize = std::clamp(
      static_cast<float>(HANDLE_SIZE) * 1.62f * 1.5f * invZoom * contrastScale,
      11.0f, 28.0f * contrastScale);
  const float drawnHandleSize = std::clamp(
      handleSize * GizmoVisualStyle::scaleHandleSize * 1.16f *
          GizmoVisualStyle::scaleOverlayBoost,
      14.0f, 34.0f);
  const float hitHandleSize = std::max(14.0f, drawnHandleSize * zoom);
  QRectF handleRect = handleRectForViewport({vPos.x, vPos.y}, hitHandleSize);
  return handleRect.contains(viewportPos);
 };

 const QPointF centerPoint = localRect.center();
 const float scaleHandleSize =
     std::clamp(static_cast<float>(HANDLE_SIZE) * 1.62f * 1.5f *
                    GizmoVisualStyle::scaleHandleSize * 1.16f *
                    GizmoVisualStyle::scaleOverlayBoost * invZoom,
                14.0f, 34.0f);
 const float scaleOutset = scaleHandleSize * 0.5f;
 const QPointF topPoint(localRect.center().x(), localRect.top());
 const QPointF bottomPoint(localRect.center().x(), localRect.bottom());
 const QPointF leftPoint(localRect.left(), localRect.center().y());
 const QPointF rightPoint(localRect.right(), localRect.center().y());
 const QPointF tlPoint = localRect.topLeft();
 const QPointF trPoint = localRect.topRight();
 const QPointF blPoint = localRect.bottomLeft();
 const QPointF brPoint = localRect.bottomRight();
 const QPointF tlHit = offsetPointAwayFromCenter(centerPoint, tlPoint, scaleOutset);
 const QPointF trHit = offsetPointAwayFromCenter(centerPoint, trPoint, scaleOutset);
 const QPointF blHit = offsetPointAwayFromCenter(centerPoint, blPoint, scaleOutset);
 const QPointF brHit = offsetPointAwayFromCenter(centerPoint, brPoint, scaleOutset);
 const float edgeOutset = scaleOutset * 0.96f;
 const QPointF topHit = offsetPointAwayFromCenter(centerPoint, topPoint, edgeOutset);
 const QPointF bottomHit = offsetPointAwayFromCenter(centerPoint, bottomPoint, edgeOutset);
 const QPointF leftHit = offsetPointAwayFromCenter(centerPoint, leftPoint, edgeOutset);
 const QPointF rightHit = offsetPointAwayFromCenter(centerPoint, rightPoint, edgeOutset);

 if (allowsHandle(HandleType::Scale_TR) && checkLocalPoint(trHit)) return HandleType::Scale_TR;
 if (allowsHandle(HandleType::Scale_BL) && checkLocalPoint(blHit)) return HandleType::Scale_BL;
 if (allowsHandle(HandleType::Scale_BR) && checkLocalPoint(brHit)) return HandleType::Scale_BR;
 if (allowsHandle(HandleType::Scale_T) && checkLocalPoint(topHit)) return HandleType::Scale_T;
 if (allowsHandle(HandleType::Scale_B) && checkLocalPoint(bottomHit)) return HandleType::Scale_B;
 if (allowsHandle(HandleType::Scale_L) && checkLocalPoint(leftHit)) return HandleType::Scale_L;
 if (allowsHandle(HandleType::Scale_R) && checkLocalPoint(rightHit)) return HandleType::Scale_R;
 if (allowsHandle(HandleType::Scale_TL) && checkLocalPoint(tlHit)) return HandleType::Scale_TL;
 if (mode_ == Mode::Scale && allowsHandle(HandleType::Scale_Center)) {
  const QPointF worldPoint = globalTransform.map(centerPoint);
  const auto vPos = renderer->canvasToViewport({static_cast<float>(worldPoint.x()),
                                                static_cast<float>(worldPoint.y())});
  const float centerHandleSize = std::max(24.0f, 27.5f * invZoom);
  if (QRectF(vPos.x - centerHandleSize * 0.5f,
             vPos.y - centerHandleSize * 0.5f,
             centerHandleSize, centerHandleSize).contains(viewportPos)) {
   return HandleType::Scale_Center;
  }
 }

 const auto& t3d = layer_->transform3D();

 // 2. Rotation handle: ImGui-style outer ring around the object.
 {
  const RotateRingGeometry rotateGeo =
      computeRotateRingGeometry(localRect, globalTransform, invZoom);
  const float distToCenter = pointDistance(mousePos, rotateGeo.centerWorld);
  const float distToRing = std::abs(distToCenter - rotateGeo.hitRadius);
  const QPointF idleGripCenter =
      pointOnCircle(rotateGeo.centerWorld, rotateGeo.gripRadius, -90.0f);
  const bool hitGrip =
      pointDistance(mousePos, idleGripCenter) <= rotateGeo.gripSize * 1.8f;
  const bool hitRing = distToRing <= rotateGeo.hitThickness;
  if (allowsHandle(HandleType::Rotate) && (hitRing || hitGrip)) {
   return HandleType::Rotate;
  }
 }

 // 3b. Body drag: allow dragging from inside the transformed layer bounds.
 if (allowsHandle(HandleType::Move)) {
  bool invertible = false;
  const QTransform inv = globalTransform.inverted(&invertible);
  if (invertible) {
   const QPointF localPos = inv.map(mousePos);
   if (localRect.contains(localPos)) {
    return HandleType::Move;
   }
  }
 }

 // 4. Anchor point handle
 // In current implementation anchor is in local coords (usually 0,0)
 QPointF worldAnchor = globalTransform.map(QPointF(t3d.anchorX(), t3d.anchorY()));
 auto anchorVP = renderer->canvasToViewport({(float)worldAnchor.x(), (float)worldAnchor.y()});
 const float anchorHit = ANCHOR_HANDLE_SIZE + 4.0f;
 QRectF anchorRect(anchorVP.x - anchorHit, anchorVP.y - anchorHit, anchorHit * 2, anchorHit * 2);
 if (!multiTarget && allowsHandle(HandleType::Anchor) &&
     anchorRect.contains(viewportPos)) {
   return HandleType::Anchor;
  }

 // 5. Move handle: X/Y arrow shafts and center dot at layer center
 if (allowsHandle(HandleType::Move)) {
  const QPointF moveCenterW = globalTransform.map(localRect.center());
  const QPointF mapOrigin = globalTransform.map(QPointF(0.0, 0.0));
  QPointF xAxisRaw = globalTransform.map(QPointF(1.0, 0.0)) - mapOrigin;
  const float xALen = static_cast<float>(
      std::sqrt(xAxisRaw.x() * xAxisRaw.x() + xAxisRaw.y() * xAxisRaw.y()));
  const QPointF xAxisDir = xALen > 0.001f ? xAxisRaw / xALen : QPointF(1.0, 0.0);
  QPointF yAxisRaw = globalTransform.map(QPointF(0.0, -1.0)) - mapOrigin;
  const float yALen = static_cast<float>(
      std::sqrt(yAxisRaw.x() * yAxisRaw.x() + yAxisRaw.y() * yAxisRaw.y()));
  const QPointF yAxisDir = yALen > 0.001f ? yAxisRaw / yALen : QPointF(0.0, -1.0);

  const float arrowCanvasLen = 50.0f * invZoom;
  const QPointF xTip = moveCenterW + xAxisDir * arrowCanvasLen;
  const QPointF yTip = moveCenterW + yAxisDir * arrowCanvasLen;

  const float shaftThreshold = std::max(5.5f, 6.0f * invZoom);
  if (distanceToSegment(mousePos, moveCenterW, xTip) <= shaftThreshold ||
      distanceToSegment(mousePos, moveCenterW, yTip) <= shaftThreshold ||
      pointDistance(mousePos, moveCenterW) <= shaftThreshold * 2.0f) {
   return HandleType::Move;
  }
 }

 // 5. Body hit test (Move) using inverse transform
 bool invertible = false;
 const QTransform invTransform = globalTransform.inverted(&invertible);
 if (invertible && allowsHandle(HandleType::Move)) {
  QPointF localMouse = invTransform.map(QPointF(mouseCanvas.x, mouseCanvas.y));
  const QRectF moveRect = localRect.adjusted(
      GizmoVisualStyle::scaleHandleOutset * 0.12f,
      GizmoVisualStyle::scaleHandleOutset * 0.12f,
      -GizmoVisualStyle::scaleHandleOutset * 0.12f,
      -GizmoVisualStyle::scaleHandleOutset * 0.12f);
  if (moveRect.isValid() && moveRect.contains(localMouse)) {
   return HandleType::Move;
  }
 }

 return HandleType::None;
}

Qt::CursorShape TransformGizmo::cursorShapeForViewportPos(const QPointF& viewportPos, ArtifactIRenderer* renderer) const
{
 const auto handle = hitTest(viewportPos, renderer);
 const auto resizeCursor = [this, handle]() {
  if (!layer_) {
   return Qt::ArrowCursor;
  }
  const bool multiTarget = targetLayers_.size() > 1;
  QRectF bounds = multiTarget ? unionCanvasBoundingRect(targetLayers_)
                              : layer_->localBounds();
  if (!bounds.isValid()) {
   return Qt::ArrowCursor;
  }
  bounds.adjust(-GIZMO_OFFSET, -GIZMO_OFFSET, GIZMO_OFFSET, GIZMO_OFFSET);
  const QTransform transform = multiTarget ? QTransform()
                                           : layer_->getGlobalTransform();
  QPointF handlePoint;
  QPointF oppositePoint;
  switch (handle) {
  case HandleType::Scale_TL:
   handlePoint = bounds.topLeft();
   oppositePoint = bounds.bottomRight();
   break;
  case HandleType::Scale_TR:
   handlePoint = bounds.topRight();
   oppositePoint = bounds.bottomLeft();
   break;
  case HandleType::Scale_BL:
   handlePoint = bounds.bottomLeft();
   oppositePoint = bounds.topRight();
   break;
  case HandleType::Scale_BR:
   handlePoint = bounds.bottomRight();
   oppositePoint = bounds.topLeft();
   break;
  case HandleType::Scale_T:
   handlePoint = QPointF(bounds.center().x(), bounds.top());
   oppositePoint = QPointF(bounds.center().x(), bounds.bottom());
   break;
  case HandleType::Scale_B:
   handlePoint = QPointF(bounds.center().x(), bounds.bottom());
   oppositePoint = QPointF(bounds.center().x(), bounds.top());
   break;
  case HandleType::Scale_L:
   handlePoint = QPointF(bounds.left(), bounds.center().y());
   oppositePoint = QPointF(bounds.right(), bounds.center().y());
   break;
  case HandleType::Scale_R:
   handlePoint = QPointF(bounds.right(), bounds.center().y());
   oppositePoint = QPointF(bounds.left(), bounds.center().y());
   break;
  default:
   return Qt::ArrowCursor;
  }
  const QPointF direction = transform.map(handlePoint) -
                            transform.map(oppositePoint);
  if (direction.x() * direction.x() + direction.y() * direction.y() <=
      0.0001) {
   return Qt::SizeAllCursor;
  }
  double angle = std::atan2(direction.y(), direction.x()) * 180.0 /
                 3.14159265358979323846;
  angle = std::fmod(angle + 180.0, 180.0);
  if (angle < 22.5 || angle >= 157.5) return Qt::SizeHorCursor;
  if (angle < 67.5) return Qt::SizeFDiagCursor;
  if (angle < 112.5) return Qt::SizeVerCursor;
  return Qt::SizeBDiagCursor;
 };
 switch (handle) {
case HandleType::Move:
  return Qt::SizeAllCursor;
 case HandleType::Scale_TL:
 case HandleType::Scale_TR:
 case HandleType::Scale_BL:
 case HandleType::Scale_BR:
 case HandleType::Scale_L:
 case HandleType::Scale_R:
 case HandleType::Scale_T:
 case HandleType::Scale_B:
  return resizeCursor();
 case HandleType::Scale_Center:
  return Qt::SizeAllCursor;
 case HandleType::Rotate:
  return Qt::CrossCursor;
 case HandleType::Anchor:
  return Qt::CrossCursor;
 default:
  return Qt::ArrowCursor;
 }
}

TransformGizmo::HandleType TransformGizmo::handleAtViewportPos(const QPointF& viewportPos, ArtifactIRenderer* renderer) const
{
 return hitTest(viewportPos, renderer);
}

bool TransformGizmo::setHoverHandle(const HandleType handle) {
 if (isDragging_) {
  return false;
 }
 if (hoverHandle_ == handle) {
  return false;
 }
 hoverHandle_ = handle;
 return true;
}

bool TransformGizmo::handleMousePress(const QPointF& viewportPos, ArtifactIRenderer* renderer) {
 if (!layer_ || !renderer) return false;

 return beginHandleDrag(hitTest(viewportPos, renderer), viewportPos, renderer);
}

bool TransformGizmo::beginHandleDrag(HandleType handle,
                                     const QPointF& viewportPos,
                                     ArtifactIRenderer* renderer) {
 if (!layer_ || !renderer || handle == HandleType::None ||
     !allowsHandle(handle)) {
  return false;
 }

 const auto targets = [&]() -> std::vector<ArtifactAbstractLayerPtr> {
  if (!targetLayers_.empty()) {
   return targetLayers_;
  }
  return layer_ ? std::vector<ArtifactAbstractLayerPtr>{layer_}
                : std::vector<ArtifactAbstractLayerPtr>{};
 }();

 activeHandle_ = handle;
 hoverHandle_ = HandleType::None;
 if (activeHandle_ != HandleType::None) {
  isDragging_ = true;
  auto canvasMouse = renderer->viewportToCanvas({(float)viewportPos.x(), (float)viewportPos.y()});
  dragStartCanvasPos_ = QPointF(canvasMouse.x, canvasMouse.y);
  lastCanvasMousePos_ = dragStartCanvasPos_;
  lastDragMutationNotify_ = {};
  const auto &t3d = layer_->transform3D();
  dragStartFrame_ = currentTransformAuthoringFrame(layer_.get());
  // Keys live in the transform's own frame domain, which the layer pins to
  // the composition frame rate when it joins the composition. Deriving the
  // scale again from the composition fps would reopen the 24/30fps mismatch
  // where a drag on a keyed frame silently rewrote the initial value instead
  // of the key.
  multiDragState_->timeScale = layer_->keyframeTimeScale();
  const ArtifactCore::RationalTime dragStartTime(
      dragStartFrame_, multiDragState_->timeScale);
  const auto dragStartSnapshot = t3d.snapshotAt(dragStartTime);
  dragStartLayerPos_ = QPointF(dragStartSnapshot.positionX, dragStartSnapshot.positionY);
  dragStartScaleX_ = dragStartSnapshot.scaleX;
  dragStartScaleY_ = dragStartSnapshot.scaleY;
  dragStartRotation_ = dragStartSnapshot.rotation;
  dragStartTargetLayerPositions_.clear();
  dragStartTargetLayerPositions_.reserve(targets.size());
  multiDragState_->before.clear();
  multiDragState_->worldAnchors.clear();
  multiDragState_->parentWorldInverses.clear();
  multiDragState_->parentWorldInvertible.clear();
  multiDragState_->transformRoot.clear();
  multiDragState_->before.reserve(targets.size());
  multiDragState_->worldAnchors.reserve(targets.size());
  multiDragState_->parentWorldInverses.reserve(targets.size());
  multiDragState_->parentWorldInvertible.reserve(targets.size());
  multiDragState_->transformRoot.reserve(targets.size());
  const auto targetContains = [&targets](const LayerID &id) {
   return std::any_of(targets.cbegin(), targets.cend(), [&id](const auto &item) {
    return item && item->id() == id;
   });
  };
  for (const auto& target : targets) {
   if (!target) {
    dragStartTargetLayerPositions_.push_back(dragStartLayerPos_);
    multiDragState_->before.push_back({});
    multiDragState_->worldAnchors.push_back({});
    multiDragState_->parentWorldInverses.emplace_back();
    multiDragState_->parentWorldInvertible.push_back(false);
    multiDragState_->transformRoot.push_back(false);
    continue;
   }
   const auto before = captureTransformSnapshot(target, dragStartTime);
   dragStartTargetLayerPositions_.push_back(
       QPointF(before.positionX, before.positionY));
   multiDragState_->before.push_back(before);
   multiDragState_->worldAnchors.push_back(target->getGlobalTransform().map(
       QPointF(before.anchorX, before.anchorY)));
   bool parentInvertible = true;
   QTransform parentInverse;
   if (const auto parent = target->parentLayer()) {
    parentInverse = parent->getGlobalTransform().inverted(&parentInvertible);
   }
   multiDragState_->parentWorldInverses.push_back(parentInverse);
   multiDragState_->parentWorldInvertible.push_back(parentInvertible);
   bool transformRoot = true;
   for (auto parent = target->parentLayer(); parent; parent = parent->parentLayer()) {
    if (targetContains(parent->id())) {
     transformRoot = false;
     break;
    }
   }
   multiDragState_->transformRoot.push_back(transformRoot);
  }
  dragStartHasPositionKey_ = t3d.hasPositionKeyFrameAt(dragStartTime);
  dragStartHasRotationKey_ = t3d.hasRotationKeyFrameAt(dragStartTime);
  dragStartHasScaleKey_ = t3d.hasScaleKeyFrameAt(dragStartTime);
  dragStartPositionAnimated_ = t3d.getPositionKeyFrameCount() > 0;
  dragStartRotationAnimated_ = t3d.getRotationKeyFrameCount() > 0;
  dragStartScaleAnimated_ = t3d.getScaleKeyFrameCount() > 0;
  {
   const auto dragAutoKeyApplies = [this](const QString& prefix) {
    return autoKeyPredicate_ && layer_ ? autoKeyPredicate_(layer_, prefix) : false;
   };
   dragStartAutoKeyPosition_ =
       dragAutoKeyApplies(QStringLiteral("transform.position"));
   dragStartAutoKeyRotation_ =
       dragAutoKeyApplies(QStringLiteral("transform.rotation"));
   dragStartAutoKeyScale_ =
       dragAutoKeyApplies(QStringLiteral("transform.scale"));
  }
  dragStartHasTextBoxState_ = false;
  dragStartGlobalTransform_ = layer_->getGlobalTransform();
  if (targets.size() > 1) {
   dragStartBoundingBox_ = unionCanvasBoundingRect(targets);
  } else {
   dragStartBoundingBox_ = currentCanvasBoundingRect();
  }
  dragStartLocalBounds_ = layer_->localBounds();
  bool invertible = false;
  const QTransform inv = dragStartGlobalTransform_.inverted(&invertible);
  dragStartLocalMousePos_ = invertible ? inv.map(dragStartCanvasPos_) : QPointF();
  dragStartAnchor_ = QPointF(dragStartSnapshot.anchorX, dragStartSnapshot.anchorY);
  dragStartAnchorZ_ = dragStartSnapshot.anchorZ;
  dragStartTextBoxWidth_ = 0.0f;
  dragStartTextBoxHeight_ = 0.0f;
  if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer_)) {
   dragStartHasTextBoxState_ = true;
   dragStartTextBoxWidth_ = textLayer->maxWidth();
   dragStartTextBoxHeight_ = textLayer->boxHeight();
  }
  dragAccumulatedRotationDelta_ = 0.0f;
  multiDragState_->pivotWorld = dragStartBoundingBox_.center();
  resizeBadgeVisible_ = false;
  resizeBadgeLines_.clear();
  resizeBadgeBox_ = QRectF();
  moveBadgeVisible_ = false;
  moveBadgeLines_.clear();
  moveBadgeBox_ = QRectF();
  if (activeHandle_ == HandleType::Rotate) {
   const QPointF pivotWorld = targets.size() > 1
       ? multiDragState_->pivotWorld
       : dragStartGlobalTransform_.map(dragStartLocalBounds_.center());
   dragStartPointerAngle_ = angleDegreesAround(pivotWorld, dragStartCanvasPos_);
  }
  // スナップラインをドラッグ開始時に1回だけ計算してキャッシュ（毎マウスムーブのO(n)コストを排除）
  cachedSnapVLines_.clear();
  cachedSnapHLines_.clear();
  cachedSpacingVLines_.clear();
  cachedSpacingHLines_.clear();
  activeSnapLines_.clear();
  activeSnapLabels_.clear();
  if (activeHandle_ == HandleType::Move ||
      activeHandle_ == HandleType::Anchor ||
      activeHandle_ == HandleType::Scale_Center ||
      (activeHandle_ >= HandleType::Scale_TL &&
       activeHandle_ <= HandleType::Scale_R)) {
   auto comp = ArtifactProjectService::instance()->currentComposition().lock();
   if (comp) {
    const auto guides = buildSnapGuides(
         comp, targets, snapLayerEdgesEnabled_, snapLayerCentersEnabled_,
        snapCompEdgesEnabled_, snapCompCentersEnabled_,
        snapCustomGuidesEnabled_, snapSafeAreasEnabled_);
    cachedSnapVLines_ = guides.vertical;
    cachedSnapHLines_ = guides.horizontal;
    if (snapSpacingEnabled_) {
      const auto spacingGuides = buildSpacingGuides(comp, targets);
     cachedSpacingVLines_ = spacingGuides.vertical;
     cachedSpacingHLines_ = spacingGuides.horizontal;
    }
   }
   if (activeHandle_ == HandleType::Move) {
   moveBadgeVisible_ = true;
   moveBadgeBox_ = dragStartBoundingBox_;
   moveBadgeLines_.clear();
   const bool multiTargetMove = targets.size() > 1 && dragStartBoundingBox_.isValid();
    const int x = static_cast<int>(std::lround(multiTargetMove ? dragStartBoundingBox_.left()
                                                               : dragStartLayerPos_.x()));
    const int y = static_cast<int>(std::lround(multiTargetMove ? dragStartBoundingBox_.top()
                                                               : dragStartLayerPos_.y()));
    moveBadgeLines_.push_back(QStringLiteral("X: %1  Y: %2").arg(x).arg(y));
    moveBadgeLines_.push_back(QStringLiteral("dX: 0  dY: 0"));
   }
  }
  return true;
 }
 return false;
}

bool TransformGizmo::allowsHandle(HandleType handle) const {
 // This gizmo is not drawn for non-text layers (the 3D manipulator and the
 // projected frame own those handles), so its rotate ring and scale handles
 // must not claim presses on an invisible target.  Move and Anchor stay
 // available: Design-workspace reorder is driven from the Move handle.
 if (invisibleHandlesSuppressed_ &&
     handle != HandleType::None && handle != HandleType::Move &&
     handle != HandleType::Anchor) {
  return false;
 }
 if (mode_ == Mode::All) {
  return handle != HandleType::None;
 }
 if (mode_ == Mode::Move) {
  return handle == HandleType::Move;
 }
 if (mode_ == Mode::Rotate) {
  return handle == HandleType::Rotate;
 }
 if (mode_ == Mode::Scale) {
  return handle == HandleType::Scale_TL || handle == HandleType::Scale_TR ||
         handle == HandleType::Scale_BL || handle == HandleType::Scale_BR ||
         handle == HandleType::Scale_T || handle == HandleType::Scale_B ||
         handle == HandleType::Scale_L || handle == HandleType::Scale_R ||
         handle == HandleType::Scale_Center;
 }
 if (mode_ == Mode::AnchorPoint) {
  return handle == HandleType::Anchor;
 }
 if (mode_ == Mode::None) {
  return handle == HandleType::Move;
 }
 return false;
}

bool TransformGizmo::handleMouseMove(const QPointF& viewportPos, ArtifactIRenderer* renderer) {
 if (!isDragging_ || !layer_ || !renderer) return false;

 const auto targets = [&]() -> std::vector<ArtifactAbstractLayerPtr> {
  if (!targetLayers_.empty()) {
   return targetLayers_;
  }
  return layer_ ? std::vector<ArtifactAbstractLayerPtr>{layer_}
                : std::vector<ArtifactAbstractLayerPtr>{};
 }();

 auto canvasMouse = renderer->viewportToCanvas({(float)viewportPos.x(), (float)viewportPos.y()});
 QPointF currentCanvasPos(canvasMouse.x, canvasMouse.y);
 const bool bypassSnapping =
     QGuiApplication::keyboardModifiers().testFlag(Qt::AltModifier);
 if (gridSnapFunction_ && activeHandle_ != HandleType::Rotate &&
     !bypassSnapping) {
  currentCanvasPos = gridSnapFunction_(currentCanvasPos);
 }
 QPointF delta = currentCanvasPos - dragStartCanvasPos_;
 ArtifactCore::RationalTime time(dragStartFrame_, multiDragState_->timeScale);
  auto &t3d = layer_->transform3D();
  const auto setDragPosition = [&t3d, &time, this](float x, float y) {
  if (dragStartHasPositionKey_ || dragStartPositionAnimated_ ||
      dragStartAutoKeyPosition_) {
   setAbsolutePosition(t3d, time, x, y);
  } else {
   t3d.removePositionKeyFrameAt(time);
   t3d.setInitialPosition(time, x, y);
  }
 };
 const auto setDragRotation = [&t3d, &time, this](float degrees) {
  if (dragStartHasRotationKey_ || dragStartRotationAnimated_ ||
      dragStartAutoKeyRotation_) {
   t3d.setRotation(time, degrees - t3d.initialRotation());
  } else {
   t3d.removeRotationKeyFrameAt(time);
   t3d.setInitialRotation(time, degrees);
  }
 };
 const auto setDragScale = [&t3d, &time, this](float x, float y) {
  if (dragStartHasScaleKey_ || dragStartScaleAnimated_ ||
      dragStartAutoKeyScale_) {
   t3d.setScale(time, x, y);
  } else {
   t3d.removeScaleKeyFrameAt(time);
   t3d.setInitialScale(time, x, y);
  }
 };
 const auto shouldPublishDragMutation = [this]() -> bool {
  constexpr auto kDragMutationNotifyInterval = std::chrono::milliseconds(33);
  const auto now = std::chrono::steady_clock::now();
  if (lastDragMutationNotify_.time_since_epoch().count() == 0 ||
      now - lastDragMutationNotify_ >= kDragMutationNotifyInterval) {
   lastDragMutationNotify_ = now;
   return true;
  }
  return false;
 };
 const auto publishDragMutation = [this, &shouldPublishDragMutation, &targets]() {
  if (!shouldPublishDragMutation()) {
   return;
  }
  for (const auto &target : targets) {
   if (!target) continue;
   if (auto* comp =
           static_cast<ArtifactAbstractComposition*>(target->composition())) {
    ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
        LayerChangedEvent{comp->id().toString(), target->id().toString(),
                          LayerChangedEvent::ChangeType::Modified});
   }
  }
 };
  SnapLine heldVerticalLine{};
  SnapLine heldHorizontalLine{};
  SnapLine heldSpacingVerticalFirstLine{};
  SnapLine heldSpacingVerticalSecondLine{};
  SnapLine heldSpacingHorizontalFirstLine{};
  SnapLine heldSpacingHorizontalSecondLine{};
  bool hasHeldVerticalLine = false;
  bool hasHeldHorizontalLine = false;
  bool hasHeldSpacingVerticalFirst = false;
  bool hasHeldSpacingVerticalSecond = false;
  bool hasHeldSpacingHorizontalFirst = false;
  bool hasHeldSpacingHorizontalSecond = false;
  for (const auto& line : activeSnapLines_) {
   if (line.type == GuideType::Spacing) {
    if (line.isVertical && !hasHeldSpacingVerticalFirst) {
     heldSpacingVerticalFirstLine = line;
     hasHeldSpacingVerticalFirst = true;
    } else if (line.isVertical && !hasHeldSpacingVerticalSecond) {
     heldSpacingVerticalSecondLine = line;
     hasHeldSpacingVerticalSecond = true;
    } else if (!line.isVertical && !hasHeldSpacingHorizontalFirst) {
     heldSpacingHorizontalFirstLine = line;
     hasHeldSpacingHorizontalFirst = true;
    } else if (!line.isVertical && !hasHeldSpacingHorizontalSecond) {
     heldSpacingHorizontalSecondLine = line;
     hasHeldSpacingHorizontalSecond = true;
    }
   } else if (line.isVertical && !hasHeldVerticalLine) {
    heldVerticalLine = line;
    hasHeldVerticalLine = true;
   } else if (!line.isVertical && !hasHeldHorizontalLine) {
    heldHorizontalLine = line;
    hasHeldHorizontalLine = true;
   }
  }
  const SnapLine* heldVertical = hasHeldVerticalLine ? &heldVerticalLine : nullptr;
  const SnapLine* heldHorizontal = hasHeldHorizontalLine ? &heldHorizontalLine : nullptr;
  const SnapLine* heldSpacingVerticalFirst = hasHeldSpacingVerticalFirst
      ? &heldSpacingVerticalFirstLine : nullptr;
  const SnapLine* heldSpacingVerticalSecond = hasHeldSpacingVerticalSecond
      ? &heldSpacingVerticalSecondLine : nullptr;
  const SnapLine* heldSpacingHorizontalFirst = hasHeldSpacingHorizontalFirst
      ? &heldSpacingHorizontalFirstLine : nullptr;
  const SnapLine* heldSpacingHorizontalSecond = hasHeldSpacingHorizontalSecond
      ? &heldSpacingHorizontalSecondLine : nullptr;
 activeSnapLines_.clear();
 activeSnapLabels_.clear();
 if (activeHandle_ == HandleType::Move) {
   const bool enableSnapping = guideSnappingEnabled_ && !bypassSnapping;
   QRectF currentBBox = dragStartBoundingBox_;
   currentBBox.translate(delta);

   if (enableSnapping &&
       (!cachedSnapVLines_.empty() || !cachedSnapHLines_.empty() ||
        (snapSpacingEnabled_ &&
         (!cachedSpacingVLines_.empty() || !cachedSpacingHLines_.empty())))) {
    const float SNAP_DIST = snapSensitivity_ / (renderer->getZoom() > 0.001f ? renderer->getZoom() : 1.0f);

     auto snapMoveAxis = [&](const bool vertical,
                             const std::vector<SnapGuideCoordinate>& alignmentGuides,
                             const std::vector<float>& spacingGuides,
                             const SnapLine* heldAlignment,
                             const SnapLine* heldSpacingFirst,
                             const SnapLine* heldSpacingSecond) {
      const QRectF unsnappedBox = currentBBox;
      const std::size_t snapLineCount = activeSnapLines_.size();
      const std::size_t snapLabelCount = activeSnapLabels_.size();
      int alignmentPriority = static_cast<int>(snapPriorities_.size());
      const bool aligned = snapBoundingBoxAxis(
          currentBBox, alignmentGuides, SNAP_DIST, vertical, snapPriorities_,
          snapReleaseMultiplier_, heldAlignment, &alignmentPriority,
          activeSnapLines_,
          snapDistanceLabelsEnabled_ ? &activeSnapLabels_ : nullptr);
      if (!snapSpacingEnabled_) return aligned;
      const int spacingPriority = snapPriorityForType(
          snapPriorities_, GuideType::Spacing);
      const bool spacingTakesPriority = aligned &&
                                        spacingPriority < alignmentPriority;
      if (spacingTakesPriority) {
       currentBBox = unsnappedBox;
       activeSnapLines_.resize(snapLineCount);
       activeSnapLabels_.resize(snapLabelCount);
      } else if (aligned) {
       return true;
      }
      auto* labels = snapDistanceLabelsEnabled_ ? &activeSnapLabels_ : nullptr;
      if (snapBoxBetweenGuides(
              currentBBox, spacingGuides, SNAP_DIST, vertical,
              heldSpacingFirst, heldSpacingSecond, snapReleaseMultiplier_,
              activeSnapLines_, labels)) {
       return true;
      }
      if (!spacingTakesPriority) return false;
      currentBBox = unsnappedBox;
      activeSnapLines_.resize(snapLineCount);
      activeSnapLabels_.resize(snapLabelCount);
      return snapBoundingBoxAxis(
          currentBBox, alignmentGuides, SNAP_DIST, vertical, snapPriorities_,
          snapReleaseMultiplier_, heldAlignment, nullptr, activeSnapLines_,
          snapDistanceLabelsEnabled_ ? &activeSnapLabels_ : nullptr);
     };
     snapMoveAxis(true, cachedSnapVLines_, cachedSpacingVLines_, heldVertical,
                  heldSpacingVerticalFirst, heldSpacingVerticalSecond);
     snapMoveAxis(false, cachedSnapHLines_, cachedSpacingHLines_, heldHorizontal,
                  heldSpacingHorizontalFirst, heldSpacingHorizontalSecond);
   }

   const QPointF snappedGroupDelta = currentBBox.topLeft() - dragStartBoundingBox_.topLeft();

      for (std::size_t i = 0; i < targets.size(); ++i) {
       const auto& target = targets[i];
       if (!target || i >= multiDragState_->worldAnchors.size() ||
           !multiDragState_->transformRoot[i]) continue;
       const QPointF newWorld =
           multiDragState_->worldAnchors[i] + snappedGroupDelta;
       const QPointF newLocal = multiDragState_->parentWorldInvertible[i]
           ? multiDragState_->parentWorldInverses[i].map(newWorld)
           : newWorld;
       const float newX = static_cast<float>(newLocal.x());
       const float newY = static_cast<float>(newLocal.y());
       auto& targetT3d = target->transform3D();
        const ArtifactCore::RationalTime targetTime =
            ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
        const TransformSnapshot &before = multiDragState_->before[i];
        if (before.hasPositionKey || before.positionAnimated ||
            dragStartAutoKeyPosition_) {
         setAbsolutePosition(targetT3d, targetTime, newX, newY);
        } else {
         targetT3d.removePositionKeyFrameAt(targetTime);
         targetT3d.setInitialPosition(targetTime, newX, newY);
        }
        syncAnimatedPositionProperties(target, targetTime, newX, newY);
        target->setDirty(LayerDirtyFlag::Transform);
      }
       publishDragMutation();
       moveBadgeVisible_ = true;
       moveBadgeBox_ = targets.size() > 1 ? unionCanvasBoundingRect(targets)
                                          : currentCanvasBoundingRect();
       moveBadgeLines_.clear();
       const bool multiTargetMove = targets.size() > 1 && moveBadgeBox_.isValid();
       const int mx = static_cast<int>(std::lround(multiTargetMove ? moveBadgeBox_.left()
                                                                   : dragStartLayerPos_.x() + snappedGroupDelta.x()));
       const int my = static_cast<int>(std::lround(multiTargetMove ? moveBadgeBox_.top()
                                                                   : dragStartLayerPos_.y() + snappedGroupDelta.y()));
       const int mdx = static_cast<int>(std::lround(multiTargetMove
                                                        ? moveBadgeBox_.left() - dragStartBoundingBox_.left()
                                                        : snappedGroupDelta.x()));
       const int mdy = static_cast<int>(std::lround(multiTargetMove
                                                        ? moveBadgeBox_.top() - dragStartBoundingBox_.top()
                                                        : snappedGroupDelta.y()));
       moveBadgeLines_.push_back(QStringLiteral("X: %1  Y: %2").arg(mx).arg(my));
       moveBadgeLines_.push_back(QStringLiteral("dX: %1  dY: %2").arg(mdx).arg(mdy));
  } else if (activeHandle_ == HandleType::Anchor) {
   bool invertible = false;
   const QTransform inv = dragStartGlobalTransform_.inverted(&invertible);
   if (invertible) {
    QPointF targetLocalAnchor = inv.map(currentCanvasPos);

    const auto modifiers = QGuiApplication::keyboardModifiers();
    if (modifiers.testFlag(Qt::ShiftModifier)) {
     const QPointF anchorDelta = targetLocalAnchor - dragStartAnchor_;
     if (std::abs(anchorDelta.x()) >= std::abs(anchorDelta.y())) {
      targetLocalAnchor.setY(dragStartAnchor_.y());
     } else {
      targetLocalAnchor.setX(dragStartAnchor_.x());
     }
    }

    // Blender-style Ctrl snapping. Alt remains an explicit snap bypass when
    // modifiers are combined during a drag.
    const bool enableSnapping = guideSnappingEnabled_ &&
                                modifiers.testFlag(Qt::ControlModifier) &&
                                !bypassSnapping;
    if (enableSnapping) {
     const float SNAP_DIST = snapSensitivity_ / (renderer->getZoom() > 0.001f ? renderer->getZoom() : 1.0f);
     const QRectF b = dragStartLocalBounds_;
     const std::array<float, 3> vLines{
         static_cast<float>(b.left()), static_cast<float>(b.center().x()),
         static_cast<float>(b.right())};
     const std::array<float, 3> hLines{
         static_cast<float>(b.top()), static_cast<float>(b.center().y()),
         static_cast<float>(b.bottom())};
     const auto snapLocalAxis = [this, SNAP_DIST](float& value,
                                                   const std::array<float, 3>& guides) {
      float bestDistance = SNAP_DIST;
      float bestValue = value;
      int bestPriority = static_cast<int>(snapPriorities_.size());
      bool snapped = false;
      for (std::size_t index = 0; index < guides.size(); ++index) {
       const GuideType type = index == 1 ? GuideType::LayerCenter
                                         : GuideType::LayerEdge;
       if (!snapTargetEnabled(type)) continue;
       const float distance = std::abs(value - guides[index]);
       const int priority = snapPriorityForType(snapPriorities_, type);
       if (distance <= SNAP_DIST &&
           (!snapped || priority < bestPriority ||
            (priority == bestPriority && distance < bestDistance))) {
        bestDistance = distance;
        bestPriority = priority;
        bestValue = guides[index];
        snapped = true;
       }
      }
      if (snapped) value = bestValue;
     };
     float localAnchorX = static_cast<float>(targetLocalAnchor.x());
     float localAnchorY = static_cast<float>(targetLocalAnchor.y());
     snapLocalAxis(localAnchorX, vLines);
     snapLocalAxis(localAnchorY, hLines);
     targetLocalAnchor.setX(localAnchorX);
     targetLocalAnchor.setY(localAnchorY);

     // Anchor snapping uses the same composition/peer-layer guide cache as
     // move and scale. Convert the candidate through the drag-start transform
     // so comp center, comp edges and visible layer guides remain in canvas
     // space even when the layer is rotated or scaled.
     if (!cachedSnapVLines_.empty() || !cachedSnapHLines_.empty()) {
      QPointF worldAnchor = dragStartGlobalTransform_.map(targetLocalAnchor);
      float worldAnchorX = static_cast<float>(worldAnchor.x());
      float worldAnchorY = static_cast<float>(worldAnchor.y());
      snapValueToGuides(worldAnchorX, cachedSnapVLines_, SNAP_DIST, true,
                         snapPriorities_, snapReleaseMultiplier_, heldVertical,
                        activeSnapLines_);
      snapValueToGuides(worldAnchorY, cachedSnapHLines_, SNAP_DIST, false,
                         snapPriorities_, snapReleaseMultiplier_, heldHorizontal,
                        activeSnapLines_);
      worldAnchor.setX(static_cast<qreal>(worldAnchorX));
      worldAnchor.setY(static_cast<qreal>(worldAnchorY));
      targetLocalAnchor = inv.map(worldAnchor);
     }
    }

    const QPointF deltaAnchor = targetLocalAnchor - dragStartAnchor_;
    const QPointF compensation = applyScaleRotateToVector(
        deltaAnchor, dragStartScaleX_, dragStartScaleY_, dragStartRotation_);

    for (const auto& target : targets) {
     if (!target) continue;
     auto& targetT3d = target->transform3D();
      const ArtifactCore::RationalTime targetTime =
          ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
      targetT3d.setAnchor(targetTime,
                          static_cast<float>(targetLocalAnchor.x()),
                          static_cast<float>(targetLocalAnchor.y()),
                          targetT3d.anchorZAt(targetTime));
      syncAnimatedProperty(target, QStringLiteral("transform.anchor.x"),
                           targetTime,
                           static_cast<float>(targetLocalAnchor.x()));
      syncAnimatedProperty(target, QStringLiteral("transform.anchor.y"),
                           targetTime,
                           static_cast<float>(targetLocalAnchor.y()));
      if (targetT3d.hasPositionKeyFrameAt(targetTime) || targetT3d.getPositionKeyFrameCount() > 0 || dragStartAutoKeyPosition_) {
       setAbsolutePosition(
           targetT3d, targetTime,
           dragStartLayerPos_.x() + static_cast<float>(compensation.x()),
           dragStartLayerPos_.y() + static_cast<float>(compensation.y()));
      } else {
       targetT3d.removePositionKeyFrameAt(targetTime);
       targetT3d.setInitialPosition(targetTime,
                                    dragStartLayerPos_.x() + static_cast<float>(compensation.x()),
                                    dragStartLayerPos_.y() + static_cast<float>(compensation.y()));
      }
      syncAnimatedPositionProperties(
          target, targetTime,
          dragStartLayerPos_.x() + static_cast<float>(compensation.x()),
          dragStartLayerPos_.y() + static_cast<float>(compensation.y()));
      target->setDirty(LayerDirtyFlag::Transform);
    }
    if (isDragging_) {
     publishDragMutation();
    }
   }
  } else if (activeHandle_ == HandleType::Rotate) {
   const QPointF pivotLocal = dragStartLocalBounds_.center();
   const QPointF pivotWorldStart = targets.size() > 1
       ? multiDragState_->pivotWorld
       : dragStartGlobalTransform_.map(pivotLocal);
   const float previousAngle = angleDegreesAround(pivotWorldStart, lastCanvasMousePos_);
   const float currentAngle = angleDegreesAround(pivotWorldStart, currentCanvasPos);
   dragAccumulatedRotationDelta_ +=
       normalizeAngleDeltaDegrees(currentAngle - previousAngle);
   float newRotation = dragStartRotation_ + dragAccumulatedRotationDelta_;
   if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
    const float rotationSnapStep = rotationSnapStepDegrees();
    newRotation = std::round(newRotation / rotationSnapStep) * rotationSnapStep;
    // Keep the accumulated value aligned with the visible/committed rotation so
    // the ring, HUD, and subsequent incremental mouse deltas stay coherent.
    dragAccumulatedRotationDelta_ = newRotation - dragStartRotation_;
   }
   if (targets.size() > 1) {
    const double radians = static_cast<double>(dragAccumulatedRotationDelta_) *
                           3.14159265358979323846 / 180.0;
    const double cosAngle = std::cos(radians);
    const double sinAngle = std::sin(radians);
    for (std::size_t i = 0; i < targets.size(); ++i) {
     const auto &target = targets[i];
     if (!target || i >= multiDragState_->before.size() ||
         !multiDragState_->transformRoot[i]) continue;
     const TransformSnapshot &before = multiDragState_->before[i];
     const QPointF startWorld = multiDragState_->worldAnchors[i];
     const QPointF offset = startWorld - pivotWorldStart;
     const QPointF newWorld(
         pivotWorldStart.x() + offset.x() * cosAngle - offset.y() * sinAngle,
         pivotWorldStart.y() + offset.x() * sinAngle + offset.y() * cosAngle);
     const QPointF newLocal = multiDragState_->parentWorldInvertible[i]
         ? multiDragState_->parentWorldInverses[i].map(newWorld)
         : newWorld;
     const float targetRotation = before.rotation +
                                  dragAccumulatedRotationDelta_;
     auto &targetT3d = target->transform3D();
     const ArtifactCore::RationalTime targetTime =
         ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
     if (before.hasRotationKey || before.rotationAnimated ||
         dragStartAutoKeyRotation_) {
      targetT3d.setRotation(targetTime, targetRotation - targetT3d.initialRotation());
     } else {
      targetT3d.removeRotationKeyFrameAt(targetTime);
      targetT3d.setInitialRotation(targetTime, targetRotation);
     }
     if (before.hasPositionKey || before.positionAnimated ||
         dragStartAutoKeyPosition_) {
      setAbsolutePosition(targetT3d, targetTime,
                          static_cast<float>(newLocal.x()),
                          static_cast<float>(newLocal.y()));
     } else {
      targetT3d.removePositionKeyFrameAt(targetTime);
      targetT3d.setInitialPosition(targetTime,
                                   static_cast<float>(newLocal.x()),
                                   static_cast<float>(newLocal.y()));
     }
     syncAnimatedProperty(target, QStringLiteral("transform.rotation"),
                          targetTime, targetRotation);
     syncAnimatedPositionProperties(target, targetTime,
                                    static_cast<float>(newLocal.x()),
                                    static_cast<float>(newLocal.y()));
     target->setDirty(LayerDirtyFlag::Transform);
    }
   } else {
    auto& targetT3d = layer_->transform3D();
    if (targetT3d.hasRotationKeyFrameAt(time) || targetT3d.getRotationKeyFrameCount() > 0 || dragStartAutoKeyRotation_) {
     targetT3d.setRotation(time, newRotation - targetT3d.initialRotation());
    } else {
     targetT3d.removeRotationKeyFrameAt(time);
     targetT3d.setInitialRotation(time, newRotation);
    }
    syncAnimatedProperty(layer_, QStringLiteral("transform.rotation"), time,
                         newRotation);
    const QPointF localOffset = pivotLocal - dragStartAnchor_;
    const QPointF startOffset = applyScaleRotateToVector(
        localOffset, dragStartScaleX_, dragStartScaleY_, dragStartRotation_);
    const QPointF newOffset = applyScaleRotateToVector(
        localOffset, dragStartScaleX_, dragStartScaleY_, newRotation);
    const float newX = dragStartLayerPos_.x() +
                       static_cast<float>(startOffset.x() - newOffset.x());
    const float newY = dragStartLayerPos_.y() +
                       static_cast<float>(startOffset.y() - newOffset.y());
    setDragPosition(newX, newY);
    syncAnimatedPositionProperties(layer_, time, newX, newY);
    layer_->setDirty(LayerDirtyFlag::Transform);
   }
   if (isDragging_) {
    publishDragMutation();
   }
  } else if (activeHandle_ == HandleType::Scale_Center) {
   const QPointF pivotLocal = dragStartLocalBounds_.center();
   const QPointF pivotWorldStart = targets.size() > 1
       ? multiDragState_->pivotWorld
       : dragStartGlobalTransform_.map(pivotLocal);
   const QPointF startVec = dragStartCanvasPos_ - pivotWorldStart;
   QPointF snappedCanvasPos = currentCanvasPos;
   const bool enableSnapping = guideSnappingEnabled_ && !bypassSnapping;
   if (enableSnapping && (!cachedSnapVLines_.empty() || !cachedSnapHLines_.empty())) {
    const float SNAP_DIST = snapSensitivity_ / (renderer->getZoom() > 0.001f ? renderer->getZoom() : 1.0f);
    snapResizePointToGuides(snappedCanvasPos, activeHandle_,
                            SnapGuideSet{cachedSnapVLines_, cachedSnapHLines_},
                             SNAP_DIST, snapPriorities_, snapReleaseMultiplier_,
                             heldVertical, heldHorizontal, activeSnapLines_);
   }
   const QPointF currentVec = snappedCanvasPos - pivotWorldStart;
   const float startLen = std::max(1.0f, static_cast<float>(std::sqrt(startVec.x() * startVec.x() + startVec.y() * startVec.y())));
   const float currentLen = std::max(0.001f, static_cast<float>(std::sqrt(currentVec.x() * currentVec.x() + currentVec.y() * currentVec.y())));
   const float factor = std::clamp(currentLen / startLen, 0.05f, 100.0f);
   const float newScaleX = dragStartScaleX_ * factor;
   const float newScaleY = dragStartScaleY_ * factor;
   const QRectF centerScaleBox(
       pivotWorldStart.x() - dragStartBoundingBox_.width() * factor * 0.5,
       pivotWorldStart.y() - dragStartBoundingBox_.height() * factor * 0.5,
       dragStartBoundingBox_.width() * factor,
       dragStartBoundingBox_.height() * factor);

   resizeBadgeVisible_ = true;
   resizeBadgeAnchor_ = resizeBadgeAnchorForHandle(centerScaleBox, activeHandle_);
   resizeBadgeBox_ = centerScaleBox;
   updateResizeBadgeLines(resizeBadgeLines_, dragStartBoundingBox_,
                          centerScaleBox, true);

   if (targets.size() > 1) {
    for (std::size_t i = 0; i < targets.size(); ++i) {
     const auto &target = targets[i];
     if (!target || i >= multiDragState_->before.size() ||
         !multiDragState_->transformRoot[i]) continue;
     const TransformSnapshot &before = multiDragState_->before[i];
     const QPointF startWorld = multiDragState_->worldAnchors[i];
     const QPointF newWorld = pivotWorldStart +
                              (startWorld - pivotWorldStart) * factor;
     const QPointF newLocal = multiDragState_->parentWorldInvertible[i]
         ? multiDragState_->parentWorldInverses[i].map(newWorld)
         : newWorld;
     const float targetScaleX = before.scaleX * factor;
     const float targetScaleY = before.scaleY * factor;
     auto &targetT3d = target->transform3D();
     const ArtifactCore::RationalTime targetTime =
         ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
     if (before.hasScaleKey || before.scaleAnimated ||
         dragStartAutoKeyScale_) {
      targetT3d.setScale(targetTime, targetScaleX, targetScaleY);
     } else {
      targetT3d.removeScaleKeyFrameAt(targetTime);
      targetT3d.setInitialScale(targetTime, targetScaleX, targetScaleY);
     }
     if (before.hasPositionKey || before.positionAnimated ||
         dragStartAutoKeyPosition_) {
      setAbsolutePosition(targetT3d, targetTime,
                          static_cast<float>(newLocal.x()),
                          static_cast<float>(newLocal.y()));
     } else {
      targetT3d.removePositionKeyFrameAt(targetTime);
      targetT3d.setInitialPosition(targetTime,
                                   static_cast<float>(newLocal.x()),
                                   static_cast<float>(newLocal.y()));
     }
     syncAnimatedProperty(target, QStringLiteral("transform.scale.x"),
                          targetTime, targetScaleX);
     syncAnimatedProperty(target, QStringLiteral("transform.scale.y"),
                          targetTime, targetScaleY);
     syncAnimatedPositionProperties(target, targetTime,
                                    static_cast<float>(newLocal.x()),
                                    static_cast<float>(newLocal.y()));
     target->setDirty(LayerDirtyFlag::Transform);
    }
   } else {
    const QPointF localOffset = pivotLocal - dragStartAnchor_;
    const QPointF startOffset = applyScaleRotateToVector(
        localOffset, dragStartScaleX_, dragStartScaleY_, dragStartRotation_);
    const QPointF newOffset = applyScaleRotateToVector(
        localOffset, newScaleX, newScaleY, dragStartRotation_);
    setDragScale(newScaleX, newScaleY);
    syncAnimatedProperty(layer_, QStringLiteral("transform.scale.x"), time,
                         newScaleX);
    syncAnimatedProperty(layer_, QStringLiteral("transform.scale.y"), time,
                         newScaleY);
    const float newX = dragStartLayerPos_.x() +
                       static_cast<float>(startOffset.x() - newOffset.x());
    const float newY = dragStartLayerPos_.y() +
                       static_cast<float>(startOffset.y() - newOffset.y());
    setDragPosition(newX, newY);
    syncAnimatedPositionProperties(layer_, time, newX, newY);
    layer_->setDirty(LayerDirtyFlag::Transform);
   }
   publishDragMutation();
  } else if (activeHandle_ >= HandleType::Scale_TL && activeHandle_ <= HandleType::Scale_R) {
  if (std::abs(delta.x()) < 0.01 && std::abs(delta.y()) < 0.01) {
   lastCanvasMousePos_ = currentCanvasPos;
   resizeBadgeVisible_ = true;
   resizeBadgeAnchor_ = resizeBadgeAnchorForHandle(dragStartBoundingBox_, activeHandle_);
   resizeBadgeBox_ = dragStartBoundingBox_;
   updateResizeBadgeLines(resizeBadgeLines_, dragStartBoundingBox_,
                          dragStartBoundingBox_, false);
   return true;
  }
  QPointF snappedCanvasPos = currentCanvasPos;
  const bool enableSnapping = guideSnappingEnabled_ && !bypassSnapping;
  if (enableSnapping && (!cachedSnapVLines_.empty() || !cachedSnapHLines_.empty())) {
   const float SNAP_DIST = snapSensitivity_ / (renderer->getZoom() > 0.001f ? renderer->getZoom() : 1.0f);
   snapResizePointToGuides(snappedCanvasPos, activeHandle_,
                           SnapGuideSet{cachedSnapVLines_, cachedSnapHLines_},
                            SNAP_DIST, snapPriorities_, snapReleaseMultiplier_,
                            heldVertical, heldHorizontal, activeSnapLines_);
  }
  const QRectF startBox = dragStartBoundingBox_;
  const QRectF localBounds = dragStartLocalBounds_;
    if (startBox.isValid() && startBox.width() > 0.0 && startBox.height() > 0.0 &&
        localBounds.isValid() && localBounds.width() > 0.0 && localBounds.height() > 0.0) {
      const QPointF snappedDelta = snappedCanvasPos - dragStartCanvasPos_;
      QRectF targetBox = adjustedResizeBox(startBox, snappedDelta, activeHandle_);
      if (targets.size() > 1) {
       const double baseWidth = std::max(1.0, startBox.width());
       const double baseHeight = std::max(1.0, startBox.height());
       double factorX = handleAffectsWidth(activeHandle_)
           ? std::max(0.01, targetBox.width() / baseWidth)
           : 1.0;
       double factorY = handleAffectsHeight(activeHandle_)
           ? std::max(0.01, targetBox.height() / baseHeight)
           : 1.0;
       const auto modifiers = QGuiApplication::keyboardModifiers();
       if (modifiers.testFlag(Qt::ShiftModifier)) {
        const double uniform = std::abs(factorX - 1.0) >=
                                       std::abs(factorY - 1.0)
                                   ? factorX
                                   : factorY;
        factorX = uniform;
        factorY = uniform;
       }
       const bool scaleFromCenter = modifiers.testFlag(Qt::ControlModifier);
       const QPointF fixedWorld = scaleFromCenter
           ? startBox.center()
           : fixedPointForHandle(startBox, activeHandle_);
       const double targetWidth = baseWidth * factorX;
       const double targetHeight = baseHeight * factorY;
       if (scaleFromCenter) {
        targetBox = QRectF(fixedWorld.x() - targetWidth * 0.5,
                           fixedWorld.y() - targetHeight * 0.5,
                           targetWidth, targetHeight);
       } else {
        const bool left = activeHandle_ == HandleType::Scale_TL ||
                          activeHandle_ == HandleType::Scale_BL ||
                          activeHandle_ == HandleType::Scale_L;
        const bool top = activeHandle_ == HandleType::Scale_TL ||
                         activeHandle_ == HandleType::Scale_TR ||
                         activeHandle_ == HandleType::Scale_T;
        targetBox = QRectF(left ? fixedWorld.x() - targetWidth : fixedWorld.x(),
                           top ? fixedWorld.y() - targetHeight : fixedWorld.y(),
                           targetWidth, targetHeight);
       }

       for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto &target = targets[i];
        if (!target || i >= multiDragState_->before.size() ||
            !multiDragState_->transformRoot[i]) continue;
        const TransformSnapshot &before = multiDragState_->before[i];
        const QPointF startWorld = multiDragState_->worldAnchors[i];
        const QPointF offset = startWorld - fixedWorld;
        const QPointF newWorld(fixedWorld.x() + offset.x() * factorX,
                               fixedWorld.y() + offset.y() * factorY);
        const QPointF newLocal = multiDragState_->parentWorldInvertible[i]
            ? multiDragState_->parentWorldInverses[i].map(newWorld)
            : newWorld;
        const float targetScaleX =
            before.scaleX * static_cast<float>(factorX);
        const float targetScaleY =
            before.scaleY * static_cast<float>(factorY);
        auto &targetT3d = target->transform3D();
        const ArtifactCore::RationalTime targetTime =
            ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
        if (before.hasScaleKey || before.scaleAnimated ||
            dragStartAutoKeyScale_) {
         targetT3d.setScale(targetTime, targetScaleX, targetScaleY);
        } else {
         targetT3d.removeScaleKeyFrameAt(targetTime);
         targetT3d.setInitialScale(targetTime, targetScaleX, targetScaleY);
        }
        if (before.hasPositionKey || before.positionAnimated ||
            dragStartAutoKeyPosition_) {
         setAbsolutePosition(targetT3d, targetTime,
                             static_cast<float>(newLocal.x()),
                             static_cast<float>(newLocal.y()));
        } else {
         targetT3d.removePositionKeyFrameAt(targetTime);
         targetT3d.setInitialPosition(targetTime,
                                      static_cast<float>(newLocal.x()),
                                      static_cast<float>(newLocal.y()));
        }
        syncAnimatedProperty(target, QStringLiteral("transform.scale.x"),
                             targetTime, targetScaleX);
        syncAnimatedProperty(target, QStringLiteral("transform.scale.y"),
                             targetTime, targetScaleY);
        syncAnimatedPositionProperties(target, targetTime,
                                       static_cast<float>(newLocal.x()),
                                       static_cast<float>(newLocal.y()));
        target->setDirty(LayerDirtyFlag::Transform);
       }
       resizeBadgeVisible_ = true;
       resizeBadgeAnchor_ = resizeBadgeAnchorForHandle(targetBox, activeHandle_);
       resizeBadgeBox_ = targetBox;
       updateResizeBadgeLines(resizeBadgeLines_, startBox, targetBox,
                              scaleFromCenter);
       publishDragMutation();
       lastCanvasMousePos_ = currentCanvasPos;
       return true;
      }
      const bool preserveAspect = isCornerScaleHandle(activeHandle_) &&
         !QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
     if (preserveAspect && startBox.width() > 0.0 && startBox.height() > 0.0) {
      const double aspect = startBox.width() / startBox.height();
      const QPointF fixed = fixedPointForHandle(startBox, activeHandle_);
      const double widthFactor = targetBox.width() / startBox.width();
      const double heightFactor = targetBox.height() / startBox.height();
      const double factor = std::max(0.05, std::max(widthFactor, heightFactor));
      const double width = std::max(1.0, startBox.width() * factor);
      const double height = std::max(1.0, width / aspect);
      const bool left = activeHandle_ == HandleType::Scale_TL ||
                        activeHandle_ == HandleType::Scale_BL;
      const bool top = activeHandle_ == HandleType::Scale_TL ||
                       activeHandle_ == HandleType::Scale_TR;
      targetBox = QRectF(left ? fixed.x() - width : fixed.x(),
                         top ? fixed.y() - height : fixed.y(), width, height);
     }
     double textMargin = 0.0;
     resizeBadgeVisible_ = true;
     resizeBadgeAnchor_ = resizeBadgeAnchorForHandle(targetBox, activeHandle_);
     resizeBadgeBox_ = targetBox;
     updateResizeBadgeLines(resizeBadgeLines_, startBox, targetBox, false);
     const bool editInitialSize = QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
     if (editInitialSize) {
      const int newWidth = std::max(1, static_cast<int>(std::lround(targetBox.width())));
      const int newHeight = std::max(1, static_cast<int>(std::lround(targetBox.height())));
      for (const auto& target : targets) {
       if (!target) continue;
       if (const auto shapeLayer = ArtifactCore::dynamicPointerCast<ArtifactShapeLayer>(target)) {
        shapeLayer->setSize(newWidth, newHeight);
       } else if (const auto solidImageLayer = ArtifactCore::dynamicPointerCast<ArtifactSolidImageLayer>(target)) {
        solidImageLayer->setSize(newWidth, newHeight);
       } else if (const auto solidLayer = ArtifactCore::dynamicPointerCast<ArtifactSolid2DLayer>(target)) {
        solidLayer->setSize(newWidth, newHeight);
       } else if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(target)) {
        textLayer->setMaxWidth(static_cast<float>(newWidth));
        textLayer->setBoxHeight(static_cast<float>(newHeight));
       }
       target->setDirty(LayerDirtyFlag::Source);
       target->setDirty(LayerDirtyFlag::Transform);
      }
      publishDragMutation();
      lastCanvasMousePos_ = currentCanvasPos;
      return true;
     }
     bool invertible = false;
     const QTransform inv = dragStartGlobalTransform_.inverted(&invertible);
     if (invertible) {
      if (const auto textLayer = ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(layer_)) {
     textMargin = std::max(0.0f, textEffectMargin(*textLayer));
     if (textLayer->isBoxText()) {
      const int boxWidth = static_cast<int>(std::lround(std::max(1.0, targetBox.width() - textMargin * 2.0)));
      const int boxHeight = static_cast<int>(std::lround(std::max(1.0, targetBox.height() - textMargin * 2.0)));
      resizeBadgeLines_.push_back(QStringLiteral("box %1 x %2 px")
                                      .arg(QString::number(boxWidth))
                                      .arg(QString::number(boxHeight)));
     } else {
      resizeBadgeLines_.push_back(QStringLiteral("point text"));
     }
     QRectF targetLocalBox = adjustedResizeBox(
         localBounds, inv.map(snappedCanvasPos) - dragStartLocalMousePos_, activeHandle_);
     const double minWidth =
         handleAffectsWidth(activeHandle_) ? (textMargin * 2.0 + 1.0) : 1.0;
     const double minHeight =
         handleAffectsHeight(activeHandle_) ? (textMargin * 2.0 + 1.0) : 1.0;
     targetLocalBox =
         enforceResizeMinSize(targetLocalBox, activeHandle_, minWidth, minHeight);

     if (handleAffectsWidth(activeHandle_)) {
      textLayer->setMaxWidth(
          static_cast<float>(std::max(1.0, targetLocalBox.width() - textMargin * 2.0)));
     }
     if (handleAffectsHeight(activeHandle_)) {
      textLayer->setBoxHeight(
          static_cast<float>(std::max(1.0, targetLocalBox.height() - textMargin * 2.0)));
     }

     const QPointF startFixedLocal = fixedPointForHandle(localBounds, activeHandle_);
     const QPointF newFixedLocal = fixedPointForHandle(targetLocalBox, activeHandle_);
     const QPointF fixedWorld = dragStartGlobalTransform_.map(startFixedLocal);
     const QPointF newPos = fixedWorld - applyScaleRotateToVector(
         newFixedLocal - dragStartAnchor_, dragStartScaleX_, dragStartScaleY_,
         dragStartRotation_);

     for (const auto& target : targets) {
      if (!target) continue;
      auto& targetT3d = target->transform3D();
       const ArtifactCore::RationalTime targetTime =
           ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
       if (targetT3d.hasPositionKeyFrameAt(targetTime) || targetT3d.getPositionKeyFrameCount() > 0 || dragStartAutoKeyPosition_) {
        setAbsolutePosition(targetT3d, targetTime, static_cast<float>(newPos.x()),
                            static_cast<float>(newPos.y()));
       } else {
        targetT3d.removePositionKeyFrameAt(targetTime);
        targetT3d.setInitialPosition(targetTime, static_cast<float>(newPos.x()),
                                     static_cast<float>(newPos.y()));
       }
       syncAnimatedPositionProperties(target, targetTime,
                                      static_cast<float>(newPos.x()),
                                      static_cast<float>(newPos.y()));
       target->setDirty(LayerDirtyFlag::Source);
      target->setDirty(LayerDirtyFlag::Transform);
     }
     publishDragMutation();
    } else {
     const double baseW = std::max(1.0, startBox.width());
     const double baseH = std::max(1.0, startBox.height());
     const float newScaleX =
         handleAffectsWidth(activeHandle_)
             ? dragStartScaleX_ * static_cast<float>(targetBox.width() / baseW)
             : dragStartScaleX_;
     const float newScaleY =
         handleAffectsHeight(activeHandle_)
             ? dragStartScaleY_ * static_cast<float>(targetBox.height() / baseH)
             : dragStartScaleY_;
     const float localLeft = static_cast<float>(localBounds.left());
     const float localTop = static_cast<float>(localBounds.top());
     const float anchorX = dragStartAnchor_.x();
     const float anchorY = dragStartAnchor_.y();
     const float newPosX = static_cast<float>(targetBox.left()) - newScaleX * (localLeft - anchorX);
     const float newPosY = static_cast<float>(targetBox.top()) - newScaleY * (localTop - anchorY);

     for (const auto& target : targets) {
      if (!target) continue;
      auto& targetT3d = target->transform3D();
      const ArtifactCore::RationalTime targetTime =
          ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
      if (targetT3d.hasScaleKeyFrameAt(targetTime) || targetT3d.getScaleKeyFrameCount() > 0 || dragStartAutoKeyScale_) {
       targetT3d.setScale(targetTime, newScaleX, newScaleY);
       } else {
        targetT3d.removeScaleKeyFrameAt(targetTime);
        targetT3d.setInitialScale(targetTime, newScaleX, newScaleY);
       }
       syncAnimatedProperty(target, QStringLiteral("transform.scale.x"),
                            targetTime, newScaleX);
       syncAnimatedProperty(target, QStringLiteral("transform.scale.y"),
                            targetTime, newScaleY);
       if (targetT3d.hasPositionKeyFrameAt(targetTime) || targetT3d.getPositionKeyFrameCount() > 0 || dragStartAutoKeyPosition_) {
        setAbsolutePosition(targetT3d, targetTime, newPosX, newPosY);
       } else {
        targetT3d.removePositionKeyFrameAt(targetTime);
        targetT3d.setInitialPosition(targetTime, newPosX, newPosY);
       }
       syncAnimatedPositionProperties(target, targetTime, newPosX, newPosY);
       target->setDirty(LayerDirtyFlag::Transform);
     }
     publishDragMutation();
    }
   }
  }
 }

 lastCanvasMousePos_ = currentCanvasPos;
 return true;
}

void TransformGizmo::handleMouseRelease() {
 if (isDragging_ && layer_) {
  const ArtifactCore::RationalTime time =
      ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
  std::vector<MultiTransformEntry> undoEntries;
  const auto targets = !targetLayers_.empty() ? targetLayers_ : std::vector<ArtifactAbstractLayerPtr>{layer_};
  undoEntries.reserve(targets.size());
  bool anyChanged = false;
  for (std::size_t i = 0; i < targets.size(); ++i) {
   const auto &target = targets[i];
   if (!target) {
    continue;
   }
   const TransformSnapshot before = i < multiDragState_->before.size()
       ? multiDragState_->before[i]
       : captureTransformSnapshot(target, time);
   const ArtifactCore::RationalTime targetTime =
       ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
   const TransformSnapshot after =
       captureTransformSnapshot(target, targetTime);
   const bool changed = before.hasPositionKey != after.hasPositionKey ||
                        before.hasRotationKey != after.hasRotationKey ||
                        before.hasScaleKey != after.hasScaleKey ||
                        before.hasTextBoxState != after.hasTextBoxState ||
                        std::abs(before.positionX - after.positionX) > 0.0001f ||
                        std::abs(before.positionY - after.positionY) > 0.0001f ||
                        std::abs(before.rotation - after.rotation) > 0.0001f ||
                        std::abs(before.scaleX - after.scaleX) > 0.0001f ||
                        std::abs(before.scaleY - after.scaleY) > 0.0001f ||
                        std::abs(before.anchorX - after.anchorX) > 0.0001f ||
                        std::abs(before.anchorY - after.anchorY) > 0.0001f ||
                        std::abs(before.anchorZ - after.anchorZ) > 0.0001f ||
                        std::abs(before.textBoxWidth - after.textBoxWidth) > 0.0001f ||
                        std::abs(before.textBoxHeight - after.textBoxHeight) > 0.0001f;
   if (!changed) {
    continue;
   }
   anyChanged = true;
   undoEntries.push_back(MultiTransformEntry{target, before, after});
  }

   if (anyChanged) {
    // Deliver the final recorded state to observers before the undo entry is
    // handed over. Live drag notifications are throttled (~33ms), so the last
    // keyframe/value write may otherwise never reach the timeline, inspector,
    // or renderer listeners.
    for (const auto &entry : undoEntries) {
     const auto target = entry.layer.lock();
     if (!target) {
      continue;
     }
     target->setDirty(LayerDirtyFlag::Transform);
     target->changed();
     if (auto *composition = static_cast<ArtifactAbstractComposition *>(
             target->composition())) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
          LayerChangedEvent{composition->id().toString(),
                            target->id().toString(),
                            LayerChangedEvent::ChangeType::Modified});
     }
    }
   }

   if (anyChanged && !undoEntries.empty()) {
    auto *mgr = UndoManager::instance();
    if (mgr && !mgr->push(std::make_unique<MultiTransformUndoCommand>(
                              dragStartFrame_, std::move(undoEntries)))) {
     cancelInteraction();
    }
   }
 }
isDragging_ = false;
 lastDragMutationNotify_ = {};
activeHandle_ = HandleType::None;
dragAccumulatedRotationDelta_ = 0.0f;
  resizeBadgeVisible_ = false;
  resizeBadgeLines_.clear();
  resizeBadgeBox_ = QRectF();
  moveBadgeVisible_ = false;
  moveBadgeLines_.clear();
  moveBadgeBox_ = QRectF();
  activeSnapLines_.clear();
 activeSnapLabels_.clear();
}

bool TransformGizmo::cancelInteraction() {
 if (!isDragging_) {
  return false;
 }

 const auto targets = !targetLayers_.empty()
     ? targetLayers_
     : std::vector<ArtifactAbstractLayerPtr>{layer_};
 for (std::size_t i = 0; i < targets.size(); ++i) {
  const auto &target = targets[i];
  if (!target || i >= multiDragState_->before.size()) {
   continue;
  }
  const TransformSnapshot &before = multiDragState_->before[i];
  const ArtifactCore::RationalTime time =
      ArtifactCore::RationalTime(dragStartFrame_, multiDragState_->timeScale);
  auto &transform = target->transform3D();
  applyPositionSnapshot(transform, time, before);
  applyRotationSnapshot(transform, time, before);
  applyScaleSnapshot(transform, time, before);
  transform.setAnchor(time, before.anchorX, before.anchorY, before.anchorZ);
  if (before.hasTextBoxState) {
   if (const auto textLayer =
           ArtifactCore::dynamicPointerCast<ArtifactTextLayer>(target)) {
    textLayer->setMaxWidth(before.textBoxWidth);
    textLayer->setBoxHeight(before.textBoxHeight);
   }
   target->setDirty(LayerDirtyFlag::Source);
  }
  target->setDirty(LayerDirtyFlag::Transform);
  target->changed();
  if (auto *composition =
          static_cast<ArtifactAbstractComposition *>(target->composition())) {
   ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
       LayerChangedEvent{composition->id().toString(), target->id().toString(),
                         LayerChangedEvent::ChangeType::Modified});
  }
 }

 isDragging_ = false;
 activeHandle_ = HandleType::None;
 dragAccumulatedRotationDelta_ = 0.0f;
 lastDragMutationNotify_ = {};
 resizeBadgeVisible_ = false;
 resizeBadgeLines_.clear();
 resizeBadgeBox_ = QRectF();
 moveBadgeVisible_ = false;
 moveBadgeLines_.clear();
 moveBadgeBox_ = QRectF();
 activeSnapLines_.clear();
 activeSnapLabels_.clear();
 return true;
}

namespace {

QPointF arrangeParentSpaceDelta(const ArtifactAbstractLayerPtr& target,
                                const QPointF& canvasDelta)
{
 if (!target) {
  return canvasDelta;
 }
 if (const auto parent = target->parentLayer()) {
  bool invertible = false;
  const QTransform inverse = parent->getGlobalTransform().inverted(&invertible);
  if (invertible) {
   return inverse.map(canvasDelta) - inverse.map(QPointF(0.0, 0.0));
  }
 }
 return canvasDelta;
}

void arrangeSetPosition(const ArtifactAbstractLayerPtr& target,
                        const ArtifactCore::RationalTime& time,
                        float x, float y,
                        const TransformSnapshot& before)
{
 auto& t3d = target->transform3D();
 if (before.hasPositionKey || before.positionAnimated) {
  setAbsolutePosition(t3d, time, x, y);
 } else {
  t3d.removePositionKeyFrameAt(time);
  t3d.setInitialPosition(time, x, y);
 }
 syncAnimatedPositionProperties(target, time, x, y);
}

void arrangeSetScale(const ArtifactAbstractLayerPtr& target,
                     const ArtifactCore::RationalTime& time,
                     float x, float y,
                     const TransformSnapshot& before)
{
 auto& t3d = target->transform3D();
 if (before.hasScaleKey || before.scaleAnimated) {
  t3d.setScale(time, x, y);
 } else {
  t3d.removeScaleKeyFrameAt(time);
  t3d.setInitialScale(time, x, y);
 }
 syncAnimatedProperty(target, QStringLiteral("transform.scale.x"), time, x);
 syncAnimatedProperty(target, QStringLiteral("transform.scale.y"), time, y);
}

std::vector<ArtifactAbstractLayerPtr> arrangeTargetsOf(const TransformGizmo& self)
{
 const auto& stored = self.targetLayers();
 std::vector<ArtifactAbstractLayerPtr> out;
 out.reserve(stored.size());
 for (const auto& candidate : stored) {
  if (candidate && !candidate->isLocked() && !candidate->isSelectionLocked()) {
   out.push_back(candidate);
  }
 }
 return out;
}

bool arrangePushUndo(int64_t frame, std::vector<MultiTransformEntry> entries)
{
 if (entries.empty()) {
  return false;
 }
 auto* manager = UndoManager::instance();
 if (manager && !manager->push(std::make_unique<MultiTransformUndoCommand>(
                          frame, std::move(entries)))) {
  return false;
 }
 return true;
}

} // namespace

std::vector<ArtifactAbstractLayerPtr> TransformGizmo::fitTargetsToRect(
    const QRectF& canvasRect, ArrangeFitMode mode)
{
 std::vector<ArtifactAbstractLayerPtr> changed;
 if (canvasRect.width() <= 0.0 || canvasRect.height() <= 0.0) {
  return changed;
 }
 const auto targets = arrangeTargetsOf(*this);
 if (targets.empty()) {
  return changed;
 }
 const int64_t frame = currentTransformAuthoringFrame(layer_.get());
 std::vector<MultiTransformEntry> entries;
 entries.reserve(targets.size());
 for (const auto& target : targets) {
  const QRectF bounds = target->transformedBoundingBox();
  if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0) {
   continue;
  }
  auto& t3d = target->transform3D();
  const ArtifactCore::RationalTime time =
      transformKeyframeTimeAtFrame(target.get(), frame);
  const TransformSnapshot before = captureTransformSnapshot(target, time);
  const double kx = canvasRect.width() / bounds.width();
  const double ky = canvasRect.height() / bounds.height();
  if (!std::isfinite(kx) || !std::isfinite(ky) || kx <= 0.0 || ky <= 0.0) {
   continue;
  }
  double scaleKx = 1.0;
  double scaleKy = 1.0;
  switch (mode) {
   case ArrangeFitMode::Fit: scaleKx = scaleKy = std::min(kx, ky); break;
   case ArrangeFitMode::Fill: scaleKx = scaleKy = std::max(kx, ky); break;
   case ArrangeFitMode::Stretch: scaleKx = kx; scaleKy = ky; break;
   case ArrangeFitMode::Center: scaleKx = scaleKy = 1.0; break;
  }
  const float newScaleX = before.scaleX * static_cast<float>(scaleKx);
  const float newScaleY = before.scaleY * static_cast<float>(scaleKy);
  if (!std::isfinite(newScaleX) || !std::isfinite(newScaleY)) {
   continue;
  }
  const QPointF worldAnchor = target->getGlobalTransform().map(
      QPointF(t3d.anchorX(), t3d.anchorY()));
  const QPointF newCenter(
      worldAnchor.x() + (bounds.center().x() - worldAnchor.x()) * scaleKx,
      worldAnchor.y() + (bounds.center().y() - worldAnchor.y()) * scaleKy);
  const QPointF parentDelta =
      arrangeParentSpaceDelta(target, newCenter - bounds.center());
  const float newPosX = before.positionX + static_cast<float>(parentDelta.x());
  const float newPosY = before.positionY + static_cast<float>(parentDelta.y());
  arrangeSetScale(target, time, newScaleX, newScaleY, before);
  arrangeSetPosition(target, time, newPosX, newPosY, before);
  target->setDirty(LayerDirtyFlag::Transform);
  const TransformSnapshot after = captureTransformSnapshot(target, time);
  const bool moved =
      std::abs(before.positionX - after.positionX) > 0.0001f ||
      std::abs(before.positionY - after.positionY) > 0.0001f ||
      std::abs(before.scaleX - after.scaleX) > 0.0001f ||
      std::abs(before.scaleY - after.scaleY) > 0.0001f;
  if (!moved) {
   continue;
  }
  entries.push_back(MultiTransformEntry{target, before, after});
  changed.push_back(target);
 }
 if (!arrangePushUndo(frame, std::move(entries))) {
  changed.clear();
 }
 return changed;
}

std::vector<ArtifactAbstractLayerPtr> TransformGizmo::alignTargets(
    ArrangeAlignMode mode, const QRectF& referenceRect)
{
 std::vector<ArtifactAbstractLayerPtr> changed;
 if (!referenceRect.isValid()) {
  return changed;
 }
 const auto targets = arrangeTargetsOf(*this);
 if (targets.empty()) {
  return changed;
 }
 const int64_t frame = currentTransformAuthoringFrame(layer_.get());
 std::vector<MultiTransformEntry> entries;
 entries.reserve(targets.size());
 for (const auto& target : targets) {
  const QRectF bounds = target->transformedBoundingBox();
  if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0) {
   continue;
  }
  double dx = 0.0;
  double dy = 0.0;
  switch (mode) {
   case ArrangeAlignMode::Left: dx = referenceRect.left() - bounds.left(); break;
   case ArrangeAlignMode::CenterH:
    dx = referenceRect.center().x() - bounds.center().x();
    break;
   case ArrangeAlignMode::Right:
    dx = referenceRect.right() - bounds.right();
    break;
   case ArrangeAlignMode::Top: dy = referenceRect.top() - bounds.top(); break;
   case ArrangeAlignMode::CenterV:
    dy = referenceRect.center().y() - bounds.center().y();
    break;
   case ArrangeAlignMode::Bottom:
    dy = referenceRect.bottom() - bounds.bottom();
    break;
  }
  if (std::abs(dx) < 0.0001 && std::abs(dy) < 0.0001) {
   continue;
  }
  const ArtifactCore::RationalTime time =
      transformKeyframeTimeAtFrame(target.get(), frame);
  const TransformSnapshot before = captureTransformSnapshot(target, time);
  const QPointF parentDelta = arrangeParentSpaceDelta(target, QPointF(dx, dy));
  arrangeSetPosition(target, time,
                     before.positionX + static_cast<float>(parentDelta.x()),
                     before.positionY + static_cast<float>(parentDelta.y()),
                     before);
  target->setDirty(LayerDirtyFlag::Transform);
  const TransformSnapshot after = captureTransformSnapshot(target, time);
  const bool moved =
      std::abs(before.positionX - after.positionX) > 0.0001f ||
      std::abs(before.positionY - after.positionY) > 0.0001f;
  if (!moved) {
   continue;
  }
  entries.push_back(MultiTransformEntry{target, before, after});
  changed.push_back(target);
 }
 if (!arrangePushUndo(frame, std::move(entries))) {
  changed.clear();
 }
 return changed;
}

std::vector<ArtifactAbstractLayerPtr> TransformGizmo::distributeTargets(
    ArrangeDistributeAxis axis)
{
 std::vector<ArtifactAbstractLayerPtr> changed;
 struct Item {
  ArtifactAbstractLayerPtr target;
  QRectF bounds;
 };
 std::vector<Item> items;
 for (const auto& target : arrangeTargetsOf(*this)) {
  const QRectF bounds = target->transformedBoundingBox();
  if (!bounds.isValid() || bounds.width() <= 0.0 || bounds.height() <= 0.0) {
   continue;
  }
  items.push_back({target, bounds});
 }
 if (items.size() < 3) {
  return changed;
 }
 const bool horizontal = axis == ArrangeDistributeAxis::Horizontal;
 std::sort(items.begin(), items.end(), [horizontal](const Item& a, const Item& b) {
  return horizontal ? a.bounds.center().x() < b.bounds.center().x()
                    : a.bounds.center().y() < b.bounds.center().y();
 });
 const auto edgeMin = [horizontal](const QRectF& rect) {
  return horizontal ? rect.left() : rect.top();
 };
 const auto edgeMax = [horizontal](const QRectF& rect) {
  return horizontal ? rect.right() : rect.bottom();
 };
 const auto edgeSize = [horizontal](const QRectF& rect) {
  return horizontal ? rect.width() : rect.height();
 };
 double span = edgeMax(items.back().bounds) - edgeMin(items.front().bounds);
 double total = 0.0;
 for (const auto& item : items) {
  total += edgeSize(item.bounds);
 }
 double gap = (items.size() > 1) ? (span - total) / (items.size() - 1) : 0.0;
 if (!std::isfinite(gap)) {
  return changed;
 }
 if (gap < 0.0) {
  gap = 0.0;
 }
 const int64_t frame = currentTransformAuthoringFrame(layer_.get());
 std::vector<MultiTransformEntry> entries;
 entries.reserve(items.size());
 double cursor = edgeMin(items.front().bounds);
 for (const auto& item : items) {
  const double wanted = cursor - edgeMin(item.bounds);
  cursor += edgeSize(item.bounds) + gap;
  if (std::abs(wanted) < 0.0001) {
   continue;
  }
  const QPointF canvasDelta = horizontal ? QPointF(wanted, 0.0) : QPointF(0.0, wanted);
  const ArtifactCore::RationalTime time =
      transformKeyframeTimeAtFrame(item.target.get(), frame);
  const TransformSnapshot before = captureTransformSnapshot(item.target, time);
  const QPointF parentDelta = arrangeParentSpaceDelta(item.target, canvasDelta);
  arrangeSetPosition(item.target, time,
                     before.positionX + static_cast<float>(parentDelta.x()),
                     before.positionY + static_cast<float>(parentDelta.y()),
                     before);
  item.target->setDirty(LayerDirtyFlag::Transform);
  const TransformSnapshot after = captureTransformSnapshot(item.target, time);
  const bool moved =
      std::abs(before.positionX - after.positionX) > 0.0001f ||
      std::abs(before.positionY - after.positionY) > 0.0001f;
  if (!moved) {
   continue;
  }
  entries.push_back(MultiTransformEntry{item.target, before, after});
  changed.push_back(item.target);
 }
 if (!arrangePushUndo(frame, std::move(entries))) {
  changed.clear();
 }
 return changed;
}

}
