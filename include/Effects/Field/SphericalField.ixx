module;
#include <array>
export module Artifact.Effect.Field.Spherical;

import Artifact.Effect.Field;
import Property.Group;

export namespace Artifact {

    using namespace ArtifactCore;

    // ─────────────────────────────────────────────────────────
    // SphericalField  –  球体フォールオフ
    //
    //   center を中心に radius の半径を持つ球体。
    //   球体内部は influence 1.0、外部は 0.0、
    //   falloffWidth の範囲でスムーズに減衰する。
    // ─────────────────────────────────────────────────────────

    class SphericalField : public ArtifactAbstractField {
    private:
        std::array<float, 3> center_   = {0.0f, 0.0f, 0.0f};
        float radius_                  = 100.0f;
        float falloffWidth_            = 20.0f;   // 球面からの減衰幅

    public:
        SphericalField();

        ~SphericalField() override = default;

        // ── アクセサ ──
        std::array<float, 3> center() const { return center_; }
        void setCenter(const std::array<float, 3>& c);

        float radius() const { return radius_; }
        void setRadius(float r);

        float falloffWidth() const { return falloffWidth_; }
        void setFalloffWidth(float w);

        // ── 評価 ──
        float evaluateAt(const std::array<float, 3>& worldPos) const override;

        FieldGPUData generateGPUData() const override;
    };

}
