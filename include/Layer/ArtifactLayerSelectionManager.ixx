module;
#include <QSet>
#include <QVector>
#include <QObject>
#include <wobjectdefs.h>
export module Artifact.Layers.Selection.Manager;

import Artifact.Layer.Abstract;
import Artifact.Composition.Abstract;
import Memory.SharedPtr;

export namespace Artifact {

 class ArtifactLayerSelectionManager : public QObject {
   W_OBJECT(ArtifactLayerSelectionManager)
 private:
  class Impl;
  Impl* impl_;
 public:
  explicit ArtifactLayerSelectionManager(QObject* parent = nullptr);
  ~ArtifactLayerSelectionManager();
    static ArtifactLayerSelectionManager* instance();

  // Layer Selection
  void selectLayer(const ArtifactAbstractLayerPtr& layer);
  void addToSelection(const ArtifactAbstractLayerPtr& layer);
  void removeFromSelection(const ArtifactAbstractLayerPtr& layer);
  void clearSelection();
  bool isSelected(const ArtifactAbstractLayerPtr& layer) const;
  QSet<ArtifactAbstractLayerPtr> selectedLayers() const;
  QVector<ArtifactAbstractLayerPtr> selectedLayersInOrder() const;
  ArtifactAbstractLayerPtr currentLayer() const;

  // Composition Context
  void setActiveComposition(const ArtifactCompositionPtr& comp);
  ArtifactCompositionPtr activeComposition() const;

 };

}
