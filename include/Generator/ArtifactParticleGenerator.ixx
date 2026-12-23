module;
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <wobjectdefs.h>

#include <QObject>
#include <QVector2D>
#include <QVector3D>
#include <QMatrix4x4>
#include <QColor>
#include <QImage>
#include <QRandomGenerator>
export module Artifact.Generator.Particle;


import Graphics.ParticleData;
import Core.ArtifactArray;

W_REGISTER_ARGTYPE(QVector2D)
W_REGISTER_ARGTYPE(QVector3D)

export namespace Artifact {

/**
 * @brief Single particle data
 */
struct Particle {
    // Position
    QVector3D position;
    QVector3D prevPosition;
    
    // Velocity
    QVector3D velocity;
    QVector3D acceleration;
    
    // Rotation
    float rotation = 0.0f;
    float rotationSpeed = 0.0f;
    
    // Scale
    float scale = 1.0f;
    float scaleStart = 1.0f;
    float scaleEnd = 1.0f;
    
    // Color
    QColor color;
    QColor colorStart;
    QColor colorMid;
    QColor colorEnd;
    
    // Opacity
    float opacity = 1.0f;
    float opacityStart = 1.0f;
    float opacityEnd = 0.0f;
    
    // Lifetime
    float life = 1.0f;          // Current life (1.0 = just born, 0.0 = dead)
    float maxLife = 1.0f;       // Total lifetime in seconds
    float age = 0.0f;           // Time alive
    
    // Index
    int id = 0;
    int emitterIndex = 0;
    int trailSlot = -1;
    
    // Custom data
    float customData[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    int spriteFrame = 0;
    int spriteRows = 1;
    int spriteCols = 1;
    
    // State
    bool alive = true;
    bool active = true;
};

/**
 * @brief Frame snapshot for rendering (Shared between Software and Diligent)
 */
struct ParticleRenderData {
    struct Vertex {
        float px, py, pz; // Position
        float ppx, ppy, ppz; // Previous position (trail segment head)
        float vx, vy, vz; // Velocity
        float r, g, b, a; // Color (RGBA)
        float size = 1.0f;
        float stretch = 1.0f;
        float rotation = 0.0f;
        float age = 0.0f;
        float lifetime = 1.0f;
        int spriteFrame = 0;
        int spriteRows = 1;
        int spriteCols = 1;
        // 1 when the particle comes from an emitter with an image source. The
        // GPU path uses this per-particle flag to sample the layer atlas only
        // for textured emitters and keep procedural shapes for the others.
        float textureWeight = 0.0f;
        int trailHandle = 0;
    };
    std::vector<Vertex> particles;
    int64_t frameNumber = 0;
};

/**
 * @brief Render context containing camera and global settings
 */
struct ParticleRenderContext {
    QMatrix4x4 viewMatrix;
    QMatrix4x4 projectionMatrix;
    QSize viewportSize;
};

/**
 * @brief Emitter shape types
 *
 * Mesh and Surface sample cached triangle geometry supplied through
 * ParticleEmitter. Mesh represents a mesh source; Surface represents a
 * triangulated shape/path source.
 */
enum class EmitterShape {
    Point,          // 点エミッター
    Sphere,         // 球体
    Box,            // ボックス
    Circle,         // 円（2D）
    Rectangle,      // 矩形（2D）
    Line,           // 線
    Mesh,           // メッシュ表面
    Surface         // サーフェス
};

/**
 * @brief Emission mode
 */
enum class EmissionMode {
    Continuous,     // 連続放出
    Burst,          // 一斉放出
    Triggered       // トリガー放出
};

enum class AuxTriggerMode {
    Trails,
    Birth,
    Death
};

/**
 * @brief Particle blend mode
 */
enum class ParticleBlendMode {
    Additive,       // 加算
    Subtractive,    // 減算
    Normal,         // 通常
    Screen,         // スクリーン
    Multiply        // 乗算
};

// Normalized piecewise-linear keys. Empty channels retain the legacy curve.
class ParticleLifeKeys {
public:
    struct Key { float time; float value; };
    static constexpr int capacity = 16;

