module;
#include <QDebug>
#include <QString>

module Artifact.Layer.Factory;

import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Type;
import Memory.SharedPtr;
import Artifact.Layer.Null;
import Artifact.Layers.SolidImage;
import Artifact.Layers.GaussianSplat;
import Artifact.Layer.Image;
import Artifact.Layer.AdjustableLayer;
import Artifact.Layer.Text;
import Artifact.Layer.Shape;
import Artifact.Layer.Svg;
import Animation.Transform3D;
import Time.Rational;

namespace Artifact {

ArtifactAbstractLayerPtr createLayerFactoryVisualTypes(
    const ArtifactLayerInitParams& params) noexcept {
  ArtifactAbstractLayerPtr ptr;
  switch (params.layerType()) {
  case LayerType::Null:
   ptr = ArtifactCore::makeShared<ArtifactNullLayer>();
   break;
  case LayerType::Solid: {
    auto solidLayer = ArtifactCore::makeShared<ArtifactSolidImageLayer>();
   if (auto* solidParams = dynamic_cast<const ArtifactSolidLayerInitParams*>(&params)) {
    solidLayer->setSize(solidParams->width(), solidParams->height());
    solidLayer->setPixelAspectRatio(solidParams->pixelAspectRatio());
    solidLayer->setSourceItemId(solidParams->sourceItemId());
    solidLayer->setColor(solidParams->color());
    solidLayer->setFillType(solidParams->fillType());
    solidLayer->setGradientStartColor(solidParams->gradientStartColor());
    solidLayer->setGradientEndColor(solidParams->gradientEndColor());
    solidLayer->setGradientAngleDegrees(solidParams->gradientAngleDegrees());
    solidLayer->setGradientReverse(solidParams->gradientReverse());
    solidLayer->setGradientCenterX(solidParams->gradientCenterX());
    solidLayer->setGradientCenterY(solidParams->gradientCenterY());
    solidLayer->setGradientScale(solidParams->gradientScale());
    solidLayer->setGradientOffset(solidParams->gradientOffset());

    // Match an AE solid's initial transform: its Anchor Point is centred,
    // while Position is offset by the same amount so the new layer keeps its
    // existing top-left placement in the composition.
    const float anchorX = static_cast<float>(solidParams->width()) * 0.5f;
    const float anchorY = static_cast<float>(solidParams->height()) * 0.5f;
    auto &transform = solidLayer->transform3D();
    transform.setInitialPosition(ArtifactCore::RationalTime(0, 1), anchorX,
                                 anchorY);
    // Keep random-access transform evaluation (used by motion paths) in sync
    // with the initial transform state.
    transform.setCurrentPosition(anchorX, anchorY);
    transform.setCurrentAnchor(anchorX, anchorY);
   } else {
    solidLayer->setSize(1920, 1080);
   }
   ptr = solidLayer;
   break;
  }
  case LayerType::GaussianSplat: {
    auto splatLayer = ArtifactCore::makeShared<ArtifactGaussianSplatLayer>();
    if (auto* splatParams = dynamic_cast<const ArtifactGaussianSplatLayerInitParams*>(&params)) {
      splatLayer->setSourcePath(splatParams->sourcePath());
    }
    ptr = splatLayer;
    break;
  }
  case LayerType::Image:
   ptr = ArtifactCore::makeShared<ArtifactImageLayer>();
   if (ptr) {
    // 画像パラメータからパスを取得して読み込み
    if (auto* imageParams = dynamic_cast<const ArtifactImageInitParams*>(&params)) {
     auto* imageLayer = static_cast<ArtifactImageLayer*>(ptr.get());
     imageLayer->setPsdSubimageIndex(imageParams->psdSubimageIndex());
     imageLayer->setInputInterpretation(imageParams->inputColorSpace(),
                                        imageParams->inputTransferFunction());
     const QStringList sequencePaths = imageParams->sequencePaths();
     if (sequencePaths.size() > 1) {
      // 連番シーケンスは代表フレーム読み込み＋シーケンス関係の保持
      imageLayer->setImageSequence(sequencePaths, imageParams->sequenceFrameRate());
     } else {
      const QString path = imageParams->imagePath().isEmpty() &&
              sequencePaths.size() == 1
          ? sequencePaths.front()
          : imageParams->imagePath();
      if (!path.isEmpty()) {
       imageLayer->loadFromPath(path);
      }
     }
    }
   }
   break;
  case LayerType::Adjustment:
   ptr = ArtifactCore::makeShared<ArtifactAdjustableLayer>();
   break;
  case LayerType::Text:
   ptr = ArtifactCore::makeShared<ArtifactTextLayer>();
   break;
  case LayerType::Shape: {
   if (auto* svgParams = dynamic_cast<const ArtifactSvgInitParams*>(&params)) {
     auto svgLayer = ArtifactCore::makeShared<ArtifactSvgLayer>();
    const QString path = svgParams->svgPath();
    if (path.isEmpty() || !svgLayer->loadFromPath(path)) {
     qWarning() << "[ArtifactLayerFactory] Failed to create SVG layer from path:" << path;
     break;
    }
     ptr = svgLayer;
   } else {
     ptr = ArtifactCore::makeShared<ArtifactShapeLayer>();
   }
   break;
  }
  default:
    break;
  }
  return ptr;
}

} // namespace Artifact
