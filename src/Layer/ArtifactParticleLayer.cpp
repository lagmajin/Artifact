module;
#include <QPointF>
#include <QVector3D>
#include <QObject>
#include <QImage>
#include <QString>
#include <QStringView>
#include <QJsonObject>
#include <QJsonArray>
#include <QPainter>
#include <QTransform>
#include <QSizeF>
#include <QFileInfo>
#include <QVariant>
#include <QDebug>
#include <wobjectimpl.h>

#include <iostream>
#include <vector>
#include <map>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <memory>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
#include <array>
#include <mutex>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <random>
module Artifact.Layer.Particle;
import Memory.SharedPtr;




import Artifact.Layer.Abstract;
import Memory.SharedPtr;
import Artifact.Color.OCIOManager;
import Artifact.Composition.Abstract;
import Artifact.Render.IRenderer;
import Artifact.Generator.Particle;
import Artifact.Layer.Shape;
import Artifact.Layer.Text;
import Shape.Types;
import Shape.Path;
import Core.ArtifactArray;
import Graphics.ParticleData;
import Animation.Transform2D;
import Animation.Transform3D;
import Utils.Id;
import Property.Abstract;
import Property.Group;
import Core.Parallel;
import Color.Float;
import Layer.Blend;

namespace Artifact {

namespace {

// StructuredBuffer<ParticleData> in Core's vertex/cull shaders is a
// tightly packed 96-byte record (position/velocity/prevPosition are xyz +
// padding so the stride agrees on DXIL and Vulkan std430). Fail compilation
// instead of accepting an ABI/layout change that turns color or size into
// unrelated fields.
static_assert(std::is_standard_layout_v<ArtifactCore::ParticleVertex>);
static_assert(sizeof(ArtifactCore::ParticleVertex) == 96);
static_assert(offsetof(ArtifactCore::ParticleVertex, vx) == 16);
static_assert(offsetof(ArtifactCore::ParticleVertex, r) == 32);
static_assert(offsetof(ArtifactCore::ParticleVertex, size) == 48);
static_assert(offsetof(ArtifactCore::ParticleVertex, lifetime) == 64);
static_assert(offsetof(ArtifactCore::ParticleVertex, spriteFrame) == 68);
static_assert(offsetof(ArtifactCore::ParticleVertex, ppx) == 80);

// Parse only at property/JSON boundaries. A failed edit leaves the old curve intact.
std::optional<ParticleLifeKeys> parseLifeKeys(QStringView text)
{
    ParticleLifeKeys keys;
    if (text.size() > 1024) return std::nullopt;
    text = text.trimmed();
    if (text.isEmpty()) return keys;
    while (true) {
        const auto comma = text.indexOf(u',');
        const auto pair = comma < 0 ? text : text.left(comma);
        const auto colon = pair.indexOf(u':');
        if (colon <= 0) return std::nullopt;
        bool timeOk = false;
        bool valueOk = false;
        const float time = pair.left(colon).trimmed().toFloat(&timeOk);
        const float value = pair.mid(colon + 1).trimmed().toFloat(&valueOk);
        if (!timeOk || !valueOk || !keys.append(time, value)) return std::nullopt;
        if (comma < 0) return keys;
        text = text.mid(comma + 1);
    }
}

QString formatLifeKeys(const ParticleLifeKeys& keys)
{
    // Keep common inputs such as 0.2 readable without losing binary32 precision.
    const auto number = [](float value) {
        const auto compact = QString::number(value, 'g', 6);
        return compact.toFloat() == value ? compact : QString::number(value, 'g', 9);
    };
    QString text;
    for (int index = 0; index < keys.count(); ++index) {
        const auto key = keys.key(index);
        if (index) text += QStringLiteral(", ");
        text += number(key.time);
        text += u':';
        text += number(key.value);
    }
    return text;
}

ParticleEmitter* firstEmitterOrCreate(ParticleSystem* system)
{
    if (!system) {
        return nullptr;
    }
    const auto& emitters = system->emitters();
    if (!emitters.empty()) {
        return emitters.front().get();
    }
    return system->createEmitter();
}

float safeParticleFps(float value)
{
    return std::isfinite(value)
        ? std::clamp(value, 0.001f, 1000.0f)
        : 30.0f;
}

float safeParticleFrameTime(const int64_t frame, float fps)
{
    const double rawTime = static_cast<double>(frame) /
                           static_cast<double>(safeParticleFps(fps));
    return std::isfinite(rawTime)
        ? std::clamp(static_cast<float>(rawTime), -1000000.0f, 1000000.0f)
        : 0.0f;
}

int safeParticleDimension(double value)
{
    return std::isfinite(value)
        ? static_cast<int>(std::clamp(value, 1.0, 16384.0))
        : 1;
}

float safeEffectorValue(float value, float fallback,
                        float minimum, float maximum)
{
    return std::isfinite(value)
        ? std::clamp(value, minimum, maximum)
        : fallback;
}

QVector3D safeEffectorVector(const QVector3D& value)
{
    return QVector3D(
        safeEffectorValue(value.x(), 0.0f, -1000000.0f, 1000000.0f),
        safeEffectorValue(value.y(), 0.0f, -1000000.0f, 1000000.0f),
        safeEffectorValue(value.z(), 0.0f, -1000000.0f, 1000000.0f));
}

std::uint32_t particleShapeTargetSeed(const QString& layerId)
{
    std::uint32_t hash = 2166136261u;
    for (const QChar character : layerId) {
        hash ^= character.unicode();
        hash *= 16777619u;
    }
    return hash;
}

ArtifactCore::ParticleRenderData transformParticleRenderData(
    ArtifactCore::ParticleRenderData source,
    const QTransform& transform,
    float opacity)
{
    const auto finite = [](double value) { return std::isfinite(value); };
    const bool transformFinite =
        finite(transform.m11()) && finite(transform.m12()) &&
        finite(transform.m13()) && finite(transform.m21()) &&
        finite(transform.m22()) && finite(transform.m23()) &&
        finite(transform.m31()) && finite(transform.m32()) &&
        finite(transform.m33()) && finite(transform.dx()) && finite(transform.dy());
    const QTransform safeTransform = transformFinite ? transform : QTransform();
    const float scaleX = std::isfinite(std::hypot(safeTransform.m11(), safeTransform.m21()))
        ? static_cast<float>(std::hypot(safeTransform.m11(), safeTransform.m21()))
        : 1.0f;
    const float scaleY = std::isfinite(std::hypot(safeTransform.m12(), safeTransform.m22()))
        ? static_cast<float>(std::hypot(safeTransform.m12(), safeTransform.m22()))
        : 1.0f;
    const float scale = std::clamp(std::max(scaleX, scaleY), 0.001f, 1000000.0f);
    const QPointF mappedOrigin = safeTransform.map(QPointF(0.0, 0.0));
    const float rotationOffsetDegrees = static_cast<float>(
        std::atan2(safeTransform.m12(), safeTransform.m11()) *
        180.0 / 3.14159265358979323846);
    const float safeOpacity = std::isfinite(opacity)
        ? std::clamp(opacity, 0.0f, 1.0f)
        : 0.0f;
    const auto safeColor = [](float value) {
        // Colors may already be in the OCIO working space.  That conversion
        // can legitimately produce negative or greater-than-one components;
        // clipping here loses gamut and HDR information before GPU rendering.
        return std::isfinite(value) ? value : 0.0f;
    };
    const auto safeCoordinate = [](double value, float fallback) {
        return std::isfinite(value)
            ? static_cast<float>(std::clamp(value, -10000000.0, 10000000.0))
            : fallback;
    };

    // The snapshot is consumed by this transform; mutate its pre-sized array
    // in place so the GPU path does not allocate a second full particle vector.
    ArtifactCore::Parallel::ForSize(
        0, source.particles.size(), source.particles.size(),
        [&](size_t index) {
        auto& v = source.particles[index];
        const float sourceX = v.px;
        const float sourceY = v.py;
        const float sourcePreviousX = v.ppx;
        const float sourcePreviousY = v.ppy;
        const float sourceVelocityX = v.vx;
        const float sourceVelocityY = v.vy;
        const float sourceAlpha = v.a;
        const float sourceRotation = v.rotation;
        const float sourceSizeValue = v.size;
        const float sourceStretch = v.stretch;
        const QPointF mapped = safeTransform.map(QPointF(sourceX, sourceY));
        const QPointF mappedPrev =
            safeTransform.map(QPointF(sourcePreviousX, sourcePreviousY));
        const QPointF mappedVelocityPoint =
            safeTransform.map(QPointF(sourceVelocityX, sourceVelocityY));
        const QPointF mappedVelocity = mappedVelocityPoint - mappedOrigin;
        const float safeSourceX = std::isfinite(sourceX) ? sourceX : 0.0f;
        const float safeSourceY = std::isfinite(sourceY) ? sourceY : 0.0f;
        const float transformedX = safeCoordinate(mapped.x(), safeSourceX);
        const float transformedY = safeCoordinate(mapped.y(), safeSourceY);
        const float transformedPreviousX =
            safeCoordinate(mappedPrev.x(), safeSourceX);
        const float transformedPreviousY =
            safeCoordinate(mappedPrev.y(), safeSourceY);
        const float transformedVelocityX =
            safeCoordinate(mappedVelocity.x(), 0.0f);
        const float transformedVelocityY =
            safeCoordinate(mappedVelocity.y(), 0.0f);
        // VelocityAligned derives its angle from the already transformed
        // velocity in the shader. Adding the layer rotation here as well
        // would rotate moving particles twice. For a stationary particle the
        // shader uses its own rotation, so it still needs the layer offset.
        const bool alignedToVelocity =
            source.options.billboard == ArtifactCore::ParticleBillboardPolicy::VelocityAligned &&
            (static_cast<double>(transformedVelocityX) * transformedVelocityX +
             static_cast<double>(transformedVelocityY) * transformedVelocityY) > 0.000001;
        const float appliedRotationOffset = alignedToVelocity ? 0.0f : rotationOffsetDegrees;
        const float transformedRotation = std::isfinite(sourceRotation)
            ? std::clamp(sourceRotation + appliedRotationOffset,
                         -1000000.0f, 1000000.0f)
            : appliedRotationOffset;
        const float transformedAlpha = std::isfinite(sourceAlpha)
            ? std::clamp(sourceAlpha * safeOpacity, 0.0f, 1.0f)
            : 0.0f;
        const float sourceSize = std::isfinite(sourceSizeValue)
            ? std::clamp(sourceSizeValue, 0.0f, 1000000.0f)
            : 0.0f;
        // No minimum-size clamp: presets that shrink to zero (sparks, fire)
        // rely on size reaching 0 to make particles disappear at end of life.
        const float transformedSize =
            std::clamp(sourceSize * scale, 0.0f, 1000000.0f);
        float transformedStretch = 0.0f;
        if (!std::isfinite(sourceStretch) || sourceStretch <= 0.0f) {
            const float speed =
                std::isfinite(std::hypot(transformedVelocityX,
                                         transformedVelocityY))
                    ? static_cast<float>(std::hypot(transformedVelocityX,
                                                    transformedVelocityY))
                    : 0.0f;
            transformedStretch =
                std::clamp(1.0f + speed * 0.004f, 1.0f, 6.0f);
        } else {
            transformedStretch =
                std::clamp(sourceStretch, 1.0f, 1000000.0f);
        }

        v.r = safeColor(v.r);
        v.g = safeColor(v.g);
        v.b = safeColor(v.b);
        v.px = transformedX;
        v.py = transformedY;
        v.ppx = transformedPreviousX;
        v.ppy = transformedPreviousY;
        v.vx = transformedVelocityX;
        v.vy = transformedVelocityY;
        v.rotation = transformedRotation;
        v.a = transformedAlpha;
        v.size = transformedSize;
        v.stretch = transformedStretch;
    });

    return source;
}

ArtifactCore::ParticleRenderData toCoreParticleRenderData(
    const ParticleRenderData& source, float colorIntensity = 1.0f,
    float ringInnerRadius = 0.6f, bool animateRingInnerRadius = false,
    float ringInnerRadiusEnd = 0.6f)
{
    ArtifactCore::ParticleRenderData converted;
    converted.frameNumber = source.frameNumber;
    const auto* colorManager = ArtifactOCIOManager::instance();
    const bool convertGeneratedColors =
        colorManager->generatedColorPolicy() ==
        GeneratedColorPolicy::ConvertToWorkingSpace;
    const float safeIntensity = std::isfinite(colorIntensity)
        ? std::clamp(colorIntensity, 0.0f, 16.0f) : 1.0f;
    const float safeRingInnerRadius = std::isfinite(ringInnerRadius)
        ? std::clamp(ringInnerRadius, 0.0f, 0.98f) : 0.6f;
    const float safeRingInnerRadiusEnd = std::isfinite(ringInnerRadiusEnd)
        ? std::clamp(ringInnerRadiusEnd, 0.0f, 0.98f) : 0.6f;
    const auto finiteClamped = [](float value, float fallback,
                                  float minimum, float maximum) {
        return std::isfinite(value)
            ? std::clamp(value, minimum, maximum)
            : fallback;
    };
    converted.particles.resize(source.particles.size());
    ArtifactCore::Parallel::ForSize(
        0, source.particles.size(), source.particles.size(),
        [&](size_t index) {
        const auto& particle = source.particles[index];
        auto& vertex = converted.particles[index];
        vertex.px = finiteClamped(particle.px, 0.0f, -10000000.0f, 10000000.0f);
        vertex.py = finiteClamped(particle.py, 0.0f, -10000000.0f, 10000000.0f);
        vertex.pz = finiteClamped(particle.pz, 0.0f, -10000000.0f, 10000000.0f);
        vertex.ppx = finiteClamped(particle.ppx, 0.0f, -10000000.0f, 10000000.0f);
        vertex.ppy = finiteClamped(particle.ppy, 0.0f, -10000000.0f, 10000000.0f);
        // Shader ignores prevPosition.w. Preserve history identity through LOD and sorting.
        vertex.pad2 = static_cast<float>(particle.trailHandle);
        vertex.ppz = finiteClamped(particle.ppz, 0.0f, -10000000.0f, 10000000.0f);
        vertex.vx = finiteClamped(particle.vx, 0.0f, -1000000.0f, 1000000.0f);
        vertex.vy = finiteClamped(particle.vy, 0.0f, -1000000.0f, 1000000.0f);
        vertex.vz = finiteClamped(particle.vz, 0.0f, -1000000.0f, 1000000.0f);
        float ringLife = 0.0f;
        if (animateRingInnerRadius && std::isfinite(particle.age) &&
            std::isfinite(particle.lifetime) && particle.lifetime > 0.0f) {
            ringLife = std::clamp(particle.age / particle.lifetime, 0.0f, 1.0f);
        }
        vertex.pad1 = safeRingInnerRadius +
            (safeRingInnerRadiusEnd - safeRingInnerRadius) * ringLife;
        vertex.r = finiteClamped(particle.r, 0.0f, 0.0f, 1.0f);
        vertex.g = finiteClamped(particle.g, 0.0f, 0.0f, 1.0f);
        vertex.b = finiteClamped(particle.b, 0.0f, 0.0f, 1.0f);
        if (!convertGeneratedColors) {
            vertex.r *= safeIntensity;
            vertex.g *= safeIntensity;
            vertex.b *= safeIntensity;
        }
        vertex.a = finiteClamped(particle.a, 0.0f, 0.0f, 1.0f);
        // App scale is the particle radius in composition units. Core's
        // legacy billboard shader multiplies size by ten; compensate here
        // so saved presets do not produce 200-400px fire particles.
        vertex.size = finiteClamped(particle.size, 0.0f, 0.0f, 1000000.0f) * 0.1f;
        vertex.stretch = finiteClamped(particle.stretch, 1.0f, 1.0f, 1000000.0f);
        vertex.rotation = finiteClamped(particle.rotation, 0.0f, -1000000.0f, 1000000.0f);
        vertex.age = finiteClamped(particle.age, 0.0f, 0.0f, 1000000.0f);
        vertex.lifetime = finiteClamped(particle.lifetime, 1.0f, 0.001f, 1000000.0f);
        vertex.spriteRows = std::clamp(particle.spriteRows, 1, 1024);
        vertex.spriteCols = std::clamp(particle.spriteCols, 1, 1024);
        vertex.spriteFrame = std::clamp(
            particle.spriteFrame, 0, vertex.spriteRows * vertex.spriteCols - 1);
        // Per-particle texture flag for the GPU shader (position.w lane). Only
        // particles from the layer's single image emitter may sample the atlas;
        // procedural emitters keep the analytic falloff shape.
        vertex.pad0 = finiteClamped(particle.textureWeight, 0.0f, 0.0f, 1.0f);
    });
    // The OCIO manager owns mutable working-space state without a snapshot
    // API. Keep its conversion on the caller thread while the independent
    // numeric field conversion above runs in parallel.
    if (convertGeneratedColors) {
        for (auto& vertex : converted.particles) {
            const FloatColor renderColor = colorManager->generatedSrgbToWorkingColor(
                FloatColor(vertex.r, vertex.g, vertex.b, vertex.a));
            vertex.r = renderColor.r() * safeIntensity;
            vertex.g = renderColor.g() * safeIntensity;
            vertex.b = renderColor.b() * safeIntensity;
            vertex.a = renderColor.a();
        }
    }
    return converted;
}

// Maps the app-level render settings onto the Core GPU pipeline contract.
// Without this the GPU path always renders with the Core defaults
// (Additive / ScreenAligned / depthTest off) regardless of what the user
// picks in the properties panel.
ArtifactCore::ParticleRenderOptions coreRenderOptionsFromSettings(
    const ParticleRenderSettings& settings)
{
    ArtifactCore::ParticleRenderOptions options;
    switch (settings.blendMode) {
    case ParticleBlendMode::Additive:
        options.blend = ArtifactCore::ParticleBlendPolicy::Additive; break;
    case ParticleBlendMode::Subtractive:
        options.blend = ArtifactCore::ParticleBlendPolicy::Subtractive; break;
    case ParticleBlendMode::Normal:
        options.blend = ArtifactCore::ParticleBlendPolicy::Alpha; break;
    case ParticleBlendMode::Screen:
        options.blend = ArtifactCore::ParticleBlendPolicy::Screen; break;
    case ParticleBlendMode::Multiply:
        options.blend = ArtifactCore::ParticleBlendPolicy::Multiply; break;
    }
    switch (settings.billboardMode) {
    case ParticleRenderSettings::BillboardMode::None:
        options.billboard = ArtifactCore::ParticleBillboardPolicy::None; break;
    case ParticleRenderSettings::BillboardMode::ScreenAligned:
        options.billboard = ArtifactCore::ParticleBillboardPolicy::ScreenAligned; break;
    case ParticleRenderSettings::BillboardMode::ViewPlane:
        options.billboard = ArtifactCore::ParticleBillboardPolicy::ViewPlane; break;
    case ParticleRenderSettings::BillboardMode::VelocityAligned:
        options.billboard = ArtifactCore::ParticleBillboardPolicy::VelocityAligned; break;
    }
    switch (settings.falloffMode) {
    case ParticleRenderSettings::FalloffMode::GaussianDensity:
        options.falloff = ArtifactCore::ParticleFalloffMode::GaussianDensity; break;
    case ParticleRenderSettings::FalloffMode::HardCircle:
        options.falloff = ArtifactCore::ParticleFalloffMode::HardCircle; break;
    case ParticleRenderSettings::FalloffMode::Ring:
        options.falloff = ArtifactCore::ParticleFalloffMode::Ring; break;
    case ParticleRenderSettings::FalloffMode::Diamond:
        options.falloff = ArtifactCore::ParticleFalloffMode::Diamond; break;
    case ParticleRenderSettings::FalloffMode::Cross:
        options.falloff = ArtifactCore::ParticleFalloffMode::Cross; break;
    case ParticleRenderSettings::FalloffMode::SoftCircle:
    default:
        options.falloff = ArtifactCore::ParticleFalloffMode::SoftCircle; break;
    }
    options.depthTest = settings.depthTest;
    options.depthWrite = settings.depthWrite;
    return options;
}

// Sorts GPU-bound particles the same way the software QPainter path does
// (ParticleSystem::render). captureRenderData() preserves emitter order, so
// without this the GPU path ignores SortMode entirely. Distance uses the
// ParticleSystem camera position for parity with the software path; depth
// texture based soft-particle fading is intentionally out of scope here —
// the GPU pixel shader only does sprite-edge falloff.
void sortCoreParticleRenderData(
    ArtifactCore::ParticleRenderData& data,
    ParticleRenderSettings::SortMode sortMode,
    const QVector3D& cameraPosition)
{
    if (data.particles.size() < 2) {
        return;
    }
    switch (sortMode) {
    case ParticleRenderSettings::SortMode::Distance: {
        const auto finiteComponent = [](float value) {
            return std::isfinite(value)
                ? std::clamp(value, -1000000.0f, 1000000.0f)
                : 0.0f;
        };
        const float cx = finiteComponent(cameraPosition.x());
        const float cy = finiteComponent(cameraPosition.y());
        const float cz = finiteComponent(cameraPosition.z());
        std::stable_sort(
            data.particles.begin(), data.particles.end(),
            [cx, cy, cz](const ArtifactCore::ParticleVertex& a,
                         const ArtifactCore::ParticleVertex& b) {
                const float distA =
                    (a.px - cx) * (a.px - cx) +
                    (a.py - cy) * (a.py - cy) +
                    (a.pz - cz) * (a.pz - cz);
                const float distB =
                    (b.px - cx) * (b.px - cx) +
                    (b.py - cy) * (b.py - cy) +
                    (b.pz - cz) * (b.pz - cz);
                return distA > distB; // Far to near
            });
        break;
    }
    case ParticleRenderSettings::SortMode::OldestFirst:
        std::stable_sort(
            data.particles.begin(), data.particles.end(),
            [](const ArtifactCore::ParticleVertex& a,
               const ArtifactCore::ParticleVertex& b) {
                return a.age > b.age;
            });
        break;
    case ParticleRenderSettings::SortMode::YoungestFirst:
        std::stable_sort(
            data.particles.begin(), data.particles.end(),
            [](const ArtifactCore::ParticleVertex& a,
               const ArtifactCore::ParticleVertex& b) {
                return a.age < b.age;
            });
        break;
    case ParticleRenderSettings::SortMode::None:
    default:
        break;
    }
}

// Trails are submitted after the accepted particle draw. Read the emitter's
// history synchronously here, never through a queued pointer. Software keeps
// its legacy single segment, as do particles outside the history budget.
void emitParticleTrails(ArtifactIRenderer* renderer,
                        const ArtifactCore::ParticleRenderData& data,
                        const ParticleSystem& system,
                        const QTransform& transform, float widthScale)
{
    const auto& settings = system.renderSettings();
    if (!renderer || !settings.trailEnabled || data.particles.empty()) {
        return;
    }
    const float trailWidth = std::isfinite(settings.trailWidth)
        ? std::clamp(settings.trailWidth, 0.1f, 1000000.0f)
        : 0.1f;
    const float trailFade = std::isfinite(settings.trailFade)
        ? std::clamp(settings.trailFade, 0.0f, 1.0f)
        : 0.0f;
    const float scaledWidth = std::isfinite(widthScale) && widthScale > 0.0f
        ? trailWidth * widthScale
        : trailWidth;
    if (scaledWidth <= 0.0f || trailFade <= 0.0f) {
        return;
    }
    const auto finiteColor = [](float value) {
        return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
    };
    for (const auto& particle : data.particles) {
        if (settings.trailLength > 1 && particle.pad2 >= 1.0f && particle.pad2 <= 10240000.0f) {
            const int handle = static_cast<int>(particle.pad2) - 1;
            const int index = handle / 10000;
            const int slot = handle % 10000;
            const auto* emitter = index < system.emitterCount()
                ? system.emitters()[index].get() : nullptr;
            const int length = std::min(settings.trailLength, 64);
            float x = particle.px;
            float y = particle.py;
            const float opacity = finiteColor(particle.a) * trailFade;
            if (opacity <= 0.0f) continue;
            for (int age = 0; age < length; ++age) {
                QVector3D sample;
                if (!emitter || !emitter->trailPoint(slot, age, sample)) break;
                const QPointF mapped = transform.map(QPointF(sample.x(), sample.y()));
                const float sx = static_cast<float>(mapped.x());
                const float sy = static_cast<float>(mapped.y());
                if (!std::isfinite(sx) || !std::isfinite(sy)) break;
                const float dx = x - sx;
                const float dy = y - sy;
                if (dx * dx + dy * dy >= 1e-10f) {
                    const float weight = 1.0f - static_cast<float>(age) / length;
                    renderer->drawSolidLine(Detail::float2{sx, sy}, Detail::float2{x, y},
                        FloatColor(finiteColor(particle.r), finiteColor(particle.g),
                                   finiteColor(particle.b), opacity * weight),
                        scaledWidth * weight);
                }
                x = sx;
                y = sy;
            }
            continue;
        }
        const float dx = particle.px - particle.ppx;
        const float dy = particle.py - particle.ppy;
        if (!std::isfinite(dx) || !std::isfinite(dy) ||
            dx * dx + dy * dy < 1e-10f) {
            continue;
        }
        const float alpha = finiteColor(particle.a) * trailFade;
        if (alpha <= 0.0f) {
            continue;
        }
        renderer->drawSolidLine(
            Detail::float2{particle.ppx, particle.ppy},
            Detail::float2{particle.px, particle.py},
            FloatColor(finiteColor(particle.r), finiteColor(particle.g),
                       finiteColor(particle.b), alpha),
            scaledWidth);
    }
}

void boostDebugParticleRenderData(ArtifactCore::ParticleRenderData& data)
{
    const auto safeColor = [](float value) {
        return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
    };
    ArtifactCore::Parallel::ForSize(
        0, data.particles.size(), data.particles.size(),
        [&](size_t index) {
        auto& particle = data.particles[index];
        const float safeSize = std::isfinite(particle.size)
            ? std::clamp(particle.size, 0.0f, 1000000.0f)
            : 0.0f;
        particle.size = std::clamp(std::max(18.0f, safeSize * 4.0f), 18.0f, 1000000.0f);
        particle.a = 1.0f;
        particle.r = std::clamp(safeColor(particle.r) * 1.15f + 0.20f, 0.0f, 1.0f);
        particle.g = std::clamp(safeColor(particle.g) * 1.15f + 0.20f, 0.0f, 1.0f);
        particle.b = std::clamp(safeColor(particle.b) * 1.15f + 0.20f, 0.0f, 1.0f);
    });
}

QVector3D defaultEmitterPositionForPreset(const QString& presetName,
                                          int width,
                                          int height)
{
    const float w = static_cast<float>(std::max(1, width));
    const float h = static_cast<float>(std::max(1, height));
    if (presetName == QStringLiteral("rain") ||
        presetName == QStringLiteral("snow") ||
        presetName == QStringLiteral("leaves") ||
        presetName == QStringLiteral("pollen") ||
        presetName == QStringLiteral("confetti")) {
        return QVector3D(w * 0.5f, h * 0.18f, 0.0f);
    }
    if (presetName == QStringLiteral("splash") ||
        presetName == QStringLiteral("fountain")) {
        return QVector3D(w * 0.5f, h * 0.78f, 0.0f);
    }
    return QVector3D(w * 0.5f, h * 0.5f, 0.0f);
}

} // namespace

ArtifactCore::ParticleRenderData applyParticleRenderLOD(
    ArtifactCore::ParticleRenderData source,
    float screenScale);

// ==================== ArtifactParticleLayer::Impl ====================

class ArtifactParticleLayer::Impl {
public:
    std::unique_ptr<ParticleSystem> particleSystem;
    std::vector<EmitterParams> savedEmitterParams;
    QImage cachedFrame;
    int64_t cachedFrameNumber = -1;
    bool playing = true;
    QString presetName = QStringLiteral("Custom");
    float lastTime = 0.0f;
    bool simulationReusable = false;
    int width = 1920;
    int height = 1080;
    int selectedEffectorIndex = -1;
    bool shapeTargetEnabled = false;
    ArtifactCore::LayerID shapeTargetLayerId;
    float shapeTargetStrength = 180.0f;
    ArtifactCore::ArtifactArray<QVector3D> shapeTargetPoints;
    ArtifactCore::ArtifactArray<QPointF> localShapeTargetPoints;
    ArtifactCore::ArtifactArray<ArtifactCore::PathTriangle> shapeTargetTriangles;
    ArtifactCore::ArtifactArray<double> shapeTargetCumulativeAreas;
    ArtifactCore::LayerID shapeTargetTriangleCacheLayerId;
    std::uint64_t shapeTargetTriangleCacheRevision = 0;
    bool shapeTargetTriangleCacheValid = false;
    ArtifactCore::LayerID cachedShapeTargetLayerId;
    std::uint64_t cachedShapeTargetRevision = 0;
    ArtifactCore::LayerID unsupportedShapeTargetLayerId;
    std::uint64_t unsupportedShapeTargetRevision = 0;
    QTransform cachedShapeTargetGlobal;
    QTransform cachedParticleGlobal;
    float cachedShapeTargetStrength = -1.0f;
    std::size_t cachedShapeTargetEmitterCount = 0;
    bool shapeTargetCacheValid = false;

