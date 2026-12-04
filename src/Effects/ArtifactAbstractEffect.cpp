module;

#include <iostream>
#include <vector>
#include <string>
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
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <condition_variable>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>
#include <QString>
#include <QRectF>
#include <QSettings>

module Artifact.Effect.Abstract;




import Utils.Id;
import Utils.String.UniString;
import Artifact.Effect.Context;
import Image.ImageF32x4RGBAWithCache;
import Image.ImageF32x4_RGBA;
import Artifact.Effect.ImplBase;
import Artifact.Render.ROI;
import Memory.SharedPtr;
import Property.Abstract;
import Time.Rational;
import Core.Parallel;
import Core.Diagnostics.FallbackPolicy;
import Audio.Modulation.Router;
import Script.Expression.Evaluator;
import Utils.Optional;

namespace Artifact {

using namespace ArtifactCore;

EffectID::EffectID(const QString& value) : value_(value) {}

EffectID::EffectID(const char* value)
    : value_(QString::fromUtf8(value ? value : "")) {}

std::optional<EffectScalarGizmoParameter> ArtifactAbstractEffect::scalarGizmoParameter(unsigned int index) const {
    if (index != 0) return std::nullopt;
    return EffectScalarGizmoParameter{
        QStringLiteral("effect.common.mix"),
        QStringLiteral("Effect Mix"),
        0.0, 1.0, 0.01, 0.0025, 100.0, QStringLiteral("%")};
}

std::optional<EffectViewportToggleParameter> ArtifactAbstractEffect::viewportToggleParameter(unsigned int index) const {
    if (index != 0) return std::nullopt;
    return EffectViewportToggleParameter{
        QStringLiteral("effect.common.enabled"),
        QStringLiteral("Effect Enabled")};
}

RenderROI ArtifactAbstractEffect::expandedROI(const RenderROI& input) const {
    return roiHint().apply(input);
}

double EffectScalarGizmoParameter::valueForDrag(
    double initialValue, double screenDelta) const noexcept {
  if (!std::isfinite(initialValue) || !std::isfinite(screenDelta) ||
      !std::isfinite(minimum) || !std::isfinite(maximum) ||
      !std::isfinite(step) || !std::isfinite(unitsPerScreenPixel) ||
      step <= 0.0 || minimum > maximum || screenDelta == 0.0) {
    return initialValue;
  }
  const double value = std::clamp(initialValue + screenDelta * unitsPerScreenPixel,
                                  minimum, maximum);
  return std::clamp(minimum + std::round((value - minimum) / step) * step,
                    minimum, maximum);
}

bool GpuSpatialEffectStack::append(const GpuSpatialEffectNode& node) {
    if (count >= nodes.size()) return false;
    nodes[count++] = node;
    return true;
}

namespace {
struct GpuGenericShaderRegistry {
    std::mutex mutex;
    std::unordered_map<std::uint32_t, GpuGenericShaderRecord> entries;
};

GpuGenericShaderRegistry& gpuGenericShaderRegistry() {
    static GpuGenericShaderRegistry registry;
    return registry;
}
} // namespace

void registerGpuGenericShader(
    std::uint32_t key, const GpuGenericShaderRecord& record) {
    if (key == 0 || !record.shaderBody || !record.entryPoint) return;
    auto& registry = gpuGenericShaderRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.entries[key] = record;
}

bool findGpuGenericShader(
    std::uint32_t key, GpuGenericShaderRecord* outRecord) {
    if (key == 0 || !outRecord) return false;
    auto& registry = gpuGenericShaderRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const auto it = registry.entries.find(key);
    if (it == registry.entries.end()) return false;
    *outRecord = it->second;
    return outRecord->shaderBody && outRecord->entryPoint;
}

class ArtifactAbstractEffect::Impl {
public:
    bool enabled = true;
    float mix = 1.0f;
    bool allowOverscan = false;
    bool effectRegionEnabled = false;
    QRectF effectRegion;
    ComputeMode mode = ComputeMode::AUTO;
    UniString id;
    UniString name;
    EffectPipelineStage pipelineStage = EffectPipelineStage::Rasterizer; // Default to Rasterizer for retrocompatibility
    SharedPtr<ArtifactEffectImplBase> cpuImpl_;
    SharedPtr<ArtifactEffectImplBase> gpuImpl_;
    EffectContext context_;
    bool maskEnabled = false;
    SharedPtr<ImageF32x4_RGBA> maskImage;
    std::vector<SharedPtr<ImageF32x4_RGBA>> effectMaskImages;
    QString maskLayerId;
    QString maskName;
    bool maskInverted = false;
    float maskOpacity = 1.0f;
    std::vector<SharedPtr<AbstractProperty>> editableProperties_;
    Audio::Modulation::ModulationRouter modulationRouter_;
};

namespace {

bool effectProfilingEnabled() {
    QSettings settings(QStringLiteral("ArtifactStudio"), QStringLiteral("Artifact"));
    if (settings.contains(QStringLiteral("Diagnostics/EffectProfiling"))) {
        return settings.value(QStringLiteral("Diagnostics/EffectProfiling")).toBool();
    }
    const char* value = std::getenv("ARTIFACT_EFFECT_PROFILE");
    return value && value[0] != '\0' &&
           !(value[0] == '0' && value[1] == '\0');
}

bool supportsEffectPropertyAnimation(const AbstractProperty& property) {
    switch (property.getType()) {
    case PropertyType::Float:
    case PropertyType::Integer:
    case PropertyType::Boolean:
    case PropertyType::Color:
        return true;
    default:
        return property.isAnimatable();
    }
}

} // namespace

ArtifactAbstractEffect::ArtifactAbstractEffect() : impl_(new Impl()) {}

ArtifactAbstractEffect::~ArtifactAbstractEffect() {
    if (impl_->cpuImpl_) {
        impl_->cpuImpl_->release();
    }
    if (impl_->gpuImpl_) {
        impl_->gpuImpl_->release();
    }
    delete impl_;
}

bool ArtifactAbstractEffect::initialize() {
    if (impl_->cpuImpl_) {
        impl_->cpuImpl_->setContext(impl_->context_);
        if (!impl_->cpuImpl_->initialize()) {
            return false;
        }
    }
    if (impl_->gpuImpl_) {
        impl_->gpuImpl_->setContext(impl_->context_);
        if (!impl_->gpuImpl_->initialize()) {
            return false;
        }
    }
    return true;
}

void ArtifactAbstractEffect::release() {
    if (impl_->cpuImpl_) {
        impl_->cpuImpl_->release();
    }
    if (impl_->gpuImpl_) {
        impl_->gpuImpl_->release();
    }
}

void ArtifactAbstractEffect::setEnabled(bool enabled) { impl_->enabled = enabled; }

bool ArtifactAbstractEffect::isEnabled() const { return impl_->enabled; }

void ArtifactAbstractEffect::setMix(float mix) {
    impl_->mix = std::isfinite(mix) ? std::clamp(mix, 0.0f, 1.0f) : 1.0f;
}

float ArtifactAbstractEffect::mix() const { return impl_->mix; }

ComputeMode ArtifactAbstractEffect::computeMode() const { return impl_->mode; }

void ArtifactAbstractEffect::setComputeMode(ComputeMode mode) { impl_->mode = mode; }

bool ArtifactAbstractEffect::supportsCPU() const {
    return static_cast<bool>(impl_->cpuImpl_);
}

void ArtifactAbstractEffect::setAllowOverscan(bool enabled) {
    impl_->allowOverscan = enabled;
}

bool ArtifactAbstractEffect::allowOverscan() const {
    return impl_->allowOverscan;
}

bool ArtifactAbstractEffect::hasEffectRegion() const {
    return impl_->effectRegionEnabled && impl_->effectRegion.isValid();
}

QRectF ArtifactAbstractEffect::effectRegion() const {
    return impl_->effectRegion;
}

void ArtifactAbstractEffect::setEffectRegion(const QRectF& region) {
    if (!region.isValid() || !std::isfinite(region.x()) ||
        !std::isfinite(region.y()) || !std::isfinite(region.width()) ||
        !std::isfinite(region.height()) || region.width() <= 0.0 ||
        region.height() <= 0.0) {
        clearEffectRegion();
        return;
    }
    impl_->effectRegion = region.normalized();
    impl_->effectRegionEnabled = true;
}

void ArtifactAbstractEffect::clearEffectRegion() {
    impl_->effectRegion = QRectF();
    impl_->effectRegionEnabled = false;
}

UniString ArtifactAbstractEffect::effectID() const { return impl_->id; }

void ArtifactAbstractEffect::setEffectID(const UniString& id) { impl_->id = id; }

UniString ArtifactAbstractEffect::displayName() const { return impl_->name; }

void ArtifactAbstractEffect::setDisplayName(const UniString& name) { impl_->name = name; }

EffectUIDescriptor ArtifactAbstractEffect::uiDescriptor() const {
    EffectUIDescriptor descriptor;
    descriptor.displayName = impl_->name.toQString();
    const QString effectId = impl_->id.toQString();
    descriptor.fallback = effectId.startsWith(QStringLiteral("ofx."), Qt::CaseInsensitive);
    descriptor.appearance = descriptor.fallback ||
                            effectId.contains(QStringLiteral("blur"), Qt::CaseInsensitive) ||
                            effectId.contains(QStringLiteral("curve"), Qt::CaseInsensitive) ||
                            effectId.contains(QStringLiteral("level"), Qt::CaseInsensitive) ||
                            effectId.contains(QStringLiteral("glow"), Qt::CaseInsensitive);
    descriptor.section = descriptor.fallback
                             ? QStringLiteral("Fallback")
                             : (descriptor.appearance ? QStringLiteral("Appearance")
                                                       : QStringLiteral("Advanced"));
    return descriptor;
}

EffectPipelineStage ArtifactAbstractEffect::pipelineStage() const { return impl_->pipelineStage; }

void ArtifactAbstractEffect::setPipelineStage(EffectPipelineStage stage) { impl_->pipelineStage = stage; }

bool ArtifactAbstractEffect::hasMask() const {
    return impl_->maskEnabled || impl_->maskImage || !impl_->maskLayerId.isEmpty() ||
           !impl_->maskName.isEmpty() || !impl_->effectMaskImages.empty();
}

void ArtifactAbstractEffect::setMaskEnabled(bool enabled) { impl_->maskEnabled = enabled; }

bool ArtifactAbstractEffect::maskEnabled() const { return impl_->maskEnabled; }

void ArtifactAbstractEffect::setMaskImage(const SharedPtr<ImageF32x4_RGBA>& maskImage) {
    impl_->maskImage = maskImage;
}

SharedPtr<ImageF32x4_RGBA> ArtifactAbstractEffect::maskImage() const {
    return impl_->maskImage;
}

void ArtifactAbstractEffect::setMaskLayerId(const QString& layerId) { impl_->maskLayerId = layerId; }

QString ArtifactAbstractEffect::maskLayerId() const { return impl_->maskLayerId; }

void ArtifactAbstractEffect::setMaskName(const QString& name) { impl_->maskName = name; }

QString ArtifactAbstractEffect::maskName() const { return impl_->maskName; }

void ArtifactAbstractEffect::setMaskInverted(bool inverted) { impl_->maskInverted = inverted; }

bool ArtifactAbstractEffect::maskInverted() const { return impl_->maskInverted; }

void ArtifactAbstractEffect::setMaskOpacity(float opacity) {
    impl_->maskOpacity = std::clamp(opacity, 0.0f, 1.0f);
}

float ArtifactAbstractEffect::maskOpacity() const { return impl_->maskOpacity; }

void ArtifactAbstractEffect::addEffectMaskImage(const SharedPtr<ImageF32x4_RGBA>& maskImage) {
    if (maskImage) {
        impl_->effectMaskImages.push_back(maskImage);
    }
}

void ArtifactAbstractEffect::removeEffectMaskImage(int index) {
    if (index < 0 || index >= static_cast<int>(impl_->effectMaskImages.size())) {
        return;
    }
    impl_->effectMaskImages.erase(impl_->effectMaskImages.begin() + index);
}

void ArtifactAbstractEffect::clearEffectMaskImages() {
    impl_->effectMaskImages.clear();
}

int ArtifactAbstractEffect::effectMaskImageCount() const {
    return static_cast<int>(impl_->effectMaskImages.size());
}

SharedPtr<ImageF32x4_RGBA> ArtifactAbstractEffect::effectMaskImage(int index) const {
    if (index < 0 || index >= static_cast<int>(impl_->effectMaskImages.size())) {
        return {};
    }
    return impl_->effectMaskImages[static_cast<std::size_t>(index)];
}

void ArtifactAbstractEffect::applyToCpuSurface(const ImageF32x4RGBAWithCache& src,
                                               ImageF32x4RGBAWithCache& dst) {
    if (supportsCPU()) {
        applyCPUOnly(src, dst);
    } else {
        applyConfigured(src, dst);
    }
}

void ArtifactAbstractEffect::applyCPUOnly(const ImageF32x4RGBAWithCache& src,
                                          ImageF32x4RGBAWithCache& dst) {
    struct RestoreMode {
        ComputeMode& mode;
        ComputeMode previous;
        ~RestoreMode() { mode = previous; }
    } restore{impl_->mode, impl_->mode};
    impl_->mode = ComputeMode::CPU;
    applyConfigured(src, dst);
}

void ArtifactAbstractEffect::applyConfigured(const ImageF32x4RGBAWithCache& src,
                                             ImageF32x4RGBAWithCache& dst) {
    // Read once per invocation so live UI toggles still work, while disabled
    // profiling does not query the clock or format a diagnostic.
    const bool profilingEnabled = effectProfilingEnabled();
    const auto profileStart = profilingEnabled
        ? std::chrono::steady_clock::now()
        : std::chrono::steady_clock::time_point{};
    const int sourceWidth = src.width();
    const int sourceHeight = src.height();
    apply(src, dst);

    const bool outputMissing = dst.width() <= 0 || dst.height() <= 0;
    const bool outputSizeMismatch =
        !outputMissing && src.width() > 0 && src.height() > 0 &&
        (dst.width() != src.width() || dst.height() != src.height());
    const bool usedCpuFallback = (impl_->mode != ComputeMode::CPU) &&
                                 (outputMissing || outputSizeMismatch) &&
                                 impl_->cpuImpl_;
    if (usedCpuFallback) {
        const QString fallbackReason = outputMissing
            ? QStringLiteral("effect output was empty")
            : QStringLiteral("effect output size mismatched source");
        FallbackTracker::instance()->record(
            FallbackCategory::Effect,
            FallbackAction::Fallback,
            impl_->id.toQString(),
            QStringLiteral("cpu"),
            QStringLiteral("Effect GPU/output fallback: %1").arg(fallbackReason));
        qInfo() << "[Effect] CPU fallback:" << impl_->id.toQString()
                << "reason=" << fallbackReason
                << "requested=" << static_cast<int>(impl_->mode);
        const ComputeMode previousMode = impl_->mode;
        impl_->mode = ComputeMode::CPU;
        apply(src, dst);
        impl_->mode = previousMode;
    }

    if (profilingEnabled) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - profileStart);
        std::clog << "[EffectProfile] id=" << impl_->id.toQString().toStdString()
                  << " name=" << impl_->name.toQString().toStdString()
                  << " mode=" << static_cast<int>(impl_->mode)
                  << " src=" << sourceWidth << 'x' << sourceHeight
                  << " dst=" << dst.width() << 'x' << dst.height()
                  << " fallback=" << (outputMissing || outputSizeMismatch ? 1 : 0)
                  << " masks=" << (impl_->maskEnabled ? 1 : 0) +
                         static_cast<int>(impl_->effectMaskImages.size())
                  << " elapsed_us=" << elapsed.count() << '\n';
    }

    // Effects operate inside the host surface domain. No effect API currently
    // declares an output color-domain transform, so a fully-specified input
    // descriptor is authoritative even when a legacy implementation publishes
    // an inferred or stale descriptor while replacing pixel data.
    const auto sourceDescriptor = src.image().colorDescriptor();
    if (sourceDescriptor.isFullySpecified()) {
        dst.image().setColorDescriptor(sourceDescriptor);
    }

    const bool hasRegion = hasEffectRegion();
    const bool hasPrimaryMask = impl_->maskEnabled && impl_->maskImage;
    const bool hasSecondaryMasks = !impl_->effectMaskImages.empty();
    const bool hasMix = impl_->mix < 1.0f;
    if (!hasMix && !hasRegion && !hasPrimaryMask && !hasSecondaryMasks) {
        return;
    }

    if (dst.width() <= 0 || dst.height() <= 0) {
        return;
    }

    ImageF32x4_RGBA& dstImage = dst.image();
    const ImageF32x4_RGBA& sourceImage = src.image();
    const int width = dstImage.width();
    const int height = dstImage.height();
    const float* sourcePixels = sourceImage.rgba32fData();
    float* effectPixels = dstImage.rgba32fData();
    // The normal host path uses distinct source/destination buffers. Mask mix
    // reads the source synchronously and needs no snapshot in that case.
    // Preserve the old snapshot semantics for in-place/overlapping buffers;
    // std::less provides a total pointer ordering across separate allocations.
    std::optional<ImageF32x4_RGBA> sourceSnapshot;
    const std::less<const float*> before;
    if (sourcePixels && effectPixels &&
        before(sourcePixels, effectPixels + dstImage.totalPixels() * 4u) &&
        before(effectPixels, sourcePixels + sourceImage.totalPixels() * 4u)) {
        sourceSnapshot.emplace(sourceImage);
        sourcePixels = sourceSnapshot->rgba32fData();
    }

    // A mask image authored at a different size than the surface is stretched over
    // it rather than discarded: the normalized coordinate of the destination
    // pixel selects the mask texel, so a smaller or larger mask still covers
    // the whole frame. A mask that matches 1:1 keeps the exact texel lookup.
    // Invalid (null or empty) masks contribute nothing, matching the previous
    // behaviour.
    const ImageF32x4_RGBA* primaryMaskImage =
        hasPrimaryMask ? impl_->maskImage.get() : nullptr;
    const bool primaryMaskUsable =
        primaryMaskImage && primaryMaskImage->rgba32fData() &&
        primaryMaskImage->width() > 0 && primaryMaskImage->height() > 0;
    const int primaryMaskWidth =
        primaryMaskUsable ? primaryMaskImage->width() : 0;
    const int primaryMaskHeight =
        primaryMaskUsable ? primaryMaskImage->height() : 0;
    const bool primaryMaskMatches =
        primaryMaskUsable && primaryMaskWidth == width &&
        primaryMaskHeight == height;
    const float* primaryMaskPixels =
        primaryMaskUsable ? primaryMaskImage->rgba32fData() : nullptr;
    std::vector<const float*> secondaryMaskPixels;
    secondaryMaskPixels.reserve(impl_->effectMaskImages.size());
    for (const auto& extraMask : impl_->effectMaskImages) {
        if (extraMask && extraMask->width() == width && extraMask->height() == height) {
            secondaryMaskPixels.push_back(extraMask->rgba32fData());
        }
    }

    // Mask evaluation only reads shared mask images and writes one destination
    // row at a time, so rows can be processed independently.
    Parallel::ForPixels(0, height, width, height, [&](int y) {
        const size_t rowOffset = static_cast<size_t>(y) * static_cast<size_t>(width) * 4u;
        const float* sourceRow = sourcePixels + rowOffset;
        float* effectRow = effectPixels + rowOffset;
        for (int x = 0; x < width; ++x) {
            float combinedMaskAlpha = impl_->mix;
            bool hasValidMask = hasMix;

            if (hasRegion) {
                const QRectF region = impl_->effectRegion;
                if (!region.contains(QPointF(static_cast<qreal>(x) + 0.5,
                                             static_cast<qreal>(y) + 0.5))) {
                    combinedMaskAlpha = 0.0f;
                }
                hasValidMask = true;
            }

            const size_t pixelOffset = static_cast<size_t>(x) * 4u;

            if (primaryMaskUsable) {
                float maskAlpha = 0.0f;
                if (primaryMaskMatches) {
                    maskAlpha = primaryMaskPixels[rowOffset + pixelOffset + 3];
                } else {
                    // Stretch: pick the mask texel the normalized destination
                    // coordinate lands on, clamped so out-of-range edges stay
                    // inside the mask.
                    const int mx = std::min(
                        static_cast<int>((static_cast<float>(x) + 0.5f) *
                                         static_cast<float>(primaryMaskWidth) /
                                         static_cast<float>(width)),
                        primaryMaskWidth - 1);
                    const int my = std::min(
                        static_cast<int>((static_cast<float>(y) + 0.5f) *
                                         static_cast<float>(primaryMaskHeight) /
                                         static_cast<float>(height)),
                        primaryMaskHeight - 1);
                    maskAlpha = primaryMaskPixels[
                        (static_cast<size_t>(my) * static_cast<size_t>(primaryMaskWidth) +
                         static_cast<size_t>(mx)) * 4u + 3u];
                }
                if (impl_->maskInverted) {
                    maskAlpha = 1.0f - maskAlpha;
                }
                combinedMaskAlpha *= std::clamp(maskAlpha * impl_->maskOpacity, 0.0f, 1.0f);
                hasValidMask = true;
            }

            for (const float* extraMaskPixels : secondaryMaskPixels) {
                combinedMaskAlpha *= std::clamp(extraMaskPixels[rowOffset + pixelOffset + 3], 0.0f, 1.0f);
                hasValidMask = true;
            }

            if (!hasValidMask) {
                continue;
            }

            if (combinedMaskAlpha <= 0.0f) {
                effectRow[pixelOffset + 0] = sourceRow[pixelOffset + 0];
                effectRow[pixelOffset + 1] = sourceRow[pixelOffset + 1];
                effectRow[pixelOffset + 2] = sourceRow[pixelOffset + 2];
                effectRow[pixelOffset + 3] = sourceRow[pixelOffset + 3];
                continue;
            }
            if (combinedMaskAlpha >= 1.0f) {
                continue;
            }

            const float inv = 1.0f - combinedMaskAlpha;
            effectRow[pixelOffset + 0] =
                sourceRow[pixelOffset + 0] * inv +
                effectRow[pixelOffset + 0] * combinedMaskAlpha;
            effectRow[pixelOffset + 1] =
                sourceRow[pixelOffset + 1] * inv +
                effectRow[pixelOffset + 1] * combinedMaskAlpha;
            effectRow[pixelOffset + 2] =
                sourceRow[pixelOffset + 2] * inv +
                effectRow[pixelOffset + 2] * combinedMaskAlpha;
            effectRow[pixelOffset + 3] =
                sourceRow[pixelOffset + 3] * inv +
                effectRow[pixelOffset + 3] * combinedMaskAlpha;
        }
    });
}

