module;
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
#include <QString>
#include <QVariant>

module NoiseEffect;
import Artifact.Effect.Abstract;
import Artifact.Effect.ImplBase;
import Image.ImageF32x4RGBAWithCache;
import Memory.SharedPtr;
import Property.Abstract;
import Utils.String.UniString;
import Core.Parallel;

namespace Artifact
{

class NoiseEffect::Impl {};

namespace {

// Same integer hash construction as AddNoiseEffect CPU (documented oracle
// for a future GPU twin). Evolution adds a per-frame phase to the seed so
// animated evolution does not translate the grain cell grid.
inline std::uint32_t noiseEffectHash(float x, float y, float channel,
                                     std::uint32_t seed)
{
    std::uint32_t value = static_cast<std::uint32_t>(x) * 73856093u
                        ^ static_cast<std::uint32_t>(y) * 19349663u
                        ^ static_cast<std::uint32_t>(channel) * 83492791u
                        ^ seed;
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return (value & 0x00ffffffu);
}

inline float noiseEffectRandom(float x, float y, float channel,
                               std::uint32_t seed)
{
    return (static_cast<float>(noiseEffectHash(x, y, channel, seed)) /
            16777215.0f) * 2.0f - 1.0f;
}

class NoiseEffectCPUImpl : public ArtifactEffectImplBase {
public:
    float amount_ = 0.15f;
    float size_ = 1.0f;
    bool colorNoise_ = true;
    bool monochrome_ = false;
    int seed_ = 0;
    float evolution_ = 0.0f;

