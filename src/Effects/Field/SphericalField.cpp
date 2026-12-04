module;
#include <algorithm>
#include <array>
#include <cmath>
#include <QString>

module Artifact.Effect.Field.Spherical;

import Artifact.Effect.Field;
import Utils.String.UniString;
import Property.Group;
import Property.Abstract;
import Memory.SharedPtr;

namespace Artifact {

    SphericalField::SphericalField()
        : ArtifactAbstractField(FieldType::Spherical, UniString("Spherical Field"))
    {
        // Properties の初期設定
        auto radiusProp = ArtifactCore::makeShared<AbstractProperty>();
        radiusProp->setName("Radius");
        radiusProp->setType(PropertyType::Float);
        radiusProp->setValue(radius_);
        properties_->addProperty(radiusProp);

        auto falloffProp = ArtifactCore::makeShared<AbstractProperty>();
        falloffProp->setName("Falloff Width");
        falloffProp->setType(PropertyType::Float);
        falloffProp->setValue(falloffWidth_);
        properties_->addProperty(falloffProp);
    }

    void SphericalField::setCenter(const std::array<float, 3>& c) {
        for (int i = 0; i < 3; ++i) {
            center_[i] = std::isfinite(c[i]) ? c[i] : 0.0f;
        }
    }

    void SphericalField::setRadius(float r) {
        radius_ = std::isfinite(r) ? std::max(0.0f, r) : 0.0f;
    }

    void SphericalField::setFalloffWidth(float w) {
        falloffWidth_ = std::isfinite(w) ? std::max(0.0f, w) : 0.0f;
    }

    float SphericalField::evaluateAt(const std::array<float, 3>& worldPos) const {
        if (!std::isfinite(worldPos[0]) || !std::isfinite(worldPos[1]) || !std::isfinite(worldPos[2]))
            return 0.0f;
        float dx = worldPos[0] - center_[0];
        float dy = worldPos[1] - center_[1];
        float dz = worldPos[2] - center_[2];
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(dist)) return 0.0f;

        if (dist <= radius_) {
            return 1.0f;
        }
        if (falloffWidth_ <= 0.0f || dist >= radius_ + falloffWidth_) {
            return 0.0f;
        }
        // Smooth hermite interpolation in the falloff zone
        float t = (dist - radius_) / falloffWidth_;
        return 1.0f - (t * t * (3.0f - 2.0f * t));  // smoothstep(0, 1, t) inverted
    }

    FieldGPUData SphericalField::generateGPUData() const {
        FieldGPUData data;
        data.type = FieldType::Spherical;
        data.values = {center_[0], center_[1], center_[2], radius_,
                       falloffWidth_, 0.0f, 0.0f, 0.0f,
                       0.0f, 0.0f, 0.0f, 0.0f,
                       0.0f, 0.0f, 0.0f, 0.0f};
        return data;
    }

}