void ArtifactAbstractEffect::setContext(const EffectContext& context) {
    impl_->context_ = context;
    onContextUpdated(context);
    const auto frameRate = std::max<std::int64_t>(
        1, static_cast<std::int64_t>(std::llround(context.frameRate)));
    const RationalTime time(context.compositionFrame, frameRate);
    impl_->modulationRouter_.processAtFrame(context.compositionFrame,
        static_cast<float>(frameRate));
    if (impl_->editableProperties_.empty()) {
        editableProperties();
    }
    // One evaluator serves every property this frame. Constructing it is
    // deferred until a property actually carries an expression so the common
    // all-static frame never pays for it, and declaring it outside the loop
    // keeps its allocations off the per-property path.
    ArtifactCore::Optional<ExpressionEvaluator> evaluator;
    for (const auto& property : impl_->editableProperties_) {
        if (!property) {
            continue;
        }
        const QString modulationPath = modulationPropertyPath(property->getName());
        const bool hasModulation = !modulationPath.isEmpty() &&
            impl_->modulationRouter_.hasTarget(
                Audio::Modulation::modulationTargetId(modulationPath.toStdString()));
        if (!property->hasKeyFrames() && !property->hasExpression() &&
            !property->hasEnvelopes() && !hasModulation) {
            continue;
        }
        // An expression needs a real evaluator; without one
        // AbstractProperty::evaluateValue silently skips the expression, so an
        // effect expression would animate in the inspector preview while doing
        // nothing in the render.
        if (property->hasExpression() && !evaluator.has_value()) {
            evaluator.emplace();
        }
        const QVariant value = property->evaluateValue(
            time, evaluator.has_value() ? &*evaluator : nullptr, std::nullopt,
            &impl_->modulationRouter_,
            modulationPath.toStdString());
        if (value.isValid()) {
            const QString name = property->getName();
            if (name == QStringLiteral("Effect Region Enabled")) {
                if (value.toBool()) {
                    auto region = hasEffectRegion() ? effectRegion() : QRectF(0, 0, 1, 1);
                    setEffectRegion(region);
                } else {
                    clearEffectRegion();
                }
            } else if (name == QStringLiteral("Effect Region X") ||
                       name == QStringLiteral("Effect Region Y") ||
                       name == QStringLiteral("Effect Region Width") ||
                       name == QStringLiteral("Effect Region Height")) {
                QRectF region = hasEffectRegion() ? effectRegion() : QRectF(0, 0, 1, 1);
                if (name == QStringLiteral("Effect Region X")) region.moveLeft(value.toDouble());
                else if (name == QStringLiteral("Effect Region Y")) region.moveTop(value.toDouble());
                else if (name == QStringLiteral("Effect Region Width")) region.setWidth(std::max(0.0, value.toDouble()));
                else region.setHeight(std::max(0.0, value.toDouble()));
                setEffectRegion(region);
            } else if (name == QStringLiteral("Effect Enabled") ||
                       name == QStringLiteral("Effect Mix") ||
                       name == QStringLiteral("Allow Overscan")) {
                setCommonPropertyValue(name, value);
            } else {
                setPropertyValue(property->getName(), value);
            }
        }
    }
    if (impl_->cpuImpl_) {
        impl_->cpuImpl_->setContext(context);
    }
    if (impl_->gpuImpl_) {
        impl_->gpuImpl_->setContext(context);
    }
}

