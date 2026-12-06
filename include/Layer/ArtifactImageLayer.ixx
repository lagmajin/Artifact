module;
#include <utility>
#include <cstdint>
#include <QImage>
#include <QMatrix4x4>
#include <QRect>
#include <QJsonObject>
#include <QRectF>
#include <QStringList>
#include <QVariant>
#include <QUuid>
#include <TextureView.h>
#include <wobjectimpl.h>
#include <opencv2/core/mat.hpp>
export module Artifact.Layer.Image;


 import Artifact.Layers.Abstract._2D;
 import Artifact.Render.IRenderer;
 import Property.Group;

 import Image.ImageF32x4_RGBA;
 import Mesh;
 import Image.DepthMap;
 import Geometry.DepthMeshGenerator;
 import Core.AI.ImageSegmenter;
 import Artifact.Layer.SourceCrop;

export namespace Artifact {

struct SourceCropDrawLayout {
  QRect sourcePixelRect;
  QRectF outputLocalRect;
  QMatrix4x4 localTransform;
  bool cropped = false;
};

 class ArtifactImageLayer:public ArtifactAbstract2DLayer {
 W_OBJECT(ArtifactImageLayer)
 private:
  class Impl;
  Impl* impl_;
  void rebuildDepthMesh();
 public:
  ArtifactImageLayer();
  ~ArtifactImageLayer();
  bool supportsReveal() const override { return true; }
  QImage toQImage() const;
  QImage getThumbnail(int width = 128, int height = 128) const override;
  const ArtifactCore::ImageF32x4_RGBA& currentFrameBuffer() const;
  bool hasCurrentFrameBuffer() const;
  bool hasTemporarySourceOverride() const;
  void setTemporarySourceOverride(const ArtifactCore::ImageF32x4_RGBA* buffer);

 protected:
  const ArtifactCore::ImageF32x4_RGBA* resolveLayerSourceOverride() const override;

 public:
  bool loadFromPath(const QString& path);
  // PSD/OIIO subimage index.  -1 keeps the default flattened image (subimage 0).
  void setPsdSubimageIndex(int index);
  int psdSubimageIndex() const;
  bool setImageSequence(const QStringList& framePaths, double frameRate);
  QStringList sequenceFramePaths() const;
  bool isImageSequence() const;
  double sequenceFrameRate() const;
  // Resolved source frame index currently held by the sequence cache. -1 when
  // no sequence frame is cached (used as a GPU texture cache key component).
  qint64 sequenceCachedFrameIndex() const;
  // Stable content identity for the currently decoded sequence frame. It
  // changes when a frame is replaced in place, even if its frame index stays
  // the same.
  qint64 sequenceCachedFrameContentKey() const;
  void refreshSequenceFrameForCurrentTime() const;
  QString sourcePath() const;
  void setInputInterpretation(const QString& colorSpace, const QString& transferFunction);
  QString inputColorSpace() const;
  QString inputTransferFunction() const;
  QUuid sourceAssetId() const;
  std::uint64_t sourceVersion() const;
  bool canShareSourceGpuTexture() const;
   bool sourceCropEnabled() const;
   // Whole-value read for VP/undo use. Writes go through the
   // sourceCrop.* property paths so clamping and keyframes stay consistent.
   SourceCrop sourceCrop() const;
   std::uint64_t sourceCropRevision() const;
   bool restoreSourceCropSnapshot(const QJsonObject& snapshot);
   QString sourceCropSignature() const;
  SourceCropDrawLayout sourceCropDrawLayout() const;
  void refreshAnimatedSourceCrop();
  bool localizeSourceIdentity();
  bool relinkSourceIdentityToShared();
  bool isSourceIdentityLocalized() const;
  QJsonObject toJson() const override;
  void fromJsonProperties(const QJsonObject& obj) override;
  void setFromQImage(const QImage& image);
  void setFromImageBuffer(const ArtifactCore::ImageF32x4_RGBA& image);
  void setDepthMap(const ArtifactCore::DepthMap& depthMap);
  bool setDepthMapPath(const QString& path);
  bool setDepthMapFromSourceImage();
  bool setDepthDisplacementEnabled(bool enabled);
  QString depthMapPath() const;
  void clearDepthMap();
  bool hasDepthMap() const;
  const ArtifactCore::Mesh& depthMesh() const;
  void setDepthMeshOptions(const ArtifactCore::DepthMeshOptions& options);
  ArtifactCore::DepthMeshOptions depthMeshOptions() const;
  bool applySegmentationMask(const ArtifactCore::DepthMap& mask,
                             float opacity = 1.0f);
  void setFromCvMat(const cv::Mat& mat);
  void setFromCvMat();
  void setFitToLayer(bool fit);
  bool fitToLayer() const;
  QRectF localBounds() const override;
  std::vector<ArtifactCore::PropertyGroup> getLayerPropertyGroups() const override;
  bool setLayerPropertyValue(const QString& propertyPath, const QVariant& value) override;

  void draw(ArtifactIRenderer* renderer) override;
  void draw(ArtifactIRenderer* renderer, float opacityOverride);
  void draw(ArtifactIRenderer* renderer, float opacityOverride,
            Diligent::ITextureView* baseColorTextureOverride);
 };

}