    bool append(float time, float value) noexcept {
        if (count_ >= capacity || !std::isfinite(time) || !std::isfinite(value) ||
            time < 0.0f || time > 1.0f || value < 0.0f || value > 1.0f ||
            (count_ > 0 && time <= keys_[count_ - 1].time)) return false;
        keys_[count_++] = {time, value};
        return true;
    }
    int count() const noexcept { return count_; }
    Key key(int index) const noexcept { return keys_[index]; }
    float sample(float time) const noexcept {
        if (count_ == 0) return 0.0f;
        if (!std::isfinite(time) || time <= keys_[0].time) return keys_[0].value;
        for (int i = 1; i < count_; ++i) {
            const Key& right = keys_[i];
            if (time > right.time) continue;
            if (time == right.time) return right.value;
            const Key& left = keys_[i - 1];
            const float t = (time - left.time) / (right.time - left.time);
            return left.value + t * (right.value - left.value);
        }
        return keys_[count_ - 1].value;
    }

private:
    Key keys_[capacity]{};
    int count_ = 0;
};

enum class ParticleLifeCurve {
    Linear = 0,
    EaseIn = 1,
    EaseOut = 2,
    Smooth = 3,
    Pulse = 4,
    Smoother = 5,
    Early = 6,
    Late = 7
};

/**
 * @brief Particle emitter parameters
 */
class EmitterParams {
public:
    // Shape
    EmitterShape shape = EmitterShape::Point;
    QVector3D position;
    QVector3D rotation;
    QVector3D scale = QVector3D(1, 1, 1);
    
    // Dimensions
    float radius = 100.0f;          // Sphere/Circle radius
    float width = 200.0f;           // Box/Rectangle width
    float height = 200.0f;          // Box/Rectangle height
    float depth = 200.0f;           // Box depth
    float lineLength = 200.0f;      // Line length
    
    // Emission
    EmissionMode mode = EmissionMode::Continuous;
    float rate = 10.0f;             // Particles per second
    int burstCount = 100;           // Burst particle count
    float burstInterval = 1.0f;     // Interval between bursts
    
    // Initial properties
    float lifeMin = 1.0f;
    float lifeMax = 2.0f;
    float speedMin = 50.0f;
    float speedMax = 100.0f;
    float directionSpread = 360.0f; // Direction random spread (degrees)
    QVector3D direction = QVector3D(0, -1, 0);  // Base direction
    QVector3D velocityRandom = QVector3D(0, 0, 0);
    
    // Rotation
    float rotationMin = 0.0f;
    float rotationMax = 360.0f;
    float rotationSpeedMin = 0.0f;
    float rotationSpeedMax = 90.0f;
    
    // Scale
    float scaleMin = 1.0f;
    float scaleMax = 1.0f;
    float scaleEndMin = 0.0f;
    float scaleEndMax = 0.0f;
    float scaleMidMin = 1.0f;
    float scaleMidMax = 1.0f;
    float scaleMidPosition = 0.5f;
    
    // Color
    QColor colorStart = QColor(255, 255, 255, 255);
    QColor colorMid = QColor(255, 255, 255, 255);
    QColor colorEnd = QColor(255, 255, 255, 0);
    float colorMidPosition = 0.5f;
    ParticleLifeCurve lifeCurve = ParticleLifeCurve::Linear;
    // 0 inherits lifeCurve; 1..8 select ParticleLifeCurve values 0..7.
    // Inheritance preserves the appearance of projects saved before these
    // independent controls existed.
    int scaleLifeCurve = 0;
    int colorLifeCurve = 0;
    int opacityLifeCurve = 0;
    ParticleLifeKeys sizeKeys;
    ParticleLifeKeys opacityKeys;
    ParticleLifeKeys colorKeys;
    float colorVariation = 0.0f;
    
    // Opacity
    float opacityMin = 1.0f;
    float opacityMax = 1.0f;
    float opacityEndMin = 0.0f;
    float opacityEndMax = 0.0f;
    float opacityMidMin = 1.0f;
    float opacityMidMax = 1.0f;
    float opacityMidPosition = 0.5f;
    
    // Physics
    float mass = 1.0f;
    float drag = 0.0f;
    QVector3D gravity = QVector3D(0, 0, 0);
    QVector3D windDirection = QVector3D(1, 0, 0);
    float windStrength = 0.0f;
    float turbulenceFrequency = 0.0f;
    float turbulenceAmplitude = 0.0f;
    float turbulenceEvolution = 0.0f;
    float curlStrength = 0.0f;
    float curlScale = 128.0f;
    float curlSpeed = 1.0f;
    
    // Advanced
    bool inheritVelocity = false;
    bool worldSpace = true;
    bool preWarm = false;
    int maxParticles = 1000;

    // Simulation quality / determinism
    bool deterministic = true;
    std::uint32_t randomSeed = 1337u;
    float fixedTimeStep = 1.0f / 120.0f;
    int maxSubSteps = 8;

    // Optional particle-particle collision (CPU broad-phase grid)
    bool enableSelfCollision = false;
    float selfCollisionRadius = 4.0f;
    float selfCollisionResponse = 0.35f;
    
