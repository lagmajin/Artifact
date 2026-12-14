module;
#include <algorithm>
#include <QUuid>
#include <cmath>
#include <iterator>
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
import Asset.Manager;
import Memory.SharedPtr;
import Utils.Id;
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
import Script.ArtifactScript;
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

namespace {
ArtifactLayerJsonFactory g_layerJsonFactory = nullptr;
std::mutex g_layerJsonFactoryMutex;

}

void setArtifactLayerJsonFactory(ArtifactLayerJsonFactory factory) {
  std::lock_guard lock(g_layerJsonFactoryMutex);
  g_layerJsonFactory = factory;
}

QJsonObject ArtifactAbstractLayer::toJson() const {

  QJsonObject obj;
  // Basic metadata
  obj["id"] = id().toString();
  obj["name"] = layerName();
  obj["layerNote"] = impl_->layerNote_;
  obj["type"] = static_cast<int>(LayerType::Unknown);
  // A nil parent id must serialize as an empty string: Id::toString() renders
  // the nil UUID as "00000000-...", which the project preflight would treat as
  // a real (unresolved) layer reference.
  const LayerID parentId = parentLayerId();
  obj["parentId"] = parentId.isNil() ? QString() : parentId.toString();
  obj["inPoint"] = (qint64)impl_->inPoint_.framePosition();
  obj["outPoint"] = (qint64)impl_->outPoint_.framePosition();
  obj["startTime"] = (qint64)impl_->startTime_.framePosition();
  obj["isVisible"] = isVisible();
  obj["is3D"] = is3D();
  QJsonObject twoPointFiveD;
  twoPointFiveD["enabled"] = impl_->twoPointFiveDEnabled_;
  twoPointFiveD["depth"] = impl_->twoPointFiveDDepth_;
  twoPointFiveD["cameraDistance"] = impl_->twoPointFiveDCameraDistance_;
  twoPointFiveD["depthOfFieldEnabled"] = impl_->twoPointFiveDDepthOfFieldEnabled_;
  twoPointFiveD["focusDepth"] = impl_->twoPointFiveDFocusDepth_;
  twoPointFiveD["focusRange"] = impl_->twoPointFiveDFocusRange_;
  twoPointFiveD["maxBlur"] = impl_->twoPointFiveDMaxBlur_;
  twoPointFiveD["motionBlurEnabled"] = impl_->twoPointFiveDMotionBlurEnabled_;
  twoPointFiveD["motionBlurShutterAngle"] = impl_->twoPointFiveDMotionBlurShutterAngle_;
  twoPointFiveD["motionBlurSamples"] = impl_->twoPointFiveDMotionBlurSamples_;
  obj["twoPointFiveD"] = twoPointFiveD;
  QJsonObject projection;
  projection["enabled"] = impl_->projectionEnabled_;
  projection["sourceLayerId"] = impl_->projectionSourceLayerId_;
  obj["projection"] = projection;
  obj["blendMode"] = static_cast<int>(layerBlendType());
  obj["isLocked"] = impl_->isLocked_;
  obj["isSelectionLocked"] = impl_->isSelectionLocked_;
  obj["isTransformLocked"] = impl_->isTransformLocked_;
  obj["isTimingLocked"] = impl_->isTimingLocked_;
  obj["isGuide"] = impl_->isGuide_;
  obj["isSolo"] = impl_->isSolo_;
  QJsonArray markersArray;
  for (const auto* marker : impl_->markers_) {
    if (marker) {
      markersArray.append(marker->toJson());
    }
  }
  obj["markers"] = markersArray;
  obj["layerCachePolicy"] = static_cast<int>(impl_->layerCachePolicy_);
  obj["isShy"] = impl_->isShy_;
  obj["labelColorIndex"] = impl_->labelColorIndex_;
  obj["opacity"] = static_cast<double>(impl_->opacity_);
  const auto& reveal = impl_->reveal_;
  QJsonObject revealObject{
      {QStringLiteral("version"), 1},
      {QStringLiteral("enabled"), reveal.enabled},
      {QStringLiteral("pattern"), reveal.pattern},
      {QStringLiteral("progress"), reveal.progress},
      {QStringLiteral("softness"), reveal.softness},
      {QStringLiteral("reverse"), reveal.reverse},
      {QStringLiteral("angle"), reveal.angle},
      {QStringLiteral("centerX"), reveal.centerX},
      {QStringLiteral("centerY"), reveal.centerY},
      {QStringLiteral("seed"), reveal.seed},
      {QStringLiteral("brushRadius"), impl_->revealBrushRadius_},
      {QStringLiteral("brushPreset"), impl_->revealBrushPreset_},
      {QStringLiteral("strokes"), impl_->revealStrokeData_},
      {QStringLiteral("timingPath"), impl_->revealTimingPath_},
      {QStringLiteral("supportPath"), impl_->revealSupportPath_},
      {QStringLiteral("timingAssetId"), impl_->revealTimingAsset_.toString()},
      {QStringLiteral("supportAssetId"), impl_->revealSupportAsset_.toString()}};
  if (impl_->revealProgress_) {
    const auto property = PropertySerializationBridge::serializeProperty(impl_->revealProgress_);
    revealObject[QStringLiteral("keyframes")] = property.keyframes;
    revealObject[QStringLiteral("expression")] = property.expression;
    revealObject[QStringLiteral("envelopes")] = property.envelopes;
  }
  obj[QStringLiteral("reveal")] = revealObject;

  if (impl_->timeRemapEffect_) {
    QJsonObject timeRemap;
    timeRemap["enabled"] = impl_->timeRemapEffect_->isEnabled();
    timeRemap["frameBlendMode"] = static_cast<int>(
        impl_->timeRemapEffect_->remap().frameBlendMode());
    timeRemap["frameBlendAmount"] = static_cast<double>(
        impl_->timeRemapEffect_->remap().frameBlendAmount());
    QJsonArray keys;
    for (const auto& key : impl_->timeRemapEffect_->remap().keyframes()) {
      QJsonObject entry;
      entry["outputTime"] = key.outputTime;
      entry["sourceTime"] = key.sourceTime;
      entry["interpolation"] = static_cast<int>(key.interpolation);
      entry["bezierHandleInX"] = key.bezierHandleInX;
      entry["bezierHandleInY"] = key.bezierHandleInY;
      entry["bezierHandleOutX"] = key.bezierHandleOutX;
      entry["bezierHandleOutY"] = key.bezierHandleOutY;
      keys.append(entry);
    }
    timeRemap["keys"] = keys;
    obj["timeRemap"] = timeRemap;
  }
  if (impl_->stopMotionSamplingEnabled_) {
    QJsonObject stopMotionSampling;
    stopMotionSampling["enabled"] = true;
    stopMotionSampling["frameRate"] = impl_->stopMotionSamplingFrameRate_;
    obj["stopMotionSampling"] = stopMotionSampling;
  }
  obj["effectEnvelope"] = layerEffectEnvelopeToJson(impl_->effectEnvelope_);
  if (!impl_->deformation2DData_.isEmpty()) {
    obj[QStringLiteral("deformation2D")] = impl_->deformation2DData_;
  }
  obj["animationLayers"] = impl_->animationLayers_.toJson();
  QJsonObject animationPropertyLayers;
  for (auto it = impl_->animationPropertyLayers_.constBegin();
       it != impl_->animationPropertyLayers_.constEnd(); ++it) {
    animationPropertyLayers[it.key()] = it.value().toJson();
  }
  obj["animationPropertyLayers"] = animationPropertyLayers;
  const QJsonObject modulation = serializeLayerModulationRouter(
      impl_->modulationRouter_);
  if (!modulation.isEmpty()) {
    obj[QStringLiteral("modulation")] = modulation;
  }
  if (!impl_->automationClipInstances_.empty()) {
    QJsonArray clips;
    for (const auto& instance : impl_->automationClipInstances_) {
      clips.append(ArtifactCore::automationClipInstanceToJson(instance));
    }
    obj[QStringLiteral("automationClipInstances")] = clips;
  }

  // Mattes
  QJsonArray mattesArr;
  for (const auto &matte : impl_->maskMatteState_.mattes()) {
    mattesArr.append(QJsonValue(matte.toJson()));
  }
  obj["mattes"] = mattesArr;

  obj["transform"] = serializeLayerTransform(transform3D());

  // Modifiers and effects
  QJsonArray modifiersArr;
  for (const auto &modifier : getModifiers()) {
    if (!modifier) {
      continue;
    }
    modifiersArr.append(serializeLayerModifier(*modifier));
  }
  obj["modifiers"] = modifiersArr;

  QJsonArray effectsArr;
  for (const auto &eff : getEffects()) {
    if (!eff)
      continue;
    QJsonObject eobj;
    eobj["id"] = eff->effectID().toQString();
    eobj["displayName"] = eff->displayName().toQString();
    eobj["enabled"] = eff->isEnabled();
    eobj["pipelineStage"] = static_cast<int>(eff->pipelineStage());

    QJsonArray propsArr;
    auto props = eff->getProperties();
    for (const auto &p : props) {
      QJsonObject pobj;
      pobj["name"] = p.getName();
      pobj["type"] = static_cast<int>(p.getType());
      // Serialize value depending on type
      switch (p.getType()) {
      case ArtifactCore::PropertyType::Float:
      case ArtifactCore::PropertyType::Integer:
      case ArtifactCore::PropertyType::Boolean:
      case ArtifactCore::PropertyType::String:
        pobj["value"] = QJsonValue::fromVariant(p.getValue());
        break;
      case ArtifactCore::PropertyType::Color: {
        QColor c = p.getColorValue();
        QJsonObject col;
        col["r"] = c.redF();
        col["g"] = c.greenF();
        col["b"] = c.blueF();
        col["a"] = c.alphaF();
        pobj["value"] = col;
        break;
      }
      default:
        pobj["value"] = QJsonValue();
        break;
      }
      if (const auto editable = eff->editableProperty(p.getName())) {
        const auto serialized =
            ArtifactCore::PropertySerializationBridge::serializeProperty(editable);
        if (!serialized.expression.isEmpty()) {
          pobj["expression"] = serialized.expression;
        }
        if (!serialized.keyframes.isEmpty()) {
          pobj["keyframes"] = serialized.keyframes;
        }
        if (!serialized.envelopes.isEmpty()) {
          pobj["envelopes"] = serialized.envelopes;
        }
      }
      propsArr.append(pobj);
    }
    eobj["properties"] = propsArr;
    effectsArr.append(eobj);
  }
  obj["effects"] = effectsArr;
  obj["isAdjustment"] = impl_->isAdjustmentLayer_;
  QJsonObject physicsObj = impl_->physicsComponent_.settings().toJson();
  physicsObj[QStringLiteral("collisionOwnsPhysicsEnable")] =
      impl_->collisionOwnsPhysicsEnable_;
  physicsObj[QStringLiteral("cloneInitialVelocityY")] =
      static_cast<double>(impl_->clonePhysicsInitialVelocityY_);
  physicsObj[QStringLiteral("cloneMaxBounces")] = impl_->clonePhysicsMaxBounces_;
  physicsObj[QStringLiteral("rigidBody2DImpulseX")] =
      static_cast<double>(impl_->rigidBody2DImpulseX_);
  physicsObj[QStringLiteral("rigidBody2DImpulseY")] =
      static_cast<double>(impl_->rigidBody2DImpulseY_);
  {
    QJsonObject animated;
    const auto serializeImpulseChannel = [&animated, this](
        const QString& path) {
      const auto channel = getProperty(path);
      if (!channel) return;
      const auto serialized =
          ArtifactCore::PropertySerializationBridge::serializeProperty(channel);
      if (serialized.keyframes.isEmpty() && serialized.expression.isEmpty() &&
          serialized.envelopes.isEmpty()) {
        return;
      }
      animated[path] = QJsonObject{
          {QStringLiteral("keyframes"), serialized.keyframes},
          {QStringLiteral("expression"), serialized.expression},
          {QStringLiteral("envelopes"), serialized.envelopes}};
    };
    serializeImpulseChannel(QStringLiteral("physics.impulse.x"));
    serializeImpulseChannel(QStringLiteral("physics.impulse.y"));
    if (!animated.isEmpty()) {
      physicsObj[QStringLiteral("rigidBody2DImpulseAnimatedProperties")] =
          animated;
    }
  }
  obj["physics"] = physicsObj;
  // Keep legacy aliases for projects/readers that predate the nested form.
  obj[QStringLiteral("clonePhysicsInitialVelocityY")] =
      static_cast<double>(impl_->clonePhysicsInitialVelocityY_);
  obj[QStringLiteral("clonePhysicsMaxBounces")] =
      impl_->clonePhysicsMaxBounces_;
  obj["softBodyHairMode"] = impl_->softBodyHairMode_;
  obj["softBodyPhysicsEnabled"] = impl_->softBodyPhysicsEnabled_;
  obj["softBodyGridColumns"] = impl_->softBodyGridColumns_;
  obj["softBodyGridRows"] = impl_->softBodyGridRows_;
  obj["softBodyGridStiffness"] =
      static_cast<double>(impl_->softBodyGridStiffness_);
  obj["softBodyGridShearStiffness"] =
      static_cast<double>(impl_->softBodyGridShearStiffness_);
  obj["softBodyGridBendStiffness"] =
      static_cast<double>(impl_->softBodyGridBendStiffness_);
  obj["softBodyPinTopRow"] = impl_->softBodyPinTopRow_;
  obj["softBodyTearingEnabled"] = impl_->softBodyTearingEnabled_;
  obj["softBodyMaxStrain"] =
      static_cast<double>(impl_->softBodyMaxStrain_);
  obj["softBodyAreaPreservationStiffness"] =
      static_cast<double>(impl_->softBodyAreaPreservationStiffness_);
  obj["cloth3DPhysicsEnabled"] = impl_->cloth3DPhysicsEnabled_;
  obj["materialPhysicsEnabled"] = impl_->materialPhysicsEnabled_;
  obj["materialPhysicsPreset"] = impl_->materialPhysicsPreset_;
  QJsonObject motionObj;
  motionObj["enabled"] = impl_->motionDynamicsEnabled_;
  motionObj["mode"] = impl_->motionDynamicsMode_;
  motionObj["stiffness"] = static_cast<double>(impl_->motionDynamicsStiffness_);
  motionObj["damping"] = static_cast<double>(impl_->motionDynamicsDamping_);
  motionObj["mass"] = static_cast<double>(impl_->motionDynamicsMass_);
  motionObj["lagTau"] = static_cast<double>(impl_->motionDynamicsLagTau_);
  motionObj["clampOvershoot"] = impl_->motionDynamicsClampOvershoot_;
  motionObj["overshootLimit"] = static_cast<double>(impl_->motionDynamicsOvershootLimit_);
  obj["motion"] = motionObj;
  QJsonObject orbitObj;
  orbitObj["enabled"] = impl_->celestialOrbit_.enabled;
  orbitObj["orientToVelocity"] = impl_->celestialOrbit_.orientToVelocity;
  orbitObj["semiMajorAxis"] = static_cast<double>(impl_->celestialOrbit_.semiMajorAxis);
  orbitObj["eccentricity"] = static_cast<double>(impl_->celestialOrbit_.eccentricity);
  orbitObj["inclination"] = static_cast<double>(impl_->celestialOrbit_.inclination);
  orbitObj["ascendingNode"] = static_cast<double>(impl_->celestialOrbit_.ascendingNode);
  orbitObj["argumentOfPeriapsis"] = static_cast<double>(impl_->celestialOrbit_.argumentOfPeriapsis);
  orbitObj["period"] = static_cast<double>(impl_->celestialOrbit_.period);
  orbitObj["phase"] = static_cast<double>(impl_->celestialOrbit_.phase);
  orbitObj["direction"] = static_cast<double>(impl_->celestialOrbit_.direction);
  orbitObj["spin"] = static_cast<double>(impl_->celestialOrbit_.spin);
  orbitObj["centerX"] = static_cast<double>(impl_->celestialOrbit_.centerX);
  orbitObj["centerY"] = static_cast<double>(impl_->celestialOrbit_.centerY);
  orbitObj["centerZ"] = static_cast<double>(impl_->celestialOrbit_.centerZ);
  obj["orbit"] = orbitObj;
  // The orbit parameters are animatable, so their curves have to survive a
  // save/load round trip the same way the Reveal progress channel does.
  {
    QJsonObject animated;
    for (std::size_t index = 0; index < kCelestialOrbitAnimatedPathCount;
         ++index) {
      const auto channel = getProperty(
          QString::fromLatin1(kCelestialOrbitAnimatedPaths[index]));
      if (!channel) continue;
      const auto serialized =
          ArtifactCore::PropertySerializationBridge::serializeProperty(channel);
      if (serialized.keyframes.isEmpty() && serialized.expression.isEmpty() &&
          serialized.envelopes.isEmpty()) {
        continue;
      }
      QJsonObject entry;
      entry["keyframes"] = serialized.keyframes;
      entry["expression"] = serialized.expression;
      entry["envelopes"] = serialized.envelopes;
      animated[QString::fromLatin1(kCelestialOrbitAnimatedPaths[index])] = entry;
    }
    if (!animated.isEmpty()) {
      obj["orbit.animatedProperties"] = animated;
    }
  }
  {
    const QString path = QStringLiteral("component.collision.bodyType");
    const auto channel = getProperty(path);
    if (channel) {
      const auto serialized =
          ArtifactCore::PropertySerializationBridge::serializeProperty(channel);
      if (!serialized.keyframes.isEmpty() || !serialized.expression.isEmpty() ||
          !serialized.envelopes.isEmpty()) {
        QJsonObject animated;
        animated[QStringLiteral("keyframes")] = serialized.keyframes;
        animated[QStringLiteral("expression")] = serialized.expression;
        animated[QStringLiteral("envelopes")] = serialized.envelopes;
        obj[QStringLiteral("collision.animatedProperties")] = animated;
      }
    }
  }
  QJsonObject fractureObj;
  fractureObj["enabled"] = impl_->fractureEnabled_;
  fractureObj["preset"] = impl_->fracturePreset_;
  fractureObj["pattern"] = impl_->fracturePattern_;
  fractureObj["crackThreshold"] = static_cast<double>(impl_->fractureCrackThreshold_);
  fractureObj["shatterThreshold"] = static_cast<double>(impl_->fractureShatterThreshold_);
  fractureObj["shardCount"] = impl_->fractureShardCount_;
  fractureObj["shardDamping"] = static_cast<double>(impl_->fractureShardDamping_);
  fractureObj["shardGravity"] = static_cast<double>(impl_->fractureShardGravity_);
  fractureObj["impactSensitivity"] = static_cast<double>(impl_->fractureImpactSensitivity_);
  fractureObj["preGenerate"] = impl_->fracturePreGenerate_;
  fractureObj["triggerFrame"] = static_cast<qint64>(impl_->fractureTriggerFrame_);
  obj["fracture"] = fractureObj;
  QJsonObject trailObj;
  trailObj["enabled"] = impl_->motionTrailEnabled_;
  trailObj["length"] = impl_->motionTrailLength_;
  trailObj["fade"] = static_cast<double>(impl_->motionTrailFade_);
  trailObj["width"] = static_cast<double>(impl_->motionTrailWidth_);
  obj["trail"] = trailObj;
  QJsonObject fragmentAppearanceObj;
  fragmentAppearanceObj["velocityStretchEnabled"] =
      impl_->fragmentVelocityStretchEnabled_;
  fragmentAppearanceObj["velocityStretchStrength"] =
      static_cast<double>(impl_->fragmentVelocityStretchStrength_);
  fragmentAppearanceObj["velocityStretchMax"] =
      static_cast<double>(impl_->fragmentVelocityStretchMax_);
  fragmentAppearanceObj["colorVariationEnabled"] =
      impl_->fragmentColorVariationEnabled_;
  fragmentAppearanceObj["colorVariation"] =
      static_cast<double>(impl_->fragmentColorVariation_);
  fragmentAppearanceObj["clonerOutputEnabled"] =
      impl_->fragmentClonerOutputEnabled_;
  fragmentAppearanceObj["clonerOutputCount"] =
      impl_->fragmentClonerOutputCount_;
  fragmentAppearanceObj["clonerOutputSpacingX"] =
      static_cast<double>(impl_->fragmentClonerOutputSpacingX_);
  fragmentAppearanceObj["clonerOutputSpacingY"] =
      static_cast<double>(impl_->fragmentClonerOutputSpacingY_);
  fragmentAppearanceObj["clonerOutputTimeOffsetFrames"] =
      static_cast<double>(impl_->fragmentClonerOutputTimeOffsetFrames_);
  obj["fragmentAppearance"] = fragmentAppearanceObj;
  QJsonObject componentsObj;
  componentsObj["scriptEnabled"] = impl_->scriptComponentEnabled_;
  componentsObj["clonerEnabled"] = impl_->clonerComponentEnabled_;
  componentsObj["layoutEnabled"] = impl_->layoutComponentEnabled_;
  componentsObj["collisionEnabled"] = impl_->collisionComponentEnabled_;
  componentsObj["collisionBodyType"] = impl_->collisionBodyType_;
  componentsObj["collisionWithOtherLayers"] =
      impl_->collisionWithOtherLayers_;
  componentsObj["collisionSelfEnabled"] = impl_->collisionSelfEnabled_;
  componentsObj["collisionLayer"] =
      static_cast<int>(impl_->collisionLayer_);
  componentsObj["collisionMask"] =
      static_cast<int>(impl_->collisionMask_);
  componentsObj["collisionShape"] = impl_->collisionShape_;
  componentsObj["collisionMass"] =
      static_cast<double>(impl_->collisionMass_);
  componentsObj["collisionFriction"] =
      static_cast<double>(impl_->collisionFriction_);
  componentsObj["collisionInertiaScale"] =
      static_cast<double>(impl_->collisionInertiaScale_);
  componentsObj["collisionFixedRotation"] =
      impl_->collisionFixedRotation_;
  componentsObj["collisionWidth"] =
      static_cast<double>(impl_->collisionWidth_);
  componentsObj["collisionHeight"] =
      static_cast<double>(impl_->collisionHeight_);
  componentsObj["collisionRadius"] =
      static_cast<double>(impl_->collisionRadius_);
  componentsObj["collisionOffsetX"] =
      static_cast<double>(impl_->collisionOffsetX_);
  componentsObj["collisionOffsetY"] =
      static_cast<double>(impl_->collisionOffsetY_);
  componentsObj["collisionFloorY"] =
      static_cast<double>(impl_->collisionFloorY_);
  componentsObj["collisionCompositionBounds"] =
      impl_->collisionCompositionBounds_;
  componentsObj["collisionDisplayColor"] =
      impl_->collisionDisplayColor_.name(QColor::HexArgb);
  componentsObj["jointEnabled"] = impl_->jointComponentEnabled_;
  componentsObj["jointType"] = impl_->jointType_;
  componentsObj["jointTargetLayer"] = impl_->jointTargetLayerName_;
  componentsObj["jointTargetAnchorY"] = impl_->jointTargetAnchorY_;
  componentsObj["jointTargetAnchorX"] = impl_->jointTargetAnchorX_;
  componentsObj["jointOwnerAnchorY"] = impl_->jointOwnerAnchorY_;
  componentsObj["jointOwnerAnchorX"] = impl_->jointOwnerAnchorX_;
  componentsObj["jointLength"] =
      static_cast<double>(impl_->jointLength_);
  componentsObj["jointStiffness"] =
      static_cast<double>(impl_->jointStiffness_);
  componentsObj["jointDamping"] =
      static_cast<double>(impl_->jointDamping_);
  componentsObj["jointSpringEnabled"] = impl_->jointSpringEnabled_;
  componentsObj["jointSpringTargetAngle"] =
      static_cast<double>(impl_->jointSpringTargetAngle_);
  componentsObj["jointAngleLimitEnabled"] = impl_->jointAngleLimitEnabled_;
  componentsObj["jointLowerAngle"] = static_cast<double>(impl_->jointLowerAngle_);
  componentsObj["jointUpperAngle"] = static_cast<double>(impl_->jointUpperAngle_);
  componentsObj["jointAxisX"] = static_cast<double>(impl_->jointAxisX_);
  componentsObj["jointAxisY"] = static_cast<double>(impl_->jointAxisY_);
  componentsObj["jointLinearLimitEnabled"] = impl_->jointLinearLimitEnabled_;
  componentsObj["jointLowerLimit"] = static_cast<double>(impl_->jointLowerLimit_);
  componentsObj["jointUpperLimit"] = static_cast<double>(impl_->jointUpperLimit_);
  componentsObj["jointMotorEnabled"] = impl_->jointMotorEnabled_;
  componentsObj["jointMotorSpeed"] = static_cast<double>(impl_->jointMotorSpeed_);
  componentsObj["jointMotorForce"] = static_cast<double>(impl_->jointMotorForce_);
  componentsObj["jointBreakForce"] = static_cast<double>(impl_->jointBreakForce_);
  componentsObj["jointBreakTorque"] = static_cast<double>(impl_->jointBreakTorque_);
  componentsObj["jointCollideConnected"] = impl_->jointCollideConnected_;
  componentsObj["crowdEnabled"] = impl_->crowdComponentEnabled_;
  componentsObj["crowdCohesion"] =
      static_cast<double>(impl_->crowdCohesion_);
  componentsObj["crowdSeparation"] =
      static_cast<double>(impl_->crowdSeparation_);
  componentsObj["crowdAlignment"] =
      static_cast<double>(impl_->crowdAlignment_);
  componentsObj["crowdMaxSpeed"] =
      static_cast<double>(impl_->crowdMaxSpeed_);
  componentsObj["crowdJitter"] =
      static_cast<double>(impl_->crowdJitter_);
  componentsObj["particleEmitterEnabled"] =
      impl_->particleEmitterComponentEnabled_;
  componentsObj["particleEmitterCount"] = impl_->particleEmitterCount_;
  componentsObj["particleEmitterSpeed"] =
      static_cast<double>(impl_->particleEmitterSpeed_);
  componentsObj["particleEmitterLifetime"] =
      static_cast<double>(impl_->particleEmitterLifetime_);
  componentsObj["fluidEnabled"] = impl_->fluidComponentEnabled_;
  componentsObj["fluidMode"] = impl_->fluidMode_;
  componentsObj["fluidGridWidth"] = impl_->fluidGridWidth_;
  componentsObj["fluidGridHeight"] = impl_->fluidGridHeight_;
  componentsObj["fluidViscosity"] = static_cast<double>(impl_->fluidViscosity_);
  componentsObj["fluidDiffusion"] = static_cast<double>(impl_->fluidDiffusion_);
  componentsObj["fluidBuoyancy"] = static_cast<double>(impl_->fluidBuoyancy_);
  componentsObj["fluidVorticity"] = static_cast<double>(impl_->fluidVorticity_);
  componentsObj["fluidSolverIterations"] = impl_->fluidSolverIterations_;
  componentsObj["fluidSmokeDensityDissipationPerSecond"] =
      static_cast<double>(impl_->fluidSmokeDensityDissipationPerSecond_);
  componentsObj["fluidSmokeEmitterTemperature"] =
      static_cast<double>(impl_->fluidSmokeEmitterTemperature_);
  componentsObj["fluidFlameLifetimeSeconds"] =
      static_cast<double>(impl_->fluidFlameLifetimeSeconds_);
  componentsObj["fluidThermalBuoyancy"] =
      static_cast<double>(impl_->fluidThermalBuoyancy_);
  componentsObj["fluidTemperatureDissipationPerSecond"] =
      static_cast<double>(impl_->fluidTemperatureDissipationPerSecond_);
  componentsObj["fluidSmokeEmitterX"] = static_cast<double>(impl_->fluidSmokeEmitterX_);
  componentsObj["fluidSmokeEmitterY"] = static_cast<double>(impl_->fluidSmokeEmitterY_);
  componentsObj["fluidSmokeEmitterRadius"] = static_cast<double>(impl_->fluidSmokeEmitterRadius_);
  componentsObj["fluidSmokeEmitterCount"] = impl_->fluidSmokeEmitterCount_;
  componentsObj["fluidSmokeEmitterDensity"] = static_cast<double>(impl_->fluidSmokeEmitterDensity_);
  componentsObj["fluidSmokeEmitterVelocityX"] = static_cast<double>(impl_->fluidSmokeEmitterVelocityX_);
  componentsObj["fluidSmokeEmitterVelocityY"] = static_cast<double>(impl_->fluidSmokeEmitterVelocityY_);
  QJsonObject fluidSmokeColorObj;
  fluidSmokeColorObj["r"] = impl_->fluidSmokeColor_.r();
  fluidSmokeColorObj["g"] = impl_->fluidSmokeColor_.g();
  fluidSmokeColorObj["b"] = impl_->fluidSmokeColor_.b();
  fluidSmokeColorObj["a"] = impl_->fluidSmokeColor_.a();
  componentsObj["fluidSmokeColor"] = fluidSmokeColorObj;
  componentsObj["liquidFillAmount"] =
      static_cast<double>(impl_->liquidFillAmount_);
  componentsObj["liquidInflowRate"] =
      static_cast<double>(impl_->liquidInflowRate_);
  componentsObj["liquidInflowWidth"] =
      static_cast<double>(impl_->liquidInflowWidth_);
  componentsObj["liquidInflowSpeed"] =
      static_cast<double>(impl_->liquidInflowSpeed_);
  componentsObj["liquidInflowPosition"] =
      static_cast<double>(impl_->liquidInflowPosition_);
  componentsObj["liquidOpeningEdge"] = impl_->liquidOpeningEdge_;
  componentsObj["liquidSpillCullMargin"] =
      static_cast<double>(impl_->liquidSpillCullMargin_);
  componentsObj["liquidGravity"] =
      static_cast<double>(impl_->liquidGravity_);
  componentsObj["liquidSurfaceTension"] =
      static_cast<double>(impl_->liquidSurfaceTension_);
  componentsObj["liquidParticleSpacing"] =
      static_cast<double>(impl_->liquidParticleSpacing_);
  componentsObj["liquidSubsteps"] = impl_->liquidSubsteps_;
  componentsObj["liquidSurfaceOpacity"] =
      static_cast<double>(impl_->liquidSurfaceOpacity_);
  componentsObj["liquidEdgeOpacity"] =
      static_cast<double>(impl_->liquidEdgeOpacity_);
  componentsObj["liquidFoamAmount"] =
      static_cast<double>(impl_->liquidFoamAmount_);
  componentsObj["liquidContainerOpacity"] =
      static_cast<double>(impl_->liquidContainerOpacity_);
  componentsObj["liquidContainerWidth"] =
      static_cast<double>(impl_->liquidContainerWidth_);
  QJsonObject liquidColorObj;
  liquidColorObj["r"] = impl_->liquidColor_.r();
  liquidColorObj["g"] = impl_->liquidColor_.g();
  liquidColorObj["b"] = impl_->liquidColor_.b();
  liquidColorObj["a"] = impl_->liquidColor_.a();
  componentsObj["liquidColor"] = liquidColorObj;
  QJsonObject liquidFoamColorObj;
  liquidFoamColorObj["r"] = impl_->liquidFoamColor_.r();
  liquidFoamColorObj["g"] = impl_->liquidFoamColor_.g();
  liquidFoamColorObj["b"] = impl_->liquidFoamColor_.b();
  liquidFoamColorObj["a"] = impl_->liquidFoamColor_.a();
  componentsObj["liquidFoamColor"] = liquidFoamColorObj;
  componentsObj["pyroEnabled"] = impl_->pyroComponentEnabled_;
  componentsObj["pyroGridWidth"] = impl_->pyroGridWidth_;
  componentsObj["pyroGridHeight"] = impl_->pyroGridHeight_;
  componentsObj["pyroGridDepth"] = impl_->pyroGridDepth_;
  componentsObj["pyroVoxelSize"] = static_cast<double>(impl_->pyroVoxelSize_);
  componentsObj["pyroSourceDensity"] =
      static_cast<double>(impl_->pyroSourceDensity_);
  componentsObj["pyroSourceTemperature"] =
      static_cast<double>(impl_->pyroSourceTemperature_);
  componentsObj["pyroSourceFuel"] = static_cast<double>(impl_->pyroSourceFuel_);
  componentsObj["pyroDissipation"] = static_cast<double>(impl_->pyroDissipation_);
  componentsObj["pyroCoolingRate"] = static_cast<double>(impl_->pyroCoolingRate_);
  componentsObj["pyroBuoyancy"] = static_cast<double>(impl_->pyroBuoyancy_);
  componentsObj["pyroVorticity"] = static_cast<double>(impl_->pyroVorticity_);
  componentsObj["pyroPressureIterations"] =
      static_cast<double>(impl_->pyroPressureIterations_);
  componentsObj["pyroAdvectionClamp"] =
      static_cast<double>(impl_->pyroAdvectionClamp_);
  componentsObj["pyroBoundaryMode"] =
      static_cast<int>(impl_->pyroBoundaryMode_);
  componentsObj["pyroSourcePositionX"] =
      static_cast<double>(impl_->pyroSourcePositionX_);
  componentsObj["pyroSourcePositionY"] =
      static_cast<double>(impl_->pyroSourcePositionY_);
  componentsObj["pyroSourcePositionZ"] =
      static_cast<double>(impl_->pyroSourcePositionZ_);
  componentsObj["pyroSourceExtentX"] = static_cast<double>(impl_->pyroSourceExtentX_);
  componentsObj["pyroSourceExtentY"] = static_cast<double>(impl_->pyroSourceExtentY_);
  componentsObj["pyroSourceExtentZ"] = static_cast<double>(impl_->pyroSourceExtentZ_);
  componentsObj["pyroSourceVelocityX"] =
      static_cast<double>(impl_->pyroSourceVelocityX_);
  componentsObj["pyroSourceVelocityY"] =
      static_cast<double>(impl_->pyroSourceVelocityY_);
  componentsObj["pyroSourceVelocityZ"] =
      static_cast<double>(impl_->pyroSourceVelocityZ_);
  componentsObj["layoutMode"] = impl_->layoutMode_;
  componentsObj["layoutAnchorMode"] = impl_->layoutAnchorMode_;
  componentsObj["layoutHorizontalPin"] = impl_->layoutHorizontalPin_;
  componentsObj["layoutVerticalPin"] = impl_->layoutVerticalPin_;
  componentsObj["layoutScaleMode"] = impl_->layoutScaleMode_;
  componentsObj["layoutResponsiveEnabled"] = impl_->layoutResponsiveEnabled_;
  componentsObj["layoutResponsiveOffsetX"] = static_cast<double>(impl_->layoutResponsiveOffsetX_);
  componentsObj["layoutResponsiveOffsetY"] = static_cast<double>(impl_->layoutResponsiveOffsetY_);
  componentsObj["layoutSafeAreaEnabled"] = impl_->layoutSafeAreaEnabled_;
  componentsObj["layoutSafeAreaPaddingX"] = static_cast<double>(impl_->layoutSafeAreaPaddingX_);
  componentsObj["layoutSafeAreaPaddingY"] = static_cast<double>(impl_->layoutSafeAreaPaddingY_);
  componentsObj["layoutStackDirection"] = impl_->layoutStackDirection_;
  componentsObj["layoutGap"] = static_cast<double>(impl_->layoutGap_);
  componentsObj["layoutMaxPerRow"] = impl_->layoutMaxPerRow_;
  componentsObj["clonerMode"] = impl_->clonerMode_;
  componentsObj["clonerCloneCount"] = impl_->clonerCloneCount_;
  componentsObj["clonerOffsetX"] = static_cast<double>(impl_->clonerOffsetX_);
  componentsObj["clonerOffsetY"] = static_cast<double>(impl_->clonerOffsetY_);
  componentsObj["clonerOffsetZ"] = static_cast<double>(impl_->clonerOffsetZ_);
  componentsObj["clonerJitterX"] = static_cast<double>(impl_->clonerJitterX_);
  componentsObj["clonerJitterY"] = static_cast<double>(impl_->clonerJitterY_);
  componentsObj["clonerJitterZ"] = static_cast<double>(impl_->clonerJitterZ_);
  componentsObj["clonerSeed"] = impl_->clonerSeed_;
  componentsObj["clonerColumns"] = impl_->clonerColumns_;
  componentsObj["clonerRows"] = impl_->clonerRows_;
  componentsObj["clonerDepth"] = impl_->clonerDepth_;
  componentsObj["clonerSpacingX"] = static_cast<double>(impl_->clonerSpacingX_);
  componentsObj["clonerSpacingY"] = static_cast<double>(impl_->clonerSpacingY_);
  componentsObj["clonerSpacingZ"] = static_cast<double>(impl_->clonerSpacingZ_);
  componentsObj["clonerRadialCount"] = impl_->clonerRadialCount_;
  componentsObj["clonerRadius"] = static_cast<double>(impl_->clonerRadius_);
  componentsObj["clonerStartAngle"] = static_cast<double>(impl_->clonerStartAngle_);
  componentsObj["clonerEndAngle"] = static_cast<double>(impl_->clonerEndAngle_);
  componentsObj["clonerRotationStep"] = static_cast<double>(impl_->clonerRotationStep_);
  componentsObj["clonerOpacityDecay"] = static_cast<double>(impl_->clonerOpacityDecay_);
  QJsonArray clonerTransformsArr;
  for (const auto &op : impl_->clonerTransforms_) {
    QJsonObject transformObj;
    transformObj["name"] = op.name;
    transformObj["enabled"] = op.enabled;
    transformObj["positionX"] = static_cast<double>(op.position.x());
    transformObj["positionY"] = static_cast<double>(op.position.y());
    transformObj["positionZ"] = static_cast<double>(op.position.z());
    transformObj["rotationX"] = static_cast<double>(op.rotation.x());
    transformObj["rotationY"] = static_cast<double>(op.rotation.y());
    transformObj["rotationZ"] = static_cast<double>(op.rotation.z());
    transformObj["scaleX"] = static_cast<double>(op.scale.x());
    transformObj["scaleY"] = static_cast<double>(op.scale.y());
    transformObj["scaleZ"] = static_cast<double>(op.scale.z());
    clonerTransformsArr.append(transformObj);
  }
  componentsObj["clonerTransforms"] = clonerTransformsArr;
  if (!impl_->extraGeneratorDescriptors_.isEmpty()) {
    QJsonArray generatorsArr;
    for (const auto& generator : impl_->extraGeneratorDescriptors_) {
      generatorsArr.append(toJsonObject(generator));
    }
    componentsObj["generators"] = generatorsArr;
  }
  if (!impl_->extraFieldDescriptors_.isEmpty()) {
    QJsonArray fieldsArr;
    for (const auto& field : impl_->extraFieldDescriptors_) {
      fieldsArr.append(toJsonObject(field));
    }
    componentsObj["fields"] = fieldsArr;
  }
  if (!impl_->extraCloneModifierDescriptors_.isEmpty()) {
    QJsonArray modifiersArr;
    for (const auto& modifier : impl_->extraCloneModifierDescriptors_) {
      modifiersArr.append(toJsonObject(modifier));
    }
    componentsObj["cloneModifiers"] = modifiersArr;
  }
  if (!impl_->scriptBinding_.isEmpty()) {
    componentsObj["scriptBinding"] = impl_->scriptBinding_;
  }
  ArtifactCore::ArtifactScriptSerializedComponent scriptState;
  if (impl_->scriptRuntime_.hasInstance()) {
    const auto* instance = impl_->scriptRuntime_.instance();
    const auto& definition = instance->definition();
    const auto& fields = instance->fields();
    scriptState.className = definition.rootClass.name;
    for (const auto& field : definition.rootClass.fields) {
      if (!field.serialized) continue;
      const auto value = fields.find(field.name);
      scriptState.values.emplace(
          field.name, value == fields.end() ? field.defaultValue : value->second);
    }
    if (impl_->pendingScriptStateBinding_ == impl_->scriptBinding_ &&
        !impl_->pendingScriptStatePayload_.empty()) {
      ArtifactCore::ArtifactScriptSerializedComponent previousState;
      std::string stateError;
      if (ArtifactCore::deserializeScriptComponent(
              impl_->pendingScriptStatePayload_, previousState, stateError) &&
          previousState.className == definition.rootClass.name) {
        for (const auto& [name, value] : previousState.unknown) {
          const auto declared = std::find_if(
              definition.rootClass.fields.begin(), definition.rootClass.fields.end(),
              [&name](const auto& field) { return field.name == name; });
          if (declared == definition.rootClass.fields.end()) {
            scriptState.unknown.emplace(name, value);
          }
        }
      }
    }
    const std::string payload =
        ArtifactCore::serializeScriptComponent(scriptState);
    if (!payload.empty()) {
      componentsObj["scriptState"] = QJsonObject{
          {"binding", impl_->scriptBinding_},
          {"payload", QString::fromStdString(payload)}};
    }
  } else if (!impl_->pendingScriptStatePayload_.empty()) {
    componentsObj["scriptState"] = QJsonObject{
        {"binding", impl_->pendingScriptStateBinding_},
        {"payload", QString::fromStdString(
                        impl_->pendingScriptStatePayload_)}};
  }
  obj["components"] = componentsObj;
  impl_->syncBuiltinComponentDescriptors();
  obj["componentGraph"] = impl_->componentHost_.toJson();

  QJsonArray variantsArr;
  for (const auto& varPtr : impl_->variants_) {
      if (!varPtr) continue;
      QJsonObject varObj;
       varObj["name"] = QString::fromStdString(ArtifactCore::toStdString(varPtr->name_));
      varObj["flags"] = static_cast<int>(varPtr->overrideFlags_);

      if (HasFlag(varPtr->overrideFlags_, VariantOverrideFlags::Opacity) && varPtr->opacityOverride.has_value()) {
          varObj["opacity"] = static_cast<double>(varPtr->opacityOverride.value());
      }
      if (HasFlag(varPtr->overrideFlags_, VariantOverrideFlags::BlendMode) && varPtr->blendModeOverride.has_value()) {
          varObj["blendMode"] = static_cast<int>(varPtr->blendModeOverride.value());
      }
      if (HasFlag(varPtr->overrideFlags_, VariantOverrideFlags::Transform) && varPtr->transform3DOverride.has_value()) {
          QJsonObject vtrans;
          const auto& vt3 = varPtr->transform3DOverride.value();
          vtrans["px"] = vt3.positionX();
          vtrans["py"] = vt3.positionY();
          vtrans["pz"] = vt3.positionZ();
          vtrans["rx"] = vt3.rotationZ();
          vtrans["rotationX"] = vt3.rotationX();
          vtrans["rotationY"] = vt3.rotationY();
          vtrans["rotationZ"] = vt3.rotationZ();
          vtrans["sx"] = vt3.scaleX();
          vtrans["sy"] = vt3.scaleY();
          vtrans["ax"] = vt3.anchorX();
          vtrans["ay"] = vt3.anchorY();
          vtrans["az"] = vt3.anchorZ();
          varObj["transform"] = vtrans;
      }
      variantsArr.append(varObj);
  }
  obj["variants"] = variantsArr;
  obj["activeVariantIndex"] = static_cast<int>(impl_->activeVariantIndex_);

  const QJsonArray masks = serializeLayerMasks(impl_->maskMatteState_.masks());
  if (!masks.isEmpty()) {
    obj["masks"] = masks;
  }

  return obj;
}