Audio::Modulation::ModulationRouter& ArtifactAbstractEffect::modulationRouter() {
    return impl_->modulationRouter_;
}

QString ArtifactAbstractEffect::modulationPropertyPath(const QString& propertyName) const {
    const QString effectId = impl_->id.toQString().trimmed();
    const QString property = propertyName.trimmed();
    if (effectId.isEmpty() || property.isEmpty()) {
        return {};
    }
    return QStringLiteral("effect.%1.%2").arg(effectId, property);
}

std::vector<SharedPtr<AbstractProperty>>
ArtifactAbstractEffect::editableProperties() {
    const auto currentProperties = getProperties();
    std::vector<SharedPtr<AbstractProperty>> result;
    result.reserve(currentProperties.size());

    for (const auto& current : currentProperties) {
        const auto existing = std::find_if(
            impl_->editableProperties_.begin(), impl_->editableProperties_.end(),
            [&current](const auto& candidate) {
                return candidate && candidate->getName().compare(
                    current.getName(), Qt::CaseInsensitive) == 0;
            });

        if (existing == impl_->editableProperties_.end()) {
            auto property = makeShared<AbstractProperty>(current);
            if (supportsEffectPropertyAnimation(*property)) {
                property->setAnimatable(true);
            }
            impl_->editableProperties_.push_back(property);
            result.push_back(std::move(property));
            continue;
        }

        const auto& property = *existing;
        if (!property->hasKeyFrames() && !property->hasExpression() &&
            !property->hasEnvelopes()) {
            property->setValue(current.getValue());
        }
        if (supportsEffectPropertyAnimation(current)) {
            property->setAnimatable(true);
        }
        result.push_back(property);
    }

    const QRectF region = hasEffectRegion() ? effectRegion() : QRectF();
    const auto addCommon = [this, &result](const QString& name, PropertyType type,
                                           const QVariant& value) {
        auto existing = std::find_if(impl_->editableProperties_.begin(),
                                     impl_->editableProperties_.end(),
                                     [&name](const auto& candidate) {
          return candidate && candidate->getName().compare(name, Qt::CaseInsensitive) == 0;
        });
        if (existing == impl_->editableProperties_.end()) {
          auto property = makeShared<AbstractProperty>();
          property->setName(name);
          property->setType(type);
          property->setValue(value);
          property->setDefaultValue(value);
          if (type == PropertyType::Float) property->setAnimatable(true);
          impl_->editableProperties_.push_back(property);
          result.push_back(property);
        } else {
          (*existing)->setValue(value);
          result.push_back(*existing);
        }
    };
    addCommon(QStringLiteral("Effect Region Enabled"), PropertyType::Boolean,
              hasEffectRegion());
    addCommon(QStringLiteral("Effect Region X"), PropertyType::Float, region.x());
    addCommon(QStringLiteral("Effect Region Y"), PropertyType::Float, region.y());
    addCommon(QStringLiteral("Effect Region Width"), PropertyType::Float, region.width());
    addCommon(QStringLiteral("Effect Region Height"), PropertyType::Float, region.height());
    addCommon(QStringLiteral("Effect Enabled"), PropertyType::Boolean, isEnabled());
    addCommon(QStringLiteral("Effect Mix"), PropertyType::Float, mix());
    addCommon(QStringLiteral("Allow Overscan"), PropertyType::Boolean, allowOverscan());

    for (const auto& property : result) {
        if (!property) continue;
        if (property->getName() == QStringLiteral("Effect Mix")) {
            property->setHardRange(0.0, 1.0);
            property->setSoftRange(0.0, 1.0);
            property->setStep(0.01);
            property->setTooltip(QStringLiteral(
                "Blend the processed result with the unprocessed input."));
            property->setDisplayPriority(-100);
        } else if (property->getName() == QStringLiteral("Effect Enabled")) {
            property->setTooltip(QStringLiteral(
                "Bypass this effect without removing it from the stack."));
            property->setDisplayPriority(-110);
        } else if (property->getName() == QStringLiteral("Allow Overscan")) {
            property->setTooltip(QStringLiteral(
                "Allow spatial output outside the source layer bounds when supported."));
        }
    }

    return result;
}

