module;
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <typeindex>
#include <utility>
#include <vector>
#include <QDebug>
#include <QImage>
#include <QPointF>
#include <QSet>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QMetaObject>
#include <QPointer>
#include <QThread>
#include <QVector>
#include <QVector3D>
#include <QVector4D>
#include <QString>
#include <QStringList>
#include <QStringList>
#include <wobjectcpp.h>
#include <wobjectimpl.h>

// JSON and QVariant used in serialization
#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QVariant>
#include <DiligentCore/Common/interface/BasicMath.hpp>
#include <limits>

module Artifact.Layer.Abstract;

import :Impl;
import Memory.SharedPtr;
import Utils.Optional;
import Layer.State;
import Animation.Transform2D;
import Animation.Dynamics;
import Frame.Position;
import Time.Rational;
import Frame.Rate;
import Artifact.Render.IRenderer;
import Animation.Value;
import Transform.Hlper;

import Time.TimeRemap;

import Artifact.Layer.Settings;
import Artifact.Layer.Physics;
import Artifact.Layer.Component.System;
import Artifact.Layer.Modifier;
import Artifact.Layer.Matte;
import Artifact.Layer.MaskMatteState;
import Artifact.Layer.Serialization;
import Artifact.Layer.ThumbnailSupport;
import Color.Bridge;
import Color.Float;
import Geometry.Fracture;
import Physics.Fluid;
import Physics.SoftBody;
import Physics2D;
import Layer.Matte;
import Artifact.Composition.Abstract;
import Artifact.Effect.Abstract;
import Artifact.Render.ROI;
import Artifact.Effect.ImplBase;
import Artifact.Mask.LayerMask;
import Artifact.Mask.Path;
import Container.NamedVector;
import Image.ImageF32x4_RGBA;
import Image.ImageF32x4RGBAWithCache;
import Graphics.ParticleData;
import Property.Abstract;
import Property.Group;
import Property.SerializationBridge;
import Script.Expression.Evaluator;
import Audio.Modulation.Router;
import Event.Bus;
import Artifact.Layer.RuntimeSupport;
import Artifact.Layer.RuntimeRenderSupport;
import Artifact.Layer.FluidRuntimeState;
import Artifact.Layer.Abstract.Utilities;
import Artifact.Layer.PhysicsBridge;

