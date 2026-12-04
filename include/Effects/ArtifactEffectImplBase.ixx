module;
#include "../../../ArtifactCore/include/Define/DllExportMacro.hpp"
export module Artifact.Effect.ImplBase;




import Artifact.Effect.Context;
import Image.ImageF32x4RGBAWithCache;

export namespace Artifact {

 using namespace ArtifactCore;

class LIBRARY_DLL_API ArtifactEffectImplBase {
protected:
    EffectContext context_;

public:
    ArtifactEffectImplBase() = default;
    virtual ~ArtifactEffectImplBase() = default;

    // コンテキストの設定
    void setContext(const EffectContext& context);

    // CPUバックエンドの処理（OpenCVを使用）
    virtual void applyCPU(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst);

    // GPUバックエンドの処理（HLSLシェーダを使用）
    virtual void applyGPU(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst);

    // 初期化と解放
    virtual bool initialize() { return true; }
    virtual void release() {}
};

}