    void invalidateSimulationForShapeTargetChange()
    {
        if (particleSystem) particleSystem->clear();
        simulationReusable = false;
        lastTime = 0.0f;
        cachedFrame = QImage();
        cachedFrameNumber = -1;
    }

    void clearEmitterShapeTargets()
    {
        if (!particleSystem) return;
        for (const auto& emitter : particleSystem->emitters()) {
            if (emitter) emitter->setShapeTargetPoints(nullptr, 0, 0.0f);
        }
        cachedShapeTargetEmitterCount = particleSystem->emitters().size();
    }

    void applyShapeTargetPointsToEmitters()
    {
        if (!particleSystem) return;
        // Keep emitter-owned copies bounded across the persisted 1024-emitter
        // limit; each emitter still receives at least one deterministic sample.
        constexpr std::size_t kMaxEmitterShapeTargetPointCopies = 65536;
        const auto& emitters = particleSystem->emitters();
        const std::size_t emitterCount = emitters.size();
        const std::size_t pointsPerEmitter = emitterCount == 0
            ? 0
            : std::min(shapeTargetPoints.size(), std::max<std::size_t>(
                  1, kMaxEmitterShapeTargetPointCopies / emitterCount));
        for (const auto& emitter : emitters) {
            if (emitter) emitter->setShapeTargetPoints(
                shapeTargetPoints.data(), pointsPerEmitter, shapeTargetStrength);
        }
        cachedShapeTargetEmitterCount = emitterCount;
    }

    void refreshShapeTarget(ArtifactParticleLayer* owner)
    {
        const auto clearTarget = [this]() {
            const bool hadTarget = shapeTargetCacheValid || !shapeTargetPoints.isEmpty();
            shapeTargetPoints.removeAll();
            localShapeTargetPoints.removeAll();
            shapeTargetCacheValid = false;
            if (hadTarget) invalidateSimulationForShapeTargetChange();
            clearEmitterShapeTargets();
        };
        if (!owner) return;
        if (!shapeTargetCacheValid && shapeTargetPoints.isEmpty() &&
            (owner->is3D() || !shapeTargetEnabled || shapeTargetLayerId.isNil())) {
            return;
        }
        if (owner->is3D()) {
            if (shapeTargetCacheValid || !shapeTargetPoints.isEmpty()) {
                clearTarget();
            }
            return;
        }
        if (!shapeTargetEnabled || shapeTargetLayerId.isNil()) {
            if (shapeTargetCacheValid || !shapeTargetPoints.isEmpty()) {
                clearTarget();
            }
            return;
        }

        auto* composition = owner->composition();
        if (!composition) { clearTarget(); return; }
        auto* comp = static_cast<ArtifactAbstractComposition*>(composition);
        const ArtifactCore::LayerID& targetId = shapeTargetLayerId;
        if (targetId == owner->id()) {
            if (unsupportedShapeTargetLayerId == targetId &&
                unsupportedShapeTargetRevision == 0 && !shapeTargetCacheValid) {
                return;
            }
            clearTarget();
            unsupportedShapeTargetLayerId = targetId;
            unsupportedShapeTargetRevision = 0;
            return;
        }
        const auto targetRef = comp->layerById(targetId);
        auto* target = targetRef.get();
        if (!target) {
            if (unsupportedShapeTargetLayerId == shapeTargetLayerId &&
                unsupportedShapeTargetRevision == 0 && !shapeTargetCacheValid) {
                return;
            }
            clearTarget();
            unsupportedShapeTargetLayerId = shapeTargetLayerId;
            unsupportedShapeTargetRevision = 0;
            return;
        }

        std::uint64_t revision = 0;
        const auto* shapeTarget = dynamic_cast<const ArtifactShapeLayer*>(target);
        const auto* textTarget = dynamic_cast<const ArtifactTextLayer*>(target);
        if (shapeTarget) {
            revision = shapeTarget->contentRevision();
        } else if (textTarget) {
            revision = textTarget->contentRevision();
        } else {
            clearTarget();
            unsupportedShapeTargetLayerId = ArtifactCore::LayerID();
            unsupportedShapeTargetRevision = 0;
            return;
        }

        if (unsupportedShapeTargetLayerId == shapeTargetLayerId &&
            unsupportedShapeTargetRevision == revision &&
            !shapeTargetCacheValid) {
            return;
        }

        const QTransform targetGlobal = target->getGlobalTransformAt(0);
        const QTransform particleGlobal = owner->getGlobalTransformAt(0);
        // The initial feature contract is a static target. Resolve both
        // coordinate frames at simulation origin so direct seeks and forward
        // playback cannot bind an entire replay to different animated poses.
        if (shapeTargetCacheValid && cachedShapeTargetLayerId == targetId &&
            cachedShapeTargetRevision == revision &&
            cachedShapeTargetStrength == shapeTargetStrength &&
            cachedShapeTargetGlobal == targetGlobal &&
            cachedParticleGlobal == particleGlobal &&
            cachedShapeTargetEmitterCount == particleSystem->emitters().size()) {
            return;
        }
        const bool geometryChanged = !shapeTargetCacheValid ||
            cachedShapeTargetLayerId != shapeTargetLayerId ||
            cachedShapeTargetRevision != revision;
        const bool transformChanged = !shapeTargetCacheValid ||
            cachedShapeTargetGlobal != targetGlobal ||
            cachedParticleGlobal != particleGlobal;
        if (geometryChanged || transformChanged) {
            const auto hasAnimatedTransform = [comp](
                const ArtifactAbstractLayer* sourceLayer) {
                static const std::array<QString, 9> transformPaths = {
                    QStringLiteral("transform.position.x"),
                    QStringLiteral("transform.position.y"),
                    QStringLiteral("transform.scale.x"),
                    QStringLiteral("transform.scale.y"),
                    QStringLiteral("transform.rotation"),
                    QStringLiteral("transform.anchor.x"),
                    QStringLiteral("transform.anchor.y"),
                    QStringLiteral("transform.initialRotation"),
                    QStringLiteral("transform.autoOrient")};
                const ArtifactAbstractLayer* cursor = sourceLayer;
                for (int depth = 0; cursor && depth < 32; ++depth) {
                    for (const QString& path : transformPaths) {
                        const auto property = cursor->getProperty(path);
                        if (property && property->hasKeyFrames()) return true;
                    }
                    const ArtifactCore::LayerID parentId = cursor->parentLayerId();
                    if (parentId.isNil()) break;
                    const auto parent = comp->layerById(parentId);
                    cursor = parent.get();
                }
                return false;
            };
            if (hasAnimatedTransform(owner) || hasAnimatedTransform(target)) {
                clearTarget();
                unsupportedShapeTargetLayerId = shapeTargetLayerId;
                unsupportedShapeTargetRevision = revision;
                return;
            }
        }
        if (geometryChanged) {
            bool unsupportedGeometry = false;
            if (const auto* shape = dynamic_cast<const ArtifactShapeLayer*>(target)) {
                unsupportedGeometry =
                    shape->hasAnimatedGeometryForParticleTarget();
            } else if (const auto* text = dynamic_cast<const ArtifactTextLayer*>(target)) {
                unsupportedGeometry =
                    !text->supportsStaticShapeTargetSampling();
            }
            if (unsupportedGeometry) {
                clearTarget();
                unsupportedShapeTargetLayerId = shapeTargetLayerId;
                unsupportedShapeTargetRevision = revision;
                return;
            }
            unsupportedShapeTargetLayerId = ArtifactCore::LayerID();
        }
        bool invertible = false;
        const QTransform compositionToParticle = particleGlobal.inverted(&invertible);
        if (!invertible) { clearTarget(); return; }

        const bool targetSnapshotChanged = !shapeTargetCacheValid ||
            cachedShapeTargetLayerId != shapeTargetLayerId ||
            cachedShapeTargetRevision != revision ||
            cachedShapeTargetGlobal != targetGlobal ||
            cachedParticleGlobal != particleGlobal ||
            cachedShapeTargetStrength != shapeTargetStrength;
        if (targetSnapshotChanged) {
            invalidateSimulationForShapeTargetChange();
        }

        if (geometryChanged) {
            localShapeTargetPoints.removeAll();
            std::vector<ArtifactCore::ShapePath> shapeFillPaths;
            if (const auto* shape =
                    dynamic_cast<const ArtifactShapeLayer*>(target)) {
                shapeFillPaths = shape->nativeShapeFillPathsForParticleTarget();
            }
            if (!shapeTargetTriangleCacheValid ||
                shapeTargetTriangleCacheLayerId != shapeTargetLayerId ||
                shapeTargetTriangleCacheRevision != revision) {
                shapeTargetTriangles.removeAll();
                shapeTargetCumulativeAreas.removeAll();
                shapeTargetTriangleCacheValid = false;
            }
            double totalArea = shapeTargetTriangleCacheValid &&
                    !shapeTargetCumulativeAreas.isEmpty()
                ? shapeTargetCumulativeAreas[shapeTargetCumulativeAreas.size() - 1]
                : 0.0;
            if (!shapeTargetTriangleCacheValid) {
                if (!shapeFillPaths.empty()) {
                    for (const auto& path : shapeFillPaths) {
                        for (const auto& triangle : path.triangulate(0.25)) {
                            const double area = std::abs(
                                (triangle.p1.x() - triangle.p0.x()) *
                                    (triangle.p2.y() - triangle.p0.y()) -
                                (triangle.p1.y() - triangle.p0.y()) *
                                    (triangle.p2.x() - triangle.p0.x())) * 0.5;
                            if (!std::isfinite(area) || area <= 1.0e-9 ||
                                !std::isfinite(totalArea + area)) continue;
                            totalArea += area;
                            shapeTargetTriangles.append(triangle);
                            shapeTargetCumulativeAreas.append(totalArea);
                        }
                    }
                }
                shapeTargetTriangleCacheLayerId = shapeTargetLayerId;
                shapeTargetTriangleCacheRevision = revision;
                shapeTargetTriangleCacheValid = true;
            }

            if (shapeTargetTriangles.isEmpty()) {
                if (const auto* text = dynamic_cast<const ArtifactTextLayer*>(target)) {
                    const auto seed = particleShapeTargetSeed(shapeTargetLayerId.toString());
                    localShapeTargetPoints.reserve(4096);
                    localShapeTargetPoints.resize(4096);
                    std::size_t sampledCount = 0;
                    if (!text->sampleFillPoints(localShapeTargetPoints.data(),
                                                localShapeTargetPoints.size(),
                                                sampledCount, seed)) {
                        sampledCount = 0;
                    }
                    localShapeTargetPoints.resize(sampledCount);
                }
            } else if (totalArea > 1.0e-9) {
                localShapeTargetPoints.reserve(4096);
                std::uint32_t state = particleShapeTargetSeed(shapeTargetLayerId.toString());
                if (state == 0) state = 0x85ebca6bu;
                const auto nextUnit = [&state]() {
                    state ^= state << 13;
                    state ^= state >> 17;
                    state ^= state << 5;
                    return static_cast<double>(state) / 4294967296.0;
                };
                constexpr std::size_t kTargetPointCount = 4096;
                constexpr std::size_t kMaxSampleAttempts =
                    kTargetPointCount * 64;
                std::size_t attempts = 0;
                while (localShapeTargetPoints.size() < kTargetPointCount &&
                       attempts++ < kMaxSampleAttempts) {
                    const double sample = nextUnit() * totalArea;
                    const auto found = std::lower_bound(
                        shapeTargetCumulativeAreas.begin(),
                        shapeTargetCumulativeAreas.end(), sample);
                    const std::size_t triangleIndex =
                        found == shapeTargetCumulativeAreas.end()
                        ? shapeTargetTriangles.size() - 1
                        : static_cast<std::size_t>(found -
                            shapeTargetCumulativeAreas.begin());
                    const auto& triangle = shapeTargetTriangles[triangleIndex];
                    const double root = std::sqrt(nextUnit());
                    const double v = nextUnit();
                    const double w0 = 1.0 - root;
                    const double w1 = root * (1.0 - v);
                    const double w2 = root * v;
                    const QPointF point(
                        triangle.p0.x() * w0 + triangle.p1.x() * w1 + triangle.p2.x() * w2,
                        triangle.p0.y() * w0 + triangle.p1.y() * w1 + triangle.p2.y() * w2);
                    // Shape triangles come from the normalized visible-fill
                    // path, whose triangulation already honors fill rules and
                    // holes. ShapePath::contains() flattens that same geometry
                    // on every call, so repeating it for up to 4096 samples
                    // adds work without changing the accepted region.
                    localShapeTargetPoints.append(point);
                }
            }
        }

        if (!geometryChanged && !transformChanged &&
            cachedShapeTargetStrength == shapeTargetStrength) {
            if (particleSystem && cachedShapeTargetEmitterCount !=
                    particleSystem->emitters().size()) {
                applyShapeTargetPointsToEmitters();
            }
            return;
        }

        shapeTargetPoints.removeAll();
        shapeTargetPoints.reserve(localShapeTargetPoints.size());
        for (const QPointF& point : localShapeTargetPoints) {
            const QPointF compositionPoint = targetGlobal.map(point);
            const QPointF localPoint = compositionToParticle.map(compositionPoint);
            if (!std::isfinite(localPoint.x()) || !std::isfinite(localPoint.y())) continue;
            shapeTargetPoints.append(QVector3D(
                static_cast<float>(std::clamp(localPoint.x(), -10000000.0, 10000000.0)),
                static_cast<float>(std::clamp(localPoint.y(), -10000000.0, 10000000.0)),
                0.0f));
        }

        cachedShapeTargetLayerId = shapeTargetLayerId;
        cachedShapeTargetRevision = revision;
        cachedShapeTargetGlobal = targetGlobal;
        cachedParticleGlobal = particleGlobal;
        cachedShapeTargetStrength = shapeTargetStrength;
        shapeTargetCacheValid = true;
        applyShapeTargetPointsToEmitters();
    }

    // GPU atlas registration cache. Phase 1 keeps one atlas per layer; the
    // texture stays owned by the renderer for its lifetime.
    struct GpuAtlasBinding {
        QString path;
        ArtifactCore::ParticleTextureId textureId = 0;
        std::uint64_t generation = 0;
        bool failed = false;
    };
    GpuAtlasBinding gpuAtlas;

    // Cached filesystem classification for emitter texture paths. A small
    // fixed-size ring keeps a steady frame from calling QFileInfo::isDir()
    // (a filesystem stat) once per emitter per draw.
    struct PathKindCache {
        QString path;
        bool directory = false;
        bool valid = false;
    };
    std::array<PathKindCache, 4> pathKindCache{};
    std::size_t pathKindCursor = 0;

    bool isSequencePath(const QString& path)
    {
        if (path.isEmpty()) {
            return false;
        }
        for (const auto& entry : pathKindCache) {
            if (entry.valid && entry.path == path) {
                return entry.directory;
            }
        }
        PathKindCache& entry = pathKindCache[pathKindCursor];
        pathKindCursor = (pathKindCursor + 1) % pathKindCache.size();
        entry.path = path;
        entry.directory = QFileInfo(path).isDir();
        entry.valid = true;
        return entry.directory;
    }

    // The GPU particle shader samples exactly one atlas per draw. A layer that
    // needs a per-frame sequence or several distinct atlases keeps the existing
    // CPU flipbook path, which already handles those cases.
    bool requiresCpuFlipbookPath()
    {
        if (!particleSystem) {
            return false;
        }
        int singleImageAtlasCount = 0;
        for (const auto& emitter : particleSystem->emitters()) {
            if (!emitter) {
                continue;
            }
            const QString& path = emitter->params().texturePath;
            if (path.isEmpty()) {
                continue;
            }
            if (isSequencePath(path)) {
                return true;
            }
            ++singleImageAtlasCount;
        }
        return singleImageAtlasCount > 1;
    }

    // Phase 1 limitation: one GPU atlas per particle layer. Exactly one
    // single-image emitter is supported; other emitters keep procedural shapes.
    const EmitterParams* firstGpuAtlasParams()
    {
        if (!particleSystem) {
            return nullptr;
        }
        for (const auto& emitter : particleSystem->emitters()) {
            if (!emitter) {
                continue;
            }
            const EmitterParams& params = emitter->params();
            if (!params.texturePath.isEmpty() &&
                !isSequencePath(params.texturePath)) {
                return &params;
            }
        }
        return nullptr;
    }

    ArtifactCore::ParticleTextureId resolveParticleTextureId(
        ArtifactIRenderer* renderer)
    {
        if (!renderer || !particleSystem) {
            return 0;
        }
        const EmitterParams* params = firstGpuAtlasParams();
        if (!params) {
            return 0;
        }
        const std::uint64_t generation = renderer->particleTextureGeneration();
        if (gpuAtlas.generation == generation &&
            gpuAtlas.path == params->texturePath) {
            return gpuAtlas.failed ? 0 : gpuAtlas.textureId;
        }

        // Cold path: path changed or the renderer was recreated.
        if (gpuAtlas.textureId != 0 && gpuAtlas.generation == generation) {
            // Same renderer, different atlas: drop the previous registration.
            // Queued packets hold their own view reference, so this cannot pull
            // a texture out from under an in-flight submission.
            renderer->releaseParticleTexture(gpuAtlas.textureId);
        }
        gpuAtlas = GpuAtlasBinding{};
        gpuAtlas.path = params->texturePath;
        gpuAtlas.generation = generation;

        QImage image(gpuAtlas.path);
        if (image.isNull()) {
            gpuAtlas.failed = true;
            return 0;
        }
        if (image.format() != QImage::Format_RGBA8888) {
            image = image.convertToFormat(QImage::Format_RGBA8888);
        }
        if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
            gpuAtlas.failed = true;
            return 0;
        }
        ArtifactCore::ParticleTextureUpload upload;
        upload.rgba8 = image.constBits();
        upload.width = image.width();
        upload.height = image.height();
        upload.rowStride = static_cast<int>(image.bytesPerLine());
        gpuAtlas.textureId = renderer->registerParticleTexture(upload);
        // registerParticleTexture() may have lazily created the particle
        // renderer, so re-read the generation it now reports. Otherwise the
        // next frame would see a generation mismatch and upload again.
        gpuAtlas.generation = renderer->particleTextureGeneration();
        if (gpuAtlas.textureId == 0) {
            gpuAtlas.failed = true;
            return 0;
        }
        return gpuAtlas.textureId;
    }
    
    Impl() {
        particleSystem = std::make_unique<ParticleSystem>();
    }

    void rebuildSavedEmitterParamsFromSystem()
    {
        savedEmitterParams.clear();
        if (!particleSystem) {
            return;
        }
        savedEmitterParams.reserve(particleSystem->emitters().size());
        for (const auto& emitter : particleSystem->emitters()) {
            if (!emitter) {
                continue;
            }
            savedEmitterParams.push_back(emitter->params());
        }
    }

    void scaleEmitterPositions(float scaleX, float scaleY)
    {
        for (const auto& emitter : particleSystem->emitters()) {
            if (!emitter) {
                continue;
            }
            auto params = emitter->params();
            params.position = QVector3D(params.position.x() * scaleX,
                                        params.position.y() * scaleY,
                                        params.position.z());
            emitter->setParams(params);
        }
        rebuildSavedEmitterParamsFromSystem();
    }

    ParticleEmitter* primaryEmitter()
    {
        return firstEmitterOrCreate(particleSystem.get());
    }

    std::optional<EmitterParams> primaryEmitterParams() const
    {
        if (!savedEmitterParams.empty()) {
            return savedEmitterParams.front();
        }
        if (!particleSystem) {
            return std::nullopt;
        }
        const auto& emitters = particleSystem->emitters();
        if (emitters.empty() || !emitters.front()) {
            return std::nullopt;
        }
        return emitters.front()->params();
    }

    bool applyPrimaryEmitterParams(const std::function<void(EmitterParams&)>& mutator)
    {
        auto* emitter = primaryEmitter();
        if (!emitter) {
            return false;
        }
        auto params = emitter->params();
        mutator(params);
        emitter->setParams(params);
        rebuildSavedEmitterParamsFromSystem();
        return true;
    }
};

// ==================== ArtifactParticleLayer ====================

ArtifactParticleLayer::ArtifactParticleLayer()
    : ArtifactAbstractLayer()
    , impl_(new Impl())
{
    // This class is the canonical 2D identity. The JSON factory migrates old
    // Particle + is3D=true documents to ArtifactParticle3DLayer.
    setIs3D(false);
    createParticleSystem();
}

ArtifactParticleLayer::~ArtifactParticleLayer()
{
    delete impl_;
}

void ArtifactParticleLayer::draw(ArtifactIRenderer* renderer)
{
    if (!renderer || !impl_->particleSystem) {
        return;
    }

    const int64_t frameNumber = currentFrame();
    const bool rendererReady = renderer->isInitialized();
    // Sequence directories and multiple distinct atlases still need the CPU
    // flipbook path; a single image atlas is uploaded once and sampled by the
    // GPU particle shader.
    const bool useImageFlipbookPath = !is3D() &&
        impl_->requiresCpuFlipbookPath();
    impl_->refreshShapeTarget(this);
    // 1. 決定論的なシミュレーション状態の更新
    // ※ goToFrame は内部で reset() と forward simulation を行う
    float fps = 30.0f;
    if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
        fps = safeParticleFps(comp->frameRate().framerate());
    }
    // フレーム0でも最低1フレーム分のシミュレーションを走らせて初期パーティクルを生成する
    const float simulatedFrameTime = safeParticleFrameTime(
        std::max(int64_t{1}, frameNumber), fps);
    impl_->particleSystem->goToFrame(std::max(int64_t{1}, frameNumber), fps,
                                   impl_->simulationReusable);
    impl_->simulationReusable = true;
    // goToFrame() above fully re-simulates without touching lastTime. Sync it
    // so the software path (renderToImage) does not apply a second update
    // from a stale base time when the GPU entry is skipped.
    impl_->lastTime = simulatedFrameTime;

    // 2. GPU レンダリングパス
    // Diligent 経路が使える場合は billboard 描画を優先し、ここではソフト描画へ落とさない
    if (rendererReady && !useImageFlipbookPath) {
        const auto sourceData = impl_->particleSystem->captureRenderData();
        auto coreData = toCoreParticleRenderData(
            sourceData, impl_->particleSystem->renderSettings().colorIntensity,
            impl_->particleSystem->renderSettings().ringInnerRadius,
            impl_->particleSystem->renderSettings().animateRingInnerRadius,
            impl_->particleSystem->renderSettings().ringInnerRadiusEnd);
        coreData.options = coreRenderOptionsFromSettings(
            impl_->particleSystem->renderSettings());
        const QTransform globalTransform = getGlobalTransform();
        const float screenScale = std::max(std::hypot(globalTransform.m11(), globalTransform.m21()),
                                           std::hypot(globalTransform.m12(), globalTransform.m22()));
        auto lodData = impl_->particleSystem->renderSettings().fullParticleDensity
            ? std::move(coreData)
            : applyParticleRenderLOD(std::move(coreData), screenScale);
        // Single-image atlases are sampled on the GPU in the 2D billboard path.
        // The 3D camera path keeps procedural shapes: it was procedural before
        // Phase 1 and its view-space billboard flips UV.y. An unloadable file or
        // a stale renderer generation also leaves the id at 0.
        lodData.textureId = is3D()
            ? 0
            : impl_->resolveParticleTextureId(renderer);
        // GPU path parity: captureRenderData() is emitter-ordered, so apply
        // the layer SortMode here like the software path does. Depth-aware
        // soft particles need a scene-depth SRV and stay software-only;
        // the GPU shader keeps sprite-edge falloff.
        sortCoreParticleRenderData(
            lodData,
            impl_->particleSystem->renderSettings().sortMode,
            impl_->particleSystem->cameraPosition());
        bool gpuParticleDrawAccepted = false;
        const bool hasLodParticles = !lodData.particles.empty();
        if (hasLodParticles) {
            // 3D particle layers must not collapse (px, py, vx, vy) through a
            // 2D QTransform — CompositionRenderController bundles the 3D
            // view/proj matrices through set3DCameraMatrices() and the
            // ParticleRenderer reads particleViewMatrix_ / particleProjMatrix_
            // when particle3DCameraActive_ is true. Keep the source positions
            // intact so 3D camera orbit moves the billboards correctly.
            if (is3D()) {
                const QMatrix4x4 modelRows = getGlobalTransform4x4().transposed();
                std::copy_n(modelRows.constData(), lodData.modelMatrix.size(),
                            lodData.modelMatrix.begin());
                const float safeOpacity = std::isfinite(opacity())
                    ? std::clamp(opacity(), 0.0f, 1.0f)
                    : 0.0f;
                ArtifactCore::Parallel::ForSize(
                    0, lodData.particles.size(), lodData.particles.size(),
                    [&](size_t index) {
                    auto& particle = lodData.particles[index];
                    particle.a = std::isfinite(particle.a)
                        ? std::clamp(particle.a * safeOpacity, 0.0f, 1.0f)
                        : 0.0f;
                });
                renderer->drawParticles(std::move(lodData));
            } else {
                const ArtifactCore::ParticleRenderData renderData =
                    transformParticleRenderData(std::move(lodData),
                                                globalTransform, opacity());
                renderer->drawParticles(renderData);
                // Trails only after an accepted draw: rejected draws leave
                // nothing queued, and stray line packets would ghost onto a
                // later frame (the software fallback redraws trails itself).
                if (renderer->particleDrawQueued()) {
                    emitParticleTrails(renderer, renderData,
                                       *impl_->particleSystem, globalTransform, screenScale);
                }
            }
            gpuParticleDrawAccepted =
                renderer->particleDrawQueued();
        } else {
            // Refresh the renderer's empty-state diagnostic for debugger
            // snapshots, even though no GPU acceptance query is needed here.
            renderer->drawParticles(lodData);
        }
        if (gpuParticleDrawAccepted || !hasLodParticles) {
            const auto size = sourceSize();
            drawFractureOverlay(renderer, getGlobalTransform4x4(), QSizeF(size.width, size.height), opacity());
            return;
        }
        // GPU entry rejected (no-rtv / invalid-viewport / device-null / …).
        // Fall through so the layer is not left completely blank.
    }

    // 3. ソフトウェアフォールバックパス
    // renderer が未初期化のときだけ従来の QPainter 描画を使う
    if (frameNumber != impl_->cachedFrameNumber || impl_->cachedFrame.isNull()) {
        float fallbackFps = 30.0f;
        if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
            fallbackFps = safeParticleFps(comp->frameRate().framerate());
        }
        const float time = safeParticleFrameTime(
            std::max(int64_t{1}, frameNumber), fallbackFps);
        impl_->cachedFrame = renderFrame(std::max(1, impl_->width),
                                         std::max(1, impl_->height),
                                         time);
        impl_->cachedFrameNumber = frameNumber;
    }

    if (impl_->cachedFrame.isNull()) {
        return;
    }

    renderer->drawSprite(
        0.0f,
        0.0f,
        static_cast<float>(impl_->cachedFrame.width()),
        static_cast<float>(impl_->cachedFrame.height()),
        impl_->cachedFrame,
        opacity());

    const auto size = sourceSize();
    drawFractureOverlay(renderer, getGlobalTransform4x4(), QSizeF(size.width, size.height), opacity());
}

bool ArtifactParticleLayer::drawSurfaceGPU(ArtifactIRenderer* renderer,
                                           const QTransform& surfaceMap,
                                           int64_t frameNumber)
{
    if (!renderer || !impl_->particleSystem) {
        return false;
    }
    if (is3D()) {
        // The 3D camera path bakes view/proj matrices from the composition;
        // a layer-local surface has no meaning there. Use draw() instead.
        return false;
    }
    if (!renderer->isInitialized()) {
        return false;
    }
    if (impl_->requiresCpuFlipbookPath()) {
        // Sequence directories and multi-atlas layers are decoded per frame on
        // the CPU path; callers fall back to renderFrame() when this is false.
        return false;
    }

    // Deterministic simulation state, mirroring draw().
    float fps = 30.0f;
    if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
        fps = safeParticleFps(comp->frameRate().framerate());
    }
    const float simulatedFrameTime = safeParticleFrameTime(
        std::max(int64_t{1}, frameNumber), fps);
    impl_->refreshShapeTarget(this);
    impl_->particleSystem->goToFrame(std::max(int64_t{1}, frameNumber), fps,
                                     impl_->simulationReusable);
    impl_->simulationReusable = true;
    impl_->lastTime = simulatedFrameTime;

    const auto sourceData = impl_->particleSystem->captureRenderData();
    auto coreData = toCoreParticleRenderData(
        sourceData, impl_->particleSystem->renderSettings().colorIntensity,
        impl_->particleSystem->renderSettings().ringInnerRadius,
        impl_->particleSystem->renderSettings().animateRingInnerRadius,
        impl_->particleSystem->renderSettings().ringInnerRadiusEnd);
    coreData.options = coreRenderOptionsFromSettings(
        impl_->particleSystem->renderSettings());
    const float surfaceScale = std::max(std::hypot(surfaceMap.m11(), surfaceMap.m21()),
                                        std::hypot(surfaceMap.m12(), surfaceMap.m22()));
    auto lodData = impl_->particleSystem->renderSettings().fullParticleDensity
        ? std::move(coreData)
        : applyParticleRenderLOD(std::move(coreData), surfaceScale);
    lodData.textureId = impl_->resolveParticleTextureId(renderer);
    sortCoreParticleRenderData(
        lodData,
        impl_->particleSystem->renderSettings().sortMode,
        impl_->particleSystem->cameraPosition());
    if (lodData.particles.empty()) {
        // Keep the renderer's empty-state diagnostic consistent with draw().
        renderer->drawParticles(lodData);
        return true;
    }
    // Surface compositing applies layer opacity afterwards: keep vertex
    // alpha at full layer strength here.
    ArtifactCore::ParticleRenderData renderData =
        transformParticleRenderData(std::move(lodData), surfaceMap, 1.0f);
    renderer->drawParticles(renderData);
    if (!renderer->particleDrawQueued()) {
        return false;
    }
    emitParticleTrails(renderer, renderData,
                       *impl_->particleSystem, surfaceMap, surfaceScale);
    return true;
}

