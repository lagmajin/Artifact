module;

#include <QString>

#include <cstddef>
#include <utility>

export module Artifact.Widgets.CompositionConstructionUndoCommand;

import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Construction;
import Artifact.Event.Layer.Change.Types;
import Artifact.Project;
import Event.Bus;
import Memory.SharedPtr;
import Undo.UndoManager;

namespace Artifact {
export class ConstructionItemUndoCommand final : public UndoCommand {
  ArtifactAbstractLayerWeak layer_;
  size_t index_;
  ConstructionItem before_, after_;
  bool succeeded_ = true;
  void apply(const ConstructionItem &item) {
    const auto layer = ArtifactCore::dynamicPointerCast<ArtifactConstructionLayer>(layer_.lock());
    succeeded_ = layer && index_ < layer->constructionItems().size() &&
        layer->constructionItems()[index_].id == item.id && layer->setConstructionItem(index_, item);
    if (!succeeded_) return;
    if (auto *comp = static_cast<ArtifactAbstractComposition *>(layer->composition())) {
      ArtifactCore::globalEventBus().publish<LayerChangedEvent>(LayerChangedEvent{
          comp->id().toString(), layer->id().toString(), LayerChangedEvent::ChangeType::Modified});
    }
    if (auto *manager = UndoManager::instance()) manager->notifyAnythingChanged();
  }
public:
  ConstructionItemUndoCommand(const ArtifactAbstractLayerPtr &layer, size_t index,
      const ConstructionItem &before, const ConstructionItem &after)
      : layer_(layer), index_(index), before_(before), after_(after) {}
  void undo() override { apply(before_); }
  void redo() override { apply(after_); }
  QString label() const override { return QStringLiteral("Edit construction item"); }
  bool lastOperationSucceeded() const override { return succeeded_; }
};

// Project-level guides live on ArtifactProject::guideSet(), not on a layer, so
// they need their own command. Snapshotting the whole set keeps add / remove /
// clear on one path and matches how the viewport writes the set today.
export class ProjectGuideSetUndoCommand final : public UndoCommand {
  ArtifactProjectWeakPtr project_;
  GuideSet before_, after_;
  QString label_;
  bool succeeded_ = true;
  void apply(const GuideSet &set) {
    const auto project = project_.lock();
    succeeded_ = static_cast<bool>(project);
    if (!succeeded_) return;
    project->setGuideSet(set);
    if (auto *manager = UndoManager::instance()) manager->notifyAnythingChanged();
  }

 public:
  ProjectGuideSetUndoCommand(const ArtifactProjectPtr &project, GuideSet before,
                             GuideSet after, QString label)
      : project_(project), before_(std::move(before)), after_(std::move(after)),
        label_(std::move(label)) {}
  void undo() override { apply(before_); }
  void redo() override { apply(after_); }
  QString label() const override { return label_; }
  bool lastOperationSucceeded() const override { return succeeded_; }
  size_t estimatedMemoryBytes() const override {
    return sizeof(*this) + static_cast<size_t>(before_.guides.size() + after_.guides.size()) *
                               sizeof(GuideDefinition);
  }
};


} // namespace Artifact