    // Texture
    QString texturePath;
    int textureRows = 1;
    int textureCols = 1;
    bool randomFrame = false;
    int startFrame = 0;
    int frameCount = 1;
    float frameRate = 30.0f;

    // Aux System
    bool auxEnabled = false;
    AuxTriggerMode auxTrigger = AuxTriggerMode::Trails;
    int auxCount = 1;
    float auxInterval = 0.1f;
    float auxLifeScale = 0.3f;
    float auxSizeScale = 0.65f;
    float auxOpacityScale = 0.85f;
    float auxVelocityScale = 0.35f;
};

/**
 * @brief Particle effector types
 *
 * Serialized by numeric value, so existing values must not be renumbered.
 * Drag / Noise / Collision are declared but have no ParticleEffector subclass
 * and are not offered by the editor; documents carrying them are dropped on
 * load with a warning.
 */
enum class EffectorType {
    Force,          // 力（重力など）
    Vortex,         // 渦
    Turbulence,     // 乱流
    Attractor,      // アトラクター
    Repeller,       // リペラー
    Drag,           // 抵抗
    Wind,           // 風
    Noise,          // ノイズ
    Flocking,       // Boids: separation/alignment/cohesion
    Collision,      // コリジョン
    Kill            // キルゾーン
};

/**
 * @brief Base particle effector
 */
class ParticleEffector {
public:
    EffectorType type = EffectorType::Force;
    bool enabled = true;
    float strength = 1.0f;
    QVector3D position;
    QVector3D direction;
    
    virtual ~ParticleEffector() = default;
    virtual void apply(Particle& particle, float deltaTime) = 0;
    virtual void apply(std::vector<Particle>& particles, float deltaTime);
};

/**
 * @brief Force effector (gravity, directional force)
 */
class ForceEffector : public ParticleEffector {
public:
    QVector3D force = QVector3D(0, -100.0f, 0);  // Gravity by default
    
    ForceEffector() { type = EffectorType::Force; }
    void apply(Particle& particle, float deltaTime) override;
};

/**
 * @brief Vortex effector
 */
class VortexEffector : public ParticleEffector {
public:
    float radius = 100.0f;
    float angularVelocity = 180.0f;    // degrees per second
    float tightness = 1.0f;
    
    VortexEffector() { type = EffectorType::Vortex; }
    void apply(Particle& particle, float deltaTime) override;
};

/**
 * @brief Turbulence effector
 */
class TurbulenceEffector : public ParticleEffector {
public:
    float frequency = 1.0f;
    float amplitude = 50.0f;
    float octaves = 3;
    float evolution = 0.0f;
    int seed = 0;
    
    TurbulenceEffector() { type = EffectorType::Turbulence; }
    void apply(Particle& particle, float deltaTime) override;
};

/**
 * @brief Attractor effector
 */
class AttractorEffector : public ParticleEffector {
public:
    float radius = 200.0f;
    float falloff = 1.0f;     // 1 = linear, 2 = quadratic
    bool killOnReach = false;
    float killRadius = 10.0f;
    
    AttractorEffector() { type = EffectorType::Attractor; }
    void apply(Particle& particle, float deltaTime) override;
};

/**
 * @brief Repeller effector
 */
class RepellerEffector : public ParticleEffector {
public:
    float radius = 100.0f;
    float falloff = 1.0f;
    
    RepellerEffector() { type = EffectorType::Repeller; }
    void apply(Particle& particle, float deltaTime) override;
};

/**
 * @brief Wind effector
 */
class WindEffector : public ParticleEffector {
public:
    QVector3D windDirection = QVector3D(1, 0, 0);
    float windStrength = 50.0f;
    float turbulence = 10.0f;
    float turbulenceFrequency = 0.5f;
    float evolution = 0.0f;
    
    WindEffector() { type = EffectorType::Wind; }
    void apply(Particle& particle, float deltaTime) override;
};

class FlockingEffector : public ParticleEffector {
public:
    float neighborhoodRadius = 100.0f;
    float separationWeight = 1.0f;
    float alignmentWeight = 1.0f;
    float cohesionWeight = 1.0f;
    float maxAcceleration = 100.0f;

    FlockingEffector() { type = EffectorType::Flocking; }
    void apply(Particle& particle, float deltaTime) override;
    void apply(std::vector<Particle>& particles, float deltaTime) override;
};

/**
 * @brief Kill zone effector
 */
class KillZoneEffector : public ParticleEffector {
public:
    enum class ZoneType {
        Box,
        Sphere,
        Plane
    };
    
