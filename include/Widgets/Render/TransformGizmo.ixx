module;
#include <utility>
#include <memory>
#include <vector>
#include <array>
#include <chrono>
#include <functional>
#include <QPointF>
#include <QRectF>
#include <QCursor>
#include <QTransform>
#include <QString>
export module Artifact.Widgets.TransformGizmo;


import Core.ArtifactFunction;
import Artifact.Render.IRenderer;
export import Artifact.Layer.Abstract;
import Utils.Id;
import Color.Float;

export namespace Artifact {

 enum class GuideType {
  LayerEdge,
  LayerCenter,
  CompEdge,
  CompCenter,
  Spacing,
  CustomGuide,
  SafeArea
 };

 struct SnapLine {
  bool isVertical = false;
  float position = 0.0f;
  GuideType type = GuideType::LayerEdge;
 };

 struct SnapGuideCoordinate {
  float value = 0.0f;
  GuideType type = GuideType::LayerEdge;
 };

  struct SnapLabel {
   bool isVertical = false;
   QPointF position;
   QString text;
  };

  // One-shot arrangement ops (AE Fit To Comp / Align / Distribute gaps).
  // Unlike VP drags these run to completion and push a single undo entry.
  enum class ArrangeFitMode { Fit, Fill, Stretch, Center };
  enum class ArrangeAlignMode { Left, CenterH, Right, Top, CenterV, Bottom };
  enum class ArrangeDistributeAxis { Horizontal, Vertical };

 class TransformGizmo {
 public:
  enum class Mode {
   All = 0,
   Move = 1,
   Rotate = 2,
   Scale = 3,
   // Backwards-compatible aliases used across the codebase
   Translation = Move,
   Rotation = Rotate,
   None = 4,
   Full = 5, // Dedicated universal 3D manipulator; separate from Selection/All.
   AnchorPoint = 6
  };

  enum class HandleType {
   None,
   Move,
   Scale_TL, Scale_TR, Scale_BL, Scale_BR,
   Scale_T, Scale_B, Scale_L, Scale_R,
   Scale_Center,
   Rotate,
   Anchor
  };

  TransformGizmo();
  ~TransformGizmo();
  TransformGizmo(const TransformGizmo&) = delete;
  TransformGizmo& operator=(const TransformGizmo&) = delete;
  TransformGizmo(TransformGizmo&&) = delete;
  TransformGizmo& operator=(TransformGizmo&&) = delete;

  void setMode(Mode mode);
  Mode mode() const;

  void setLayer(ArtifactAbstractLayerPtr layer);
  void setTargetLayers(std::vector<ArtifactAbstractLayerPtr> layers);
  const std::vector<ArtifactAbstractLayerPtr>& targetLayers() const;
  void setGuideSnappingEnabled(bool enabled);
  bool guideSnappingEnabled() const;
  void setSnapTargetEnabled(GuideType type, bool enabled);
  bool snapTargetEnabled(GuideType type) const;
  void setSnapPriority(GuideType type, int priority);
  int snapPriority(GuideType type) const;
  void setSnapSensitivity(float screenPixels);
  float snapSensitivity() const;
  void setSnapReleaseMultiplier(float multiplier);
  float snapReleaseMultiplier() const;
  void setGridSnapFunction(ArtifactCore::ArtifactFunction<QPointF(QPointF)> snapFunction);
  void setSnapGuideColor(GuideType type, const FloatColor& color);
  void setSnapDistanceLabelsEnabled(bool enabled);
  bool snapDistanceLabelsEnabled() const;
  void draw(ArtifactIRenderer* renderer);
  Qt::CursorShape cursorShapeForViewportPos(const QPointF& viewportPos, ArtifactIRenderer* renderer) const;
  HandleType handleAtViewportPos(const QPointF& viewportPos, ArtifactIRenderer* renderer) const;

