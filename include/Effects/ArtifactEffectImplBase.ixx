module;
#include "../../../ArtifactCore/include/Define/DllExportMacro.hpp"
export module Artifact.Effect.ImplBase;




import Artifact.Effect.Context;
import Image.ImageF32x4RGBAWithCache;
import Image.ImageSurfaceView;
import Core.Parallel;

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

    // Unified CPU point processing skeleton: copies src to dst, then
    // visits every pixel exactly once with a typed RGBA/BGRA view
    // (channel-order agnostic). `function(x, y, pixel)` receives a
    // ColorFloat4Channels proxy whose r/g/b/a fields reference dst.
    // Returns false when dst has no mutable float surface (dst is
    // still the plain copy in that case, matching legacy behavior).
    template <typename Function>
    [[nodiscard]] bool applyCpuPointwise(
        const ImageF32x4RGBAWithCache& src,
        ImageF32x4RGBAWithCache& dst, Function&& function) {
        dst = src;
        float* pixels = dst.image().rgba32fData();
        if (!pixels) {
            return false;
        }
        const int width = dst.image().width();
        const int height = dst.image().height();
        return withMutableColorFloat4View(
            dst.image().surfaceView(), pixels, [&](auto& view) {
                ArtifactCore::Parallel::ForPixels(
                    0, height, width, height, [&](int y) {
                        auto row = view.row(y);
                        for (int x = 0; x < width; ++x) {
                            function(x, y, row[x]);
                        }
                    });
            });
    }

    // Row-oriented variant of applyCpuPointwise for kernels that need
    // whole-row context: `function(y, row, width, height)`.
    template <typename Function>
    [[nodiscard]] bool applyCpuRows(
        const ImageF32x4RGBAWithCache& src,
        ImageF32x4RGBAWithCache& dst, Function&& function) {
        dst = src;
        float* pixels = dst.image().rgba32fData();
        if (!pixels) {
            return false;
        }
        const int width = dst.image().width();
        const int height = dst.image().height();
        return withMutableColorFloat4View(
            dst.image().surfaceView(), pixels, [&](auto& view) {
                ArtifactCore::Parallel::ForPixels(
                    0, height, width, height, [&](int y) {
                        function(y, view.row(y), width, height);
                    });
            });
    }

    // CPUバックエンドの処理（OpenCVを使用）
    virtual void applyCPU(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst);

    // GPUバックエンドの処理（HLSLシェーダを使用）
    virtual void applyGPU(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst);

    // 初期化と解放
    virtual bool initialize() { return true; }
    virtual void release() {}
};

}
