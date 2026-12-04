module;
#include <algorithm>
#include <array>
#include <cmath>
#include <QString>

module Artifact.Effect.Field.Radial;

import Artifact.Effect.Field;
import Utils.String.UniString;
import Property.Group;
import Property.Abstract;
import Memory.SharedPtr;

namespace Artifact {

    RadialField::RadialField()
        : ArtifactAbstractField(FieldType::Radial, UniString("Radial Field"))
    {
        auto innerProp = ArtifactCore::makeShared<AbstractProperty>();
        innerProp->setName("Inner Radius");
        innerProp->setType(PropertyType::Float);
        innerProp->setValue(innerRadius_);
        properties_->addProperty(innerProp);

        auto outerProp = ArtifactCore::makeShared<AbstractProperty>();
        outerProp->setName("Outer Radius");
        outerProp->setType(PropertyType::Float);
        outerProp->setValue(outerRadius_);
        properties_->addProperty(outerProp);
    }

    void RadialField::setCenter(const std::array<float, 3>& c) {
        for (int i = 0; i < 3; ++i) {
            center_[i] = std::isfinite(c[i]) ? c[i] : 0.0f;
        }
    }

    void RadialField::setAxis(const std::array<float, 3>& a) {
        for (int i = 0; i < 3; ++i) {
            axis_[i] = std::isfinite(a[i]) ? a[i] : 0.0f;
        }
    }

    void RadialField::setInnerRadius(float r) {
        innerRadius_ = std::isfinite(r) ? std::max(0.0f, r) : 0.0f;
    }

    void RadialField::setOuterRadius(float r) {
        outerRadius_ = std::isfinite(r) ? std::max(0.0f, r) : 0.0f;
    }

    float RadialField::evaluateAt(const std::array<float, 3>& worldPos) const {
        if (!std::isfinite(worldPos[0]) || !std::isfinite(worldPos[1]) || !std::isfinite(worldPos[2]))
            return 0.0f;
        // Compute vector from center to worldPos
        float dx = worldPos[0] - center_[0];
        float dy = worldPos[1] - center_[1];
        float dz = worldPos[2] - center_[2];

        // Axis normalization
        float axLen = std::sqrt(axis_[0]*axis_[0] + axis_[1]*axis_[1] + axis_[2]*axis_[2]);
        if (axLen <= 0.0f) return 1.0f;

        float axNx = axis_[0] / axLen;
        float axNy = axis_[1] / axLen;
        float axNz = axis_[2] / axLen;

        // Project d onto axis → remove axis component to get perpendicular distance
        float dot = dx * axNx + dy * axNy + dz * axNz;
        float px = dx - dot * axNx;
        float py = dy - dot * axNy;
        float pz = dz - dot * axNz;
        float perpDist = std::sqrt(px*px + py*py + pz*pz);
        if (!std::isfinite(perpDist)) return 0.0f;

        if (perpDist <= innerRadius_) {
            return 1.0f;
        }
        if (outerRadius_ <= innerRadius_ || perpDist >= outerRadius_) {
            return 0.0f;
        }
        float t = (perpDist - innerRadius_) / (outerRadius_ - innerRadius_);
        return 1.0f - (t * t * (3.0f - 2.0f * t));
    }

    FieldGPUData RadialField::generateGPUData() const {
        FieldGPUData data;
        data.type = FieldType::Radial;
        data.values = {center_[0], center_[1], center_[2], 0.0f,
                       axis_[0], axis_[1], axis_[2], 0.0f,
                       innerRadius_, outerRadius_, 0.0f, 0.0f,
                       0.0f, 0.0f, 0.0f, 0.0f};
        return data;
    }

}