void ArtifactParticleLayer::setCachedSurface(const QImage& image, int64_t frame)
{
    impl_->cachedFrame = image;
    impl_->cachedFrameNumber = frame;
}

QRectF ArtifactParticleLayer::localBounds() const
{
    if (!impl_) {
        return QRectF();
    }
    const int width = std::max(0, impl_->width);
    const int height = std::max(0, impl_->height);
    if (width <= 0 || height <= 0) {
        return QRectF();
    }
    return QRectF(0.0, 0.0, static_cast<qreal>(width), static_cast<qreal>(height));
}

QString ArtifactParticleLayer::debugState() const
{
    if (!impl_ || !impl_->particleSystem) {
        return QStringLiteral("<no particle system>");
    }

    const auto& rs = impl_->particleSystem->renderSettings();
    const auto sourceData = impl_->particleSystem->captureRenderData();
    const int emitterCount = impl_->particleSystem->emitterCount();
    return QStringLiteral("playing=%1 emitters=%2 alive=%3 blend=%4 billboard=%5 sort=%6 depthTest=%7 depthWrite=%8 cachedFrame=%9 timeScale=%10 bounds={%11} soft=%12 texture=%13")
        .arg(impl_->playing ? QStringLiteral("true") : QStringLiteral("false"))
        .arg(emitterCount)
        .arg(sourceData.particles.size())
        .arg(static_cast<int>(rs.blendMode))
        .arg(static_cast<int>(rs.billboardMode))
        .arg(static_cast<int>(rs.sortMode))
        .arg(rs.depthTest ? QStringLiteral("true") : QStringLiteral("false"))
        .arg(rs.depthWrite ? QStringLiteral("true") : QStringLiteral("false"))
        .arg(impl_->cachedFrameNumber)
        .arg(QString::number(impl_->particleSystem->timeScale(), 'f', 3))
        .arg(contentBoundsSummary())
        .arg(rs.softParticles ? QStringLiteral("true(software-only)")
                              : QStringLiteral("false"))
        .arg(impl_->gpuAtlas.textureId != 0
                 ? QStringLiteral("gpu:%1").arg(impl_->gpuAtlas.textureId)
                 : (impl_->gpuAtlas.failed ? QStringLiteral("unavailable")
                                           : QStringLiteral("none")));
}

QJsonObject ArtifactParticleLayer::toJson() const
{
    QJsonObject json = ArtifactAbstractLayer::toJson();
    json["type"] = static_cast<int>(LayerType::Particle);
    json["presetName"] = impl_->presetName;
    if (!is3D()) {
        QJsonObject shapeTargetJson;
        shapeTargetJson["enabled"] = impl_->shapeTargetEnabled;
        shapeTargetJson["layerId"] = impl_->shapeTargetLayerId.isNil()
            ? QString() : impl_->shapeTargetLayerId.toString();
        shapeTargetJson["strength"] = std::isfinite(impl_->shapeTargetStrength)
            ? std::clamp(impl_->shapeTargetStrength, 0.0f, 100000.0f) : 180.0f;
        json["shapeTarget"] = shapeTargetJson;
    }
    
    // Save render settings
    const auto& rs = renderSettings();
    const auto safeRenderValue = [](double value, double fallback,
                                    double minimum, double maximum) {
        return std::isfinite(value) ? std::clamp(value, minimum, maximum)
                                    : fallback;
    };
    const int safeBlendMode = std::clamp(static_cast<int>(rs.blendMode), 0, 4);
    const int safeBillboardMode =
        std::clamp(static_cast<int>(rs.billboardMode), 0, 3);
    const int safeSortMode = std::clamp(static_cast<int>(rs.sortMode), 0, 3);
    QJsonObject renderJson;
    renderJson["blendMode"] = safeBlendMode;
    renderJson["billboardMode"] = safeBillboardMode;
    renderJson["falloffMode"] = std::clamp(static_cast<int>(rs.falloffMode), 0, 5);
    renderJson["ringInnerRadius"] = safeRenderValue(rs.ringInnerRadius, 0.6, 0.0, 0.98);
    renderJson["animateRingInnerRadius"] = rs.animateRingInnerRadius;
    renderJson["ringInnerRadiusEnd"] = safeRenderValue(rs.ringInnerRadiusEnd, 0.6, 0.0, 0.98);
    renderJson["colorIntensity"] = safeRenderValue(rs.colorIntensity, 1.0, 0.0, 16.0);
    renderJson["fullParticleDensity"] = rs.fullParticleDensity;
    renderJson["trailLength"] = std::clamp(rs.trailLength, 1, 64);
    renderJson["trailEnabled"] = rs.trailEnabled;
    renderJson["trailWidth"] = safeRenderValue(rs.trailWidth, 1.0, 0.1, 1000000.0);
    renderJson["trailFade"] = safeRenderValue(rs.trailFade, 0.5, 0.0, 1.0);
    renderJson["sortMode"] = safeSortMode;
    renderJson["depthTest"] = rs.depthTest;
    renderJson["depthWrite"] = rs.depthWrite;
    renderJson["softParticles"] = rs.softParticles;
    renderJson["softParticleDistance"] = safeRenderValue(
        rs.softParticleDistance, 0.0, 0.0, 1000000.0);
    renderJson["stretchEnabled"] = rs.stretchEnabled;
    renderJson["stretchFactor"] = safeRenderValue(
        rs.stretchFactor, 0.0, 0.0, 1000000.0);
    json["renderSettings"] = renderJson;
    
    // Save emitters
    const auto safeEmitterColor = [](const QColor& color) {
        return color.isValid() ? color : QColor(255, 255, 255);
    };
    const auto safeEmitterValue = [](double value, double fallback,
                                     double minimum, double maximum) {
        return std::isfinite(value) ? std::clamp(value, minimum, maximum)
                                    : fallback;
    };
    const auto safeEmitterInt = [](int value, int minimum, int maximum) {
        return std::clamp(value, minimum, maximum);
    };
    struct SerializableEmitter {
        const ParticleEmitter* emitter = nullptr;
        EmitterParams params;
    };
    std::vector<SerializableEmitter> serializableEmitters;
    const auto* liveEmitters = impl_->particleSystem
                                   ? &impl_->particleSystem->emitters()
                                   : nullptr;
    const std::size_t emitterCount = std::max(
        impl_->savedEmitterParams.size(),
        liveEmitters ? liveEmitters->size() : std::size_t{0});
    serializableEmitters.reserve(emitterCount);
    for (std::size_t index = 0; index < emitterCount; ++index) {
        const ParticleEmitter* liveEmitter =
            liveEmitters && index < liveEmitters->size()
                ? (*liveEmitters)[index].get()
                : nullptr;
        if (index < impl_->savedEmitterParams.size()) {
            serializableEmitters.push_back(
                {liveEmitter, impl_->savedEmitterParams[index]});
        } else if (liveEmitter) {
            serializableEmitters.push_back(
                {liveEmitter, liveEmitter->params()});
        }
    }
    QJsonArray emittersArray;
    for (size_t emitterIndex = 0;
         emitterIndex < serializableEmitters.size();
         ++emitterIndex) {
        const auto& serializableEmitter = serializableEmitters[emitterIndex];
        const auto& params = serializableEmitter.params;
        QJsonObject emitterJson;
        emitterJson["shape"] = safeEmitterInt(static_cast<int>(params.shape), 0, 7);
        emitterJson["mode"] = safeEmitterInt(static_cast<int>(params.mode), 0, 2);
        emitterJson["rate"] = safeEmitterValue(params.rate, 10.0, 0.0, 1000000.0);
        emitterJson["burstCount"] = safeEmitterInt(params.burstCount, 0, 10000000);
        emitterJson["burstInterval"] = safeEmitterValue(
            params.burstInterval, 1.0, 0.0, 1000000.0);
        
        emitterJson["lifeMin"] = safeEmitterValue(params.lifeMin, 1.0, 0.001, 1000000.0);
        emitterJson["lifeMax"] = safeEmitterValue(params.lifeMax, 1.0, 0.001, 1000000.0);
        emitterJson["speedMin"] = safeEmitterValue(params.speedMin, 0.0, 0.0, 1000000.0);
        emitterJson["speedMax"] = safeEmitterValue(params.speedMax, 0.0, 0.0, 1000000.0);
        emitterJson["directionSpread"] = safeEmitterValue(
            params.directionSpread, 0.0, 0.0, 360.0);
        emitterJson["velocityRandomX"] = safeEmitterValue(
            params.velocityRandom.x(), 0.0, 0.0, 1000000.0);
        emitterJson["velocityRandomY"] = safeEmitterValue(
            params.velocityRandom.y(), 0.0, 0.0, 1000000.0);
        emitterJson["velocityRandomZ"] = safeEmitterValue(
            params.velocityRandom.z(), 0.0, 0.0, 1000000.0);
        
        emitterJson["positionX"] = safeEmitterValue(
            params.position.x(), 0.0, -1000000.0, 1000000.0);
        emitterJson["positionY"] = safeEmitterValue(
            params.position.y(), 0.0, -1000000.0, 1000000.0);
        emitterJson["positionZ"] = safeEmitterValue(
            params.position.z(), 0.0, -1000000.0, 1000000.0);
        emitterJson["rotationX"] = safeEmitterValue(
            params.rotation.x(), 0.0, -1000000.0, 1000000.0);
        emitterJson["rotationY"] = safeEmitterValue(
            params.rotation.y(), 0.0, -1000000.0, 1000000.0);
        emitterJson["rotationZ"] = safeEmitterValue(
            params.rotation.z(), 0.0, -1000000.0, 1000000.0);
        emitterJson["rotationSpeedMin"] = safeEmitterValue(
            params.rotationSpeedMin, 0.0, -1000000.0, 1000000.0);
        emitterJson["rotationSpeedMax"] = safeEmitterValue(
            params.rotationSpeedMax, 0.0, -1000000.0, 1000000.0);
        
        emitterJson["directionX"] = safeEmitterValue(
            params.direction.x(), 0.0, -1000000.0, 1000000.0);
        emitterJson["directionY"] = safeEmitterValue(
            params.direction.y(), 0.0, -1000000.0, 1000000.0);
        emitterJson["directionZ"] = safeEmitterValue(
            params.direction.z(), 0.0, -1000000.0, 1000000.0);
        
        emitterJson["radius"] = safeEmitterValue(params.radius, 0.0, 0.0, 1000000.0);
        emitterJson["width"] = safeEmitterValue(params.width, 0.0, 0.0, 1000000.0);
        emitterJson["height"] = safeEmitterValue(params.height, 0.0, 0.0, 1000000.0);
        emitterJson["depth"] = safeEmitterValue(params.depth, 0.0, 0.0, 1000000.0);
        emitterJson["lineLength"] = safeEmitterValue(
            params.lineLength, 0.0, 0.0, 1000000.0);
        
        emitterJson["scaleMin"] = safeEmitterValue(params.scaleMin, 1.0, 0.0, 1000.0);
        emitterJson["scaleMax"] = safeEmitterValue(params.scaleMax, 1.0, 0.0, 1000.0);
        emitterJson["scaleMidMin"] = safeEmitterValue(params.scaleMidMin, 1.0, 0.0, 1000.0);
        emitterJson["scaleMidMax"] = safeEmitterValue(params.scaleMidMax, 1.0, 0.0, 1000.0);
        emitterJson["scaleMidPosition"] = safeEmitterValue(
            params.scaleMidPosition, 0.5, 0.0, 1.0);
        emitterJson["scaleEndMin"] = safeEmitterValue(params.scaleEndMin, 1.0, 0.0, 1000.0);
        emitterJson["scaleEndMax"] = safeEmitterValue(params.scaleEndMax, 1.0, 0.0, 1000.0);
        
        emitterJson["colorStart"] =
            safeEmitterColor(params.colorStart).name(QColor::HexArgb);
        emitterJson["colorMid"] =
            safeEmitterColor(params.colorMid).name(QColor::HexArgb);
        emitterJson["colorEnd"] =
            safeEmitterColor(params.colorEnd).name(QColor::HexArgb);
        emitterJson["colorMidPosition"] = safeEmitterValue(
            params.colorMidPosition, 0.5, 0.0, 1.0);
        if (!is3D() && params.sizeKeys.count())
            emitterJson["sizeKeys"] = formatLifeKeys(params.sizeKeys);
        if (!is3D() && params.opacityKeys.count())
            emitterJson["opacityKeys"] = formatLifeKeys(params.opacityKeys);
        if (!is3D() && params.colorKeys.count())
            emitterJson["colorKeys"] = formatLifeKeys(params.colorKeys);
        emitterJson["lifeCurve"] = std::clamp(
            static_cast<int>(params.lifeCurve), 0, 7);
        emitterJson["scaleLifeCurve"] = std::clamp(params.scaleLifeCurve, 0, 8);
        emitterJson["colorLifeCurve"] = std::clamp(params.colorLifeCurve, 0, 8);
        emitterJson["opacityLifeCurve"] = std::clamp(params.opacityLifeCurve, 0, 8);
        emitterJson["colorVariation"] = safeEmitterValue(
            params.colorVariation, 0.0, 0.0, 1.0);
        
        emitterJson["opacityMin"] = safeEmitterValue(params.opacityMin, 1.0, 0.0, 1.0);
        emitterJson["opacityMax"] = safeEmitterValue(params.opacityMax, 1.0, 0.0, 1.0);
        emitterJson["opacityMidMin"] = safeEmitterValue(params.opacityMidMin, 1.0, 0.0, 1.0);
        emitterJson["opacityMidMax"] = safeEmitterValue(params.opacityMidMax, 1.0, 0.0, 1.0);
        emitterJson["opacityMidPosition"] = safeEmitterValue(
            params.opacityMidPosition, 0.5, 0.0, 1.0);
        emitterJson["opacityEndMin"] = safeEmitterValue(params.opacityEndMin, 0.0, 0.0, 1.0);
        emitterJson["opacityEndMax"] = safeEmitterValue(params.opacityEndMax, 0.0, 0.0, 1.0);
        
        emitterJson["drag"] = safeEmitterValue(params.drag, 0.0, 0.0, 1000000.0);
        emitterJson["gravityX"] = safeEmitterValue(
            params.gravity.x(), 0.0, -1000000.0, 1000000.0);
        emitterJson["gravityY"] = safeEmitterValue(
            params.gravity.y(), 0.0, -1000000.0, 1000000.0);
        emitterJson["gravityZ"] = safeEmitterValue(
            params.gravity.z(), 0.0, -1000000.0, 1000000.0);
        emitterJson["windDirectionX"] = safeEmitterValue(
            params.windDirection.x(), 0.0, -1000000.0, 1000000.0);
        emitterJson["windDirectionY"] = safeEmitterValue(
            params.windDirection.y(), 0.0, -1000000.0, 1000000.0);
        emitterJson["windDirectionZ"] = safeEmitterValue(
            params.windDirection.z(), 0.0, -1000000.0, 1000000.0);
        emitterJson["windStrength"] = safeEmitterValue(
            params.windStrength, 0.0, 0.0, 1000000.0);
        emitterJson["turbulenceFrequency"] = safeEmitterValue(
            params.turbulenceFrequency, 0.0, 0.0, 1000000.0);
        emitterJson["curlStrength"] = safeEmitterValue(params.curlStrength, 0.0, 0.0, 1000000.0);
        emitterJson["curlScale"] = safeEmitterValue(params.curlScale, 128.0, 1.0, 1000000.0);
        emitterJson["curlSpeed"] = safeEmitterValue(params.curlSpeed, 1.0, -100.0, 100.0);
        emitterJson["turbulenceAmplitude"] = safeEmitterValue(
            params.turbulenceAmplitude, 0.0, 0.0, 1000000.0);
        emitterJson["turbulenceEvolution"] = safeEmitterValue(
            params.turbulenceEvolution, 0.0, -1000000.0, 1000000.0);
        emitterJson["texturePath"] = params.texturePath;
        emitterJson["textureRows"] = safeEmitterInt(params.textureRows, 1, 1024);
        emitterJson["textureCols"] = safeEmitterInt(params.textureCols, 1, 1024);
        emitterJson["randomFrame"] = params.randomFrame;
        emitterJson["startFrame"] = safeEmitterInt(params.startFrame, 0, 1000000000);
        emitterJson["frameCount"] = safeEmitterInt(params.frameCount, 1, 1000000);
        emitterJson["frameRate"] = safeEmitterValue(params.frameRate, 30.0, 0.001, 1000.0);
        emitterJson["mass"] = safeEmitterValue(params.mass, 1.0, 0.0, 1000000.0);
        emitterJson["inheritVelocity"] = params.inheritVelocity;
        emitterJson["worldSpace"] = params.worldSpace;
        emitterJson["preWarm"] = params.preWarm;
        emitterJson["maxParticles"] = safeEmitterInt(params.maxParticles, 1, 10000000);
        emitterJson["deterministic"] = params.deterministic;
        emitterJson["randomSeed"] = static_cast<double>(params.randomSeed);
        emitterJson["fixedTimeStep"] = safeEmitterValue(
            params.fixedTimeStep, 1.0 / 120.0, 0.000001, 1.0);
        emitterJson["maxSubSteps"] = safeEmitterInt(params.maxSubSteps, 1, 256);
        emitterJson["enableSelfCollision"] = params.enableSelfCollision;
        emitterJson["selfCollisionRadius"] = safeEmitterValue(
            params.selfCollisionRadius, 4.0, 0.001, 1000000.0);
        emitterJson["selfCollisionResponse"] = safeEmitterValue(
            params.selfCollisionResponse, 0.35, 0.0, 1.0);
        emitterJson["auxEnabled"] = params.auxEnabled;
        emitterJson["auxTrigger"] = safeEmitterInt(
            static_cast<int>(params.auxTrigger), 0, 2);
        emitterJson["auxCount"] = safeEmitterInt(params.auxCount, 0, 1000000);
        emitterJson["auxInterval"] = safeEmitterValue(params.auxInterval, 0.1, 0.0, 1000000.0);
        emitterJson["auxLifeScale"] = safeEmitterValue(params.auxLifeScale, 0.3, 0.0, 1000000.0);
        emitterJson["auxSizeScale"] = safeEmitterValue(params.auxSizeScale, 0.65, 0.0, 1000000.0);
        emitterJson["auxOpacityScale"] = safeEmitterValue(params.auxOpacityScale, 0.85, 0.0, 1.0);
        emitterJson["auxVelocityScale"] = safeEmitterValue(params.auxVelocityScale, 0.35, 0.0, 1000000.0);
        QJsonArray effectorsArray;
        if (const auto* emitter = serializableEmitter.emitter) {
                for (const auto& effector : emitter->effectors()) {
                    if (!effector) {
                        continue;
                    }
                    QJsonObject effectorJson;
                    effectorJson["type"] = safeEmitterInt(
                        static_cast<int>(effector->type), 0, 10);
                    effectorJson["enabled"] = effector->enabled;
                    effectorJson["strength"] = safeEmitterValue(
                        effector->strength, 1.0, -100000.0, 100000.0);
                    effectorJson["positionX"] = safeEmitterValue(
                        effector->position.x(), 0.0, -1000000.0, 1000000.0);
                    effectorJson["positionY"] = safeEmitterValue(
                        effector->position.y(), 0.0, -1000000.0, 1000000.0);
                    effectorJson["positionZ"] = safeEmitterValue(
                        effector->position.z(), 0.0, -1000000.0, 1000000.0);
                    effectorJson["directionX"] = safeEmitterValue(
                        effector->direction.x(), 0.0, -1000000.0, 1000000.0);
                    effectorJson["directionY"] = safeEmitterValue(
                        effector->direction.y(), 0.0, -1000000.0, 1000000.0);
                    effectorJson["directionZ"] = safeEmitterValue(
                        effector->direction.z(), 0.0, -1000000.0, 1000000.0);
                    if (const auto* typed = dynamic_cast<const ForceEffector*>(effector.get())) {
                        effectorJson["forceX"] = safeEmitterValue(
                            typed->force.x(), 0.0, -1000000.0, 1000000.0);
                        effectorJson["forceY"] = safeEmitterValue(
                            typed->force.y(), 0.0, -1000000.0, 1000000.0);
                        effectorJson["forceZ"] = safeEmitterValue(
                            typed->force.z(), 0.0, -1000000.0, 1000000.0);
                    } else if (const auto* typed = dynamic_cast<const VortexEffector*>(effector.get())) {
                        effectorJson["radius"] = safeEmitterValue(
                            typed->radius, 100.0, 0.0, 100000.0);
                        effectorJson["angularVelocity"] = safeEmitterValue(
                            typed->angularVelocity, 0.0, -100000.0, 100000.0);
                        effectorJson["tightness"] = safeEmitterValue(
                            typed->tightness, 1.0, 0.0, 100000.0);
                    } else if (const auto* typed = dynamic_cast<const TurbulenceEffector*>(effector.get())) {
                        effectorJson["frequency"] = safeEmitterValue(
                            typed->frequency, 1.0, 0.0, 10000.0);
                        effectorJson["amplitude"] = safeEmitterValue(
                            typed->amplitude, 1.0, 0.0, 100000.0);
                        const int safeOctaves = std::isfinite(typed->octaves)
                            ? static_cast<int>(std::clamp(
                                static_cast<double>(typed->octaves), 1.0, 12.0))
                            : 3;
                        effectorJson["octaves"] = safeOctaves;
                        effectorJson["evolution"] = safeEmitterValue(
                            typed->evolution, 0.0, -100000.0, 100000.0);
                        effectorJson["seed"] = typed->seed;
                    } else if (const auto* typed = dynamic_cast<const AttractorEffector*>(effector.get())) {
                        effectorJson["radius"] = safeEmitterValue(
                            typed->radius, 100.0, 0.0, 100000.0);
                        effectorJson["falloff"] = safeEmitterValue(
                            typed->falloff, 1.0, 0.0, 100000.0);
                        effectorJson["killOnReach"] = typed->killOnReach;
                        effectorJson["killRadius"] = safeEmitterValue(
                            typed->killRadius, 10.0, 0.0, 100000.0);
                    } else if (const auto* typed = dynamic_cast<const RepellerEffector*>(effector.get())) {
                        effectorJson["radius"] = safeEmitterValue(
                            typed->radius, 100.0, 0.0, 100000.0);
                        effectorJson["falloff"] = safeEmitterValue(
                            typed->falloff, 1.0, 0.0, 100000.0);
                    } else if (const auto* typed = dynamic_cast<const WindEffector*>(effector.get())) {
                        effectorJson["windDirectionX"] = safeEmitterValue(
                            typed->windDirection.x(), 0.0, -1000000.0, 1000000.0);
                        effectorJson["windDirectionY"] = safeEmitterValue(
                            typed->windDirection.y(), 0.0, -1000000.0, 1000000.0);
                        effectorJson["windDirectionZ"] = safeEmitterValue(
                            typed->windDirection.z(), 0.0, -1000000.0, 1000000.0);
                        effectorJson["windStrength"] = safeEmitterValue(
                            typed->windStrength, 0.0, 0.0, 100000.0);
                        effectorJson["turbulence"] = safeEmitterValue(
                            typed->turbulence, 0.0, 0.0, 100000.0);
                        effectorJson["turbulenceFrequency"] = safeEmitterValue(
                            typed->turbulenceFrequency, 1.0, 0.0, 10000.0);
                        effectorJson["evolution"] = safeEmitterValue(
                            typed->evolution, 0.0, -100000.0, 100000.0);
                    } else if (const auto* typed = dynamic_cast<const FlockingEffector*>(effector.get())) {
                        effectorJson["neighborhoodRadius"] = safeEmitterValue(
                            typed->neighborhoodRadius, 100.0, 0.0, 100000.0);
                        effectorJson["separationWeight"] = safeEmitterValue(
                            typed->separationWeight, 1.0, 0.0, 100000.0);
                        effectorJson["alignmentWeight"] = safeEmitterValue(
                            typed->alignmentWeight, 1.0, 0.0, 100000.0);
                        effectorJson["cohesionWeight"] = safeEmitterValue(
                            typed->cohesionWeight, 1.0, 0.0, 100000.0);
                        effectorJson["maxAcceleration"] = safeEmitterValue(
                            typed->maxAcceleration, 100.0, 0.0, 100000.0);
                    } else if (const auto* typed = dynamic_cast<const KillZoneEffector*>(effector.get())) {
                        effectorJson["zoneType"] = safeEmitterInt(
                            static_cast<int>(typed->zoneType), 0, 2);
                        effectorJson["sizeX"] = safeEmitterValue(
                            typed->size.x(), 0.0, 0.0, 100000.0);
                        effectorJson["sizeY"] = safeEmitterValue(
                            typed->size.y(), 0.0, 0.0, 100000.0);
                        effectorJson["sizeZ"] = safeEmitterValue(
                            typed->size.z(), 0.0, 0.0, 100000.0);
                        effectorJson["invert"] = typed->invert;
                    }
                    effectorsArray.append(effectorJson);
                }
        }
        emitterJson["effectors"] = effectorsArray;
        
        emittersArray.append(emitterJson);
    }
    json["emitters"] = emittersArray;
    
    return json;
}

ArtifactAbstractLayerPtr ArtifactParticleLayer::fromJson(const QJsonObject& obj)
{
    auto layer = ArtifactCore::makeShared<ArtifactParticleLayer>();
    layer->ArtifactAbstractLayer::fromJsonProperties(obj);
    layer->setIs3D(false);
    layer->applyPropertiesFromJson(obj);
    return layer;
}

void ArtifactParticleLayer::fromJsonProperties(const QJsonObject& obj)
{
    ArtifactAbstractLayer::fromJsonProperties(obj);
    setIs3D(false);
    applyPropertiesFromJson(obj);
}