SharedPtr<AbstractProperty>
ArtifactAbstractEffect::editableProperty(const QString& name) {
    const auto properties = editableProperties();
    const auto found = std::find_if(
        properties.begin(), properties.end(), [&name](const auto& property) {
            return property && property->getName().compare(
                name, Qt::CaseInsensitive) == 0;
        });
    return found != properties.end() ? *found : SharedPtr<AbstractProperty>{};
}

bool ArtifactAbstractEffect::isStageOrderValid(
    const std::vector<ArtifactAbstractEffectPtr>& effects) {
    int lastStage = -1;
    for (const auto& eff : effects) {
        if (!eff || !eff->isEnabled()) continue;
        int stage = static_cast<int>(eff->pipelineStage());
        if (stage < lastStage) return false;
        lastStage = stage;
    }
    return true;
}

std::vector<ArtifactAbstractEffectPtr> ArtifactAbstractEffect::sortedByStage(
    const std::vector<ArtifactAbstractEffectPtr>& effects) {
    auto sorted = effects;
    std::stable_sort(sorted.begin(), sorted.end(),
        [](const ArtifactAbstractEffectPtr& a, const ArtifactAbstractEffectPtr& b) {
            if (!a || !b) return false;
            return static_cast<int>(a->pipelineStage()) < static_cast<int>(b->pipelineStage());
        });
    return sorted;
}