namespace Artifact {
using namespace ArtifactCore;
using LayerAbstractUtilities::finiteClampedValue;
using namespace LayerAbstractUtilities;
namespace LayerPhysics = LayerPhysicsBridge;

namespace {
QString collisionCategoryOptionsTooltip(
    const ArtifactAbstractLayer* owner) {
  QString firstLayerNames[16];
  int layerCounts[16]{};
  const auto* composition = owner
      ? static_cast<const ArtifactAbstractComposition*>(owner->composition())
      : nullptr;
  if (composition) {
    for (const auto& layer : composition->allLayerRef()) {
      if (!layer || layer->is3D()) continue;
      const auto enabled = layer->getProperty(
          QStringLiteral("component.collision.enabled"));
      if (!enabled || !enabled->getValue().toBool()) continue;
      const auto categoryProperty = layer->getProperty(
          QStringLiteral("component.collision.collisionLayer"));
      const int category = std::clamp(
          categoryProperty ? categoryProperty->getValue().toInt() : 0,
          0, 15);
      const int count = ++layerCounts[category];
      if (count == 1) {
        firstLayerNames[category] = layer->layerName().trimmed().replace(
            QLatin1Char(','), QLatin1Char(' '));
      } else {
        firstLayerNames[category].clear();
      }
    }
  }

  QStringList options;
  options.reserve(16);
  for (int category = 0; category < 16; ++category) {
    QString label = QStringLiteral("Category %1").arg(category);
    if (layerCounts[category] == 1 &&
        !firstLayerNames[category].isEmpty()) {
      label = QStringLiteral("%1 (Category %2)")
          .arg(firstLayerNames[category]).arg(category);
    } else if (layerCounts[category] > 1) {
      label = QStringLiteral("Category %1 (%2 layers)")
          .arg(category).arg(layerCounts[category]);
    }
    options.append(QStringLiteral("%1=%2").arg(category).arg(label));
  }
  return options.join(QLatin1Char(','));
}
}  // namespace

bool isTimelineHiddenLayerPropertyGroup(const QString& groupName) {
  return LayerAbstractUtilities::computeTimelineHiddenLayerPropertyGroup(
      groupName);
}

bool isTimelineExpandedByDefaultLayerPropertyGroup(
    const QString& groupName) {
  return LayerAbstractUtilities::computeTimelineExpandedByDefaultLayerPropertyGroup(
      groupName);
}

bool isInspectorHiddenLayerPropertyGroup(const QString& groupName) {
  const QString normalized = groupName.trimmed();
  const bool isComponentSettingsGroup =
      normalized.compare(QStringLiteral("Components"), Qt::CaseInsensitive) == 0 ||
      normalized.compare(QStringLiteral("Collision"), Qt::CaseInsensitive) == 0 ||
      normalized.compare(QStringLiteral("Layout"), Qt::CaseInsensitive) == 0 ||
      normalized.compare(QStringLiteral("Cloner"), Qt::CaseInsensitive) == 0 ||
      normalized.compare(QStringLiteral("Crowd"), Qt::CaseInsensitive) == 0 ||
      normalized.compare(QStringLiteral("Particle Emitter"), Qt::CaseInsensitive) == 0 ||
      normalized.compare(QStringLiteral("Fluid"), Qt::CaseInsensitive) == 0;
  return isComponentSettingsGroup ||
         LayerAbstractUtilities::computeInspectorHiddenLayerPropertyGroup(
             normalized);
}

bool isInspectorExpandedByDefaultLayerPropertyGroup(
    const QString& groupName) {
  return LayerAbstractUtilities::computeInspectorExpandedByDefaultLayerPropertyGroup(
      groupName);
}

bool isClonerLayerPropertyGroup(const QString& groupName) {
  return LayerAbstractUtilities::computeClonerLayerPropertyGroup(groupName);
}

bool isSourceReframeLayerPropertyGroup(const QString& groupName) {
  return LayerAbstractUtilities::computeSourceReframeLayerPropertyGroup(
      groupName);
}

bool isTimelineTextAnimatorLayerPropertyGroup(
    const ArtifactCore::PropertyGroup& group) {
  const auto properties = group.allProperties();
  if (properties.empty()) return false;
  for (const auto& property : properties) {
    if (!property) return false;
    const QStringList pathParts = property->getName().split(QLatin1Char('.'));
    if (pathParts.size() < 4 || pathParts[0] != QStringLiteral("text") ||
        pathParts[1] != QStringLiteral("animators")) {
      return false;
    }
    bool indexIsNumeric = false;
    pathParts[2].toUInt(&indexIsNumeric);
    if (!indexIsNumeric) return false;
  }
  return true;
}

void notifyLayerMutation(ArtifactAbstractLayer* layer, LayerDirtyFlag flag,
                         LayerDirtyReason reason);
QVariant evaluateAnimatedPropertyValue(
    const ArtifactCore::AbstractProperty& property,
    const ArtifactCore::RationalTime& time);
float applyAutomationClipOverlay(const ArtifactAbstractLayer* layer,
                                 const QString& targetPath, float baseValue,
                                 double parentSeconds, double freeSeconds);
void applyCompositionTransformFields(const ArtifactAbstractLayer* layer,
                                     double& positionX, double& positionY,
                                     double& scaleX, double& scaleY);
double effectiveLayerFrameRate(const ArtifactAbstractLayer* layer);
int64_t currentTimelineFrame(const ArtifactAbstractLayer* layer);
RationalTime currentTimelineTime(const ArtifactAbstractLayer* layer);
RationalTime timelineTimeForFramePosition(const ArtifactAbstractLayer* layer,
                                          const FramePosition& position);
bool configureLiquidContainerPolygon(
    const ArtifactAbstractLayer* layer, ArtifactCore::LiquidSolver2D& liquid,
    int requestedOpeningEdge = -1,
    NamedVector<QPointF>* configuredPoints = nullptr,
    std::size_t* configuredOpeningEdge = nullptr);
QRectF layerCollisionLocalBounds(const ArtifactAbstractLayer* layer);
bool resolveLiquidPointAgainstCollisionLayer(
    const ArtifactAbstractLayer* layer, int64_t frameNumber,
    float particleRadius, float previousWorldX, float previousWorldY,
    float& worldX, float& worldY, float& worldVx, float& worldVy,
    float& collisionImpact);
QJsonObject serializeLayerModulationRouter(
    const Audio::Modulation::ModulationRouter& router);
void restoreLayerModulationRouter(
    const QJsonObject& object, Audio::Modulation::ModulationRouter& router);
QJsonObject serializeLayerTransform(
    const ArtifactCore::AnimatableTransform3D& transform);
void restoreLayerTransform(const QJsonObject& object,
                           ArtifactCore::AnimatableTransform3D& transform,
                           double frameRate);

std::vector<ArtifactCore::PropertyGroup>
ArtifactAbstractLayer::getLayerPropertyGroups() const {
  using namespace ArtifactCore;
  PropertyGroup layerGroup(QStringLiteral("Layer"));

  auto makeProp = [this](const QString &name, PropertyType type,
                         const QVariant &value, int priority = 0) {
    return persistentLayerProperty(name, type, value, priority);
  };

  layerGroup.addProperty(makeProp(QStringLiteral("layer.name"),
                                  PropertyType::String, layerName(), -200));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.visible"),
                                  PropertyType::Boolean, isVisible(), -190));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.locked"),
                                  PropertyType::Boolean, isLocked(), -180));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.selectionLocked"),
                                  PropertyType::Boolean, isSelectionLocked(), -179));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.transformLocked"),
                                  PropertyType::Boolean, isTransformLocked(), -178));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.timingLocked"),
                                  PropertyType::Boolean, isTimingLocked(), -177));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.guide"),
                                  PropertyType::Boolean, isGuide(), -170));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.solo"),
                                  PropertyType::Boolean, isSolo(), -160));
  auto cachePolicyProp = makeProp(QStringLiteral("layer.cachePolicy"),
                                  PropertyType::Integer,
                                  static_cast<int>(layerCachePolicy()),
                                  -159);
  cachePolicyProp->setDisplayLabel(QStringLiteral("Cache Policy"));
  layerGroup.addProperty(cachePolicyProp);
  layerGroup.addProperty(makeProp(QStringLiteral("layer.shy"),
                                  PropertyType::Boolean, isShy(), -150));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.labelColorIndex"),
                                  PropertyType::Integer, labelColorIndex(),
                                  -145));
  layerGroup.addProperty(makeProp(QStringLiteral("layer.is3D"),
                                  PropertyType::Boolean, is3D(), -144));
  auto twoPointFiveDEnabled = makeProp(QStringLiteral("layer.2_5d.enabled"),
      PropertyType::Boolean, impl_->twoPointFiveDEnabled_, -143);
  twoPointFiveDEnabled->setDisplayLabel(QStringLiteral("2.5D Lens"));
  twoPointFiveDEnabled->setTooltip(QStringLiteral("Uses a local 2D-stack lens; it does not use the composition 3D camera."));
  twoPointFiveDEnabled->setInlineHelp(QStringLiteral("Fake 3D; ignores the comp camera."));
  twoPointFiveDEnabled->setWhatsThis(QStringLiteral("Renders this layer with a local 2.5D lens for a pseudo-3D look.\nIt does NOT use the composition 3D camera or scene lights.\nFor real 3D, use a 3D layer type instead."));
  layerGroup.addProperty(twoPointFiveDEnabled);
  auto twoPointFiveDDepth = makeProp(QStringLiteral("layer.2_5d.depth"),
      PropertyType::Float, impl_->twoPointFiveDDepth_, -142);
  twoPointFiveDDepth->setDisplayLabel(QStringLiteral("2.5D Depth"));
  twoPointFiveDDepth->setSoftRange(-1000.0, 1000.0);
  layerGroup.addProperty(twoPointFiveDDepth);
  auto twoPointFiveDCameraDistance = makeProp(QStringLiteral("layer.2_5d.cameraDistance"),
      PropertyType::Float, impl_->twoPointFiveDCameraDistance_, -141);
  twoPointFiveDCameraDistance->setDisplayLabel(QStringLiteral("2.5D Camera Distance"));
  twoPointFiveDCameraDistance->setHardRange(1.0, 1000000.0);
  twoPointFiveDCameraDistance->setSoftRange(100.0, 5000.0);
  layerGroup.addProperty(twoPointFiveDCameraDistance);
  layerGroup.addProperty(makeProp(QStringLiteral("layer.2_5d.depthOfFieldEnabled"),
      PropertyType::Boolean, impl_->twoPointFiveDDepthOfFieldEnabled_, -140));
  auto twoPointFiveDFocusDepth = makeProp(QStringLiteral("layer.2_5d.focusDepth"),
      PropertyType::Float, impl_->twoPointFiveDFocusDepth_, -139);
  twoPointFiveDFocusDepth->setDisplayLabel(QStringLiteral("2.5D Focus Depth"));
  twoPointFiveDFocusDepth->setSoftRange(-1000.0, 1000.0);
  layerGroup.addProperty(twoPointFiveDFocusDepth);
  auto twoPointFiveDFocusRange = makeProp(QStringLiteral("layer.2_5d.focusRange"),
      PropertyType::Float, impl_->twoPointFiveDFocusRange_, -138);
  twoPointFiveDFocusRange->setDisplayLabel(QStringLiteral("2.5D Focus Range"));
  twoPointFiveDFocusRange->setHardRange(1.0, 1000000.0);
  layerGroup.addProperty(twoPointFiveDFocusRange);
  auto twoPointFiveDMaxBlur = makeProp(QStringLiteral("layer.2_5d.maxBlur"),
      PropertyType::Float, impl_->twoPointFiveDMaxBlur_, -137);
  twoPointFiveDMaxBlur->setDisplayLabel(QStringLiteral("2.5D Max Blur"));
  twoPointFiveDMaxBlur->setHardRange(0.0, 64.0);
  layerGroup.addProperty(twoPointFiveDMaxBlur);
  auto twoPointFiveDMotionBlur = makeProp(QStringLiteral("layer.2_5d.motionBlurEnabled"),
      PropertyType::Boolean, impl_->twoPointFiveDMotionBlurEnabled_, -136);
  twoPointFiveDMotionBlur->setDisplayLabel(QStringLiteral("Motion Blur"));
  twoPointFiveDMotionBlur->setTooltip(QStringLiteral("Sample this layer across the shutter interval (works with or without 2.5D)."));
  layerGroup.addProperty(twoPointFiveDMotionBlur);
  auto twoPointFiveDShutter = makeProp(QStringLiteral("layer.2_5d.motionBlurShutterAngle"),
      PropertyType::Float, impl_->twoPointFiveDMotionBlurShutterAngle_, -135);
  twoPointFiveDShutter->setDisplayLabel(QStringLiteral("Motion Blur Shutter"));
  twoPointFiveDShutter->setHardRange(0.0, 720.0);
  layerGroup.addProperty(twoPointFiveDShutter);
   auto twoPointFiveDSamples = makeProp(QStringLiteral("layer.2_5d.motionBlurSamples"),
       PropertyType::Integer, impl_->twoPointFiveDMotionBlurSamples_, -134);
   twoPointFiveDSamples->setDisplayLabel(QStringLiteral("Motion Blur Samples"));
   twoPointFiveDSamples->setHardRange(2.0, 8.0);
   layerGroup.addProperty(twoPointFiveDSamples);

   auto projectionEnabled = makeProp(QStringLiteral("projection.enabled"),
       PropertyType::Boolean, impl_->projectionEnabled_, -146);
   projectionEnabled->setDisplayLabel(QStringLiteral("Project3D"));
   projectionEnabled->setTooltip(QStringLiteral("Projects a source layer's 3D camera view onto this 3D card."));
   projectionEnabled->setInlineHelp(QStringLiteral("Render a source layer through its own camera onto this card."));
   layerGroup.addProperty(projectionEnabled);
   auto projectionSource = makeProp(QStringLiteral("projection.sourceLayerId"),
       PropertyType::String, impl_->projectionSourceLayerId_, -145);
   projectionSource->setDisplayLabel(QStringLiteral("Projector Source"));
   projectionSource->setTooltip(QStringLiteral("Layer whose 3D camera output is projected onto this card."));
   layerGroup.addProperty(projectionSource);

   auto opacityProp =
       makeProp(QStringLiteral("layer.opacity"), PropertyType::Float,
                static_cast<double>(opacity()), -140);
  opacityProp->setDisplayLabel(QStringLiteral("Opacity"));
  opacityProp->setHardRange(0.0, 1.0);
  opacityProp->setSoftRange(0.0, 1.0);
  opacityProp->setStep(0.01);
  opacityProp->setAnimatable(true);
  // Opacity は Transform グループに所属させる（下記 transformGroup へ追加）。
  // タイムライン左ペインは Transform グループのみを表示するため、
  // Layer グループのままだと Opacity キーが左ペインに露出しない。

  // トランスフォームのプロパティグループ（優先度を高く設定）
  PropertyGroup transformGroup(QStringLiteral("Transform"));
  const auto &t3 = transform3D();
  const auto sz = sourceSize();
  QSize compositionSize(1920, 1080);
  if (const auto *composition =
          dynamic_cast<const ArtifactAbstractComposition *>(
              compositionObject())) {
    const QSize candidate = composition->settings().compositionSize();
    if (candidate.width() > 0 && candidate.height() > 0) {
      compositionSize = candidate;
    }
  }
  const int sourceWidth = std::max(1, sz.width);
  const int sourceHeight = std::max(1, sz.height);
  const double positionRangeX =
      static_cast<double>(std::max(compositionSize.width() * 2, 4096));
  const double positionRangeY =
      static_cast<double>(std::max(compositionSize.height() * 2, 4096));
  const double anchorRangeX =
      static_cast<double>(std::max(sourceWidth * 2, 2048));
  const double anchorRangeY =
      static_cast<double>(std::max(sourceHeight * 2, 2048));

  PropertyGroup initialGroup(QStringLiteral("Initial"));
  auto sourceWidthProp =
      makeProp(QStringLiteral("source.width"), PropertyType::Integer,
               sz.width, -500);
  sourceWidthProp->setDisplayLabel(QStringLiteral("Initial Width"));
  sourceWidthProp->setUnit(QStringLiteral("px"));
  sourceWidthProp->setTooltip(
      QStringLiteral("Base layer width. This value is not keyframeable."));
  sourceWidthProp->setHardRange(1.0, 16384.0);
  sourceWidthProp->setSoftRange(1.0, 4096.0);
  initialGroup.addProperty(sourceWidthProp);

  auto sourceHeightProp =
      makeProp(QStringLiteral("source.height"), PropertyType::Integer,
               sz.height, -499);
  sourceHeightProp->setDisplayLabel(QStringLiteral("Initial Height"));
  sourceHeightProp->setUnit(QStringLiteral("px"));
  sourceHeightProp->setTooltip(
      QStringLiteral("Base layer height. This value is not keyframeable."));
  sourceHeightProp->setHardRange(1.0, 16384.0);
  sourceHeightProp->setSoftRange(1.0, 4096.0);
  initialGroup.addProperty(sourceHeightProp);

  auto initialRotationProp =
      makeProp(QStringLiteral("transform.initialRotation"),
               PropertyType::Float, t3.initialRotation(), -498);
  initialRotationProp->setDisplayLabel(QStringLiteral("Initial Angle"));
  initialRotationProp->setUnit(QStringLiteral("deg"));
  initialRotationProp->setTooltip(
      QStringLiteral("Base layer angle. This value is not keyframeable."));
  initialRotationProp->setSoftRange(-180.0, 180.0);
  initialGroup.addProperty(initialRotationProp);

  auto posXProp = makeProp(QStringLiteral("transform.position.x"),
                           PropertyType::Float, t3.positionX(), -300);
  posXProp->setDisplayLabel(QStringLiteral("Position X"));
  posXProp->setUnit(QStringLiteral("px"));
  posXProp->setStep(1.0);
  posXProp->setSoftRange(-positionRangeX, positionRangeX);
  posXProp->setAnimatable(true);
  transformGroup.addProperty(posXProp);

  auto posYProp = makeProp(QStringLiteral("transform.position.y"),
                           PropertyType::Float, t3.positionY(), -299);
  posYProp->setDisplayLabel(QStringLiteral("Position Y"));
  posYProp->setUnit(QStringLiteral("px"));
  posYProp->setStep(1.0);
  posYProp->setSoftRange(-positionRangeY, positionRangeY);
  posYProp->setAnimatable(true);
  transformGroup.addProperty(posYProp);

  auto scaleXProp = makeProp(QStringLiteral("transform.scale.x"),
                             PropertyType::Float, t3.scaleX(), -298);
  scaleXProp->setDisplayLabel(QStringLiteral("Scale X"));
  scaleXProp->setAnimatable(true);
  scaleXProp->setStep(0.01);
  scaleXProp->setSoftRange(0.0, 2.0);  // Soft range for typical use (0-200%)
  transformGroup.addProperty(scaleXProp);

  auto scaleYProp = makeProp(QStringLiteral("transform.scale.y"),
                             PropertyType::Float, t3.scaleY(), -297);
  scaleYProp->setDisplayLabel(QStringLiteral("Scale Y"));
  scaleYProp->setAnimatable(true);
  scaleYProp->setStep(0.01);
  scaleYProp->setSoftRange(0.0, 2.0);  // Soft range for typical use (0-200%)
  transformGroup.addProperty(scaleYProp);

  auto rotationProp = makeProp(QStringLiteral("transform.rotation"),
                               PropertyType::Float, t3.rotation(), -296);
  rotationProp->setDisplayLabel(is3D() ? QStringLiteral("Rotation Z")
                                       : QStringLiteral("Rotation"));
  rotationProp->setUnit(QStringLiteral("deg"));
  rotationProp->setStep(1.0);
  rotationProp->setSoftRange(-180.0, 180.0);
  rotationProp->setAnimatable(true);
  transformGroup.addProperty(rotationProp);

  if (is3D()) {
    append3DTransformProperties(transformGroup, t3, positionRangeX,
                                anchorRangeX);
  }

  auto autoOrientProp =
      makeProp(QStringLiteral("transform.autoOrient"), PropertyType::Integer,
               static_cast<int>(t3.autoOrientMode()), -295);
  autoOrientProp->setDisplayLabel(QStringLiteral("Auto-Orient"));
  autoOrientProp->setTooltip(QStringLiteral(
      "Off: keep the current rotation.\n"
      "Along Path: rotate the layer to follow the motion path tangent.\n"
      "Along Path at Frame Start: use the tangent at the start of the current segment."));
  autoOrientProp->setInlineHelp(QStringLiteral("Auto-rotate along the motion path."));
  autoOrientProp->setWhatsThis(QStringLiteral("Rotates the layer automatically from its motion path.\nOff keeps keyframed rotation; Along Path follows the tangent.\nUseful for vehicles, arrows and characters walking a path."));
  transformGroup.addProperty(autoOrientProp);

  auto anchorXProp = makeProp(QStringLiteral("transform.anchor.x"),
                              PropertyType::Float, t3.anchorX(), -295);
  anchorXProp->setDisplayLabel(QStringLiteral("Anchor X"));
  anchorXProp->setUnit(QStringLiteral("px"));
  anchorXProp->setStep(1.0);
  anchorXProp->setSoftRange(-anchorRangeX, anchorRangeX);
  anchorXProp->setAnimatable(true);
  transformGroup.addProperty(anchorXProp);

  auto anchorYProp = makeProp(QStringLiteral("transform.anchor.y"),
                              PropertyType::Float, t3.anchorY(), -294);
  anchorYProp->setDisplayLabel(QStringLiteral("Anchor Y"));
  anchorYProp->setUnit(QStringLiteral("px"));
  anchorYProp->setStep(1.0);
  anchorYProp->setSoftRange(-anchorRangeY, anchorRangeY);
  anchorYProp->setAnimatable(true);
  transformGroup.addProperty(anchorYProp);
  transformGroup.addProperty(opacityProp);

  auto inPointProp =
      makeProp(QStringLiteral("time.inPoint"), PropertyType::Integer,
               static_cast<qint64>(inPoint().framePosition()), -90);
  inPointProp->setUnit(QStringLiteral("frames"));
  inPointProp->setTooltip(QStringLiteral("Layer in-point on timeline"));
  inPointProp->setWhatsThis(QStringLiteral("First timeline frame where the layer is visible.\nDrag the clip head in the Timeline right pane to change it.\nCompare Start Time, which shifts the source content instead."));
  layerGroup.addProperty(inPointProp);

  auto outPointProp =
      makeProp(QStringLiteral("time.outPoint"), PropertyType::Integer,
               static_cast<qint64>(outPoint().framePosition()), -80);
  outPointProp->setUnit(QStringLiteral("frames"));
  outPointProp->setTooltip(QStringLiteral("Layer out-point on timeline"));
  outPointProp->setWhatsThis(QStringLiteral("First timeline frame where the layer is already gone (exclusive end).\nDrag the clip tail in the Timeline right pane to change it."));
  layerGroup.addProperty(outPointProp);

  auto startTimeProp =
      makeProp(QStringLiteral("time.startTime"), PropertyType::Integer,
               static_cast<qint64>(startTime().framePosition()), -70);
  startTimeProp->setUnit(QStringLiteral("frames"));
  startTimeProp->setTooltip(
      QStringLiteral("Layer start offset in source time"));
  startTimeProp->setInlineHelp(QStringLiteral("Shifts source content, not visibility."));
  startTimeProp->setWhatsThis(QStringLiteral("Offsets the source content against the timeline.\nIn/Out points decide WHEN the layer shows; Start Time decides WHAT part of the source shows."));
  layerGroup.addProperty(startTimeProp);

  // 物理演算プロパティグループ
  PropertyGroup physicsGroup(QStringLiteral("Physics"));

  auto physicsEnabledProp =
      makeProp(QStringLiteral("physics.enabled"), PropertyType::Boolean,
               impl_->physicsComponent_.settings().enabled, -100);
  physicsGroup.addProperty(physicsEnabledProp);

  auto cloth3DEnabledProp =
      makeProp(QStringLiteral("physics.cloth3D.enabled"), PropertyType::Boolean,
               impl_->cloth3DPhysicsEnabled_, -99);
  cloth3DEnabledProp->setDisplayLabel(QStringLiteral("Cloth 3D Grid"));
  cloth3DEnabledProp->setTooltip(
      QStringLiteral("Simulate this layer as a 3D cloth grid (base slice)."));
  physicsGroup.addProperty(cloth3DEnabledProp);

  auto materialEnabledProp =
      makeProp(QStringLiteral("physics.material.enabled"), PropertyType::Boolean,
               impl_->materialPhysicsEnabled_, -98);
  materialEnabledProp->setDisplayLabel(QStringLiteral("Material Simulation"));
  materialEnabledProp->setTooltip(
      QStringLiteral("Use the continuum material solver for flesh, foam, rubber, or wood."));
  physicsGroup.addProperty(materialEnabledProp);

  auto materialPresetProp =
      makeProp(QStringLiteral("physics.material.preset"), PropertyType::Integer,
               impl_->materialPhysicsPreset_, -97);
  materialPresetProp->setDisplayLabel(QStringLiteral("Material Preset"));
  materialPresetProp->setTooltip(
      QStringLiteral("0=Flesh, 1=Foam, 2=Hard Rubber, 3=Wood."));
  materialPresetProp->setHardRange(0.0, 3.0);
  materialPresetProp->setSoftRange(0.0, 3.0);
  physicsGroup.addProperty(materialPresetProp);

  auto stiffnessProp =
      makeProp(QStringLiteral("physics.stiffness"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().stiffness), -99);
  stiffnessProp->setHardRange(0.0, 1000.0);
  stiffnessProp->setSoftRange(0.0, 500.0);
  stiffnessProp->setStep(1.0);
  physicsGroup.addProperty(stiffnessProp);

  auto dampingProp =
      makeProp(QStringLiteral("physics.damping"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().damping), -98);
  dampingProp->setHardRange(0.0, 100.0);
  dampingProp->setSoftRange(0.0, 50.0);
  dampingProp->setStep(0.1);
  physicsGroup.addProperty(dampingProp);

  auto followThroughProp =
      makeProp(QStringLiteral("physics.followThroughGain"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().followThroughGain), -97);
  followThroughProp->setHardRange(0.0, 2.0);
  followThroughProp->setSoftRange(0.0, 1.0);
  followThroughProp->setStep(0.01);
  physicsGroup.addProperty(followThroughProp);

  auto fallProfileProp =
      makeProp(QStringLiteral("physics.fallProfile"), PropertyType::Integer,
               impl_->physicsComponent_.settings().fallProfile, -96);
  fallProfileProp->setDisplayLabel(QStringLiteral("Fall Profile"));
  fallProfileProp->setTooltip(
      QStringLiteral("0=Custom, 1=Light, 2=Normal, 3=Heavy, 4=Floaty."));
  fallProfileProp->setHardRange(0.0, 4.0);
  fallProfileProp->setSoftRange(0.0, 4.0);
  fallProfileProp->setStep(1.0);
  physicsGroup.addProperty(fallProfileProp);

  auto gravityYProp =
      makeProp(QStringLiteral("physics.gravityY"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().gravityY), -96);
  gravityYProp->setDisplayLabel(QStringLiteral("World Gravity Y (Advanced)"));
  gravityYProp->setTooltip(
      QStringLiteral("Gravity used by falling rigid and soft-body layers."));
  gravityYProp->setUnit(QStringLiteral("px/s^2"));
  gravityYProp->setHardRange(-5000.0, 5000.0);
  gravityYProp->setSoftRange(-2000.0, 2000.0);
  gravityYProp->setStep(10.0);
  physicsGroup.addProperty(gravityYProp);

  auto linearDampingProp =
      makeProp(QStringLiteral("physics.linearDamping"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().linearDamping), -95);
  linearDampingProp->setDisplayLabel(QStringLiteral("Air Drag"));
  linearDampingProp->setTooltip(
      QStringLiteral("Linear air resistance applied to rigid and soft-body layers."));
  linearDampingProp->setHardRange(0.0, 50.0);
  linearDampingProp->setSoftRange(0.0, 10.0);
  linearDampingProp->setStep(0.1);
  physicsGroup.addProperty(linearDampingProp);

  auto angularDampingProp =
      makeProp(QStringLiteral("physics.angularDamping"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().angularDamping), -94);
  angularDampingProp->setDisplayLabel(QStringLiteral("Angular Drag"));
  angularDampingProp->setTooltip(
      QStringLiteral("Rotational air resistance applied to the Box2D body."));
  angularDampingProp->setHardRange(0.0, 50.0);
  angularDampingProp->setSoftRange(0.0, 10.0);
  angularDampingProp->setStep(0.1);
  physicsGroup.addProperty(angularDampingProp);

  auto gravityScaleProp =
      makeProp(QStringLiteral("physics.gravityScale"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().gravityScale), -93);
  gravityScaleProp->setDisplayLabel(QStringLiteral("Gravity Scale"));
  gravityScaleProp->setTooltip(
      QStringLiteral("Per-layer multiplier for the composition gravity."));
  gravityScaleProp->setHardRange(-10.0, 10.0);
  gravityScaleProp->setSoftRange(-2.0, 2.0);
  gravityScaleProp->setStep(0.01);
  physicsGroup.addProperty(gravityScaleProp);

  auto windEnabledProp =
      makeProp(QStringLiteral("physics.wind.enabled"), PropertyType::Boolean,
               impl_->physicsComponent_.settings().windEnabled, -92);
  windEnabledProp->setDisplayLabel(QStringLiteral("Wind Enabled"));
  windEnabledProp->setTooltip(
      QStringLiteral("Apply directional wind to this rigid body. Targeted Live Fields mask its strength."));
  physicsGroup.addProperty(windEnabledProp);

  auto windXProp =
      makeProp(QStringLiteral("physics.wind.x"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().windX), -92);
  windXProp->setDisplayLabel(QStringLiteral("Wind Direction X"));
  windXProp->setHardRange(-1.0, 1.0);
  windXProp->setSoftRange(-1.0, 1.0);
  windXProp->setStep(0.01);
  physicsGroup.addProperty(windXProp);

  auto windYProp =
      makeProp(QStringLiteral("physics.wind.y"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().windY), -92);
  windYProp->setDisplayLabel(QStringLiteral("Wind Direction Y"));
  windYProp->setHardRange(-1.0, 1.0);
  windYProp->setSoftRange(-1.0, 1.0);
  windYProp->setStep(0.01);
  physicsGroup.addProperty(windYProp);

  auto windStrengthProp =
      makeProp(QStringLiteral("physics.wind.strength"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().windStrength), -92);
  windStrengthProp->setDisplayLabel(QStringLiteral("Wind Strength"));
  windStrengthProp->setHardRange(0.0, 100000.0);
  windStrengthProp->setSoftRange(0.0, 5000.0);
  windStrengthProp->setStep(10.0);
  physicsGroup.addProperty(windStrengthProp);

  auto windTorqueProp =
      makeProp(QStringLiteral("physics.wind.torque"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().windTorque), -92);
  windTorqueProp->setDisplayLabel(QStringLiteral("Wind Spin"));
  windTorqueProp->setTooltip(
      QStringLiteral("Additional rotational force from wind; 0 leaves rotation to collisions."));
  windTorqueProp->setHardRange(-100.0, 100.0);
  windTorqueProp->setSoftRange(-10.0, 10.0);
  windTorqueProp->setStep(0.01);
  physicsGroup.addProperty(windTorqueProp);

  if (!is3D()) {
    auto impulseXProp = makeProp(
        QStringLiteral("physics.impulse.x"), PropertyType::Float,
        static_cast<double>(impl_->rigidBody2DImpulseX_), -91);
    impulseXProp->setDisplayLabel(QStringLiteral("Impulse X"));
    impulseXProp->setTooltip(QStringLiteral(
        "One-shot world-space impulse applied on a keyed frame to dynamic 2D bodies. "
        "The X and Y tracks form one vector; an axis without a key contributes zero."));
    impulseXProp->setHardRange(-100000.0, 100000.0);
    impulseXProp->setStep(1.0);
    impulseXProp->setAnimatable(true);
    physicsGroup.addProperty(impulseXProp);

    auto impulseYProp = makeProp(
        QStringLiteral("physics.impulse.y"), PropertyType::Float,
        static_cast<double>(impl_->rigidBody2DImpulseY_), -90);
    impulseYProp->setDisplayLabel(QStringLiteral("Impulse Y"));
    impulseYProp->setTooltip(QStringLiteral(
        "One-shot world-space impulse applied on a keyed frame to dynamic 2D bodies. "
        "The X and Y tracks form one vector; an axis without a key contributes zero."));
    impulseYProp->setHardRange(-100000.0, 100000.0);
    impulseYProp->setStep(1.0);
    impulseYProp->setAnimatable(true);
    physicsGroup.addProperty(impulseYProp);
  }

  auto restitutionProp =
      makeProp(QStringLiteral("physics.restitution"), PropertyType::Float,
               static_cast<double>(
                   impl_->physicsComponent_.settings().restitution),
               -94);
  restitutionProp->setDisplayLabel(QStringLiteral("Restitution"));
  restitutionProp->setTooltip(
      QStringLiteral("Bounciness coefficient (0 to 1)"));
  restitutionProp->setHardRange(0.0, 1.0);
  restitutionProp->setSoftRange(0.0, 1.0);
  restitutionProp->setStep(0.01);
  physicsGroup.addProperty(restitutionProp);

  auto initialVelocityYProp =
      makeProp(QStringLiteral("physics.initialVelocityY"), PropertyType::Float,
               static_cast<double>(impl_->clonePhysicsInitialVelocityY_), -92);
  initialVelocityYProp->setDisplayLabel(QStringLiteral("Initial Velocity Y"));
  initialVelocityYProp->setUnit(QStringLiteral("px/s"));
  initialVelocityYProp->setHardRange(-5000.0, 5000.0);
  initialVelocityYProp->setSoftRange(-2000.0, 2000.0);
  initialVelocityYProp->setStep(10.0);
  physicsGroup.addProperty(initialVelocityYProp);

  auto maxBouncesProp =
      makeProp(QStringLiteral("physics.maxBounces"), PropertyType::Integer,
               impl_->clonePhysicsMaxBounces_, -91);
  maxBouncesProp->setDisplayLabel(QStringLiteral("Max Bounces"));
  maxBouncesProp->setHardRange(0.0, 32.0);
  maxBouncesProp->setSoftRange(0.0, 16.0);
  maxBouncesProp->setStep(1.0);
  physicsGroup.addProperty(maxBouncesProp);

  auto wiggleFreqProp =
      makeProp(QStringLiteral("physics.wiggleFreq"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().wiggleFreq), -93);
  wiggleFreqProp->setUnit(QStringLiteral("Hz"));
  wiggleFreqProp->setSoftRange(0.0, 10.0);
  physicsGroup.addProperty(wiggleFreqProp);

  auto wiggleAmpProp =
      makeProp(QStringLiteral("physics.wiggleAmp"), PropertyType::Float,
               static_cast<double>(impl_->physicsComponent_.settings().wiggleAmp), -93);
  wiggleAmpProp->setSoftRange(0.0, 100.0);
  physicsGroup.addProperty(wiggleAmpProp);

  PropertyGroup motionGroup(QStringLiteral("Motion"));
  auto motionEnabledProp =
      makeProp(QStringLiteral("motion.enabled"), PropertyType::Boolean,
               impl_->motionDynamicsEnabled_, -92);
  motionEnabledProp->setDisplayLabel(QStringLiteral("Enable"));
  motionEnabledProp->setTooltip(
      QStringLiteral("Use animation dynamics for transform follow-through."));
  motionGroup.addProperty(motionEnabledProp);

  auto motionModeProp =
      makeProp(QStringLiteral("motion.mode"), PropertyType::Integer,
               impl_->motionDynamicsMode_, -91);
  motionModeProp->setDisplayLabel(QStringLiteral("Mode"));
  motionModeProp->setTooltip(
      QStringLiteral("0=Off, 1=Spring, 2=LagFollow. Choose the follow-through model."));
  motionGroup.addProperty(motionModeProp);

  auto motionStiffnessProp =
      makeProp(QStringLiteral("motion.stiffness"), PropertyType::Float,
               static_cast<double>(impl_->motionDynamicsStiffness_), -90);
  motionStiffnessProp->setHardRange(0.0, 1000.0);
  motionStiffnessProp->setSoftRange(0.0, 500.0);
  motionStiffnessProp->setDisplayLabel(QStringLiteral("Stiffness"));
  motionStiffnessProp->setTooltip(
      QStringLiteral("Spring strength used by the follow-through solver."));
  motionGroup.addProperty(motionStiffnessProp);

  auto motionDampingProp =
      makeProp(QStringLiteral("motion.damping"), PropertyType::Float,
               static_cast<double>(impl_->motionDynamicsDamping_), -89);
  motionDampingProp->setHardRange(0.0, 100.0);
  motionDampingProp->setSoftRange(0.0, 50.0);
  motionDampingProp->setDisplayLabel(QStringLiteral("Damping"));
  motionDampingProp->setTooltip(
      QStringLiteral("Energy loss per step. Higher values settle faster."));
  motionGroup.addProperty(motionDampingProp);

  auto motionMassProp =
      makeProp(QStringLiteral("motion.mass"), PropertyType::Float,
               static_cast<double>(impl_->motionDynamicsMass_), -88);
  motionMassProp->setHardRange(0.1, 100.0);
  motionMassProp->setSoftRange(0.1, 10.0);
  motionMassProp->setDisplayLabel(QStringLiteral("Mass"));
  motionMassProp->setTooltip(
      QStringLiteral("Mass used by the follow-through response."));
  motionGroup.addProperty(motionMassProp);

  auto motionLagTauProp =
      makeProp(QStringLiteral("motion.lagTau"), PropertyType::Float,
               static_cast<double>(impl_->motionDynamicsLagTau_), -87);
  motionLagTauProp->setHardRange(0.001, 10.0);
  motionLagTauProp->setSoftRange(0.01, 1.0);
  motionLagTauProp->setDisplayLabel(QStringLiteral("Lag Tau"));
  motionLagTauProp->setTooltip(
      QStringLiteral("Time constant used by the lag-follow mode."));
  motionLagTauProp->setInlineHelp(QStringLiteral("Bigger = slower, floatier follow."));
  motionLagTauProp->setWhatsThis(QStringLiteral("How sluggishly the layer follows in lag-follow mode.\nSmall values stick tightly; large values trail behind softly.\nPair with Clamp Overshoot to keep the trailing from swinging too far."));
  motionGroup.addProperty(motionLagTauProp);

  auto motionClampOvershootProp =
      makeProp(QStringLiteral("motion.clampOvershoot"), PropertyType::Boolean,
               impl_->motionDynamicsClampOvershoot_, -86);
  motionClampOvershootProp->setDisplayLabel(QStringLiteral("Clamp Overshoot"));
  motionClampOvershootProp->setTooltip(
      QStringLiteral("Keep the solver from overshooting too far."));
  motionClampOvershootProp->setInlineHelp(QStringLiteral("Caps the swing past the target."));
  motionClampOvershootProp->setWhatsThis(QStringLiteral("Limits how far the follow-through may swing past its target.\nOff allows free overshoot (springier, wilder); on caps it at Overshoot Limit."));
  motionGroup.addProperty(motionClampOvershootProp);

  auto motionOvershootLimitProp =
      makeProp(QStringLiteral("motion.overshootLimit"), PropertyType::Float,
               static_cast<double>(impl_->motionDynamicsOvershootLimit_), -85);
  motionOvershootLimitProp->setHardRange(0.0, 2.0);
  motionOvershootLimitProp->setSoftRange(0.0, 1.0);
  motionOvershootLimitProp->setDisplayLabel(QStringLiteral("Overshoot Limit"));
  motionOvershootLimitProp->setTooltip(
      QStringLiteral("Maximum overshoot ratio when clamping is enabled."));
  motionGroup.addProperty(motionOvershootLimitProp);

  PropertyGroup orbitGroup(QStringLiteral("Celestial Orbit"));
  auto orbitEnabledProp =
      makeProp(QStringLiteral("orbit.enabled"), PropertyType::Boolean,
               impl_->celestialOrbit_.enabled, -84);
  orbitEnabledProp->setDisplayLabel(QStringLiteral("Enable"));
  orbitEnabledProp->setTooltip(
      QStringLiteral("Move this layer along an elliptical orbit around a central body."));
  orbitEnabledProp->setInlineHelp(
      QStringLiteral("Procedural orbit motion, evaluated per frame."));
  orbitGroup.addProperty(orbitEnabledProp);

  auto orbitSemiMajorAxisProp =
      makeProp(QStringLiteral("orbit.semiMajorAxis"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.semiMajorAxis), -83);
  orbitSemiMajorAxisProp->setHardRange(0.0, 100000.0);
  orbitSemiMajorAxisProp->setSoftRange(0.0, 2000.0);
  orbitSemiMajorAxisProp->setDisplayLabel(QStringLiteral("Semi-Major Axis"));
  orbitSemiMajorAxisProp->setTooltip(
      QStringLiteral("Half of the orbit's long axis."));
  orbitSemiMajorAxisProp->setInlineHelp(QStringLiteral("Distance from the center at closest approach."));
  orbitSemiMajorAxisProp->setAnimatable(true);
  orbitGroup.addProperty(orbitSemiMajorAxisProp);

  auto orbitEccentricityProp =
      makeProp(QStringLiteral("orbit.eccentricity"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.eccentricity), -82);
  orbitEccentricityProp->setHardRange(0.0, 0.999);
  orbitEccentricityProp->setSoftRange(0.0, 0.9);
  orbitEccentricityProp->setDisplayLabel(QStringLiteral("Eccentricity"));
  orbitEccentricityProp->setTooltip(
      QStringLiteral("0 is a circle; higher values stretch the orbit into an ellipse."));
  orbitEccentricityProp->setInlineHelp(QStringLiteral("Ellipse flattening of the orbit."));
  orbitEccentricityProp->setAnimatable(true);
  orbitGroup.addProperty(orbitEccentricityProp);

  auto orbitInclinationProp =
      makeProp(QStringLiteral("orbit.inclination"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.inclination), -81);
  orbitInclinationProp->setHardRange(-90.0, 90.0);
  orbitInclinationProp->setSoftRange(-90.0, 90.0);
  orbitInclinationProp->setDisplayLabel(QStringLiteral("Inclination"));
  orbitInclinationProp->setTooltip(
      QStringLiteral("Tilt of the orbital plane relative to the composition plane."));
  orbitInclinationProp->setAnimatable(true);
  orbitGroup.addProperty(orbitInclinationProp);

  auto orbitAscendingNodeProp =
      makeProp(QStringLiteral("orbit.ascendingNode"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.ascendingNode), -80);
  orbitAscendingNodeProp->setHardRange(-360.0, 360.0);
  orbitAscendingNodeProp->setSoftRange(-360.0, 360.0);
  orbitAscendingNodeProp->setDisplayLabel(QStringLiteral("Ascending Node"));
  orbitAscendingNodeProp->setTooltip(
      QStringLiteral("Rotation of the whole orbit around the vertical axis."));
  orbitAscendingNodeProp->setAnimatable(true);
  orbitGroup.addProperty(orbitAscendingNodeProp);

  auto orbitPeriapsisProp =
      makeProp(QStringLiteral("orbit.argumentOfPeriapsis"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.argumentOfPeriapsis), -79);
  orbitPeriapsisProp->setHardRange(-360.0, 360.0);
  orbitPeriapsisProp->setSoftRange(-360.0, 360.0);
  orbitPeriapsisProp->setDisplayLabel(QStringLiteral("Argument of Periapsis"));
  orbitPeriapsisProp->setTooltip(
      QStringLiteral("Orientation of the ellipse inside its own orbital plane."));
  orbitPeriapsisProp->setAnimatable(true);
  orbitGroup.addProperty(orbitPeriapsisProp);

  auto orbitPeriodProp =
      makeProp(QStringLiteral("orbit.period"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.period), -78);
  orbitPeriodProp->setHardRange(0.0, 100000.0);
  orbitPeriodProp->setSoftRange(0.0, 60.0);
  orbitPeriodProp->setDisplayLabel(QStringLiteral("Period"));
  orbitPeriodProp->setTooltip(
      QStringLiteral("Seconds for one full revolution. 0 holds the current phase."));
  orbitPeriodProp->setAnimatable(true);
  orbitGroup.addProperty(orbitPeriodProp);

  auto orbitPhaseProp =
      makeProp(QStringLiteral("orbit.phase"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.phase), -77);
  orbitPhaseProp->setHardRange(-360.0, 360.0);
  orbitPhaseProp->setSoftRange(-360.0, 360.0);
  orbitPhaseProp->setDisplayLabel(QStringLiteral("Phase"));
  orbitPhaseProp->setTooltip(
      QStringLiteral("Starting position along the orbit, in degrees."));
  orbitPhaseProp->setAnimatable(true);
  orbitGroup.addProperty(orbitPhaseProp);

  auto orbitDirectionProp =
      makeProp(QStringLiteral("orbit.direction"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.direction), -76);
  orbitDirectionProp->setHardRange(-1.0, 1.0);
  orbitDirectionProp->setSoftRange(-1.0, 1.0);
  orbitDirectionProp->setDisplayLabel(QStringLiteral("Direction"));
  orbitDirectionProp->setTooltip(
      QStringLiteral("1 travels counter-clockwise, -1 travels clockwise."));
  orbitDirectionProp->setAnimatable(true);
  orbitGroup.addProperty(orbitDirectionProp);

  auto orbitSpinProp =
      makeProp(QStringLiteral("orbit.spin"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.spin), -75);
  orbitSpinProp->setHardRange(-3600.0, 3600.0);
  orbitSpinProp->setSoftRange(-360.0, 360.0);
  orbitSpinProp->setDisplayLabel(QStringLiteral("Spin"));
  orbitSpinProp->setTooltip(
      QStringLiteral("Self-rotation of the layer in degrees per second."));
  orbitSpinProp->setAnimatable(true);
  orbitGroup.addProperty(orbitSpinProp);

  auto orbitCenterXProp =
      makeProp(QStringLiteral("orbit.center.x"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.centerX), -74);
  orbitCenterXProp->setHardRange(-100000.0, 100000.0);
  orbitCenterXProp->setSoftRange(-2000.0, 2000.0);
  orbitCenterXProp->setDisplayLabel(QStringLiteral("Center X"));
  orbitCenterXProp->setAnimatable(true);
  orbitGroup.addProperty(orbitCenterXProp);

  auto orbitCenterYProp =
      makeProp(QStringLiteral("orbit.center.y"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.centerY), -73);
  orbitCenterYProp->setHardRange(-100000.0, 100000.0);
  orbitCenterYProp->setSoftRange(-2000.0, 2000.0);
  orbitCenterYProp->setDisplayLabel(QStringLiteral("Center Y"));
  orbitCenterYProp->setAnimatable(true);
  orbitGroup.addProperty(orbitCenterYProp);

  auto orbitCenterZProp =
      makeProp(QStringLiteral("orbit.center.z"), PropertyType::Float,
               static_cast<double>(impl_->celestialOrbit_.centerZ), -72);
  orbitCenterZProp->setHardRange(-100000.0, 100000.0);
  orbitCenterZProp->setSoftRange(-2000.0, 2000.0);
  orbitCenterZProp->setDisplayLabel(QStringLiteral("Center Z"));
  orbitCenterZProp->setAnimatable(true);
  orbitGroup.addProperty(orbitCenterZProp);

  auto orbitOrientProp =
      makeProp(QStringLiteral("orbit.orientToVelocity"), PropertyType::Boolean,
               impl_->celestialOrbit_.orientToVelocity, -71);
  orbitOrientProp->setDisplayLabel(QStringLiteral("Orient to Velocity"));
  orbitOrientProp->setTooltip(
      QStringLiteral("Face the direction of travel while orbiting."));
  orbitGroup.addProperty(orbitOrientProp);

  // Cache the animatable orbit channels on the impl. The per-frame orbit
  // evaluation reads them directly, so the hot path neither constructs
  // QStrings nor repeats the property cache lookup.
  cacheCelestialOrbitChannels();

  PropertyGroup fractureGroup(QStringLiteral("Fracture"));
  auto fractureEnabledProp =
      makeProp(QStringLiteral("fracture.enabled"), PropertyType::Boolean,
               impl_->fractureEnabled_, -84);
  fractureEnabledProp->setDisplayLabel(QStringLiteral("Enable"));
  fractureEnabledProp->setTooltip(
      QStringLiteral("Enable fracture overlay, shard motion, and crack state."));
  fractureGroup.addProperty(fractureEnabledProp);

  auto fracturePreGenerateProp =
      makeProp(QStringLiteral("fracture.preGenerate"), PropertyType::Boolean,
               impl_->fracturePreGenerate_, -835);
  fracturePreGenerateProp->setDisplayLabel(QStringLiteral("Pre-generate Shards"));
  fracturePreGenerateProp->setTooltip(
      QStringLiteral("Prepare deterministic shard geometry before an impact so downstream components can use it."));
  fractureGroup.addProperty(fracturePreGenerateProp);

  auto fractureTriggerFrameProp = makeProp(
      QStringLiteral("fracture.triggerFrame"), PropertyType::Integer,
      static_cast<qint64>(impl_->fractureTriggerFrame_), -834);
  fractureTriggerFrameProp->setDisplayLabel(QStringLiteral("Trigger Frame"));
  fractureTriggerFrameProp->setTooltip(
      QStringLiteral("Start fracture at this composition frame. -1 disables the automatic trigger."));
  fractureTriggerFrameProp->setInlineHelp(QStringLiteral("-1 = break manually only."));
  fractureTriggerFrameProp->setWhatsThis(QStringLiteral("Composition frame where the layer breaks on its own.\n-1 disables the automatic trigger.\nPre-generate Shards first if downstream components need the pieces early."));
  fractureTriggerFrameProp->setHardRange(-1.0, 1000000.0);
  fractureGroup.addProperty(fractureTriggerFrameProp);

  auto fracturePresetProp =
      makeProp(QStringLiteral("fracture.preset"), PropertyType::Integer,
               impl_->fracturePreset_, -83);
  fracturePresetProp->setDisplayLabel(QStringLiteral("Profile"));
  fracturePresetProp->setTooltip(
      QStringLiteral("Base fracture profile. 0=Glass, 1=Concrete, 2=Stone, 3=Metal, 4=Wood, 5=Dust. Fine-tune the threshold and shard controls below."));
  fracturePresetProp->setHardRange(0.0, 5.0);
  fracturePresetProp->setSoftRange(0.0, 5.0);
  fractureGroup.addProperty(fracturePresetProp);

  auto fracturePatternProp = makeProp(
      QStringLiteral("fracture.pattern"), PropertyType::Integer,
      impl_->fracturePattern_, -833);
  fracturePatternProp->setDisplayLabel(QStringLiteral("Fracture Pattern"));
  fracturePatternProp->setTooltip(
      QStringLiteral("-1=Follow Profile, 0=Radial, 1=Grid, 2=Voronoi, 3=Hybrid, 4=Splinter"));
  fracturePatternProp->setInlineHelp(
      QStringLiteral("Follow Profile uses the selected material's default fracture pattern."));
  fracturePatternProp->setHardRange(-1.0, 4.0);
  fracturePatternProp->setSoftRange(-1.0, 4.0);
  fractureGroup.addProperty(fracturePatternProp);

  auto fractureCrackThresholdProp =
      makeProp(QStringLiteral("fracture.crackThreshold"), PropertyType::Float,
               static_cast<double>(impl_->fractureCrackThreshold_), -82);
  fractureCrackThresholdProp->setHardRange(0.0, 1000.0);
  fractureCrackThresholdProp->setSoftRange(0.0, 100.0);
  fractureCrackThresholdProp->setDisplayLabel(QStringLiteral("Crack Threshold"));
  fractureCrackThresholdProp->setTooltip(
      QStringLiteral("Damage required before the layer enters a cracked state."));
  fractureGroup.addProperty(fractureCrackThresholdProp);

  auto fractureShatterThresholdProp =
      makeProp(QStringLiteral("fracture.shatterThreshold"), PropertyType::Float,
               static_cast<double>(impl_->fractureShatterThreshold_), -81);
  fractureShatterThresholdProp->setHardRange(0.0, 1000.0);
  fractureShatterThresholdProp->setSoftRange(0.0, 200.0);
  fractureShatterThresholdProp->setDisplayLabel(QStringLiteral("Shatter Threshold"));
  fractureShatterThresholdProp->setTooltip(
      QStringLiteral("Damage required before the layer spawns fracture shards."));
  fractureGroup.addProperty(fractureShatterThresholdProp);

  auto fractureShardCountProp =
      makeProp(QStringLiteral("fracture.shardCount"), PropertyType::Integer,
               impl_->fractureShardCount_, -80);
  fractureShardCountProp->setHardRange(1.0, 256.0);
  fractureShardCountProp->setSoftRange(4.0, 64.0);
  fractureShardCountProp->setDisplayLabel(QStringLiteral("Shard Count"));
  fractureShardCountProp->setTooltip(
      QStringLiteral("Number of shards spawned when the layer fractures."));
  fractureGroup.addProperty(fractureShardCountProp);

  auto fractureShardDampingProp =
      makeProp(QStringLiteral("fracture.shardDamping"), PropertyType::Float,
               static_cast<double>(impl_->fractureShardDamping_), -79);
  fractureShardDampingProp->setHardRange(0.0, 1.0);
  fractureShardDampingProp->setSoftRange(0.0, 1.0);
  fractureShardDampingProp->setDisplayLabel(QStringLiteral("Shard Damping"));
  fractureShardDampingProp->setTooltip(
      QStringLiteral("How quickly the spawned shards lose momentum."));
  fractureGroup.addProperty(fractureShardDampingProp);

  auto fractureShardGravityProp =
      makeProp(QStringLiteral("fracture.shardGravity"), PropertyType::Float,
               static_cast<double>(impl_->fractureShardGravity_), -78);
  fractureShardGravityProp->setUnit(QStringLiteral("px/s^2"));
  fractureShardGravityProp->setHardRange(-5000.0, 5000.0);
  fractureShardGravityProp->setSoftRange(-2000.0, 2000.0);
  fractureShardGravityProp->setDisplayLabel(QStringLiteral("Shard Gravity"));
  fractureShardGravityProp->setTooltip(
      QStringLiteral("Vertical gravity applied to fracture shards."));
  fractureGroup.addProperty(fractureShardGravityProp);

  auto fractureImpactSensitivityProp =
      makeProp(QStringLiteral("fracture.impactSensitivity"), PropertyType::Float,
               static_cast<double>(impl_->fractureImpactSensitivity_), -77);
  fractureImpactSensitivityProp->setHardRange(0.0, 10.0);
  fractureImpactSensitivityProp->setSoftRange(0.0, 2.0);
  fractureImpactSensitivityProp->setDisplayLabel(QStringLiteral("Impact Sensitivity"));
  fractureImpactSensitivityProp->setTooltip(
      QStringLiteral("How strongly incoming impacts contribute to fracture damage."));
  fractureGroup.addProperty(fractureImpactSensitivityProp);

  PropertyGroup trailGroup(QStringLiteral("Trail"));
  auto trailEnabledProp = makeProp(QStringLiteral("trail.enabled"),
      PropertyType::Boolean, impl_->motionTrailEnabled_, -76);
  trailEnabledProp->setDisplayLabel(QStringLiteral("Enable"));
  trailGroup.addProperty(trailEnabledProp);
  auto trailLengthProp = makeProp(QStringLiteral("trail.length"),
      PropertyType::Integer, impl_->motionTrailLength_, -75);
  trailLengthProp->setDisplayLabel(QStringLiteral("Length"));
  trailLengthProp->setHardRange(2.0, 256.0);
  trailLengthProp->setSoftRange(4.0, 64.0);
  trailGroup.addProperty(trailLengthProp);
  auto trailFadeProp = makeProp(QStringLiteral("trail.fade"),
      PropertyType::Float, static_cast<double>(impl_->motionTrailFade_), -74);
  trailFadeProp->setDisplayLabel(QStringLiteral("Fade"));
  trailFadeProp->setHardRange(0.0, 1.0);
  trailFadeProp->setSoftRange(0.0, 1.0);
  trailGroup.addProperty(trailFadeProp);
  auto trailWidthProp = makeProp(QStringLiteral("trail.width"),
      PropertyType::Float, static_cast<double>(impl_->motionTrailWidth_), -73);
  trailWidthProp->setDisplayLabel(QStringLiteral("Width"));
  trailWidthProp->setUnit(QStringLiteral("px"));
  trailWidthProp->setHardRange(0.1, 128.0);
  trailWidthProp->setSoftRange(0.5, 16.0);
  trailGroup.addProperty(trailWidthProp);

  PropertyGroup fragmentAppearanceGroup(QStringLiteral("Fragment Appearance"));
  auto velocityStretchEnabledProp = makeProp(
      QStringLiteral("fragment.velocityStretch.enabled"), PropertyType::Boolean,
      impl_->fragmentVelocityStretchEnabled_, -72);
  velocityStretchEnabledProp->setDisplayLabel(QStringLiteral("Velocity Stretch"));
  fragmentAppearanceGroup.addProperty(velocityStretchEnabledProp);
  auto velocityStretchStrengthProp = makeProp(
      QStringLiteral("fragment.velocityStretch.strength"), PropertyType::Float,
      static_cast<double>(impl_->fragmentVelocityStretchStrength_), -71);
  velocityStretchStrengthProp->setDisplayLabel(QStringLiteral("Stretch Strength"));
  velocityStretchStrengthProp->setHardRange(0.0, 1.0);
  velocityStretchStrengthProp->setSoftRange(0.0, 0.1);
  fragmentAppearanceGroup.addProperty(velocityStretchStrengthProp);
  auto velocityStretchMaxProp = makeProp(
      QStringLiteral("fragment.velocityStretch.max"), PropertyType::Float,
      static_cast<double>(impl_->fragmentVelocityStretchMax_), -70);
  velocityStretchMaxProp->setDisplayLabel(QStringLiteral("Max Stretch"));
  velocityStretchMaxProp->setHardRange(1.0, 32.0);
  velocityStretchMaxProp->setSoftRange(1.0, 8.0);
  fragmentAppearanceGroup.addProperty(velocityStretchMaxProp);
  auto colorVariationEnabledProp = makeProp(
      QStringLiteral("fragment.colorVariation.enabled"), PropertyType::Boolean,
      impl_->fragmentColorVariationEnabled_, -69);
  colorVariationEnabledProp->setDisplayLabel(QStringLiteral("Color Variation"));
  fragmentAppearanceGroup.addProperty(colorVariationEnabledProp);
  auto colorVariationProp = makeProp(
      QStringLiteral("fragment.colorVariation.amount"), PropertyType::Float,
      static_cast<double>(impl_->fragmentColorVariation_), -68);
  colorVariationProp->setDisplayLabel(QStringLiteral("Variation Amount"));
  colorVariationProp->setHardRange(0.0, 1.0);
  colorVariationProp->setSoftRange(0.0, 1.0);
  fragmentAppearanceGroup.addProperty(colorVariationProp);
  auto fragmentClonerOutputEnabledProp = makeProp(
      QStringLiteral("fragment.clonerOutput.enabled"), PropertyType::Boolean,
      impl_->fragmentClonerOutputEnabled_, -67);
  fragmentClonerOutputEnabledProp->setDisplayLabel(
      QStringLiteral("Fragment Cloner Output"));
  fragmentAppearanceGroup.addProperty(fragmentClonerOutputEnabledProp);
  auto fragmentClonerOutputCountProp = makeProp(
      QStringLiteral("fragment.clonerOutput.count"), PropertyType::Integer,
      impl_->fragmentClonerOutputCount_, -66);
  fragmentClonerOutputCountProp->setDisplayLabel(QStringLiteral("Clone Count"));
  fragmentClonerOutputCountProp->setHardRange(1.0, 256.0);
  fragmentClonerOutputCountProp->setSoftRange(1.0, 32.0);
  fragmentAppearanceGroup.addProperty(fragmentClonerOutputCountProp);
  auto fragmentClonerOutputSpacingXProp = makeProp(
      QStringLiteral("fragment.clonerOutput.spacingX"), PropertyType::Float,
      static_cast<double>(impl_->fragmentClonerOutputSpacingX_), -65);
  fragmentClonerOutputSpacingXProp->setDisplayLabel(QStringLiteral("Clone Spacing X"));
  fragmentClonerOutputSpacingXProp->setUnit(QStringLiteral("px"));
  fragmentAppearanceGroup.addProperty(fragmentClonerOutputSpacingXProp);
  auto fragmentClonerOutputSpacingYProp = makeProp(
      QStringLiteral("fragment.clonerOutput.spacingY"), PropertyType::Float,
      static_cast<double>(impl_->fragmentClonerOutputSpacingY_), -64);
  fragmentClonerOutputSpacingYProp->setDisplayLabel(QStringLiteral("Clone Spacing Y"));
  fragmentClonerOutputSpacingYProp->setUnit(QStringLiteral("px"));
  fragmentAppearanceGroup.addProperty(fragmentClonerOutputSpacingYProp);
  auto fragmentClonerOutputTimeOffsetProp = makeProp(
      QStringLiteral("fragment.clonerOutput.timeOffsetFrames"), PropertyType::Float,
      static_cast<double>(impl_->fragmentClonerOutputTimeOffsetFrames_), -63);
  fragmentClonerOutputTimeOffsetProp->setDisplayLabel(
      QStringLiteral("Time Offset"));
  fragmentClonerOutputTimeOffsetProp->setUnit(QStringLiteral("frames"));
  fragmentClonerOutputTimeOffsetProp->setHardRange(-10000.0, 10000.0);
  fragmentClonerOutputTimeOffsetProp->setSoftRange(-60.0, 60.0);
  fragmentAppearanceGroup.addProperty(fragmentClonerOutputTimeOffsetProp);

  // Component-specific groups are built by getComponentPropertyGroups().
  // Keeping them out of this path avoids constructing and then discarding a
  // large property graph for the normal layer inspector.
  auto isAdjustmentProp =
      makeProp(QStringLiteral("layer.isAdjustment"), PropertyType::Boolean,
               isAdjustmentLayer(), -50);
  isAdjustmentProp->setTooltip(
      QStringLiteral("Apply effects to all layers below"));
  isAdjustmentProp->setInlineHelp(QStringLiteral("Effects here apply to layers below."));
  isAdjustmentProp->setWhatsThis(QStringLiteral("Turns this layer into an adjustment layer.\nIts effects apply to every visible layer underneath it."));
  layerGroup.addProperty(isAdjustmentProp);

  std::vector<PropertyGroup> groups;
  groups.reserve(10 + static_cast<std::size_t>(maskCount()));
  groups.push_back(std::move(initialGroup));
  groups.push_back(std::move(transformGroup));
  groups.push_back(std::move(physicsGroup));
  groups.push_back(std::move(motionGroup));
  groups.push_back(std::move(orbitGroup));
  groups.push_back(std::move(fractureGroup));
  groups.push_back(std::move(trailGroup));
  groups.push_back(std::move(fragmentAppearanceGroup));
  for (std::size_t layerIndex = 0;
       layerIndex < impl_->animationLayers_.layerCount(); ++layerIndex) {
    const auto &animationLayer = impl_->animationLayers_.layer(layerIndex);
    PropertyGroup animationGroup(
        QStringLiteral("Animation Layer %1").arg(static_cast<int>(layerIndex + 1)));
    const QString prefix = QStringLiteral("animationLayers.%1").arg(
        static_cast<int>(layerIndex));
    auto weight = makeProp(prefix + QStringLiteral(".weight"), PropertyType::Float,
                            static_cast<double>(animationLayer.state.weight), -130);
    weight->setDisplayLabel(QStringLiteral("Weight"));
    weight->setHardRange(0.0, 1.0);
    weight->setSoftRange(0.0, 1.0);
    weight->setStep(0.01);
    animationGroup.addProperty(weight);
    // Do not instantiate generic interpolation merely to label an inspector
    // field. Frame evaluation stays in the renderer and animation editor.
    auto value = makeProp(prefix + QStringLiteral(".value"), PropertyType::Float,
                          static_cast<double>(animationLayer.values.current()), -131);
    value->setDisplayLabel(QStringLiteral("Value"));
    value->setSoftRange(0.0, 1.0);
    value->setStep(0.01);
    animationGroup.addProperty(value);
    auto interpolation = makeProp(
        prefix + QStringLiteral(".interpolation"), PropertyType::Integer,
        static_cast<int>(animationLayer.values.getKeyFrameInterpolationAt(
            FramePosition(currentFrame()))), -132);
    interpolation->setDisplayLabel(QStringLiteral("Interpolation"));
    interpolation->setHardRange(0.0, 32.0);
    interpolation->setStep(1.0);
    animationGroup.addProperty(interpolation);
    auto muted = makeProp(prefix + QStringLiteral(".muted"), PropertyType::Boolean,
                          animationLayer.state.muted, -129);
    muted->setDisplayLabel(QStringLiteral("Mute"));
    animationGroup.addProperty(muted);
    auto solo = makeProp(prefix + QStringLiteral(".solo"), PropertyType::Boolean,
                         animationLayer.state.solo, -128);
    solo->setDisplayLabel(QStringLiteral("Solo"));
    animationGroup.addProperty(solo);
    auto mode = makeProp(prefix + QStringLiteral(".blendMode"), PropertyType::Integer,
                         animationLayer.state.blendMode ==
                                 ArtifactCore::AnimationLayerBlendMode::Override
                             ? 1
                             : 0,
                         -127);
    mode->setDisplayLabel(QStringLiteral("Blend Mode (0 Additive / 1 Override)"));
    mode->setHardRange(0.0, 1.0);
    mode->setStep(1.0);
    animationGroup.addProperty(mode);
    groups.push_back(std::move(animationGroup));
  }
  for (auto propertyIt = impl_->animationPropertyLayers_.constBegin();
       propertyIt != impl_->animationPropertyLayers_.constEnd(); ++propertyIt) {
    const QString propertyPath = propertyIt.key();
    const auto &propertyStack = propertyIt.value();
    for (std::size_t layerIndex = 0; layerIndex < propertyStack.layerCount(); ++layerIndex) {
      const auto &animationLayer = propertyStack.layer(layerIndex);
      PropertyGroup animationGroup(
          QStringLiteral("Anim: %1 / Layer %2")
              .arg(propertyPath)
              .arg(static_cast<int>(layerIndex + 1)));
      const QString prefix = QStringLiteral("animationLayers.%1.%2").arg(
          propertyPath, QString::number(static_cast<int>(layerIndex)));
      auto weight = makeProp(prefix + QStringLiteral(".weight"), PropertyType::Float,
                              static_cast<double>(animationLayer.state.weight), -120);
      weight->setDisplayLabel(QStringLiteral("Weight"));
      weight->setHardRange(0.0, 1.0);
      weight->setSoftRange(0.0, 1.0);
      weight->setStep(0.01);
      animationGroup.addProperty(weight);
      auto value = makeProp(prefix + QStringLiteral(".value"), PropertyType::Float,
                            static_cast<double>(animationLayer.values.current()), -121);
      value->setDisplayLabel(QStringLiteral("Value"));
      value->setStep(0.01);
      animationGroup.addProperty(value);
      auto interpolation = makeProp(
          prefix + QStringLiteral(".interpolation"), PropertyType::Integer,
          static_cast<int>(animationLayer.values.getKeyFrameInterpolationAt(
              FramePosition(currentFrame()))), -122);
      interpolation->setDisplayLabel(QStringLiteral("Interpolation"));
      interpolation->setHardRange(0.0, 32.0);
      interpolation->setStep(1.0);
      animationGroup.addProperty(interpolation);
      auto muted = makeProp(prefix + QStringLiteral(".muted"), PropertyType::Boolean,
                            animationLayer.state.muted, -119);
      muted->setDisplayLabel(QStringLiteral("Mute"));
      animationGroup.addProperty(muted);
      auto solo = makeProp(prefix + QStringLiteral(".solo"), PropertyType::Boolean,
                           animationLayer.state.solo, -118);
      solo->setDisplayLabel(QStringLiteral("Solo"));
      animationGroup.addProperty(solo);
      auto mode = makeProp(prefix + QStringLiteral(".blendMode"), PropertyType::Integer,
                           animationLayer.state.blendMode ==
                                   ArtifactCore::AnimationLayerBlendMode::Override
                               ? 1
                               : 0,
                           -117);
      mode->setDisplayLabel(QStringLiteral("Blend Mode (0 Additive / 1 Override)"));
      mode->setHardRange(0.0, 1.0);
      mode->setStep(1.0);
      animationGroup.addProperty(mode);
      groups.push_back(std::move(animationGroup));
    }
  }
  appendRevealPropertyGroup(groups);
  groups.push_back(std::move(layerGroup));
  appendMaskPropertyGroups(groups);
  return groups;
}