void ArtifactParticleLayer::applyPropertiesFromJson(const QJsonObject& obj)
{
    impl_->presetName = obj.value(QStringLiteral("presetName"))
                            .toString(QStringLiteral("Custom"));
    if (impl_->presetName.trimmed().isEmpty()) {
        impl_->presetName = QStringLiteral("Custom");
    }
    const QJsonObject shapeTargetJson = obj.value(QStringLiteral("shapeTarget")).toObject();
    impl_->shapeTargetEnabled = shapeTargetJson.value(QStringLiteral("enabled")).toBool(false);
    impl_->shapeTargetLayerId = ArtifactCore::LayerID(
        shapeTargetJson.value(QStringLiteral("layerId"))
            .toString().trimmed().left(1024));
    const double shapeTargetStrength = shapeTargetJson.value(QStringLiteral("strength"))
                                          .toDouble(180.0);
    impl_->shapeTargetStrength = std::isfinite(shapeTargetStrength)
        ? static_cast<float>(std::clamp(shapeTargetStrength, 0.0, 100000.0))
        : 180.0f;
    impl_->unsupportedShapeTargetLayerId = ArtifactCore::LayerID();
    impl_->shapeTargetCacheValid = false;
    impl_->shapeTargetPoints.removeAll();
    impl_->localShapeTargetPoints.removeAll();
    impl_->shapeTargetTriangles.removeAll();
    impl_->shapeTargetCumulativeAreas.removeAll();
    impl_->shapeTargetTriangleCacheLayerId = ArtifactCore::LayerID();
    impl_->shapeTargetTriangleCacheRevision = 0;
    impl_->shapeTargetTriangleCacheValid = false;
    impl_->clearEmitterShapeTargets();
    impl_->invalidateSimulationForShapeTargetChange();
    if (obj.contains("name")) {
        setLayerName(obj["name"].toString());
    }
    if (obj.contains("visible")) {
        setVisible(obj["visible"].toBool());
    }
    if (obj.contains("blendMode")) {
        setBlendMode(static_cast<LAYER_BLEND_TYPE>(obj["blendMode"].toInt()));
    }
    
    // Load render settings
    if (obj.contains("renderSettings")) {
        QJsonObject renderJson = obj["renderSettings"].toObject();
        auto rs = renderSettings();
        if (renderJson.contains("blendMode")) {
            rs.blendMode = static_cast<ParticleBlendMode>(
                std::clamp(renderJson["blendMode"].toInt(), 0, 4));
        }
        if (renderJson.contains("billboardMode")) {
            rs.billboardMode = static_cast<ParticleRenderSettings::BillboardMode>(
                std::clamp(renderJson["billboardMode"].toInt(), 0, 3));
        }
        rs.falloffMode = static_cast<ParticleRenderSettings::FalloffMode>(
            std::clamp(renderJson["falloffMode"].toInt(0), 0, 5));
        const double ringRadius = renderJson["ringInnerRadius"].toDouble(0.6);
        rs.ringInnerRadius = std::isfinite(ringRadius)
            ? static_cast<float>(std::clamp(ringRadius, 0.0, 0.98)) : 0.6f;
        rs.animateRingInnerRadius = renderJson["animateRingInnerRadius"].toBool(false);
        const double ringRadiusEnd = renderJson["ringInnerRadiusEnd"].toDouble(0.6);
        rs.ringInnerRadiusEnd = std::isfinite(ringRadiusEnd)
            ? static_cast<float>(std::clamp(ringRadiusEnd, 0.0, 0.98)) : 0.6f;
        const double intensity = renderJson["colorIntensity"].toDouble(1.0);
        rs.colorIntensity = std::isfinite(intensity)
            ? static_cast<float>(std::clamp(intensity, 0.0, 16.0)) : 1.0f;
        rs.fullParticleDensity = renderJson["fullParticleDensity"].toBool(false);
        rs.trailLength = is3D() ? 1 : std::clamp(renderJson["trailLength"].toInt(1), 1, 64);
        rs.trailEnabled = renderJson["trailEnabled"].toBool(false);
        const double trailWidth = renderJson["trailWidth"].toDouble(1.0);
        rs.trailWidth = std::isfinite(trailWidth)
            ? static_cast<float>(std::clamp(trailWidth, 0.1, 1000000.0)) : 1.0f;
        const double trailFade = renderJson["trailFade"].toDouble(0.5);
        rs.trailFade = std::isfinite(trailFade)
            ? static_cast<float>(std::clamp(trailFade, 0.0, 1.0)) : 0.5f;
        if (renderJson.contains("sortMode")) {
            rs.sortMode = static_cast<ParticleRenderSettings::SortMode>(
                std::clamp(renderJson["sortMode"].toInt(), 0, 3));
        }
        if (renderJson.contains("depthTest")) {
            rs.depthTest = renderJson["depthTest"].toBool();
        }
        if (renderJson.contains("depthWrite")) {
            rs.depthWrite = renderJson["depthWrite"].toBool();
        }
        if (renderJson.contains("softParticles")) {
            rs.softParticles = renderJson["softParticles"].toBool();
        }
        if (renderJson.contains("softParticleDistance")) {
            const double value = renderJson["softParticleDistance"].toDouble();
            rs.softParticleDistance = std::isfinite(value)
                ? std::clamp(value, 0.0, 1000000.0) : 0.0;
        }
        if (renderJson.contains("stretchEnabled")) {
            rs.stretchEnabled = renderJson["stretchEnabled"].toBool();
        }
        if (renderJson.contains("stretchFactor")) {
            const double value = renderJson["stretchFactor"].toDouble();
            rs.stretchFactor = std::isfinite(value)
                ? std::clamp(value, 0.0, 1000000.0) : 0.0;
        }
        setRenderSettings(rs);
    }
    
    // Load emitters
    if (obj.contains("emitters")) {
        // Loading is a state replacement, not an interactive edit. Avoid the
        // public clear path here so restoring a document does not mark it dirty.
        impl_->particleSystem->clearEmitters();
        impl_->savedEmitterParams.clear();
        clearFrameCache();
        QJsonArray emittersArray = obj["emitters"].toArray();
        constexpr qsizetype kMaxRestoredEmitters = 1024;
        qsizetype restoredEmitterCount = 0;
        for (const auto& emitterVal : emittersArray) {
            if (!emitterVal.isObject()) {
                continue;
            }
            if (restoredEmitterCount >= kMaxRestoredEmitters) {
                break;
            }
            ++restoredEmitterCount;
            QJsonObject emitterJson = emitterVal.toObject();
            EmitterParams params;
            
            if (emitterJson.contains("shape")) {
                // Mesh(6) / Surface(7) have no emission-position implementation and
                // would emit from a single point. Degrade them to Line so a saved
                // document keeps a usable, visible emitter instead of a silent no-op.
                params.shape = static_cast<EmitterShape>(
                    std::clamp(emitterJson["shape"].toInt(0), 0, 7));
                if (params.shape == EmitterShape::Mesh || params.shape == EmitterShape::Surface) {
                    params.shape = EmitterShape::Line;
                }
            }
            if (emitterJson.contains("mode")) {
                params.mode = static_cast<EmissionMode>(
                    std::clamp(emitterJson["mode"].toInt(0), 0, 2));
            }
            if (emitterJson.contains("rate")) {
                params.rate = emitterJson["rate"].toDouble();
            }
            if (emitterJson.contains("burstCount")) {
                params.burstCount = emitterJson["burstCount"].toInt();
            }
            if (emitterJson.contains("burstInterval")) {
                params.burstInterval = emitterJson["burstInterval"].toDouble();
            }
            
            if (emitterJson.contains("lifeMin")) {
                params.lifeMin = emitterJson["lifeMin"].toDouble();
            }
            if (emitterJson.contains("lifeMax")) {
                params.lifeMax = emitterJson["lifeMax"].toDouble();
            }
            if (emitterJson.contains("speedMin")) {
                params.speedMin = emitterJson["speedMin"].toDouble();
            }
            if (emitterJson.contains("speedMax")) {
                params.speedMax = emitterJson["speedMax"].toDouble();
            }
            if (emitterJson.contains("directionSpread")) {
                params.directionSpread = emitterJson["directionSpread"].toDouble();
            }
            if (emitterJson.contains("velocityRandomX")) {
                params.velocityRandom.setX(emitterJson["velocityRandomX"].toDouble());
            }
            if (emitterJson.contains("velocityRandomY")) {
                params.velocityRandom.setY(emitterJson["velocityRandomY"].toDouble());
            }
            if (emitterJson.contains("velocityRandomZ")) {
                params.velocityRandom.setZ(emitterJson["velocityRandomZ"].toDouble());
            }
            
            if (emitterJson.contains("positionX")) {
                params.position.setX(emitterJson["positionX"].toDouble());
            }
            if (emitterJson.contains("positionY")) {
                params.position.setY(emitterJson["positionY"].toDouble());
            }
            if (emitterJson.contains("positionZ")) {
                params.position.setZ(emitterJson["positionZ"].toDouble());
            }
            if (emitterJson.contains("rotationX")) {
                params.rotation.setX(emitterJson["rotationX"].toDouble());
            }
            if (emitterJson.contains("rotationY")) {
                params.rotation.setY(emitterJson["rotationY"].toDouble());
            }
            if (emitterJson.contains("rotationZ")) {
                params.rotation.setZ(emitterJson["rotationZ"].toDouble());
            }
            if (emitterJson.contains("rotationSpeedMin")) {
                params.rotationSpeedMin = emitterJson["rotationSpeedMin"].toDouble();
            }
            if (emitterJson.contains("rotationSpeedMax")) {
                params.rotationSpeedMax = emitterJson["rotationSpeedMax"].toDouble();
            }
            
            if (emitterJson.contains("directionX")) {
                params.direction.setX(emitterJson["directionX"].toDouble());
            }
            if (emitterJson.contains("directionY")) {
                params.direction.setY(emitterJson["directionY"].toDouble());
            }
            if (emitterJson.contains("directionZ")) {
                params.direction.setZ(emitterJson["directionZ"].toDouble());
            }
            
            if (emitterJson.contains("radius")) {
                params.radius = emitterJson["radius"].toDouble();
            }
            if (emitterJson.contains("width")) {
                params.width = emitterJson["width"].toDouble();
            }
            if (emitterJson.contains("height")) {
                params.height = emitterJson["height"].toDouble();
            }
            if (emitterJson.contains("depth")) {
                params.depth = emitterJson["depth"].toDouble();
            }
            if (emitterJson.contains("lineLength")) {
                params.lineLength = emitterJson["lineLength"].toDouble();
            }
            
            if (emitterJson.contains("scaleMin")) {
                params.scaleMin = emitterJson["scaleMin"].toDouble();
            }
            if (emitterJson.contains("scaleMax")) {
                params.scaleMax = emitterJson["scaleMax"].toDouble();
            }
            if (emitterJson.contains("scaleEndMin")) {
                params.scaleEndMin = emitterJson["scaleEndMin"].toDouble();
            }
            if (emitterJson.contains("scaleEndMax")) {
                params.scaleEndMax = emitterJson["scaleEndMax"].toDouble();
            }
            if (emitterJson.contains("scaleMidMin")) {
                params.scaleMidMin = emitterJson["scaleMidMin"].toDouble();
            }
            if (emitterJson.contains("scaleMidMax")) {
                params.scaleMidMax = emitterJson["scaleMidMax"].toDouble();
            }
            if (emitterJson.contains("scaleMidPosition")) {
                params.scaleMidPosition = emitterJson["scaleMidPosition"].toDouble();
            }
            
            if (emitterJson.contains("colorStart")) {
                const QColor color(emitterJson["colorStart"].toString());
                if (color.isValid()) params.colorStart = color;
            }
            if (emitterJson.contains("colorMid")) {
                const QColor color(emitterJson["colorMid"].toString());
                if (color.isValid()) params.colorMid = color;
            }
            if (emitterJson.contains("colorEnd")) {
                const QColor color(emitterJson["colorEnd"].toString());
                if (color.isValid()) params.colorEnd = color;
            }
            if (emitterJson.contains("colorMidPosition")) {
                params.colorMidPosition = emitterJson["colorMidPosition"].toDouble();
            }
            if (!is3D()) {
                params.sizeKeys = parseLifeKeys(emitterJson["sizeKeys"].toString())
                    .value_or(ParticleLifeKeys{});
                params.opacityKeys = parseLifeKeys(emitterJson["opacityKeys"].toString())
                    .value_or(ParticleLifeKeys{});
                params.colorKeys = parseLifeKeys(emitterJson["colorKeys"].toString())
                    .value_or(ParticleLifeKeys{});
            }
            if (emitterJson.contains("lifeCurve")) {
                params.lifeCurve = static_cast<ParticleLifeCurve>(std::clamp(
                    emitterJson["lifeCurve"].toInt(), 0, 7));
            }
            params.scaleLifeCurve = std::clamp(
                emitterJson["scaleLifeCurve"].toInt(0), 0, 8);
            params.colorLifeCurve = std::clamp(
                emitterJson["colorLifeCurve"].toInt(0), 0, 8);
            params.opacityLifeCurve = std::clamp(
                emitterJson["opacityLifeCurve"].toInt(0), 0, 8);
            if (emitterJson.contains("colorVariation")) {
                params.colorVariation = emitterJson["colorVariation"].toDouble();
            }
            
            if (emitterJson.contains("opacityMin")) {
                params.opacityMin = emitterJson["opacityMin"].toDouble();
            }
            if (emitterJson.contains("opacityMax")) {
                params.opacityMax = emitterJson["opacityMax"].toDouble();
            }
            if (emitterJson.contains("opacityEndMin")) {
                params.opacityEndMin = emitterJson["opacityEndMin"].toDouble();
            }
            if (emitterJson.contains("opacityEndMax")) {
                params.opacityEndMax = emitterJson["opacityEndMax"].toDouble();
            }
            if (emitterJson.contains("opacityMidMin")) {
                params.opacityMidMin = emitterJson["opacityMidMin"].toDouble();
            }
            if (emitterJson.contains("opacityMidMax")) {
                params.opacityMidMax = emitterJson["opacityMidMax"].toDouble();
            }
            if (emitterJson.contains("opacityMidPosition")) {
                params.opacityMidPosition = emitterJson["opacityMidPosition"].toDouble();
            }
            
            if (emitterJson.contains("drag")) {
                params.drag = emitterJson["drag"].toDouble();
            }
            if (emitterJson.contains("gravityX")) {
                params.gravity.setX(emitterJson["gravityX"].toDouble());
            }
            if (emitterJson.contains("gravityY")) {
                params.gravity.setY(emitterJson["gravityY"].toDouble());
            }
            if (emitterJson.contains("gravityZ")) {
                params.gravity.setZ(emitterJson["gravityZ"].toDouble());
            }
            if (emitterJson.contains("windDirectionX")) {
                params.windDirection.setX(emitterJson["windDirectionX"].toDouble());
            }
            if (emitterJson.contains("windDirectionY")) {
                params.windDirection.setY(emitterJson["windDirectionY"].toDouble());
            }
            if (emitterJson.contains("windDirectionZ")) {
                params.windDirection.setZ(emitterJson["windDirectionZ"].toDouble());
            }
            if (emitterJson.contains("windStrength")) {
                params.windStrength = emitterJson["windStrength"].toDouble();
            }
            if (emitterJson.contains("turbulenceFrequency")) {
                params.turbulenceFrequency = emitterJson["turbulenceFrequency"].toDouble();
            }
            params.curlStrength = is3D() ? 0.0f : emitterJson["curlStrength"].toDouble(0.0);
            params.curlScale = emitterJson["curlScale"].toDouble(128.0);
            params.curlSpeed = emitterJson["curlSpeed"].toDouble(1.0);
            if (emitterJson.contains("turbulenceAmplitude")) {
                params.turbulenceAmplitude = emitterJson["turbulenceAmplitude"].toDouble();
            }
            if (emitterJson.contains("turbulenceEvolution")) {
                params.turbulenceEvolution = emitterJson["turbulenceEvolution"].toDouble();
            }
            if (emitterJson.contains("texturePath")) {
                params.texturePath = emitterJson["texturePath"].toString();
            }
            if (emitterJson.contains("textureRows")) {
                params.textureRows = emitterJson["textureRows"].toInt();
            }
            if (emitterJson.contains("textureCols")) {
                params.textureCols = emitterJson["textureCols"].toInt();
            }
            if (emitterJson.contains("randomFrame")) {
                params.randomFrame = emitterJson["randomFrame"].toBool();
            }
            if (emitterJson.contains("startFrame")) {
                params.startFrame = emitterJson["startFrame"].toInt();
            }
            if (emitterJson.contains("frameCount")) {
                params.frameCount = emitterJson["frameCount"].toInt();
            }
            if (emitterJson.contains("frameRate")) {
                params.frameRate = emitterJson["frameRate"].toDouble();
            }
            if (emitterJson.contains("mass")) {
                params.mass = emitterJson["mass"].toDouble();
            }
            if (emitterJson.contains("inheritVelocity")) {
                params.inheritVelocity = emitterJson["inheritVelocity"].toBool();
            }
            if (emitterJson.contains("worldSpace")) {
                params.worldSpace = emitterJson["worldSpace"].toBool();
            }
            if (emitterJson.contains("preWarm")) {
                params.preWarm = emitterJson["preWarm"].toBool();
            }
            if (emitterJson.contains("maxParticles")) {
                params.maxParticles = emitterJson["maxParticles"].toInt();
            }
            if (emitterJson.contains("deterministic")) {
                params.deterministic = emitterJson["deterministic"].toBool(true);
            }
            if (emitterJson.contains("randomSeed")) {
                params.randomSeed = static_cast<std::uint32_t>(
                    emitterJson["randomSeed"].toVariant().toULongLong());
            }
            if (emitterJson.contains("fixedTimeStep")) {
                params.fixedTimeStep = emitterJson["fixedTimeStep"].toDouble();
            }
            if (emitterJson.contains("maxSubSteps")) {
                params.maxSubSteps = emitterJson["maxSubSteps"].toInt();
            }
            if (emitterJson.contains("enableSelfCollision")) {
                params.enableSelfCollision =
                    emitterJson["enableSelfCollision"].toBool(false);
            }
            if (emitterJson.contains("selfCollisionRadius")) {
                params.selfCollisionRadius =
                    emitterJson["selfCollisionRadius"].toDouble();
            }
            if (emitterJson.contains("selfCollisionResponse")) {
                params.selfCollisionResponse =
                    emitterJson["selfCollisionResponse"].toDouble();
            }
            if (emitterJson.contains("auxEnabled")) {
                params.auxEnabled = emitterJson["auxEnabled"].toBool();
            }
            if (emitterJson.contains("auxTrigger")) {
                params.auxTrigger = static_cast<AuxTriggerMode>(std::clamp(
                    emitterJson["auxTrigger"].toInt(), 0, 2));
            }
            if (emitterJson.contains("auxCount")) {
                params.auxCount = emitterJson["auxCount"].toInt();
            }
            if (emitterJson.contains("auxInterval")) {
                params.auxInterval = emitterJson["auxInterval"].toDouble();
            }
            if (emitterJson.contains("auxLifeScale")) {
                params.auxLifeScale = emitterJson["auxLifeScale"].toDouble();
            }
            if (emitterJson.contains("auxSizeScale")) {
                params.auxSizeScale = emitterJson["auxSizeScale"].toDouble();
            }
            if (emitterJson.contains("auxOpacityScale")) {
                params.auxOpacityScale = emitterJson["auxOpacityScale"].toDouble();
            }
            if (emitterJson.contains("auxVelocityScale")) {
                params.auxVelocityScale = emitterJson["auxVelocityScale"].toDouble();
            }

            const auto safeEmitterValue = [](const double value,
                                             const double fallback,
                                             const double minimum,
                                             const double maximum) {
                return std::isfinite(value)
                    ? std::clamp(value, minimum, maximum)
                    : fallback;
            };
            params.rate = safeEmitterValue(params.rate, 10.0, 0.0, 1000000.0);
            params.burstInterval = safeEmitterValue(params.burstInterval, 1.0, 0.0, 1000000.0);
            params.lifeMin = safeEmitterValue(params.lifeMin, 1.0, 0.001, 1000000.0);
            params.lifeMax = safeEmitterValue(params.lifeMax, params.lifeMin, 0.001, 1000000.0);
            if (params.lifeMax < params.lifeMin) params.lifeMax = params.lifeMin;
            params.speedMin = safeEmitterValue(params.speedMin, 0.0, 0.0, 1000000.0);
            params.speedMax = safeEmitterValue(params.speedMax, params.speedMin, 0.0, 1000000.0);
            if (params.speedMax < params.speedMin) params.speedMax = params.speedMin;
            params.directionSpread = safeEmitterValue(params.directionSpread, 0.0, 0.0, 360.0);
            params.frameRate = safeEmitterValue(params.frameRate, 30.0, 0.001, 1000.0);
            params.mass = safeEmitterValue(params.mass, 1.0, 0.0, 1000000.0);
            params.maxParticles = std::clamp(params.maxParticles, 1, 10000000);
            params.fixedTimeStep = safeEmitterValue(
                params.fixedTimeStep, 1.0 / 120.0, 0.000001, 1.0);
            params.maxSubSteps = std::clamp(params.maxSubSteps, 1, 256);
            params.selfCollisionRadius = safeEmitterValue(
                params.selfCollisionRadius, 4.0, 0.001, 1000000.0);
            params.selfCollisionResponse = safeEmitterValue(
                params.selfCollisionResponse, 0.35, 0.0, 1.0);
            params.burstCount = std::clamp(params.burstCount, 0, 10000000);
            params.auxCount = std::clamp(params.auxCount, 0, 1000000);
            params.auxInterval = safeEmitterValue(params.auxInterval, 0.0, 0.0, 1000000.0);
            params.auxLifeScale = safeEmitterValue(params.auxLifeScale, 0.3, 0.0, 1000000.0);
            params.auxSizeScale = safeEmitterValue(params.auxSizeScale, 0.65, 0.0, 1000000.0);
            params.auxOpacityScale = safeEmitterValue(params.auxOpacityScale, 0.85, 0.0, 1.0);
            params.auxVelocityScale = safeEmitterValue(params.auxVelocityScale, 0.35, 0.0, 1000000.0);
            const auto safeEmitterComponent = [&](const double value,
                                                   const double fallback = 0.0) {
                return safeEmitterValue(value, fallback, -1000000.0, 1000000.0);
            };
            params.velocityRandom.setX(safeEmitterComponent(params.velocityRandom.x()));
            params.velocityRandom.setY(safeEmitterComponent(params.velocityRandom.y()));
            params.velocityRandom.setZ(safeEmitterComponent(params.velocityRandom.z()));
            params.position.setX(safeEmitterComponent(params.position.x()));
            params.position.setY(safeEmitterComponent(params.position.y()));
            params.position.setZ(safeEmitterComponent(params.position.z()));
            params.rotation.setX(safeEmitterComponent(params.rotation.x()));
            params.rotation.setY(safeEmitterComponent(params.rotation.y()));
            params.rotation.setZ(safeEmitterComponent(params.rotation.z()));
            params.direction.setX(safeEmitterComponent(params.direction.x()));
            params.direction.setY(safeEmitterComponent(params.direction.y()));
            params.direction.setZ(safeEmitterComponent(params.direction.z()));
            params.scaleMin = safeEmitterValue(params.scaleMin, 1.0, 0.0, 1000.0);
            params.scaleMax = safeEmitterValue(params.scaleMax, params.scaleMin, 0.0, 1000.0);
            params.scaleEndMin = safeEmitterValue(params.scaleEndMin, 1.0, 0.0, 1000.0);
            params.scaleEndMax = safeEmitterValue(params.scaleEndMax, params.scaleEndMin, 0.0, 1000.0);
            params.scaleMidMin = safeEmitterValue(params.scaleMidMin, 1.0, 0.0, 1000.0);
            params.scaleMidMax = safeEmitterValue(params.scaleMidMax, params.scaleMidMin, 0.0, 1000.0);
            params.scaleMidPosition = safeEmitterValue(params.scaleMidPosition, 0.5, 0.0, 1.0);
            if (params.scaleMax < params.scaleMin) params.scaleMax = params.scaleMin;
            if (params.scaleEndMax < params.scaleEndMin) params.scaleEndMax = params.scaleEndMin;
            if (params.scaleMidMax < params.scaleMidMin) params.scaleMidMax = params.scaleMidMin;
            params.textureRows = std::clamp(params.textureRows, 1, 1024);
            params.textureCols = std::clamp(params.textureCols, 1, 1024);
            params.startFrame = std::clamp(params.startFrame, 0, 1000000000);
            params.frameCount = std::clamp(params.frameCount, 1, 1000000);
            params.auxTrigger = static_cast<AuxTriggerMode>(
                std::clamp(static_cast<int>(params.auxTrigger), 0, 2));
            params.texturePath = params.texturePath.trimmed().left(32768);
            
            ParticleEmitter* emitter = addEmitter(params);
            if (emitter && emitterJson.contains("effectors")) {
                const QJsonArray effectorsArray = emitterJson["effectors"].toArray();
                constexpr qsizetype kMaxRestoredEffectors = 1024;
                qsizetype restoredEffectorCount = 0;
                for (const auto& effectorVal : effectorsArray) {
                    if (!effectorVal.isObject()) {
                        continue;
                    }
                    if (restoredEffectorCount >= kMaxRestoredEffectors) {
                        break;
                    }
                    const QJsonObject effectorJson = effectorVal.toObject();
                    const int typeValue = effectorJson["type"].toInt(-1);
                    if (typeValue < 0 || typeValue > 10) {
                        continue;
                    }
                    const auto type = static_cast<EffectorType>(typeValue);
                    std::unique_ptr<ParticleEffector> effector;
                    switch (type) {
                        case EffectorType::Force: effector = std::make_unique<ForceEffector>(); break;
                        case EffectorType::Vortex: effector = std::make_unique<VortexEffector>(); break;
                        case EffectorType::Turbulence: effector = std::make_unique<TurbulenceEffector>(); break;
                        case EffectorType::Attractor: effector = std::make_unique<AttractorEffector>(); break;
                        case EffectorType::Repeller: effector = std::make_unique<RepellerEffector>(); break;
                        case EffectorType::Wind: effector = std::make_unique<WindEffector>(); break;
                        case EffectorType::Flocking: effector = std::make_unique<FlockingEffector>(); break;
                        case EffectorType::Kill: effector = std::make_unique<KillZoneEffector>(); break;
                    }
                    if (!effector) {
                        // Drag(5) / Noise(7) / Collision(9) are declared in
                        // EffectorType but have no ParticleEffector subclass, so a
                        // document that stores one loses it silently. Report it
                        // instead of dropping it without a trace.
                        qWarning() << "ArtifactParticleLayer: fromJson dropped an"
                                   << " unsupported effector type value" << typeValue;
                        continue;
                    }
                    ++restoredEffectorCount;

                    effector->enabled = effectorJson["enabled"].toBool(true);
                    const float strength = static_cast<float>(effectorJson["strength"].toDouble(1.0));
                    effector->strength = std::isfinite(strength)
                        ? std::clamp(strength, -100000.0f, 100000.0f) : 1.0f;
                    const auto safeComponent = [](const double value) {
                        return std::isfinite(value)
                            ? std::clamp(static_cast<float>(value), -1000000.0f, 1000000.0f)
                            : 0.0f;
                    };
                    effector->position.setX(safeComponent(effectorJson["positionX"].toDouble()));
                    effector->position.setY(safeComponent(effectorJson["positionY"].toDouble()));
                    effector->position.setZ(safeComponent(effectorJson["positionZ"].toDouble()));
                    effector->direction.setX(safeComponent(effectorJson["directionX"].toDouble()));
                    effector->direction.setY(safeComponent(effectorJson["directionY"].toDouble()));
                    effector->direction.setZ(safeComponent(effectorJson["directionZ"].toDouble()));

                    switch (type) {
                        case EffectorType::Force: {
                            auto* typed = static_cast<ForceEffector*>(effector.get());
                            typed->force.setX(safeComponent(effectorJson["forceX"].toDouble()));
                            typed->force.setY(safeComponent(effectorJson["forceY"].toDouble()));
                            typed->force.setZ(safeComponent(effectorJson["forceZ"].toDouble()));
                            break;
                        }
                        case EffectorType::Vortex: {
                            auto* typed = static_cast<VortexEffector*>(effector.get());
                            const float radius = static_cast<float>(effectorJson["radius"].toDouble(100.0));
                            const float angularVelocity = static_cast<float>(effectorJson["angularVelocity"].toDouble());
                            const float tightness = static_cast<float>(effectorJson["tightness"].toDouble(1.0));
                            typed->radius = std::isfinite(radius) ? std::clamp(radius, 0.0f, 100000.0f) : 100.0f;
                            typed->angularVelocity = std::isfinite(angularVelocity) ? std::clamp(angularVelocity, -100000.0f, 100000.0f) : 0.0f;
                            typed->tightness = std::isfinite(tightness) ? std::clamp(tightness, 0.0f, 100000.0f) : 1.0f;
                            break;
                        }
                        case EffectorType::Turbulence: {
                            auto* typed = static_cast<TurbulenceEffector*>(effector.get());
                            const float frequency = static_cast<float>(effectorJson["frequency"].toDouble(1.0));
                            const float amplitude = static_cast<float>(effectorJson["amplitude"].toDouble(1.0));
                            const float evolution = static_cast<float>(effectorJson["evolution"].toDouble());
                            typed->frequency = std::isfinite(frequency)
                                ? std::clamp(frequency, 0.0f, 10000.0f) : 1.0f;
                            typed->amplitude = std::isfinite(amplitude)
                                ? std::clamp(amplitude, 0.0f, 100000.0f) : 1.0f;
                            typed->octaves = std::clamp(effectorJson["octaves"].toInt(3), 1, 12);
                            typed->evolution = std::isfinite(evolution)
                                ? std::clamp(evolution, -100000.0f, 100000.0f) : 0.0f;
                            typed->seed = effectorJson["seed"].toInt(0);
                            break;
                        }
                        case EffectorType::Attractor: {
                            auto* typed = static_cast<AttractorEffector*>(effector.get());
                            const float radius = static_cast<float>(effectorJson["radius"].toDouble(100.0));
                            const float falloff = static_cast<float>(effectorJson["falloff"].toDouble(1.0));
                            const float killRadius = static_cast<float>(effectorJson["killRadius"].toDouble(10.0));
                            typed->radius = std::isfinite(radius) ? std::clamp(radius, 0.0f, 100000.0f) : 100.0f;
                            typed->falloff = std::isfinite(falloff) ? std::clamp(falloff, 0.0f, 100000.0f) : 1.0f;
                            typed->killOnReach = effectorJson["killOnReach"].toBool(false);
                            typed->killRadius = std::isfinite(killRadius) ? std::clamp(killRadius, 0.0f, 100000.0f) : 10.0f;
                            break;
                        }
                        case EffectorType::Repeller: {
                            auto* typed = static_cast<RepellerEffector*>(effector.get());
                            const float radius = static_cast<float>(effectorJson["radius"].toDouble(100.0));
                            const float falloff = static_cast<float>(effectorJson["falloff"].toDouble(1.0));
                            typed->radius = std::isfinite(radius) ? std::clamp(radius, 0.0f, 100000.0f) : 100.0f;
                            typed->falloff = std::isfinite(falloff) ? std::clamp(falloff, 0.0f, 100000.0f) : 1.0f;
                            break;
                        }
                        case EffectorType::Wind: {
                            auto* typed = static_cast<WindEffector*>(effector.get());
                            typed->windDirection.setX(safeComponent(effectorJson["windDirectionX"].toDouble()));
                            typed->windDirection.setY(safeComponent(effectorJson["windDirectionY"].toDouble()));
                            typed->windDirection.setZ(safeComponent(effectorJson["windDirectionZ"].toDouble()));
                            const float windStrength = static_cast<float>(effectorJson["windStrength"].toDouble());
                            const float turbulence = static_cast<float>(effectorJson["turbulence"].toDouble());
                            const float turbulenceFrequency = static_cast<float>(effectorJson["turbulenceFrequency"].toDouble(1.0));
                            const float evolution = static_cast<float>(effectorJson["evolution"].toDouble());
                            typed->windStrength = std::isfinite(windStrength) ? std::clamp(windStrength, 0.0f, 100000.0f) : 0.0f;
                            typed->turbulence = std::isfinite(turbulence) ? std::clamp(turbulence, 0.0f, 100000.0f) : 0.0f;
                            typed->turbulenceFrequency = std::isfinite(turbulenceFrequency) ? std::clamp(turbulenceFrequency, 0.0f, 10000.0f) : 1.0f;
                            typed->evolution = std::isfinite(evolution) ? std::clamp(evolution, -100000.0f, 100000.0f) : 0.0f;
                            break;
                        }
                        case EffectorType::Flocking: {
                            auto* typed = static_cast<FlockingEffector*>(effector.get());
                            const float neighborhoodRadius = static_cast<float>(effectorJson["neighborhoodRadius"].toDouble(100.0));
                            const float separationWeight = static_cast<float>(effectorJson["separationWeight"].toDouble(1.0));
                            const float alignmentWeight = static_cast<float>(effectorJson["alignmentWeight"].toDouble(1.0));
                            const float cohesionWeight = static_cast<float>(effectorJson["cohesionWeight"].toDouble(1.0));
                            const float maxAcceleration = static_cast<float>(effectorJson["maxAcceleration"].toDouble(100.0));
                            typed->neighborhoodRadius = std::isfinite(neighborhoodRadius) ? std::clamp(neighborhoodRadius, 0.0f, 100000.0f) : 100.0f;
                            typed->separationWeight = std::isfinite(separationWeight) ? std::clamp(separationWeight, 0.0f, 100000.0f) : 1.0f;
                            typed->alignmentWeight = std::isfinite(alignmentWeight) ? std::clamp(alignmentWeight, 0.0f, 100000.0f) : 1.0f;
                            typed->cohesionWeight = std::isfinite(cohesionWeight) ? std::clamp(cohesionWeight, 0.0f, 100000.0f) : 1.0f;
                            typed->maxAcceleration = std::isfinite(maxAcceleration) ? std::clamp(maxAcceleration, 0.0f, 100000.0f) : 100.0f;
                            break;
                        }
                        case EffectorType::Kill: {
                            auto* typed = static_cast<KillZoneEffector*>(effector.get());
                            typed->zoneType = static_cast<KillZoneEffector::ZoneType>(
                                std::clamp(effectorJson["zoneType"].toInt(0), 0, 2));
                            const auto safeSize = [](const double value) {
                                return std::isfinite(value)
                                    ? std::clamp(static_cast<float>(value), 0.0f, 100000.0f)
                                    : 0.0f;
                            };
                            typed->size.setX(safeSize(effectorJson["sizeX"].toDouble()));
                            typed->size.setY(safeSize(effectorJson["sizeY"].toDouble()));
                            typed->size.setZ(safeSize(effectorJson["sizeZ"].toDouble()));
                            typed->invert = effectorJson["invert"].toBool(false);
                            break;
                        }
                    }

                    emitter->addEffector(std::move(effector));
                }
            }
        }
        if (restoredEmitterCount <= 0 && impl_->particleSystem
            && impl_->particleSystem->emitterCount() <= 0) {
            // A present-but-empty/invalid "emitters" array must not leave the
            // layer permanently blank after a reload. Build the default emitter
            // without createParticleSystem() so JSON load does not emit changed().
            if (auto* emitter = impl_->particleSystem->createEmitter()) {
                EmitterParams params;
                params.position = QVector3D(
                    static_cast<float>(impl_->width) / 2.0f,
                    static_cast<float>(impl_->height) / 2.0f,
                    0.0f);
                params.rate = 100.0f;
                params.scaleMin = 10.0f;
                params.scaleMax = 20.0f;
                params.scaleEndMin = 2.0f;
                params.scaleEndMax = 5.0f;
                params.colorStart = QColor(255, 200, 50, 255);
                params.colorEnd = QColor(255, 50, 0, 0);
                params.preWarm = true;
                emitter->setParams(params);
            }
        }
        impl_->rebuildSavedEmitterParamsFromSystem();
    }
}

