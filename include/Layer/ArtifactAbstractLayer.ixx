module;
#include <utility>
#include <compare>
#include <memory>
#include <typeindex>
#include <vector>
#include <cstdint>
#include <cstddef>
#include <string>

#include <qtypes.h>
#include <wobjectdefs.h>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVector>
#include <QString>
#include <QTransform>
#include <QVariant>
#include <QMatrix4x4>
#include <QVector3D>
#include <TextureView.h>
#define DILIGENT_BASICMATH_DISABLE_HASH_SUPPORT
#include <DiligentCore/Common/interface/BasicMath.hpp>
#undef DILIGENT_BASICMATH_DISABLE_HASH_SUPPORT

export module Artifact.Layer.Abstract;

export import Artifact.Layer.Type;

import Size;
import Utils.Id;
import Utils.Optional;
import Utils.String.UniString;
import Core.ArtifactString;
import Memory.SharedPtr;
import Layer.Blend;
import Layer.State;
import Animation.Transform2D;
import Animation.Transform3D;
import Math.Vec;
import Animation.Value;
import Time.Rational;
import Time.TimeRemap;
import Artifact.Effect.Abstract;
import Artifact.Animation.LayerEffectEnvelope;
import Artifact.Mask.LayerMask;
import Artifact.Layer.Matte;
import Artifact.Layer.Component.System;
import Artifact.Layer.Physics;
import Artifact.Layer.Modifier;
import Container.NamedVector;
import Container.Debug;
import Geometry.Fracture;
import Physics.Collider2DEdit;
import Frame.Position;
import Artifact.Composition.InOutPoints;
import Audio.Segment;
import Audio.Modulation.Router;
import Artifact.Render.IRenderer;
import Image.ImageF32x4_RGBA;
export import Property.Abstract;
export import Property.Group;

export namespace Artifact {

enum class LayerRigidBodyContactPhase : std::uint8_t {
  Begin,
  End,
  Hit
};

struct LayerRigidBodyContactState {
  int beginCount = 0;
  int endCount = 0;
  int hitCount = 0;
  int activeContactCount = 0;
  ArtifactCore::LayerID lastOtherLayerId;
  QPointF lastPoint;
  QPointF lastNormal;
  QPointF maxImpactPoint;
  QPointF maxImpactNormal;
  float maxImpactSpeed = 0.0f;
};

 struct LayerFieldChannelSample {
  float weight = 1.0f;
  float scaleMultiplier = 1.0f;
  float timeOffsetSeconds = 0.0f;
  bool affected = false;
 };

  struct SoftBodyDeformationMesh {
   NamedVector<float> vertices{ContainerName{"Layer.SoftBodyVertices"}};
   NamedVector<std::uint32_t> indices{ContainerName{"Layer.SoftBodyIndices"}};

   bool isValid() const noexcept {
    return !vertices.empty() && !indices.empty() && vertices.size() % 4 == 0;
   }
  };

  struct ClothDeformationMesh3D {
   NamedVector<float> positions{ContainerName{"Layer.ClothPositions"}};
   NamedVector<float> uvs{ContainerName{"Layer.ClothUvs"}};
   NamedVector<std::uint32_t> indices{ContainerName{"Layer.ClothIndices"}};

   bool isValid() const noexcept {
    return !positions.empty() && !indices.empty() && positions.size() % 3 == 0 &&
        uvs.size() * 3 == positions.size() * 2;
   }
  };

struct LayerComponentRuntimeSnapshot {
  SharedPtr<const void> storage;
  std::size_t estimatedBytes = 0;