void ArtifactAbstractLayer::appendRevealPropertyGroup(
    std::vector<ArtifactCore::PropertyGroup>& groups) const {
  using namespace ArtifactCore;
  if (supportsReveal() && !is3D() && !isAdjustmentLayer()) {
    PropertyGroup revealGroup(QStringLiteral("Reveal"));
    auto addReveal = [&](const QString& name, PropertyType type, const QVariant& value,
                         const QString& label) {
      auto property = persistentLayerProperty(name, type, value);
      property->setDisplayLabel(label);
      property->setAnimatable(false);
      QVariant defaultValue = 0;
      if (type == PropertyType::String) defaultValue = QString();
      else if (type == PropertyType::Boolean) defaultValue = false;
      else if (name == QStringLiteral("reveal.progress")) defaultValue = 1.0;
      else if (name == QStringLiteral("reveal.centerX") || name == QStringLiteral("reveal.centerY")) defaultValue = 0.5;
      else if (name == QStringLiteral("reveal.brushRadius")) defaultValue = 0.16;
      property->setDefaultValue(defaultValue);
      revealGroup.addProperty(property);
      return property;
    };
    const auto& r = impl_->reveal_;
    auto enabled = addReveal(QStringLiteral("reveal.enabled"), PropertyType::Boolean, r.enabled, QStringLiteral("Enabled"));
    if (impl_->revealMapFailed_) enabled->setInlineHelp(QStringLiteral("Reveal map unavailable. Preview bypasses Reveal; check map paths or stroke data."));
    auto progress = addReveal(QStringLiteral("reveal.progress"), PropertyType::Float, r.progress, QStringLiteral("Progress"));
    progress->setHardRange(0.0, 1.0);
    progress->setSoftRange(0.0, 1.0);
    progress->setStep(0.01);
    progress->setAnimatable(true);
    impl_->revealProgress_ = progress;
    auto pattern = addReveal(QStringLiteral("reveal.pattern"), PropertyType::Integer, r.pattern, QStringLiteral("Pattern"));
    pattern->setHardRange(0.0, 4.0);
    pattern->setTooltip(QStringLiteral("0=Linear, 1=Radial, 2=Noise, 3=Brush, 4=Custom"));
    auto softness = addReveal(QStringLiteral("reveal.softness"), PropertyType::Float, r.softness, QStringLiteral("Softness"));
    softness->setHardRange(0.0, 1.0);
    softness->setStep(0.01);
    addReveal(QStringLiteral("reveal.reverse"), PropertyType::Boolean, r.reverse, QStringLiteral("Reverse"));
    if (r.pattern == 0) {
      auto angle = addReveal(QStringLiteral("reveal.angle"), PropertyType::Float, r.angle, QStringLiteral("Direction"));
      angle->setHardRange(-360.0, 360.0);
      angle->setUnit(QStringLiteral("deg"));
    } else if (r.pattern == 1) {
      auto x = addReveal(QStringLiteral("reveal.centerX"), PropertyType::Float, r.centerX, QStringLiteral("Center X"));
      auto y = addReveal(QStringLiteral("reveal.centerY"), PropertyType::Float, r.centerY, QStringLiteral("Center Y"));
      x->setHardRange(0.0, 1.0); y->setHardRange(0.0, 1.0);
    } else if (r.pattern == 2) {
      auto seed = addReveal(QStringLiteral("reveal.seed"), PropertyType::Integer, r.seed, QStringLiteral("Seed"));
      seed->setHardRange(0.0, 16777215.0);
    }
    if (r.pattern == 3) {
      auto radius = addReveal(QStringLiteral("reveal.brushRadius"), PropertyType::Float,
          impl_->revealBrushRadius_, QStringLiteral("Brush Radius"));
      radius->setHardRange(0.005, 0.5); radius->setStep(0.01);
      auto preset = addReveal(QStringLiteral("reveal.brushPreset"), PropertyType::Integer,
          impl_->revealBrushPreset_, QStringLiteral("Stroke"));
      preset->setHardRange(0, 2);
      preset->setTooltip(QStringLiteral("0=Single, 1=Multiple, 2=Handwriting"));
    } else if (r.pattern == 4) {
      auto timing = addReveal(QStringLiteral("reveal.timingPath"), PropertyType::String,
          impl_->revealTimingPath_, QStringLiteral("Timing Map"));
      timing->setInlineHelp(QStringLiteral("Raw channel 0; up to 2048 x 2048. Changes reload the map."));
      auto support = addReveal(QStringLiteral("reveal.supportPath"), PropertyType::String,
          impl_->revealSupportPath_, QStringLiteral("Support Map"));
      support->setInlineHelp(QStringLiteral("Optional raw channel 0. Empty means full coverage."));
    }
    groups.push_back(std::move(revealGroup));
  }
}