ParticleSystem* ArtifactParticleLayer::particleSystem()
{
    return impl_->particleSystem.get();
}

const ParticleSystem* ArtifactParticleLayer::particleSystem() const
{
    return impl_->particleSystem.get();
}

void ArtifactParticleLayer::createParticleSystem()
{
    impl_->particleSystem = std::make_unique<ParticleSystem>();
    // デフォルトエミッターをキャンバス中心に配置して即座に描画確認できるようにする
    if (auto* emitter = impl_->particleSystem->createEmitter()) {
        EmitterParams params;
        params.position = QVector3D(
            static_cast<float>(impl_->width) / 2.0f,
            static_cast<float>(impl_->height) / 2.0f,
            0.0f);
        params.rate = 100.0f;
        params.scaleMin = 10.0f;
        params.scaleMax = 20.0f;
        params.scaleEndMin = 2.0f;
        params.scaleEndMax = 5.0f;
        params.colorStart = QColor(255, 200, 50, 255);
        params.colorEnd = QColor(255, 50, 0, 0);
        // 冒頭フレームでも粒子が蓄積した状態で描画されるよう、プリウォームを有効化する。
        // goToFrame() 側が frame <= 1 のときだけ preWarm() を呼ぶため、
        // タイムライン途中のシミュレーション見た目には影響しない。
        params.preWarm = true;
        emitter->setParams(params);
    }
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
}

void ArtifactParticleLayer::resetParticleSystem()
{
    if (impl_->particleSystem) {
        impl_->particleSystem->clear();
    }
    clearFrameCache();
    impl_->cachedFrameNumber = -1;
}

ParticleEmitter* ArtifactParticleLayer::addEmitter()
{
    auto* emitter = impl_->particleSystem->createEmitter();
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    emit emitterAdded(impl_->particleSystem->emitterCount() - 1);
    return emitter;
}

ParticleEmitter* ArtifactParticleLayer::addEmitter(const EmitterParams& params)
{
    auto* emitter = addEmitter();
    if (emitter) {
        emitter->setParams(params);
        impl_->rebuildSavedEmitterParamsFromSystem();
    }
    return emitter;
}

void ArtifactParticleLayer::removeEmitter(int index)
{
    const int previousCount = impl_->particleSystem->emitterCount();
    if (index < 0 || index >= previousCount) {
        return;
    }
    impl_->particleSystem->removeEmitter(index);
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    emit emitterRemoved(index);
}

void ArtifactParticleLayer::clearEmitters()
{
    impl_->particleSystem->clearEmitters();
    impl_->savedEmitterParams.clear();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
}

int ArtifactParticleLayer::emitterCount() const
{
    return impl_->particleSystem->emitterCount();
}

QVector3D ArtifactParticleLayer::emitterPosition() const
{
    const auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    return emitter ? emitter->params().position : QVector3D{};
}

bool ArtifactParticleLayer::setEmitterPosition(const QVector3D& position)
{
    if (!impl_ || !impl_->applyPrimaryEmitterParams([&](EmitterParams& params) {
        params.position = safeEffectorVector(position);
    })) return false;
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

QVector3D ArtifactParticleLayer::emitterDirection() const
{
    const auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    return emitter ? emitter->params().direction : QVector3D{0.0f, -1.0f, 0.0f};
}

bool ArtifactParticleLayer::setEmitterDirection(const QVector3D& direction)
{
    const QVector3D safe = safeEffectorVector(direction);
    if (safe.lengthSquared() <= 0.000001f) return false;
    if (!impl_ || !impl_->applyPrimaryEmitterParams([&](EmitterParams& params) {
        params.direction = safe.normalized();
    })) return false;
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

void ArtifactParticleLayer::addForceEffector(const QVector3D& force)
{
    auto* emitter = firstEmitterOrCreate(impl_->particleSystem.get());
    if (emitter) {
        auto effector = std::make_unique<ForceEffector>();
        effector->force = safeEffectorVector(force);
        emitter->addEffector(std::move(effector));
        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
    }
}

void ArtifactParticleLayer::addVortexEffector(const QVector3D& position, float radius, float angularVelocity)
{
    auto* emitter = firstEmitterOrCreate(impl_->particleSystem.get());
    if (emitter) {
        auto effector = std::make_unique<VortexEffector>();
        effector->position = safeEffectorVector(position);
        effector->radius = safeEffectorValue(radius, 100.0f, 0.0f, 100000.0f);
        effector->angularVelocity = safeEffectorValue(
            angularVelocity, 0.0f, -100000.0f, 100000.0f);
        emitter->addEffector(std::move(effector));
        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
    }
}

void ArtifactParticleLayer::addTurbulenceEffector(float frequency, float amplitude)
{
    auto* emitter = firstEmitterOrCreate(impl_->particleSystem.get());
    if (emitter) {
        auto effector = std::make_unique<TurbulenceEffector>();
        effector->frequency = std::isfinite(frequency)
            ? std::clamp(frequency, 0.0f, 10000.0f) : 1.0f;
        effector->amplitude = std::isfinite(amplitude)
            ? std::clamp(amplitude, 0.0f, 100000.0f) : 1.0f;
        emitter->addEffector(std::move(effector));
        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
    }
}

void ArtifactParticleLayer::addAttractorEffector(const QVector3D& position, float radius, float strength)
{
    auto* emitter = firstEmitterOrCreate(impl_->particleSystem.get());
    if (emitter) {
        auto effector = std::make_unique<AttractorEffector>();
        effector->position = safeEffectorVector(position);
        effector->radius = safeEffectorValue(radius, 100.0f, 0.0f, 100000.0f);
        effector->strength = safeEffectorValue(
            strength, 1.0f, -100000.0f, 100000.0f);
        emitter->addEffector(std::move(effector));
        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
    }
}

void ArtifactParticleLayer::addWindEffector(const QVector3D& direction, float strength)
{
    auto* emitter = firstEmitterOrCreate(impl_->particleSystem.get());
    if (emitter) {
        auto effector = std::make_unique<WindEffector>();
        effector->windDirection = safeEffectorVector(direction);
        effector->windStrength = safeEffectorValue(
            strength, 0.0f, 0.0f, 100000.0f);
        emitter->addEffector(std::move(effector));
        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
    }
}

void ArtifactParticleLayer::clearEffectors()
{
    for (const auto& emitter : impl_->particleSystem->emitters()) {
        if (emitter) emitter->clearEffectors();
    }
    impl_->selectedEffectorIndex = -1;
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
}

int ArtifactParticleLayer::effectorCount() const
{
    const auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    return emitter ? static_cast<int>(emitter->effectors().size()) : 0;
}

int ArtifactParticleLayer::selectedEffectorIndex() const
{
    return impl_ ? impl_->selectedEffectorIndex : -1;
}

bool ArtifactParticleLayer::setEffectorEnabled(int index, bool enabled)
{
    auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || !emitter->setEffectorEnabled(index, enabled)) return false;
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

float ArtifactParticleLayer::effectorStrength(int index) const
{
    const auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size()) ||
        !emitter->effectors()[index]) return 0.0f;
    return emitter->effectors()[index]->strength;
}

bool ArtifactParticleLayer::setEffectorStrength(int index, float strength)
{
    auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size()) ||
        !emitter->effectors()[index]) return false;
    emitter->effectors()[index]->strength = std::isfinite(strength)
        ? std::clamp(strength, 0.0f, 1000000.0f) : 0.0f;
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

QVector3D ArtifactParticleLayer::effectorPosition(int index) const
{
    const auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size()) ||
        !emitter->effectors()[index]) {
        return {};
    }
    return emitter->effectors()[index]->position;
}

bool ArtifactParticleLayer::setEffectorPosition(int index, const QVector3D& position)
{
    auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size()) ||
        !emitter->effectors()[index]) {
        return false;
    }
    emitter->effectors()[index]->position = safeEffectorVector(position);
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

float ArtifactParticleLayer::effectorInfluenceRadius(int index) const
{
    const auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size()) ||
        !emitter->effectors()[index]) return 0.0f;
    const auto& effector = emitter->effectors()[index];
    if (const auto* vortex = dynamic_cast<const VortexEffector*>(effector.get())) return vortex->radius;
    if (const auto* attractor = dynamic_cast<const AttractorEffector*>(effector.get())) return attractor->radius;
    if (const auto* repeller = dynamic_cast<const RepellerEffector*>(effector.get())) return repeller->radius;
    return 0.0f;
}

bool ArtifactParticleLayer::setEffectorInfluenceRadius(int index, float radius)
{
    auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size()) ||
        !emitter->effectors()[index]) return false;
    const float safeRadius = std::isfinite(radius) ? std::clamp(radius, 0.0f, 1000000.0f) : 0.0f;
    auto& effector = emitter->effectors()[index];
    bool changedRadius = false;
    if (auto* vortex = dynamic_cast<VortexEffector*>(effector.get())) { vortex->radius = safeRadius; changedRadius = true; }
    else if (auto* attractor = dynamic_cast<AttractorEffector*>(effector.get())) { attractor->radius = safeRadius; changedRadius = true; }
    else if (auto* repeller = dynamic_cast<RepellerEffector*>(effector.get())) { repeller->radius = safeRadius; changedRadius = true; }
    if (!changedRadius) return false;
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

bool ArtifactParticleLayer::moveEffector(int fromIndex, int toIndex)
{
    auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || !emitter->moveEffector(fromIndex, toIndex)) return false;
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
    return true;
}

void ArtifactParticleLayer::removeEffector(int index)
{
    auto* emitter = impl_ ? impl_->primaryEmitter() : nullptr;
    if (!emitter || index < 0 || index >= static_cast<int>(emitter->effectors().size())) return;
    emitter->removeEffector(index);
    if (impl_->selectedEffectorIndex >= static_cast<int>(emitter->effectors().size())) {
        impl_->selectedEffectorIndex = static_cast<int>(emitter->effectors().size()) - 1;
    }
    impl_->rebuildSavedEmitterParamsFromSystem();
    clearFrameCache();
    Q_EMIT particleSystemChanged();
    Q_EMIT changed();
}

ParticleRenderSettings& ArtifactParticleLayer::renderSettings()
{
    return impl_->particleSystem->renderSettings();
}

const ParticleRenderSettings& ArtifactParticleLayer::renderSettings() const
{
    return impl_->particleSystem->renderSettings();
}

void ArtifactParticleLayer::setRenderSettings(const ParticleRenderSettings& settings)
{
    impl_->particleSystem->setRenderSettings(settings);
    clearFrameCache();
}

void ArtifactParticleLayer::setParticleBlendMode(ParticleBlendMode mode)
{
    impl_->particleSystem->renderSettings().blendMode =
        static_cast<ParticleBlendMode>(std::clamp(static_cast<int>(mode), 0, 4));
    clearFrameCache();
}

ParticleBlendMode ArtifactParticleLayer::particleBlendMode() const
{
    return impl_->particleSystem->renderSettings().blendMode;
}

void ArtifactParticleLayer::play()
{
    impl_->playing = true;
    impl_->particleSystem->setPaused(false);
    emit playbackStateChanged(PlaybackState::Playing);
}

void ArtifactParticleLayer::pause()
{
    impl_->playing = false;
    impl_->particleSystem->setPaused(true);
    emit playbackStateChanged(PlaybackState::Paused);
}

void ArtifactParticleLayer::stop()
{
    impl_->playing = false;
    impl_->particleSystem->setPaused(true);
    reset();
    emit playbackStateChanged(PlaybackState::Stopped);
}

void ArtifactParticleLayer::reset()
{
    impl_->particleSystem->clear();
    clearFrameCache();
    impl_->cachedFrameNumber = -1;
    impl_->lastTime = 0.0f;
}

bool ArtifactParticleLayer::isPlaying() const
{
    return impl_->playing;
}

void ArtifactParticleLayer::setTimeScale(float scale)
{
    impl_->particleSystem->setTimeScale(scale);
    clearFrameCache();
}

float ArtifactParticleLayer::timeScale() const
{
    return impl_->particleSystem->timeScale();
}

void ArtifactParticleLayer::preWarm(float duration)
{
    impl_->refreshShapeTarget(this);
    impl_->particleSystem->preWarm(duration);
    clearFrameCache();
}

void ArtifactParticleLayer::goToFrame(int64_t frameNumber)
{
    ArtifactAbstractLayer::goToFrame(frameNumber);
    frameNumber = currentFrame();
    // Check cache
    if (frameNumber == impl_->cachedFrameNumber) {
        return;
    }
    
    // draw() owns deterministic GPU simulation. Software rendering updates
    // through renderToImage(); do not simulate a second time on frame sync.

    // The simulation state moved to a new frame, so any previously rasterized
    // image is stale even if the frame number cache is about to be updated.
    impl_->cachedFrame = QImage();
    impl_->cachedFrameNumber = frameNumber;
}

QImage ArtifactParticleLayer::renderFrame(int width, int height, float time)
{
    const int safeWidth = std::clamp(width, 1, 16384);
    const int safeHeight = std::clamp(height, 1, 16384);
    const float safeTime = std::isfinite(time)
        ? std::clamp(time, -1000000.0f, 1000000.0f)
        : 0.0f;
    // Reuse the cached backing store when the size matches: a full-HD ARGB32
    // frame is ~8MB, and reallocating + faulting it in on every frame change
    // dominated the software fallback cost.
    if (impl_->cachedFrame.width() != safeWidth ||
        impl_->cachedFrame.height() != safeHeight ||
        impl_->cachedFrame.format() != QImage::Format_ARGB32) {
        impl_->cachedFrame = QImage(safeWidth, safeHeight, QImage::Format_ARGB32);
    }
    QImage& image = impl_->cachedFrame;
    image.fill(Qt::transparent);
    renderToImage(image, safeTime);

    float fps = 30.0f;
    if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
        fps = safeParticleFps(comp->frameRate().framerate());
    }
    impl_->cachedFrameNumber = static_cast<int64_t>(safeTime * fps);
    return image;
}

void ArtifactParticleLayer::renderToImage(QImage& target, float time)
{
    if (!std::isfinite(time)) {
        time = 0.0f;
    } else {
        time = std::clamp(time, -1000000.0f, 1000000.0f);
    }
    impl_->refreshShapeTarget(this);
    // Update particle system to this time
    const float currentTime = std::isfinite(impl_->lastTime) ? impl_->lastTime : 0.0f;
    if (impl_->playing && time < currentTime) {
        reset();
    }
    const float baseTime = std::isfinite(impl_->lastTime) ? impl_->lastTime : 0.0f;
    const float deltaTime = time - baseTime;
    if (deltaTime > 0 && impl_->playing) {
        impl_->particleSystem->update(deltaTime);
        impl_->lastTime = time;
    }
    
    // Clear target
    target.fill(Qt::transparent);
    
    // Render in layer-local space. The composition renderer applies the
    // layer's transform again when it composites the returned image.
    QPainter painter(&target);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    impl_->particleSystem->render(painter, QTransform());
    
    float fps = 30.0f;
    if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
        fps = safeParticleFps(comp->frameRate().framerate());
    }
    emit frameRendered(static_cast<int64_t>(time * fps));
}

void ArtifactParticleLayer::renderToImage(QImage& target, int64_t frameNumber)
{
    float fps = 30.0f;
    if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
        fps = safeParticleFps(comp->frameRate().framerate());
    }
    float time = safeParticleFrameTime(frameNumber, fps);
    renderToImage(target, time);
}

bool ArtifactParticleLayer::getCachedFrame(int64_t frame, QImage& out)
{
    if (frame == impl_->cachedFrameNumber && !impl_->cachedFrame.isNull()) {
        out = impl_->cachedFrame;
        return true;
    }
    return false;
}

void ArtifactParticleLayer::clearFrameCache()
{
    impl_->simulationReusable = false;
    impl_->cachedFrame = QImage();
    impl_->cachedFrameNumber = -1;
}

void ArtifactParticleLayer::loadPreset(const QString& presetName)
{
    clearEmitters();
    
    EmitterParams params;
    
    if (presetName == "fire") {
        params = ParticlePresets::fire();
    } else if (presetName == "campfire") {
        params = ParticlePresets::campfire();
    } else if (presetName == "torch") {
        params = ParticlePresets::torch();
    } else if (presetName == "smoke") {
        params = ParticlePresets::smoke();
    } else if (presetName == "steam") {
        params = ParticlePresets::steam();
    } else if (presetName == "dust") {
        params = ParticlePresets::dust();
    } else if (presetName == "rain") {
        params = ParticlePresets::rain();
    } else if (presetName == "splash") {
        params = ParticlePresets::splash();
    } else if (presetName == "fountain") {
        params = ParticlePresets::fountain();
    } else if (presetName == "explosion") {
        params = ParticlePresets::explosion();
    } else if (presetName == "debris") {
        params = ParticlePresets::debris();
    } else if (presetName == "sparks") {
        params = ParticlePresets::sparks();
    } else if (presetName == "leaves") {
        params = ParticlePresets::leaves();
    } else if (presetName == "snow") {
        params = ParticlePresets::snow();
    } else if (presetName == "pollen") {
        params = ParticlePresets::pollen();
    } else if (presetName == "magic") {
        params = ParticlePresets::magic();
    } else if (presetName == "sparkles") {
        params = ParticlePresets::sparkles();
    } else if (presetName == "energyField") {
        params = ParticlePresets::energyField();
    } else if (presetName == "confetti") {
        params = ParticlePresets::confetti();
    } else if (presetName == "bubbles") {
        params = ParticlePresets::bubbles();
    } else if (presetName == "ash") {
        params = ParticlePresets::ash();
    } else if (presetName == "ember") {
        params = ParticlePresets::ember();
    } else {
        // Default fallback
        params = ParticlePresets::fire();
    }

    params.position =
        defaultEmitterPositionForPreset(presetName, impl_->width, impl_->height);
    addEmitter(params);
    const QStringList presets = availablePresets();
    impl_->presetName = presets.contains(presetName)
        ? presetName
        : QStringLiteral("fire");
    impl_->rebuildSavedEmitterParamsFromSystem();
    emit particleSystemChanged();
}

const QStringList& particlePresetNames()
{
    static const QStringList presets = {
        "fire",
        "campfire",
        "torch",
        "smoke",
        "steam",
        "dust",
        "rain",
        "splash",
        "fountain",
        "explosion",
        "debris",
        "sparks",
        "leaves",
        "snow",
        "pollen",
        "magic",
        "sparkles",
        "energyField",
        "confetti",
        "bubbles",
        "ash",
        "ember"
    };
    return presets;
}

QStringList particlePresetDisplayNames()
{
    QStringList labels;
    labels.reserve(particlePresetNames().size());
    for (const QString& name : particlePresetNames()) {
        // Split camelCase into words so "energyField" reads as
        // "Energy Field" next to the single word presets.
        QString spaced;
        spaced.reserve(name.size() + 4);
        for (int index = 0; index < name.size(); ++index) {
            const QChar character = name.at(index);
            if (character.isUpper() && index > 0) {
                spaced.append(QLatin1Char(' '));
            }
            spaced.append(character);
        }
        if (!spaced.isEmpty()) {
            spaced[0] = spaced.at(0).toUpper();
        }
        labels.append(spaced);
    }
    return labels;
}

QStringList ArtifactParticleLayer::availablePresets() const
{
    return particlePresetNames();
}

QString ArtifactParticleLayer::presetName() const
{
    return impl_ ? impl_->presetName : QStringLiteral("Custom");
}

