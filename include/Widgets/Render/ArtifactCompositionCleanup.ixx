module;

#include <QString>
#include <QToolButton>
#include <QWidget>

#include <functional>
#include <vector>

export module Artifact.Widgets.CompositionCleanup;

import Core.ArtifactFunction;
import Artifact.Composition.Abstract;
import Artifact.Widgets.CompositionRenderController;

export namespace Artifact {

class ViewportLayoutButton final : public QToolButton {
public:
  explicit ViewportLayoutButton(QWidget* parent = nullptr);

  void setActivatedCallback(ArtifactCore::ArtifactFunction<void()> callback);

protected:
  void nextCheckState() override;

private:
  ArtifactCore::ArtifactFunction<void()> activatedCallback_;
};

struct CompositionCleanupMove {
  QString layerId;
  float beforeX = 0.0f;
  float beforeY = 0.0f;
  float afterX = 0.0f;
  float afterY = 0.0f;
};

struct CompositionCleanupCandidate {
  QString ruleId;
  QString message;
  QString actionLabel;
  std::vector<CompositionCleanupMove> moves;
};

std::vector<CompositionCleanupCandidate> analyzeCompositionCleanup(
    const ArtifactCompositionPtr& composition);
bool applyCompositionCleanupCandidate(
    const ArtifactCompositionPtr& composition,
    const CompositionCleanupCandidate& candidate);
void previewCompositionCleanupCandidate(
    CompositionRenderController* controller,
    const ArtifactCompositionPtr& composition,
    const CompositionCleanupCandidate& candidate);
void showCompositionCleanupDialog(
    QWidget* parent,
    CompositionRenderController* controller,
    const ArtifactCompositionPtr& composition);

}
