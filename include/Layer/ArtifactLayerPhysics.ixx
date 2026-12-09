module;
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <QJsonObject>
export module Artifact.Layer.Physics;

import Core.ArtifactMath;
import Animation.Value;

export namespace Artifact {
    enum class PhysicsSolverKind : std::uint8_t {
        Disabled = 0,
        RigidBody2D = 1,
        SoftBody2D = 2,
        Fluid2D = 3,
        Mpm2D = 4,
        Cloth3D = 5,
        RigidBody3D = 6,
    };

    enum class Physics3DBodyMode : std::uint8_t {
        Dynamic = 0,
        Static = 1,
        Kinematic = 2,
    };

    // Authoring-time contract shared by all layer-owned simulation kinds.
    // Solver-specific controls remain on their owning component; these fields
    // define when and how a solver participates in the composition timeline.
    struct PhysicsAuthoringSettings {
        PhysicsSolverKind solverKind = PhysicsSolverKind::Disabled;
        Physics3DBodyMode rigidBody3DMode = Physics3DBodyMode::Dynamic;
        std::int64_t startFrame = 0;
        float fixedTimeStep = 1.0f / 60.0f;
        int maxSubsteps = 8;
        bool cacheEnabled = true;
        int maxCachedFrames = 480;
        float worldScale = 1.0f;

        QJsonObject toJson() const {
            QJsonObject obj;
            obj["solverKind"] = static_cast<int>(solverKind);
            obj["rigidBody3DMode"] = static_cast<int>(rigidBody3DMode);
            obj["startFrame"] = static_cast<qint64>(startFrame);
            obj["fixedTimeStep"] = static_cast<double>(fixedTimeStep);
            obj["maxSubsteps"] = maxSubsteps;
            obj["cacheEnabled"] = cacheEnabled;
            obj["maxCachedFrames"] = maxCachedFrames;
            obj["worldScale"] = static_cast<double>(worldScale);
            return obj;
        }

        void fromJson(const QJsonObject& obj) {
            solverKind = static_cast<PhysicsSolverKind>(ArtifactCore::artifactClamp(
                obj.value("solverKind").toInt(static_cast<int>(solverKind)),
                static_cast<int>(PhysicsSolverKind::Disabled),
                static_cast<int>(PhysicsSolverKind::RigidBody3D)));
            rigidBody3DMode = static_cast<Physics3DBodyMode>(
                ArtifactCore::artifactClamp(
                    obj.value("rigidBody3DMode")
                        .toInt(static_cast<int>(rigidBody3DMode)),
                    static_cast<int>(Physics3DBodyMode::Dynamic),
                    static_cast<int>(Physics3DBodyMode::Kinematic)));
            startFrame = obj.value("startFrame").toInteger(startFrame);
            fixedTimeStep = static_cast<float>(ArtifactCore::artifactClamp(
                obj.value("fixedTimeStep").toDouble(fixedTimeStep),
                1.0 / 1000.0, 1.0 / 15.0));
            maxSubsteps = ArtifactCore::artifactClamp(obj.value("maxSubsteps").toInt(maxSubsteps), 1, 64);
            cacheEnabled = obj.value("cacheEnabled").toBool(cacheEnabled);
            maxCachedFrames = ArtifactCore::artifactClamp(
                obj.value("maxCachedFrames").toInt(maxCachedFrames), 1, 100000);
            worldScale = static_cast<float>(ArtifactCore::artifactClamp(
                obj.value("worldScale").toDouble(worldScale), 0.0001, 1000000.0));
        }
    };

    struct LayerPhysicsSettings {
        PhysicsAuthoringSettings authoring;
        bool enabled = false;
        float stiffness = 120.0f;
        float damping = 12.0f;
        float followThroughGain = 0.5f;
        float gravityY = 980.0f; // px/s^2, positive Y falls downward in composition space.
        float linearDamping = 0.0f;
        float angularDamping = 0.02f;
        float gravityScale = 1.0f;
        // Directional force for Box2D-backed collision layers.  When a live
        // composition field targets this layer, its evaluated weight masks the
        // force at the body's current canvas position.
        bool windEnabled = false;
        float windX = 1.0f;
        float windY = 0.0f;
        float windStrength = 0.0f;
        float windTorque = 0.0f;
        int fallProfile = 0; // 0=Custom, 1=Light, 2=Normal, 3=Heavy, 4=Floaty
        bool collisionEnabled = false;
        float floorY = 1080.0f;
        float restitution = 0.25f;
        float rigidBody3DFriction = 0.7f;
        float rigidBody3DRestitution = 0.0f;
        float rigidBody3DDensity = 1.0f;
        float rigidBody3DLinearDamping = 0.0f;
        float rigidBody3DAngularDamping = 0.02f;
        float rigidBody3DGravityFactor = 1.0f;
        bool rigidBody3DContinuousCollisionDetection = false;
        std::uint8_t rigidBody3DCollisionLayer = 0;
        std::uint16_t rigidBody3DCollisionMask = 0xFFFF;
        bool rigidBody3DSensor = false;
        