    ZoneType zoneType = ZoneType::Sphere;
    QVector3D size = QVector3D(100, 100, 100);
    bool invert = false;    // Kill inside vs outside
    
    KillZoneEffector() { type = EffectorType::Kill; }
    void apply(Particle& particle, float deltaTime) override;
};

/**
 * @brief Particle emitter class
 */
class ParticleEmitter : public QObject {
    W_OBJECT(ParticleEmitter)
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
    
    EmitterParams params_;
    std::vector<Particle> particles_;
    std::vector<std::unique_ptr<ParticleEffector>> effectors_;
    // Optional 2D layer-owned shape target. Points are prepared on the layer
    // evaluation boundary; the fixed-step loop only reads this bounded array.
    ArtifactCore::ArtifactArray<QVector3D> shapeTargetPoints_;
    float shapeTargetStrength_ = 0.0f;
    std::vector<QVector3D> emissionTriangleVertices_;
    std::vector<float> emissionCumulativeAreas_;
    float emissionTotalArea_ = 0.0f;
    
    friend class ParticleSystem;
    void configureTrailHistory(int length, int slotCount);

    int nextParticleId_ = 0;
    float emitAccumulator_ = 0.0f;
    float burstTimer_ = 0.0f;
    bool active_ = true;
    float time_ = 0.0f;
    
public:
    explicit ParticleEmitter(QObject* parent = nullptr);
    ~ParticleEmitter() override;
    
