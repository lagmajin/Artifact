// ReSharper disable All
module;
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <typeindex>
#include <utility>
#include <QByteArray>
#include <QChar>
#include <QColor>
#include <QMetaType>
#include <QVariant>
#include <QJsonDocument>
#include <QList>
#include <QMap>
#include <qforeach.h>
#include <QHash>
#include <QVector>
#include <QMultiMap>
#include <QString>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QDebug>
#include <QSet>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QUuid>
#include <QPointF>
#include <QRectF>
#include <QMatrix4x4>
#include <QTransform>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <cmath>
#include <random>
#include <sstream>
#include <span>
#include <string>
#include <limits>
#include <map>
#include <optional>
#include <vector>
#include <memory>

module Artifact.Composition.Abstract;


import Container.Debug;
import Frame.Position;
import Frame.Range;
import Frame.Rate;
import Time.Rational;
import Composition.Context;
import Composition.Settings;
import Artifact.Composition.InitParams;
import Artifact.Composition.Result;
import Artifact.Layer.Abstract;
import Artifact.Layer.CloneEffectSupport;
import Artifact.Layer.Factory;
import Artifact.Effect.Abstract;
import PosterizeEffect;
import SurfaceMemoryEffect;
import LUTEffect;
import ColorBalanceEffect;
import TritoneEffect;
import Artifact.Effect.SurfaceFX;
import Artifact.Effect.Keying.ChromaKey;
import Artifact.Effect.Keying.LumaKey;
import Artifact.Effect.Keying.DifferenceKey;
import Artifact.Effect.Rasterizer.DifferenceMatte;
import Artifact.Effect.Keying.IBKKeyer;
import Serialization.JsonAdapter;
import Serialization.SchemaMigration;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.Composition.Types;
import Math.Interpolate;
import Event.Bus;
import Audio.Mixer;
import Audio.Bus;
import Artifact.Audio.Limiter;
import Artifact.Audio.Effects.Manager;
import Artifact.Composition.InOutPoints;
import Artifact.Composition.Nodes;
import Core.ArtifactArray;
import Container.NamedVector;
import Artifact.Layer.Audio;
import Artifact.Layer.Video;
import ArtifactCore.Control.External;
import Memory.SharedPtr;
import Property.SerializationBridge;
import Property.Abstract;
import Animation.Value;
import Math.Interpolate;
import Audio.Modulation.Router;
import Physics.SoftBody;
import Physics.System;
import Physics2D;
import Physics.Mpm2D;
import Artifact.Layer.PhysicsBridge;
import Artifact.Acoustic.System;
import Script.ArtifactScript;
import Composition.Registry;
import CLAP.Host;
import Script.Expression.Evaluator;

//import Playback.Clock;

namespace {

std::uint64_t allocateRuntimePhysicsWorldId() noexcept {
  static std::atomic<std::uint64_t> nextId{1};
  auto id = nextId.fetch_add(1, std::memory_order_relaxed);
  if (id == 0) id = nextId.fetch_add(1, std::memory_order_relaxed);
  return id;
}

void renderAcousticMasterInput(void* context, ArtifactCore::AudioSegment& segment)
{
  auto* acousticSystem = static_cast<Artifact::Acoustic::AcousticSystem*>(context);
  if (!acousticSystem || segment.sampleRate <= 0 || segment.channelCount() < 2) {
    return;
  }

  auto& left = segment.channelData[0];
  auto& right = segment.channelData[1];
  const qsizetype frameCount = std::min(left.size(), right.size());
  acousticSystem->RenderAudioBlock(
      std::span<float>(left.data(), static_cast<std::size_t>(frameCount)),
      std::span<float>(right.data(), static_cast<std::size_t>(frameCount)),
      segment.sampleRate);
}

const bool kCompositionSerializationRegistered = [] {
    ArtifactCore::Serialization::registerJsonSerializableType<Artifact::ResponsiveLayoutVariant>(
        QStringLiteral("ResponsiveLayoutVariant"), 1);
    ArtifactCore::Serialization::registerJsonSerializableType<Artifact::ResponsiveLayoutSet>(
        QStringLiteral("ResponsiveLayoutSet"), 1);
    ArtifactCore::Serialization::registerJsonSerializableType<Artifact::CompositionTransformField>(
        QStringLiteral("CompositionTransformField"), 1);
    ArtifactCore::Serialization::registerJsonSerializableType<Artifact::CompositionStatePropertyOverride>(
        QStringLiteral("CompositionStatePropertyOverride"), 1);
    ArtifactCore::Serialization::registerJsonSerializableType<Artifact::CompositionAudioReactiveBinding>(
        QStringLiteral("CompositionAudioReactiveBinding"), 1);
    ArtifactCore::Serialization::registerJsonSerializableType<Artifact::CompositionStateVariant>(
        QStringLiteral("CompositionStateVariant"), 1);
    auto& migrations = ArtifactCore::Serialization::SchemaMigrationRegistry::instance();
    migrations.registerMigration(QStringLiteral("ResponsiveLayoutVariant"), 0, 1,
                                  [](const QJsonObject& object) { return object; });
    migrations.registerMigration(QStringLiteral("ResponsiveLayoutSet"), 0, 1,
                                  [](const QJsonObject& object) { return object; });
    migrations.registerMigration(QStringLiteral("CompositionTransformField"), 0, 1,
                                  [](const QJsonObject& object) { return object; });
    migrations.registerMigration(QStringLiteral("CompositionStatePropertyOverride"), 0, 1,
                                  [](const QJsonObject& object) { return object; });
    migrations.registerMigration(QStringLiteral("CompositionAudioReactiveBinding"), 0, 1,
                                  [](const QJsonObject& object) { return object; });
    migrations.registerMigration(QStringLiteral("CompositionStateVariant"), 0, 1,
                                  [](const QJsonObject& object) { return object; });
    return true;
}();
}

namespace Artifact {
 using namespace ArtifactCore;

namespace {

bool sameTransitionSource(const LayerID& leftId, const QString& leftName,
                          const LayerID& rightId, const QString& rightName)
{
    if (!leftId.isNil() && !rightId.isNil()) return leftId == rightId;
    return !leftName.isEmpty() && leftName == rightName;
}

// Cold-path only: cache the stable id bytes once when a transition enters the
// composition so the per-frame draw-plan builder never parses a string.
std::array<std::uint8_t, 16> transitionIdBytes(const QString& id)
{
    std::array<std::uint8_t, 16> bytes{};
    const QByteArray rfc = QUuid::fromString(id).toRfc4122();
    if (rfc.size() == 16) {
        std::copy(rfc.cbegin(), rfc.cend(), bytes.begin());
    }
    return bytes;
}

bool uuidBytesLess(const std::array<std::uint8_t, 16>& left,
                   const std::array<std::uint8_t, 16>& right) noexcept
{
    return std::lexicographical_compare(left.cbegin(), left.cend(),
                                        right.cbegin(), right.cend());
}

const Artifact::CompositionStateVariant* findStateVariantById(
    const QVector<Artifact::CompositionStateVariant>& states,
    const QString& stateId)
{
    for (const auto& state : states) {
        if (state.stateId == stateId) {
            return &state;
        }
    }
    return nullptr;
}
Artifact::CompositionStateVariant* findStateVariantById(
    QVector<Artifact::CompositionStateVariant>& states,
    const QString& stateId)
{
    for (auto& state : states) {
        if (state.stateId == stateId) {
            return &state;
        }
    }
    return nullptr;
}
QString uniqueStateVariantId(const QVector<Artifact::CompositionStateVariant>& states,
                             QString stateId)
{
    stateId = stateId.trimmed();
    if (stateId.isEmpty()) {
        stateId = QStringLiteral("state");
    }
    QString candidate = stateId;
    int suffix = 2;
    while (findStateVariantById(states, candidate) != nullptr) {
        candidate = QStringLiteral("%1_%2").arg(stateId).arg(suffix++);
    }
    return candidate;
}

QString uniqueAudioBindingId(
    const QVector<Artifact::CompositionAudioReactiveBinding>& bindings,
    const QString& requestedId)
{
    const QString base = requestedId.trimmed().isEmpty()
        ? QStringLiteral("audio_binding")
        : requestedId.trimmed();
    QString candidate = base;
    int suffix = 2;
    const auto containsId = [&bindings](const QString& id) {
        return std::any_of(bindings.cbegin(), bindings.cend(),
                           [&id](const auto& binding) {
                               return binding.bindingId == id;
                           });
    };
    while (containsId(candidate)) {
        candidate = QStringLiteral("%1_%2").arg(base).arg(suffix++);
    }
    return candidate;
}

qreal evaluateCompositionFieldWeight(
    const Artifact::CompositionTransformField& field,
    const QPointF& samplePosition)
{
    const QPointF delta = samplePosition - field.center;
    qreal normalizedDistance = 0.0;
    const QString shape = field.shape.trimmed().toLower();
    if (shape == QStringLiteral("solid")) {
        return std::clamp<qreal>(
            std::max<qreal>(0.0, field.strength) * (field.invert ? 0.0 : 1.0),
            0.0, 4.0);
    } else if (shape == QStringLiteral("noise")) {
        // Stable value noise for authoring/evaluation parity. The field remains
        // deterministic without introducing a frame-dependent render state.
        const qreal scale = std::max<qreal>(0.0001, field.radius);
        const qreal x = samplePosition.x() / scale;
        const qreal y = samplePosition.y() / scale;
        const qreal value = std::sin(x * 12.9898 + y * 78.233 +
                                     field.rotationDegrees * 0.0174532925199433) *
                            43758.5453;
        normalizedDistance = value - std::floor(value);
    } else if (shape == QStringLiteral("box")) {
        normalizedDistance = std::clamp<qreal>(
            std::max(std::abs(delta.x()) / std::max<qreal>(0.0001, field.radius),
                     std::abs(delta.y()) /
                         std::max<qreal>(0.0001, field.secondaryRadius)),
            0.0, 1.0);
    } else if (field.shape == QStringLiteral("linear")) {
        const qreal angleRadians =
            field.rotationDegrees * (std::acos(-1.0) / 180.0);
        const QPointF direction(std::cos(angleRadians), std::sin(angleRadians));
        const qreal projection =
            delta.x() * direction.x() + delta.y() * direction.y();
        normalizedDistance = std::clamp<qreal>(
            0.5 + projection /
                      (2.0 * std::max<qreal>(0.0001, field.radius)),
            0.0, 1.0);
    } else {
        normalizedDistance = std::clamp<qreal>(
            std::hypot(delta.x(), delta.y()) /
                std::max<qreal>(0.0001, field.radius),
            0.0, 1.0);
    }

    qreal influence = normalizedDistance * normalizedDistance *
                      (3.0 - 2.0 * normalizedDistance);
    if (field.invert) {
        influence = 1.0 - influence;
    }
    return std::clamp<qreal>(
        influence * std::max<qreal>(0.0, field.strength), 0.0, 4.0);
}

void blendCompositionFieldWeight(
    Artifact::CompositionFieldInfluenceSample& sample,
    const Artifact::CompositionTransformField& field,
    qreal fieldWeight)
{
    fieldWeight = std::clamp<qreal>(fieldWeight, 0.0, 1.0);
    if (!sample.affected) {
        sample.weight = fieldWeight;
        sample.affected = true;
        return;
    }

    const QString blendMode = field.blendMode.trimmed().toLower();
    if (blendMode == QStringLiteral("additive")) {
        sample.weight = std::clamp<qreal>(sample.weight + fieldWeight, 0.0, 1.0);
    } else if (blendMode == QStringLiteral("multiply")) {
        sample.weight *= fieldWeight;
    } else if (blendMode == QStringLiteral("screen")) {
        sample.weight = 1.0 - (1.0 - sample.weight) * (1.0 - fieldWeight);
    } else {
        sample.weight = fieldWeight;
    }
}

// transform 系プロパティの keyframe 値を解像度変更に合わせて再計算する。
// position / anchor は X/Y が別プロパティなので、同時刻の keyframe をペアリングして
// QPointF を組み立ててから ResolutionRemap::remapPosition に渡す。
// CenterLocked 等の policy は X と Y の双方にまたがる平行移動成分を持つため、
// X と Y を独立には remap できない。
// scale は X/Y 別々の倍率値として remapScale で処理する。rotation は角度なので対象外。

// 同じ時間を持つ2つのプロパティの keyframe を時刻で整列させ、(xValue, yValue) のペア列を返す。
// 一方にしか無い時刻は補間値で揃える。
std::vector<std::pair<ArtifactCore::RationalTime, QPointF>>
alignKeyframesByTime(const ArtifactCore::AbstractProperty& xProp,
                     const ArtifactCore::AbstractProperty& yProp)
{
    const auto xKeys = xProp.getKeyFrames();
    const auto yKeys = yProp.getKeyFrames();

    std::vector<std::pair<ArtifactCore::RationalTime, QPointF>> result;
    if (xKeys.empty() && yKeys.empty()) {
        return result;
    }

    // 時刻の和集合を取る（RationalTime は同値比較可能）。
    std::vector<ArtifactCore::RationalTime> times;
    times.reserve(xKeys.size() + yKeys.size());
    for (const auto& k : xKeys) times.push_back(k.time);
    for (const auto& k : yKeys) times.push_back(k.time);
    std::sort(times.begin(), times.end(),
              [](const ArtifactCore::RationalTime& a, const ArtifactCore::RationalTime& b) {
                  return a < b;
              });
    times.erase(std::unique(times.begin(), times.end(),
                            [](const ArtifactCore::RationalTime& a, const ArtifactCore::RationalTime& b) {
                                return !(a < b) && !(b < a);
                            }),
                times.end());

    result.reserve(times.size());
    for (const auto& t : times) {
        const double xv = xProp.interpolateValue(t).toDouble();
        const double yv = yProp.interpolateValue(t).toDouble();
        result.emplace_back(t, QPointF(xv, yv));
    }
    return result;
}

// X/Y 別プロパティをPointF単位で remap し直す。keyframe が無ければ現在値を1回だけ remap する。
void remapPointPropertyPair(ArtifactCore::AbstractProperty& xProp,
                            ArtifactCore::AbstractProperty& yProp,
                            const QSize& oldSize,
                            const QSize& newSize,
                            ArtifactCore::RemapPolicy policy)
{
    const auto xKeys = xProp.getKeyFrames();
    const auto yKeys = yProp.getKeyFrames();

    if (xKeys.empty() && yKeys.empty()) {
        // 非アニメーション: 現在値を1回 remap して setValue する。
        const QPointF remapped = ArtifactCore::ResolutionRemap::remapPosition(
            QPointF(xProp.getValue().toDouble(), yProp.getValue().toDouble()),
            oldSize, newSize, policy);
        xProp.setValue(remapped.x());
        yProp.setValue(remapped.y());
        return;
    }

    // アニメーション: 時刻で整列した (x, y) ペアを remap し直して再設定する。
    // interpolation / bezier handle / roving は元 keyframe のものを可能な限り維持する。
    // X と Y で別々に clear/add するが、時刻と補間情報は整列済みペアから復元する。
    const auto pairs = alignKeyframesByTime(xProp, yProp);
    if (pairs.empty()) {
        return;
    }

    // 元の keyframe メタデータ（補間/ハンドル/roving）を時刻で引けるようにする。
    auto findKey = [](const std::vector<ArtifactCore::KeyFrame>& keys,
                      const ArtifactCore::RationalTime& t) -> const ArtifactCore::KeyFrame* {
        for (const auto& k : keys) {
            if (!(k.time < t) && !(t < k.time)) return &k;
        }
        return nullptr;
    };

    xProp.clearKeyFrames();
    yProp.clearKeyFrames();
    for (const auto& [t, pt] : pairs) {
        const QPointF remapped = ArtifactCore::ResolutionRemap::remapPosition(
            pt, oldSize, newSize, policy);
        const auto* xk = findKey(xKeys, t);
        const auto* yk = findKey(yKeys, t);
        if (xk) {
            xProp.addKeyFrame(t, QVariant(remapped.x()), xk->interpolation,
                              xk->cp1_x, xk->cp1_y, xk->cp2_x, xk->cp2_y, xk->roving);
        } else {
            xProp.addKeyFrame(t, QVariant(remapped.x()));
        }
        if (yk) {
            yProp.addKeyFrame(t, QVariant(remapped.y()), yk->interpolation,
                              yk->cp1_x, yk->cp1_y, yk->cp2_x, yk->cp2_y, yk->roving);
        } else {
            yProp.addKeyFrame(t, QVariant(remapped.y()));
        }
    }
}

// X/Y 別のスカラー倍率プロパティをそれぞれ remapScale で再計算する。
void remapScalePropertyPair(ArtifactCore::AbstractProperty& xProp,
                            ArtifactCore::AbstractProperty& yProp,
                            const QSize& oldSize,
                            const QSize& newSize,
                            ArtifactCore::RemapPolicy policy)
{
    auto remapScalar = [&](ArtifactCore::AbstractProperty& prop) {
        const auto keys = prop.getKeyFrames();
        if (keys.empty()) {
            const double v = ArtifactCore::ResolutionRemap::remapScale(
                prop.getValue().toDouble(), oldSize, newSize, policy);
            prop.setValue(v);
            return;
        }
        prop.clearKeyFrames();
        for (const auto& k : keys) {
            const double v = ArtifactCore::ResolutionRemap::remapScale(
                k.value.toDouble(), oldSize, newSize, policy);
            prop.addKeyFrame(k.time, QVariant(v), k.interpolation,
                             k.cp1_x, k.cp1_y, k.cp2_x, k.cp2_y, k.roving);
        }
    };
    remapScalar(xProp);
    remapScalar(yProp);
}

// レイヤーの transform 系プロパティ keyframe を解像度変更に合わせて remap する。
void remapLayerTransformProperties(const ArtifactAbstractLayerPtr& layer,
                                   const QSize& oldSize,
                                   const QSize& newSize,
                                   ArtifactCore::RemapPolicy policy)
{
    if (!layer) return;

    // 対象プロパティ名。ArtifactAbstractLayer が "Transform" グループ以下に
    // transform.position.x/.y, transform.scale.x/.y, transform.anchor.x/.y として公開する。
    // rotation は角度で aspect 非依存のため対象外。
    auto findInGroups = [&layer](const QString& name) -> ArtifactCore::AbstractPropertyPtr {
        for (const auto& group : layer->getLayerPropertyGroups()) {
            if (auto p = group.findProperty(name)) {
                return p;
            }
        }
        return nullptr;
    };

    if (auto px = findInGroups(QStringLiteral("transform.position.x"))) {
        if (auto py = findInGroups(QStringLiteral("transform.position.y"))) {
            remapPointPropertyPair(*px, *py, oldSize, newSize, policy);
        }
    }
    if (auto ax = findInGroups(QStringLiteral("transform.anchor.x"))) {
        if (auto ay = findInGroups(QStringLiteral("transform.anchor.y"))) {
            remapPointPropertyPair(*ax, *ay, oldSize, newSize, policy);
        }
    }
    if (auto sx = findInGroups(QStringLiteral("transform.scale.x"))) {
        if (auto sy = findInGroups(QStringLiteral("transform.scale.y"))) {
            remapScalePropertyPair(*sx, *sy, oldSize, newSize, policy);
        }
    }
}

void collectAssetSourcePaths(const QJsonValue& value, QSet<QString>& out)
{
  if (value.isObject()) {
    const QJsonObject obj = value.toObject();
    for (auto it = obj.begin(); it != obj.end(); ++it) {
      const QString key = it.key();
      const QString loweredKey = key.toLower();
      if ((loweredKey == QStringLiteral("sourcepath")) ||
          (loweredKey == QStringLiteral("filepath")) ||
          loweredKey.endsWith(QStringLiteral(".sourcepath")) ||
          loweredKey.endsWith(QStringLiteral(".filepath")) ||
          loweredKey.contains(QStringLiteral("sourcepath")) ||
          loweredKey.contains(QStringLiteral("filepath"))) {
        const QString candidate = it.value().toString().trimmed();
        if (!candidate.isEmpty()) {
          out.insert(candidate);
        }
      }
      collectAssetSourcePaths(it.value(), out);
    }
    return;
  }

  if (value.isArray()) {
    const QJsonArray array = value.toArray();
    for (const auto& child : array) {
      collectAssetSourcePaths(child, out);
    }
  }
}

ArtifactCore::AssetID assetIdForPath(const QString& path)
{
  const QFileInfo info(path);
  QString normalized = info.canonicalFilePath();
  if (normalized.isEmpty()) {
    normalized = QDir::cleanPath(path);
  }
  return ArtifactCore::AssetID(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex().constData());
}

QString slugifyEffectId(const QString& text)
{
  QString slug;
  slug.reserve(text.size());
  bool lastWasDash = false;
  for (const QChar ch : text.trimmed().toLower()) {
    if (ch.isLetterOrNumber()) {
      slug.append(ch);
      lastWasDash = false;
    } else if (!slug.isEmpty() && !lastWasDash) {
      slug.append(QChar('-'));
      lastWasDash = true;
    }
  }
  while (slug.endsWith(QChar('-'))) {
    slug.chop(1);
  }
  return slug.isEmpty() ? QStringLiteral("effect") : slug;
}

QString uniqueEffectIdForComposition(
    const std::vector<SharedPtr<ArtifactAbstractEffect>>& effects,
    const QString& displayName,
    const QString& preferredId)
{
  QString baseId = preferredId.trimmed();
  if (baseId.isEmpty()) {
    baseId = slugifyEffectId(displayName);
  }

  const auto idExists = [&effects](const QString& candidate) {
    return std::any_of(
        effects.begin(), effects.end(),
        [&candidate](const SharedPtr<ArtifactAbstractEffect>& effect) {
          return effect && effect->effectID().toQString() == candidate;
        });
  };

  if (!idExists(baseId)) {
    return baseId;
  }

  QString uniqueId = baseId;
  int suffix = 2;
  while (idExists(uniqueId)) {
    uniqueId = QStringLiteral("%1-%2").arg(baseId).arg(suffix++);
  }
  return uniqueId;
}

QVariant layerPropertyCurrentValue(const ArtifactAbstractLayerPtr& layer,
                                   const QString& propertyPath)
{
  if (!layer) return {};
  const QVariant componentValue = layer->componentPropertyValue(propertyPath);
  if (componentValue.isValid()) return componentValue;
  const auto property = layer->getProperty(propertyPath);
  return property ? property->getValue() : QVariant();
}

bool layerBooleanProperty(const ArtifactAbstractLayerPtr& layer,
                          const QString& propertyPath,
                          bool fallback = false)
{
  const QVariant value = layerPropertyCurrentValue(layer, propertyPath);
  return value.isValid() ? value.toBool() : fallback;
}

int layerIntProperty(const ArtifactAbstractLayerPtr& layer,
                     const QString& propertyPath,
                     int fallback = 0)
{
  const QVariant value = layerPropertyCurrentValue(layer, propertyPath);
  return value.isValid() ? value.toInt() : fallback;
}

float layerFloatProperty(const ArtifactAbstractLayerPtr& layer,
                         const QString& propertyPath,
                         float fallback = 0.0f)
{
  const QVariant value = layerPropertyCurrentValue(layer, propertyPath);
  return value.isValid() ? value.toFloat() : fallback;
}

float layerAnimatedFloatPropertyAtFrame(
    const ArtifactAbstractLayerPtr& layer, const QString& propertyPath,
    int64_t frame, float fallback = 0.0f)
{
  if (!layer) return fallback;
  const auto property = layer->getProperty(propertyPath);
  const bool hasAnimatedValue = property &&
      (property->hasExpression() || property->hasEnvelopes() ||
       property->hasExternalOverride() || property->hasKeyFrames());
  if (!hasAnimatedValue) {
    const QVariant componentValue = layer->componentPropertyValue(propertyPath);
    if (componentValue.isValid()) {
      bool ok = false;
      const float value = componentValue.toFloat(&ok);
      return ok && std::isfinite(value) ? value : fallback;
    }
  }
  if (!property) return fallback;
  const ArtifactCore::RationalTime time(
      frame, layer->compositionFrameRate());
  QVariant value;
  if (property->hasExpression()) {
    ArtifactCore::ExpressionEvaluator evaluator;
    value = property->evaluateValue(time, &evaluator);
  } else if (property->hasEnvelopes() ||
             property->hasExternalOverride()) {
    value = property->evaluateValue(time);
  } else {
    ArtifactCore::KeyFrameInterpolationSegment segment;
    if (property->keyFrameInterpolationSegment(time, segment)) {
      bool startOk = false;
      bool endOk = false;
      const float start = segment.startValue.toFloat(&startOk);
      const float end = segment.endValue.toFloat(&endOk);
      if (!startOk || !endOk) return fallback;
      const float alpha = std::clamp(segment.alpha, 0.0f, 1.0f);
      float interpolated = start;
      if (segment.interpolation == ArtifactCore::InterpolationType::Bezier) {
        interpolated = ArtifactCore::bezierInterpolate(
            start, end, alpha, segment.cp1_x, segment.cp1_y,
            segment.cp2_x, segment.cp2_y);
      } else if (segment.interpolation ==
                 ArtifactCore::InterpolationType::CatmullRom) {
        bool previousOk = false;
        bool nextOk = false;
        const float previous = segment.previousValue.toFloat(&previousOk);
        const float next = segment.nextValue.toFloat(&nextOk);
        if (!previousOk || !nextOk) return fallback;
        interpolated = ArtifactCore::catmullRomInterpolate(
            previous, start, end, next, alpha);
      } else if (segment.interpolation ==
                 ArtifactCore::InterpolationType::Hermite) {
        bool previousOk = false;
        bool nextOk = false;
        const float previous = segment.previousValue.toFloat(&previousOk);
        const float next = segment.nextValue.toFloat(&nextOk);
        if (!previousOk || !nextOk) return fallback;
        const float m0 = segment.beforeSpan > 0.0
            ? (end - previous) * static_cast<float>(
                  segment.duration / segment.beforeSpan)
            : end - start;
        const float m1 = segment.afterSpan > 0.0
            ? (next - start) * static_cast<float>(
                  segment.duration / segment.afterSpan)
            : end - start;
        interpolated = ArtifactCore::hermiteInterpolate(
            start, m0, end, m1, alpha);
      } else {
        interpolated = ArtifactCore::interpolate(
            start, end, alpha, segment.interpolation);
      }
      return std::isfinite(interpolated) ? interpolated : fallback;
    }
    if (!property->keyFrameBoundaryValue(time, value)) {
      // Roving keys use the general evaluator; this uncommon authored mode
      // preserves existing semantics when the allocation-free segment API
      // declines the track.
      value = property->interpolateValue(time);
    }
  }
  bool ok = false;
  const float result = value.toFloat(&ok);
  return ok && std::isfinite(result) ? result : fallback;
}

bool layerAnimatedBooleanPropertyAtFrame(
    const ArtifactAbstractLayerPtr& layer, const QString& propertyPath,
    int64_t frame, bool fallback = false)
{
  if (!layer) return fallback;
  const auto property = layer->getProperty(propertyPath);
  const bool hasAnimatedValue = property &&
      (property->hasExpression() || property->hasEnvelopes() ||
       property->hasExternalOverride() || property->hasKeyFrames());
  if (!hasAnimatedValue) {
    const QVariant componentValue = layer->componentPropertyValue(propertyPath);
    if (componentValue.isValid()) return componentValue.toBool();
  }
  if (!property) return fallback;
  const ArtifactCore::RationalTime time(
      frame, layer->compositionFrameRate());
  if (property->hasExpression() || property->hasEnvelopes() ||
      property->hasExternalOverride()) {
    ArtifactCore::ExpressionEvaluator evaluator;
    const QVariant value = property->evaluateValue(time, &evaluator);
    return value.isValid() ? value.toBool() : fallback;
  }
  ArtifactCore::KeyFrameInterpolationSegment segment;
  if (property->keyFrameInterpolationSegment(time, segment)) {
    return (segment.alpha >= 1.0 ? segment.endValue : segment.startValue)
        .toBool();
  }
  QVariant value;
  if (property->keyFrameBoundaryValue(time, value)) {
    return value.toBool();
  }
  return property->getValue().toBool();
}

int layerAnimatedIntegerPropertyAtFrame(
    const ArtifactAbstractLayerPtr& layer, const QString& propertyPath,
    int64_t frame, int fallback = 0)
{
  if (!layer) return fallback;
  const auto property = layer->getProperty(propertyPath);
  const bool hasAnimatedValue = property &&
      (property->hasExpression() || property->hasEnvelopes() ||
       property->hasExternalOverride() || property->hasKeyFrames());
  if (!hasAnimatedValue) {
    const QVariant componentValue = layer->componentPropertyValue(propertyPath);
    if (componentValue.isValid()) {
      bool ok = false;
      const int value = componentValue.toInt(&ok);
      return ok ? std::clamp(value, 0, 2) : fallback;
    }
  }
  if (!property) return fallback;
  const ArtifactCore::RationalTime time(
      frame, layer->compositionFrameRate());
  if (property->hasExpression() || property->hasEnvelopes() ||
      property->hasExternalOverride()) {
    ArtifactCore::ExpressionEvaluator evaluator;
    bool ok = false;
    const int value = property->evaluateValue(time, &evaluator).toInt(&ok);
    return ok ? std::clamp(value, 0, 2) : fallback;
  }
  ArtifactCore::KeyFrameInterpolationSegment segment;
  if (property->keyFrameInterpolationSegment(time, segment)) {
    bool ok = false;
    const int value = (segment.alpha >= 1.0 ? segment.endValue
                                             : segment.startValue).toInt(&ok);
    return ok ? std::clamp(value, 0, 2) : fallback;
  }
  QVariant value;
  if (!property->keyFrameBoundaryValue(time, value)) value = property->getValue();
  bool ok = false;
  const int result = value.toInt(&ok);
  return ok ? std::clamp(result, 0, 2) : fallback;
}

QString layerStringProperty(const ArtifactAbstractLayerPtr& layer,
                            const QString& propertyPath,
                            const QString& fallback = {})
{
  const QVariant value = layerPropertyCurrentValue(layer, propertyPath);
  return value.isValid() ? value.toString() : fallback;
}

// ─── ArtifactScript host API ───
// Installs the composition-facing callbacks that ArtifactScript scripts call
// through ArtifactScriptHost::global(). Scripts reach layers by name, which
// keeps the script side free of engine ids.

// Numerics shared by the installed helpers. Script ints and floats are both
// accepted so `sin(0)` and `sin(0.0f)` behave the same.
double scriptNumber(const ArtifactCore::ArtifactScriptValue& value) {
  if (std::holds_alternative<double>(value)) {
    return std::get<double>(value);
  }
  if (std::holds_alternative<std::int64_t>(value)) {
    return static_cast<double>(std::get<std::int64_t>(value));
  }
  if (std::holds_alternative<bool>(value)) {
    return std::get<bool>(value) ? 1.0 : 0.0;
  }
  return 0.0;
}

bool scriptNumberArg(const ArtifactCore::ArtifactScriptValue& value,
                     double& out) {
  if (std::holds_alternative<double>(value) ||
      std::holds_alternative<std::int64_t>(value) ||
      std::holds_alternative<bool>(value)) {
    out = scriptNumber(value);
    return true;
  }
  return false;
}

// Easing / interpolation helpers shared by the AE-style time functions.
double scriptEaseCurve(double t) {
  const double x = std::clamp(t, 0.0, 1.0);
  // Cubic ease-in-out, matching the shape AE's default temporal ease uses.
  return x < 0.5 ? 4.0 * x * x * x : 1.0 - std::pow(-2.0 * x + 2.0, 3.0) / 2.0;
}

// Registers the script-side math / vector / temporal / diagnostics library.
// Declared up front because the composition callbacks call it on install.
void installScriptLibraryFunctions();

bool scriptValueToVariant(const ArtifactCore::ArtifactScriptValue& value,
                          QVariant& out)
{
  using namespace ArtifactCore;
  if (std::holds_alternative<std::monostate>(value)) {
    return false;
  }
  if (std::holds_alternative<bool>(value)) {
    out = std::get<bool>(value);
    return true;
  }
  if (std::holds_alternative<std::int64_t>(value)) {
    out = QVariant::fromValue(static_cast<qlonglong>(std::get<std::int64_t>(value)));
    return true;
  }
  if (std::holds_alternative<double>(value)) {
    out = std::get<double>(value);
    return true;
  }
  if (std::holds_alternative<std::string>(value)) {
    out = QString::fromStdString(std::get<std::string>(value));
    return true;
  }
  if (std::holds_alternative<ArtifactScriptVec2>(value)) {
    const auto& v = std::get<ArtifactScriptVec2>(value);
    out = QVariant::fromValue(QPointF(v.x, v.y));
    return true;
  }
  if (std::holds_alternative<ArtifactScriptVec3>(value)) {
    const auto& v = std::get<ArtifactScriptVec3>(value);
    out = QVariant::fromValue(QVector3D(v.x, v.y, v.z));
    return true;
  }
  if (std::holds_alternative<ArtifactScriptVec4>(value)) {
    const auto& v = std::get<ArtifactScriptVec4>(value);
    out = QVariant::fromValue(QVector4D(v.x, v.y, v.z, v.w));
    return true;
  }
  if (std::holds_alternative<ArtifactScriptColor>(value)) {
    const auto& c = std::get<ArtifactScriptColor>(value);
    out = QColor::fromRgbF(
        std::clamp(c.r, 0.0f, 1.0f), std::clamp(c.g, 0.0f, 1.0f),
        std::clamp(c.b, 0.0f, 1.0f), std::clamp(c.a, 0.0f, 1.0f));
    return true;
  }
  if (std::holds_alternative<ArtifactScriptRef>(value)) {
    out = QString::fromStdString(std::get<ArtifactScriptRef>(value).id);
    return true;
  }
  return false;
}

ArtifactCore::ArtifactScriptValue variantToScriptValue(const QVariant& value)
{
  using namespace ArtifactCore;
  switch (value.typeId()) {
  case QMetaType::Bool:
    return ArtifactScriptValue(value.toBool());
  case QMetaType::Int:
  case QMetaType::LongLong:
    return ArtifactScriptValue(
        static_cast<std::int64_t>(value.toLongLong()));
  case QMetaType::UInt:
  case QMetaType::ULongLong:
    return ArtifactScriptValue(
        static_cast<std::int64_t>(value.toULongLong()));
  case QMetaType::Float:
  case QMetaType::Double:
    return ArtifactScriptValue(value.toDouble());
  case QMetaType::QPointF: {
    const QPointF point = value.toPointF();
    return ArtifactScriptValue(
        ArtifactScriptVec2{static_cast<float>(point.x()),
                           static_cast<float>(point.y())});
  }
  case QMetaType::QVector3D: {
    const QVector3D vec = value.value<QVector3D>();
    return ArtifactScriptValue(ArtifactScriptVec3{
        vec.x(), vec.y(), vec.z()});
  }
  case QMetaType::QVector4D: {
    const QVector4D vec = value.value<QVector4D>();
    return ArtifactScriptValue(ArtifactScriptVec4{
        vec.x(), vec.y(), vec.z(), vec.w()});
  }
  case QMetaType::QColor: {
    const QColor color = value.value<QColor>();
    return ArtifactScriptValue(ArtifactScriptColor{
        static_cast<float>(color.redF()),
        static_cast<float>(color.greenF()),
        static_cast<float>(color.blueF()),
        static_cast<float>(color.alphaF())});
  }
  default:
    break;
  }
  if (value.canConvert<QString>()) {
    return ArtifactScriptValue(value.toString().toStdString());
  }
  return ArtifactScriptValue{};
}

// Extracts the script path from a layer binding. The binding schema accepts
// four key spellings; the first non-empty one wins. Mirrors the layer-side
// resolver so both sides agree on which file a layer is bound to.
QString resolveScriptLayerScriptPath(const QJsonObject& binding)
{
  static const QStringList kKeys{
      QStringLiteral("path"), QStringLiteral("file"),
      QStringLiteral("scriptPath"), QStringLiteral("scriptFile")};
  for (const QString& key : kKeys) {
    const QString candidate = binding.value(key).toString().trimmed();
    if (!candidate.isEmpty()) {
      return candidate;
    }
  }
  return {};
}

// The ArtifactScript host registry is process-wide, so concurrent layer
// scripts cannot capture their own layer per installation. The running layer is
// published through this thread-local for the duration of one hook call.
ArtifactAbstractLayerPtr& scriptSelfLayerStorage()
{
  static thread_local ArtifactAbstractLayerPtr selfLayer;
  return selfLayer;
}

class ScriptSelfLayerScope {
public:
  explicit ScriptSelfLayerScope(ArtifactAbstractLayerPtr layer)
      : previous_(std::exchange(scriptSelfLayerStorage(), std::move(layer))) {}
  ~ScriptSelfLayerScope() { scriptSelfLayerStorage() = std::move(previous_); }
  ScriptSelfLayerScope(const ScriptSelfLayerScope&) = delete;
  ScriptSelfLayerScope& operator=(const ScriptSelfLayerScope&) = delete;

private:
  ArtifactAbstractLayerPtr previous_;
};

ArtifactAbstractLayerPtr scriptSelfLayer()
{
  return scriptSelfLayerStorage();
}

// The running frame / time base, published alongside the self layer so the
// library helpers can default their time argument to "now".
std::int64_t& scriptSelfFrameStorage()
{
  static thread_local std::int64_t frame = 0;
  return frame;
}

double& scriptSelfTimeStorage()
{
  static thread_local double seconds = 0.0;
  return seconds;
}

std::int64_t scriptSelfFrame() { return scriptSelfFrameStorage(); }

double scriptSelfTimeSeconds() { return scriptSelfTimeStorage(); }

// Publishes the evaluation frame for the duration of one hook call, mirroring
// ScriptSelfLayerScope.
class ScriptSelfFrameScope {
public:
  ScriptSelfFrameScope(std::int64_t frame, double seconds)
      : previousFrame_(std::exchange(scriptSelfFrameStorage(), frame)),
        previousSeconds_(std::exchange(scriptSelfTimeStorage(), seconds)) {}
  ~ScriptSelfFrameScope() {
    scriptSelfFrameStorage() = previousFrame_;
    scriptSelfTimeStorage() = previousSeconds_;
  }
  ScriptSelfFrameScope(const ScriptSelfFrameScope&) = delete;
  ScriptSelfFrameScope& operator=(const ScriptSelfFrameScope&) = delete;

private:
  std::int64_t previousFrame_;
  double previousSeconds_;
};

// Human-readable type tag used by typeof() and diagnostics.
const char* artifactScriptTypeName(const ArtifactCore::ArtifactScriptValue& value)
{
  using namespace ArtifactCore;
  switch (value.index()) {
  case 1: return "bool";
  case 2: return "int";
  case 3: return "float";
  case 4: return "string";
  case 5: return "vec2";
  case 6: return "vec3";
  case 7: return "vec4";
  case 8: return "color";
  case 9: return "ref";
  case 10: return "array";
  case 11: return "object";
  default: return "null";
  }
}

// Recursive value printer backing dump(); depth-bounded so a self-referencing
// object graph cannot hang the editor.
std::string artifactScriptDescribe(const ArtifactCore::ArtifactScriptValue& value,
                                   int depth)
{
  using namespace ArtifactCore;
  constexpr int kMaxDepth = 3;
  if (depth > kMaxDepth) {
    return "...";
  }
  std::ostringstream out;
  switch (value.index()) {
  case 1: out << (std::get<bool>(value) ? "true" : "false"); break;
  case 2: out << std::get<std::int64_t>(value); break;
  case 3: out << std::get<double>(value); break;
  case 4: out << '"' << std::get<std::string>(value) << '"'; break;
  case 5: {
    const auto& v = std::get<ArtifactScriptVec2>(value);
    out << "vec2(" << v.x << ", " << v.y << ')'; break;
  }
  case 6: {
    const auto& v = std::get<ArtifactScriptVec3>(value);
    out << "vec3(" << v.x << ", " << v.y << ", " << v.z << ')'; break;
  }
  case 7: {
    const auto& v = std::get<ArtifactScriptVec4>(value);
    out << "vec4(" << v.x << ", " << v.y << ", " << v.z << ", " << v.w << ')';
    break;
  }
  case 8: {
    const auto& v = std::get<ArtifactScriptColor>(value);
    out << "color(" << v.r << ", " << v.g << ", " << v.b << ", " << v.a << ')';
    break;
  }
  case 9: out << "ref(" << std::get<ArtifactScriptRef>(value).id << ')'; break;
  case 10: {
    const auto& array = std::get<ArtifactScriptArrayPtr>(value);
    out << "array[";
    if (array) {
      for (std::size_t i = 0; i < array->values.size(); ++i) {
        if (i > 0) out << ", ";
        out << artifactScriptDescribe(array->values[i], depth + 1);
      }
    }
    out << ']';
    break;
  }
  case 11: {
    const auto& object = std::get<ArtifactScriptObjectInstancePtr>(value);
    out << "object(" << (object ? object->className : std::string("null"));
    if (object) {
      for (const auto& [name, member] : object->fields) {
        out << ' ' << name << '='
            << artifactScriptDescribe(member, depth + 1);
      }
    }
    out << ')';
    break;
  }
  default: out << "null"; break;
  }
  return out.str();
}

// Resolves a script-side layer reference.
//
// Accepted forms:
//   "" / "self" / "this"  -> the layer that owns the running script
//   "LayerName"           -> a layer in the running composition
//   "CompName/LayerName"  -> a layer in another composition
//
// Resolution walks the registry rather than importing the project layer, so a
// composition can reach its siblings without a module cycle.
ArtifactAbstractLayerPtr resolveScriptLayerTarget(
    ArtifactAbstractComposition* composition,
    std::string_view reference, const ArtifactAbstractLayerPtr& selfLayer)
{
  const std::string text(reference);
  if (text.empty() || text == "self" || text == "this") {
    return selfLayer;
  }
  const auto slash = text.find('/');
  if (slash != std::string::npos) {
    const QString compName = QString::fromStdString(text.substr(0, slash));
    const QString layerName = QString::fromStdString(text.substr(slash + 1));
    if (compName.isEmpty() || layerName.isEmpty()) {
      return {};
    }
    auto* target = static_cast<ArtifactAbstractComposition*>(
        CompositionRegistry::global().findComposition(compName));
    if (!target) {
      return {};
    }
    for (const auto& layer : target->allLayer()) {
      if (layer && layer->layerName() == layerName) {
        return layer;
      }
    }
    return {};
  }
  if (!composition) {
    return {};
  }
  const QString layerName = QString::fromStdString(text);
  const QList<ArtifactAbstractLayerPtr> layers = composition->allLayer();
  for (const auto& layer : layers) {
    if (layer && layer->layerName() == layerName) {
      return layer;
    }
  }
  // Fall back to a layer id match so saved scripts keep working after a
  // rename only when the id is still stable.
  for (const auto& layer : layers) {
    if (layer && layer->id().toString() == layerName) {
      return layer;
    }
  }
  return {};
}

void installCompositionScriptApi(ArtifactAbstractComposition* composition)
{
  using namespace ArtifactCore;
  ArtifactScriptCompositionApi api;
  auto& host = ArtifactScriptHost::global();
  api.getLayer = [composition](std::string_view reference) {
    const ArtifactAbstractLayerPtr layer =
        resolveScriptLayerTarget(composition, reference, {});
    if (!layer) {
      return ArtifactScriptValue{};
    }
    return ArtifactScriptValue(layer->layerName().toStdString());
  };
  api.getLayerCount = [composition]() -> std::int64_t {
    return composition ? composition->layerCount() : 0;
  };
  api.getTime = [composition]() -> double {
    if (!composition) {
      return 0.0;
    }
    const double rate = std::max(
        1.0, static_cast<double>(composition->frameRate().framerate()));
    return static_cast<double>(
               composition->framePosition().framePosition()) /
           rate;
  };
  // Frame-base companions to getTime(): animation code usually reasons in
  // frames, and fps() is needed to convert between the two.
  host.registerFunction("getFrame", [composition](
                                         std::span<const ArtifactScriptValue>)
                                         -> ArtifactScriptValue {
    if (!composition) {
      return ArtifactScriptValue(static_cast<std::int64_t>(0));
    }
    return ArtifactScriptValue(static_cast<std::int64_t>(
        composition->framePosition().framePosition()));
  });
  host.registerFunction("fps", [composition](
                                    std::span<const ArtifactScriptValue>)
                                    -> ArtifactScriptValue {
    return ArtifactScriptValue(composition ? static_cast<double>(
                                                 composition->frameRate().framerate())
                                           : 0.0);
  });
  host.registerFunction("timeToFrame", [composition](
                                           std::span<const ArtifactScriptValue> a) {
    if (a.empty() || !composition) {
      return ArtifactScriptValue(static_cast<std::int64_t>(0));
    }
    const double rate = std::max(
        1.0, static_cast<double>(composition->frameRate().framerate()));
    return ArtifactScriptValue(
        static_cast<std::int64_t>(std::llround(scriptNumber(a[0]) * rate)));
  });
  host.registerFunction("frameToTime", [composition](
                                           std::span<const ArtifactScriptValue> a) {
    if (a.empty() || !composition) {
      return ArtifactScriptValue(0.0);
    }
    const double rate = std::max(
        1.0, static_cast<double>(composition->frameRate().framerate()));
    return ArtifactScriptValue(
        static_cast<double>(static_cast<std::int64_t>(scriptNumber(a[0]))) /
        rate);
  });
  // "self" resolves to the layer that owns the running script. The registry is
  // process-wide, so the owner is passed through a thread-local marker set by
  // the evaluator call site rather than captured per installation.
  api.getProperty = [composition](const ArtifactScriptValue& target,
                                  std::string_view path) {
    QVariant converted;
    if (!scriptValueToVariant(target, converted)) {
      return ArtifactScriptValue{};
    }
    const ArtifactAbstractLayerPtr layer = resolveScriptLayerTarget(
        composition, converted.toString().toStdString(),
        scriptSelfLayer());
    if (!layer) {
      return ArtifactScriptValue{};
    }
    const auto property = layer->getProperty(QString::fromStdString(
        std::string(path)));
    if (!property) {
      return ArtifactScriptValue{};
    }
    return variantToScriptValue(property->getValue());
  };
  api.setProperty = [composition](const ArtifactScriptValue& target,
                                  std::string_view path,
                                  const ArtifactScriptValue& value) {
    QVariant convertedTarget;
    QVariant convertedValue;
    if (!scriptValueToVariant(target, convertedTarget) ||
        !scriptValueToVariant(value, convertedValue)) {
      return false;
    }
    const ArtifactAbstractLayerPtr layer = resolveScriptLayerTarget(
        composition, convertedTarget.toString().toStdString(),
        scriptSelfLayer());
    if (!layer) {
      return false;
    }
    return layer->setLayerPropertyValue(
        QString::fromStdString(std::string(path)), convertedValue);
  };
  // ─── Slices 1-3: property reference / keyframe read-write / enumeration ───
  // Resolves a (target, path) pair into the owning layer and its property.
  // The target follows the same rules as getProperty (""/"self"/"this",
  // layer name, "Comp/Layer", or an id reference).
  const auto resolveScriptTargetProperty =
      [composition](const ArtifactScriptValue& target, std::string_view path)
      -> std::pair<ArtifactAbstractLayerPtr, ArtifactCore::AbstractPropertyPtr> {
    QVariant converted;
    if (!scriptValueToVariant(target, converted)) return {};
    const ArtifactAbstractLayerPtr layer = resolveScriptLayerTarget(
        composition, converted.toString().toStdString(), scriptSelfLayer());
    if (!layer) return {};
    return {layer, layer->getProperty(QString::fromStdString(std::string(path)))};
  };
  api.hasProperty = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                  std::string_view path) {
    return static_cast<bool>(resolveScriptTargetProperty(target, path).second);
  };
  api.propertyNames = [composition](const ArtifactScriptValue& target) {
    std::vector<std::string> names;
    QVariant converted;
    if (!scriptValueToVariant(target, converted)) return names;
    const ArtifactAbstractLayerPtr layer = resolveScriptLayerTarget(
        composition, converted.toString().toStdString(), scriptSelfLayer());
    if (!layer) return names;
    for (const auto& group : layer->getLayerPropertyGroups()) {
      for (const auto& property : group.allProperties()) {
        if (property) names.push_back(property->getName().toStdString());
      }
    }
    return names;
  };
  api.isAnimatable = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                   std::string_view path) {
    const auto property = resolveScriptTargetProperty(target, path).second;
    return property && property->isAnimatable();
  };
  api.hasKeyframes = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                   std::string_view path) {
    const auto property = resolveScriptTargetProperty(target, path).second;
    return property && property->hasKeyFrames();
  };
  api.keyframeCount = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                    std::string_view path) -> std::int64_t {
    const auto property = resolveScriptTargetProperty(target, path).second;
    return property ? static_cast<std::int64_t>(property->keyFrameCount()) : 0;
  };
  api.hasKeyframeAt = [resolveScriptTargetProperty](
                          const ArtifactScriptValue& target, std::string_view path,
                          std::int64_t frame) {
    const auto resolved = resolveScriptTargetProperty(target, path);
    if (!resolved.first || !resolved.second) return false;
    return resolved.second->hasKeyFrameAt(resolved.first->keyframeTimeAtFrame(frame));
  };
  api.valueAtFrame = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                   std::string_view path,
                                                   std::int64_t frame) {
    const auto resolved = resolveScriptTargetProperty(target, path);
    if (!resolved.first || !resolved.second) return ArtifactScriptValue{};
    return variantToScriptValue(
        resolved.second->interpolateValue(resolved.first->keyframeTimeAtFrame(frame)));
  };
  // Interp names accepted by addKeyframe. Mirrors the WorkspaceAutomation
  // setKeyframe aliases so both automation paths agree; unknown names fall
  // back to Linear instead of failing the write.
  const auto scriptInterpolationFromName = [](std::string_view name) {
    const QString key =
        QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()))
            .trimmed()
            .toLower();
    using ArtifactCore::InterpolationType;
    if (key == QStringLiteral("constant") || key == QStringLiteral("step"))
      return InterpolationType::Constant;
    if (key == QStringLiteral("smooth")) return InterpolationType::Smooth;
    if (key == QStringLiteral("easein")) return InterpolationType::EaseIn;
    if (key == QStringLiteral("easeout")) return InterpolationType::EaseOut;
    if (key == QStringLiteral("easeinout") || key == QStringLiteral("ease-in-out") ||
        key == QStringLiteral("easy ease"))
      return InterpolationType::EaseInOut;
    if (key == QStringLiteral("bezier") || key == QStringLiteral("beziercurve"))
      return InterpolationType::Bezier;
    return InterpolationType::Linear;
  };
  // Readback counterpart so getKeyframes rows round-trip through addKeyframe.
  const auto scriptInterpolationName = [](ArtifactCore::InterpolationType type) {
    using ArtifactCore::InterpolationType;
    switch (type) {
    case InterpolationType::Constant: return std::string("constant");
    case InterpolationType::Smooth: return std::string("smooth");
    case InterpolationType::EaseIn: return std::string("easein");
    case InterpolationType::EaseOut: return std::string("easeout");
    case InterpolationType::EaseInOut: return std::string("easeinout");
    case InterpolationType::Bezier: return std::string("bezier");
    case InterpolationType::Quadratic: return std::string("quadratic");
    case InterpolationType::Cubic: return std::string("cubic");
    case InterpolationType::Quartic: return std::string("quartic");
    case InterpolationType::Quintic: return std::string("quintic");
    case InterpolationType::Sine: return std::string("sine");
    case InterpolationType::Exponential: return std::string("exponential");
    case InterpolationType::Circular: return std::string("circular");
    case InterpolationType::BounceIn: return std::string("bouncein");
    case InterpolationType::BounceOut: return std::string("bounceout");
    case InterpolationType::ElasticIn: return std::string("elasticin");
    case InterpolationType::ElasticOut: return std::string("elasticout");
    case InterpolationType::BackIn: return std::string("backin");
    case InterpolationType::BackOut: return std::string("backout");
    default: return std::string("linear");
    }
  };
  api.addKeyframe = [resolveScriptTargetProperty, scriptInterpolationFromName](
                        const ArtifactScriptValue& target, std::string_view path,
                        std::int64_t frame, const ArtifactScriptValue& value,
                        std::string_view interp) {
    const auto resolved = resolveScriptTargetProperty(target, path);
    if (!resolved.first || !resolved.second) return false;
    QVariant converted;
    if (std::holds_alternative<std::monostate>(value)) {
      converted = resolved.second->getValue();
    } else if (!scriptValueToVariant(value, converted)) {
      return false;
    }
    // The timeline path promotes the property when it keys it; match that so
    // scripts can key properties that default to non-animatable.
    if (!resolved.second->isAnimatable()) resolved.second->setAnimatable(true);
    resolved.second->addKeyFrame(resolved.first->keyframeTimeAtFrame(frame), converted,
                                 scriptInterpolationFromName(interp));
    const bool rejected = !resolved.second->lastError().isEmpty();
    if (!rejected) resolved.first->changed();
    return !rejected;
  };
  api.removeKeyframe = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                     std::string_view path,
                                                     std::int64_t frame) {
    const auto resolved = resolveScriptTargetProperty(target, path);
    if (!resolved.first || !resolved.second) return false;
    // Missing keys are a no-op success so cleanup loops stay simple; false
    // means the layer or path itself did not resolve.
    if (resolved.second->hasKeyFrames()) {
      resolved.second->removeKeyFrame(resolved.first->keyframeTimeAtFrame(frame));
      resolved.first->changed();
    }
    return true;
  };
  api.clearKeyframes = [resolveScriptTargetProperty](const ArtifactScriptValue& target,
                                                     std::string_view path) {
    const auto resolved = resolveScriptTargetProperty(target, path);
    if (!resolved.first || !resolved.second) return false;
    if (resolved.second->hasKeyFrames()) {
      resolved.second->clearKeyFrames();
      resolved.first->changed();
    }
    return true;
  };
  api.keyframes = [resolveScriptTargetProperty, scriptInterpolationName](
                      const ArtifactScriptValue& target, std::string_view path) {
    std::vector<ArtifactScriptCompositionApi::KeyframeRow> rows;
    const auto resolved = resolveScriptTargetProperty(target, path);
    if (!resolved.first || !resolved.second) return rows;
    const auto scale = resolved.first->keyframeTimeScale();
    const auto keys = resolved.second->getKeyFrames();
    rows.reserve(keys.size());
    for (const auto& key : keys) {
      ArtifactScriptCompositionApi::KeyframeRow row;
      row.frame = key.time.toFrameCount(scale);
      row.value = variantToScriptValue(key.value);
      row.interp = scriptInterpolationName(key.interpolation);
      rows.push_back(std::move(row));
    }
    return rows;
  };
  ArtifactScriptHost::global().installCompositionApi(api);
  // `this.<prop>` shorthand. Registered here (not in the library block) because
  // resolving the target needs the composition scope and the self layer.
  host.registerFunction("getSelfProperty", [](
                                           std::span<const ArtifactScriptValue> a) {
    if (a.empty() || !std::holds_alternative<std::string>(a[0])) {
      return ArtifactScriptValue{};
    }
    const ArtifactAbstractLayerPtr layer = scriptSelfLayer();
    if (!layer) {
      return ArtifactScriptValue{};
    }
    const auto property =
        layer->getProperty(QString::fromStdString(std::get<std::string>(a[0])));
    if (!property) {
      return ArtifactScriptValue{};
    }
    return variantToScriptValue(property->getValue());
  });
  host.registerFunction("setSelfProperty", [](
                                           std::span<const ArtifactScriptValue> a) {
    if (a.size() < 2 || !std::holds_alternative<std::string>(a[0])) {
      return ArtifactScriptValue(false);
    }
    const ArtifactAbstractLayerPtr layer = scriptSelfLayer();
    if (!layer) {
      return ArtifactScriptValue(false);
    }
    QVariant converted;
    if (!scriptValueToVariant(a[1], converted)) {
      return ArtifactScriptValue(false);
    }
    return ArtifactScriptValue(layer->setLayerPropertyValue(
        QString::fromStdString(std::get<std::string>(a[0])), converted));
  });
  installScriptLibraryFunctions();
}

void installScriptLibraryFunctions()
{
  using namespace ArtifactCore;
  ArtifactScriptHost& host = ArtifactScriptHost::global();
  // Unwraps an optional-argument list: missing trailing arguments read as the
  // supplied fallback so helpers can share one signature.
  const auto numberAt = [](std::span<const ArtifactScriptValue> args,
                           std::size_t index, double fallback) {
    return index < args.size() ? scriptNumber(args[index]) : fallback;
  };

  // ─── Math ───
  host.registerFunction("sqrt", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::sqrt(std::max(0.0, numberAt(a, 0, 0.0))));
  });
  host.registerFunction("pow", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::pow(numberAt(a, 0, 0.0), numberAt(a, 1, 1.0)));
  });
  host.registerFunction("exp", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::exp(numberAt(a, 0, 0.0)));
  });
  host.registerFunction("log", [numberAt](std::span<const ArtifactScriptValue> a) {
    const double v = numberAt(a, 0, 1.0);
    return ArtifactScriptValue(std::log(v > 0.0 ? v : 1e-12));
  });
  host.registerFunction("mod", [numberAt](std::span<const ArtifactScriptValue> a) {
    const double d = numberAt(a, 1, 1.0);
    if (d == 0.0) {
      return ArtifactScriptValue(0.0);
    }
    const double r = std::fmod(numberAt(a, 0, 0.0), d);
    // AE's mod() keeps the sign of the divisor, unlike fmod.
    return ArtifactScriptValue(r != 0.0 && std::signbit(r) != std::signbit(d)
                                   ? r + d
                                   : r);
  });
  host.registerFunction("round", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::round(numberAt(a, 0, 0.0)));
  });
  host.registerFunction("floor", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::floor(numberAt(a, 0, 0.0)));
  });
  host.registerFunction("ceil", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::ceil(numberAt(a, 0, 0.0)));
  });
  host.registerFunction("tan", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::tan(numberAt(a, 0, 0.0)));
  });
  host.registerFunction("atan", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(std::atan(numberAt(a, 0, 0.0)));
  });
  host.registerFunction("atan2", [numberAt](std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(
        std::atan2(numberAt(a, 0, 0.0), numberAt(a, 1, 1.0)));
  });
  host.registerFunction("sign", [numberAt](std::span<const ArtifactScriptValue> a) {
    const double v = numberAt(a, 0, 0.0);
    return ArtifactScriptValue(v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0));
  });
  host.registerFunction("ramp", [numberAt](std::span<const ArtifactScriptValue> a) {
    const double value = numberAt(a, 0, 0.0);
    const double inMin = numberAt(a, 1, 0.0);
    const double inMax = numberAt(a, 2, 1.0);
    const double outMin = numberAt(a, 3, 0.0);
    const double outMax = numberAt(a, 4, 1.0);
    const double span = inMax - inMin;
    const double t = std::abs(span) < 1e-12
                         ? 0.0
                         : std::clamp((value - inMin) / span, 0.0, 1.0);
    return ArtifactScriptValue(outMin + (outMax - outMin) * t);
  });

  // ─── Deterministic randomness ───
  host.registerFunction("random", [numberAt](std::span<const ArtifactScriptValue> a) {
    const double lo = numberAt(a, 0, 0.0);
    const double hi = numberAt(a, 1, 1.0);
    // Seeded from the running composition time so playback is reproducible
    // across re-evaluations of the same frame.
    const auto seed = static_cast<std::uint64_t>(scriptSelfTimeSeconds() * 1000.0);
    std::mt19937_64 rng(seed ^ 0x9E3779B97F4A7C15ULL);
    std::uniform_real_distribution<double> dist(lo, hi);
    return ArtifactScriptValue(dist(rng));
  });

  // ─── Vector ───
  const auto vectorLength = [](const ArtifactScriptValue& value) -> double {
    if (std::holds_alternative<ArtifactScriptVec2>(value)) {
      const auto& v = std::get<ArtifactScriptVec2>(value);
      return std::sqrt(v.x * v.x + v.y * v.y);
    }
    if (std::holds_alternative<ArtifactScriptVec3>(value)) {
      const auto& v = std::get<ArtifactScriptVec3>(value);
      return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    }
    return 0.0;
  };
  host.registerFunction("length", [vectorLength](
                                      std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(a.empty() ? 0.0 : vectorLength(a[0]));
  });
  host.registerFunction("dot", [](std::span<const ArtifactScriptValue> a) {
    if (a.size() < 2) {
      return ArtifactScriptValue(0.0);
    }
    if (std::holds_alternative<ArtifactScriptVec3>(a[0]) &&
        std::holds_alternative<ArtifactScriptVec3>(a[1])) {
      const auto& u = std::get<ArtifactScriptVec3>(a[0]);
      const auto& v = std::get<ArtifactScriptVec3>(a[1]);
      return ArtifactScriptValue(u.x * v.x + u.y * v.y + u.z * v.z);
    }
    if (std::holds_alternative<ArtifactScriptVec2>(a[0]) &&
        std::holds_alternative<ArtifactScriptVec2>(a[1])) {
      const auto& u = std::get<ArtifactScriptVec2>(a[0]);
      const auto& v = std::get<ArtifactScriptVec2>(a[1]);
      return ArtifactScriptValue(u.x * v.x + u.y * v.y);
    }
    return ArtifactScriptValue(0.0);
  });
  host.registerFunction("normalize", [](std::span<const ArtifactScriptValue> a) {
    if (a.empty()) {
      return ArtifactScriptValue{};
    }
    const double len = std::sqrt(
        std::holds_alternative<ArtifactScriptVec3>(a[0])
            ? [&] {
                const auto& v = std::get<ArtifactScriptVec3>(a[0]);
                return v.x * v.x + v.y * v.y + v.z * v.z;
              }()
            : std::holds_alternative<ArtifactScriptVec2>(a[0])
                  ? [&] {
                      const auto& v = std::get<ArtifactScriptVec2>(a[0]);
                      return v.x * v.x + v.y * v.y;
                    }()
                  : 0.0);
    if (len < 1e-12) {
      return a[0];
    }
    if (std::holds_alternative<ArtifactScriptVec3>(a[0])) {
      const auto& v = std::get<ArtifactScriptVec3>(a[0]);
      return ArtifactScriptValue(ArtifactScriptVec3{
          static_cast<float>(v.x / len), static_cast<float>(v.y / len),
          static_cast<float>(v.z / len)});
    }
    if (std::holds_alternative<ArtifactScriptVec2>(a[0])) {
      const auto& v = std::get<ArtifactScriptVec2>(a[0]);
      return ArtifactScriptValue(
          ArtifactScriptVec2{static_cast<float>(v.x / len),
                             static_cast<float>(v.y / len)});
    }
    return a[0];
  });
  host.registerFunction("mix", [](std::span<const ArtifactScriptValue> a) {
    if (a.size() < 3) {
      return ArtifactScriptValue{};
    }
    const double t = std::clamp(scriptNumber(a[2]), 0.0, 1.0);
    if (std::holds_alternative<ArtifactScriptVec3>(a[0]) &&
        std::holds_alternative<ArtifactScriptVec3>(a[1])) {
      const auto& u = std::get<ArtifactScriptVec3>(a[0]);
      const auto& v = std::get<ArtifactScriptVec3>(a[1]);
      return ArtifactScriptValue(ArtifactScriptVec3{
          static_cast<float>(u.x + (v.x - u.x) * t),
          static_cast<float>(u.y + (v.y - u.y) * t),
          static_cast<float>(u.z + (v.z - u.z) * t)});
    }
    if (std::holds_alternative<ArtifactScriptVec2>(a[0]) &&
        std::holds_alternative<ArtifactScriptVec2>(a[1])) {
      const auto& u = std::get<ArtifactScriptVec2>(a[0]);
      const auto& v = std::get<ArtifactScriptVec2>(a[1]);
      return ArtifactScriptValue(
          ArtifactScriptVec2{
              static_cast<float>(u.x + (v.x - u.x) * t),
              static_cast<float>(u.y + (v.y - u.y) * t)});
    }
    return ArtifactScriptValue(scriptNumber(a[0]) +
                               (scriptNumber(a[1]) - scriptNumber(a[0])) * t);
  });

  // ─── AE-style temporal helpers ───
  // All of these take a time value in seconds and behave like the AE
  // expressions of the same name.
  host.registerFunction("wiggle", [numberAt](
                                     std::span<const ArtifactScriptValue> a) {
    const double frequency = numberAt(a, 0, 1.0);
    const double amplitude = numberAt(a, 1, 10.0);
    const double time = numberAt(a, 2, scriptSelfTimeSeconds());
    if (frequency <= 0.0) {
      return ArtifactScriptValue(0.0);
    }
    // Sum of two incommensurate sine waves: irregular but deterministic, and
    // exactly zero at t=0 so a fresh playback never starts mid-jitter.
    const double t = time * frequency;
    const double noise =
        std::sin(t * 1.6180339887) * 0.6 + std::sin(t * 2.4142135623) * 0.4;
    return ArtifactScriptValue(noise * amplitude);
  });
  const auto loopValue = [numberAt](double time, std::string_view type,
                                    double period, double startOffset,
                                    double pingPongAmount) {
    const double p = std::abs(period) < 1e-12 ? 1.0 : std::abs(period);
    double local = time - startOffset;
    if (type == "offset") {
      return local - std::floor(local / p) * p;
    }
    if (type == "pingpong") {
      const double cycle = p > 0.0 ? pingPongAmount : p;
      if (cycle < 1e-12) {
        return 0.0;
      }
      double phase = std::fmod(local, cycle * 2.0);
      if (phase < 0.0) {
        phase += cycle * 2.0;
      }
      return phase <= cycle ? phase : cycle * 2.0 - phase;
    }
    if (type == "continue") {
      return local;
    }
    // "cycle" (default) and "hold" both wrap; hold pins at the boundary.
    double wrapped = std::fmod(local, p);
    if (wrapped < 0.0) {
      wrapped += p;
    }
    if (type == "hold") {
      return std::min(wrapped, p);
    }
    return wrapped;
  };
  host.registerFunction("loopOut", [loopValue](
                                    std::span<const ArtifactScriptValue> a) {
    // AE signature: loopOut(type, t, period) with cycle as the default type.
    std::string type = "cycle";
    std::size_t index = 0;
    if (!a.empty() && std::holds_alternative<std::string>(a[0])) {
      type = std::get<std::string>(a[0]);
      index = 1;
    }
    const double time = index < a.size()
                            ? scriptNumber(a[index])
                            : scriptSelfTimeSeconds();
    const double period =
        index + 1 < a.size() ? scriptNumber(a[index + 1]) : 1.0;
    return ArtifactScriptValue(loopValue(time, type, period, 0.0, 1.0));
  });
  const auto sampleTemporal = [loopValue](
                                  std::span<const ArtifactScriptValue> args,
                                  double start, double end, double t,
                                  bool eased) {
    const double span = end - start;
    if (std::abs(span) < 1e-12) {
      return 0.0;
    }
    const double local = loopValue(t - start, "cycle", span, 0.0, 1.0);
    return eased ? scriptEaseCurve(local / span) : local / span;
  };
  host.registerFunction("linear", [sampleTemporal, numberAt](
                                      std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(sampleTemporal(a, numberAt(a, 0, 0.0),
                                             numberAt(a, 1, 1.0),
                                             numberAt(a, 3, scriptSelfTimeSeconds()),
                                             false));
  });
  host.registerFunction("ease", [sampleTemporal, numberAt](
                                     std::span<const ArtifactScriptValue> a) {
    return ArtifactScriptValue(sampleTemporal(a, numberAt(a, 0, 0.0),
                                             numberAt(a, 1, 1.0),
                                             numberAt(a, 3, scriptSelfTimeSeconds()),
                                             true));
  });
  host.registerFunction("posterizeTime",
                        [numberAt](std::span<const ArtifactScriptValue> a) {
    const double fps = numberAt(a, 1, 12.0);
    if (fps <= 0.0) {
      return ArtifactScriptValue(numberAt(a, 0, 0.0));
    }
    return ArtifactScriptValue(std::floor(numberAt(a, 0, 0.0) * fps) / fps);
  });

  // ─── Diagnostics ───
  host.registerFunction("typeof", [](std::span<const ArtifactScriptValue> a) {
    if (a.empty()) {
      return ArtifactScriptValue(std::string("null"));
    }
    return ArtifactScriptValue(std::string(artifactScriptTypeName(a[0])));
  });
  host.registerFunction("dump", [](std::span<const ArtifactScriptValue> a) {
    for (const auto& value : a) {
      ArtifactScriptHost::global().appendLog(
          artifactScriptDescribe(value, 0));
    }
    return ArtifactScriptValue{};
  });
  host.registerFunction("trace", [](std::span<const ArtifactScriptValue> a) {
    std::string label;
    if (!a.empty()) {
      if (std::holds_alternative<std::string>(a[0])) {
        label = std::get<std::string>(a[0]);
      } else {
        label = artifactScriptDescribe(a[0], 0);
      }
    }
    ArtifactScriptHost::global().appendLog(
        "[trace] " + label + " @" +
        std::to_string(static_cast<long long>(scriptSelfFrame())));
    return ArtifactScriptValue{};
  });
}

QJsonObject simulationEntityIdToJson(const SimulationEntityId& id)
{
  return {{QStringLiteral("ownerLayerId"), id.ownerLayerId},
          {QStringLiteral("componentId"), id.componentId},
          {QStringLiteral("localId"), QString::number(id.localId)},
          {QStringLiteral("generation"), static_cast<int>(id.generation)}};
}

SimulationEntityId simulationEntityIdFromJson(const QJsonObject& object)
{
  SimulationEntityId id;
  id.ownerLayerId = object.value(QStringLiteral("ownerLayerId")).toString();
  id.componentId = object.value(QStringLiteral("componentId")).toString();
  bool ok = false;
  id.localId = object.value(QStringLiteral("localId")).toString()
                   .toULongLong(&ok);
  if (!ok) {
    id.localId = 0;
  }
  id.generation = static_cast<std::uint32_t>(
      std::max(0, object.value(QStringLiteral("generation")).toInt()));
  return id;
}

QJsonArray simulationVectorToJson(const QVector3D& value)
{
  return {value.x(), value.y(), value.z()};
}

QVector3D simulationVectorFromJson(const QJsonValue& value)
{
  const QJsonArray array = value.toArray();
  if (array.size() != 3) {
    return {};
  }
  return {static_cast<float>(array.at(0).toDouble()),
          static_cast<float>(array.at(1).toDouble()),
          static_cast<float>(array.at(2).toDouble())};
}

QJsonArray simulationMatrixToJson(const QMatrix4x4& matrix)
{
  QJsonArray array;
  const float* values = matrix.constData();
  for (int index = 0; index < 16; ++index) {
    array.append(values[index]);
  }
  return array;
}

QMatrix4x4 simulationMatrixFromJson(const QJsonValue& value)
{
  const QJsonArray array = value.toArray();
  if (array.size() != 16) {
    return {};
  }
  float values[16]{};
  for (int index = 0; index < 16; ++index) {
    values[index] = static_cast<float>(array.at(index).toDouble());
  }
  return QMatrix4x4(values);
}

QJsonObject layerEvaluationStateToJson(const LayerEvaluationState& state)
{
  QJsonArray instances;
  for (const auto& instance : state.instances) {
    instances.append(QJsonObject{
        {QStringLiteral("entity"), simulationEntityIdToJson(instance.entityId)},
        {QStringLiteral("transform"), simulationMatrixToJson(instance.transform)},
        {QStringLiteral("linearVelocity"),
         simulationVectorToJson(instance.linearVelocity)},
        {QStringLiteral("opacity"), instance.opacity},
        {QStringLiteral("active"), instance.active}});
  }
  QJsonArray intents;
  for (const auto& intent : state.intents) {
    intents.append(QJsonObject{
        {QStringLiteral("entity"), simulationEntityIdToJson(intent.entityId)},
        {QStringLiteral("desiredVelocity"),
         simulationVectorToJson(intent.desiredVelocity)},
        {QStringLiteral("desiredFacing"),
         simulationVectorToJson(intent.desiredFacing)},
        {QStringLiteral("weight"), intent.weight}});
  }
  QJsonArray contacts;
  for (const auto& contact : state.contacts) {
    contacts.append(QJsonObject{
        {QStringLiteral("first"), simulationEntityIdToJson(contact.first)},
        {QStringLiteral("second"), simulationEntityIdToJson(contact.second)},
        {QStringLiteral("position"), simulationVectorToJson(contact.position)},
        {QStringLiteral("normal"), simulationVectorToJson(contact.normal)},
        {QStringLiteral("impulse"), contact.impulse}});
  }
  return {{QStringLiteral("instances"), instances},
          {QStringLiteral("intents"), intents},
          {QStringLiteral("contacts"), contacts}};
}

bool layerEvaluationStateFromJson(const QJsonObject& object,
                                  LayerEvaluationState& state)
{
  constexpr qsizetype kMaxEntries = 1000000;
  const QJsonArray instances = object.value(QStringLiteral("instances")).toArray();
  const QJsonArray intents = object.value(QStringLiteral("intents")).toArray();
  const QJsonArray contacts = object.value(QStringLiteral("contacts")).toArray();
  if (instances.size() > kMaxEntries || intents.size() > kMaxEntries ||
      contacts.size() > kMaxEntries) {
    return false;
  }
  for (const auto& value : instances) {
    if (!value.isObject()) return false;
    const QJsonObject item = value.toObject();
    LayerInstanceState instance;
    instance.entityId = simulationEntityIdFromJson(
        item.value(QStringLiteral("entity")).toObject());
    instance.transform = simulationMatrixFromJson(
        item.value(QStringLiteral("transform")));
    instance.linearVelocity = simulationVectorFromJson(
        item.value(QStringLiteral("linearVelocity")));
    instance.opacity = static_cast<float>(
        item.value(QStringLiteral("opacity")).toDouble(1.0));
    instance.active = item.value(QStringLiteral("active")).toBool(true);
    state.instances.push_back(std::move(instance));
  }
  for (const auto& value : intents) {
    if (!value.isObject()) return false;
    const QJsonObject item = value.toObject();
    LayerMotionIntent intent;
    intent.entityId = simulationEntityIdFromJson(
        item.value(QStringLiteral("entity")).toObject());
    intent.desiredVelocity = simulationVectorFromJson(
        item.value(QStringLiteral("desiredVelocity")));
    intent.desiredFacing = simulationVectorFromJson(
        item.value(QStringLiteral("desiredFacing")));
    intent.weight = static_cast<float>(
        item.value(QStringLiteral("weight")).toDouble(1.0));
    state.intents.push_back(std::move(intent));
  }
  for (const auto& value : contacts) {
    if (!value.isObject()) return false;
    const QJsonObject item = value.toObject();
    LayerContactEvent contact;
    contact.first = simulationEntityIdFromJson(
        item.value(QStringLiteral("first")).toObject());
    contact.second = simulationEntityIdFromJson(
        item.value(QStringLiteral("second")).toObject());
    contact.position = simulationVectorFromJson(
        item.value(QStringLiteral("position")));
    contact.normal = simulationVectorFromJson(
        item.value(QStringLiteral("normal")));
    contact.impulse = static_cast<float>(
        item.value(QStringLiteral("impulse")).toDouble());
    state.contacts.push_back(std::move(contact));
  }
  return true;
}

QJsonObject layerComponentBakeAuthoringState(
    const ArtifactAbstractLayerPtr& layer)
{
  if (!layer) return {};
  QJsonObject object = layer->toJson();
  QJsonObject fracture = object.value(QStringLiteral("fracture")).toObject();
  fracture.remove(QStringLiteral("stateKind"));
  fracture.remove(QStringLiteral("stateDamage"));
  fracture.remove(QStringLiteral("stateLastImpact"));
  fracture.remove(QStringLiteral("stateCrackProgress"));
  object.insert(QStringLiteral("fracture"), fracture);
  return object;
}

QJsonObject rigidBodySnapshot2DToJson(
    const ArtifactCore::RigidBodySnapshot2D& body)
{
  return {{QStringLiteral("bodyIndex"),
           static_cast<qint64>(body.bodyIndex)},
          {QStringLiteral("ownerLayerId"), body.ownerLayerId.toString()},
          {QStringLiteral("cloneIndex"), body.cloneIndex},
          {QStringLiteral("position"),
           QJsonArray{body.position.x(), body.position.y()}},
          {QStringLiteral("angle"), body.angle},
          {QStringLiteral("linearVelocity"),
           QJsonArray{body.linearVelocity.x(), body.linearVelocity.y()}},
          {QStringLiteral("angularVelocity"), body.angularVelocity},
          {QStringLiteral("type"), static_cast<int>(body.type)},
          {QStringLiteral("awake"), body.awake}};
}

bool rigidBodySnapshot2DFromJson(
    const QJsonObject& object,
    ArtifactCore::RigidBodySnapshot2D& body)
{
  const QJsonValue bodyIndexValue = object.value(QStringLiteral("bodyIndex"));
  const QJsonValue ownerLayerIdValue =
      object.value(QStringLiteral("ownerLayerId"));
  const QJsonValue cloneIndexValue =
      object.value(QStringLiteral("cloneIndex"));
  const QJsonArray position = object.value(QStringLiteral("position")).toArray();
  const QJsonValue angleValue = object.value(QStringLiteral("angle"));
  const QJsonArray linearVelocity =
      object.value(QStringLiteral("linearVelocity")).toArray();
  const QJsonValue angularVelocityValue =
      object.value(QStringLiteral("angularVelocity"));
  const QJsonValue typeValue = object.value(QStringLiteral("type"));
  const QJsonValue awakeValue = object.value(QStringLiteral("awake"));
  if (!bodyIndexValue.isDouble() || !ownerLayerIdValue.isString() ||
      !cloneIndexValue.isDouble() || position.size() != 2 ||
      !position[0].isDouble() || !position[1].isDouble() ||
      !angleValue.isDouble() || linearVelocity.size() != 2 ||
      !linearVelocity[0].isDouble() || !linearVelocity[1].isDouble() ||
      !angularVelocityValue.isDouble() || !typeValue.isDouble() ||
      !awakeValue.isBool()) {
    return false;
  }
  const int bodyIndex = bodyIndexValue.toInt(-1);
  const int type = typeValue.toInt(-1);
  if (bodyIndex < 0 || type < 0 || type > 2) return false;

  body.bodyIndex = static_cast<std::size_t>(bodyIndex);
  body.ownerLayerId = LayerID(ownerLayerIdValue.toString());
  body.cloneIndex = cloneIndexValue.toInt(-1);
  body.position = QVector2D(static_cast<float>(position[0].toDouble()),
                            static_cast<float>(position[1].toDouble()));
  body.angle = static_cast<float>(angleValue.toDouble());
  body.linearVelocity = QVector2D(
      static_cast<float>(linearVelocity[0].toDouble()),
      static_cast<float>(linearVelocity[1].toDouble()));
  body.angularVelocity = static_cast<float>(angularVelocityValue.toDouble());
  body.type = static_cast<ArtifactCore::RigidBody2D::Type>(type);
  body.awake = awakeValue.toBool();
  return std::isfinite(body.position.x()) &&
         std::isfinite(body.position.y()) && std::isfinite(body.angle) &&
         std::isfinite(body.linearVelocity.x()) &&
         std::isfinite(body.linearVelocity.y()) &&
         std::isfinite(body.angularVelocity);
}

QJsonObject physics2DSnapshotToJson(
    const ArtifactCore::Physics2DSnapshot& state)
{
  QJsonArray bodies;
  for (const auto& body : state.bodies) {
    bodies.append(rigidBodySnapshot2DToJson(body));
  }
  return {{QStringLiteral("gravity"),
           QJsonArray{state.gravity.x(), state.gravity.y()}},
          {QStringLiteral("bodies"), bodies}};
}

bool physics2DSnapshotFromJson(
    const QJsonObject& object,
    ArtifactCore::Physics2DSnapshot& state)
{
  const QJsonArray gravity = object.value(QStringLiteral("gravity")).toArray();
  const QJsonArray bodies = object.value(QStringLiteral("bodies")).toArray();
  if (gravity.size() != 2 || !gravity[0].isDouble() ||
      !gravity[1].isDouble() || bodies.size() > 100000) {
    return false;
  }
  state.gravity = QVector2D(static_cast<float>(gravity[0].toDouble()),
                            static_cast<float>(gravity[1].toDouble()));
  if (!std::isfinite(state.gravity.x()) ||
      !std::isfinite(state.gravity.y())) {
    return false;
  }
  state.bodies.clear();
  state.bodies.reserve(static_cast<std::size_t>(bodies.size()));
  for (const auto& bodyValue : bodies) {
    if (!bodyValue.isObject()) return false;
    ArtifactCore::RigidBodySnapshot2D body;
    if (!rigidBodySnapshot2DFromJson(bodyValue.toObject(), body)) {
      return false;
    }
    state.bodies.push_back(std::move(body));
  }
  return true;
}

QString recordingSnapshotKey(const LayerID& layerId, const QString& propertyPath)
{
  return layerId.toString() + QStringLiteral("::") + propertyPath;
}

QRectF compositionCollisionLocalBounds(const ArtifactAbstractLayerPtr& layer)
{
  if (!layer) {
    return QRectF();
  }

  const QRectF localBounds = layer->localBounds();
  if (!localBounds.isValid()) {
    return QRectF();
  }

  const int shape = layerIntProperty(
      layer, QStringLiteral("component.collision.shape"), 0);
  const float width = std::max(
      0.0f, layerFloatProperty(
                layer, QStringLiteral("component.collision.width"), 0.0f));
  const float height = std::max(
      0.0f, layerFloatProperty(
                layer, QStringLiteral("component.collision.height"), 0.0f));
  const float radius = std::max(
      0.0f, layerFloatProperty(
                layer, QStringLiteral("component.collision.radius"), 0.0f));
  const float offsetX = layerFloatProperty(
      layer, QStringLiteral("component.collision.offsetX"), 0.0f);
  const float offsetY = layerFloatProperty(
      layer, QStringLiteral("component.collision.offsetY"), 0.0f);
  const QPointF center = localBounds.center() +
                         QPointF(static_cast<qreal>(offsetX),
                                 static_cast<qreal>(offsetY));

  if (shape == 1) {
    const qreal boxWidth = width > 0.0f ? static_cast<qreal>(width)
                                        : localBounds.width();
    const qreal boxHeight = height > 0.0f ? static_cast<qreal>(height)
                                          : localBounds.height();
    return QRectF(center.x() - boxWidth * 0.5, center.y() - boxHeight * 0.5,
                  boxWidth, boxHeight);
  }

  if (shape == 2) {
    const qreal circleRadius =
        radius > 0.0f
            ? static_cast<qreal>(radius)
            : static_cast<qreal>(
                  std::max(localBounds.width(), localBounds.height()) * 0.5);
    return QRectF(center.x() - circleRadius, center.y() - circleRadius,
                  circleRadius * 2.0, circleRadius * 2.0);
  }

  return localBounds.translated(static_cast<qreal>(offsetX),
                                static_cast<qreal>(offsetY));
}

QRectF compositionCollisionBounds(const ArtifactAbstractLayerPtr& layer)
{
  if (!layer) {
    return QRectF();
  }
  const QRectF localBounds = compositionCollisionLocalBounds(layer);
  if (!localBounds.isValid()) {
    return QRectF();
  }
  return layer->getGlobalTransform().mapRect(localBounds);
}

QJsonObject serializeModulationRouter(
    const Audio::Modulation::ModulationRouter& router) {
  QJsonObject result;
  QJsonArray sources;
  for (const auto& source : router.sourceDefinitions()) {
    QJsonObject object;
    object[QStringLiteral("id")] = static_cast<double>(source.id);
    object[QStringLiteral("type")] = static_cast<int>(source.type);
    object[QStringLiteral("waveform")] = static_cast<int>(source.waveform);
    object[QStringLiteral("frequency")] = source.frequency;
    object[QStringLiteral("phaseOffset")] = source.phaseOffset;
    object[QStringLiteral("pulseWidth")] = source.pulseWidth;
    object[QStringLiteral("attack")] = source.attack;
    object[QStringLiteral("decay")] = source.decay;
    object[QStringLiteral("sustain")] = source.sustain;
    object[QStringLiteral("release")] = source.release;
    object[QStringLiteral("rate")] = source.rate;
    object[QStringLiteral("smoothing")] = source.smoothing;
    object[QStringLiteral("seed")] = static_cast<double>(source.seed);
    object[QStringLiteral("macroValue")] = source.macroValue;
    object[QStringLiteral("constantValue")] = source.constantValue;
    object[QStringLiteral("stepCount")] = static_cast<double>(source.stepCount);
    object[QStringLiteral("unipolar")] = source.unipolar;
    sources.append(object);
  }
  QJsonArray assignments;
  for (const auto& assignment : router.assignments()) {
    if (assignment.sourceId == 0 || assignment.targetPath.empty()) continue;
    QJsonObject object;
    object[QStringLiteral("sourceId")] = static_cast<double>(assignment.sourceId);
    object[QStringLiteral("targetPath")] = QString::fromStdString(assignment.targetPath);
    object[QStringLiteral("depth")] = assignment.depth;
    object[QStringLiteral("enabled")] = assignment.enabled;
    object[QStringLiteral("mode")] = static_cast<int>(assignment.mode);
    assignments.append(object);
  }
  if (!sources.isEmpty()) result[QStringLiteral("sources")] = sources;
  if (!assignments.isEmpty()) result[QStringLiteral("assignments")] = assignments;
  return result;
}

void restoreModulationRouter(const QJsonObject& object,
                             Audio::Modulation::ModulationRouter& router) {
  std::vector<Audio::Modulation::ModulationSourceDefinition> sources;
  for (const auto& value : object.value(QStringLiteral("sources")).toArray()) {
    if (!value.isObject()) continue;
    const QJsonObject item = value.toObject();
    const int type = item.value(QStringLiteral("type")).toInt(-1);
    if (type < 0 || type > 6) continue;
    Audio::Modulation::ModulationSourceDefinition source;
    source.id = static_cast<std::uint32_t>(item.value(QStringLiteral("id")).toVariant().toUInt());
    source.type = static_cast<Audio::Modulation::ModulatorSourceType>(type);
    source.waveform = static_cast<Audio::Modulation::LfoWaveform>(
        std::clamp(item.value(QStringLiteral("waveform")).toInt(0), 0, 4));
    source.frequency = static_cast<float>(item.value(QStringLiteral("frequency")).toDouble(1.0));
    source.phaseOffset = static_cast<float>(item.value(QStringLiteral("phaseOffset")).toDouble(0.0));
    source.pulseWidth = static_cast<float>(item.value(QStringLiteral("pulseWidth")).toDouble(0.5));
    source.attack = static_cast<float>(item.value(QStringLiteral("attack")).toDouble(0.01));
    source.decay = static_cast<float>(item.value(QStringLiteral("decay")).toDouble(0.1));
    source.sustain = static_cast<float>(item.value(QStringLiteral("sustain")).toDouble(0.7));
    source.release = static_cast<float>(item.value(QStringLiteral("release")).toDouble(0.2));
    source.rate = static_cast<float>(item.value(QStringLiteral("rate")).toDouble(1.0));
    source.smoothing = static_cast<float>(item.value(QStringLiteral("smoothing")).toDouble(0.005));
    source.seed = static_cast<std::uint32_t>(item.value(QStringLiteral("seed")).toVariant().toUInt());
    source.macroValue = static_cast<float>(item.value(QStringLiteral("macroValue")).toDouble(0.0));
    source.constantValue = static_cast<float>(item.value(QStringLiteral("constantValue")).toDouble(0.0));
    source.stepCount = static_cast<std::uint32_t>(
        std::clamp(item.value(QStringLiteral("stepCount")).toVariant().toUInt(), 1u, 32u));
    source.unipolar = item.value(QStringLiteral("unipolar")).toBool(false);
    sources.push_back(source);
  }
  router.clearAssignments();
  router.restoreSources(sources);
  for (const auto& value : object.value(QStringLiteral("assignments")).toArray()) {
    if (!value.isObject()) continue;
    const QJsonObject item = value.toObject();
    const auto sourceId = static_cast<std::uint32_t>(item.value(QStringLiteral("sourceId")).toVariant().toUInt());
    const QString targetPath = item.value(QStringLiteral("targetPath")).toString().trimmed();
    const int mode = item.value(QStringLiteral("mode")).toInt(0);
    if (sourceId == 0 || targetPath.isEmpty() || mode < 0 || mode > 1) continue;
    auto assignment = Audio::Modulation::ModulationAssignment::forPropertyPath(
        sourceId, targetPath.toStdString(),
        static_cast<float>(item.value(QStringLiteral("depth")).toDouble(1.0)),
        static_cast<Audio::Modulation::ModulationMixMode>(mode));
    assignment.enabled = item.value(QStringLiteral("enabled")).toBool(true);
    router.addAssignment(assignment);
  }
}

} // anonymous namespace

namespace {

bool matchesSerializedEffectTypeId(const QString& serializedId,
                                  const QString& effectTypeId)
{
  if (serializedId == effectTypeId) {
    return true;
  }

  const QString suffixPrefix = effectTypeId + QLatin1Char('-');
  if (!serializedId.startsWith(suffixPrefix)) {
    return false;
  }

  const QString suffix = serializedId.mid(suffixPrefix.size());
  bool isNumber = false;
  const int instanceNumber = suffix.toInt(&isNumber);
  return isNumber && instanceNumber >= 2 &&
         suffix == QString::number(instanceNumber);
}

QJsonObject serializeEffect(const SharedPtr<ArtifactAbstractEffect>& effect)
{
  QJsonObject eobj;
  if (!effect) {
    return eobj;
  }
  eobj["id"] = effect->effectID().toQString();
  eobj["displayName"] = effect->displayName().toQString();
  eobj["enabled"] = effect->isEnabled();
  eobj["mix"] = effect->mix();
  eobj["allowOverscan"] = effect->allowOverscan();
  eobj["pipelineStage"] = static_cast<int>(effect->pipelineStage());
  if (effect->hasEffectRegion()) {
    const QRectF region = effect->effectRegion();
    QJsonObject regionObj;
    regionObj[QStringLiteral("x")] = region.x();
    regionObj[QStringLiteral("y")] = region.y();
    regionObj[QStringLiteral("width")] = region.width();
    regionObj[QStringLiteral("height")] = region.height();
    eobj[QStringLiteral("effectRegion")] = regionObj;
  }
  if (const auto surfaceFx = dynamicPointerCast<const SurfaceFXEffect>(effect)) {
    eobj["surfaceFX"] = surfaceFx->data().toJson();
  }

  QJsonArray propsArr;
  for (const auto& property : effect->getProperties()) {
    QJsonObject pobj;
    pobj["name"] = property.getName();
    pobj["type"] = static_cast<int>(property.getType());
    switch (property.getType()) {
    case ArtifactCore::PropertyType::Float:
    case ArtifactCore::PropertyType::Integer:
    case ArtifactCore::PropertyType::Boolean:
    case ArtifactCore::PropertyType::String:
      pobj["value"] = QJsonValue::fromVariant(property.getValue());
      break;
    case ArtifactCore::PropertyType::Color: {
      const QColor color = property.getColorValue();
      QJsonObject colorObj;
      colorObj["r"] = color.redF();
      colorObj["g"] = color.greenF();
      colorObj["b"] = color.blueF();
      colorObj["a"] = color.alphaF();
      pobj["value"] = colorObj;
      break;
    }
    case ArtifactCore::PropertyType::Point2D: {
      const QPointF point = property.getValue().toPointF();
      QJsonObject pointObj;
      pointObj[QStringLiteral("x")] = point.x();
      pointObj[QStringLiteral("y")] = point.y();
      pobj[QStringLiteral("value")] = pointObj;
      break;
    }
    default:
      pobj["value"] = QJsonValue();
      break;
    }
    if (const auto editable = effect->editableProperty(property.getName())) {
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
  const QJsonObject modulation = serializeModulationRouter(effect->modulationRouter());
  if (!modulation.isEmpty()) {
    eobj[QStringLiteral("modulation")] = modulation;
  }
  return eobj;
}

SharedPtr<ArtifactAbstractEffect> deserializeEffect(const QJsonObject& eobj)
{
  SharedPtr<ArtifactAbstractEffect> effect;
  const QString effectId = eobj.value(QStringLiteral("id")).toString();
  if (effectId == QStringLiteral("surfacefx")) {
    effect = makeShared<SurfaceFXEffect>();
  } else if (effectId == QStringLiteral("chroma_key") ||
             effectId == QStringLiteral("Effect.Keying.ChromaKey")) {
    effect = makeShared<ChromaKeyEffect>();
  } else if (effectId == QStringLiteral("luma_key") ||
             effectId == QStringLiteral("Effect.Keying.LumaKey")) {
    effect = makeShared<LumaKeyEffect>();
  } else if (effectId == QStringLiteral("difference_key") ||
             effectId == QStringLiteral("Effect.Keying.DifferenceKey")) {
    effect = makeShared<DifferenceKeyEffect>();
  } else if (effectId == QStringLiteral("difference_matte") ||
             effectId == QStringLiteral("Effect.Rasterizer.DifferenceMatte")) {
    effect = makeShared<DifferenceMatteEffect>();
  } else if (effectId == QStringLiteral("ibk_keyer") ||
             effectId == QStringLiteral("Effect.Keying.IBKKeyer")) {
    effect = makeShared<IBKKeyerEffect>();
  } else if (matchesSerializedEffectTypeId(
                 effectId, QStringLiteral("effect.colorcorrection.lut"))) {
    effect = makeShared<LUTEffect>();
  } else if (matchesSerializedEffectTypeId(
                 effectId, QStringLiteral("effect.colorcorrection.colorbalance"))) {
    effect = makeShared<ColorBalanceEffect>();
  } else if (effectId == QStringLiteral("effect.colorcorrection.contour_poster")) {
    effect = makeShared<ExperimentalContourPosterEffect>();
  } else if (effectId == QStringLiteral("effect.surface.memory")) {
    effect = makeShared<SurfaceMemoryEffect>();
  } else if (matchesSerializedEffectTypeId(
                 effectId, QStringLiteral("effect.colorcorrection.tritone"))) {
    effect = makeShared<TritoneEffect>();
  } else {
    effect = makeShared<ArtifactAbstractEffect>();
  }
  effect->setEffectID(UniString::fromQString(eobj.value(QStringLiteral("id")).toString()));
  effect->setDisplayName(UniString::fromQString(
      eobj.value(QStringLiteral("displayName")).toString(effect->effectID().toQString())));
  effect->setEnabled(eobj.value(QStringLiteral("enabled")).toBool(true));
  if (eobj.contains(QStringLiteral("mix"))) {
    effect->setMix(static_cast<float>(eobj.value(QStringLiteral("mix")).toDouble(1.0)));
  }
  if (eobj.contains(QStringLiteral("allowOverscan"))) {
    effect->setAllowOverscan(eobj.value(QStringLiteral("allowOverscan")).toBool(false));
  }
  if (eobj.value(QStringLiteral("effectRegion")).isObject()) {
    const QJsonObject regionObj =
        eobj.value(QStringLiteral("effectRegion")).toObject();
    const QRectF region(regionObj.value(QStringLiteral("x")).toDouble(),
                        regionObj.value(QStringLiteral("y")).toDouble(),
                        regionObj.value(QStringLiteral("width")).toDouble(),
                        regionObj.value(QStringLiteral("height")).toDouble());
    if (region.isValid() && region.width() > 0.0 && region.height() > 0.0) {
      effect->setEffectRegion(region);
    }
  }
  if (eobj.contains(QStringLiteral("pipelineStage"))) {
    effect->setPipelineStage(static_cast<EffectPipelineStage>(
        eobj.value(QStringLiteral("pipelineStage")).toInt(
            static_cast<int>(EffectPipelineStage::Rasterizer))));
  }

  const auto propsArr = eobj.value(QStringLiteral("properties")).toArray();
  for (const auto& value : propsArr) {
    if (!value.isObject()) {
      continue;
    }
    const QJsonObject pobj = value.toObject();
    const QString name = pobj.value(QStringLiteral("name")).toString();
    if (name.trimmed().isEmpty()) {
      continue;
    }
    const auto type = static_cast<ArtifactCore::PropertyType>(
        pobj.value(QStringLiteral("type")).toInt(
            static_cast<int>(ArtifactCore::PropertyType::String)));
    QVariant propertyValue;
    if (type == ArtifactCore::PropertyType::Color &&
        pobj.value(QStringLiteral("value")).isObject()) {
      const QJsonObject colorObj = pobj.value(QStringLiteral("value")).toObject();
      QColor color;
      color.setRedF(static_cast<float>(colorObj.value(QStringLiteral("r")).toDouble(0.0)));
      color.setGreenF(static_cast<float>(colorObj.value(QStringLiteral("g")).toDouble(0.0)));
      color.setBlueF(static_cast<float>(colorObj.value(QStringLiteral("b")).toDouble(0.0)));
      color.setAlphaF(static_cast<float>(colorObj.value(QStringLiteral("a")).toDouble(1.0)));
      propertyValue = color;
    } else if (type == ArtifactCore::PropertyType::Point2D &&
               pobj.value(QStringLiteral("value")).isObject()) {
      const QJsonObject pointObj = pobj.value(QStringLiteral("value")).toObject();
      propertyValue = QPointF(pointObj.value(QStringLiteral("x")).toDouble(),
                               pointObj.value(QStringLiteral("y")).toDouble());
    } else {
      propertyValue = pobj.value(QStringLiteral("value")).toVariant();
    }
    effect->setPropertyValue(UniString::fromQString(name), propertyValue);
    if (pobj.contains(QStringLiteral("keyframes")) ||
        pobj.contains(QStringLiteral("expression")) ||
        pobj.contains(QStringLiteral("envelopes"))) {
      if (auto editable = effect->editableProperty(name)) {
        ArtifactCore::SerializedProperty serialized;
        serialized.name = name;
        serialized.type = static_cast<int>(type);
        serialized.value = pobj.value(QStringLiteral("value"));
        serialized.expression = pobj.value(QStringLiteral("expression"))
                                  .toString().trimmed().left(16384);
        serialized.keyframes = pobj.value(QStringLiteral("keyframes")).toArray();
        serialized.envelopes = pobj.value(QStringLiteral("envelopes")).toArray();
        ArtifactCore::PropertySerializationBridge::deserializeProperty(
            editable, serialized);
      }
    }
  }
  if (const auto surfaceFx = ArtifactCore::dynamicPointerCast<SurfaceFXEffect>(effect);
      surfaceFx && eobj.value(QStringLiteral("surfaceFX")).isObject()) {
    surfaceFx->setData(ArtifactCore::SurfaceFXData::fromJson(
        eobj.value(QStringLiteral("surfaceFX")).toObject()));
  }
  if (eobj.value(QStringLiteral("modulation")).isObject()) {
    restoreModulationRouter(eobj.value(QStringLiteral("modulation")).toObject(),
                            effect->modulationRouter());
  }
  return effect;
}

Artifact::ResponsiveLayoutVariant makeDefaultResponsiveLayoutVariant(const QSize& size)
 {
   Artifact::ResponsiveLayoutVariant variant;
   variant.variantId = QStringLiteral("default");
   variant.displayName = QStringLiteral("Default");
   variant.baseSize = size.isValid() ? size : QSize(1920, 1080);
   variant.aspectRatio = variant.baseSize.height() > 0
       ? static_cast<qreal>(variant.baseSize.width()) / static_cast<qreal>(variant.baseSize.height())
       : 0.0;
   variant.safeArea = QRectF(0.0, 0.0, 1.0, 1.0);
   variant.contentAnchor = QPointF(0.5, 0.5);
   variant.layoutRules.insert(QStringLiteral("scaleMode"), QStringLiteral("fit"));
   variant.layoutRules.insert(QStringLiteral("cropMode"), QStringLiteral("none"));
   variant.layoutRules.insert(QStringLiteral("guidePreset"), QStringLiteral("default"));
   variant.enabled = true;
   return variant;
 }

 Artifact::ResponsiveLayoutSet makeDefaultResponsiveLayoutSet(const QSize& size)
 {
   Artifact::ResponsiveLayoutSet layout;
   layout.activeVariantId = QStringLiteral("default");
   layout.defaultPolicy = QStringLiteral("manual");
   layout.variants.append(makeDefaultResponsiveLayoutVariant(size));
   return layout;
 }

} // anonymous namespace

void ArtifactAbstractComposition::compositionNoteChanged(const QString& note)
{
  ArtifactCore::globalEventBus().publish<CompositionNoteChangedEvent>(
      CompositionNoteChangedEvent{ id().toString(), note });
}

class ArtifactAbstractComposition::Impl {
 private:
  

 public:
  Impl(ArtifactAbstractComposition* owner);
  ~Impl();
  ArtifactAbstractComposition* owner_;
  MultiIndexLayerContainer layerMultiIndex_;
  // Watches every bound script file so edits reload without a per-frame mtime
  // poll. Owned here because the composition outlives any single layer.
  QFileSystemWatcher* scriptWatcher_ = nullptr;
  void syncScriptWatcher();
  void onScriptFileChanged(const QString& path);
  CompositionNodeStore nodeStore_;
  CompositionSettings settings_;
  CompositionContext context_;
  FramePosition position_;
  FrameRange frameRange_ = FrameRange(0, 300);
  FrameRange workAreaRange_ = FrameRange(0, 300);
  int64_t physics2DSimulationStartFrame_ = 0;
  float physics2DGravityX_ = 0.0f;
  float physics2DGravityY_ = 980.0f;
  FrameRate frameRate_;
  TimeCode startTimeCode_;
  ResponsiveLayoutSet responsiveLayout_;
  QVector<CompositionTransformField> transformFields_;
  QString activeTransformFieldId_;
  QVector<CompositionStateVariant> stateVariants_;
  QString activeStateVariantId_;
  QString stateComparisonAId_;
  QString stateComparisonBId_;
  QVector<CompositionAudioReactiveBinding> audioReactiveBindings_;
  QVector<CompositionTimelineTransition> timelineTransitions_;
  int layerStackIndex(const LayerID& id) const
  {
    if (id.isNil()) return -1;
    const auto layer = layerMultiIndex_.findById(id);
    return layer ? layerMultiIndex_.indexOf(layer) : -1;
  }
  void refreshTimelineTransitionLayerStackIndices()
  {
    for (auto& transition : timelineTransitions_) {
      transition.leftLayerStackIndex = layerStackIndex(transition.leftLayerId);
      transition.rightLayerStackIndex = layerStackIndex(transition.rightLayerId);
    }
  }
  QHash<QString, double> audioReactiveSmoothedValues_;
  QHash<QString, double> audioReactiveEnvelopeValues_;
  QHash<QString, CompositionAudioReactiveMonitor> audioReactiveMonitors_;
  struct RecordedPropertySnapshot {
    LayerID layerId;
    QString propertyPath;
    QVariant value;
    std::vector<KeyFrame> keyframes;
  };
  struct LiveControlRecordingState {
    bool active = false;
    LiveControlRecordingOptions options;
    QHash<QString, qint64> lastRecordedFrameByAddress;
    QHash<QString, double> lastRecordedValueByAddress;
    QHash<QString, RecordedPropertySnapshot> snapshotsByAddress;
  } liveControlRecording_;
  bool looping_ = false;
  float playbackSpeed_ = 1.0f;
  AudioLimiter limiter_;
  ArtifactCore::SharedPtr<AudioMixer> audioMixer_;
  Artifact::Acoustic::AcousticSystem acousticSystem_;
  std::unique_ptr<ArtifactInOutPoints> inOutPoints_;
  CompositionID id_;
  const std::uint64_t runtimePhysicsWorldId_ =
      allocateRuntimePhysicsWorldId();
  QString compositionNote_;
  int colorPipelineVersion_ =
      ArtifactAbstractComposition::CanonicalColorPipelineVersion;
  uint64_t revision_ = 1;
  FloatColor backgroundColor_ = { 0.47f, 0.47f, 0.47f, 1.0f };
  std::vector<SharedPtr<ArtifactAbstractEffect>> effects_;
  // Phase 2 reusable automation-clip patterns (composition-owned shared data).
  std::vector<ArtifactCore::AutomationClipPattern> automationClipPatterns_;
  std::uint32_t nextAutomationClipId_ = 1;
  mutable QImage thumbnailCache_;
  mutable QSize thumbnailCacheSize_;
  mutable bool thumbnailCacheValid_ = false;
  // JSON restore is also used for private render snapshots.  It must not
  // announce each restored layer as a user-visible creation.
  bool suppressLayerChangedEvents_ = false;
  struct ComponentSimulationSession {
    struct Snapshot {
      QHash<QString, LayerEvaluationState> statesByLayerId;
      QHash<QString, LayerComponentRuntimeSnapshot> runtimeByLayerId;
      std::size_t estimatedBytes = 0;
    };
    int64_t frame = std::numeric_limits<int64_t>::min();
    std::uint64_t authoringRevision = 1;
    QHash<QString, LayerEvaluationState> statesByLayerId;
    QMap<int64_t, Snapshot> snapshots;
    std::size_t snapshotBytes = 0;
    int64_t snapshotInterval = 1;
    bool valid = false;
  } componentSimulation_;
  // A cache miss replays rigid contacts from the composition start. Preserve
  // the fracture/emitter runtime produced by that replay at this target frame.
  int64_t rigidReplayTargetFrameForComponentState_ =
      std::numeric_limits<int64_t>::min();
  //PlaybackClock playbackClock_;  // 高精度再生クロック
  
  AppendLayerToCompositionResult appendLayerTop(ArtifactAbstractLayerPtr layer);
  CompositionLocalFog localFog_;
  AppendLayerToCompositionResult appendLayerBottom(ArtifactAbstractLayerPtr layer);
  void invalidateThumbnailCache();
  bool containsLayerById(const LayerID& id) const;
  void removeAllLayers();
  void recalculateFrameRange();
  void removeLayer(const LayerID& id);
  const FramePosition framePosition() const;
  void setFramePosition(const FramePosition& position, bool advanceOtherPhysics = true);
  bool replayGranularMaterialToFrame(int64_t frame);
  void goToStartFrame();
  void goToEndFrame();
  void goToFrame(int64_t frame=0);
  QList<ArtifactAbstractLayerPtr> allLayer() const;
  QVector<ArtifactAbstractLayerPtr> allLayerBackToFront() const;

   ArtifactAbstractLayerPtr frontMostLayer() const;
   ArtifactAbstractLayerPtr backMostLayer() const;
   bool hasVideo() const;
   bool hasAudio() const;
  bool hasPhysicalAudioSources() const;
   void moveLayerToIndex(const LayerID& id, int newIndex);
   void bringToFront(const LayerID& id);
   void sendToBack(const LayerID& id);
   void addEffect(SharedPtr<ArtifactAbstractEffect> effect);
   void removeEffect(const UniString& effectID);
   void clearEffects();
   bool moveEffect(const UniString& effectID, int newIndex);
   std::vector<SharedPtr<ArtifactAbstractEffect>> getEffects() const;
   SharedPtr<ArtifactAbstractEffect> getEffect(const UniString& effectID) const;
   int effectCount() const;
   bool hasEnabledRasterizerEffect() const;

    struct CollisionLayerScratch {
      ArtifactAbstractLayerPtr layer;
      bool isCollisionSource = false;
      bool hasLegacyMaterialSolver = false;
      bool hasGranularMaterialSolver = false;
      int collisionShape = 0;
      float offsetX = 0.0f;
      float offsetY = 0.0f;
      float restitution = 0.1f;
      QTransform globalTransform;
      QTransform inverseGlobalTransform;
      bool inverseGlobalTransformValid = false;
      QRectF worldCollisionBounds;
    };
    bool isPlaying_ = false;
    ArtifactArray<CollisionLayerScratch> collisionLayersScratch_;
    ArtifactCore::MpmCollider2D collisionColliderScratch_;
    ArtifactCore::NamedVector<QPointF> collisionOutlineScratch_{
        ArtifactCore::ContainerName{"Composition.MpmCollisionOutline"}};
    struct JointTopologySignature {
      int type = 0;
      LayerID target;
      QPointF ownerOffset;
      QPointF targetOffset;
      QVector2D axis;
      bool dynamicTarget = false;

      bool operator==(const JointTopologySignature& other) const
      {
        return type == other.type && target == other.target &&
               ownerOffset == other.ownerOffset &&
               targetOffset == other.targetOffset && axis == other.axis &&
               dynamicTarget == other.dynamicTarget;
      }
    };
    std::map<QString, QString> jointSignatures_;
    // Runtime comparison uses values instead of formatting a QString every
    // fixed step. jointSignatures_ remains the compact serialized sidecar.
    std::map<QString, JointTopologySignature> jointTopologySignatures_;
    // Last evaluated joint anchor points (owner layer id -> {owner, target}
    // in composition space). Refreshed by evaluateJointConstraints() and
    // used to place joint-break particle bursts at the break midpoint.
    std::map<QString, std::pair<QPointF, QPointF>> jointAnchorPoints_;
    struct PendingJointBreakSpawn {
      QString ownerLayerId;
      QPointF position;    // composition-space break midpoint
      QVector3D velocity;  // composition-space burst direction * speed
      std::uint32_t count = 0;
      std::uint32_t seed = 0;
      int64_t frame = 0;
    };
    std::vector<PendingJointBreakSpawn> pendingJointBreakSpawns_;
    // Per-frame rigid timeline cache. PhysicsSystem owns the body snapshots
    // (compositionRigidSnapshots_); this sidecar carries joint signatures,
    // broken latches and anchor points that the body snapshots do not capture.
    // Together they reproduce the saved frame pose, not Box2D warm-start state.
    struct JointSignatureSnapshot {
      QString layerId;
      QString signature;
    };
    struct BrokenJointSnapshot {
      LayerID layerId;
    };
    struct JointAnchorSnapshot {
      QString layerId;
      QPointF owner;
      QPointF target;
    };
    struct RigidFrameCacheEntry {
      int64_t frame = 0;
      ArtifactArray<JointSignatureSnapshot> jointSignatures;
      ArtifactArray<BrokenJointSnapshot> brokenJoints;
      ArtifactArray<JointAnchorSnapshot> jointAnchors;
      std::uint64_t contactEventIdentityHash = 14695981039346656037ULL;
      std::uint64_t contactEventCount = 0;
      bool rigid2DOnlyCheckpoint = false;
    };
    // Fixed-capacity heap storage avoids per-frame tree-node allocation while
    // preserving the oldest-frame eviction policy for sparse imported data.
    ArtifactArray<RigidFrameCacheEntry> rigidFrameCache_;
    std::size_t rigidFrameCacheValidCount_ = 0;
    int64_t rigidFrameCacheNewestFrame_ = 0;
    std::size_t rigidFrameCacheNewestSlot_ = 0;
    bool rigidFrameCacheHasNewest_ = false;
    std::size_t rigidFrameCacheSidecarCapacity_ = 0;
    void clearRigidFrameCache() {
      rigidCheckpointRestoredForDisplay_ = false;
      for (auto& entry : rigidFrameCache_) {
        entry.jointSignatures.resize(0);
        entry.brokenJoints.resize(0);
        entry.jointAnchors.resize(0);
        entry.rigid2DOnlyCheckpoint = false;
      }
      rigidFrameCacheValidCount_ = 0;
      rigidFrameCacheHasNewest_ = false;
    }
    void prepareRigidFrameCache(std::size_t capacity) {
      capacity = std::max<std::size_t>(1, capacity);
      if (rigidFrameCache_.size() != capacity) {
        clearRigidFrameCache();
        rigidFrameCacheSidecarCapacity_ = 0;
        if (rigidFrameCache_.capacity() < capacity) {
          rigidFrameCache_.reserve(capacity);
        }
        rigidFrameCache_.resize(capacity);
      }
      const std::size_t sidecarCapacity = static_cast<std::size_t>(
          layerMultiIndex_.all().size());
      if (sidecarCapacity > rigidFrameCacheSidecarCapacity_) {
        for (auto& entry : rigidFrameCache_) {
          entry.jointSignatures.reserve(sidecarCapacity);
          entry.brokenJoints.reserve(sidecarCapacity);
          entry.jointAnchors.reserve(sidecarCapacity);
        }
        rigidFrameCacheSidecarCapacity_ = sidecarCapacity;
      }
    }
    RigidFrameCacheEntry* findRigidFrameCacheEntry(int64_t frame) {
      if (rigidFrameCacheHasNewest_ &&
          rigidFrameCacheNewestFrame_ == frame) {
        return &rigidFrameCache_[rigidFrameCacheNewestSlot_];
      }
      for (std::size_t index = 0; index < rigidFrameCacheValidCount_; ++index) {
        auto& entry = rigidFrameCache_[index];
        if (entry.frame == frame) return &entry;
      }
      return nullptr;
    }
    const RigidFrameCacheEntry* findRigidFrameCacheEntry(
        int64_t frame) const {
      if (rigidFrameCacheHasNewest_ &&
          rigidFrameCacheNewestFrame_ == frame) {
        return &rigidFrameCache_[rigidFrameCacheNewestSlot_];
      }
      for (std::size_t index = 0; index < rigidFrameCacheValidCount_; ++index) {
        const auto& entry = rigidFrameCache_[index];
        if (entry.frame == frame) return &entry;
      }
      return nullptr;
    }
    std::size_t siftUpRigidFrameCache(std::size_t index) {
      while (index > 0) {
        const std::size_t parent = (index - 1) / 2;
        if (rigidFrameCache_[parent].frame <= rigidFrameCache_[index].frame) {
          break;
        }
        std::swap(rigidFrameCache_[parent], rigidFrameCache_[index]);
        if (rigidFrameCacheHasNewest_) {
          if (rigidFrameCache_[parent].frame == rigidFrameCacheNewestFrame_) {
            rigidFrameCacheNewestSlot_ = parent;
          } else if (rigidFrameCache_[index].frame ==
                     rigidFrameCacheNewestFrame_) {
            rigidFrameCacheNewestSlot_ = index;
          }
        }
        index = parent;
      }
      return index;
    }
    std::size_t siftDownRigidFrameCache(std::size_t index) {
      while (index < rigidFrameCacheValidCount_ / 2) {
        const std::size_t left = index * 2 + 1;
        const std::size_t right = left + 1;
        const std::size_t child =
            right < rigidFrameCacheValidCount_ &&
                    rigidFrameCache_[right].frame <
                        rigidFrameCache_[left].frame
                ? right
                : left;
        if (rigidFrameCache_[index].frame <=
            rigidFrameCache_[child].frame) {
          break;
        }
        std::swap(rigidFrameCache_[index], rigidFrameCache_[child]);
        if (rigidFrameCacheHasNewest_) {
          if (rigidFrameCache_[index].frame == rigidFrameCacheNewestFrame_) {
            rigidFrameCacheNewestSlot_ = index;
          } else if (rigidFrameCache_[child].frame ==
                     rigidFrameCacheNewestFrame_) {
            rigidFrameCacheNewestSlot_ = child;
          }
        }
        index = child;
      }
      return index;
    }
    template <typename FillEntry>
    void storeRigidFrameCacheEntry(int64_t frame, FillEntry&& fillEntry) {
      if (rigidFrameCache_.isEmpty()) return;
      if (rigidFrameCacheHasNewest_ &&
          frame == rigidFrameCacheNewestFrame_) {
        auto& existing = rigidFrameCache_[rigidFrameCacheNewestSlot_];
        fillEntry(existing);
        return;
      }
      const bool isNewNewest = !rigidFrameCacheHasNewest_ ||
          frame > rigidFrameCacheNewestFrame_;
      if (!isNewNewest) {
        if (auto* existing = findRigidFrameCacheEntry(frame)) {
          fillEntry(*existing);
          return;
        }
      }
      if (rigidFrameCacheValidCount_ < rigidFrameCache_.size()) {
        const std::size_t slot = rigidFrameCacheValidCount_++;
        fillEntry(rigidFrameCache_[slot]);
        rigidFrameCache_[slot].frame = frame;
        const std::size_t finalSlot = siftUpRigidFrameCache(slot);
        if (isNewNewest) {
          rigidFrameCacheNewestFrame_ = rigidFrameCache_[finalSlot].frame;
          rigidFrameCacheNewestSlot_ = finalSlot;
          rigidFrameCacheHasNewest_ = true;
        }
        return;
      }
      if (frame <= rigidFrameCache_[0].frame) return;
      fillEntry(rigidFrameCache_[0]);
      rigidFrameCache_[0].frame = frame;
      const std::size_t finalSlot = siftDownRigidFrameCache(0);
      if (isNewNewest) {
        rigidFrameCacheNewestFrame_ = rigidFrameCache_[finalSlot].frame;
        rigidFrameCacheNewestSlot_ = finalSlot;
        rigidFrameCacheHasNewest_ = true;
      }
    }
    std::uint64_t rigidFrameCacheRevision_ = 1;
    std::uint64_t contactEventIdentityHash_ = 14695981039346656037ULL;
    std::uint64_t contactEventCount_ = 0;
    bool rigidCheckpointRestoredForDisplay_ = false;

    // Asset usage tracking
    QVector<ArtifactCore::AssetID> getUsedAssets() const;
  void evaluateLayerCollisionPairs();
  void evaluateJointConstraints();
  void applyRigidBodyKeyframedImpulses();
  void applyRigidBodyWindForces();
  void evaluateRigidBodyContacts();
  void evaluateJointBreaks();
  void captureRigidFrameCache(int64_t frame,
                              bool rigidSnapshotAlreadyCaptured);
  bool restoreRigidFrameCache(int64_t frame, bool rigid2DOnly = false);
  void advanceRigidBody3DFrame(float deltaSeconds);
  void syncRigidBody3DTransforms();
  void resetRigidBody2DSimulation();
  void resetRigidBodySimulation();
  void evaluateLayerComponentSimulation(const FramePosition& frame,
                                        bool interactive);
  void resetLayerComponentSimulation();
  };

ArtifactAbstractComposition::Impl::Impl(ArtifactAbstractComposition* owner)
      : owner_(owner), position_(0)
  {
   inOutPoints_ = std::make_unique<ArtifactInOutPoints>(owner);
   // Registers the composition-facing callbacks that layer scripts call
   // (getLayer / getProperty / setProperty / getTime / getLayerCount).
   installCompositionScriptApi(owner);
   if (owner) {
     scriptWatcher_ = new QFileSystemWatcher(owner);
     QObject::connect(scriptWatcher_, &QFileSystemWatcher::fileChanged,
                      owner, [this](const QString& path) {
                        onScriptFileChanged(path);
                      });
   }
  }

 void ArtifactAbstractComposition::Impl::syncScriptWatcher()
 {
   if (!scriptWatcher_) {
     return;
   }
   // Drop every previous path; the set is rebuilt from the current bindings so
   // renamed or removed scripts stop raising notifications.
   const QStringList watched = scriptWatcher_->files();
   if (!watched.isEmpty()) {
     scriptWatcher_->removePaths(watched);
   }
   QStringList desired;
   for (const auto& layer : layerMultiIndex_) {
     if (!layer || !layer->hasScriptBinding()) {
       continue;
     }
     const QString path = resolveScriptLayerScriptPath(layer->scriptBinding());
     if (path.isEmpty()) {
       continue;
     }
     const QFileInfo info(path);
     if (!info.exists()) {
       continue;  // a missing file cannot be watched yet
     }
     desired.push_back(info.absoluteFilePath());
   }
   if (!desired.isEmpty()) {
     scriptWatcher_->addPaths(desired);
   }
 }

 void ArtifactAbstractComposition::Impl::onScriptFileChanged(
     const QString& path)
 {
   const QFileInfo info(path);
   const QString absolute = info.absoluteFilePath();
   for (const auto& layer : layerMultiIndex_) {
     if (!layer || !layer->hasScriptBinding()) {
       continue;
     }
     if (resolveScriptLayerScriptPath(layer->scriptBinding()) != absolute) {
       continue;
     }
     if (!layer->reloadScriptFromDisk()) {
       qWarning().noquote()
           << "[LayerScript] reload failed"
           << absolute.toStdString().c_str()
           << layer->scriptLastError().c_str();
     }
   }
   // Editors commonly replace files rather than write in place, which drops
   // the watch. Re-add the path so the next save is still observed.
   if (!info.exists() && scriptWatcher_ &&
       !scriptWatcher_->files().contains(absolute)) {
     scriptWatcher_->addPath(absolute);
   }
   syncScriptWatcher();
 }

 ArtifactAbstractComposition::Impl::~Impl()
 {

 }

// ---- Reusable automation-clip patterns (Phase 2, cold path only) ----

std::vector<ArtifactCore::AutomationClipPattern>
ArtifactAbstractComposition::automationClipPatterns() const {
  if (!impl_) {
    return {};
  }
  return impl_->automationClipPatterns_;
}

const ArtifactCore::AutomationClipPattern*
ArtifactAbstractComposition::findAutomationClipPattern(
    std::uint32_t patternId) const {
  if (!impl_ || patternId == 0) {
    return nullptr;
  }
  for (const auto& pattern : impl_->automationClipPatterns_) {
    if (pattern.id == patternId) {
      return &pattern;
    }
  }
  return nullptr;
}

std::uint32_t ArtifactAbstractComposition::addAutomationClipPattern(
    ArtifactCore::AutomationClipPattern pattern) {
  if (!impl_ || !ArtifactCore::sanitizeAutomationClipPattern(pattern)) {
    return 0;
  }
  if (pattern.id == 0) {
    std::uint32_t candidate = impl_->nextAutomationClipId_ == 0
        ? 1u : impl_->nextAutomationClipId_;
    const std::uint32_t first = candidate;
    auto idTaken = [&](std::uint32_t id) {
      for (const auto& existing : impl_->automationClipPatterns_) {
        if (existing.id == id) {
          return true;
        }
      }
      return false;
    };
    while (idTaken(candidate)) {
      ++candidate;
      if (candidate == 0) {
        candidate = 1;
      }
      if (candidate == first) {
        return 0;
      }
    }
    pattern.id = candidate;
    impl_->nextAutomationClipId_ = candidate + 1u;
    if (impl_->nextAutomationClipId_ == 0) {
      impl_->nextAutomationClipId_ = 1u;
    }
  } else {
    for (const auto& existing : impl_->automationClipPatterns_) {
      if (existing.id == pattern.id) {
        return 0;  // stable ids are unique; restore path replaces wholesale
      }
    }
    if (pattern.id >= impl_->nextAutomationClipId_) {
      impl_->nextAutomationClipId_ = pattern.id + 1u;
      if (impl_->nextAutomationClipId_ == 0) {
        impl_->nextAutomationClipId_ = 1u;
      }
    }
  }
  const std::uint32_t assigned = pattern.id;
  impl_->automationClipPatterns_.push_back(std::move(pattern));
  changed();
  return assigned;
}

bool ArtifactAbstractComposition::removeAutomationClipPattern(
    std::uint32_t patternId) {
  if (!impl_ || patternId == 0) {
    return false;
  }
  auto& patterns = impl_->automationClipPatterns_;
  const auto it = std::find_if(patterns.begin(), patterns.end(),
      [patternId](const ArtifactCore::AutomationClipPattern& pattern) {
        return pattern.id == patternId;
      });
  if (it == patterns.end()) {
    return false;
  }
  patterns.erase(it);
  // Purge dangling layer placements so playback never references a removed id.
  for (const auto& layer : impl_->layerMultiIndex_.all()) {
    if (!layer) {
      continue;
    }
    auto instances = layer->automationClipInstances();
    const std::size_t before = instances.size();
    std::erase_if(instances, [patternId](
        const ArtifactCore::AutomationClipInstance& instance) {
      return instance.patternId == patternId;
    });
    if (instances.size() != before) {
      layer->setAutomationClipInstances(instances);
    }
  }
  changed();
  return true;
}

std::uint32_t ArtifactAbstractComposition::createAutomationClipFromLayerKeys(
    const ArtifactCore::LayerID& layerId, const QString& targetPath,
    double startSeconds, double endSeconds, const QString& name) {
  if (!impl_ || layerId.isNil() || targetPath.trimmed().isEmpty() ||
      !std::isfinite(startSeconds) || !std::isfinite(endSeconds) ||
      endSeconds <= startSeconds) {
    return 0;
  }
  const std::string normalizedTarget = targetPath.trimmed().toStdString();
  if (!ArtifactCore::isAutomationClipEvaluatedPath(normalizedTarget)) {
    return 0;  // Phase 2 evaluates Transform/Opacity float channels only
  }
  const auto layer = layerById(layerId);
  if (!layer) {
    return 0;
  }
  const auto property = layer->getProperty(targetPath.trimmed());
  if (!property) {
    return 0;
  }
  ArtifactCore::AutomationClipPattern pattern;
  pattern.name = name.trimmed().toStdString();
  for (const auto& key : property->getKeyFrames()) {
    const double keySeconds = key.time.toDouble();
    if (!std::isfinite(keySeconds) || keySeconds < startSeconds ||
        keySeconds > endSeconds) {
      continue;
    }
    bool valueOk = false;
    const double keyValue = key.value.toDouble(&valueOk);
    if (!valueOk || !std::isfinite(keyValue)) {
      continue;  // Phase 2 is float-channel only; Color remap is deferred
    }
    ArtifactCore::AutomationClipPoint point;
    point.time = keySeconds - startSeconds;
    point.value = static_cast<float>(keyValue);
    point.interpolation = key.interpolation;
    point.cp1_x = key.cp1_x;
    point.cp1_y = key.cp1_y;
    point.cp2_x = key.cp2_x;
    point.cp2_y = key.cp2_y;
    pattern.points.push_back(point);
  }
  const std::uint32_t assigned = addAutomationClipPattern(std::move(pattern));
  if (assigned == 0) {
    return 0;
  }
  // Non-destructive: source keys stay. The new instance overrides by weight.
  ArtifactCore::AutomationClipInstance instance;
  instance.patternId = assigned;
  instance.targetPath = normalizedTarget;
  instance.offsetSeconds = startSeconds;
  auto instances = layer->automationClipInstances();
  instances.push_back(std::move(instance));
  layer->setAutomationClipInstances(instances);
  return assigned;
}

bool ArtifactAbstractComposition::setLayerAutomationClipInstances(
    const ArtifactCore::LayerID& layerId,
    const std::vector<ArtifactCore::AutomationClipInstance>& instances) {
  if (!impl_ || layerId.isNil()) {
    return false;
  }
  const auto layer = layerById(layerId);
  if (!layer) {
    return false;
  }
  if (ArtifactCore::automationClipInstancesEqual(
          layer->automationClipInstances(), instances)) {
    return true;
  }
  layer->setAutomationClipInstances(instances);
  changed();
  return true;
}


void ArtifactAbstractComposition::changed()
{
  if (impl_) {
    ++impl_->revision_;
    if (impl_->revision_ == 0) {
      impl_->revision_ = 1;
    }
  }
  // Deserialized render snapshots are built on a worker thread. They must not
  // synchronously notify the application's global event bus: GUI subscribers
  // may rebuild QAction/QWidget state from that event. The snapshot loader
  // already suppresses layer notifications and the owning project publishes
  // its authoritative change on the UI thread.
  if (impl_ && !impl_->suppressLayerChangedEvents_) {
    ArtifactCore::globalEventBus().publish<CompositionChangedEvent>(
        CompositionChangedEvent{ id().toString(), revision() });
  }
}

void ArtifactAbstractComposition::noteLayerChanged()
{
  if (!impl_) return;
  ++impl_->revision_;
  if (impl_->revision_ == 0) {
    impl_->revision_ = 1;
  }
}

void ArtifactAbstractComposition::Impl::invalidateThumbnailCache()
{
  thumbnailCacheValid_ = false;
  thumbnailCache_.fill(Qt::transparent);
  thumbnailCacheSize_ = QSize();
}

 AppendLayerToCompositionResult ArtifactAbstractComposition::Impl::appendLayerTop(ArtifactAbstractLayerPtr layer)
 {
  AppendLayerToCompositionResult result;

  if (!layer) {
   result.success = false;
   result.error = AppendLayerToCompositionError::LayerNotFound;
   result.message = QString("Layer not found");
   return result;
  }

  auto id = layer->id();

  const bool alreadyAttached = layer->compositionObject() == owner_;
  layer->setComposition(owner_);
  if (!alreadyAttached && !layer->isCompositionAttachmentReady()) {
    layer->setComposition(static_cast<QObject*>(nullptr));
    result.success = false;
    result.error = AppendLayerToCompositionError::LayerInitializationFailed;
    result.message = QString("Layer initialization failed");
    return result;
  }
  
  // Newly created layers often have a default duration. 
  // If it's a solid/plane layer and hasn't been configured yet, match composition duration.
  const int64_t currentOut = layer->outPoint().framePosition();
  const int64_t currentIn = layer->inPoint().framePosition();
  const int64_t currentStart = layer->startTime().framePosition();
  const int64_t compEnd = frameRange_.end();
  
  if (currentOut == 300 && currentIn == 0 && currentStart == 0 && compEnd > 0) {
    layer->setOutPoint(FramePosition(compEnd));
  }
  
  layerMultiIndex_.add(layer,id,layer->type_index());
  if (!suppressLayerChangedEvents_) {
    refreshTimelineTransitionLayerStackIndices();
  }
  CompositionNode node;
  node.id = id.toString();
  node.order = layerMultiIndex_.indexOf(layer);
  node.kind = layer->isGroupLayer() ? CompositionNodeKind::GroupContainer
                                   : CompositionNodeKind::Layer;
  if (layer->isGroupLayer()) {
    node.properties[QStringLiteral("outputMode")] = 0;
    node.properties[QStringLiteral("activeChildId")] = QString{};
    node.properties[QStringLiteral("enabled")] = layer->isVisible();
    node.properties[QStringLiteral("opacity")] = static_cast<double>(layer->opacity());
    node.properties[QStringLiteral("blendMode")] = QStringLiteral("normal");
  }
  nodeStore_.addNode(node);
  const auto parentId = layer->parentLayerId().toString();
  if (!parentId.trimmed().isEmpty()) nodeStore_.setParent(node.id, parentId);
  invalidateThumbnailCache();
  recalculateFrameRange();
  owner_->changed();

  result.success = true;
  result.error = AppendLayerToCompositionError::None;
  result.message = QString("Layer added successfully");

  if (!suppressLayerChangedEvents_) {
    ArtifactCore::globalEventBus().publish(LayerChangedEvent{
        owner_->id().toString(), id.toString(),
        LayerChangedEvent::ChangeType::Created});
  }
  return result;
  }

  void ArtifactAbstractComposition::Impl::recalculateFrameRange()
  {
   int64_t maxOut = 0;
   for (const auto& layer : layerMultiIndex_) {
    if (layer) {
     maxOut = std::max(maxOut, layer->outPoint().framePosition());
    }
   }
   if (maxOut > 0) {
    frameRange_ = FrameRange(0, maxOut);
   }
  }

  void ArtifactAbstractComposition::Impl::removeAllLayers()
 {
   for (auto& layer : layerMultiIndex_) {
   if (layer) {
    layer->disableRigidBodyPhysics();
    layer->setComposition(static_cast<ArtifactAbstractComposition *>(nullptr));
   }
  }
   layerMultiIndex_.clear();
   refreshTimelineTransitionLayerStackIndices();
   collisionLayersScratch_.removeAll();
   nodeStore_ = CompositionNodeStore{};
   invalidateThumbnailCache();
   owner_->changed();
   ArtifactCore::globalEventBus().publish(LayerChangedEvent{
       owner_->id().toString(), QString{},
       LayerChangedEvent::ChangeType::Removed});
 }

void ArtifactAbstractComposition::Impl::removeLayer(const LayerID& id)
{
   auto removedLayer = layerMultiIndex_.findById(id);
   if (removedLayer && removedLayer->hasRigidBody3DPhysics()) {
     removedLayer->disableRigidBody3DPhysics();
   }
   // Safe Detachment: Clear parent link of any layer that refers to this ID
    for (auto& layer : layerMultiIndex_) {
       if (layer->parentLayerId() == id) {
           layer->clearParent();
       }

       if (layer->id() == id) {
           continue;
       }
       auto matteRefs = layer->matteReferences();
       const auto oldMatteCount = matteRefs.size();
       matteRefs.erase(
           std::remove_if(matteRefs.begin(), matteRefs.end(),
                          [&id](const LayerMatteReference& ref) {
                              return ref.sourceLayerId == id;
                          }),
           matteRefs.end());
       if (matteRefs.size() != oldMatteCount) {
           layer->setMatteReferences(matteRefs);
           layer->changed();
       }
   }
    layerMultiIndex_.removeById(id);
    refreshTimelineTransitionLayerStackIndices();
    collisionLayersScratch_.removeAll();
    nodeStore_.removeNode(id.toString());
    if (removedLayer) {
     removedLayer->disableRigidBodyPhysics();
     removedLayer->setComposition(static_cast<ArtifactAbstractComposition *>(nullptr));
     invalidateThumbnailCache();
     recalculateFrameRange();
     owner_->changed();
     ArtifactCore::globalEventBus().publish(LayerChangedEvent{
         owner_->id().toString(), id.toString(),
         LayerChangedEvent::ChangeType::Removed});
    }
}

 bool ArtifactAbstractComposition::Impl::containsLayerById(const LayerID& id) const
 {
  return layerMultiIndex_.containsId(id);
 }

 void ArtifactAbstractComposition::Impl::goToStartFrame()
 {
  goToFrame(frameRange_.start());
 }

 void ArtifactAbstractComposition::Impl::goToEndFrame()
 {
  goToFrame(frameRange_.end());
 }

 void ArtifactAbstractComposition::Impl::setFramePosition(
     const FramePosition& position, bool advanceOtherPhysics)
 {
    if (position_ == position) {
        return;
    }
    rigidReplayTargetFrameForComponentState_ =
        std::numeric_limits<int64_t>::min();
    const int64_t previousFrame = position_.framePosition();
    const int64_t nextFrame = position.framePosition();
    const bool discontinuousComponentSeek = componentSimulation_.valid &&
        nextFrame != componentSimulation_.frame &&
        nextFrame != componentSimulation_.frame + 1;
    bool hasComponentRuntimeLayers = false;
    if (discontinuousComponentSeek) {
        for (const auto& layer : layerMultiIndex_.all()) {
            if (layer &&
                (layerBooleanProperty(
                     layer, QStringLiteral("fracture.enabled"), false) ||
                 layerBooleanProperty(
                     layer, QStringLiteral("component.particleEmitter.enabled"),
                     false))) {
                hasComponentRuntimeLayers = true;
                break;
            }
        }
    }
    // Playback updates only need the composition's current frame state.
    // Layer propagation is handled by goToFrame() for explicit timeline edits/seeks.
    position_ = position;
    auto& physics = ArtifactCore::PhysicsSystem::instance();
    const int64_t advancedFrames = nextFrame - previousFrame;
    if (advancedFrames > 0 && rigidCheckpointRestoredForDisplay_) {
        // Display checkpoints omit Box2D's contact and joint warm-start
        // state. Replay before advancing the live solver from such a pose.
        rigidCheckpointRestoredForDisplay_ = false;
        const int64_t replayStart = frameRange_.start();
        if (nextFrame < replayStart) {
            resetRigidBodySimulation();
            evaluateLayerCollisionPairs();
            evaluateJointConstraints();
            return;
        }
        position_ = FramePosition(replayStart);
        for (auto& layer : layerMultiIndex_) {
            if (layer) layer->goToFrame(replayStart);
        }
        resetRigidBodySimulation();
        for (int64_t replayFrame = replayStart; replayFrame < nextFrame;) {
            ++replayFrame;
            setFramePosition(FramePosition(replayFrame), advanceOtherPhysics);
            for (auto& layer : layerMultiIndex_) {
                if (layer) layer->goToFrame(replayFrame);
            }
        }
        position_ = position;
        evaluateLayerCollisionPairs();
        evaluateJointConstraints();
        return;
    }
    if (advancedFrames <= 0) {
        // Soft bodies retain their existing snapshot policy. Shared rigid
        // bodies restart from authored values on rewind.
        const bool restoredSoftBodies = physics.restoreSoftBodySnapshots(nextFrame);
        if (advanceOtherPhysics) {
            const bool replaySucceeded =
                replayGranularMaterialToFrame(nextFrame);
            if (!replaySucceeded && physics.hasGranularMaterialSolvers(
                                        runtimePhysicsWorldId_)) {
                physics.restoreSoftBodySnapshots(previousFrame);
                position_ = FramePosition(previousFrame);
                evaluateLayerCollisionPairs();
                evaluateJointConstraints();
                return;
            }
        }
        // A rewind has no forward clock to rejoin, so a soft body that missed
        // its snapshot must go back to its built shape instead of carrying the
        // last solution into the new timeline position.
        bool mustReplayHair = false;
        if (!restoredSoftBodies) {
            physics.resetSoftBodiesToRestState();
            for (const auto& layer : layerMultiIndex_) {
                if (layer) {
                    const auto solver = physics.getSoftBody(layer->id());
                    if (solver && solver->hairPointsPerStrand() > 0) {
                        mustReplayHair = true;
                        break;
                    }
                }
            }
        }
        // Rewind to a cached frame when possible. An uncached rewind starts
        // from the authored pose at the composition start and replays every
        // intervening frame so the result does not depend on the seek path.
        const bool hasComponentRuntimeSnapshot =
            componentSimulation_.valid &&
            componentSimulation_.authoringRevision == owner_->revision() &&
            (componentSimulation_.frame == nextFrame ||
             componentSimulation_.snapshots.contains(nextFrame));
        const bool mustReplayComponentRuntime =
            hasComponentRuntimeLayers && !hasComponentRuntimeSnapshot;
        if (mustReplayComponentRuntime || mustReplayHair ||
            !restoreRigidFrameCache(nextFrame)) {
            const int64_t replayStart = frameRange_.start();
            if (nextFrame < replayStart) {
                resetRigidBodySimulation();
            } else {
                if (hasComponentRuntimeLayers) {
                    for (const auto& layer : layerMultiIndex_.all()) {
                        if (layer &&
                            (layerBooleanProperty(
                                 layer, QStringLiteral("fracture.enabled"), false) ||
                             layerBooleanProperty(
                                 layer,
                                 QStringLiteral("component.particleEmitter.enabled"),
                                 false))) {
                            layer->resetFractureState();
                        }
                    }
                }
                position_ = FramePosition(replayStart);
                for (auto& layer : layerMultiIndex_) {
                    if (layer) layer->goToFrame(replayStart);
                }
                resetRigidBodySimulation();
                int64_t replayFrame = replayStart;
                while (replayFrame < nextFrame) {
                    ++replayFrame;
                    setFramePosition(FramePosition(replayFrame), false);
                    for (auto& layer : layerMultiIndex_) {
                        if (layer) layer->goToFrame(replayFrame);
                    }
                }
                if (hasComponentRuntimeLayers) {
                    rigidReplayTargetFrameForComponentState_ = nextFrame;
                }
            }
        }
        evaluateLayerCollisionPairs();
        evaluateJointConstraints();
        return;
    }

    const double fps = std::max<double>(1.0, frameRate_.framerate());
    // Preserve every composition-frame physics step when seeking forward.
    // Dropping the middle steps makes the result depend on how the playhead
    // reached this frame (continuous playback versus a larger forward seek).
    const int64_t stepCount = advancedFrames;
    const float fixedDeltaSeconds = static_cast<float>(1.0 / fps);
    if (advanceOtherPhysics) {
        if (physics.granularMaterialReplayRequired(runtimePhysicsWorldId_) &&
            !replayGranularMaterialToFrame(previousFrame)) {
            position_ = FramePosition(previousFrame);
            evaluateLayerCollisionPairs();
            evaluateJointConstraints();
            return;
        }
        physics.captureSoftBodySnapshots(previousFrame,
                                         runtimePhysicsWorldId_);
    }
    // The simulation begins from the authored/current pose at previousFrame.
    // Record that boundary before the first integration so a contiguous bake
    // can include its first frame as well as the post-step frames below.
    captureRigidFrameCache(previousFrame, false);
    for (int64_t step = 0; step < stepCount; ++step) {
        position_ = FramePosition(previousFrame + step);
        evaluateLayerCollisionPairs();
        evaluateJointConstraints();
        if (position_.framePosition() == physics2DSimulationStartFrame_) {
            captureRigidFrameCache(physics2DSimulationStartFrame_, false);
        }
        applyRigidBodyKeyframedImpulses();
        applyRigidBodyWindForces();
        physics.updateCompositionRigidWorld(id_, fixedDeltaSeconds);
        advanceRigidBody3DFrame(fixedDeltaSeconds);
        evaluateRigidBodyContacts();
        acousticSystem_.Update(fixedDeltaSeconds);
        evaluateJointBreaks();
        position_ = FramePosition(previousFrame + step + 1);
        for (const auto& layer : layerMultiIndex_.all()) {
          if (layer && layer->fractureSourceHidden()) {
            layer->syncFractureRigidBodySimulation(
                position_.framePosition());
          }
        }
        // Bake this step's rigid state (bodies + joint sidecar) so a later
        // seek to this frame can restore it instead of restarting the
        // simulation. On the advanceOtherPhysics path the all-solver
        // capture at the end of the step already records the bodies.
        captureRigidFrameCache(previousFrame + step + 1, advanceOtherPhysics);
        // goToFrame restores the other solver families without integrating
        // them, so soft bodies need their own narrow step here.  They are the
        // only per-layer solver on that path, and leaving them frozen makes
        // an enabled Soft Body Grid look like a static, rigid rectangle.
        // The solver is in layer-local space. Subtract the sampled world-space
        // root acceleration in that space so unpinned points lag the roots.
        const auto frame = previousFrame + step;
        for (const auto& layer : layerMultiIndex_) {
            if (!layer) {
                continue;
            }
            const auto solver = physics.getSoftBody(layer->id());
            if (!solver || solver->hairPointsPerStrand() == 0) {
                continue;
            }
            const QTransform current =
                layer->getGlobalTransform4x4At(RationalTime(frame, fps)).toTransform();
            const QTransform next =
                layer->getGlobalTransform4x4At(RationalTime(frame + 1, fps)).toTransform();
            const auto& rootPoint = solver->getPoints().front();
            const QPointF root(rootPoint.x, rootPoint.y);
            const QPointF currentRoot = current.map(root);
            const QPointF nextRoot = next.map(root);
            const QPointF previousRoot = frame > frameRange_.start()
                ? layer->getGlobalTransform4x4At(RationalTime(frame - 1, fps))
                      .toTransform().map(root)
                : 2.0 * currentRoot - nextRoot;
            bool invertible = false;
            const QTransform worldToLocal = current.inverted(&invertible);
            const QPointF localDisplacement = invertible
                ? worldToLocal.map(nextRoot + previousRoot - currentRoot)
                      - worldToLocal.map(currentRoot)
                : QPointF{};
            const float inverseStepSquared = 1.0f / (fixedDeltaSeconds * fixedDeltaSeconds);
            solver->setHairBaseAcceleration(
                static_cast<float>(localDisplacement.x()) * inverseStepSquared,
                static_cast<float>(localDisplacement.y()) * inverseStepSquared);
        }
        if (!advanceOtherPhysics) {
            physics.advanceSoftBodyFrame(fixedDeltaSeconds);
            if (step + 1 < stepCount) {
                for (auto& layer : layerMultiIndex_) {
                    if (layer) layer->goToFrame(previousFrame + step + 1);
                }
            }
            continue;
        }
        physics.advancePhysicsFrame(fixedDeltaSeconds, 0.0f, 9.8f, false,
                                    runtimePhysicsWorldId_);
        for (const auto& event : physics.takeMaterialFractureEvents()) {
            const auto layer = layerMultiIndex_.findById(event.layerId);
            if (!layer || event.fracturedParticleCount <= 0) {
                continue;
            }
            const float ratio = static_cast<float>(event.fracturedParticleCount) /
                                static_cast<float>(std::max(1, event.totalParticleCount));
            FractureImpact impact;
            impact.impulse = std::max(0.1f, ratio * 8.0f);
            impact.stress = static_cast<float>(event.fracturedParticleCount);
            impact.speed = ratio * 120.0f;
            impact.area = std::max(1.0f, ratio * 100.0f);

            const std::uint32_t acousticLayerId =
                static_cast<std::uint32_t>(ArtifactCore::qHash(event.layerId));
            const QRectF impactBounds = compositionCollisionBounds(layer);
            constexpr float kPixelsPerMeter = 100.0f;
            const QPointF impactPosition = impactBounds.center();
            acousticSystem_.UpdateLayerSpatial(
                acousticLayerId,
                {static_cast<float>(impactPosition.x() / kPixelsPerMeter),
                 static_cast<float>(impactPosition.y() / kPixelsPerMeter), 0.0f},
                {});
            const char* acousticMaterial = "Steel";
            if (layerBooleanProperty(layer, QStringLiteral("physics.material.enabled"), false)) {
                switch (layerIntProperty(layer, QStringLiteral("physics.material.preset"), 0)) {
                    case 0: acousticMaterial = "Flesh"; break;
                    case 1: acousticMaterial = "Foam"; break;
                    case 2: acousticMaterial = "Rubber"; break;
                    case 3: acousticMaterial = "Wood"; break;
                    default: break;
                }
            }
            acousticSystem_.OnCollision(acousticLayerId, acousticMaterial,
                                        impact.impulse,
                                        impactPosition.x() / kPixelsPerMeter);
            layer->applyFractureImpact(impact);
        }
        physics.captureSoftBodySnapshots(previousFrame + step + 1,
                                         runtimePhysicsWorldId_);
        physics.captureGranularMaterialSnapshots(
            previousFrame + step + 1, runtimePhysicsWorldId_);
        if (step + 1 < stepCount) {
            for (auto& layer : layerMultiIndex_) {
                if (layer) layer->goToFrame(previousFrame + step + 1);
            }
        }
    }
    position_ = position;
    if (discontinuousComponentSeek && hasComponentRuntimeLayers &&
        !componentSimulation_.snapshots.contains(nextFrame)) {
        rigidReplayTargetFrameForComponentState_ = nextFrame;
    }
 }

bool ArtifactAbstractComposition::Impl::replayGranularMaterialToFrame(
    int64_t frame)
{
    auto& physics = ArtifactCore::PhysicsSystem::instance();
    if (!physics.hasGranularMaterialSolvers(runtimePhysicsWorldId_)) {
        position_ = FramePosition(frame);
        return true;
    }
    int64_t restoredFrame = 0;
    if (!physics.restoreGranularMaterialSnapshots(
            frame, runtimePhysicsWorldId_, &restoredFrame)) {
        if (!physics.resetGranularMaterialToBaseline(runtimePhysicsWorldId_)) {
            qWarning() << "[Composition][MPM] Failed to reset granular solver"
                       << "world" << runtimePhysicsWorldId_
                       << "while replaying frame" << frame;
            return false;
        }
        restoredFrame = 0;
    }
    const double fps = std::max<double>(1.0, frameRate_.framerate());
    const float frameDeltaSeconds = static_cast<float>(1.0 / fps);
    if (restoredFrame == 0) {
        physics.captureGranularMaterialSnapshots(0, runtimePhysicsWorldId_);
    }
    for (int64_t currentFrame = restoredFrame; currentFrame < frame; ++currentFrame) {
        position_ = FramePosition(currentFrame);
        for (auto& layer : layerMultiIndex_) {
            if (layer) layer->goToFrame(currentFrame);
        }
        evaluateLayerCollisionPairs();
        physics.advanceGranularMaterialSolvers(frameDeltaSeconds,
                                               runtimePhysicsWorldId_);
        physics.captureGranularMaterialSnapshots(currentFrame + 1,
                                                  runtimePhysicsWorldId_);
    }
    position_ = FramePosition(frame);
    for (auto& layer : layerMultiIndex_) {
        if (layer) layer->goToFrame(frame);
    }
    evaluateLayerCollisionPairs();
    // A restored checkpoint already contains this frame's particle state,
    // but layer-evaluated gravity and collider proxies are frame inputs for
    // the next incremental step. Keep them synchronized at the replay target.
    physics.completeGranularMaterialReplay(runtimePhysicsWorldId_);
    return true;
}

 const FramePosition ArtifactAbstractComposition::Impl::framePosition() const
 {
  return position_;
 }

  void ArtifactAbstractComposition::Impl::goToFrame(int64_t frame/*=0*/)
  {
    // Playback also enters through goToFrame. Share the same clock so it
    // cannot reset every tick or step twice after setFramePosition.
    const int64_t previousFrame = framePosition().framePosition();
    setFramePosition(FramePosition(frame), false);
    for (auto& layer : layerMultiIndex_) {
        if (layer) layer->goToFrame(frame);
    }
    // Explicit frame evaluation writes keyed transforms after setFramePosition
    // may have restored a cached rigid state. Reapply the authoritative 3D
    // body state so a cached seek is visible on the target frame itself.
    syncRigidBody3DTransforms();
    auto& physics = ArtifactCore::PhysicsSystem::instance();
    physics.restoreSoftBodySnapshots(frame);
    const bool granularReplaySucceeded = replayGranularMaterialToFrame(frame);
    if (!granularReplaySucceeded &&
        physics.hasGranularMaterialSolvers(runtimePhysicsWorldId_)) {
        position_ = FramePosition(previousFrame);
        for (auto& layer : layerMultiIndex_) {
            if (layer) layer->goToFrame(previousFrame);
        }
        physics.restoreSoftBodySnapshots(previousFrame);
        resetRigidBodySimulation();
        evaluateLayerCollisionPairs();
        evaluateJointConstraints();
        return;
    }
    evaluateLayerCollisionPairs();
    evaluateJointConstraints();
  }

void ArtifactAbstractComposition::Impl::evaluateLayerCollisionPairs()
{
  auto& collisionLayers = collisionLayersScratch_;
  collisionLayers.removeAll();
  collisionLayers.reserve(
      static_cast<std::size_t>(layerMultiIndex_.all().size()));
  auto& physics = ArtifactCore::PhysicsSystem::instance();

  for (const auto& layer : layerMultiIndex_) {
    if (!layer) continue;
    const bool active = layer->isActiveAt(position_);
    const bool hasGranularMaterialSolver = static_cast<bool>(
        physics.getGranularMaterialSolver(runtimePhysicsWorldId_, layer->id()));
    if (hasGranularMaterialSolver) {
      Artifact::LayerPhysicsBridge::setGranularMaterialSolverActive(
          runtimePhysicsWorldId_, layer->id(), active);
    }
    if (!active) continue;
    const bool isCollisionSource = layerBooleanProperty(
        layer, QStringLiteral("component.collision.enabled"), false);
    const bool hasLegacyMaterialSolver = static_cast<bool>(
        physics.getMaterialSolver(layer->id()));
    const bool isMaterialTarget = hasLegacyMaterialSolver ||
                                  hasGranularMaterialSolver;
    if (!isCollisionSource && !isMaterialTarget) {
      continue;
    }
    CollisionLayerScratch entry;
    entry.layer = layer;
    entry.isCollisionSource = isCollisionSource;
    entry.hasLegacyMaterialSolver = hasLegacyMaterialSolver;
    entry.hasGranularMaterialSolver = hasGranularMaterialSolver;
    // Collision proxies are rebuilt for each simulation frame, including
    // normal playback where Layer::goToFrame() is not propagated. Evaluate
    // authored transforms at the Composition frame instead of using the
    // Layer-current-frame keyed transform cache.
    entry.globalTransform = layer->getGlobalTransformAt(
        position_.framePosition());
    if (isCollisionSource) {
      entry.collisionShape = layerIntProperty(
          layer, QStringLiteral("component.collision.shape"), 0);
      if (entry.collisionShape == 3) {
        entry.offsetX = layerFloatProperty(
            layer, QStringLiteral("component.collision.offsetX"), 0.0f);
        entry.offsetY = layerFloatProperty(
            layer, QStringLiteral("component.collision.offsetY"), 0.0f);
      }
      entry.restitution = std::clamp(
          layerFloatProperty(layer, QStringLiteral("physics.restitution"), 0.1f),
          0.0f, 1.0f);
      const QRectF localCollisionBounds =
          compositionCollisionLocalBounds(layer);
      if (localCollisionBounds.isValid()) {
        entry.worldCollisionBounds =
            entry.globalTransform.mapRect(localCollisionBounds);
      }
    }
    if (!std::isfinite(entry.globalTransform.m11()) ||
        !std::isfinite(entry.globalTransform.m12()) ||
        !std::isfinite(entry.globalTransform.m13()) ||
        !std::isfinite(entry.globalTransform.m21()) ||
        !std::isfinite(entry.globalTransform.m22()) ||
        !std::isfinite(entry.globalTransform.m23()) ||
        !std::isfinite(entry.globalTransform.m31()) ||
        !std::isfinite(entry.globalTransform.m32()) ||
        !std::isfinite(entry.globalTransform.m33())) {
      entry.worldCollisionBounds = QRectF();
    }
    collisionLayers.append(std::move(entry));
  }

  for (auto& target : collisionLayers) {
    if (!target.hasLegacyMaterialSolver &&
        !target.hasGranularMaterialSolver) {
      continue;
    }
    if (target.hasLegacyMaterialSolver) {
      physics.clearMaterialColliders(target.layer->id());
    }
    if (target.hasGranularMaterialSolver) {
      physics.clearGranularMaterialColliders(
          runtimePhysicsWorldId_, target.layer->id());
    }
    bool invertible = false;
    target.inverseGlobalTransform =
        target.globalTransform.inverted(&invertible);
    const auto& inverse = target.inverseGlobalTransform;
    target.inverseGlobalTransformValid =
        invertible && std::isfinite(inverse.m11()) &&
        std::isfinite(inverse.m12()) && std::isfinite(inverse.m13()) &&
        std::isfinite(inverse.m21()) && std::isfinite(inverse.m22()) &&
        std::isfinite(inverse.m23()) && std::isfinite(inverse.m31()) &&
        std::isfinite(inverse.m32()) && std::isfinite(inverse.m33());
    if (target.hasGranularMaterialSolver) {
      // MPM particles live in Layer-local px, while the authored gravity
      // parameter is a Composition-space acceleration. Map the direction and
      // magnitude through the inverse linear transform; translation cancels.
      float localGravityX = 0.0f;
      float localGravityY = 0.0f;
      if (target.inverseGlobalTransformValid &&
          target.globalTransform.isAffine() && inverse.isAffine()) {
        const float gravityY = layerAnimatedFloatPropertyAtFrame(
            target.layer, QStringLiteral("mpmSand.gravityY"),
            position_.framePosition(), 980.0f);
        const QPointF localOrigin = inverse.map(QPointF(0.0, 0.0));
        const QPointF localGravityEndpoint =
            inverse.map(QPointF(0.0, gravityY));
        const double gravityX =
            localGravityEndpoint.x() - localOrigin.x();
        const double gravityLocalY =
            localGravityEndpoint.y() - localOrigin.y();
        const double maxFloat =
            static_cast<double>(std::numeric_limits<float>::max());
        if (std::isfinite(gravityX) && std::isfinite(gravityLocalY) &&
            std::abs(gravityX) <= maxFloat &&
            std::abs(gravityLocalY) <= maxFloat) {
          localGravityX = static_cast<float>(gravityX);
          localGravityY = static_cast<float>(gravityLocalY);
        }
      }
      Artifact::LayerPhysicsBridge::setGranularMaterialGravity(
          runtimePhysicsWorldId_, target.layer->id(), localGravityX,
          localGravityY);
    }
  }

  for (const auto& source : collisionLayers) {
    if (!source.isCollisionSource) continue;
    auto& outline = collisionOutlineScratch_;
    bool outlineBuilt = false;
    bool hasPolygonOutline = false;
    const QPointF sourceOffset(static_cast<qreal>(source.offsetX),
                               static_cast<qreal>(source.offsetY));
    const bool sourceTransformIsAffine = source.globalTransform.isAffine();
    const QTransform sourceOffsetToWorld = source.collisionShape == 3
        ? QTransform::fromTranslate(sourceOffset.x(), sourceOffset.y()) *
              source.globalTransform
        : source.globalTransform;
    for (const auto& target : collisionLayers) {
      if ((!target.hasLegacyMaterialSolver &&
           !target.hasGranularMaterialSolver) ||
          source.layer == target.layer ||
          !target.inverseGlobalTransformValid) {
        continue;
      }
      const QRectF localBounds =
          target.inverseGlobalTransform.mapRect(source.worldCollisionBounds);
      if (!localBounds.isValid() || localBounds.isEmpty() ||
          !std::isfinite(localBounds.x()) ||
          !std::isfinite(localBounds.y()) ||
          !std::isfinite(localBounds.width()) ||
          !std::isfinite(localBounds.height())) {
        continue;
      }
      if (source.collisionShape == 3 && !outlineBuilt) {
        outline.clear();
        source.layer->appendCollisionOutlineLocalPoints(outline);
        hasPolygonOutline = outline.size() >= 3;
        outlineBuilt = true;
      }
      auto& collider = collisionColliderScratch_;
      collider.polygonPoints.clear();
      collider.type = ArtifactCore::MpmCollider2D::Type::Plane;
      collider.x = 0.0f;
      collider.y = 0.0f;
      collider.width = 0.0f;
      collider.height = 0.0f;
      collider.radius = 0.0f;
      collider.x = static_cast<float>(localBounds.center().x());
      collider.y = static_cast<float>(localBounds.center().y());
      const int sourceShape = source.collisionShape;
      bool polygonCollider = false;
      if (sourceShape == 3 && hasPolygonOutline) {
        // A transformed outline maps vertex-exact into the material target's
        // local space; fall back to the box proxy when no outline exists.
        collider.type = ArtifactCore::MpmCollider2D::Type::Polygon;
        collider.polygonPoints.reserve(outline.size() * 2U);
        const bool canUseCombinedAffineTransform =
            sourceTransformIsAffine &&
            target.inverseGlobalTransform.isAffine();
        const QTransform outlineToTarget = canUseCombinedAffineTransform
            ? sourceOffsetToWorld * target.inverseGlobalTransform
            : QTransform{};
        bool polygonCoordinatesValid = true;
        for (const QPointF& point : outline) {
          const QPointF mapped = canUseCombinedAffineTransform
              ? outlineToTarget.map(point)
              : target.inverseGlobalTransform.map(
                    source.globalTransform.map(point + sourceOffset));
          const float x = static_cast<float>(mapped.x());
          const float y = static_cast<float>(mapped.y());
          if (!std::isfinite(mapped.x()) || !std::isfinite(mapped.y()) ||
              !std::isfinite(x) || !std::isfinite(y)) {
            polygonCoordinatesValid = false;
            break;
          }
          collider.polygonPoints.push_back(x);
          collider.polygonPoints.push_back(y);
        }
        if (!polygonCoordinatesValid) {
          continue;
        }
        polygonCollider = true;
      }
      if (!polygonCollider) {
        if (sourceShape == 2) {
          // A transformed circle can become an ellipse. The material solver's
          // circle proxy deliberately uses the outer radius for stable contact.
          collider.type = ArtifactCore::MpmCollider2D::Type::Circle;
          collider.radius = static_cast<float>(
              std::max(localBounds.width(), localBounds.height()) * 0.5);
        } else {
          collider.type = ArtifactCore::MpmCollider2D::Type::Box;
          collider.width = static_cast<float>(localBounds.width());
          collider.height = static_cast<float>(localBounds.height());
        }
      }
      collider.restitution = source.restitution;
      collider.friction = 0.2f;
      if (target.hasLegacyMaterialSolver) {
        physics.registerMaterialCollider(target.layer->id(), collider);
      }
      if (target.hasGranularMaterialSolver) {
        physics.registerGranularMaterialCollider(
            runtimePhysicsWorldId_, target.layer->id(), collider);
      }
    }
  }

}

void ArtifactAbstractComposition::Impl::applyRigidBodyKeyframedImpulses()
{
  const int64_t frame = position_.framePosition();
  if (frame < physics2DSimulationStartFrame_) return;
  const auto world = ArtifactCore::PhysicsSystem::instance()
                        .getCompositionRigidWorld(id_);
  if (!world) return;

  for (const auto& body : world->getBodiesView()) {
    if (!body || body->cloneIndex < -1 ||
        body->type() != ArtifactCore::RigidBody2D::Type::Dynamic) {
      continue;
    }
    const auto layer = layerMultiIndex_.findById(body->ownerLayerId);
    if (!layer || layer->is3D() || !layer->isActiveAt(position_)) continue;

    const auto impulseX = layer->getProperty(QStringLiteral("physics.impulse.x"));
    const auto impulseY = layer->getProperty(QStringLiteral("physics.impulse.y"));
    const auto keyTime = layer->keyframeTimeAtFrame(frame);
    QVariant xKeyValue;
    QVariant yKeyValue;
    const bool hasX = impulseX && impulseX->keyFrameValueAt(keyTime, xKeyValue);
    const bool hasY = impulseY && impulseY->keyFrameValueAt(keyTime, yKeyValue);
    if (!hasX && !hasY) continue;

    float x = 0.0f;
    float y = 0.0f;
    if (hasX) {
      bool valid = false;
      x = xKeyValue.toFloat(&valid);
      if (!valid || !std::isfinite(x)) continue;
    }
    if (hasY) {
      bool valid = false;
      y = yKeyValue.toFloat(&valid);
      if (!valid || !std::isfinite(y)) continue;
    }
    body->applyImpulse(QVector2D(x, y), body->position());
  }
}

void ArtifactAbstractComposition::Impl::applyRigidBodyWindForces()
{
  if (position_.framePosition() < physics2DSimulationStartFrame_) return;
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  const auto world = physics.getCompositionRigidWorld(id_);
  if (!world) return;

  bool hasActiveWind = false;
  for (const auto& layer : layerMultiIndex_) {
    if (layer && !layer->is3D() && layer->isActiveAt(position_) &&
        layerBooleanProperty(
            layer, QStringLiteral("physics.wind.enabled"), false)) {
      hasActiveWind = true;
      break;
    }
  }
  if (!hasActiveWind) return;

  for (const auto& body : world->getBodiesView()) {
    if (!body || body->cloneIndex < -1 ||
        body->type() != ArtifactCore::RigidBody2D::Type::Dynamic) {
      continue;
    }
    const auto layer = layerMultiIndex_.findById(body->ownerLayerId);
    if (!layer || layer->is3D() || !layer->isActiveAt(position_) ||
        !layerBooleanProperty(
            layer, QStringLiteral("physics.wind.enabled"), false)) {
      continue;
    }

    const float strength = layerFloatProperty(
        layer, QStringLiteral("physics.wind.strength"), 0.0f);
    const float directionX = layerFloatProperty(
        layer, QStringLiteral("physics.wind.x"), 1.0f);
    const float directionY = layerFloatProperty(
        layer, QStringLiteral("physics.wind.y"), 0.0f);
    const float torque = layerFloatProperty(
        layer, QStringLiteral("physics.wind.torque"), 0.0f);
    if (!std::isfinite(strength) || !std::isfinite(directionX) ||
        !std::isfinite(directionY) || !std::isfinite(torque)) {
      continue;
    }

    QVector2D windDirection(directionX, directionY);
    if (windDirection.lengthSquared() > 0.000001f) {
      windDirection.normalize();
    } else {
      windDirection = QVector2D();
    }
    const QVector2D bodyPosition = body->position();
    float fieldWeight = 1.0f;
    const auto fieldChannels = layer->compositionFieldChannelsAtCanvasPoint(
        QPointF(bodyPosition.x(), bodyPosition.y()));
    if (fieldChannels.affected) {
      fieldWeight = std::isfinite(fieldChannels.weight)
          ? std::clamp(fieldChannels.weight, 0.0f, 1.0f)
          : 0.0f;
    }
    const QVector2D windForce = windDirection * (strength * fieldWeight);
    body->applyForce(windForce, bodyPosition);
    body->applyTorque(torque * strength * fieldWeight);
  }
}

void ArtifactAbstractComposition::Impl::evaluateJointConstraints()
{
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  if (position_.framePosition() < physics2DSimulationStartFrame_) {
    if (auto world = physics.getCompositionRigidWorld(id_)) {
      world->clear();
    }
    for (const auto& layer : layerMultiIndex_.all()) {
      if (!layer || layer->is3D()) continue;
      layer->removeFractureRigidBodySimulation();
      const auto& fracture = layer->fractureState();
      if (fracture.kind != ArtifactCore::FractureStateKind::Intact ||
          fracture.damage > 0.0f) {
        layer->resetFractureState();
      }
    }
    jointSignatures_.clear();
    jointTopologySignatures_.clear();
    jointAnchorPoints_.clear();
    pendingJointBreakSpawns_.clear();
    return;
  }
  const auto& layers = layerMultiIndex_.all();
  // Prepare every participant before creating connections: layer order must
  // not decide whether a target is dynamic or a fixed anchor.
  for (const auto& layer : layers) {
    if (!layer || layer->is3D()) continue;
    if (layer->fractureState().kind !=
        ArtifactCore::FractureStateKind::Shattered) {
      layer->removeFractureRigidBodySimulation();
    }
    const bool enabled = layerBooleanProperty(layer, QStringLiteral("component.collision.enabled"), false) ||
                         layerBooleanProperty(layer, QStringLiteral("component.joint.enabled"), false) ||
                         layerBooleanProperty(layer, QStringLiteral("fracture.enabled"), false);
    if (enabled && !layer->hasRigidBodyPhysics()) layer->enableRigidBodyPhysics();
    if (!enabled && layer->hasRigidBodyPhysics()) layer->disableRigidBodyPhysics();
  }
  auto world = physics.getCompositionRigidWorld(id_);
  if (!world) {
    jointSignatures_.clear();
    jointTopologySignatures_.clear();
    return;
  }
  world->setGravity(physics2DGravityX_, physics2DGravityY_);
  auto bodies = world->getBodies();
  for (const auto& layer : layers) {
    if (!layer || layer->is3D()) continue;
    const bool enabled = layerBooleanProperty(
        layer, QStringLiteral("component.collision.enabled"), false) ||
        layerBooleanProperty(layer, QStringLiteral("component.joint.enabled"), false);
    if (!enabled) continue;
    const int64_t frame = position_.framePosition();
    const int bodyType = layerAnimatedIntegerPropertyAtFrame(
        layer, QStringLiteral("component.collision.bodyType"), frame, 0);
    ArtifactCore::SharedPtr<ArtifactCore::RigidBody2D> body;
    for (const auto& candidate : bodies) {
      if (candidate && candidate->cloneIndex == -1 &&
          candidate->ownerLayerId == layer->id()) {
        body = candidate;
        break;
      }
    }
    if (!body) continue;
    const auto previousType = body->type();
    const auto nextType = bodyType == 1
        ? ArtifactCore::RigidBody2D::Type::Static
        : (bodyType == 2 ? ArtifactCore::RigidBody2D::Type::Kinematic
                         : ArtifactCore::RigidBody2D::Type::Dynamic);
    const float fps = static_cast<float>(std::max(
        1.0, layer->compositionFrameRate()));
    const QTransform authored = layer->getGlobalTransformAt(frame);
    const QPointF center = authored.map(
        compositionCollisionLocalBounds(layer).center());
    const float angle = static_cast<float>(std::atan2(
        authored.m12(), authored.m11()));
    if (previousType != nextType) body->setType(nextType);
    if (nextType != ArtifactCore::RigidBody2D::Type::Dynamic) {
      body->setTransform(QVector2D(center), angle);
      if (nextType == ArtifactCore::RigidBody2D::Type::Kinematic) {
        const QTransform next = layer->getGlobalTransformAt(frame + 1);
        const QPointF nextCenter = next.map(
            compositionCollisionLocalBounds(layer).center());
        const float nextAngle = static_cast<float>(std::atan2(
            next.m12(), next.m11()));
        constexpr float twoPi = 6.2831853071795864769f;
        body->setLinearVelocity(QVector2D(
            static_cast<float>((nextCenter.x() - center.x()) * fps),
            static_cast<float>((nextCenter.y() - center.y()) * fps)));
        body->setAngularVelocity(std::remainder(
            nextAngle - angle, twoPi) * fps);
      } else {
        body->setLinearVelocity({0.0f, 0.0f});
        body->setAngularVelocity(0.0f);
      }
    } else if (previousType != ArtifactCore::RigidBody2D::Type::Dynamic) {
      body->setTransform(QVector2D(center), angle);
      if (frame > std::numeric_limits<int64_t>::min()) {
        const QTransform previous = layer->getGlobalTransformAt(frame - 1);
        const QPointF previousCenter = previous.map(
            compositionCollisionLocalBounds(layer).center());
        const float previousAngle = static_cast<float>(std::atan2(
            previous.m12(), previous.m11()));
        constexpr float twoPi = 6.2831853071795864769f;
        body->setLinearVelocity(QVector2D(
            static_cast<float>((center.x() - previousCenter.x()) * fps),
            static_cast<float>((center.y() - previousCenter.y()) * fps)));
        body->setAngularVelocity(std::remainder(
            angle - previousAngle, twoPi) * fps);
      } else {
        body->setLinearVelocity({0.0f, 0.0f});
        body->setAngularVelocity(0.0f);
      }
      body->setAwake(true);
    }
  }

  // PERF fast path (provably equivalent): no joints, no bodies, no cached
  // signatures. Enable/disable/sync above already ran, so newly created
  // bodies fall through to the full path via hasBodies(). Below this point
  // every branch needs a body or joint: cleanup has nothing to clean,
  // proxies only exist via the joint path (needs a primary body), and the
  // per-owner loop can only reach the removal branch whose
  // removeLayerJoint(miss)/removeBody(null)/erase(miss) are all no-ops.
  // A stale signature with an empty world also falls through and self-heals
  // via the erase in that branch.
  if (world->getJoints().empty() && !world->hasBodies() &&
      jointSignatures_.empty() && jointTopologySignatures_.empty()) {
    return;
  }

  // Deleted layers cannot leave invisible bodies or owned anchor proxies.
  const auto firstStaleBody = std::remove_if(
      bodies.begin(), bodies.end(), [this, &world](const auto& body) {
        if (!body || !body->ownerLayerId ||
            layerMultiIndex_.findById(body->ownerLayerId)) {
          return false;
        }
        world->removeLayerJoint(body->ownerLayerId);
        world->removeBody(body);
        const QString ownerKey = body->ownerLayerId.toString();
        jointSignatures_.erase(ownerKey);
        jointTopologySignatures_.erase(ownerKey);
        jointAnchorPoints_.erase(ownerKey);
        return true;
      });
  bodies.erase(firstStaleBody, bodies.end());
  const auto findBody = [&](const LayerID& layerId, bool proxy) {
    ArtifactCore::SharedPtr<ArtifactCore::RigidBody2D> result;
    for (const auto& body : bodies) {
      if (body && body->ownerLayerId == layerId &&
          (proxy ? body->cloneIndex == -2 : body->cloneIndex == -1)) {
        result = body;
        break;
      }
    }
    return result;
  };

  for (const auto& owner : layers) {
    if (!owner) continue;
    const QString ownerKey = owner->id().toString();
    auto primary = findBody(owner->id(), false);
    auto proxy = findBody(owner->id(), true);
    const bool jointEnabled = !owner->is3D() && !owner->isJointBroken() &&
        layerBooleanProperty(owner, QStringLiteral("component.joint.enabled"), false);
    const QString targetName = layerStringProperty(
        owner, QStringLiteral("component.joint.targetLayer")).trimmed();
    ArtifactAbstractLayerPtr target;
    if (jointEnabled && !targetName.isEmpty()) {
      for (const auto& candidate : layers) {
        if (candidate && candidate != owner &&
            candidate->id().toString() == targetName) { target = candidate; break; }
      }
      if (!target) {
        for (const auto& candidate : layers) {
          if (candidate && candidate != owner && candidate->layerName() == targetName) {
            if (target) { target.reset(); break; }
            target = candidate;
          }
        }
      }
    }
    if (!jointEnabled || !target || target->is3D() || !primary) {
      world->removeLayerJoint(owner->id());
      if (proxy) world->removeBody(proxy);
      jointSignatures_.erase(ownerKey);
      jointTopologySignatures_.erase(ownerKey);
      jointAnchorPoints_.erase(ownerKey);
      continue;
    }

    const QPointF ownerOffset(
        layerFloatProperty(owner, QStringLiteral("component.joint.ownerAnchorX"), 0.0f),
        layerFloatProperty(owner, QStringLiteral("component.joint.ownerAnchorY"), 0.0f));
    const QPointF targetOffset(
        layerFloatProperty(owner, QStringLiteral("component.joint.targetAnchorX"), 0.0f),
        layerFloatProperty(owner, QStringLiteral("component.joint.targetAnchorY"), 0.0f));
    const QPointF ownerPoint = owner->getGlobalTransform().map(owner->localBounds().center() + ownerOffset);
    auto endpoint = findBody(target->id(), false);
    const QTransform targetTransform = endpoint ? target->getGlobalTransform() :
        target->getGlobalTransform4x4At(RationalTime(position_.framePosition(),
            std::max<double>(1.0, frameRate_.framerate()))).toTransform();
    const QPointF targetPoint = targetTransform.map(target->localBounds().center() + targetOffset);
    if (!std::isfinite(static_cast<float>(ownerPoint.x())) ||
        !std::isfinite(static_cast<float>(ownerPoint.y())) ||
        !std::isfinite(static_cast<float>(targetPoint.x())) ||
        !std::isfinite(static_cast<float>(targetPoint.y()))) {
      world->removeLayerJoint(owner->id());
      if (proxy) world->removeBody(proxy);
      jointSignatures_.erase(ownerKey);
      jointTopologySignatures_.erase(ownerKey);
      jointAnchorPoints_.erase(ownerKey);
      continue;
    }
    jointAnchorPoints_[ownerKey] = std::make_pair(ownerPoint, targetPoint);
    const bool dynamicTarget = static_cast<bool>(endpoint);
    if (endpoint) {
      if (proxy) {
        world->removeLayerJoint(owner->id());
        world->removeBody(proxy);
        proxy.reset();
      }
    } else {
      if (!proxy) {
        proxy = world->addStaticAnchor(static_cast<float>(targetPoint.x()),
                                      static_cast<float>(targetPoint.y()));
        if (!proxy) {
          world->removeLayerJoint(owner->id());
          jointSignatures_.erase(ownerKey);
          jointTopologySignatures_.erase(ownerKey);
          jointAnchorPoints_.erase(ownerKey);
          continue;
        }
        proxy->cloneIndex = -2;
        proxy->ownerLayerId = owner->id();
      } else {
        const QVector2D nextAnchor(targetPoint);
        if ((proxy->position() - nextAnchor).lengthSquared() > 0.000001f) {
          proxy->setTransform(nextAnchor, 0.0f);
          primary->setAwake(true);
        }
      }
      endpoint = proxy;
    }
    const QVector2D ownerAnchor = primary->worldToLocalPoint(QVector2D(ownerPoint));
    const QVector2D targetAnchor = endpoint->worldToLocalPoint(QVector2D(targetPoint));
    const int type = std::clamp(layerIntProperty(
        owner, QStringLiteral("component.joint.type"), 0), 0, 7);
    const int64_t frame = position_.framePosition();
    const float length = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.length"), frame, 0.0f);
    const float stiffness = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.stiffness"), frame, 5.0f);
    const float damping = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.damping"), frame, 0.7f);
    const bool springEnabled = layerAnimatedBooleanPropertyAtFrame(
        owner, QStringLiteral("component.joint.springEnabled"), frame, false);
    const float springTargetAngle = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.springTargetAngle"), frame, 0.0f);
    const bool angleLimit = layerAnimatedBooleanPropertyAtFrame(
        owner, QStringLiteral("component.joint.angleLimitEnabled"), frame, false);
    const float lower = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.lowerAngle"), frame, -45.0f);
    const float upper = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.upperAngle"), frame, 45.0f);
    const QVector2D axis(
        layerFloatProperty(owner, QStringLiteral("component.joint.axisX"), 1.0f),
        layerFloatProperty(owner, QStringLiteral("component.joint.axisY"), 0.0f));
    const bool linearLimit = layerAnimatedBooleanPropertyAtFrame(
        owner, QStringLiteral("component.joint.linearLimitEnabled"), frame, false);
    const float lowerLimit = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.lowerLimit"), frame, -100.0f);
    const float upperLimit = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.upperLimit"), frame, 100.0f);
    const bool motor = layerAnimatedBooleanPropertyAtFrame(
        owner, QStringLiteral("component.joint.motorEnabled"), frame, false);
    const float motorSpeed = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.motorSpeed"), frame, 0.0f);
    const float motorForce = layerAnimatedFloatPropertyAtFrame(
        owner, QStringLiteral("component.joint.motorForce"), frame, 100.0f);
    const JointTopologySignature topology{
        type, target->id(), ownerOffset, targetOffset, axis, dynamicTarget};
    const auto knownTopology = jointTopologySignatures_.find(ownerKey);
    if (!world->hasLayerJoint(owner->id()) ||
        knownTopology == jointTopologySignatures_.end() ||
        knownTopology->second != topology) {
      world->removeLayerJoint(owner->id());
      const auto createJoint = [&]() {
        if (type == 5) {
          return world->addPrismaticJointWithLocalAnchors(
              primary, endpoint, ownerAnchor, targetAnchor, axis, linearLimit,
              lowerLimit, upperLimit, motor, motorSpeed, motorForce);
        } else if (type == 6) {
          return world->addWheelJointWithLocalAnchors(
              primary, endpoint, ownerAnchor, targetAnchor, axis,
              stiffness > 0.0f, stiffness, damping, linearLimit,
              lowerLimit, upperLimit, motor, motorSpeed, motorForce);
        } else if (type == 7) {
          return world->addWeldJointWithLocalAnchors(
              primary, endpoint, ownerAnchor, targetAnchor,
              stiffness, stiffness, damping);
        } else if (type == 1 || type == 2) {
          return world->addRevoluteJointWithLocalAnchors(
              primary, endpoint, ownerAnchor, targetAnchor, angleLimit, lower,
              upper, type == 2 && motor, motorSpeed, motorForce);
        }
        return world->addDistanceJoint(
            primary, endpoint, std::max(0.0f, length), damping, stiffness,
            type == 3, type == 4, ownerAnchor, targetAnchor);
      };
      const auto jointId = createJoint();
      world->setLayerJoint(owner->id(), jointId, type);
      if (world->hasLayerJoint(owner->id())) {
        jointTopologySignatures_[ownerKey] = topology;
        jointSignatures_[ownerKey] =
            QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                .arg(type).arg(target->id().toString())
                .arg(ownerOffset.x()).arg(ownerOffset.y())
                .arg(targetOffset.x()).arg(targetOffset.y())
                .arg(axis.x()).arg(axis.y()) +
            QStringLiteral("|%1").arg(dynamicTarget ? 1 : 0);
      } else {
        jointSignatures_.erase(ownerKey);
        jointTopologySignatures_.erase(ownerKey);
        jointAnchorPoints_.erase(ownerKey);
        if (proxy) world->removeBody(proxy);
      }
    }

    ArtifactCore::Physics2DJointSettings settings;
    settings.type = type;
    settings.length = length;
    settings.springHertz = stiffness;
    settings.dampingRatio = damping;
    settings.springEnabled = springEnabled;
    settings.springTargetAngleDegrees = springTargetAngle;
    settings.angleLimitEnabled = angleLimit;
    settings.lowerAngleDegrees = lower;
    settings.upperAngleDegrees = upper;
    settings.linearLimitEnabled = linearLimit;
    settings.lowerTranslation = lowerLimit;
    settings.upperTranslation = upperLimit;
    settings.motorEnabled = motor;
    settings.motorSpeed = motorSpeed;
    settings.motorForce = motorForce;
    settings.collideConnected = layerBooleanProperty(
        owner, QStringLiteral("component.joint.collideConnected"), false);
    if (world->hasLayerJoint(owner->id())) {
      world->updateLayerJointSettings(owner->id(), settings);
    }
  }
}

void ArtifactAbstractComposition::Impl::evaluateRigidBodyContacts()
{
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  const auto world = physics.getCompositionRigidWorld(id_);
  if (!world) return;
  bool rigidTopologyChanged = false;

  // Counts and maximum impact are per fixed step; active contact state is
  // retained by each layer until an end event arrives or the world resets.
  for (const auto& layer : layerMultiIndex_.all()) {
    if (layer) layer->beginRigidBodyContactStep();
  }
  const auto mixIdentityValue = [this](const std::uint64_t value) {
    for (unsigned shift = 0; shift < 64; shift += 8) {
      contactEventIdentityHash_ ^=
          static_cast<std::uint8_t>(value >> shift);
      contactEventIdentityHash_ *= 1099511628211ULL;
    }
  };
  for (const auto& event : world->takeContactEvents()) {
    contactEventIdentityHash_ ^= static_cast<std::uint8_t>(event.phase);
    contactEventIdentityHash_ *= 1099511628211ULL;
    mixIdentityValue(static_cast<std::uint64_t>(
        ArtifactCore::qHash(event.firstLayerId)));
    mixIdentityValue(static_cast<std::uint64_t>(
        ArtifactCore::qHash(event.secondLayerId)));
    ++contactEventCount_;

    const auto phase = event.phase == ArtifactCore::PhysicsContactPhase::Begin
        ? LayerRigidBodyContactPhase::Begin
        : event.phase == ArtifactCore::PhysicsContactPhase::End
            ? LayerRigidBodyContactPhase::End
            : LayerRigidBodyContactPhase::Hit;
    const QPointF point(event.point.x(), event.point.y());
    const QPointF normal(event.normal.x(), event.normal.y());
    if (event.phase == ArtifactCore::PhysicsContactPhase::Hit &&
        std::isfinite(event.approachSpeed) && event.approachSpeed > 0.02f) {
      const auto triggerAcousticImpact = [&](const LayerID& layerId) {
        if (layerId.isNil()) return;
        const auto layer = layerMultiIndex_.findById(layerId);
        if (!layer) return;

        const std::uint32_t acousticLayerId =
            static_cast<std::uint32_t>(ArtifactCore::qHash(layerId));
        constexpr float kPixelsPerMeter = 100.0f;
        acousticSystem_.UpdateLayerSpatial(
            acousticLayerId,
            {static_cast<float>(point.x() / kPixelsPerMeter),
             static_cast<float>(point.y() / kPixelsPerMeter), 0.0f},
            {});

        const char* material = "Steel";
        if (layerBooleanProperty(layer, QStringLiteral("physics.material.enabled"), false)) {
          switch (layerIntProperty(layer, QStringLiteral("physics.material.preset"), 0)) {
            case 0: material = "Flesh"; break;
            case 1: material = "Foam"; break;
            case 2: material = "Rubber"; break;
            case 3: material = "Wood"; break;
            default: break;
          }
        }
        acousticSystem_.OnCollision(acousticLayerId, material,
                                    event.approachSpeed,
                                    point.x() / kPixelsPerMeter);
      };
      triggerAcousticImpact(event.firstLayerId);
      triggerAcousticImpact(event.secondLayerId);
    }
    if (!event.firstLayerId.isNil()) {
      if (const auto first = layerMultiIndex_.findById(event.firstLayerId)) {
        first->recordRigidBodyContact(phase, event.secondLayerId, point, normal,
                                      event.approachSpeed);
      }
    }
    if (!event.secondLayerId.isNil()) {
      if (const auto second = layerMultiIndex_.findById(event.secondLayerId)) {
        second->recordRigidBodyContact(
            phase, event.firstLayerId, point,
            QPointF(-normal.x(), -normal.y()), event.approachSpeed);
      }
    }
    if (event.phase == ArtifactCore::PhysicsContactPhase::Hit &&
        std::isfinite(event.approachSpeed) && event.approachSpeed > 0.0f) {
      const auto applyImpactToLayer = [&](const LayerID& layerId) {
        if (layerId.isNil()) return;
        const auto layer = layerMultiIndex_.findById(layerId);
        if (!layer || !layerBooleanProperty(
                          layer, QStringLiteral("fracture.enabled"), false) ||
            layer->fractureSourceHidden()) {
          return;
        }

        float sourceMass = 1.0f;
        for (const auto& body : world->getBodiesView()) {
          if (body && body->ownerLayerId == layerId &&
              body->cloneIndex == -1) {
            const float mass = body->mass();
            if (std::isfinite(mass) && mass > 0.0f) sourceMass = mass;
            break;
          }
        }
        const float sensitivity = std::clamp(
            layerFloatProperty(layer,
                               QStringLiteral("fracture.impactSensitivity"),
                               1.0f),
            0.0f, 10.0f);
        const float normalizedSpeed = std::clamp(
            event.approachSpeed / 120.0f, 0.0f, 100.0f);
        FractureImpact impact;
        impact.impulse = 0.5f * sourceMass * normalizedSpeed *
                         normalizedSpeed * sensitivity;
        impact.speed = normalizedSpeed * sensitivity;
        impact.stress = 0.0f;
        const QTransform transform =
            layer->getGlobalTransformAt(position_.framePosition());
        bool invertible = false;
        const QTransform inverse = transform.inverted(&invertible);
        if (invertible) {
          const QPointF localPoint = inverse.map(point);
          impact.position = QVector2D(
              static_cast<float>(localPoint.x()),
              static_cast<float>(localPoint.y()));
          impact.hasPosition = std::isfinite(impact.position.x()) &&
                               std::isfinite(impact.position.y());
        }
        layer->applyFractureImpact(impact);
        if (layer->fractureSourceHidden() &&
            layer->activateFractureRigidBodySimulation()) {
          rigidTopologyChanged = true;
        }
      };
      applyImpactToLayer(event.firstLayerId);
      applyImpactToLayer(event.secondLayerId);
    }
  }
  if (rigidTopologyChanged) {
    physics.invalidateCompositionRigid2DSnapshots(id_);
    clearRigidFrameCache();
  }

  // Convert the step's strongest rigid-body hit into one fracture impact per
  // layer. The contact state already aggregates approach speed across all
  // shape pairs, avoiding multiple damage applications when one body has
  // several collider shapes.
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer || !layerBooleanProperty(
                      layer, QStringLiteral("fracture.enabled"), false)) {
      continue;
    }
    const auto& contactState = layer->rigidBodyContactState();
    if (contactState.hitCount <= 0 ||
        !std::isfinite(contactState.maxImpactSpeed) ||
        contactState.maxImpactSpeed <= 0.02f) {
      continue;
    }

    float impactSensitivity = layerFloatProperty(
        layer, QStringLiteral("fracture.impactSensitivity"), 1.0f);
    if (!std::isfinite(impactSensitivity)) {
      impactSensitivity = 1.0f;
    }
    impactSensitivity = std::clamp(impactSensitivity, 0.0f, 10.0f);
    const float impactSpeed =
        contactState.maxImpactSpeed * impactSensitivity;
    if (impactSpeed <= 0.0f) {
      continue;
    }

    FractureImpact impact;
    impact.speed = impactSpeed;
    impact.impulse = impactSpeed * 0.05f;
    impact.stress = impactSpeed * 0.05f;
    impact.area = 1.0f;
    bool invertible = false;
    const QTransform worldToLocal =
        layer->getGlobalTransform().inverted(&invertible);
    const QPointF localImpactPoint = invertible
        ? worldToLocal.map(contactState.maxImpactPoint)
        : layer->localBounds().center();
    layer->applyFractureImpact(impact, localImpactPoint);
  }
}

void ArtifactAbstractComposition::Impl::evaluateJointBreaks()
{
  auto world = ArtifactCore::PhysicsSystem::instance().getCompositionRigidWorld(id_);
  if (!world) return;
  // PERF: the loop body requires hasLayerJoint (a live joint). With no
  // joints every iteration hits `continue`; the property lookups are pure
  // overhead for plain compositions.
  if (world->getJoints().empty()) return;
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer || layer->isJointBroken() || !layerBooleanProperty(
            layer, QStringLiteral("component.joint.enabled"), false)) continue;
    const float forceThreshold = layerAnimatedFloatPropertyAtFrame(
        layer, QStringLiteral("component.joint.breakForce"),
        position_.framePosition(), 0.0f);
    const float torqueThreshold = layerAnimatedFloatPropertyAtFrame(
        layer, QStringLiteral("component.joint.breakTorque"),
        position_.framePosition(), 0.0f);
    const bool forceThresholdEnabled = std::isfinite(forceThreshold) &&
                                       forceThreshold > 0.0f;
    const bool torqueThresholdEnabled = std::isfinite(torqueThreshold) &&
                                        torqueThreshold > 0.0f;
    if ((!forceThresholdEnabled && !torqueThresholdEnabled) ||
        !world->hasLayerJoint(layer->id())) continue;
    const float force = forceThresholdEnabled
                            ? world->layerJointForce(layer->id())
                            : 0.0f;
    const float torque = torqueThresholdEnabled
                             ? world->layerJointTorque(layer->id())
                             : 0.0f;
    if ((forceThresholdEnabled && std::isfinite(force) &&
         force >= forceThreshold) ||
        (torqueThresholdEnabled && std::isfinite(torque) &&
         torque >= torqueThreshold)) {
      world->removeLayerJoint(layer->id());
      layer->setJointBroken(true);
      const QString ownerKey = layer->id().toString();
      jointSignatures_.erase(ownerKey);
      jointTopologySignatures_.erase(ownerKey);
      // Queue a particle burst at the break midpoint. The owner layer's
      // authoritative evaluation consumes it via pendingParticleSpawns
      // (gated on component.particleEmitter.enabled there), exactly like
      // the contact-driven spawns in evaluateLayerComponentSimulation.
      const auto anchors = jointAnchorPoints_.find(ownerKey);
      if (anchors != jointAnchorPoints_.end()) {
        const QPointF ownerPoint = anchors->second.first;
        const QPointF targetPoint = anchors->second.second;
        jointAnchorPoints_.erase(anchors);
        const auto count = static_cast<std::uint32_t>(std::clamp(
            static_cast<int>(std::llround(layerFloatProperty(
                layer, QStringLiteral("component.particleEmitter.count"), 16.0f))),
            0, 100000));
        if (count > 0U) {
          const QVector2D direction(
              static_cast<float>(targetPoint.x() - ownerPoint.x()),
              static_cast<float>(targetPoint.y() - ownerPoint.y()));
          const float directionLength = direction.length();
          const float speed = std::max(
              0.0f, layerFloatProperty(
                        layer,
                        QStringLiteral("component.particleEmitter.speed"),
                        120.0f));
          QVector3D velocity(0.0f, 0.0f, 0.0f);
          if (directionLength > 0.0001f) {
            velocity = QVector3D(
                           direction.x() / directionLength,
                           direction.y() / directionLength, 0.0f) *
                       speed;
          }
          const int64_t spawnFrame = position_.framePosition() + 1;
          std::uint32_t seed = 2166136261u;
          const QByteArray ownerBytes = ownerKey.toUtf8();
          for (const char byte : ownerBytes) {
            seed ^= static_cast<std::uint8_t>(byte);
            seed *= 16777619u;
          }
          seed ^= static_cast<std::uint32_t>(spawnFrame);
          seed *= 16777619u;
          seed ^= 0x4A52454Bu;  // joint-break marker, mirrors contact seeds
          seed *= 16777619u;
          PendingJointBreakSpawn spawn;
          spawn.ownerLayerId = ownerKey;
          spawn.position = QPointF(
              (ownerPoint.x() + targetPoint.x()) * 0.5,
              (ownerPoint.y() + targetPoint.y()) * 0.5);
          spawn.velocity = velocity;
          spawn.count = count;
          spawn.seed = seed;
          spawn.frame = spawnFrame;
          pendingJointBreakSpawns_.push_back(std::move(spawn));
        }
      }
    }
  }
}

void ArtifactAbstractComposition::Impl::captureRigidFrameCache(
    int64_t frame, bool rigidSnapshotAlreadyCaptured)
{
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  const std::size_t maxCachedFrames = std::max<std::size_t>(
      1, physics.physicsTimelineSettings().maxCachedFrames);
  const std::uint64_t currentRevision = owner_->revision();
  if (rigidFrameCacheRevision_ != currentRevision) {
    clearRigidFrameCache();
    physics.invalidateCompositionRigidSnapshots(id_);
    rigidFrameCacheRevision_ = currentRevision;
    rigidSnapshotAlreadyCaptured = false;
  }
  prepareRigidFrameCache(maxCachedFrames);
  auto* existing = findRigidFrameCacheEntry(frame);
  if (existing && existing->rigid2DOnlyCheckpoint) {
    // Keep a valid persistent checkpoint without restoring it into the live
    // solver while a forward sequence is already being evaluated.
    if (physics.canRestoreCompositionRigid2DSnapshot(id_, frame)) {
      return;
    }
    existing->rigid2DOnlyCheckpoint = false;
    physics.invalidateCompositionRigid2DSnapshot(id_, frame);
    rigidSnapshotAlreadyCaptured = false;
  }
  if (!rigidSnapshotAlreadyCaptured &&
      !physics.captureCompositionRigidSnapshot(id_, frame)) {
    return;
  }
  if (rigidSnapshotAlreadyCaptured) {
    // The all-solver capture at the end of this step records the rigid
    // bodies; only keep a sidecar entry when this composition actually has
    // rigid/joint state, so plain compositions do not accumulate entries.
    auto world = physics.getCompositionRigidWorld(id_);
    const bool hasRigidBodies = (world && world->hasBodies()) ||
                                physics.compositionHasRigidBodies3D(id_);
    bool hasBrokenJoint = false;
    if (!hasRigidBodies && jointSignatures_.empty() &&
        jointAnchorPoints_.empty()) {
      for (const auto& layer : layerMultiIndex_.all()) {
        if (layer && layer->isJointBroken()) {
          hasBrokenJoint = true;
          break;
        }
      }
      if (!hasBrokenJoint) return;
    }
  }
  const bool rigid2DOnlyCheckpoint = [&]() {
    // This fast checkpoint can be restored independently only when the
    // composition has no other solver state that must advance in lockstep.
    // Keep the same exclusions as hasCompleteRigidBody2DBake().
    const auto rigidWorld = physics.getCompositionRigidWorld(id_);
    if (!rigidWorld || !rigidWorld->hasBodies() ||
        !pendingJointBreakSpawns_.empty()) {
      return false;
    }
    const bool hasOtherLayerSimulation = std::any_of(
        layerMultiIndex_.begin(), layerMultiIndex_.end(),
        [&physics, this](const ArtifactAbstractLayerPtr& layer) {
          if (!layer) return false;
          return layerBooleanProperty(
                     layer, QStringLiteral("component.crowd.enabled"), false) ||
              layer->hasRigidBody3DPhysics() || layer->hasSoftBodyPhysics() ||
              layer->hasCloth3DPhysics() || layer->hasFluidSmokeComponent() ||
              static_cast<bool>(physics.getFluidSolver(layer->id())) ||
              static_cast<bool>(physics.getMaterialSolver(layer->id())) ||
              static_cast<bool>(physics.getGranularMaterialSolver(
                  runtimePhysicsWorldId_, layer->id())) ||
              layerBooleanProperty(layer,
                  QStringLiteral("component.script.enabled"), false) ||
              layerBooleanProperty(layer,
                  QStringLiteral("fracture.enabled"), false) ||
              layerBooleanProperty(layer,
                  QStringLiteral("component.particleEmitter.enabled"), false);
        });
    return !hasOtherLayerSimulation &&
        !physics.compositionHasRigidBodies3D(id_);
  }();
  storeRigidFrameCacheEntry(frame, [this, rigid2DOnlyCheckpoint](
      RigidFrameCacheEntry& entry) {
    entry.jointSignatures.resize(jointSignatures_.size());
    std::size_t index = 0;
    for (const auto& [layerId, signature] : jointSignatures_) {
      entry.jointSignatures[index++] = {layerId, signature};
    }
    entry.jointAnchors.resize(jointAnchorPoints_.size());
    index = 0;
    for (const auto& [layerId, anchors] : jointAnchorPoints_) {
      entry.jointAnchors[index++] =
          {layerId, anchors.first, anchors.second};
    }
    entry.brokenJoints.resize(static_cast<std::size_t>(
        layerMultiIndex_.all().size()));
    index = 0;
    for (const auto& layer : layerMultiIndex_.all()) {
      if (layer && layer->isJointBroken()) {
        entry.brokenJoints[index++].layerId = layer->id();
      }
    }
    entry.brokenJoints.resize(index);
    entry.contactEventIdentityHash = contactEventIdentityHash_;
    entry.contactEventCount = contactEventCount_;
    entry.rigid2DOnlyCheckpoint = rigid2DOnlyCheckpoint;
  });
}

bool ArtifactAbstractComposition::Impl::restoreRigidFrameCache(
    int64_t frame, bool rigid2DOnly)
{
  rigidCheckpointRestoredForDisplay_ = false;
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  const std::uint64_t currentRevision = owner_->revision();
  if (rigidFrameCacheRevision_ != currentRevision) {
    clearRigidFrameCache();
    physics.invalidateCompositionRigidSnapshots(id_);
    rigidFrameCacheRevision_ = currentRevision;
    return false;
  }
  const auto* entry = findRigidFrameCacheEntry(frame);
  if (!entry) return false;
  if (!rigid2DOnly && !entry->rigid2DOnlyCheckpoint) {
    // Body poses do not contain Box2D contact/joint warm-start state. Mixed
    // solver checkpoints must replay from the authored range start.
    return false;
  }
  if (frame < physics2DSimulationStartFrame_ &&
      physics.canRestoreCompositionRigid2DSnapshot(id_, frame)) {
    // Older sidecars may contain a rigid checkpoint from before the authored
    // start boundary. Replaying also restores any 3D state without reviving
    // that invalid 2D body configuration.
    return false;
  }
  const bool restoreOnly2D = rigid2DOnly ||
      entry->rigid2DOnlyCheckpoint;
  const bool restoredPhysics = restoreOnly2D
      ? physics.restoreCompositionRigid2DSnapshot(id_, frame)
      : physics.restoreCompositionRigidSnapshot(id_, frame);
  if (!restoredPhysics) {
    return false;
  }
  rigidCheckpointRestoredForDisplay_ = restoreOnly2D;
  contactEventIdentityHash_ = entry->contactEventIdentityHash;
  contactEventCount_ = entry->contactEventCount;
  jointSignatures_.clear();
  for (const auto& signature : entry->jointSignatures) {
    jointSignatures_.emplace(signature.layerId, signature.signature);
  }
  jointAnchorPoints_.clear();
  for (const auto& anchors : entry->jointAnchors) {
    jointAnchorPoints_.emplace(anchors.layerId,
        std::make_pair(anchors.owner, anchors.target));
  }
  // Breaks that belong to later frames must not spawn particles after a
  // seek back; the cached broken latches below reproduce them in place.
  pendingJointBreakSpawns_.clear();
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer) continue;
    const LayerID layerId = layer->id();
    const auto broken = std::find_if(
        entry->brokenJoints.begin(), entry->brokenJoints.end(),
        [&layerId](const BrokenJointSnapshot& item) {
          return item.layerId == layerId;
        });
    layer->setJointBroken(
        broken != entry->brokenJoints.end());
    layer->clearRigidBodyContactState();
    if (layer->fractureSourceHidden()) {
      layer->syncFractureRigidBodySimulation(frame);
    }
  }
  if (!restoreOnly2D) syncRigidBody3DTransforms();
  return true;
}

void ArtifactAbstractComposition::Impl::resetRigidBodySimulation()
{
  // No rigid-body history is claimed here. A seek/restart begins a new
  // simulation from the authored pose at that frame, with fresh constraints.
  if (auto world = ArtifactCore::PhysicsSystem::instance().getCompositionRigidWorld(id_)) {
    world->clear();
  }
  ArtifactCore::PhysicsSystem::instance().clearCompositionRigidWorld3D(id_);
  acousticSystem_.ResetTransientState();
  jointSignatures_.clear();
  jointTopologySignatures_.clear();
  jointAnchorPoints_.clear();
  pendingJointBreakSpawns_.clear();
  clearRigidFrameCache();
  contactEventIdentityHash_ = 14695981039346656037ULL;
  contactEventCount_ = 0;
  ArtifactCore::PhysicsSystem::instance().invalidateCompositionRigidSnapshots(
      id_);
  for (const auto& layer : layerMultiIndex_.all()) {
    if (layer) {
      layer->setJointBroken(false);
      layer->clearRigidBodyContactState();
    }
    if (layer && !layer->is3D()) {
      layer->removeFractureRigidBodySimulation();
      const auto& fracture = layer->fractureState();
      if (fracture.kind != ArtifactCore::FractureStateKind::Intact ||
          fracture.damage > 0.0f) {
        layer->resetFractureState();
      }
    }
    if (layer && position_.framePosition() >= physics2DSimulationStartFrame_ &&
        !layer->is3D() &&
        (layerBooleanProperty(layer, QStringLiteral("component.collision.enabled"), false) ||
         layerBooleanProperty(layer, QStringLiteral("component.joint.enabled"), false) ||
         layerBooleanProperty(layer, QStringLiteral("fracture.enabled"), false))) {
      layer->removeFractureRigidBodySimulation();
      layer->resetFractureState();
      layer->enableRigidBodyPhysics();
    }
  }
  rigidFrameCacheRevision_ = owner_->revision();
}

void ArtifactAbstractComposition::Impl::resetRigidBody2DSimulation()
{
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  if (auto world = physics.getCompositionRigidWorld(id_)) {
    world->clear();
  }
  physics.invalidateCompositionRigidSnapshots(id_);
  acousticSystem_.ResetTransientState();
  jointSignatures_.clear();
  jointTopologySignatures_.clear();
  jointAnchorPoints_.clear();
  pendingJointBreakSpawns_.clear();
  clearRigidFrameCache();
  contactEventIdentityHash_ = 14695981039346656037ULL;
  contactEventCount_ = 0;
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer) continue;
    layer->setJointBroken(false);
    layer->clearRigidBodyContactState();
    if (!layer->is3D()) {
      layer->removeFractureRigidBodySimulation();
      const auto& fracture = layer->fractureState();
      if (fracture.kind != ArtifactCore::FractureStateKind::Intact ||
          fracture.damage > 0.0f) {
        layer->resetFractureState();
      }
    }
    if (position_.framePosition() >= physics2DSimulationStartFrame_ &&
        !layer->is3D() &&
        (layerBooleanProperty(
             layer, QStringLiteral("component.collision.enabled"), false) ||
         layerBooleanProperty(
             layer, QStringLiteral("component.joint.enabled"), false) ||
         layerBooleanProperty(
             layer, QStringLiteral("fracture.enabled"), false))) {
      layer->removeFractureRigidBodySimulation();
      layer->resetFractureState();
      layer->enableRigidBodyPhysics();
    }
  }
  for (const auto& layer : layerMultiIndex_.all()) {
    if (layer) layer->goToFrame(position_.framePosition());
  }
  evaluateLayerCollisionPairs();
  evaluateJointConstraints();
  rigidFrameCacheRevision_ = owner_->revision();
}

void ArtifactAbstractComposition::Impl::resetLayerComponentSimulation()
{
  for (const auto& layer : layerMultiIndex_) {
    if (layer) {
      layer->clearAuthoritativeComponentEvaluationState();
    }
  }
  componentSimulation_.statesByLayerId.clear();
  componentSimulation_.snapshots.clear();
  componentSimulation_.snapshotBytes = 0;
  componentSimulation_.snapshotInterval = 1;
  componentSimulation_.frame = std::numeric_limits<int64_t>::min();
  componentSimulation_.valid = false;
  componentSimulation_.authoringRevision = owner_->revision();
  rigidReplayTargetFrameForComponentState_ =
      std::numeric_limits<int64_t>::min();
  jointSignatures_.clear();
  resetRigidBodySimulation();
}

void ArtifactAbstractComposition::Impl::evaluateLayerComponentSimulation(
    const FramePosition& frame, const bool interactive)
{
  static const bool profileVideoPreviewSimulation = [] {
    const char* setting = std::getenv("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP");
    return setting && setting[0] != '\0' && setting[0] != '0';
  }();
  const auto profileStart = profileVideoPreviewSimulation
      ? std::chrono::steady_clock::now()
      : std::chrono::steady_clock::time_point{};
  const auto profileMs = [](const std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - start)
        .count();
  };
  const int64_t frameNumber = frame.framePosition();
  const std::uint64_t currentAuthoringRevision = owner_->revision();
  if (componentSimulation_.valid &&
      componentSimulation_.authoringRevision != currentAuthoringRevision) {
    for (const auto& layer : layerMultiIndex_) {
      if (layer) layer->clearAuthoritativeComponentEvaluationState();
    }
    componentSimulation_.statesByLayerId.clear();
    componentSimulation_.snapshots.clear();
    componentSimulation_.snapshotBytes = 0;
    componentSimulation_.snapshotInterval = 1;
    componentSimulation_.frame = std::numeric_limits<int64_t>::min();
    componentSimulation_.valid = false;
    componentSimulation_.authoringRevision = currentAuthoringRevision;
    rigidReplayTargetFrameForComponentState_ =
        std::numeric_limits<int64_t>::min();
  }
  const bool rigidReplayProducedComponentState =
      rigidReplayTargetFrameForComponentState_ == frameNumber;
  rigidReplayTargetFrameForComponentState_ =
      std::numeric_limits<int64_t>::min();
  const double smokeFrameRate = std::max(
      1.0, static_cast<double>(frameRate_.framerate()));
  for (const auto& layer : layerMultiIndex_) {
    if (!layer || !layer->hasFluidSmokeComponent()) continue;
    layer->goToFrame(frameNumber);
    layer->advanceFluidSmokeSimulation(frameNumber, smokeFrameRate);
  }
  if (componentSimulation_.valid &&
      frameNumber != componentSimulation_.frame) {
    const auto cached = componentSimulation_.snapshots.constFind(frameNumber);
    if (cached != componentSimulation_.snapshots.cend()) {
      bool restored = true;
      QHash<QString, LayerEvaluationState> restoredStates;
      for (auto it = cached->statesByLayerId.cbegin();
           it != cached->statesByLayerId.cend(); ++it) {
        const auto layer = layerMultiIndex_.findById(LayerID(it.key()));
        const auto runtime = cached->runtimeByLayerId.constFind(it.key());
        if (!layer || runtime == cached->runtimeByLayerId.cend()) {
          restored = false;
          break;
        }
        layer->goToFrame(frameNumber);
        if (!layer->restoreComponentRuntimeSnapshot(*runtime)) {
          restored = false;
          break;
        }
        LayerEvaluationState state = it.value();
        state.pendingFractures.clear();
        state.pendingParticleSpawns.clear();
        layer->setAuthoritativeComponentEvaluationState(
            state, layer->currentFrame());
        restoredStates.insert(it.key(), std::move(state));
      }
      if (restored) {
        componentSimulation_.statesByLayerId = std::move(restoredStates);
        componentSimulation_.frame = frameNumber;
        componentSimulation_.valid = true;
        componentSimulation_.authoringRevision = owner_->revision();
        return;
      }
      componentSimulation_.snapshotBytes -= std::min(
          componentSimulation_.snapshotBytes, cached->estimatedBytes);
      componentSimulation_.snapshots.remove(frameNumber);
    }
  }

  if (componentSimulation_.valid &&
      frameNumber == componentSimulation_.frame) {
    // A same-frame re-evaluation may be caused by an authoring edit. Older
    // snapshots can no longer be assumed to match the current descriptors.
    componentSimulation_.snapshots.clear();
    componentSimulation_.snapshotBytes = 0;
  }
  const bool sequential = componentSimulation_.valid &&
      frameNumber == componentSimulation_.frame + 1;
  const bool discontinuousSeek = componentSimulation_.valid &&
      frameNumber != componentSimulation_.frame && !sequential;
  const auto previousStates = componentSimulation_.statesByLayerId;
  const float fps = std::max(
      1.0f, static_cast<float>(frameRate_.framerate()));
  const float fixedDeltaSeconds = 1.0f / fps;

  struct SimulationLayerEntry {
    ArtifactAbstractLayerPtr layer;
    ArtifactCore::NamedVector<CloneRenderInstance> instances{
        ArtifactCore::ContainerName{"Composition.SimulationInstances"}};
    ArtifactCore::NamedVector<QVector3D> velocities{
        ArtifactCore::ContainerName{"Composition.SimulationVelocities"}};
    ArtifactCore::NamedVector<LayerMotionIntent> intents{
        ArtifactCore::ContainerName{"Composition.SimulationIntents"}};
    ArtifactCore::NamedVector<LayerContactEvent> contacts{
        ArtifactCore::ContainerName{"Composition.SimulationContacts"}};
    bool crowdEnabled = false;
    bool collisionEnabled = false;
    bool collideWithOthers = true;
    bool selfCollision = true;
    std::uint8_t collisionLayer = 0;
    std::uint16_t collisionMask = 0xFFFF;
  };
  ArtifactCore::NamedVector<SimulationLayerEntry> entries{
      ArtifactCore::ContainerName{"Composition.SimulationLayerEntries"}};

  const auto layerEvaluationStart = profileStart;
  std::size_t profiledLayerIndex = 0;
  for (const auto& layer : layerMultiIndex_) {
    const auto layerStart = profileVideoPreviewSimulation
        ? std::chrono::steady_clock::now()
        : std::chrono::steady_clock::time_point{};
    if (discontinuousSeek && !rigidReplayProducedComponentState && layer &&
        (layerBooleanProperty(
             layer, QStringLiteral("fracture.enabled"), false) ||
         layerBooleanProperty(
             layer, QStringLiteral("component.particleEmitter.enabled"), false))) {
      layer->resetFractureState();
    }
    if (!layer || !layer->isActiveAt(frame)) {
      if (layer) {
        layer->clearAuthoritativeComponentEvaluationState();
        // An inactive layer stops running its script, so the lifecycle has to
        // wind down here; otherwise OnDisable/OnDestroy would never fire.
        const ScriptSelfLayerScope inactiveScope(layer);
        layer->advanceScriptLifecycle(
            ArtifactAbstractLayer::ScriptRunState::Unbound);
      }
      continue;
    }
    layer->goToFrame(frameNumber);
    // Intent-phase script components run before the arrangement/dynamics
    // simulation below. Scripts are independent of the cloner simulation, so
    // they evaluate even when crowd/collision are both off.
    {
      // Publishes this layer so host callbacks can resolve "self".
      const ScriptSelfLayerScope selfLayerScope(layer);
      const bool scriptEnabled = layerBooleanProperty(
          layer, QStringLiteral("component.script.enabled"), false);
      const double timeSeconds = static_cast<double>(frameNumber) / fps;
      // Publishes the frame so time-defaulting helpers (wiggle, random) read
      // the same base the hook is running on.
      const ScriptSelfFrameScope selfFrameScope(frameNumber, timeSeconds);
      if (scriptEnabled) {
        // Lifecycle first: OnCreate/OnStart/OnEnable must land before the first
        // OnUpdate of the same frame.
        layer->advanceScriptLifecycle(
            ArtifactAbstractLayer::ScriptRunState::Enabled);
        layer->evaluateScriptFrame(frameNumber, timeSeconds,
                                   static_cast<double>(fixedDeltaSeconds));
      } else {
        // Disabled or unbound: fire OnDisable/OnDestroy exactly once.
        layer->advanceScriptLifecycle(
            ArtifactAbstractLayer::ScriptRunState::Unbound);
      }
    }
    const bool crowdEnabled = layerBooleanProperty(
        layer, QStringLiteral("component.crowd.enabled"), false);
    const bool collisionEnabled = layerBooleanProperty(
        layer, QStringLiteral("component.collision.enabled"), false);
    const bool hasBreakSpawn = std::any_of(
        pendingJointBreakSpawns_.begin(), pendingJointBreakSpawns_.end(),
        [&layer](const PendingJointBreakSpawn& spawn) {
          return spawn.ownerLayerId == layer->id().toString();
        });
    if (!crowdEnabled && !collisionEnabled && !hasBreakSpawn) {
      layer->clearAuthoritativeComponentEvaluationState();
      if (profileVideoPreviewSimulation) {
        std::fprintf(stderr,
                     "[VideoPreviewSimulationProfile] frame=%lld layer=%zu "
                     "layerMs=%.2f active=1 simulated=0\n",
                     static_cast<long long>(frameNumber), profiledLayerIndex,
                     profileMs(layerStart));
      }
      ++profiledLayerIndex;
      continue;
    }

    SimulationLayerEntry entry;
    entry.layer = layer;
    entry.crowdEnabled = crowdEnabled;
    entry.collisionEnabled = collisionEnabled;
    entry.collideWithOthers = layerBooleanProperty(
        layer, QStringLiteral("component.collision.collideWithOthers"), true);
    entry.selfCollision = layerBooleanProperty(
        layer, QStringLiteral("component.collision.selfCollision"), true);
    entry.collisionLayer = static_cast<std::uint8_t>(std::clamp(
        layerIntProperty(
            layer, QStringLiteral("component.collision.collisionLayer"), 0),
        0, 15));
    entry.collisionMask = static_cast<std::uint16_t>(std::clamp(
        layerIntProperty(
            layer, QStringLiteral("component.collision.collisionMask"), 65535),
        0, 65535));
    entry.instances = ArtifactCore::NamedVector<CloneRenderInstance>::fromStdVector(
        ArtifactCore::ContainerName{"Composition.SimulationInstances"},
        cloneRenderInstancesForSimulation(layer.get(),
                                          layer->getGlobalTransform4x4()));
    if (entry.instances.empty() && !hasBreakSpawn) {
      layer->clearAuthoritativeComponentEvaluationState();
      continue;
    }
    entry.velocities.resize(entry.instances.size());
    std::fill(entry.velocities.begin(), entry.velocities.end(), QVector3D());

    const auto previous = previousStates.constFind(layer->id().toString());
    if (sequential && previous != previousStates.cend() &&
        previous->instances.size() == entry.instances.size()) {
      for (std::size_t index = 0; index < entry.instances.size(); ++index) {
        entry.instances[index].transform = previous->instances[index].transform;
        entry.velocities[index] = previous->instances[index].linearVelocity;
      }
    }

    if (crowdEnabled && entry.instances.size() > 1U) {
      QVector3D centroid;
      for (const auto& instance : entry.instances) {
        centroid += instance.transform.column(3).toVector3D();
      }
      centroid /= static_cast<float>(entry.instances.size());

      const float cohesion = layerFloatProperty(
          layer, QStringLiteral("component.crowd.cohesion"), 0.5f);
      const float separation = layerFloatProperty(
          layer, QStringLiteral("component.crowd.separation"), 0.5f);
      const float alignment = layerFloatProperty(
          layer, QStringLiteral("component.crowd.alignment"), 0.5f);
      const float maxSpeed = std::max(
          0.0f, layerFloatProperty(
                    layer, QStringLiteral("component.crowd.maxSpeed"), 120.0f));
      const float jitter = layerFloatProperty(
          layer, QStringLiteral("component.crowd.jitter"), 0.1f);
      const float timeSeconds = static_cast<float>(frameNumber) / fps;

      for (std::size_t index = 0; index < entry.instances.size(); ++index) {
        auto& instance = entry.instances[index];
        const QVector3D position = instance.transform.column(3).toVector3D();
        QVector3D towardCenter = centroid - position;
        QVector3D awayFromCenter = position - centroid;
        if (!towardCenter.isNull()) {
          towardCenter.normalize();
        }
        if (!awayFromCenter.isNull()) {
          awayFromCenter.normalize();
        }
        const float phase = static_cast<float>(index) * 1.61803398875f;
        QVector3D sharedHeading(std::cos(timeSeconds * 0.7f),
                                std::sin(timeSeconds * 0.7f), 0.0f);
        QVector3D jitterHeading(
            std::sin(timeSeconds * 2.1f + phase),
            std::cos(timeSeconds * 1.7f + phase * 0.5f), 0.0f);
        QVector3D desired = towardCenter * cohesion +
                            awayFromCenter * separation +
                            sharedHeading * alignment +
                            jitterHeading * jitter;
        if (!desired.isNull()) {
          desired.normalize();
          desired *= maxSpeed;
        }
        const float response = interactive ? 0.35f : 0.2f;
        entry.velocities[index] =
            entry.velocities[index] * (1.0f - response) + desired * response;
        QMatrix4x4 delta;
        delta.translate(entry.velocities[index] * fixedDeltaSeconds);
        instance.transform = delta * instance.transform;

        LayerMotionIntent intent;
        intent.entityId.ownerLayerId = layer->id().toString();
        intent.entityId.componentId = QStringLiteral("builtin.crowd");
        intent.entityId.localId = index;
        intent.desiredVelocity = desired;
        intent.desiredFacing = desired.isNull()
            ? QVector3D(1.0f, 0.0f, 0.0f)
            : desired.normalized();
        intent.weight = 1.0f;
        entry.intents.push_back(intent);
      }
    }
    entries.push_back(std::move(entry));
    if (profileVideoPreviewSimulation) {
      std::fprintf(stderr,
                   "[VideoPreviewSimulationProfile] frame=%lld layer=%zu "
                   "layerMs=%.2f active=1 simulated=1\n",
                   static_cast<long long>(frameNumber), profiledLayerIndex,
                   profileMs(layerStart));
    }
    ++profiledLayerIndex;
  }
  if (profileVideoPreviewSimulation) {
    std::fprintf(stderr,
                 "[VideoPreviewSimulationProfile] frame=%lld "
                 "layerEvaluationMs=%.2f layers=%zu\n",
                 static_cast<long long>(frameNumber),
                 profileMs(layerEvaluationStart), profiledLayerIndex);
  }

  const auto boundsForInstance = [](const SimulationLayerEntry& entry,
                                    const CloneRenderInstance& instance) {
    const QRectF local = entry.layer ? entry.layer->localBounds() : QRectF{};
    if (!local.isValid()) {
      return QRectF{};
    }
    const QVector3D topLeft = instance.transform.map(
        QVector3D(static_cast<float>(local.left()),
                  static_cast<float>(local.top()), 0.0f));
    const QVector3D topRight = instance.transform.map(
        QVector3D(static_cast<float>(local.right()),
                  static_cast<float>(local.top()), 0.0f));
    const QVector3D bottomLeft = instance.transform.map(
        QVector3D(static_cast<float>(local.left()),
                  static_cast<float>(local.bottom()), 0.0f));
    const QVector3D bottomRight = instance.transform.map(
        QVector3D(static_cast<float>(local.right()),
                  static_cast<float>(local.bottom()), 0.0f));
    const qreal minX = std::min({static_cast<qreal>(topLeft.x()),
                                 static_cast<qreal>(topRight.x()),
                                 static_cast<qreal>(bottomLeft.x()),
                                 static_cast<qreal>(bottomRight.x())});
    const qreal maxX = std::max({static_cast<qreal>(topLeft.x()),
                                 static_cast<qreal>(topRight.x()),
                                 static_cast<qreal>(bottomLeft.x()),
                                 static_cast<qreal>(bottomRight.x())});
    const qreal minY = std::min({static_cast<qreal>(topLeft.y()),
                                 static_cast<qreal>(topRight.y()),
                                 static_cast<qreal>(bottomLeft.y()),
                                 static_cast<qreal>(bottomRight.y())});
    const qreal maxY = std::max({static_cast<qreal>(topLeft.y()),
                                 static_cast<qreal>(topRight.y()),
                                 static_cast<qreal>(bottomLeft.y()),
                                 static_cast<qreal>(bottomRight.y())});
    return QRectF(minX, minY, maxX - minX, maxY - minY);
  };

  const float floorY = static_cast<float>(settings_.compositionSize().height());
  for (auto& entry : entries) {
    if (!entry.collisionEnabled) {
      continue;
    }
    for (std::size_t index = 0; index < entry.instances.size(); ++index) {
      const QRectF bounds = boundsForInstance(entry, entry.instances[index]);
      if (!bounds.isValid() || bounds.bottom() <= floorY) {
        continue;
      }
      QMatrix4x4 correction;
      correction.translate(0.0f,
          floorY - static_cast<float>(bounds.bottom()), 0.0f);
      entry.instances[index].transform =
          correction * entry.instances[index].transform;
      entry.velocities[index].setY(
          -entry.velocities[index].y() * 0.25f);
    }
  }

  for (int pass = 0; pass < 2; ++pass) {
    bool resolvedAny = false;
    for (std::size_t firstEntryIndex = 0;
         firstEntryIndex < entries.size(); ++firstEntryIndex) {
      auto& firstEntry = entries[firstEntryIndex];
      if (!firstEntry.collisionEnabled) {
        continue;
      }
      for (std::size_t firstIndex = 0;
           firstIndex < firstEntry.instances.size(); ++firstIndex) {
        const QRectF firstBounds = boundsForInstance(
            firstEntry, firstEntry.instances[firstIndex]);
        if (!firstBounds.isValid()) {
          continue;
        }
        for (std::size_t secondEntryIndex = firstEntryIndex;
             secondEntryIndex < entries.size(); ++secondEntryIndex) {
          auto& secondEntry = entries[secondEntryIndex];
          if (!secondEntry.collisionEnabled) {
            continue;
          }
          if (secondEntryIndex == firstEntryIndex) {
            // Same-layer clone pairs are filtered separately from Box2D's
            // cross-body category/mask filtering.
            const std::uint16_t ownCategory = static_cast<std::uint16_t>(
                std::uint16_t{1} << firstEntry.collisionLayer);
            if (!firstEntry.selfCollision ||
                (firstEntry.collisionMask & ownCategory) == 0) {
              continue;
            }
          } else {
            const std::uint16_t firstCategory = static_cast<std::uint16_t>(
                std::uint16_t{1} << firstEntry.collisionLayer);
            const std::uint16_t secondCategory = static_cast<std::uint16_t>(
                std::uint16_t{1} << secondEntry.collisionLayer);
            if (!firstEntry.collideWithOthers ||
                !secondEntry.collideWithOthers ||
                (firstEntry.collisionMask & secondCategory) == 0 ||
                (secondEntry.collisionMask & firstCategory) == 0) {
              continue;
            }
          }
          const std::size_t secondStart =
              secondEntryIndex == firstEntryIndex ? firstIndex + 1 : 0;
          for (std::size_t secondIndex = secondStart;
               secondIndex < secondEntry.instances.size(); ++secondIndex) {
            const QRectF secondBounds = boundsForInstance(
                secondEntry, secondEntry.instances[secondIndex]);
            if (!secondBounds.isValid() ||
                !firstBounds.intersects(secondBounds)) {
              continue;
            }
            const QRectF overlap = firstBounds.intersected(secondBounds);
            if (!overlap.isValid() || overlap.isEmpty()) {
              continue;
            }
            QMatrix4x4 correction;
            QVector3D normal;
            if (overlap.width() <= overlap.height()) {
              const float direction = firstBounds.center().x() <=
                      secondBounds.center().x() ? 1.0f : -1.0f;
              correction.translate(
                  direction * static_cast<float>(overlap.width() + 0.5),
                  0.0f, 0.0f);
              normal = QVector3D(direction, 0.0f, 0.0f);
              secondEntry.velocities[secondIndex].setX(
                  0.0f);
            } else {
              const float direction = firstBounds.center().y() <=
                      secondBounds.center().y() ? 1.0f : -1.0f;
              correction.translate(
                  0.0f,
                  direction * static_cast<float>(overlap.height() + 0.5),
                  0.0f);
              normal = QVector3D(0.0f, direction, 0.0f);
              secondEntry.velocities[secondIndex].setY(
                  0.0f);
            }
            secondEntry.instances[secondIndex].transform =
                correction * secondEntry.instances[secondIndex].transform;

            LayerContactEvent contact;
            contact.first.ownerLayerId = firstEntry.layer->id().toString();
            contact.first.componentId = QStringLiteral("builtin.collision");
            contact.first.localId = firstIndex;
            contact.second.ownerLayerId = secondEntry.layer->id().toString();
            contact.second.componentId = QStringLiteral("builtin.collision");
            contact.second.localId = secondIndex;
            contact.position = QVector3D(
                static_cast<float>(overlap.center().x()),
                static_cast<float>(overlap.center().y()), 0.0f);
            contact.normal = normal;
            contact.impulse = static_cast<float>(
                std::max(overlap.width(), overlap.height()));
            firstEntry.contacts.push_back(contact);
            if (secondEntryIndex != firstEntryIndex) {
              secondEntry.contacts.push_back(contact);
            }
            resolvedAny = true;
          }
        }
      }
    }
    if (!resolvedAny) {
      break;
    }
  }

  componentSimulation_.statesByLayerId.clear();
  for (auto& entry : entries) {
    LayerEvaluationState state;
    state.intents = std::move(entry.intents);
    state.contacts = std::move(entry.contacts);
    QSet<QString> previousContactKeys;
    const bool canDeduplicateEvents = componentSimulation_.valid &&
        (frameNumber == componentSimulation_.frame || sequential);
    const auto previous = previousStates.constFind(entry.layer->id().toString());
    const auto entityKey = [](const SimulationEntityId& entity) {
      return QStringLiteral("%1:%2:%3:%4")
          .arg(entity.ownerLayerId, entity.componentId)
          .arg(static_cast<qulonglong>(entity.localId))
          .arg(entity.generation);
    };
    const auto contactKey = [&entityKey](const LayerContactEvent& contact) {
      QString first = entityKey(contact.first);
      QString second = entityKey(contact.second);
      if (second < first) {
        std::swap(first, second);
      }
      return first + QLatin1Char('|') + second;
    };
    if (canDeduplicateEvents && previous != previousStates.cend()) {
      for (const auto& contact : previous->contacts) {
        previousContactKeys.insert(contactKey(contact));
      }
    }

    const bool fractureEnabled = layerBooleanProperty(
        entry.layer, QStringLiteral("fracture.enabled"), false);
    const bool emitterEnabled = layerBooleanProperty(
        entry.layer, QStringLiteral("component.particleEmitter.enabled"), false);
    const float crackThreshold = std::max(
        0.0f, layerFloatProperty(
                  entry.layer, QStringLiteral("fracture.crackThreshold"), 0.35f));
    const float impactSensitivity = std::max(
        0.0f, layerFloatProperty(
                  entry.layer, QStringLiteral("fracture.impactSensitivity"), 1.0f));
    const auto fragmentCount = static_cast<std::uint32_t>(std::clamp(
        static_cast<int>(std::llround(layerFloatProperty(
            entry.layer, QStringLiteral("fracture.shardCount"), 12.0f))),
        1, 4096));
    const auto particleCount = static_cast<std::uint32_t>(std::clamp(
        static_cast<int>(std::llround(layerFloatProperty(
            entry.layer, QStringLiteral("component.particleEmitter.count"), 16.0f))),
        0, 100000));
    const float particleSpeed = std::max(
        0.0f, layerFloatProperty(
                  entry.layer, QStringLiteral("component.particleEmitter.speed"), 120.0f));
    const auto deterministicEventSeed = [frameNumber](
        const QString& layerId, const std::uint64_t localId) {
      std::uint32_t hash = 2166136261u;
      const QByteArray bytes = layerId.toUtf8();
      for (const char byte : bytes) {
        hash ^= static_cast<std::uint8_t>(byte);
        hash *= 16777619u;
      }
      hash ^= static_cast<std::uint32_t>(frameNumber);
      hash *= 16777619u;
      hash ^= static_cast<std::uint32_t>(localId);
      return hash;
    };
    for (const auto& contact : state.contacts) {
      if (previousContactKeys.contains(contactKey(contact))) {
        continue;
      }
      const bool ownsFirst =
          contact.first.ownerLayerId == entry.layer->id().toString();
      const bool ownsSecond =
          contact.second.ownerLayerId == entry.layer->id().toString();
      if (!ownsFirst && !ownsSecond) {
        continue;
      }
      const SimulationEntityId source = ownsFirst ? contact.first : contact.second;
      const QVector3D outwardNormal = ownsFirst ? -contact.normal : contact.normal;
      const float damage = std::max(0.0f, contact.impulse * impactSensitivity);
      if (fractureEnabled && damage >= crackThreshold) {
        LayerFractureEvent fracture;
        fracture.source = source;
        fracture.position = contact.position;
        fracture.impulse = outwardNormal * contact.impulse;
        fracture.damage = damage;
        fracture.requestedFragmentCount = fragmentCount;
        state.pendingFractures.push_back(std::move(fracture));
      }
      if (emitterEnabled && particleCount > 0U) {
        LayerParticleSpawnEvent spawn;
        spawn.source = source;
        spawn.position = contact.position;
        spawn.velocity = outwardNormal * particleSpeed;
        spawn.count = particleCount;
        spawn.seed = deterministicEventSeed(
            entry.layer->id().toString(), source.localId);
        state.pendingParticleSpawns.push_back(std::move(spawn));
      }
    }
    // Joint-break bursts queued during the rigid step that produced this
    // frame (see evaluateJointBreaks). Drained once, here, mirroring the
    // contact-driven spawns above; the authoritative consumer converts the
    // world-space position/velocity to layer-local space.
    for (auto it = pendingJointBreakSpawns_.begin();
         it != pendingJointBreakSpawns_.end();) {
      if (it->ownerLayerId != entry.layer->id().toString() ||
          it->frame > frameNumber) {
        ++it;
        continue;
      }
      if (emitterEnabled && it->count > 0U) {
        LayerParticleSpawnEvent spawn;
        spawn.source.ownerLayerId = entry.layer->id().toString();
        spawn.source.componentId = QStringLiteral("builtin.joint");
        spawn.source.localId = 0;
        spawn.position = QVector3D(
            static_cast<float>(it->position.x()),
            static_cast<float>(it->position.y()), 0.0f);
        spawn.velocity = it->velocity;
        spawn.count = it->count;
        spawn.seed = it->seed;
        state.pendingParticleSpawns.push_back(std::move(spawn));
      }
      it = pendingJointBreakSpawns_.erase(it);
    }
    state.instances.reserve(entry.instances.size());
    for (std::size_t index = 0; index < entry.instances.size(); ++index) {
      LayerInstanceState instanceState;
      instanceState.entityId.ownerLayerId = entry.layer->id().toString();
      instanceState.entityId.componentId = QStringLiteral("builtin.cloner");
      instanceState.entityId.localId = index;
      instanceState.transform = entry.instances[index].transform;
      instanceState.linearVelocity = entry.velocities[index];
      instanceState.opacity = entry.instances[index].weight;
      instanceState.active = true;
      state.instances.push_back(std::move(instanceState));
    }
    entry.layer->setAuthoritativeComponentEvaluationState(
        state, entry.layer->currentFrame());
    componentSimulation_.statesByLayerId.insert(
        entry.layer->id().toString(), std::move(state));
  }
  if (owner_->revision() == currentAuthoringRevision) {
    for (const auto& layer : layerMultiIndex_) {
      if (!layer || !layer->isActiveAt(frame) ||
          (!layerBooleanProperty(
               layer, QStringLiteral("fracture.enabled"), false) &&
           !layerBooleanProperty(
               layer, QStringLiteral("component.particleEmitter.enabled"),
               false))) {
        continue;
      }
      const QString layerId = layer->id().toString();
      if (componentSimulation_.statesByLayerId.contains(layerId)) {
        continue;
      }
      LayerEvaluationState state;
      layer->setAuthoritativeComponentEvaluationState(
          state, layer->currentFrame());
      componentSimulation_.statesByLayerId.insert(layerId, std::move(state));
    }
  }
  if (owner_->revision() != currentAuthoringRevision) {
    componentSimulation_.snapshots.clear();
    componentSimulation_.snapshotBytes = 0;
  }
  componentSimulation_.frame = frameNumber;
  componentSimulation_.valid = true;
  componentSimulation_.authoringRevision = owner_->revision();
  if (componentSimulation_.authoringRevision != currentAuthoringRevision ||
      (componentSimulation_.snapshotInterval > 1 &&
       frameNumber % componentSimulation_.snapshotInterval != 0)) {
    return;
  }

  ComponentSimulationSession::Snapshot snapshot;
  snapshot.statesByLayerId = componentSimulation_.statesByLayerId;
  for (auto it = componentSimulation_.statesByLayerId.cbegin();
       it != componentSimulation_.statesByLayerId.cend(); ++it) {
    snapshot.estimatedBytes +=
        sizeof(LayerEvaluationState) +
        it->instances.size() * sizeof(LayerInstanceState) +
        it->intents.size() * sizeof(LayerMotionIntent) +
        it->contacts.size() * sizeof(LayerContactEvent) +
        it->pendingFractures.size() * sizeof(LayerFractureEvent) +
        it->pendingParticleSpawns.size() * sizeof(LayerParticleSpawnEvent);
    if (const auto layer = layerMultiIndex_.findById(LayerID(it.key()))) {
      auto runtime = layer->captureComponentRuntimeSnapshot();
      snapshot.estimatedBytes += runtime.estimatedBytes;
      snapshot.runtimeByLayerId.insert(it.key(), std::move(runtime));
    }
  }
  const auto existing = componentSimulation_.snapshots.constFind(frameNumber);
  if (existing != componentSimulation_.snapshots.cend()) {
    componentSimulation_.snapshotBytes -= std::min(
        componentSimulation_.snapshotBytes, existing->estimatedBytes);
  }
  componentSimulation_.snapshotBytes += snapshot.estimatedBytes;
  componentSimulation_.snapshots.insert(frameNumber, std::move(snapshot));
  constexpr std::size_t kSnapshotByteBudget = 64U * 1024U * 1024U;
  while (componentSimulation_.snapshots.size() > 120 ||
         componentSimulation_.snapshotBytes > kSnapshotByteBudget) {
    componentSimulation_.snapshotBytes -= std::min(
        componentSimulation_.snapshotBytes,
        componentSimulation_.snapshots.begin()->estimatedBytes);
    componentSimulation_.snapshots.erase(
        componentSimulation_.snapshots.begin());
  }
}

 QList<ArtifactAbstractLayerPtr> ArtifactAbstractComposition::Impl::allLayer() const
 {
  return layerMultiIndex_.all();
 }

  AppendLayerToCompositionResult ArtifactAbstractComposition::Impl::appendLayerBottom(ArtifactAbstractLayerPtr layer)
  {
      AppendLayerToCompositionResult result;
      if (!layer) {
          result.success = false;
          result.error = AppendLayerToCompositionError::LayerNotFound;
          return result;
      }
      const bool alreadyAttached = layer->compositionObject() == owner_;
      layer->setComposition(owner_);
      if (!alreadyAttached && !layer->isCompositionAttachmentReady()) {
          layer->setComposition(static_cast<QObject*>(nullptr));
          result.success = false;
          result.error = AppendLayerToCompositionError::LayerInitializationFailed;
          result.message = QString("Layer initialization failed");
          return result;
      }
      
      const int64_t currentOut = layer->outPoint().framePosition();
      const int64_t currentIn = layer->inPoint().framePosition();
      const int64_t currentStart = layer->startTime().framePosition();
      const int64_t compEnd = frameRange_.end();
      
      if (currentOut == 300 && currentIn == 0 && currentStart == 0 && compEnd > 0) {
          layer->setOutPoint(FramePosition(compEnd));
      }
      
      layerMultiIndex_.insertAt(0, layer, layer->id(), layer->type_index());
      if (!suppressLayerChangedEvents_) {
          refreshTimelineTransitionLayerStackIndices();
      }
      CompositionNode node;
      node.id = layer->id().toString();
      node.order = layerMultiIndex_.indexOf(layer);
  node.kind = layer->isGroupLayer() ? CompositionNodeKind::GroupContainer
                                   : CompositionNodeKind::Layer;
  if (layer->isGroupLayer()) {
    node.properties[QStringLiteral("outputMode")] = 0;
    node.properties[QStringLiteral("activeChildId")] = QString{};
    node.properties[QStringLiteral("enabled")] = layer->isVisible();
    node.properties[QStringLiteral("opacity")] = static_cast<double>(layer->opacity());
    node.properties[QStringLiteral("blendMode")] = QStringLiteral("normal");
  }
  nodeStore_.addNode(node);
      const auto parentId = layer->parentLayerId().toString();
      if (!parentId.trimmed().isEmpty()) nodeStore_.setParent(node.id, parentId);
      invalidateThumbnailCache();
      recalculateFrameRange();
      owner_->changed();
      result.success = true;
      result.error = AppendLayerToCompositionError::None;
      ArtifactCore::globalEventBus().publish(LayerChangedEvent{
          owner_->id().toString(), layer->id().toString(),
          LayerChangedEvent::ChangeType::Created});
      return result;
  }

  void ArtifactAbstractComposition::Impl::moveLayerToIndex(const LayerID& id, int newIndex)
  {
      auto layer = layerMultiIndex_.findById(id);
      if (!layer) return;
      int oldIndex = layerMultiIndex_.indexOf(layer);
      if (oldIndex == -1) return;
      layerMultiIndex_.move(oldIndex, newIndex);
      refreshTimelineTransitionLayerStackIndices();
      nodeStore_.setOrder(id.toString(), layerMultiIndex_.indexOf(layer));
      invalidateThumbnailCache();
      owner_->changed();
      ArtifactCore::globalEventBus().publish(LayerChangedEvent{
          owner_->id().toString(), id.toString(),
          LayerChangedEvent::ChangeType::Modified});
  }

  void ArtifactAbstractComposition::Impl::bringToFront(const LayerID& id)
  {
      auto layer = layerMultiIndex_.findById(id);
      if (!layer) return;
      int oldIndex = layerMultiIndex_.indexOf(layer);
      if (oldIndex == -1) return;
      layerMultiIndex_.move(oldIndex, layerMultiIndex_.all().size() - 1);
      refreshTimelineTransitionLayerStackIndices();
      nodeStore_.setOrder(id.toString(), layerMultiIndex_.indexOf(layer));
      invalidateThumbnailCache();
      owner_->changed();
      ArtifactCore::globalEventBus().publish(LayerChangedEvent{
          owner_->id().toString(), id.toString(),
          LayerChangedEvent::ChangeType::Modified});
  }

  void ArtifactAbstractComposition::Impl::sendToBack(const LayerID& id)
  {
      auto layer = layerMultiIndex_.findById(id);
      if (!layer) return;
      int oldIndex = layerMultiIndex_.indexOf(layer);
      if (oldIndex == -1) return;
      layerMultiIndex_.move(oldIndex, 0);
      refreshTimelineTransitionLayerStackIndices();
      nodeStore_.setOrder(id.toString(), layerMultiIndex_.indexOf(layer));
      invalidateThumbnailCache();
      owner_->changed();
      ArtifactCore::globalEventBus().publish(LayerChangedEvent{
          owner_->id().toString(), id.toString(),
          LayerChangedEvent::ChangeType::Modified});
  }

 bool ArtifactAbstractComposition::Impl::hasVideo() const
 {
  for (const auto& layer : layerMultiIndex_) {
   if (layer->hasVideo())
   {
	return true;
   }
  }
 	
  return false;
 }

 bool ArtifactAbstractComposition::Impl::hasPhysicalAudioSources() const
 {
  for (const auto& layer : layerMultiIndex_) {
   if (layer && (layer->hasRigidBodyPhysics() ||
       layerBooleanProperty(layer, QStringLiteral("physics.enabled"), false) ||
       layerBooleanProperty(layer, QStringLiteral("component.collision.enabled"), false) ||
       layerBooleanProperty(layer, QStringLiteral("physics.material.enabled"), false))) {
    return true;
   }
  }
  return false;
 }

 bool ArtifactAbstractComposition::Impl::hasAudio() const
 {
  if (hasPhysicalAudioSources()) return true;
  for (const auto& layer : layerMultiIndex_) {
   if (layer->hasAudio())
   {
	return true;
   }
  }
  return false;
 }

ArtifactAbstractLayerPtr ArtifactAbstractComposition::Impl::frontMostLayer() const
{
    const auto& all = layerMultiIndex_.all();
    if (all.isEmpty()) {
      return ArtifactAbstractLayerPtr();
    }
    ArtifactAbstractLayerPtr layer = all.constLast();
    return layer;
}

ArtifactAbstractLayerPtr ArtifactAbstractComposition::Impl::backMostLayer() const
{
    const auto& all = layerMultiIndex_.all();
    if (all.isEmpty()) {
      return ArtifactAbstractLayerPtr();
    }
    ArtifactAbstractLayerPtr layer = all.constFirst();
    return layer;
}

  QVector<ArtifactAbstractLayerPtr> ArtifactAbstractComposition::Impl::allLayerBackToFront() const
  {
    QVector<ArtifactAbstractLayerPtr> v = layerMultiIndex_.all();
    std::reverse(v.begin(), v.end());
    return v;
   }

  QVector<ArtifactCore::AssetID> ArtifactAbstractComposition::Impl::getUsedAssets() const
  {
    QVector<ArtifactCore::AssetID> usedAssets;
    QSet<QString> sourcePaths;

    // Collect assets from all layers
    for (const auto& layer : layerMultiIndex_.all()) {
      if (!layer) continue;
      collectAssetSourcePaths(layer->toJson(), sourcePaths);
    }

    for (const auto& path : sourcePaths) {
      usedAssets.append(assetIdForPath(path));
    }

    return usedAssets;
  }

QJsonObject ResponsiveLayoutVariant::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("variantId"), variantId);
    obj.insert(QStringLiteral("displayName"), displayName);
    obj.insert(QStringLiteral("width"), baseSize.width());
    obj.insert(QStringLiteral("height"), baseSize.height());
    obj.insert(QStringLiteral("aspectRatio"), aspectRatio);
    obj.insert(QStringLiteral("safeArea"), QJsonObject{
        {QStringLiteral("x"), safeArea.x()},
        {QStringLiteral("y"), safeArea.y()},
        {QStringLiteral("width"), safeArea.width()},
        {QStringLiteral("height"), safeArea.height()},
    });
    obj.insert(QStringLiteral("contentAnchor"), QJsonObject{
        {QStringLiteral("x"), contentAnchor.x()},
        {QStringLiteral("y"), contentAnchor.y()},
    });
    obj.insert(QStringLiteral("layoutRules"), layoutRules);
    obj.insert(QStringLiteral("enabled"), enabled);
    return obj;
}

ResponsiveLayoutVariant ResponsiveLayoutVariant::fromJson(const QJsonObject& obj)
{
    ResponsiveLayoutVariant variant;
    variant.variantId = obj.value(QStringLiteral("variantId")).toString();
    variant.displayName = obj.value(QStringLiteral("displayName")).toString();
    const int width = obj.value(QStringLiteral("width")).toInt(0);
    const int height = obj.value(QStringLiteral("height")).toInt(0);
    variant.baseSize = QSize(width, height);
    variant.aspectRatio = obj.value(QStringLiteral("aspectRatio")).toDouble(
        height > 0 ? static_cast<double>(width) / static_cast<double>(height) : 0.0);
    const QJsonObject safeAreaObj = obj.value(QStringLiteral("safeArea")).toObject();
    variant.safeArea = QRectF(
        safeAreaObj.value(QStringLiteral("x")).toDouble(0.0),
        safeAreaObj.value(QStringLiteral("y")).toDouble(0.0),
        safeAreaObj.value(QStringLiteral("width")).toDouble(1.0),
        safeAreaObj.value(QStringLiteral("height")).toDouble(1.0));
    const QJsonObject anchorObj = obj.value(QStringLiteral("contentAnchor")).toObject();
    variant.contentAnchor = QPointF(
        anchorObj.value(QStringLiteral("x")).toDouble(0.5),
        anchorObj.value(QStringLiteral("y")).toDouble(0.5));
    variant.layoutRules = obj.value(QStringLiteral("layoutRules")).toObject();
    variant.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    if (variant.variantId.isEmpty()) {
        variant.variantId = QStringLiteral("default");
    }
    if (variant.displayName.isEmpty()) {
        variant.displayName = variant.variantId;
    }
    if (!variant.baseSize.isValid()) {
        variant.baseSize = QSize(1920, 1080);
    }
    if (variant.aspectRatio <= 0.0 && variant.baseSize.height() > 0) {
        variant.aspectRatio = static_cast<qreal>(variant.baseSize.width()) / static_cast<qreal>(variant.baseSize.height());
    }
    return variant;
}

QJsonObject ResponsiveLayoutSet::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("activeVariantId"), activeVariantId);
    obj.insert(QStringLiteral("defaultPolicy"), defaultPolicy);
    QJsonArray variantArray;
    for (const auto& variant : variants) {
        variantArray.append(variant.toJson());
    }
    obj.insert(QStringLiteral("variants"), variantArray);
    return obj;
}

ResponsiveLayoutSet ResponsiveLayoutSet::fromJson(const QJsonObject& obj)
{
    ResponsiveLayoutSet layout;
    layout.activeVariantId = obj.value(QStringLiteral("activeVariantId")).toString();
    layout.defaultPolicy = obj.value(QStringLiteral("defaultPolicy")).toString(QStringLiteral("manual"));
    const QJsonArray variantArray = obj.value(QStringLiteral("variants")).toArray();
    for (const auto& value : variantArray) {
        if (value.isObject()) {
            layout.variants.append(ResponsiveLayoutVariant::fromJson(value.toObject()));
        }
    }
    if (layout.variants.isEmpty()) {
        layout.variants.append(makeDefaultResponsiveLayoutVariant(QSize(1920, 1080)));
    }
    if (layout.activeVariantId.isEmpty() || !layout.hasVariant(layout.activeVariantId)) {
        layout.activeVariantId = layout.variants.front().variantId;
    }
    return layout;
}

bool ResponsiveLayoutSet::hasVariant(const QString& variantId) const
{
    for (const auto& variant : variants) {
        if (variant.variantId == variantId) {
            return true;
        }
    }
    return false;
}

bool CompositionTransformField::targetsLayer(const LayerID& layerId) const
{
    return targetLayerIds.contains(layerId);
}

QJsonObject CompositionTransformField::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("fieldId"), fieldId);
    obj.insert(QStringLiteral("displayName"), displayName);
    const QString requestedShape = shape.trimmed().toLower();
    const QString normalizedShape =
        requestedShape == QStringLiteral("box") ||
                requestedShape == QStringLiteral("linear") ||
                requestedShape == QStringLiteral("noise") ||
                requestedShape == QStringLiteral("solid")
            ? requestedShape
            : QStringLiteral("radial");
    obj.insert(QStringLiteral("type"), normalizedShape + QStringLiteral("-transform"));
    obj.insert(QStringLiteral("shape"), normalizedShape);
    obj.insert(QStringLiteral("enabled"), enabled);
    obj.insert(QStringLiteral("center"), QJsonObject{
        {QStringLiteral("x"), center.x()},
        {QStringLiteral("y"), center.y()},
    });
    obj.insert(QStringLiteral("radius"), radius);
    obj.insert(QStringLiteral("secondaryRadius"), secondaryRadius);
    obj.insert(QStringLiteral("rotationDegrees"), rotationDegrees);
    obj.insert(QStringLiteral("timeOffsetSeconds"), timeOffsetSeconds);
    obj.insert(QStringLiteral("strength"), strength);
    obj.insert(QStringLiteral("blendMode"), blendMode);
    obj.insert(QStringLiteral("invert"), invert);
    obj.insert(QStringLiteral("expansion"), expansion);
    obj.insert(QStringLiteral("edgeScale"), edgeScale);
    obj.insert(
        QStringLiteral("coordinateParentLayerId"),
        coordinateParentLayerId.toString());
    QJsonArray targetArray;
    for (const auto& layerId : targetLayerIds) {
        targetArray.append(layerId.toString());
    }
    obj.insert(QStringLiteral("targetLayerIds"), targetArray);
    return obj;
}

CompositionTransformField CompositionTransformField::fromJson(const QJsonObject& obj)
{
    CompositionTransformField field;
    field.fieldId = obj.value(QStringLiteral("fieldId")).toString();
    field.displayName = obj.value(QStringLiteral("displayName"))
                            .toString(QStringLiteral("Radial Transform Field"));
    field.shape = obj.value(QStringLiteral("shape")).toString().trimmed().toLower();
    if (field.shape.isEmpty()) {
        const QString legacyType = obj.value(QStringLiteral("type")).toString().trimmed().toLower();
        field.shape = legacyType.startsWith(QStringLiteral("box"))
                          ? QStringLiteral("box")
                          : legacyType.startsWith(QStringLiteral("linear"))
                                ? QStringLiteral("linear")
                                : QStringLiteral("radial");
    }
    if (field.shape != QStringLiteral("box") &&
        field.shape != QStringLiteral("linear") &&
        field.shape != QStringLiteral("noise") &&
        field.shape != QStringLiteral("solid")) {
        field.shape = QStringLiteral("radial");
    }
    if (!obj.contains(QStringLiteral("displayName")) ||
        field.displayName.trimmed().isEmpty()) {
        field.displayName = field.shape == QStringLiteral("box")
                                ? QStringLiteral("Box Transform Field")
                                : field.shape == QStringLiteral("linear")
                                      ? QStringLiteral("Linear Transform Field")
                                      : field.shape == QStringLiteral("noise")
                                            ? QStringLiteral("Noise Transform Field")
                                            : field.shape == QStringLiteral("solid")
                                                  ? QStringLiteral("Solid Transform Field")
                                                  : QStringLiteral("Radial Transform Field");
    }
    field.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    const QJsonObject centerObj = obj.value(QStringLiteral("center")).toObject();
    field.center = QPointF(
        centerObj.value(QStringLiteral("x")).toDouble(0.0),
        centerObj.value(QStringLiteral("y")).toDouble(0.0));
    field.radius = std::max<qreal>(
        0.0001, obj.value(QStringLiteral("radius")).toDouble(1.0));
    field.secondaryRadius = std::max<qreal>(
        0.0001, obj.value(QStringLiteral("secondaryRadius")).toDouble(field.radius));
    field.rotationDegrees = obj.value(QStringLiteral("rotationDegrees")).toDouble(0.0);
    field.timeOffsetSeconds =
        obj.value(QStringLiteral("timeOffsetSeconds")).toDouble(0.0);
    field.strength = obj.value(QStringLiteral("strength")).toDouble(1.0);
    field.blendMode = obj.value(QStringLiteral("blendMode"))
                          .toString(QStringLiteral("normal"))
                          .trimmed()
                          .toLower();
    if (field.blendMode.isEmpty()) {
        field.blendMode = QStringLiteral("normal");
    }
    field.invert = obj.value(QStringLiteral("invert")).toBool(false);
    field.expansion = obj.value(QStringLiteral("expansion")).toDouble(0.0);
    field.edgeScale = std::max<qreal>(
        0.0001, obj.value(QStringLiteral("edgeScale")).toDouble(1.0));
    field.coordinateParentLayerId = LayerID(
        obj.value(QStringLiteral("coordinateParentLayerId")).toString());
    const QJsonArray targetArray =
        obj.value(QStringLiteral("targetLayerIds")).toArray();
    for (const auto& value : targetArray) {
        const LayerID layerId(value.toString());
        if (!layerId.isNil() && !field.targetLayerIds.contains(layerId)) {
            field.targetLayerIds.append(layerId);
        }
    }
    return field;
}

QJsonObject CompositionAudioReactiveBinding::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("bindingId"), bindingId);
    obj.insert(QStringLiteral("source"), source);
    obj.insert(QStringLiteral("layerId"), layerId.toString());
    obj.insert(QStringLiteral("propertyPath"), propertyPath);
    obj.insert(QStringLiteral("gain"), gain);
    obj.insert(QStringLiteral("offset"), offset);
    obj.insert(QStringLiteral("clampEnabled"), clampEnabled);
    obj.insert(QStringLiteral("clampMinimum"), clampMinimum);
    obj.insert(QStringLiteral("clampMaximum"), clampMaximum);
    obj.insert(QStringLiteral("smoothing"), smoothing);
    obj.insert(QStringLiteral("attackSeconds"), attackSeconds);
    obj.insert(QStringLiteral("releaseSeconds"), releaseSeconds);
    obj.insert(QStringLiteral("invert"), invert);
    obj.insert(QStringLiteral("enabled"), enabled);
    return obj;
}

QJsonObject CompositionTimelineTransition::toJson() const
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), id);
    object.insert(QStringLiteral("name"), name);
    object.insert(QStringLiteral("kind"), kind);
    object.insert(QStringLiteral("easing"), easing);
    object.insert(QStringLiteral("leftClipName"), leftClipName);
    object.insert(QStringLiteral("rightClipName"), rightClipName);
    object.insert(QStringLiteral("leftLayerId"), leftLayerId.toString());
    object.insert(QStringLiteral("rightLayerId"), rightLayerId.toString());
    object.insert(QStringLiteral("stackPosition"), stackPosition);
    object.insert(QStringLiteral("range"), range.toJson());
    object.insert(QStringLiteral("enabled"), enabled);
    return object;
}

CompositionTimelineTransition CompositionTimelineTransition::fromJson(
    const QJsonObject& object)
{
    CompositionTimelineTransition transition;
    transition.id = object.value(QStringLiteral("id")).toString().trimmed();
    if (transition.id.isEmpty()) {
        transition.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    transition.name = object.value(QStringLiteral("name")).toString(QStringLiteral("Transition")).trimmed();
    if (transition.name.isEmpty()) transition.name = QStringLiteral("Transition");
    transition.easing = object.value(QStringLiteral("easing")).toString(QStringLiteral("Linear")).trimmed();
    if (transition.easing.isEmpty()) transition.easing = QStringLiteral("Linear");
    transition.kind = object.value(QStringLiteral("kind"))
                         .toString(QStringLiteral("Crossfade"));
    transition.leftClipName = object.value(QStringLiteral("leftClipName")).toString();
    transition.rightClipName = object.value(QStringLiteral("rightClipName")).toString();
    transition.leftLayerId = LayerID(
        object.value(QStringLiteral("leftLayerId")).toString());
    transition.rightLayerId = LayerID(
        object.value(QStringLiteral("rightLayerId")).toString());
    transition.stackPosition = object.value(QStringLiteral("stackPosition")).toInt(-1);
    if (object.value(QStringLiteral("range")).isObject()) {
        transition.range = FrameRange::fromJson(object.value(QStringLiteral("range")).toObject());
    }
    transition.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    return transition;
}

bool CompositionTimelineTransition::isOpacityOnly() const
{
    return kind.compare(QStringLiteral("Cut"), Qt::CaseInsensitive) == 0 ||
           kind.compare(QStringLiteral("Crossfade"), Qt::CaseInsensitive) == 0 ||
           kind.compare(QStringLiteral("Dissolve"), Qt::CaseInsensitive) == 0;
}

bool CompositionTimelineTransitionEvaluation::isSourceLayer(
    const LayerID& layerId) const noexcept
{
    if (!active) return false;
    const auto& uuid = layerId.getUuid();
    return std::equal(leftLayerUuid.cbegin(), leftLayerUuid.cend(),
                      uuid.data()) ||
           std::equal(rightLayerUuid.cbegin(), rightLayerUuid.cend(),
                      uuid.data());
}

double CompositionTimelineTransitionEvaluation::opacityMultiplierForLayer(
    const LayerID& layerId) const noexcept
{
    if (!isSourceLayer(layerId)) return 1.0;
    const auto& uuid = layerId.getUuid();
    const bool leftSource = std::equal(
        leftLayerUuid.cbegin(), leftLayerUuid.cend(), uuid.data());
    if (leftSource) {
        return hardCut ? (progress >= 0.5 ? 0.0 : 1.0) : 1.0 - progress;
    }
    return hardCut ? (progress < 0.5 ? 0.0 : 1.0) : progress;
}

double CompositionTimelineTransitionEvaluation::combinedOpacityMultiplierForLayer(
    const ArtifactCore::ArtifactArray<CompositionTimelineTransitionEvaluation>& evaluations,
    const LayerID& layerId) noexcept
{
    double multiplier = 1.0;
    for (const auto& evaluation : evaluations) {
        multiplier *= evaluation.opacityMultiplierForLayer(layerId);
        if (multiplier <= 0.0) return 0.0;
    }
    return multiplier;
}

bool CompositionTimelineTransitionEvaluation::containsSourceLayer(
    const ArtifactCore::ArtifactArray<CompositionTimelineTransitionEvaluation>& evaluations,
    const LayerID& layerId) noexcept
{
    for (const auto& evaluation : evaluations) {
        if (evaluation.isSourceLayer(layerId)) return true;
    }
    return false;
}

CompositionAudioReactiveBinding CompositionAudioReactiveBinding::fromJson(
    const QJsonObject& obj)
{
    CompositionAudioReactiveBinding binding;
    binding.bindingId = obj.value(QStringLiteral("bindingId")).toString();
    binding.source = obj.value(QStringLiteral("source"))
                         .toString(QStringLiteral("amplitude"))
                         .trimmed().toLower();
    binding.layerId = LayerID(obj.value(QStringLiteral("layerId")).toString());
    binding.propertyPath =
        obj.value(QStringLiteral("propertyPath")).toString().trimmed();
    binding.gain = obj.value(QStringLiteral("gain")).toDouble(1.0);
    binding.offset = obj.value(QStringLiteral("offset")).toDouble(0.0);
    binding.clampEnabled =
        obj.value(QStringLiteral("clampEnabled")).toBool(false);
    binding.clampMinimum =
        obj.value(QStringLiteral("clampMinimum")).toDouble(0.0);
    binding.clampMaximum =
        obj.value(QStringLiteral("clampMaximum")).toDouble(1.0);
    binding.smoothing = std::clamp(
        obj.value(QStringLiteral("smoothing")).toDouble(0.0), 0.0, 1.0);
    binding.attackSeconds = std::max(
        0.0, obj.value(QStringLiteral("attackSeconds")).toDouble(0.0));
    binding.releaseSeconds = std::max(
        0.0, obj.value(QStringLiteral("releaseSeconds")).toDouble(0.0));
    binding.invert = obj.value(QStringLiteral("invert")).toBool(false);
    binding.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    return binding;
}

 QJsonObject CompositionStatePropertyOverride::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("layerId"), layerId.toString());
    obj.insert(QStringLiteral("propertyPath"), propertyPath);
    obj.insert(QStringLiteral("value"), QJsonValue::fromVariant(value));
    obj.insert(QStringLiteral("baselineValue"), QJsonValue::fromVariant(baselineValue));
    obj.insert(QStringLiteral("enabled"), enabled);
    return obj;
}

CompositionStatePropertyOverride CompositionStatePropertyOverride::fromJson(
    const QJsonObject& obj)
{
    CompositionStatePropertyOverride overrideItem;
    overrideItem.layerId = LayerID(obj.value(QStringLiteral("layerId")).toString());
    overrideItem.propertyPath = obj.value(QStringLiteral("propertyPath")).toString();
    overrideItem.value = obj.value(QStringLiteral("value")).toVariant();
    overrideItem.baselineValue = obj.value(QStringLiteral("baselineValue")).toVariant();
    overrideItem.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    return overrideItem;
}

QJsonObject CompositionStateVariant::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("stateId"), stateId);
    obj.insert(QStringLiteral("displayName"), displayName);
    obj.insert(QStringLiteral("enabled"), enabled);
    QJsonArray overrideArray;
    for (const auto& overrideItem : overrides) {
        overrideArray.append(overrideItem.toJson());
    }
    obj.insert(QStringLiteral("overrides"), overrideArray);
    return obj;
}

CompositionStateVariant CompositionStateVariant::fromJson(const QJsonObject& obj)
{
    CompositionStateVariant state;
    state.stateId = obj.value(QStringLiteral("stateId")).toString();
    state.displayName = obj.value(QStringLiteral("displayName")).toString();
    state.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    const auto overrideArray = obj.value(QStringLiteral("overrides")).toArray();
    for (const auto& value : overrideArray) {
        if (value.isObject()) {
            state.overrides.append(CompositionStatePropertyOverride::fromJson(
                value.toObject()));
        }
    }
    if (state.stateId.isEmpty()) {
        state.stateId = QStringLiteral("state");
    }
    if (state.displayName.trimmed().isEmpty()) {
        state.displayName = state.stateId;
    }
    return state;
}

bool CompositionStateVariant::hasOverride(const LayerID& layerId,
                                          const QString& propertyPath) const
{
    for (const auto& overrideItem : overrides) {
        if (overrideItem.layerId == layerId &&
            overrideItem.propertyPath == propertyPath) {
            return true;
        }
    }
    return false;
}

 ArtifactAbstractComposition::ArtifactAbstractComposition(const CompositionID& id, const ArtifactCompositionInitParams& params) :impl_(new Impl(this))
 {
  impl_->id_ = id;

  impl_->settings_.setCompositionName(params.compositionName());
   // Publish under the composition name so layer scripts can address layers in
   // sibling compositions as "CompName/LayerName".
   CompositionRegistry::global().registerComposition(
       impl_->settings_.compositionName(), this);
  impl_->settings_.setCompositionSize(QSize(params.width(), params.height()));
  // Keep init params and live composition state consistent for viewers.
  impl_->backgroundColor_ = params.backgroundColor();
  impl_->frameRate_ = params.frameRate();
  impl_->startTimeCode_ = params.startTimeCode();

  const int64_t totalFrames = std::max<int64_t>(1, params.durationFrames());
  impl_->frameRange_ = FrameRange(0, totalFrames);

  const auto workArea = params.workArea();
  if (workArea.enabled) {
   const int64_t workStart = std::clamp<int64_t>(workArea.inPoint.rescaledTo(static_cast<int64_t>(std::round(impl_->frameRate_.framerate()))), 0, totalFrames);
   const int64_t workEnd = std::clamp<int64_t>(workArea.outPoint.rescaledTo(static_cast<int64_t>(std::round(impl_->frameRate_.framerate()))), workStart, totalFrames);
   impl_->workAreaRange_ = FrameRange(workStart, workEnd);
  } else {
   impl_->workAreaRange_ = impl_->frameRange_;
  }
  impl_->responsiveLayout_ = makeDefaultResponsiveLayoutSet(impl_->settings_.compositionSize());
 }

 ArtifactAbstractComposition::~ArtifactAbstractComposition()
 {
    // Drop the registry entry before the Impl dies so no later lookup can
    // observe a dangling pointer.
    CompositionRegistry::global().unregisterComposition(
        impl_->settings_.compositionName(), this);
   ArtifactCore::PhysicsSystem::instance().unregisterCompositionRigidWorld(
       impl_->id_);
   ArtifactCore::PhysicsSystem::instance().unregisterCompositionRigidWorld3D(
       impl_->id_);
   ArtifactCore::PhysicsSystem::instance().unregisterGranularMaterialWorld(
       impl_->runtimePhysicsWorldId_);
   delete impl_;
  }

 bool ArtifactAbstractComposition::containsLayerById(const LayerID& id)
 {
  return impl_->containsLayerById(id);
 }

ArtifactAbstractLayerPtr ArtifactAbstractComposition::layerById(const LayerID& id) const
{
  ArtifactAbstractLayerPtr layer = impl_->layerMultiIndex_.findById(id);
  return layer;
}

void ArtifactAbstractComposition::syncScriptWatcher()
{
  if (impl_) {
    impl_->syncScriptWatcher();
  }
}


 void ArtifactAbstractComposition::setBackGroundColor(const FloatColor& color)
 {
  impl_->backgroundColor_ = color;
  Q_EMIT changed();
 }

 FloatColor ArtifactAbstractComposition::backgroundColor() const
 {
  return impl_->backgroundColor_;
 }

 int ArtifactAbstractComposition::colorPipelineVersion() const noexcept
 {
  return impl_ ? impl_->colorPipelineVersion_
               : CanonicalColorPipelineVersion;
 }

 void ArtifactAbstractComposition::setColorPipelineVersion(int version)
 {
  if (!impl_ || version < LegacyColorPipelineVersion ||
      version > CanonicalColorPipelineVersion) {
   return;
  }
  impl_->colorPipelineVersion_ = version;
 }

 void ArtifactAbstractComposition::Impl::addEffect(SharedPtr<ArtifactAbstractEffect> effect)
 {
  if (!effect) {
   return;
  }
  const QString uniqueId = uniqueEffectIdForComposition(
      effects_, effect->displayName().toQString(), effect->effectID().toQString());
  effect->setEffectID(UniString::fromQString(uniqueId));
  effects_.push_back(std::move(effect));
  invalidateThumbnailCache();
 }

 void ArtifactAbstractComposition::Impl::removeEffect(const UniString& effectID)
 {
  const auto it = std::remove_if(
      effects_.begin(), effects_.end(),
      [&effectID](const SharedPtr<ArtifactAbstractEffect>& effect) {
       return effect && effect->effectID() == effectID;
      });
  if (it != effects_.end()) {
   effects_.erase(it, effects_.end());
   invalidateThumbnailCache();
  }
 }

 void ArtifactAbstractComposition::Impl::clearEffects()
 {
  effects_.clear();
  invalidateThumbnailCache();
 }

 bool ArtifactAbstractComposition::Impl::moveEffect(const UniString& effectID,
                                                     int newIndex)
 {
  const auto found = std::find_if(
      effects_.begin(), effects_.end(),
      [&effectID](const SharedPtr<ArtifactAbstractEffect>& effect) {
       return effect && effect->effectID() == effectID;
      });
  if (found == effects_.end() || effects_.empty()) {
   return false;
  }
  const int oldIndex = static_cast<int>(std::distance(effects_.begin(), found));
  const int clampedIndex = std::clamp(newIndex, 0,
                                      static_cast<int>(effects_.size()) - 1);
  if (oldIndex == clampedIndex) {
   return false;
  }
  auto effect = *found;
  effects_.erase(found);
  effects_.insert(effects_.begin() + clampedIndex, std::move(effect));
  invalidateThumbnailCache();
  return true;
 }

 std::vector<SharedPtr<ArtifactAbstractEffect>>
ArtifactAbstractComposition::Impl::getEffects() const
 {
  return effects_;
 }

 SharedPtr<ArtifactAbstractEffect>
ArtifactAbstractComposition::Impl::getEffect(const UniString& effectID) const
 {
  for (const auto& effect : effects_) {
   if (effect && effect->effectID() == effectID) {
    return effect;
   }
  }
  return nullptr;
 }

 int ArtifactAbstractComposition::Impl::effectCount() const
 {
  return static_cast<int>(effects_.size());
 }

 bool ArtifactAbstractComposition::Impl::hasEnabledRasterizerEffect() const
 {
  for (const auto& effect : effects_) {
   if (effect && effect->isEnabled() &&
       effect->pipelineStage() == EffectPipelineStage::Rasterizer) {
    return true;
   }
  }
  return false;
 }

 void ArtifactAbstractComposition::addEffect(SharedPtr<ArtifactAbstractEffect> effect)
 {
  impl_->addEffect(std::move(effect));
  changed();
 }

 void ArtifactAbstractComposition::removeEffect(const UniString& effectID)
 {
  impl_->removeEffect(effectID);
  changed();
 }

 void ArtifactAbstractComposition::clearEffects()
 {
  impl_->clearEffects();
  changed();
 }

 bool ArtifactAbstractComposition::moveEffect(const UniString& effectID,
                                               int newIndex)
 {
  if (!impl_ || !impl_->moveEffect(effectID, newIndex)) {
   return false;
  }
  changed();
  return true;
 }

 std::vector<SharedPtr<ArtifactAbstractEffect>>
ArtifactAbstractComposition::getEffects() const
 {
  return impl_->getEffects();
 }

 SharedPtr<ArtifactAbstractEffect>
ArtifactAbstractComposition::getEffect(const UniString& effectID) const
 {
  return impl_->getEffect(effectID);
 }

 int ArtifactAbstractComposition::effectCount() const
 {
  return impl_->effectCount();
 }

 bool ArtifactAbstractComposition::hasEnabledRasterizerEffect() const
 {
  return impl_->hasEnabledRasterizerEffect();
 }

 uint64_t ArtifactAbstractComposition::revision() const noexcept
 {
  return impl_ ? impl_->revision_ : 0;
 }

CompositionLocalFog ArtifactAbstractComposition::localFog() const
{
    return impl_->localFog_;
}

void ArtifactAbstractComposition::setLocalFog(const CompositionLocalFog& fog)
{
    const auto finite = [](const QVector3D& value) {
        return std::isfinite(value.x()) && std::isfinite(value.y()) &&
               std::isfinite(value.z());
    };
    if (!finite(fog.minimum) || !finite(fog.maximum) || !finite(fog.tint) ||
        fog.minimum.x() >= fog.maximum.x() ||
        fog.minimum.y() >= fog.maximum.y() ||
        fog.minimum.z() >= fog.maximum.z() || !std::isfinite(fog.density) ||
        fog.density < 0.0f || !std::isfinite(fog.windSpeed)) {
        return;
    }
    if (impl_->localFog_ == fog) {
        return;
    }
    impl_->localFog_ = fog;
    Q_EMIT changed();
}
 
 void ArtifactAbstractComposition::setFramePosition(const FramePosition& position)
 {
  impl_->setFramePosition(position);
 }

  FramePosition ArtifactAbstractComposition::framePosition() const
  {
   return impl_->framePosition();
  }

 void ArtifactAbstractComposition::goToStartFrame()
 {
  impl_->goToStartFrame();
 }

 void ArtifactAbstractComposition::goToEndFrame()
 {
  impl_->goToEndFrame();
 }

void ArtifactAbstractComposition::goToFrame(int64_t frameNumber /*= 0*/)
{
  impl_->goToFrame(frameNumber);
}

void ArtifactAbstractComposition::evaluateLayerComponentSimulation(
    const FramePosition& frame, const bool interactive)
{
  impl_->evaluateLayerComponentSimulation(frame, interactive);
}

void ArtifactAbstractComposition::resetLayerComponentSimulation()
{
  impl_->resetLayerComponentSimulation();
}

bool ArtifactAbstractComposition::hasAuthoritativeLayerComponentSimulation() const
{
  return impl_->componentSimulation_.valid &&
         impl_->componentSimulation_.authoringRevision == impl_->revision_ &&
         !impl_->componentSimulation_.statesByLayerId.isEmpty();
}

bool ArtifactAbstractComposition::usesLayerComponentSimulation() const
{
  if (!impl_->pendingJointBreakSpawns_.empty()) {
    return true;
  }
  return std::any_of(
      impl_->layerMultiIndex_.begin(), impl_->layerMultiIndex_.end(),
      [](const ArtifactAbstractLayerPtr& layer) {
        return layerBooleanProperty(
                   layer, QStringLiteral("component.crowd.enabled"), false) ||
               layerBooleanProperty(
                   layer, QStringLiteral("component.collision.enabled"), false) ||
               layerBooleanProperty(
                   layer, QStringLiteral("component.joint.enabled"), false);
      });
}

bool ArtifactAbstractComposition::usesRigidBodySimulation() const
{
  return std::any_of(
      impl_->layerMultiIndex_.begin(), impl_->layerMultiIndex_.end(),
      [](const ArtifactAbstractLayerPtr& layer) {
        return layer &&
               (layer->hasRigidBodyPhysics() ||
                layer->hasRigidBody3DPhysics() ||
                layerBooleanProperty(
                    layer, QStringLiteral("component.collision.enabled"), false) ||
                layerBooleanProperty(
                    layer, QStringLiteral("component.joint.enabled"), false) ||
                layerBooleanProperty(
                    layer, QStringLiteral("fracture.enabled"), false));
      });
}

bool ArtifactAbstractComposition::hasCompleteRigidBody2DBake(
    const std::int64_t firstFrame, const std::int64_t lastFrame) const
{
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  const std::uint64_t simulationWorldId =
      impl_->runtimePhysicsWorldId_;
  if (lastFrame < firstFrame ||
      firstFrame < impl_->physics2DSimulationStartFrame_ ||
      impl_->rigidFrameCacheValidCount_ == 0 ||
      impl_->rigidFrameCacheRevision_ != impl_->revision_ ||
      !impl_->pendingJointBreakSpawns_.empty() ||
      std::any_of(
          impl_->layerMultiIndex_.begin(), impl_->layerMultiIndex_.end(),
          [](const ArtifactAbstractLayerPtr& layer) {
            return layerBooleanProperty(
                layer, QStringLiteral("component.crowd.enabled"), false);
          }) ||
      std::any_of(
          impl_->layerMultiIndex_.begin(), impl_->layerMultiIndex_.end(),
          [&physics, simulationWorldId](
              const ArtifactAbstractLayerPtr& layer) {
            if (!layer) return false;
            return layer->hasRigidBody3DPhysics() ||
                layer->hasSoftBodyPhysics() || layer->hasCloth3DPhysics() ||
                layer->hasFluidSmokeComponent() ||
                static_cast<bool>(physics.getFluidSolver(layer->id())) ||
                static_cast<bool>(physics.getMaterialSolver(layer->id())) ||
                static_cast<bool>(physics.getGranularMaterialSolver(
                    simulationWorldId, layer->id())) ||
                layerBooleanProperty(
                    layer, QStringLiteral("component.script.enabled"),
                    false) ||
                layerBooleanProperty(
                    layer, QStringLiteral("fracture.enabled"), false) ||
                layerBooleanProperty(
                    layer,
                    QStringLiteral("component.particleEmitter.enabled"),
                    false);
          })) {
    return false;
  }

  std::size_t visitedFrames = 0;
  for (int64_t frame = firstFrame;; ++frame) {
    const auto* checkpoint = impl_->findRigidFrameCacheEntry(frame);
    if (++visitedFrames > impl_->rigidFrameCacheValidCount_ ||
        !checkpoint || !checkpoint->rigid2DOnlyCheckpoint ||
        !physics.canRestoreCompositionRigid2DSnapshot(id(), frame)) {
      return false;
    }
    if (frame == lastFrame) return true;
    if (frame == std::numeric_limits<int64_t>::max()) return false;
  }
}

bool ArtifactAbstractComposition::restoreRigidBody2DBakeFrame(
    const std::int64_t frame)
{
  if (frame < impl_->physics2DSimulationStartFrame_) return false;
  const auto* checkpoint = impl_->findRigidFrameCacheEntry(frame);
  return impl_->rigidFrameCacheRevision_ == impl_->revision_ &&
      checkpoint && checkpoint->rigid2DOnlyCheckpoint &&
      ArtifactCore::PhysicsSystem::instance()
          .restoreCompositionRigid2DSnapshot(id(), frame);
}

QJsonObject ArtifactAbstractComposition::exportLayerComponentSimulationBake() const
{
  const bool componentHistoryCurrent =
      impl_->componentSimulation_.valid &&
      impl_->componentSimulation_.authoringRevision == impl_->revision_;
  const auto rigidSnapshots = [this]() {
    auto& physics = ArtifactCore::PhysicsSystem::instance();
    if (impl_->rigidFrameCacheRevision_ != impl_->revision_) {
      return decltype(physics.compositionRigidSnapshotFrames(id())){};
    }
    return physics.compositionRigidSnapshotFrames(id());
  }();
  if (!componentHistoryCurrent && rigidSnapshots.empty()) {
    return {};
  }
  const int64_t bakedCurrentFrame = componentHistoryCurrent
      ? impl_->componentSimulation_.frame
      : impl_->position_.framePosition();

  const auto descriptorHash = [this]() {
    QJsonArray descriptors;
    for (const auto& layer : impl_->layerMultiIndex_) {
      if (!layer) continue;
      descriptors.append(QJsonObject{
          {QStringLiteral("layerId"), layer->id().toString()},
          {QStringLiteral("authoring"),
           layerComponentBakeAuthoringState(layer)}});
    }
    const QSize size = impl_->settings_.compositionSize();
    const QJsonObject authoring{
        {QStringLiteral("width"), size.width()},
        {QStringLiteral("height"), size.height()},
        {QStringLiteral("layers"), descriptors}};
    return QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(authoring).toJson(QJsonDocument::Compact),
        QCryptographicHash::Sha256).toHex());
  };

  QMap<int64_t, Impl::ComponentSimulationSession::Snapshot> snapshots;
  if (componentHistoryCurrent) {
    snapshots = impl_->componentSimulation_.snapshots;
  }
  Impl::ComponentSimulationSession::Snapshot current;
  if (componentHistoryCurrent) {
    current.statesByLayerId = impl_->componentSimulation_.statesByLayerId;
  }
  for (auto it = current.statesByLayerId.cbegin();
       it != current.statesByLayerId.cend(); ++it) {
    const auto layer = impl_->layerMultiIndex_.findById(LayerID(it.key()));
    if (!layer) continue;
    auto runtime = layer->captureComponentRuntimeSnapshot();
    current.estimatedBytes += sizeof(LayerEvaluationState) +
        it->instances.size() * sizeof(LayerInstanceState) +
        it->intents.size() * sizeof(LayerMotionIntent) +
        it->contacts.size() * sizeof(LayerContactEvent) +
        runtime.estimatedBytes;
    current.runtimeByLayerId.insert(it.key(), std::move(runtime));
  }
  snapshots.insert(bakedCurrentFrame, std::move(current));
  std::size_t exportedBytes = 0;
  for (auto it = snapshots.cbegin(); it != snapshots.cend(); ++it) {
    exportedBytes += it->estimatedBytes;
  }
  constexpr std::size_t kBakeByteBudget = 64U * 1024U * 1024U;
  while ((snapshots.size() > 120 || exportedBytes > kBakeByteBudget) &&
         snapshots.size() > 1) {
    auto oldest = snapshots.begin();
    if (oldest.key() == bakedCurrentFrame) {
      ++oldest;
    }
    if (oldest == snapshots.end()) break;
    exportedBytes -= std::min(exportedBytes, oldest->estimatedBytes);
    snapshots.erase(oldest);
  }
  if (exportedBytes > kBakeByteBudget) {
    return {};
  }

  QJsonArray rigidFrames;
  std::size_t rigidFrameBytes = 0;
  bool rigidFrameBakeWithinBudget = true;
  constexpr std::size_t kRigidFrameBakeByteBudget = 64U * 1024U * 1024U;
  constexpr int64_t kMaximumPersistentRigidFrames = 480;
  const int64_t latestRigidFrame = rigidSnapshots.empty()
      ? std::numeric_limits<int64_t>::min()
      : rigidSnapshots.back()->frame;
  constexpr int64_t kRecentRigidFrameSpan =
      kMaximumPersistentRigidFrames - 2;
  const int64_t earliestRecentRigidFrame =
      latestRigidFrame == std::numeric_limits<int64_t>::min()
          ? latestRigidFrame
          : (latestRigidFrame <
                     std::numeric_limits<int64_t>::min() +
                         kRecentRigidFrameSpan
                 ? std::numeric_limits<int64_t>::min()
                 : latestRigidFrame - kRecentRigidFrameSpan);
  for (const auto& rigidSnapshot : rigidSnapshots) {
    const bool isRecent =
        rigidSnapshots.size() <=
            static_cast<std::size_t>(kMaximumPersistentRigidFrames) ||
        (latestRigidFrame != std::numeric_limits<int64_t>::min() &&
         rigidSnapshot.frame >= earliestRecentRigidFrame);
    const bool isCurrent =
        rigidSnapshot.frame == bakedCurrentFrame;
    if (!isRecent && !isCurrent) continue;
    const auto* sidecar =
        impl_->findRigidFrameCacheEntry(rigidSnapshot.frame);
    if (!sidecar) continue;

    QJsonObject jointSignatures;
    for (const auto& signature : sidecar->jointSignatures) {
      jointSignatures.insert(signature.layerId, signature.signature);
    }
    QJsonArray brokenJoints;
    for (const auto& broken : sidecar->brokenJoints) {
      brokenJoints.append(broken.layerId.toString());
    }
    QJsonObject jointAnchors;
    bool validJointAnchors = true;
    for (const auto& anchors : sidecar->jointAnchors) {
      const QPointF& owner = anchors.owner;
      const QPointF& target = anchors.target;
      if (!std::isfinite(owner.x()) || !std::isfinite(owner.y()) ||
          !std::isfinite(target.x()) || !std::isfinite(target.y())) {
        validJointAnchors = false;
        break;
      }
      jointAnchors.insert(
          anchors.layerId,
          QJsonArray{owner.x(), owner.y(), target.x(), target.y()});
    }
    if (!validJointAnchors) {
      rigidFrameBakeWithinBudget = false;
      break;
    }

    const QJsonObject frameObject{
        {QStringLiteral("frame"), QString::number(rigidSnapshot.frame)},
        {QStringLiteral("state"), physics2DSnapshotToJson(rigidSnapshot.state)},
        {QStringLiteral("rigid2DOnlyCheckpoint"),
         sidecar->rigid2DOnlyCheckpoint},
        {QStringLiteral("jointSignatures"), jointSignatures},
        {QStringLiteral("brokenJoints"), brokenJoints},
        {QStringLiteral("jointAnchors"), jointAnchors},
        {QStringLiteral("contactEventIdentityHash"),
         QString::number(sidecar->contactEventIdentityHash)},
        {QStringLiteral("contactEventCount"),
         QString::number(sidecar->contactEventCount)}};
    const std::size_t frameBytes = static_cast<std::size_t>(
        QJsonDocument(frameObject).toJson(QJsonDocument::Compact).size());
    if (frameBytes > kRigidFrameBakeByteBudget -
                         std::min(rigidFrameBytes,
                                  kRigidFrameBakeByteBudget)) {
      rigidFrameBakeWithinBudget = false;
      break;
    }
    rigidFrameBytes += frameBytes;
    rigidFrames.append(frameObject);
  }
  if (!rigidFrameBakeWithinBudget) {
    rigidFrames = QJsonArray();
  }
  if (!componentHistoryCurrent && rigidFrames.isEmpty()) {
    return {};
  }

  QJsonArray frames;
  for (auto frameIt = snapshots.cbegin(); frameIt != snapshots.cend();
       ++frameIt) {
    QJsonArray layers;
    for (auto stateIt = frameIt->statesByLayerId.cbegin();
         stateIt != frameIt->statesByLayerId.cend(); ++stateIt) {
      const auto layer = impl_->layerMultiIndex_.findById(LayerID(stateIt.key()));
      const auto runtime = frameIt->runtimeByLayerId.constFind(stateIt.key());
      if (!layer || runtime == frameIt->runtimeByLayerId.cend()) continue;
      const QJsonObject runtimeObject =
          layer->serializeComponentRuntimeSnapshot(*runtime);
      if (runtimeObject.isEmpty()) continue;
      layers.append(QJsonObject{
          {QStringLiteral("layerId"), stateIt.key()},
          {QStringLiteral("evaluation"),
           layerEvaluationStateToJson(stateIt.value())},
          {QStringLiteral("runtime"), runtimeObject}});
    }
    frames.append(QJsonObject{
        {QStringLiteral("frame"), QString::number(frameIt.key())},
        {QStringLiteral("layers"), layers}});
  }

  return {{QStringLiteral("version"), 1},
          {QStringLiteral("compositionId"), id().toString()},
          {QStringLiteral("descriptorHash"), descriptorHash()},
          {QStringLiteral("frameRate"), impl_->frameRate_.framerate()},
          {QStringLiteral("physics2DSimulationStartFrame"),
           impl_->physics2DSimulationStartFrame_},
          {QStringLiteral("physics2DGravity"),
           QJsonObject{
               {QStringLiteral("x"), impl_->physics2DGravityX_},
               {QStringLiteral("y"), impl_->physics2DGravityY_}}},
          {QStringLiteral("currentFrame"),
           QString::number(bakedCurrentFrame)},
          {QStringLiteral("frames"), frames},
          {QStringLiteral("rigidFrames"), rigidFrames}};
}

bool ArtifactAbstractComposition::importLayerComponentSimulationBake(
    const QJsonObject& bake)
{
  if (bake.value(QStringLiteral("version")).toInt() != 1 ||
      bake.value(QStringLiteral("compositionId")).toString() != id().toString()) {
    return false;
  }
  QJsonArray descriptors;
  for (const auto& layer : impl_->layerMultiIndex_) {
    if (!layer) continue;
    descriptors.append(QJsonObject{
        {QStringLiteral("layerId"), layer->id().toString()},
        {QStringLiteral("authoring"),
         layerComponentBakeAuthoringState(layer)}});
  }
  const QSize size = impl_->settings_.compositionSize();
  const QJsonObject authoring{
      {QStringLiteral("width"), size.width()},
      {QStringLiteral("height"), size.height()},
      {QStringLiteral("layers"), descriptors}};
  const QString descriptorHash = QString::fromLatin1(
      QCryptographicHash::hash(
          QJsonDocument(authoring).toJson(QJsonDocument::Compact),
          QCryptographicHash::Sha256).toHex());
  if (bake.value(QStringLiteral("descriptorHash")).toString() != descriptorHash) {
    return false;
  }
  if (std::abs(bake.value(QStringLiteral("frameRate")).toDouble() -
               impl_->frameRate_.framerate()) > 0.000001) {
    return false;
  }
  const QJsonValue simulationStartFrameValue =
      bake.value(QStringLiteral("physics2DSimulationStartFrame"));
  if (!simulationStartFrameValue.isDouble() ||
      simulationStartFrameValue.toInteger() !=
          impl_->physics2DSimulationStartFrame_) {
    // Component contacts, fracture and particle events may depend on the
    // rigid-body trajectory, so importing only their history across a changed
    // 2D simulation boundary would combine states from different evaluations.
    return false;
  }
  const QJsonValue gravityValue =
      bake.value(QStringLiteral("physics2DGravity"));
  if (gravityValue.isObject()) {
    const QJsonObject gravity = gravityValue.toObject();
    const QJsonValue xValue = gravity.value(QStringLiteral("x"));
    const QJsonValue yValue = gravity.value(QStringLiteral("y"));
    if (!xValue.isDouble() || !yValue.isDouble() ||
        !std::isfinite(xValue.toDouble()) ||
        !std::isfinite(yValue.toDouble()) ||
        std::abs(xValue.toDouble() - impl_->physics2DGravityX_) > 0.001 ||
        std::abs(yValue.toDouble() - impl_->physics2DGravityY_) > 0.001) {
      return false;
    }
  } else if (gravityValue.isUndefined()) {
    // Sidecars written before composition gravity was persisted are valid only
    // for the historical default settings.
    if (std::abs(impl_->physics2DGravityX_) > 0.001f ||
        std::abs(impl_->physics2DGravityY_ - 980.0f) > 0.001f) {
      return false;
    }
  } else {
    return false;
  }

  const QJsonArray frames = bake.value(QStringLiteral("frames")).toArray();
  if (frames.isEmpty() || frames.size() > 120) {
    return false;
  }
  QMap<int64_t, Impl::ComponentSimulationSession::Snapshot> snapshots;
  std::size_t totalBytes = 0;
  constexpr std::size_t kSnapshotByteBudget = 64U * 1024U * 1024U;
  for (const auto& frameValue : frames) {
    if (!frameValue.isObject()) return false;
    const QJsonObject frameObject = frameValue.toObject();
    bool frameOk = false;
    const int64_t frame = frameObject.value(QStringLiteral("frame"))
                              .toString().toLongLong(&frameOk);
    if (!frameOk || snapshots.contains(frame)) return false;
    Impl::ComponentSimulationSession::Snapshot snapshot;
    const QJsonArray layers = frameObject.value(QStringLiteral("layers")).toArray();
    for (const auto& layerValue : layers) {
      if (!layerValue.isObject()) return false;
      const QJsonObject layerObject = layerValue.toObject();
      const QString layerId =
          layerObject.value(QStringLiteral("layerId")).toString();
      const auto layer = impl_->layerMultiIndex_.findById(LayerID(layerId));
      if (!layer || snapshot.statesByLayerId.contains(layerId)) return false;
      LayerEvaluationState state;
      if (!layerEvaluationStateFromJson(
              layerObject.value(QStringLiteral("evaluation")).toObject(),
              state)) {
        return false;
      }
      auto runtime = layer->deserializeComponentRuntimeSnapshot(
          layerObject.value(QStringLiteral("runtime")).toObject());
      if (!runtime.isValid()) return false;
      snapshot.estimatedBytes += sizeof(LayerEvaluationState) +
          state.instances.size() * sizeof(LayerInstanceState) +
          state.intents.size() * sizeof(LayerMotionIntent) +
          state.contacts.size() * sizeof(LayerContactEvent) +
          runtime.estimatedBytes;
      snapshot.statesByLayerId.insert(layerId, std::move(state));
      snapshot.runtimeByLayerId.insert(layerId, std::move(runtime));
    }
    totalBytes += snapshot.estimatedBytes;
    if (totalBytes > kSnapshotByteBudget) return false;
    snapshots.insert(frame, std::move(snapshot));
  }

  bool currentOk = false;
  const int64_t currentFrame = bake.value(QStringLiteral("currentFrame"))
                                   .toString().toLongLong(&currentOk);
  const auto current = snapshots.constFind(currentFrame);
  if (!currentOk || current == snapshots.cend()) return false;

  ArtifactCore::NamedVector<ArtifactCore::Physics2DFrameSnapshot>
      rigidFrames{ArtifactCore::ContainerName{
          "Composition.Rigid2DFrameSnapshots"}};
  std::map<int64_t, Impl::RigidFrameCacheEntry> rigidFrameSidecars;
  std::size_t rigidFrameBytes = 0;
  constexpr std::size_t kRigidFrameBakeByteBudget = 64U * 1024U * 1024U;
  const QJsonValue rigidFramesValue = bake.value(QStringLiteral("rigidFrames"));
  if (!rigidFramesValue.isUndefined() && !rigidFramesValue.isArray()) {
    return false;
  }
  if (rigidFramesValue.isArray()) {
    const QJsonArray rigidFrameArray = rigidFramesValue.toArray();
    if (rigidFrameArray.size() > 480) return false;
    for (const auto& frameValue : rigidFrameArray) {
      if (!frameValue.isObject()) return false;
      const QJsonObject frameObject = frameValue.toObject();
      bool frameOk = false;
      const int64_t frame = frameObject.value(QStringLiteral("frame"))
                                .toString().toLongLong(&frameOk);
      if (!frameOk ||
          frame < impl_->physics2DSimulationStartFrame_ ||
          (!rigidFrames.empty() && frame <= rigidFrames.back()->frame) ||
          rigidFrameSidecars.contains(frame)) {
        return false;
      }
      const std::size_t frameBytes = static_cast<std::size_t>(
          QJsonDocument(frameObject).toJson(QJsonDocument::Compact).size());
      if (frameBytes > kRigidFrameBakeByteBudget -
                           std::min(rigidFrameBytes,
                                    kRigidFrameBakeByteBudget)) {
        return false;
      }
      rigidFrameBytes += frameBytes;
      ArtifactCore::Physics2DSnapshot state;
      if (!physics2DSnapshotFromJson(
              frameObject.value(QStringLiteral("state")).toObject(), state)) {
        return false;
      }
      if (std::abs(state.gravity.x() - impl_->physics2DGravityX_) > 0.001f ||
          std::abs(state.gravity.y() - impl_->physics2DGravityY_) > 0.001f) {
        return false;
      }
      for (std::size_t bodyIndex = 0; bodyIndex < state.bodies.size();
           ++bodyIndex) {
        const auto& body = state.bodies[bodyIndex];
        const bool validType =
            body.type == ArtifactCore::RigidBody2D::Type::Static ||
            body.type == ArtifactCore::RigidBody2D::Type::Kinematic ||
            body.type == ArtifactCore::RigidBody2D::Type::Dynamic;
        if (body.bodyIndex != bodyIndex || !validType) return false;
      }

      Impl::RigidFrameCacheEntry sidecar;
      const QJsonValue rigid2DOnlyValue =
          frameObject.value(QStringLiteral("rigid2DOnlyCheckpoint"));
      if (!rigid2DOnlyValue.isUndefined() &&
          !rigid2DOnlyValue.isBool()) {
        return false;
      }
      sidecar.rigid2DOnlyCheckpoint = rigid2DOnlyValue.toBool(false);
      const QJsonValue contactHashValue =
          frameObject.value(QStringLiteral("contactEventIdentityHash"));
      if (!contactHashValue.isUndefined()) {
        bool hashOk = false;
        const std::uint64_t contactHash = contactHashValue.toString()
            .toULongLong(&hashOk);
        if (!contactHashValue.isString() || !hashOk) return false;
        sidecar.contactEventIdentityHash = contactHash;
      }
      const QJsonValue contactCountValue =
          frameObject.value(QStringLiteral("contactEventCount"));
      if (contactHashValue.isUndefined() !=
          contactCountValue.isUndefined()) {
        return false;
      }
      if (!contactCountValue.isUndefined()) {
        bool countOk = false;
        const std::uint64_t contactCount = contactCountValue.toString()
            .toULongLong(&countOk);
        if (!contactCountValue.isString() || !countOk) return false;
        sidecar.contactEventCount = contactCount;
      }
      const QJsonValue signaturesValue =
          frameObject.value(QStringLiteral("jointSignatures"));
      if (!signaturesValue.isObject()) return false;
      const QJsonObject signatures = signaturesValue.toObject();
      QSet<QString> jointSignatureLayerIds;
      for (auto it = signatures.begin(); it != signatures.end(); ++it) {
        const QString layerId = it.key().trimmed();
        const QString signature = it.value().toString();
        if (layerId.isEmpty() || !it.value().isString() ||
            signature.isEmpty() || jointSignatureLayerIds.contains(layerId) ||
            !impl_->layerMultiIndex_.findById(LayerID(layerId))) {
          return false;
        }
        jointSignatureLayerIds.insert(layerId);
        sidecar.jointSignatures.append(
            {layerId, signature});
      }

      const QJsonValue brokenValue =
          frameObject.value(QStringLiteral("brokenJoints"));
      if (!brokenValue.isArray()) return false;
      const QJsonArray brokenJoints = brokenValue.toArray();
      for (const auto& brokenLayerValue : brokenJoints) {
        const QString brokenLayerId = brokenLayerValue.toString().trimmed();
        if (!brokenLayerValue.isString() || brokenLayerId.isEmpty() ||
            !impl_->layerMultiIndex_.findById(LayerID(brokenLayerId)) ||
            std::find_if(sidecar.brokenJoints.begin(),
                sidecar.brokenJoints.end(),
                [&brokenLayerId](const Impl::BrokenJointSnapshot& item) {
                  return item.layerId == LayerID(brokenLayerId);
                }) != sidecar.brokenJoints.end()) {
          return false;
        }
        sidecar.brokenJoints.append(
            {LayerID(brokenLayerId)});
      }

      const QJsonValue anchorsValue =
          frameObject.value(QStringLiteral("jointAnchors"));
      if (!anchorsValue.isObject()) return false;
      const QJsonObject anchors = anchorsValue.toObject();
      QSet<QString> jointAnchorLayerIds;
      for (auto it = anchors.begin(); it != anchors.end(); ++it) {
        const QString jointLayerId = it.key().trimmed();
        if (jointLayerId.isEmpty() ||
            jointAnchorLayerIds.contains(jointLayerId) ||
            !jointSignatureLayerIds.contains(jointLayerId) ||
            !impl_->layerMultiIndex_.findById(LayerID(jointLayerId))) {
          return false;
        }
        jointAnchorLayerIds.insert(jointLayerId);
        if (!it.value().isArray()) return false;
        const QJsonArray points = it.value().toArray();
        if (points.size() != 4 || !points[0].isDouble() ||
            !points[1].isDouble() || !points[2].isDouble() ||
            !points[3].isDouble()) {
          return false;
        }
        const QPointF owner(points[0].toDouble(), points[1].toDouble());
        const QPointF target(points[2].toDouble(), points[3].toDouble());
        const double maxAnchorCoordinate =
            static_cast<double>(std::numeric_limits<float>::max());
        if (!std::isfinite(owner.x()) || !std::isfinite(owner.y()) ||
            !std::isfinite(target.x()) || !std::isfinite(target.y()) ||
            std::abs(owner.x()) > maxAnchorCoordinate ||
            std::abs(owner.y()) > maxAnchorCoordinate ||
            std::abs(target.x()) > maxAnchorCoordinate ||
            std::abs(target.y()) > maxAnchorCoordinate) {
          return false;
        }
        sidecar.jointAnchors.append({jointLayerId, owner, target});
      }

      rigidFrames.push_back(
          ArtifactCore::Physics2DFrameSnapshot{frame, std::move(state)});
      rigidFrameSidecars.emplace(frame, std::move(sidecar));
    }
  }

  QHash<QString, LayerEvaluationState> restoredStates;
  for (auto it = current->statesByLayerId.cbegin();
       it != current->statesByLayerId.cend(); ++it) {
    const auto layer = impl_->layerMultiIndex_.findById(LayerID(it.key()));
    const auto runtime = current->runtimeByLayerId.constFind(it.key());
    if (!layer || runtime == current->runtimeByLayerId.cend()) {
      return false;
    }
    layer->goToFrame(currentFrame);
    if (!layer->restoreComponentRuntimeSnapshot(*runtime)) {
      return false;
    }
    LayerEvaluationState state = it.value();
    state.pendingFractures.clear();
    state.pendingParticleSpawns.clear();
    layer->setAuthoritativeComponentEvaluationState(state, currentFrame);
    restoredStates.insert(it.key(), std::move(state));
  }
  impl_->componentSimulation_.snapshots = std::move(snapshots);
  impl_->componentSimulation_.snapshotBytes = totalBytes;
  impl_->componentSimulation_.statesByLayerId = std::move(restoredStates);
  impl_->componentSimulation_.frame = currentFrame;
  impl_->componentSimulation_.valid = true;
  impl_->position_ = FramePosition(currentFrame);
  if (!rigidFrames.empty()) {
    // Rebuild the authored body/joint topology before installing persistent
    // checkpoints. The current checkpoint is then restored so the reopened
    // project displays the same simulated pose immediately.
    auto& physics = ArtifactCore::PhysicsSystem::instance();
    if (auto world = physics.getCompositionRigidWorld(id())) {
      world->clear();
    }
    physics.invalidateCompositionRigid2DSnapshots(id());
    impl_->clearRigidFrameCache();
    impl_->jointSignatures_.clear();
    impl_->jointTopologySignatures_.clear();
    impl_->jointAnchorPoints_.clear();
    impl_->pendingJointBreakSpawns_.clear();
    for (const auto& layer : impl_->layerMultiIndex_.all()) {
      if (layer) {
        layer->setJointBroken(false);
        layer->clearRigidBodyContactState();
      }
    }
    for (const auto& layer : impl_->layerMultiIndex_.all()) {
      if (layer) layer->goToFrame(currentFrame);
    }
    impl_->evaluateLayerCollisionPairs();
    impl_->evaluateJointConstraints();
    for (const auto& layer : impl_->layerMultiIndex_.all()) {
      if (layer && layer->fractureSourceHidden()) {
        // Rebuild the fractured body topology before importing its saved
        // body states, so snapshot validation sees the same shard identities.
        layer->activateFractureRigidBodySimulation();
      }
    }
    if (!physics.importCompositionRigidSnapshotFrames(
            id(), rigidFrames, currentFrame)) {
      return false;
    }
    const std::size_t maxCachedFrames = std::max<std::size_t>(
        1, physics.physicsTimelineSettings().maxCachedFrames);
    impl_->prepareRigidFrameCache(maxCachedFrames);
    std::size_t excessFrames = rigidFrameSidecars.size() > maxCachedFrames
        ? rigidFrameSidecars.size() - maxCachedFrames
        : 0;
    for (auto& [frame, sidecar] : rigidFrameSidecars) {
      if (excessFrames > 0 && frame != currentFrame) {
        --excessFrames;
        continue;
      }
      impl_->storeRigidFrameCacheEntry(frame,
          [&sidecar, frame](Impl::RigidFrameCacheEntry& entry) {
            entry.frame = frame;
            entry.jointSignatures.resize(sidecar.jointSignatures.size());
            for (std::size_t index = 0;
                 index < sidecar.jointSignatures.size(); ++index) {
              entry.jointSignatures[index] = sidecar.jointSignatures[index];
            }
            entry.brokenJoints.resize(sidecar.brokenJoints.size());
            for (std::size_t index = 0;
                 index < sidecar.brokenJoints.size(); ++index) {
              entry.brokenJoints[index] = sidecar.brokenJoints[index];
            }
            entry.jointAnchors.resize(sidecar.jointAnchors.size());
            for (std::size_t index = 0;
                 index < sidecar.jointAnchors.size(); ++index) {
              entry.jointAnchors[index] = sidecar.jointAnchors[index];
            }
            entry.contactEventIdentityHash = sidecar.contactEventIdentityHash;
            entry.contactEventCount = sidecar.contactEventCount;
            entry.rigid2DOnlyCheckpoint = sidecar.rigid2DOnlyCheckpoint;
          });
    }
    impl_->rigidFrameCacheRevision_ = impl_->revision_;
    if (impl_->findRigidFrameCacheEntry(currentFrame) &&
        !impl_->restoreRigidFrameCache(currentFrame, true)) {
      physics.invalidateCompositionRigid2DSnapshots(id());
      impl_->clearRigidFrameCache();
      return false;
    }
  }
  impl_->componentSimulation_.authoringRevision = impl_->revision_;
  return true;
}

bool ArtifactAbstractComposition::hasLayerComponentSimulationSnapshot(
    std::int64_t frame) const
{
  return impl_->componentSimulation_.valid &&
      impl_->componentSimulation_.authoringRevision == impl_->revision_ &&
      (impl_->componentSimulation_.frame == frame ||
       impl_->componentSimulation_.snapshots.contains(frame));
}

std::optional<qint64>
ArtifactAbstractComposition::layerComponentSimulationSnapshotAtOrBefore(
    std::int64_t frame) const
{
  if (!impl_->componentSimulation_.valid ||
      impl_->componentSimulation_.authoringRevision != impl_->revision_) {
    return {};
  }
  if (impl_->componentSimulation_.frame <= frame) {
    return impl_->componentSimulation_.frame;
  }
  auto it = impl_->componentSimulation_.snapshots.upperBound(frame);
  if (it == impl_->componentSimulation_.snapshots.begin()) {
    return {};
  }
  --it;
  return it.key();
}

bool ArtifactAbstractComposition::bakeLayerComponentSimulation(
    const FrameRange& range,
    const std::function<bool(std::int64_t, std::int64_t)>& progress)
{
  if (!usesLayerComponentSimulation()) {
    return false;
  }
  const int64_t start = std::max(range.start(), impl_->frameRange_.start());
  const int64_t end = std::min(range.end(), impl_->frameRange_.end());
  if (end <= start) {
    return false;
  }

  const auto previousSession = impl_->componentSimulation_;
  const FramePosition previousPosition = impl_->position_;
  QHash<QString, LayerComponentRuntimeSnapshot> previousRuntime;
  for (const auto& layer : impl_->layerMultiIndex_) {
    if (layer) {
      previousRuntime.insert(
          layer->id().toString(), layer->captureComponentRuntimeSnapshot());
    }
  }

  impl_->resetLayerComponentSimulation();
  for (const auto& layer : impl_->layerMultiIndex_) {
    if (layer) {
      layer->resetFractureState();
    }
  }
  const int64_t totalFrames = end - start;
  constexpr int64_t kMaximumPersistedCheckpoints = 119;
  impl_->componentSimulation_.snapshotInterval = std::max<int64_t>(
      1, (totalFrames + kMaximumPersistedCheckpoints - 1) /
             kMaximumPersistedCheckpoints);
  for (int64_t frame = start; frame < end; ++frame) {
    impl_->goToFrame(frame);
    impl_->evaluateLayerComponentSimulation(FramePosition(frame), false);
    if (progress && !progress(frame - start + 1, totalFrames)) {
      impl_->componentSimulation_ = previousSession;
      impl_->position_ = previousPosition;
      for (const auto& layer : impl_->layerMultiIndex_) {
        if (!layer) continue;
        layer->goToFrame(previousPosition.framePosition());
        const auto runtime = previousRuntime.constFind(layer->id().toString());
        if (runtime != previousRuntime.cend()) {
          layer->restoreComponentRuntimeSnapshot(*runtime);
        }
        const auto state = previousSession.statesByLayerId.constFind(
            layer->id().toString());
        if (previousSession.valid &&
            state != previousSession.statesByLayerId.cend()) {
          LayerEvaluationState restoredState = state.value();
          restoredState.pendingFractures.clear();
          restoredState.pendingParticleSpawns.clear();
          layer->setAuthoritativeComponentEvaluationState(
              restoredState, layer->currentFrame());
        } else {
          layer->clearAuthoritativeComponentEvaluationState();
        }
      }
      return false;
    }
  }
  impl_->componentSimulation_.snapshotInterval = 1;
  return true;
}

FrameRange ArtifactAbstractComposition::frameRange() const
  {
   return impl_->frameRange_;
  }

std::int64_t ArtifactAbstractComposition::physics2DSimulationStartFrame() const
{
    return impl_->physics2DSimulationStartFrame_;
}

void ArtifactAbstractComposition::setPhysics2DSimulationStartFrame(
    const std::int64_t frame)
{
    const FrameRange range = impl_->frameRange_.normalized();
    const std::int64_t clampedFrame = std::clamp(
        frame, range.start(), range.end());
    if (impl_->physics2DSimulationStartFrame_ == clampedFrame) {
        return;
    }
    const std::int64_t previousFrame =
        impl_->position_.framePosition();
    impl_->physics2DSimulationStartFrame_ = clampedFrame;
    impl_->resetRigidBody2DSimulation();
    if (previousFrame > clampedFrame) {
        impl_->goToFrame(clampedFrame);
    }
    Q_EMIT changed();
}

float ArtifactAbstractComposition::physics2DGravityX() const
{
    return impl_->physics2DGravityX_;
}

float ArtifactAbstractComposition::physics2DGravityY() const
{
    return impl_->physics2DGravityY_;
}

void ArtifactAbstractComposition::setPhysics2DGravity(
    const float x, const float y)
{
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    constexpr float kMaximumGravity = 5000.0f;
    const float nextX = std::clamp(x, -kMaximumGravity, kMaximumGravity);
    const float nextY = std::clamp(y, -kMaximumGravity, kMaximumGravity);
    if (impl_->physics2DGravityX_ == nextX &&
        impl_->physics2DGravityY_ == nextY) {
        return;
    }

    const std::int64_t previousFrame =
        impl_->position_.framePosition();
    impl_->physics2DGravityX_ = nextX;
    impl_->physics2DGravityY_ = nextY;
    if (previousFrame >= impl_->physics2DSimulationStartFrame_) {
        // Rebuild from the configured simulation boundary so changing gravity
        // has the same result whether the playhead arrived by playback or seek.
        impl_->position_ = FramePosition(
            impl_->physics2DSimulationStartFrame_);
    }
    impl_->resetRigidBody2DSimulation();
    if (previousFrame > impl_->physics2DSimulationStartFrame_) {
        impl_->goToFrame(previousFrame);
    }
    Q_EMIT changed();
    // The just-replayed cache is valid for the new authoring revision.
    impl_->rigidFrameCacheRevision_ = revision();
}

FrameRate ArtifactAbstractComposition::frameRate() const
  {
   return impl_->frameRate_;
  }

TimeCode ArtifactAbstractComposition::startTimeCode() const
{
    return impl_->startTimeCode_;
}

void ArtifactAbstractComposition::setStartTimeCode(const TimeCode& timecode)
{
    impl_->startTimeCode_ = timecode;
    Q_EMIT changed();
}

bool ArtifactAbstractComposition::hasVideo() const
{
  return impl_->hasVideo();
}

bool ArtifactAbstractComposition::hasAudio() const
{
  return impl_->hasAudio();
}

bool ArtifactAbstractComposition::getAudio(AudioSegment &outSegment, const FramePosition &start,
                                            int frameCount, int sampleRate)
{
    if (frameCount <= 0 || sampleRate <= 0) {
        outSegment.clear();
        outSegment.sampleRate = sampleRate;
        outSegment.layout = AudioChannelLayout::Stereo;
        return false;
    }

    // Audio evaluation is the authoritative activation point for the mixer.
    // Do not require the mixer panel or a serialized audioMixer object to have
    // been created before playback/export can use graph-based routing.
    if (!impl_->audioMixer_ && hasAudio()) {
        ensureAudioMixer();
    }

    bool hasAnyAudio = false;
    const bool hasAcousticAudio = impl_->hasPhysicalAudioSources();
    int activeAudioLayerCount = 0;
    int producedAudioLayerCount = 0;
    const auto evaluationGainForLayer = [this](const LayerID& layerId) {
        float gain = 1.0f;
        auto current = impl_->layerMultiIndex_.findById(layerId);
        QSet<QString> visited;
        while (current) {
            const LayerID parentId = current->parentLayerId();
            if (parentId.isNil() || visited.contains(parentId.toString())) {
                break;
            }
            visited.insert(parentId.toString());
            const auto parent = impl_->layerMultiIndex_.findById(parentId);
            if (!parent) {
                break;
            }
            // Share gain: GroupContainer node first, layer virtual fallback.
            const auto* parentNode = impl_->nodeStore_.node(parent->id().toString());
            if (parentNode && parentNode->kind == CompositionNodeKind::GroupContainer) {
                gain *= groupEvaluationGainForChild(parent->id(), current->id());
            } else {
                gain *= parent->childEvaluationGain(current->id());
            }
            current = parent;
        }
        return gain;
    };
    
    // If mixer is active, use the mixer path for proper bus-based mixing.
    if (impl_->audioMixer_) {
        AudioMixer& mixer = *impl_->audioMixer_;
        for (auto &layer : impl_->layerMultiIndex_) {
            if (layer && shouldEvaluateLayer(layer->id()) && layer->hasAudio()) {
                if (auto bus = mixer.ensureLayerBus(layer->id())) {
                    bus->setLayout(AudioChannelLayout::Stereo);
                    bus->clearInput(frameCount, sampleRate);
                }
            }
        }
        struct PendingAudioInput {
            ArtifactCore::SharedPtr<AudioBus> bus;
            AudioSegment segment;
            float gain = 1.0f;
        };
        std::vector<PendingAudioInput> pendingInputs;
        int outputChannels = 2;
        for (auto &layer : impl_->layerMultiIndex_) {
            if (layer && shouldEvaluateLayer(layer->id()) &&
                layer->isActiveAt(start) && layer->hasAudio()) {
                ++activeAudioLayerCount;
                auto bus = mixer.ensureLayerBus(layer->id());
                if (!bus) continue;
                AudioSegment layerSegment;
                if (layer->getAudio(layerSegment, start, frameCount, sampleRate)) {
                    // Every audio-producing layer already applies its own volume
                    // and pan to the PCM it produces. The layer bus is therefore
                    // a neutral routing node: re-applying either value here would
                    // apply the same gain or pan twice in series. Both are forced
                    // to a deterministic neutral so a value restored from a saved
                    // project cannot reintroduce the double application.
                    // Mute is the exception: ArtifactVideoLayer::getAudio has no
                    // mute check, so the bus mute is its only mute.
                    bus->setVolume(0.0f);
                    bus->setPan(0.0f);
                    outputChannels = std::max(outputChannels, layerSegment.channelCount());
                    pendingInputs.push_back(
                        {bus, std::move(layerSegment), evaluationGainForLayer(layer->id())});
                    ++producedAudioLayerCount;
                    hasAnyAudio = true;
                }
            }
        }
        const AudioChannelLayout outputLayout = outputChannels >= 12
            ? AudioChannelLayout::Surround714
            : outputChannels >= 8 ? AudioChannelLayout::Surround71
            : outputChannels >= 6 ? AudioChannelLayout::Surround51
            : AudioChannelLayout::Stereo;
        AudioSegment mixOutput;
        mixOutput.sampleRate = sampleRate;
        mixOutput.layout = outputLayout;
        mixOutput.channelData.resize(outputChannels >= 12 ? 12 : outputChannels >= 8 ? 8 : outputChannels >= 6 ? 6 : 2);
        mixOutput.setFrameCount(frameCount);
        mixOutput.zero();
        if (auto masterBus = mixer.getMasterBus()) {
            masterBus->setLayout(outputLayout);
            masterBus->clearInput(frameCount, sampleRate);
        }
        for (auto& pending : pendingInputs) {
            pending.bus->setLayout(outputLayout);
            pending.bus->clearInput(frameCount, sampleRate);
            pending.bus->addInput(pending.segment, pending.gain);
        }
        if (hasAnyAudio || mixer.graphTailSamples() > 0 || hasAcousticAudio) {
            if (hasAcousticAudio) {
                mixer.process(mixOutput, renderAcousticMasterInput,
                              &impl_->acousticSystem_);
                hasAnyAudio = true;
            } else {
                mixer.process(mixOutput);
            }
            outSegment = std::move(mixOutput);
            impl_->limiter_.process(outSegment, sampleRate);
            softClipAudioSegment(outSegment);
        } else {
            outSegment = std::move(mixOutput);
        }
    }
    
    // Fallback: direct sum path (legacy, no mixer)
    if (!impl_->audioMixer_) {
        if (outSegment.channelCount() < 2) {
            outSegment.channelData.resize(2);
        }
        outSegment.sampleRate = sampleRate;
        outSegment.setFrameCount(frameCount);
        outSegment.zero();

        AudioSegment layerSeg;
        for (auto &layer : impl_->layerMultiIndex_) {
            if (layer && shouldEvaluateLayer(layer->id()) &&
                layer->isActiveAt(start) && layer->hasAudio()) {
                ++activeAudioLayerCount;
                if (layer->getAudio(layerSeg, start, frameCount, sampleRate)) {
                    const int sourceChannels = layerSeg.channelCount();
                    const int requestedChannels = sourceChannels >= 12 ? 12
                        : sourceChannels >= 8 ? 8
                        : sourceChannels >= 6 ? 6 : 2;
                    const int targetChannels =
                        std::max(outSegment.channelCount(), requestedChannels);
                    if (outSegment.channelCount() < targetChannels) {
                        outSegment.channelData.resize(targetChannels);
                        outSegment.setFrameCount(frameCount);
                    }
                    outSegment.layout = targetChannels == 12
                        ? AudioChannelLayout::Surround714
                        : targetChannels == 8 ? AudioChannelLayout::Surround71
                        : targetChannels == 6 ? AudioChannelLayout::Surround51
                        : AudioChannelLayout::Stereo;
                    const float layerGain = evaluationGainForLayer(layer->id());
                    int chCount = std::min(outSegment.channelCount(), layerSeg.channelCount());
                    int fCount = std::min(outSegment.frameCount(), layerSeg.frameCount());
                    for (int ch = 0; ch < chCount; ++ch) {
                        float* outData = outSegment.channelData[ch].data();
                        const float* layerData = layerSeg.channelData[ch].constData();
                        for (int i = 0; i < fCount; ++i) {
                            outData[i] += layerData[i] * layerGain;
                        }
                    }
                    ++producedAudioLayerCount;
                    hasAnyAudio = true;
                }
            }
        }
        if (activeAudioLayerCount > 0 && !hasAnyAudio) {
            qWarning() << "[Composition][Audio] active layers produced no audio"
                       << "startFrame=" << start.framePosition()
                       << "frameCount=" << frameCount
                       << "sampleRate=" << sampleRate
                       << "activeAudioLayers=" << activeAudioLayerCount
                       << "producedAudioLayers=" << producedAudioLayerCount;
        }
        if (hasAnyAudio) {
            impl_->limiter_.process(outSegment, sampleRate);
            softClipAudioSegment(outSegment);
        }
    }

    return hasAnyAudio;
}

void ArtifactAbstractComposition::ensureAudioMixer()
{
    if (!impl_->audioMixer_) {
        impl_->audioMixer_ = ArtifactCore::makeShared<AudioMixer>();
        // AudioMixer lives in ArtifactCore and cannot instantiate effects
        // itself, so the FX rack is rebuilt through the application manager
        // that owns the factories. Without this hook a saved rack is restored
        // as an empty bus.
        impl_->audioMixer_->setEffectFactoryHook(
            [](const QString& effectType, const QJsonObject& payload) {
                if (effectType == QStringLiteral("clap")) {
                    auto clapEffect = clap::Host::getInstance().createEffect(nullptr);
                    clapEffect->fromJson(payload);
                    const QJsonObject restored = clapEffect->toJson();
                    if (restored.value(QStringLiteral("pluginId")) !=
                        payload.value(QStringLiteral("pluginId"))) {
                        return ArtifactCore::SharedPtr<ArtifactCore::AudioEffect>{};
                    }
                    std::shared_ptr<ArtifactCore::AudioEffect> sharedEffect(
                        std::move(clapEffect));
                    return ArtifactCore::SharedPtr<ArtifactCore::AudioEffect>(
                        std::move(sharedEffect));
                }
                auto effect = Artifact::ArtifactAudioEffectManager::instance()
                                  .createEffect(ArtifactCore::String(
                                      effectType.toUtf8().constData()));
                if (!effect) {
                    return ArtifactCore::SharedPtr<ArtifactCore::AudioEffect>{};
                }
                effect->fromJson(payload);
                return ArtifactCore::SharedPtr<ArtifactCore::AudioEffect>(effect);
            });
        qDebug() << "[Composition] AudioMixer enabled for" << settings().compositionName().toQString();
    }
}

ArtifactCore::SharedPtr<AudioMixer> ArtifactAbstractComposition::getAudioMixer() const
{
    return impl_->audioMixer_;
}

ArtifactInOutPoints* ArtifactAbstractComposition::inOutPoints() const
{
    return impl_->inOutPoints_.get();
}

QList<Artifact::ArtifactAbstractLayerPtr> ArtifactAbstractComposition::allLayer()
{
  QList<ArtifactAbstractLayerPtr> layers = impl_->layerMultiIndex_.all();
  return layers;
}

QList<Artifact::ArtifactAbstractLayerPtr> ArtifactAbstractComposition::allLayer() const
{
  QList<ArtifactAbstractLayerPtr> layers = impl_->layerMultiIndex_.all();
  return layers;
}

const CompositionNodeStore& ArtifactAbstractComposition::nodeStore() const
{
  return impl_->nodeStore_;
}

CompositionNodeStore& ArtifactAbstractComposition::nodeStore()
{
  return impl_->nodeStore_;
}

bool ArtifactAbstractComposition::setLayerNodeParent(
    const LayerID& layerId, const QString& parentNodeId)
{
  const QString childId = layerId.toString().trimmed();
  const QString targetId = parentNodeId.trimmed();
  const auto* childNode = impl_->nodeStore_.node(childId);
  const auto layer = layerById(layerId);
  if (childId.isEmpty() || !childNode ||
      childNode->kind != CompositionNodeKind::Layer || !layer ||
      childNode->parentId == targetId || childId == targetId) {
    return false;
  }

  ArtifactAbstractLayerPtr targetLayer;
  if (!targetId.isEmpty()) {
    const auto* targetNode = impl_->nodeStore_.node(targetId);
    if (!targetNode) return false;
    targetLayer = layerById(LayerID(targetId));
    if (!targetLayer && targetNode->kind != CompositionNodeKind::GroupContainer) {
      return false;
    }

    // Validate against the complete node hierarchy. Layer::setParentById
    // only sees layer parents and cannot detect a cycle crossing a standalone
    // Group Container.
    QString cursor = targetId;
    int guard = 0;
    while (!cursor.isEmpty() && guard++ < 1024) {
      if (cursor == childId) return false;
      const auto* cursorNode = impl_->nodeStore_.node(cursor);
      if (!cursorNode) return false;
      cursor = cursorNode->parentId;
    }
    if (guard >= 1024) return false;
  }

  const QString previousNodeParent = childNode->parentId;
  const LayerID previousLayerParent = layer->parentLayerId();
  if (targetLayer) {
    layer->setParentById(targetLayer->id());
  } else {
    if (!previousLayerParent.isNil()) layer->clearParent();
    if (!impl_->nodeStore_.setParent(childId, targetId)) {
      if (!previousLayerParent.isNil()) {
        layer->setParentById(previousLayerParent);
      } else if (previousNodeParent != targetId) {
        impl_->nodeStore_.setParent(childId, previousNodeParent);
      }
      return false;
    }
  }

  const auto* updatedNode = impl_->nodeStore_.node(childId);
  if (!updatedNode || updatedNode->parentId != targetId) return false;
  impl_->invalidateThumbnailCache();
  Q_EMIT changed();
  ArtifactCore::globalEventBus().publish(LayerChangedEvent{
      id().toString(), childId, LayerChangedEvent::ChangeType::Modified});
  return true;
}

QString ArtifactAbstractComposition::createGroupContainer(
    const QString& displayName, const QVector<LayerID>& childLayerIds,
    const QString& preferredId)
{
  if (childLayerIds.isEmpty()) return {};
  QSet<QString> uniqueChildren;
  for (const auto& childId : childLayerIds) {
    const QString childKey = childId.toString().trimmed();
    const auto* childNode = impl_->nodeStore_.node(childKey);
    if (childKey.isEmpty() || !childNode ||
        childNode->kind != CompositionNodeKind::Layer ||
        !childNode->parentId.trimmed().isEmpty() ||
        uniqueChildren.contains(childKey)) {
      return {};
    }
    uniqueChildren.insert(childKey);
  }

  QString containerId = preferredId.trimmed();
  if (containerId.isEmpty()) {
    containerId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  }
  if (impl_->nodeStore_.contains(containerId)) return {};

  int nextOrder = 0;
  for (const auto& existing : impl_->nodeStore_.nodes()) {
    nextOrder = std::max(nextOrder, existing.order + 1);
  }
  CompositionNode node;
  node.id = containerId;
  node.kind = CompositionNodeKind::GroupContainer;
  node.order = nextOrder;
  node.properties[QStringLiteral("displayName")] =
      displayName.trimmed().isEmpty() ? QStringLiteral("Group")
                                      : displayName.trimmed();
  node.properties[QStringLiteral("expanded")] = true;
  node.properties[QStringLiteral("outputMode")] = 0;
  node.properties[QStringLiteral("activeChildId")] = QString{};
  node.properties[QStringLiteral("enabled")] = true;
  node.properties[QStringLiteral("opacity")] = 1.0;
  node.properties[QStringLiteral("blendMode")] = QStringLiteral("normal");
  if (!impl_->nodeStore_.addNode(node)) return {};

  QVector<QString> attached;
  attached.reserve(childLayerIds.size());
  for (const auto& childId : childLayerIds) {
    const QString childKey = childId.toString();
    if (!impl_->nodeStore_.setParent(childKey, containerId)) {
      for (const auto& attachedId : attached) {
        impl_->nodeStore_.setParent(attachedId, QString{});
      }
      impl_->nodeStore_.removeNode(containerId);
      return {};
    }
    attached.push_back(childKey);
  }

  impl_->invalidateThumbnailCache();
  Q_EMIT changed();
  ArtifactCore::globalEventBus().publish(LayerChangedEvent{
      id().toString(), containerId, LayerChangedEvent::ChangeType::Modified});
  return containerId;
}

bool ArtifactAbstractComposition::removeGroupContainer(const QString& containerId)
{
  const QString normalized = containerId.trimmed();
  const auto* node = impl_->nodeStore_.node(normalized);
  if (!node || node->kind != CompositionNodeKind::GroupContainer ||
      impl_->layerMultiIndex_.findById(LayerID(normalized))) {
    return false;
  }
  if (!impl_->nodeStore_.removeNode(normalized)) return false;
  impl_->invalidateThumbnailCache();
  Q_EMIT changed();
  ArtifactCore::globalEventBus().publish(LayerChangedEvent{
      id().toString(), normalized, LayerChangedEvent::ChangeType::Modified});
  return true;
}

bool ArtifactAbstractComposition::setGroupContainerDisplayName(
    const QString& containerId, const QString& displayName)
{
  const QString normalizedId = containerId.trimmed();
  const QString normalizedName = displayName.trimmed();
  const auto* node = impl_->nodeStore_.node(normalizedId);
  if (!node || node->kind != CompositionNodeKind::GroupContainer ||
      impl_->layerMultiIndex_.findById(LayerID(normalizedId)) ||
      normalizedName.isEmpty() ||
      node->properties.value(QStringLiteral("displayName")).toString() == normalizedName) {
    return false;
  }
  if (!impl_->nodeStore_.setProperties(
          normalizedId,
          QJsonObject{{QStringLiteral("displayName"), normalizedName}})) {
    return false;
  }
  Q_EMIT changed();
  ArtifactCore::globalEventBus().publish(LayerChangedEvent{
      id().toString(), normalizedId, LayerChangedEvent::ChangeType::Modified});
  return true;
}

bool ArtifactAbstractComposition::groupContainerExpanded(
    const QString& containerId, const bool defaultExpanded) const
{
  const auto* node = impl_->nodeStore_.node(containerId.trimmed());
  if (!node || node->kind != CompositionNodeKind::GroupContainer) {
    return defaultExpanded;
  }
  const auto it = node->properties.constFind(QStringLiteral("expanded"));
  if (it == node->properties.constEnd() || !it->isBool()) {
    return defaultExpanded;
  }
  return it->toBool();
}

bool ArtifactAbstractComposition::setGroupContainerExpanded(
    const QString& containerId, const bool expanded)
{
  const QString normalizedId = containerId.trimmed();
  const auto* node = impl_->nodeStore_.node(normalizedId);
  if (!node || node->kind != CompositionNodeKind::GroupContainer ||
      impl_->layerMultiIndex_.findById(LayerID(normalizedId))) {
    return false;
  }
  const auto current = node->properties.constFind(QStringLiteral("expanded"));
  if (current != node->properties.constEnd() && current->isBool() &&
      current->toBool() == expanded) {
    return false;
  }
  if (!impl_->nodeStore_.setProperties(
          normalizedId,
          QJsonObject{{QStringLiteral("expanded"), expanded}})) {
    return false;
  }
  Q_EMIT changed();
  ArtifactCore::globalEventBus().publish(LayerChangedEvent{
      id().toString(), normalizedId, LayerChangedEvent::ChangeType::Modified});
  return true;
}

GroupContainerSwitchStates ArtifactAbstractComposition::groupContainerSwitchStates(
    const QString& containerId) const
{
  GroupContainerSwitchStates states;
  const auto childIds = groupContainerChildLayerIds(containerId);
  states.childCount = static_cast<int>(childIds.size());
  if (childIds.isEmpty()) {
    return states;
  }
  int visibleOn = 0;
  int lockedOn = 0;
  int soloOn = 0;
  int shyOn = 0;
  for (const auto& childId : childIds) {
    const auto child = impl_->layerMultiIndex_.findById(childId);
    if (!child) {
      continue;
    }
    if (child->isVisible()) ++visibleOn;
    if (child->isLocked()) ++lockedOn;
    if (child->isSolo()) ++soloOn;
    if (child->isShy()) ++shyOn;
  }
  const auto resolve = [states](const int on) {
    if (on <= 0) return GroupContainerSwitchState::Off;
    return on >= states.childCount ? GroupContainerSwitchState::On
                                   : GroupContainerSwitchState::Mixed;
  };
  states.visible = resolve(visibleOn);
  states.locked = resolve(lockedOn);
  states.solo = resolve(soloOn);
  states.shy = resolve(shyOn);
  return states;
}

QVector<LayerID> ArtifactAbstractComposition::groupContainerChildLayerIds(
    const QString& containerId) const
{
  QVector<LayerID> result;
  if (!isGroupContainerNode(containerId)) return result;
  for (const auto& childKey : impl_->nodeStore_.childrenOf(containerId.trimmed())) {
    const LayerID childId(childKey);
    if (impl_->layerMultiIndex_.findById(childId)) result.push_back(childId);
  }
  return result;
}

bool ArtifactAbstractComposition::isGroupContainerNode(const QString& id) const
{
  const QString normalized = id.trimmed();
  if (normalized.isEmpty()) return false;
  const auto* stored = impl_->nodeStore_.node(normalized);
  return stored && stored->kind == CompositionNodeKind::GroupContainer;
}

bool ArtifactAbstractComposition::isGroupLayerResolved(const ArtifactAbstractLayerPtr& layer) const
{
  if (!layer) return false;
  const auto* stored = impl_->nodeStore_.node(layer->id().toString());
  if (stored) return stored->kind == CompositionNodeKind::GroupContainer;
  return layer->isGroupLayer();
}

bool ArtifactAbstractComposition::isGroupLayerResolved(const LayerID& id) const
{
  if (id.isNil()) return false;
  const auto* stored = impl_->nodeStore_.node(id.toString());
  if (stored) return stored->kind == CompositionNodeKind::GroupContainer;
  const auto layer = impl_->layerMultiIndex_.findById(id);
  return layer && layer->isGroupLayer();
}

LayerID ArtifactAbstractComposition::selectedChildForGroupEvaluation(const LayerID& groupId) const
{
  if (groupId.isNil()) return LayerID();
  const auto* stored = impl_->nodeStore_.node(groupId.toString());
  if (stored && stored->kind == CompositionNodeKind::GroupContainer) {
    GroupContainerNode container;
    if (!impl_->nodeStore_.getGroupContainer(groupId.toString(), container) ||
        container.outputMode() != GroupContainerOutputMode::Single) {
      return LayerID();
    }
    // Mirrors ArtifactGroupLayer::selectedChildIdForEvaluation: the active
    // child wins when visible, otherwise the first visible child does.
    const auto children = childLayersOf(groupId);
    const QString activeId = container.activeChildId().trimmed();
    if (!activeId.isEmpty()) {
      for (const auto& child : children) {
        if (child && child->id().toString() == activeId && child->isVisible()) {
          return child->id();
        }
      }
    }
    for (const auto& child : children) {
      if (child && child->isVisible()) {
        return child->id();
      }
    }
    return LayerID();
  }
  const auto group = impl_->layerMultiIndex_.findById(groupId);
  if (!group || !group->hasExclusiveChildSelection()) return LayerID();
  return group->selectedChildIdForEvaluation();
}

bool ArtifactAbstractComposition::isGroupExclusive(const LayerID& groupId) const
{
  if (groupId.isNil()) return false;
  const auto* stored = impl_->nodeStore_.node(groupId.toString());
  if (stored && stored->kind == CompositionNodeKind::GroupContainer) {
    GroupContainerNode container;
    return impl_->nodeStore_.getGroupContainer(groupId.toString(), container) &&
           container.outputMode() == GroupContainerOutputMode::Single;
  }
  const auto group = impl_->layerMultiIndex_.findById(groupId);
  return group && group->hasExclusiveChildSelection();
}

float ArtifactAbstractComposition::groupEvaluationGainForChild(const LayerID& groupId,
                                                              const LayerID& childId) const
{
  if (groupId.isNil() || childId.isNil()) return 1.0f;
  const auto* stored = impl_->nodeStore_.node(groupId.toString());
  if (stored && stored->kind == CompositionNodeKind::GroupContainer) {
    GroupContainerNode container;
    if (!impl_->nodeStore_.getGroupContainer(groupId.toString(), container) ||
        container.outputMode() != GroupContainerOutputMode::Share) {
      return 1.0f;
    }
    // Render set mirrors childrenForRender in Share mode: visible children
    // in composition-owned order.
    std::vector<LayerID> renderChildren;
    for (const auto& child : childLayersOf(groupId)) {
      if (child && child->isVisible()) {
        renderChildren.push_back(child->id());
      }
    }
    if (renderChildren.empty()) return 0.0f;
    const bool rendered = std::any_of(renderChildren.cbegin(), renderChildren.cend(),
        [&childId](const LayerID& candidate) { return candidate == childId; });
    if (!rendered) return 0.0f;
    return 1.0f / static_cast<float>(renderChildren.size());
  }
  const auto group = impl_->layerMultiIndex_.findById(groupId);
  if (!group) return 1.0f;
  return group->childEvaluationGain(childId);
}

const QList<Artifact::ArtifactAbstractLayerPtr>&
ArtifactAbstractComposition::allLayerRef() const
{
  return impl_->layerMultiIndex_.all();
}

QList<ArtifactAbstractLayerPtr>
ArtifactAbstractComposition::childLayersOf(const LayerID& parentId) const
{
  QList<ArtifactAbstractLayerPtr> children;
  if (parentId.isNil()) {
    return children;
  }
  for (const auto& layer : impl_->layerMultiIndex_.all()) {
    if (layer && layer->parentLayerId() == parentId) {
      children.append(layer);
    }
  }
  std::stable_sort(children.begin(), children.end(), [this](
      const ArtifactAbstractLayerPtr& left, const ArtifactAbstractLayerPtr& right) {
    const auto* leftNode = impl_->nodeStore_.node(left->id().toString());
    const auto* rightNode = impl_->nodeStore_.node(right->id().toString());
    if (!leftNode || !rightNode || leftNode->order == rightNode->order) return false;
    return leftNode->order < rightNode->order;
  });
  return children;
}

bool ArtifactAbstractComposition::shouldEvaluateLayer(const LayerID& layerId) const
{
  auto current = impl_->layerMultiIndex_.findById(layerId);
  QSet<QString> visited;
  while (current) {
    const LayerID parentId = current->parentLayerId();
    if (parentId.isNil()) {
      return true;
    }
    const QString parentKey = parentId.toString();
    if (visited.contains(parentKey)) {
      return false;
    }
    visited.insert(parentKey);
    const auto parent = impl_->layerMultiIndex_.findById(parentId);
    if (!parent) {
      return true;
    }
    // Exclusive (Single) selection: GroupContainer node first, layer virtuals
    // as fallback for nodes not yet registered in the store.
    if (isGroupExclusive(parent->id())) {
      const LayerID selectedChild = selectedChildForGroupEvaluation(parent->id());
      if (selectedChild.isNil() || selectedChild != current->id()) {
        return false;
      }
    }
    current = parent;
  }
  return false;
}

AppendLayerToCompositionResult ArtifactAbstractComposition::appendLayerTop(ArtifactAbstractLayerPtr layer)
 {
  return impl_->appendLayerTop(layer);
 }

 AppendLayerToCompositionResult ArtifactAbstractComposition::appendLayerBottom(ArtifactAbstractLayerPtr layer)
 {
   return impl_->appendLayerBottom(layer);
 }

AppendLayerToCompositionResult ArtifactAbstractComposition::insertLayerAt(
    ArtifactAbstractLayerPtr layer, int index/*=0*/)
{
    AppendLayerToCompositionResult result;
    if (!layer) {
        result.error = AppendLayerToCompositionError::LayerNotFound;
        result.message = QString("Layer not found");
        return result;
    }
    const bool alreadyAttached = layer->compositionObject() == this;
    layer->setComposition(this);
    if (!alreadyAttached && !layer->isCompositionAttachmentReady()) {
        layer->setComposition(static_cast<QObject*>(nullptr));
        result.error = AppendLayerToCompositionError::LayerInitializationFailed;
        result.message = QString("Layer initialization failed");
        return result;
    }
    
    const int64_t currentOut = layer->outPoint().framePosition();
    const int64_t currentIn = layer->inPoint().framePosition();
    const int64_t compEnd = impl_->frameRange_.end();
    
    if (currentOut == 300 && currentIn == 0 && compEnd > 300) {
        layer->setOutPoint(FramePosition(compEnd));
    }
    
    impl_->layerMultiIndex_.insertAt(index, layer, layer->id(), layer->type_index());
    impl_->refreshTimelineTransitionLayerStackIndices();
    impl_->recalculateFrameRange();
    Q_EMIT changed();
    result.success = true;
    result.error = AppendLayerToCompositionError::None;
    result.message = QString("Layer inserted successfully");
    return result;
}

void ArtifactAbstractComposition::moveLayerToIndex(const LayerID& id, int newIndex)
{
    impl_->moveLayerToIndex(id, newIndex);
}

void ArtifactAbstractComposition::removeLayer(const LayerID& id)
{
  impl_->removeLayer(id);
  impl_->recalculateFrameRange();
}

void ArtifactAbstractComposition::removeAllLayers()
{
    impl_->removeAllLayers();
}

ArtifactAbstractLayerPtr ArtifactAbstractComposition::frontMostLayer() const
{
    ArtifactAbstractLayerPtr layer = impl_->frontMostLayer();
    return layer;
}

ArtifactAbstractLayerPtr ArtifactAbstractComposition::backMostLayer() const
{
    ArtifactAbstractLayerPtr layer = impl_->backMostLayer();
    return layer;
}

void ArtifactAbstractComposition::bringToFront(const LayerID& id)
{
    impl_->bringToFront(id);
}

void ArtifactAbstractComposition::sendToBack(const LayerID& id)
{
    impl_->sendToBack(id);
}

CompositionID ArtifactAbstractComposition::id() const
{
    return impl_->id_;
}

std::uint64_t ArtifactAbstractComposition::runtimePhysicsWorldId() const
{
    return impl_->runtimePhysicsWorldId_;
}

int ArtifactAbstractComposition::layerCount() const
{
    return impl_->layerMultiIndex_.all().size();
}

bool ArtifactAbstractComposition::isAudioOnly() const
{
 return false;
}

CompositionSettings ArtifactAbstractComposition::settings() const
{
  return impl_->settings_;
}

CompositionContext& ArtifactAbstractComposition::compositionContext()
{
  return impl_->context_;
}

const CompositionContext& ArtifactAbstractComposition::compositionContext() const
{
  return impl_->context_;
}

void ArtifactAbstractComposition::setCompositionContext(const CompositionContext& context)
{
  impl_->context_ = context;
  Q_EMIT changed();
}

void ArtifactAbstractComposition::setCompositionName(const UniString& name)
{
    if (impl_->settings_.compositionName() == name) {
        return;
    }
    // Keep the script registry entry pointing at this composition under the new
    // name so cross-composition references survive a rename.
    CompositionRegistry::global().unregisterComposition(
        impl_->settings_.compositionName(), this);
    impl_->settings_.setCompositionName(name);
    CompositionRegistry::global().registerComposition(name, this);
    Q_EMIT changed();
}

QString ArtifactAbstractComposition::compositionNote() const
{
    return impl_->compositionNote_;
}

void ArtifactAbstractComposition::setCompositionNote(const QString& note)
{
    if (impl_->compositionNote_ == note) {
        return;
    }
    impl_->compositionNote_ = note;
    Q_EMIT compositionNoteChanged(note);
    Q_EMIT changed();
}

void ArtifactAbstractComposition::setCompositionSize(const QSize& size)
{
    if (impl_->settings_.compositionSize() == size) {
        return;
    }
    impl_->settings_.setCompositionSize(size);
    for (auto& variant : impl_->responsiveLayout_.variants) {
        if (variant.variantId == impl_->responsiveLayout_.activeVariantId) {
            variant.baseSize = size;
            variant.aspectRatio = size.height() > 0
                ? static_cast<qreal>(size.width()) / static_cast<qreal>(size.height())
                : 0.0;
            break;
        }
    }
    impl_->invalidateThumbnailCache();
    Q_EMIT changed();
}

bool ArtifactAbstractComposition::isVisual() const
{
 return true;
}

bool ArtifactAbstractComposition::isPlaying() const
{
 return impl_->isPlaying_;
}

void ArtifactAbstractComposition::play()
{
    impl_->isPlaying_ = true;
}

void ArtifactAbstractComposition::pause()
{
    impl_->isPlaying_ = false;
}

void ArtifactAbstractComposition::stop()
{
    impl_->isPlaying_ = false;
    // Media layers own asynchronous decoder work. Invalidate their playback
    // generation before rewinding so only the final start-frame request can be
    // presented after Stop.
    for (const auto& layer : impl_->layerMultiIndex_) {
        if (const auto videoLayer =
                ArtifactCore::dynamicPointerCast<ArtifactVideoLayer>(layer)) {
            videoLayer->stop();
        }
    }
    goToStartFrame();
}

void ArtifactAbstractComposition::togglePlayPause()
{
    impl_->isPlaying_ = !impl_->isPlaying_;
}

float ArtifactAbstractComposition::playbackSpeed() const
{
    return impl_->playbackSpeed_;
}

void ArtifactAbstractComposition::setPlaybackSpeed(float speed)
{
    impl_->playbackSpeed_ = speed;
}

bool ArtifactAbstractComposition::isLooping() const
{
    return impl_->looping_;
}

void ArtifactAbstractComposition::setLooping(bool loop)
{
    impl_->looping_ = loop;
}

void ArtifactAbstractComposition::setFrameRange(const FrameRange& range)
{
    const FrameRange normalized = range.normalized();
    if (impl_->frameRange_ == normalized) {
        return;
    }
    impl_->frameRange_ = normalized;
    const std::int64_t clampedSimulationStart = std::clamp(
        impl_->physics2DSimulationStartFrame_,
        normalized.start(), normalized.end());
    const bool simulationStartChanged =
        clampedSimulationStart != impl_->physics2DSimulationStartFrame_;
    impl_->physics2DSimulationStartFrame_ = clampedSimulationStart;
    impl_->workAreaRange_.clip(impl_->frameRange_);
    if (!impl_->workAreaRange_.isValid() || impl_->workAreaRange_.isEmpty()) {
        impl_->workAreaRange_ = impl_->frameRange_;
    }
    if (simulationStartChanged) impl_->resetRigidBody2DSimulation();
    Q_EMIT changed();
}

FrameRange ArtifactAbstractComposition::workAreaRange() const
{
    return impl_->workAreaRange_;
}

void ArtifactAbstractComposition::setWorkAreaRange(const FrameRange& range)
{
    FrameRange normalized = range.normalized();
    normalized.clip(impl_->frameRange_);
    if (!normalized.isValid() || normalized.isEmpty()) {
        normalized = impl_->frameRange_;
    }
    if (impl_->workAreaRange_ == normalized) {
        return;
    }
    impl_->workAreaRange_ = normalized;
    Q_EMIT changed();
}

void ArtifactAbstractComposition::setFrameRate(const FrameRate& rate)
{
    if (impl_->frameRate_ == rate) {
        return;
    }
    impl_->frameRate_ = rate;
    // Granular checkpoints encode the prior frame-to-time mapping. Keep the
    // live sand state but rebuild seek history under the new frame rate.
    ArtifactCore::PhysicsSystem::instance().invalidateGranularMaterialSnapshots(
        impl_->runtimePhysicsWorldId_, true);
    // Keep every Transform3D keyframe domain aligned with the new composition
    // rate. Same-composition MPM binds only update this domain; they preserve
    // the solver's live particle state.
    for (const auto &layer : impl_->layerMultiIndex_) {
        if (layer) {
            layer->setComposition(this);
        }
    }
    impl_->evaluateLayerCollisionPairs();
    auto& physics = ArtifactCore::PhysicsSystem::instance();
    if (physics.captureGranularMaterialSnapshots(
            impl_->position_.framePosition(), impl_->runtimePhysicsWorldId_,
            true)) {
        physics.completeGranularMaterialReplay(
            impl_->runtimePhysicsWorldId_);
    }
    const int startFrame = impl_->startTimeCode_.frame();
    impl_->startTimeCode_ = TimeCode(startFrame, rate.framerate());
    impl_->startTimeCode_.setDropFrame(rate.hasDropframe());
    Q_EMIT changed();
}

ResponsiveLayoutSet ArtifactAbstractComposition::responsiveLayout() const
{
    return impl_->responsiveLayout_;
}

void ArtifactAbstractComposition::setResponsiveLayout(const ResponsiveLayoutSet& layout)
{
    ResponsiveLayoutSet normalized = layout;
    if (normalized.variants.isEmpty()) {
        normalized = makeDefaultResponsiveLayoutSet(impl_->settings_.compositionSize());
    }
    if (normalized.activeVariantId.isEmpty() || !normalized.hasVariant(normalized.activeVariantId)) {
        normalized.activeVariantId = normalized.variants.front().variantId;
    }
    impl_->responsiveLayout_ = normalized;

    for (const auto& variant : impl_->responsiveLayout_.variants) {
        if (variant.variantId == impl_->responsiveLayout_.activeVariantId && variant.baseSize.isValid()) {
            impl_->settings_.setCompositionSize(variant.baseSize);
            break;
        }
    }
    impl_->invalidateThumbnailCache();
    Q_EMIT changed();
}

QString ArtifactAbstractComposition::activeResponsiveLayoutVariantId() const
{
    return impl_->responsiveLayout_.activeVariantId;
}

void ArtifactAbstractComposition::setActiveResponsiveLayoutVariantId(const QString& variantId)
{
    if (variantId.isEmpty() || impl_->responsiveLayout_.activeVariantId == variantId) {
        return;
    }
    if (!impl_->responsiveLayout_.hasVariant(variantId)) {
        return;
    }
    impl_->responsiveLayout_.activeVariantId = variantId;
    for (const auto& variant : impl_->responsiveLayout_.variants) {
        if (variant.variantId == variantId && variant.baseSize.isValid()) {
            impl_->settings_.setCompositionSize(variant.baseSize);
            break;
        }
    }
    impl_->invalidateThumbnailCache();
    Q_EMIT changed();
}

QVector<ResponsiveLayoutVariant> ArtifactAbstractComposition::responsiveLayoutVariants() const
{
    return impl_->responsiveLayout_.variants;
}

QSize ArtifactAbstractComposition::effectiveCompositionSize() const
{
    for (const auto& variant : impl_->responsiveLayout_.variants) {
        if (variant.variantId == impl_->responsiveLayout_.activeVariantId && variant.baseSize.isValid()) {
            return variant.baseSize;
        }
    }
    return impl_->settings_.compositionSize();
}

QVector<CompositionTransformField> ArtifactAbstractComposition::transformFields() const
{
    return impl_->transformFields_;
}

void ArtifactAbstractComposition::setTransformFields(
    const QVector<CompositionTransformField>& fields)
{
    impl_->transformFields_ = fields;
    const bool activeStillExists = std::any_of(
        impl_->transformFields_.cbegin(), impl_->transformFields_.cend(),
        [this](const CompositionTransformField& field) {
            return field.fieldId == impl_->activeTransformFieldId_;
        });
    if (!activeStillExists) {
        impl_->activeTransformFieldId_.clear();
    }
    for (const auto& layer : impl_->layerMultiIndex_.all()) {
        if (layer) {
            layer->setDirty(LayerDirtyFlag::Transform);
            layer->changed();
        }
    }
    Q_EMIT changed();
}

void ArtifactAbstractComposition::addTransformField(
    const CompositionTransformField& field)
{
    if (field.fieldId.isEmpty()) {
        return;
    }
    for (auto& existing : impl_->transformFields_) {
        if (existing.fieldId == field.fieldId) {
            existing = field;
            if (!impl_->activeTransformFieldId_.isEmpty() &&
                impl_->activeTransformFieldId_ != field.fieldId) {
                const bool activeStillExists = std::any_of(
                    impl_->transformFields_.cbegin(),
                    impl_->transformFields_.cend(),
                    [this](const CompositionTransformField& candidate) {
                        return candidate.fieldId == impl_->activeTransformFieldId_;
                    });
                if (!activeStillExists) {
                    impl_->activeTransformFieldId_.clear();
                }
            }
            for (const auto& layerId : field.targetLayerIds) {
                if (const auto layer = layerById(layerId)) {
                    layer->setDirty(LayerDirtyFlag::Transform);
                    layer->changed();
                }
            }
            Q_EMIT changed();
            return;
        }
    }
    impl_->transformFields_.append(field);
    for (const auto& layerId : field.targetLayerIds) {
        if (const auto layer = layerById(layerId)) {
            layer->setDirty(LayerDirtyFlag::Transform);
            layer->changed();
        }
    }
    Q_EMIT changed();
}

bool ArtifactAbstractComposition::removeTransformField(const QString& fieldId)
{
    for (qsizetype index = 0; index < impl_->transformFields_.size(); ++index) {
        if (impl_->transformFields_.at(index).fieldId != fieldId) {
            continue;
        }
        const auto targetLayerIds = impl_->transformFields_.at(index).targetLayerIds;
        impl_->transformFields_.removeAt(index);
        if (impl_->activeTransformFieldId_ == fieldId) {
            impl_->activeTransformFieldId_.clear();
        }
        for (const auto& layerId : targetLayerIds) {
            if (const auto layer = layerById(layerId)) {
                layer->setDirty(LayerDirtyFlag::Transform);
                layer->changed();
            }
        }
        Q_EMIT changed();
        return true;
    }
    return false;
}

void ArtifactAbstractComposition::clearTransformFields()
{
    if (impl_->transformFields_.isEmpty()) {
        return;
    }
    impl_->transformFields_.clear();
    impl_->activeTransformFieldId_.clear();
    for (const auto& layer : impl_->layerMultiIndex_.all()) {
        if (layer) {
            layer->setDirty(LayerDirtyFlag::Transform);
            layer->changed();
        }
    }
    Q_EMIT changed();
}

QString ArtifactAbstractComposition::activeTransformFieldId() const
{
    return impl_->activeTransformFieldId_;
}

void ArtifactAbstractComposition::setActiveTransformFieldId(const QString& fieldId)
{
    const QString normalizedFieldId = fieldId.trimmed();
    if (normalizedFieldId == impl_->activeTransformFieldId_) {
        return;
    }
    if (!normalizedFieldId.isEmpty()) {
        const bool exists = std::any_of(
            impl_->transformFields_.cbegin(), impl_->transformFields_.cend(),
            [&normalizedFieldId](const CompositionTransformField& field) {
                return field.fieldId == normalizedFieldId;
            });
        if (!exists) {
            return;
        }
    }
    impl_->activeTransformFieldId_ = normalizedFieldId;
    Q_EMIT changed();
}

CompositionFieldTransformAdjustment
ArtifactAbstractComposition::evaluateTransformFields(
    const LayerID& layerId, const QPointF& basePosition) const
{
    CompositionFieldTransformAdjustment adjustment;
    for (const auto& field : impl_->transformFields_) {
        if (!field.enabled || field.radius <= 0.0001 ||
            !field.targetsLayer(layerId)) {
            continue;
        }
        const QPointF delta = basePosition - field.center;
        const qreal influence = evaluateCompositionFieldWeight(field, basePosition);
        qreal positionInfluence = influence;
        qreal scaleInfluence = influence;
        const QString blendMode = field.blendMode.trimmed().toLower();
        if (blendMode == QStringLiteral("additive")) {
            positionInfluence = std::clamp<qreal>(influence * 1.25, 0.0, 4.0);
            scaleInfluence = std::clamp<qreal>(influence * 1.1, 0.0, 4.0);
        } else if (blendMode == QStringLiteral("multiply")) {
            positionInfluence = influence * influence;
            scaleInfluence = influence * influence;
        } else if (blendMode == QStringLiteral("screen")) {
            positionInfluence = std::sqrt(std::clamp<qreal>(influence, 0.0, 4.0));
            scaleInfluence = positionInfluence;
        }
        adjustment.positionOffset += delta * field.expansion * positionInfluence;
        adjustment.scaleMultiplier *=
            std::lerp<qreal>(1.0, field.edgeScale, std::clamp<qreal>(scaleInfluence, 0.0, 1.0));
        adjustment.affected = true;
    }
    return adjustment;
}

CompositionFieldInfluenceSample ArtifactAbstractComposition::evaluateFieldInfluence(
    const LayerID& layerId, const QPointF& samplePosition) const
{
    CompositionFieldInfluenceSample sample;
    for (const auto& field : impl_->transformFields_) {
        if (!field.enabled || field.radius <= 0.0001 ||
            !field.targetsLayer(layerId)) {
            continue;
        }

        blendCompositionFieldWeight(
            sample, field, evaluateCompositionFieldWeight(field, samplePosition));
    }
    return sample;
}

CompositionFieldInfluenceSample
ArtifactAbstractComposition::evaluateFieldInfluenceAtCanvasPoint(
    const LayerID& layerId, const QPointF& canvasPosition) const
{
    const auto channels =
        evaluateFieldChannelsAtCanvasPoint(layerId, canvasPosition);
    return CompositionFieldInfluenceSample{channels.weight, channels.affected};
}

CompositionFieldChannelSample
ArtifactAbstractComposition::evaluateFieldChannelsAtCanvasPoint(
    const LayerID& layerId, const QPointF& canvasPosition) const
{
    CompositionFieldChannelSample channels;
    CompositionFieldInfluenceSample influence;
    for (const auto& field : impl_->transformFields_) {
        if (!field.enabled || field.radius <= 0.0001 ||
            !field.targetsLayer(layerId)) {
            continue;
        }

        QPointF fieldPosition = canvasPosition;
        if (!field.coordinateParentLayerId.isNil()) {
            if (const auto parentLayer = layerById(field.coordinateParentLayerId)) {
                bool invertible = false;
                const QTransform inverse =
                    parentLayer->getGlobalTransform().inverted(&invertible);
                if (!invertible) {
                    continue;
                }
                fieldPosition = inverse.map(canvasPosition);
            }
        }
        const qreal fieldWeight = std::clamp<qreal>(
            evaluateCompositionFieldWeight(field, fieldPosition), 0.0, 1.0);
        blendCompositionFieldWeight(influence, field, fieldWeight);
        channels.scaleMultiplier *= std::lerp<qreal>(
            1.0, field.edgeScale, fieldWeight);
        channels.timeOffsetSeconds += field.timeOffsetSeconds * fieldWeight;
        channels.affected = true;
    }
    channels.weight = influence.affected ? influence.weight : 1.0;
    return channels;
}

bool ArtifactAbstractComposition::applyExternalControlValue(
    const QString& address,
    double rawValue,
    bool resetSmoothing)
{
    if (address.trimmed().isEmpty()) {
        return false;
    }

    auto& controlManager = ArtifactCore::ExternalControlManager::instance();
    const auto mapping = controlManager.getMappingDefinition(address);
    if (!mapping.has_value() || !mapping->enabled) {
        return false;
    }

    const auto processedValue =
        controlManager.processIncomingValue(address, rawValue, resetSmoothing);
    if (!processedValue.has_value()) {
        return false;
    }

    const auto targetLayer = layerById(mapping->target.layerId);
    if (!targetLayer) {
        return false;
    }
    auto& recording = impl_->liveControlRecording_;
    const bool shouldConsiderRecording =
        recording.active &&
        (recording.options.addresses.isEmpty() ||
         recording.options.addresses.contains(address));
    const auto property = shouldConsiderRecording
        ? targetLayer->getProperty(mapping->target.propertyPath)
        : nullptr;
    const bool shouldRecord =
        shouldConsiderRecording && property && property->isAnimatable();

    const QString snapshotKey =
        shouldRecord
            ? recordingSnapshotKey(mapping->target.layerId, mapping->target.propertyPath)
            : QString();
    if (shouldRecord && !recording.snapshotsByAddress.contains(snapshotKey)) {
        Impl::RecordedPropertySnapshot snapshot;
        snapshot.layerId = mapping->target.layerId;
        snapshot.propertyPath = mapping->target.propertyPath;
        snapshot.value = property->getValue();
        snapshot.keyframes = property->getKeyFrames();
        recording.snapshotsByAddress.insert(snapshotKey, snapshot);
    }

    const bool applied = targetLayer->setLayerPropertyValue(
        mapping->target.propertyPath, QVariant(processedValue.value()));
    if (!applied) {
        return false;
    }

    if (!shouldRecord) {
        return true;
    }

    const qint64 currentFrame = framePosition().framePosition();
    const int frameStride = std::max(1, recording.options.sampleEveryNFrames);
    auto lastFrameIt = recording.lastRecordedFrameByAddress.constFind(address);
    if (lastFrameIt != recording.lastRecordedFrameByAddress.constEnd() &&
        std::abs(currentFrame - lastFrameIt.value()) < frameStride) {
        return true;
    }

    auto lastValueIt = recording.lastRecordedValueByAddress.constFind(address);
    if (lastValueIt != recording.lastRecordedValueByAddress.constEnd() &&
        std::abs(processedValue.value() - lastValueIt.value()) < recording.options.deadZone) {
        return true;
    }

    const RationalTime keyTime(
        currentFrame,
        static_cast<int64_t>(std::max<double>(
            1.0, static_cast<double>(frameRate().framerate()))));
    property->addKeyFrame(keyTime, QVariant(processedValue.value()));
    recording.lastRecordedFrameByAddress.insert(address, currentFrame);
    recording.lastRecordedValueByAddress.insert(address, processedValue.value());
    return true;
}

bool ArtifactAbstractComposition::applyAudioAnalysis(
    const ArtifactCore::AudioAnalyzer::AnalysisResult& analysis,
    const QString& addressPrefix,
    bool resetSmoothing)
{
    const QString prefix = addressPrefix.trimmed().isEmpty()
        ? QStringLiteral("audio")
        : addressPrefix.trimmed();

    bool applied = false;
    applied = applyExternalControlValue(prefix + QStringLiteral(".amplitude"),
                                        analysis.rms,
                                        resetSmoothing) || applied;
    applied = applyExternalControlValue(prefix + QStringLiteral(".peak"),
                                        analysis.peak,
                                        resetSmoothing) || applied;
    applied = applyExternalControlValue(prefix + QStringLiteral(".low"),
                                        analysis.lowIntensity,
                                        resetSmoothing) || applied;
    applied = applyExternalControlValue(prefix + QStringLiteral(".mid"),
                                        analysis.midIntensity,
                                        resetSmoothing) || applied;
    applied = applyExternalControlValue(prefix + QStringLiteral(".high"),
                                        analysis.highIntensity,
                                        resetSmoothing) || applied;

    for (const auto& binding : impl_->audioReactiveBindings_) {
        if (!binding.enabled) {
            continue;
        }
        double rawValue = analysis.rms;
        if (binding.source == QStringLiteral("peak")) {
            rawValue = analysis.peak;
        } else if (binding.source == QStringLiteral("low")) {
            rawValue = analysis.lowIntensity;
        } else if (binding.source == QStringLiteral("mid")) {
            rawValue = analysis.midIntensity;
        } else if (binding.source == QStringLiteral("high")) {
            rawValue = analysis.highIntensity;
        }
        const QString envelopeKey = binding.bindingId.trimmed().isEmpty()
            ? recordingSnapshotKey(binding.layerId, binding.propertyPath)
            : binding.bindingId;
        if (resetSmoothing) {
            impl_->audioReactiveEnvelopeValues_.remove(envelopeKey);
        }
        double envelopeValue = rawValue;
        const auto previousEnvelope =
            impl_->audioReactiveEnvelopeValues_.constFind(envelopeKey);
        if (previousEnvelope != impl_->audioReactiveEnvelopeValues_.constEnd()) {
            const double tau = rawValue >= previousEnvelope.value()
                ? binding.attackSeconds
                : binding.releaseSeconds;
            if (tau > 0.0) {
                const double dt = 1.0 / std::max(
                    1.0, static_cast<double>(frameRate().framerate()));
                const double alpha = 1.0 - std::exp(-dt / tau);
                envelopeValue = previousEnvelope.value() +
                    (rawValue - previousEnvelope.value()) * alpha;
            }
        }
        impl_->audioReactiveEnvelopeValues_.insert(envelopeKey, envelopeValue);
        double processedValue = binding.invert ? 1.0 - envelopeValue
                                               : envelopeValue;
        processedValue = processedValue * binding.gain + binding.offset;
        if (binding.clampEnabled) {
            processedValue = std::clamp(
                processedValue,
                std::min(binding.clampMinimum, binding.clampMaximum),
                std::max(binding.clampMinimum, binding.clampMaximum));
        }
        const QString runtimeKey = binding.bindingId.trimmed().isEmpty()
            ? recordingSnapshotKey(binding.layerId, binding.propertyPath)
            : binding.bindingId;
        if (resetSmoothing) {
            impl_->audioReactiveSmoothedValues_.remove(runtimeKey);
        }
        const auto previous =
            impl_->audioReactiveSmoothedValues_.constFind(runtimeKey);
        const double smoothing = std::clamp(binding.smoothing, 0.0, 1.0);
        if (previous != impl_->audioReactiveSmoothedValues_.constEnd() &&
            smoothing > 0.0) {
            processedValue = previous.value() +
                (processedValue - previous.value()) * (1.0 - smoothing);
        }
        impl_->audioReactiveSmoothedValues_.insert(runtimeKey, processedValue);
        impl_->audioReactiveMonitors_.insert(
            runtimeKey,
            CompositionAudioReactiveMonitor{rawValue, processedValue, true});

        const auto targetLayer = layerById(binding.layerId);
        const auto property = targetLayer
            ? targetLayer->getProperty(binding.propertyPath)
            : nullptr;
        if (!targetLayer || !property) {
            continue;
        }
        auto& recording = impl_->liveControlRecording_;
        const QString sourceAddress =
            prefix + QStringLiteral(".") + binding.source;
        const bool shouldRecord = recording.active && property->isAnimatable() &&
            (recording.options.addresses.isEmpty() ||
             recording.options.addresses.contains(sourceAddress) ||
             recording.options.addresses.contains(binding.bindingId));
        const QString snapshotKey =
            recordingSnapshotKey(binding.layerId, binding.propertyPath);
        if (shouldRecord &&
            !recording.snapshotsByAddress.contains(snapshotKey)) {
            Impl::RecordedPropertySnapshot snapshot;
            snapshot.layerId = binding.layerId;
            snapshot.propertyPath = binding.propertyPath;
            snapshot.value = property->getValue();
            snapshot.keyframes = property->getKeyFrames();
            recording.snapshotsByAddress.insert(snapshotKey, snapshot);
        }
        if (!targetLayer->setLayerPropertyValue(
                binding.propertyPath, QVariant(processedValue))) {
            continue;
        }
        applied = true;
        if (!shouldRecord) {
            continue;
        }
        const qint64 currentFrame = framePosition().framePosition();
        const int frameStride =
            std::max(1, recording.options.sampleEveryNFrames);
        const auto lastFrame =
            recording.lastRecordedFrameByAddress.constFind(runtimeKey);
        if (lastFrame != recording.lastRecordedFrameByAddress.constEnd() &&
            std::abs(currentFrame - lastFrame.value()) < frameStride) {
            continue;
        }
        const auto lastValue =
            recording.lastRecordedValueByAddress.constFind(runtimeKey);
        if (lastValue != recording.lastRecordedValueByAddress.constEnd() &&
            std::abs(processedValue - lastValue.value()) <
                recording.options.deadZone) {
            continue;
        }
        const RationalTime keyTime(
            currentFrame,
            static_cast<int64_t>(std::max<double>(
                1.0, static_cast<double>(frameRate().framerate()))));
        property->addKeyFrame(keyTime, QVariant(processedValue));
        recording.lastRecordedFrameByAddress.insert(runtimeKey, currentFrame);
        recording.lastRecordedValueByAddress.insert(runtimeKey, processedValue);
    }
    return applied;
}

bool ArtifactAbstractComposition::beginLiveControlRecording(
    const LiveControlRecordingOptions& options)
{
    if (impl_->liveControlRecording_.active) {
        return false;
    }
    impl_->liveControlRecording_.active = true;
    impl_->liveControlRecording_.options = options;
    impl_->liveControlRecording_.options.sampleEveryNFrames =
        std::max(1, options.sampleEveryNFrames);
    impl_->liveControlRecording_.options.deadZone =
        std::max(0.0, options.deadZone);
    impl_->liveControlRecording_.lastRecordedFrameByAddress.clear();
    impl_->liveControlRecording_.lastRecordedValueByAddress.clear();
    impl_->liveControlRecording_.snapshotsByAddress.clear();
    Q_EMIT changed();
    return true;
}

bool ArtifactAbstractComposition::isLiveControlRecordingActive() const
{
    return impl_->liveControlRecording_.active;
}

LiveControlRecordingOptions ArtifactAbstractComposition::liveControlRecordingOptions() const
{
    return impl_->liveControlRecording_.options;
}

QVector<LiveControlRecordingPropertyChange>
ArtifactAbstractComposition::commitLiveControlRecording()
{
    QVector<LiveControlRecordingPropertyChange> changes;
    if (!impl_->liveControlRecording_.active) {
        return changes;
    }
    const auto recording = impl_->liveControlRecording_;
    changes.reserve(recording.snapshotsByAddress.size());
    for (auto it = recording.snapshotsByAddress.constBegin();
         it != recording.snapshotsByAddress.constEnd(); ++it) {
        const auto layer = layerById(it.value().layerId);
        const auto property = layer
            ? layer->getProperty(it.value().propertyPath)
            : nullptr;
        if (!property) {
            continue;
        }
        LiveControlRecordingPropertyChange change;
        change.layerId = it.value().layerId;
        change.propertyPath = it.value().propertyPath;
        change.beforeValue = it.value().value;
        change.beforeKeyframes = it.value().keyframes;
        change.afterValue = property->getValue();
        change.afterKeyframes = property->getKeyFrames();
        changes.append(std::move(change));
    }
    impl_->liveControlRecording_ = Impl::LiveControlRecordingState{};
    Q_EMIT changed();
    return changes;
}

void ArtifactAbstractComposition::cancelLiveControlRecording()
{
    if (!impl_->liveControlRecording_.active) {
        return;
    }
    const auto recording = impl_->liveControlRecording_;
    if (recording.options.restoreOnCancel) {
        for (auto it = recording.snapshotsByAddress.constBegin();
             it != recording.snapshotsByAddress.constEnd();
             ++it) {
            const auto layer = layerById(it.value().layerId);
            if (!layer) {
                continue;
            }
            const auto property = layer->getProperty(it.value().propertyPath);
            if (!property) {
                continue;
            }
            property->clearKeyFrames();
            for (const auto& keyframe : it.value().keyframes) {
                property->addKeyFrame(keyframe.time,
                                      keyframe.value,
                                      keyframe.interpolation,
                                      keyframe.cp1_x,
                                      keyframe.cp1_y,
                                      keyframe.cp2_x,
                                      keyframe.cp2_y,
                                      keyframe.roving);
                property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
                property->setKeyFrameColorLabelAt(keyframe.time,
                                                  keyframe.colorLabel);
                property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
            }
            property->setValue(it.value().value);
        }
    }
    impl_->liveControlRecording_ = Impl::LiveControlRecordingState{};
    Q_EMIT changed();
}

QVector<CompositionAudioReactiveBinding>
ArtifactAbstractComposition::audioReactiveBindings() const
{
    return impl_->audioReactiveBindings_;
}

void ArtifactAbstractComposition::setAudioReactiveBindings(
    const QVector<CompositionAudioReactiveBinding>& bindings)
{
    QVector<CompositionAudioReactiveBinding> normalized;
    normalized.reserve(bindings.size());
    for (auto binding : bindings) {
        if (binding.layerId.isNil() || binding.propertyPath.trimmed().isEmpty()) {
            continue;
        }
        binding.bindingId = uniqueAudioBindingId(normalized, binding.bindingId);
        binding.source = binding.source.trimmed().toLower();
        if (binding.source != QStringLiteral("peak") &&
            binding.source != QStringLiteral("low") &&
            binding.source != QStringLiteral("mid") &&
            binding.source != QStringLiteral("high")) {
            binding.source = QStringLiteral("amplitude");
        }
        binding.smoothing = std::clamp(binding.smoothing, 0.0, 1.0);
        binding.attackSeconds = std::max(0.0, binding.attackSeconds);
        binding.releaseSeconds = std::max(0.0, binding.releaseSeconds);
        normalized.append(binding);
    }
    impl_->audioReactiveBindings_ = normalized;
    impl_->audioReactiveSmoothedValues_.clear();
    impl_->audioReactiveEnvelopeValues_.clear();
    impl_->audioReactiveMonitors_.clear();
    Q_EMIT changed();
}

void ArtifactAbstractComposition::addTimelineTransition(
    const CompositionTimelineTransition& transition)
{
    if (transition.range.duration() <= 0 ||
        transition.leftClipName.trimmed().isEmpty() ||
        transition.rightClipName.trimmed().isEmpty() ||
        sameTransitionSource(transition.leftLayerId,
                             transition.leftClipName.trimmed(),
                             transition.rightLayerId,
                             transition.rightClipName.trimmed()) ||
        transition.stackPosition < -1) {
        return;
    }
    CompositionTimelineTransition normalized = transition;
    if (normalized.id.trimmed().isEmpty()) {
        normalized.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    normalized.stableUuid = transitionIdBytes(normalized.id);
    normalized.kind = normalized.kind.trimmed();
    if (normalized.kind.isEmpty()) {
        normalized.kind = QStringLiteral("Crossfade");
    }
    normalized.leftClipName = normalized.leftClipName.trimmed();
    normalized.rightClipName = normalized.rightClipName.trimmed();
    if (normalized.leftLayerId.isNil()) {
        if (const auto source = resolveTimelineTransitionSource(normalized, true)) {
            normalized.leftLayerId = source->id();
        }
    }
    if (normalized.rightLayerId.isNil()) {
        if (const auto source = resolveTimelineTransitionSource(normalized, false)) {
            normalized.rightLayerId = source->id();
        }
    }
    normalized.leftLayerStackIndex =
        impl_->layerStackIndex(normalized.leftLayerId);
    normalized.rightLayerStackIndex =
        impl_->layerStackIndex(normalized.rightLayerId);
    for (const auto& existing : impl_->timelineTransitions_) {
        const bool sharesSource =
            sameTransitionSource(existing.leftLayerId, existing.leftClipName,
                                 normalized.leftLayerId, normalized.leftClipName) ||
            sameTransitionSource(existing.leftLayerId, existing.leftClipName,
                                 normalized.rightLayerId, normalized.rightClipName) ||
            sameTransitionSource(existing.rightLayerId, existing.rightClipName,
                                 normalized.leftLayerId, normalized.leftClipName) ||
            sameTransitionSource(existing.rightLayerId, existing.rightClipName,
                                 normalized.rightLayerId, normalized.rightClipName);
        const bool overlaps = existing.range.start() <= normalized.range.end() &&
                              normalized.range.start() <= existing.range.end();
        if (sharesSource && overlaps) return;
    }
    impl_->timelineTransitions_.append(std::move(normalized));
    Q_EMIT changed();
}

QVector<CompositionTimelineTransition>
ArtifactAbstractComposition::timelineTransitions() const
{
    return impl_->timelineTransitions_;
}

qsizetype ArtifactAbstractComposition::timelineTransitionCount() const noexcept
{
    return impl_->timelineTransitions_.size();
}

void ArtifactAbstractComposition::setTimelineTransitions(
    const QVector<CompositionTimelineTransition>& transitions)
{
    QVector<CompositionTimelineTransition> normalized;
    normalized.reserve(transitions.size());
    for (const auto& transition : transitions) {
        if (transition.range.duration() <= 0 ||
            transition.leftClipName.trimmed().isEmpty() ||
            transition.rightClipName.trimmed().isEmpty() ||
            sameTransitionSource(transition.leftLayerId,
                                 transition.leftClipName.trimmed(),
                                 transition.rightLayerId,
                                 transition.rightClipName.trimmed()) ||
            transition.stackPosition < -1) continue;
        auto value = transition;
        value.leftClipName = value.leftClipName.trimmed();
        value.rightClipName = value.rightClipName.trimmed();
        if (value.leftLayerId.isNil()) {
            if (const auto source = resolveTimelineTransitionSource(value, true)) {
                value.leftLayerId = source->id();
            }
        }
        if (value.rightLayerId.isNil()) {
            if (const auto source = resolveTimelineTransitionSource(value, false)) {
                value.rightLayerId = source->id();
            }
        }
        if (value.id.trimmed().isEmpty()) {
            value.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        value.stableUuid = transitionIdBytes(value.id);
        if (value.name.trimmed().isEmpty()) value.name = QStringLiteral("Transition");
        if (value.kind.trimmed().isEmpty()) value.kind = QStringLiteral("Crossfade");
        if (value.easing.trimmed().isEmpty()) value.easing = QStringLiteral("Linear");
        const bool conflicts = std::any_of(
            normalized.cbegin(), normalized.cend(),
            [&value](const CompositionTimelineTransition& other) {
                const bool sharesSource =
                    sameTransitionSource(other.leftLayerId, other.leftClipName,
                                         value.leftLayerId, value.leftClipName) ||
                    sameTransitionSource(other.leftLayerId, other.leftClipName,
                                         value.rightLayerId, value.rightClipName) ||
                    sameTransitionSource(other.rightLayerId, other.rightClipName,
                                         value.leftLayerId, value.leftClipName) ||
                    sameTransitionSource(other.rightLayerId, other.rightClipName,
                                         value.rightLayerId, value.rightClipName);
                const bool overlaps = other.range.start() <= value.range.end() &&
                                      value.range.start() <= other.range.end();
                return sharesSource && overlaps;
            });
        if (conflicts) continue;
        normalized.append(std::move(value));
    }
    impl_->timelineTransitions_ = std::move(normalized);
    impl_->refreshTimelineTransitionLayerStackIndices();
    Q_EMIT changed();
}

std::optional<CompositionTimelineTransition>
ArtifactAbstractComposition::timelineTransitionById(const QString& transitionId) const
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty()) return std::nullopt;
    for (const auto& transition : impl_->timelineTransitions_) {
        if (transition.id == normalizedId) return transition;
    }
    return std::nullopt;
}

ArtifactAbstractLayerPtr ArtifactAbstractComposition::resolveTimelineTransitionSource(
    const CompositionTimelineTransition& transition, bool leftSource) const
{
    const LayerID& sourceId = leftSource ? transition.leftLayerId
                                         : transition.rightLayerId;
    if (!sourceId.isNil()) {
        return layerById(sourceId);
    }
    const QString& sourceName = leftSource ? transition.leftClipName
                                           : transition.rightClipName;
    ArtifactAbstractLayerPtr match;
    for (const auto& layer : allLayerRef()) {
        if (!layer || layer->layerName() != sourceName) continue;
        if (match) return {};
        match = layer;
    }
    return match;
}

bool ArtifactAbstractComposition::removeTimelineTransition(const QString& transitionId)
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty()) return false;
    for (qsizetype index = 0; index < impl_->timelineTransitions_.size(); ++index) {
        if (impl_->timelineTransitions_[index].id != normalizedId) continue;
        impl_->timelineTransitions_.removeAt(index);
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionEnabled(
    const QString& transitionId, bool enabled)
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty()) return false;
    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        if (transition.enabled == enabled) return true;
        transition.enabled = enabled;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionRange(
    const QString& transitionId, const FrameRange& range)
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty() || range.duration() <= 0) return false;
    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        for (const auto& other : impl_->timelineTransitions_) {
            if (other.id == normalizedId) continue;
            const bool sharesSource =
                sameTransitionSource(other.leftLayerId, other.leftClipName,
                                     transition.leftLayerId, transition.leftClipName) ||
                sameTransitionSource(other.leftLayerId, other.leftClipName,
                                     transition.rightLayerId, transition.rightClipName) ||
                sameTransitionSource(other.rightLayerId, other.rightClipName,
                                     transition.leftLayerId, transition.leftClipName) ||
                sameTransitionSource(other.rightLayerId, other.rightClipName,
                                     transition.rightLayerId, transition.rightClipName);
            if (!sharesSource) continue;
            const bool overlaps = other.range.start() <= range.end() &&
                                  range.start() <= other.range.end();
            if (overlaps) return false;
        }
        transition.range = range;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionName(
    const QString& transitionId, const QString& name)
{
    const QString normalizedId = transitionId.trimmed();
    const QString normalizedName = name.trimmed();
    if (normalizedId.isEmpty() || normalizedName.isEmpty()) return false;
    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        if (transition.name == normalizedName) return true;
        transition.name = normalizedName;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionSources(
    const QString& transitionId, const LayerID& leftLayerId,
    const LayerID& rightLayerId)
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty() || leftLayerId.isNil() || rightLayerId.isNil() ||
        leftLayerId == rightLayerId) {
        return false;
    }
    const auto leftLayer = layerById(leftLayerId);
    const auto rightLayer = layerById(rightLayerId);
    if (!leftLayer || !rightLayer) return false;

    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        for (const auto& other : impl_->timelineTransitions_) {
            if (other.id == normalizedId) continue;
            const bool sharesSource =
                sameTransitionSource(other.leftLayerId, other.leftClipName,
                                     leftLayerId, leftLayer->layerName()) ||
                sameTransitionSource(other.leftLayerId, other.leftClipName,
                                     rightLayerId, rightLayer->layerName()) ||
                sameTransitionSource(other.rightLayerId, other.rightClipName,
                                     leftLayerId, leftLayer->layerName()) ||
                sameTransitionSource(other.rightLayerId, other.rightClipName,
                                     rightLayerId, rightLayer->layerName());
            const bool overlaps =
                other.range.start() <= transition.range.end() &&
                transition.range.start() <= other.range.end();
            if (sharesSource && overlaps) return false;
        }
        if (transition.leftLayerId == leftLayerId &&
            transition.rightLayerId == rightLayerId &&
            transition.leftClipName == leftLayer->layerName() &&
            transition.rightClipName == rightLayer->layerName()) {
            return true;
        }
        transition.leftLayerId = leftLayerId;
        transition.rightLayerId = rightLayerId;
        transition.leftLayerStackIndex = impl_->layerStackIndex(leftLayerId);
        transition.rightLayerStackIndex = impl_->layerStackIndex(rightLayerId);
        transition.leftClipName = leftLayer->layerName();
        transition.rightClipName = rightLayer->layerName();
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionKind(
    const QString& transitionId, const QString& kind)
{
    const QString normalizedId = transitionId.trimmed();
    const QString normalizedKind = kind.trimmed();
    if (normalizedId.isEmpty() || normalizedKind.isEmpty()) return false;
    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        if (transition.kind == normalizedKind) return true;
        transition.kind = normalizedKind;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionEasing(
    const QString& transitionId, const QString& easing)
{
    const QString normalizedId = transitionId.trimmed();
    const QString normalizedEasing = easing.trimmed();
    if (normalizedId.isEmpty() || normalizedEasing.isEmpty()) return false;
    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        if (transition.easing == normalizedEasing) return true;
        transition.easing = normalizedEasing;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::setTimelineTransitionStackPosition(
    const QString& transitionId, qint32 stackPosition)
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty() || stackPosition < -1) return false;
    for (auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        if (transition.stackPosition == stackPosition) return true;
        transition.stackPosition = stackPosition;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::duplicateTimelineTransition(
    const QString& transitionId, CompositionTimelineTransition* outDuplicate)
{
    const QString normalizedId = transitionId.trimmed();
    if (normalizedId.isEmpty()) return false;
    for (const auto& transition : impl_->timelineTransitions_) {
        if (transition.id != normalizedId) continue;
        CompositionTimelineTransition duplicate = transition;
        duplicate.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        duplicate.stableUuid = transitionIdBytes(duplicate.id);
        duplicate.name = transition.name + QStringLiteral(" Copy");
        const qint64 offset = std::max<qint64>(1, transition.range.frameCount());
        duplicate.range = FrameRange(transition.range.start() + offset,
                                     transition.range.end() + offset);
        impl_->timelineTransitions_.append(duplicate);
        if (outDuplicate) *outDuplicate = duplicate;
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool ArtifactAbstractComposition::timelineTransitionAtFrame(
    qint64 frame, CompositionTimelineTransition* outTransition) const
{
    for (const auto& transition : impl_->timelineTransitions_) {
        if (!transition.enabled || !transition.range.contains(frame)) {
            continue;
        }
        if (outTransition) *outTransition = transition;
        return true;
    }
    return false;
}

double ArtifactAbstractComposition::timelineTransitionProgressAtFrame(
    qint64 frame, CompositionTimelineTransition* outTransition) const
{
    const CompositionTimelineTransition* transition = nullptr;
    for (const auto& candidate : impl_->timelineTransitions_) {
        if (candidate.enabled && candidate.range.contains(frame)) {
            transition = &candidate;
            break;
        }
    }
    if (!transition) return -1.0;
    if (outTransition) *outTransition = *transition;
    const qint64 frameCount = transition->range.frameCount();
    if (frameCount <= 1) return 1.0;
    const double linearProgress = std::clamp(
        static_cast<double>(frame - transition->range.start()) /
            static_cast<double>(frameCount - 1),
        0.0, 1.0);
    if (transition->easing.compare(QStringLiteral("Ease In"), Qt::CaseInsensitive) == 0) {
        return linearProgress * linearProgress;
    }
    if (transition->easing.compare(QStringLiteral("Ease Out"), Qt::CaseInsensitive) == 0) {
        return 1.0 - (1.0 - linearProgress) * (1.0 - linearProgress);
    }
    if (transition->easing.compare(QStringLiteral("Ease In-Out"), Qt::CaseInsensitive) == 0) {
        return linearProgress < 0.5
            ? 2.0 * linearProgress * linearProgress
            : 1.0 - std::pow(-2.0 * linearProgress + 2.0, 2.0) / 2.0;
    }
    return linearProgress;
}

CompositionTimelineTransitionEvaluation
ArtifactAbstractComposition::evaluateTimelineTransitionAtFrame(qint64 frame) const
{
    CompositionTimelineTransitionEvaluation evaluation;
    for (const auto& transition : impl_->timelineTransitions_) {
        if (!transition.enabled || !transition.range.contains(frame)) continue;
        if (!transition.isOpacityOnly() || transition.leftLayerId.isNil() ||
            transition.rightLayerId.isNil() ||
            transition.leftLayerId == transition.rightLayerId) {
            return evaluation;
        }
        const qint64 frameCount = transition.range.frameCount();
        const double linearProgress = frameCount <= 1
            ? 1.0
            : std::clamp(
                  static_cast<double>(frame - transition.range.start()) /
                      static_cast<double>(frameCount - 1),
                  0.0, 1.0);
        evaluation.progress = linearProgress;
        if (transition.easing.compare(QStringLiteral("Ease In"),
                                      Qt::CaseInsensitive) == 0) {
            evaluation.progress = linearProgress * linearProgress;
        } else if (transition.easing.compare(QStringLiteral("Ease Out"),
                                             Qt::CaseInsensitive) == 0) {
            evaluation.progress =
                1.0 - (1.0 - linearProgress) * (1.0 - linearProgress);
        } else if (transition.easing.compare(QStringLiteral("Ease In-Out"),
                                             Qt::CaseInsensitive) == 0) {
            evaluation.progress = linearProgress < 0.5
                ? 2.0 * linearProgress * linearProgress
                : 1.0 - std::pow(-2.0 * linearProgress + 2.0, 2.0) / 2.0;
        }
        std::copy(transition.leftLayerId.getUuid().data(),
                  transition.leftLayerId.getUuid().data() + 16,
                  evaluation.leftLayerUuid.begin());
        std::copy(transition.rightLayerId.getUuid().data(),
                  transition.rightLayerId.getUuid().data() + 16,
                  evaluation.rightLayerUuid.begin());
        evaluation.transitionUuid = transition.stableUuid;
        evaluation.hardCut = transition.kind.compare(
            QStringLiteral("Cut"), Qt::CaseInsensitive) == 0;
        evaluation.stackPosition = transition.stackPosition;
        evaluation.leftLayerStackIndex = transition.leftLayerStackIndex;
        evaluation.rightLayerStackIndex = transition.rightLayerStackIndex;
        const int layerCount = static_cast<int>(impl_->layerMultiIndex_.all().size());
        if (layerCount > 0 && transition.leftLayerStackIndex >= 0) {
            evaluation.insertionIndex = transition.stackPosition < 0
                ? transition.leftLayerStackIndex
                : std::min<int>(transition.stackPosition, layerCount - 1);
        }
        evaluation.active = true;
        return evaluation;
    }
    return evaluation;
}

void ArtifactAbstractComposition::evaluateTimelineTransitionsAtFrame(
    qint64 frame,
    ArtifactCore::ArtifactArray<CompositionTimelineTransitionEvaluation>& outEvaluations) const
{
    // removeAll retains the caller-owned capacity; render callers should reuse
    // this buffer and reserve it when transition metadata changes, outside the
    // frame loop.
    outEvaluations.removeAll();
    const int layerCount = static_cast<int>(impl_->layerMultiIndex_.all().size());
    for (const auto& transition : impl_->timelineTransitions_) {
        if (!transition.enabled || !transition.range.contains(frame) ||
            !transition.isOpacityOnly() || transition.leftLayerId.isNil() ||
            transition.rightLayerId.isNil() ||
            transition.leftLayerId == transition.rightLayerId ||
            transition.leftLayerStackIndex < 0 || layerCount <= 0) {
            continue;
        }

        CompositionTimelineTransitionEvaluation evaluation;
        const qint64 frameCount = transition.range.frameCount();
        const double linearProgress = frameCount <= 1
            ? 1.0
            : std::clamp(
                  static_cast<double>(frame - transition.range.start()) /
                      static_cast<double>(frameCount - 1),
                  0.0, 1.0);
        evaluation.progress = linearProgress;
        if (transition.easing.compare(QStringLiteral("Ease In"),
                                      Qt::CaseInsensitive) == 0) {
            evaluation.progress = linearProgress * linearProgress;
        } else if (transition.easing.compare(QStringLiteral("Ease Out"),
                                             Qt::CaseInsensitive) == 0) {
            evaluation.progress =
                1.0 - (1.0 - linearProgress) * (1.0 - linearProgress);
        } else if (transition.easing.compare(QStringLiteral("Ease In-Out"),
                                             Qt::CaseInsensitive) == 0) {
            evaluation.progress = linearProgress < 0.5
                ? 2.0 * linearProgress * linearProgress
                : 1.0 - std::pow(-2.0 * linearProgress + 2.0, 2.0) / 2.0;
        }
        std::copy(transition.leftLayerId.getUuid().data(),
                  transition.leftLayerId.getUuid().data() + 16,
                  evaluation.leftLayerUuid.begin());
        std::copy(transition.rightLayerId.getUuid().data(),
                  transition.rightLayerId.getUuid().data() + 16,
                  evaluation.rightLayerUuid.begin());
        evaluation.transitionUuid = transition.stableUuid;
        evaluation.hardCut = transition.kind.compare(
            QStringLiteral("Cut"), Qt::CaseInsensitive) == 0;
        evaluation.stackPosition = transition.stackPosition;
        evaluation.leftLayerStackIndex = transition.leftLayerStackIndex;
        evaluation.rightLayerStackIndex = transition.rightLayerStackIndex;
        evaluation.insertionIndex = transition.stackPosition < 0
            ? transition.leftLayerStackIndex
            : std::min<int>(transition.stackPosition, layerCount - 1);
        evaluation.active = true;
        outEvaluations.append(std::move(evaluation));
    }
}

void ArtifactAbstractComposition::buildTimelineTransitionDrawPlan(
    qint64 frame,
    ArtifactCore::ArtifactArray<CompositionTimelineTransitionEvaluation>& evaluations,
    ArtifactCore::ArtifactArray<CompositionTimelineTransitionDrawStep>& outSteps) const
{
    outSteps.removeAll();
    evaluateTimelineTransitionsAtFrame(frame, evaluations);
    const int layerCount = static_cast<int>(impl_->layerMultiIndex_.all().size());
    if (layerCount <= 0) return;

    // Order active evaluations by (insertionIndex, stable transition id) using
    // a fixed-capacity index list so the frame loop performs no allocation.
    // Above 64 active transitions the model's list order is a deterministic
    // fallback; that many disjoint transitions is already pathological.
    std::array<int, 64> ordered{};
    int orderedCount = 0;
    const bool useStableOrder = evaluations.size() <= ordered.size();
    if (useStableOrder) {
        for (qsizetype i = 0; i < static_cast<qsizetype>(evaluations.size()); ++i) {
            ordered[orderedCount++] = static_cast<int>(i);
        }
        for (int a = 0; a < orderedCount; ++a) {
            int best = a;
            for (int b = a + 1; b < orderedCount; ++b) {
                const auto& candidate = evaluations[ordered[b]];
                const auto& current = evaluations[ordered[best]];
                if (candidate.insertionIndex < current.insertionIndex ||
                    (candidate.insertionIndex == current.insertionIndex &&
                     uuidBytesLess(candidate.transitionUuid, current.transitionUuid))) {
                    best = b;
                }
            }
            std::swap(ordered[a], ordered[best]);
        }
    }

    // Move each active transition's sources to its insertion position. Drawing
    // them there instead of at their natural stack index both suppresses the
    // ordinary double draw and makes stackPosition affect pixel order. The
    // TransitionComposite marker stays for the dedicated A/B composite in P3.
    std::array<int, 256> movedTarget{};
    std::array<bool, 256> movedEmitted{};
    movedTarget.fill(-1);
    const bool canMoveSources = layerCount <= static_cast<int>(movedTarget.size());
    if (canMoveSources) {
        for (int k = 0; k < orderedCount; ++k) {
            const auto& evaluation = evaluations[ordered[k]];
            const int sources[2] = {evaluation.leftLayerStackIndex,
                                    evaluation.rightLayerStackIndex};
            for (int s = 0; s < 2; ++s) {
                if (sources[s] < 0 || sources[s] >= layerCount) continue;
                movedTarget[sources[s]] = evaluation.insertionIndex;
            }
        }
    }

    int cursor = 0;
    for (int layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
        if (useStableOrder && canMoveSources) {
            while (cursor < orderedCount &&
                   evaluations[ordered[cursor]].insertionIndex < layerIndex) {
                ++cursor;
            }
            while (cursor < orderedCount &&
                   evaluations[ordered[cursor]].insertionIndex == layerIndex) {
                const int evaluationIndex = ordered[cursor++];
                const auto& evaluation = evaluations[evaluationIndex];
                const int sources[2] = {evaluation.leftLayerStackIndex,
                                        evaluation.rightLayerStackIndex};
                for (const int sourceIndex : sources) {
                    if (sourceIndex < 0 || sourceIndex >= layerCount ||
                        movedTarget[sourceIndex] != layerIndex ||
                        movedEmitted[sourceIndex]) {
                        continue;
                    }
                    movedEmitted[sourceIndex] = true;
                    CompositionTimelineTransitionDrawStep sourceStep;
                    sourceStep.kind = CompositionTimelineTransitionDrawStep::Kind::Layer;
                    sourceStep.layerIndex = sourceIndex;
                    sourceStep.evaluationIndex = evaluationIndex;
                    outSteps.append(sourceStep);
                }
                CompositionTimelineTransitionDrawStep compositeStep;
                compositeStep.kind = CompositionTimelineTransitionDrawStep::Kind::TransitionComposite;
                compositeStep.layerIndex = layerIndex;
                compositeStep.evaluationIndex = evaluationIndex;
                outSteps.append(compositeStep);
            }
        } else {
            // Above the fixed ordering capacity, retain the ordinary stable
            // layer walk. The transition composite is intentionally omitted.
        }

        if (!canMoveSources || movedTarget[layerIndex] < 0) {
            CompositionTimelineTransitionDrawStep step;
            step.kind = CompositionTimelineTransitionDrawStep::Kind::Layer;
            step.layerIndex = layerIndex;
            outSteps.append(step);
        }
    }
}

void ArtifactAbstractComposition::clearTimelineTransitions()
{
    if (impl_->timelineTransitions_.isEmpty()) return;
    impl_->timelineTransitions_.clear();
    Q_EMIT changed();
}

void ArtifactAbstractComposition::addAudioReactiveBinding(
    const CompositionAudioReactiveBinding& binding)
{
    CompositionAudioReactiveBinding normalized = binding;
    if (normalized.layerId.isNil() ||
        normalized.propertyPath.trimmed().isEmpty()) {
        return;
    }
    normalized.source = normalized.source.trimmed().toLower();
    if (normalized.source != QStringLiteral("peak") &&
        normalized.source != QStringLiteral("low") &&
        normalized.source != QStringLiteral("mid") &&
        normalized.source != QStringLiteral("high")) {
        normalized.source = QStringLiteral("amplitude");
    }
    normalized.smoothing = std::clamp(normalized.smoothing, 0.0, 1.0);
    normalized.attackSeconds = std::max(0.0, normalized.attackSeconds);
    normalized.releaseSeconds = std::max(0.0, normalized.releaseSeconds);
    const auto existing = std::find_if(
        impl_->audioReactiveBindings_.begin(),
        impl_->audioReactiveBindings_.end(),
        [&normalized](const auto& item) {
            return !normalized.bindingId.trimmed().isEmpty() &&
                   item.bindingId == normalized.bindingId;
        });
    if (existing != impl_->audioReactiveBindings_.end()) {
        *existing = normalized;
    } else {
        normalized.bindingId = uniqueAudioBindingId(
            impl_->audioReactiveBindings_, normalized.bindingId);
        impl_->audioReactiveBindings_.append(normalized);
    }
    impl_->audioReactiveSmoothedValues_.remove(normalized.bindingId);
    impl_->audioReactiveEnvelopeValues_.remove(normalized.bindingId);
    impl_->audioReactiveMonitors_.remove(normalized.bindingId);
    Q_EMIT changed();
}

bool ArtifactAbstractComposition::removeAudioReactiveBinding(
    const QString& bindingId)
{
    const auto existing = std::find_if(
        impl_->audioReactiveBindings_.begin(),
        impl_->audioReactiveBindings_.end(),
        [&bindingId](const auto& binding) {
            return binding.bindingId == bindingId;
        });
    if (existing == impl_->audioReactiveBindings_.end()) {
        return false;
    }
    impl_->audioReactiveBindings_.erase(existing);
    impl_->audioReactiveSmoothedValues_.remove(bindingId);
    impl_->audioReactiveEnvelopeValues_.remove(bindingId);
    impl_->audioReactiveMonitors_.remove(bindingId);
    Q_EMIT changed();
    return true;
}

CompositionAudioReactiveMonitor
ArtifactAbstractComposition::evaluateAudioReactiveBindingValue(
    const QString& bindingId, double rawValue, bool resetSmoothing)
{
    const auto binding = std::find_if(
        impl_->audioReactiveBindings_.cbegin(),
        impl_->audioReactiveBindings_.cend(),
        [&bindingId](const auto& item) {
            return item.bindingId == bindingId && item.enabled;
        });
    if (binding == impl_->audioReactiveBindings_.cend()) {
        return {};
    }
    if (resetSmoothing) {
        impl_->audioReactiveEnvelopeValues_.remove(bindingId);
    }
    double envelopeValue = rawValue;
    const auto previousEnvelope =
        impl_->audioReactiveEnvelopeValues_.constFind(bindingId);
    if (previousEnvelope != impl_->audioReactiveEnvelopeValues_.constEnd()) {
        const double tau = rawValue >= previousEnvelope.value()
            ? binding->attackSeconds
            : binding->releaseSeconds;
        if (tau > 0.0) {
            const double dt = 1.0 / std::max(
                1.0, static_cast<double>(frameRate().framerate()));
            const double alpha = 1.0 - std::exp(-dt / tau);
            envelopeValue = previousEnvelope.value() +
                (rawValue - previousEnvelope.value()) * alpha;
        }
    }
    impl_->audioReactiveEnvelopeValues_.insert(bindingId, envelopeValue);
    double processedValue = binding->invert ? 1.0 - envelopeValue
                                            : envelopeValue;
    processedValue = processedValue * binding->gain + binding->offset;
    if (binding->clampEnabled) {
        processedValue = std::clamp(
            processedValue,
            std::min(binding->clampMinimum, binding->clampMaximum),
            std::max(binding->clampMinimum, binding->clampMaximum));
    }
    if (resetSmoothing) {
        impl_->audioReactiveSmoothedValues_.remove(bindingId);
    }
    const auto previous =
        impl_->audioReactiveSmoothedValues_.constFind(bindingId);
    const double smoothing = std::clamp(binding->smoothing, 0.0, 1.0);
    if (previous != impl_->audioReactiveSmoothedValues_.constEnd() &&
        smoothing > 0.0) {
        processedValue = previous.value() +
            (processedValue - previous.value()) * (1.0 - smoothing);
    }
    impl_->audioReactiveSmoothedValues_.insert(bindingId, processedValue);
    const CompositionAudioReactiveMonitor monitor{
        rawValue, processedValue, true};
    impl_->audioReactiveMonitors_.insert(bindingId, monitor);
    return monitor;
}

bool ArtifactAbstractComposition::applyAudioReactiveBindingValue(
    const QString& bindingId, double rawValue, bool resetSmoothing)
{
    const auto binding = std::find_if(
        impl_->audioReactiveBindings_.cbegin(),
        impl_->audioReactiveBindings_.cend(),
        [&bindingId](const auto& item) {
            return item.bindingId == bindingId && item.enabled;
        });
    if (binding == impl_->audioReactiveBindings_.cend()) {
        return false;
    }
    const auto monitor = evaluateAudioReactiveBindingValue(
        bindingId, rawValue, resetSmoothing);
    if (!monitor.valid) {
        return false;
    }
    const auto targetLayer = layerById(binding->layerId);
    const auto property = targetLayer
        ? targetLayer->getProperty(binding->propertyPath)
        : nullptr;
    if (!targetLayer || !property) {
        return false;
    }
    auto& recording = impl_->liveControlRecording_;
    const QString sourceAddress =
        QStringLiteral("audio.") + binding->source;
    const bool shouldRecord = recording.active && property->isAnimatable() &&
        (recording.options.addresses.isEmpty() ||
         recording.options.addresses.contains(sourceAddress) ||
         recording.options.addresses.contains(bindingId));
    const QString snapshotKey =
        recordingSnapshotKey(binding->layerId, binding->propertyPath);
    if (shouldRecord &&
        !recording.snapshotsByAddress.contains(snapshotKey)) {
        Impl::RecordedPropertySnapshot snapshot;
        snapshot.layerId = binding->layerId;
        snapshot.propertyPath = binding->propertyPath;
        snapshot.value = property->getValue();
        snapshot.keyframes = property->getKeyFrames();
        recording.snapshotsByAddress.insert(snapshotKey, snapshot);
    }
    if (!targetLayer->setLayerPropertyValue(
            binding->propertyPath, QVariant(monitor.processedValue))) {
        return false;
    }
    if (!shouldRecord) {
        return true;
    }
    const qint64 currentFrame = framePosition().framePosition();
    const int frameStride = std::max(1, recording.options.sampleEveryNFrames);
    const auto lastFrame =
        recording.lastRecordedFrameByAddress.constFind(bindingId);
    if (lastFrame != recording.lastRecordedFrameByAddress.constEnd() &&
        std::abs(currentFrame - lastFrame.value()) < frameStride) {
        return true;
    }
    const auto lastValue =
        recording.lastRecordedValueByAddress.constFind(bindingId);
    if (lastValue != recording.lastRecordedValueByAddress.constEnd() &&
        std::abs(monitor.processedValue - lastValue.value()) <
            recording.options.deadZone) {
        return true;
    }
    const RationalTime keyTime(
        currentFrame,
        static_cast<int64_t>(std::max<double>(
            1.0, static_cast<double>(frameRate().framerate()))));
    property->addKeyFrame(keyTime, QVariant(monitor.processedValue));
    recording.lastRecordedFrameByAddress.insert(bindingId, currentFrame);
    recording.lastRecordedValueByAddress.insert(
        bindingId, monitor.processedValue);
    return true;
}

CompositionAudioReactiveMonitor
ArtifactAbstractComposition::audioReactiveBindingMonitor(
    const QString& bindingId) const
{
    return impl_->audioReactiveMonitors_.value(bindingId);
}

QVector<CompositionStateVariant> ArtifactAbstractComposition::stateVariants() const
{
    return impl_->stateVariants_;
}

void ArtifactAbstractComposition::setStateVariants(
    const QVector<CompositionStateVariant>& states)
{
    QVector<CompositionStateVariant> normalizedStates;
    normalizedStates.reserve(states.size());
    for (auto state : states) {
        state.stateId = uniqueStateVariantId(normalizedStates, state.stateId);
        if (state.displayName.trimmed().isEmpty()) {
            state.displayName = state.stateId;
        }
        normalizedStates.append(state);
    }
    impl_->stateVariants_ = normalizedStates;
    if (!impl_->activeStateVariantId_.isEmpty() &&
        findStateVariantById(impl_->stateVariants_, impl_->activeStateVariantId_) == nullptr) {
        impl_->activeStateVariantId_.clear();
    }
    if (!impl_->stateComparisonAId_.isEmpty() &&
        findStateVariantById(impl_->stateVariants_, impl_->stateComparisonAId_) == nullptr) {
        impl_->stateComparisonAId_.clear();
    }
    if (!impl_->stateComparisonBId_.isEmpty() &&
        findStateVariantById(impl_->stateVariants_, impl_->stateComparisonBId_) == nullptr) {
        impl_->stateComparisonBId_.clear();
    }
    Q_EMIT changed();
}

void ArtifactAbstractComposition::addStateVariant(
    const CompositionStateVariant& state)
{
    CompositionStateVariant normalized = state;
    normalized.stateId = uniqueStateVariantId(impl_->stateVariants_, normalized.stateId);
    if (normalized.displayName.trimmed().isEmpty()) {
        normalized.displayName = normalized.stateId;
    }
    impl_->stateVariants_.append(normalized);
    Q_EMIT changed();
}

bool ArtifactAbstractComposition::removeStateVariant(const QString& stateId)
{
    for (qsizetype index = 0; index < impl_->stateVariants_.size(); ++index) {
        if (impl_->stateVariants_.at(index).stateId != stateId) {
            continue;
        }
        impl_->stateVariants_.removeAt(index);
        if (impl_->activeStateVariantId_ == stateId) {
            impl_->activeStateVariantId_.clear();
        }
        if (impl_->stateComparisonAId_ == stateId) {
            impl_->stateComparisonAId_.clear();
        }
        if (impl_->stateComparisonBId_ == stateId) {
            impl_->stateComparisonBId_.clear();
        }
        Q_EMIT changed();
        return true;
    }
    return false;
}

QString ArtifactAbstractComposition::activeStateVariantId() const
{
    return impl_->activeStateVariantId_;
}

bool ArtifactAbstractComposition::setActiveStateVariantId(const QString& stateId)
{
    const QString trimmedStateId = stateId.trimmed();
    if (trimmedStateId == impl_->activeStateVariantId_) {
        return true;
    }

    const CompositionStateVariant* nextState =
        trimmedStateId.isEmpty() ? nullptr
                                 : findStateVariantById(impl_->stateVariants_,
                                                        trimmedStateId);
    if (!trimmedStateId.isEmpty() && (!nextState || !nextState->enabled)) {
        return false;
    }

    const CompositionStateVariant* previousState =
        impl_->activeStateVariantId_.isEmpty()
            ? nullptr
            : findStateVariantById(impl_->stateVariants_, impl_->activeStateVariantId_);

    if (previousState) {
        for (const auto& previousOverride : previousState->overrides) {
            if (!previousOverride.enabled || !previousOverride.baselineValue.isValid()) {
                continue;
            }
            if (nextState &&
                nextState->hasOverride(previousOverride.layerId,
                                       previousOverride.propertyPath)) {
                continue;
            }
            const auto layer = layerById(previousOverride.layerId);
            if (layer) {
                layer->setLayerPropertyValue(previousOverride.propertyPath,
                                             previousOverride.baselineValue);
            }
        }
    }

    if (nextState) {
        for (const auto& overrideItem : nextState->overrides) {
            if (!overrideItem.enabled) {
                continue;
            }
            const auto layer = layerById(overrideItem.layerId);
            if (layer) {
                layer->setLayerPropertyValue(overrideItem.propertyPath,
                                             overrideItem.value);
            }
        }
    }

    impl_->activeStateVariantId_ = trimmedStateId;
    impl_->invalidateThumbnailCache();
    Q_EMIT changed();
    return true;
}

QString ArtifactAbstractComposition::stateComparisonAId() const
{
    return impl_->stateComparisonAId_;
}

QString ArtifactAbstractComposition::stateComparisonBId() const
{
    return impl_->stateComparisonBId_;
}

bool ArtifactAbstractComposition::setStateComparisonPair(
    const QString& stateAId, const QString& stateBId)
{
    const QString normalizedA = stateAId.trimmed();
    const QString normalizedB = stateBId.trimmed();
    if ((!normalizedA.isEmpty() &&
         findStateVariantById(impl_->stateVariants_, normalizedA) == nullptr) ||
        (!normalizedB.isEmpty() &&
         findStateVariantById(impl_->stateVariants_, normalizedB) == nullptr)) {
        return false;
    }
    if (impl_->stateComparisonAId_ == normalizedA &&
        impl_->stateComparisonBId_ == normalizedB) {
        return true;
    }
    impl_->stateComparisonAId_ = normalizedA;
    impl_->stateComparisonBId_ = normalizedB;
    Q_EMIT changed();
    return true;
}

QJsonDocument ArtifactAbstractComposition::toJson() const{
    QJsonObject obj;
    obj["id"] = id().toString();
    obj["colorPipelineVersion"] = impl_->colorPipelineVersion_;
    obj["frameRange"] = impl_->frameRange_.toJson();
    obj["workAreaRange"] = impl_->workAreaRange_.toJson();
    obj["physics2DSimulationStartFrame"] =
        impl_->physics2DSimulationStartFrame_;
    obj["physics2DGravity"] = QJsonObject{
        {QStringLiteral("x"), impl_->physics2DGravityX_},
        {QStringLiteral("y"), impl_->physics2DGravityY_}};
    obj["currentFrame"] = impl_->position_.framePosition();
    obj["frameRate"] = impl_->frameRate_.framerate();
    obj["dropFrame"] = impl_->frameRate_.hasDropframe();
    obj["startTimeCodeFrame"] = impl_->startTimeCode_.frame();
    obj["startTimeCodeDropFrame"] = impl_->startTimeCode_.isDropFrame();
    obj["playbackSpeed"] = impl_->playbackSpeed_;
    obj["looping"] = impl_->looping_;
    obj["isPlaying"] = impl_->isPlaying_;
    obj["name"] = impl_->settings_.compositionName().toQString();
    obj["compositionNote"] = impl_->compositionNote_;
    const auto& fog = impl_->localFog_;
    if (fog != CompositionLocalFog{}) {
        obj["localFog"] = QJsonObject{
            {"enabled", fog.enabled},
            {"minimum", simulationVectorToJson(fog.minimum)},
            {"maximum", simulationVectorToJson(fog.maximum)},
            {"tint", simulationVectorToJson(fog.tint)},
            {"density", fog.density},
            {"windSpeed", fog.windSpeed},
            {"useSceneLight", fog.useSceneLight}};
    }
    obj["width"] = impl_->settings_.compositionSize().width();
    obj["height"] = impl_->settings_.compositionSize().height();
    QJsonObject backgroundColorObj;
    backgroundColorObj["r"] = impl_->backgroundColor_.r();
    backgroundColorObj["g"] = impl_->backgroundColor_.g();
    backgroundColorObj["b"] = impl_->backgroundColor_.b();
    backgroundColorObj["a"] = impl_->backgroundColor_.a();
    obj["backgroundColor"] = backgroundColorObj;
    obj["responsiveLayout"] = impl_->responsiveLayout_.toJson();
    obj["activeStateVariantId"] = impl_->activeStateVariantId_;
    obj["stateComparisonAId"] = impl_->stateComparisonAId_;
    obj["stateComparisonBId"] = impl_->stateComparisonBId_;
    if (impl_->audioMixer_) {
        obj["audioMixer"] = impl_->audioMixer_->serialize();
    }
    if (impl_->inOutPoints_) {
        obj["inOutPoints"] = impl_->inOutPoints_->toJson();
    }
    QJsonArray audioBindingsArray;
    for (const auto& binding : impl_->audioReactiveBindings_) {
        audioBindingsArray.append(binding.toJson());
    }
    obj["audioReactiveBindings"] = audioBindingsArray;
    QJsonArray timelineTransitionsArray;
    for (const auto& transition : impl_->timelineTransitions_) {
        timelineTransitionsArray.append(transition.toJson());
    }
    obj["timelineTransitions"] = timelineTransitionsArray;
    QJsonArray stateVariantsArray;
    for (const auto& state : impl_->stateVariants_) {
        stateVariantsArray.append(state.toJson());
    }
    obj["stateVariants"] = stateVariantsArray;
    QJsonArray transformFieldsArray;
    for (const auto& field : impl_->transformFields_) {
        transformFieldsArray.append(field.toJson());
    }
    obj["transformFields"] = transformFieldsArray;
    obj["activeTransformFieldId"] = impl_->activeTransformFieldId_;
    QJsonArray effectsArray;
    for (const auto& effect : impl_->effects_) {
        if (effect) {
            effectsArray.append(serializeEffect(effect));
        }
    }
    obj["effects"] = effectsArray;
    if (!impl_->automationClipPatterns_.empty()) {
        QJsonArray clipsArray;
        for (const auto& pattern : impl_->automationClipPatterns_) {
            clipsArray.append(
                ArtifactCore::automationClipPatternToJson(pattern));
        }
        obj["automationClips"] = clipsArray;
    }
    QJsonArray layersArray;
    for (const auto& layer : impl_->layerMultiIndex_.all()) {
        if (layer) {
            layersArray.append(layer->toJson());
        }
    }
    obj["layers"] = layersArray;
    obj["compositionNodes"] = impl_->nodeStore_.toJson();
    // 必要に応じて他のプロパティも追加可能
    return QJsonDocument(obj);
}

void ArtifactAbstractComposition::removeLayerById(const ArtifactCore::LayerID& id)
{
    removeLayer(id);
}

ArtifactCompositionPtr ArtifactAbstractComposition::fromJson(const QJsonDocument& doc){
    if (!doc.isObject()) return nullptr;
    QJsonObject obj = doc.object();
    const QJsonValue colorPipelineValue = obj.value("colorPipelineVersion");
    const double rawColorPipelineVersion = colorPipelineValue.isUndefined()
        ? static_cast<double>(LegacyColorPipelineVersion)
        : colorPipelineValue.toDouble();
    if ((!colorPipelineValue.isUndefined() && !colorPipelineValue.isDouble()) ||
        std::floor(rawColorPipelineVersion) != rawColorPipelineVersion ||
        rawColorPipelineVersion < LegacyColorPipelineVersion ||
        rawColorPipelineVersion > CanonicalColorPipelineVersion) {
        return nullptr;
    }
    const int colorPipelineVersion = static_cast<int>(rawColorPipelineVersion);
    
    CompositionID compId;
    if (obj.contains("id")) {
        compId = CompositionID(obj["id"].toString());
    }
    
    ArtifactCompositionInitParams params;
    if (obj.contains("name")) {
        params.setCompositionName(obj["name"].toString());
    }
    if (obj.contains("width") && obj.contains("height")) {
        params.setResolution(obj["width"].toInt(), obj["height"].toInt());
    }
    if (obj.contains("frameRate")) {
        params.setFrameRate(obj["frameRate"].toDouble(30.0));
    }
    if (obj.contains("startTimeCodeFrame")) {
        TimeCode startTimeCode(
            obj["startTimeCodeFrame"].toInt(0),
            obj["frameRate"].toDouble(30.0));
        startTimeCode.setDropFrame(
            obj["startTimeCodeDropFrame"].toBool(
                obj["dropFrame"].toBool(false)));
        params.setStartTimeCode(startTimeCode);
    }
    if (obj.contains("backgroundColor") && obj["backgroundColor"].isObject()) {
        const QJsonObject backgroundColorObj = obj["backgroundColor"].toObject();
        params.setBackgroundColor(FloatColor{
            static_cast<float>(backgroundColorObj["r"].toDouble()),
            static_cast<float>(backgroundColorObj["g"].toDouble()),
            static_cast<float>(backgroundColorObj["b"].toDouble()),
            static_cast<float>(backgroundColorObj["a"].toDouble(1.0))
        });
    }
    auto comp = ArtifactCore::makeShared<ArtifactAbstractComposition>(compId, params);
    comp->setColorPipelineVersion(colorPipelineVersion);
    comp->impl_->nodeStore_ = CompositionNodeStore::fromJson(
        obj.value(QStringLiteral("compositionNodes")).toArray());
    comp->impl_->suppressLayerChangedEvents_ = true;
    if (obj.contains("audioMixer") && obj.value("audioMixer").isObject()) {
        comp->ensureAudioMixer();
        comp->impl_->audioMixer_->deserialize(obj.value("audioMixer").toObject());
    }
    if (obj.contains("inOutPoints") && obj.value("inOutPoints").isObject()) {
        if (!comp->impl_->inOutPoints_->fromJson(
                obj.value("inOutPoints").toObject())) {
            return nullptr;
        }
    }
    if (obj.contains("frameRange") && obj["frameRange"].isObject()) {
        comp->setFrameRange(FrameRange::fromJson(obj["frameRange"].toObject()));
    }
    comp->setPhysics2DSimulationStartFrame(
        obj.value("physics2DSimulationStartFrame").toInteger(
            comp->frameRange().start()));
    if (obj.contains(QStringLiteral("physics2DGravity"))) {
        const QJsonValue gravityValue =
            obj.value(QStringLiteral("physics2DGravity"));
        if (!gravityValue.isObject()) return nullptr;
        const QJsonObject gravity = gravityValue.toObject();
        const QJsonValue xValue = gravity.value(QStringLiteral("x"));
        const QJsonValue yValue = gravity.value(QStringLiteral("y"));
        if (!xValue.isDouble() || !yValue.isDouble() ||
            !std::isfinite(xValue.toDouble()) ||
            !std::isfinite(yValue.toDouble())) {
            return nullptr;
        }
        comp->setPhysics2DGravity(
            static_cast<float>(xValue.toDouble()),
            static_cast<float>(yValue.toDouble()));
    }
    if (obj.contains("workAreaRange") && obj["workAreaRange"].isObject()) {
        comp->setWorkAreaRange(FrameRange::fromJson(obj["workAreaRange"].toObject()));
    }
    if (obj.contains("compositionNote")) {
        comp->setCompositionNote(obj["compositionNote"].toString());
    }
    if (obj.value("localFog").isObject()) {
        const auto stored = obj.value("localFog").toObject();
        CompositionLocalFog fog;
        const auto readVector = [&stored](const char* name,
                                          const QVector3D& fallback) {
            const auto values = stored.value(QLatin1String(name)).toArray();
            if (values.size() == 3 && values[0].isDouble() &&
                values[1].isDouble() && values[2].isDouble()) {
                return simulationVectorFromJson(
                    stored.value(QLatin1String(name)));
            }
            return fallback;
        };
        fog.enabled = stored.value(QStringLiteral("enabled")).toBool();
        fog.minimum = readVector("minimum", fog.minimum);
        fog.maximum = readVector("maximum", fog.maximum);
        fog.tint = readVector("tint", fog.tint);
        fog.density = static_cast<float>(
            stored.value(QStringLiteral("density")).toDouble(fog.density));
        fog.windSpeed = static_cast<float>(
            stored.value(QStringLiteral("windSpeed")).toDouble(fog.windSpeed));
        fog.useSceneLight =
            stored.value(QStringLiteral("useSceneLight")).toBool();
        comp->setLocalFog(fog);
    }
    if (obj.contains("playbackSpeed")) {
        comp->setPlaybackSpeed(static_cast<float>(obj["playbackSpeed"].toDouble(1.0)));
    }
    if (obj.contains("looping")) {
        comp->setLooping(obj["looping"].toBool(false));
    }
    if (obj.contains("responsiveLayout") && obj["responsiveLayout"].isObject()) {
        comp->impl_->responsiveLayout_ = ResponsiveLayoutSet::fromJson(obj["responsiveLayout"].toObject());
        for (const auto& variant : comp->impl_->responsiveLayout_.variants) {
            if (variant.variantId == comp->impl_->responsiveLayout_.activeVariantId && variant.baseSize.isValid()) {
                comp->impl_->settings_.setCompositionSize(variant.baseSize);
                break;
            }
        }
    } else {
        comp->impl_->responsiveLayout_ = makeDefaultResponsiveLayoutSet(comp->impl_->settings_.compositionSize());
    }
    if (obj.contains("stateVariants") && obj["stateVariants"].isArray()) {
        const QJsonArray stateVariantsArray = obj["stateVariants"].toArray();
        for (const auto& value : stateVariantsArray) {
            if (value.isObject()) {
                comp->impl_->stateVariants_.append(
                    CompositionStateVariant::fromJson(value.toObject()));
            }
        }
    }
    comp->impl_->activeStateVariantId_ =
        obj.value("activeStateVariantId").toString();
    comp->impl_->stateComparisonAId_ =
        obj.value("stateComparisonAId").toString();
    comp->impl_->stateComparisonBId_ =
        obj.value("stateComparisonBId").toString();
    if (obj.contains("audioReactiveBindings") &&
        obj.value("audioReactiveBindings").isArray()) {
        QVector<CompositionAudioReactiveBinding> bindings;
        const QJsonArray array = obj.value("audioReactiveBindings").toArray();
        bindings.reserve(array.size());
        for (const auto& value : array) {
            if (value.isObject()) {
                bindings.append(
                    CompositionAudioReactiveBinding::fromJson(value.toObject()));
            }
        }
        comp->setAudioReactiveBindings(bindings);
    }
    if (obj.contains("timelineTransitions") &&
        obj.value("timelineTransitions").isArray()) {
        for (const auto& value : obj.value("timelineTransitions").toArray()) {
            if (value.isObject()) {
                comp->addTimelineTransition(
                    CompositionTimelineTransition::fromJson(value.toObject()));
            }
        }
    }
    if (!comp->impl_->activeStateVariantId_.isEmpty() &&
        findStateVariantById(comp->impl_->stateVariants_,
                             comp->impl_->activeStateVariantId_) == nullptr) {
        comp->impl_->activeStateVariantId_.clear();
    }
    if (!comp->impl_->stateComparisonAId_.isEmpty() &&
        findStateVariantById(comp->impl_->stateVariants_,
                             comp->impl_->stateComparisonAId_) == nullptr) {
        comp->impl_->stateComparisonAId_.clear();
    }
    if (!comp->impl_->stateComparisonBId_.isEmpty() &&
        findStateVariantById(comp->impl_->stateVariants_,
                             comp->impl_->stateComparisonBId_) == nullptr) {
        comp->impl_->stateComparisonBId_.clear();
    }
    if (obj.contains("transformFields") && obj["transformFields"].isArray()) {
        const QJsonArray transformFieldsArray = obj["transformFields"].toArray();
        for (const auto& value : transformFieldsArray) {
            if (!value.isObject()) {
                continue;
            }
            const auto field = CompositionTransformField::fromJson(value.toObject());
            if (!field.fieldId.isEmpty()) {
                comp->impl_->transformFields_.append(field);
            }
        }
    }
    comp->impl_->activeTransformFieldId_ =
        obj.value("activeTransformFieldId").toString();
    if (!comp->impl_->activeTransformFieldId_.isEmpty()) {
        const QString activeTransformFieldId = comp->impl_->activeTransformFieldId_;
        const bool activeExists = std::any_of(
            comp->impl_->transformFields_.cbegin(),
            comp->impl_->transformFields_.cend(),
            [&activeTransformFieldId](const CompositionTransformField& field) {
                return field.fieldId == activeTransformFieldId;
            });
        if (!activeExists) {
            comp->impl_->activeTransformFieldId_.clear();
        }
    }

    if (obj.contains("effects") && obj["effects"].isArray()) {
        const QJsonArray effectsArray = obj["effects"].toArray();
        for (const auto& value : effectsArray) {
            if (!value.isObject()) {
                continue;
            }
            comp->addEffect(deserializeEffect(value.toObject()));
        }
    }

    comp->impl_->automationClipPatterns_.clear();
    comp->impl_->nextAutomationClipId_ = 1;
    if (obj.contains("automationClips") && obj["automationClips"].isArray()) {
        for (const auto& value : obj["automationClips"].toArray()) {
            if (!value.isObject()) {
                continue;
            }
            ArtifactCore::AutomationClipPattern pattern;
            if (!ArtifactCore::automationClipPatternFromJson(
                    value.toObject(), pattern)) {
                continue;
            }
            bool duplicate = false;
            for (const auto& existing : comp->impl_->automationClipPatterns_) {
                if (existing.id == pattern.id) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }
            comp->impl_->automationClipPatterns_.push_back(std::move(pattern));
        }
        std::uint32_t largest = 0;
        for (const auto& pattern : comp->impl_->automationClipPatterns_) {
            largest = std::max(largest, pattern.id);
        }
        comp->impl_->nextAutomationClipId_ =
            largest == std::numeric_limits<std::uint32_t>::max() ? 1u : largest + 1u;
    }

    if (obj.contains("layers") && obj["layers"].isArray()) {
        QJsonArray arr = obj["layers"].toArray();
        QVector<ArtifactAbstractLayerPtr> loadedLayers;
        QVector<QJsonObject> loadedLayerObjects;
        for (const auto& v : arr) {
            if (v.isObject()) {
                ArtifactAbstractLayerPtr layer = createArtifactLayerFromJson(v.toObject());
                if (layer) {
                    if (comp->containsLayerById(layer->id())) {
                        do {
                            layer->setId(LayerID());
                        } while (comp->containsLayerById(layer->id()));
                    }
                    const auto appendResult = comp->appendLayerTop(layer);
                    if (!appendResult.success) {
                        continue;
                    }
                    loadedLayers.append(layer);
                    loadedLayerObjects.append(v.toObject());
                }
            }
        }

        // Parent resolution pass
        for (int i = 0; i < loadedLayers.size() &&
                    i < loadedLayerObjects.size(); ++i) {
            const auto& layer = loadedLayers.at(i);
            const QJsonObject& lobj = loadedLayerObjects.at(i);
            if (lobj.contains("parentId")) {
                LayerID pid(lobj["parentId"].toString());
                if (pid != layer->id() && comp->containsLayerById(pid)) {
                    layer->setParentById(pid);
                } else {
                    layer->clearParent();
                }
            }
        }
    }
    comp->impl_->suppressLayerChangedEvents_ = false;
    // Legacy transitions are read before layers. Resolve their name-based
    // sources once after layer restoration so frame evaluation stays O(1).
    for (auto& transition : comp->impl_->timelineTransitions_) {
        if (transition.leftLayerId.isNil()) {
            if (const auto source =
                    comp->resolveTimelineTransitionSource(transition, true)) {
                transition.leftLayerId = source->id();
            }
        }
        if (transition.rightLayerId.isNil()) {
            if (const auto source =
                    comp->resolveTimelineTransitionSource(transition, false)) {
                transition.rightLayerId = source->id();
            }
        }
    }
    comp->impl_->refreshTimelineTransitionLayerStackIndices();
    const int64_t restoredFrame = obj.contains("currentFrame")
        ? obj["currentFrame"].toVariant().toLongLong()
        : comp->frameRange().start();
    comp->goToFrame(comp->frameRange().clampFrame(restoredFrame));
    if (obj.contains("isPlaying")) {
        if (obj["isPlaying"].toBool(false)) {
            comp->play();
        } else {
            comp->pause();
        }
    }
    return comp;
}

QVector<ArtifactCore::AssetID> ArtifactAbstractComposition::getUsedAssets() const
{
  return impl_->getUsedAssets();
}

void ArtifactAbstractComposition::applyResolutionRemap(const QSize& newSize, RemapPolicy policy)
{
    const QSize oldSize = impl_->settings_.compositionSize();
    if (oldSize == newSize) return;

    setCompositionSize(newSize);

    const auto& layers = allLayerRef();
    for (const auto& layer : layers) {
        if (!layer) continue;

        // Remap mask vertex positions
        if (layer->hasMasks()) {
            for (int mi = 0; mi < layer->maskCount(); ++mi) {
                auto lm = layer->mask(mi);
                for (int pi = 0; pi < lm.maskPathCount(); ++pi) {
                    auto path = lm.maskPath(pi);
                    const int vc = path.vertexCount();
                    for (int vi = 0; vi < vc; ++vi) {
                        auto v = path.vertex(vi);
                        v.position = ResolutionRemap::remapPosition(
                            v.position, oldSize, newSize, policy);
                        v.inTangent = ResolutionRemap::remapPosition(
                            v.inTangent, oldSize, newSize, policy);
                        v.outTangent = ResolutionRemap::remapPosition(
                            v.outTangent, oldSize, newSize, policy);
                        path.setVertex(vi, v);
                    }
                    // Remap animation keyframe snapshots
                    if (path.hasAnimationKeyframes()) {
                        auto snaps = path.animationKeyframes();
                        for (auto& snap : snaps) {
                            for (auto& sv : snap.vertices) {
                                sv.position = ResolutionRemap::remapPosition(
                                    sv.position, oldSize, newSize, policy);
                                sv.inTangent = ResolutionRemap::remapPosition(
                                    sv.inTangent, oldSize, newSize, policy);
                                sv.outTangent = ResolutionRemap::remapPosition(
                                    sv.outTangent, oldSize, newSize, policy);
                            }
                            path.clearAnimationKeyframes();
                            path.setAnimationKeyframe(snap.frame, snap);
                        }
                    }
                    lm.setMaskPath(pi, path);
                }
                layer->setMask(mi, lm);
            }
        }

        // Remap transform property keyframes (position / anchor / scale).
        // rotation は角度で aspect 非依存のため対象外。rotation / opacity はそのまま。
        remapLayerTransformProperties(layer, oldSize, newSize, policy);
    }
}

QImage ArtifactAbstractComposition::getThumbnail(int width, int height) const
{
    const int safeWidth = std::max(1, width);
    const int safeHeight = std::max(1, height);
    const QSize targetSize(safeWidth, safeHeight);

    if (impl_->thumbnailCacheValid_ &&
        impl_->thumbnailCacheSize_ == targetSize &&
        !impl_->thumbnailCache_.isNull()) {
        return impl_->thumbnailCache_;
    }

    const auto layers = impl_->allLayerBackToFront();
    for (const auto& layer : layers) {
        if (!layer) {
            continue;
        }
        const QImage thumbnail = layer->getThumbnail(safeWidth, safeHeight);
        if (!thumbnail.isNull()) {
            QImage composedThumbnail = thumbnail;
            applyCompositionFinalEffectsToImage(const_cast<ArtifactAbstractComposition*>(this),
                                               composedThumbnail);
            impl_->thumbnailCache_ = composedThumbnail;
            impl_->thumbnailCacheSize_ = targetSize;
            impl_->thumbnailCacheValid_ = true;
            return composedThumbnail;
        }
    }

    impl_->thumbnailCache_ = QImage(safeWidth, safeHeight,
                                    QImage::Format_ARGB32_Premultiplied);
    impl_->thumbnailCache_.fill(QColor(24, 24, 24, 255));
    impl_->thumbnailCacheSize_ = targetSize;
    impl_->thumbnailCacheValid_ = true;
    QImage fallback = impl_->thumbnailCache_;
    applyCompositionFinalEffectsToImage(const_cast<ArtifactAbstractComposition*>(this),
                                       fallback);
    return fallback;
}

QImage ArtifactAbstractComposition::getThumbnailAtFrame(int64_t frameNumber,
                                                       int width, int height) {
    const int safeWidth = std::max(1, width);
    const int safeHeight = std::max(1, height);

    // Seek the composition to the requested time so each layer samples its
    // own state at that frame. This deliberately bypasses the cross-frame
    // thumbnail cache used by getThumbnail(), because the cached entry is tied
    // to a single representative frame and must not be reused for other times.
    if (framePosition().framePosition() != frameNumber) {
        goToFrame(frameNumber);
    }

    const auto layers = impl_->allLayerBackToFront();
    for (const auto& layer : layers) {
        if (!layer) {
            continue;
        }
        const QImage thumbnail = layer->getThumbnail(safeWidth, safeHeight);
        if (!thumbnail.isNull()) {
            QImage composedThumbnail = thumbnail;
            applyCompositionFinalEffectsToImage(this, composedThumbnail);
            return composedThumbnail;
        }
    }

    QImage fallback(safeWidth, safeHeight, QImage::Format_ARGB32_Premultiplied);
    fallback.fill(QColor(24, 24, 24, 255));
    return fallback;
}

void ArtifactAbstractComposition::Impl::advanceRigidBody3DFrame(
    const float deltaSeconds)
{
  constexpr float kArtifactUnitsPerMeter = 100.0f;
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer || !layer->hasRigidBody3DPhysics()) continue;
    // Kinematic targets are frame inputs. Evaluate the layer at the boundary
    // this fixed step will produce before reading its authored transform.
    layer->goToFrame(position_.framePosition() + 1);
    if (layer->parentLayer()) {
      if (physics.compositionHasRigidBody3D(id_, layer->id())) {
        physics.removeCompositionRigidBody3D(id_, layer->id());
      }
      continue;
    }
    if (physics.compositionHasRigidBody3D(id_, layer->id())) continue;

    const QVector3D modelHalfExtents = layer->rigidBody3DHalfExtents();
    const auto& transform = layer->transform3D();
    const QVector3D scale(std::abs(transform.scaleX()),
                          std::abs(transform.scaleY()),
                          std::abs(transform.scaleZ()));
    const QVector3D halfExtents(
        modelHalfExtents.x() * scale.x() / kArtifactUnitsPerMeter,
        modelHalfExtents.y() * scale.y() / kArtifactUnitsPerMeter,
        modelHalfExtents.z() * scale.z() / kArtifactUnitsPerMeter);
    const QVector3D position(
        transform.positionX() / kArtifactUnitsPerMeter,
        transform.positionY() / kArtifactUnitsPerMeter,
        transform.positionZ() / kArtifactUnitsPerMeter);
    const QVector3D rotation(transform.rotationX(), transform.rotationY(),
                             transform.rotationZ());
    if (!std::isfinite(position.x()) || !std::isfinite(position.y()) ||
        !std::isfinite(position.z()) || !std::isfinite(halfExtents.x()) ||
        !std::isfinite(halfExtents.y()) || !std::isfinite(halfExtents.z())) {
      continue;
    }

    if (layer->rigidBody3DUsesSphereCollider()) {
      const float radius = std::max(
          halfExtents.x(), std::max(halfExtents.y(), halfExtents.z()));
      LayerPhysicsBridge::addCompositionRigidBody3DSphere(
          id_, layer->id(), position, radius, rotation,
          layer->rigidBody3DDensity(),
          layer->rigidBody3DFriction(), layer->rigidBody3DRestitution(),
          layer->rigidBody3DLinearDamping(),
          layer->rigidBody3DAngularDamping(),
          layer->rigidBody3DGravityFactor(),
          layer->rigidBody3DContinuousCollisionDetection(),
          layer->rigidBody3DMode(), layer->rigidBody3DCollisionLayer(),
          layer->rigidBody3DCollisionMask(), layer->rigidBody3DSensor());
    } else {
      LayerPhysicsBridge::addCompositionRigidBody3DBox(
          id_, layer->id(), position, halfExtents, rotation,
          layer->rigidBody3DDensity(),
          layer->rigidBody3DFriction(), layer->rigidBody3DRestitution(),
          layer->rigidBody3DLinearDamping(),
          layer->rigidBody3DAngularDamping(),
          layer->rigidBody3DGravityFactor(),
          layer->rigidBody3DContinuousCollisionDetection(),
          layer->rigidBody3DMode(), layer->rigidBody3DCollisionLayer(),
          layer->rigidBody3DCollisionMask(), layer->rigidBody3DSensor());
    }
  }

  if (!physics.compositionHasRigidBodies3D(id_)) return;
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer || !layer->hasRigidBody3DPhysics() || layer->parentLayer() ||
        layer->rigidBody3DMode() == Physics3DBodyMode::Dynamic ||
        !physics.compositionHasRigidBody3D(id_, layer->id())) {
      continue;
    }
    const auto& transform = layer->transform3D();
    const QVector3D position(
        transform.positionX() / kArtifactUnitsPerMeter,
        transform.positionY() / kArtifactUnitsPerMeter,
        transform.positionZ() / kArtifactUnitsPerMeter);
    const QVector3D rotation(transform.rotationX(), transform.rotationY(),
                             transform.rotationZ());
    if (!std::isfinite(position.x()) || !std::isfinite(position.y()) ||
        !std::isfinite(position.z()) || !std::isfinite(rotation.x()) ||
        !std::isfinite(rotation.y()) || !std::isfinite(rotation.z())) {
      continue;
    }
    physics.setCompositionRigidBody3DBodyTransform(
        id_, layer->id(), position, rotation, deltaSeconds);
  }
  physics.updateCompositionRigidWorld3D(id_, deltaSeconds);
  syncRigidBody3DTransforms();
  physics.captureCompositionRigidSnapshot(
      id_, position_.framePosition() + 1);
}

void ArtifactAbstractComposition::Impl::syncRigidBody3DTransforms()
{
  constexpr float kArtifactUnitsPerMeter = 100.0f;
  auto& physics = ArtifactCore::PhysicsSystem::instance();
  if (!physics.compositionHasRigidBodies3D(id_)) return;
  for (const auto& layer : layerMultiIndex_.all()) {
    if (!layer || !layer->hasRigidBody3DPhysics()) continue;
    if (layer->rigidBody3DMode() != Physics3DBodyMode::Dynamic) {
      const auto& authoredTransform = layer->transform3D();
      const QVector3D position(
          authoredTransform.positionX() / kArtifactUnitsPerMeter,
          authoredTransform.positionY() / kArtifactUnitsPerMeter,
          authoredTransform.positionZ() / kArtifactUnitsPerMeter);
      const QVector3D rotation(authoredTransform.rotationX(),
                               authoredTransform.rotationY(),
                               authoredTransform.rotationZ());
      if (std::isfinite(position.x()) && std::isfinite(position.y()) &&
          std::isfinite(position.z()) && std::isfinite(rotation.x()) &&
          std::isfinite(rotation.y()) && std::isfinite(rotation.z())) {
        physics.setCompositionRigidBody3DBodyTransform(
            id_, layer->id(), position, rotation, 0.0f);
      }
      continue;
    }
    ArtifactCore::Physics3DBodyPose state;
    if (!physics.compositionRigidBody3DState(id_, layer->id(), state)) continue;
    auto& transform = layer->transform3D();
    transform.setCurrentPosition(
        state.positionMeters.x() * kArtifactUnitsPerMeter,
        state.positionMeters.y() * kArtifactUnitsPerMeter);
    transform.setCurrentPositionZ(
        state.positionMeters.z() * kArtifactUnitsPerMeter);
    transform.setCurrentRotationX(state.rotationDegrees.x());
    transform.setCurrentRotationY(state.rotationDegrees.y());
    transform.setCurrentRotationZ(state.rotationDegrees.z());
  }
}


};
