module;
#include <algorithm>
#include <cstdint>
#include <vector>

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVariant>

module Artifact.Composition.Abstract;

import Artifact.Effect.Abstract;
import Memory.SharedPtr;
import Property.Abstract;
import Utils.String.UniString;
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
import Property.SerializationBridge;
import Audio.Modulation.Router;
import Audio.Modulation.Modulator;
import Graphics.Effect.SurfaceFX;

namespace Artifact::detail {

using namespace ArtifactCore;

namespace {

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

} // namespace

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

} // namespace Artifact::detail