    // Parameters
    EmitterParams& params() { return params_; }
    const EmitterParams& params() const { return params_; }
    // Samples are read synchronously before the next step.
    bool trailPoint(int slot, int age, QVector3D& point) const noexcept;
    // Supply triangle vertices in emitter-local space (mesh or triangulated
    // shape path). This cold-path source update caches an area distribution.
    bool setEmissionTriangles(const QVector<QVector3D>& triangleVertices);
    void clearEmissionTriangles();
    bool hasEmissionTriangles() const noexcept {
        return emissionTotalArea_ > 0.0f;
    }
    // Replaces the optional deterministic shape target used by the 2D layer.
    // Call only at a layer evaluation boundary; the simulation step reads the
    // prepared points without allocating or querying layer geometry.
    void setShapeTargetPoints(const QVector3D* points, std::size_t pointCount,
                              float strength);
    void setParams(const EmitterParams& p) {
        params_ = p;
        params_.shape = static_cast<EmitterShape>(
            std::clamp(static_cast<int>(params_.shape), 0, 7));
        params_.mode = static_cast<EmissionMode>(
            std::clamp(static_cast<int>(params_.mode), 0, 2));
        params_.auxTrigger = static_cast<AuxTriggerMode>(
            std::clamp(static_cast<int>(params_.auxTrigger), 0, 2));
        params_.lifeCurve = static_cast<ParticleLifeCurve>(
            std::clamp(static_cast<int>(params_.lifeCurve), 0, 7));
        params_.scaleLifeCurve = std::clamp(params_.scaleLifeCurve, 0, 8);
        params_.colorLifeCurve = std::clamp(params_.colorLifeCurve, 0, 8);
        params_.opacityLifeCurve = std::clamp(params_.opacityLifeCurve, 0, 8);
        const auto safeNonNegative = [](float value, float fallback = 0.0f) {
            return std::isfinite(value)
                ? std::clamp(value, 0.0f, 1000000.0f)
                : fallback;
        };
        params_.radius = safeNonNegative(params_.radius);
        params_.width = safeNonNegative(params_.width);
        params_.height = safeNonNegative(params_.height);
        params_.depth = safeNonNegative(params_.depth);
        params_.lineLength = safeNonNegative(params_.lineLength);
        const auto safeComponent = [](float value, float fallback = 0.0f) {
            return std::isfinite(value)
                ? std::clamp(value, -1000000.0f, 1000000.0f)
                : fallback;
        };
        auto normalizeVector = [&](QVector3D& value) {
            value.setX(safeComponent(value.x()));
            value.setY(safeComponent(value.y()));
            value.setZ(safeComponent(value.z()));
        };
        normalizeVector(params_.position);
        normalizeVector(params_.rotation);
        normalizeVector(params_.scale);
        normalizeVector(params_.direction);
        normalizeVector(params_.velocityRandom);
        normalizeVector(params_.gravity);
        normalizeVector(params_.windDirection);
        const auto safeRange = [](float value, float fallback,
                                  float minimum, float maximum) {
            return std::isfinite(value)
                ? std::clamp(value, minimum, maximum)
                : fallback;
        };
        params_.rate = safeRange(params_.rate, 10.0f, 0.0f, 1000000.0f);
        params_.burstInterval =
            safeRange(params_.burstInterval, 1.0f, 0.0f, 1000000.0f);
        params_.lifeMin = safeRange(params_.lifeMin, 1.0f, 0.001f, 1000000.0f);
        params_.lifeMax = safeRange(params_.lifeMax, params_.lifeMin,
                                    0.001f, 1000000.0f);
        if (params_.lifeMax < params_.lifeMin) params_.lifeMax = params_.lifeMin;
        params_.speedMin = safeRange(params_.speedMin, 0.0f, 0.0f, 1000000.0f);
        params_.speedMax = safeRange(params_.speedMax, params_.speedMin,
                                     0.0f, 1000000.0f);
        if (params_.speedMax < params_.speedMin) params_.speedMax = params_.speedMin;
        params_.rotationMin = safeRange(params_.rotationMin, 0.0f, -1000000.0f, 1000000.0f);
        params_.rotationMax = safeRange(params_.rotationMax, params_.rotationMin, -1000000.0f, 1000000.0f);
        if (params_.rotationMax < params_.rotationMin) params_.rotationMax = params_.rotationMin;
        params_.rotationSpeedMin = safeRange(params_.rotationSpeedMin, 0.0f, -1000000.0f, 1000000.0f);
        params_.rotationSpeedMax = safeRange(params_.rotationSpeedMax, params_.rotationSpeedMin, -1000000.0f, 1000000.0f);
        if (params_.rotationSpeedMax < params_.rotationSpeedMin) params_.rotationSpeedMax = params_.rotationSpeedMin;
        params_.scaleMin = safeRange(params_.scaleMin, 1.0f, 0.0f, 1000.0f);
        params_.scaleMax = safeRange(params_.scaleMax, params_.scaleMin, 0.0f, 1000.0f);
        if (params_.scaleMax < params_.scaleMin) params_.scaleMax = params_.scaleMin;
        params_.scaleMidMin = safeRange(params_.scaleMidMin, 1.0f, 0.0f, 1000.0f);
        params_.scaleMidMax = safeRange(params_.scaleMidMax, params_.scaleMidMin, 0.0f, 1000.0f);
        if (params_.scaleMidMax < params_.scaleMidMin) params_.scaleMidMax = params_.scaleMidMin;
        params_.scaleEndMin = safeRange(params_.scaleEndMin, 1.0f, 0.0f, 1000.0f);
        params_.scaleEndMax = safeRange(params_.scaleEndMax, params_.scaleEndMin, 0.0f, 1000.0f);
        if (params_.scaleEndMax < params_.scaleEndMin) params_.scaleEndMax = params_.scaleEndMin;
        params_.opacityMin = safeRange(params_.opacityMin, 1.0f, 0.0f, 1.0f);
        params_.opacityMax = safeRange(params_.opacityMax, params_.opacityMin, 0.0f, 1.0f);
        if (params_.opacityMax < params_.opacityMin) params_.opacityMax = params_.opacityMin;
        params_.opacityMidMin = safeRange(params_.opacityMidMin, 1.0f, 0.0f, 1.0f);
        params_.opacityMidMax = safeRange(params_.opacityMidMax, params_.opacityMidMin, 0.0f, 1.0f);
        if (params_.opacityMidMax < params_.opacityMidMin) params_.opacityMidMax = params_.opacityMidMin;
        params_.opacityEndMin = safeRange(params_.opacityEndMin, 0.0f, 0.0f, 1.0f);
        params_.opacityEndMax = safeRange(params_.opacityEndMax, params_.opacityEndMin, 0.0f, 1.0f);
        if (params_.opacityEndMax < params_.opacityEndMin) params_.opacityEndMax = params_.opacityEndMin;
        params_.directionSpread = safeRange(params_.directionSpread, 0.0f, 0.0f, 360.0f);
        params_.mass = safeRange(params_.mass, 1.0f, 0.0f, 1000000.0f);
        params_.drag = safeRange(params_.drag, 0.0f, 0.0f, 1000000.0f);
        params_.windStrength = safeRange(params_.windStrength, 0.0f, 0.0f, 1000000.0f);
        params_.curlStrength = safeRange(params_.curlStrength, 0.0f, 0.0f, 1000000.0f);
        params_.curlScale = safeRange(params_.curlScale, 128.0f, 1.0f, 1000000.0f);
        params_.curlSpeed = safeRange(params_.curlSpeed, 1.0f, -100.0f, 100.0f);
        params_.turbulenceFrequency = safeRange(params_.turbulenceFrequency, 0.0f, 0.0f, 1000000.0f);
        params_.turbulenceAmplitude = safeRange(params_.turbulenceAmplitude, 0.0f, 0.0f, 1000000.0f);
        params_.turbulenceEvolution = safeRange(params_.turbulenceEvolution, 0.0f, -1000000.0f, 1000000.0f);
        params_.scaleMidPosition = safeRange(params_.scaleMidPosition, 0.5f, 0.0f, 1.0f);
        params_.colorMidPosition = safeRange(params_.colorMidPosition, 0.5f, 0.0f, 1.0f);
        params_.colorVariation = safeRange(params_.colorVariation, 0.0f, 0.0f, 1.0f);
        params_.auxInterval = safeRange(params_.auxInterval, 0.1f, 0.0f, 1000000.0f);
        params_.auxLifeScale = safeRange(params_.auxLifeScale, 0.3f, 0.0f, 1000000.0f);
        params_.auxSizeScale = safeRange(params_.auxSizeScale, 0.65f, 0.0f, 1000000.0f);
        params_.auxOpacityScale = safeRange(params_.auxOpacityScale, 0.85f, 0.0f, 1.0f);
        params_.auxVelocityScale = safeRange(params_.auxVelocityScale, 0.35f, 0.0f, 1000000.0f);
        params_.maxParticles = std::clamp(params_.maxParticles, 1, 10000000);
        params_.burstCount = std::clamp(params_.burstCount, 0, 10000000);
        params_.auxCount = std::clamp(params_.auxCount, 0, 1000000);
        params_.textureRows = std::clamp(params_.textureRows, 1, 1024);
        params_.textureCols = std::clamp(params_.textureCols, 1, 1024);
        params_.startFrame = std::clamp(params_.startFrame, 0, 1000000000);
        params_.frameCount = std::clamp(params_.frameCount, 1, 1000000);
        params_.frameRate = std::isfinite(params_.frameRate)
            ? std::clamp(params_.frameRate, 0.001f, 1000.0f)
            : 30.0f;
        params_.fixedTimeStep = std::isfinite(params_.fixedTimeStep)
            ? std::clamp(params_.fixedTimeStep, 0.000001f, 1.0f)
            : (1.0f / 120.0f);
        params_.maxSubSteps = std::clamp(params_.maxSubSteps, 1, 256);
        params_.selfCollisionRadius = std::isfinite(params_.selfCollisionRadius)
            ? std::clamp(params_.selfCollisionRadius, 0.001f, 1000000.0f)
            : 4.0f;
        params_.selfCollisionResponse = std::isfinite(params_.selfCollisionResponse)
            ? std::clamp(params_.selfCollisionResponse, 0.0f, 1.0f)
            : 0.35f;
        const QColor fallbackColor(255, 255, 255);
        if (!params_.colorStart.isValid()) params_.colorStart = fallbackColor;
        if (!params_.colorMid.isValid()) params_.colorMid = fallbackColor;
        if (!params_.colorEnd.isValid()) params_.colorEnd = fallbackColor;
        Q_EMIT changed();
    }
    
