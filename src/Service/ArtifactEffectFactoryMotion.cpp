module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Rasterizer.ChromaticAberration;
import Artifact.Effect.Rasterizer.DataMosh;
import Artifact.Effect.Rasterizer.Deflicker;
import Artifact.Effect.Rasterizer.DeBlink;
import Artifact.Effect.Rasterizer.LightTrails;
import Artifact.Effect.Rasterizer.MotionTrail;
import Artifact.Effect.Rasterizer.OpticalFlowBlur;
import Artifact.Effect.Rasterizer.PixelSort;
import Artifact.Effect.Rasterizer.PosterizeTime;
import Artifact.Effect.Rasterizer.SlitScan;
import Artifact.Effect.Rasterizer.Strobe;
import Artifact.Effect.Rasterizer.TimeWarp;
import Artifact.Effect.Rasterizer.VectorBlur;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createMotion(const QString& effectId) {
  if (effectId == QStringLiteral("chromatic_aberration")) {
   auto effect = std::make_unique<ChromaticAberrationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chromatic Aberration"));
   return effect;
  }
  if (effectId == QStringLiteral("data_mosh")) {
   auto effect = std::make_unique<DataMoshEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Data Mosh"));
   return effect;
  }
   if (effectId == QStringLiteral("deflicker")) {
    auto effect = std::make_unique<DeflickerEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("Deflicker"));
    return effect;
   }
   if (effectId == QStringLiteral("deblink")) {
    auto effect = std::make_unique<DeBlinkEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("DeBlink"));
    return effect;
   }
  if (effectId == QStringLiteral("light_trails")) {
   auto effect = std::make_unique<LightTrailsEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Light Trails"));
   return effect;
  }
  if (effectId == QStringLiteral("motion_trail")) {
   auto effect = std::make_unique<MotionTrailEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Motion Trail"));
   return effect;
  }
  if (effectId == QStringLiteral("optical_flow_blur")) {
   auto effect = std::make_unique<OpticalFlowBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Optical Flow Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("pixel_sort")) {
   auto effect = std::make_unique<PixelSortEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Pixel Sort"));
   return effect;
  }
  if (effectId == QStringLiteral("posterize_time")) {
   auto effect = std::make_unique<PosterizeTimeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Posterize Time"));
   return effect;
  }

  if (effectId == QStringLiteral("slit_scan")) {
   auto effect = std::make_unique<SlitScanEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Slit Scan"));
   return effect;
  }
  if (effectId == QStringLiteral("strobe")) {
   auto effect = std::make_unique<StrobeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Strobe"));
   return effect;
  }
  if (effectId == QStringLiteral("time_warp")) {
   auto effect = std::make_unique<TimeWarpEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Warp"));
   return effect;
  }
  if (effectId == QStringLiteral("vector_blur")) {
   auto effect = std::make_unique<VectorBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Vector Blur"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
