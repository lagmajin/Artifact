module;
#include <algorithm>
#include <array>
#include <cmath>
#include <QString>

module Artifact.Effect.Field.Box;

import Artifact.Effect.Field;
import Utils.String.UniString;
import Property.Group;
import Property.Abstract;
import Memory.SharedPtr;

namespace Artifact {

    BoxField::BoxField()
        : ArtifactAbstractField(FieldType::Box, UniString("Box Field"))
    {
        auto widthProp = ArtifactCore::makeShared<AbstractProperty>();
        widthProp->setName("Width");
        widthProp->setType(PropertyType::Float);
        widthProp->setValue(halfExtent_[0] * 2.0f);
        properties_->addProperty(widthProp);

        auto heightProp = ArtifactCore::makeShared<AbstractProperty>();
        heightProp->setName("Height");
        heightProp->setType(PropertyType::Float);
        heightProp->setValue(halfExtent_[1] * 2.0f);
        properties_->addProperty(heightProp);

        auto depthProp = ArtifactCore::makeShared<AbstractProperty>();
        depthProp->setName("Depth");
        depthProp->setType(PropertyType::Float);
        depthProp->setValue(halfExtent_[2] * 2.0f);
        properties_->addProperty(depthProp);

        auto falloffProp = ArtifactCore::makeShared<AbstractProperty>();
        falloffProp->setName("Falloff Width");
        falloffProp->setType(PropertyType::Float);
        falloffProp->setValue(falloffWidth_);
        properties_->addProperty(falloffProp);
    }

    void BoxField::setHalfExtent(const std::array<float, 3>& h) {
        for (int i = 0; i < 3; ++i) {
            halfExtent_[i] = std::isfinite(h[i]) ? std::max(0.0f, h[i]) : 0.0f;
        }
    }

    void BoxField::setFalloffWidth(float w) {
        falloffWidth_ = std::isfinite(w) ? std::max(0.0f, w) : 0.0f;
    }

    float BoxField::evaluateAt(const std::array<float, 3>& worldPos) const {
        if (!std::isfinite(worldPos[0]) || !std::isfinite(worldPos[1]) || !std::isfinite(worldPos[2]))
            return 0.0f;
        // SDF (Signed Distance Field) approach for axis-aligned box
        float dx = std::max(0.0f, std::abs(worldPos[0] - center_[0]) - halfExtent_[0]);
        float dy = std::max(0.0f, std::abs(worldPos[1] - center_[1]) - halfExtent_[1]);
        float dz = std::max(0.0f, std::abs(worldPos[2] - center_[2]) - halfExtent_[2]);
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(dist)) return 0.0f;

        if (dist <= 0.0f) {
            return 1.0f;
        }
        if (falloffWidth_ <= 0.0f || dist >= falloffWidth_) {
            return 0.0f;
        }
        float t = dist / falloffWidth_;
        return 1.0f - (t * t * (3.0f - 2.0f * t));
    }

    FieldGPUData BoxField::generateGPUData() const {
        FieldGPUData data;
        data.type = FieldType::Box;
        data.values = {center_[0], center_[1], center_[2], 0.0f,
                       halfExtent_[0], halfExtent_[1], halfExtent_[2], falloffWidth_,
                       0.0f, 0.0f, 0.0f, 0.0f,
                       0.0f, 0.0f, 0.0f, 0.0f};
        return data;
    }

}