std::vector<ArtifactCore::PropertyGroup> ArtifactAbstractLayer::getComponentPropertyGroups() const {
  std::vector<ArtifactCore::PropertyGroup> groups;
  groups.reserve(16);
  auto makeProp = [this](const QString& name, PropertyType type, const QVariant& value, int prio) {
    return persistentLayerProperty(name, type, value, prio);
  };
  PropertyGroup componentGroup(QStringLiteral("Components"));
  componentGroup.addProperty(makeProp(QStringLiteral("component.script.enabled"), PropertyType::Boolean, impl_->scriptComponentEnabled_, -100));
  componentGroup.addProperty(makeProp(QStringLiteral("component.layout.enabled"), PropertyType::Boolean, impl_->layoutComponentEnabled_, -95));
  componentGroup.addProperty(makeProp(QStringLiteral("component.cloner.enabled"), PropertyType::Boolean, impl_->clonerComponentEnabled_, -90));
  componentGroup.addProperty(makeProp(QStringLiteral("component.collision.enabled"), PropertyType::Boolean, impl_->collisionComponentEnabled_, -89));
  auto collisionBodyType = makeProp(
      QStringLiteral("component.collision.bodyType"), PropertyType::Integer,
      impl_->collisionBodyType_, -88);
  collisionBodyType->setDisplayLabel(QStringLiteral("Body Type"));
  collisionBodyType->setHardRange(0, 2);
  collisionBodyType->setAnimatable(true);
  collisionBodyType->setTooltip(
      QStringLiteral("0 = Dynamic, 1 = Static, 2 = Kinematic"));
  componentGroup.addProperty(collisionBodyType);
  componentGroup.addProperty(makeProp(QStringLiteral("component.collision.displayColor"), PropertyType::Color, impl_->collisionDisplayColor_, -88));
  componentGroup.addProperty(makeProp(QStringLiteral("component.crowd.enabled"), PropertyType::Boolean, impl_->crowdComponentEnabled_, -88));
  componentGroup.addProperty(makeProp(QStringLiteral("component.particleEmitter.enabled"), PropertyType::Boolean, impl_->particleEmitterComponentEnabled_, -87));
  componentGroup.addProperty(makeProp(QStringLiteral("component.fluid.enabled"), PropertyType::Boolean, impl_->fluidComponentEnabled_, -86));
  componentGroup.addProperty(makeProp(QStringLiteral("component.joint.enabled"), PropertyType::Boolean, impl_->jointComponentEnabled_, -85));
  if (is3D()) {
    const bool rigidBody3DEnabled = hasRigidBody3DPhysics();
    componentGroup.addProperty(makeProp(
        QStringLiteral("component.rigidBody3D.enabled"),
        PropertyType::Boolean, rigidBody3DEnabled, -84));
    auto rigidBody3DMode = makeProp(
        QStringLiteral("component.rigidBody3D.motionType"),
        PropertyType::Integer,
        static_cast<int>(impl_->physicsComponent_.authoring().rigidBody3DMode),
        -83);
    rigidBody3DMode->setHardRange(0, 2);
    rigidBody3DMode->setTooltip(
        QStringLiteral("0 = Dynamic, 1 = Static, 2 = Kinematic"));
    componentGroup.addProperty(rigidBody3DMode);
    auto rigidBody3DFriction = makeProp(
        QStringLiteral("component.rigidBody3D.friction"), PropertyType::Float,
        static_cast<double>(
            impl_->physicsComponent_.settings().rigidBody3DFriction),
        -82);
    rigidBody3DFriction->setHardRange(0.0, 1.0);
    rigidBody3DFriction->setTooltip(
        QStringLiteral("Surface friction coefficient (0 to 1)"));
    componentGroup.addProperty(rigidBody3DFriction);
    auto rigidBody3DRestitution = makeProp(
        QStringLiteral("component.rigidBody3D.restitution"),
        PropertyType::Float,
        static_cast<double>(
            impl_->physicsComponent_.settings().rigidBody3DRestitution),
        -81);
    rigidBody3DRestitution->setHardRange(0.0, 1.0);
    rigidBody3DRestitution->setTooltip(
        QStringLiteral("Bounciness coefficient (0 to 1)"));
    componentGroup.addProperty(rigidBody3DRestitution);
    auto rigidBody3DDensity = makeProp(
        QStringLiteral("component.rigidBody3D.density"), PropertyType::Float,
        static_cast<double>(
            impl_->physicsComponent_.settings().rigidBody3DDensity),
        -80);
    rigidBody3DDensity->setHardRange(1.0, 10000.0);
    rigidBody3DDensity->setTooltip(
        QStringLiteral("Uniform collider density in kg/m^3"));
    componentGroup.addProperty(rigidBody3DDensity);
    auto rigidBody3DLinearDamping = makeProp(
        QStringLiteral("component.rigidBody3D.linearDamping"),
        PropertyType::Float,
        static_cast<double>(
            impl_->physicsComponent_.settings().rigidBody3DLinearDamping),
        -79);
    rigidBody3DLinearDamping->setHardRange(0.0, 1.0);
    rigidBody3DLinearDamping->setTooltip(
        QStringLiteral("Linear velocity damping coefficient (0 to 1)"));
    componentGroup.addProperty(rigidBody3DLinearDamping);
    auto rigidBody3DAngularDamping = makeProp(
        QStringLiteral("component.rigidBody3D.angularDamping"),
        PropertyType::Float,
        static_cast<double>(
            impl_->physicsComponent_.settings().rigidBody3DAngularDamping),
        -78);
    rigidBody3DAngularDamping->setHardRange(0.0, 1.0);
    rigidBody3DAngularDamping->setTooltip(
        QStringLiteral("Angular velocity damping coefficient (0 to 1)"));
    componentGroup.addProperty(rigidBody3DAngularDamping);
    auto rigidBody3DGravityFactor = makeProp(
        QStringLiteral("component.rigidBody3D.gravityFactor"),
        PropertyType::Float,
        static_cast<double>(
            impl_->physicsComponent_.settings().rigidBody3DGravityFactor),
        -77);
    rigidBody3DGravityFactor->setHardRange(0.0, 2.0);
    rigidBody3DGravityFactor->setTooltip(
        QStringLiteral("Per-body gravity multiplier (0 to 2)"));
    componentGroup.addProperty(rigidBody3DGravityFactor);
    auto rigidBody3DCCD = makeProp(
        QStringLiteral("component.rigidBody3D.ccd"), PropertyType::Boolean,
        impl_->physicsComponent_.settings()
            .rigidBody3DContinuousCollisionDetection,
        -76);
    rigidBody3DCCD->setTooltip(QStringLiteral(
        "Use continuous collision detection for fast dynamic bodies"));
    componentGroup.addProperty(rigidBody3DCCD);
    auto rigidBody3DCollisionLayer = makeProp(
        QStringLiteral("component.rigidBody3D.collisionLayer"),
        PropertyType::Integer,
        static_cast<int>(impl_->physicsComponent_.settings()
                             .rigidBody3DCollisionLayer),
        -75);
    rigidBody3DCollisionLayer->setHardRange(0, 15);
    rigidBody3DCollisionLayer->setTooltip(
        QStringLiteral("Collision category (0 to 15)"));
    componentGroup.addProperty(rigidBody3DCollisionLayer);
    auto rigidBody3DCollisionMask = makeProp(
        QStringLiteral("component.rigidBody3D.collisionMask"),
        PropertyType::Integer,
        static_cast<int>(impl_->physicsComponent_.settings()
                             .rigidBody3DCollisionMask),
        -74);
    rigidBody3DCollisionMask->setHardRange(0, 65535);
    rigidBody3DCollisionMask->setTooltip(
        QStringLiteral("16-bit collision category mask"));
    componentGroup.addProperty(rigidBody3DCollisionMask);
    componentGroup.addProperty(makeProp(
        QStringLiteral("component.rigidBody3D.sensor"),
        PropertyType::Boolean,
        impl_->physicsComponent_.settings().rigidBody3DSensor,
        -73));
  }
  groups.push_back(std::move(componentGroup));

  if (!is3D()) {
    PropertyGroup rigidBody2DGroup(QStringLiteral("Rigid Body 2D"));
    auto collisionMass = makeProp(
        QStringLiteral("component.collision.mass"), PropertyType::Float,
        static_cast<double>(impl_->collisionMass_), -100);
    collisionMass->setDisplayLabel(QStringLiteral("Mass"));
    collisionMass->setTooltip(QStringLiteral(
        "Dynamic rigid body mass. Static and kinematic bodies ignore mass."));
    collisionMass->setHardRange(0.001, 1000000.0);
    collisionMass->setSoftRange(0.01, 100.0);
    collisionMass->setStep(0.1);
    rigidBody2DGroup.addProperty(collisionMass);
    auto collisionInertia = makeProp(
        QStringLiteral("component.collision.inertiaScale"),
        PropertyType::Float,
        static_cast<double>(impl_->collisionInertiaScale_), -99);
    collisionInertia->setDisplayLabel(QStringLiteral("Rotational Inertia"));
    collisionInertia->setTooltip(QStringLiteral(
        "Scale the shape-derived rotational inertia. Lower values rotate more easily."));
    collisionInertia->setHardRange(0.01, 10.0);
    collisionInertia->setSoftRange(0.1, 2.0);
    collisionInertia->setStep(0.01);
    rigidBody2DGroup.addProperty(collisionInertia);
    auto collisionFriction = makeProp(
        QStringLiteral("component.collision.friction"), PropertyType::Float,
        static_cast<double>(impl_->collisionFriction_), -98);
    collisionFriction->setDisplayLabel(QStringLiteral("Surface Friction"));
    collisionFriction->setTooltip(QStringLiteral(
        "Surface friction coefficient: 0 slides freely, 1 strongly resists sliding."));
    collisionFriction->setHardRange(0.0, 1.0);
    collisionFriction->setSoftRange(0.0, 1.0);
    collisionFriction->setStep(0.01);
    rigidBody2DGroup.addProperty(collisionFriction);
    auto fixedRotation = makeProp(
        QStringLiteral("component.collision.fixedRotation"),
        PropertyType::Boolean, impl_->collisionFixedRotation_, -97);
    fixedRotation->setDisplayLabel(QStringLiteral("Fixed Rotation"));
    fixedRotation->setTooltip(QStringLiteral(
        "Lock angular motion while this body is simulated."));
    rigidBody2DGroup.addProperty(fixedRotation);
    const auto& rigidBodyPhysicsSettings = impl_->physicsComponent_.settings();
    auto restitution = makeProp(
        QStringLiteral("physics.restitution"), PropertyType::Float,
        static_cast<double>(rigidBodyPhysicsSettings.restitution), -94);
    restitution->setDisplayLabel(QStringLiteral("Restitution"));
    restitution->setTooltip(
        QStringLiteral("Bounciness coefficient (0 to 1)"));
    restitution->setHardRange(0.0, 1.0);
    restitution->setSoftRange(0.0, 1.0);
    restitution->setStep(0.01);
    rigidBody2DGroup.addProperty(restitution);
    auto linearDamping = makeProp(
        QStringLiteral("physics.linearDamping"), PropertyType::Float,
        static_cast<double>(rigidBodyPhysicsSettings.linearDamping), -95);
    linearDamping->setDisplayLabel(QStringLiteral("Air Drag"));
    linearDamping->setHardRange(0.0, 50.0);
    linearDamping->setSoftRange(0.0, 10.0);
    linearDamping->setStep(0.1);
    rigidBody2DGroup.addProperty(linearDamping);
    auto angularDamping = makeProp(
        QStringLiteral("physics.angularDamping"), PropertyType::Float,
        static_cast<double>(rigidBodyPhysicsSettings.angularDamping), -94);
    angularDamping->setDisplayLabel(QStringLiteral("Angular Drag"));
    angularDamping->setHardRange(0.0, 50.0);
    angularDamping->setSoftRange(0.0, 10.0);
    angularDamping->setStep(0.1);
    rigidBody2DGroup.addProperty(angularDamping);
    auto gravityScale = makeProp(
        QStringLiteral("physics.gravityScale"), PropertyType::Float,
        static_cast<double>(rigidBodyPhysicsSettings.gravityScale), -93);
    gravityScale->setDisplayLabel(QStringLiteral("Gravity Scale"));
    gravityScale->setTooltip(QStringLiteral(
        "Per-layer multiplier for the composition gravity."));
    gravityScale->setHardRange(-10.0, 10.0);
    gravityScale->setSoftRange(-2.0, 2.0);
    gravityScale->setStep(0.01);
    rigidBody2DGroup.addProperty(gravityScale);
    groups.push_back(std::move(rigidBody2DGroup));

    PropertyGroup colliderGroup(QStringLiteral("Collider"));
    auto colliderShape = makeProp(
        QStringLiteral("component.collision.shape"), PropertyType::Integer,
        impl_->collisionShape_, 0);
    colliderShape->setDisplayLabel(QStringLiteral("Collider Shape"));
    colliderShape->setHardRange(0, 3);
    colliderShape->setStep(1);
    colliderShape->setTooltip(QStringLiteral(
        "0 = Auto, 1 = Rectangle, 2 = Circle, 3 = Polygon"));
    colliderGroup.addProperty(colliderShape);
    groups.push_back(std::move(colliderGroup));

    PropertyGroup collisionFilterGroup(QStringLiteral("Collision Filtering"));
    auto collideWithOthers = makeProp(
        QStringLiteral("component.collision.collideWithOthers"),
        PropertyType::Boolean, impl_->collisionWithOtherLayers_, 0);
    collideWithOthers->setDisplayLabel(
        QStringLiteral("Collide With Other Layers"));
    collisionFilterGroup.addProperty(collideWithOthers);
    auto selfCollision = makeProp(
        QStringLiteral("component.collision.selfCollision"),
        PropertyType::Boolean, impl_->collisionSelfEnabled_, 1);
    selfCollision->setDisplayLabel(QStringLiteral("Self Collision"));
    collisionFilterGroup.addProperty(selfCollision);
    auto collisionLayer = makeProp(
        QStringLiteral("component.collision.collisionLayer"),
        PropertyType::Integer, static_cast<int>(impl_->collisionLayer_), 2);
    collisionLayer->setDisplayLabel(QStringLiteral("Collision Layer"));
    collisionLayer->setHardRange(0, 15);
    collisionLayer->setTooltip(collisionCategoryOptionsTooltip(this));
    collisionFilterGroup.addProperty(collisionLayer);
    auto collisionMask = makeProp(
        QStringLiteral("component.collision.collisionMask"),
        PropertyType::Integer, static_cast<int>(impl_->collisionMask_), 3);
    collisionMask->setDisplayLabel(QStringLiteral("Collision Mask"));
    collisionMask->setTooltip(collisionCategoryOptionsTooltip(this));
    collisionMask->setHardRange(0, 65535);
    collisionFilterGroup.addProperty(collisionMask);
    groups.push_back(std::move(collisionFilterGroup));

    PropertyGroup softBodyGroup(QStringLiteral("Soft Body"));
    auto softBodyEnabled = makeProp(
        QStringLiteral("physics.softBody.enabled"), PropertyType::Boolean,
        impl_->softBodyPhysicsEnabled_, 0);
    softBodyEnabled->setDisplayLabel(QStringLiteral("Enabled"));
    softBodyEnabled->setTooltip(QStringLiteral(
        "Enable 2D simulation. Choose 2D Hair to use strands on a Shape layer."));
    softBodyGroup.addProperty(softBodyEnabled);
    auto hairMode = makeProp(
        QStringLiteral("component.softBody.hairMode"), PropertyType::Boolean,
        impl_->softBodyHairMode_, -1);
    hairMode->setDisplayLabel(QStringLiteral("2D Hair"));
    hairMode->setTooltip(QStringLiteral(
        "Simulate independent strands rooted along the top of the Shape bounds. "
        "Enable Soft Body to simulate the strands."));
    softBodyGroup.addProperty(hairMode);
    auto softBodyColumns = makeProp(
        QStringLiteral("component.softBody.gridColumns"),
        PropertyType::Integer, impl_->softBodyGridColumns_, 1);
    softBodyColumns->setDisplayLabel(QStringLiteral("Grid Columns / Strands"));
    softBodyColumns->setHardRange(2, 32);
    softBodyColumns->setSoftRange(2, 16);
    softBodyColumns->setStep(1.0);
    softBodyGroup.addProperty(softBodyColumns);
    auto softBodyRows = makeProp(
        QStringLiteral("component.softBody.gridRows"),
        PropertyType::Integer, impl_->softBodyGridRows_, 2);
    softBodyRows->setDisplayLabel(QStringLiteral("Grid Rows / Points per Strand"));
    softBodyRows->setHardRange(2, 32);
    softBodyRows->setSoftRange(2, 16);
    softBodyRows->setStep(1.0);
    softBodyGroup.addProperty(softBodyRows);
    auto softBodyStiffness = makeProp(
        QStringLiteral("component.softBody.stretchStiffness"),
        PropertyType::Float,
        static_cast<double>(impl_->softBodyGridStiffness_), 3);
    softBodyStiffness->setDisplayLabel(QStringLiteral("Stretch Stiffness"));
    softBodyStiffness->setHardRange(0.0, 1.0);
    softBodyStiffness->setSoftRange(0.0, 1.0);
    softBodyStiffness->setStep(0.01);
    softBodyGroup.addProperty(softBodyStiffness);
    auto softBodyShearStiffness = makeProp(
        QStringLiteral("component.softBody.shearStiffness"),
        PropertyType::Float,
        static_cast<double>(impl_->softBodyGridShearStiffness_), 4);
    softBodyShearStiffness->setDisplayLabel(QStringLiteral("Shear Stiffness"));
    softBodyShearStiffness->setHardRange(0.0, 1.0);
    softBodyShearStiffness->setSoftRange(0.0, 1.0);
    softBodyShearStiffness->setStep(0.01);
    softBodyGroup.addProperty(softBodyShearStiffness);
    auto softBodyBendStiffness = makeProp(
        QStringLiteral("component.softBody.bendStiffness"),
        PropertyType::Float,
        static_cast<double>(impl_->softBodyGridBendStiffness_), 5);
    softBodyBendStiffness->setDisplayLabel(QStringLiteral("Bend Stiffness"));
    softBodyBendStiffness->setHardRange(0.0, 1.0);
    softBodyBendStiffness->setSoftRange(0.0, 1.0);
    softBodyBendStiffness->setStep(0.01);
    softBodyGroup.addProperty(softBodyBendStiffness);
    auto softBodyPinTopRow = makeProp(
        QStringLiteral("component.softBody.pinTopRow"),
        PropertyType::Boolean, impl_->softBodyPinTopRow_, 6);
    softBodyPinTopRow->setDisplayLabel(QStringLiteral("Pin Top Row"));
    softBodyPinTopRow->setTooltip(QStringLiteral(
        "Keep every point along the top edge fixed to hang this grid as cloth."));
    softBodyGroup.addProperty(softBodyPinTopRow);
    auto softBodyTearingEnabled = makeProp(
        QStringLiteral("component.softBody.tearingEnabled"),
        PropertyType::Boolean, impl_->softBodyTearingEnabled_, 7);
    softBodyTearingEnabled->setDisplayLabel(QStringLiteral("Enable Tearing"));
    softBodyTearingEnabled->setTooltip(QStringLiteral(
        "Allow stretched grid constraints to break during simulation."));
    softBodyGroup.addProperty(softBodyTearingEnabled);
    auto softBodyMaxStrain = makeProp(
        QStringLiteral("component.softBody.maxStrain"), PropertyType::Float,
        static_cast<double>(impl_->softBodyMaxStrain_), 8);
    softBodyMaxStrain->setDisplayLabel(QStringLiteral("Tear Strain"));
    softBodyMaxStrain->setTooltip(QStringLiteral(
        "Stretch ratio that breaks a constraint when tearing is enabled."));
    softBodyMaxStrain->setHardRange(1.0, 10.0);
    softBodyMaxStrain->setSoftRange(1.0, 4.0);
    softBodyMaxStrain->setStep(0.05);
    softBodyGroup.addProperty(softBodyMaxStrain);
    auto softBodyAreaPreservation = makeProp(
        QStringLiteral("component.softBody.areaPreservationStiffness"),
        PropertyType::Float,
        static_cast<double>(impl_->softBodyAreaPreservationStiffness_), 9);
    softBodyAreaPreservation->setDisplayLabel(QStringLiteral("Area Preservation"));
    softBodyAreaPreservation->setTooltip(QStringLiteral(
        "Resist local triangle area changes in the grid. This preserves area; it does not inflate the shape, and is skipped while tearing is enabled."));
    softBodyAreaPreservation->setHardRange(0.0, 1.0);
    softBodyAreaPreservation->setSoftRange(0.0, 1.0);
    softBodyAreaPreservation->setStep(0.01);
    softBodyGroup.addProperty(softBodyAreaPreservation);
    groups.push_back(std::move(softBodyGroup));
  }

  PropertyGroup fluidGroup(QStringLiteral("Fluid"));
  auto fluidMode = makeProp(QStringLiteral("component.fluid.mode"),
                            PropertyType::Integer, impl_->fluidMode_, 0);
  fluidMode->setHardRange(0, 1);
  fluidMode->setTooltip(QStringLiteral("0 = Smoke / Ink, 1 = Liquid Container"));
  fluidGroup.addProperty(fluidMode);
  auto fluidGridWidth = makeProp(QStringLiteral("component.fluid.gridWidth"),
                                 PropertyType::Integer, impl_->fluidGridWidth_, 1);
  fluidGridWidth->setHardRange(8, 4096);
  fluidGroup.addProperty(fluidGridWidth);
  auto fluidGridHeight = makeProp(QStringLiteral("component.fluid.gridHeight"),
                                  PropertyType::Integer, impl_->fluidGridHeight_, 2);
  fluidGridHeight->setHardRange(8, 4096);
  fluidGroup.addProperty(fluidGridHeight);
  auto fluidViscosity = makeProp(QStringLiteral("component.fluid.viscosity"),
                                 PropertyType::Float,
                                 static_cast<double>(impl_->fluidViscosity_), 3);
  fluidViscosity->setHardRange(0.0, 1.0);
  fluidGroup.addProperty(fluidViscosity);
  auto fluidDiffusion = makeProp(QStringLiteral("component.fluid.diffusion"),
                                 PropertyType::Float,
                                 static_cast<double>(impl_->fluidDiffusion_), 4);
  fluidDiffusion->setHardRange(0.0, 1.0);
  fluidGroup.addProperty(fluidDiffusion);
  auto fluidBuoyancy = makeProp(QStringLiteral("component.fluid.buoyancy"),
                                PropertyType::Float,
                                static_cast<double>(impl_->fluidBuoyancy_), 5);
  fluidBuoyancy->setHardRange(-2.0, 2.0);
  fluidGroup.addProperty(fluidBuoyancy);
  auto fluidVorticity = makeProp(QStringLiteral("component.fluid.vorticity"),
                                 PropertyType::Float,
                                 static_cast<double>(impl_->fluidVorticity_), 6);
  fluidVorticity->setHardRange(0.0, 10.0);
  fluidGroup.addProperty(fluidVorticity);
  auto fluidIterations = makeProp(
      QStringLiteral("component.fluid.solverIterations"), PropertyType::Integer,
      impl_->fluidSolverIterations_, 7);
  fluidIterations->setHardRange(1, 256);
  fluidGroup.addProperty(fluidIterations);
  auto addSmokeFloat = [&](const QString& path, const float value,
                           const int priority, const double minimum,
                           const double maximum) {
    auto property = makeProp(path, PropertyType::Float,
                             static_cast<double>(value), priority);
    property->setHardRange(minimum, maximum);
    fluidGroup.addProperty(property);
  };
  addSmokeFloat(QStringLiteral("component.fluid.densityDissipationPerSecond"),
                impl_->fluidSmokeDensityDissipationPerSecond_, 8, 0.0, 10.0);
  addSmokeFloat(QStringLiteral("component.fluid.emitterTemperature"),
                impl_->fluidSmokeEmitterTemperature_, 9, 0.0, 10.0);
  addSmokeFloat(QStringLiteral("component.fluid.flameLifetimeSeconds"),
                impl_->fluidFlameLifetimeSeconds_, 10, 0.05, 10.0);
  addSmokeFloat(QStringLiteral("component.fluid.thermalBuoyancy"),
                impl_->fluidThermalBuoyancy_, 11, 0.0, 2.0);
  addSmokeFloat(QStringLiteral("component.fluid.temperatureDissipationPerSecond"),
                impl_->fluidTemperatureDissipationPerSecond_, 12, 0.0, 10.0);
  addSmokeFloat(QStringLiteral("component.fluid.emitterX"), impl_->fluidSmokeEmitterX_, 13, 0.0, 1.0);
  addSmokeFloat(QStringLiteral("component.fluid.emitterY"), impl_->fluidSmokeEmitterY_, 14, 0.0, 1.0);
  addSmokeFloat(QStringLiteral("component.fluid.emitterRadius"), impl_->fluidSmokeEmitterRadius_, 15, 0.0, 0.5);
  auto smokeEmitterCount = makeProp(
      QStringLiteral("component.fluid.emitterCount"), PropertyType::Integer,
      impl_->fluidSmokeEmitterCount_, 16);
  smokeEmitterCount->setHardRange(1, 64);
  fluidGroup.addProperty(smokeEmitterCount);
  addSmokeFloat(QStringLiteral("component.fluid.emitterDensity"), impl_->fluidSmokeEmitterDensity_, 17, 0.0, 20.0);
  addSmokeFloat(QStringLiteral("component.fluid.emitterVelocityX"), impl_->fluidSmokeEmitterVelocityX_, 18, -20.0, 20.0);
  addSmokeFloat(QStringLiteral("component.fluid.emitterVelocityY"), impl_->fluidSmokeEmitterVelocityY_, 19, -20.0, 20.0);
  fluidGroup.addProperty(makeProp(QStringLiteral("component.fluid.smokeColor"),
                                 PropertyType::Color,
                                 ArtifactCore::toQColor(impl_->fluidSmokeColor_),
                                 20));
  groups.push_back(std::move(fluidGroup));

  PropertyGroup liquidGroup(QStringLiteral("Liquid"));
  auto addLiquidFloat = [&](const QString& path, const float value,
                            const int priority, const double minimum,
                            const double maximum) {
    auto property = makeProp(path, PropertyType::Float,
                             static_cast<double>(value), priority);
    property->setHardRange(minimum, maximum);
    liquidGroup.addProperty(property);
  };
  addLiquidFloat(QStringLiteral("component.fluid.liquidFillAmount"),
                 impl_->liquidFillAmount_, 0, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidInflowRate"),
                 impl_->liquidInflowRate_, 1, 0.0, 10000.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidInflowWidth"),
                 impl_->liquidInflowWidth_, 2, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidInflowSpeed"),
                 impl_->liquidInflowSpeed_, 3, 0.0, 20.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidInflowPosition"),
                 impl_->liquidInflowPosition_, 4, 0.0, 1.0);
  auto liquidOpeningEdge = makeProp(
      QStringLiteral("component.fluid.liquidOpeningEdge"), PropertyType::Integer,
      impl_->liquidOpeningEdge_, 5);
  liquidOpeningEdge->setHardRange(-1, 511);
  liquidGroup.addProperty(liquidOpeningEdge);
  addLiquidFloat(QStringLiteral("component.fluid.liquidSpillCullMargin"),
                 impl_->liquidSpillCullMargin_, 6, 0.0, 1000000.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidGravity"),
                 impl_->liquidGravity_, 7, 0.0, 20.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidSurfaceTension"),
                 impl_->liquidSurfaceTension_, 8, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidParticleSpacing"),
                 impl_->liquidParticleSpacing_, 9, 0.025, 0.2);
  auto liquidSubsteps = makeProp(QStringLiteral("component.fluid.liquidSubsteps"),
                                 PropertyType::Integer, impl_->liquidSubsteps_, 10);
  liquidSubsteps->setHardRange(1, 8);
  liquidGroup.addProperty(liquidSubsteps);
  addLiquidFloat(QStringLiteral("component.fluid.liquidSurfaceOpacity"),
                 impl_->liquidSurfaceOpacity_, 11, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidEdgeOpacity"),
                 impl_->liquidEdgeOpacity_, 12, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidFoamAmount"),
                 impl_->liquidFoamAmount_, 13, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidContainerOpacity"),
                 impl_->liquidContainerOpacity_, 14, 0.0, 1.0);
  addLiquidFloat(QStringLiteral("component.fluid.liquidContainerWidth"),
                 impl_->liquidContainerWidth_, 15, 0.0, 64.0);
  liquidGroup.addProperty(makeProp(QStringLiteral("component.fluid.liquidColor"),
                                   PropertyType::Color,
                                   ArtifactCore::toQColor(impl_->liquidColor_), 16));
  liquidGroup.addProperty(makeProp(
      QStringLiteral("component.fluid.liquidFoamColor"), PropertyType::Color,
      ArtifactCore::toQColor(impl_->liquidFoamColor_), 17));
  groups.push_back(std::move(liquidGroup));

  // Joint component (layer-to-layer constraints). The routed setters,
  // descriptor settings and explicit persistence already existed; these
  // persistent properties seed the cache/rows so the Components surface,
  // evaluation reads and the viewport anchor editor share one source.
  PropertyGroup jointGroup(QStringLiteral("Joint"));
  auto jointType = makeProp(QStringLiteral("component.joint.type"),
                            PropertyType::Integer, impl_->jointType_, 0);
  jointType->setHardRange(0, 7);
  jointType->setTooltip(QStringLiteral(
      "0=Distance, 1=Pin, 2=Hinge, 3=Spring, 4=Rope, 5=Slider, 6=Wheel, 7=Weld"));
  jointGroup.addProperty(jointType);
  jointGroup.addProperty(makeProp(
      QStringLiteral("component.joint.targetLayer"), PropertyType::String,
      impl_->jointTargetLayerName_, 1));
  auto addJointFloat = [&](const QString& path, const float value,
                           const int priority, const double minimum,
                           const double maximum, bool animatable = false) {
    auto property = makeProp(path, PropertyType::Float,
                             static_cast<double>(value), priority);
    property->setHardRange(minimum, maximum);
    if (animatable) property->setAnimatable(true);
    jointGroup.addProperty(property);
  };
  addJointFloat(QStringLiteral("component.joint.ownerAnchorX"),
                impl_->jointOwnerAnchorX_, 2, -100000.0, 100000.0);
  addJointFloat(QStringLiteral("component.joint.ownerAnchorY"),
                impl_->jointOwnerAnchorY_, 3, -100000.0, 100000.0);
  addJointFloat(QStringLiteral("component.joint.targetAnchorX"),
                impl_->jointTargetAnchorX_, 4, -100000.0, 100000.0);
  addJointFloat(QStringLiteral("component.joint.targetAnchorY"),
                impl_->jointTargetAnchorY_, 5, -100000.0, 100000.0);
  addJointFloat(QStringLiteral("component.joint.length"),
                impl_->jointLength_, 6, 0.0, 100000.0, true);
  auto springEnabled = makeProp(
      QStringLiteral("component.joint.springEnabled"), PropertyType::Boolean,
      impl_->jointSpringEnabled_, 7);
  springEnabled->setAnimatable(true);
  springEnabled->setTooltip(QStringLiteral(
      "Enable the angular spring on hinges or the axial spring on sliders."));
  jointGroup.addProperty(springEnabled);
  addJointFloat(QStringLiteral("component.joint.stiffness"),
                impl_->jointStiffness_, 8, 0.0, 120.0, true);
  addJointFloat(QStringLiteral("component.joint.damping"),
                impl_->jointDamping_, 9, 0.0, 10.0, true);
  addJointFloat(QStringLiteral("component.joint.springTargetAngle"),
                impl_->jointSpringTargetAngle_, 10, -360.0, 360.0, true);
  auto angleLimitEnabled = makeProp(
      QStringLiteral("component.joint.angleLimitEnabled"),
      PropertyType::Boolean, impl_->jointAngleLimitEnabled_, 11);
  angleLimitEnabled->setAnimatable(true);
  jointGroup.addProperty(angleLimitEnabled);
  addJointFloat(QStringLiteral("component.joint.lowerAngle"),
                impl_->jointLowerAngle_, 12, -360.0, 360.0, true);
  addJointFloat(QStringLiteral("component.joint.upperAngle"),
                impl_->jointUpperAngle_, 13, -360.0, 360.0, true);
  addJointFloat(QStringLiteral("component.joint.axisX"),
                impl_->jointAxisX_, 14, -1.0, 1.0);
  addJointFloat(QStringLiteral("component.joint.axisY"),
                impl_->jointAxisY_, 15, -1.0, 1.0);
  auto linearLimitEnabled = makeProp(
      QStringLiteral("component.joint.linearLimitEnabled"),
      PropertyType::Boolean, impl_->jointLinearLimitEnabled_, 16);
  linearLimitEnabled->setAnimatable(true);
  jointGroup.addProperty(linearLimitEnabled);
  addJointFloat(QStringLiteral("component.joint.lowerLimit"),
                impl_->jointLowerLimit_, 17, -100000.0, 100000.0, true);
  addJointFloat(QStringLiteral("component.joint.upperLimit"),
                impl_->jointUpperLimit_, 18, -100000.0, 100000.0, true);
  auto motorEnabled = makeProp(QStringLiteral("component.joint.motorEnabled"),
                               PropertyType::Boolean,
                               impl_->jointMotorEnabled_, 19);
  motorEnabled->setAnimatable(true);
  jointGroup.addProperty(motorEnabled);
  addJointFloat(QStringLiteral("component.joint.motorSpeed"),
                impl_->jointMotorSpeed_, 20, -100000.0, 100000.0, true);
  addJointFloat(QStringLiteral("component.joint.motorForce"),
                impl_->jointMotorForce_, 21, 0.0, 1000000.0, true);
  addJointFloat(QStringLiteral("component.joint.breakForce"),
                impl_->jointBreakForce_, 22, 0.0, 1000000.0, true);
  addJointFloat(QStringLiteral("component.joint.breakTorque"),
                impl_->jointBreakTorque_, 23, 0.0, 1000000.0, true);
  jointGroup.addProperty(makeProp(
      QStringLiteral("component.joint.collideConnected"),
      PropertyType::Boolean, impl_->jointCollideConnected_, 24));
  groups.push_back(std::move(jointGroup));

  // Pyro component. Unlike the fluid component, the pyro settings are exposed
  // here as well: a PyroSimulation with default settings is an inert volume, so
  // the grid / source / combustion values have to be editable from the
  // Inspector rather than reachable only through setComponentDescriptorPropertyValue.
  PropertyGroup pyroGroup(QStringLiteral("Pyro"));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.enabled"), PropertyType::Boolean, impl_->pyroComponentEnabled_, 0));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.gridWidth"), PropertyType::Integer, impl_->pyroGridWidth_, 1));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.gridHeight"), PropertyType::Integer, impl_->pyroGridHeight_, 1));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.gridDepth"), PropertyType::Integer, impl_->pyroGridDepth_, 1));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.voxelSize"), PropertyType::Float, static_cast<double>(impl_->pyroVoxelSize_), 2));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.boundaryMode"), PropertyType::Integer, static_cast<int>(impl_->pyroBoundaryMode_), 3));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceDensity"), PropertyType::Float, static_cast<double>(impl_->pyroSourceDensity_), 4));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceTemperature"), PropertyType::Float, static_cast<double>(impl_->pyroSourceTemperature_), 5));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceFuel"), PropertyType::Float, static_cast<double>(impl_->pyroSourceFuel_), 6));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.dissipation"), PropertyType::Float, static_cast<double>(impl_->pyroDissipation_), 7));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.coolingRate"), PropertyType::Float, static_cast<double>(impl_->pyroCoolingRate_), 8));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.buoyancy"), PropertyType::Float, static_cast<double>(impl_->pyroBuoyancy_), 9));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.vorticity"), PropertyType::Float, static_cast<double>(impl_->pyroVorticity_), 10));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.pressureIterations"), PropertyType::Float, static_cast<double>(impl_->pyroPressureIterations_), 11));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.advectionClamp"), PropertyType::Float, static_cast<double>(impl_->pyroAdvectionClamp_), 12));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourcePositionX"), PropertyType::Float, static_cast<double>(impl_->pyroSourcePositionX_), 13));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourcePositionY"), PropertyType::Float, static_cast<double>(impl_->pyroSourcePositionY_), 14));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourcePositionZ"), PropertyType::Float, static_cast<double>(impl_->pyroSourcePositionZ_), 15));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceExtentX"), PropertyType::Float, static_cast<double>(impl_->pyroSourceExtentX_), 16));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceExtentY"), PropertyType::Float, static_cast<double>(impl_->pyroSourceExtentY_), 17));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceExtentZ"), PropertyType::Float, static_cast<double>(impl_->pyroSourceExtentZ_), 18));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceVelocityX"), PropertyType::Float, static_cast<double>(impl_->pyroSourceVelocityX_), 19));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceVelocityY"), PropertyType::Float, static_cast<double>(impl_->pyroSourceVelocityY_), 20));
  pyroGroup.addProperty(makeProp(QStringLiteral("component.pyro.sourceVelocityZ"), PropertyType::Float, static_cast<double>(impl_->pyroSourceVelocityZ_), 21));
  groups.push_back(std::move(pyroGroup));
  return groups;
}

} // namespace Artifact