void ArtifactAbstractEffect::apply(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst) {
if (!impl_->enabled) {
    // Deep copy when effect is disabled
    dst = src.DeepCopy();
    return;
}

    ComputeMode mode = impl_->mode;
    
    // AUTOモードの場合はGPUサポート可否に応じて選択
    if (mode == ComputeMode::AUTO) {
        mode = supportsGPU() && impl_->gpuImpl_ ? ComputeMode::GPU : ComputeMode::CPU;
    }

    if (mode == ComputeMode::GPU && supportsGPU() && impl_->gpuImpl_) {
        // GPUバックエンドで処理
        impl_->gpuImpl_->applyGPU(src, dst);
    } else if (mode == ComputeMode::CPU && impl_->cpuImpl_) {
        // CPUバックエンドで処理
        impl_->cpuImpl_->applyCPU(src, dst);
    } else {
        // どちらの実装も利用できない場合はディープコピー
        dst = src.DeepCopy();
    }
}

void ArtifactAbstractEffect::setCPUImpl(SharedPtr<ArtifactEffectImplBase> impl) {
    if (impl_->cpuImpl_) {
        impl_->cpuImpl_->release();
    }
    impl_->cpuImpl_ = impl;
    if (impl_) {
        impl_->cpuImpl_->setContext(impl_->context_);
        impl_->cpuImpl_->initialize();
    }
}