std::vector<ArtifactCore::PropertyGroup> ArtifactParticleLayer::getLayerPropertyGroups() const
{
    auto groups = ArtifactAbstractLayer::getLayerPropertyGroups();
    for (auto& group : groups) {
        group.removeProperty(QStringLiteral("layer.is3D"));
    }
    ArtifactCore::PropertyGroup particleGroup(QStringLiteral("Particle System"));

    auto makeProp = [this](const QString& name, ArtifactCore::PropertyType type, const QVariant& value, int priority = 0) {
        return persistentLayerProperty(name, type, value, priority);
    };

    // Keep the first-touch workflow compact: preset selection is an explicit
    // action and does not expose the whole emitter stack as the entry point.
    ArtifactCore::PropertyGroup quickSetupGroup(QStringLiteral("Quick Setup"));
    auto presetProp = makeProp(QStringLiteral("particle.quick.preset"),
                               ArtifactCore::PropertyType::Integer, 0, -300);
    presetProp->setDisplayLabel(QStringLiteral("Preset"));
    presetProp->setHardRange(0, 21);
    presetProp->setSoftRange(0, 21);
    presetProp->setTooltip(QStringLiteral(
        "Select a 2D starter preset. Applying a preset replaces the emitter settings."));
    quickSetupGroup.addProperty(presetProp);
    auto preWarmQuickProp = makeProp(QStringLiteral("particle.quick.preWarm"),
                                     ArtifactCore::PropertyType::Boolean,
                                     false, -299);
    preWarmQuickProp->setDisplayLabel(QStringLiteral("Pre-Warm Preview"));
    preWarmQuickProp->setTooltip(QStringLiteral(
        "Pre-simulate the current emitter so smoke, trails, and bursts are visible immediately."));
    quickSetupGroup.addProperty(preWarmQuickProp);
    groups.push_back(quickSetupGroup);

    ArtifactCore::PropertyGroup shapeTargetGroup(QStringLiteral("Shape Target"));
    auto shapeTargetEnabledProp = makeProp(
        QStringLiteral("particle.shapeTarget.enabled"),
        ArtifactCore::PropertyType::Boolean, impl_->shapeTargetEnabled, -260);
    shapeTargetEnabledProp->setDisplayLabel(QStringLiteral("Enable Shape Target"));
    shapeTargetGroup.addProperty(shapeTargetEnabledProp);
    auto shapeTargetLayerProp = makeProp(
        QStringLiteral("particle.shapeTarget.layerId"),
        ArtifactCore::PropertyType::ObjectReference,
        impl_->shapeTargetLayerId.isNil()
            ? QString() : impl_->shapeTargetLayerId.toString(), -259);
    shapeTargetLayerProp->setDisplayLabel(QStringLiteral("Target Layer"));
    shapeTargetLayerProp->setTooltip(QStringLiteral(
        "Choose a static Shape or Text layer. Animated geometry or transforms are not supported."));
    ArtifactCore::PropertyMetadata shapeTargetMetadata;
    shapeTargetMetadata.referenceTypeName = QStringLiteral("LayerID");
    shapeTargetLayerProp->setMetadata(shapeTargetMetadata);
    shapeTargetGroup.addProperty(shapeTargetLayerProp);
    auto shapeTargetStrengthProp = makeProp(
        QStringLiteral("particle.shapeTarget.strength"),
        ArtifactCore::PropertyType::Float, impl_->shapeTargetStrength, -258);
    shapeTargetStrengthProp->setDisplayLabel(QStringLiteral("Attraction Strength"));
    shapeTargetStrengthProp->setUnit(QStringLiteral("px/s²"));
    shapeTargetStrengthProp->setHardRange(0.0, 100000.0);
    shapeTargetStrengthProp->setSoftRange(0.0, 2000.0);
    shapeTargetGroup.addProperty(shapeTargetStrengthProp);
    if (!is3D()) {
        groups.push_back(shapeTargetGroup);
    }

    particleGroup.addProperty(makeProp(QStringLiteral("particle.playing"), ArtifactCore::PropertyType::Boolean, isPlaying(), -140));
    auto timeScaleProp = makeProp(QStringLiteral("particle.timeScale"), ArtifactCore::PropertyType::Float, timeScale(), -130);
    timeScaleProp->setHardRange(0.0, 1000000.0);
    particleGroup.addProperty(timeScaleProp);
    // Keep both the editor and the property cache non-negative.
    auto emitterCountProp = makeProp(QStringLiteral("particle.emitterCount"), ArtifactCore::PropertyType::Integer, emitterCount(), -120);
    emitterCountProp->setMinValue(0);
    emitterCountProp->setHardRange(0, 1024);
    particleGroup.addProperty(emitterCountProp);
    auto previewWidthProp = makeProp(QStringLiteral("particle.previewWidth"), ArtifactCore::PropertyType::Integer, impl_->width, -110);
    previewWidthProp->setHardRange(1, 16384);
    particleGroup.addProperty(previewWidthProp);
    auto previewHeightProp = makeProp(QStringLiteral("particle.previewHeight"), ArtifactCore::PropertyType::Integer, impl_->height, -100);
    previewHeightProp->setHardRange(1, 16384);
    particleGroup.addProperty(previewHeightProp);

    const auto& rs = renderSettings();
    auto blendModeProp = makeProp(QStringLiteral("particle.render.blendMode"), ArtifactCore::PropertyType::Integer, static_cast<int>(rs.blendMode), -90);
    blendModeProp->setHardRange(0, 4);
    blendModeProp->setTooltip(QStringLiteral("0=Additive, 1=Subtractive, 2=Normal, 3=Screen, 4=Multiply"));
    particleGroup.addProperty(blendModeProp);
    auto billboardModeProp = makeProp(QStringLiteral("particle.render.billboardMode"), ArtifactCore::PropertyType::Integer, static_cast<int>(rs.billboardMode), -80);
    billboardModeProp->setHardRange(0, 3);
    billboardModeProp->setTooltip(QStringLiteral("0=None, 1=ScreenAligned, 2=ViewPlane, 3=VelocityAligned"));
    particleGroup.addProperty(billboardModeProp);
    auto falloffModeProp = makeProp(QStringLiteral("particle.render.falloffMode"),
                                    ArtifactCore::PropertyType::Integer,
                                    static_cast<int>(rs.falloffMode), -75);
    falloffModeProp->setDisplayLabel(QStringLiteral("Particle Shape"));
    falloffModeProp->setHardRange(0, 5);
    falloffModeProp->setTooltip(QStringLiteral(
        "GPU procedural particles: 0=Soft Circle, 1=Gaussian Density, "
        "2=Hard Circle, 3=Ring, 4=Diamond, 5=Cross. "
        "Hard Circle, Ring, Diamond and Cross support stretch; "
        "textured particles use their existing appearance."));
    particleGroup.addProperty(falloffModeProp);
    auto ringRadiusProp = makeProp(QStringLiteral("particle.render.ringInnerRadius"),
                                   ArtifactCore::PropertyType::Float, rs.ringInnerRadius, -74);
    ringRadiusProp->setDisplayLabel(QStringLiteral("Ring Inner Radius"));
    ringRadiusProp->setHardRange(0.0, 0.98);
    ringRadiusProp->setSoftRange(0.0, 0.95);
    ringRadiusProp->setStep(0.01);
    ringRadiusProp->setTooltip(QStringLiteral(
        "Ring inner radius relative to its outer radius; applies to GPU Ring particles."));
    particleGroup.addProperty(ringRadiusProp);
    auto animateRingProp = makeProp(QStringLiteral("particle.render.animateRingInnerRadius"),
                                    ArtifactCore::PropertyType::Boolean,
                                    rs.animateRingInnerRadius, -74);
    animateRingProp->setDisplayLabel(QStringLiteral("Animate Ring Radius"));
    animateRingProp->setTooltip(QStringLiteral(
        "Interpolate ring inner radius from its start value to its end value over particle life."));
    particleGroup.addProperty(animateRingProp);
    auto ringRadiusEndProp = makeProp(QStringLiteral("particle.render.ringInnerRadiusEnd"),
                                      ArtifactCore::PropertyType::Float, rs.ringInnerRadiusEnd, -74);
    ringRadiusEndProp->setDisplayLabel(QStringLiteral("Ring Inner Radius End"));
    ringRadiusEndProp->setHardRange(0.0, 0.98);
    ringRadiusEndProp->setSoftRange(0.0, 0.95);
    ringRadiusEndProp->setStep(0.01);
    particleGroup.addProperty(ringRadiusEndProp);
    auto intensityProp = makeProp(QStringLiteral("particle.render.colorIntensity"),
                                  ArtifactCore::PropertyType::Float, rs.colorIntensity, -74);
    intensityProp->setDisplayLabel(QStringLiteral("Color Intensity"));
    intensityProp->setHardRange(0.0, 16.0);
    intensityProp->setSoftRange(0.0, 4.0);
    intensityProp->setStep(0.05);
    intensityProp->setTooltip(QStringLiteral(
        "GPU procedural particle RGB multiplier in the working color space. "
        "Output range depends on the render target; textured particles use the image path."));
    particleGroup.addProperty(intensityProp);
    auto fullDensityProp = makeProp(QStringLiteral("particle.render.fullParticleDensity"),
                                    ArtifactCore::PropertyType::Boolean,
                                    rs.fullParticleDensity, -73);
    fullDensityProp->setDisplayLabel(QStringLiteral("Disable Density LOD"));
    fullDensityProp->setTooltip(QStringLiteral(
        "Disable scale-based GPU particle thinning for preview and offscreen rendering. "
        "GPU particle capacity still applies; this may increase rendering cost."));
    particleGroup.addProperty(fullDensityProp);
    auto trailEnabledProp = makeProp(QStringLiteral("particle.render.trailEnabled"),
                                     ArtifactCore::PropertyType::Boolean, rs.trailEnabled, -36);
    trailEnabledProp->setDisplayLabel(QStringLiteral("Particle Trail"));
    trailEnabledProp->setTooltip(QStringLiteral(
        "Draw a trail behind each particle. Longer trails require the 2D GPU path."));
    particleGroup.addProperty(trailEnabledProp);
    if (!is3D()) {
        auto length = makeProp(QStringLiteral("particle.render.trailLength"),
                               ArtifactCore::PropertyType::Integer, rs.trailLength, -37);
        length->setDisplayLabel(QStringLiteral("Trail Steps"));
        length->setHardRange(1, 64);
        length->setSoftRange(1, 64);
        length->setTooltip(QStringLiteral(
            "Simulation steps per trail. Software and overflow particles use one segment."));
        particleGroup.addProperty(length);
    }
    auto trailWidthProp = makeProp(QStringLiteral("particle.render.trailWidth"),
                                   ArtifactCore::PropertyType::Float, rs.trailWidth, -35);
    trailWidthProp->setDisplayLabel(QStringLiteral("Trail Width"));
    trailWidthProp->setUnit(QStringLiteral("px"));
    trailWidthProp->setHardRange(0.1, 1000000.0);
    trailWidthProp->setSoftRange(0.1, 100.0);
    trailWidthProp->setStep(0.1);
    particleGroup.addProperty(trailWidthProp);
    auto trailFadeProp = makeProp(QStringLiteral("particle.render.trailFade"),
                                  ArtifactCore::PropertyType::Float, rs.trailFade, -34);
    trailFadeProp->setDisplayLabel(QStringLiteral("Trail Opacity"));
    trailFadeProp->setHardRange(0.0, 1.0);
    trailFadeProp->setSoftRange(0.0, 1.0);
    trailFadeProp->setStep(0.01);
    particleGroup.addProperty(trailFadeProp);
    auto sortModeProp = makeProp(QStringLiteral("particle.render.sortMode"), ArtifactCore::PropertyType::Integer, static_cast<int>(rs.sortMode), -70);
    sortModeProp->setHardRange(0, 3);
    sortModeProp->setTooltip(QStringLiteral("0=None, 1=Distance, 2=OldestFirst, 3=YoungestFirst"));
    particleGroup.addProperty(sortModeProp);
    particleGroup.addProperty(makeProp(QStringLiteral("particle.render.depthTest"), ArtifactCore::PropertyType::Boolean, rs.depthTest, -60));
    particleGroup.addProperty(makeProp(QStringLiteral("particle.render.depthWrite"), ArtifactCore::PropertyType::Boolean, rs.depthWrite, -50));
    auto softParticlesProp = makeProp(QStringLiteral("particle.render.softParticles"), ArtifactCore::PropertyType::Boolean, rs.softParticles, -40);
    softParticlesProp->setDisplayLabel(QStringLiteral("Soft Particles"));
    particleGroup.addProperty(softParticlesProp);

    auto softParticleDistanceProp = makeProp(QStringLiteral("particle.render.softParticleDistance"), ArtifactCore::PropertyType::Float, rs.softParticleDistance, -39);
    softParticleDistanceProp->setDisplayLabel(QStringLiteral("Soft Particle Distance"));
    softParticleDistanceProp->setUnit(QStringLiteral("px"));
    softParticleDistanceProp->setHardRange(0.0, 1000000.0);
    softParticleDistanceProp->setSoftRange(0.0, 200.0);
    softParticleDistanceProp->setStep(0.1);
    particleGroup.addProperty(softParticleDistanceProp);

    auto stretchEnabledProp = makeProp(QStringLiteral("particle.render.stretchEnabled"), ArtifactCore::PropertyType::Boolean, rs.stretchEnabled, -38);
    stretchEnabledProp->setDisplayLabel(QStringLiteral("Velocity Stretch"));
    particleGroup.addProperty(stretchEnabledProp);

    auto stretchFactorProp = makeProp(QStringLiteral("particle.render.stretchFactor"), ArtifactCore::PropertyType::Float, rs.stretchFactor, -37);
    stretchFactorProp->setDisplayLabel(QStringLiteral("Stretch Factor"));
    stretchFactorProp->setHardRange(0.0, 1000000.0);
    stretchFactorProp->setSoftRange(0.0, 20.0);
    stretchFactorProp->setStep(0.1);
    particleGroup.addProperty(stretchFactorProp);

    groups.push_back(particleGroup);

    ArtifactCore::PropertyGroup effectorsGroup(QStringLiteral("Effectors"));
    auto effectorCountProp = makeProp(QStringLiteral("particle.effectors.count"),
                                      ArtifactCore::PropertyType::Integer,
                                      effectorCount(), -200);
    effectorCountProp->setDisplayLabel(QStringLiteral("Stack Count"));
    effectorCountProp->setMinValue(0);
    effectorCountProp->setHardRange(0, 1024);
    effectorCountProp->setTooltip(QStringLiteral(
        "Effectors are evaluated in stack order. Use the Particle editor to reorder them."));
    effectorsGroup.addProperty(effectorCountProp);
    auto selectedEffectorProp = makeProp(QStringLiteral("particle.effectors.selectedIndex"),
                                         ArtifactCore::PropertyType::Integer,
                                         impl_->selectedEffectorIndex, -199);
    selectedEffectorProp->setDisplayLabel(QStringLiteral("Selected Effector"));
    selectedEffectorProp->setHardRange(-1, 1023);
    effectorsGroup.addProperty(selectedEffectorProp);
    auto addEffectorProp = makeProp(QStringLiteral("particle.effectors.addType"),
                                    ArtifactCore::PropertyType::Integer, 0, -198);
    addEffectorProp->setDisplayLabel(QStringLiteral("Add Effector Type"));
    addEffectorProp->setHardRange(0, 7);
    // These numbers are an editor-only index, NOT the EffectorType enum value.
    addEffectorProp->setTooltip(QStringLiteral(
        "0=Force, 1=Vortex, 2=Turbulence, 3=Attractor, 4=Repeller, 5=Wind, 6=Flocking, 7=Kill"));
    effectorsGroup.addProperty(addEffectorProp);
    auto removeEffectorProp = makeProp(QStringLiteral("particle.effectors.removeSelected"),
                                       ArtifactCore::PropertyType::Boolean, false, -197);
    removeEffectorProp->setDisplayLabel(QStringLiteral("Remove Selected"));
    effectorsGroup.addProperty(removeEffectorProp);
    auto moveEffectorProp = makeProp(QStringLiteral("particle.effectors.moveSelectedTo"),
                                     ArtifactCore::PropertyType::Integer, -1, -196);
    moveEffectorProp->setDisplayLabel(QStringLiteral("Move Selected To"));
    moveEffectorProp->setHardRange(0, 1023);
    effectorsGroup.addProperty(moveEffectorProp);
    auto enabledEffectorProp = makeProp(QStringLiteral("particle.effectors.selectedEnabled"),
                                        ArtifactCore::PropertyType::Boolean, true, -195);
    enabledEffectorProp->setDisplayLabel(QStringLiteral("Selected Enabled"));
    effectorsGroup.addProperty(enabledEffectorProp);
    auto selectedEffectorStrengthProp = makeProp(
        QStringLiteral("particle.effectors.selectedStrength"),
        ArtifactCore::PropertyType::Float,
        effectorStrength(selectedEffectorIndex()), -194);
    selectedEffectorStrengthProp->setDisplayLabel(QStringLiteral("Selected Strength"));
    selectedEffectorStrengthProp->setHardRange(0.0, 1000000.0);
    selectedEffectorStrengthProp->setSoftRange(0.0, 1000.0);
    selectedEffectorStrengthProp->setStep(0.1);
    effectorsGroup.addProperty(selectedEffectorStrengthProp);
    auto selectedEffectorXProp = makeProp(QStringLiteral("particle.effectors.selectedPositionX"),
                                          ArtifactCore::PropertyType::Float,
                                          effectorPosition(selectedEffectorIndex()).x(), -194);
    selectedEffectorXProp->setDisplayLabel(QStringLiteral("Selected Position X"));
    selectedEffectorXProp->setUnit(QStringLiteral("px"));
    selectedEffectorXProp->setHardRange(-1000000.0, 1000000.0);
    effectorsGroup.addProperty(selectedEffectorXProp);
    auto selectedEffectorYProp = makeProp(QStringLiteral("particle.effectors.selectedPositionY"),
                                          ArtifactCore::PropertyType::Float,
                                          effectorPosition(selectedEffectorIndex()).y(), -193);
    selectedEffectorYProp->setDisplayLabel(QStringLiteral("Selected Position Y"));
    selectedEffectorYProp->setUnit(QStringLiteral("px"));
    selectedEffectorYProp->setHardRange(-1000000.0, 1000000.0);
    effectorsGroup.addProperty(selectedEffectorYProp);
    auto selectedEffectorRadiusProp = makeProp(
        QStringLiteral("particle.effectors.selectedInfluenceRadius"),
        ArtifactCore::PropertyType::Float,
        effectorInfluenceRadius(selectedEffectorIndex()), -192);
    selectedEffectorRadiusProp->setDisplayLabel(QStringLiteral("Influence Radius"));
    selectedEffectorRadiusProp->setUnit(QStringLiteral("px"));
    selectedEffectorRadiusProp->setHardRange(0.0, 1000000.0);
    effectorsGroup.addProperty(selectedEffectorRadiusProp);
    groups.push_back(effectorsGroup);

    ArtifactCore::PropertyGroup emitterGroup(QStringLiteral("Emitter"));
    const EmitterParams emitter = impl_->primaryEmitterParams().value_or(EmitterParams{});

    auto emitterShapeProp = makeProp(QStringLiteral("particle.emitter.shape"), ArtifactCore::PropertyType::Integer, static_cast<int>(emitter.shape), -240);
    // Mesh(6) and Surface(7) have no emission-position implementation, so they are
    // not offered here. JSON still accepts 0..7 to keep existing documents loadable.
    emitterShapeProp->setHardRange(0, 5);
    emitterShapeProp->setDisplayLabel(QStringLiteral("Shape"));
    emitterShapeProp->setTooltip(QStringLiteral("0=Point, 1=Sphere, 2=Box, 3=Circle, 4=Rectangle, 5=Line"));
    emitterGroup.addProperty(emitterShapeProp);

    auto emitterModeProp = makeProp(QStringLiteral("particle.emitter.mode"), ArtifactCore::PropertyType::Integer, static_cast<int>(emitter.mode), -239);
    emitterModeProp->setHardRange(0, 2);
    emitterModeProp->setDisplayLabel(QStringLiteral("Emission Mode"));
    emitterModeProp->setTooltip(QStringLiteral("0=Continuous, 1=Burst, 2=Triggered"));
    emitterGroup.addProperty(emitterModeProp);

    auto positionXProp = makeProp(QStringLiteral("particle.emitter.positionX"), ArtifactCore::PropertyType::Float, emitter.position.x(), -238);
    positionXProp->setDisplayLabel(QStringLiteral("Position X"));
    positionXProp->setUnit(QStringLiteral("px"));
    positionXProp->setHardRange(-1000000.0, 1000000.0);
    positionXProp->setSoftRange(-20000.0, 20000.0);
    emitterGroup.addProperty(positionXProp);

    auto positionYProp = makeProp(QStringLiteral("particle.emitter.positionY"), ArtifactCore::PropertyType::Float, emitter.position.y(), -237);
    positionYProp->setDisplayLabel(QStringLiteral("Position Y"));
    positionYProp->setUnit(QStringLiteral("px"));
    positionYProp->setHardRange(-1000000.0, 1000000.0);
    positionYProp->setSoftRange(-20000.0, 20000.0);
    emitterGroup.addProperty(positionYProp);

    auto rotationXProp = makeProp(QStringLiteral("particle.emitter.rotationX"), ArtifactCore::PropertyType::Float, emitter.rotation.x(), -236);
    rotationXProp->setDisplayLabel(QStringLiteral("Rotation X"));
    rotationXProp->setUnit(QStringLiteral("deg"));
    rotationXProp->setHardRange(-1000000.0, 1000000.0);
    rotationXProp->setSoftRange(-360.0, 360.0);
    emitterGroup.addProperty(rotationXProp);

    auto rotationYProp = makeProp(QStringLiteral("particle.emitter.rotationY"), ArtifactCore::PropertyType::Float, emitter.rotation.y(), -235);
    rotationYProp->setDisplayLabel(QStringLiteral("Rotation Y"));
    rotationYProp->setUnit(QStringLiteral("deg"));
    rotationYProp->setHardRange(-1000000.0, 1000000.0);
    rotationYProp->setSoftRange(-360.0, 360.0);
    emitterGroup.addProperty(rotationYProp);

    auto rotationZProp = makeProp(QStringLiteral("particle.emitter.rotationZ"), ArtifactCore::PropertyType::Float, emitter.rotation.z(), -234);
    rotationZProp->setDisplayLabel(QStringLiteral("Rotation Z"));
    rotationZProp->setUnit(QStringLiteral("deg"));
    rotationZProp->setHardRange(-1000000.0, 1000000.0);
    rotationZProp->setSoftRange(-360.0, 360.0);
    emitterGroup.addProperty(rotationZProp);

    auto rotationSpeedMinProp = makeProp(QStringLiteral("particle.emitter.rotationSpeedMin"), ArtifactCore::PropertyType::Float, emitter.rotationSpeedMin, -233);
    rotationSpeedMinProp->setDisplayLabel(QStringLiteral("Spin Min"));
    rotationSpeedMinProp->setUnit(QStringLiteral("deg/s"));
    rotationSpeedMinProp->setHardRange(-1000000.0, 1000000.0);
    rotationSpeedMinProp->setSoftRange(-720.0, 720.0);
    rotationSpeedMinProp->setStep(1.0);
    emitterGroup.addProperty(rotationSpeedMinProp);

    auto rotationSpeedMaxProp = makeProp(QStringLiteral("particle.emitter.rotationSpeedMax"), ArtifactCore::PropertyType::Float, emitter.rotationSpeedMax, -232);
    rotationSpeedMaxProp->setDisplayLabel(QStringLiteral("Spin Max"));
    rotationSpeedMaxProp->setUnit(QStringLiteral("deg/s"));
    rotationSpeedMaxProp->setHardRange(-1000000.0, 1000000.0);
    rotationSpeedMaxProp->setSoftRange(-720.0, 720.0);
    rotationSpeedMaxProp->setStep(1.0);
    emitterGroup.addProperty(rotationSpeedMaxProp);

    auto directionXProp = makeProp(QStringLiteral("particle.emitter.directionX"), ArtifactCore::PropertyType::Float, emitter.direction.x(), -233);
    directionXProp->setDisplayLabel(QStringLiteral("Direction X"));
    directionXProp->setHardRange(-1000000.0, 1000000.0);
    directionXProp->setSoftRange(-1.0, 1.0);
    directionXProp->setStep(0.01);
    emitterGroup.addProperty(directionXProp);

    auto directionYProp = makeProp(QStringLiteral("particle.emitter.directionY"), ArtifactCore::PropertyType::Float, emitter.direction.y(), -232);
    directionYProp->setDisplayLabel(QStringLiteral("Direction Y"));
    directionYProp->setHardRange(-1000000.0, 1000000.0);
    directionYProp->setSoftRange(-1.0, 1.0);
    directionYProp->setStep(0.01);
    emitterGroup.addProperty(directionYProp);

    auto directionZProp = makeProp(QStringLiteral("particle.emitter.directionZ"), ArtifactCore::PropertyType::Float, emitter.direction.z(), -231);
    directionZProp->setDisplayLabel(QStringLiteral("Direction Z"));
    directionZProp->setHardRange(-1000000.0, 1000000.0);
    directionZProp->setSoftRange(-1.0, 1.0);
    directionZProp->setStep(0.01);
    emitterGroup.addProperty(directionZProp);

    auto radiusProp = makeProp(QStringLiteral("particle.emitter.radius"), ArtifactCore::PropertyType::Float, emitter.radius, -230);
    radiusProp->setDisplayLabel(QStringLiteral("Radius"));
    radiusProp->setUnit(QStringLiteral("px"));
    radiusProp->setHardRange(0.0, 1000000.0);
    radiusProp->setSoftRange(0.0, 5000.0);
    emitterGroup.addProperty(radiusProp);

    auto widthProp = makeProp(QStringLiteral("particle.emitter.width"), ArtifactCore::PropertyType::Float, emitter.width, -229);
    widthProp->setDisplayLabel(QStringLiteral("Width"));
    widthProp->setUnit(QStringLiteral("px"));
    widthProp->setHardRange(0.0, 1000000.0);
    widthProp->setSoftRange(0.0, 10000.0);
    emitterGroup.addProperty(widthProp);

    auto heightProp = makeProp(QStringLiteral("particle.emitter.height"), ArtifactCore::PropertyType::Float, emitter.height, -228);
    heightProp->setDisplayLabel(QStringLiteral("Height"));
    heightProp->setUnit(QStringLiteral("px"));
    heightProp->setHardRange(0.0, 1000000.0);
    heightProp->setSoftRange(0.0, 10000.0);
    emitterGroup.addProperty(heightProp);

    auto depthProp = makeProp(QStringLiteral("particle.emitter.depth"), ArtifactCore::PropertyType::Float, emitter.depth, -227);
    depthProp->setDisplayLabel(QStringLiteral("Depth"));
    depthProp->setUnit(QStringLiteral("px"));
    depthProp->setHardRange(0.0, 1000000.0);
    depthProp->setSoftRange(0.0, 10000.0);
    emitterGroup.addProperty(depthProp);

    auto lineLengthProp = makeProp(QStringLiteral("particle.emitter.lineLength"), ArtifactCore::PropertyType::Float, emitter.lineLength, -226);
    lineLengthProp->setDisplayLabel(QStringLiteral("Line Length"));
    lineLengthProp->setUnit(QStringLiteral("px"));
    lineLengthProp->setHardRange(0.0, 1000000.0);
    lineLengthProp->setSoftRange(0.0, 10000.0);
    emitterGroup.addProperty(lineLengthProp);

    auto directionSpreadProp = makeProp(QStringLiteral("particle.emitter.directionSpread"), ArtifactCore::PropertyType::Float, emitter.directionSpread, -225);
    directionSpreadProp->setDisplayLabel(QStringLiteral("Direction Spread"));
    directionSpreadProp->setUnit(QStringLiteral("deg"));
    directionSpreadProp->setHardRange(0.0, 360.0);
    directionSpreadProp->setSoftRange(0.0, 360.0);
    emitterGroup.addProperty(directionSpreadProp);

    auto rateProp = makeProp(QStringLiteral("particle.emitter.rate"), ArtifactCore::PropertyType::Float, emitter.rate, -224);
    rateProp->setDisplayLabel(QStringLiteral("Rate"));
    rateProp->setUnit(QStringLiteral("/s"));
    rateProp->setHardRange(0.0, 1000000.0);
    rateProp->setSoftRange(0.0, 2000.0);
    emitterGroup.addProperty(rateProp);

    auto burstCountProp = makeProp(QStringLiteral("particle.emitter.burstCount"), ArtifactCore::PropertyType::Integer, emitter.burstCount, -223);
    burstCountProp->setDisplayLabel(QStringLiteral("Burst Count"));
    burstCountProp->setHardRange(0, 10000000);
    burstCountProp->setSoftRange(1, 5000);
    emitterGroup.addProperty(burstCountProp);

    auto burstIntervalProp = makeProp(QStringLiteral("particle.emitter.burstInterval"), ArtifactCore::PropertyType::Float, emitter.burstInterval, -222);
    burstIntervalProp->setDisplayLabel(QStringLiteral("Burst Interval"));
    burstIntervalProp->setUnit(QStringLiteral("s"));
    burstIntervalProp->setHardRange(0.0, 1000000.0);
    burstIntervalProp->setSoftRange(0.0, 10.0);
    burstIntervalProp->setStep(0.01);
    emitterGroup.addProperty(burstIntervalProp);

    auto maxParticlesProp = makeProp(QStringLiteral("particle.emitter.maxParticles"), ArtifactCore::PropertyType::Integer, emitter.maxParticles, -221);
    maxParticlesProp->setDisplayLabel(QStringLiteral("Max Particles"));
    maxParticlesProp->setHardRange(1, 10000000);
    maxParticlesProp->setSoftRange(1, 20000);
    emitterGroup.addProperty(maxParticlesProp);

    auto texturePathProp = makeProp(QStringLiteral("particle.emitter.texturePath"), ArtifactCore::PropertyType::String, emitter.texturePath, -220);
    texturePathProp->setDisplayLabel(QStringLiteral("Texture Path"));
    emitterGroup.addProperty(texturePathProp);

    auto textureRowsProp = makeProp(QStringLiteral("particle.emitter.textureRows"), ArtifactCore::PropertyType::Integer, emitter.textureRows, -219);
    textureRowsProp->setDisplayLabel(QStringLiteral("Texture Rows"));
    textureRowsProp->setHardRange(1, 1024);
    textureRowsProp->setSoftRange(1, 16);
    emitterGroup.addProperty(textureRowsProp);

    auto textureColsProp = makeProp(QStringLiteral("particle.emitter.textureCols"), ArtifactCore::PropertyType::Integer, emitter.textureCols, -218);
    textureColsProp->setDisplayLabel(QStringLiteral("Texture Cols"));
    textureColsProp->setHardRange(1, 1024);
    textureColsProp->setSoftRange(1, 16);
    emitterGroup.addProperty(textureColsProp);

    auto randomFrameProp = makeProp(QStringLiteral("particle.emitter.randomFrame"), ArtifactCore::PropertyType::Boolean, emitter.randomFrame, -217);
    randomFrameProp->setDisplayLabel(QStringLiteral("Random Frame"));
    emitterGroup.addProperty(randomFrameProp);

    auto startFrameProp = makeProp(QStringLiteral("particle.emitter.startFrame"), ArtifactCore::PropertyType::Integer, emitter.startFrame, -216);
    startFrameProp->setDisplayLabel(QStringLiteral("Start Frame"));
    startFrameProp->setHardRange(0, 1000000000);
    startFrameProp->setSoftRange(0, 256);
    emitterGroup.addProperty(startFrameProp);

    auto frameCountProp = makeProp(QStringLiteral("particle.emitter.frameCount"), ArtifactCore::PropertyType::Integer, emitter.frameCount, -215);
    frameCountProp->setDisplayLabel(QStringLiteral("Frame Count"));
    frameCountProp->setHardRange(1, 1000000);
    frameCountProp->setSoftRange(1, 256);
    emitterGroup.addProperty(frameCountProp);

    auto frameRateProp = makeProp(QStringLiteral("particle.emitter.frameRate"), ArtifactCore::PropertyType::Float, emitter.frameRate, -214);
    frameRateProp->setHardRange(0.001, 1000.0);
    frameRateProp->setDisplayLabel(QStringLiteral("Frame Rate"));
    frameRateProp->setUnit(QStringLiteral("fps"));
    frameRateProp->setSoftRange(0.0, 240.0);
    frameRateProp->setStep(0.1);
    emitterGroup.addProperty(frameRateProp);

    auto massProp = makeProp(QStringLiteral("particle.emitter.mass"), ArtifactCore::PropertyType::Float, emitter.mass, -213);
    massProp->setDisplayLabel(QStringLiteral("Mass"));
    massProp->setHardRange(0.0, 1000000.0);
    massProp->setSoftRange(0.01, 100.0);
    massProp->setStep(0.01);
    emitterGroup.addProperty(massProp);

    auto inheritVelocityProp = makeProp(QStringLiteral("particle.emitter.inheritVelocity"), ArtifactCore::PropertyType::Boolean, emitter.inheritVelocity, -212);
    inheritVelocityProp->setDisplayLabel(QStringLiteral("Inherit Velocity"));
    emitterGroup.addProperty(inheritVelocityProp);

    auto worldSpaceProp = makeProp(QStringLiteral("particle.emitter.worldSpace"), ArtifactCore::PropertyType::Boolean, emitter.worldSpace, -211);
    worldSpaceProp->setDisplayLabel(QStringLiteral("World Space"));
    emitterGroup.addProperty(worldSpaceProp);

    auto preWarmProp = makeProp(QStringLiteral("particle.emitter.preWarm"), ArtifactCore::PropertyType::Boolean, emitter.preWarm, -210);
    preWarmProp->setDisplayLabel(QStringLiteral("Pre Warm"));
    emitterGroup.addProperty(preWarmProp);

    groups.push_back(emitterGroup);

    ArtifactCore::PropertyGroup simulationGroup(QStringLiteral("Simulation"));
    auto deterministicProp = makeProp(
        QStringLiteral("particle.simulation.deterministic"),
        ArtifactCore::PropertyType::Boolean, emitter.deterministic, -240);
    deterministicProp->setDisplayLabel(QStringLiteral("Deterministic"));
    deterministicProp->setTooltip(QStringLiteral(
        "Use fixed-step simulation and a stable random seed for repeatable seeking."));
    simulationGroup.addProperty(deterministicProp);

    auto seedProp = makeProp(
        QStringLiteral("particle.simulation.randomSeed"),
        ArtifactCore::PropertyType::Integer,
        static_cast<qlonglong>(emitter.randomSeed), -239);
    seedProp->setDisplayLabel(QStringLiteral("Random Seed"));
    seedProp->setHardRange(0, 2147483647);
    simulationGroup.addProperty(seedProp);

    auto fixedStepProp = makeProp(
        QStringLiteral("particle.simulation.fixedTimeStep"),
        ArtifactCore::PropertyType::Float, emitter.fixedTimeStep, -238);
    fixedStepProp->setDisplayLabel(QStringLiteral("Fixed Time Step"));
    fixedStepProp->setUnit(QStringLiteral("s"));
    fixedStepProp->setHardRange(0.000001, 1.0);
    fixedStepProp->setSoftRange(1.0 / 240.0, 1.0 / 30.0);
    fixedStepProp->setStep(1.0 / 120.0);
    simulationGroup.addProperty(fixedStepProp);

    auto maxSubStepsProp = makeProp(
        QStringLiteral("particle.simulation.maxSubSteps"),
        ArtifactCore::PropertyType::Integer, emitter.maxSubSteps, -237);
    maxSubStepsProp->setDisplayLabel(QStringLiteral("Max Substeps"));
    maxSubStepsProp->setHardRange(1, 256);
    maxSubStepsProp->setSoftRange(1, 32);
    simulationGroup.addProperty(maxSubStepsProp);

    auto selfCollisionProp = makeProp(
        QStringLiteral("particle.simulation.selfCollision"),
        ArtifactCore::PropertyType::Boolean, emitter.enableSelfCollision, -236);
    selfCollisionProp->setDisplayLabel(QStringLiteral("Self Collision"));
    simulationGroup.addProperty(selfCollisionProp);

    auto selfCollisionRadiusProp = makeProp(
        QStringLiteral("particle.simulation.selfCollisionRadius"),
        ArtifactCore::PropertyType::Float, emitter.selfCollisionRadius, -235);
    selfCollisionRadiusProp->setDisplayLabel(
        QStringLiteral("Collision Radius"));
    selfCollisionRadiusProp->setUnit(QStringLiteral("px"));
    selfCollisionRadiusProp->setHardRange(0.001, 1000000.0);
    selfCollisionRadiusProp->setSoftRange(0.1, 100.0);
    simulationGroup.addProperty(selfCollisionRadiusProp);

    auto selfCollisionResponseProp = makeProp(
        QStringLiteral("particle.simulation.selfCollisionResponse"),
        ArtifactCore::PropertyType::Float, emitter.selfCollisionResponse, -234);
    selfCollisionResponseProp->setDisplayLabel(
        QStringLiteral("Collision Response"));
    selfCollisionResponseProp->setHardRange(0.0, 1.0);
    selfCollisionResponseProp->setSoftRange(0.0, 1.0);
    simulationGroup.addProperty(selfCollisionResponseProp);
    groups.push_back(simulationGroup);

    ArtifactCore::PropertyGroup particleLookGroup(QStringLiteral("Particle Life & Appearance"));

    auto lifeMinProp = makeProp(QStringLiteral("particle.particle.lifeMin"), ArtifactCore::PropertyType::Float, emitter.lifeMin, -232);
    lifeMinProp->setDisplayLabel(QStringLiteral("Life Min"));
    lifeMinProp->setUnit(QStringLiteral("s"));
    lifeMinProp->setHardRange(0.001, 1000000.0);
    lifeMinProp->setSoftRange(0.01, 60.0);
    particleLookGroup.addProperty(lifeMinProp);

    auto lifeMaxProp = makeProp(QStringLiteral("particle.particle.lifeMax"), ArtifactCore::PropertyType::Float, emitter.lifeMax, -231);
    lifeMaxProp->setDisplayLabel(QStringLiteral("Life Max"));
    lifeMaxProp->setUnit(QStringLiteral("s"));
    lifeMaxProp->setHardRange(0.001, 1000000.0);
    lifeMaxProp->setSoftRange(0.01, 60.0);
    particleLookGroup.addProperty(lifeMaxProp);

    auto speedMinProp = makeProp(QStringLiteral("particle.particle.speedMin"), ArtifactCore::PropertyType::Float, emitter.speedMin, -230);
    speedMinProp->setDisplayLabel(QStringLiteral("Speed Min"));
    speedMinProp->setUnit(QStringLiteral("px/s"));
    speedMinProp->setHardRange(0.0, 1000000.0);
    speedMinProp->setSoftRange(0.0, 5000.0);
    particleLookGroup.addProperty(speedMinProp);

    auto speedMaxProp = makeProp(QStringLiteral("particle.particle.speedMax"), ArtifactCore::PropertyType::Float, emitter.speedMax, -229);
    speedMaxProp->setDisplayLabel(QStringLiteral("Speed Max"));
    speedMaxProp->setUnit(QStringLiteral("px/s"));
    speedMaxProp->setHardRange(0.0, 1000000.0);
    speedMaxProp->setSoftRange(0.0, 5000.0);
    particleLookGroup.addProperty(speedMaxProp);

    auto velocityRandomXProp = makeProp(QStringLiteral("particle.particle.velocityRandomX"), ArtifactCore::PropertyType::Float, emitter.velocityRandom.x(), -228);
    velocityRandomXProp->setDisplayLabel(QStringLiteral("Velocity Random X"));
    velocityRandomXProp->setUnit(QStringLiteral("px/s"));
    velocityRandomXProp->setHardRange(0.0, 1000000.0);
    velocityRandomXProp->setSoftRange(0.0, 5000.0);
    particleLookGroup.addProperty(velocityRandomXProp);

    auto velocityRandomYProp = makeProp(QStringLiteral("particle.particle.velocityRandomY"), ArtifactCore::PropertyType::Float, emitter.velocityRandom.y(), -227);
    velocityRandomYProp->setDisplayLabel(QStringLiteral("Velocity Random Y"));
    velocityRandomYProp->setUnit(QStringLiteral("px/s"));
    velocityRandomYProp->setHardRange(0.0, 1000000.0);
    velocityRandomYProp->setSoftRange(0.0, 5000.0);
    particleLookGroup.addProperty(velocityRandomYProp);

    auto velocityRandomZProp = makeProp(QStringLiteral("particle.particle.velocityRandomZ"), ArtifactCore::PropertyType::Float, emitter.velocityRandom.z(), -226);
    velocityRandomZProp->setDisplayLabel(QStringLiteral("Velocity Random Z"));
    velocityRandomZProp->setUnit(QStringLiteral("px/s"));
    velocityRandomZProp->setHardRange(0.0, 1000000.0);
    velocityRandomZProp->setSoftRange(0.0, 5000.0);
    particleLookGroup.addProperty(velocityRandomZProp);

    auto scaleMinProp = makeProp(QStringLiteral("particle.particle.scaleMin"), ArtifactCore::PropertyType::Float, emitter.scaleMin, -225);
    scaleMinProp->setDisplayLabel(QStringLiteral("Size Min"));
    scaleMinProp->setUnit(QStringLiteral("px"));
    scaleMinProp->setHardRange(0.0, 1000.0);
    scaleMinProp->setSoftRange(0.1, 512.0);
    particleLookGroup.addProperty(scaleMinProp);

    auto scaleMaxProp = makeProp(QStringLiteral("particle.particle.scaleMax"), ArtifactCore::PropertyType::Float, emitter.scaleMax, -227);
    scaleMaxProp->setDisplayLabel(QStringLiteral("Size Max"));
    scaleMaxProp->setUnit(QStringLiteral("px"));
    scaleMaxProp->setHardRange(0.0, 1000.0);
    scaleMaxProp->setSoftRange(0.1, 512.0);
    particleLookGroup.addProperty(scaleMaxProp);

    auto scaleMidMinProp = makeProp(QStringLiteral("particle.particle.scaleMidMin"), ArtifactCore::PropertyType::Float, emitter.scaleMidMin, -226);
    scaleMidMinProp->setDisplayLabel(QStringLiteral("Size Mid Min"));
    scaleMidMinProp->setUnit(QStringLiteral("px"));
    scaleMidMinProp->setHardRange(0.0, 1000.0);
    scaleMidMinProp->setSoftRange(0.0, 512.0);
    particleLookGroup.addProperty(scaleMidMinProp);

    auto scaleMidMaxProp = makeProp(QStringLiteral("particle.particle.scaleMidMax"), ArtifactCore::PropertyType::Float, emitter.scaleMidMax, -225);
    scaleMidMaxProp->setDisplayLabel(QStringLiteral("Size Mid Max"));
    scaleMidMaxProp->setUnit(QStringLiteral("px"));
    scaleMidMaxProp->setHardRange(0.0, 1000.0);
    scaleMidMaxProp->setSoftRange(0.0, 512.0);
    particleLookGroup.addProperty(scaleMidMaxProp);

    auto scaleMidPosProp = makeProp(QStringLiteral("particle.particle.scaleMidPosition"), ArtifactCore::PropertyType::Float, emitter.scaleMidPosition, -224);
    scaleMidPosProp->setDisplayLabel(QStringLiteral("Size Mid Pos"));
    scaleMidPosProp->setHardRange(0.0, 1.0);
    scaleMidPosProp->setSoftRange(0.0, 1.0);
    scaleMidPosProp->setStep(0.01);
    particleLookGroup.addProperty(scaleMidPosProp);

    auto scaleEndMinProp = makeProp(QStringLiteral("particle.particle.scaleEndMin"), ArtifactCore::PropertyType::Float, emitter.scaleEndMin, -223);
    scaleEndMinProp->setDisplayLabel(QStringLiteral("End Size Min"));
    scaleEndMinProp->setUnit(QStringLiteral("px"));
    scaleEndMinProp->setHardRange(0.0, 1000.0);
    scaleEndMinProp->setSoftRange(0.0, 512.0);
    particleLookGroup.addProperty(scaleEndMinProp);

    auto scaleEndMaxProp = makeProp(QStringLiteral("particle.particle.scaleEndMax"), ArtifactCore::PropertyType::Float, emitter.scaleEndMax, -222);
    scaleEndMaxProp->setDisplayLabel(QStringLiteral("End Size Max"));
    scaleEndMaxProp->setUnit(QStringLiteral("px"));
    scaleEndMaxProp->setHardRange(0.0, 1000.0);
    scaleEndMaxProp->setSoftRange(0.0, 512.0);
    particleLookGroup.addProperty(scaleEndMaxProp);

    auto opacityMinProp = makeProp(QStringLiteral("particle.particle.opacityMin"), ArtifactCore::PropertyType::Float, emitter.opacityMin, -221);
    opacityMinProp->setDisplayLabel(QStringLiteral("Opacity Min"));
    opacityMinProp->setHardRange(0.0, 1.0);
    opacityMinProp->setSoftRange(0.0, 1.0);
    opacityMinProp->setStep(0.01);
    particleLookGroup.addProperty(opacityMinProp);

    auto opacityMaxProp = makeProp(QStringLiteral("particle.particle.opacityMax"), ArtifactCore::PropertyType::Float, emitter.opacityMax, -220);
    opacityMaxProp->setDisplayLabel(QStringLiteral("Opacity Max"));
    opacityMaxProp->setHardRange(0.0, 1.0);
    opacityMaxProp->setSoftRange(0.0, 1.0);
    opacityMaxProp->setStep(0.01);
    particleLookGroup.addProperty(opacityMaxProp);

    auto opacityMidMinProp = makeProp(QStringLiteral("particle.particle.opacityMidMin"), ArtifactCore::PropertyType::Float, emitter.opacityMidMin, -219);
    opacityMidMinProp->setDisplayLabel(QStringLiteral("Opacity Mid Min"));
    opacityMidMinProp->setHardRange(0.0, 1.0);
    opacityMidMinProp->setSoftRange(0.0, 1.0);
    opacityMidMinProp->setStep(0.01);
    particleLookGroup.addProperty(opacityMidMinProp);

    auto opacityMidMaxProp = makeProp(QStringLiteral("particle.particle.opacityMidMax"), ArtifactCore::PropertyType::Float, emitter.opacityMidMax, -218);
    opacityMidMaxProp->setDisplayLabel(QStringLiteral("Opacity Mid Max"));
    opacityMidMaxProp->setHardRange(0.0, 1.0);
    opacityMidMaxProp->setSoftRange(0.0, 1.0);
    opacityMidMaxProp->setStep(0.01);
    particleLookGroup.addProperty(opacityMidMaxProp);

    auto opacityMidPosProp = makeProp(QStringLiteral("particle.particle.opacityMidPosition"), ArtifactCore::PropertyType::Float, emitter.opacityMidPosition, -217);
    opacityMidPosProp->setDisplayLabel(QStringLiteral("Opacity Mid Pos"));
    opacityMidPosProp->setHardRange(0.0, 1.0);
    opacityMidPosProp->setSoftRange(0.0, 1.0);
    opacityMidPosProp->setStep(0.01);
    particleLookGroup.addProperty(opacityMidPosProp);

    auto opacityEndMinProp = makeProp(QStringLiteral("particle.particle.opacityEndMin"), ArtifactCore::PropertyType::Float, emitter.opacityEndMin, -216);
    opacityEndMinProp->setDisplayLabel(QStringLiteral("Opacity End Min"));
    opacityEndMinProp->setHardRange(0.0, 1.0);
    opacityEndMinProp->setSoftRange(0.0, 1.0);
    opacityEndMinProp->setStep(0.01);
    particleLookGroup.addProperty(opacityEndMinProp);

    auto opacityEndMaxProp = makeProp(QStringLiteral("particle.particle.opacityEndMax"), ArtifactCore::PropertyType::Float, emitter.opacityEndMax, -215);
    opacityEndMaxProp->setDisplayLabel(QStringLiteral("Opacity End Max"));
    opacityEndMaxProp->setHardRange(0.0, 1.0);
    opacityEndMaxProp->setSoftRange(0.0, 1.0);
    opacityEndMaxProp->setStep(0.01);
    particleLookGroup.addProperty(opacityEndMaxProp);

    auto colorStartProp = makeProp(QStringLiteral("particle.particle.colorStart"), ArtifactCore::PropertyType::Color, emitter.colorStart, -214);
    colorStartProp->setDisplayLabel(QStringLiteral("Color Start"));
    particleLookGroup.addProperty(colorStartProp);

    auto colorMidProp = makeProp(QStringLiteral("particle.particle.colorMid"), ArtifactCore::PropertyType::Color, emitter.colorMid, -213);
    colorMidProp->setDisplayLabel(QStringLiteral("Color Mid"));
    particleLookGroup.addProperty(colorMidProp);

    auto colorMidPosProp = makeProp(QStringLiteral("particle.particle.colorMidPosition"), ArtifactCore::PropertyType::Float, emitter.colorMidPosition, -212);
    colorMidPosProp->setDisplayLabel(QStringLiteral("Color Mid Pos"));
    colorMidPosProp->setHardRange(0.0, 1.0);
    colorMidPosProp->setSoftRange(0.0, 1.0);
    colorMidPosProp->setStep(0.01);
    particleLookGroup.addProperty(colorMidPosProp);

    auto lifeCurveProp = makeProp(QStringLiteral("particle.particle.lifeCurve"),
                                  ArtifactCore::PropertyType::Integer,
                                  static_cast<int>(emitter.lifeCurve), -211);
    lifeCurveProp->setDisplayLabel(QStringLiteral("Life Curve"));
    lifeCurveProp->setHardRange(0, 7);
    lifeCurveProp->setTooltip(QStringLiteral(
        "0=Linear, 1=Ease In, 2=Ease Out, 3=Smooth, 4=Pulse, 5=Smoother, 6=Early, 7=Late"));
    particleLookGroup.addProperty(lifeCurveProp);
    const auto addChannelLifeCurve = [&](const QString& path, const QString& label,
                                         int mode, int order) {
        auto property = makeProp(path, ArtifactCore::PropertyType::Integer, mode, order);
        property->setDisplayLabel(label);
        property->setHardRange(0, 8);
        property->setTooltip(QStringLiteral(
            "0=Use Life Curve, 1=Linear, 2=Ease In, 3=Ease Out, 4=Smooth, 5=Pulse, 6=Smoother, 7=Early, 8=Late"));
        particleLookGroup.addProperty(property);
    };
    addChannelLifeCurve(QStringLiteral("particle.particle.scaleLifeCurve"),
                        QStringLiteral("Size Curve"), emitter.scaleLifeCurve, -210);
    addChannelLifeCurve(QStringLiteral("particle.particle.colorLifeCurve"),
                        QStringLiteral("Color Curve"), emitter.colorLifeCurve, -209);
    addChannelLifeCurve(QStringLiteral("particle.particle.opacityLifeCurve"),
                        QStringLiteral("Opacity Curve"), emitter.opacityLifeCurve, -208);
    if (!is3D()) {
        const auto addKeys = [&](const QString& path, const QString& label,
                                 const ParticleLifeKeys& keys, const QString& meaning, int order) {
            auto prop = makeProp(path, ArtifactCore::PropertyType::String,
                                 formatLifeKeys(keys), order);
            prop->setDisplayLabel(label);
            prop->setTooltip(meaning + QStringLiteral(
                " Up to 16 time:value pairs in [0,1], increasing times. Example: "
                "0:0, 0.2:1, 0.8:0.5, 1:0. Clear to use the existing curve."));
            particleLookGroup.addProperty(prop);
        };
        addKeys(QStringLiteral("particle.particle.sizeKeys"), QStringLiteral("Size Keys"),
                emitter.sizeKeys, QStringLiteral("Multiplier of birth size."), -207);
        addKeys(QStringLiteral("particle.particle.opacityKeys"), QStringLiteral("Opacity Keys"),
                emitter.opacityKeys, QStringLiteral("Multiplier of birth opacity."), -206);
        addKeys(QStringLiteral("particle.particle.colorKeys"), QStringLiteral("Color Keys"),
                emitter.colorKeys, QStringLiteral("Position along the start, middle and end colors."), -205);
    }
    auto resetLifeCurveProp = makeProp(
        QStringLiteral("particle.particle.resetLifeCurve"),
        ArtifactCore::PropertyType::Boolean, false, -210);
    resetLifeCurveProp->setDisplayLabel(QStringLiteral("Reset Life Curve"));
    resetLifeCurveProp->setTooltip(QStringLiteral(
        "Clear custom keys and reset size, opacity, color and curve settings."));
    particleLookGroup.addProperty(resetLifeCurveProp);

    auto colorEndProp = makeProp(QStringLiteral("particle.particle.colorEnd"), ArtifactCore::PropertyType::Color, emitter.colorEnd, -211);
    colorEndProp->setDisplayLabel(QStringLiteral("Color End"));
    particleLookGroup.addProperty(colorEndProp);

    groups.push_back(particleLookGroup);

    ArtifactCore::PropertyGroup physicsGroup(QStringLiteral("Physics"));
    auto dragProp = makeProp(QStringLiteral("particle.physics.drag"), ArtifactCore::PropertyType::Float, emitter.drag, -212);
    dragProp->setDisplayLabel(QStringLiteral("Air"));
    dragProp->setHardRange(0.0, 1000000.0);
    dragProp->setSoftRange(0.0, 10.0);
    dragProp->setStep(0.01);
    physicsGroup.addProperty(dragProp);

    auto gravityXProp = makeProp(QStringLiteral("particle.physics.gravityX"), ArtifactCore::PropertyType::Float, emitter.gravity.x(), -211);
    gravityXProp->setDisplayLabel(QStringLiteral("Gravity X"));
    gravityXProp->setUnit(QStringLiteral("px/s2"));
    gravityXProp->setHardRange(-1000000.0, 1000000.0);
    gravityXProp->setSoftRange(-5000.0, 5000.0);
    physicsGroup.addProperty(gravityXProp);

    auto gravityYProp = makeProp(QStringLiteral("particle.physics.gravityY"), ArtifactCore::PropertyType::Float, emitter.gravity.y(), -210);
    gravityYProp->setDisplayLabel(QStringLiteral("Gravity Y"));
    gravityYProp->setUnit(QStringLiteral("px/s2"));
    gravityYProp->setHardRange(-1000000.0, 1000000.0);
    gravityYProp->setSoftRange(-5000.0, 5000.0);
    physicsGroup.addProperty(gravityYProp);

    auto gravityZProp = makeProp(QStringLiteral("particle.physics.gravityZ"), ArtifactCore::PropertyType::Float, emitter.gravity.z(), -209);
    gravityZProp->setDisplayLabel(QStringLiteral("Gravity Z"));
    gravityZProp->setUnit(QStringLiteral("px/s2"));
    gravityZProp->setHardRange(-1000000.0, 1000000.0);
    gravityZProp->setSoftRange(-5000.0, 5000.0);
    physicsGroup.addProperty(gravityZProp);

    auto windDirectionXProp = makeProp(QStringLiteral("particle.physics.windDirectionX"), ArtifactCore::PropertyType::Float, emitter.windDirection.x(), -208);
    windDirectionXProp->setDisplayLabel(QStringLiteral("Wind Dir X"));
    windDirectionXProp->setHardRange(-1000000.0, 1000000.0);
    windDirectionXProp->setSoftRange(-1.0, 1.0);
    windDirectionXProp->setStep(0.01);
    physicsGroup.addProperty(windDirectionXProp);

    auto windDirectionYProp = makeProp(QStringLiteral("particle.physics.windDirectionY"), ArtifactCore::PropertyType::Float, emitter.windDirection.y(), -207);
    windDirectionYProp->setDisplayLabel(QStringLiteral("Wind Dir Y"));
    windDirectionYProp->setHardRange(-1000000.0, 1000000.0);
    windDirectionYProp->setSoftRange(-1.0, 1.0);
    windDirectionYProp->setStep(0.01);
    physicsGroup.addProperty(windDirectionYProp);

    auto windDirectionZProp = makeProp(QStringLiteral("particle.physics.windDirectionZ"), ArtifactCore::PropertyType::Float, emitter.windDirection.z(), -206);
    windDirectionZProp->setDisplayLabel(QStringLiteral("Wind Dir Z"));
    windDirectionZProp->setHardRange(-1000000.0, 1000000.0);
    windDirectionZProp->setSoftRange(-1.0, 1.0);
    windDirectionZProp->setStep(0.01);
    physicsGroup.addProperty(windDirectionZProp);

    auto windStrengthProp = makeProp(QStringLiteral("particle.physics.windStrength"), ArtifactCore::PropertyType::Float, emitter.windStrength, -205);
    windStrengthProp->setDisplayLabel(QStringLiteral("Wind Strength"));
    windStrengthProp->setUnit(QStringLiteral("px/s2"));
    windStrengthProp->setHardRange(0.0, 1000000.0);
    windStrengthProp->setSoftRange(0.0, 5000.0);
    physicsGroup.addProperty(windStrengthProp);

    auto turbulenceFrequencyProp = makeProp(QStringLiteral("particle.physics.turbulenceFrequency"), ArtifactCore::PropertyType::Float, emitter.turbulenceFrequency, -204);
    turbulenceFrequencyProp->setDisplayLabel(QStringLiteral("Turbulence Freq"));
    turbulenceFrequencyProp->setHardRange(0.0, 1000.0);
    turbulenceFrequencyProp->setSoftRange(0.0, 1.0);
    turbulenceFrequencyProp->setStep(0.001);
    physicsGroup.addProperty(turbulenceFrequencyProp);

    if (!is3D()) {
        auto curlStrength = makeProp(QStringLiteral("particle.physics.curlStrength"),
            ArtifactCore::PropertyType::Float, emitter.curlStrength, -199);
        curlStrength->setDisplayLabel(QStringLiteral("Curl Strength"));
        curlStrength->setUnit(QStringLiteral("px/s2"));
        curlStrength->setHardRange(0.0, 1000000.0);
        curlStrength->setSoftRange(0.0, 500.0);
        curlStrength->setStep(0.1);
        physicsGroup.addProperty(curlStrength);
        auto curlScale = makeProp(QStringLiteral("particle.physics.curlScale"),
            ArtifactCore::PropertyType::Float, emitter.curlScale, -198);
        curlScale->setDisplayLabel(QStringLiteral("Curl Scale"));
        curlScale->setUnit(QStringLiteral("px"));
        curlScale->setHardRange(1.0, 1000000.0);
        curlScale->setSoftRange(1.0, 1000.0);
        curlScale->setStep(0.1);
        physicsGroup.addProperty(curlScale);
        auto curlSpeed = makeProp(QStringLiteral("particle.physics.curlSpeed"),
            ArtifactCore::PropertyType::Float, emitter.curlSpeed, -197);
        curlSpeed->setDisplayLabel(QStringLiteral("Curl Speed"));
        curlSpeed->setUnit(QStringLiteral("rad/s"));
        curlSpeed->setHardRange(-100.0, 100.0);
        curlSpeed->setSoftRange(-10.0, 10.0);
        curlSpeed->setStep(0.1);
        physicsGroup.addProperty(curlSpeed);
    }
    auto turbulenceAmplitudeProp = makeProp(QStringLiteral("particle.physics.turbulenceAmplitude"), ArtifactCore::PropertyType::Float, emitter.turbulenceAmplitude, -203);
    turbulenceAmplitudeProp->setDisplayLabel(QStringLiteral("Turbulence Amp"));
    turbulenceAmplitudeProp->setUnit(QStringLiteral("px/s2"));
    turbulenceAmplitudeProp->setHardRange(0.0, 1000000.0);
    turbulenceAmplitudeProp->setSoftRange(0.0, 5000.0);
    turbulenceAmplitudeProp->setStep(0.1);
    physicsGroup.addProperty(turbulenceAmplitudeProp);

    auto turbulenceEvolutionProp = makeProp(QStringLiteral("particle.physics.turbulenceEvolution"), ArtifactCore::PropertyType::Float, emitter.turbulenceEvolution, -202);
    turbulenceEvolutionProp->setDisplayLabel(QStringLiteral("Turbulence Evol"));
    turbulenceEvolutionProp->setHardRange(-1000000.0, 1000000.0);
    turbulenceEvolutionProp->setSoftRange(-1000.0, 1000.0);
    turbulenceEvolutionProp->setStep(0.1);
    physicsGroup.addProperty(turbulenceEvolutionProp);
    groups.push_back(physicsGroup);

    ArtifactCore::PropertyGroup auxGroup(QStringLiteral("Aux"));
    auto auxEnabledProp = makeProp(QStringLiteral("particle.aux.enabled"), ArtifactCore::PropertyType::Boolean, emitter.auxEnabled, -211);
    auxEnabledProp->setDisplayLabel(QStringLiteral("Enable Aux"));
    auxGroup.addProperty(auxEnabledProp);

    auto auxTriggerProp = makeProp(QStringLiteral("particle.aux.trigger"), ArtifactCore::PropertyType::Integer, static_cast<int>(emitter.auxTrigger), -210);
    auxTriggerProp->setDisplayLabel(QStringLiteral("Trigger"));
    auxTriggerProp->setHardRange(0, 2);
    auxTriggerProp->setTooltip(QStringLiteral("0=Trails, 1=Birth, 2=Death"));
    auxGroup.addProperty(auxTriggerProp);

    auto auxCountProp = makeProp(QStringLiteral("particle.aux.count"), ArtifactCore::PropertyType::Integer, emitter.auxCount, -209);
    auxCountProp->setDisplayLabel(QStringLiteral("Count"));
    auxCountProp->setHardRange(0, 1000000);
    auxCountProp->setSoftRange(0, 32);
    auxGroup.addProperty(auxCountProp);

    auto auxIntervalProp = makeProp(QStringLiteral("particle.aux.interval"), ArtifactCore::PropertyType::Float, emitter.auxInterval, -208);
    auxIntervalProp->setDisplayLabel(QStringLiteral("Interval"));
    auxIntervalProp->setUnit(QStringLiteral("s"));
    auxIntervalProp->setHardRange(0.0, 1000000.0);
    auxIntervalProp->setSoftRange(0.01, 2.0);
    auxIntervalProp->setStep(0.01);
    auxGroup.addProperty(auxIntervalProp);

    auto auxLifeScaleProp = makeProp(QStringLiteral("particle.aux.lifeScale"), ArtifactCore::PropertyType::Float, emitter.auxLifeScale, -207);
    auxLifeScaleProp->setDisplayLabel(QStringLiteral("Life Scale"));
    auxLifeScaleProp->setHardRange(0.0, 1000000.0);
    auxLifeScaleProp->setSoftRange(0.05, 4.0);
    auxLifeScaleProp->setStep(0.01);
    auxGroup.addProperty(auxLifeScaleProp);

    auto auxSizeScaleProp = makeProp(QStringLiteral("particle.aux.sizeScale"), ArtifactCore::PropertyType::Float, emitter.auxSizeScale, -206);
    auxSizeScaleProp->setDisplayLabel(QStringLiteral("Size Scale"));
    auxSizeScaleProp->setHardRange(0.0, 1000000.0);
    auxSizeScaleProp->setSoftRange(0.05, 4.0);
    auxSizeScaleProp->setStep(0.01);
    auxGroup.addProperty(auxSizeScaleProp);

    auto auxOpacityScaleProp = makeProp(QStringLiteral("particle.aux.opacityScale"), ArtifactCore::PropertyType::Float, emitter.auxOpacityScale, -205);
    auxOpacityScaleProp->setDisplayLabel(QStringLiteral("Opacity Scale"));
    auxOpacityScaleProp->setHardRange(0.0, 1.0);
    auxOpacityScaleProp->setSoftRange(0.0, 1.0);
    auxOpacityScaleProp->setStep(0.01);
    auxGroup.addProperty(auxOpacityScaleProp);

    auto auxVelocityScaleProp = makeProp(QStringLiteral("particle.aux.velocityScale"), ArtifactCore::PropertyType::Float, emitter.auxVelocityScale, -204);
    auxVelocityScaleProp->setDisplayLabel(QStringLiteral("Velocity Scale"));
    auxVelocityScaleProp->setHardRange(0.0, 1000000.0);
    auxVelocityScaleProp->setSoftRange(0.0, 4.0);
    auxVelocityScaleProp->setStep(0.01);
    auxGroup.addProperty(auxVelocityScaleProp);
    groups.push_back(auxGroup);
    return groups;
}

