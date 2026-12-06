module;
#include <cstddef>
#include <Graphics/InstanceData.h>
#include <QImage>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QString>
#include <QVariant>
#include <vector>

export module Artifact.Layers.GaussianSplat;

import Color.Float;
import Artifact.Layer.InitParams;
import Artifact.Layers.Abstract._2D;
import Artifact.Render.IRenderer;
import Property.Group;
import Image.ImageF32x4_RGBA;

export namespace Artifact {
using namespace ArtifactCore;

class ArtifactGaussianSplatLayer : public ArtifactAbstract2DLayer
{
private:
  class Impl;
  Impl* impl_;

public:
  ArtifactGaussianSplatLayer();
  ~ArtifactGaussianSplatLayer() override;

  QString sourcePath() const;
  void setSourcePath(const QString& path);
  int splatCount() const;
  QString loadError() const;

  float pointScale() const;
  void setPointScale(float value);

  // GPU billboard instances for drawMeshInstanced, sorted far-to-near
  // (painter's order for alpha blending). Transforms are world-space
  // camera-facing quads packed row-major for mul(float4, M), matching
  // InstanceData. Capped at kMaxBillboardInstances via even stride
  // subsampling. Exposed for testing; draw() consumes the same data.
  static constexpr std::size_t kMaxBillboardInstances = 4096;
  std::vector<ArtifactCore::InstanceData> buildBillboardInstances(
      const QMatrix4x4& viewMatrix) const;

  QJsonObject toJson() const override;
  void fromJsonProperties(const QJsonObject& obj) override;
  std::vector<ArtifactCore::PropertyGroup> getLayerPropertyGroups() const override;
  bool setLayerPropertyValue(const QString& propertyPath, const QVariant& value) override;

  void draw(ArtifactIRenderer* renderer) override;
  QImage toQImage() const;
  QImage getThumbnail(int width = 128, int height = 128) const override;

protected:
  const ArtifactCore::ImageF32x4_RGBA* resolveLayerSourceOverride() const override;

private:
  const ArtifactCore::ImageF32x4_RGBA* rasterize() const;
};

} // namespace Artifact
