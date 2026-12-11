module;
#include <utility>
#include <string>
#include <cstdint>
#include <functional>

#include <wobjectdefs.h>
#include <QObject>
#include <QCursor>
#include <QImage>
#include <QMouseEvent>
#include <QPointF>
#include <QMatrix4x4>
#include <QQuaternion>
#include <QVector3D>
#include <QVector>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QJsonObject>

namespace Artifact {
class ArtifactPointTrackerGizmo;
struct PieMenuModel;
}

namespace ArtifactCore {
enum class ViewOrientationHotspot;
}

export module Artifact.Widgets.CompositionRenderController;

import Color.Float;
import Memory.SharedPtr;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layer.Image;
import Artifact.Render.IRenderer;
import Artifact.Render.Context;
import Artifact.Grid.System;
import Artifact.LOD.Manager;
import Frame.Debug;
import Artifact.Service.Project;
import Artifact.Render.Queue.Service;
import Artifact.Preview.Pipeline;
import Artifact.Layers.Model3D;
import Artifact.Widgets.Gizmo3D;
import Math.Vec;
import Geometry.CameraGuide;
import Utils.Id;
import Artifact.Widgets.TransformGizmo;

namespace Artifact {

export enum class CompositionBackgroundMode;

namespace CompositionFrameDebugPreview {
QString previewPixelStats(const QImage& source);
void addSnapshotPreview(ArtifactCore::FrameDebugSnapshot& snapshot,
                        const QString& key, const QString& label,
                        const QString& note, const QImage& beforeImage,
                        const QImage& afterImage, const QImage& alphaImage);
}

QImage makeMayaGradientSprite(const ArtifactCore::FloatColor& baseColor);
void drawViewportCheckerboardBackground(ArtifactIRenderer* renderer, float vw,
                                        float vh, float tileSize);
void drawCompositionBackgroundDirect(
    ArtifactIRenderer* renderer, float cw, float ch,
    const ArtifactCore::FloatColor& bgColor, CompositionBackgroundMode mode,
    float checkerboardTileSize, const QImage& mayaGradientSprite,
    const QMatrix4x4* viewportView = nullptr,
    const QMatrix4x4* viewportProjection = nullptr);
void drawViewportMayaGradientBackground(
    ArtifactIRenderer* renderer, float vw, float vh,
    const ArtifactCore::FloatColor& bgColor, const QImage& mayaGradientSprite);

Ray pickingLegacyRayFromWorldRay(const WorldRay& ray) noexcept;
bool intersectModelLayerPickingRay(
    const Artifact3DLayer& layer, const WorldRay& ray,
    ArtifactCore::Units::WorldLength& distance);

} // namespace Artifact

export namespace Artifact {

enum class CompositionViewportPresentationLayout {
  Single,
  Quad
};
 using namespace ArtifactCore;

 enum class CompositionCompareMode {
  Off,
  A,
  B,
  Diff
 };

 enum class CompositionLayerRenderFilter {
  All,
  SelectedOnly
 };

 // P1-4: viewport-wide shading mode for 3D mesh layer draws. Viewport-only
 // override: the layer's serialized ModelRenderMode and the Render Queue
 // output are never modified. BoundingBox draws existing 3D bounds and
 // visible 2D collider outlines; meshes remain shaded.
 enum class CompositionViewportShadingMode {
  Shaded,
  Wireframe,
  WireframeOnShaded,
  BoundingBox,
  RayTraced,
 };

 // P1-14: display-only aspect mask drawn over the canvas. Never changes
 // composition size, serialized data or Render Queue output.
 enum class CompositionViewportAspectMask : uint8_t {
  Off,
  Square,
  FourByThree,
  SixteenByNine,
  Cinemascope, // 2.39:1
 };

 // P1-7: viewport-only visibility mode for shape-layer contour lines
 // (the polygon/path outline drawn with the selection overlay).
 // SelectedLayers preserves the existing behavior (contour only for
 // selected shape layers); Always draws contours for every visible
 // shape layer; Never suppresses contour lines while keeping the
 // selection bounds rect. Display-only; never persisted to composition
 // data or the Render Queue.
 enum class CompositionShapeContourVisibilityMode {
  SelectedLayers,
  Always,
  Never,
 };

 // Refining status: after a viewport interaction ends, the bounded
 // tile refinement continues in the background while the preview
 // returns to full quality. Idle = nothing pending; Refining = tiles
 // are still being consumed; Completed = refinement finished and the
 // duration flash is still being shown. Viewport-only display state;
 // never persisted to composition data or the Render Queue.
 enum class CompositionRefiningState {
  Idle,
  Refining,
  Completed,
 };

 // Pure value tracker behind CompositionRefiningState. The controller
 // feeds it tile counts and elapsed times; it owns the state machine
 // so the transitions are unit-testable without a renderer. Elapsed
 // times are milliseconds since the matching begin() call, supplied
 // by the caller (the controller's QElapsedTimer).
 class CompositionRefiningTracker {
 public:
  static constexpr int kFlashDurationMs = 2000;

  void begin();
  void cancel();
  void accumulate(int scheduledTiles, int deferredTiles);
  void complete(qint64 elapsedMs);
  void expireIfNeeded(qint64 elapsedMs);

  CompositionRefiningState state() const;
  int progressPercent() const;
  qint64 durationMs(qint64 elapsedMs) const;

 private:
  CompositionRefiningState state_ = CompositionRefiningState::Idle;
  int tilesDone_ = 0;
  int tilesTotal_ = 0;
  int percent_ = 0;
  qint64 durationMs_ = 0;
  qint64 completedAtMs_ = 0;
 };

