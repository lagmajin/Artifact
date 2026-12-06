#pragma once

class QWidget;

namespace Artifact::StartupWidgetFactories {

QWidget* createAnimationTimelineWidget(QWidget* parent, const void* compositionId);
QWidget* createAudioMiniWidget(QWidget* parent, const void* compositionId);
QWidget* createClipBufferWidget(QWidget* parent);
QWidget* createCompositionAudioMixerWidget(QWidget* parent);
QWidget* createContextShortcutHelperWidget(QWidget* parent);
QWidget* createCoordinateManagerWidget(QWidget* parent);
QWidget* createDeliveryReadinessWidget(QWidget* parent);
QWidget* createDopeSheetWidget(QWidget* parent, const void* compositionId);
QWidget* createHistoryTimelineWidget(QWidget* parent);
QWidget* createPerformanceHUD(QWidget* parent);
void configurePerformanceHUD(QWidget* widget, void* controller);
QWidget* createPlaybackControlTestWidget(QWidget* parent);
QWidget* createPlaybackControlWidget(QWidget* parent);

} // namespace Artifact::StartupWidgetFactories
