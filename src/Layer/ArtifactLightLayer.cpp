module;
#include <utility>
#include <algorithm>
#include <cmath>
#include <QColor>
#include <QJsonObject>
#include <QDir>
#include <QSet>
#include <QVariant>
#include <QStringList>
#include <QMatrix4x4>
#include <QVector3D>
#include <wobjectimpl.h>

module Artifact.Layer.Light;

import Artifact.Layer.Abstract;
import Artifact.Composition.Abstract;
import Artifact.Render.IRenderer;
import Animation.Transform3D;
import Time.Rational;
import Graphics.ParticleData;
import Property.Group;
import Property.Abstract;
import Property.SerializationBridge;
import Script.Expression.Evaluator;
import Color.Float;
import Math.Vec;
import Core.Light;
import Float3;

namespace Artifact {

void notifyLayerMutation(ArtifactAbstractLayer* layer, LayerDirtyFlag flag,
                         LayerDirtyReason reason);

namespace {

QColor toQColor(const ArtifactCore::FloatColor& color) {
    return QColor::fromRgbF(
        static_cast<qreal>(color.r()),
        static_cast<qreal>(color.g()),
        static_cast<qreal>(color.b()),
        static_cast<qreal>(color.a())
    );
}

double lightTimelineFps(const ArtifactLightLayer* layer)
{
    if (!layer) {
        return 30;
    }
    if (auto* comp = static_cast<ArtifactAbstractComposition*>(layer->composition())) {
        const double fps = comp->frameRate().framerate();
        if (fps > 0.0) {
            return fps;
        }
    }
    return 30;
}

bool isAnimated(const ArtifactCore::AbstractProperty& property) {
    return property.isAnimatable() ||
           property.hasExpression() ||
           property.hasEnvelopes() ||
           property.hasExternalOverride();
}

} // namespace

// --- Animated read path -----------------------------------------------------
// The light's authored value lives in Impl, but a keyed or expression-driven
// property is the source of truth once one exists. Every accessor below reads
// the property first and only falls back to Impl, so the viewport gizmo, the
// 3D render bridge and the Inspector all see the same animated number.

double ArtifactLightLayer::animatedDouble(const QString& propertyPath,
                                          double fallback) const
{
    const auto property = getProperty(propertyPath);
    if (!property || !isAnimated(*property)) {
        return fallback;
    }
    const RationalTime time(static_cast<int64_t>(currentFrame()),
                            lightTimelineFps(this));
    const QVariant value = property->interpolateValue(time);
    if (value.isValid()) {
        return value.toDouble();
    }
    if (property->hasExpression()) {
        ArtifactCore::ExpressionEvaluator evaluator;
        const QVariant expressionValue = property->evaluateValue(time, &evaluator);
        if (expressionValue.isValid()) {
            return expressionValue.toDouble();
        }
    }
    return fallback;
}

bool ArtifactLightLayer::animatedBool(const QString& propertyPath,
                                      bool fallback) const
{
    const auto property = getProperty(propertyPath);
    if (!property || !isAnimated(*property)) {
        return fallback;
    }
    const RationalTime time(static_cast<int64_t>(currentFrame()),
                            lightTimelineFps(this));
    const QVariant value = property->interpolateValue(time);
    return value.isValid() ? value.toBool() : fallback;
}

ArtifactCore::FloatColor ArtifactLightLayer::animatedColor(
    const QString& propertyPath,
    const ArtifactCore::FloatColor& fallback) const
{
    const auto property = getProperty(propertyPath);
    if (!property || !isAnimated(*property)) {
        return fallback;
    }
    const RationalTime time(static_cast<int64_t>(currentFrame()),
                            lightTimelineFps(this));
    QVariant value = property->interpolateValue(time);
    if (!value.isValid() && property->hasExpression()) {
        ArtifactCore::ExpressionEvaluator evaluator;
        value = property->evaluateValue(time, &evaluator);
    }
    const QColor qc = value.value<QColor>();
    if (!qc.isValid()) {
        return fallback;
    }
    return ArtifactCore::FloatColor(static_cast<float>(qc.redF()),
                                    static_cast<float>(qc.greenF()),
                                    static_cast<float>(qc.blueF()),
                                    static_cast<float>(qc.alphaF()));
}

// The Inspector reads a property's cached value before and after
// setLayerPropertyValue to decide whether to record an undo command. Without
// this write-back the cached copy never moves, so Light edits compared equal
// and Ctrl+Z did nothing. A keyed or expression-driven property is skipped:
// there `Impl` is no longer authoritative.
void ArtifactLightLayer::syncLightPropertyCache(const QString& propertyPath)
{
    const auto property = getProperty(propertyPath);
    if (!property) {
        return;
    }
    if ((property->isAnimatable() && property->hasKeyFrames()) ||
        property->hasExpression()) {
        return;
    }
    const QVariant mirrored = lightPropertyCacheValue(propertyPath);
    if (mirrored.isValid()) {
        property->setValue(mirrored);
    }
}

W_OBJECT_IMPL(ArtifactLightLayer)

struct ArtifactLightLayer::Impl {
    LightType type_ = LightType::Point;
    ArtifactCore::FloatColor color_{1.0f, 1.0f, 1.0f, 1.0f};
    ArtifactCore::Units::Percent intensity_{100.0f};
    ArtifactCore::Units::Pixels range_{500.0f};
    ArtifactCore::Units::Pixels areaWidth_{100.0f};
    ArtifactCore::Units::Pixels areaHeight_{100.0f};
    AreaLightShape areaShape_ = AreaLightShape::Rectangle;
    ArtifactCore::Units::Degrees coneAngle_{45.0f};
    ArtifactCore::Units::Degrees coneFeather_{10.0f};
    ArtifactCore::Units::Pixels coneLength_{300.0f};
    QString goboTexturePath_;
    float goboIntensity_ = 1.0f;
    float goboRotation_ = 0.0f;
    bool goboInvert_ = false;
    QString iesProfilePath_;
    ArtifactCore::Units::Pixels shadowRadius_{10.0f};
    bool castsShadows_ = true;
    bool glowEnabled_ = true;
    float glowSize_ = 1.0f;
    float glowIntensity_ = 1.0f;
    LightLinkMode linkMode_ = LightLinkMode::All;
    QString linkedLayerIdsText_;
    QString excludedLayerIdsText_;
};

QVariant ArtifactLightLayer::lightPropertyCacheValue(
    const QString& propertyPath) const
{
    const auto& impl = *lightImpl_;
    if (propertyPath == QStringLiteral("Light/Type")) {
        return static_cast<int>(impl.type_);
    }
    if (propertyPath == QStringLiteral("Light/Color")) {
        return toQColor(impl.color_);
    }
    if (propertyPath == QStringLiteral("Light/Intensity")) {
        return static_cast<double>(impl.intensity_.value);
    }
    if (propertyPath == QStringLiteral("Light/Range")) {
        return static_cast<double>(impl.range_.value);
    }
    if (propertyPath == QStringLiteral("Light/Area Width")) {
        return static_cast<double>(impl.areaWidth_.value);
    }
    if (propertyPath == QStringLiteral("Light/Area Height")) {
        return static_cast<double>(impl.areaHeight_.value);
    }
    if (propertyPath == QStringLiteral("Light/Area Shape")) {
        return static_cast<int>(impl.areaShape_);
    }
    if (propertyPath == QStringLiteral("Light/Cone Angle")) {
        return static_cast<double>(impl.coneAngle_.value);
    }
    if (propertyPath == QStringLiteral("Light/Cone Feather")) {
        return static_cast<double>(impl.coneFeather_.value);
    }
    if (propertyPath == QStringLiteral("Light/Cone Length")) {
        return static_cast<double>(impl.coneLength_.value);
    }
    if (propertyPath == QStringLiteral("Light/GOBO Texture")) {
        return impl.goboTexturePath_;
    }
    if (propertyPath == QStringLiteral("Light/GOBO Intensity")) {
        return static_cast<double>(impl.goboIntensity_);
    }
    if (propertyPath == QStringLiteral("Light/GOBO Rotation")) {
        return static_cast<double>(impl.goboRotation_);
    }
    if (propertyPath == QStringLiteral("Light/GOBO Invert")) {
        return impl.goboInvert_;
    }
    if (propertyPath == QStringLiteral("Light/IES Profile")) {
        return impl.iesProfilePath_;
    }
    if (propertyPath == QStringLiteral("Light/Shadows")) {
        return impl.castsShadows_;
    }
    if (propertyPath == QStringLiteral("Light/Shadow Radius")) {
        return static_cast<double>(impl.shadowRadius_.value);
    }
    if (propertyPath == QStringLiteral("Light/Glow")) {
        return impl.glowEnabled_;
    }
    if (propertyPath == QStringLiteral("Light/Glow Size")) {
        return static_cast<double>(impl.glowSize_);
    }
    if (propertyPath == QStringLiteral("Light/Glow Intensity")) {
        return static_cast<double>(impl.glowIntensity_);
    }
    if (propertyPath == QStringLiteral("Light Linking/Link Mode")) {
        return static_cast<int>(impl.linkMode_);
    }
    if (propertyPath == QStringLiteral("Light Linking/Include Layer IDs")) {
        return impl.linkedLayerIdsText_;
    }
    if (propertyPath == QStringLiteral("Light Linking/Exclude Layer IDs")) {
        return impl.excludedLayerIdsText_;
    }
    return {};
}

ArtifactLightLayer::ArtifactLightLayer()
    : lightImpl_(new Impl())
{
    setLayerName("Light 1");
    setIs3D(true);
}

ArtifactLightLayer::~ArtifactLightLayer()
{
    delete lightImpl_;
}

QJsonObject ArtifactLightLayer::toJson() const
{
  QJsonObject obj = ArtifactAbstractLayer::toJson();
  obj[QStringLiteral("type")] = static_cast<int>(LayerType::Light);
  obj[QStringLiteral("light.type")] = static_cast<int>(lightImpl_->type_);
  obj[QStringLiteral("light.color.r")] = lightImpl_->color_.r();
  obj[QStringLiteral("light.color.g")] = lightImpl_->color_.g();
  obj[QStringLiteral("light.color.b")] = lightImpl_->color_.b();
  obj[QStringLiteral("light.color.a")] = lightImpl_->color_.a();
  obj[QStringLiteral("light.intensity")] = lightImpl_->intensity_.value;
  obj[QStringLiteral("light.range")] = lightImpl_->range_.value;
  obj[QStringLiteral("light.areaWidth")] = lightImpl_->areaWidth_.value;
  obj[QStringLiteral("light.areaHeight")] = lightImpl_->areaHeight_.value;
  obj[QStringLiteral("light.areaShape")] = static_cast<int>(lightImpl_->areaShape_);
  obj[QStringLiteral("light.coneAngle")] = lightImpl_->coneAngle_.value;
  obj[QStringLiteral("light.coneFeather")] = lightImpl_->coneFeather_.value;
  obj[QStringLiteral("light.coneLength")] = lightImpl_->coneLength_.value;
  obj[QStringLiteral("light.goboTexturePath")] = lightImpl_->goboTexturePath_;
  obj[QStringLiteral("light.goboIntensity")] = lightImpl_->goboIntensity_;
  obj[QStringLiteral("light.goboRotation")] = lightImpl_->goboRotation_;
  obj[QStringLiteral("light.goboInvert")] = lightImpl_->goboInvert_;
  obj[QStringLiteral("light.iesProfilePath")] = lightImpl_->iesProfilePath_;
  obj[QStringLiteral("light.shadowRadius")] = lightImpl_->shadowRadius_.value;
  obj[QStringLiteral("light.castsShadows")] = lightImpl_->castsShadows_;
  obj[QStringLiteral("light.glowEnabled")] = lightImpl_->glowEnabled_;
  obj[QStringLiteral("light.glowSize")] = lightImpl_->glowSize_;
  obj[QStringLiteral("light.glowIntensity")] = lightImpl_->glowIntensity_;
  obj[QStringLiteral("light.linkMode")] = static_cast<int>(lightImpl_->linkMode_);
  obj[QStringLiteral("light.linkedLayerIds")] = lightImpl_->linkedLayerIdsText_;
  obj[QStringLiteral("light.excludedLayerIds")] = lightImpl_->excludedLayerIdsText_;

  // Keyframes / expressions are the source of truth once present, so they must
  // survive a save. The flat light.* scalars above only describe the static
  // fallback and are ignored by the read path while a curve exists.
  QJsonObject animated;
  for (const QString &path : animatablePropertyPaths()) {
    const auto property = getProperty(path);
    if (!property || !property->hasKeyFrames()) {
      continue;
    }
    animated[path] = ArtifactCore::PropertySerializationBridge::serializeProperty(property).keyframes;
  }
  if (!animated.isEmpty()) {
    // Expressions travel in the same bundle so a keyed light keeps its
    // expression when the curves are temporarily removed.
    for (const QString &path : animatablePropertyPaths()) {
      const auto property = getProperty(path);
      if (property && property->hasExpression()) {
        animated[path + QStringLiteral(".expression")] =
            property->getExpression();
      }
    }
  }
  if (!animated.isEmpty()) {
    obj[QStringLiteral("light.animatedProperties")] = animated;
  }
  return obj;
}

void ArtifactLightLayer::fromJsonProperties(const QJsonObject& obj)
{
  ArtifactAbstractLayer::fromJsonProperties(obj);
  if (obj.contains(QStringLiteral("light.type"))) {
    setLightType(static_cast<LightType>(std::clamp(
        obj.value(QStringLiteral("light.type")).toInt(), 0, 4)));
  }
  if (obj.contains(QStringLiteral("light.color.r")) ||
      obj.contains(QStringLiteral("light.color.g")) ||
      obj.contains(QStringLiteral("light.color.b")) ||
      obj.contains(QStringLiteral("light.color.a"))) {
    setColor(ArtifactCore::FloatColor(
        static_cast<float>(obj.value(QStringLiteral("light.color.r")).toDouble(1.0)),
        static_cast<float>(obj.value(QStringLiteral("light.color.g")).toDouble(1.0)),
        static_cast<float>(obj.value(QStringLiteral("light.color.b")).toDouble(1.0)),
        static_cast<float>(obj.value(QStringLiteral("light.color.a")).toDouble(1.0))));
  }
  if (obj.contains(QStringLiteral("light.intensity"))) setIntensity(
      ArtifactCore::Units::Percent{static_cast<float>(obj.value(
          QStringLiteral("light.intensity")).toDouble(intensity().value))});
  if (obj.contains(QStringLiteral("light.range"))) setRange(
      ArtifactCore::Units::Pixels{static_cast<float>(obj.value(
          QStringLiteral("light.range")).toDouble(range().value))});
  if (obj.contains(QStringLiteral("light.areaWidth")) ||
      obj.contains(QStringLiteral("light.areaHeight"))) {
    setAreaSize(
        ArtifactCore::Units::Pixels{static_cast<float>(obj.value(
            QStringLiteral("light.areaWidth")).toDouble(areaWidth().value))},
        ArtifactCore::Units::Pixels{static_cast<float>(obj.value(
            QStringLiteral("light.areaHeight")).toDouble(areaHeight().value))});
  }
  if (obj.contains(QStringLiteral("light.areaShape"))) setAreaShape(
      static_cast<AreaLightShape>(std::clamp(
          obj.value(QStringLiteral("light.areaShape")).toInt(), 0, 1)));
  if (obj.contains(QStringLiteral("light.coneAngle"))) setConeAngle(
      ArtifactCore::Units::Degrees{static_cast<float>(
          obj.value(QStringLiteral("light.coneAngle")).toDouble())});
  if (obj.contains(QStringLiteral("light.coneFeather"))) setConeFeather(
      ArtifactCore::Units::Degrees{static_cast<float>(
          obj.value(QStringLiteral("light.coneFeather")).toDouble())});
  if (obj.contains(QStringLiteral("light.coneLength"))) setConeLength(
      ArtifactCore::Units::Pixels{static_cast<float>(obj.value(
          QStringLiteral("light.coneLength")).toDouble(coneLength().value))});
  if (obj.contains(QStringLiteral("light.goboTexturePath"))) setGoboTexturePath(
      obj.value(QStringLiteral("light.goboTexturePath")).toString());
  if (obj.contains(QStringLiteral("light.goboIntensity"))) setGoboIntensity(
      static_cast<float>(obj.value(QStringLiteral("light.goboIntensity")).toDouble(1.0)));
  if (obj.contains(QStringLiteral("light.goboRotation"))) setGoboRotation(
      ArtifactCore::Units::Degrees{static_cast<float>(
          obj.value(QStringLiteral("light.goboRotation")).toDouble())});
  if (obj.contains(QStringLiteral("light.goboInvert"))) setGoboInvert(
      obj.value(QStringLiteral("light.goboInvert")).toBool());
  if (obj.contains(QStringLiteral("light.iesProfilePath"))) setIesProfilePath(
      obj.value(QStringLiteral("light.iesProfilePath")).toString());
  if (obj.contains(QStringLiteral("light.shadowRadius"))) setShadowRadius(
      ArtifactCore::Units::Pixels{static_cast<float>(obj.value(
          QStringLiteral("light.shadowRadius")).toDouble(shadowRadius().value))});
  if (obj.contains(QStringLiteral("light.castsShadows"))) setCastsShadows(
      obj.value(QStringLiteral("light.castsShadows")).toBool());
  if (obj.contains(QStringLiteral("light.glowEnabled"))) setGlowEnabled(
      obj.value(QStringLiteral("light.glowEnabled")).toBool(lightImpl_->glowEnabled_));
  if (obj.contains(QStringLiteral("light.glowSize"))) setGlowSize(
      static_cast<float>(obj.value(QStringLiteral("light.glowSize")).toDouble(lightImpl_->glowSize_)));
  if (obj.contains(QStringLiteral("light.glowIntensity"))) setGlowIntensity(
      static_cast<float>(obj.value(QStringLiteral("light.glowIntensity")).toDouble(lightImpl_->glowIntensity_)));
  if (obj.contains(QStringLiteral("light.linkMode"))) setLightLinkMode(
      static_cast<LightLinkMode>(std::clamp(
          obj.value(QStringLiteral("light.linkMode")).toInt(), 0, 2)));
  if (obj.contains(QStringLiteral("light.linkedLayerIds"))) setLinkedLayerIdsText(
      obj.value(QStringLiteral("light.linkedLayerIds")).toString());
  if (obj.contains(QStringLiteral("light.excludedLayerIds"))) setExcludedLayerIdsText(
      obj.value(QStringLiteral("light.excludedLayerIds")).toString());

  // Restore curves and expressions after the static values above: declaring
  // the property groups first is what puts the animatable flags in place, and
  // the curve then takes precedence over the flat fallback on the read path.
  const QJsonValue animatedValue = obj.value(QStringLiteral("light.animatedProperties"));
  if (animatedValue.isObject()) {
    const QJsonObject animated = animatedValue.toObject();
    // Build the groups once so each path is declared animatable, then attach
    // the serialized curves.
    static_cast<void>(getLayerPropertyGroups());
    for (const QString &path : animatablePropertyPaths()) {
      auto property = getProperty(path);
      if (!property) {
        continue;
      }
      property->setAnimatable(true);
      if (animated.contains(path) && animated.value(path).isArray()) {
        ArtifactCore::SerializedProperty serialized;
        serialized.name = path;
        serialized.type = static_cast<int>(property->getType());
        serialized.value = QJsonValue::fromVariant(property->getValue());
        serialized.keyframes = animated.value(path).toArray();
        ArtifactCore::PropertySerializationBridge::deserializeProperty(
            property, serialized);
      }
      const QString expressionKey = path + QStringLiteral(".expression");
      if (animated.contains(expressionKey)) {
        property->setExpression(animated.value(expressionKey).toString());
      }
    }
    notifyLayerMutation(this, LayerDirtyFlag::Property,
                        LayerDirtyReason::PropertyChanged);
  }
}

void ArtifactLightLayer::draw(ArtifactIRenderer* renderer) {
  if (!renderer || !isVisible()) {
    return;
  }

  // Get position from 3D transform at current frame
  const RationalTime frameTime(currentFrame(), lightTimelineFps(this));
  const auto &t3 = transform3D();
  const QVector3D pos(
      static_cast<float>(t3.positionXAt(frameTime)),
      static_cast<float>(t3.positionYAt(frameTime)),
      static_cast<float>(t3.positionZAt(frameTime))
  );

  const auto type = lightType();
  const auto lightColor = color();
  const float intensityScale = std::clamp(
      intensity().value / 100.0f, 0.2f, 4.0f);
  const ArtifactCore::FloatColor tintColor{
      std::min(1.0f, lightColor.r() * 0.85f + 0.10f * intensityScale),
      std::min(1.0f, lightColor.g() * 0.95f + 0.12f * intensityScale),
      std::min(1.0f, lightColor.b() * 1.05f + 0.25f * intensityScale),
      std::min(1.0f, lightColor.a() * (0.38f + 0.62f * std::min(1.0f, intensityScale)))};

  // Animated values are read through the public getters so a keyed light's
  // gizmo tracks the same number the 3D render bridge consumes.
  const bool shadowsEnabled = castsShadows();
  const float shadowRadiusValue = shadowRadius().value;
  const float coneAngleValue = coneAngle().value;
  const float coneFeatherValue = coneFeather().value;
  const float coneLengthValue = coneLength().value;
  const float rangeValue = range().value;
  const float areaWidthValue = areaWidth().value;
  const float areaHeightValue = areaHeight().value;
  const AreaLightShape shape = areaShape();

  // Calculate gizmo size (scale inversely with zoom to keep constant screen size if desired,
  // or just use a fixed 3D size). Here we use a fixed size that's easy to see.
  const float zoom = renderer->getZoom();
  const float baseSize = 15.0f * intensityScale / (zoom > 0.001f ? zoom : 1.0f);

  // Use renderer's gizmo APIs
  using namespace Artifact::Detail;
  float3 p{pos.x(), pos.y(), pos.z()};

  // Main "bulb" representation: 3 orthogonal rings
  renderer->drawGizmoRing(p, float3{1, 0, 0}, baseSize, tintColor, 1.0f);
  renderer->drawGizmoRing(p, float3{0, 1, 0}, baseSize, tintColor, 1.0f);
  renderer->drawGizmoRing(p, float3{0, 0, 1}, baseSize, tintColor, 1.0f);

  if (shadowsEnabled) {
    const float shadowRing = baseSize + std::max(
        2.0f, shadowRadiusValue * 0.05f);
    renderer->drawGizmoRing(p, float3{0, 1, 0}, shadowRing,
                            ArtifactCore::FloatColor{lightColor.r(), lightColor.g(),
                                                     lightColor.b(), 0.18f},
                            1.0f);
  }

  QMatrix4x4 m = getGlobalTransform4x4();
  // The local-space +Z axis, transformed by the layer's 3D transform, gives
  // the light's "outgoing" axis for Point/Spot/Area. Parallel (Directional)
  // light is intentionally position-less: its forward is the *opposite* of
  // +Z (the direction the light travels), so the gizmo points the way the
  // rays go. See "Parallel light gizmo" below.
  QVector3D forward = m.mapVector(QVector3D(0, 0, 1.0f));
  if (forward.lengthSquared() <= 0.000001f) {
    forward = QVector3D(0, 0, 1);
  } else {
    forward.normalize();
  }
  const QVector3D tip = pos + forward * (baseSize * 2.4f);
  const QVector3D side = m.mapVector(QVector3D(1, 0, 0)).normalized() * (baseSize * 0.7f);
  const QVector3D up = m.mapVector(QVector3D(0, 1, 0)).normalized() * (baseSize * 0.7f);

  // Shadow cue: render a soft secondary shape near the bulb whose placement
  // and form depend on the light type, instead of a single Y-axis ring that
  // exists for every type. Point: 3-axis wider ring; Spot: a thin inner cone
  // surface; Area: a thin inner disk on the same normal; Parallel/Ambient:
  // no shadow cue (the concept does not apply in their reference frame).
  if (shadowsEnabled) {
    const ArtifactCore::FloatColor shadowTint{
        lightColor.r(), lightColor.g(), lightColor.b(), 0.18f};
    const float shadowSize =
        baseSize + std::max(2.0f, shadowRadiusValue * 0.05f);
    if (type == LightType::Point) {
      renderer->drawGizmoRing(p, float3{1, 0, 0}, shadowSize, shadowTint, 0.9f);
      renderer->drawGizmoRing(p, float3{0, 1, 0}, shadowSize, shadowTint, 0.9f);
      renderer->drawGizmoRing(p, float3{0, 0, 1}, shadowSize, shadowTint, 0.9f);
    } else if (type == LightType::Spot) {
      const float coneLength = std::max(1.0f, coneLengthValue);
      const float coneRadius = std::tan(std::clamp(coneAngleValue,
                                                    0.1f, 179.0f) *
                                        3.14159265f / 360.0f) * coneLength;
      const QVector3D coneCenter = pos + forward * coneLength;
      renderer->drawGizmoRing(
          float3{coneCenter.x(), coneCenter.y(), coneCenter.z()},
          float3{forward.x(), forward.y(), forward.z()},
          coneRadius * 0.95f, shadowTint, 0.9f);
    } else if (type == LightType::Area) {
      const float shadowRadius = std::max(
          1.0f, std::min(areaWidthValue, areaHeightValue) * 0.5f);
      const QVector3D normal = m.mapVector(QVector3D(0, 0, 1)).normalized();
      renderer->drawGizmoRing(
          float3{pos.x(), pos.y(), pos.z()},
          float3{normal.x(), normal.y(), normal.z()},
          shadowRadius * 0.95f, shadowTint, 0.9f);
    }
  }

  // Direction indicators for oriented lights.
  if (type == LightType::Spot) {
    renderer->drawGizmoArrow(p, float3{tip.x(), tip.y(), tip.z()}, tintColor, baseSize);
  }

  if (type == LightType::Point) {
    const float rangeVisual = std::max(baseSize * 1.5f, rangeValue);
    const ArtifactCore::FloatColor rangeColor{lightColor.r(), lightColor.g(),
                                               lightColor.b(), 0.16f};
    renderer->drawGizmoRing(p, float3{1, 0, 0}, rangeVisual, rangeColor, 0.8f);
    renderer->drawGizmoRing(p, float3{0, 1, 0}, rangeVisual, rangeColor, 0.8f);
    renderer->drawGizmoRing(p, float3{0, 0, 1}, rangeVisual, rangeColor, 0.8f);
    renderer->drawGizmoLine(float3{pos.x() - side.x(), pos.y() - side.y(), pos.z() - side.z()},
                            float3{pos.x() + side.x(), pos.y() + side.y(), pos.z() + side.z()},
                            tintColor, 1.0f);
    renderer->drawGizmoLine(float3{pos.x() - up.x(), pos.y() - up.y(), pos.z() - up.z()},
                            float3{pos.x() + up.x(), pos.y() + up.y(), pos.z() + up.z()},
                            tintColor, 1.0f);
  } else if (type == LightType::Ambient) {
    renderer->drawGizmoRing(p, float3{0, 1, 0}, baseSize * 1.35f, tintColor, 1.0f);
  } else if (type == LightType::Area) {
    if (shape == AreaLightShape::Disk) {
      const float radius = std::max(
          1.0f, std::min(areaWidthValue, areaHeightValue) * 0.5f);
      const QVector3D normal = m.mapVector(QVector3D(0, 0, 1)).normalized();
      renderer->drawGizmoRing(float3{pos.x(), pos.y(), pos.z()},
                              float3{normal.x(), normal.y(), normal.z()},
                              radius, tintColor, 1.2f);
    } else {
      const QVector3D areaSide = m.mapVector(QVector3D(areaWidthValue * 0.5f, 0, 0));
      const QVector3D areaUp = m.mapVector(QVector3D(0, areaHeightValue * 0.5f, 0));
      const QVector3D a = pos - areaSide - areaUp;
      const QVector3D b = pos + areaSide - areaUp;
      const QVector3D c = pos + areaSide + areaUp;
      const QVector3D d = pos - areaSide + areaUp;
      renderer->drawGizmoLine({a.x(), a.y(), a.z()}, {b.x(), b.y(), b.z()}, tintColor, 1.2f);
      renderer->drawGizmoLine({b.x(), b.y(), b.z()}, {c.x(), c.y(), c.z()}, tintColor, 1.2f);
      renderer->drawGizmoLine({c.x(), c.y(), c.z()}, {d.x(), d.y(), d.z()}, tintColor, 1.2f);
      renderer->drawGizmoLine({d.x(), d.y(), d.z()}, {a.x(), a.y(), a.z()}, tintColor, 1.2f);
    }
    const QVector3D directionTip = pos + forward * std::max(baseSize * 2.0f, 24.0f);
    renderer->drawGizmoArrow(float3{pos.x(), pos.y(), pos.z()},
                             float3{directionTip.x(), directionTip.y(), directionTip.z()},
                             tintColor, baseSize * 0.8f);
  } else if (type == LightType::Spot) {
    renderer->drawGizmoLine(float3{pos.x(), pos.y(), pos.z()},
                            float3{tip.x(), tip.y(), tip.z()}, tintColor, 1.0f);
    renderer->drawGizmoRing(float3{tip.x(), tip.y(), tip.z()}, float3{0, 1, 0},
                            baseSize * 0.75f, tintColor, 1.0f);

    // Spot cone: coneLength_ is the single authored reach. It drives both the
    // gizmo here and the shading attenuation in makeSceneLightFromLayer, so
    // the wireframe always ends where the light stops reaching. The separate
    // range_ ring is no longer drawn because it would reintroduce a second,
    // unrelated "how far does this reach" value (see the 2026-10-01 fix).
    const float coneLength = std::max(1.0f, coneLengthValue);
    const float coneRadius = std::tan(std::clamp(coneAngleValue,
                                                  0.1f, 179.0f) *
                                      3.14159265f / 360.0f) * coneLength;
    QVector3D coneSide = m.mapVector(QVector3D(1, 0, 0));
    QVector3D coneUp = m.mapVector(QVector3D(0, 1, 0));
    if (coneSide.lengthSquared() <= 0.000001f) coneSide = QVector3D(1, 0, 0);
    if (coneUp.lengthSquared() <= 0.000001f) coneUp = QVector3D(0, 1, 0);
    coneSide.normalize();
    coneUp.normalize();
    const QVector3D coneCenter = pos + forward * coneLength;
    const ArtifactCore::FloatColor coneColor{lightColor.r(), lightColor.g(),
                                             lightColor.b(), 0.72f};
    const ArtifactCore::FloatColor featherColor{lightColor.r(), lightColor.g(),
                                                 lightColor.b(), 0.30f};
    renderer->drawGizmoRing(float3{coneCenter.x(), coneCenter.y(), coneCenter.z()},
                            float3{forward.x(), forward.y(), forward.z()}, coneRadius,
                            coneColor, 1.2f);
    for (const float signX : {-1.0f, 1.0f}) {
      for (const float signY : {-1.0f, 1.0f}) {
        const QVector3D edge = coneCenter + coneSide * (coneRadius * signX)
                               + coneUp * (coneRadius * signY);
        renderer->drawGizmoLine(float3{pos.x(), pos.y(), pos.z()},
                                float3{edge.x(), edge.y(), edge.z()}, coneColor, 1.0f);
      }
    }
    // Feather ring: inner edge = outer edge - feather angle (inward). Always
    // shown when feather is non-zero, even if it is very small, so the user
    // can see the soft band develop live as they drag the property.
    if (coneFeatherValue > 0.0f) {
      const float featherAngle = std::max(0.0f, coneAngleValue - coneFeatherValue);
      if (featherAngle < coneAngleValue) {
        const float innerRadius = std::tan(featherAngle * 3.14159265f / 360.0f) *
                                  coneLength;
        renderer->drawGizmoRing(float3{coneCenter.x(), coneCenter.y(), coneCenter.z()},
                                float3{forward.x(), forward.y(), forward.z()},
                                innerRadius, featherColor, 1.0f);
      }
    }
  } else if (type == LightType::Parallel) {
    // Parallel (Directional) light is position-less. Draw the sun-style
    // gizmo at the layer's position with an arrow that points along the
    // *incoming* ray direction (i.e. the opposite of the layer's local +Z,
    // which is the direction rays travel). The crossbar at the tip marks
    // the incoming ray plane.
    const QVector3D incoming = -forward;
    renderer->drawGizmoLine(float3{pos.x(), pos.y(), pos.z()},
                            float3{pos.x() + incoming.x() * (baseSize * 2.4f),
                                   pos.y() + incoming.y() * (baseSize * 2.4f),
                                   pos.z() + incoming.z() * (baseSize * 2.4f)},
                            tintColor, 1.0f);
    renderer->drawGizmoLine(
        float3{pos.x() + incoming.x() * (baseSize * 2.4f) - side.x(),
               pos.y() + incoming.y() * (baseSize * 2.4f) - side.y(),
               pos.z() + incoming.z() * (baseSize * 2.4f) - side.z()},
        float3{pos.x() + incoming.x() * (baseSize * 2.4f) + side.x(),
               pos.y() + incoming.y() * (baseSize * 2.4f) + side.y(),
               pos.z() + incoming.z() * (baseSize * 2.4f) + side.z()},
        tintColor, 0.9f);
    renderer->drawGizmoLine(
        float3{pos.x() + incoming.x() * (baseSize * 2.4f) - up.x(),
               pos.y() + incoming.y() * (baseSize * 2.4f) - up.y(),
               pos.z() + incoming.z() * (baseSize * 2.4f) - up.z()},
        float3{pos.x() + incoming.x() * (baseSize * 2.4f) + up.x(),
               pos.y() + incoming.y() * (baseSize * 2.4f) + up.y(),
               pos.z() + incoming.z() * (baseSize * 2.4f) + up.z()},
        tintColor, 0.9f);
  }

  // The additive glow sprite is part of the exported image, so it is shared
  // with the offline render queue through drawFinalRenderGlow().
  drawFinalRenderGlow(renderer);
}

void ArtifactLightLayer::drawFinalRenderGlow(ArtifactIRenderer* renderer)
{
  if (!renderer || !isVisible()) {
    return;
  }
  // Parallel is direction-only and Ambient has no meaningful origin, so only
  // positioned lights emit a visible sprite. The animated getters are used so
  // a keyed Glow Size / Intensity stays in sync with the exported frame.
  const auto type = lightType();
  if (!glowEnabled() ||
      (type != LightType::Point && type != LightType::Spot &&
       type != LightType::Area)) {
    return;
  }

  const RationalTime frameTime(currentFrame(), lightTimelineFps(this));
  const auto &t3 = transform3D();
  const QVector3D pos(
      static_cast<float>(t3.positionXAt(frameTime)),
      static_cast<float>(t3.positionYAt(frameTime)),
      static_cast<float>(t3.positionZAt(frameTime)));

  const float falloffBase = type == LightType::Spot
      ? std::max(1.0f, coneLength().value)
      : std::max(1.0f, range().value);
  const float glowRadius = std::clamp(
      falloffBase * 0.25f * glowSize(), 1.0f, 100000.0f);
  const float glowAlpha = std::clamp(
      (intensity().value / 100.0f) * glowIntensity() * opacity(),
      0.0f, 1.0f);
  if (glowAlpha <= 0.001f) {
    return;
  }

  const auto lightColor = color();
  ArtifactCore::ParticleRenderData glowData;
  glowData.frameNumber = currentFrame();
  glowData.options.blend = ArtifactCore::ParticleBlendPolicy::Additive;
  glowData.options.billboard = ArtifactCore::ParticleBillboardPolicy::ScreenAligned;
  glowData.options.depthTest = false;
  glowData.options.depthWrite = false;
  ArtifactCore::ParticleVertex glowVertex;
  glowVertex.px = pos.x();
  glowVertex.py = pos.y();
  glowVertex.pz = pos.z();
  glowVertex.ppx = glowVertex.px;
  glowVertex.ppy = glowVertex.py;
  glowVertex.ppz = glowVertex.pz;
  glowVertex.vx = 0.0f;
  glowVertex.vy = 0.0f;
  glowVertex.vz = 0.0f;
  glowVertex.r = lightColor.r();
  glowVertex.g = lightColor.g();
  glowVertex.b = lightColor.b();
  glowVertex.a = glowAlpha;
  glowVertex.size = glowRadius;
  glowVertex.stretch = 1.0f;
  glowVertex.rotation = 0.0f;
  glowVertex.age = 0.0f;
  glowVertex.lifetime = 1.0f;
  glowData.particles.push_back(glowVertex);
  renderer->drawParticles(std::move(glowData));
}

LightType ArtifactLightLayer::lightType() const { return lightImpl_->type_; }
void ArtifactLightLayer::setLightType(LightType t) {
  lightImpl_->type_ = static_cast<LightType>(std::clamp(
      static_cast<int>(t), 0, 4));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::FloatColor ArtifactLightLayer::color() const {
  return animatedColor(QStringLiteral("Light/Color"), lightImpl_->color_);
}
void ArtifactLightLayer::setColor(const ArtifactCore::FloatColor& c) {
  lightImpl_->color_ = c;
  syncLightPropertyCache(QStringLiteral("Light/Color"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Percent ArtifactLightLayer::intensity() const {
  return ArtifactCore::Units::Percent{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Intensity"),
                     lightImpl_->intensity_.value))};
}
void ArtifactLightLayer::setIntensity(ArtifactCore::Units::Percent intensity) {
  lightImpl_->intensity_ = intensity;
  syncLightPropertyCache(QStringLiteral("Light/Intensity"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Pixels ArtifactLightLayer::range() const {
  return ArtifactCore::Units::Pixels{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Range"), lightImpl_->range_.value))};
}
void ArtifactLightLayer::setRange(ArtifactCore::Units::Pixels range)
{
  lightImpl_->range_ = ArtifactCore::Units::Pixels{
      std::max(1.0f, range.value)};
  syncLightPropertyCache(QStringLiteral("Light/Range"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Pixels ArtifactLightLayer::areaWidth() const {
  return ArtifactCore::Units::Pixels{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Area Width"),
                     lightImpl_->areaWidth_.value))};
}
ArtifactCore::Units::Pixels ArtifactLightLayer::areaHeight() const {
  return ArtifactCore::Units::Pixels{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Area Height"),
                     lightImpl_->areaHeight_.value))};
}
void ArtifactLightLayer::setAreaSize(ArtifactCore::Units::Pixels width,
                                     ArtifactCore::Units::Pixels height)
{
  lightImpl_->areaWidth_ = ArtifactCore::Units::Pixels{
      std::max(1.0f, width.value)};
  lightImpl_->areaHeight_ = ArtifactCore::Units::Pixels{
      std::max(1.0f, height.value)};
  syncLightPropertyCache(QStringLiteral("Light/Area Width"));
  syncLightPropertyCache(QStringLiteral("Light/Area Height"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

AreaLightShape ArtifactLightLayer::areaShape() const { return lightImpl_->areaShape_; }
void ArtifactLightLayer::setAreaShape(AreaLightShape shape)
{
  lightImpl_->areaShape_ = static_cast<AreaLightShape>(std::clamp(
      static_cast<int>(shape), 0, 1));
  syncLightPropertyCache(QStringLiteral("Light/Area Shape"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Degrees ArtifactLightLayer::coneAngle() const {
  return ArtifactCore::Units::Degrees{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Cone Angle"),
                     lightImpl_->coneAngle_.value))};
}
void ArtifactLightLayer::setConeAngle(ArtifactCore::Units::Degrees degrees)
{
  lightImpl_->coneAngle_ = ArtifactCore::Units::Degrees{
      std::clamp(degrees.value, 0.1f, 179.0f)};
  lightImpl_->coneFeather_ = ArtifactCore::Units::Degrees{
      std::clamp(lightImpl_->coneFeather_.value, 0.0f,
                 lightImpl_->coneAngle_.value)};
  syncLightPropertyCache(QStringLiteral("Light/Cone Angle"));
  syncLightPropertyCache(QStringLiteral("Light/Cone Feather"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Degrees ArtifactLightLayer::coneFeather() const {
  return ArtifactCore::Units::Degrees{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Cone Feather"),
                     lightImpl_->coneFeather_.value))};
}
void ArtifactLightLayer::setConeFeather(ArtifactCore::Units::Degrees degrees)
{
  lightImpl_->coneFeather_ = ArtifactCore::Units::Degrees{
      std::clamp(degrees.value, 0.0f, lightImpl_->coneAngle_.value)};
  syncLightPropertyCache(QStringLiteral("Light/Cone Feather"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Pixels ArtifactLightLayer::coneLength() const {
  return ArtifactCore::Units::Pixels{static_cast<float>(
      animatedDouble(QStringLiteral("Light/Cone Length"),
                     lightImpl_->coneLength_.value))};
}
void ArtifactLightLayer::setConeLength(ArtifactCore::Units::Pixels length)
{
  lightImpl_->coneLength_ = ArtifactCore::Units::Pixels{
      std::max(1.0f, length.value)};
  syncLightPropertyCache(QStringLiteral("Light/Cone Length"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

QString ArtifactLightLayer::goboTexturePath() const { return lightImpl_->goboTexturePath_; }
void ArtifactLightLayer::setGoboTexturePath(const QString& path)
{
  const QString trimmedPath = path.trimmed();
  lightImpl_->goboTexturePath_ = trimmedPath.isEmpty()
      ? QString{}
      : QDir::cleanPath(trimmedPath);
  syncLightPropertyCache(QStringLiteral("Light/GOBO Texture"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}
float ArtifactLightLayer::goboIntensity() const {
  return static_cast<float>(animatedDouble(
      QStringLiteral("Light/GOBO Intensity"),
      static_cast<double>(lightImpl_->goboIntensity_)));
}
void ArtifactLightLayer::setGoboIntensity(float intensity)
{
  lightImpl_->goboIntensity_ = std::clamp(intensity, 0.0f, 1.0f);
  syncLightPropertyCache(QStringLiteral("Light/GOBO Intensity"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}
ArtifactCore::Units::Degrees ArtifactLightLayer::goboRotation() const {
  return ArtifactCore::Units::Degrees{static_cast<float>(animatedDouble(
      QStringLiteral("Light/GOBO Rotation"),
      static_cast<double>(lightImpl_->goboRotation_)))};
}
void ArtifactLightLayer::setGoboRotation(ArtifactCore::Units::Degrees degrees)
{
  lightImpl_->goboRotation_ = std::fmod(degrees.value, 360.0f);
  syncLightPropertyCache(QStringLiteral("Light/GOBO Rotation"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}
bool ArtifactLightLayer::goboInvert() const { return lightImpl_->goboInvert_; }
void ArtifactLightLayer::setGoboInvert(bool enabled)
{
  lightImpl_->goboInvert_ = enabled;
  syncLightPropertyCache(QStringLiteral("Light/GOBO Invert"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

QString ArtifactLightLayer::iesProfilePath() const
{
  return lightImpl_->iesProfilePath_;
}
void ArtifactLightLayer::setIesProfilePath(const QString& path)
{
  const QString trimmedPath = path.trimmed();
  lightImpl_->iesProfilePath_ = trimmedPath.isEmpty()
      ? QString{}
      : QDir::cleanPath(trimmedPath);
  syncLightPropertyCache(QStringLiteral("Light/IES Profile"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Units::Pixels ArtifactLightLayer::shadowRadius() const {
  return ArtifactCore::Units::Pixels{static_cast<float>(animatedDouble(
      QStringLiteral("Light/Shadow Radius"),
      static_cast<double>(lightImpl_->shadowRadius_.value)))};
}
void ArtifactLightLayer::setShadowRadius(ArtifactCore::Units::Pixels radius) {
  // UI radius maps to Core softness via /10; MeshRenderer clamps softness to
  // 0..2, so 0..20 is the effective range. Keep the stored value in range so
  // the slider, JSON, and rendered result agree.
  lightImpl_->shadowRadius_ = ArtifactCore::Units::Pixels{
      std::isfinite(radius.value)
          ? std::clamp(radius.value, 0.0f, 20.0f)
          : 10.0f};
  syncLightPropertyCache(QStringLiteral("Light/Shadow Radius"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

bool ArtifactLightLayer::castsShadows() const {
  return animatedBool(QStringLiteral("Light/Shadows"),
                      lightImpl_->castsShadows_);
}
void ArtifactLightLayer::setCastsShadows(bool e) {
  lightImpl_->castsShadows_ = e;
  syncLightPropertyCache(QStringLiteral("Light/Shadows"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

bool ArtifactLightLayer::glowEnabled() const {
  return animatedBool(QStringLiteral("Light/Glow"), lightImpl_->glowEnabled_);
}
void ArtifactLightLayer::setGlowEnabled(bool e) {
  lightImpl_->glowEnabled_ = e;
  syncLightPropertyCache(QStringLiteral("Light/Glow"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

float ArtifactLightLayer::glowSize() const {
  return static_cast<float>(animatedDouble(
      QStringLiteral("Light/Glow Size"),
      static_cast<double>(lightImpl_->glowSize_)));
}
void ArtifactLightLayer::setGlowSize(float multiplier)
{
  lightImpl_->glowSize_ = std::isfinite(multiplier)
      ? std::clamp(multiplier, 0.0f, 8.0f)
      : 1.0f;
  syncLightPropertyCache(QStringLiteral("Light/Glow Size"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

float ArtifactLightLayer::glowIntensity() const {
  return static_cast<float>(animatedDouble(
      QStringLiteral("Light/Glow Intensity"),
      static_cast<double>(lightImpl_->glowIntensity_)));
}
void ArtifactLightLayer::setGlowIntensity(float multiplier)
{
  lightImpl_->glowIntensity_ = std::isfinite(multiplier)
      ? std::clamp(multiplier, 0.0f, 4.0f)
      : 1.0f;
  syncLightPropertyCache(QStringLiteral("Light/Glow Intensity"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

LightLinkMode ArtifactLightLayer::lightLinkMode() const { return lightImpl_->linkMode_; }
void ArtifactLightLayer::setLightLinkMode(LightLinkMode mode)
{
  lightImpl_->linkMode_ = static_cast<LightLinkMode>(std::clamp(
      static_cast<int>(mode), 0, 2));
  syncLightPropertyCache(QStringLiteral("Light Linking/Link Mode"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

QString ArtifactLightLayer::linkedLayerIdsText() const { return lightImpl_->linkedLayerIdsText_; }
void ArtifactLightLayer::setLinkedLayerIdsText(const QString& ids)
{
  lightImpl_->linkedLayerIdsText_ = ids.trimmed();
  syncLightPropertyCache(QStringLiteral("Light Linking/Include Layer IDs"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

QString ArtifactLightLayer::excludedLayerIdsText() const { return lightImpl_->excludedLayerIdsText_; }
void ArtifactLightLayer::setExcludedLayerIdsText(const QString& ids)
{
  lightImpl_->excludedLayerIdsText_ = ids.trimmed();
  syncLightPropertyCache(QStringLiteral("Light Linking/Exclude Layer IDs"));
  notifyLayerMutation(this, LayerDirtyFlag::Property,
                      LayerDirtyReason::PropertyChanged);
}

ArtifactCore::Light ArtifactLightLayer::toSceneLight() const
{
  ArtifactCore::Light light;
  switch (lightImpl_->type_) {
  case LightType::Point:
    light.setType(ArtifactCore::LightType::Point);
    break;
  case LightType::Spot:
    light.setType(ArtifactCore::LightType::Spot);
    break;
  case LightType::Parallel:
    light.setType(ArtifactCore::LightType::Directional);
    break;
  case LightType::Ambient:
    light.setType(ArtifactCore::LightType::Ambient);
    break;
  case LightType::Area:
    light.setType(ArtifactCore::LightType::Area);
    break;
  }

  const auto lightColor = color();
  light.setColor(ArtifactCore::float3<float>{
      lightColor.r(), lightColor.g(), lightColor.b()});
  light.setIntensity(std::max(0.0f, intensity().value / 100.0f));

  const QMatrix4x4 globalMat = getGlobalTransform4x4();
  const QVector3D position = globalMat.map(QVector3D(0.0f, 0.0f, 0.0f));
  QVector3D direction = globalMat.mapVector(QVector3D(0.0f, 0.0f, 1.0f));
  if (direction.lengthSquared() <= 0.000001f) {
    direction = QVector3D(0.0f, 0.0f, 1.0f);
  } else {
    direction.normalize();
  }
  light.setPosition(
      ArtifactCore::Coordinates::worldPoint3FromQVector3D(position));
  light.setDirection(
      ArtifactCore::Coordinates::worldVectorFromQVector3D(direction));

  if (lightImpl_->type_ == LightType::Point) {
    light.setRange(range());
  }
  if (lightImpl_->type_ == LightType::Spot) {
    // coneLength is the single authored reach for a Spot; it drives both the
    // shading attenuation and the shadow frustum.
    light.setRange(coneLength());
    const auto outerHalfAngle = coneAngle() * 0.5f;
    const ArtifactCore::Units::Degrees innerHalfAngle{
        std::max(0.0f, (coneAngle() - coneFeather()).value) * 0.5f};
    light.setCutoff(innerHalfAngle, outerHalfAngle);
    light.setGoboTexturePath(goboTexturePath().toStdString());
    light.setGoboIntensity(goboIntensity());
    light.setGoboRotation(goboRotation());
    light.setGoboInvert(goboInvert());
    light.setIesProfilePath(iesProfilePath().toStdString());
  }
  if (lightImpl_->type_ == LightType::Area) {
    // Area falloff is owned by the shader's areaScale/distance^2 term; adding
    // Range on top would apply a second inverse-square. Range only bounds the
    // gizmo here. A Disk is authored square because the shader derives its
    // luminous area from AreaSize.x.
    const auto width = areaWidth();
    const auto height = areaHeight();
    if (areaShape() == AreaLightShape::Disk) {
      const float diskExtent = std::max(width.value, height.value);
      light.setAreaSize(ArtifactCore::Units::Pixels{diskExtent},
                        ArtifactCore::Units::Pixels{diskExtent});
    } else {
      light.setAreaSize(width, height);
    }
    light.setAreaShape(static_cast<int>(areaShape()));
  }

  // UI radius 0..20 maps to Core softness 0..2 (MeshRenderer's 3x3 PCF path).
  light.setCastsShadows(castsShadows());
  light.setShadowSoftness(shadowRadius().value / 10.0f);
  return light;
}

bool ArtifactLightLayer::affectsLayer(
    const ArtifactAbstractLayer* targetLayer) const
{
  if (!targetLayer) {
    return false;
  }
  // Link-mode list ids are compared against the layer's stable id, exactly as
  // the Timeline quick-link actions store them.
  const auto parseIds = [](const QString& text) {
    QSet<QString> ids;
    for (const auto& token : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
      const QString id = token.trimmed();
      if (!id.isEmpty()) {
        ids.insert(id);
      }
    }
    return ids;
  };
  const QString targetId = targetLayer->id().toString();
  switch (lightImpl_->linkMode_) {
  case LightLinkMode::All:
    return true;
  case LightLinkMode::IncludeOnly:
    return parseIds(lightImpl_->linkedLayerIdsText_).contains(targetId);
  case LightLinkMode::ExcludeList:
    return !parseIds(lightImpl_->excludedLayerIdsText_).contains(targetId);
  }
  return true;
}

const std::vector<QString>& ArtifactLightLayer::animatablePropertyPaths()
{
  static const std::vector<QString> paths = {
      QStringLiteral("Light/Color"),
      QStringLiteral("Light/Intensity"),
      QStringLiteral("Light/Range"),
      QStringLiteral("Light/Area Width"),
      QStringLiteral("Light/Area Height"),
      QStringLiteral("Light/Cone Angle"),
      QStringLiteral("Light/Cone Feather"),
      QStringLiteral("Light/Cone Length"),
      QStringLiteral("Light/GOBO Intensity"),
      QStringLiteral("Light/GOBO Rotation"),
      QStringLiteral("Light/Shadow Radius"),
      QStringLiteral("Light/Glow Size"),
      QStringLiteral("Light/Glow Intensity"),
  };
  return paths;
}

std::vector<ArtifactCore::PropertyGroup> ArtifactLightLayer::getLayerPropertyGroups() const
{
    auto groups = ArtifactAbstractLayer::getLayerPropertyGroups();

    // Marks the light's value properties animatable so the Inspector offers
    // the stopwatch / keyframe / expression controls and the dope sheet
    // collects their keys. Structural switches (Light/Type, Light/Area Shape,
    // Light Linking/*) stay animatable-free: they decide WHICH paths exist,
    // so keying them would orphan curves whenever the switch changes.
    const auto animatablePaths = animatablePropertyPaths();
    const auto asAnimatable = [this, &animatablePaths](const QString &path) {
      return std::find(animatablePaths.cbegin(), animatablePaths.cend(), path) !=
             animatablePaths.cend();
    };

    ArtifactCore::PropertyGroup lightOptions("Light");

    auto typeProp = persistentLayerProperty(QStringLiteral("Light/Type"),
                                            ArtifactCore::PropertyType::Integer,
                                            static_cast<int>(lightImpl_->type_), -150);
    typeProp->setTooltip(QStringLiteral("0: Point, 1: Spot, 2: Parallel, 3: Ambient, 4: Area"));
    lightOptions.addProperty(typeProp);

    auto colorProp = persistentLayerProperty(QStringLiteral("Light/Color"),
                                             ArtifactCore::PropertyType::Color,
                                             toQColor(lightImpl_->color_), -145);
    colorProp->setAnimatable(asAnimatable(QStringLiteral("Light/Color")));
    lightOptions.addProperty(colorProp);

    auto intensityProp = persistentLayerProperty(QStringLiteral("Light/Intensity"),
                                                 ArtifactCore::PropertyType::Float,
                                                 static_cast<double>(lightImpl_->intensity_.value), -140);
    intensityProp->setAnimatable(asAnimatable(QStringLiteral("Light/Intensity")));
    intensityProp->setHardRange(0.0, 1000.0);
    intensityProp->setSoftRange(0.0, 250.0);
    intensityProp->setUnit(QStringLiteral("%"));
    lightOptions.addProperty(intensityProp);

    // Range is the reach for Point and Area only. Spot uses Cone Length as its
    // single authored reach, so showing Range there would offer two competing
    // "how far" values for one light.
    if (lightImpl_->type_ == LightType::Point || lightImpl_->type_ == LightType::Area) {
    auto rangeProp = persistentLayerProperty(
        QStringLiteral("Light/Range"), ArtifactCore::PropertyType::Float,
        static_cast<double>(lightImpl_->range_.value), -139);
    rangeProp->setAnimatable(asAnimatable(QStringLiteral("Light/Range")));
    rangeProp->setHardRange(1.0, 100000.0);
    rangeProp->setSoftRange(25.0, 5000.0);
    rangeProp->setUnit(QStringLiteral("px"));
    rangeProp->setTooltip(QStringLiteral("Effective point/area light range"));
    lightOptions.addProperty(rangeProp);
    }

    if (lightImpl_->type_ == LightType::Area) {
    auto widthProp = persistentLayerProperty(QStringLiteral("Light/Area Width"),
                                             ArtifactCore::PropertyType::Float,
                                             static_cast<double>(lightImpl_->areaWidth_.value), -138);
    widthProp->setAnimatable(asAnimatable(QStringLiteral("Light/Area Width")));
    widthProp->setHardRange(1.0, 100000.0);
    widthProp->setSoftRange(10.0, 2000.0);
    widthProp->setUnit(QStringLiteral("px"));
    lightOptions.addProperty(widthProp);
    auto heightProp = persistentLayerProperty(QStringLiteral("Light/Area Height"),
                                              ArtifactCore::PropertyType::Float,
                                              static_cast<double>(lightImpl_->areaHeight_.value), -137);
    heightProp->setAnimatable(asAnimatable(QStringLiteral("Light/Area Height")));
    heightProp->setHardRange(1.0, 100000.0);
    heightProp->setSoftRange(10.0, 2000.0);
    heightProp->setUnit(QStringLiteral("px"));
    lightOptions.addProperty(heightProp);
    auto shapeProp = persistentLayerProperty(QStringLiteral("Light/Area Shape"),
                                             ArtifactCore::PropertyType::Integer,
                                             static_cast<int>(lightImpl_->areaShape_), -136);
    shapeProp->setTooltip(QStringLiteral("0: Rectangle, 1: Disk (radius = min(width, height) / 2)"));
    lightOptions.addProperty(shapeProp);
    }

    if (lightImpl_->type_ == LightType::Spot) {
    auto coneAngleProp = persistentLayerProperty(QStringLiteral("Light/Cone Angle"),
                                                  ArtifactCore::PropertyType::Float,
                                                  static_cast<double>(lightImpl_->coneAngle_.value), -138);
    coneAngleProp->setAnimatable(asAnimatable(QStringLiteral("Light/Cone Angle")));
    coneAngleProp->setHardRange(0.1, 179.0);
    coneAngleProp->setSoftRange(1.0, 120.0);
    coneAngleProp->setUnit(QStringLiteral("deg"));
    coneAngleProp->setTooltip(QStringLiteral("Spot-light outer cone angle (full apex angle, degrees). Shapes the light falloff; the wireframe cone is a guide, not a visible shaft."));
    coneAngleProp->setInlineHelp(QStringLiteral("Outer cone width; wireframe is a guide."));
    coneAngleProp->setWhatsThis(QStringLiteral("Full apex angle of the Spot cone.\nShapes the light falloff together with Cone Feather.\nThe viewport wireframe is a guide, not a visible light shaft."));
    lightOptions.addProperty(coneAngleProp);

    auto coneFeatherProp = persistentLayerProperty(QStringLiteral("Light/Cone Feather"),
                                                    ArtifactCore::PropertyType::Float,
                                                    static_cast<double>(lightImpl_->coneFeather_.value), -137);
    coneFeatherProp->setAnimatable(asAnimatable(QStringLiteral("Light/Cone Feather")));
    coneFeatherProp->setHardRange(0.0, 179.0);
    coneFeatherProp->setSoftRange(0.0, 60.0);
    coneFeatherProp->setUnit(QStringLiteral("deg"));
    coneFeatherProp->setTooltip(QStringLiteral("Soft edge width (degrees inward from the outer cone edge)"));
    lightOptions.addProperty(coneFeatherProp);

    auto coneLengthProp = persistentLayerProperty(QStringLiteral("Light/Cone Length"),
                                                   ArtifactCore::PropertyType::Float,
                                                   static_cast<double>(lightImpl_->coneLength_.value), -136);
    coneLengthProp->setAnimatable(asAnimatable(QStringLiteral("Light/Cone Length")));
    coneLengthProp->setHardRange(1.0, 10000.0);
    coneLengthProp->setSoftRange(25.0, 1000.0);
    coneLengthProp->setUnit(QStringLiteral("px"));
    coneLengthProp->setTooltip(QStringLiteral("Spot-light cone range in composition space. Limits reach, does not draw a visible beam."));
    coneLengthProp->setInlineHelp(QStringLiteral("How far the Spot reaches."));
    coneLengthProp->setWhatsThis(QStringLiteral("Reach of the Spot light in composition units.\nLimits illumination distance; does not draw a visible beam."));
    lightOptions.addProperty(coneLengthProp);

    auto goboPathProp = persistentLayerProperty(
        QStringLiteral("Light/GOBO Texture"), ArtifactCore::PropertyType::String,
        lightImpl_->goboTexturePath_, -135);
    goboPathProp->setTooltip(QStringLiteral("Image projected by this Spot light; shows in 3D render output only. Empty or missing file disables GOBO silently."));
    goboPathProp->setInlineHelp(QStringLiteral("Spot-only slide projection; render output only."));
    goboPathProp->setWhatsThis(QStringLiteral("Image projected by this Spot light (slide/gobo).\nVisible in 3D render output only, not in the viewport gizmo.\nEmpty or missing file disables projection silently; re-link the path."));
    lightOptions.addProperty(goboPathProp);
    auto goboIntensityProp = persistentLayerProperty(
        QStringLiteral("Light/GOBO Intensity"), ArtifactCore::PropertyType::Float,
        static_cast<double>(lightImpl_->goboIntensity_), -134);
    goboIntensityProp->setAnimatable(asAnimatable(QStringLiteral("Light/GOBO Intensity")));
    goboIntensityProp->setHardRange(0.0, 1.0);
    goboIntensityProp->setSoftRange(0.0, 1.0);
    lightOptions.addProperty(goboIntensityProp);
    auto goboRotationProp = persistentLayerProperty(
        QStringLiteral("Light/GOBO Rotation"), ArtifactCore::PropertyType::Float,
        static_cast<double>(lightImpl_->goboRotation_), -133);
    goboRotationProp->setAnimatable(asAnimatable(QStringLiteral("Light/GOBO Rotation")));
    goboRotationProp->setHardRange(-360.0, 360.0);
    goboRotationProp->setUnit(QStringLiteral("deg"));
    lightOptions.addProperty(goboRotationProp);
    auto goboInvertProp = persistentLayerProperty(
        QStringLiteral("Light/GOBO Invert"), ArtifactCore::PropertyType::Boolean,
        lightImpl_->goboInvert_, -132);
    lightOptions.addProperty(goboInvertProp);

    auto iesProfileProp = persistentLayerProperty(
        QStringLiteral("Light/IES Profile"), ArtifactCore::PropertyType::String,
        lightImpl_->iesProfilePath_, -131);
    iesProfileProp->setTooltip(QStringLiteral("IES LM-63 photometric profile (.ies) for this Spot light. Modulates the cone falloff; missing or unparsable files fall back to the analytic cone."));
    iesProfileProp->setInlineHelp(QStringLiteral("Spot-only photometric distribution."));
    iesProfileProp->setWhatsThis(QStringLiteral("IES photometric distribution file for this Spot light.\nThe profile modulates light intensity by vertical/horizontal angle, replacing the plain cone falloff inside the cone.\nEmpty or missing file keeps the analytic cone; re-link the path to re-enable."));
    lightOptions.addProperty(iesProfileProp);
    }

    auto shadowProp = persistentLayerProperty(
        QStringLiteral("Light/Shadows"),
        ArtifactCore::PropertyType::Boolean,
        lightImpl_->castsShadows_, -130);
    shadowProp->setTooltip(QStringLiteral("Cast real shadows in the 3D preview (Directional/Spot only; Point/Area illuminate without casting)"));
    shadowProp->setInlineHelp(QStringLiteral("Directional/Spot cast; Point/Area only light."));
    shadowProp->setWhatsThis(QStringLiteral("Casts real shadows in the 3D preview.\nOnly Directional (Parallel) and Spot lights can cast. Point and Area lights illuminate without casting.\nThe caster is picked automatically: the first eligible visible light."));
    lightOptions.addProperty(shadowProp);

    auto radiusProp = persistentLayerProperty(
        QStringLiteral("Light/Shadow Radius"),
        ArtifactCore::PropertyType::Float,
        static_cast<double>(lightImpl_->shadowRadius_.value), -120);
    radiusProp->setAnimatable(asAnimatable(QStringLiteral("Light/Shadow Radius")));
    radiusProp->setHardRange(0.0, 20.0);
    radiusProp->setSoftRange(0.0, 10.0);
    radiusProp->setUnit(QStringLiteral("px"));
    radiusProp->setTooltip(QStringLiteral("Shadow softness: 0 = hard edge, 10 = default soft, 20 = softest (3x3 PCF blend)"));
    radiusProp->setInlineHelp(QStringLiteral("0 = hard edge; 10 = default soft; 20 = softest."));
    radiusProp->setWhatsThis(QStringLiteral("Softness of the cast shadow.\n0 draws a hard edge; 10 is the default soft look; 20 is the softest.\nNo effect when Shadows is off or on Point/Area lights."));
    lightOptions.addProperty(radiusProp);

    auto glowEnabledProp = persistentLayerProperty(
        QStringLiteral("Light/Glow"),
        ArtifactCore::PropertyType::Boolean,
        lightImpl_->glowEnabled_, -119);
    glowEnabledProp->setTooltip(QStringLiteral("Lux-style visible glow sprite at the light position (Point/Spot/Area)"));
    lightOptions.addProperty(glowEnabledProp);

    auto glowSizeProp = persistentLayerProperty(
        QStringLiteral("Light/Glow Size"),
        ArtifactCore::PropertyType::Float,
        static_cast<double>(lightImpl_->glowSize_), -118);
    glowSizeProp->setAnimatable(asAnimatable(QStringLiteral("Light/Glow Size")));
    glowSizeProp->setHardRange(0.0, 8.0);
    glowSizeProp->setSoftRange(0.25, 4.0);
    glowSizeProp->setTooltip(QStringLiteral("Glow radius multiplier relative to the light range"));
    lightOptions.addProperty(glowSizeProp);

    auto glowIntensityProp = persistentLayerProperty(
        QStringLiteral("Light/Glow Intensity"),
        ArtifactCore::PropertyType::Float,
        static_cast<double>(lightImpl_->glowIntensity_), -117);
    glowIntensityProp->setAnimatable(asAnimatable(QStringLiteral("Light/Glow Intensity")));
    glowIntensityProp->setHardRange(0.0, 4.0);
    glowIntensityProp->setSoftRange(0.0, 2.0);
    lightOptions.addProperty(glowIntensityProp);

    ArtifactCore::PropertyGroup linkingOptions("Light Linking");

    auto linkModeProp = persistentLayerProperty(
        QStringLiteral("Light Linking/Link Mode"),
        ArtifactCore::PropertyType::Integer,
        static_cast<int>(lightImpl_->linkMode_), -110);
    linkModeProp->setTooltip(QStringLiteral("0: All layers, 1: Only the layers listed below, 2: All except the layers listed below. Tip: right-click the light row in the Timeline left panel for quick Include/Exclude."));
    linkModeProp->setInlineHelp(QStringLiteral("Who this light affects."));
    linkModeProp->setWhatsThis(QStringLiteral("0 All layers, 1 Only the Include list, 2 All except the Exclude list.\nTip: select layers, then right-click the light row in the Timeline left panel for quick Include/Exclude (Undo available)."));
    linkingOptions.addProperty(linkModeProp);

    auto includeProp = persistentLayerProperty(
        QStringLiteral("Light Linking/Include Layer IDs"),
        ArtifactCore::PropertyType::String,
        lightImpl_->linkedLayerIdsText_, -105);
    includeProp->setTooltip(QStringLiteral("Layer IDs this light affects when Link Mode is 1 (Only). Usually set via Timeline right-click Light Linking; manual comma-separated edit also works."));
    includeProp->setInlineHelp(QStringLiteral("Used only when Link Mode is 1 (Only)."));
    includeProp->setWhatsThis(QStringLiteral("Layer IDs this light affects when Link Mode is Only.\nPrefer the Timeline right-click quick action over hand-typing IDs.\nUnknown IDs are ignored silently."));
    linkingOptions.addProperty(includeProp);

    auto excludeProp = persistentLayerProperty(
        QStringLiteral("Light Linking/Exclude Layer IDs"),
        ArtifactCore::PropertyType::String,
        lightImpl_->excludedLayerIdsText_, -100);
    excludeProp->setTooltip(QStringLiteral("Layer IDs this light ignores when Link Mode is 2 (Except). Usually set via Timeline right-click Light Linking; manual comma-separated edit also works."));
    excludeProp->setInlineHelp(QStringLiteral("Used only when Link Mode is 2 (Except)."));
    excludeProp->setWhatsThis(QStringLiteral("Layer IDs this light ignores when Link Mode is Except.\nPrefer the Timeline right-click quick action over hand-typing IDs.\nUnknown IDs are ignored silently."));
    linkingOptions.addProperty(excludeProp);

    groups.push_back(lightOptions);
    groups.push_back(linkingOptions);
    return groups;
}

bool ArtifactLightLayer::setLayerPropertyValue(const QString& propertyPath, const QVariant& value)
{
    if (propertyPath == "Light/Type") {
        setLightType(static_cast<LightType>(value.toInt()));
        return true;
    } else if (propertyPath == "Light/Color") {
        const QColor qc = value.value<QColor>();
        setColor(ArtifactCore::FloatColor(
            static_cast<float>(qc.redF()),
            static_cast<float>(qc.greenF()),
            static_cast<float>(qc.blueF()),
            static_cast<float>(qc.alphaF())
        ));
        return true;
    } else if (propertyPath == "Light/Intensity") {
        setIntensity(ArtifactCore::Units::Percent{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/Range") {
        setRange(ArtifactCore::Units::Pixels{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/Area Width") {
        setAreaSize(ArtifactCore::Units::Pixels{value.toFloat()}, areaHeight());
        return true;
    } else if (propertyPath == "Light/Area Height") {
        setAreaSize(areaWidth(), ArtifactCore::Units::Pixels{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/Area Shape") {
        setAreaShape(static_cast<AreaLightShape>(value.toInt()));
        return true;
    } else if (propertyPath == "Light/Cone Angle") {
        setConeAngle(ArtifactCore::Units::Degrees{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/Cone Feather") {
        setConeFeather(ArtifactCore::Units::Degrees{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/Cone Length") {
        setConeLength(ArtifactCore::Units::Pixels{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/GOBO Texture") {
        setGoboTexturePath(value.toString());
        return true;
    } else if (propertyPath == "Light/GOBO Intensity") {
        setGoboIntensity(value.toFloat());
        return true;
    } else if (propertyPath == "Light/GOBO Rotation") {
        setGoboRotation(ArtifactCore::Units::Degrees{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/GOBO Invert") {
        setGoboInvert(value.toBool());
        return true;
    } else if (propertyPath == "Light/IES Profile") {
        setIesProfilePath(value.toString());
        return true;
    } else if (propertyPath == "Light/Shadows") {
        setCastsShadows(value.toBool());
        return true;
    } else if (propertyPath == "Light/Shadow Radius") {
        setShadowRadius(ArtifactCore::Units::Pixels{value.toFloat()});
        return true;
    } else if (propertyPath == "Light/Glow") {
        setGlowEnabled(value.toBool());
        return true;
    } else if (propertyPath == "Light/Glow Size") {
        setGlowSize(value.toFloat());
        return true;
    } else if (propertyPath == "Light/Glow Intensity") {
        setGlowIntensity(value.toFloat());
        return true;
    } else if (propertyPath == "Light Linking/Link Mode") {
        setLightLinkMode(static_cast<LightLinkMode>(value.toInt()));
        return true;
    } else if (propertyPath == "Light Linking/Include Layer IDs") {
        setLinkedLayerIdsText(value.toString());
        return true;
    } else if (propertyPath == "Light Linking/Exclude Layer IDs") {
        setExcludedLayerIdsText(value.toString());
        return true;
    }
    
    return ArtifactAbstractLayer::setLayerPropertyValue(propertyPath, value);
}

} // namespace Artifact