    void applyCPU(const ImageF32x4RGBAWithCache& src,
                  ImageF32x4RGBAWithCache& dst) override
    {
        const std::uint32_t seed = static_cast<std::uint32_t>(seed_) +
            static_cast<std::uint32_t>(std::floor(evolution_)) * 2654435761u;
        const float amount = amount_;
        const float size = std::max(0.1f, size_);
        const bool colorNoise = colorNoise_;
        const bool monochrome = monochrome_;
        (void)applyCpuPointwise(src, dst, [&](int x, int y, auto pixel) {
            const float ux = std::floor(static_cast<float>(x) / size);
            const float uy = std::floor(static_cast<float>(y) / size);
            const auto clampChannel = [](float v) {
                return std::clamp(v, 0.0f, 1.0f);
            };
            if (monochrome) {
                const float n = noiseEffectRandom(ux, uy, 1.0f, seed) * amount;
                pixel.r = clampChannel(pixel.r + n);
                pixel.g = clampChannel(pixel.g + n);
                pixel.b = clampChannel(pixel.b + n);
            } else if (colorNoise) {
                pixel.r = clampChannel(pixel.r +
                    noiseEffectRandom(ux, uy, 1.0f, seed) * amount);
                pixel.g = clampChannel(pixel.g +
                    noiseEffectRandom(ux, uy, 2.0f, seed) * amount);
                pixel.b = clampChannel(pixel.b +
                    noiseEffectRandom(ux, uy, 3.0f, seed) * amount);
            } else {
                const float luma = pixel.r * 0.299f + pixel.g * 0.587f +
                                   pixel.b * 0.114f;
                const float n = noiseEffectRandom(ux, uy, 1.0f, seed) * amount;
                const float diff = std::clamp(luma + n, 0.0f, 1.0f) - luma;
                pixel.r = clampChannel(pixel.r + diff);
                pixel.g = clampChannel(pixel.g + diff);
                pixel.b = clampChannel(pixel.b + diff);
            }
        });
    }
};

} // namespace

NoiseEffect::NoiseEffect() : impl_(new Impl()) {
  setEffectID(ArtifactCore::UniString(QStringLiteral("noise")));
  setDisplayName(ArtifactCore::UniString(QStringLiteral("Noise")));
  setPipelineStage(EffectPipelineStage::Rasterizer);
  setCPUImpl(ArtifactCore::makeShared<NoiseEffectCPUImpl>());
  setComputeMode(ComputeMode::CPU);
  syncImpls();
}

NoiseEffect::~NoiseEffect() { delete impl_; }

void NoiseEffect::setAmount(float v)
{
    amount_ = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.15f;
    syncImpls();
}

void NoiseEffect::setSize(float v)
{
    size_ = std::isfinite(v) ? std::clamp(v, 0.1f, 64.0f) : 1.0f;
    syncImpls();
}

void NoiseEffect::setColorNoise(bool v)
{
    colorNoise_ = v;
    syncImpls();
}

void NoiseEffect::setMonochrome(bool v)
{
    monochrome_ = v;
    syncImpls();
}

void NoiseEffect::setSeed(int v)
{
    seed_ = std::clamp(v, 0, 9999);
    syncImpls();
}

void NoiseEffect::setEvolution(float v)
{
    evolution_ = std::isfinite(v) ? v : 0.0f;
    syncImpls();
}

void NoiseEffect::syncImpls()
{
    if (auto* c = dynamic_cast<NoiseEffectCPUImpl*>(cpuImpl().get())) {
        c->amount_ = amount_;
        c->size_ = size_;
        c->colorNoise_ = colorNoise_;
        c->monochrome_ = monochrome_;
        c->seed_ = seed_;
        c->evolution_ = evolution_;
    }
}

std::vector<ArtifactCore::AbstractProperty> NoiseEffect::getProperties() const
{
    std::vector<ArtifactCore::AbstractProperty> props;
    props.reserve(6);

    ArtifactCore::AbstractProperty amount;
    amount.setName(QStringLiteral("Amount"));
    amount.setDisplayLabel(QStringLiteral("Amount"));
    amount.setType(ArtifactCore::PropertyType::Float);
    amount.setValue(QVariant(static_cast<double>(amount_)));
    amount.setDefaultValue(QVariant(0.15));
    amount.setHardRange(QVariant(0.0), QVariant(1.0));
    amount.setStep(QVariant(0.01));
    amount.setTooltip(QStringLiteral("Maximum signed noise offset applied to RGB."));
    amount.setDisplayPriority(0);
    props.push_back(std::move(amount));

    ArtifactCore::AbstractProperty size;
    size.setName(QStringLiteral("Size"));
    size.setDisplayLabel(QStringLiteral("Size"));
    size.setType(ArtifactCore::PropertyType::Float);
    size.setValue(QVariant(static_cast<double>(size_)));
    size.setDefaultValue(QVariant(1.0));
    size.setHardRange(QVariant(0.1), QVariant(64.0));
    size.setStep(QVariant(0.1));
    size.setTooltip(QStringLiteral("Noise cell size; larger values create coarser grain."));
    size.setDisplayPriority(1);
    props.push_back(std::move(size));

    ArtifactCore::AbstractProperty colorNoise;
    colorNoise.setName(QStringLiteral("Color Noise"));
    colorNoise.setDisplayLabel(QStringLiteral("Color Noise"));
    colorNoise.setType(ArtifactCore::PropertyType::Boolean);
    colorNoise.setValue(colorNoise_);
    colorNoise.setDefaultValue(true);
    colorNoise.setTooltip(QStringLiteral(
        "Use independently seeded noise for each color channel."));
    colorNoise.setDisplayPriority(2);
    props.push_back(std::move(colorNoise));

    ArtifactCore::AbstractProperty monochrome;
    monochrome.setName(QStringLiteral("Monochrome"));
    monochrome.setDisplayLabel(QStringLiteral("Monochrome"));
    monochrome.setType(ArtifactCore::PropertyType::Boolean);
    monochrome.setValue(monochrome_);
    monochrome.setDefaultValue(false);
    monochrome.setTooltip(QStringLiteral(
        "Use one shared noise value for all channels; this takes priority over Color Noise."));
    monochrome.setDisplayPriority(3);
    props.push_back(std::move(monochrome));

    ArtifactCore::AbstractProperty seed;
    seed.setName(QStringLiteral("Seed"));
    seed.setDisplayLabel(QStringLiteral("Seed"));
    seed.setType(ArtifactCore::PropertyType::Integer);
    seed.setValue(seed_);
    seed.setDefaultValue(0);
    seed.setHardRange(QVariant(0), QVariant(9999));
    seed.setStep(QVariant(1));
    seed.setTooltip(QStringLiteral("Deterministic noise pattern seed."));
    seed.setDisplayPriority(4);
    props.push_back(std::move(seed));

    ArtifactCore::AbstractProperty evolution;
    evolution.setName(QStringLiteral("Evolution"));
    evolution.setDisplayLabel(QStringLiteral("Evolution"));
    evolution.setType(ArtifactCore::PropertyType::Float);
    evolution.setValue(QVariant(static_cast<double>(evolution_)));
    evolution.setDefaultValue(QVariant(0.0));
    evolution.setTooltip(QStringLiteral(
        "Grain phase advance; integer steps re-seed the pattern in place."));
    evolution.setDisplayPriority(5);
    props.push_back(std::move(evolution));
    return props;
}

void NoiseEffect::setPropertyValue(const UniString& n, const QVariant& v)
{
    const QString k = n.toQString();
    if (k == QStringLiteral("Amount")) setAmount(v.toFloat());
    else if (k == QStringLiteral("Size")) setSize(v.toFloat());
    else if (k == QStringLiteral("Color Noise")) setColorNoise(v.toBool());
    else if (k == QStringLiteral("Monochrome")) setMonochrome(v.toBool());
    else if (k == QStringLiteral("Seed")) setSeed(v.toInt());
    else if (k == QStringLiteral("Evolution")) setEvolution(v.toFloat());
}

};