  bool handleMousePress(const QPointF& viewportPos, ArtifactIRenderer* renderer);
  bool beginHandleDrag(HandleType handle, const QPointF& viewportPos,
                       ArtifactIRenderer* renderer);
  bool handleMouseMove(const QPointF& viewportPos, ArtifactIRenderer* renderer);
  bool setHoverHandle(HandleType handle);
  void handleMouseRelease();
  bool cancelInteraction();

  // AE-style Auto-Keyframe policy is injected by the host so the 2D gizmo keys
  // a not-yet-animated transform channel on drag exactly like the 3D gizmo
  // (enabled + scope + keying set). Null predicate keeps the legacy behavior.
  using AutoKeyPredicate =
      std::function<bool(const ArtifactAbstractLayerPtr& layer,
                         const QString& propertyPrefix)>;
  void setAutoKeyPredicate(AutoKeyPredicate predicate) {
   autoKeyPredicate_ = std::move(predicate);
  }

   // When a non-text layer is selected the 3D manipulator (Artifact3DGizmo)
   // plus the camera-projected frame own its visual handles, and this 2D gizmo
   // is not drawn at all.  It must then not claim the rotate ring or the scale
   // handles either, or it silently steals presses on an invisible target and
   // routes them through a different transform/undo path than the drawn one.
   // Move stays enabled because the Design workspace's sibling-reorder gesture
   // is driven from this gizmo's Move handle.
   void setInvisibleHandlesSuppressed(bool suppressed) {
     invisibleHandlesSuppressed_ = suppressed;
   }
   bool invisibleHandlesSuppressed() const { return invisibleHandlesSuppressed_; }

   bool isDragging() const { return isDragging_; }
   HandleType activeHandle() const { return activeHandle_; }
   const std::vector<SnapLine>& activeSnapLines() const { return activeSnapLines_; }
   const std::vector<SnapLabel>& activeSnapLabels() const { return activeSnapLabels_; }
   QRectF currentCanvasBoundingRect() const;
   // Changed targets (empty = no-op). Operates on targetLayers_ (falls back
   // to the single layer_). Respects lock/selection-lock, skips bad bounds.
   std::vector<ArtifactAbstractLayerPtr> fitTargetsToRect(
       const QRectF& canvasRect, ArrangeFitMode mode);
   std::vector<ArtifactAbstractLayerPtr> alignTargets(
       ArrangeAlignMode mode, const QRectF& referenceRect);
   std::vector<ArtifactAbstractLayerPtr> distributeTargets(
       ArrangeDistributeAxis axis);

private:
  struct MultiDragState;
  HandleType hitTest(const QPointF& viewportPos, ArtifactIRenderer* renderer) const;
  bool allowsHandle(HandleType handle) const;
  
