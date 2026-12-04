module Artifact.Effect.ImplBase;

import Artifact.Effect.Context;
import Image.ImageF32x4RGBAWithCache;

namespace Artifact {

void ArtifactEffectImplBase::setContext(const EffectContext& context) {
    context_ = context;
}

void ArtifactEffectImplBase::applyCPU(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst) {
    // デフォルト実装: 未対応エフェクトは入力をそのまま通す。
    dst = src;
}

void ArtifactEffectImplBase::applyGPU(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst) {
    // GPU実装を持たないエフェクトはCPUの基準実装へフォールバックする。
    applyCPU(src, dst);
}

}