bool ArtifactParticleLayer::setLayerPropertyValue(const QString& propertyPath, const QVariant& value)
{
    if (propertyPath == QStringLiteral("layer.is3D")) {
        return false;
    }
    auto applyPrimaryEmitterValue = [this](const std::function<void(EmitterParams&)>& mutator) {
        if (!impl_->applyPrimaryEmitterParams(mutator)) {
            return false;
        }
        clearFrameCache();
        Q_EMIT particleSystemChanged();
        Q_EMIT changed();
        return true;
    };
    const auto safeParticleFloat = [](const QVariant& input,
                                     const float fallback = 0.0f,
                                     const float minimum = -1000000.0f,
                                     const float maximum = 1000000.0f) {
        const float raw = static_cast<float>(input.toDouble());
        return std::isfinite(raw) ? std::clamp(raw, minimum, maximum) : fallback;
    };

    if (propertyPath.startsWith(QStringLiteral("particle.shapeTarget.")) && is3D()) {
        return false;
    }
    if (propertyPath == QStringLiteral("particle.shapeTarget.enabled")) {
        impl_->shapeTargetEnabled = value.toBool();
        if (impl_->shapeTargetEnabled) {
            impl_->unsupportedShapeTargetLayerId = ArtifactCore::LayerID();
        }
        impl_->invalidateSimulationForShapeTargetChange();
        impl_->shapeTargetCacheValid = false;
        impl_->clearEmitterShapeTargets();
        clearFrameCache();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.shapeTarget.layerId")) {
        impl_->shapeTargetLayerId = ArtifactCore::LayerID(
            value.toString().trimmed().left(1024));
        impl_->unsupportedShapeTargetLayerId = ArtifactCore::LayerID();
        impl_->invalidateSimulationForShapeTargetChange();
        impl_->shapeTargetCacheValid = false;
        impl_->clearEmitterShapeTargets();
        clearFrameCache();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.shapeTarget.strength")) {
        impl_->shapeTargetStrength = safeParticleFloat(
            value, impl_->shapeTargetStrength, 0.0f, 100000.0f);
        impl_->invalidateSimulationForShapeTargetChange();
        impl_->shapeTargetCacheValid = false;
        impl_->clearEmitterShapeTargets();
        clearFrameCache();
        Q_EMIT changed();
        return true;
    }

    if (propertyPath == QStringLiteral("particle.effectors.selectedIndex")) {
        const int count = effectorCount();
        impl_->selectedEffectorIndex = count == 0
            ? -1 : std::clamp(value.toInt(), -1, count - 1);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.effectors.addType")) {
        auto* emitter = firstEmitterOrCreate(impl_->particleSystem.get());
        if (!emitter) return false;
        std::unique_ptr<ParticleEffector> effector;
        switch (std::clamp(value.toInt(), 0, 7)) {
        case 0: effector = std::make_unique<ForceEffector>(); break;
        case 1: effector = std::make_unique<VortexEffector>(); break;
        case 2: effector = std::make_unique<TurbulenceEffector>(); break;
        case 3: effector = std::make_unique<AttractorEffector>(); break;
        case 4: effector = std::make_unique<RepellerEffector>(); break;
        case 5: effector = std::make_unique<WindEffector>(); break;
        case 6: effector = std::make_unique<FlockingEffector>(); break;
        case 7: effector = std::make_unique<KillZoneEffector>(); break;
        }
        emitter->addEffector(std::move(effector));
        impl_->selectedEffectorIndex = effectorCount() - 1;
        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
        Q_EMIT particleSystemChanged();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.effectors.removeSelected")) {
        if (value.toBool()) removeEffector(impl_->selectedEffectorIndex);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.effectors.moveSelectedTo")) {
        const int target = std::clamp(value.toInt(), 0, std::max(0, effectorCount() - 1));
        if (moveEffector(impl_->selectedEffectorIndex, target)) {
            impl_->selectedEffectorIndex = target;
        }
        return true;
    }
    if (propertyPath == QStringLiteral("particle.effectors.selectedEnabled")) {
        setEffectorEnabled(impl_->selectedEffectorIndex, value.toBool());
        return true;
    }
    if (propertyPath == QStringLiteral("particle.effectors.selectedStrength")) {
        return setEffectorStrength(
            impl_->selectedEffectorIndex,
            safeParticleFloat(value, effectorStrength(impl_->selectedEffectorIndex),
                              0.0f, 1000000.0f));
    }
    if (propertyPath == QStringLiteral("particle.effectors.selectedPositionX")) {
        QVector3D position = effectorPosition(impl_->selectedEffectorIndex);
        position.setX(safeParticleFloat(value, position.x()));
        return setEffectorPosition(impl_->selectedEffectorIndex, position);
    }
    if (propertyPath == QStringLiteral("particle.effectors.selectedPositionY")) {
        QVector3D position = effectorPosition(impl_->selectedEffectorIndex);
        position.setY(safeParticleFloat(value, position.y()));
        return setEffectorPosition(impl_->selectedEffectorIndex, position);
    }
    if (propertyPath == QStringLiteral("particle.effectors.selectedInfluenceRadius")) {
        return setEffectorInfluenceRadius(
            impl_->selectedEffectorIndex,
            safeParticleFloat(value, effectorInfluenceRadius(impl_->selectedEffectorIndex),
                              0.0f, 1000000.0f));
    }

    if (propertyPath == QStringLiteral("particle.quick.preset")) {
        const QStringList presets = particlePresetNames();
        const int index = std::clamp(value.toInt(), 0, static_cast<int>(presets.size()) - 1);
        loadPreset(presets.at(index));
        return true;
    }
    if (propertyPath == QStringLiteral("particle.quick.preWarm")) {
        if (value.toBool()) {
            const auto emitter = impl_->primaryEmitterParams();
            const float duration = emitter.has_value()
                ? std::max(emitter->lifeMax, emitter->lifeMin)
                : 1.0f;
            preWarm(std::clamp(duration, 0.0f, 60.0f));
        }
        Q_EMIT changed();
        return true;
    }

    if (!is3D() && (propertyPath == QStringLiteral("particle.particle.sizeKeys") ||
                    propertyPath == QStringLiteral("particle.particle.opacityKeys") ||
                    propertyPath == QStringLiteral("particle.particle.colorKeys"))) {
        const auto keys = parseLifeKeys(value.toString());
        if (!keys) return false;
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            if (propertyPath == QStringLiteral("particle.particle.sizeKeys"))
                params.sizeKeys = *keys;
            else if (propertyPath == QStringLiteral("particle.particle.opacityKeys"))
                params.opacityKeys = *keys;
            else
                params.colorKeys = *keys;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.resetLifeCurve")) {
        if (!value.toBool()) return true;
        const EmitterParams defaults{};
        return applyPrimaryEmitterValue([&defaults](EmitterParams& params) {
            params.scaleMin = defaults.scaleMin;
            params.scaleMax = defaults.scaleMax;
            params.scaleMidMin = defaults.scaleMidMin;
            params.scaleMidMax = defaults.scaleMidMax;
            params.scaleMidPosition = defaults.scaleMidPosition;
            params.scaleEndMin = defaults.scaleEndMin;
            params.scaleEndMax = defaults.scaleEndMax;
            params.opacityMin = defaults.opacityMin;
            params.opacityMax = defaults.opacityMax;
            params.opacityMidMin = defaults.opacityMidMin;
            params.opacityMidMax = defaults.opacityMidMax;
            params.opacityMidPosition = defaults.opacityMidPosition;
            params.opacityEndMin = defaults.opacityEndMin;
            params.opacityEndMax = defaults.opacityEndMax;
            params.colorStart = defaults.colorStart;
            params.colorMid = defaults.colorMid;
            params.colorMidPosition = defaults.colorMidPosition;
            params.colorEnd = defaults.colorEnd;
            params.sizeKeys = {};
            params.opacityKeys = {};
            params.colorKeys = {};
            params.lifeCurve = defaults.lifeCurve;
            params.scaleLifeCurve = defaults.scaleLifeCurve;
            params.colorLifeCurve = defaults.colorLifeCurve;
            params.opacityLifeCurve = defaults.opacityLifeCurve;
        });
    }

    if (propertyPath == QStringLiteral("particle.playing")) {
        value.toBool() ? play() : pause();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.timeScale")) {
        setTimeScale(static_cast<float>(value.toDouble()));
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.emitterCount")) {
        constexpr int kMaxEmitterCount = 1024;
        const int targetCount = std::clamp(value.toInt(), 0, kMaxEmitterCount);
        const int currentCount = emitterCount();
        if (targetCount == currentCount) {
            return true;
        }

        while (emitterCount() < targetCount) {
            EmitterParams params;
            if (!impl_->savedEmitterParams.empty()) {
                params = impl_->savedEmitterParams.back();
            } else if (auto* firstEmitter = firstEmitterOrCreate(impl_->particleSystem.get())) {
                params = firstEmitter->params();
            }
            addEmitter(params);
        }

        while (emitterCount() > targetCount) {
            removeEmitter(emitterCount() - 1);
        }

        impl_->rebuildSavedEmitterParamsFromSystem();
        clearFrameCache();
        Q_EMIT particleSystemChanged();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.previewWidth")) {
        const int oldWidth = std::max(1, impl_->width);
        impl_->width = std::clamp(value.toInt(), 1, 16384);
        impl_->scaleEmitterPositions(
            static_cast<float>(impl_->width) / static_cast<float>(oldWidth), 1.0f);
        clearFrameCache();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.previewHeight")) {
        const int oldHeight = std::max(1, impl_->height);
        impl_->height = std::clamp(value.toInt(), 1, 16384);
        impl_->scaleEmitterPositions(
            1.0f, static_cast<float>(impl_->height) / static_cast<float>(oldHeight));
        clearFrameCache();
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.blendMode")) {
        auto rs = renderSettings();
        rs.blendMode = static_cast<ParticleBlendMode>(std::clamp(value.toInt(), 0, 4));
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.billboardMode")) {
        auto rs = renderSettings();
        rs.billboardMode = static_cast<ParticleRenderSettings::BillboardMode>(
            std::clamp(value.toInt(), 0, 3));
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.falloffMode")) {
        auto rs = renderSettings();
        rs.falloffMode = static_cast<ParticleRenderSettings::FalloffMode>(
            std::clamp(value.toInt(), 0, 5));
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.colorIntensity")) {
        auto rs = renderSettings();
        rs.colorIntensity = safeParticleFloat(value, 1.0f, 0.0f, 16.0f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.ringInnerRadius")) {
        auto rs = renderSettings();
        rs.ringInnerRadius = safeParticleFloat(value, 0.6f, 0.0f, 0.98f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.animateRingInnerRadius")) {
        auto rs = renderSettings();
        rs.animateRingInnerRadius = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.ringInnerRadiusEnd")) {
        auto rs = renderSettings();
        rs.ringInnerRadiusEnd = safeParticleFloat(value, 0.6f, 0.0f, 0.98f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.fullParticleDensity")) {
        auto rs = renderSettings();
        rs.fullParticleDensity = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.trailEnabled")) {
        auto rs = renderSettings();
        rs.trailEnabled = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (!is3D() && propertyPath == QStringLiteral("particle.render.trailLength")) {
        auto rs = renderSettings();
        rs.trailLength = std::clamp(value.toInt(), 1, 64);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.trailWidth")) {
        auto rs = renderSettings();
        rs.trailWidth = safeParticleFloat(value, 1.0f, 0.1f, 1000000.0f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.trailFade")) {
        auto rs = renderSettings();
        rs.trailFade = safeParticleFloat(value, 0.5f, 0.0f, 1.0f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.sortMode")) {
        auto rs = renderSettings();
        rs.sortMode = static_cast<ParticleRenderSettings::SortMode>(
            std::clamp(value.toInt(), 0, 3));
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.depthTest")) {
        auto rs = renderSettings();
        rs.depthTest = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.depthWrite")) {
        auto rs = renderSettings();
        rs.depthWrite = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.softParticles")) {
        auto rs = renderSettings();
        rs.softParticles = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.softParticleDistance")) {
        auto rs = renderSettings();
        rs.softParticleDistance = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.stretchEnabled")) {
        auto rs = renderSettings();
        rs.stretchEnabled = value.toBool();
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.render.stretchFactor")) {
        auto rs = renderSettings();
        rs.stretchFactor = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        setRenderSettings(rs);
        Q_EMIT changed();
        return true;
    }
    if (propertyPath == QStringLiteral("particle.emitter.shape")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            // Mesh(6) / Surface(7) have no emission-position implementation.
            params.shape = static_cast<EmitterShape>(std::clamp(value.toInt(), 0, 5));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.mode")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.mode = static_cast<EmissionMode>(std::clamp(value.toInt(), 0, 2));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.positionX")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.position.setX(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.positionY")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.position.setY(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.rotationX")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.rotation.setX(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.rotationY")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.rotation.setY(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.rotationZ")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.rotation.setZ(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.rotationSpeedMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.rotationSpeedMin = safeParticleFloat(value, params.rotationSpeedMin);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.rotationSpeedMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.rotationSpeedMax = safeParticleFloat(value, params.rotationSpeedMax);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.directionX")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.direction.setX(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.directionY")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.direction.setY(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.directionZ")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.direction.setZ(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.radius")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.radius = safeParticleFloat(value, params.radius, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.width")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.width = safeParticleFloat(value, params.width, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.height")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.height = safeParticleFloat(value, params.height, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.depth")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.depth = safeParticleFloat(value, params.depth, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.lineLength")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.lineLength = safeParticleFloat(value, params.lineLength, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.rate")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.rate = safeParticleFloat(value, 10.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.burstCount")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.burstCount = std::clamp(value.toInt(), 0, 10000000);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.burstInterval")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.burstInterval = safeParticleFloat(value, 1.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.texturePath")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.texturePath = value.toString().trimmed().left(32768);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.textureRows")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.textureRows = std::clamp(value.toInt(), 1, 1024);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.textureCols")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.textureCols = std::clamp(value.toInt(), 1, 1024);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.randomFrame")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.randomFrame = value.toBool();
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.startFrame")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.startFrame = std::clamp(value.toInt(), 0, 1000000000);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.frameCount")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.frameCount = std::clamp(value.toInt(), 1, 1000000);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.frameRate")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.frameRate = safeParticleFloat(value, 30.0f, 0.001f, 1000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.mass")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.mass = safeParticleFloat(value, 1.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.inheritVelocity")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.inheritVelocity = value.toBool();
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.worldSpace")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.worldSpace = value.toBool();
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.preWarm")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.preWarm = value.toBool();
        });
    }
    if (propertyPath ==
        QStringLiteral("particle.simulation.deterministic")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.deterministic = value.toBool();
        });
    }
    if (propertyPath == QStringLiteral("particle.simulation.randomSeed")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            const auto raw = value.toLongLong();
            params.randomSeed = static_cast<std::uint32_t>(
                std::clamp<qlonglong>(raw, 0, 2147483647));
        });
    }
    if (propertyPath ==
        QStringLiteral("particle.simulation.fixedTimeStep")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.fixedTimeStep = safeParticleFloat(
                value, 1.0f / 120.0f, 0.000001f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.simulation.maxSubSteps")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.maxSubSteps = std::clamp(value.toInt(), 1, 256);
        });
    }
    if (propertyPath == QStringLiteral("particle.simulation.selfCollision")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.enableSelfCollision = value.toBool();
        });
    }
    if (propertyPath ==
        QStringLiteral("particle.simulation.selfCollisionRadius")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.selfCollisionRadius = safeParticleFloat(
                value, 4.0f, 0.001f, 1000000.0f);
        });
    }
    if (propertyPath ==
        QStringLiteral("particle.simulation.selfCollisionResponse")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.selfCollisionResponse = safeParticleFloat(
                value, 0.35f, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.lifeMin") ||
        propertyPath == QStringLiteral("particle.particle.lifeMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.lifeMin = safeParticleFloat(value, 1.0f, 0.001f, 1000000.0f);
            if (params.lifeMax < params.lifeMin) params.lifeMax = params.lifeMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.lifeMax") ||
        propertyPath == QStringLiteral("particle.particle.lifeMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.lifeMax = safeParticleFloat(value, params.lifeMin, 0.001f, 1000000.0f);
            if (params.lifeMax < params.lifeMin) params.lifeMax = params.lifeMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.speedMin") ||
        propertyPath == QStringLiteral("particle.particle.speedMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.speedMin = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
            if (params.speedMax < params.speedMin) params.speedMax = params.speedMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.speedMax") ||
        propertyPath == QStringLiteral("particle.particle.speedMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.speedMax = safeParticleFloat(value, params.speedMin, 0.0f, 1000000.0f);
            if (params.speedMax < params.speedMin) params.speedMax = params.speedMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.velocityRandomX")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.velocityRandom.setX(safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f));
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.velocityRandomY")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.velocityRandom.setY(safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f));
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.velocityRandomZ")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.velocityRandom.setZ(safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f));
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.directionSpread")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.directionSpread = safeParticleFloat(value, 0.0f, 0.0f, 360.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.scaleMin") ||
        propertyPath == QStringLiteral("particle.particle.scaleMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleMin = safeParticleFloat(value, 1.0f, 0.0f, 1000.0f);
            if (params.scaleMax < params.scaleMin) params.scaleMax = params.scaleMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.scaleMax") ||
        propertyPath == QStringLiteral("particle.particle.scaleMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleMax = safeParticleFloat(value, params.scaleMin, 0.0f, 1000.0f);
            if (params.scaleMax < params.scaleMin) params.scaleMax = params.scaleMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.scaleMidMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleMidMin = safeParticleFloat(value, 1.0f, 0.0f, 1000.0f);
            if (params.scaleMidMax < params.scaleMidMin) params.scaleMidMax = params.scaleMidMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.scaleMidMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleMidMax = safeParticleFloat(value, params.scaleMidMin, 0.0f, 1000.0f);
            if (params.scaleMidMax < params.scaleMidMin) params.scaleMidMax = params.scaleMidMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.scaleMidPosition")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleMidPosition = safeParticleFloat(value, 0.5f, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.scaleEndMin") ||
        propertyPath == QStringLiteral("particle.particle.scaleEndMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleEndMin = safeParticleFloat(value, 1.0f, 0.0f, 1000.0f);
            if (params.scaleEndMax < params.scaleEndMin) params.scaleEndMax = params.scaleEndMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.scaleEndMax") ||
        propertyPath == QStringLiteral("particle.particle.scaleEndMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.scaleEndMax = safeParticleFloat(value, params.scaleEndMin, 0.0f, 1000.0f);
            if (params.scaleEndMax < params.scaleEndMin) params.scaleEndMax = params.scaleEndMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.opacityMin") ||
        propertyPath == QStringLiteral("particle.particle.opacityMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityMin = safeParticleFloat(value, 1.0f, 0.0f, 1.0f);
            if (params.opacityMax < params.opacityMin) params.opacityMax = params.opacityMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.opacityMax") ||
        propertyPath == QStringLiteral("particle.particle.opacityMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityMax = safeParticleFloat(value, params.opacityMin, 0.0f, 1.0f);
            if (params.opacityMax < params.opacityMin) params.opacityMax = params.opacityMin;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.opacityMidMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityMidMin = safeParticleFloat(value, params.opacityMidMin, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.opacityMidMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityMidMax = safeParticleFloat(value, params.opacityMidMax, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.opacityMidPosition")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityMidPosition = safeParticleFloat(value, params.opacityMidPosition, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.opacityEndMin")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityEndMin = safeParticleFloat(value, params.opacityEndMin, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.opacityEndMax")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.opacityEndMax = safeParticleFloat(value, params.opacityEndMax, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.drag") ||
        propertyPath == QStringLiteral("particle.physics.drag")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.drag = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.gravityX")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.gravity.setX(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.gravityY")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.gravity.setY(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.gravityZ")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.gravity.setZ(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.windDirectionX")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.windDirection.setX(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.windDirectionY")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.windDirection.setY(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.windDirectionZ")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.windDirection.setZ(safeParticleFloat(value));
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.windStrength")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.windStrength = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.turbulenceFrequency")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.turbulenceFrequency = safeParticleFloat(value, 0.0f, 0.0f, 1000.0f);
        });
    }
    if (!is3D() && propertyPath == QStringLiteral("particle.physics.curlStrength")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.curlStrength = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        });
    }
    if (!is3D() && propertyPath == QStringLiteral("particle.physics.curlScale")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.curlScale = safeParticleFloat(value, 128.0f, 1.0f, 1000000.0f);
        });
    }
    if (!is3D() && propertyPath == QStringLiteral("particle.physics.curlSpeed")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.curlSpeed = safeParticleFloat(value, 1.0f, -100.0f, 100.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.turbulenceAmplitude")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.turbulenceAmplitude = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.physics.turbulenceEvolution")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.turbulenceEvolution = safeParticleFloat(value, 0.0f, -1000000.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.maxParticles")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.maxParticles = std::clamp(value.toInt(), 1, 10000000);
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.enabled")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxEnabled = value.toBool();
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.trigger")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxTrigger = static_cast<AuxTriggerMode>(std::clamp(value.toInt(), 0, 2));
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.count")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxCount = std::clamp(value.toInt(), 0, 1000000);
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.interval")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxInterval = safeParticleFloat(value, 0.0f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.lifeScale")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxLifeScale = safeParticleFloat(value, 0.3f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.sizeScale")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxSizeScale = safeParticleFloat(value, 0.65f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.opacityScale")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxOpacityScale = safeParticleFloat(value, 0.85f, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.aux.velocityScale")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.auxVelocityScale = safeParticleFloat(value, 0.35f, 0.0f, 1000000.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.colorStart") ||
        propertyPath == QStringLiteral("particle.particle.colorStart")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            const QColor color = value.value<QColor>();
            if (color.isValid()) params.colorStart = color;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.colorMid")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            const QColor color = value.value<QColor>();
            if (color.isValid()) params.colorMid = color;
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.colorMidPosition")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.colorMidPosition = safeParticleFloat(value, 0.5f, 0.0f, 1.0f);
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.lifeCurve")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            params.lifeCurve = static_cast<ParticleLifeCurve>(
                std::clamp(value.toInt(), 0, 7));
        });
    }
    if (propertyPath == QStringLiteral("particle.particle.scaleLifeCurve") ||
        propertyPath == QStringLiteral("particle.particle.colorLifeCurve") ||
        propertyPath == QStringLiteral("particle.particle.opacityLifeCurve")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            const int mode = std::clamp(value.toInt(), 0, 8);
            if (propertyPath == QStringLiteral("particle.particle.scaleLifeCurve"))
                params.scaleLifeCurve = mode;
            else if (propertyPath == QStringLiteral("particle.particle.colorLifeCurve"))
                params.colorLifeCurve = mode;
            else
                params.opacityLifeCurve = mode;
        });
    }
    if (propertyPath == QStringLiteral("particle.emitter.colorEnd") ||
        propertyPath == QStringLiteral("particle.particle.colorEnd")) {
        return applyPrimaryEmitterValue([&](EmitterParams& params) {
            const QColor color = value.value<QColor>();
            if (color.isValid()) params.colorEnd = color;
        });
    }
    return ArtifactAbstractLayer::setLayerPropertyValue(propertyPath, value);
}

