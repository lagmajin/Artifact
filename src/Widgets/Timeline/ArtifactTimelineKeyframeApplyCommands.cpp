module;

#include <QSet>
#include <QString>
#include <QVector>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>

#include <utility>

export module Artifact.Timeline.KeyframeApplyCommands;

import Artifact.Composition.Abstract;
import Artifact.Event.Layer.Change.Types;
import Artifact.Layer.Abstract;
import Artifact.Layer.Abstract.Utilities;
import Event.Bus;
import Property.Abstract;
import Time.Rational;
import Undo.UndoManager;

namespace {

ArtifactCore::AbstractPropertyPtr findLayerPropertyByPath(
    const Artifact::ArtifactAbstractLayerPtr &layer,
    const QString &propertyPath) {
  if (!layer || propertyPath.trimmed().isEmpty()) return {};
  const auto groups = layer->getLayerPropertyGroups();
  for (const auto &group : groups) {
    for (const auto &property : group.sortedProperties()) {
      if (property && property->getName() == propertyPath) return property;
    }
  }
  const QStringList parts = propertyPath.split(QLatin1Char('.'));
  if (parts.size() == 3 && parts[0] == QStringLiteral("deformation2D") &&
      (parts[2] == QStringLiteral("x") || parts[2] == QStringLiteral("y") ||
       parts[2] == QStringLiteral("rotation") ||
       parts[2] == QStringLiteral("weight"))) {
    const QJsonObject state = layer->deformation2DData();
    const bool grid = state.value(QStringLiteral("mode")).toString() ==
                      QStringLiteral("grid");
    if (grid && (parts[2] == QStringLiteral("rotation") ||
                 parts[2] == QStringLiteral("weight"))) return {};
    const QJsonArray controls = state.value(
        Artifact::LayerAbstractUtilities::deformationControlsKey(grid))
        .toArray();
    for (const QJsonValue& value : controls) {
      const QJsonObject control = value.toObject();
      if (control.value(QStringLiteral("id")).toString() == parts[1]) {
        return layer->persistentLayerProperty(
            propertyPath, ArtifactCore::PropertyType::Float,
            control.value(parts[2]).toDouble(), 100);
      }
    }
  }
  return {};
}

} // namespace

export namespace Artifact {

struct InterpolationChangeRecord {
  ArtifactAbstractLayerWeak layer;
  QString propertyPath;
  ArtifactCore::RationalTime time;
  ArtifactCore::KeyFrame before;
  ArtifactCore::KeyFrame after;
};

class ApplyInterpolationCommand final : public UndoCommand {
public:
  explicit ApplyInterpolationCommand(QVector<InterpolationChangeRecord> records)
      : records_(std::move(records)) {}

  void undo() override { lastOperationSucceeded_ = apply(false); }
  void redo() override { lastOperationSucceeded_ = apply(true); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
  QString label() const override { return QStringLiteral("Apply Interpolation"); }

private:
  bool apply(bool useAfter) {
    bool succeeded = true;
    QSet<QString> changedLayerIds;
    for (const auto &record : records_) {
      auto layer = record.layer.lock();
      if (!layer) {
        succeeded = false;
        continue;
      }
      const auto property = findLayerPropertyByPath(layer, record.propertyPath);
      if (!property) {
        succeeded = false;
        continue;
      }
      const auto &keyframe = useAfter ? record.after : record.before;
      property->addKeyFrame(
          keyframe.time,
          keyframe.value.isValid() ? keyframe.value : property->getValue(),
          keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
          keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
      property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
      property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
      property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
      if (record.propertyPath.startsWith(QStringLiteral("deformation2D."))) {
        layer->syncDeformation2DControlProperty(record.propertyPath);
      }
      layer->changed();
      changedLayerIds.insert(layer->id().toString());
    }

    for (const auto &record : records_) {
      auto layer = record.layer.lock();
      if (!layer || !changedLayerIds.contains(layer->id().toString())) continue;
      if (auto *comp = static_cast<ArtifactAbstractComposition *>(
              layer->composition())) {
        ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
            LayerChangedEvent{comp->id().toString(), layer->id().toString(),
                              LayerChangedEvent::ChangeType::Modified});
      }
    }

    if (auto *mgr = UndoManager::instance()) mgr->notifyAnythingChanged();
    return succeeded && !changedLayerIds.isEmpty();
  }

  QVector<InterpolationChangeRecord> records_;
  bool lastOperationSucceeded_ = true;
};

struct RovingChangeRecord {
  ArtifactAbstractLayerWeak layer;
  QString propertyPath;
  ArtifactCore::RationalTime time;
  ArtifactCore::KeyFrame before;
  ArtifactCore::KeyFrame after;
};

class ApplyRovingCommand final : public UndoCommand {
public:
  explicit ApplyRovingCommand(QVector<RovingChangeRecord> records)
      : records_(std::move(records)) {}

  void undo() override { lastOperationSucceeded_ = apply(false); }
  void redo() override { lastOperationSucceeded_ = apply(true); }
  bool lastOperationSucceeded() const override { return lastOperationSucceeded_; }
  QString label() const override { return QStringLiteral("Apply Roving"); }

private:
  bool apply(bool useAfter) {
    bool succeeded = true;
    QSet<QString> changedLayerIds;
    for (const auto &record : records_) {
      auto layer = record.layer.lock();
      if (!layer) {
        succeeded = false;
        continue;
      }
      const auto property = findLayerPropertyByPath(layer, record.propertyPath);
      if (!property) {
        succeeded = false;
        continue;
      }
      const auto &keyframe = useAfter ? record.after : record.before;
      property->addKeyFrame(
          keyframe.time,
          keyframe.value.isValid() ? keyframe.value : property->getValue(),
          keyframe.interpolation, keyframe.cp1_x, keyframe.cp1_y,
          keyframe.cp2_x, keyframe.cp2_y, keyframe.roving);
      property->setKeyFrameAnchorAt(keyframe.time, keyframe.anchor);
      property->setKeyFrameColorLabelAt(keyframe.time, keyframe.colorLabel);
      property->setKeyFrameSoftAt(keyframe.time, keyframe.soft);
      if (record.propertyPath.startsWith(QStringLiteral("deformation2D."))) {
        layer->syncDeformation2DControlProperty(record.propertyPath);
      }
      layer->changed();
      changedLayerIds.insert(layer->id().toString());
    }

    for (const auto &record : records_) {
      auto layer = record.layer.lock();
      if (!layer || !changedLayerIds.contains(layer->id().toString())) continue;
      if (auto *comp = static_cast<ArtifactAbstractComposition *>(
              layer->composition())) {
        ArtifactCore::globalEventBus().publish<LayerChangedEvent>(
            LayerChangedEvent{comp->id().toString(), layer->id().toString(),
                              LayerChangedEvent::ChangeType::Modified});
      }
    }

    if (auto *mgr = UndoManager::instance()) mgr->notifyAnythingChanged();
    return succeeded && !changedLayerIds.isEmpty();
  }

  QVector<RovingChangeRecord> records_;
  bool lastOperationSucceeded_ = true;
};

} // namespace Artifact
