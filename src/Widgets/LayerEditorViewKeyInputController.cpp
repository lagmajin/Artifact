module;

#include <Qt>
#include <QKeyEvent>


module Artifact.Widgets.LayerEditor.ViewKeyInputController;

import Core.ArtifactMath;
import Artifact.Render.IRenderer;
import Math.Vec;
import Tool;
import UI.ShortcutBindings;
import Artifact.Widgets.LayerEditor.ViewportChrome;

namespace Artifact {

LayerEditorViewKeyInputResult LayerEditorViewKeyInputController::handle(
    const LayerEditorViewKeyInputState& state,
    const LayerEditorViewKeyInputCallbacks& callbacks,
    ArtifactIRenderer& renderer) const
{
 if (!state.zoomLevel || !state.event) return {};

 // ShortcutBindings is the only source of truth for the physical keys. These
 // are LayerEditor.* IDs, so rebinding them in the settings dialog immediately
 // changes this panel; nothing here inspects a raw Qt::Key.
 const auto matches = [&state](ArtifactCore::ShortcutId id) {
  return ArtifactCore::ShortcutBindings::instance().matchesInContext(
      state.event, id, QStringLiteral("Panel.LayerEditor"));
 };
 const auto recordHistory = [&]() {
  if (!state.autoRepeat && callbacks.recordViewStateBeforeNavigation)
   callbacks.recordViewStateBeforeNavigation();
 };

 if (state.hasTargetLayer) {
  int layerState = -1;
  if (matches(ArtifactCore::ShortcutId::LayerEditorToggleVisible)) layerState = 0;
  if (matches(ArtifactCore::ShortcutId::LayerEditorToggleLock)) layerState = 1;
  if (matches(ArtifactCore::ShortcutId::LayerEditorToggleSolo)) layerState = 2;
  if (layerState >= 0) {
   if (!state.autoRepeat && callbacks.toggleLayerState)
    callbacks.toggleLayerState(layerState);
   return {true, false};
  }
 }

 if (matches(ArtifactCore::ShortcutId::LayerEditorSurfaceEdit)) {
  if (!state.autoRepeat && callbacks.setSurfaceMode)
   callbacks.setSurfaceMode(LayerEditorSurfaceMode::Edit);
  return {true, false};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorSurfaceInspect)) {
  if (!state.autoRepeat && callbacks.setSurfaceMode)
   callbacks.setSurfaceMode(LayerEditorSurfaceMode::Inspect);
  return {true, false};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorSurfaceImpact)) {
  if (!state.autoRepeat && callbacks.setSurfaceMode)
   callbacks.setSurfaceMode(LayerEditorSurfaceMode::Impact);
  return {true, false};
 }

 if (matches(ArtifactCore::ShortcutId::LayerEditorDisplayColor)) {
  if (!state.autoRepeat && callbacks.setDisplayMode)
   callbacks.setDisplayMode(DisplayMode::Color);
  return {true, false};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorDisplayAlpha)) {
  if (!state.autoRepeat && callbacks.setDisplayMode)
   callbacks.setDisplayMode(DisplayMode::Alpha);
  return {true, false};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorDisplayMask)) {
  if (!state.autoRepeat && callbacks.setDisplayMode)
   callbacks.setDisplayMode(DisplayMode::Mask);
  return {true, false};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorDisplayWireframe)) {
  if (!state.autoRepeat && callbacks.setDisplayMode)
   callbacks.setDisplayMode(DisplayMode::Wireframe);
  return {true, false};
 }

 if (matches(ArtifactCore::ShortcutId::LayerEditorFitToViewport)) {
  recordHistory();
  renderer.fitToViewport();
  *state.zoomLevel = {renderer.getZoom()};
  return {true, true};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorResetView)) {
  recordHistory();
  renderer.resetView();
  *state.zoomLevel = {renderer.getZoom()};
  return {true, true};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorZoom100)) {
  recordHistory();
  *state.zoomLevel = {1.0f};
  renderer.zoomAroundViewportPoint(
      {state.viewportCenter.x, state.viewportCenter.y},
      state.zoomLevel->value);
  return {true, true};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorZoomIn)) {
  recordHistory();
  *state.zoomLevel = {ArtifactCore::artifactClamp(
      state.zoomLevel->value * 1.1f, 0.05f, 32.0f)};
  renderer.zoomAroundViewportPoint(
      {state.viewportCenter.x, state.viewportCenter.y},
      state.zoomLevel->value);
  return {true, true};
 }
 if (matches(ArtifactCore::ShortcutId::LayerEditorZoomOut)) {
  recordHistory();
  *state.zoomLevel = {ArtifactCore::artifactClamp(
      state.zoomLevel->value / 1.1f, 0.05f, 32.0f)};
  renderer.zoomAroundViewportPoint(
      {state.viewportCenter.x, state.viewportCenter.y},
      state.zoomLevel->value);
  return {true, true};
 }

 // Arrow pan. Each press is a discrete 24px step, so it gets its own history
 // entry rather than coalescing into a drag.
 const bool panLeft = matches(ArtifactCore::ShortcutId::LayerEditorPanLeft);
 const bool panRight = matches(ArtifactCore::ShortcutId::LayerEditorPanRight);
 const bool panUp = matches(ArtifactCore::ShortcutId::LayerEditorPanUp);
 const bool panDown = matches(ArtifactCore::ShortcutId::LayerEditorPanDown);
 if (panLeft || panRight || panUp || panDown) {
  recordHistory();
  if (panLeft) renderer.panBy(24.0f, 0.0f);
  else if (panRight) renderer.panBy(-24.0f, 0.0f);
  else if (panUp) renderer.panBy(0.0f, 24.0f);
  else renderer.panBy(0.0f, -24.0f);
  return {true, true};
 }

 return {};
}

}