// ==================== Factory Functions ====================

SharedPtr<ArtifactParticleLayer> createParticleLayer()
{
    return ArtifactCore::makeShared<ArtifactParticleLayer>();
}

ArtifactCore::ParticleRenderData applyParticleRenderLOD(
    ArtifactCore::ParticleRenderData source,
    float screenScale)
{
    if (source.particles.size() < 256 || !std::isfinite(screenScale)) {
        return source;
    }
    const float safeScreenScale = std::clamp(screenScale, 0.0f, 1000000.0f);
    if (safeScreenScale >= 0.75f) return source;
    const float keepRatio = std::clamp(safeScreenScale / 0.75f, 0.125f, 1.0f);
    const std::size_t targetCount = std::max<std::size_t>(
        64, static_cast<std::size_t>(std::ceil(source.particles.size() * keepRatio)));
    if (targetCount >= source.particles.size()) return source;
    ArtifactCore::ParticleRenderData reduced;
    reduced.frameNumber = source.frameNumber;
    reduced.options = source.options;
    reduced.textureId = source.textureId;
    const std::size_t stride = std::max<std::size_t>(1,
        static_cast<std::size_t>(std::ceil(static_cast<float>(source.particles.size()) /
                                           static_cast<float>(targetCount))));
    const std::size_t selectedCount = std::min(
        targetCount,
        source.particles.size() / stride +
            (source.particles.size() % stride != 0 ? 1u : 0u));
    reduced.particles.resize(selectedCount);
    const std::size_t copyWorkItems =
        selectedCount * sizeof(ArtifactCore::ParticleVertex);
    ArtifactCore::Parallel::ForSize(
        0, selectedCount, copyWorkItems, [&](size_t outputIndex) {
            const size_t sourceIndex = outputIndex * stride;
            reduced.particles[outputIndex] = source.particles[sourceIndex];
        });
    return reduced;
}

SharedPtr<ArtifactParticleLayer> createParticleLayer(const QString& preset)
{
    auto layer = ArtifactCore::makeShared<ArtifactParticleLayer>();
    layer->loadPreset(preset);
    return layer;
}

SharedPtr<ArtifactParticle3DLayer> createParticle3DLayer()
{
    return ArtifactCore::makeShared<ArtifactParticle3DLayer>();
}

SharedPtr<ArtifactParticle3DLayer> createParticle3DLayer(const QString& preset)
{
    auto layer = ArtifactCore::makeShared<ArtifactParticle3DLayer>();
    layer->loadPreset(preset);
    return layer;
}

ArtifactParticleDebugLayer::ArtifactParticleDebugLayer() = default;
ArtifactParticleDebugLayer::~ArtifactParticleDebugLayer() = default;

void ArtifactParticleDebugLayer::draw(ArtifactIRenderer* renderer)
{
    if (!renderer || !particleSystem()) {
        return;
    }

    const int64_t frameNumber = currentFrame();
    const bool rendererReady = renderer->isInitialized();
    float fps = 30.0f;
    if (auto comp = static_cast<ArtifactAbstractComposition*>(composition())) {
        fps = safeParticleFps(comp->frameRate().framerate());
    }
    particleSystem()->goToFrame(std::max<int64_t>(1, frameNumber), fps);

    if (rendererReady) {
        const auto sourceData = particleSystem()->captureRenderData();
        auto coreData = toCoreParticleRenderData(sourceData);
        coreData.options = coreRenderOptionsFromSettings(
            particleSystem()->renderSettings());
        const QTransform globalTransform = getGlobalTransform();
        const float screenScale = std::max(std::hypot(globalTransform.m11(), globalTransform.m21()),
                                           std::hypot(globalTransform.m12(), globalTransform.m22()));
        auto lodData = applyParticleRenderLOD(
            std::move(coreData), screenScale);
        if (!lodData.particles.empty()) {
            ArtifactCore::ParticleRenderData renderData =
                transformParticleRenderData(std::move(lodData),
                                            globalTransform, opacity());
            boostDebugParticleRenderData(renderData);
            renderer->drawParticles(std::move(renderData));
        }
        return;
    }

    const QRectF bounds = localBounds();
    const int fallbackWidth = safeParticleDimension(std::ceil(bounds.width()));
    const int fallbackHeight = safeParticleDimension(std::ceil(bounds.height()));
    QImage fallbackFrame =
        renderFrame(fallbackWidth, fallbackHeight, safeParticleFrameTime(frameNumber, fps));
    if (fallbackFrame.isNull()) {
        return;
    }
    renderer->drawSprite(0.0f,
                         0.0f,
                         static_cast<float>(fallbackFrame.width()),
                         static_cast<float>(fallbackFrame.height()),
                         fallbackFrame,
                         opacity());
}

SharedPtr<ArtifactParticleDebugLayer> createParticleDebugLayer()
{
    return ArtifactCore::makeShared<ArtifactParticleDebugLayer>();
}

} // namespace Artifact

W_OBJECT_IMPL(Artifact::ArtifactParticleLayer)