ArtifactAbstractLayerPtr
ArtifactAbstractLayer::fromJson(const QJsonObject &obj) {
  ArtifactLayerJsonFactory factory = nullptr;
  {
    std::lock_guard lock(g_layerJsonFactoryMutex);
    factory = g_layerJsonFactory;
  }
  if (factory) {
    return factory(obj);
  }
  // Default: base class is abstract and cannot be instantiated here.
  // Subclasses should implement their own fromJson factory. Return nullptr
  // to indicate this layer cannot be constructed generically.
  Q_UNUSED(obj);
  return ArtifactAbstractLayerPtr();
}


void ArtifactAbstractLayer::fromJsonProperties(const QJsonObject &obj) {
  impl_->deformation2DData_ = obj.value(QStringLiteral("deformation2D")).toObject();
  qDeleteAll(impl_->markers_);
  impl_->markers_.clear();
  if (obj.value(QStringLiteral("markers")).isArray()) {
    for (const auto& value : obj.value(QStringLiteral("markers")).toArray()) {
      if (!value.isObject()) {
        continue;
      }
      auto* marker = new ArtifactMarker(FramePosition(0), QString(),
                                        MarkerType::Comment, this);
      if (marker->fromJson(value.toObject())) {
        impl_->markers_.push_back(marker);
      } else {
        delete marker;
      }
    }
  }
  if (obj.value(QStringLiteral("modulation")).isObject()) {
    restoreLayerModulationRouter(obj.value(QStringLiteral("modulation")).toObject(),
                                 impl_->modulationRouter_);
  }
  impl_->automationClipInstances_.clear();
  if (obj.value(QStringLiteral("automationClipInstances")).isArray()) {
    for (const auto& value :
         obj.value(QStringLiteral("automationClipInstances")).toArray()) {
      if (!value.isObject()) {
        continue;
      }
      ArtifactCore::AutomationClipInstance instance;
      if (ArtifactCore::automationClipInstanceFromJson(value.toObject(), instance)) {
        impl_->automationClipInstances_.push_back(std::move(instance));
      }
    }
  }
  if (obj.contains("animationLayers") && obj["animationLayers"].isObject())
    impl_->animationLayers_.fromJson(obj["animationLayers"].toObject());
  if (obj.contains("animationPropertyLayers") &&
      obj["animationPropertyLayers"].isObject()) {
    impl_->animationPropertyLayers_.clear();
    const auto propertyLayers = obj["animationPropertyLayers"].toObject();
    for (auto it = propertyLayers.constBegin(); it != propertyLayers.constEnd(); ++it) {
      auto &stack = impl_->animationPropertyLayers_[it.key()];
      stack.fromJson(it.value().toObject());
    }
  }
  if (obj.contains("name"))
    setLayerName(obj["name"].toString());
  else if (obj.contains("layerName"))
    setLayerName(obj["layerName"].toString());
  if (obj.contains("layerNote"))
    setLayerNote(obj["layerNote"].toString());
  if (obj.contains("inPoint"))
    setInPoint(FramePosition(obj["inPoint"].toVariant().toLongLong()));
  if (obj.contains("outPoint"))
    setOutPoint(FramePosition(obj["outPoint"].toVariant().toLongLong()));
  if (obj.contains("startTime"))
    setStartTime(FramePosition(obj["startTime"].toVariant().toLongLong()));
  if (obj.contains("isVisible"))
    setVisible(obj["isVisible"].toBool());
  if (obj.contains("is3D"))
    setIs3D(obj["is3D"].toBool());
  if (obj.value(QStringLiteral("twoPointFiveD")).isObject()) {
    const QJsonObject twoPointFiveD = obj.value(QStringLiteral("twoPointFiveD")).toObject();
    impl_->twoPointFiveDEnabled_ = twoPointFiveD.value(QStringLiteral("enabled")).toBool(false);
    impl_->twoPointFiveDDepth_ = static_cast<float>(twoPointFiveD.value(QStringLiteral("depth")).toDouble(0.0));
    impl_->twoPointFiveDCameraDistance_ = std::clamp(static_cast<float>(twoPointFiveD.value(QStringLiteral("cameraDistance")).toDouble(1000.0)), 1.0f, 1000000.0f);
    impl_->twoPointFiveDDepthOfFieldEnabled_ = twoPointFiveD.value(QStringLiteral("depthOfFieldEnabled")).toBool(false);
    impl_->twoPointFiveDFocusDepth_ = static_cast<float>(twoPointFiveD.value(QStringLiteral("focusDepth")).toDouble(0.0));
    impl_->twoPointFiveDFocusRange_ = std::clamp(static_cast<float>(twoPointFiveD.value(QStringLiteral("focusRange")).toDouble(250.0)), 1.0f, 1000000.0f);
    impl_->twoPointFiveDMaxBlur_ = std::clamp(static_cast<float>(twoPointFiveD.value(QStringLiteral("maxBlur")).toDouble(12.0)), 0.0f, 64.0f);
    impl_->twoPointFiveDMotionBlurEnabled_ = twoPointFiveD.value(QStringLiteral("motionBlurEnabled")).toBool(false);
    impl_->twoPointFiveDMotionBlurShutterAngle_ = std::clamp(static_cast<float>(twoPointFiveD.value(QStringLiteral("motionBlurShutterAngle")).toDouble(180.0)), 0.0f, 720.0f);
    impl_->twoPointFiveDMotionBlurSamples_ = std::clamp(twoPointFiveD.value(QStringLiteral("motionBlurSamples")).toInt(4), 2, 8);
  if (obj.value(QStringLiteral("projection")).isObject()) {
    const QJsonObject projection = obj.value(QStringLiteral("projection")).toObject();
    impl_->projectionEnabled_ = projection.value(QStringLiteral("enabled")).toBool(false);
    impl_->projectionSourceLayerId_ =
        projection.value(QStringLiteral("sourceLayerId")).toString().trimmed().left(1024);
  }
  }
  if (obj.contains("isLocked"))
    setLocked(obj["isLocked"].toBool());
  if (obj.contains("isSelectionLocked"))
    setSelectionLocked(obj["isSelectionLocked"].toBool());
  if (obj.contains("isTransformLocked"))
    setTransformLocked(obj["isTransformLocked"].toBool());
  if (obj.contains("isTimingLocked"))
    setTimingLocked(obj["isTimingLocked"].toBool());
  if (obj.contains("isGuide"))
    setGuide(obj["isGuide"].toBool());
  if (obj.contains("isSolo"))
    setSolo(obj["isSolo"].toBool());
  if (obj.contains("layerCachePolicy"))
    setLayerCachePolicy(static_cast<LayerCachePolicy>(
        obj["layerCachePolicy"].toInt(static_cast<int>(LayerCachePolicy::Default))));
  if (obj.contains("isShy"))
    setShy(obj["isShy"].toBool());
  if (obj.contains("labelColorIndex"))
    setLabelColorIndex(obj["labelColorIndex"].toInt(0));
  AssetManager::instance().releaseSource(impl_->revealTimingAsset_);
  AssetManager::instance().releaseSource(impl_->revealSupportAsset_);
  impl_->revealTimingAsset_ = QUuid(); impl_->revealSupportAsset_ = QUuid();
  impl_->revealTimingPath_.clear(); impl_->revealSupportPath_.clear();
  impl_->revealStrokeData_.clear(); impl_->revealBrushRadius_ = 0.16f;
  impl_->revealBrushPreset_ = 0;
  impl_->reveal_ = LayerRevealSettings{};
  if (impl_->revealProgress_) {
    impl_->revealProgress_->clearKeyFrames();
    impl_->revealProgress_->setExpression(QString());
    impl_->revealProgress_->setValue(1.0f);
  }
  const auto revealObject = obj.value(QStringLiteral("reveal")).toObject();
  if (revealObject.value(QStringLiteral("version")).toInt() == 1) {
    auto& r = impl_->reveal_;
    r.enabled = revealObject.value(QStringLiteral("enabled")).toBool(false);
    r.pattern = std::clamp(revealObject.value(QStringLiteral("pattern")).toInt(), 0, 4);
    r.progress = static_cast<float>(finiteClampedValue(revealObject.value(QStringLiteral("progress")).toDouble(1.0), 1.0, 0.0, 1.0));
    r.softness = static_cast<float>(finiteClampedValue(revealObject.value(QStringLiteral("softness")).toDouble(), 0.0, 0.0, 1.0));
    r.reverse = revealObject.value(QStringLiteral("reverse")).toBool();
    r.angle = static_cast<float>(finiteClampedValue(revealObject.value(QStringLiteral("angle")).toDouble(), 0.0, -360.0, 360.0));
    r.centerX = static_cast<float>(finiteClampedValue(revealObject.value(QStringLiteral("centerX")).toDouble(0.5), 0.5, 0.0, 1.0));
    r.centerY = static_cast<float>(finiteClampedValue(revealObject.value(QStringLiteral("centerY")).toDouble(0.5), 0.5, 0.0, 1.0));
    r.seed = std::clamp(revealObject.value(QStringLiteral("seed")).toInt(), 0, 16777215);
    impl_->revealBrushRadius_ = static_cast<float>(finiteClampedValue(revealObject.value(QStringLiteral("brushRadius")).toDouble(0.16), 0.16, 0.005, 0.5));
    impl_->revealBrushPreset_ = std::clamp(revealObject.value(QStringLiteral("brushPreset")).toInt(), 0, 2);
    impl_->revealStrokeData_ = revealObject.value(QStringLiteral("strokes")).toString().left(32768);
    impl_->revealTimingPath_ = revealObject.value(QStringLiteral("timingPath")).toString().left(32768);
    impl_->revealSupportPath_ = revealObject.value(QStringLiteral("supportPath")).toString().left(32768);
    impl_->revealTimingAsset_ = QUuid(revealObject.value(QStringLiteral("timingAssetId")).toString());
    impl_->revealSupportAsset_ = QUuid(revealObject.value(QStringLiteral("supportAssetId")).toString());
    if (!AssetManager::instance().acquireExistingSource(impl_->revealTimingAsset_)) impl_->revealTimingAsset_ = QUuid();
    if (!AssetManager::instance().acquireExistingSource(impl_->revealSupportAsset_)) impl_->revealSupportAsset_ = QUuid();
    impl_->revealProgress_ = persistentLayerProperty(QStringLiteral("reveal.progress"), PropertyType::Float, r.progress);
    impl_->revealProgress_->setAnimatable(true);
    SerializedProperty progress;
    progress.value = r.progress;
    progress.keyframes = revealObject.value(QStringLiteral("keyframes")).toArray();
    progress.expression = revealObject.value(QStringLiteral("expression")).toString();
    progress.envelopes = revealObject.value(QStringLiteral("envelopes")).toArray();
    PropertySerializationBridge::deserializeProperty(impl_->revealProgress_, progress);
  }
  rebuildRevealMap();
  if (obj.contains("opacity"))
    setOpacity(static_cast<float>(obj["opacity"].toDouble(1.0)));
  if (obj.value(QStringLiteral("timeRemap")).isObject()) {
    const QJsonObject timeRemap = obj.value(QStringLiteral("timeRemap")).toObject();
    QVector<ArtifactCore::TimeRemapKeyframe> keys;
    const auto jsonKeys = timeRemap.value(QStringLiteral("keys")).toArray();
    keys.reserve(jsonKeys.size());
    for (const QJsonValue& value : jsonKeys) {
      if (!value.isObject()) continue;
      const QJsonObject entry = value.toObject();
      const double outputTime = entry.value(QStringLiteral("outputTime")).toDouble();
      const double sourceTime = entry.value(QStringLiteral("sourceTime")).toDouble();
      if (!std::isfinite(outputTime) || !std::isfinite(sourceTime)) continue;
      ArtifactCore::TimeRemapKeyframe key;
      key.outputTime = outputTime;
      key.sourceTime = sourceTime;
      key.interpolation = static_cast<ArtifactCore::TimeRemapKeyframe::Interpolation>(
          std::clamp(entry.value(QStringLiteral("interpolation")).toInt(), 0, 5));
      key.bezierHandleInX = static_cast<float>(entry.value(QStringLiteral("bezierHandleInX")).toDouble());
      key.bezierHandleInY = static_cast<float>(entry.value(QStringLiteral("bezierHandleInY")).toDouble());
      key.bezierHandleOutX = static_cast<float>(entry.value(QStringLiteral("bezierHandleOutX")).toDouble());
      key.bezierHandleOutY = static_cast<float>(entry.value(QStringLiteral("bezierHandleOutY")).toDouble());
      keys.append(key);
    }
    if (!keys.isEmpty() || timeRemap.value(QStringLiteral("enabled")).toBool(false)) {
      setTimeRemapKeys(keys);
      setTimeRemapEnabled(timeRemap.value(QStringLiteral("enabled")).toBool(true));
      setTimeRemapFrameBlend(
          static_cast<ArtifactCore::FrameBlendMode>(std::clamp(
              timeRemap.value(QStringLiteral("frameBlendMode")).toInt(), 0, 3)),
          static_cast<float>(timeRemap.value(QStringLiteral("frameBlendAmount")).toDouble(0.5)));
    }
  }
  if (obj.value(QStringLiteral("stopMotionSampling")).isObject()) {
    const QJsonObject stopMotionSampling =
        obj.value(QStringLiteral("stopMotionSampling")).toObject();
    setStopMotionSamplingFrameRate(
        stopMotionSampling.value(QStringLiteral("frameRate")).toDouble(12.0));
    setStopMotionSamplingEnabled(
        stopMotionSampling.value(QStringLiteral("enabled")).toBool(false));
  }
  if (obj.contains("effectEnvelope") && obj["effectEnvelope"].isObject())
    setEffectEnvelope(layerEffectEnvelopeFromJson(obj["effectEnvelope"].toObject()));
  if (obj.contains("blendMode")) {
    const int mode = obj["blendMode"].toInt(
        static_cast<int>(LAYER_BLEND_TYPE::BLEND_NORMAL));
    setBlendMode(static_cast<LAYER_BLEND_TYPE>(mode));
  }

  // Mattes
  if (obj.contains("mattes") && obj["mattes"].isArray()) {
    auto mattesArr = obj["mattes"].toArray();
    impl_->maskMatteState_.clearMatteReferences();
    for (const auto &matteVal : mattesArr) {
      if (matteVal.isObject()) {
        LayerMatteReference matte;
        matte.fromJson(matteVal.toObject());
        impl_->maskMatteState_.addMatteReference(matte);
      }
    }
  }

  if (obj.contains("parentId")) {
    const QString parentId = obj["parentId"].toString();
    if (parentId.isEmpty())
      clearParent();
    else
      setParentById(LayerID(parentId));
  }

  if (obj.contains("transform") && obj["transform"].isObject()) {
    restoreLayerTransform(obj["transform"].toObject(), transform3D(),
                          effectiveLayerFrameRate(this));
  }

  if (obj.contains("modifiers") && obj["modifiers"].isArray()) {
      impl_->modifiers_.clear();
      QJsonArray arr = obj["modifiers"].toArray();
      for (const auto& mv : arr) {
          if (!mv.isObject()) {
              continue;
          }
          auto modifier = deserializeLayerModifier(mv.toObject());
          if (modifier) {
              impl_->modifiers_.add(std::move(modifier));
          }
      }
  }

  const auto finiteClamped = [](double value, double fallback,
                                double minimum, double maximum) {
      return std::isfinite(value)
          ? std::clamp(value, minimum, maximum)
          : fallback;
  };
  if (obj.contains("physics") && obj["physics"].isObject()) {
      const QJsonObject physicsObj = obj["physics"].toObject();
      impl_->physicsComponent_.settings().fromJson(physicsObj);
      const auto& physicsSettings = impl_->physicsComponent_.settings();
      // Older projects stored the effective enable flag only. For a saved
      // 2D rigid body, treat its collision enable as the owner unless a
      // newer file explicitly records independent layer physics.
      const bool legacyCollisionOwned = physicsSettings.collisionEnabled &&
          physicsSettings.authoring.solverKind == PhysicsSolverKind::RigidBody2D;
      impl_->collisionOwnsPhysicsEnable_ = physicsSettings.enabled &&
          physicsSettings.collisionEnabled &&
          physicsObj.value(QStringLiteral("collisionOwnsPhysicsEnable"))
              .toBool(legacyCollisionOwned);
      impl_->clonePhysicsInitialVelocityY_ = static_cast<float>(finiteClamped(
          physicsObj.value(QStringLiteral("cloneInitialVelocityY"))
              .toDouble(impl_->clonePhysicsInitialVelocityY_),
          impl_->clonePhysicsInitialVelocityY_, -5000.0, 5000.0));
      impl_->clonePhysicsMaxBounces_ = std::clamp(
          physicsObj.value(QStringLiteral("cloneMaxBounces"))
              .toInt(impl_->clonePhysicsMaxBounces_), 0, 32);
      impl_->rigidBody2DImpulseX_ = static_cast<float>(finiteClamped(
          physicsObj.value(QStringLiteral("rigidBody2DImpulseX"))
              .toDouble(impl_->rigidBody2DImpulseX_),
          impl_->rigidBody2DImpulseX_, -100000.0, 100000.0));
      impl_->rigidBody2DImpulseY_ = static_cast<float>(finiteClamped(
          physicsObj.value(QStringLiteral("rigidBody2DImpulseY"))
              .toDouble(impl_->rigidBody2DImpulseY_),
          impl_->rigidBody2DImpulseY_, -100000.0, 100000.0));
      impl_->physicsComponent_.reset();
      // Seed the property cache so clone physics timing reads the loaded
      // values even before the first Inspector rebuild.
      persistentLayerProperty(
          QStringLiteral("physics.initialVelocityY"), PropertyType::Float,
          QVariant(static_cast<double>(impl_->clonePhysicsInitialVelocityY_)),
          -92);
      persistentLayerProperty(QStringLiteral("physics.maxBounces"),
                              PropertyType::Integer,
                              QVariant(impl_->clonePhysicsMaxBounces_), -91);
      persistentLayerProperty(QStringLiteral("physics.impulse.x"),
                              PropertyType::Float,
                              QVariant(static_cast<double>(
                                  impl_->rigidBody2DImpulseX_)), -91);
      persistentLayerProperty(QStringLiteral("physics.impulse.y"),
                              PropertyType::Float,
                              QVariant(static_cast<double>(
                                  impl_->rigidBody2DImpulseY_)), -90);
      const auto animated = physicsObj.value(
          QStringLiteral("rigidBody2DImpulseAnimatedProperties")).toObject();
      if (!animated.isEmpty()) {
        static_cast<void>(getLayerPropertyGroups());
        const auto restoreImpulseChannel = [&animated, this](
            const QString& path) {
          if (!animated.contains(path)) return;
          auto channel = getProperty(path);
          if (!channel) return;
          const QJsonObject entry = animated.value(path).toObject();
          SerializedProperty serialized;
          serialized.keyframes =
              entry.value(QStringLiteral("keyframes")).toArray();
          serialized.expression =
              entry.value(QStringLiteral("expression")).toString();
          serialized.envelopes =
              entry.value(QStringLiteral("envelopes")).toArray();
          ArtifactCore::PropertySerializationBridge::deserializeProperty(
              channel, serialized);
        };
        restoreImpulseChannel(QStringLiteral("physics.impulse.x"));
        restoreImpulseChannel(QStringLiteral("physics.impulse.y"));
      }
  }
  if (obj.contains(QStringLiteral("clonePhysicsInitialVelocityY"))) {
    const double value = obj.value(QStringLiteral("clonePhysicsInitialVelocityY"))
                             .toDouble(impl_->clonePhysicsInitialVelocityY_);
    impl_->clonePhysicsInitialVelocityY_ = static_cast<float>(
        std::isfinite(value)
            ? std::clamp(value, -5000.0, 5000.0)
            : impl_->clonePhysicsInitialVelocityY_);
    persistentLayerProperty(
        QStringLiteral("physics.initialVelocityY"), PropertyType::Float,
        QVariant(static_cast<double>(impl_->clonePhysicsInitialVelocityY_)),
        -92);
  }
  if (obj.contains(QStringLiteral("clonePhysicsMaxBounces"))) {
    impl_->clonePhysicsMaxBounces_ = std::clamp(
        obj.value(QStringLiteral("clonePhysicsMaxBounces"))
            .toInt(impl_->clonePhysicsMaxBounces_), 0, 32);
    persistentLayerProperty(QStringLiteral("physics.maxBounces"),
                            PropertyType::Integer,
                            QVariant(impl_->clonePhysicsMaxBounces_), -91);
  }
  impl_->softBodyHairMode_ = obj.value(QStringLiteral("softBodyHairMode")).toBool(false);
  impl_->softBodyGridColumns_ = std::clamp(
      obj.value(QStringLiteral("softBodyGridColumns"))
          .toInt(6), 2, 32);
  impl_->softBodyGridRows_ = std::clamp(
      obj.value(QStringLiteral("softBodyGridRows"))
          .toInt(6), 2, 32);
  const double gridStiffness =
      obj.value(QStringLiteral("softBodyGridStiffness"))
          .toDouble(1.0);
  impl_->softBodyGridStiffness_ = static_cast<float>(
      std::isfinite(gridStiffness)
          ? std::clamp(gridStiffness, 0.0, 1.0)
          : 1.0);
  const double gridShearStiffness =
      obj.value(QStringLiteral("softBodyGridShearStiffness"))
          .toDouble(0.5);
  impl_->softBodyGridShearStiffness_ = static_cast<float>(
      std::isfinite(gridShearStiffness)
          ? std::clamp(gridShearStiffness, 0.0, 1.0)
          : 0.5);
  const double gridBendStiffness =
      obj.value(QStringLiteral("softBodyGridBendStiffness"))
          .toDouble(0.3);
  impl_->softBodyGridBendStiffness_ = static_cast<float>(
      std::isfinite(gridBendStiffness)
          ? std::clamp(gridBendStiffness, 0.0, 1.0)
          : 0.3);
  impl_->softBodyPinTopRow_ =
      obj.value(QStringLiteral("softBodyPinTopRow"))
          .toBool(false);
  impl_->softBodyTearingEnabled_ =
      obj.value(QStringLiteral("softBodyTearingEnabled"))
          .toBool(false);
  const double maxStrain =
      obj.value(QStringLiteral("softBodyMaxStrain"))
          .toDouble(2.0);
  impl_->softBodyMaxStrain_ = static_cast<float>(
      std::isfinite(maxStrain)
          ? std::clamp(maxStrain, 1.0, 10.0)
          : 2.0);
  const double areaPreservationStiffness =
      obj.value(QStringLiteral("softBodyAreaPreservationStiffness"))
          .toDouble(0.0);
  impl_->softBodyAreaPreservationStiffness_ = static_cast<float>(
      std::isfinite(areaPreservationStiffness)
          ? std::clamp(areaPreservationStiffness, 0.0, 1.0)
          : 0.0);
  if (obj.contains("softBodyPhysicsEnabled") &&
      obj["softBodyPhysicsEnabled"].toBool(false)) {
      enableSoftBodyPhysicsGrid(impl_->softBodyGridColumns_,
                                impl_->softBodyGridRows_,
                                impl_->softBodyGridStiffness_);
  }
  if (obj.contains("cloth3DPhysicsEnabled") &&
      obj["cloth3DPhysicsEnabled"].toBool(false)) {
      enableCloth3DPhysicsGrid();
  }
  if (obj.contains("materialPhysicsEnabled") &&
      obj["materialPhysicsEnabled"].toBool(false)) {
      enableMaterialPhysics(obj["materialPhysicsPreset"].toInt(0));
  }
  if (obj.contains("motion") && obj["motion"].isObject()) {
      const QJsonObject motionObj = obj["motion"].toObject();
      impl_->motionDynamicsEnabled_ = motionObj.value(QStringLiteral("enabled")).toBool(false);
      impl_->motionDynamicsMode_ = std::clamp(
          motionObj.value(QStringLiteral("mode")).toInt(0), 0, 2);
      impl_->motionDynamicsStiffness_ = static_cast<float>(
          finiteClamped(motionObj.value(QStringLiteral("stiffness")).toDouble(80.0),
                        80.0, 0.0, 1000.0));
      impl_->motionDynamicsDamping_ = static_cast<float>(
          finiteClamped(motionObj.value(QStringLiteral("damping")).toDouble(16.0),
                        16.0, 0.0, 100.0));
      impl_->motionDynamicsMass_ = static_cast<float>(
          finiteClamped(motionObj.value(QStringLiteral("mass")).toDouble(1.0),
                        1.0, 0.1, 100.0));
      impl_->motionDynamicsLagTau_ = static_cast<float>(
          finiteClamped(motionObj.value(QStringLiteral("lagTau")).toDouble(0.1),
                        0.1, 0.001, 10.0));
      impl_->motionDynamicsClampOvershoot_ =
          motionObj.value(QStringLiteral("clampOvershoot")).toBool(false);
      impl_->motionDynamicsOvershootLimit_ = static_cast<float>(
          finiteClamped(motionObj.value(QStringLiteral("overshootLimit")).toDouble(0.3),
                        0.3, 0.0, 2.0));
      impl_->motionLastFrame_ = std::numeric_limits<int64_t>::min();
  }
  if (obj.contains("orbit") && obj["orbit"].isObject()) {
      const QJsonObject orbitObj = obj["orbit"].toObject();
      impl_->celestialOrbit_.enabled = orbitObj.value(QStringLiteral("enabled")).toBool(false);
      impl_->celestialOrbit_.orientToVelocity =
          orbitObj.value(QStringLiteral("orientToVelocity")).toBool(false);
      impl_->celestialOrbit_.semiMajorAxis = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("semiMajorAxis")).toDouble(200.0),
                        200.0, 0.0, 100000.0));
      impl_->celestialOrbit_.eccentricity = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("eccentricity")).toDouble(0.0),
                        0.0, 0.0, 0.999));
      impl_->celestialOrbit_.inclination = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("inclination")).toDouble(0.0),
                        0.0, -90.0, 90.0));
      impl_->celestialOrbit_.ascendingNode = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("ascendingNode")).toDouble(0.0),
                        0.0, -360.0, 360.0));
      impl_->celestialOrbit_.argumentOfPeriapsis = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("argumentOfPeriapsis")).toDouble(0.0),
                        0.0, -360.0, 360.0));
      impl_->celestialOrbit_.period = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("period")).toDouble(10.0),
                        10.0, 0.0, 100000.0));
      impl_->celestialOrbit_.phase = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("phase")).toDouble(0.0),
                        0.0, -360.0, 360.0));
      impl_->celestialOrbit_.direction = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("direction")).toDouble(1.0),
                        1.0, -1.0, 1.0));
      impl_->celestialOrbit_.spin = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("spin")).toDouble(0.0),
                        0.0, -3600.0, 3600.0));
      impl_->celestialOrbit_.centerX = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("centerX")).toDouble(0.0),
                        0.0, -100000.0, 100000.0));
      impl_->celestialOrbit_.centerY = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("centerY")).toDouble(0.0),
                        0.0, -100000.0, 100000.0));
      impl_->celestialOrbit_.centerZ = static_cast<float>(
          finiteClampedValue(orbitObj.value(QStringLiteral("centerZ")).toDouble(0.0),
                        0.0, -100000.0, 100000.0));
  }
  // Restore the animated orbit parameters.  The property groups have to be
  // rebuilt first, otherwise the channels do not exist yet and the curves
  // would be dropped (getProperty() returns null on a cache miss).
  if (obj.contains(QStringLiteral("orbit.animatedProperties")) &&
      obj[QStringLiteral("orbit.animatedProperties")].isObject()) {
    const QJsonObject animatedObj =
        obj[QStringLiteral("orbit.animatedProperties")].toObject();
    static_cast<void>(getLayerPropertyGroups());
    for (std::size_t index = 0; index < kCelestialOrbitAnimatedPathCount;
         ++index) {
      const QString path =
          QString::fromLatin1(kCelestialOrbitAnimatedPaths[index]);
      if (!animatedObj.contains(path)) continue;
      auto channel = getProperty(path);
      if (!channel) continue;
      const QJsonObject entry = animatedObj.value(path).toObject();
      SerializedProperty serialized;
      serialized.keyframes = entry.value(QStringLiteral("keyframes")).toArray();
      serialized.expression = entry.value(QStringLiteral("expression")).toString();
      serialized.envelopes = entry.value(QStringLiteral("envelopes")).toArray();
      PropertySerializationBridge::deserializeProperty(channel, serialized);
    }
  }
  if (obj.contains(QStringLiteral("collision.animatedProperties")) &&
      obj[QStringLiteral("collision.animatedProperties")].isObject()) {
    static_cast<void>(getComponentPropertyGroups());
    const auto animated =
        obj.value(QStringLiteral("collision.animatedProperties")).toObject();
    const QString path = QStringLiteral("component.collision.bodyType");
    auto channel = getProperty(path);
    if (channel) {
      const auto entry = animated;
      SerializedProperty serialized;
      serialized.keyframes = entry.value(QStringLiteral("keyframes")).toArray();
      serialized.expression = entry.value(QStringLiteral("expression")).toString();
      serialized.envelopes = entry.value(QStringLiteral("envelopes")).toArray();
      PropertySerializationBridge::deserializeProperty(channel, serialized);
    }
  }
  if (obj.contains("fracture") && obj["fracture"].isObject()) {
      const QJsonObject fractureObj = obj["fracture"].toObject();
      impl_->fractureEnabled_ = fractureObj.value(QStringLiteral("enabled")).toBool(false);
      impl_->fracturePreset_ = std::clamp(fractureObj.value(QStringLiteral("preset")).toInt(static_cast<int>(FracturePreset::Glass)), 0, static_cast<int>(FracturePreset::Dust));
      impl_->fracturePattern_ = std::clamp(
          fractureObj.value(QStringLiteral("pattern")).toInt(-1), -1, 4);
      impl_->fractureCrackThreshold_ = static_cast<float>(
          finiteClamped(fractureObj.value(QStringLiteral("crackThreshold")).toDouble(1.0), 1.0, 0.0, 1000.0));
      impl_->fractureShatterThreshold_ = static_cast<float>(
          finiteClamped(fractureObj.value(QStringLiteral("shatterThreshold")).toDouble(2.5), 2.5, 0.0, 1000.0));
      impl_->fractureShardCount_ = std::clamp(
          fractureObj.value(QStringLiteral("shardCount")).toInt(16), 1, 256);
      impl_->fractureShardDamping_ = static_cast<float>(
          finiteClamped(fractureObj.value(QStringLiteral("shardDamping")).toDouble(0.92), 0.92, 0.0, 1.0));
      impl_->fractureShardGravity_ = static_cast<float>(
          finiteClamped(fractureObj.value(QStringLiteral("shardGravity")).toDouble(0.0), 0.0, -5000.0, 5000.0));
      impl_->fractureImpactSensitivity_ = static_cast<float>(
          finiteClamped(fractureObj.value(QStringLiteral("impactSensitivity")).toDouble(1.0), 1.0, 0.0, 10.0));
      impl_->fracturePreGenerate_ =
          fractureObj.value(QStringLiteral("preGenerate")).toBool(false);
      impl_->fractureTriggerFrame_ = fractureObj.contains(
          QStringLiteral("triggerFrame"))
          ? static_cast<int64_t>(fractureObj.value(
                QStringLiteral("triggerFrame")).toVariant().toLongLong())
          : -1;
      // Runtime fracture state is reconstructed from authoring settings and
      // timeline; it is intentionally not restored from project data.
      resetFractureState();
  }
  if (obj.contains("trail") && obj["trail"].isObject()) {
      const QJsonObject trailObj = obj["trail"].toObject();
      impl_->motionTrailEnabled_ = trailObj.value(QStringLiteral("enabled")).toBool(false);
      impl_->motionTrailLength_ = std::clamp(trailObj.value(QStringLiteral("length")).toInt(24), 2, 256);
      impl_->motionTrailFade_ = static_cast<float>(
          finiteClamped(trailObj.value(QStringLiteral("fade")).toDouble(0.72), 0.72, 0.0, 1.0));
      impl_->motionTrailWidth_ = static_cast<float>(
          finiteClamped(trailObj.value(QStringLiteral("width")).toDouble(2.0), 2.0, 0.1, 128.0));
      impl_->motionTrailHistory_.clear();
      impl_->motionTrailLastFrame_ = std::numeric_limits<int64_t>::min();
  }
  if (obj.contains("fragmentAppearance") &&
      obj["fragmentAppearance"].isObject()) {
      const QJsonObject appearanceObj = obj["fragmentAppearance"].toObject();
      impl_->fragmentVelocityStretchEnabled_ =
          appearanceObj.value(QStringLiteral("velocityStretchEnabled")).toBool(false);
      impl_->fragmentVelocityStretchStrength_ = static_cast<float>(
          finiteClamped(appearanceObj.value(QStringLiteral("velocityStretchStrength")).toDouble(0.01),
                        0.01, 0.0, 1.0));
      impl_->fragmentVelocityStretchMax_ = static_cast<float>(
          finiteClamped(appearanceObj.value(QStringLiteral("velocityStretchMax")).toDouble(3.0),
                        3.0, 1.0, 32.0));
      impl_->fragmentColorVariationEnabled_ =
          appearanceObj.value(QStringLiteral("colorVariationEnabled")).toBool(false);
      impl_->fragmentColorVariation_ = static_cast<float>(
          finiteClamped(appearanceObj.value(QStringLiteral("colorVariation")).toDouble(0.35),
                        0.35, 0.0, 1.0));
      impl_->fragmentClonerOutputEnabled_ = appearanceObj.value(
          QStringLiteral("clonerOutputEnabled")).toBool(false);
      impl_->fragmentClonerOutputCount_ = std::clamp(appearanceObj.value(
          QStringLiteral("clonerOutputCount")).toInt(1), 1, 256);
      impl_->fragmentClonerOutputSpacingX_ = static_cast<float>(
          finiteClamped(appearanceObj.value(QStringLiteral("clonerOutputSpacingX")).toDouble(24.0),
                        24.0, -100000.0, 100000.0));
      impl_->fragmentClonerOutputSpacingY_ = static_cast<float>(
          finiteClamped(appearanceObj.value(QStringLiteral("clonerOutputSpacingY")).toDouble(0.0),
                        0.0, -100000.0, 100000.0));
      impl_->fragmentClonerOutputTimeOffsetFrames_ = static_cast<float>(
          finiteClamped(appearanceObj.value(QStringLiteral("clonerOutputTimeOffsetFrames")).toDouble(0.0),
                        0.0, -10000.0, 10000.0));
  }
  // A reused layer instance must not retain component activation from the
  // previously restored JSON when the new snapshot has no component block.
  if (!obj.contains("components") || !obj["components"].isObject()) {
      impl_->scriptComponentEnabled_ = false;
      impl_->clonerComponentEnabled_ = false;
      impl_->layoutComponentEnabled_ = false;
      impl_->collisionComponentEnabled_ = false;
      impl_->jointComponentEnabled_ = false;
      impl_->jointBroken_ = false;
      impl_->crowdComponentEnabled_ = false;
      impl_->particleEmitterComponentEnabled_ = false;
      impl_->fluidComponentEnabled_ = false;
      impl_->pyroComponentEnabled_ = false;
      impl_->extraCloneModifierDescriptors_.clear();
      impl_->scriptBinding_ = {};
      impl_->pendingScriptStateBinding_ = {};
      impl_->pendingScriptStatePayload_.clear();
  }
  if (obj.contains("components") && obj["components"].isObject()) {
      const QJsonObject componentsObj = obj["components"].toObject();
        impl_->scriptComponentEnabled_ =
            componentsObj.value(QStringLiteral("scriptEnabled")).toBool(false);
        impl_->clonerComponentEnabled_ =
            componentsObj.value(QStringLiteral("clonerEnabled")).toBool(false);
        impl_->layoutComponentEnabled_ =
            componentsObj.value(QStringLiteral("layoutEnabled")).toBool(false);
        impl_->collisionComponentEnabled_ =
            componentsObj.value(QStringLiteral("collisionEnabled")).toBool(false);
        impl_->collisionBodyType_ = std::clamp(
            componentsObj.value(QStringLiteral("collisionBodyType")).toInt(0), 0, 2);
        impl_->collisionWithOtherLayers_ = componentsObj.value(
            QStringLiteral("collisionWithOtherLayers")).toBool(true);
        impl_->collisionSelfEnabled_ = componentsObj.value(
            QStringLiteral("collisionSelfEnabled")).toBool(true);
        impl_->collisionLayer_ = static_cast<std::uint8_t>(std::clamp(
            componentsObj.value(QStringLiteral("collisionLayer")).toInt(0),
            0, 15));
        impl_->collisionMask_ = static_cast<std::uint16_t>(std::clamp(
            componentsObj.value(QStringLiteral("collisionMask")).toInt(65535),
            0, 65535));
        impl_->collisionShape_ = std::clamp(
            componentsObj.value(QStringLiteral("collisionShape")).toInt(0), 0,
            3);
        impl_->collisionMass_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionMass")).toDouble(1.0),
            1.0, 0.001, 1000000.0));
        impl_->collisionFriction_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionFriction")).toDouble(0.3),
            0.3, 0.0, 1.0));
        impl_->collisionInertiaScale_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionInertiaScale")).toDouble(1.0),
            1.0, 0.01, 10.0));
        impl_->collisionFixedRotation_ = componentsObj.value(
            QStringLiteral("collisionFixedRotation")).toBool(false);
        impl_->collisionWidth_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionWidth")).toDouble(0.0),
            0.0, 0.0, 100000.0));
        impl_->collisionHeight_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionHeight")).toDouble(0.0),
            0.0, 0.0, 100000.0));
        impl_->collisionRadius_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionRadius")).toDouble(0.0),
            0.0, 0.0, 100000.0));
        impl_->collisionOffsetX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionOffsetX")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->collisionOffsetY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionOffsetY")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->collisionFloorY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("collisionFloorY")).toDouble(0.0),
            0.0, 0.0, 100000.0));
        impl_->collisionCompositionBounds_ = componentsObj.value(
            QStringLiteral("collisionCompositionBounds")).toBool(false);
        const QColor collisionDisplayColor(
            componentsObj.value(QStringLiteral("collisionDisplayColor"))
                .toString());
        if (collisionDisplayColor.isValid()) {
          impl_->collisionDisplayColor_ = collisionDisplayColor;
        }
        impl_->jointComponentEnabled_ = componentsObj.value(
            QStringLiteral("jointEnabled")).toBool(false);
        impl_->jointType_ = std::clamp(
            componentsObj.value(QStringLiteral("jointType")).toInt(0), 0, 7);
        impl_->jointTargetLayerName_ = componentsObj.value(
            QStringLiteral("jointTargetLayer")).toString();
        impl_->jointTargetAnchorY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointTargetAnchorY")).toDouble(0.0), 0.0, -100000.0, 100000.0));
        impl_->jointTargetAnchorX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointTargetAnchorX")).toDouble(0.0), 0.0, -100000.0, 100000.0));
        impl_->jointOwnerAnchorY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointOwnerAnchorY")).toDouble(0.0), 0.0, -100000.0, 100000.0));
        impl_->jointOwnerAnchorX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointOwnerAnchorX")).toDouble(0.0), 0.0, -100000.0, 100000.0));
        impl_->jointLength_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointLength")).toDouble(0.0),
            0.0, 0.0, 100000.0));
        impl_->jointStiffness_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointStiffness")).toDouble(5.0),
            5.0, 0.0, 120.0));
        impl_->jointDamping_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointDamping")).toDouble(0.7),
            0.7, 0.0, 10.0));
        impl_->jointSpringEnabled_ = componentsObj.value(
            QStringLiteral("jointSpringEnabled")).toBool(false);
        impl_->jointSpringTargetAngle_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointSpringTargetAngle"))
                .toDouble(0.0), 0.0, -360.0, 360.0));
        impl_->jointAngleLimitEnabled_ = componentsObj.value(
            QStringLiteral("jointAngleLimitEnabled")).toBool(false);
        impl_->jointLowerAngle_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointLowerAngle")).toDouble(-45.0),
            -45.0, -360.0, 360.0));
        impl_->jointUpperAngle_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointUpperAngle")).toDouble(45.0),
            45.0, -360.0, 360.0));
        impl_->jointAxisX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointAxisX")).toDouble(1.0), 1.0, -1.0, 1.0));
        impl_->jointAxisY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointAxisY")).toDouble(0.0), 0.0, -1.0, 1.0));
        impl_->jointLinearLimitEnabled_ = componentsObj.value(
            QStringLiteral("jointLinearLimitEnabled")).toBool(false);
        impl_->jointLowerLimit_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointLowerLimit")).toDouble(-100.0), -100.0, -100000.0, 100000.0));
        impl_->jointUpperLimit_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointUpperLimit")).toDouble(100.0), 100.0, -100000.0, 100000.0));
        impl_->jointMotorEnabled_ = componentsObj.value(
            QStringLiteral("jointMotorEnabled")).toBool(false);
        impl_->jointMotorSpeed_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointMotorSpeed")).toDouble(0.0), 0.0, -100000.0, 100000.0));
        impl_->jointMotorForce_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointMotorForce")).toDouble(100.0), 100.0, 0.0, 1000000.0));
        impl_->jointBreakForce_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointBreakForce")).toDouble(0.0), 0.0, 0.0, 1000000.0));
        impl_->jointBreakTorque_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("jointBreakTorque")).toDouble(0.0), 0.0, 0.0, 1000000.0));
        impl_->jointCollideConnected_ = componentsObj.value(
            QStringLiteral("jointCollideConnected")).toBool(false);
        impl_->jointBroken_ = false;
        impl_->crowdComponentEnabled_ =
            componentsObj.value(QStringLiteral("crowdEnabled")).toBool(false);
        impl_->crowdCohesion_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("crowdCohesion")).toDouble(0.5),
            0.5, 0.0, 10.0));
        impl_->crowdSeparation_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("crowdSeparation")).toDouble(0.5),
            0.5, 0.0, 10.0));
        impl_->crowdAlignment_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("crowdAlignment")).toDouble(0.5),
            0.5, 0.0, 10.0));
        impl_->crowdMaxSpeed_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("crowdMaxSpeed")).toDouble(120.0),
            120.0, 0.0, 10000.0));
        impl_->crowdJitter_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("crowdJitter")).toDouble(0.1),
            0.1, 0.0, 10.0));
        impl_->particleEmitterComponentEnabled_ =
            componentsObj.value(QStringLiteral("particleEmitterEnabled"))
                .toBool(false);
        impl_->particleEmitterCount_ = std::clamp(
            componentsObj.value(QStringLiteral("particleEmitterCount")).toInt(16),
            0, 100000);
        impl_->particleEmitterSpeed_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("particleEmitterSpeed"))
                .toDouble(120.0),
            120.0, 0.0, 100000.0));
        impl_->particleEmitterLifetime_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("particleEmitterLifetime"))
                .toDouble(1.0),
            1.0, 0.01, 3600.0));
        impl_->fluidComponentEnabled_ =
            componentsObj.value(QStringLiteral("fluidEnabled")).toBool(false);
        if (impl_->fluidComponentEnabled_ &&
            impl_->physicsComponent_.authoring().solverKind ==
                PhysicsSolverKind::Disabled) {
            impl_->physicsComponent_.authoring().solverKind =
                PhysicsSolverKind::Fluid2D;
        }
        impl_->fluidMode_ = std::clamp(
            componentsObj.value(QStringLiteral("fluidMode")).toInt(0), 0, 1);
        impl_->fluidGridWidth_ = std::clamp(
            componentsObj.value(QStringLiteral("fluidGridWidth")).toInt(128),
            8, 4096);
        impl_->fluidGridHeight_ = std::clamp(
            componentsObj.value(QStringLiteral("fluidGridHeight")).toInt(128),
            8, 4096);
        impl_->fluidViscosity_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidViscosity"))
                .toDouble(0.00001),
            0.00001, 0.0, 1.0));
        impl_->fluidDiffusion_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidDiffusion"))
                .toDouble(0.00001),
            0.00001, 0.0, 1.0));
        impl_->fluidBuoyancy_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidBuoyancy"))
                .toDouble(0.05),
            0.05, -2.0, 2.0));
        impl_->fluidVorticity_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidVorticity"))
                .toDouble(0.1),
            0.1, 0.0, 10.0));
        impl_->fluidSolverIterations_ = std::clamp(
            componentsObj.value(QStringLiteral("fluidSolverIterations")).toInt(20),
            1, 256);
        impl_->fluidSmokeDensityDissipationPerSecond_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidSmokeDensityDissipationPerSecond"))
                .toDouble(2.5),
            2.5, 0.0, 10.0));
        impl_->fluidSmokeEmitterTemperature_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidSmokeEmitterTemperature"))
                .toDouble(1.0),
            1.0, 0.0, 10.0));
        impl_->fluidFlameLifetimeSeconds_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidFlameLifetimeSeconds"))
                .toDouble(0.65),
            0.65, 0.05, 10.0));
        impl_->fluidThermalBuoyancy_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidThermalBuoyancy"))
                .toDouble(0.0),
            0.0, 0.0, 2.0));
        impl_->fluidTemperatureDissipationPerSecond_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("fluidTemperatureDissipationPerSecond"))
                .toDouble(1.5),
            1.5, 0.0, 10.0));
        impl_->fluidSmokeEmitterX_ = static_cast<float>(finiteClamped(componentsObj.value(QStringLiteral("fluidSmokeEmitterX")).toDouble(0.5), 0.5, 0.0, 1.0));
        impl_->fluidSmokeEmitterY_ = static_cast<float>(finiteClamped(componentsObj.value(QStringLiteral("fluidSmokeEmitterY")).toDouble(0.9), 0.9, 0.0, 1.0));
        impl_->fluidSmokeEmitterRadius_ = static_cast<float>(finiteClamped(componentsObj.value(QStringLiteral("fluidSmokeEmitterRadius")).toDouble(0.16), 0.16, 0.0, 0.5));
        impl_->fluidSmokeEmitterCount_ = std::clamp(componentsObj.value(QStringLiteral("fluidSmokeEmitterCount")).toInt(7), 1, 64);
        impl_->fluidSmokeEmitterDensity_ = static_cast<float>(finiteClamped(componentsObj.value(QStringLiteral("fluidSmokeEmitterDensity")).toDouble(0.0625), 0.0625, 0.0, 20.0));
        impl_->fluidSmokeEmitterVelocityX_ = static_cast<float>(finiteClamped(componentsObj.value(QStringLiteral("fluidSmokeEmitterVelocityX")).toDouble(0.0), 0.0, -20.0, 20.0));
        impl_->fluidSmokeEmitterVelocityY_ = static_cast<float>(finiteClamped(componentsObj.value(QStringLiteral("fluidSmokeEmitterVelocityY")).toDouble(-0.75), -0.75, -20.0, 20.0));
        impl_->liquidFillAmount_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidFillAmount")).toDouble(0.55),
            0.55, 0.0, 1.0));
        impl_->liquidInflowRate_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidInflowRate")).toDouble(0.0),
            0.0, 0.0, 10000.0));
        impl_->liquidInflowWidth_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidInflowWidth")).toDouble(0.25),
            0.25, 0.0, 1.0));
        impl_->liquidInflowSpeed_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidInflowSpeed")).toDouble(0.8),
            0.8, 0.0, 20.0));
        impl_->liquidInflowPosition_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidInflowPosition"))
                .toDouble(0.5),
            0.5, 0.0, 1.0));
        impl_->liquidOpeningEdge_ = std::clamp(
            componentsObj.value(QStringLiteral("liquidOpeningEdge")).toInt(-1),
            -1, 511);
        impl_->liquidSpillCullMargin_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidSpillCullMargin"))
                .toDouble(1024.0),
            1024.0, 0.0, 1000000.0));
        impl_->liquidGravity_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidGravity")).toDouble(1.8),
            1.8, 0.0, 20.0));
        impl_->liquidSurfaceTension_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidSurfaceTension")).toDouble(0.15),
            0.15, 0.0, 1.0));
        impl_->liquidParticleSpacing_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidParticleSpacing")).toDouble(0.055),
            0.055, 0.025, 0.2));
        impl_->liquidSubsteps_ = std::clamp(
            componentsObj.value(QStringLiteral("liquidSubsteps")).toInt(3),
            1, 8);
        impl_->liquidSurfaceOpacity_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidSurfaceOpacity"))
                .toDouble(0.64),
            0.64, 0.0, 1.0));
        impl_->liquidEdgeOpacity_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidEdgeOpacity"))
                .toDouble(0.42),
            0.42, 0.0, 1.0));
        impl_->liquidFoamAmount_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidFoamAmount"))
                .toDouble(1.0),
            1.0, 0.0, 1.0));
        impl_->liquidContainerOpacity_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidContainerOpacity"))
                .toDouble(0.58),
            0.58, 0.0, 1.0));
        impl_->liquidContainerWidth_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("liquidContainerWidth"))
                .toDouble(2.5),
            2.5, 0.0, 64.0));
        const auto restoreLiquidColor = [&](const QString& key,
                                            const FloatColor& fallback) {
          const QJsonObject color =
              componentsObj.value(key).toObject();
          return FloatColor(
              static_cast<float>(finiteClamped(
                  color.value(QStringLiteral("r")).toDouble(fallback.r()),
                  fallback.r(), 0.0, 1.0)),
              static_cast<float>(finiteClamped(
                  color.value(QStringLiteral("g")).toDouble(fallback.g()),
                  fallback.g(), 0.0, 1.0)),
              static_cast<float>(finiteClamped(
                  color.value(QStringLiteral("b")).toDouble(fallback.b()),
                  fallback.b(), 0.0, 1.0)),
              static_cast<float>(finiteClamped(
                  color.value(QStringLiteral("a")).toDouble(fallback.a()),
                  fallback.a(), 0.0, 1.0)));
        };
        impl_->fluidSmokeColor_ = restoreLiquidColor(
            QStringLiteral("fluidSmokeColor"),
            FloatColor(0.42f, 0.72f, 1.0f, 1.0f));
        impl_->liquidColor_ = restoreLiquidColor(
            QStringLiteral("liquidColor"),
            FloatColor(0.10f, 0.50f, 0.98f, 1.0f));
        impl_->liquidFoamColor_ = restoreLiquidColor(
            QStringLiteral("liquidFoamColor"),
            FloatColor(0.78f, 0.93f, 1.0f, 1.0f));
        impl_->fluidRuntime_.invalidateLiquidSimulation();
        impl_->pyroComponentEnabled_ =
            componentsObj.value(QStringLiteral("pyroEnabled")).toBool(false);
        impl_->pyroGridWidth_ = std::clamp(
            componentsObj.value(QStringLiteral("pyroGridWidth")).toInt(64), 4, 512);
        impl_->pyroGridHeight_ = std::clamp(
            componentsObj.value(QStringLiteral("pyroGridHeight")).toInt(64), 4, 512);
        impl_->pyroGridDepth_ = std::clamp(
            componentsObj.value(QStringLiteral("pyroGridDepth")).toInt(32), 2, 512);
        impl_->pyroVoxelSize_ = std::clamp(
            static_cast<float>(
                componentsObj.value(QStringLiteral("pyroVoxelSize")).toDouble(0.1)),
            0.001f, 1.0f);
        impl_->pyroSourceDensity_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceDensity"))
                                   .toDouble(1.0)),
            0.0f, 10.0f);
        impl_->pyroSourceTemperature_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceTemperature"))
                                   .toDouble(1.0)),
            0.0f, 10.0f);
        impl_->pyroSourceFuel_ = std::clamp(
            static_cast<float>(
                componentsObj.value(QStringLiteral("pyroSourceFuel")).toDouble(1.0)),
            0.0f, 10.0f);
        impl_->pyroDissipation_ = std::clamp(
            static_cast<float>(
                componentsObj.value(QStringLiteral("pyroDissipation")).toDouble(0.01)),
            0.0f, 1.0f);
        impl_->pyroCoolingRate_ = std::clamp(
            static_cast<float>(
                componentsObj.value(QStringLiteral("pyroCoolingRate")).toDouble(0.1)),
            0.0f, 10.0f);
        impl_->pyroBuoyancy_ = std::clamp(
            static_cast<float>(
                componentsObj.value(QStringLiteral("pyroBuoyancy")).toDouble(0.5)),
            -5.0f, 5.0f);
        impl_->pyroVorticity_ = std::clamp(
            static_cast<float>(
                componentsObj.value(QStringLiteral("pyroVorticity")).toDouble(0.0)),
            0.0f, 10.0f);
        impl_->pyroPressureIterations_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroPressureIterations"))
                                   .toDouble(20.0)),
            1.0f, 200.0f);
        impl_->pyroAdvectionClamp_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroAdvectionClamp"))
                                   .toDouble(1.0)),
            0.01f, 10.0f);
        impl_->pyroBoundaryMode_ =
            componentsObj.value(QStringLiteral("pyroBoundaryMode")).toInt(1) != 0 ? 1.0f : 0.0f;
        impl_->pyroSourcePositionX_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourcePositionX"))
                                   .toDouble(0.5)),
            0.0f, 1.0f);
        impl_->pyroSourcePositionY_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourcePositionY"))
                                   .toDouble(0.5)),
            0.0f, 1.0f);
        impl_->pyroSourcePositionZ_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourcePositionZ"))
                                   .toDouble(0.0)),
            0.0f, 1.0f);
        impl_->pyroSourceExtentX_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceExtentX"))
                                   .toDouble(0.25)),
            0.01f, 1.0f);
        impl_->pyroSourceExtentY_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceExtentY"))
                                   .toDouble(0.25)),
            0.01f, 1.0f);
        impl_->pyroSourceExtentZ_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceExtentZ"))
                                   .toDouble(0.25)),
            0.01f, 1.0f);
        impl_->pyroSourceVelocityX_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceVelocityX"))
                                   .toDouble(0.0)),
            -10.0f, 10.0f);
        impl_->pyroSourceVelocityY_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceVelocityY"))
                                   .toDouble(0.0)),
            -10.0f, 10.0f);
        impl_->pyroSourceVelocityZ_ = std::clamp(
            static_cast<float>(componentsObj
                                   .value(QStringLiteral("pyroSourceVelocityZ"))
                                   .toDouble(1.0)),
            -10.0f, 10.0f);
        impl_->layoutMode_ = std::clamp(
            componentsObj.value(QStringLiteral("layoutMode")).toInt(0), 0, 2);
        impl_->layoutAnchorMode_ = std::clamp(
            componentsObj.value(QStringLiteral("layoutAnchorMode")).toInt(0),
            0, 2);
        impl_->layoutHorizontalPin_ =
            componentsObj.value(QStringLiteral("layoutHorizontalPin")).toInt(0);
        impl_->layoutVerticalPin_ =
            componentsObj.value(QStringLiteral("layoutVerticalPin")).toInt(0);
        impl_->layoutScaleMode_ =
            componentsObj.value(QStringLiteral("layoutScaleMode")).toInt(0);
        impl_->layoutResponsiveEnabled_ = componentsObj.value(
            QStringLiteral("layoutResponsiveEnabled")).toBool(false);
        impl_->layoutResponsiveOffsetX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("layoutResponsiveOffsetX")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->layoutResponsiveOffsetY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("layoutResponsiveOffsetY")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->layoutSafeAreaEnabled_ =
            componentsObj.value(QStringLiteral("layoutSafeAreaEnabled")).toBool(false);
        impl_->layoutSafeAreaPaddingX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("layoutSafeAreaPaddingX")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->layoutSafeAreaPaddingY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("layoutSafeAreaPaddingY")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->layoutStackDirection_ = std::clamp(
            componentsObj.value(QStringLiteral("layoutStackDirection")).toInt(0),
            0, 1);
        impl_->layoutGap_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("layoutGap")).toDouble(24.0),
            24.0, -100000.0, 100000.0));
        impl_->layoutMaxPerRow_ =
            std::max(0, componentsObj.value(QStringLiteral("layoutMaxPerRow")).toInt(0));
        impl_->clonerMode_ =
            componentsObj.value(QStringLiteral("clonerMode")).toInt(0);
        impl_->clonerCloneCount_ = std::clamp(
            componentsObj.value(QStringLiteral("clonerCloneCount")).toInt(3),
            1, 256);
        impl_->clonerOffsetX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerOffsetX")).toDouble(160.0),
            160.0, -100000.0, 100000.0));
        impl_->clonerOffsetY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerOffsetY")).toDouble(48.0),
            48.0, -100000.0, 100000.0));
        impl_->clonerOffsetZ_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerOffsetZ")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->clonerJitterX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerJitterX")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->clonerJitterY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerJitterY")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->clonerJitterZ_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerJitterZ")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->clonerSeed_ =
            componentsObj.value(QStringLiteral("clonerSeed")).toInt(0);
        impl_->clonerColumns_ = std::max(
            1, componentsObj.value(QStringLiteral("clonerColumns")).toInt(3));
        impl_->clonerRows_ = std::max(
            1, componentsObj.value(QStringLiteral("clonerRows")).toInt(3));
        impl_->clonerDepth_ = std::max(
            1, componentsObj.value(QStringLiteral("clonerDepth")).toInt(1));
        impl_->clonerSpacingX_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerSpacingX")).toDouble(160.0),
            160.0, -100000.0, 100000.0));
        impl_->clonerSpacingY_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerSpacingY")).toDouble(48.0),
            48.0, -100000.0, 100000.0));
        impl_->clonerSpacingZ_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerSpacingZ")).toDouble(0.0),
            0.0, -100000.0, 100000.0));
        impl_->clonerRadialCount_ = std::max(
            1, componentsObj.value(QStringLiteral("clonerRadialCount")).toInt(8));
        impl_->clonerRadius_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerRadius")).toDouble(160.0),
            160.0, -100000.0, 100000.0));
        impl_->clonerStartAngle_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerStartAngle")).toDouble(0.0),
            0.0, -360000.0, 360000.0));
        impl_->clonerEndAngle_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerEndAngle")).toDouble(360.0),
            360.0, -360000.0, 360000.0));
        impl_->clonerRotationStep_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerRotationStep")).toDouble(0.0),
            0.0, -360000.0, 360000.0));
        impl_->clonerOpacityDecay_ = static_cast<float>(finiteClamped(
            componentsObj.value(QStringLiteral("clonerOpacityDecay")).toDouble(0.0),
            0.0, 0.0, 1.0));
        impl_->clonerTransforms_.clear();
        if (componentsObj.contains(QStringLiteral("clonerTransforms")) &&
            componentsObj.value(QStringLiteral("clonerTransforms")).isArray()) {
          const QJsonArray transformArr =
              componentsObj.value(QStringLiteral("clonerTransforms")).toArray();
          impl_->clonerTransforms_.reserve(static_cast<size_t>(transformArr.size()));
          for (const auto &entry : transformArr) {
            if (!entry.isObject()) {
              continue;
            }
            const QJsonObject transformObj = entry.toObject();
            ClonerTransformOperation op;
            op.name = transformObj.value(QStringLiteral("name"))
                          .toString(QStringLiteral("Transform"));
            op.enabled =
                transformObj.value(QStringLiteral("enabled")).toBool(true);
            op.position.setX(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("positionX")).toDouble(0.0),
                0.0, -100000.0, 100000.0)));
            op.position.setY(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("positionY")).toDouble(0.0),
                0.0, -100000.0, 100000.0)));
            op.position.setZ(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("positionZ")).toDouble(0.0),
                0.0, -100000.0, 100000.0)));
            op.rotation.setX(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("rotationX")).toDouble(0.0),
                0.0, -360000.0, 360000.0)));
            op.rotation.setY(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("rotationY")).toDouble(0.0),
                0.0, -360000.0, 360000.0)));
            op.rotation.setZ(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("rotationZ")).toDouble(0.0),
                0.0, -360000.0, 360000.0)));
            op.scale.setX(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("scaleX")).toDouble(1.0),
                1.0, -100000.0, 100000.0)));
            op.scale.setY(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("scaleY")).toDouble(1.0),
                1.0, -100000.0, 100000.0)));
            op.scale.setZ(static_cast<float>(finiteClamped(
                transformObj.value(QStringLiteral("scaleZ")).toDouble(1.0),
                1.0, -100000.0, 100000.0)));
            impl_->clonerTransforms_.push_back(op);
          }
        } else {
          const bool hasLegacyTransform =
              componentsObj.contains(QStringLiteral("clonerTransformPositionX")) ||
              componentsObj.contains(QStringLiteral("clonerTransformPositionY")) ||
              componentsObj.contains(QStringLiteral("clonerTransformPositionZ")) ||
              componentsObj.contains(QStringLiteral("clonerTransformRotationX")) ||
              componentsObj.contains(QStringLiteral("clonerTransformRotationY")) ||
              componentsObj.contains(QStringLiteral("clonerTransformRotationZ")) ||
              componentsObj.contains(QStringLiteral("clonerTransformScaleX")) ||
              componentsObj.contains(QStringLiteral("clonerTransformScaleY")) ||
              componentsObj.contains(QStringLiteral("clonerTransformScaleZ"));
          if (hasLegacyTransform) {
            ClonerTransformOperation op;
            op.name = QStringLiteral("Transform 1");
            op.position.setX(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformPositionX")).toDouble(0.0),
                0.0, -100000.0, 100000.0)));
            op.position.setY(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformPositionY")).toDouble(0.0),
                0.0, -100000.0, 100000.0)));
            op.position.setZ(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformPositionZ")).toDouble(0.0),
                0.0, -100000.0, 100000.0)));
            op.rotation.setX(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformRotationX")).toDouble(0.0),
                0.0, -360000.0, 360000.0)));
            op.rotation.setY(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformRotationY")).toDouble(0.0),
                0.0, -360000.0, 360000.0)));
            op.rotation.setZ(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformRotationZ")).toDouble(0.0),
                0.0, -360000.0, 360000.0)));
            op.scale.setX(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformScaleX")).toDouble(1.0),
                1.0, -100000.0, 100000.0)));
            op.scale.setY(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformScaleY")).toDouble(1.0),
                1.0, -100000.0, 100000.0)));
            op.scale.setZ(static_cast<float>(finiteClamped(
                componentsObj.value(QStringLiteral("clonerTransformScaleZ")).toDouble(1.0),
                1.0, -100000.0, 100000.0)));
            impl_->clonerTransforms_.push_back(op);
          }
        }
        constexpr qsizetype kMaxExtraComponentDescriptors = 1024;
        impl_->extraGeneratorDescriptors_.clear();
        if (componentsObj.contains(QStringLiteral("generators")) &&
            componentsObj.value(QStringLiteral("generators")).isArray()) {
          const auto generatorsArr =
              componentsObj.value(QStringLiteral("generators")).toArray();
          impl_->extraGeneratorDescriptors_.reserve(
              static_cast<size_t>(std::min(
                  generatorsArr.size(), kMaxExtraComponentDescriptors)));
          qsizetype generatorCount = 0;
          for (const auto& generatorValue : generatorsArr) {
            if (generatorCount++ >= kMaxExtraComponentDescriptors) break;
            if (!generatorValue.isObject()) {
              continue;
            }
            const auto descriptor =
                layerGeneratorDescriptorFromJson(generatorValue.toObject());
            if (descriptor.has_value()) {
              impl_->extraGeneratorDescriptors_.add(*descriptor);
            }
          }
        }
        impl_->extraFieldDescriptors_.clear();
        if (componentsObj.contains(QStringLiteral("fields")) &&
            componentsObj.value(QStringLiteral("fields")).isArray()) {
          const auto fieldsArr =
              componentsObj.value(QStringLiteral("fields")).toArray();
          impl_->extraFieldDescriptors_.reserve(
              static_cast<size_t>(std::min(
                  fieldsArr.size(), kMaxExtraComponentDescriptors)));
          qsizetype fieldCount = 0;
          for (const auto& fieldValue : fieldsArr) {
            if (fieldCount++ >= kMaxExtraComponentDescriptors) break;
            if (!fieldValue.isObject()) {
              continue;
            }
            const auto descriptor =
                layerFieldDescriptorFromJson(fieldValue.toObject());
            if (descriptor.has_value()) {
              impl_->extraFieldDescriptors_.add(*descriptor);
            }
          }
        }
        impl_->extraCloneModifierDescriptors_.clear();
        if (componentsObj.contains(QStringLiteral("cloneModifiers")) &&
            componentsObj.value(QStringLiteral("cloneModifiers")).isArray()) {
          const auto modifiersArr =
              componentsObj.value(QStringLiteral("cloneModifiers")).toArray();
          impl_->extraCloneModifierDescriptors_.reserve(
              static_cast<size_t>(std::min(
                  modifiersArr.size(), kMaxExtraComponentDescriptors)));
          qsizetype modifierCount = 0;
          for (const auto& modifierValue : modifiersArr) {
            if (modifierCount++ >= kMaxExtraComponentDescriptors) break;
            if (!modifierValue.isObject()) {
              continue;
            }
            const auto descriptor =
                layerModifierDescriptorFromJson(modifierValue.toObject());
            if (descriptor.has_value()) {
              impl_->extraCloneModifierDescriptors_.add(*descriptor);
            }
          }
        }
        impl_->scriptBinding_ = componentsObj.value(QStringLiteral("scriptBinding")).toObject();
        const QJsonObject scriptStateObj =
            componentsObj.value(QStringLiteral("scriptState")).toObject();
        impl_->pendingScriptStateBinding_ =
            scriptStateObj.value(QStringLiteral("binding")).toObject();
        impl_->pendingScriptStatePayload_ =
            scriptStateObj.value(QStringLiteral("payload")).toString().toStdString();
    }
  const bool hasComponentGraph =
      obj.contains(QStringLiteral("componentGraph")) &&
      obj.value(QStringLiteral("componentGraph")).isArray();
  if (hasComponentGraph) {
    impl_->componentHost_.fromJson(
        obj.value(QStringLiteral("componentGraph")).toArray());
    impl_->syncBuiltinBoolsFromHost();
    impl_->rebuildScriptInstance();
    // New component-only documents may not carry the legacy top-level
    // `fracture` object. In that case restore fracture settings from the
    // descriptor graph; legacy documents keep their top-level values.
    if (!obj.contains(QStringLiteral("fracture"))) {
      if (const auto *fracture = impl_->componentHost_.findByType(
              QStringLiteral("artifact.component.fracture"))) {
        const auto &settings = fracture->settings;
        impl_->fracturePreset_ = std::clamp(
            settings.value(QStringLiteral("preset"))
                .toInt(impl_->fracturePreset_),
            0, static_cast<int>(FracturePreset::Dust));
        impl_->fractureShardCount_ = std::clamp(
            settings.value(QStringLiteral("shardCount"))
                .toInt(impl_->fractureShardCount_),
            1, 256);
        impl_->fractureCrackThreshold_ = static_cast<float>(finiteClamped(
            settings.value(QStringLiteral("crackThreshold"))
                .toDouble(impl_->fractureCrackThreshold_),
            impl_->fractureCrackThreshold_, 0.0, 1000.0));
        impl_->fractureShatterThreshold_ = static_cast<float>(finiteClamped(
            settings.value(QStringLiteral("shatterThreshold"))
                .toDouble(impl_->fractureShatterThreshold_),
            impl_->fractureShatterThreshold_, 0.0, 1000.0));
        impl_->fractureShardDamping_ = static_cast<float>(finiteClamped(
            settings.value(QStringLiteral("shardDamping"))
                .toDouble(impl_->fractureShardDamping_),
            impl_->fractureShardDamping_, 0.0, 1.0));
        impl_->fractureShardGravity_ = static_cast<float>(finiteClamped(
            settings.value(QStringLiteral("shardGravity"))
                .toDouble(impl_->fractureShardGravity_),
            impl_->fractureShardGravity_, -5000.0, 5000.0));
        impl_->fractureImpactSensitivity_ = static_cast<float>(finiteClamped(
            settings.value(QStringLiteral("impactSensitivity"))
                .toDouble(impl_->fractureImpactSensitivity_),
            impl_->fractureImpactSensitivity_, 0.0, 10.0));
        impl_->fracturePreGenerate_ =
            settings.value(QStringLiteral("preGenerate"))
                .toBool(impl_->fracturePreGenerate_);
        if (settings.contains(QStringLiteral("triggerFrame"))) {
          impl_->fractureTriggerFrame_ =
              settings.value(QStringLiteral("triggerFrame"))
                  .toVariant()
                  .toLongLong();
        }
      }
    }
  } else {
    impl_->componentHost_.fromJson(QJsonArray{});
    impl_->syncBuiltinComponentDescriptors();
  }

  if (obj.contains("variants") && obj["variants"].isArray()) {
      impl_->variants_.clear();
      QJsonArray arr = obj["variants"].toArray();
      for (int i = 0; i < arr.size(); ++i) {
          QJsonObject varObj = arr[i].toObject();
          auto newVariant = std::make_unique<LayerVariant>(this, varObj["name"].toString("A").toStdString());
          newVariant->overrideFlags_ = static_cast<VariantOverrideFlags>(varObj["flags"].toInt(0));

          if (varObj.contains("opacity")) {
              const double opacity = varObj["opacity"].toDouble(1.0);
              newVariant->opacityOverride = std::isfinite(opacity)
                  ? static_cast<float>(std::clamp(opacity, 0.0, 1.0))
                  : 1.0f;
          }
          if (varObj.contains("blendMode")) {
              newVariant->blendModeOverride = static_cast<LAYER_BLEND_TYPE>(std::clamp(
                  varObj["blendMode"].toInt(), 0,
                  static_cast<int>(LAYER_BLEND_TYPE::BLEND_SILHOUETTE_LUMA)));
          }
          if (varObj.contains("transform") && varObj["transform"].isObject()) {
              QJsonObject vtrans = varObj["transform"].toObject();
              AnimatableTransform3D vt3;
              const auto finiteVariantTransformValue = [](
                  double value, double fallback) {
                  return std::isfinite(value) ? value : fallback;
              };
              RationalTime t0(0, 1);
              if (vtrans.contains("px")) {
                  vt3.setPosition(
                      t0,
                      finiteVariantTransformValue(vtrans["px"].toDouble(), 0.0),
                      finiteVariantTransformValue(vtrans["py"].toDouble(0.0), 0.0));
              }
              if (vtrans.contains("pz")) {
                  vt3.setPositionZ(
                      t0, finiteVariantTransformValue(vtrans["pz"].toDouble(), 0.0));
              }
              const bool hasVariantRotationAxes =
                  vtrans.contains("rotationX") || vtrans.contains("rotationY") ||
                  vtrans.contains("rotationZ");
              if (hasVariantRotationAxes) {
                  vt3.setRotationX(t0, static_cast<float>(finiteVariantTransformValue(
                      vtrans["rotationX"].toDouble(0.0), 0.0)));
                  vt3.setRotationY(t0, static_cast<float>(finiteVariantTransformValue(
                      vtrans["rotationY"].toDouble(0.0), 0.0)));
                  vt3.setRotationZ(t0, static_cast<float>(finiteVariantTransformValue(
                      vtrans["rotationZ"].toDouble(0.0), 0.0)));
              } else if (vtrans.contains("rx")) {
                  vt3.setRotationZ(t0, static_cast<float>(finiteVariantTransformValue(
                      vtrans["rx"].toDouble(), 0.0)));
              }
              if (vtrans.contains("sx")) {
                  vt3.setScale(
                      t0,
                      finiteVariantTransformValue(vtrans["sx"].toDouble(1.0), 1.0),
                      finiteVariantTransformValue(vtrans["sy"].toDouble(1.0), 1.0));
              }
              if (vtrans.contains("ax")) {
                  vt3.setAnchor(
                      t0,
                      finiteVariantTransformValue(vtrans["ax"].toDouble(), 0.0),
                      finiteVariantTransformValue(vtrans["ay"].toDouble(0.0), 0.0),
                      finiteVariantTransformValue(vtrans["az"].toDouble(0.0), 0.0));
              }
              newVariant->transform3DOverride = vt3;
          }

          impl_->variants_.push_back(std::move(newVariant));
      }
  }
  if (impl_->variants_.empty()) {
      impl_->variants_.push_back(std::make_unique<LayerVariant>(this, "A"));
  }

  if (obj.contains("activeVariantIndex")) {
      impl_->activeVariantIndex_ = obj["activeVariantIndex"].toInt(0);
      if (impl_->activeVariantIndex_ >= impl_->variants_.size()) {
          impl_->activeVariantIndex_ = 0;
      }
  }

  if (obj.contains("masks") && obj["masks"].isArray()) {
    impl_->maskMatteState_.setMasks(deserializeLayerMasks(obj["masks"].toArray()));
    changed();
  }

  applyPropertiesFromJson(obj);
}

} // namespace Artifact
