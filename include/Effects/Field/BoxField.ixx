module;
#include <array>
export module Artifact.Effect.Field.Box;

import Artifact.Effect.Field;
import Property.Group;

export namespace Artifact {

    using namespace ArtifactCore;

    // ─────────────────────────────────────────────────────────
    // BoxField  –  直方体フォールオフ
    //
    //   center を中心に halfExtent で定義される直方体。
    //   内部は influence 1.0、falloff 距離でスムーズに減衰。
    //   Cinema 4D の Box Field に相当する。
    // ─────────────────────────────────────────────────────────

    class BoxField : public ArtifactAbstractField {
    private:
        std::array<float, 3> center_     = {0.0f, 0.0f, 0.0f};
        std::array<float, 3> halfExtent_ = {50.0f, 50.0f, 50.0f};
        float falloffWidth_              = 10.0f;

    public:
        BoxField();

        ~BoxField() override = default;

        // ── アクセサ ──
        std::array<float, 3> center() const { return center_; }
        void setCenter(const std::array<float, 3>& c) { center_ = c; }

        std::array<float, 3> halfExtent() const { return halfExtent_; }
        void setHalfExtent(const std::array<float, 3>& h);

        float falloffWidth() const { return falloffWidth_; }
        void setFalloffWidth(float w);

        // ── 評価 ──
        float evaluateAt(const std::array<float, 3>& worldPos) const override;

        FieldGPUData generateGPUData() const override;
    };

}
