module;
#include <memory>
#include <utility>
#include <QDebug>
#include <QString>
#include <QVariant>

module Artifact.Service.ActiveContext;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layers.Selection.Manager;
import Frame.Position;
import Undo.UndoManager;

namespace Artifact
{
 void ArtifactActiveContextService::setLayerInAtCurrentTime() {
  auto l = ArtifactLayerSelectionManager::instance()->currentLayer();
  auto comp = activeComposition();
  if (l && comp) {
   const auto now = comp->framePosition();
   if (l->isTimingLocked() ||
       l->inPoint().framePosition() == now.framePosition()) {
    return;
   }
    const qint64 oldIn = l->inPoint().framePosition();
    const qint64 newIn = now.framePosition();
    if (auto* undo = UndoManager::instance()) {
     if (!undo->push(std::make_unique<SetLayerPropertyValueCommand>(
             l, QStringLiteral("time.inPoint"),
             QVariant::fromValue(oldIn), QVariant::fromValue(newIn),
             QStringLiteral("Set Layer In")))) {
      return;
     }
    } else {
     l->setInPoint(now);
     if (l->inPoint().framePosition() != newIn) {
      return;
     }
   }
   qDebug() << "[ActiveContext] Set In for" << l->layerName() << "to" << newIn;
  }
 }

 void ArtifactActiveContextService::setLayerOutAtCurrentTime() {
  auto l = ArtifactLayerSelectionManager::instance()->currentLayer();
  auto comp = activeComposition();
  if (l && comp) {
   const auto now = comp->framePosition();
   if (l->isTimingLocked() ||
       l->outPoint().framePosition() == now.framePosition()) {
    return;
   }
    const qint64 oldOut = l->outPoint().framePosition();
    const qint64 newOut = now.framePosition();
    if (auto* undo = UndoManager::instance()) {
     if (!undo->push(std::make_unique<SetLayerPropertyValueCommand>(
             l, QStringLiteral("time.outPoint"),
             QVariant::fromValue(oldOut), QVariant::fromValue(newOut),
             QStringLiteral("Set Layer Out")))) {
      return;
     }
    } else {
     l->setOutPoint(now);
     if (l->outPoint().framePosition() != newOut) {
      return;
     }
   }
  }
 }

 void ArtifactActiveContextService::trimLayerInAtCurrentTime() {
  auto l = ArtifactLayerSelectionManager::instance()->currentLayer();
  auto comp = activeComposition();
  if (l && comp) {
   auto now = comp->framePosition();
   if (l->isTimingLocked()) {
    return;
   }
   const qint64 oldIn = l->inPoint().framePosition();
   const qint64 oldStart = l->startTime().framePosition();
   const qint64 newFrame = now.framePosition();
   if (oldIn == newFrame && oldStart == newFrame) {
    return;
   }
   if (auto* undo = UndoManager::instance()) {
    auto macro = std::make_unique<MacroUndoCommand>(
        QStringLiteral("Trim Layer In"));
    if (oldIn != newFrame) {
     macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
         l, QStringLiteral("time.inPoint"),
         QVariant::fromValue(oldIn), QVariant::fromValue(newFrame),
         QStringLiteral("Trim Layer In Point")));
    }
    if (oldStart != newFrame) {
     macro->addChild(std::make_unique<SetLayerPropertyValueCommand>(
         l, QStringLiteral("time.startTime"),
         QVariant::fromValue(oldStart), QVariant::fromValue(newFrame),
         QStringLiteral("Trim Layer Source Start")));
    }
     if (!undo->push(std::move(macro))) {
      return;
     }
    } else {
     l->setInPoint(now);
     l->setStartTime(now);
     if (l->inPoint().framePosition() != newFrame ||
         l->startTime().framePosition() != newFrame) {
      l->setInPoint(FramePosition(oldIn));
      l->setStartTime(FramePosition(oldStart));
      return;
     }
   }
   qDebug() << "[ActiveContext] Trim In for" << l->layerName() << "to" << now.framePosition();
  }
 }

 void ArtifactActiveContextService::trimLayerOutAtCurrentTime() {
  auto l = ArtifactLayerSelectionManager::instance()->currentLayer();
  auto comp = activeComposition();
  if (l && comp) {
   auto now = comp->framePosition();
   if (l->isTimingLocked() ||
       l->outPoint().framePosition() == now.framePosition()) {
    return;
   }
    const qint64 oldOut = l->outPoint().framePosition();
    const qint64 newOut = now.framePosition();
    if (auto* undo = UndoManager::instance()) {
     if (!undo->push(std::make_unique<SetLayerPropertyValueCommand>(
             l, QStringLiteral("time.outPoint"),
             QVariant::fromValue(oldOut), QVariant::fromValue(newOut),
             QStringLiteral("Trim Layer Out")))) {
      return;
     }
    } else {
     l->setOutPoint(now);
     if (l->outPoint().framePosition() != newOut) {
      return;
     }
   }
   qDebug() << "[ActiveContext] Trim Out for" << l->layerName() << "to" << now.framePosition();
  }
 }
}
