module;
#include <array>
export module Artifact.Effect.Field.Radial;

import Artifact.Effect.Field;
import Property.Group;

export namespace Artifact {

    using namespace ArtifactCore;

    // ─────────────────────────────────────────────────────────
    // RadialField  –  放射状フォールオフ（中心軸型）
    //
    //   指定された中心軸（center + axis方向）からの距離に基づき、
    //   円筒状に influence が減衰する。
    //   Cloner の Radial フィールドに相当する。
    // ─────────────────────────────────────────────────────────

    class RadialField : public ArtifactAbstractField {
    private:
        std::array<float, 3> center_ = {0.0f, 0.0f, 0.0f};
        std::array<float, 3> axis_   = {0.0f, 1.0f, 0.0f};  // Y-up
        float innerRadius_ = 0.0f;
        float outerRadius_ = 100.0f;

    public:
        RadialField();

        ~RadialField() override = default;

        // ── アクセサ ──
        std::array<float, 3> center() const { return center_; }
        void setCenter(const std::array<float, 3>& c);

        std::array<float, 3> axis() const { return axis_; }
        void setAxis(const std::array<float, 3>& a);

        float innerRadius() const { return innerRadius_; }
        void setInnerRadius(float r);

        float outerRadius() const { return outerRadius_; }
        void setOuterRadius(float r);

        // ── 評価 ──
        float evaluateAt(const std::array<float, 3>& worldPos) const override;

        FieldGPUData generateGPUData() const override;
    };

}
