module;
#include <algorithm>
#include <array>
#include <cmath>
#include <QString>

module Artifact.Effect.Field.Linear;

import Artifact.Effect.Field;
import Utils.String.UniString;
import Property.Group;
import Property.Abstract;
import Memory.SharedPtr;

namespace Artifact {

    void LinearField::recalculate() const {
        direction_[0] = endPos_[0] - startPos_[0];
        direction_[1] = endPos_[1] - startPos_[1];
        direction_[2] = endPos_[2] - startPos_[2];
        length_ = std::sqrt(
            direction_[0] * direction_[0] +
            direction_[1] * direction_[1] +
            direction_[2] * direction_[2]
        );
        if (length_ > 0.0f) {
            direction_[0] /= length_;
            direction_[1] /= length_;
            direction_[2] /= length_;
        }
        dirty_ = false;
    }

    LinearField::LinearField()
        : ArtifactAbstractField(FieldType::Linear, UniString("Linear Field"))
    {
        auto smoothProp = ArtifactCore::makeShared<AbstractProperty>();
        smoothProp->setName("Smooth Interpolation");
        smoothProp->setType(PropertyType::Boolean);
        smoothProp->setValue(useSmoothstep_);
        properties_->addProperty(smoothProp);
    }

    void LinearField::setStartPos(const std::array<float, 3>& p) {
        for (int i = 0; i < 3; ++i) {
            startPos_[i] = std::isfinite(p[i]) ? p[i] : 0.0f;
        }
        dirty_ = true;
    }

    void LinearField::setEndPos(const std::array<float, 3>& p) {
        for (int i = 0; i < 3; ++i) {
            endPos_[i] = std::isfinite(p[i]) ? p[i] : 0.0f;
        }
        dirty_ = true;
    }

    float LinearField::evaluateAt(const std::array<float, 3>& worldPos) const {
        if (!std::isfinite(worldPos[0]) || !std::isfinite(worldPos[1]) || !std::isfinite(worldPos[2]))
            return 0.0f;
        if (dirty_) recalculate();
        if (length_ <= 0.0f) return 1.0f;

        // Project worldPos onto the start→end vector
        float dx = worldPos[0] - startPos_[0];
        float dy = worldPos[1] - startPos_[1];
        float dz = worldPos[2] - startPos_[2];
        float proj = dx * direction_[0] + dy * direction_[1] + dz * direction_[2];

        float t = proj / length_;
        if (!std::isfinite(t)) return 0.0f;
        t = std::clamp(t, 0.0f, 1.0f);

        // t = 0 → influence 1.0,  t = 1 → influence 0.0
        float influence = 1.0f - t;
        if (useSmoothstep_) {
            // Apply smoothstep for smoother transitions
            influence = influence * influence * (3.0f - 2.0f * influence);
        }
        return influence;
    }

    FieldGPUData LinearField::generateGPUData() const {
        if (dirty_) recalculate();
        FieldGPUData data;
        data.type = FieldType::Linear;
        data.values = {startPos_[0], startPos_[1], startPos_[2], 0.0f,
                       direction_[0], direction_[1], direction_[2], length_,
                       useSmoothstep_ ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f,
                       0.0f, 0.0f, 0.0f, 0.0f};
        return data;
    }

}
