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
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <any>
#include <atomic>
#include <queue>
#include <deque>
#include <list>
#include <tuple>
#include <numeric>
#include <regex>
#include <random>
#include <cstdint>
#include <QString>
#include <QVariant>
export module Artifact.Effect.Generator.FractalNoise;




import Artifact.Effect.Abstract;
import Utils.String.UniString;
import Property.Abstract;
import Property.Group;
import ImageProcessing.ProceduralTexture;
import Image.ImageF32x4RGBAWithCache;
import Image.ImageF32x4_RGBA;

export namespace Artifact {

    using namespace ArtifactCore;

    class FractalNoiseGenerator : public ArtifactAbstractEffect {
    public:
        FractalNoiseGenerator() {
            setDisplayName(ArtifactCore::UniString("Fractal Noise (Generator)"));
            setPipelineStage(EffectPipelineStage::Generator);
            syncSettings();
        }
        virtual ~FractalNoiseGenerator() = default;

        void apply(const ImageF32x4RGBAWithCache& src, ImageF32x4RGBAWithCache& dst) override
        {
            (void)src;
            ImageF32x4_RGBA generated;
            if (ProceduralTextureGenerator::generate(settings_, generated))
            {
                dst = ImageF32x4RGBAWithCache(generated);
            }
            else
            {
                dst = src.DeepCopy();
            }
        }

        int seed() const { return seed_; }
        void setSeed(int seed) { seed_ = seed; syncSettings(); }

        int octaves() const { return octaves_; }
        void setOctaves(int octaves) { octaves_ = std::clamp(octaves, 1, 12); syncSettings(); }

        float frequency() const { return frequency_; }
        void setFrequency(float freq) { frequency_ = freq; syncSettings(); }

        float amplitude() const { return amplitude_; }
        void setAmplitude(float amp) { amplitude_ = amp; syncSettings(); }

        float evolution() const { return evolution_; }
        void setEvolution(float evolution) { evolution_ = evolution; syncSettings(); }

        bool seamless() const { return seamless_; }
        void setSeamless(bool seamless) { seamless_ = seamless; syncSettings(); }

        int width() const { return width_; }
        void setWidth(int width) { width_ = std::clamp(width, 1, 8192); syncSettings(); }

        int height() const { return height_; }
        void setHeight(int height) { height_ = std::clamp(height, 1, 8192); syncSettings(); }

        const ProceduralTextureSettings& settings() const { return settings_; }

        bool supportsGPU() const override { return false; }

        std::vector<ArtifactCore::AbstractProperty> getProperties() const override
        {
            std::vector<ArtifactCore::AbstractProperty> props;
            auto& seed = props.emplace_back();
            seed.setName("Seed");
            seed.setType(PropertyType::Integer);
            seed.setValue(seed_);

            auto& octaves = props.emplace_back();
            octaves.setName("Octaves");
            octaves.setType(PropertyType::Integer);
            octaves.setValue(octaves_);
            octaves.setMinValue(QVariant(1));
            octaves.setMaxValue(QVariant(12));

            auto& frequency = props.emplace_back();
            frequency.setName("Frequency");
            frequency.setType(PropertyType::Float);
            frequency.setValue(static_cast<double>(frequency_));

            auto& amplitude = props.emplace_back();
            amplitude.setName("Amplitude");
            amplitude.setType(PropertyType::Float);
            amplitude.setValue(static_cast<double>(amplitude_));

            auto& evolution = props.emplace_back();
            evolution.setName("Evolution");
            evolution.setType(PropertyType::Float);
            evolution.setValue(static_cast<double>(evolution_));

            auto& seamless = props.emplace_back();
            seamless.setName("Seamless");
            seamless.setType(PropertyType::Boolean);
            seamless.setValue(seamless_);

            auto& width = props.emplace_back();
            width.setName("Width");
            width.setType(PropertyType::Integer);
            width.setValue(width_);
            width.setMinValue(QVariant(1));
            width.setMaxValue(QVariant(8192));

            auto& height = props.emplace_back();
            height.setName("Height");
            height.setType(PropertyType::Integer);
            height.setValue(height_);
            height.setMinValue(QVariant(1));
            height.setMaxValue(QVariant(8192));
            return props;
        }

        void setPropertyValue(const UniString& name, const QVariant& value) override
        {
            const QString key = name.toQString();
            if (key == QStringLiteral("Seed")) {
                setSeed(value.toInt());
            } else if (key == QStringLiteral("Octaves")) {
                setOctaves(value.toInt());
            } else if (key == QStringLiteral("Frequency")) {
                setFrequency(static_cast<float>(value.toDouble()));
            } else if (key == QStringLiteral("Amplitude")) {
                setAmplitude(static_cast<float>(value.toDouble()));
            } else if (key == QStringLiteral("Evolution")) {
                setEvolution(static_cast<float>(value.toDouble()));
            } else if (key == QStringLiteral("Seamless")) {
                setSeamless(value.toBool());
            } else if (key == QStringLiteral("Width")) {
                setWidth(value.toInt());
            } else if (key == QStringLiteral("Height")) {
                setHeight(value.toInt());
            }
        }

    private:
        void syncSettings()
        {
            settings_.primary.kind = ProceduralTextureGeneratorKind::FBM;
            settings_.primary.seed =
                static_cast<std::uint32_t>(std::max(0, seed_));
            settings_.primary.octaves =
                static_cast<std::uint32_t>(std::clamp(octaves_, 1, 12));
            const float scale = std::max(0.001f, frequency_) * 8.0f;
            settings_.primary.scale = {scale, scale};
            settings_.primary.amplitude = amplitude_;
            settings_.primary.evolution = evolution_;
            settings_.width = width_;
            settings_.height = height_;
            settings_.seamless = seamless_;
            settings_.seamlessMode = seamless_
                ? ProceduralTextureSeamlessMode::Seamless
                : ProceduralTextureSeamlessMode::NonSeamless;
        }

        int seed_ = 0;
        int octaves_ = 6;
        float frequency_ = 1.0f;
        float amplitude_ = 1.0f;
        float evolution_ = 0.0f;
        bool seamless_ = true;
        int width_ = 1024;
        int height_ = 1024;
        ProceduralTextureSettings settings_;
    };

}