void ArtifactAbstractEffect::setGPUImpl(SharedPtr<ArtifactEffectImplBase> impl) {
    if (impl_->gpuImpl_) {
        impl_->gpuImpl_->release();
    }
    impl_->gpuImpl_ = impl;
    if (impl_) {
        impl_->gpuImpl_->setContext(impl_->context_);
        impl_->gpuImpl_->initialize();
    }
}

SharedPtr<ArtifactEffectImplBase> ArtifactAbstractEffect::cpuImpl() const {
    return impl_->cpuImpl_;
}

SharedPtr<ArtifactEffectImplBase> ArtifactAbstractEffect::gpuImpl() const {
    return impl_->gpuImpl_;
}

std::vector<ArtifactCore::AbstractProperty> ArtifactAbstractEffect::getProperties() const {
    std::vector<ArtifactCore::AbstractProperty> props;
    props.reserve(6);

    auto makeProp = [](const char* name, const QVariant& value) {
        ArtifactCore::AbstractProperty prop;
        prop.setName(QString::fromUtf8(name));
        prop.setValue(value);
        return prop;
    };

    auto enabledProp = makeProp("mask.enabled", impl_->maskEnabled);
    enabledProp.setDisplayLabel(QStringLiteral("Mask Enabled"));
    enabledProp.setTooltip(QStringLiteral("Enable or disable the primary effect mask."));
    props.push_back(enabledProp);

    auto hasImageProp = makeProp("mask.hasImage", static_cast<bool>(impl_->maskImage));
    hasImageProp.setDisplayLabel(QStringLiteral("Has Mask Image"));
    hasImageProp.setTooltip(QStringLiteral("True when a primary mask image is attached."));
    props.push_back(hasImageProp);

    auto extraCountProp = makeProp("mask.effectImageCount",
                                   static_cast<int>(impl_->effectMaskImages.size()));
    extraCountProp.setDisplayLabel(QStringLiteral("Extra Mask Images"));
    extraCountProp.setTooltip(QStringLiteral("Number of additional effect-level mask images."));
    props.push_back(extraCountProp);

    auto layerIdProp = makeProp("mask.layerId", impl_->maskLayerId);
    layerIdProp.setDisplayLabel(QStringLiteral("Mask Layer ID"));
    layerIdProp.setTooltip(QStringLiteral("Linked layer id used as the primary mask source."));
    props.push_back(layerIdProp);

    auto nameProp = makeProp("mask.name", impl_->maskName);
    nameProp.setDisplayLabel(QStringLiteral("Mask Name"));
    nameProp.setTooltip(QStringLiteral("Human-readable mask name."));
    props.push_back(nameProp);

    auto invertedProp = makeProp("mask.inverted", impl_->maskInverted);
    invertedProp.setDisplayLabel(QStringLiteral("Invert Mask"));
    invertedProp.setTooltip(QStringLiteral("Invert the primary mask alpha before blending."));
    props.push_back(invertedProp);

    auto opacityProp = makeProp("mask.opacity", impl_->maskOpacity);
    opacityProp.setDisplayLabel(QStringLiteral("Mask Opacity"));
    opacityProp.setTooltip(QStringLiteral("Opacity multiplier for the primary mask."));
    props.push_back(opacityProp);
    return props;
}