        // Wiggle (Self-driven motion)
        float wiggleFreq = 0.0f; // Hz
        float wiggleAmp = 0.0f;  // px/deg/scale

        QJsonObject toJson() const {
            QJsonObject obj;
            obj["authoring"] = authoring.toJson();
            obj["enabled"] = enabled;
            obj["stiffness"] = static_cast<double>(stiffness);
            obj["damping"] = static_cast<double>(damping);
            obj["followThroughGain"] = static_cast<double>(followThroughGain);
            obj["gravityY"] = static_cast<double>(gravityY);
            obj["linearDamping"] = static_cast<double>(linearDamping);
            obj["angularDamping"] = static_cast<double>(angularDamping);
            obj["gravityScale"] = static_cast<double>(gravityScale);
            obj["windEnabled"] = windEnabled;
            obj["windX"] = static_cast<double>(windX);
            obj["windY"] = static_cast<double>(windY);
            obj["windStrength"] = static_cast<double>(windStrength);
            obj["windTorque"] = static_cast<double>(windTorque);
            obj["fallProfile"] = fallProfile;
            obj["collisionEnabled"] = collisionEnabled;
            obj["floorY"] = static_cast<double>(floorY);
            obj["restitution"] = static_cast<double>(restitution);
            obj["rigidBody3DFriction"] =
                static_cast<double>(rigidBody3DFriction);
            obj["rigidBody3DRestitution"] =
                static_cast<double>(rigidBody3DRestitution);
            obj["rigidBody3DDensity"] =
                static_cast<double>(rigidBody3DDensity);
            obj["rigidBody3DLinearDamping"] =
                static_cast<double>(rigidBody3DLinearDamping);
            obj["rigidBody3DAngularDamping"] =
                static_cast<double>(rigidBody3DAngularDamping);
            obj["rigidBody3DGravityFactor"] =
                static_cast<double>(rigidBody3DGravityFactor);
            obj["rigidBody3DContinuousCollisionDetection"] =
                rigidBody3DContinuousCollisionDetection;
            obj["rigidBody3DCollisionLayer"] =
                static_cast<int>(rigidBody3DCollisionLayer);
            obj["rigidBody3DCollisionMask"] =
                static_cast<int>(rigidBody3DCollisionMask);
            obj["rigidBody3DSensor"] = rigidBody3DSensor;
            obj["wiggleFreq"] = static_cast<double>(wiggleFreq);
            obj["wiggleAmp"] = static_cast<double>(wiggleAmp);
            return obj;
        }