    // Active state
    bool active() const { return active_; }
    void setActive(bool a) { active_ = a; }
    
    // Particles
    const std::vector<Particle>& particles() const { return particles_; }
    int particleCount() const { return static_cast<int>(particles_.size()); }
    int maxParticles() const { return params_.maxParticles; }
    
    // Effectors
    void addEffector(std::unique_ptr<ParticleEffector> effector);
    void removeEffector(int index);
    bool moveEffector(int fromIndex, int toIndex);
    bool setEffectorEnabled(int index, bool enabled);
    void clearEffectors();
    const std::vector<std::unique_ptr<ParticleEffector>>& effectors() const { return effectors_; }
    
    // Simulation
    void update(float deltaTime);
    void emitParticles(int count);
    void emitBurst();
    
    // Clear
    void clear();
    
    // Pre-warm
    void preWarm(float duration, float stepSize = 0.016f);
    
signals:
    void changed() W_SIGNAL(changed);
    void particleEmitted(int count) W_SIGNAL(particleEmitted, count);
    void particleDied(int id) W_SIGNAL(particleDied, id);
    
private:
    void initializeParticle(Particle& p);
    void applyEmitterLocalSpaceDelta();
    void emitAuxParticlesFromParticle(const Particle& source, int count);
    QVector3D getEmissionPosition() const;
    QVector3D getEmissionDirection() const;
    void updateParticle(Particle& p, float deltaTime);
    void applyEffectors(Particle& p, float deltaTime);
    void simulateStep(float deltaTime);
    void applySelfCollisionBroadPhase(float deltaTime);
    void removeDeadParticles();
};

/**
 * @brief Particle system renderer settings
 */
class ParticleRenderSettings {
public:
    ParticleBlendMode blendMode = ParticleBlendMode::Additive;
    