 // P0-4: per-viewport visibility mask for layer categories. Independent
 // from CompositionLayerRenderFilter (which is render-queue-scoped) so
 // changing the mask never affects queued output. Categories are encoded
 // as bit flags so multiple categories can be hidden at once.
 enum class CompositionViewportLayerCategory : uint32_t {
  None        = 0u,
  Solid2D     = 1u << 0,
  Text        = 1u << 1,
  Image       = 1u << 2,
  Shape       = 1u << 3,
  Adjustment  = 1u << 4,
  Null        = 1u << 5,
  Mask        = 1u << 6,
  Audio       = 1u << 7,
  Particle    = 1u << 8,
  Clone       = 1u << 9,
  Light3D     = 1u << 10,
  Camera3D    = 1u << 11,
  Model3D     = 1u << 12,
  All         = 0xFFFFFFFFu,
 };
 using CompositionViewportLayerCategoryMask = uint32_t;
 constexpr CompositionViewportLayerCategory operator|(
     CompositionViewportLayerCategory a,
     CompositionViewportLayerCategory b) noexcept {
   return static_cast<CompositionViewportLayerCategory>(
       static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
 }
 constexpr CompositionViewportLayerCategory operator&(
     CompositionViewportLayerCategory a,
     CompositionViewportLayerCategory b) noexcept {
   return static_cast<CompositionViewportLayerCategory>(
       static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
 }
 constexpr CompositionViewportLayerCategory operator~(
     CompositionViewportLayerCategory a) noexcept {
   return static_cast<CompositionViewportLayerCategory>(
       ~static_cast<uint32_t>(a));
 }
 inline CompositionViewportLayerCategory &operator|=(
     CompositionViewportLayerCategory &a,
     CompositionViewportLayerCategory b) noexcept {
   a = a | b;
   return a;
 }
 inline CompositionViewportLayerCategory &operator&=(
     CompositionViewportLayerCategory &a,
     CompositionViewportLayerCategory b) noexcept {
   a = a & b;
   return a;
 }
 constexpr bool hasViewportLayerCategory(
     CompositionViewportLayerCategoryMask mask,
     CompositionViewportLayerCategory category) noexcept {
   return (mask & static_cast<uint32_t>(category)) != 0u;
 }

 enum class CompositionBackgroundMode {
  Solid,
  Checkerboard,
  MayaGradient,
  Skybox
 };

 enum class ViewportChannelDisplayMode {
 Color,
 Alpha,
  ColorAlpha,
 Red,
 Green,
  Blue,
  Depth,
  Emission,
  ObjectId,
  MaterialId,
  Albedo,
  AlbedoR,
  AlbedoG,
  AlbedoB,
  Normal,
  NormalX,
  NormalY,
  NormalZ,
  Velocity,
  VelocityX,
  VelocityY,
  Position,
  PositionX,
  PositionY,
  PositionZ,
  UV,
  U,
  V,
 // P1-6: Autograph-style channel display variants. Unpremultiplied
 // divides RGB by alpha before display; Luminance applies Rec 709
 // coefficients to produce a grayscale preview; Matte shows the alpha
 // channel as a red overlay on top of a dark RGB.
  Unpremultiplied,
  Luminance,
  Matte
 };

 enum class LineDebugKind : uint8_t {
  Grid = 0,
  Axis,
  Bounds,
  MaskPath,
  MaskHandle,
  SelectionRect,
  MotionPath,
  DebugProbe,
  RigBone,
  RigControl,
  RigSkin,
  Unknown
 };

 struct WorkCursorState {
  ArtifactCore::Coordinates::CompositionPoint2 canvasPosition{};
  ArtifactCore::Coordinates::WorldPoint3 worldPosition{};
  ArtifactCore::Units::EulerDegrees3 rotation{};
  bool spatial = false;
 };

 using CompositionBounds2 = ArtifactCore::Coordinates::CompositionBounds2;
 using SourcePixelBounds2 = ArtifactCore::Coordinates::SourcePixelBounds2;

 using ScreenPhysicalBounds2 =
     ArtifactCore::Coordinates::ScreenPhysicalBounds2;

 [[nodiscard]] inline QRectF toQRectF(ScreenPhysicalBounds2 bounds) {
  return QRectF(QPointF(bounds.minimum.x, bounds.minimum.y),
                QPointF(bounds.maximum.x, bounds.maximum.y));
 }

 [[nodiscard]] inline ScreenPhysicalBounds2 toScreenPhysicalBounds2(
     const QRectF& rect) {
  return {{rect.left(), rect.top()}, {rect.right(), rect.bottom()}};
 }

 [[nodiscard]] inline QRectF toQRectF(SourcePixelBounds2 bounds) {
  return QRectF(QPointF(bounds.minimum.x, bounds.minimum.y),
                QPointF(bounds.maximum.x, bounds.maximum.y));
 }

 [[nodiscard]] inline SourcePixelBounds2 toSourcePixelBounds2(
     const QRectF& rect) {
  return {{rect.left(), rect.top()}, {rect.right(), rect.bottom()}};
 }

 class CompositionRenderControllerImpl;

 class CompositionRenderController : public QObject
 {
 W_OBJECT(CompositionRenderController)
  private:
   friend class CompositionRenderControllerImpl;
   using Impl = CompositionRenderControllerImpl;
   Impl* impl_;
   ArtifactCore::SharedPtr<ArtifactImageLayer> selectedCropLayer() const;
  public:
  enum class ViewportRulerUnit { Pixels, Percent };
  enum class ViewportOriginMode { TopLeft, Center, BottomLeft };
  explicit CompositionRenderController(QObject* parent = nullptr);
  ~CompositionRenderController();

  void initialize(QWidget* hostWidget);
  void destroy();
  bool isInitialized() const;

  void start();
  void stop();
  bool isRunning() const;

  void recreateSwapChain(QWidget* hostWidget);
void setViewportSize(ArtifactCore::Coordinates::ScreenLogicalExtent2 size);
void setPresentationLayout(CompositionViewportPresentationLayout layout);
CompositionViewportPresentationLayout presentationLayout() const;
void setPreviewQualityPreset(PreviewQualityPreset preset);
void panBy(ArtifactCore::Coordinates::ScreenLogicalVector2 viewportDelta);
void notifyViewportInteractionActivity();
void finishViewportInteraction();
void undoView();
void redoView();
bool canUndoView() const;
bool canRedoView() const;
ArtifactCore::Coordinates::ScreenPhysicalVector2 viewportPan() const;
float viewportZoom() const;

  void setComposition(ArtifactCompositionPtr composition);
  ArtifactCompositionPtr composition() const;
  // Opt-in diagnostics for the standalone layer-surface-cache acceptance test.
  // Disabled by default; snapshots are cold-path copies for test reporting.
  void setLayerSurfaceCacheDiagnosticsEnabled(bool enabled);
  QJsonObject layerSurfaceCacheDiagnostics() const;
void setSelectedLayerId(const LayerID& id);
LayerID selectedLayerId() const;
void clearMotionPathSelection();
void setLayerRenderFilter(CompositionLayerRenderFilter filter);
CompositionLayerRenderFilter layerRenderFilter() const;
// P0-4: per-viewport layer-category visibility mask. Independent from
// setLayerRenderFilter (render-queue-scoped) so the mask never affects
// queued output. Default is All (no filtering).
void setViewportLayerCategoryMask(CompositionViewportLayerCategoryMask mask);
CompositionViewportLayerCategoryMask viewportLayerCategoryMask() const;
void toggleViewportLayerCategory(CompositionViewportLayerCategory category);
bool isViewportLayerCategoryVisible(
    CompositionViewportLayerCategory category) const;
void setCompareMode(CompositionCompareMode mode);
CompositionCompareMode compareMode() const;
void setReferencePinned(bool pinned);
bool isReferencePinned() const;
void setReferenceFrame(int frame);
int referenceFrame() const;
void setClearColor(const FloatColor& color);
FloatColor clearColor() const;
void setCompositionBackgroundMode(int mode);
int compositionBackgroundMode() const;

void setShowGrid(bool show);
bool isShowGrid() const;
void setShowViewportRuler(bool show);
bool isShowViewportRuler() const;
void setViewportRulerUnit(ViewportRulerUnit unit);
ViewportRulerUnit viewportRulerUnit() const;
void setViewportOriginMode(ViewportOriginMode mode);
ViewportOriginMode viewportOriginMode() const;
void setShowPixelGrid(bool show);
bool isShowPixelGrid() const;
void setShowOutsideComposition(bool show);
bool isShowOutsideComposition() const;
void setLineDebugKindVisible(LineDebugKind kind, bool visible);
bool isLineDebugKindVisible(LineDebugKind kind) const;
void setShowCheckerboard(bool show);
bool isShowCheckerboard() const;
void setCheckerboardSize(float size);
float checkerboardSize() const;
void setGridSettings(const Artifact::Grid::GridSettings& settings);
Artifact::Grid::GridSettings gridSettings() const;
void setGridIntervalPercentMode(bool enabled);
bool isGridIntervalPercentMode() const;
void setGridMajorIntervalPercent(float percent);
float gridMajorIntervalPercent() const;
void setGridAutoStepEnabled(bool enabled);
bool isGridAutoStepEnabled() const;
void setGridAutoStepTargetViewportInterval(float pixels);
float gridAutoStepTargetViewportInterval() const;
void setGridPolarMode(bool enabled);
bool isGridPolarMode() const;
void setGridIsometricMode(bool enabled);
bool isGridIsometricMode() const;
ArtifactCore::Coordinates::CompositionPoint2 snapCanvasToGrid(
    ArtifactCore::Coordinates::CompositionPoint2 canvasPosition) const;
void setShowGuides(bool show);
bool isShowGuides() const;
// Project-level guides (ArtifactProject::guideSet). The viewport is the only
// place they can be authored, so these go through the project and mark it
// dirty; drawing reads the same set every frame. The position is a Qt logical
// viewport point, the same space every other pointer API here accepts.
bool addProjectGuideAtViewportPos(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos,
    GuideOrientation orientation);
bool removeProjectGuideAtViewportPos(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos,
    GuideOrientation orientation);
void clearProjectGuides();
// Drag an existing project guide. Mirrors begin/update/end of the box-zoom and
// IRR gestures so the press/move/release path stays the same shape.
bool beginProjectGuideDrag(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void updateProjectGuideDrag(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
bool endProjectGuideDrag();
void cancelProjectGuideDrag();
bool isProjectGuideDragActive() const;
void setSnapToGuides(bool snap);
bool isSnapToGuides() const;
void setShowSafeMargins(bool show);
bool isShowSafeMargins() const;
void setGpuBlendEnabled(bool enabled);
bool isGpuBlendEnabled() const;
void setShowMotionPathOverlay(bool show);
bool isShowMotionPathOverlay() const;
void setShowEffectHitboxOverlay(bool show);
bool isShowEffectHitboxOverlay() const;
void setShowDensityHeatmapOverlay(bool show);
bool isShowDensityHeatmapOverlay() const;
void setReferenceOverlayImage(const QImage& image);
void clearReferenceOverlayImage();
bool hasReferenceOverlayImage() const;
void setShowReferenceOverlay(bool show);
bool isShowReferenceOverlay() const;
void setShowColorSamplerOverlay(bool show);
bool isShowColorSamplerOverlay() const;
void setShowAutoColorPaletteOverlay(bool show);
bool isShowAutoColorPaletteOverlay() const;
void setViewportChannelDisplayMode(ViewportChannelDisplayMode mode);
ViewportChannelDisplayMode viewportChannelDisplayMode() const;

// P1-5: display-only viewport exposure. Affects presentation only; the
// composited surface used by the color sampler, Color Science scopes and the
// Render Queue is never modified. Defaults are an exact identity.
void setViewportExposureEnabled(bool enabled);
bool isViewportExposureEnabled() const;
void setViewportExposureGain(float gainStops);
float viewportExposureGain() const;
void setViewportExposureGamma(float gamma);
float viewportExposureGamma() const;
void setViewportExposureSaturation(float saturation);
float viewportExposureSaturation() const;
void setViewportClippingWarningsEnabled(bool enabled);
bool isViewportClippingWarningsEnabled() const;
void setViewportClippingUnderThreshold(float threshold);
float viewportClippingUnderThreshold() const;
void setViewportClippingOverThreshold(float threshold);
float viewportClippingOverThreshold() const;
bool setSelectedLayerMotionPathKeyframeAtCurrentFrame();
bool removeSelectedLayerMotionPathKeyframeAtCurrentFrame();
bool setSelectedLayerMotionPathInterpolationAtCurrentFrame(int interpolationType);
void setShowAnchorCenterOverlay(bool show);
bool isShowAnchorCenterOverlay() const;
void setShowOriginOverlay(bool show);
bool isShowOriginOverlay() const;
void setShowCameraFrustumOverlay(bool show);
bool isShowCameraFrustumOverlay() const;
void setShowGizmoOverlay(bool show);
bool isShowGizmoOverlay() const;
void setShowXRayOverlay(bool show);
bool isShowXRayOverlay() const;
// P1-4: attenuation applied to non-selected layers while X-Ray is enabled.
// 0.0-1.0; the default keeps the previous hardcoded 0.35 behavior.
void setXRayOverlayOpacity(float opacity);
float xRayOverlayOpacity() const;
// P1-2: Ghosted context display. Independent from X-Ray: while enabled,
// layers other than the selected layer are composited with an additional
// opacity multiplier in the viewport only. When both X-Ray and Ghosted
// are on, the multipliers compose. Viewport-only; Render Queue output
// and saved layer opacity are never modified.
void setShowGhostedContext(bool show);
bool isShowGhostedContext() const;
// P1-2: attenuation applied to non-selected layers while Ghosted context
// is enabled. 0.0-1.0; default matches the X-Ray attenuation (0.35).
void setGhostedContextOpacity(float opacity);
float ghostedContextOpacity() const;
// P1-7: shape contour visibility mode. Viewport-only override; not
// persisted (follows the aspect-mask precedent).
void setShapeContourVisibilityMode(CompositionShapeContourVisibilityMode mode);
CompositionShapeContourVisibilityMode shapeContourVisibilityMode() const;
// Refining status display state. `refiningProgressPercent` returns the
// consumed-tile percentage while Refining (-1 while the total is not
// yet known), 100 while Completed, and 0 while Idle.
// `refiningDurationMs` returns the elapsed refinement time while
// Refining and the total duration while Completed.
CompositionRefiningState refiningState() const;
int refiningProgressPercent() const;
qint64 refiningDurationMs() const;
void expireRefiningFlashIfNeeded();
// P1-4: viewport-wide shading mode for 3D mesh layers. Viewport-only
// override; the layer's serialized render mode and the Render Queue output
// are never modified.
void setViewportShadingMode(CompositionViewportShadingMode mode);
CompositionViewportShadingMode viewportShadingMode() const;
// P1-4: viewport-only backface culling toggle. Does not touch layer data,
// serialization or Render Queue output.
void setViewportBackfaceCulling(bool enabled);
bool isViewportBackfaceCulling() const;
// P1-14: viewport-only aspect mask. Display-only; no composition data change.
void setViewportAspectMask(CompositionViewportAspectMask mask);
CompositionViewportAspectMask viewportAspectMask() const;
void setShowIsolationOverlay(bool show);
bool isShowIsolationOverlay() const;
int isolatedLayerCount() const;
void setShowOnionSkin(bool show);
bool isShowOnionSkin() const;
void setShowRigOverlay(bool show);
bool isShowRigOverlay() const;
void setShowAudioWaveformOverlay(bool show);
bool isShowAudioWaveformOverlay() const;
void setShowAudioSpectrumOverlay(bool show);
bool isShowAudioSpectrumOverlay() const;

// Accessibility viewport magnifier (loupe) toggles.
void setMagnifierEnabled(bool enable);
bool isMagnifierEnabled() const;
void setMagnifierScale(int scale);
int magnifierScale() const;
void setMagnifierFollowCursor(bool follow);
bool isMagnifierFollowCursor() const;
// Adjust the magnifier scale from a mouse wheel over the loupe. Returns true
// only when the position is inside the loupe and the wheel was consumed.
bool adjustMagnifierScaleAt(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPosLogical,
    float delta);
void setOnionSkinFrameCount(int count);
int onionSkinFrameCount() const;
void setOnionSkinOpacity(int percent);
int onionSkinOpacity() const;

   // Render Queue support: when active, composition changed signals do not invalidate caches
   void setRenderQueueActive(bool active);
   bool isRenderQueueActive() const;

// Ghost previews are composited in the controller render pass, not by a QWidget overlay.
void setDropGhostPreview(ScreenPhysicalBounds2 viewportBounds,
                         const QString& title,
                         const QString& hint,
                         const QString& label);
void clearDropGhostPreview();

// Lightweight info HUD used for selection / operation feedback.
void setInfoOverlayText(const QString& title, const QString& detail = QString());
void clearInfoOverlayText();
void showCommandPaletteOverlay(const QString& query, const QStringList& items);
void showContextMenuOverlay(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos,
    const QStringList& items, const QString& title = QString(),
    const QString& subtitle = QString(),
    const QVector<bool>& enabledStates = QVector<bool>());
void showPieMenuOverlay(
    const PieMenuModel& model,
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
bool placeWorkCursorAtViewportPos(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void setWorkCursorCanvasPosition(
    ArtifactCore::Coordinates::CompositionPoint2 canvasPos);
ArtifactCore::Coordinates::CompositionPoint2 workCursorCanvasPosition() const;
void setWorkCursorWorldPosition(
    ArtifactCore::Coordinates::WorldPoint3 position);
WorkCursorState workCursorState() const;
bool moveWorkCursorToSelection();
void moveWorkCursorToWorldOrigin();
void setWorkCursorLabel(const QString& label);
QString workCursorLabel() const;
void setWorkCursorVisible(bool visible);
bool isWorkCursorVisible() const;
void clearWorkCursor();
void hideViewportOverlay();
bool isViewportOverlayVisible() const;
bool isContextMenuOverlayVisible() const;
int viewportOverlayItemAt(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos) const;
QString confirmPieMenuOverlaySelection();
void updatePieMenuOverlayMousePos(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void updateContextMenuOverlayMousePos(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void cancelPieMenuOverlay();
bool isPieMenuOverlayVisible() const;

// LOD (Level of Detail)
LODManager* lodManager() const;
void setLODEnabled(bool enabled);
bool isLODEnabled() const;

// ROI Debug
void setDebugMode(bool enabled);
bool isDebugMode() const;

void resetView();
// Pointer positions accepted by navigation APIs are Qt logical viewport px.
void zoomInAt(ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void zoomOutAt(ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void zoomAtFactor(ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos,
                  ArtifactCore::Units::ScaleFactor factor);
void zoomFit();
void zoomFitSelection();
void zoomFitVisible();
void zoomFitWorkArea();
void zoomFill();
  void zoom100();

// Houdini-style box zoom. Begins a rubber-band marquee on the next
// mouse press; release inside the rectangle zooms in, outside zooms out.
bool beginBoxZoomInteraction(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void updateBoxZoomInteraction(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
bool endBoxZoomInteraction();
void cancelBoxZoomInteraction();
bool isBoxZoomInteractionActive() const;

// Houdini Space+Z / Maya cursor-tumble-pivot semantics. Stores the
// cursor-under point as a temporary tumble pivot and feeds it into the
// viewport orientation view matrix without touching the camera layer's
// stored target. No-op while the viewport is in Front orthographic mode.
bool setTumblePivotAtViewportPos(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void clearTumblePivot();
bool isTumblePivotOverrideEnabled() const;
ArtifactCore::Coordinates::CompositionPoint2 tumblePivotCanvasPos() const;

// C4D Interactive Render Region / Nuke Pre-render Region analogue.
// P0-3a scope is viewport-only: the rectangle is owned by the controller
// and exposed via overlay + HUD. Wiring the rect into RenderContext::roi
// requires a separate RenderContext integration pass (P0-3b) because the
// current CompositionRenderController render loop does not consume the
// RenderContext structure directly.
void setInteractiveRenderRegion(CompositionBounds2 canvasBounds);
void clearInteractiveRenderRegion();
bool isInteractiveRenderRegionActive() const;
CompositionBounds2 interactiveRenderRegion() const;
// Resolution slider value in the range [0.25, 1.0]. Affects the HUD
// readout only in this milestone; future P0-3b will consume it.
void setInteractiveRenderRegionResolutionScale(float scale);
float interactiveRenderRegionResolutionScale() const;
// 2D handle hit-testing + drag. Returns:
//   0 = no handle (background click),
//   1 = move (drag the whole rect),
//   2..9 = corner/edge handles (NW, N, NE, E, SE, S, SW, W).
int interactiveRenderRegionHandleAt(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos) const;
bool beginInteractiveRenderRegionDrag(
    int handle, ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
void updateInteractiveRenderRegionDrag(
    ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
bool endInteractiveRenderRegionDrag();
void cancelInteractiveRenderRegionDrag();
bool isInteractiveRenderRegionDragActive() const;
  void focusSelectedLayer();
  bool createFullLayerMaskForLayer(const ArtifactAbstractLayerPtr& layer);
  bool cyclePresetLayerMaskForLayer(const ArtifactAbstractLayerPtr& layer, bool reverse = false);
  void setGizmoMode(TransformGizmo::Mode mode);
  TransformGizmo::Mode gizmoMode() const;
  void setGizmoScale(float scale);
  float gizmoScale() const;

  LayerID layerAtViewportPos(
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos) const;
  // Click-to-focus: exact ray-triangle hit distance projected onto the
  // active camera forward axis. Returns true when a focus distance was set.
  bool focusActiveCameraAtViewportPos(
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  bool resetProjectedFrameHandleAt(
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  bool resetSelected3DAnchorToCenter();
  // Applies a world-space anchor offset from the 3D gizmo's AnchorPoint mode to
  // the selected layer's transform3D anchor, compensating the position so the
  // artwork stays put.  Works for any layer type, including 2D projected-frame
  // layers whose press path never reaches the legacy 2D gizmo.
  bool applyProjectedFrameAnchorDelta(
      ArtifactCore::Coordinates::WorldVector3 worldAnchorDelta);
  // Pushes the single Undo entry for a finished anchor drag.  Called from the
  // release path; safe to call when no anchor drag is pending.
  bool commitProjectedFrameAnchorDrag();
  bool resetSelected3DTransform();
  // 0: location, 1: rotation, 2: scale (Blender Alt+G/R/S semantics).
  bool resetSelectedTransformComponent(int component);
  bool setSelected3DTransform(
      ArtifactCore::Coordinates::LayerLocalPoint3 position,
      ArtifactCore::Units::EulerDegrees3 rotation,
      ArtifactCore::Units::Scale3 scale);
   bool resetSelected2DAnchorToCenter();
   // Quick-set the 2D anchor to one of the nine local-bounds presets:
   // 0..2 top, 3..5 middle, 6..8 bottom (left/center/right).
   bool setSelected2DAnchorPreset(int preset);
   // One-shot arrangement ops on the gizmo selection (AE Fit To Comp /
   // Align / Distribute). Return true when at least one layer changed.
   bool fitSelectedToComp(ArrangeFitMode mode);
   bool alignSelectedLayers(ArrangeAlignMode mode);
   bool distributeSelectedLayers(ArrangeDistributeAxis axis);
   // Image-layer source crop (V1). Rect is in source pixels. Enabling is
   // implicit on first set; reset keeps the rect and only disables.
   bool selectedSupportsCrop() const;
   bool setSelectedCropRect(SourcePixelBounds2 sourceRect);
   bool setSelectedCropRect(const QRectF& sourceRect);
   bool resetSelectedCrop();
   bool setSelectedCropEnabled(bool enabled);
   // Content edit mode drives the ContentGizmo (crop/size/gradient handles).
   void setContentEditMode(bool enabled);
   bool contentEditMode() const;
  ArtifactIRenderer* renderer() const;
  // Read-only access to the render context. The context is owned by the
  // controller and reflects its current render mode / pan / zoom / canvas
  // size; external callers must not call setMode() / setROI() on it.
  const Artifact::RenderContext& renderContext() const;
  QImage captureCurrentFrameImage() const;
  // Reads only the controller's completed GPU composition output. Unlike the
  // screenshot API above, it never falls back to capturing the desktop.
  QImage readbackPresentedFrameImage() const;
  // Explicit hidden/offline capture boundary. Renders the current frame and
  // completes a synchronous GPU readback before another viewport render can
  // reuse the source surface.
  QImage renderAndReadbackCurrentFrameImage(quint64* frameSerial) const;
  // Reads the display-only channel surface when channel inspection is active.
  // This remains separate from the unmodified beauty-composite readback above.
  QImage readbackViewportChannelDisplayImage() const;
  // Queues a bounded renderer readback. Returns false when the fixed readback
  // ring is busy; completion runs off the UI thread and carries the rendered
  // frame serial so consumers can reject stale results.
  bool requestCurrentFrameImageAsync(
      std::function<void(QImage, quint64)> completion,
      bool renderBeforeReadback = false) const;
  quint64 currentFrameSerial() const;
  // Native thread id that last entered the production Composition frame body.
  // Intended for renderer ownership diagnostics and integration contracts.
  quintptr lastFrameExecutionThreadId() const noexcept;
  // Metadata-only sampling avoids GPU readback during playback.
  ArtifactCore::FrameDebugSnapshot frameDebugSnapshot(bool includePreviews = true) const;
  ArtifactCore::FrameDebugSnapshot frameDebugCounters() const;
  double lastFrameTimeMs() const;
  double averageFrameTimeMs() const;

void handleMousePress(QMouseEvent* event);
void handleMouseMove(ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  void handleMouseRelease();
  bool isPhysicsDragActive() const;
  bool beginModalGizmoInteraction(TransformGizmo::Mode mode,
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  // Returns 0 (width) or 1 (height) when a visible frame-size badge begins
  // a Scale modal interaction; otherwise returns -1.
  int beginFrameSizeBadgeInput(
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  // In-viewport text editing session (quick edit mode for text layers).
  bool startTextEditSession(const ArtifactAbstractLayerPtr& layer);
  // Ends the session. Discards live edits when discardChanges is true,
  // otherwise commits them through the normal undo pipeline.
  void finishTextEditSession(bool discardChanges);
  bool isTextEditSessionActive() const;
  ArtifactAbstractLayerPtr textEditSessionLayer() const;
  QString textEditSessionText() const;
  // Called by the caret overlay after every input event. Applies the text
  // live to the session layer and stores caret/selection/preedit state for
  // overlay drawing.
  void textSessionSyncFromEditor(const QString& text, int cursorPos,
                                 int selectionAnchor, const QString& preedit);
  void textSessionToggleCaretBlink();
  // UTF-16 string position for a viewport click, or -1 when the click falls
  // outside the shaped glyph layout.
  int textSessionCaretPositionAt(
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos) const;
  bool constrainModalGizmoInteraction(
      int axis, ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  bool setModalGizmoNumericInput(ArtifactCore::Units::WorldLength value,
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  bool setModalGizmoNumericInput(ArtifactCore::Units::Degrees value,
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  bool setModalGizmoNumericInput(ArtifactCore::Units::ScaleFactor factor,
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  bool setModalGizmoFrameDimension(
      int dimension, ArtifactCore::Units::Pixels pixels,
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
  void clearModalGizmoNumericInput();
  bool commitModalGizmoInteraction();
  bool isModalGizmoInteractionActive() const;
  // True while the user is actively interacting with the viewport (dragging a
  // layer, gizmo, rubber band, drop ghost, ...). Detached Task execution waits
  // for this to clear before mutating the project.
  bool isInteractionBusy() const;
  bool cancelGizmoInteraction();
  void setPointerPressure(float pressure);
  void setPointerTilt(float tiltX, float tiltY);
  bool hasPendingMaskEdit() const;
  bool isMaskProportionalEditingEnabled() const;
  void setMaskProportionalEditingEnabled(bool enabled);
  float maskProportionalEditRadius() const;
  void setMaskProportionalEditRadius(float radius);
  void cancelMaskInteraction();
  // Pen-tool custom shape path creation on shape layers.
  bool hasPendingShapePathCreation() const;
  bool finalizePendingShapePathCreation();
  void cancelPendingShapePathCreation();
  bool removeLastPendingMaskVertex();
  bool removeLastPendingShapePathVertex();
  // Main-VP custom shape path vertex editing.
  bool beginShapePathVertexDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateShapePathVertexDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateShapePathHover(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void endShapePathVertexDrag();
  bool isEditingShapePathVertices() const;
  // F2: Rect/Square cornerRadius and Star innerRadius parameter handles.
  bool beginShapeParamDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateShapeParamDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void endShapeParamDrag();
  bool isEditingShapeParam() const;
  // Joint anchor handles (owner/target offsets on the selected layer).
  bool beginJointAnchorDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateJointAnchorDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateJointAnchorHover(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void endJointAnchorDrag();
  bool isEditingJointAnchor() const;
  // Explicit Box/Circle collider edit modal state. Auto and Polygon remain
  // read-only; the entry point is the existing viewport context menu.
  bool setColliderEditMode(bool enabled);
  bool isColliderEditMode() const;
  bool canEditCollider() const;
  bool beginColliderEditDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateColliderEditDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateColliderEditHover(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void endColliderEditDrag();
  bool isEditingCollider() const;
  // F2: custom polygon vertex drag/insert.
  bool beginShapePolygonDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateShapePolygonDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void endShapePolygonDrag();
  bool isEditingShapePolygon() const;
  // F4: vertex selection grammar (Shift toggle, Ctrl add, plain replace;
  // miss-click on the shape body clears; Delete removes; Escape clears).
  bool deleteSelectedShapePathVertices();
  void selectAllShapePathVertices();
  bool clearShapePathSelection();
  int selectedShapePathVertexCount() const;
  // F6: hovered-vertex open/closed and smooth/corner toggles for the main-VP
  // right-click menu. No-ops while a pending path is being created.
  bool hasHoveredShapePathVertex() const;
  bool hoveredShapePathVertexSmooth() const;
  bool isSelectedShapePathClosed() const;
  bool toggleHoveredShapePathClosed();
  bool toggleHoveredShapePathSmooth();
  // F5: operator HUD/trim handles (first TrimPaths + first single-value op).
  bool beginShapeOperatorDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void updateShapeOperatorDrag(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos);
  void endShapeOperatorDrag();
  bool isEditingShapeOperator() const;
  bool cancelTextToolInteraction();
  bool deleteSelectedPuppetPin();
  bool resetSelectedPuppetPinRotation();
  bool adjustSelectedPuppetPinWeightAt(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos,
      float delta);
  bool adjustSelectedPuppetPinDepthAt(
      ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos,
      float delta);
  bool setSelectedPuppetPinType(int type);
bool clearRigSelection();
bool nudgeSelectedRigBoneRotation(ArtifactCore::Units::Degrees delta);
bool nudgeSelectedRigControl(const QVector2D &delta);
void adjustRigWeightBrush(float radiusDelta, float opacityDelta = 0.0f);
float rigWeightBrushRadius() const;
float rigWeightBrushOpacity() const;
void adjustRigWeightBrushFlow(float delta);
float rigWeightBrushFlow() const;
bool normalizeRigWeights();
bool smoothRigWeights();
bool mirrorRigWeights();
bool captureRigPose();
bool applyCapturedRigPose(float blendWeight = 1.0f);
bool saveRigPoseSlot(int slot);
bool applyRigPoseSlot(int slot, float blendWeight = 1.0f);
void clearRigPoseSlots();
  bool adjustRectangleToolRoundness(float delta);
  bool adjustSelectedShapeCornerRadius(float delta);
  bool resetSelectedShapeCornerRadius();
  bool deleteHoveredMaskVertex();
  bool deleteSelectedMaskVertices();
  bool deleteHoveredMask();
  bool deleteHoveredMaskForSelectedLayers();
  bool resetHoveredMaskTangent();
  bool resetHoveredMaskVertexTangents();
  bool hasHoveredMaskVertex() const;
  bool setHoveredMaskVertexType(int type);
  void selectAllMaskVertices();
  bool setHoveredMaskMode(int modeValue);
  bool hasHoveredMaskPath() const;
  bool toggleHoveredMaskEnabled();
  bool toggleHoveredMaskEnabledForSelectedLayers();
  bool toggleHoveredMaskLocked();
  bool duplicateHoveredMask();
  bool duplicateHoveredMaskForSelectedLayers();
  bool rotateSelectedMaskVertices(ArtifactCore::Coordinates::LayerLocalPoint2 center,
                                  ArtifactCore::Units::Degrees angle);
  bool scaleSelectedMaskVertices(ArtifactCore::Coordinates::LayerLocalPoint2 center,
                                 ArtifactCore::Units::Scale2 scale);
  bool moveHoveredMask(int direction);
  bool moveHoveredMaskForSelectedLayers(int direction);
  bool copyHoveredMask();
  bool pasteMask();
  bool toggleHoveredMaskInverted();
  bool toggleHoveredMaskInvertedForSelectedLayers();
  bool adjustHoveredMaskGeometry(ArtifactCore::Units::LayerLocalLength featherDelta,
                                 ArtifactCore::Units::LayerLocalLength expansionDelta);
  bool adjustHoveredMaskGeometryForSelectedLayers(
      ArtifactCore::Units::LayerLocalLength featherDelta,
      ArtifactCore::Units::LayerLocalLength expansionDelta);
  bool adjustHoveredMaskOpacity(ArtifactCore::Units::OpacityDelta opacityDelta);
  bool adjustHoveredMaskOpacityForSelectedLayers(
      ArtifactCore::Units::OpacityDelta opacityDelta);
  bool setHoveredMaskColor(const FloatColor& color);
   bool createTextLayerAtCanvas(
       ArtifactCore::Coordinates::CompositionPoint2 canvasPos,
       const QSizeF& boxSize = QSizeF());
   bool editTextAtViewport(
       ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos);
   // Stores ShaderNode graph JSON on the selected 3D layer. The renderer
   // compiles it on next draw; project save/load carries it via
   // material.graph. Returns false when no 3D layer is selected.
   bool setMaterialGraphJsonOnSelectedLayer(const std::string& json);
   bool clearMaterialGraphOnSelectedLayer();
   std::string materialGraphJsonOfSelectedLayer() const;

TransformGizmo* gizmo() const;
 Artifact3DGizmo* gizmo3D() const;
 bool isTransformGizmoHovered(
     ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos) const;
 // True while any interactable gizmo (2D transform, 3D frame, 2D text, 2D
 // content) owns an active drag.  The viewport uses this to take mouse capture
 // and to keep drag-state bookkeeping in sync for every gizmo, including the
 // text/content ones that are not reachable through gizmo()/gizmo3D().
 bool isGizmoDragActive() const;
 ArtifactPointTrackerGizmo* trackerGizmo() const;
 struct CameraFrustumVisual {
  bool valid = false;
  LayerID layerId = LayerID::Nil();
  ArtifactCore::Coordinates::WorldPoint3 cameraPosition;
  QMatrix4x4 viewMatrix;
  QMatrix4x4 projectionMatrix;
  ArtifactCore::CameraGuidePrimitive guide;
  QVector<ArtifactCore::Coordinates::WorldPoint3> nearPlaneCorners;
  QVector<ArtifactCore::Coordinates::WorldPoint3> farPlaneCorners;
  ArtifactCore::Units::ScaleFactor aspect{1.0f};
  ArtifactCore::Units::Pixels zoom{};
 };
 CameraFrustumVisual cameraFrustumVisual() const;
 struct ViewportCullingStats {
  int tested3DLayers = 0;
  int culled3DLayers = 0;
  int drawn3DLayers = 0;
 };
 // Per-frame counts of 3D layer culling decisions. A layer can contribute more
 // than one decision when a frame draws it through multiple passes. Culling is
 // skipped while ray tracing scene tracking is active, so all counts stay 0.
 ViewportCullingStats viewportCullingStats() const;
  void setShowViewportCullingStats(bool show);
  bool isShowViewportCullingStats() const;
void setViewportOrientation(ArtifactCore::ViewOrientationHotspot hotspot);
void clearViewportOrientation();
ArtifactCore::ViewOrientationHotspot viewportOrientation() const;
QQuaternion viewportOrientationQuaternion() const;
void setViewportOrientationQuaternion(const QQuaternion& orientation);
void setPreviewOrbitActive(bool active);
bool isPreviewOrbitActive() const;
// Experimental viewport Fly / Walk navigation. A viewport-only free camera:
// WASD drives movement (Q/E lifts in Fly, Walk keeps the entry elevation) and
// mouse look rotates the camera. Nothing here is written to the composition
// or to a camera layer; ending the mode restores the pan / zoom / orientation
// the viewport had on entry. Fly and Walk are the same camera with a different
// movement constraint, so switching between them keeps the current view.
enum class ViewportNavigationMode { Off, Fly, Walk };
ViewportNavigationMode viewportNavigationMode() const;
bool beginViewportNavigation(ViewportNavigationMode mode);
void endViewportNavigation();
void setViewportNavigationMoveInput(float forward, float strafe, float lift);
void addViewportNavigationLook(float yawDegrees, float pitchDegrees);
void setViewportNavigationSpeedScale(float scale);
float viewportNavigationSpeedScale() const;
void pushViewHistory();
WorldRay createPickingRay(
    ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportPos) const;
  Qt::CursorShape cursorShapeForViewportPos(
      ArtifactCore::Coordinates::ScreenLogicalPoint2 viewportPos) const;

  // Tracker operations (TrackPoint tool)
  void trackerInitialize();
  void trackerUsePointMode();
  void trackerUsePlanarMode();
  int trackerTrackPointCount() const;
  bool trackerPointPlacementArmed() const;
  void trackerTogglePointPlacement();
  void trackerRemoveLastPoint();
  void trackerReset();
  void trackerTrackForward();
  void trackerTrackBackward();
  void trackerTrackStepForward();
  void trackerTrackStepBackward();
  void trackerTrackAll();
  void trackerStop();
  bool trackerJobRunning() const;
  bool trackerCancellationRequested() const;
  bool trackerHasSession() const;
  bool trackerLastJobFailed() const;
  double trackerSolveProgress() const;
  // Combined progress: first 50% frame capture, final 50% background solve.
  double trackerOverallProgress() const;
  QString trackerModeLabel() const;
  double trackerAverageConfidence() const;
  int trackerProblemFrameCount() const;
  // Fill caller-owned fixed storage with evenly sampled confidence values.
  // Returns the number of values written and never allocates.
  int trackerConfidenceSamples(float* confidence, float* timeFraction,
                               bool* breakBefore, int capacity) const;
  double trackerFrameConfidenceAt(int64_t frame, int64_t& resultFrame,
                                  bool& isFailureFrame,
                                  bool& isLowConfidence) const;
  int trackerResultFrameCount() const;
  int trackerMethodIndex() const;
  void trackerCycleMethod();
  double trackerConfidenceThreshold() const;
  void trackerAdjustConfidenceThreshold(double delta);
  // Tracker input can be selected independently from the Composition target.
  LayerID trackerSourceLayerId() const;
  void trackerCycleSourceLayer(int direction);
  void trackerUseSelectedLayerAsSource();
  QString trackerSessionLabel() const;
  int trackerSessionCount() const;
  void trackerCycleSession(int direction);
  void trackerSelectSession(int trackerId);
  bool trackerSessionSelectionOutOfDate() const;
  void trackerRestoreCompositionSession();
  void trackerDetachSession();
  bool trackerHasResult() const;
  void trackerNextProblemFrame();
  void trackerPreviousProblemFrame();
  // Applies the MotionTracker's bounded five-frame smoothing to the current
  // result. It does not re-run the solve or manufacture keyframes.
  void trackerSmooth();
  // Deactivates velocity outliers using MotionTracker's documented default
  // threshold; use Review Problem Frames to inspect the affected frames.
  void trackerRemoveOutliers();
  // Deactivates points below MotionTracker's documented 0.5 confidence
  // threshold and marks affected frames for review.
  void trackerFilterByConfidence();
  void trackerApplyToPosition();
  void trackerApplyToAnchor();
  void trackerApplyAllPoints();
  void trackerApplyPlanarCornerPin();
  int trackerMaskIndex() const;
  int trackerMaskPathIndex() const;
  int trackerMaskPathCount() const;
  void trackerCycleMaskPath(int direction);
  // Applies the active planar track to the selected mask path by writing
  // per-frame MaskPath keyframes. Requires TrackerType::Planar.
  void trackerApplyToMask();
  void trackerDelete();
  void trackerCaptureNextFrame(std::uint64_t generation);
  void trackerPollJob(std::uint64_t generation);
  // Registers an undo entry for a tracker mutation that has already been
  // applied to the tracker, so reset / solve / smoothing stay recoverable.
  void pushTrackerUndo(const QString& previousJson, const QString& currentJson);
  void cancelMotionSketch();
  bool cancelBrushStroke();
  bool undoSelectedPaintStroke();
  bool propagateRotoBrushToCurrentFrame();
  bool cancelCloneStamp();

public /*slots*/:

  void renderOneFrame();
   void onRenderDebounceTimeout();

  // Mark render state as dirty. The fixed-rate render tick (~60fps) will
  // pick up the change and render on the next tick. Use this instead of
  // renderOneFrame() for high-frequency events (mouse move, drag, etc.)
  // to avoid the forced 16ms scheduling delay.
  void markRenderDirty();

  void videoDebugMessage(const QString& msg);

 };
}