        void fromJson(const QJsonObject& obj) {
            if (obj.contains("authoring") && obj.value("authoring").isObject()) {
                authoring.fromJson(obj.value("authoring").toObject());
            }
            enabled = obj["enabled"].toBool(false);
            stiffness = static_cast<float>(obj["stiffness"].toDouble(120.0));
            damping = static_cast<float>(obj["damping"].toDouble(12.0));
            followThroughGain = static_cast<float>(obj["followThroughGain"].toDouble(0.5));
            gravityY = static_cast<float>(obj["gravityY"].toDouble(980.0));
            linearDamping = static_cast<float>(obj["linearDamping"].toDouble(0.0));
            angularDamping = static_cast<float>(obj["angularDamping"].toDouble(0.02));
            gravityScale = static_cast<float>(obj["gravityScale"].toDouble(1.0));
            windEnabled = obj["windEnabled"].toBool(false);
            windX = static_cast<float>(obj["windX"].toDouble(1.0));
            windY = static_cast<float>(obj["windY"].toDouble(0.0));
            windStrength = static_cast<float>(obj["windStrength"].toDouble(0.0));
            windTorque = static_cast<float>(obj["windTorque"].toDouble(0.0));
            fallProfile = ArtifactCore::artifactClamp(obj["fallProfile"].toInt(0), 0, 4);
            collisionEnabled = obj["collisionEnabled"].toBool(false);
            floorY = static_cast<float>(obj["floorY"].toDouble(1080.0));
            restitution = static_cast<float>(
                obj["restitution"].toDouble(0.25));
            double rigidBody3DFrictionValue =
                obj.value("rigidBody3DFriction").toDouble(0.7);
            if (!std::isfinite(rigidBody3DFrictionValue)) {
                rigidBody3DFrictionValue = 0.7;
            }
            rigidBody3DFriction = static_cast<float>(
                std::clamp(rigidBody3DFrictionValue, 0.0, 1.0));
            double rigidBody3DRestitutionValue =
                obj.value("rigidBody3DRestitution").toDouble(0.0);
            if (!std::isfinite(rigidBody3DRestitutionValue)) {
                rigidBody3DRestitutionValue = 0.0;
            }
            rigidBody3DRestitution = static_cast<float>(
                std::clamp(rigidBody3DRestitutionValue, 0.0, 1.0));
            double rigidBody3DDensityValue =
                obj.value("rigidBody3DDensity").toDouble(1.0);
            if (!std::isfinite(rigidBody3DDensityValue)) {
                rigidBody3DDensityValue = 1.0;
            }
            rigidBody3DDensity = static_cast<float>(
                std::clamp(rigidBody3DDensityValue, 1.0, 10000.0));
            double rigidBody3DLinearDampingValue =
                obj.value("rigidBody3DLinearDamping").toDouble(0.0);
            if (!std::isfinite(rigidBody3DLinearDampingValue)) {
                rigidBody3DLinearDampingValue = 0.0;
            }
            rigidBody3DLinearDamping = static_cast<float>(
                std::clamp(rigidBody3DLinearDampingValue, 0.0, 1.0));
            double rigidBody3DAngularDampingValue =
                obj.value("rigidBody3DAngularDamping").toDouble(0.02);
            if (!std::isfinite(rigidBody3DAngularDampingValue)) {
                rigidBody3DAngularDampingValue = 0.02;
            }
            rigidBody3DAngularDamping = static_cast<float>(
                std::clamp(rigidBody3DAngularDampingValue, 0.0, 1.0));
            double rigidBody3DGravityFactorValue =
                obj.value("rigidBody3DGravityFactor").toDouble(1.0);
            if (!std::isfinite(rigidBody3DGravityFactorValue)) {
                rigidBody3DGravityFactorValue = 1.0;
            }
            rigidBody3DGravityFactor = static_cast<float>(
                std::clamp(rigidBody3DGravityFactorValue, 0.0, 2.0));
            rigidBody3DContinuousCollisionDetection =
                obj.value("rigidBody3DContinuousCollisionDetection")
                    .toBool(false);
            rigidBody3DCollisionLayer = static_cast<std::uint8_t>(
                std::clamp(obj.value("rigidBody3DCollisionLayer").toInt(0),
                           0, 15));
            rigidBody3DCollisionMask = static_cast<std::uint16_t>(
                std::clamp(obj.value("rigidBody3DCollisionMask")
                               .toInt(0xFFFF),
                           0, 0xFFFF));
            rigidBody3DSensor = obj.value("rigidBody3DSensor").toBool(false);
            wiggleFreq = static_cast<float>(obj["wiggleFreq"].toDouble(0.0));
            wiggleAmp = static_cast<float>(obj["wiggleAmp"].toDouble(0.0));
        }
    };

    struct LayerPhysicsFrameInput {
        double positionX = 0.0;
        double positionY = 0.0;
        double rotation = 0.0;
        double previousPositionX = 0.0;
        double previousPositionY = 0.0;
        double previousRotation = 0.0;
        double frameTimeSeconds = 0.0;
        double framesPerSecond = 30.0;
        std::int64_t frame = 0;
    };

    struct LayerPhysicsFrameOutput {
        double positionX = 0.0;
        double positionY = 0.0;
        double rotation = 0.0;
        bool collided = false;
        float collisionSpeed = 0.0f;
    };

    class PhysicsLayerComponent {
    public:
        LayerPhysicsSettings& settings() { return settings_; }
        const LayerPhysicsSettings& settings() const { return settings_; }
        PhysicsAuthoringSettings& authoring() { return settings_.authoring; }
        const PhysicsAuthoringSettings& authoring() const {
            return settings_.authoring;
        }

        bool enabled() const { return settings_.enabled; }
        void setEnabled(bool enabled) {
            if (settings_.enabled == enabled) {
                return;
            }
            settings_.enabled = enabled;
            reset();
        }

        void reset() const {
            springX_ = {};
            springY_ = {};
            springRot_ = {};
            dynamicOffsetY_ = 0.0f;
            dynamicVelocityY_ = 0.0f;
            lastFrame_ = -1;
        }