  ArtifactAbstractLayerPtr layer_;
  std::vector<ArtifactAbstractLayerPtr> targetLayers_;
  Mode mode_ = Mode::All;
  HandleType activeHandle_ = HandleType::None;
  HandleType hoverHandle_ = HandleType::None;
  bool isDragging_ = false;
  std::vector<SnapLine> activeSnapLines_;
  std::vector<SnapLabel> activeSnapLabels_;
  bool guideSnappingEnabled_ = true;
  bool snapLayerEdgesEnabled_ = true;
  bool snapLayerCentersEnabled_ = true;
  bool snapCompEdgesEnabled_ = true;
  bool snapCompCentersEnabled_ = true;
  bool snapSpacingEnabled_ = true;
  bool snapCustomGuidesEnabled_ = false;
  bool snapSafeAreasEnabled_ = false;
  float snapSensitivity_ = 10.0f;
  float snapReleaseMultiplier_ = 1.6f;
  ArtifactCore::ArtifactFunction<QPointF(QPointF)> gridSnapFunction_;
  std::array<int, 7> snapPriorities_{{0, 1, 2, 3, 4, 5, 6}};
  std::array<FloatColor, 7> snapGuideColors_{{
      FloatColor{0.39f, 0.71f, 1.0f, 0.71f},
      FloatColor{0.39f, 0.86f, 0.63f, 0.71f},
      FloatColor{1.0f, 0.78f, 0.31f, 0.71f},
      FloatColor{1.0f, 0.63f, 0.31f, 0.71f},
      FloatColor{0.71f, 0.55f, 1.0f, 0.71f},
      FloatColor{1.0f, 0.47f, 0.47f, 0.71f},
      FloatColor{0.47f, 1.0f, 0.47f, 0.63f}}};
  bool snapDistanceLabelsEnabled_ = true;
  bool moveBadgeVisible_ = false;
  std::vector<QString> moveBadgeLines_;
  QRectF moveBadgeBox_;
  // ドラッグ開始時に一度だけ計算するスナップラインキャッシュ
  std::vector<SnapGuideCoordinate> cachedSnapVLines_;
  std::vector<SnapGuideCoordinate> cachedSnapHLines_;
  std::vector<float> cachedSpacingVLines_;
  std::vector<float> cachedSpacingHLines_;
  std::vector<QPointF> dragStartTargetLayerPositions_;
  MultiDragState* multiDragState_ = nullptr;
  QPointF dragStartCanvasPos_;
  QPointF dragStartLocalMousePos_;
  QPointF dragStartLayerPos_;
  float dragStartScaleX_ = 1.0f;
  float dragStartScaleY_ = 1.0f;
  float dragStartRotation_ = 0.0f;
  int64_t dragStartFrame_ = 0;
  bool dragStartHasPositionKey_ = false;
  bool dragStartHasRotationKey_ = false;
  bool dragStartHasScaleKey_ = false;
  bool dragStartPositionAnimated_ = false;
  bool dragStartRotationAnimated_ = false;
  bool dragStartScaleAnimated_ = false;
  bool dragStartAutoKeyPosition_ = false;
  bool dragStartAutoKeyRotation_ = false;
  bool dragStartAutoKeyScale_ = false;
  AutoKeyPredicate autoKeyPredicate_;
  bool dragStartHasTextBoxState_ = false;
  QTransform dragStartGlobalTransform_;
  QRectF dragStartBoundingBox_;
  QRectF dragStartLocalBounds_;
  QPointF dragStartAnchor_;
  float dragStartAnchorZ_ = 0.0f;
  float dragStartTextBoxWidth_ = 0.0f;
  float dragStartTextBoxHeight_ = 0.0f;
  float dragStartPointerAngle_ = 0.0f;
  float dragAccumulatedRotationDelta_ = 0.0f;
  QPointF lastCanvasMousePos_;
  std::chrono::steady_clock::time_point lastDragMutationNotify_{};
  bool resizeBadgeVisible_ = false;
  bool invisibleHandlesSuppressed_ = false;
  std::vector<QString> resizeBadgeLines_;
  QPointF resizeBadgeAnchor_;
  QRectF resizeBadgeBox_;
  
  static constexpr float HANDLE_SIZE = 10.0f;
  // Reduced rotation gizmo size ~30% to improve usability
  static constexpr float ROTATE_HANDLE_DISTANCE = 22.0f; // was 32.0f
  static constexpr float ROTATE_HANDLE_RADIUS = 4.0f;   // was 6.0f
  static constexpr float ANCHOR_HANDLE_SIZE = 8.0f;

  // 1. ジオメトリキャッシュ: 毎フレームの計算を避けるためのキャッシュ
  struct GeometryCache {
   Detail::float2 tl, tr, bl, br;
   QPointF center, top, bottom, left, right;
  };

  void updateGeometryCache(const QTransform& globalTransform, const QRectF& localRect, float zoom);

  GeometryCache cachedPoints_;
  float cachedZoom_ = -1.0f;
  QTransform cachedLayerTransform_;
  QRectF cachedLocalRect_;
  bool geometryCacheValid_ = false;
  bool isSelected_ = true;  // 外部から設定される選択状態
 };

}