    // Billboard
    enum class BillboardMode {
        None,           // No billboarding
        ScreenAligned,  // Screen-aligned
        ViewPlane,      // View plane aligned
        VelocityAligned // Velocity direction
    };
    BillboardMode billboardMode = BillboardMode::ScreenAligned;

    // GPU procedural particles. HardCircle, Ring, Diamond and Cross support stretch;
    // textured particles use their existing appearance path.
    enum class FalloffMode { SoftCircle, GaussianDensity, HardCircle, Ring, Diamond, Cross };
    FalloffMode falloffMode = FalloffMode::SoftCircle;
    float ringInnerRadius = 0.6f; // fraction of outer radius
    bool animateRingInnerRadius = false;
    float ringInnerRadiusEnd = 0.6f;
    // Multiplier applied to procedural GPU particle RGB in working space.
    float colorIntensity = 1.0f;
    // Opt out of scale-based GPU particle thinning for quality-critical work.
    bool fullParticleDensity = false;
    
    // Sorting
    enum class SortMode {
        None,
        Distance,       // Back to front
        OldestFirst,
        YoungestFirst
    };
    SortMode sortMode = SortMode::Distance;
    
    // Rendering
    // Depth is opt-in. A 3D particle packet uses the active scene DSV when one
    // is available; 2D packets and targets without a DSV keep depth disabled.
    bool depthTest = false;
    bool depthWrite = false;
    bool softParticles = false;
    float softParticleDistance = 10.0f;
    
    // Stretched particles
    bool stretchEnabled = false;
    float stretchFactor = 1.0f;
    float minLength = 0.0f;
    
    // Trail
    bool trailEnabled = false;
    int trailLength = 1;
    float trailWidth = 1.0f;
    float trailFade = 0.5f;
};

/**
 * @brief Particle system - manages multiple emitters
 */
class ParticleSystem : public QObject {
    W_OBJECT(ParticleSystem)
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
    
    std::vector<std::unique_ptr<ParticleEmitter>> emitters_;
    ParticleRenderSettings renderSettings_;
    
    bool paused_ = false;
    float timeScale_ = 1.0f;
    float time_ = 0.0f;
    
    void configureTrailHistory();

public:
    explicit ParticleSystem(QObject* parent = nullptr);
    ~ParticleSystem() override;
    
    // Emitters
    ParticleEmitter* createEmitter();
    void removeEmitter(ParticleEmitter* emitter);
    void removeEmitter(int index);
    void clearEmitters();
    
    const std::vector<std::unique_ptr<ParticleEmitter>>& emitters() const { return emitters_; }
    int emitterCount() const { return static_cast<int>(emitters_.size()); }
    
    // Total particle count
    int totalParticleCount() const;
    
    // Render settings
    ParticleRenderSettings& renderSettings() { return renderSettings_; }
    const ParticleRenderSettings& renderSettings() const { return renderSettings_; }
    void setRenderSettings(const ParticleRenderSettings& s) {
        renderSettings_ = s;
        renderSettings_.blendMode = static_cast<ParticleBlendMode>(
            std::clamp(static_cast<int>(renderSettings_.blendMode), 0, 4));
        renderSettings_.billboardMode = static_cast<ParticleRenderSettings::BillboardMode>(
            std::clamp(static_cast<int>(renderSettings_.billboardMode), 0, 3));
        renderSettings_.falloffMode = static_cast<ParticleRenderSettings::FalloffMode>(
            std::clamp(static_cast<int>(renderSettings_.falloffMode), 0, 5));
        renderSettings_.ringInnerRadius = std::isfinite(renderSettings_.ringInnerRadius)
            ? std::clamp(renderSettings_.ringInnerRadius, 0.0f, 0.98f) : 0.6f;
        renderSettings_.ringInnerRadiusEnd = std::isfinite(renderSettings_.ringInnerRadiusEnd)
            ? std::clamp(renderSettings_.ringInnerRadiusEnd, 0.0f, 0.98f) : 0.6f;
        renderSettings_.sortMode = static_cast<ParticleRenderSettings::SortMode>(
            std::clamp(static_cast<int>(renderSettings_.sortMode), 0, 3));
        const auto safeNonNegative = [](float value, float fallback = 0.0f) {
            return std::isfinite(value)
                ? std::clamp(value, 0.0f, 1000000.0f)
                : fallback;
        };
        renderSettings_.softParticleDistance =
            safeNonNegative(renderSettings_.softParticleDistance);
        renderSettings_.stretchFactor = safeNonNegative(renderSettings_.stretchFactor, 1.0f);
        renderSettings_.colorIntensity = std::isfinite(renderSettings_.colorIntensity)
            ? std::clamp(renderSettings_.colorIntensity, 0.0f, 16.0f) : 1.0f;
        renderSettings_.minLength = safeNonNegative(renderSettings_.minLength);
        renderSettings_.trailLength = std::clamp(renderSettings_.trailLength, 1, 64);
        configureTrailHistory();
        renderSettings_.trailWidth = std::isfinite(renderSettings_.trailWidth)
            ? std::clamp(renderSettings_.trailWidth, 0.1f, 1000000.0f)
            : 1.0f;
        renderSettings_.trailFade = std::isfinite(renderSettings_.trailFade)
            ? std::clamp(renderSettings_.trailFade, 0.0f, 1.0f)
            : 0.5f;
    }
    