        LayerPhysicsFrameOutput apply(const LayerPhysicsFrameInput& input) const {
            LayerPhysicsFrameOutput output{input.positionX, input.positionY, input.rotation};
            if (!settings_.enabled) {
                reset();
                return output;
            }

            const double fps = input.framesPerSecond > 0.0 ? input.framesPerSecond : 30.0;
            const float dt = 1.0f / static_cast<float>(fps);
            const std::int64_t curFrame = input.frame;

            if (lastFrame_ == -1 || curFrame < lastFrame_ || (curFrame - lastFrame_) > 10) {
                resetSprings();
            } else if (curFrame == lastFrame_) {
                output.positionX += springX_.currentValue;
                output.positionY += springY_.currentValue + dynamicOffsetY_;
                output.rotation += springRot_.currentValue;
                resolveFloorCollision(input, output);
                return output;
            } else {
                const float velocityX = static_cast<float>(input.positionX - input.previousPositionX) / dt;
                const float velocityY = static_cast<float>(input.positionY - input.previousPositionY) / dt;
                const float velocityRot = static_cast<float>(input.rotation - input.previousRotation) / dt;
                const std::int64_t steps = curFrame - lastFrame_;
                const float currentSec = static_cast<float>(input.frameTimeSeconds);

                for (std::int64_t i = 0; i < steps; ++i) {
                    const float stepTime = currentSec + (static_cast<float>(i) * dt);
                    updateChannel(springX_, velocityX, 0.0f, stepTime, dt);
                    updateChannel(springY_, velocityY, 1.0f, stepTime, dt);
                    updateChannel(springRot_, velocityRot, 2.0f, stepTime, dt);
                    updateGravity(dt);
                }
            }

            lastFrame_ = curFrame;
            output.positionX += springX_.currentValue;
            output.positionY += springY_.currentValue + dynamicOffsetY_;
            output.rotation += springRot_.currentValue;
            resolveFloorCollision(input, output);
            return output;
        }

    private:
        void resetSprings() const {
            springX_.currentValue = 0.0f;
            springX_.velocity = 0.0f;
            springY_.currentValue = 0.0f;
            springY_.velocity = 0.0f;
            springRot_.currentValue = 0.0f;
            springRot_.velocity = 0.0f;
            springX_.initialized = true;
            springY_.initialized = true;
            springRot_.initialized = true;
            dynamicOffsetY_ = 0.0f;
            dynamicVelocityY_ = 0.0f;
        }

        void updateGravity(float dt) const {
            if (ArtifactCore::artifactAbs(settings_.gravityY) <= 0.01f) {
                return;
            }
            dynamicVelocityY_ += settings_.gravityY * settings_.gravityScale * dt;
            if (settings_.linearDamping > 0.0f) {
                const float dampingFactor = 1.0f / (1.0f + settings_.linearDamping * dt);
                dynamicVelocityY_ *= dampingFactor;
            }
            dynamicOffsetY_ += dynamicVelocityY_ * dt;
        }

        void resolveFloorCollision(const LayerPhysicsFrameInput& input,
                                   LayerPhysicsFrameOutput& output) const {
            if (!settings_.collisionEnabled ||
                output.positionY <= settings_.floorY) {
                return;
            }
            output.positionY = settings_.floorY;
            output.collided = true;
            output.collisionSpeed = ArtifactCore::artifactAbs(dynamicVelocityY_);
            dynamicOffsetY_ = static_cast<float>(
                settings_.floorY - input.positionY -
                springY_.currentValue);
            dynamicVelocityY_ =
                -dynamicVelocityY_ *
                ArtifactCore::artifactClamp(settings_.restitution, 0.0f, 1.0f);
        }

        void updateChannel(ArtifactCore::SpringState& state,
                           float baseVelocity,
                           float channelIndex,
                           float stepTime,
                           float dt) const {
            state.stiffness = settings_.stiffness;
            state.damping = settings_.damping;
            state.velocity -= baseVelocity * settings_.followThroughGain;

            float wiggleForce = 0.0f;
            if (settings_.wiggleFreq > 0.01f && settings_.wiggleAmp > 0.01f) {
                const float phase = channelIndex * 1.57f;
                const float noise =
                    ArtifactCore::artifactSin(stepTime * settings_.wiggleFreq * 6.28f + phase) +
                    ArtifactCore::artifactSin(stepTime * settings_.wiggleFreq * 1.33f * 6.28f + phase * 0.5f) * 0.5f;
                wiggleForce = noise * settings_.wiggleAmp * state.stiffness * 0.1f;
            }

            const float force =
                -state.stiffness * state.currentValue - state.damping * state.velocity + wiggleForce;
            state.velocity += force * dt;
            state.currentValue += state.velocity * dt;
        }

        LayerPhysicsSettings settings_;
        mutable ArtifactCore::SpringState springX_;
        mutable ArtifactCore::SpringState springY_;
        mutable ArtifactCore::SpringState springRot_;
        mutable float dynamicOffsetY_ = 0.0f;
        mutable float dynamicVelocityY_ = 0.0f;
        mutable std::int64_t lastFrame_ = -1;
    };
}
