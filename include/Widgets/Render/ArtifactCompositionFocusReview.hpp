#pragma once

class QWidget;

namespace Artifact {

struct CompositionFocusReviewState {
  bool showGuides = false;
  bool showSafeMargins = false;
  bool showGizmo = false;
  bool showGrid = false;
};

QWidget* beginCompositionFocusReview(QWidget* widget, CompositionFocusReviewState& state);
void endCompositionFocusReview(QWidget* widget, const CompositionFocusReviewState& state);
void toggleCompositionFocusReviewPlayback(QWidget* widget);
void pauseCompositionFocusReviewPlayback(QWidget* widget);

} // namespace Artifact