    // Simulation / Snapshot
    void update(float deltaTime);
    void goToFrame(int64_t frame, double fps, bool reuseSimulation = false);
    void reset();
    ParticleRenderData captureRenderData() const;

    QImage updateAndRenderSoftwareFrame(float deltaTime, int width, int height,
                                       const QColor& clearColor = QColor(0, 0, 0, 0));
    void setPaused(bool paused) { paused_ = paused; }
    bool isPaused() const { return paused_; }
    
    void setTimeScale(float scale) {
        timeScale_ = std::isfinite(scale)
            ? std::clamp(scale, 0.0f, 1000000.0f)
            : 1.0f;
    }
    float timeScale() const { return timeScale_; }
    
    float time() const { return time_; }
    
    // Clear all
    void clear();
    
    // Pre-warm all emitters
    void preWarm(float duration);
    
    // Rendering
    void render(QPainter& painter, const QTransform& transform = QTransform());
    void render(QImage& target, const QTransform& transform = QTransform());
    void setCameraPosition(const QVector3D& position);
    QVector3D cameraPosition() const;
    
    // GPU rendering (for shader-based)
    void renderGPU(float* vertexBuffer, int maxVertices, int& vertexCount);
    
signals:
    void emitterAdded(ParticleEmitter* emitter) W_SIGNAL(emitterAdded, emitter);
    void emitterRemoved(ParticleEmitter* emitter) W_SIGNAL(emitterRemoved, emitter);
    void updated(float deltaTime) W_SIGNAL(updated, deltaTime);
};

/**
 * @brief Particle presets
 */
class ParticlePresets {
public:
    // Fire
    static EmitterParams fire();
    static EmitterParams campfire();
    static EmitterParams torch();
    
    // Smoke
    static EmitterParams smoke();
    static EmitterParams steam();
    static EmitterParams dust();
    
    // Water
    static EmitterParams rain();
    static EmitterParams splash();
    static EmitterParams fountain();
    
    // Explosion
    static EmitterParams explosion();
    static EmitterParams debris();
    static EmitterParams sparks();
    
    // Nature
    static EmitterParams leaves();
    static EmitterParams snow();
    static EmitterParams pollen();
    
    // Magic
    static EmitterParams magic();
    static EmitterParams sparkles();
    static EmitterParams energyField();
    
    // Confetti
    static EmitterParams confetti();
    
    // Bubbles
    static EmitterParams bubbles();

    // Burning paper
    static EmitterParams ash();
    static EmitterParams ember();
};

/**
 * @brief Particle manager - manages all particle systems in composition
 */
class ParticleManager : public QObject {
    W_OBJECT(ParticleManager)
private:
    class Impl;
    std::unique_ptr<Impl> impl_;
    
public:
    explicit ParticleManager(QObject* parent = nullptr);
    ~ParticleManager();
    
    // Create particle system
    ParticleSystem* createSystem(const QString& name);
    ParticleSystem* system(const QString& name) const;
    void removeSystem(const QString& name);
    void clearSystems();
    
    // Update all systems
    void update(float deltaTime);
    
    // Pre-warm all systems
    void preWarm(float duration);
    
    // List systems
    QStringList systemNames() const;
    
    // Pause/resume all
    void setAllPaused(bool paused);
    
signals:
    void systemCreated(const QString& name) W_SIGNAL(systemCreated, name);
    void systemRemoved(const QString& name) W_SIGNAL(systemRemoved, name);
};

} // namespace Artifact

W_REGISTER_ARGTYPE(Artifact::ParticleEmitter*)
