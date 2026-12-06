module;
#include <memory>
#include <QString>

module Artifact.Service.Effect;

import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Artifact.Effect.Rasterizer.Echo;
import Artifact.Effect.Rasterizer.Ghost;
import Artifact.Effect.Rasterizer.Feedback;
import Artifact.Effect.Rasterizer.FrameAccumulation;
import Artifact.Effect.Rasterizer.FrameBlend;
import Artifact.Effect.Rasterizer.FrameAverage;
import Artifact.Effect.Rasterizer.FreezeFrame;
import Artifact.Effect.Rasterizer.TemporalDenoise;
import Artifact.Effect.Rasterizer.TemporalMedian;
import Artifact.Effect.Rasterizer.TemporalSmear;
import Artifact.Effect.Rasterizer.TimeBlur;
import Artifact.Effect.Rasterizer.TrailFade;

namespace Artifact {
using namespace ArtifactCore;
namespace EffectFactoryDetail {
std::unique_ptr<ArtifactAbstractEffect> createTemporal(const QString& effectId) {
  if (effectId == QStringLiteral("echo") ||
      effectId == QStringLiteral("Effect.Rasterizer.Echo")) {
   auto effect = std::make_unique<EchoEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Echo / Afterimage"));
   return effect;
  }
  if (effectId == QStringLiteral("ghost") ||
      effectId == QStringLiteral("Effect.Rasterizer.Ghost")) {
   auto effect = std::make_unique<GhostEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Ghost"));
   return effect;
  }
  if (effectId == QStringLiteral("feedback") ||
      effectId == QStringLiteral("Effect.Rasterizer.Feedback")) {
   auto effect = std::make_unique<FeedbackEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Feedback"));
   return effect;
  }
  if (effectId == QStringLiteral("frame_accumulation") ||
      effectId == QStringLiteral("Effect.Rasterizer.FrameAccumulation")) {
   auto effect = std::make_unique<FrameAccumulationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Frame Accumulation"));
   return effect;
  }
  if (effectId == QStringLiteral("frame_blend") ||
      effectId == QStringLiteral("Effect.Rasterizer.FrameBlend")) {
   auto effect = std::make_unique<FrameBlendEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Frame Blend"));
   return effect;
  }
  if (effectId == QStringLiteral("frame_average") ||
      effectId == QStringLiteral("Effect.Rasterizer.FrameAverage")) {
   auto effect = std::make_unique<FrameAverageEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Frame Average"));
   return effect;
  }
  if (effectId == QStringLiteral("freeze_frame") ||
      effectId == QStringLiteral("Effect.Rasterizer.FreezeFrame")) {
   auto effect = std::make_unique<FreezeFrameEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Freeze Frame"));
   return effect;
  }
  if (effectId == QStringLiteral("temporal_denoise") ||
      effectId == QStringLiteral("Effect.Rasterizer.TemporalDenoise")) {
   auto effect = std::make_unique<TemporalDenoiseEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Temporal Denoise"));
   return effect;
  }
  if (effectId == QStringLiteral("temporal_median") ||
      effectId == QStringLiteral("Effect.Rasterizer.TemporalMedian")) {
   auto effect = std::make_unique<TemporalMedianEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Temporal Median"));
   return effect;
  }
  if (effectId == QStringLiteral("temporal_smear") ||
      effectId == QStringLiteral("Effect.Rasterizer.TemporalSmear")) {
   auto effect = std::make_unique<TemporalSmearEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Temporal Smear"));
   return effect;
  }
  if (effectId == QStringLiteral("time_blur") ||
      effectId == QStringLiteral("Effect.Rasterizer.TimeBlur")) {
   auto effect = std::make_unique<TimeBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("trail_fade") ||
      effectId == QStringLiteral("Effect.Rasterizer.TrailFade")) {
   auto effect = std::make_unique<TrailFadeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Trail Fade"));
   return effect;
  }
  return {};
}
} // namespace EffectFactoryDetail
} // namespace Artifact
