#pragma once

#include <functional>

class QWidget;

namespace Artifact {

using ArtifactMainWindowEventCallback = std::function<void(const void*)>;

void* applicationSubscribeWorkspaceModeEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeToolChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
int applicationToolChangedDiagnosticForWindow(const void* event);
void* applicationSubscribeToolOptionChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeLayerSelectionChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeLayerChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeOpenRecentProjectEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeCreateCompositionEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeImportAssetsEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeOpenProjectEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void* applicationSubscribeProjectChangedEventForWindow(
    const ArtifactMainWindowEventCallback& callback);
void applicationDestroyEventSubscriptionForWindow(void* subscription);
void applicationPublishLayerChangedEventForWindow(const void* event);
void applicationSyncTextToolOptionsForWindow(QWidget* toolOptionsBar,
                                             void* layer);
void applicationSyncShapeToolOptionsForWindow(QWidget* toolOptionsBar,
                                              void* layer);
bool applicationApplyLayerToolOptionForWindow(const void* event, void* layer);

} // namespace Artifact
