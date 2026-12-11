module;
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <QStringList>
#include <QHash>
#include <QSet>
#include <QVector>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QVariant>
#include <vector>
#include <wobjectimpl.h>

module Artifact.Timeline.KeyframeModel;

import Event.Bus;
import Artifact.Service.Project;
import Artifact.Event.Layer.Change.Types;
import Math.Interpolate;
import Artifact.Layer.Abstract;
import Artifact.Layer.Abstract.Utilities;
import Property.Abstract;
import Time.Rational;
import Undo.UndoManager;
import Artifact.Timeline.KeyframeUndoCommand;

namespace Artifact {

W_OBJECT_IMPL(ArtifactTimelineKeyframeModel)

namespace {

QString humanizeAnimatorField(QString field) {
  if (field.isEmpty()) {
    return field;
  }
  QString label;
  label.reserve(field.size() + 8);
  for (qsizetype index = 0; index < field.size(); ++index) {
    const QChar ch = field.at(index);
    if (index > 0 && ch.isUpper() &&
        field.at(index - 1).isLetterOrNumber()) {
      label += QLatin1Char(' ');
    }
    label += ch;
  }
  label[0] = label.at(0).toUpper();
  return label;
}

QString editablePathDisplayLabel(const QString &propertyPath) {
  if (propertyPath.isEmpty()) {
    return {};
  }

  const auto parts = propertyPath.split(QLatin1Char('.'), Qt::SkipEmptyParts);
  if (parts.isEmpty()) {
    return {};
  }

  if (parts.size() >= 3 &&
      parts[0].compare(QStringLiteral("text"), Qt::CaseInsensitive) == 0 &&
      parts[1].compare(QStringLiteral("animators"), Qt::CaseInsensitive) == 0) {
    const int animatorIndex = parts[2].toInt();
    if (parts.size() == 3) {
      return QStringLiteral("Text Animator %1")
          .arg(animatorIndex + 1);
    }
    if (parts.size() < 4) {
      return QStringLiteral("Text Animator %1")
          .arg(animatorIndex + 1);
    }
    const QString fieldLabel = humanizeAnimatorField(parts[3]);
    return QStringLiteral("Text Animator %1 / %2")
        .arg(animatorIndex + 1)
        .arg(fieldLabel);
  }

  if (parts.size() == 2 &&
      parts[0].compare(QStringLiteral("audio"), Qt::CaseInsensitive) == 0) {
    if (parts[1].compare(QStringLiteral("volume"), Qt::CaseInsensitive) == 0) {
      return QStringLiteral("Volume");
    }
    if (parts[1].compare(QStringLiteral("pan"), Qt::CaseInsensitive) == 0) {
      return QStringLiteral("Pan");
    }
    if (parts[1].compare(QStringLiteral("clipGainDb"), Qt::CaseInsensitive) == 0) {
      return QStringLiteral("Clip Gain");
    }
  }

  const bool isMaskPath =
      parts.front().compare(QStringLiteral("mask"), Qt::CaseInsensitive) == 0;
  const bool isRotoPath =
      parts.front().compare(QStringLiteral("roto"), Qt::CaseInsensitive) == 0;
  if (!isMaskPath && !isRotoPath) {
    return {};
  }

  const QString rootLabel =
      isRotoPath ? QStringLiteral("Roto") : QStringLiteral("Mask");
  if (parts.size() == 1) {
    return rootLabel;
  }

  if (parts.size() == 3 &&
      parts[2].compare(QStringLiteral("enabled"), Qt::CaseInsensitive) == 0) {
    const int maskIndex = parts[1].toInt();
    return QStringLiteral("%1 %2 / Enabled")
        .arg(rootLabel)
        .arg(maskIndex + 1);
  }

  if (parts.size() == 5 &&
      parts[2].compare(QStringLiteral("path"), Qt::CaseInsensitive) == 0) {
    const int maskIndex = parts[1].toInt();
    const int pathIndex = parts[3].toInt();
    const QString pathLabel = QStringLiteral("%1 %2 / Path %3")
                                  .arg(rootLabel)
                                  .arg(maskIndex + 1)
                                  .arg(pathIndex + 1);
    const QString field = parts[4];
    if (field.compare(QStringLiteral("closed"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Closed");
    if (field.compare(QStringLiteral("opacity"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Opacity");
    if (field.compare(QStringLiteral("feather"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Feather");
    if (field.compare(QStringLiteral("featherHorizontal"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Feather H");
    if (field.compare(QStringLiteral("featherVertical"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Feather V");
    if (field.compare(QStringLiteral("featherInner"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Feather Inner");
    if (field.compare(QStringLiteral("featherOuter"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Feather Outer");
    if (field.compare(QStringLiteral("falloff"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Falloff");
    if (field.compare(QStringLiteral("expansion"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Expansion");
    if (field.compare(QStringLiteral("inverted"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Inverted");
    if (field.compare(QStringLiteral("mode"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Mode");
    if (field.compare(QStringLiteral("name"), Qt::CaseInsensitive) == 0) return pathLabel + QStringLiteral(" / Name");
  }

  return QStringLiteral("%1 / %2")
      .arg(rootLabel, propertyPath.mid(propertyPath.indexOf(QLatin1Char('.')) + 1));
}

} // namespace

QStringList ArtifactTimelineKeyframeModel::transformPropertyPaths() {
  return {
      QStringLiteral("transform.position.x"),
      QStringLiteral("transform.position.y"),
      QStringLiteral("transform.rotation"),
      QStringLiteral("transform.scale.x"),
      QStringLiteral("transform.scale.y"),
      QStringLiteral("transform.anchor.x"),
      QStringLiteral("transform.anchor.y"),
  };
}

bool ArtifactTimelineKeyframeModel::isTransformPropertyPath(
    const QString& propertyPath) {
  return transformPropertyPaths().contains(propertyPath);
}

bool ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(
    const QString& groupName) {
  return isTimelineHiddenLayerPropertyGroup(groupName);
}

bool ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(
    const ArtifactCore::PropertyGroup& group) {
  if (isTimelineTextAnimatorLayerPropertyGroup(group)) {
    return false;
  }
  return isTimelineHiddenLayerPropertyGroup(group.name());
}

bool ArtifactTimelineKeyframeModel::isTimelinePropertyGroupExpandedByDefault(
    const QString& groupName) {
  return isTimelineExpandedByDefaultLayerPropertyGroup(groupName);
}

QString ArtifactTimelineKeyframeModel::displayLabelForPropertyPath(
    QString propertyPath) {
  if (propertyPath.isNull() || propertyPath.isEmpty()) {
    return QStringLiteral("Property");
  }
  const QString editableLabel = editablePathDisplayLabel(propertyPath);
  if (!editableLabel.isEmpty()) {
    return editableLabel;
  }
  const QStringList deformationParts = propertyPath.split(QLatin1Char('.'));
  if (deformationParts.size() == 3 &&
      deformationParts[0] == QStringLiteral("deformation2D")) {
    const QString controlLabel = deformationParts[1].startsWith(
            QStringLiteral("grid_"))
        ? QStringLiteral("Grid") : QStringLiteral("Pin");
    return QStringLiteral("2D Deformer / %1 %2 / %3")
        .arg(controlLabel, deformationParts[1],
             deformationParts[2].toUpper());
  }
  if (propertyPath == QStringLiteral("transform.position.x")) {
    return QStringLiteral("Transform / Position X");
  }
  if (propertyPath == QStringLiteral("transform.position.y")) {
    return QStringLiteral("Transform / Position Y");
  }
  if (propertyPath == QStringLiteral("transform.rotation")) {
    return QStringLiteral("Transform / Rotation");
  }
  if (propertyPath == QStringLiteral("transform.scale.x")) {
    return QStringLiteral("Transform / Scale X");
  }
  if (propertyPath == QStringLiteral("transform.scale.y")) {
    return QStringLiteral("Transform / Scale Y");
  }
  if (propertyPath == QStringLiteral("transform.anchor.x")) {
    return QStringLiteral("Transform / Anchor X");
  }
  if (propertyPath == QStringLiteral("transform.anchor.y")) {
    return QStringLiteral("Transform / Anchor Y");
  }
  if (propertyPath == QStringLiteral("shape.path.keyframes")) {
    return QStringLiteral("Path / Path Keyframes");
  }
  if (propertyPath == QStringLiteral("text.value")) {
    return QStringLiteral("Source Text");
  }
  if (propertyPath == QStringLiteral("text.animatorCount")) {
    return QStringLiteral("Text Animators / Count");
  }
  if (propertyPath == QStringLiteral("text.animatorPreset")) {
    return QStringLiteral("Text Animators / Preset");
  }

  QString fallback = propertyPath;
  fallback.replace(QLatin1Char('.'), QStringLiteral(" / "));
  return fallback;
}

ArtifactTimelineKeyframeModel::ArtifactTimelineKeyframeModel(QObject* parent)
    : QObject(parent) {}

ArtifactTimelineKeyframeModel::~ArtifactTimelineKeyframeModel() {}

namespace {
struct LayerPropertyLookup {
    ArtifactCore::AbstractPropertyPtr prop;
    ArtifactAbstractLayerPtr layer;
    bool success = false;
};

LayerPropertyLookup resolveLayerProperty(
    const CompositionID& compId,
    const LayerID& layerId,
    const QString& propertyPath) {
    LayerPropertyLookup result;
    auto* svc = ArtifactProjectService::instance();
    if (!svc) return result;
    auto findResult = svc->findComposition(compId);
    if (!findResult.success) return result;
    auto comp = findResult.ptr.lock();
    if (!comp) return result;
    result.layer = comp->layerById(layerId);
    if (!result.layer) return result;
    const QStringList deformationParts =
        propertyPath.split(QLatin1Char('.'));
    if (deformationParts.size() == 3 &&
        deformationParts[0] == QStringLiteral("deformation2D") &&
        (deformationParts[2] == QStringLiteral("x") ||
         deformationParts[2] == QStringLiteral("y") ||
         deformationParts[2] == QStringLiteral("rotation") ||
         deformationParts[2] == QStringLiteral("weight"))) {
        const QJsonObject state = result.layer->deformation2DData();
        const QString mode = state.value(QStringLiteral("mode")).toString();
        if (mode == QStringLiteral("grid") &&
            (deformationParts[2] == QStringLiteral("rotation") ||
             deformationParts[2] == QStringLiteral("weight"))) return result;
        const QJsonArray controls = state.value(
            LayerAbstractUtilities::deformationControlsKey(mode))
            .toArray();
        bool controlExists = false;
        for (const QJsonValue& value : controls) {
            if (value.isObject() && value.toObject().value(
                    QStringLiteral("id")).toString() == deformationParts[1]) {
                controlExists = true;
                break;
            }
        }
        if (!controlExists) return result;
        result.prop = result.layer->persistentLayerProperty(
            propertyPath, ArtifactCore::PropertyType::Float,
            QVariant(0.0), 100);
        const QString axis = deformationParts[2];
        for (const QJsonValue& controlValue : controls) {
            const QJsonObject control = controlValue.toObject();
            if (control.value(QStringLiteral("id")).toString() !=
                deformationParts[1]) continue;
            const QJsonArray keys = control.value(
                axis + QStringLiteral("Keys")).toArray();
            if (keys.isEmpty()) {
                result.prop->setValue(QVariant(
                    control.value(axis).toDouble()));
                break;
            }
            result.prop->clearKeyFrames();
            result.prop->setAnimatable(true);
            for (const QJsonValue& keyValue : keys) {
                if (!keyValue.isObject()) continue;
                const QJsonObject key = keyValue.toObject();
                const qint64 frame = key.value(QStringLiteral("frame"))
                                         .toVariant().toLongLong();
                const double value = key.value(QStringLiteral("value"))
                                         .toDouble();
                if (!std::isfinite(value)) continue;
                result.prop->addKeyFrame(
                    RationalTime(frame, result.layer->keyframeTimeScale()),
                    value,
                    static_cast<InterpolationType>(std::clamp(
                        key.value(QStringLiteral("interpolation")).toInt(),
                        0, 32)),
                    static_cast<float>(key.value(QStringLiteral("cp1_x"))
                                           .toDouble(0.42)),
                    static_cast<float>(key.value(QStringLiteral("cp1_y"))
                                           .toDouble()),
                    static_cast<float>(key.value(QStringLiteral("cp2_x"))
                                           .toDouble(0.58)),
                    static_cast<float>(key.value(QStringLiteral("cp2_y"))
                                           .toDouble(1.0)),
                    key.value(QStringLiteral("roving")).toBool());
                result.prop->setKeyFrameAnchorAt(
                    RationalTime(frame, result.layer->keyframeTimeScale()),
                    static_cast<ArtifactCore::KeyFrame::Anchor>(std::clamp(
                        key.value(QStringLiteral("anchor")).toInt(), 0, 3)));
                result.prop->setKeyFrameColorLabelAt(
                    RationalTime(frame, result.layer->keyframeTimeScale()),
                    static_cast<ArtifactCore::KeyFrame::ColorLabel>(
                        std::clamp(key.value(
                            QStringLiteral("colorLabel")).toInt(), 0, 6)));
                result.prop->setKeyFrameSoftAt(RationalTime(frame, result.layer->keyframeTimeScale()), key.value(QStringLiteral("soft")).toBool(false));
            }
            break;
        }
        result.prop->setAnimatable(true);
        result.success = true;
        return result;
    }
    result.prop = result.layer->getProperty(propertyPath);
    if (!result.prop) return result;
    result.success = true;
    return result;
}

void notifyLayerChanged(const ArtifactAbstractLayerPtr& layer, const CompositionID& compId, const LayerID& layerId) {
    if (layer) {
        layer->setDirty();
        layer->changed();
        ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
            LayerChangedEvent{compId.toString(), layerId.toString(),
                             LayerChangedEvent::ChangeType::Modified});
    }
}

QString dopeSheetPropertyKey(const LayerID& layerId, const QString& propertyPath) {
    return QStringLiteral("%1|%2").arg(layerId.toString(), propertyPath);
}

QVector<QString> deformationControlPropertyPaths(
    const ArtifactAbstractLayerPtr& layer) {
    QVector<QString> paths;
    if (!layer) return paths;
    const QJsonObject state = layer->deformation2DData();
    const QString mode = state.value(QStringLiteral("mode")).toString();
    const QJsonArray controls = state.value(
        LayerAbstractUtilities::deformationControlsKey(mode))
        .toArray();
    paths.reserve(controls.size() * 2);
    for (const QJsonValue& value : controls) {
        if (!value.isObject()) continue;
        const QString id = value.toObject().value(
            QStringLiteral("id")).toString();
    if (id.isEmpty()) continue;
    paths.push_back(QStringLiteral("deformation2D.%1.x").arg(id));
    paths.push_back(QStringLiteral("deformation2D.%1.y").arg(id));
    if (mode != QStringLiteral("grid")) {
        paths.push_back(QStringLiteral("deformation2D.%1.rotation").arg(id));
        paths.push_back(QStringLiteral("deformation2D.%1.weight").arg(id));
    }
    }
    return paths;
}

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const ArtifactAbstractLayerPtr& layer,
    const QString& propertyPath) {
    if (!layer) {
        return {};
    }

    for (const auto& group : layer->getLayerPropertyGroups()) {
        if (ArtifactTimelineKeyframeModel::shouldHideTimelinePropertyGroup(group)) {
            continue;
        }
        if (const auto property = group.findProperty(propertyPath)) {
            return property;
        }
    }
    if (propertyPath.startsWith(QStringLiteral("deformation2D."))) {
        const QVector<QString> paths = deformationControlPropertyPaths(layer);
        if (std::find(paths.begin(), paths.end(), propertyPath) != paths.end()) {
            auto* mutableLayer = layer.get();
            const QString axis = propertyPath.section(QLatin1Char('.'), 2, 2);
            const QString controlId = propertyPath.section(QLatin1Char('.'), 1, 1);
            const QJsonObject state = layer->deformation2DData();
            const QString controlsKey =
                LayerAbstractUtilities::deformationControlsKey(
                    state.value(QStringLiteral("mode")).toString());
            for (const QJsonValue& value : state.value(controlsKey).toArray()) {
                const QJsonObject control = value.toObject();
                if (control.value(QStringLiteral("id")).toString() == controlId) {
                    return mutableLayer->persistentLayerProperty(
                        propertyPath, ArtifactCore::PropertyType::Float,
                        control.value(axis).toDouble(), 100);
                }
            }
        }
    }
    return {};
}

void restorePropertyKeyframes(const ArtifactCore::AbstractPropertyPtr& property,
                              const std::vector<KeyFrame>& keyframes) {
    if (!property) {
        return;
    }

    property->clearKeyFrames();
    for (const auto& keyframe : keyframes) {
        property->addKeyFrame(keyframe.time, keyframe.value, keyframe.interpolation,
                              keyframe.cp1_x, keyframe.cp1_y, keyframe.cp2_x,
                              keyframe.cp2_y, keyframe.roving);
        property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
        property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
        property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
    }
}

bool commitKeyframeChange(
    const ArtifactAbstractLayerPtr& layer,
    const QString& propertyPath,
    const std::vector<KeyFrame>& beforeKeyframes,
    const std::vector<KeyFrame>& afterKeyframes,
    const bool beforeAnimatable,
    const bool afterAnimatable,
    const QString& label) {
    if (!layer) {
        return false;
    }
    if (auto* undo = UndoManager::instance()) {
        if (!undo->push(std::make_unique<SetLayerPropertyKeyframesCommand>(
                layer, propertyPath, beforeKeyframes, afterKeyframes, label,
                beforeAnimatable, afterAnimatable))) {
            const auto property = findLayerPropertyByPath(layer, propertyPath);
            restorePropertyKeyframes(property, beforeKeyframes);
            if (property) {
                property->setAnimatable(beforeAnimatable);
            }
            layer->changed();
            return false;
        }
    }
    if (propertyPath.startsWith(QStringLiteral("deformation2D.")) &&
        !layer->syncDeformation2DControlProperty(propertyPath)) {
        return false;
    }
    return true;
}

struct DopeSheetPropertyChange {
    ArtifactAbstractLayerPtr layer;
    QString propertyPath;
    std::vector<KeyFrame> beforeKeyframes;
    std::vector<KeyFrame> afterKeyframes;
    bool animatable = false;
};

bool applyDopeSheetTransform(const CompositionID& compId,
                             const std::vector<DopeSheetKeyframeRef>& refs,
                             const std::function<RationalTime(const RationalTime&)>& remapTime) {
    if (refs.empty()) {
        return false;
    }

    auto* svc = ArtifactProjectService::instance();
    if (!svc) {
        return false;
    }
    const auto findResult = svc->findComposition(compId);
    if (!findResult.success) {
        return false;
    }
    const auto composition = findResult.ptr.lock();
    if (!composition) {
        return false;
    }

    QHash<QString, QVector<RationalTime>> selectedTimesByProperty;
    QVector<QString> propertyOrder;
    for (const auto& ref : refs) {
        if (!ref.isValid()) {
            continue;
        }
        const QString key = dopeSheetPropertyKey(ref.layerId, ref.propertyPath);
        if (!selectedTimesByProperty.contains(key)) {
            propertyOrder.push_back(key);
        }
        selectedTimesByProperty[key].push_back(ref.time);
    }

    bool changed = false;
    QHash<QString, ArtifactAbstractLayerPtr> changedLayers;
    std::vector<DopeSheetPropertyChange> propertyChanges;

    for (const auto& propertyKey : propertyOrder) {
        const int sep = propertyKey.indexOf(QLatin1Char('|'));
        if (sep <= 0) {
            continue;
        }

        const LayerID layerId(propertyKey.left(sep));
        const QString propertyPath = propertyKey.mid(sep + 1);
        const auto layer = composition->layerById(layerId);
        if (!layer) {
            continue;
        }
        const auto property = resolveLayerProperty(
            compId, layerId, propertyPath).prop;
        if (!property || !property->isAnimatable()) {
            continue;
        }

        const auto originalKeyframes = property->getKeyFrames();
        if (originalKeyframes.empty()) {
            continue;
        }

        const auto& selectedTimes = selectedTimesByProperty[propertyKey];
        std::vector<KeyFrame> rebuilt;
        rebuilt.reserve(originalKeyframes.size());
        bool propertyChanged = false;

        for (const auto& keyframe : originalKeyframes) {
            const bool isSelected = std::any_of(
                selectedTimes.begin(), selectedTimes.end(),
                [&keyframe](const RationalTime& selectedTime) {
                    return keyframe.time == selectedTime;
                });
            if (!isSelected) {
                rebuilt.push_back(keyframe);
                continue;
            }

            KeyFrame moved = keyframe;
            moved.time = remapTime(keyframe.time);
            rebuilt.push_back(std::move(moved));
            propertyChanged = true;
        }

        if (!propertyChanged) {
            continue;
        }

        std::stable_sort(rebuilt.begin(), rebuilt.end(),
                         [](const KeyFrame& lhs, const KeyFrame& rhs) {
                             return lhs.time < rhs.time;
                         });

        std::vector<KeyFrame> deduped;
        deduped.reserve(rebuilt.size());
        for (const auto& keyframe : rebuilt) {
            if (!deduped.empty() && deduped.back().time == keyframe.time) {
                deduped.back() = keyframe;
                continue;
            }
            deduped.push_back(keyframe);
        }

        restorePropertyKeyframes(property, deduped);
        if (propertyPath.startsWith(QStringLiteral("deformation2D."))) {
            layer->syncDeformation2DControlProperty(propertyPath);
        }
        propertyChanges.push_back(DopeSheetPropertyChange{
            layer, propertyPath, originalKeyframes, deduped,
            property->isAnimatable()});
        changedLayers.insert(layer->id().toString(), layer);
        changed = true;
    }

    for (auto it = changedLayers.begin(); it != changedLayers.end(); ++it) {
        const auto& layer = it.value();
        if (!layer) {
            continue;
        }
        notifyLayerChanged(layer, compId, layer->id());
    }

    if (!propertyChanges.empty()) {
        auto macro = std::make_unique<MacroUndoCommand>(
            QStringLiteral("Edit Dope Sheet Keyframes"));
        for (const auto& change : propertyChanges) {
            macro->addChild(std::make_unique<SetLayerPropertyKeyframesCommand>(
                change.layer, change.propertyPath, change.beforeKeyframes,
                change.afterKeyframes, QStringLiteral("Edit Dope Sheet Keyframes"),
                change.animatable, change.animatable));
        }
        if (auto* undo = UndoManager::instance()) {
            for (const auto& change : propertyChanges) {
                restorePropertyKeyframes(findLayerPropertyByPath(
                                             change.layer, change.propertyPath),
                                         change.beforeKeyframes);
                if (change.propertyPath.startsWith(
                        QStringLiteral("deformation2D."))) {
                    change.layer->syncDeformation2DControlProperty(
                        change.propertyPath);
                }
            }
            if (!undo->push(std::move(macro))) {
                for (const auto& change : propertyChanges) {
                    restorePropertyKeyframes(findLayerPropertyByPath(
                                                 change.layer, change.propertyPath),
                                             change.beforeKeyframes);
                    if (change.propertyPath.startsWith(
                            QStringLiteral("deformation2D."))) {
                        change.layer->syncDeformation2DControlProperty(
                            change.propertyPath);
                    }
                    change.layer->changed();
                }
                return false;
            }
        }
        for (const auto& change : propertyChanges) {
            if (change.propertyPath.startsWith(
                    QStringLiteral("deformation2D."))) {
                change.layer->syncDeformation2DControlProperty(
                    change.propertyPath);
            }
        }
    }

    return changed;
}
} // namespace

std::vector<KeyFrame> ArtifactTimelineKeyframeModel::getKeyframesFor(
    const CompositionID& compId,
    const LayerID& layerId,
    const QString& propertyPath) const {
    if (auto lookup = resolveLayerProperty(compId, layerId, propertyPath); lookup.success) {
        return lookup.prop->getKeyFrames();
    }
    return {};
}

bool ArtifactTimelineKeyframeModel::addKeyframe(const CompositionID& compId,
    const LayerID& layerId,
    const QString& propertyPath,
    const RationalTime& time,
    const QVariant& value,
    InterpolationType interpolation) {
    if (auto lookup = resolveLayerProperty(compId, layerId, propertyPath); lookup.success) {
        const auto beforeKeyframes = lookup.prop->getKeyFrames();
        const bool beforeAnimatable = lookup.prop->isAnimatable();
        lookup.prop->setAnimatable(true);
        lookup.prop->addKeyFrame(time, value, interpolation);
        const auto afterKeyframes = lookup.prop->getKeyFrames();
        if (!commitKeyframeChange(lookup.layer, propertyPath, beforeKeyframes,
                                  afterKeyframes, beforeAnimatable, true,
                                  QStringLiteral("Add Keyframe"))) {
            return false;
        }
        notifyLayerChanged(lookup.layer, compId, layerId);
        return true;
    }
    return false;
}

bool ArtifactTimelineKeyframeModel::addKeyframeWithBezier(const CompositionID& compId,
    const LayerID& layerId,
    const QString& propertyPath,
    const RationalTime& time,
    const QVariant& value,
    float cp1_x, float cp1_y, float cp2_x, float cp2_y) {
    if (auto lookup = resolveLayerProperty(compId, layerId, propertyPath); lookup.success) {
        const auto beforeKeyframes = lookup.prop->getKeyFrames();
        const bool beforeAnimatable = lookup.prop->isAnimatable();
        lookup.prop->setAnimatable(true);
        lookup.prop->addKeyFrame(time, value, InterpolationType::Bezier, cp1_x, cp1_y, cp2_x, cp2_y, false);
        const auto afterKeyframes = lookup.prop->getKeyFrames();
        if (!commitKeyframeChange(lookup.layer, propertyPath, beforeKeyframes,
                                  afterKeyframes, beforeAnimatable, true,
                                  QStringLiteral("Add Bezier Keyframe"))) {
            return false;
        }
        notifyLayerChanged(lookup.layer, compId, layerId);
        return true;
    }
    return false;
}

bool ArtifactTimelineKeyframeModel::moveKeyframe(const CompositionID& compId,
    const LayerID& layerId,
    const QString& propertyPath,
    const RationalTime& fromTime,
    const RationalTime& toTime) {
    if (auto lookup = resolveLayerProperty(compId, layerId, propertyPath); lookup.success) {
        if (!lookup.prop->isAnimatable() || fromTime == toTime) return false;
        const auto keyframes = lookup.prop->getKeyFrames();
        const auto it = std::find_if(keyframes.begin(), keyframes.end(),
            [&fromTime](const KeyFrame& kf) { return kf.time == fromTime; });
        if (it == keyframes.end()) return false;
        KeyFrame moved = *it;
        moved.time = toTime;
        const bool beforeAnimatable = lookup.prop->isAnimatable();
        lookup.prop->removeKeyFrame(fromTime);
        lookup.prop->addKeyFrame(toTime, moved.value, moved.interpolation,
                                 moved.cp1_x, moved.cp1_y, moved.cp2_x,
                                 moved.cp2_y, moved.roving);
        lookup.prop->setKeyFrameAnchorAt(toTime, moved.anchor);
        lookup.prop->setKeyFrameColorLabelAt(toTime, moved.colorLabel);
        lookup.prop->setKeyFrameSoftAt(toTime, moved.soft);
        const auto afterKeyframes = lookup.prop->getKeyFrames();
        if (!commitKeyframeChange(lookup.layer, propertyPath, keyframes,
                                  afterKeyframes, beforeAnimatable,
                                  beforeAnimatable,
                                  QStringLiteral("Move Keyframe"))) {
            return false;
        }
        notifyLayerChanged(lookup.layer, compId, layerId);
        return true;
    }
    return false;
}

bool ArtifactTimelineKeyframeModel::moveKeyframesTogether(
    const QVector<TimelineKeyframeMove>& moves) {
    struct Change {
        CompositionID compositionId;
        LayerID layerId;
        QString path;
        std::vector<KeyFrame> before;
        std::vector<KeyFrame> after;
        QVector<RationalTime> movedTimes;
        int64_t frameScale;
        int64_t durationFrames;
        QSet<int64_t> destinationFrames;
    };
    QVector<Change> changes;
    bool moved = false;
    auto* undo = UndoManager::instance();
    auto* service = ArtifactProjectService::instance();
    if (!undo || !service) return false;

    for (const auto& move : moves) {
        const auto& source = move.source;
        if (!source.isValid() || !std::isfinite(move.destination.toSeconds()) ||
            move.destination.toSeconds() < 0.0) return false;
        auto change = std::find_if(changes.begin(), changes.end(), [&](const Change& item) {
            return item.compositionId == move.compositionId &&
                   item.layerId == source.layerId && item.path == source.propertyPath;
        });
        if (change == changes.end()) {
            const auto lookup = resolveLayerProperty(
                move.compositionId, source.layerId, source.propertyPath);
            if (!lookup.success || lookup.layer->isLocked() ||
                !lookup.prop->isAnimatable()) return false;
            const auto composition = service->findComposition(move.compositionId).ptr.lock();
            if (!composition) return false;
            const auto keys = lookup.prop->getKeyFrames();
            changes.push_back(Change{move.compositionId, source.layerId,
                                     source.propertyPath, keys, keys, {},
                                     lookup.layer->keyframeTimeScale(),
                                     composition->frameRange().duration(), {}});
            change = changes.end() - 1;
        }
        const auto key = std::find_if(change->before.cbegin(), change->before.cend(),
            [&](const KeyFrame& frame) { return frame.time == source.time; });
        if (key == change->before.cend() || change->movedTimes.contains(source.time)) {
            return false;
        }
        change->movedTimes.push_back(source.time);
        if (source.time != move.destination) {
            const auto frame = move.destination.rescaledTo(change->frameScale);
            if (frame < 0 || frame >= change->durationFrames ||
                move.destination != RationalTime(frame, change->frameScale)) return false;
            change->destinationFrames.insert(frame);
        }
        change->after[key - change->before.cbegin()].time = move.destination;
        moved |= !(source.time == move.destination);
    }
    if (!moved) return false;

    for (auto& change : changes) {
        QSet<int64_t> occupiedDestinations;
        for (const auto& key : change.after) {
            const auto frame = key.time.rescaledTo(change.frameScale);
            if (!change.destinationFrames.contains(frame)) continue;
            if (occupiedDestinations.contains(frame)) return false;
            occupiedDestinations.insert(frame);
        }
        std::sort(change.after.begin(), change.after.end(),
                  [](const KeyFrame& a, const KeyFrame& b) { return a.time < b.time; });
        if (std::adjacent_find(change.after.cbegin(), change.after.cend(),
                [](const KeyFrame& a, const KeyFrame& b) { return a.time == b.time; })
            != change.after.cend()) return false;
    }

    const auto apply = [changes = std::move(changes)](bool forward) {
        QVector<ArtifactCore::AbstractPropertyPtr> properties;
        QVector<ArtifactAbstractLayerPtr> layers;
        properties.reserve(changes.size());
        layers.reserve(changes.size());
        const auto sameKey = [](const KeyFrame& a, const KeyFrame& b) {
            return a.time == b.time && a.value == b.value &&
                   a.interpolation == b.interpolation &&
                   a.cp1_x == b.cp1_x && a.cp1_y == b.cp1_y &&
                   a.cp2_x == b.cp2_x && a.cp2_y == b.cp2_y &&
                   a.roving == b.roving && a.anchor == b.anchor &&
                   a.colorLabel == b.colorLabel && a.soft == b.soft;
        };
        for (const auto& change : changes) {
            const auto lookup = resolveLayerProperty(
                change.compositionId, change.layerId, change.path);
            if (!lookup.success || lookup.layer->isLocked() ||
                !lookup.prop->isAnimatable()) return false;
            const auto actual = lookup.prop->getKeyFrames();
            const auto& expected = forward ? change.before : change.after;
            if (!std::is_permutation(actual.begin(), actual.end(),
                                     expected.begin(), expected.end(), sameKey)) return false;
            properties.push_back(lookup.prop);
            layers.push_back(lookup.layer);
        }
        for (qsizetype i = 0; i < changes.size(); ++i) {
            restorePropertyKeyframes(properties[i], forward ? changes[i].after : changes[i].before);
        }
        for (qsizetype i = 0; i < changes.size(); ++i) {
            const auto& change = changes[i];
            if (change.path.startsWith(QStringLiteral("deformation2D."))) {
                layers[i]->syncDeformation2DControlProperty(change.path);
            }
            notifyLayerChanged(layers[i], change.compositionId, change.layerId);
        }
        return true;
    };
    return undo->push(std::make_unique<TimelineKeyframeSnapshotCommand>(
        tr("Move Keyframes Across Compositions"),
        [apply] { return apply(true); }, [apply] { return apply(false); }));
}

bool ArtifactTimelineKeyframeModel::removeKeyframe(const CompositionID& compId,
    const LayerID& layerId,
    const QString& propertyPath,
    const RationalTime& time) {
    if (auto lookup = resolveLayerProperty(compId, layerId, propertyPath); lookup.success) {
        const auto beforeKeyframes = lookup.prop->getKeyFrames();
        if (!lookup.prop->hasKeyFrameAt(time)) {
            return false;
        }
        const bool beforeAnimatable = lookup.prop->isAnimatable();
        lookup.prop->removeKeyFrame(time);
        const auto afterKeyframes = lookup.prop->getKeyFrames();
        if (!commitKeyframeChange(lookup.layer, propertyPath, beforeKeyframes,
                                  afterKeyframes, beforeAnimatable,
                                  beforeAnimatable,
                                  QStringLiteral("Remove Keyframe"))) {
            return false;
        }
        notifyLayerChanged(lookup.layer, compId, layerId);
        return true;
    }
    return false;
}

std::vector<DopeSheetKeyframeEntry>
ArtifactTimelineKeyframeModel::collectDopeSheetKeyframesForLayer(
    const CompositionID& compId,
    const LayerID& layerId) const {
    std::vector<DopeSheetKeyframeEntry> result;
    auto* svc = ArtifactProjectService::instance();
    if (!svc) {
        return result;
    }

    const auto findResult = svc->findComposition(compId);
    if (!findResult.success) {
        return result;
    }

    const auto composition = findResult.ptr.lock();
    if (!composition) {
        return result;
    }

    const auto layer = composition->layerById(layerId);
    if (!layer) {
        return result;
    }

    for (const auto& group : layer->getLayerPropertyGroups()) {
        if (shouldHideTimelinePropertyGroup(group)) {
            continue;
        }
        for (const auto& property : group.sortedProperties()) {
            if (!property || !property->isAnimatable()) {
                continue;
            }
            for (const auto& keyframe : property->getKeyFrames()) {
                result.push_back(
                    DopeSheetKeyframeEntry{layerId, property->getName(), keyframe});
            }
        }
    }
    for (const QString& path : deformationControlPropertyPaths(layer)) {
        const auto property = resolveLayerProperty(compId, layerId, path).prop;
        if (!property || !property->isAnimatable()) continue;
        for (const auto& keyframe : property->getKeyFrames()) {
            result.push_back(DopeSheetKeyframeEntry{layerId, path, keyframe});
        }
    }

    std::stable_sort(result.begin(), result.end(),
                     [](const DopeSheetKeyframeEntry& lhs,
                        const DopeSheetKeyframeEntry& rhs) {
                         if (lhs.keyframe.time == rhs.keyframe.time) {
                             return lhs.propertyPath < rhs.propertyPath;
                         }
                         return lhs.keyframe.time < rhs.keyframe.time;
                     });
    return result;
}

bool ArtifactTimelineKeyframeModel::offsetKeyframes(
    const CompositionID& compId,
    const std::vector<DopeSheetKeyframeRef>& refs,
    const RationalTime& delta) {
    if (delta.value() == 0) {
        return false;
    }

    return applyDopeSheetTransform(
        compId, refs,
        [&delta](const RationalTime& time) {
            const RationalTime moved = time + delta;
            return moved < RationalTime(0, moved.scale())
                       ? RationalTime(0, moved.scale())
                       : moved;
        });
}

bool ArtifactTimelineKeyframeModel::scaleKeyframes(
    const CompositionID& compId,
    const std::vector<DopeSheetKeyframeRef>& refs,
    const RationalTime& pivot,
    double factor) {
    if (refs.empty() || !std::isfinite(factor) || factor <= 0.0) {
        return false;
    }

    return applyDopeSheetTransform(
        compId, refs,
        [&pivot, factor](const RationalTime& time) {
            const int64_t scale = std::max<int64_t>(1, time.scale());
            const int64_t pivotValue = pivot.rescaledTo(scale);
            const int64_t sourceValue = time.rescaledTo(scale);
            const double scaledValue =
                static_cast<double>(pivotValue) +
                (static_cast<double>(sourceValue - pivotValue) * factor);
            const int64_t roundedValue =
                static_cast<int64_t>(std::llround(scaledValue));
            return RationalTime(std::max<int64_t>(0, roundedValue), scale);
        });
}

} // namespace Artifact
