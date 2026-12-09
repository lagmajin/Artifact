module;
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>
#include <QString>
#include <QVariant>

export module NoiseEffect;

import Artifact.Effect.Abstract;
import Property.Abstract;
import Utils.String.UniString;

export namespace Artifact
{
  // Film-grain style noise overlay (deterministic per seed). Distinct
  // from AddNoiseEffect (amount-based uniform grain in the catalog):
  // this effect is the legacy "noise" id kept as a registered Rasterizer
  // effect with its own property set. CPU reference only for now; the
  // hash construction mirrors AddNoiseEffect so a GPU twin can be added
  // against the same oracle later.
  class NoiseEffect : public ArtifactAbstractEffect
  {
  public:
    NoiseEffect();
    ~NoiseEffect() override;

    float amount() const { return amount_; }
    void setAmount(float v);
    float size() const { return size_; }
    void setSize(float v);
    bool colorNoise() const { return colorNoise_; }
    void setColorNoise(bool v);
    bool monochrome() const { return monochrome_; }
    void setMonochrome(bool v);
    int seed() const { return seed_; }
    void setSeed(int v);
    float evolution() const { return evolution_; }
    void setEvolution(float v);

    std::vector<ArtifactCore::AbstractProperty> getProperties() const override;
    void setPropertyValue(const UniString& name, const QVariant& value) override;

    bool supportsGPU() const override { return false; }

  private:
    class Impl;
    Impl* impl_;
    float amount_ = 0.15f;
    float size_ = 1.0f;
    bool colorNoise_ = true;
    bool monochrome_ = false;
    int seed_ = 0;
    float evolution_ = 0.0f;
    void syncImpls();
  };

};
