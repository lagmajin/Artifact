module;
#include <array>
export module Artifact.Effect.Field.Linear;

import Artifact.Effect.Field;
import Property.Group;

export namespace Artifact {

    using namespace ArtifactCore;

    // ─────────────────────────────────────────────────────────
    // LinearField  –  線形勾配フォールオフ
    //
    //   2つの平面 (startPos → endPos) の間で
    //   influence を 1.0 → 0.0 にリニアまたは smoothstep で減衰する。
    //   方向ベクトルは start→end の法線として自動計算される。
    // ─────────────────────────────────────────────────────────

    class LinearField : public ArtifactAbstractField {
    private:
        std::array<float, 3> startPos_ = {0.0f, 0.0f, 0.0f};
        std::array<float, 3> endPos_   = {0.0f, 100.0f, 0.0f};
        bool useSmoothstep_            = true;

        // 内部キャッシュ
        mutable std::array<float, 3> direction_{};
        mutable float length_ = 0.0f;
        mutable bool  dirty_  = true;

        void recalculate() const;

    public:
        LinearField();

        ~LinearField() override = default;

        // ── アクセサ ──
        std::array<float, 3> startPos() const { return startPos_; }
        void setStartPos(const std::array<float, 3>& p);

        std::array<float, 3> endPos() const { return endPos_; }
        void setEndPos(const std::array<float, 3>& p);

        bool useSmoothstep() const { return useSmoothstep_; }
        void setUseSmoothstep(bool s) { useSmoothstep_ = s; }

        // ── 評価 ──
        float evaluateAt(const std::array<float, 3>& worldPos) const override;

        FieldGPUData generateGPUData() const override;
    };

}