void ArtifactAbstractEffect::setPropertyValue(const ArtifactCore::UniString& name, const QVariant& value) {
    const QString key = name.toQString();
    setCommonPropertyValue(key, value);
}

bool ArtifactAbstractEffect::setCommonPropertyValue(const QString& key, const QVariant& value) {
    if (key == QStringLiteral("Effect Enabled")) {
        setEnabled(value.toBool());
        return true;
    }
    if (key == QStringLiteral("Effect Mix")) {
        setMix(value.toFloat());
        return true;
    }
    if (key == QStringLiteral("Allow Overscan")) {
        setAllowOverscan(value.toBool());
        return true;
    }
    if (key == QStringLiteral("mask.enabled")) {
        setMaskEnabled(value.toBool());
        return true;
    }
    if (key == QStringLiteral("mask.hasImage")) {
        Q_UNUSED(value);
        return true;
    }
    if (key == QStringLiteral("mask.effectImageCount")) {
        Q_UNUSED(value);
        return true;
    }
    if (key == QStringLiteral("mask.layerId")) {
        setMaskLayerId(value.toString());
        return true;
    }
    if (key == QStringLiteral("mask.name")) {
        setMaskName(value.toString());
        return true;
    }
    if (key == QStringLiteral("mask.inverted")) {
        setMaskInverted(value.toBool());
        return true;
    }
    if (key == QStringLiteral("mask.opacity")) {
        setMaskOpacity(value.toFloat());
        return true;
    }
    return false;
}

}