  bool isValid() const noexcept { return static_cast<bool>(storage); }
 };

using namespace ArtifactCore;

using float4x4 = Diligent::float4x4;

// VariantOverrideFlags and LayerVariant live here to avoid a circular
// module-import chain (Artifact.Layer.Variant used to forward-declare
// ArtifactAbstractLayer, which caused MSVC to tag the type as
// [Artifact.Layer.Variant] instead of [Artifact.Layer.Abstract]).
enum class VariantOverrideFlags : std::uint32_t {
    None        = 0,
    Transform   = 1 << 0,
    Opacity     = 1 << 1,
    BlendMode   = 1 << 2,
    EffectStack = 1 << 3,
    Source      = 1 << 4,
};

// A local 2.5D lens pass stays in the 2D composition stack: it never
// participates in the scene camera or its depth buffer.
struct TwoPointFiveDRenderPass {
  QMatrix4x4 transform;
  float opacity = 1.0f;
};

inline VariantOverrideFlags operator|(VariantOverrideFlags a, VariantOverrideFlags b) {
    return static_cast<VariantOverrideFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
inline VariantOverrideFlags operator&(VariantOverrideFlags a, VariantOverrideFlags b) {
    return static_cast<VariantOverrideFlags>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}
inline VariantOverrideFlags operator~(VariantOverrideFlags a) {
    return static_cast<VariantOverrideFlags>(~static_cast<std::uint32_t>(a));
}
inline void SetFlag(VariantOverrideFlags& flags, VariantOverrideFlags flag) { flags = flags | flag; }
inline void ClearFlag(VariantOverrideFlags& flags, VariantOverrideFlags flag) { flags = flags & ~flag; }
inline bool HasFlag(VariantOverrideFlags flags, VariantOverrideFlags flag) {
    return (flags & flag) != VariantOverrideFlags::None;
}

class ArtifactAbstractLayer;  // forward-declared within the same module – no tag mismatch
class ArtifactAbstractLayerImpl;
struct LayerRevealSettings {
  bool enabled = false;
  int pattern = 0; // Linear, Radial, Noise, Brush, Custom
  float progress = 1.0f;
  float softness = 0.0f;
  bool reverse = false;
  float angle = 0.0f;
  float centerX = 0.5f;
  float centerY = 0.5f;
  int seed = 0;
};
/// Parameters of the procedural Celestial Orbit feature.  The values mirror
/// the "Celestial Orbit" property group and are animated through the regular
/// layer property channels.
struct LayerCelestialOrbitSettings {
  bool enabled = false;
  bool orientToVelocity = false;
  float semiMajorAxis = 200.0f;
  float eccentricity = 0.0f;
  float inclination = 0.0f;
  float ascendingNode = 0.0f;
  float argumentOfPeriapsis = 0.0f;
  float period = 10.0f;
  float phase = 0.0f;
  float direction = 1.0f;
  float spin = 0.0f;
  float centerX = 0.0f;
  float centerY = 0.0f;
  float centerZ = 0.0f;
};
/// Property paths of the animatable Celestial Orbit parameters.  The order
/// matches the channel cache indices used by the per-frame orbit evaluation.
inline constexpr const char* kCelestialOrbitAnimatedPaths[] = {
    "orbit.semiMajorAxis", "orbit.eccentricity", "orbit.inclination",
    "orbit.ascendingNode", "orbit.argumentOfPeriapsis", "orbit.period",
    "orbit.phase", "orbit.direction", "orbit.spin", "orbit.center.x",
    "orbit.center.y", "orbit.center.z"};
/// Number of entries in kCelestialOrbitAnimatedPaths.  Kept next to the array
/// so the two cannot drift apart.
inline constexpr std::size_t kCelestialOrbitAnimatedPathCount =
    sizeof(kCelestialOrbitAnimatedPaths) / sizeof(kCelestialOrbitAnimatedPaths[0]);
using ArtifactAbstractLayerPtr = SharedPtr<ArtifactAbstractLayer>;
using ArtifactLayerJsonFactory =
    ArtifactAbstractLayerPtr (*)(const QJsonObject &);
void setArtifactLayerJsonFactory(ArtifactLayerJsonFactory factory);
class LayerVariant {
public:
    LayerVariant(ArtifactAbstractLayer* parentLayer, const ArtifactCore::String& name);

    ArtifactCore::String GetName() const;
    void SetName(const ArtifactCore::String& name);

    VariantOverrideFlags overrideFlags_ = VariantOverrideFlags::None;

    ArtifactCore::Optional<AnimatableTransform2D> transform2DOverride;
    ArtifactCore::Optional<AnimatableTransform3D> transform3DOverride;
    ArtifactCore::Optional<float> opacityOverride;
    ArtifactCore::Optional<LAYER_BLEND_TYPE> blendModeOverride;

    QPointer<ArtifactAbstractLayer> parentLayer_;
    ArtifactCore::String name_;
};

enum class LayerDirtyFlag : uint32_t {
  Clean = 0,
  Transform = 1 << 0,
  Effect = 1 << 1,
  Mask = 1 << 2,
  Source = 1 << 3, // For image/video changes
  Visibility = 1 << 4, // Solo, guide, lock, shy — no re-render needed
  Property = 1 << 5, // Opacity, blend mode — lightweight re-composite
  All = 0xFFFFFFFF
};

enum class LayerDirtyReason : uint64_t {
  None = 0,
  PropertyChanged = 1ull << 0,
  TransformChanged = 1ull << 1,
  EffectChanged = 1ull << 2,
  SourceChanged = 1ull << 3,
  TimelineChanged = 1ull << 4,
  VisibilityChanged = 1ull << 5,
  PlaybackChanged = 1ull << 6,
  UserEdit = 1ull << 7
};

enum class LayerCachePolicy : std::uint8_t {
  Default = 0,
  Enabled,
  Disabled
};

enum class LayerBoundsKind {
  Source,
  Visible,
  Effect,
  Mask,
  Layout
};

enum class GuideOrientation {
  Horizontal,
  Vertical,
  Range
};

enum class GuidePriority {
  Lowest,
  Low,
  Normal,
  High,
  Highest
};

enum class GuideSemanticTag {
  Custom,
  TitleBaseline,
  LogoArea,
  CaptionBottom,
  CharacterCenter,
  ExportCropEdge,
  SafeAreaTop,
  SafeAreaBottom,
  SafeAreaLeft,
  SafeAreaRight,
  GridRow,
  GridColumn
};

struct GuideDefinition {
  QString guideId;
  QString name;
  QString purpose;
  GuideOrientation orientation = GuideOrientation::Horizontal;
  qreal position = 0.0;
  qreal start = 0.0;
  qreal end = 0.0;
  bool enabled = true;
  GuidePriority priority = GuidePriority::Normal;
  GuideSemanticTag semanticTag = GuideSemanticTag::Custom;

  QJsonObject toJson() const;
  static GuideDefinition fromJson(const QJsonObject &obj);
};

struct GuideBinding {
  QString guideId;
  QString role;
  qreal offset = 0.0;
  bool follow = false;
  bool enabled = true;
  GuidePriority priority = GuidePriority::Normal;

  QJsonObject toJson() const;
  static GuideBinding fromJson(const QJsonObject &obj);
};

struct GuideSet {
  QString ownerId;
  QVector<GuideDefinition> guides;
  QVector<GuideBinding> bindings;

  QJsonObject toJson() const;
  static GuideSet fromJson(const QJsonObject &obj);

  QVector<GuideDefinition> guidesForSemanticTag(GuideSemanticTag tag) const;
  QVector<GuideDefinition> enabledGuides() const;
  QVector<GuideBinding> enabledBindings() const;
  GuideDefinition* guideById(const QString& guideId);
  void sortByPriority();
};

struct LayerBounds {
  QRectF sourceBounds;
  QRectF visibleBounds;
  QRectF effectBounds;
  QRectF maskBounds;
  QRectF layoutBounds;

  QRectF boundsFor(LayerBoundsKind kind) const;
};

// LOD (Level of Detail) system
enum class DetailLevel {
  Low,    // 簡略化された描画（ズーム 0-25%）
  Medium, // 標準的な描画（ズーム 25-75%）
  High    // 高詳細な描画（ズーム 75-100%）
};

bool isTimelineHiddenLayerPropertyGroup(const QString &groupName);
// Timeline 例外: テキストアニメーターの動的グループは、表示名ではなく
// プロパティパスで識別する。グループ内の全プロパティが
// "text.animators.<index>." 配下にある場合だけ Animator グループとみなす。
bool isTimelineTextAnimatorLayerPropertyGroup(
    const ArtifactCore::PropertyGroup &group);
bool isTimelineExpandedByDefaultLayerPropertyGroup(const QString &groupName);
bool isInspectorHiddenLayerPropertyGroup(const QString &groupName);
bool isInspectorExpandedByDefaultLayerPropertyGroup(const QString &groupName);
bool isClonerLayerPropertyGroup(const QString &groupName);
bool isSourceReframeLayerPropertyGroup(const QString &groupName);

class ArtifactAbstractLayer : public QObject {
  W_OBJECT(ArtifactAbstractLayer)
private:
  ArtifactAbstractLayerImpl *impl_;
  void append3DTransformProperties(
      ArtifactCore::PropertyGroup &transformGroup,
      const ArtifactCore::AnimatableTransform3D &transform,
      double positionRange, double anchorRange) const;
  void appendMaskPropertyGroups(
      std::vector<ArtifactCore::PropertyGroup> &groups) const;
  bool setComponentDescriptorPropertyValue(const QString &propertyPath,
                                           const QVariant &value);
  bool setComponentPhysicsPropertyValue(const QString &propertyPath,
                                        const QVariant &value);
  bool setComponentLayoutPropertyValue(const QString &propertyPath,
                                       const QVariant &value);
  bool setTransformTimeSourcePropertyValue(const QString &propertyPath,
                                           const QVariant &value);

protected:
  void setSourceSize(const Size_2D &size);
  void setBuiltinLayerSourceComponentType(const QString &componentType);
  virtual const ArtifactCore::ImageF32x4_RGBA* resolveLayerSourceOverride() const;

public:
    ArtifactAbstractLayer();
    virtual ~ArtifactAbstractLayer();

protected:
    void setIs3D(bool value);

public:
  virtual QJsonObject toJson() const;
  static ArtifactAbstractLayerPtr fromJson(const QJsonObject &obj);
  void Show();
  void Hide();
  bool isVisible() const;
  virtual void draw(ArtifactIRenderer *renderer) = 0;
  LayerID id() const;
  const LayerID& idView() const noexcept;
  void setId(const LayerID& id);
  void setVisible(bool visible = true);
  QString layerName() const;
  void setLayerName(const QString &name);
  QString layerNote() const;
  void setLayerNote(const QString& note);
  // Project3D-style camera projection (3D card targets). Empty source id =
  // no projection. v1 projects through the current render camera.
  QString projectionSourceLayerId() const;
  void setProjectionSourceLayerId(const QString &layerId);
  bool projectionEnabled() const;
  void setProjectionEnabled(bool enabled);

  virtual void setComposition(QObject *comp);
  virtual void setComposition(void *comp);
  // Called after setComposition() and before the layer enters a composition's
  // registries. Runtime-backed layers can reject attachment when setup failed.
  virtual bool isCompositionAttachmentReady() const { return true; }
  void *composition() const;
  QObject *compositionObject() const;
  float compositionFieldInfluenceAtCanvasPoint(
      const QPointF& canvasPosition, bool* affected = nullptr) const;
  LayerFieldChannelSample compositionFieldChannelsAtCanvasPoint(
      const QPointF& canvasPosition) const;
  QSizeF compositionSizeHint() const;
  double compositionFrameRate() const;

  LAYER_BLEND_TYPE layerBlendType() const;
  void setBlendMode(LAYER_BLEND_TYPE type);

  std::type_index type_index() const;
  void *QueryInterface(const std::type_index &ti);
  virtual UniString className() const;

  /*Transform*/
  Size_2D sourceSize() const;
  Size_2D aabb() const;
  LayerBounds contentBounds() const;
  QRectF contentBounds(LayerBoundsKind kind) const;
  QRectF sourceBounds() const;
  QRectF visibleBounds() const;
  QRectF visualLocalBounds() const;
  QString contentBoundsSummary() const;
  QRectF effectBounds() const;
  QRectF maskBounds() const;
  QRectF layoutBounds() const;
  QRectF transformedBoundingBox() const;

  AnimatableTransform2D &transform2D();
  const AnimatableTransform2D &transform2D() const;
  AnimatableTransform3D &transform3D();
  const AnimatableTransform3D &transform3D() const;
  // Frame domain transform keys are stored in (pinned to the composition
  // frame rate on setComposition/setFrameRate). Author and look up transform
  // keys only through these accessors; re-deriving the scale from the
  // composition elsewhere addresses keyed frames at the wrong instant.
  int64_t keyframeTimeScale() const;
  ArtifactCore::RationalTime keyframeTimeAtFrame(int64_t frame) const;
  ArtifactCore::RationalTime currentKeyframeTime() const;
  ArtifactCore::AnimationLayerStackT<float> &animationLayers();
  const ArtifactCore::AnimationLayerStackT<float> &animationLayers() const;
  ArtifactCore::AnimationLayerStackT<float> &animationLayerStack(
      const QString &propertyPath);
  const ArtifactCore::AnimationLayerStackT<float> *animationLayerStack(
      const QString &propertyPath) const;
  QJsonObject animationLayersSnapshot() const;
  void restoreAnimationLayersSnapshot(const QJsonObject &snapshot);
  QJsonObject deformation2DData() const;
  void setDeformation2DData(const QJsonObject &data);
  bool syncDeformation2DControlProperty(const QString &propertyPath);
  void bakeAnimationLayersAtCurrentFrame();
  void bakeAnimationLayersOverRange(int64_t startFrame, int64_t endFrame,
                                    int64_t step = 1);
  
  ArtifactCore::Coordinates::LayerLocalPoint3 position3D() const;
  void setPosition3D(ArtifactCore::Coordinates::LayerLocalPoint3 pos);
  QVector3D rotation3D() const;
  void setRotation3D(const QVector3D &rot);

  void setTransform();
  QTransform getGlobalTransform() const;
  QTransform getLocalTransform() const;
  QTransform getGlobalTransformAt(int64_t frameNumber) const;
  QTransform getLocalTransformAt(int64_t frameNumber) const;
  QMatrix4x4 getGlobalTransform4x4() const;
  // Evaluates the 3D parent chain at an explicit composition time. Audio and
  // offline rendering use this instead of the interactive timeline cursor.
  QMatrix4x4 getGlobalTransform4x4At(const ArtifactCore::RationalTime& time) const;
  QMatrix4x4 getLocalTransform4x4() const;
  QMatrix4x4 getLocalTransform4x4At(const ArtifactCore::RationalTime& time) const;
  /// Procedural orbital motion for this layer at an explicit time.
  /// Returns a disabled contribution when the Celestial Orbit feature is off.
  /// The returned offsets are relative to the layer's own transform, and the
  /// orientation matrix aligns the layer with the orbital plane.
  struct CelestialOrbitMotion {
    bool enabled = false;
    float positionX = 0.0f;
    float positionY = 0.0f;
    float positionZ = 0.0f;
    float spinDegrees = 0.0f;
    QMatrix4x4 orientation;
  };
  struct CelestialOrbitLandmarks {
    QVector3D focusOffset;
    QVector3D periapsisOffset;
    double periodSeconds = 0.0;
  };
  CelestialOrbitMotion celestialOrbitMotionAt(const ArtifactCore::RationalTime& time) const;
  CelestialOrbitMotion celestialOrbitMotionAt(
      const ArtifactCore::RationalTime& time,
      CelestialOrbitLandmarks* landmarks) const;
  /// Current Celestial Orbit parameters of this layer.
  LayerCelestialOrbitSettings celestialOrbitSettings() const;
  void setCelestialOrbitSettings(const LayerCelestialOrbitSettings& settings);
  /// Captures the animatable orbit property channels on the impl so the
  /// per-frame orbit evaluation does not rebuild property lookups.
  void cacheCelestialOrbitChannels() const;
  NamedVector<TwoPointFiveDRenderPass> twoPointFiveDRenderPasses(
      const QMatrix4x4 &baseTransform) const;
  float4x4 getGlobalTransformMatrix() const;
  float4x4 getLocalTransformMatrix() const;
   bool hasSoftBodyPhysics() const;
   SoftBodyDeformationMesh softBodyDeformationMesh() const;
   bool hasCloth3DPhysics() const;
   ClothDeformationMesh3D cloth3DDeformationMesh() const;
   bool hasRigidBodyPhysics() const;
   bool hasRigidBody3DPhysics() const;
  Physics3DBodyMode rigidBody3DMode() const;
  float rigidBody3DFriction() const;
  float rigidBody3DRestitution() const;
  float rigidBody3DDensity() const;
  float rigidBody3DLinearDamping() const;
  float rigidBody3DAngularDamping() const;
  float rigidBody3DGravityFactor() const;
  bool rigidBody3DContinuousCollisionDetection() const;
  std::uint8_t rigidBody3DCollisionLayer() const;
  std::uint16_t rigidBody3DCollisionMask() const;
  bool rigidBody3DSensor() const;
  bool hasFluidSmokeComponent() const;
  void resetFluidSmokeSimulation();
  void advanceFluidSmokeSimulation(std::int64_t frame,
                                   double framesPerSecond,
                                   std::int64_t simulationStartFrame = 0);
  void drawFluidSmokeOverlay(ArtifactIRenderer* renderer,
                             const QMatrix4x4& baseTransform,
                             const QSizeF& sourceSize,
                             float opacityScale);
  void compositeFluidSmokeSoftwareSurface(QImage& surface);
  void setFluidSmokeStirInput(bool active, float x, float y,
                              float velocityX, float velocityY,
                              float radius, float strength);
   void enableSoftBodyPhysics();
   void enableSoftBodyPhysicsGrid(int columns = 6, int rows = 6, float stiffness = 1.0f);
   void disableSoftBodyPhysics();
   void syncSoftBodyPhysicsColliderToBounds();
   void enableCloth3DPhysics();
   void enableCloth3DPhysicsGrid(int columns = 8, int rows = 8, float stiffness = 1.0f);
   void disableCloth3DPhysics();
  // Layer-local outline used by the Polygon collision shape (3). Empty means
  // the layer has no outline and collision falls back to auto bounds.
  virtual ArtifactCore::NamedVector<QPointF>
  collisionOutlineLocalPoints() const;
  // Append the current polygon outline into caller-owned reusable storage.
  // The default layer has no explicit outline.
  virtual void appendCollisionOutlineLocalPoints(
      ArtifactCore::NamedVector<QPointF>& output) const;
  ArtifactCore::Collider2DEditState collision2DEditState() const;
  bool setCollision2DEditState(const ArtifactCore::Collider2DEditState& state);
  // Reads component-owned authoring values without requiring the optional
  // property-inspector cache to have materialized them.
  QVariant componentPropertyValue(const QString& propertyPath) const;
  // Joint component read accessors. Anchor offsets are stored on the owner
  // layer relative to localBounds().center(); writes go through
  // setLayerPropertyValue("component.joint.*") routed setters.
  bool jointComponentEnabled() const;
  int jointComponentType() const;
  QPointF jointOwnerAnchorOffset() const;
  QPointF jointTargetAnchorOffset() const;
  ArtifactAbstractLayerPtr jointTargetLayer() const;
  // Placement point source for Object/Scatter cloner generators. Resolves
  // targetLayerId (empty or self = this layer, id first then unique name)
  // and appends points plus parallel per-point tangents in composition
  // space. sourceKind: 0 = outline points, 1 = mask path vertices,
  // 2 = outline with mask fallback. Returns false when nothing resolves
  // or no points are collected.
  bool placementSourcePoints(
      const QString &targetLayerId, int sourceKind,
      ArtifactCore::NamedVector<QPointF> &outPoints,
      ArtifactCore::NamedVector<QPointF> &outTangents) const;
  void enableMaterialPhysics(int preset = 0);
  void disableMaterialPhysics();
  void enableRigidBodyPhysics();
  void disableRigidBodyPhysics();
   void enableRigidBody3DPhysics();
   void disableRigidBody3DPhysics();
   // Proxy dimensions are expressed in model-local Artifact units. A zero
   // extent means that this layer type does not provide a rigid 3D proxy.
   virtual QVector3D rigidBody3DHalfExtents() const;
   virtual bool rigidBody3DUsesSphereCollider() const;
  void syncRigidBodyPhysicsToBounds();
  void syncKinematicRigidBodyToAuthoredTransform();
  bool beginRigidBodyMouseDrag(const QPointF& canvasPosition);
  bool updateRigidBodyMouseDrag(const QPointF& canvasPosition);
  void endRigidBodyMouseDrag();
  bool hasRigidBodyMouseDrag() const;
  void beginRigidBodyContactStep();
  void recordRigidBodyContact(LayerRigidBodyContactPhase phase,
                              const ArtifactCore::LayerID& otherLayerId,
                              const QPointF& point, const QPointF& normal,
                              float approachSpeed);
  void clearRigidBodyContactState();
  const LayerRigidBodyContactState& rigidBodyContactState() const;
  void applyRigidBodyPhysicsSettings();
  void applyRigidBodyWorldGravity();
  bool isJointBroken() const;
  void setJointBroken(bool broken);
  const ArtifactCore::FractureState& fractureState() const;
  const ArtifactCore::FractureResult& fractureResult() const;
  const ArtifactCore::NamedVector<ArtifactCore::FractureShardMotion>& fractureShardMotions() const;
  const LayerEvaluationState& layerEvaluationState() const;
  bool prepareFractureForFrame();
  bool fractureSourceHidden() const;
  bool hasFractureRigidBodySimulation() const;
  bool activateFractureRigidBodySimulation();
  bool syncFractureRigidBodySimulation(std::int64_t frame);
  void removeFractureRigidBodySimulation();
  void resetFractureState();
  void applyFractureImpact(const ArtifactCore::FractureImpact& impact);
  void applyFractureImpact(const ArtifactCore::FractureImpact& impact,
                           const QPointF& localImpactPoint);
  void applyFractureImpact(const ArtifactCore::FractureImpact& impact,
                           const QPointF& localImpactPoint, bool queueEvent);
  void drawFractureOverlay(ArtifactIRenderer* renderer, const QMatrix4x4& baseTransform,
                           const QSizeF& sourceSize, float opacityScale = 1.0f,
                           Diligent::ITextureView* sourceTexture = nullptr);
  ArtifactAbstractLayerPtr parentLayer() const;
  bool isTimeRemapEnabled() const;
  void setTimeRemapEnabled(bool);
  void clearTimeRemap();
  void setTimeRemapKey(int64_t compFrame, double sourceFrame);
  void setTimeRemapKey(int64_t compFrame, double sourceFrame,
                       ArtifactCore::TimeRemapKeyframe::Interpolation interpolation);
  const QVector<ArtifactCore::TimeRemapKeyframe>& timeRemapKeys() const;
  void setTimeRemapKeys(const QVector<ArtifactCore::TimeRemapKeyframe>& keys);
  void setTimeRemapFrameBlend(ArtifactCore::FrameBlendMode mode, float amount);
  ArtifactCore::FrameBlendMode timeRemapFrameBlendMode() const;
  float timeRemapFrameBlendAmount() const;
  // Source-time Posterize (stop motion). This is deliberately independent
  // from raster effects so every consumer resolves the same held source frame.
  bool isStopMotionSamplingEnabled() const;
  void setStopMotionSamplingEnabled(bool);
  double stopMotionSamplingFrameRate() const;
  void setStopMotionSamplingFrameRate(double);
  bool hasSourceTimeMapping() const;

  // Get source frame index for a given composition frame (applies source-time
  // remap and/or stop-motion sampling).
  double getSourceFrameAtCompFrame(int64_t compFrame) const;
  /*Transform*/

  /*Timeline*/
  FramePosition inPoint() const;
  virtual void setInPoint(const FramePosition &pos);
  FramePosition outPoint() const;
  virtual void setOutPoint(const FramePosition &pos);
  FramePosition startTime() const;
  void setStartTime(const FramePosition &pos);
  void slideTimingBy(qint64 deltaFrames);
  void setTimelineWindow(FramePosition inPoint, FramePosition outPoint);

  bool isActiveAt(const FramePosition &pos) const;

  void goToStartFrame();
  void goToEndFrame();
  void goToNextFrame();
  void goToPrevFrame();
  virtual void goToFrame(int64_t frameNumber = 0);
  int64_t currentFrame() const;
  void applyPropertiesFromJson(const QJsonObject &obj);
  virtual void fromJsonProperties(const QJsonObject &obj);
  /*Timeline*/

  void setParentById(const LayerID &id);
  LayerID parentLayerId() const;
  void clearParent();
  bool hasParent() const;
  virtual bool isGroupLayer() const;
  virtual bool hasExclusiveChildSelection() const { return false; }
  virtual LayerID selectedChildIdForEvaluation() const { return LayerID(); }
  virtual float childEvaluationGain(const LayerID&) const { return 1.0f; }
  virtual bool isNullLayer() const;
  virtual bool isCloneLayer() const;
  virtual bool isParticleLayer() const { return false; }
  // The renderer may use this capability to force ordered frame evaluation.
  virtual bool requiresSequentialEvaluation() const { return false; }
  virtual QRectF localBounds() const;

  virtual bool isAdjustmentLayer() const;
  void setAdjustmentLayer(bool isAdjustment);
  virtual bool isConstructionLayer() const;
  virtual bool isCompositionBackgroundLayer() const;
  virtual bool shouldIncludeInFinalRender() const;

  virtual bool is3D() const;

  virtual bool hasAudio() const;
  virtual bool hasVideo() const;

  /**
   * @brief Get audio data for a specific time range.
   * @param outSegment The segment to fill with audio data. It should be pre-allocated or will be resized.
   * @param start Starting frame position in the composition timeline.
   * @param frameCount Number of audio samples to retrieve.
   * @param sampleRate The requested sample rate (e.g. 48000).
   * @return true if any audio was provided, false otherwise.
   */
  virtual bool getAudio(AudioSegment &outSegment, const FramePosition &start,
                       int frameCount, int sampleRate);

  bool isClicked() const;
  bool preciseHit() const;

  // Flags
  bool isGuide() const;
  void setGuide(bool guide);
  bool isSolo() const;
  void setSolo(bool solo);
  // Per-layer markers (comment/chapter/etc. on this layer's timeline).
  QVector<ArtifactMarker*> markers() const;
  ArtifactMarker* addMarker(const FramePosition& position,
                            const QString& comment = QString(),
                            MarkerType type = MarkerType::Comment);
  bool removeMarker(const FramePosition& position);
  void clearMarkers();
  ArtifactMarker* getMarkerAt(const FramePosition& position) const;
  bool isLocked() const;
  void setLocked(bool locked);
  LayerCachePolicy layerCachePolicy() const;
  void setLayerCachePolicy(LayerCachePolicy policy);
  bool usesLayerCache() const;
  static bool isGlobalLayerCacheEnabled();
  static void setGlobalLayerCacheEnabled(bool enabled);
  bool isSelectionLocked() const;
  void setSelectionLocked(bool locked);
  bool isTransformLocked() const;
  void setTransformLocked(bool locked);
  bool isTimingLocked() const;
  void setTimingLocked(bool locked);
  bool isShy() const;
  void setShy(bool shy);

  int labelColorIndex() const;
  void setLabelColorIndex(int index);

  // Opacity
  float opacity() const;
  struct RevealMapView {
    const float* timingSupport = nullptr;
    int width = 0;
    int height = 0;
    std::uint64_t revision = 0;
    bool failed = false;
  };
  static std::uint64_t revealPreparationEpoch() noexcept;
  RevealMapView revealMapView() const;
  void rebuildRevealMap(); // Explicit cold-path generation / asset decode.
  bool revealEnabled() const;
  LayerRevealSettings revealSettings() const;
  virtual bool supportsReveal() const { return false; }
  void appendRevealPropertyGroup(std::vector<ArtifactCore::PropertyGroup>& groups) const;
  void setOpacity(float value);
  ArtifactCore::Audio::Modulation::ModulationRouter& modulationRouter();
  QString modulationPropertyPath(const QString& propertyPath) const;
  // Reusable automation-clip placements (Phase 2). Patterns live on the
  // composition; instances only reference them by id and never mutate keys.
  // Const-ref: hot-path evaluation must not copy per frame.
  const std::vector<ArtifactCore::AutomationClipInstance>& automationClipInstances() const;
  void setAutomationClipInstances(
      const std::vector<ArtifactCore::AutomationClipInstance>& instances);
  const LayerEffectEnvelope& effectEnvelope() const;
  void setEffectEnvelope(const LayerEffectEnvelope& envelope);

  // Dirty Management
  void setDirty(LayerDirtyFlag flag = LayerDirtyFlag::All);
  std::uint64_t effectRevision() const;
  bool hasAnimatedEffectProperties() const;
  void clearDirty(LayerDirtyFlag flag = LayerDirtyFlag::All);
  bool isDirty(LayerDirtyFlag flag = LayerDirtyFlag::All) const;
  void addDirtyReason(LayerDirtyReason reason);
  bool hasDirtyReason(LayerDirtyReason reason) const;
  uint64_t dirtyReasonMask() const;
   void clearDirtyReasons();

   /* Variants */
   size_t getActiveVariantIndex() const;
   void setActiveVariant(size_t index);
   LayerVariant* getActiveVariant() const;
   LayerVariant* createVariantFromCurrent(const ArtifactCore::String& newName);
   void resetVariantOverride(VariantOverrideFlags specificFlag = VariantOverrideFlags::None);
   ArtifactCore::NamedVector<LayerVariant*> getVariants() const;
   std::unique_ptr<LayerVariant> extractVariant(size_t index);
   void insertVariant(size_t index, std::unique_ptr<LayerVariant> variant);
   /* Variants */

   /*Effects*/
public:
   void addEffect(SharedPtr<ArtifactAbstractEffect> effect);
   void removeEffect(const UniString &effectID);
   void clearEffects();
   std::vector<SharedPtr<ArtifactAbstractEffect>> getEffects() const;
   SharedPtr<ArtifactAbstractEffect>
   getEffect(const UniString &effectID) const;
   int effectCount() const;
   bool hasEnabledRasterizerEffect() const;
   bool hasEnabledFullFrameEffect() const;
   float enabledRasterizerOverscanPixels() const;
   /*Effects*/

   /*Modifiers*/
public:
   void addModifier(SharedPtr<ArtifactLayerModifier> modifier);
   void removeModifier(const QString& modifierId);
   void clearModifiers();
   std::vector<SharedPtr<ArtifactLayerModifier>> getModifiers() const;
   SharedPtr<ArtifactLayerModifier> getModifier(const QString& modifierId) const;
   int modifierCount() const;
   bool hasModifiers() const;
   /*Modifiers*/

  /*Components*/
  ArtifactCore::NamedVector<LayerComponentDescriptor> layerComponents() const;
  ArtifactCore::NamedVector<LayerComponentDescriptor>
  enabledLayerComponents(LayerComponentPhase phase) const;
  ArtifactCore::NamedVector<LayerGeneratorDescriptor> layerGenerators() const;
  ArtifactCore::NamedVector<LayerFieldDescriptor> layerFields() const;
  ArtifactCore::NamedVector<LayerModifierDescriptor> layerCloneModifiers() const;
  ArtifactCore::NamedVector<QString> clonerTransformNames() const;
  QJsonArray clonerTransformsSnapshot() const;
  bool restoreClonerTransformsSnapshot(const QJsonArray &snapshot);
  QJsonObject componentDescriptorSnapshot() const;
  bool restoreComponentDescriptorSnapshot(const QJsonObject &snapshot);
  ArtifactCore::NamedVector<LayerComponentValidationIssue>
  validateLayerComponents() const;
  void setAuthoritativeComponentEvaluationState(
      const LayerEvaluationState& state, std::int64_t frame);
  ArtifactCore::Optional<LayerEvaluationState>
  authoritativeComponentEvaluationState() const;
  void clearAuthoritativeComponentEvaluationState();
  LayerComponentRuntimeSnapshot captureComponentRuntimeSnapshot() const;
  bool restoreComponentRuntimeSnapshot(
      const LayerComponentRuntimeSnapshot& snapshot);
  QJsonObject serializeComponentRuntimeSnapshot(
      const LayerComponentRuntimeSnapshot& snapshot) const;
  LayerComponentRuntimeSnapshot deserializeComponentRuntimeSnapshot(
      const QJsonObject& object) const;
  /*Components*/

  /*Script*/
  // Lifecycle stage of the bound script. The composition advances the stage
  // from the evaluated frame loop, which is what triggers the hooks.
  enum class ScriptRunState {
    Unbound,    // no script bound, or the component is disabled
    Created,    // instance exists; OnCreate/OnStart already ran
    Enabled,    // OnEnable ran; OnUpdate runs each evaluated frame
  };
  QJsonObject scriptBinding() const;
  void setScriptBinding(const QJsonObject& binding);
  void clearScriptBinding();
  bool hasScriptBinding() const;
  // Runs the bound script's OnUpdate hook for the given frame. The caller owns
  // the time base; the layer only guards against same-frame re-evaluation.
  bool evaluateScriptFrame(std::int64_t frame, double timeSeconds,
                           double deltaSeconds);
  // Moves the script to the requested stage, firing the lifecycle hooks that
  // the transition implies (OnCreate/OnStart/OnEnable on entry,
  // OnDisable/OnDestroy on exit). Safe to call every frame; it is a no-op when
  // the stage already matches.
  bool advanceScriptLifecycle(ScriptRunState target);
  // Rebinds the script instance from the current binding. Called automatically
  // on binding change and on document load; exposed for explicit refreshes.
  void rebuildScriptInstance();
  // Re-reads the bound script file from disk and swaps in a fresh instance,
  // preserving existing field values for fields whose name and type are
  // unchanged. Returns false when the file is missing or fails to parse.
  bool reloadScriptFromDisk();
  std::string scriptLastError() const;
  /*Script*/

  /*Thumbnail*/
  virtual QImage getThumbnail(int width = 128, int height = 128) const;
  /*Thumbnail*/

  virtual std::vector<ArtifactCore::PropertyGroup>
  getLayerPropertyGroups() const;
  std::vector<ArtifactCore::PropertyGroup>
  getComponentPropertyGroups() const;
  virtual bool setLayerPropertyValue(const QString &propertyPath,
                                     const QVariant &value);
  SharedPtr<ArtifactCore::AbstractProperty> getProperty(const QString &name) const;
  // Checks only already registered properties and never constructs property groups.
  bool hasCachedAnimatedPropertiesWithPrefix(const QString &propertyPathPrefix) const;
  // Returns the layer-owned cached property for a dynamic or persistent path,
  // creating it when needed. Editing adapters use this to keep keyframe edits
  // attached to the layer's property cache.
  SharedPtr<ArtifactCore::AbstractProperty>
  persistentLayerProperty(const QString &propertyPath,
                          ArtifactCore::PropertyType type,
                          const QVariant &value,
                          int priority = 0) const;
  // Refresh the cached AbstractProperty for a routed physics / component /
  // fracture / motion / trail path from the impl value that the routing setter
  // just wrote. The cached copy is a second source of truth: the Inspector and
  // the Python API mutate impl_ directly, and without this write-back the cache
  // kept its old value, so before == after and no undo command was recorded.
  // Unknown paths are ignored, so callers can pass the property path directly.
  void syncRoutedPropertyCache(const QString &propertyPath) const;
  void removePersistentLayerPropertiesWithPrefix(
      const QString &propertyPathPrefix) const;
  /*Generic Properties*/

  /*Masks*/
  void addMask(const LayerMask &mask);
  void removeMask(int index);
  bool moveMask(int fromIndex, int toIndex);
  void setMask(int index, const LayerMask &mask);
  LayerMask mask(int index) const;
  // Borrowed until the next mask mutation; use only for immediate read access.
  const LayerMask* maskView(int index) const noexcept;
  // Returns the base view or fills resolvedStorage for time-varying overrides.
  const LayerMask* resolvedMaskView(int index, LayerMask& resolvedStorage) const;
  bool hasTimeVaryingMaskProperties(int index) const;
  int maskCount() const;
  std::uint64_t maskRevision() const;
  void clearMasks();
  bool hasMasks() const;
  /*Masks*/

  /*Mattes*/
  std::vector<LayerMatteReference> matteReferences() const;
  int matteReferenceCount() const;
  bool hasEnabledExternalMatteReference() const;
  int enabledExternalMatteReferenceCount() const;
  void setMatteReferences(const std::vector<LayerMatteReference>& refs);
  void addMatteReference(const LayerMatteReference& ref);
  void clearMatteReferences();
  /*Mattes*/

  // LOD (Level of Detail) rendering
  virtual void drawLOD(ArtifactIRenderer* renderer, DetailLevel lod);

  // Internal layer mutation notifications. The implementation publishes typed
  // EventBus events and marshals worker-thread notifications to the layer's
  // QObject thread; these are intentionally not Qt signals.
  void changed();
  void layerNoteChanged(QString note);

public:
};

using ArtifactAbstractLayerWeak = WeakPtr<ArtifactAbstractLayer>;

inline uint qHash(const Artifact::ArtifactAbstractLayerPtr &key,
                  uint seed = 0) noexcept {
  return static_cast<uint>(
      ::qHash(reinterpret_cast<quintptr>(key.get()), seed));
}

} // namespace Artifact
