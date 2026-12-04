module;
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QDebug>
#include <memory>
#include <vector>
#include <wobjectimpl.h>

module Artifact.Service.Effect;

import Utils.String.UniString;
import Utils.Id;
import Memory.SharedPtr;
import Audio.Modulation.Modulator;
import Audio.Modulation.Router;
import Artifact.Effect.Abstract;
import Artifact.Effect.Context;
import Artifact.Effect.ImplBase;
import Image.ImageF32x4RGBAWithCache;
import Image.ImageF32x4_RGBA;
import Property.Abstract;
import Core.Parallel;
import Artifact.Effects.Manager;
import Artifact.Effect.Ofx.Host;
import Artifact.Effect.Ofx.Impl;
import Artifact.Project.PresetManager;
import Artifact.Service.Project;
import Artifact.Event.Effects.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.State.Types;
import Event.Bus;
import Undo.UndoManager;
import Core.Diagnostics.FallbackPolicy;
import BrightnessEffect;
import Artifact.Effect.Creative;
import Artifact.Effect.SurfaceFX;
import Artifact.Effect.DirectionalGlow;
import Artifact.Effect.Rasterizer.Sharpen;
import Artifact.Effect.Rasterizer.FindEdges;
import Artifact.Effect.Rasterizer.Edge;
import Artifact.Effect.Rasterizer.RadialBlur;
import Artifact.Effect.Rasterizer.AddNoise;
import Artifact.Effect.Rasterizer.RadialShadow;
import Artifact.Effect.Rasterizer.OpticsCompensation;
import Artifact.Effect.Rasterizer.Mosaic;
import Artifact.Effect.Rasterizer.TurbulentDisplace;
import Artifact.Effect.BurnAway;
import Artifact.Effect.Rasterizer.Bevel;
import Artifact.Effect.Rasterizer.LinearWipe;
import Artifact.Effect.Glow;
import Artifact.Effect.Glow.EdgeBloom;
import Artifact.Effect.Glow.ChromaticGlow;
import Artifact.Effect.Glow.ReactiveGlow;
import Artifact.Effect.Glow.LiquidGlow;
import Artifact.Effect.Glow.ResidualGlow;
import Artifact.Effect.GauusianBlur;
import Artifact.Effect.Keying.ChromaKey;
import Artifact.Effect.Keying.LumaKey;
import Artifact.Effect.Keying.DifferenceKey;
import Artifact.Effect.Rasterizer.DifferenceMatte;
import Artifact.Effect.Keying.IBKKeyer;
import Artifact.Effect.LensDistortion;
import Artifact.Effect.LiftGammaGain;
import ExposureEffect;
import GrayscaleEffect;
import Artifact.Effect.Rasterizer.Blur;
import Artifact.Effect.Rasterizer.DropShadow;
import Artifact.Effect.Rasterizer.InnerShadow;
import Artifact.Effect.Rasterizer.Stroke;
import Artifact.Effect.Rasterizer.Satin;
import Artifact.Effect.Rasterizer.Echo;
import Artifact.Effect.Rasterizer.Ghost;
import Artifact.Effect.Rasterizer.Feedback;
import Artifact.Effect.Rasterizer.FrameAccumulation;
import Artifact.Effect.Rasterizer.FrameBlend;
import Artifact.Effect.Rasterizer.FrameAverage;
import Artifact.Effect.Rasterizer.FreezeFrame;
import Artifact.Effect.Rasterizer.TemporalDenoise;
import Artifact.Effect.Rasterizer.TemporalMedian;
import Artifact.Effect.Rasterizer.TemporalSmear;
import Artifact.Effect.Rasterizer.TimeBlur;
import Artifact.Effect.Rasterizer.TrailFade;
import Artifact.Effect.AutoMosaic;
import Artifact.Effect.CornerPin;
import Artifact.Effect.Rasterizer.ChromaticAberration;
import Artifact.Effect.Rasterizer.DataMosh;
import Artifact.Effect.Rasterizer.Deflicker;
import Artifact.Effect.Rasterizer.DeBlink;
import Artifact.Effect.Rasterizer.LightTrails;
import Artifact.Effect.Rasterizer.MotionTrail;
import Artifact.Effect.Rasterizer.OpticalFlowBlur;
import Artifact.Effect.Rasterizer.PixelSort;
import Artifact.Effect.Rasterizer.PosterizeTime;
import Artifact.Effect.Rasterizer.SlitScan;
import Artifact.Effect.Rasterizer.Strobe;
import Artifact.Effect.Rasterizer.TimeWarp;
import Artifact.Effect.Rasterizer.VectorBlur;
import Artifact.Effect.Render.PBRMaterial;
import Artifact.Effect.Spherize;
import Artifact.Effect.Rasterizer.Ripple;
import Artifact.Effect.Rasterizer.Magnify;
import Artifact.Effect.Rasterizer.PinchBulge;
import Artifact.Effect.Rasterizer.PolarCoordinates;
import Artifact.Effect.Transform.Bend;
import Artifact.Effect.Transform.Twist;
import Artifact.Effect.Wave;
import HueAndSaturation;
import Artifact.Effect.WhiteBalance;
import TritoneEffect;
import ColoramaEffect;
import PhotoFilterEffect;
import GradientRampEffect;
import FillEffect;
import ColorBalanceEffect;
import ColorTintEffect;
import LevelsEffect;
import ChannelMixerEffect;
import SelectiveColorEffect;
import ShadowHighlightEffect;
import ColorWheelsEffect;
import CurvesEffect;
import VibranceEffect;
import PosterizeEffect;
import SurfaceMemoryEffect;
import ThresholdEffect;
import LUTEffect;
import BlackAndWhiteEffect;
import Artifact.Effect.Distort.DisplacementMap;
import Artifact.Effect.Distort.ImageMorph;
import Artifact.Effect.Distort.TimeDisplacement;
import Artifact.Effect.Generate.RadioWaves;
import Artifact.Effect.Liquify;
import Artifact.Effect.Kaleidoscope;
import Artifact.Effect.Dithering;
import Artifact.Effect.Kuwahara;
import Artifact.Effect.Rasterizer.AnisotropicFlowBlur;
import Artifact.Effect.Rasterizer.VectorFlowGlitch;
import Artifact.Effect.Glow.PhysicalHalation;
import Artifact.Effect.Rasterizer.ReactionDiffusionBlur;
import Artifact.Effect.Glow.LuminescenceCaustics;
import Artifact.Effect.Rasterizer.ApertureShapeBlur;
import Artifact.Effect.Rasterizer.ScreenShake;
import Artifact.Effect.Generate.SimpleRain;
import Artifact.Effect.Rasterizer.ChromaticRelief;
import Artifact.Effect.Rasterizer.FilmDamage;
import Artifact.Effect.Rasterizer.VHSTape;
import Artifact.Effect.Rasterizer.Vignette;
import Artifact.Effect.Rasterizer.Stripes;
import Artifact.Effect.Rasterizer.Voronoi;
import Artifact.Effect.Rasterizer.Bricks;
import Artifact.Effect.Rasterizer.HexGrid;
import InvertEffect;

namespace Artifact
{
 using namespace ArtifactCore;

namespace {
class NeonIgnitionCPU final : public ArtifactEffectImplBase {
public:
  float progress = .85f, width = 8.f, intensity = 4.f;
  std::array<float, 3> color{.12f, .62f, 1.f};
  // Normalized cubic controls in order from start to end.
  std::array<float, 8> path{.12f, .65f, .30f, -.15f,
                           .65f, 1.15f, .88f, .35f};

  void applyCPU(const ImageF32x4RGBAWithCache& src,
                ImageF32x4RGBAWithCache& dst) override {
    const int w = src.width(), h = src.height();
    if (!src.image().rgba32fData() || w <= 0 || h <= 0 ||
        progress <= 0.f || intensity <= 0.f) {
      dst = src;
      return;
    }
    struct Point { float x, y; };
    constexpr int segments = 64;
    std::array<Point, segments + 1> points{};
    std::array<float, segments> lengths{};
    float length = 0.f;
    for (int i = 0; i <= segments; ++i) {
      const float t = float(i) / segments, s = 1.f - t;
      auto component = [&](int axis) {
        return s*s*s*path[axis] + 3*s*s*t*path[axis+2] +
               3*s*t*t*path[axis+4] + t*t*t*path[axis+6];
      };
      points[i] = {component(0) * (w - 1), component(1) * (h - 1)};
      if (i > 0) {
        lengths[i-1] = std::hypot(points[i].x - points[i-1].x,
                                  points[i].y - points[i-1].y);
        length += lengths[i-1];
      }
    }
    if (length <= 0.f) {
      dst = src;
      return;
    }
    float remaining = progress * length;
    int count = 0;
    for (; count < segments && remaining > 0.f; ++count) {
      if (lengths[count] > remaining) {
        const auto a = points[count], b = points[count + 1];
        const float ratio = remaining / lengths[count];
        points[count + 1] = {a.x + (b.x-a.x)*ratio, a.y + (b.y-a.y)*ratio};
      }
      remaining -= lengths[count];
    }
    const auto tip = points[count];
    const float tube = std::max(.5f, width * context_.resolutionScale);
    const float reach = 5.f * tube;
    const float fullDistance = reach * reach;
    const float falloff = .5f / (tube * tube);
    const float tipStrength = .65f * std::min(1.f, (1.f-progress)*20.f);
    dst = src.DeepCopy();
    auto* output = dst.image().rgba32fData();
    if (!output) {
      dst = src;
      return;
    }
    struct Segment {
      Point start;
      float dx, dy, inverseLength;
      float left, right, top, bottom;
    };
    std::array<Segment, segments> lit{};
    for (int i = 0; i < count; ++i) {
      const auto a = points[i], b = points[i+1];
      const float dx = b.x-a.x, dy = b.y-a.y;
      const float squared = dx*dx + dy*dy;
      lit[i] = {a, dx, dy, squared > 0.f ? 1.f/squared : 0.f,
                std::min(a.x, b.x) - reach, std::max(a.x, b.x) + reach,
                std::min(a.y, b.y) - reach, std::max(a.y, b.y) + reach};
    }
    Parallel::ForPixels(0, h, w, h, [&](int y) {
      std::array<const Segment*, segments> active{};
      int activeCount = 0;
      int left = w, right = -1;
      for (int i = 0; i < count; ++i) {
        const auto& part = lit[i];
        if (y < part.top || y > part.bottom ||
            part.right < 0 || part.left > w - 1)
          continue;
        active[activeCount++] = &part;
        left = std::min(left, static_cast<int>(std::ceil(std::max(0.f, part.left))));
        right = std::max(right, static_cast<int>(
            std::floor(std::min(float(w - 1), part.right))));
      }
      for (int x = left; x <= right; ++x) {
        float nearest = fullDistance;
        for (int i = 0; i < activeCount; ++i) {
          const auto& part = *active[i];
          if (x < part.left || x > part.right)
            continue;
          const float px = x-part.start.x, py = y-part.start.y;
          const float t = std::clamp((px*part.dx + py*part.dy)
                                     * part.inverseLength, 0.f, 1.f);
          const float ex = px-t*part.dx, ey = py-t*part.dy;
          nearest = std::min(nearest, ex*ex + ey*ey);
        }
        if (nearest >= fullDistance)
          continue;
        auto* pixel = output + (std::size_t(y)*w+x)*4;
        auto over = [&](float coverage, float gain) {
          const float keep = pixel[3] * (1.f-coverage);
          const float alpha = coverage + keep;
          if (alpha <= 0.f)
            return;
          for (int channel = 0; channel < 3; ++channel)
            pixel[channel] = (color[channel]*intensity*gain*coverage +
                              pixel[channel]*keep)/alpha;
          pixel[3] = alpha;
        };
        over(.55f * std::exp(-nearest*falloff), 1.f);
        over(std::clamp(tube*.5f + .5f - std::sqrt(nearest), 0.f, 1.f), 2.f);
        const float tx = x-tip.x, ty = y-tip.y;
        if (tipStrength > 0.f)
          over(tipStrength * std::exp(-(tx*tx+ty*ty)*falloff), 3.f);
      }
    });
  }
};

class NeonIgnitionEffect final : public ArtifactAbstractEffect {
public:
  NeonIgnitionEffect() {
    setPipelineStage(EffectPipelineStage::Rasterizer);
    sync();
  }
  bool supportsGPU() const override { return false; }

  std::vector<AbstractProperty> getProperties() const override {
    std::vector<AbstractProperty> result;
    for (std::size_t i = 0; i < controls_.size(); ++i) {
      const auto& control = controls_[i];
      auto& property = result.emplace_back();
      property.setName(QString::fromLatin1(control.name));
      property.setDisplayLabel(QString::fromLatin1(control.label));
      property.setType(PropertyType::Float);
      property.setValue(values_[i]);
      property.setDefaultValue(control.initial);
      property.setHardRange(control.low, control.high);
    }
    return result;
  }
  void setPropertyValue(const UniString& name, const QVariant& value) override {
    bool ok = false;
    const float number = value.toFloat(&ok);
    if (!ok || !std::isfinite(number))
      return;
    const auto key = name.toQString();
    for (std::size_t i = 0; i < controls_.size(); ++i) {
      const auto& control = controls_[i];
      if (key == QString::fromLatin1(control.name)) {
        values_[i] = std::clamp(number, control.low, control.high);
        sync();
        return;
      }
    }
  }

private:
  struct Control { const char* name; const char* label; float initial, low, high; };
  static constexpr std::array<Control, 14> controls_{{
      {"progress","Ignition Progress",.85f,0.f,1.f},
      {"width","Tube Width",8.f,1.f,48.f},
      {"intensity","Intensity",4.f,0.f,16.f},
      {"red","Red",.12f,0.f,1.f}, {"green","Green",.62f,0.f,1.f},
      {"blue","Blue",1.f,0.f,1.f},
      {"startX","Start X",.12f,0.f,1.f}, {"startY","Start Y",.65f,0.f,1.f},
      {"control1X","Control 1 X",.30f,-1.f,2.f},
      {"control1Y","Control 1 Y",-.15f,-1.f,2.f},
      {"control2X","Control 2 X",.65f,-1.f,2.f},
      {"control2Y","Control 2 Y",1.15f,-1.f,2.f},
      {"endX","End X",.88f,0.f,1.f}, {"endY","End Y",.35f,0.f,1.f}}};
  std::array<float, controls_.size()> values_ = [] {
    std::array<float, controls_.size()> values{};
    for (std::size_t i = 0; i < controls_.size(); ++i)
      values[i] = controls_[i].initial;
    return values;
  }();

  void sync() {
    auto cpu = ArtifactCore::makeShared<NeonIgnitionCPU>();
    cpu->progress = values_[0];
    cpu->width = values_[1];
    cpu->intensity = values_[2];
    std::copy_n(values_.begin() + 3, cpu->color.size(), cpu->color.begin());
    std::copy_n(values_.begin() + 6, cpu->path.size(), cpu->path.begin());
    setCPUImpl(cpu);
  }
};

class SplitColorShadowCPU final : public ArtifactEffectImplBase {
public:
  static constexpr int maxDistance = 32;
  int distance = 18;
  float opacity = .65f;
  float rotation = 0.f;

  void applyCPU(const ImageF32x4RGBAWithCache& src,
                ImageF32x4RGBAWithCache& dst) override {
    const int width = src.width(), height = src.height();
    const auto* input = src.image().rgba32fData();
    const int length = static_cast<int>(std::lround(
        distance * std::clamp(context_.resolutionScale, 0.f, 1.f)));
    if (!input || width <= 0 || height <= 0 || length == 0 || opacity == 0) {
      dst = src;
      return;
    }
    dst = src.DeepCopy();
    auto* output = dst.image().rgba32fData();
    if (!output) {
      dst = src;
      return;
    }
    constexpr int directions[][2] = {{-1, 1}, {1, 1}, {0, 1}};
    const float radians = rotation * .017453292519943295f;
    const float sine = std::sin(radians), cosine = std::cos(radians);
    struct Offset { int x, y; };
    std::array<std::array<Offset, maxDistance>, 3> offsets{};
    for (int layer = 0; layer < 3; ++layer) {
      const float dx = directions[layer][0]*cosine - directions[layer][1]*sine;
      const float dy = directions[layer][0]*sine + directions[layer][1]*cosine;
      for (int step = 1; step <= length; ++step) {
        offsets[layer][step - 1] = {int(std::lround(dx*step)),
                                    int(std::lround(dy*step))};
      }
    }
    constexpr float colors[][3] = {{1.f, .04f, .03f}, {.04f, .19f, 1.f},
                                   {1.f, .78f, .03f}};
    auto offset = [&](int x, int y) { return (std::size_t(y) * width + x) * 4; };
    Parallel::ForPixels(0, height, width, height, [&](int y) {
      for (int x = 0; x < width; ++x) {
        const auto* face = input + offset(x, y);
        if (face[3] >= 1.f)
          continue;
        float ink[3]{}, alpha = 0.f;
        for (int layer = 0; layer < 3; ++layer) {
          float coverage = 0.f;
          for (int step = 0; step < length; ++step) {
            const auto shift = offsets[layer][step];
            const int sx = x - shift.x, sy = y - shift.y;
            if (sy < 0 || sy >= height || sx < 0 || sx >= width)
              break;
            coverage = std::max(coverage, input[offset(sx, sy) + 3]);
          }
          const float weight = std::min(coverage, 1.f) * opacity;
          for (int channel = 0; channel < 3; ++channel)
            ink[channel] += colors[layer][channel] * weight;
          alpha += weight * (1.f - alpha);
        }
        if (alpha == 0.f)
          continue;
        auto* pixel = output + offset(x, y);
        const float faceAlpha = std::clamp(face[3], 0.f, 1.f);
        pixel[3] = faceAlpha + alpha * (1.f - faceAlpha);
        for (int channel = 0; channel < 3; ++channel)
          pixel[channel] = (face[channel] * faceAlpha +
                            ink[channel] * (1.f - faceAlpha)) / pixel[3];
      }
    });
  }
};

class SplitColorShadowEffect final : public ArtifactAbstractEffect {
public:
  SplitColorShadowEffect() {
    setPipelineStage(EffectPipelineStage::Rasterizer);
    sync();
  }
  bool supportsGPU() const override { return false; }

  std::vector<AbstractProperty> getProperties() const override {
    std::vector<AbstractProperty> properties;
    auto& distance = properties.emplace_back();
    distance.setName(QStringLiteral("distance"));
    distance.setDisplayLabel(QStringLiteral("Shadow Length"));
    distance.setType(PropertyType::Integer);
    distance.setValue(distance_);
    distance.setDefaultValue(18);
    distance.setHardRange(0, 32);
    auto& opacity = properties.emplace_back();
    opacity.setName(QStringLiteral("opacity"));
    opacity.setDisplayLabel(QStringLiteral("Shadow Opacity"));
    opacity.setType(PropertyType::Float);
    opacity.setValue(opacity_);
    opacity.setDefaultValue(.65f);
    opacity.setHardRange(0.f, 1.f);
    auto& rotation = properties.emplace_back();
    rotation.setName(QStringLiteral("rotation"));
    rotation.setDisplayLabel(QStringLiteral("Shadow Rotation (Degrees)"));
    rotation.setType(PropertyType::Float);
    rotation.setValue(rotation_);
    rotation.setDefaultValue(0.f);
    rotation.setHardRange(-180.f, 180.f);
    return properties;
  }

  void setPropertyValue(const UniString& name, const QVariant& value) override {
    bool ok = false;
    const auto key = name.toQString();
    if (key == QStringLiteral("distance")) {
      const int number = value.toInt(&ok);
      if (!ok)
        return;
      distance_ = std::clamp(number, 0, 32);
    } else if (key == QStringLiteral("opacity")) {
      const float number = value.toFloat(&ok);
      if (!ok || !std::isfinite(number))
        return;
      opacity_ = std::clamp(number, 0.f, 1.f);
    } else if (key == QStringLiteral("rotation")) {
      const float number = value.toFloat(&ok);
      if (!ok || !std::isfinite(number))
        return;
      rotation_ = std::clamp(number, -180.f, 180.f);
    } else {
      return;
    }
    sync();
  }

private:
  int distance_ = 18;
  float opacity_ = .65f;
  float rotation_ = 0.f;

  void sync() {
    auto cpu = ArtifactCore::makeShared<SplitColorShadowCPU>();
    cpu->distance = distance_;
    cpu->opacity = opacity_;
    cpu->rotation = rotation_;
    setCPUImpl(cpu);
  }
};

class PaperCutoutCPU final : public ArtifactEffectImplBase {
public:
  int colors = 3, thickness = 4, shadowX = 7, shadowY = 8;

  void applyCPU(const ImageF32x4RGBAWithCache& src,
                ImageF32x4RGBAWithCache& dst) override {
    using RGB = std::array<float, 3>;
    constexpr std::array<RGB, 5> palette{{
        {{1.f, .49f, .24f}}, {{.14f, .44f, .41f}}, {{1.f, .92f, .74f}},
        {{.20f, .13f, .27f}}, {{.58f, .64f, .84f}}}};
    const int width = src.width(), height = src.height();
    const auto* input = src.image().rgba32fData();
    if (!input || width <= 0 || height <= 0) {
      dst = src;
      return;
    }
    dst = src.DeepCopy();
    auto* output = dst.image().rgba32fData();
    if (!output) {
      dst = src;
      return;
    }
    auto classify = [&](int x, int y, int& label) {
      label = -1;
      if (x < 0 || y < 0 || x >= width || y >= height)
        return 0.f;
      const auto* pixel = input + (std::size_t(y) * width + x) * 4;
      if (!(pixel[3] > 0))
        return 0.f;
      float best = 0.f;
      for (int index = 0; index < colors; ++index) {
        float error = 0.f;
        for (int channel = 0; channel < 3; ++channel) {
          const float delta = pixel[channel] - palette[index][channel];
          error += delta * delta;
        }
        if (index == 0 || error < best) {
          best = error;
          label = index;
        }
      }
      return std::min(pixel[3], 1.f);
    };
    auto backing = [&](int x, int y, int& label) {
      float alpha = classify(x, y, label);
      if (!alpha)
        return 0.f;
      constexpr int offsets[][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      for (const auto& offset : offsets) {
        int neighbor;
        const float support = classify(x + offset[0], y + offset[1], neighbor);
        if (neighbor != label)
          return 0.f;
        alpha = std::min(alpha, support);
      }
      return alpha;
    };
    const float scale = std::clamp(context_.resolutionScale, 0.f, 1.f);
    const int depth = static_cast<int>(std::lround(thickness * scale));
    const int dx = static_cast<int>(std::lround(shadowX * scale));
    const int dy = static_cast<int>(std::lround(shadowY * scale));
    Parallel::ForPixels(0, height, width, height, [&](int y) {
      for (int x = 0; x < width; ++x) {
        int face;
        const float faceAlpha = classify(x, y, face);
        auto* pixel = output + (std::size_t(y) * width + x) * 4;
        std::fill_n(pixel, 4, 0.f);
        auto over = [&](const RGB& color, float alpha, float shade) {
          for (int channel = 0; channel < 3; ++channel)
            pixel[channel] = color[channel] * shade * alpha +
                             pixel[channel] * (1.f - alpha);
          pixel[3] = alpha + pixel[3] * (1.f - alpha);
        };
        std::array<float, 5> edges{};
        int shadow = -1;
        float shadowAlpha = 0.f;
        if (depth > 0) {
          shadowAlpha = backing(x - dx, y - dy, shadow);
          for (int step = 1; step <= depth; ++step) {
            int label;
            const float alpha = backing(x, y - step, label);
            if (alpha > 0)
              edges[label] = std::max(edges[label], alpha);
          }
        }
        for (int index = 0; index < colors; ++index) {
          if (index == shadow)
            over(palette[index], shadowAlpha * .32f, 0.f);
          if (edges[index] > 0)
            over(palette[index], edges[index], .65f);
          if (index == face)
            over(palette[index], faceAlpha, 1.f);
        }
        if (pixel[3] > 0)
          for (int channel = 0; channel < 3; ++channel)
            pixel[channel] /= pixel[3];
      }
    });
  }
};

class PaperCutoutEffect final : public ArtifactAbstractEffect {
public:
  PaperCutoutEffect() {
    setPipelineStage(EffectPipelineStage::Rasterizer);
    sync();
  }
  bool supportsGPU() const override { return false; }

  std::vector<AbstractProperty> getProperties() const override {
    std::vector<AbstractProperty> properties;
    auto add = [&](const char* name, const char* label, int value,
                   int initial, int min, int max) {
      auto& property = properties.emplace_back();
      property.setName(QString::fromLatin1(name));
      property.setDisplayLabel(QString::fromLatin1(label));
      property.setType(PropertyType::Integer);
      property.setValue(value);
      property.setDefaultValue(initial);
      property.setHardRange(min, max);
    };
    add("colors", "Paper Colors", colors_, 3, 3, 5);
    add("thickness", "Paper Thickness", thickness_, 4, 0, 8);
    add("shadowX", "Shadow Horizontal", shadowX_, 7, -32, 32);
    add("shadowY", "Shadow Vertical", shadowY_, 8, -32, 32);
    return properties;
  }
  void setPropertyValue(const UniString& name, const QVariant& value) override {
    bool ok = false;
    const int number = value.toInt(&ok);
    if (!ok)
      return;
    const auto key = name.toQString();
    if (key == QStringLiteral("colors"))
      colors_ = std::clamp(number, 3, 5);
    else if (key == QStringLiteral("thickness"))
      thickness_ = std::clamp(number, 0, 8);
    else if (key == QStringLiteral("shadowX"))
      shadowX_ = std::clamp(number, -32, 32);
    else if (key == QStringLiteral("shadowY"))
      shadowY_ = std::clamp(number, -32, 32);
    else
      return;
    sync();
  }

private:
  int colors_ = 3, thickness_ = 4, shadowX_ = 7, shadowY_ = 8;

  void sync() {
    auto cpu = ArtifactCore::makeShared<PaperCutoutCPU>();
    cpu->colors = colors_;
    cpu->thickness = thickness_;
    cpu->shadowX = shadowX_;
    cpu->shadowY = shadowY_;
    setCPUImpl(cpu);
  }
};

class TimeMosaicCPU final : public ArtifactEffectImplBase {
public:
  int rows = 3, columns = 3, delay = 1, order = 0;

  void applyCPU(const ImageF32x4RGBAWithCache& src,
                ImageF32x4RGBAWithCache& dst) override {
    const int width = src.width(), height = src.height();
    if (!context_.sampler || delay == 0 || width < columns || height < rows ||
        !src.image().rgba32fData()) {
      dst = src;
      return;
    }
    dst = src.DeepCopy();
    auto* output = dst.image().rgba32fData();
    if (!output) {
      dst = src;
      return;
    }
    // Visit tiles in delay order, so repeated requests for frame zero share
    // one sampled image and no per-tile history needs to be retained.
    std::int64_t previousTarget = -1;
    ImageF32x4RGBAWithCache sampled;
    for (int index = 1; index < rows * columns; ++index) {
      const int row = order == 1 ? index % rows : index / columns;
      int column = order == 1 ? index / rows : index % columns;
      if (order == 2 && row % 2)
        column = columns - 1 - column;
      const auto target = std::max<std::int64_t>(
          0, context_.compositionFrame - std::int64_t(index) * delay);
      if (target == context_.compositionFrame)
        continue;
      if (target != previousTarget) {
        if (!context_.sampler->sampleCurrentLayerFrame(target, sampled) ||
            sampled.width() != width || sampled.height() != height ||
            !sampled.image().rgba32fData()) {
          dst = src;
          return;
        }
        previousTarget = target;
      }
      const auto* input = sampled.image().rgba32fData();
      const int x0 = column * width / columns;
      const int x1 = (column + 1) * width / columns;
      const int y0 = row * height / rows;
      const int y1 = (row + 1) * height / rows;
      for (int y = y0; y < y1; ++y) {
        const auto offset = (static_cast<std::size_t>(y) * width + x0) * 4;
        std::memcpy(output + offset, input + offset,
                    static_cast<std::size_t>(x1 - x0) * 4 * sizeof(float));
      }
    }
  }
};

class TimeMosaicEffect final : public ArtifactAbstractEffect {
public:
  TimeMosaicEffect() {
    setPipelineStage(EffectPipelineStage::Rasterizer);
    sync();
  }
  bool supportsGPU() const override { return false; }

  std::vector<AbstractProperty> getProperties() const override {
    std::vector<AbstractProperty> properties;
    auto add = [&](const char* name, int value, int initial, int min, int max) {
      AbstractProperty property;
      property.setName(QString::fromLatin1(name));
      property.setType(PropertyType::Float);
      property.setValue(QVariant(double(value)));
      property.setDefaultValue(QVariant(double(initial)));
      property.setMinValue(QVariant(double(min)));
      property.setMaxValue(QVariant(double(max)));
      properties.push_back(std::move(property));
    };
    add("rows", rows_, 3, 1, 8);
    add("columns", columns_, 3, 1, 8);
    add("delayFrames", delay_, 1, 0, 30);
    add("order", order_, 0, 0, 2);
    return properties;
  }

  void setPropertyValue(const UniString& name, const QVariant& value) override {
    const auto key = name.toQString();
    bool ok = false;
    const int number = value.toInt(&ok);
    if (!ok)
      return;
    if (key == QStringLiteral("rows"))
      rows_ = std::clamp(number, 1, 8);
    else if (key == QStringLiteral("columns"))
      columns_ = std::clamp(number, 1, 8);
    else if (key == QStringLiteral("delayFrames"))
      delay_ = std::clamp(number, 0, 30);
    else if (key == QStringLiteral("order"))
      order_ = std::clamp(number, 0, 2);
    else
      return;
    sync();
  }

private:
  int rows_ = 3, columns_ = 3, delay_ = 1, order_ = 0;

  void sync() {
    auto cpu = ArtifactCore::makeShared<TimeMosaicCPU>();
    cpu->rows = rows_;
    cpu->columns = columns_;
    cpu->delay = delay_;
    cpu->order = order_;
    setCPUImpl(cpu);
  }
};

template <typename Predicate>
bool pushUndoCommandAndVerify(std::unique_ptr<UndoCommand> command,
                              Predicate&& predicate) {
  auto *undo = UndoManager::instance();
  if (!undo || !command || !command->canSerialize() ||
      command->estimatedMemoryBytes() > undo->budget().maxSingleEntryBytes) {
    return false;
  }
  const size_t undoCountBefore = undo->undoCount();
  if (!undo->push(std::move(command))) {
    return false;
  }
  const bool applied = predicate();
  if (!applied && undo->undoCount() == undoCountBefore + 1) {
    undo->undo();
  }
  return applied;
}

QString stripDuplicateSuffix(const QString &effectId) {
  QString base = effectId.trimmed();
  while (true) {
    if (base.endsWith(QStringLiteral("__copy"))) {
      base.chop(QStringLiteral("__copy").size());
      continue;
    }

    const int copyPos = base.lastIndexOf(QStringLiteral("__copy"));
    if (copyPos >= 0) {
      const QString copyTail = base.mid(copyPos + QStringLiteral("__copy").size());
      const bool hasNumericSuffix =
          !copyTail.isEmpty() &&
          std::all_of(copyTail.begin(), copyTail.end(), [](const QChar ch) {
            return ch.isDigit();
          });
      if (hasNumericSuffix) {
        base = base.left(copyPos);
        continue;
      }
    }

    const int dashPos = base.lastIndexOf(QLatin1Char('-'));
    if (dashPos >= 0) {
      const QString dashTail = base.mid(dashPos + 1);
      const bool hasNumericSuffix =
          !dashTail.isEmpty() &&
          std::all_of(dashTail.begin(), dashTail.end(), [](const QChar ch) {
            return ch.isDigit();
          });
      if (hasNumericSuffix) {
        base = base.left(dashPos);
        continue;
      }
    }

    break;
  }
  return base;
}

bool modulationSnapshotsEqual(
    const ArtifactCore::Audio::Modulation::ModulationRouterSnapshot& left,
    const ArtifactCore::Audio::Modulation::ModulationRouterSnapshot& right) {
  if (left.smoothingTime != right.smoothingTime ||
      left.sources.size() != right.sources.size() ||
      left.assignments.size() != right.assignments.size()) {
    return false;
  }
  for (size_t i = 0; i < left.sources.size(); ++i) {
    const auto& a = left.sources[i];
    const auto& b = right.sources[i];
    if (a.id != b.id || a.type != b.type || a.waveform != b.waveform ||
        a.frequency != b.frequency || a.phaseOffset != b.phaseOffset ||
        a.pulseWidth != b.pulseWidth || a.attack != b.attack ||
        a.decay != b.decay || a.sustain != b.sustain ||
        a.release != b.release || a.rate != b.rate ||
        a.smoothing != b.smoothing || a.seed != b.seed ||
        a.macroValue != b.macroValue || a.unipolar != b.unipolar) {
      return false;
    }
  }
  for (size_t i = 0; i < left.assignments.size(); ++i) {
    const auto& a = left.assignments[i];
    const auto& b = right.assignments[i];
    if (a.sourceId != b.sourceId || a.targetId != b.targetId ||
        a.targetPath != b.targetPath || a.depth != b.depth ||
        a.enabled != b.enabled || a.mode != b.mode) {
      return false;
    }
  }
  return true;
}
} // namespace

W_OBJECT_IMPL(ArtifactEffectService)

 class ArtifactEffectService::Impl
 {
 public:
  ArtifactGlobalEffectManager* effectManager_ = nullptr;

  Impl() {
   effectManager_ = ArtifactGlobalEffectManager::effectManager();
  }
  ~Impl() = default;
 };

 ArtifactEffectService::ArtifactEffectService(QObject* parent)
  : QObject(parent), impl_(new Impl())
 {
 }

 ArtifactEffectService::~ArtifactEffectService()
 {
  delete impl_;
 }

 ArtifactEffectService* ArtifactEffectService::instance()
 {
  static ArtifactEffectService svc;
  return &svc;
 }

 std::unique_ptr<ArtifactAbstractEffect> ArtifactEffectService::createEffect(const EffectID& id) const
 {
  const QString effectId = id.toString();
  if (effectId == QStringLiteral("surfacefx")) {
   return std::make_unique<SurfaceFXEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.shadowhighlight")) {
   return std::make_unique<ShadowHighlightEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colorwheels")) {
   return std::make_unique<ColorWheelsEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.curves")) {
   return std::make_unique<CurvesEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.brightness")) {
   auto effect = std::make_unique<BrightnessEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Brightness / Contrast"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.hsl")) {
   auto effect = std::make_unique<HueAndSaturation>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Hue / Saturation"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.exposure")) {
   auto effect = std::make_unique<ExposureEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Exposure"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.grayscale")) {
   auto effect = std::make_unique<GrayscaleEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Grayscale"));
   return effect;
  }
  if (effectId == QStringLiteral("brightness")) {
   auto effect = std::make_unique<BrightnessEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Brightness / Contrast"));
   return effect;
  }
  if (effectId == QStringLiteral("hue_saturation")) {
   auto effect = std::make_unique<HueAndSaturation>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Hue / Saturation"));
   return effect;
  }
  if (effectId == QStringLiteral("exposure")) {
   auto effect = std::make_unique<ExposureEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Exposure"));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.tint")) {
   auto effect = std::make_unique<WhiteBalanceEffect>();
   effect->setDisplayName(UniString("Tint"));
   effect->setEffectID(UniString::fromQString(effectId));
   return effect;
  }
  if (effectId == QStringLiteral("effect.colorcorrection.photofilter")) {
   return std::make_unique<PhotoFilterEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.gradientramp")) {
   return std::make_unique<GradientRampEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.fill")) {
   return std::make_unique<FillEffect>();
  }
  if (effectId == QStringLiteral("effect.layerstyle.coloroverlay")) {
   auto effect = std::make_unique<FillEffect>();
   effect->setDisplayName(UniString("Color Overlay"));
   effect->setEffectID(UniString::fromQString(effectId));
   return effect;
  }
  if (effectId == QStringLiteral("effect.layerstyle.gradientoverlay")) {
   auto effect = std::make_unique<GradientRampEffect>();
   effect->setDisplayName(UniString("Gradient Overlay"));
   effect->setEffectID(UniString::fromQString(effectId));
   return effect;
  }
  if (effectId == QStringLiteral("effect.layerstyle.patternoverlay")) {
   return std::make_unique<PatternOverlayEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.tritone")) {
   return std::make_unique<TritoneEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colorama")) {
   return std::make_unique<ColoramaEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colorbalance")) {
   return std::make_unique<ColorBalanceEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.levels")) {
   return std::make_unique<LevelsEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.channelmixer")) {
   return std::make_unique<ChannelMixerEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.selectivecolor")) {
   return std::make_unique<SelectiveColorEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.vibrance") ||
      effectId == QStringLiteral("vibrance")) {
   return std::make_unique<VibranceEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.posterize")) {
   return std::make_unique<PosterizeEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.contour_poster")) {
   return std::make_unique<ExperimentalContourPosterEffect>();
  }
  if (effectId == QStringLiteral("effect.surface.memory")) {
   return std::make_unique<SurfaceMemoryEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.threshold") ||
      effectId == QStringLiteral("threshold")) {
   return std::make_unique<ThresholdEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.colortint") ||
      effectId == QStringLiteral("colortint")) {
   return std::make_unique<ColorTintEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.lut") ||
      effectId == QStringLiteral("lut")) {
   return std::make_unique<LUTEffect>();
  }
  if (effectId == QStringLiteral("effect.colorcorrection.blackandwhite") ||
      effectId == QStringLiteral("blackandwhite")) {
   return std::make_unique<BlackAndWhiteEffect>();
  }
  if (effectId == QStringLiteral("chroma_key")) {
   auto effect = std::make_unique<ChromaKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chroma Key"));
   return effect;
  }
  if (effectId == QStringLiteral("Effect.Keying.ChromaKey")) {
   auto effect = std::make_unique<ChromaKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chroma Key"));
   return effect;
  }
  if (effectId == QStringLiteral("luma_key") ||
      effectId == QStringLiteral("Effect.Keying.LumaKey")) {
   auto effect = std::make_unique<LumaKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Luma Key"));
   return effect;
  }
  if (effectId == QStringLiteral("difference_key") ||
      effectId == QStringLiteral("Effect.Keying.DifferenceKey")) {
    auto effect = std::make_unique<DifferenceKeyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Difference Key"));
    return effect;
  }
  if (effectId == QStringLiteral("inpaint") ||
      effectId == QStringLiteral("effect.keying.inpaint")) {
    auto effect = std::make_unique<ArtifactInpaintEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("Inpaint / Content-Aware Fill"));
    return effect;
  }
  if (effectId == QStringLiteral("difference_matte") ||
      effectId == QStringLiteral("Effect.Rasterizer.DifferenceMatte")) {
    auto effect = std::make_unique<DifferenceMatteEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("Difference Matte"));
    return effect;
  }
  if (effectId == QStringLiteral("ibk_keyer") ||
      effectId == QStringLiteral("Effect.Keying.IBKKeyer")) {
    auto effect = std::make_unique<IBKKeyerEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("IBK Keyer"));
    return effect;
  }
  if (effectId == QStringLiteral("effect.blur.gaussian")) {
   auto effect = std::make_unique<GaussianBlur>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Gaussian Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("drop_shadow")) {
   auto effect = std::make_unique<DropShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Drop Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("inner_shadow")) {
   auto effect = std::make_unique<InnerShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Inner Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("stroke")) {
   auto effect = std::make_unique<StrokeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Stroke"));
   return effect;
  }
  if (effectId == QStringLiteral("satin")) {
   auto effect = std::make_unique<SatinEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Satin"));
   return effect;
  }
  if (effectId == QStringLiteral("echo") ||
      effectId == QStringLiteral("Effect.Rasterizer.Echo")) {
   auto effect = std::make_unique<EchoEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Echo / Afterimage"));
   return effect;
  }
  if (effectId == QStringLiteral("ghost") ||
      effectId == QStringLiteral("Effect.Rasterizer.Ghost")) {
   auto effect = std::make_unique<GhostEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Ghost"));
   return effect;
  }
  if (effectId == QStringLiteral("feedback") ||
      effectId == QStringLiteral("Effect.Rasterizer.Feedback")) {
   auto effect = std::make_unique<FeedbackEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Feedback"));
   return effect;
  }
  if (effectId == QStringLiteral("frame_accumulation") ||
      effectId == QStringLiteral("Effect.Rasterizer.FrameAccumulation")) {
   auto effect = std::make_unique<FrameAccumulationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Frame Accumulation"));
   return effect;
  }
  if (effectId == QStringLiteral("frame_blend") ||
      effectId == QStringLiteral("Effect.Rasterizer.FrameBlend")) {
   auto effect = std::make_unique<FrameBlendEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Frame Blend"));
   return effect;
  }
  if (effectId == QStringLiteral("frame_average") ||
      effectId == QStringLiteral("Effect.Rasterizer.FrameAverage")) {
   auto effect = std::make_unique<FrameAverageEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Frame Average"));
   return effect;
  }
  if (effectId == QStringLiteral("freeze_frame") ||
      effectId == QStringLiteral("Effect.Rasterizer.FreezeFrame")) {
   auto effect = std::make_unique<FreezeFrameEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Freeze Frame"));
   return effect;
  }
  if (effectId == QStringLiteral("temporal_denoise") ||
      effectId == QStringLiteral("Effect.Rasterizer.TemporalDenoise")) {
   auto effect = std::make_unique<TemporalDenoiseEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Temporal Denoise"));
   return effect;
  }
  if (effectId == QStringLiteral("temporal_median") ||
      effectId == QStringLiteral("Effect.Rasterizer.TemporalMedian")) {
   auto effect = std::make_unique<TemporalMedianEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Temporal Median"));
   return effect;
  }
  if (effectId == QStringLiteral("temporal_smear") ||
      effectId == QStringLiteral("Effect.Rasterizer.TemporalSmear")) {
   auto effect = std::make_unique<TemporalSmearEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Temporal Smear"));
   return effect;
  }
  if (effectId == QStringLiteral("time_blur") ||
      effectId == QStringLiteral("Effect.Rasterizer.TimeBlur")) {
   auto effect = std::make_unique<TimeBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("trail_fade") ||
      effectId == QStringLiteral("Effect.Rasterizer.TrailFade")) {
   auto effect = std::make_unique<TrailFadeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Trail Fade"));
   return effect;
  }
  if (effectId == QStringLiteral("chromatic_aberration")) {
   auto effect = std::make_unique<ChromaticAberrationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chromatic Aberration"));
   return effect;
  }
  if (effectId == QStringLiteral("data_mosh")) {
   auto effect = std::make_unique<DataMoshEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Data Mosh"));
   return effect;
  }
   if (effectId == QStringLiteral("deflicker")) {
    auto effect = std::make_unique<DeflickerEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("Deflicker"));
    return effect;
   }
   if (effectId == QStringLiteral("deblink")) {
    auto effect = std::make_unique<DeBlinkEffect>();
    effect->setEffectID(UniString::fromQString(effectId));
    effect->setDisplayName(QStringLiteral("DeBlink"));
    return effect;
   }
  if (effectId == QStringLiteral("light_trails")) {
   auto effect = std::make_unique<LightTrailsEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Light Trails"));
   return effect;
  }
  if (effectId == QStringLiteral("motion_trail")) {
   auto effect = std::make_unique<MotionTrailEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Motion Trail"));
   return effect;
  }
  if (effectId == QStringLiteral("optical_flow_blur")) {
   auto effect = std::make_unique<OpticalFlowBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Optical Flow Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("pixel_sort")) {
   auto effect = std::make_unique<PixelSortEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Pixel Sort"));
   return effect;
  }
  if (effectId == QStringLiteral("posterize_time")) {
   auto effect = std::make_unique<PosterizeTimeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Posterize Time"));
   return effect;
  }
  if (effectId == QStringLiteral("neon_ignition")) {
   auto effect = std::make_unique<NeonIgnitionEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Neon Ignition"));
   return effect;
  }
  if (effectId == QStringLiteral("split_color_shadow")) {
   auto effect = std::make_unique<SplitColorShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Split Color Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("paper_cutout")) {
   auto effect = std::make_unique<PaperCutoutEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Paper Cutout"));
   return effect;
  }
  if (effectId == QStringLiteral("time_mosaic")) {
   auto effect = std::make_unique<TimeMosaicEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Mosaic"));
   return effect;
  }
  if (effectId == QStringLiteral("slit_scan")) {
   auto effect = std::make_unique<SlitScanEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Slit Scan"));
   return effect;
  }
  if (effectId == QStringLiteral("strobe")) {
   auto effect = std::make_unique<StrobeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Strobe"));
   return effect;
  }
  if (effectId == QStringLiteral("time_warp")) {
   auto effect = std::make_unique<TimeWarpEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Warp"));
   return effect;
  }
  if (effectId == QStringLiteral("vector_blur")) {
   auto effect = std::make_unique<VectorBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Vector Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("glow")) {
   auto effect = std::make_unique<GlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("still_light_leak") ||
      effectId == QStringLiteral("light_leak")) {
   auto effect = std::make_unique<StillLightLeakEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("still_light_leak")));
   effect->setDisplayName(QStringLiteral("Still Light Leak"));
   return effect;
  }
  if (effectId == QStringLiteral("edge_bloom") ||
      effectId == QStringLiteral("effect.glow.edgebloom")) {
   auto effect = std::make_unique<EdgeBloomEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Edge Bloom"));
   return effect;
  }
  if (effectId == QStringLiteral("chromatic_glow") ||
      effectId == QStringLiteral("effect.glow.chromatic")) {
   auto effect = std::make_unique<ChromaticGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chromatic Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("reactive_glow") ||
      effectId == QStringLiteral("effect.glow.reactive")) {
   auto effect = std::make_unique<ReactiveGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Reactive Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("liquid_glow") ||
      effectId == QStringLiteral("effect.glow.liquid")) {
   auto effect = std::make_unique<LiquidGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Liquid Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("residual_glow") ||
      effectId == QStringLiteral("effect.glow.residual")) {
   auto effect = std::make_unique<ResidualGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Residual Glow"));
   return effect;
  }
  if (effectId == QStringLiteral("blur")) {
   auto effect = std::make_unique<BlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("wave")) {
   auto effect = std::make_unique<WaveEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Wave"));
   return effect;
  }
  if (effectId == QStringLiteral("spherize")) {
   auto effect = std::make_unique<SpherizeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Spherize"));
   return effect;
  }
  if (effectId == QStringLiteral("ripple")) {
   auto effect = std::make_unique<RippleEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Ripple"));
   return effect;
  }
  if (effectId == QStringLiteral("magnify")) {
   auto effect = std::make_unique<MagnifyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Magnify"));
   return effect;
  }
  if (effectId == QStringLiteral("pinch_bulge")) {
   auto effect = std::make_unique<PinchBulgeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Pinch / Bulge"));
   return effect;
  }
  if (effectId == QStringLiteral("polar_coordinates")) {
   auto effect = std::make_unique<PolarCoordinatesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Polar Coordinates"));
   return effect;
  }
  if (effectId == QStringLiteral("directional_glow")) {
   auto effect = std::make_unique<DirectionalGlowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Directional Glow / Streaks"));
   return effect;
  }
  if (effectId == QStringLiteral("lift_gamma_gain")) {
   auto effect = std::make_unique<LiftGammaGainEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Lift / Gamma / Gain"));
   return effect;
  }
  if (effectId == QStringLiteral("lens_distortion")) {
   auto effect = std::make_unique<LensDistortionEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Lens Distortion"));
   return effect;
  }
  if (effectId == QStringLiteral("twist")) {
   auto effect = std::make_unique<TwistTransform>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Twist (Geo Transform)"));
   return effect;
  }
  if (effectId == QStringLiteral("bend")) {
   auto effect = std::make_unique<BendTransform>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Bend (Geo Transform)"));
   return effect;
  }
  if (effectId == QStringLiteral("pbr_material")) {
   auto effect = std::make_unique<PBRMaterialEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("PBR Material"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.glitch") ||
      effectId == QStringLiteral("glitch")) {
   auto effect = std::make_unique<ArtifactGlitchEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.glitch")));
   effect->setDisplayName(QStringLiteral("Glitch"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.halftone")) {
   auto effect = std::make_unique<ArtifactHalftoneEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Halftone"));
   return effect;
  }
  if (effectId == QStringLiteral("halftone")) {
   auto effect = std::make_unique<ArtifactHalftoneEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Halftone"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.old_tv") ||
      effectId == QStringLiteral("old_tv")) {
   auto effect = std::make_unique<ArtifactOldTVEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.old_tv")));
   effect->setDisplayName(QStringLiteral("Old TV"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.pixel_sort_pro")) {
   return std::make_unique<PixelSortProEffect>();
  }
  if (effectId == QStringLiteral("builtin.optical_glow")) {
   return std::make_unique<OpticalGlowEffect>();
  }
  if (effectId == QStringLiteral("builtin.film_grunge")) {
   return std::make_unique<ArtifactFilmGrungeEffect>();
  }
  if (effectId == QStringLiteral("builtin.heatwave")) {
   return std::make_unique<ArtifactHeatwaveEffect>();
  }
  if (effectId == QStringLiteral("builtin.cinematic_lens_flare")) {
   return std::make_unique<ArtifactCinematicLensFlareEffect>();
  }
  if (effectId == QStringLiteral("builtin.volumetric_shine")) {
   return std::make_unique<VolumetricShineEffect>();
  }
  if (effectId == QStringLiteral("builtin.glint_star_filter")) {
   return std::make_unique<GlintStarFilterEffect>();
  }
  if (effectId == QStringLiteral("builtin.magic_sharp")) {
   return std::make_unique<MagicSharpEffect>();
  }
  if (effectId == QStringLiteral("builtin.depth_bokeh")) {
   return std::make_unique<DepthBokehEffect>();
  }
  if (effectId == QStringLiteral("builtin.texturize_motion")) {
   return std::make_unique<ArtifactTexturizeMotionEffect>();
  }
  if (effectId == QStringLiteral("builtin.deband")) {
   return std::make_unique<ArtifactDebandEffect>();
  }
  if (effectId == QStringLiteral("builtin.deblock")) {
   return std::make_unique<ArtifactDeblockEffect>();
  }
  if (effectId == QStringLiteral("builtin.beauty_studio")) {
   return std::make_unique<ArtifactBeautyStudioEffect>();
  }
  if (effectId == QStringLiteral("builtin.energy_zap")) {
   return std::make_unique<ArtifactEnergyZapEffect>();
  }
  if (effectId == QStringLiteral("builtin.light_wrap_pro")) {
   return std::make_unique<ArtifactLightWrapProEffect>();
  }
  if (effectId == QStringLiteral("builtin.match_grain")) {
   return std::make_unique<ArtifactMatchGrainEffect>();
  }
  if (effectId == QStringLiteral("builtin.wire_object_remover")) {
   return std::make_unique<ArtifactWireObjectRemoverEffect>();
  }
  if (effectId == QStringLiteral("builtin.depth_relight")) {
   return std::make_unique<ArtifactDepthRelightEffect>();
  }
  if (effectId == QStringLiteral("builtin.matte_refine")) {
   return std::make_unique<ArtifactMatteRefineEffect>();
  }
  if (effectId == QStringLiteral("builtin.spill_killer_pro")) {
   return std::make_unique<ArtifactSpillKillerProEffect>();
  }
  if (effectId == QStringLiteral("builtin.pixel_dust_fixer")) {
   return std::make_unique<ArtifactPixelDustFixerEffect>();
  }
  if (effectId == QStringLiteral("builtin.reflection_composer")) {
   return std::make_unique<ArtifactReflectionComposerEffect>();
  }
  if (effectId == QStringLiteral("builtin.lens_profile_matcher")) {
   return std::make_unique<ArtifactLensProfileMatcherEffect>();
  }
  if (effectId == QStringLiteral("builtin.atmospheric_depth")) {
   return std::make_unique<ArtifactAtmosphericDepthEffect>();
  }
  if (effectId == QStringLiteral("builtin.edge_color_composite")) {
   return std::make_unique<ArtifactEdgeColorCompositeEffect>();
  }
  if (effectId == QStringLiteral("builtin.edge_echo")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "EdgeEcho", "builtin.edge_echo", "Edge Echo");
  }
  if (effectId == QStringLiteral("builtin.pigment_separation")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "PigmentSeparation", "builtin.pigment_separation", "Pigment Separation");
  }
  if (effectId == QStringLiteral("builtin.light_pressure")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "LightPressure", "builtin.light_pressure", "Light Pressure");
  }
  if (effectId == QStringLiteral("builtin.surface_memory")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "SurfaceMemory", "builtin.surface_memory", "Surface Memory");
  }
  if (effectId == QStringLiteral("builtin.depth_melt")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "DepthMelt", "builtin.depth_melt", "Depth Melt");
  }
  if (effectId == QStringLiteral("sharpen")) {
   auto effect = std::make_unique<SharpenEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Sharpen"));
   return effect;
  }
  if (effectId == QStringLiteral("find_edges")) {
   auto effect = std::make_unique<FindEdgesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Find Edges"));
   return effect;
  }
  if (effectId == QStringLiteral("radial_blur")) {
   auto effect = std::make_unique<RadialBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Radial Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("add_noise")) {
   auto effect = std::make_unique<AddNoiseEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Add Noise"));
   return effect;
  }
  if (effectId == QStringLiteral("radial_shadow")) {
   auto effect = std::make_unique<RadialShadowEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Radial Shadow"));
   return effect;
  }
  if (effectId == QStringLiteral("optics_compensation")) {
   auto effect = std::make_unique<OpticsCompensationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Optics Compensation"));
   return effect;
  }
  if (effectId == QStringLiteral("mosaic")) {
   auto effect = std::make_unique<MosaicEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Mosaic"));
   return effect;
  }
  if (effectId == QStringLiteral("auto_mosaic") ||
      effectId == QStringLiteral("Effect.AutoMosaic")) {
   auto effect = std::make_unique<AutoMosaicEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Auto Mosaic"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.corner_pin") ||
      effectId == QStringLiteral("corner_pin")) {
   auto effect = std::make_unique<ArtifactCornerPinEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Corner Pin"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.pixelate") ||
      effectId == QStringLiteral("pixelate")) {
   auto effect = std::make_unique<MosaicEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.pixelate")));
   effect->setDisplayName(QStringLiteral("Pixelate"));
   return effect;
  }
  if (effectId == QStringLiteral("builtin.posterize") ||
      effectId == QStringLiteral("posterize")) {
   auto effect = std::make_unique<CurvesEffect>();
   effect->setPreset(5);
   effect->setEffectID(UniString::fromQString(QStringLiteral("builtin.posterize")));
   effect->setDisplayName(QStringLiteral("Posterize"));
   return effect;
  }
  if (effectId == QStringLiteral("turbulent_displace")) {
   auto effect = std::make_unique<TurbulentDisplaceEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Turbulent Displace"));
   return effect;
  }
  if (effectId == QStringLiteral("burn_away")) {
   auto effect = std::make_unique<BurnAwayEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Burn Away"));
   return effect;
  }
  if (effectId == QStringLiteral("bevel")) {
   auto effect = std::make_unique<BevelEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Bevel"));
   return effect;
  }
  if (effectId == QStringLiteral("linear_wipe")) {
   auto effect = std::make_unique<LinearWipeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Linear Wipe"));
   return effect;
  }
  if (effectId == QStringLiteral("displacement_map") ||
      effectId == QStringLiteral("effect.distort.displacementmap")) {
   auto effect = std::make_unique<DisplacementMapEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Displacement Map"));
   return effect;
  }
  if (effectId == QStringLiteral("image_morph") ||
      effectId == QStringLiteral("effect.distort.imagemorph")) {
   auto effect = std::make_unique<ImageMorphEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Image Morph"));
   return effect;
  }
  if (effectId == QStringLiteral("screen_shake") ||
      effectId == QStringLiteral("effect.distort.screenshake")) {
   auto effect = std::make_unique<ScreenShakeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Screen Shake"));
   return effect;
  }
  if (effectId == QStringLiteral("rim_light") ||
      effectId == QStringLiteral("effect.stylize.rimlight")) {
   auto effect = std::make_unique<RimLightEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Rim Light / Edge Light"));
   return effect;
  }
  if (effectId == QStringLiteral("time_displacement") ||
      effectId == QStringLiteral("effect.distort.timedisplacement")) {
   auto effect = std::make_unique<TimeDisplacementEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Time Displacement"));
   return effect;
  }
  if (effectId == QStringLiteral("radio_waves") ||
      effectId == QStringLiteral("effect.generate.radiowaves")) {
   auto effect = std::make_unique<RadioWavesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Radio Waves"));
   return effect;
  }
  if (effectId == QStringLiteral("liquify") ||
      effectId == QStringLiteral("effect.distort.liquify")) {
   auto effect = std::make_unique<LiquifyEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Liquify"));
   return effect;
  }
  if (effectId == QStringLiteral("kaleidoscope") ||
      effectId == QStringLiteral("effect.stylize.kaleidoscope")) {
   auto effect = std::make_unique<KaleidoscopeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Kaleidoscope"));
   return effect;
  }
  if (effectId == QStringLiteral("mirror") ||
      effectId == QStringLiteral("effect.stylize.mirror")) {
   return std::make_unique<ArtifactCoreCreativeEffect>(
       "Mirror", "mirror", "Mirror");
  }
  if (effectId == QStringLiteral("dithering") ||
      effectId == QStringLiteral("effect.stylize.dithering")) {
   auto effect = std::make_unique<DitheringEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Dithering"));
   return effect;
  }
  if (effectId == QStringLiteral("kuwahara") ||
      effectId == QStringLiteral("effect.stylize.kuwahara")) {
   auto effect = std::make_unique<KuwaharaEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Kuwahara"));
   return effect;
  }
  if (effectId == QStringLiteral("anisotropic_flow_blur") ||
      effectId == QStringLiteral("effect.blur.anisotropicflow")) {
   auto effect = std::make_unique<AnisotropicFlowBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Anisotropic Flow Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("vector_flow_glitch") ||
      effectId == QStringLiteral("effect.stylize.vectorflowglitch")) {
   auto effect = std::make_unique<VectorFlowGlitchEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Vector Flow Glitch"));
   return effect;
  }
  if (effectId == QStringLiteral("physical_halation") ||
      effectId == QStringLiteral("effect.glow.physicalhalation")) {
   auto effect = std::make_unique<PhysicalHalationEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Physical Halation"));
   return effect;
  }
  if (effectId == QStringLiteral("reaction_diffusion_blur") ||
      effectId == QStringLiteral("effect.blur.reactiondiffusion")) {
   auto effect = std::make_unique<ReactionDiffusionBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Reaction Diffusion Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("luminescence_caustics") ||
      effectId == QStringLiteral("effect.glow.luminescencecaustics")) {
   auto effect = std::make_unique<LuminescenceCausticsEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Luminescence Caustics"));
   return effect;
  }
  if (effectId == QStringLiteral("aperture_shape_blur") ||
      effectId == QStringLiteral("effect.blur.apertureshape")) {
   auto effect = std::make_unique<ApertureShapeBlurEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Aperture Shape Blur"));
   return effect;
  }
  if (effectId == QStringLiteral("simple_rain") ||
      effectId == QStringLiteral("effect.generate.simplerain")) {
   auto effect = std::make_unique<SimpleRainEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Simple Rain"));
   return effect;
  }
  if (effectId == QStringLiteral("chromatic_relief") ||
      effectId == QStringLiteral("effect.stylize.chromaticrelief")) {
   auto effect = std::make_unique<ChromaticReliefEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Chromatic Relief"));
   return effect;
  }
  if (effectId == QStringLiteral("film_damage") ||
      effectId == QStringLiteral("effect.stylize.filmdamage")) {
   auto effect = std::make_unique<FilmDamageEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Film Damage"));
   return effect;
  }
  if (effectId == QStringLiteral("vhs_tape") ||
      effectId == QStringLiteral("effect.stylize.vhstape")) {
   auto effect = std::make_unique<VHSTapeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("VHS Tape"));
   return effect;
  }
  if (effectId == QStringLiteral("vignette")) {
   auto effect = std::make_unique<VignetteEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Vignette"));
   return effect;
  }
  if (effectId == QStringLiteral("stripes")) {
   auto effect = std::make_unique<StripesEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Stripes"));
   return effect;
  }
  if (effectId == QStringLiteral("voronoi")) {
   auto effect = std::make_unique<VoronoiEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Voronoi"));
   return effect;
  }
  if (effectId == QStringLiteral("bricks")) {
   auto effect = std::make_unique<BricksEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Bricks"));
   return effect;
  }
  if (effectId == QStringLiteral("hex_grid")) {
   auto effect = std::make_unique<HexGridEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Hex Grid"));
   return effect;
  }
  if (effectId == QStringLiteral("edge")) {
   auto effect = std::make_unique<EdgeEffect>();
   effect->setEffectID(UniString::fromQString(effectId));
   effect->setDisplayName(QStringLiteral("Edge"));
   return effect;
  }
  if (effectId == QStringLiteral("invert") ||
      effectId == QStringLiteral("effect.colorcorrection.invert")) {
   auto effect = std::make_unique<InvertEffect>();
   effect->setEffectID(UniString::fromQString(QStringLiteral("effect.colorcorrection.invert")));
   effect->setDisplayName(QStringLiteral("Invert"));
   return effect;
  }
  if (effectId.startsWith(QStringLiteral("ofx."))) {
   const QString pluginId = effectId.mid(QStringLiteral("ofx.").size());
   Artifact::Ofx::ArtifactOfxHost::instance().initialize();
   for (const auto& plugin : Artifact::Ofx::ArtifactOfxHost::instance().getLoadedPlugins()) {
    if (plugin.identifier.toQString().compare(pluginId, Qt::CaseInsensitive) != 0) {
     continue;
    }
    return Artifact::Ofx::makeOfxEffect(plugin);
   }

   auto effect = std::make_unique<ArtifactAbstractEffect>();
   effect->setEffectID(effectId);
   effect->setDisplayName(QStringLiteral("OFX: %1").arg(pluginId));
   FallbackTracker::instance()->record(
       FallbackCategory::Effect,
       FallbackAction::Fallback,
       effectId,
       QStringLiteral("generic-ofx"),
       QStringLiteral("OFX plugin is not loaded; preserving a generic effect envelope"));
   return effect;
  }

  if (!impl_->effectManager_) {
   FallbackTracker::instance()->record(
       FallbackCategory::Effect,
       FallbackAction::Bypass,
       effectId,
       QStringLiteral("none"),
       QStringLiteral("Effect manager is unavailable; effect creation skipped"));
   return nullptr;
  }
  // Delegate to the global effect manager's factory
  if (auto pluginEffect = impl_->effectManager_->factoryByID(id)) {
    return pluginEffect;
  }

  // The legacy global manager does not expose a concrete factory result yet.
  // Keep the requested plugin effect in the layer/effect graph instead of
  // dropping it: the generic effect preserves its ID and property envelope,
  // and can be replaced by a plugin implementation when one is available.
  auto fallback = std::make_unique<ArtifactAbstractEffect>();
  fallback->setEffectID(UniString::fromQString(effectId));
  fallback->setDisplayName(QStringLiteral("Plugin Effect: %1").arg(effectId));
  FallbackTracker::instance()->record(
      FallbackCategory::Effect,
      FallbackAction::Fallback,
      effectId,
      QStringLiteral("generic-effect"),
      QStringLiteral("Effect factory is unavailable; preserving a generic effect envelope"));
  return fallback;
 }

 std::vector<EffectInfo> ArtifactEffectService::availableEffects() const
 {
  // Return known effect types
 std::vector<EffectInfo> effects;
  effects.push_back({EffectID("effect.colorcorrection.brightness"), "Brightness / Contrast"});
  effects.push_back({EffectID("effect.colorcorrection.hsl"), "Hue / Saturation"});
  effects.push_back({EffectID("effect.colorcorrection.exposure"), "Exposure"});
  effects.push_back({EffectID("effect.colorcorrection.grayscale"), "Grayscale"});
  effects.push_back({EffectID("effect.colorcorrection.shadowhighlight"), "Shadow / Highlight"});
  effects.push_back({EffectID("effect.colorcorrection.colorwheels"), "Color Wheels"});
  effects.push_back({EffectID("effect.colorcorrection.curves"), "Curves"});
  effects.push_back({EffectID("effect.colorcorrection.tint"), "Tint"});
  effects.push_back({EffectID("effect.colorcorrection.photofilter"), "Photo Filter"});
  effects.push_back({EffectID("effect.colorcorrection.gradientramp"), "Gradient Ramp"});
  effects.push_back({EffectID("effect.colorcorrection.fill"), "Fill"});
  effects.push_back({EffectID("effect.layerstyle.coloroverlay"), "Color Overlay"});
  effects.push_back({EffectID("effect.layerstyle.gradientoverlay"), "Gradient Overlay"});
  effects.push_back({EffectID("effect.layerstyle.patternoverlay"), "Pattern Overlay"});
  effects.push_back({EffectID("effect.colorcorrection.tritone"), "Tritone"});
  effects.push_back({EffectID("effect.colorcorrection.colorama"), "Colorama"});
  effects.push_back({EffectID("effect.colorcorrection.colorbalance"), "Color Balance"});
  effects.push_back({EffectID("effect.colorcorrection.levels"), "Levels"});
  effects.push_back({EffectID("effect.colorcorrection.channelmixer"), "Channel Mixer"});
  effects.push_back({EffectID("effect.colorcorrection.selectivecolor"), "Selective Color"});
  effects.push_back({EffectID("chroma_key"), "Chroma Key"});
  effects.push_back({EffectID("luma_key"), "Luma Key"});
  effects.push_back({EffectID("difference_key"), "Difference Key"});
  effects.push_back({EffectID("inpaint"), "Inpaint / Content-Aware Fill"});
  effects.push_back({EffectID("difference_matte"), "Difference Matte"});
  effects.push_back({EffectID("drop_shadow"), "Drop Shadow"});
  effects.push_back({EffectID("inner_shadow"), "Inner Shadow"});
  effects.push_back({EffectID("stroke"), "Stroke"});
  effects.push_back({EffectID("satin"), "Satin"});
  effects.push_back({EffectID("echo"), "Echo / Afterimage"});
  effects.push_back({EffectID("ghost"), "Ghost"});
  effects.push_back({EffectID("feedback"), "Feedback"});
  effects.push_back({EffectID("frame_accumulation"), "Frame Accumulation"});
  effects.push_back({EffectID("frame_blend"), "Frame Blend"});
  effects.push_back({EffectID("frame_average"), "Frame Average"});
  effects.push_back({EffectID("freeze_frame"), "Freeze Frame"});
  effects.push_back({EffectID("temporal_denoise"), "Temporal Denoise"});
  effects.push_back({EffectID("temporal_median"), "Temporal Median"});
  effects.push_back({EffectID("temporal_smear"), "Temporal Smear"});
  effects.push_back({EffectID("time_blur"), "Time Blur"});
  effects.push_back({EffectID("trail_fade"), "Trail Fade"});
  effects.push_back({EffectID("chromatic_aberration"), "Chromatic Aberration"});
  effects.push_back({EffectID("data_mosh"), "Data Mosh"});
  effects.push_back({EffectID("deflicker"), "Deflicker"});
  effects.push_back({EffectID("deblink"), "DeBlink"});
  effects.push_back({EffectID("light_trails"), "Light Trails"});
  effects.push_back({EffectID("motion_trail"), "Motion Trail"});
  effects.push_back({EffectID("optical_flow_blur"), "Optical Flow Blur"});
  effects.push_back({EffectID("pixel_sort"), "Pixel Sort"});
  effects.push_back({EffectID("builtin.pixel_sort_pro"), "Pixel Sort Pro"});
  effects.push_back({EffectID("posterize_time"), "Posterize Time"});
  effects.push_back({EffectID("slit_scan"), "Slit Scan"});
  effects.push_back({EffectID("time_mosaic"), "Time Mosaic"});
  effects.push_back({EffectID("paper_cutout"), "Paper Cutout"});
  effects.push_back({EffectID("split_color_shadow"), "Split Color Shadow"});
  effects.push_back({EffectID("neon_ignition"), "Neon Ignition"});
  effects.push_back({EffectID("strobe"), "Strobe"});
  effects.push_back({EffectID("time_warp"), "Time Warp"});
  effects.push_back({EffectID("vector_blur"), "Vector Blur"});
  effects.push_back({EffectID("directional_glow"), "Directional Glow / Streaks"});
  effects.push_back({EffectID("glow"), "Glow"});
  effects.push_back({EffectID("builtin.optical_glow"), "Optical Glow"});
  effects.push_back({EffectID("builtin.film_grunge"), "Film Grunge"});
  effects.push_back({EffectID("builtin.heatwave"), "Heatwave"});
  effects.push_back({EffectID("builtin.cinematic_lens_flare"), "Cinematic Lens Flare"});
  effects.push_back({EffectID("builtin.volumetric_shine"), "Volumetric Shine"});
  effects.push_back({EffectID("builtin.glint_star_filter"), "Glint / Star Filter"});
  effects.push_back({EffectID("builtin.magic_sharp"), "Magic Sharp"});
  effects.push_back({EffectID("builtin.depth_bokeh"), "Depth Bokeh / Rack Defocus"});
  effects.push_back({EffectID("builtin.texturize_motion"), "Texturize Motion"});
  effects.push_back({EffectID("builtin.deband"), "Deband"});
  effects.push_back({EffectID("builtin.deblock"), "Deblock"});
  effects.push_back({EffectID("builtin.beauty_studio"), "Beauty Studio"});
  effects.push_back({EffectID("builtin.energy_zap"), "Energy Zap / Lightning"});
  effects.push_back({EffectID("builtin.light_wrap_pro"), "Light Wrap Pro"});
  effects.push_back({EffectID("builtin.match_grain"), "Match Grain"});
  effects.push_back({EffectID("builtin.wire_object_remover"), "Wire / Object Remover"});
  effects.push_back({EffectID("builtin.depth_relight"), "Depth Relight"});
  effects.push_back({EffectID("builtin.matte_refine"), "Matte Refine"});
  effects.push_back({EffectID("builtin.spill_killer_pro"), "Spill Killer Pro"});
  effects.push_back({EffectID("builtin.pixel_dust_fixer"), "Pixel / Dust Fixer"});
  effects.push_back({EffectID("builtin.reflection_composer"), "Reflection Composer"});
  effects.push_back({EffectID("builtin.lens_profile_matcher"), "Lens Profile Matcher"});
  effects.push_back({EffectID("builtin.atmospheric_depth"), "Atmospheric Depth"});
  effects.push_back({EffectID("builtin.edge_color_composite"), "Edge Color Composite"});
  effects.push_back({EffectID("edge_bloom"), "Edge Bloom"});
  effects.push_back({EffectID("still_light_leak"), "Still Light Leak"});
  effects.push_back({EffectID("chromatic_glow"), "Chromatic Glow"});
  effects.push_back({EffectID("reactive_glow"), "Reactive Glow"});
  effects.push_back({EffectID("liquid_glow"), "Liquid Glow"});
  effects.push_back({EffectID("residual_glow"), "Residual Glow"});
  effects.push_back({EffectID("effect.blur.gaussian"), "Gaussian Blur"});
  effects.push_back({EffectID("blur"), "Blur"});
  effects.push_back({EffectID("lift_gamma_gain"), "Lift / Gamma / Gain"});
  effects.push_back({EffectID("lens_distortion"), "Lens Distortion"});
  effects.push_back({EffectID("wave"), "Wave"});
  effects.push_back({EffectID("spherize"), "Spherize"});
  effects.push_back({EffectID("ripple"), "Ripple"});
  effects.push_back({EffectID("magnify"), "Magnify"});
  effects.push_back({EffectID("pinch_bulge"), "Pinch / Bulge"});
  effects.push_back({EffectID("polar_coordinates"), "Polar Coordinates"});
  effects.push_back({EffectID("twist"), "Twist"});
  effects.push_back({EffectID("bend"), "Bend"});
  effects.push_back({EffectID("pbr_material"), "PBR Material"});
  effects.push_back({EffectID("builtin.glitch"), "Glitch"});
  effects.push_back({EffectID("halftone"), "Halftone"});
  effects.push_back({EffectID("builtin.old_tv"), "Old TV"});
  effects.push_back({EffectID("builtin.edge_echo"), "Edge Echo"});
  effects.push_back({EffectID("builtin.pigment_separation"), "Pigment Separation"});
  effects.push_back({EffectID("builtin.light_pressure"), "Light Pressure"});
  effects.push_back({EffectID("builtin.surface_memory"), "Surface Memory"});
  effects.push_back({EffectID("builtin.depth_melt"), "Depth Melt"});
  effects.push_back({EffectID("sharpen"), "Sharpen"});
  effects.push_back({EffectID("find_edges"), "Find Edges"});
  effects.push_back({EffectID("rim_light"), "Rim Light / Edge Light"});
  effects.push_back({EffectID("radial_blur"), "Radial Blur"});
  effects.push_back({EffectID("add_noise"), "Add Noise"});
  effects.push_back({EffectID("radial_shadow"), "Radial Shadow"});
  effects.push_back({EffectID("optics_compensation"), "Optics Compensation"});
  effects.push_back({EffectID("mosaic"), "Mosaic"});
  effects.push_back({EffectID("auto_mosaic"), "Auto Mosaic"});
  effects.push_back({EffectID("builtin.corner_pin"), "Corner Pin"});
  effects.push_back({EffectID("builtin.pixelate"), "Pixelate"});
  effects.push_back({EffectID("builtin.posterize"), "Posterize"});
  effects.push_back({EffectID("turbulent_displace"), "Turbulent Displace"});
  effects.push_back({EffectID("burn_away"), "Burn Away"});
  effects.push_back({EffectID("bevel"), "Bevel"});
  effects.push_back({EffectID("linear_wipe"), "Linear Wipe"});
  effects.push_back({EffectID("displacement_map"), "Displacement Map"});
  effects.push_back({EffectID("image_morph"), "Image Morph"});
  effects.push_back({EffectID("screen_shake"), "Screen Shake"});
  effects.push_back({EffectID("time_displacement"), "Time Displacement"});
  effects.push_back({EffectID("liquify"), "Liquify"});
  effects.push_back({EffectID("radio_waves"), "Radio Waves"});
  effects.push_back({EffectID("kaleidoscope"), "Kaleidoscope"});
  effects.push_back({EffectID("mirror"), "Mirror"});
  effects.push_back({EffectID("dithering"), "Dithering"});
  effects.push_back({EffectID("kuwahara"), "Kuwahara"});
  effects.push_back({EffectID("anisotropic_flow_blur"), "Anisotropic Flow Blur"});
  effects.push_back({EffectID("vector_flow_glitch"), "Vector Flow Glitch"});
  effects.push_back({EffectID("physical_halation"), "Physical Halation"});
  effects.push_back({EffectID("reaction_diffusion_blur"), "Reaction Diffusion Blur"});
  effects.push_back({EffectID("luminescence_caustics"), "Luminescence Caustics"});
  effects.push_back({EffectID("aperture_shape_blur"), "Aperture Shape Blur"});
  effects.push_back({EffectID("simple_rain"), "Simple Rain"});
  effects.push_back({EffectID("chromatic_relief"), "Chromatic Relief"});
  effects.push_back({EffectID("film_damage"), "Film Damage"});
  effects.push_back({EffectID("vhs_tape"), "VHS Tape"});
  effects.push_back({EffectID("vignette"), "Vignette"});
  effects.push_back({EffectID("stripes"), "Stripes"});
  effects.push_back({EffectID("voronoi"), "Voronoi"});
  effects.push_back({EffectID("bricks"), "Bricks"});
  effects.push_back({EffectID("hex_grid"), "Hex Grid"});
  effects.push_back({EffectID("edge"), "Edge"});
  effects.push_back({EffectID("effect.colorcorrection.invert"), "Invert"});
  effects.push_back({EffectID("effect.colorcorrection.vibrance"), "Vibrance"});
  effects.push_back({EffectID("effect.colorcorrection.posterize"), "Posterize"});
  effects.push_back({EffectID("effect.colorcorrection.contour_poster"), "Experimental Contour Poster"});
  effects.push_back({EffectID("effect.surface.memory"), "Surface Memory"});
  effects.push_back({EffectID("effect.colorcorrection.threshold"), "Threshold"});
  effects.push_back({EffectID("effect.colorcorrection.colortint"), "Color Tint"});
  effects.push_back({EffectID("effect.colorcorrection.lut"), "Apply LUT"});
  effects.push_back({EffectID("effect.colorcorrection.blackandwhite"), "Black & White"});

  Artifact::Ofx::ArtifactOfxHost::instance().initialize();
  for (const auto& plugin : Artifact::Ofx::ArtifactOfxHost::instance().getLoadedPlugins()) {
   const QString pluginId = plugin.identifier.toQString().trimmed();
   if (pluginId.isEmpty()) {
    continue;
   }

   effects.push_back({
       EffectID(QStringLiteral("ofx.%1").arg(pluginId)),
       QStringLiteral("OFX: %1").arg(pluginId),
   });
  }
  return effects;
 }

 QStringList ArtifactEffectService::availableEffectNames() const
 {
  QStringList names;
  for (const auto& info : availableEffects()) {
   names.append(info.displayName);
  }
  return names;
 }

 EffectServiceResult ArtifactEffectService::addEffectToLayer(const LayerID& layerId, const EffectID& effectId)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  // Create the effect through the global manager
  auto effect = createEffect(effectId);
  if (!effect) {
   effect = std::make_unique<ArtifactAbstractEffect>();
   effect->setEffectID(effectId.toString());
   effect->setDisplayName(effectId.toString());
  }

  auto effectPtr = makeShared(effect.release(), [](ArtifactAbstractEffect* p) { delete p; });
  // Layer effect racks currently display and evaluate Rasterizer effects.
  // Callers such as the Effect menu use this service directly, bypassing the
  // Inspector's normalization; without this, insertion succeeds but the
  // effect immediately disappears from the layer Effects surface.
  effectPtr->setPipelineStage(EffectPipelineStage::Rasterizer);
  if (ps->addEffectToLayerWithUndo(layerId, effectPtr)) {
   const QString actualEffectId = effectPtr ? effectPtr->effectID().toQString() : effectId.toString();
   ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
       EffectServiceChangedEvent{EffectServiceChangeKind::Added,
                                 layerId.toString(), actualEffectId});
   return EffectServiceResult::ok(actualEffectId);
  }
  return EffectServiceResult::fail("Failed to add effect");
 }

 EffectServiceResult ArtifactEffectService::removeEffectFromLayer(const LayerID& layerId, const QString& effectId)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  SharedPtr<ArtifactAbstractEffect> capturedEffect;
  if (auto comp = ps->currentComposition().lock()) {
   if (auto layer = comp->layerById(layerId)) {
    for (const auto& e : layer->getEffects()) {
     if (e && e->effectID().toQString() == effectId) {
      capturedEffect = e;
      break;
     }
    }
   }
  }
  if (ps->removeEffectFromLayerWithUndo(layerId, effectId, capturedEffect)) {
   ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
       EffectServiceChangedEvent{EffectServiceChangeKind::Removed,
                                 layerId.toString(), effectId});
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Failed to remove effect");
 }

 EffectServiceResult ArtifactEffectService::setEffectEnabled(const LayerID& layerId, const QString& effectId, bool enabled)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  bool wasEnabled = false;
  if (auto comp = ps->currentComposition().lock()) {
   if (auto layer = comp->layerById(layerId)) {
    for (const auto& e : layer->getEffects()) {
     if (e && e->effectID().toQString() == effectId) {
      wasEnabled = e->isEnabled();
      break;
     }
    }
   }
  }
  if (ps->setEffectEnabledWithUndo(layerId, effectId, enabled, wasEnabled)) {
   ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
       EffectServiceChangedEvent{EffectServiceChangeKind::Changed,
                                 layerId.toString(), effectId});
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Failed to set effect enabled state");
 }

 EffectServiceResult ArtifactEffectService::moveEffect(const LayerID& layerId, const QString& effectId, int direction)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  if (ps->moveEffectWithUndo(layerId, effectId, direction)) {
   ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
       EffectServiceChangedEvent{EffectServiceChangeKind::OrderChanged,
                                 layerId.toString(), effectId});
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Failed to move effect");
 }

 EffectServiceResult ArtifactEffectService::duplicateEffect(const LayerID& layerId, const QString& effectId)
 {
  // Find the existing effect and clone its properties
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  auto comp = ps->currentComposition().lock();
  if (!comp || layerId.isNil()) {
   return EffectServiceResult::fail("Composition not available");
  }
  auto layer = comp->layerById(layerId);
  if (!layer) {
   return EffectServiceResult::fail("Layer not available");
  }

  QString baseId = effectId.trimmed();
  if (baseId.isEmpty()) {
   baseId = QStringLiteral("effect");
  }
  QString sourceDisplayName = effectId;
  bool sourceEnabled = true;
  SharedPtr<ArtifactAbstractEffect> sourceEffect;
  for (const auto &effect : layer->getEffects()) {
   if (!effect || effect->effectID().toQString() != effectId) {
    continue;
   }
   sourceEffect = effect;
   const QString displayName = effect->displayName().toQString().trimmed();
   if (!displayName.isEmpty()) {
    sourceDisplayName = displayName;
   }
   sourceEnabled = effect->isEnabled();
   break;
  }
  if (!sourceEffect) {
   return EffectServiceResult::fail("Effect not found");
  }
  QString sourceTypeId =
      sourceEffect ? stripDuplicateSuffix(sourceEffect->effectID().toQString())
                   : baseId;
  if (sourceTypeId.isEmpty()) {
    sourceTypeId = baseId;
  }
  std::unique_ptr<ArtifactAbstractEffect> effectCopy =
      createEffect(EffectID(sourceTypeId));
  if (!effectCopy) {
    effectCopy = std::make_unique<ArtifactAbstractEffect>();
  }
  const QString copyBaseId = sourceTypeId.isEmpty() ? baseId : sourceTypeId;
  QString copyId = copyBaseId + QStringLiteral("__copy");
  int copyIndex = 2;
  const auto existingEffects = layer->getEffects();
  const auto idExists = [&existingEffects](const QString& candidate) {
   return std::any_of(existingEffects.begin(), existingEffects.end(),
    [&candidate](const SharedPtr<ArtifactAbstractEffect>& effect) {
     return effect && effect->effectID().toQString() == candidate;
    });
  };
  while (idExists(copyId)) {
   copyId = QStringLiteral("%1__copy%2").arg(copyBaseId).arg(copyIndex++);
  }
  effectCopy->setEffectID(copyId);
  effectCopy->setDisplayName(QStringLiteral("%1 (copy)").arg(sourceDisplayName));
  effectCopy->setEnabled(sourceEnabled);
  if (sourceEffect) {
   effectCopy->setMix(sourceEffect->mix());
   effectCopy->setAllowOverscan(sourceEffect->allowOverscan());
   effectCopy->setPipelineStage(sourceEffect->pipelineStage());
   effectCopy->setComputeMode(sourceEffect->computeMode());
  }
  if (sourceEffect) {
   for (const auto &property : sourceEffect->getProperties()) {
    effectCopy->setPropertyValue(
        UniString(property.getName().toStdString()), property.getValue());
   }
  }

  auto copyPtr = makeShared(effectCopy.release(), [](ArtifactAbstractEffect* p) { delete p; });
  if (ps->addEffectToLayerWithUndo(layerId, copyPtr)) {
   const QString newEffectId = copyPtr ? copyPtr->effectID().toQString() : copyId;
   ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
       EffectServiceChangedEvent{EffectServiceChangeKind::Added,
                                 layerId.toString(), newEffectId});
   return EffectServiceResult::ok(newEffectId);
  }
  return EffectServiceResult::fail("Failed to duplicate effect");
 }

 EffectServiceResult ArtifactEffectService::addEffectToCurrentComposition(const EffectID& effectId)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  auto effect = createEffect(effectId);
  if (!effect) {
   effect = std::make_unique<ArtifactAbstractEffect>();
   effect->setEffectID(effectId.toString());
   effect->setDisplayName(effectId.toString());
  }

  auto effectPtr = makeShared(effect.release(), [](ArtifactAbstractEffect* p) { delete p; });
  if (ps->addEffectToCurrentComposition(effectPtr)) {
   const QString actualEffectId = effectPtr ? effectPtr->effectID().toQString() : effectId.toString();
   return EffectServiceResult::ok(actualEffectId);
  }
  return EffectServiceResult::fail("Failed to add composition effect");
 }

 EffectServiceResult ArtifactEffectService::removeEffectFromCurrentComposition(const QString& effectId)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  if (ps->removeEffectFromCurrentComposition(effectId)) {
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Failed to remove composition effect");
 }

 EffectServiceResult ArtifactEffectService::setCompositionEffectEnabled(const QString& effectId, bool enabled)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  if (ps->setEffectEnabledInCurrentComposition(effectId, enabled)) {
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Failed to set composition effect enabled state");
 }

 EffectServiceResult ArtifactEffectService::moveCompositionEffect(const QString& effectId, int direction)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  if (ps->moveEffectInCurrentComposition(effectId, direction)) {
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Failed to move composition effect");
 }

 EffectServiceResult ArtifactEffectService::setEffectProperty(const LayerID& layerId,
  const QString& effectId, const QString& propertyName, const QVariant& value)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  auto comp = ps->currentComposition().lock();
  if (!comp || layerId.isNil()) {
   return EffectServiceResult::fail("Composition not available");
  }
  auto layer = comp->layerById(layerId);
  if (!layer) {
   return EffectServiceResult::fail("Layer not available");
  }
  const QString normalizedPropertyName = propertyName.trimmed();
  if (normalizedPropertyName.isEmpty()) {
   return EffectServiceResult::fail("Property not found");
  }

  for (const auto &effect : layer->getEffects()) {
   if (!effect || effect->effectID().toQString() != effectId) {
    continue;
   }
   const auto properties = effect->editableProperties();
   const auto propertyExists = std::any_of(
       properties.begin(), properties.end(),
       [&normalizedPropertyName](const auto &property) {
         return property && property->getName().compare(normalizedPropertyName, Qt::CaseInsensitive) == 0;
       });
   if (!propertyExists) {
    return EffectServiceResult::fail("Property not found");
   }
    const auto property = effect->editableProperty(normalizedPropertyName);
    if (!property) {
      return EffectServiceResult::fail("Property not found");
    }
    const QVariant oldValue = property->getValue();
     if (oldValue == value) {
       return EffectServiceResult::ok(effectId);
     }
     auto* colorBalance = dynamic_cast<ColorBalanceEffect*>(effect.get());
     auto* channelMixer = dynamic_cast<ChannelMixerEffect*>(effect.get());
     auto* levels = dynamic_cast<LevelsEffect*>(effect.get());
     auto* colorama = dynamic_cast<ColoramaEffect*>(effect.get());
     auto* fillEffect = dynamic_cast<FillEffect*>(effect.get());
     auto* gradientRamp = dynamic_cast<GradientRampEffect*>(effect.get());
     auto* photoFilter = dynamic_cast<PhotoFilterEffect*>(effect.get());
     auto* tritone = dynamic_cast<TritoneEffect*>(effect.get());
     auto* directionalGlow = dynamic_cast<DirectionalGlowEffect*>(effect.get());
     auto* whiteBalance = dynamic_cast<WhiteBalanceEffect*>(effect.get());
     auto* selectiveColor = dynamic_cast<SelectiveColorEffect*>(effect.get());
     const bool isPresetProperty =
         normalizedPropertyName.compare(QStringLiteral("Preset"), Qt::CaseInsensitive) == 0;
     bool isSelectiveColorProperty = false;
     if (selectiveColor) {
       const auto selectiveColorProperties = selectiveColor->getProperties();
       for (const auto& selectiveProperty : selectiveColorProperties) {
         if (selectiveProperty.getName().compare(
                 normalizedPropertyName, Qt::CaseInsensitive) == 0) {
           isSelectiveColorProperty = true;
           break;
         }
       }
     }
     bool isWhiteBalanceProperty = false;
     if (whiteBalance) {
       for (const auto& whiteBalanceProperty : whiteBalance->getProperties()) {
         if (whiteBalanceProperty.getName().compare(
                 normalizedPropertyName, Qt::CaseInsensitive) == 0) {
           isWhiteBalanceProperty = true;
           break;
         }
       }
     }
     if (isSelectiveColorProperty) {
       const QString selectiveColorPresetPinSnapshotKey =
          QStringLiteral("_artifact_undo_selective_color_custom_preset_pinned");
       const bool beforeSelectiveColorCustomPresetPinned =
          selectiveColor->customPresetPinnedForSnapshot();
       const auto beforeSnapshot = ArtifactPresetManager::effectToPresetJson(effect);
       if (beforeSnapshot.isEmpty()) {
         return EffectServiceResult::fail(
             "Could not capture Selective Color state");
       }
       effect->setPropertyValue(
           UniString::fromQString(normalizedPropertyName), value);
       const auto restoreBeforeSnapshot = [&]() {
         auto restoreTarget = effect;
         if (!ArtifactPresetManager::applyPresetJsonToEffect(
                 restoreTarget, beforeSnapshot)) {
           return false;
         }
         selectiveColor->restoreCustomPresetPinnedForSnapshot(
             beforeSelectiveColorCustomPresetPinned);
         return ArtifactPresetManager::effectToPresetJson(effect) == beforeSnapshot;
       };
       const auto failureMessage = [&](bool restored) {
         return restored
             ? QStringLiteral("Selective Color property change was not applied")
             : QStringLiteral("Selective Color property change failed and could not be restored");
       };
       if (property->getValue() != value) {
         const bool restored = restoreBeforeSnapshot();
         return EffectServiceResult::fail(failureMessage(restored));
       }
       if (UndoManager::instance()) {
         auto beforeUndoSnapshot = beforeSnapshot;
         beforeUndoSnapshot.insert(selectiveColorPresetPinSnapshotKey,
                                  beforeSelectiveColorCustomPresetPinned);
         const auto afterSnapshot =
             ArtifactPresetManager::effectToPresetJson(effect);
         if (afterSnapshot.isEmpty()) {
           const bool restored = restoreBeforeSnapshot();
           return EffectServiceResult::fail(failureMessage(restored));
         }
         auto afterUndoSnapshot = afterSnapshot;
         afterUndoSnapshot.insert(
             selectiveColorPresetPinSnapshotKey,
             selectiveColor->customPresetPinnedForSnapshot());
         const bool applied = pushUndoCommandAndVerify(
             std::make_unique<EffectPresetSnapshotCommand>(
                 effect, beforeUndoSnapshot, afterUndoSnapshot,
                 QStringLiteral("Set Selective Color %1")
                     .arg(normalizedPropertyName)),
             [&]() { return property->getValue() == value; });
         if (!applied) {
           const bool restored = restoreBeforeSnapshot();
           return EffectServiceResult::fail(failureMessage(restored));
         }
       }
     } else if (directionalGlow || isWhiteBalanceProperty) {
       const QString presetEffectName = directionalGlow
           ? QStringLiteral("Directional Glow")
           : whiteBalance->displayName().toQString();
       const auto beforeSnapshot = ArtifactPresetManager::effectToPresetJson(effect);
       if (beforeSnapshot.isEmpty()) {
         return EffectServiceResult::fail(
             QStringLiteral("Could not capture %1 property state")
                 .arg(presetEffectName));
       }
       effect->setPropertyValue(
           UniString::fromQString(normalizedPropertyName), value);
       effect->editableProperties();
       const auto restoreBeforeSnapshot = [&]() {
         auto restoreTarget = effect;
         if (!ArtifactPresetManager::applyPresetJsonToEffect(
                 restoreTarget, beforeSnapshot)) {
           return false;
         }
         effect->editableProperties();
         return ArtifactPresetManager::effectToPresetJson(effect) == beforeSnapshot;
       };
       const auto failureMessage = [&](bool restored) {
         return restored
             ? QStringLiteral("%1 property change was not applied")
                   .arg(presetEffectName)
             : QStringLiteral("%1 property change failed and could not be restored")
                   .arg(presetEffectName);
       };
       if (property->getValue() != value) {
         const bool restored = restoreBeforeSnapshot();
         return EffectServiceResult::fail(failureMessage(restored));
       }
       if (UndoManager::instance()) {
         const auto afterSnapshot = ArtifactPresetManager::effectToPresetJson(effect);
         if (afterSnapshot.isEmpty()) {
           const bool restored = restoreBeforeSnapshot();
           return EffectServiceResult::fail(failureMessage(restored));
         }
         const bool applied = pushUndoCommandAndVerify(
             std::make_unique<EffectPresetSnapshotCommand>(
                 effect, beforeSnapshot, afterSnapshot,
                 QStringLiteral("Set %1 %2")
                     .arg(presetEffectName, normalizedPropertyName)),
             [&]() { return property->getValue() == value; });
         if (!applied) {
           const bool restored = restoreBeforeSnapshot();
           return EffectServiceResult::fail(failureMessage(restored));
         }
       }
     } else if (isPresetProperty &&
         (colorBalance || channelMixer || levels || colorama || fillEffect ||
          gradientRamp || photoFilter || tritone)) {
       const QString presetEffectName = [&]() {
         if (colorBalance) return QStringLiteral("Color Balance");
         if (channelMixer) return QStringLiteral("Channel Mixer");
         if (levels) return QStringLiteral("Levels");
         if (colorama) return QStringLiteral("Colorama");
         if (fillEffect) return QStringLiteral("Fill");
         if (gradientRamp) return QStringLiteral("Gradient Ramp");
         if (photoFilter) return QStringLiteral("Photo Filter");
         return QStringLiteral("Tritone");
       }();
       const QString customPresetPinSnapshotKey = [&]() {
         if (colorBalance) return QStringLiteral("_artifact_undo_color_balance_custom_preset_pinned");
         if (channelMixer) return QStringLiteral("_artifact_undo_channel_mixer_custom_preset_pinned");
         if (levels) return QStringLiteral("_artifact_undo_levels_custom_preset_pinned");
         if (colorama) return QStringLiteral("_artifact_undo_colorama_custom_preset_pinned");
         if (fillEffect) return QStringLiteral("_artifact_undo_fill_custom_preset_pinned");
         if (gradientRamp) return QStringLiteral("_artifact_undo_gradient_ramp_custom_preset_pinned");
         if (photoFilter) return QStringLiteral("_artifact_undo_photo_filter_custom_preset_pinned");
         return QStringLiteral("_artifact_undo_tritone_custom_preset_pinned");
       }();
       const auto isCustomPresetPinned = [&]() {
         if (colorBalance) return colorBalance->customPresetPinnedForSnapshot();
         if (channelMixer) return channelMixer->customPresetPinnedForSnapshot();
         if (levels) return levels->customPresetPinnedForSnapshot();
         if (colorama) return colorama->customPresetPinnedForSnapshot();
         if (fillEffect) return fillEffect->customPresetPinnedForSnapshot();
         if (gradientRamp) return gradientRamp->customPresetPinnedForSnapshot();
         if (tritone) return tritone->customPresetPinnedForSnapshot();
         return photoFilter->customPresetPinnedForSnapshot();
       };
       const auto restoreCustomPresetPinned = [&](bool pinned) {
         if (colorBalance) {
           colorBalance->restoreCustomPresetPinnedForSnapshot(pinned);
         } else if (channelMixer) {
           channelMixer->restoreCustomPresetPinnedForSnapshot(pinned);
         } else if (levels) {
           levels->restoreCustomPresetPinnedForSnapshot(pinned);
         } else if (colorama) {
           colorama->restoreCustomPresetPinnedForSnapshot(pinned);
         } else if (fillEffect) {
           fillEffect->restoreCustomPresetPinnedForSnapshot(pinned);
         } else if (gradientRamp) {
           gradientRamp->restoreCustomPresetPinnedForSnapshot(pinned);
         } else if (tritone) {
           tritone->restoreCustomPresetPinnedForSnapshot(pinned);
         } else {
           photoFilter->restoreCustomPresetPinnedForSnapshot(pinned);
         }
       };
       const bool beforeCustomPresetPinned = isCustomPresetPinned();
       const auto beforeSnapshot = ArtifactPresetManager::effectToPresetJson(effect);
       if (beforeSnapshot.isEmpty()) {
         return EffectServiceResult::fail(
             QStringLiteral("Could not capture %1 preset state").arg(presetEffectName));
       }
       effect->setPropertyValue(
           UniString::fromQString(normalizedPropertyName), value);
       const auto restoreBeforeSnapshot = [&]() {
         auto restoreTarget = effect;
         if (!ArtifactPresetManager::applyPresetJsonToEffect(
                 restoreTarget, beforeSnapshot)) {
           return false;
         }
         restoreCustomPresetPinned(beforeCustomPresetPinned);
         return ArtifactPresetManager::effectToPresetJson(effect) == beforeSnapshot;
       };
       const auto failureMessage = [&](bool restored) {
         return restored
             ? QStringLiteral("%1 preset change was not applied").arg(presetEffectName)
             : QStringLiteral("%1 preset change failed and could not be restored")
                   .arg(presetEffectName);
       };
       if (property->getValue() != value) {
         const bool restored = restoreBeforeSnapshot();
         return EffectServiceResult::fail(failureMessage(restored));
       }
       if (UndoManager::instance()) {
         auto beforeUndoSnapshot = beforeSnapshot;
         beforeUndoSnapshot.insert(customPresetPinSnapshotKey,
                                   beforeCustomPresetPinned);
         const auto afterSnapshot = ArtifactPresetManager::effectToPresetJson(effect);
         if (afterSnapshot.isEmpty()) {
           const bool restored = restoreBeforeSnapshot();
           return EffectServiceResult::fail(failureMessage(restored));
         }
         auto afterUndoSnapshot = afterSnapshot;
         afterUndoSnapshot.insert(customPresetPinSnapshotKey,
                                  isCustomPresetPinned());
         const bool applied = !afterUndoSnapshot.isEmpty() && pushUndoCommandAndVerify(
             std::make_unique<EffectPresetSnapshotCommand>(
                 effect, beforeUndoSnapshot, afterUndoSnapshot,
                 QStringLiteral("Set %1 Preset").arg(presetEffectName)),
             [&]() { return property->getValue() == value; });
         if (!applied) {
           const bool restored = restoreBeforeSnapshot();
           return EffectServiceResult::fail(failureMessage(restored));
         }
       }
     } else if (auto* undo = UndoManager::instance()) {
       const bool applied = pushUndoCommandAndVerify(
           std::make_unique<SetPropertyCommand>(
               effect, UniString::fromQString(normalizedPropertyName), oldValue,
               value),
           [&]() { return property->getValue() == value; });
       if (!applied) {
         return EffectServiceResult::fail("Effect property change was not applied");
       }
     } else if (!effect->setCommonPropertyValue(normalizedPropertyName, value)) {
       effect->setPropertyValue(
           UniString::fromQString(normalizedPropertyName), value);
       if (property->getValue() != value) {
         effect->setPropertyValue(
             UniString::fromQString(normalizedPropertyName), oldValue);
         return EffectServiceResult::fail("Effect property change was not applied");
       }
     } else if (property->getValue() != value) {
       effect->setPropertyValue(
           UniString::fromQString(normalizedPropertyName), oldValue);
       return EffectServiceResult::fail("Effect property change was not applied");
     }
    layer->setDirty(LayerDirtyFlag::Effect);
    ArtifactCore::globalEventBus().post<LayerChangedEvent>(LayerChangedEvent{
        comp->id().toString(), layerId.toString(),
        LayerChangedEvent::ChangeType::Modified});
    if (auto project = ps->getCurrentProjectSharedPtr()) {
      ArtifactCore::globalEventBus().publish<ProjectChangedEvent>({QString(), QString()});
      project->projectChanged();
    }
    ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
        EffectServiceChangedEvent{EffectServiceChangeKind::Changed,
                                  layerId.toString(), effectId});
    return EffectServiceResult::ok(effectId);
   }

  return EffectServiceResult::fail("Effect not found");
 }

 EffectServiceResult ArtifactEffectService::setCompositionEffectProperty(const QString& effectId,
  const QString& propertyName, const QVariant& value)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");

  auto comp = ps->currentComposition().lock();
  if (!comp) {
   return EffectServiceResult::fail("Composition not available");
  }
  const QString normalizedPropertyName = propertyName.trimmed();
  if (effectId.trimmed().isEmpty() || normalizedPropertyName.isEmpty()) {
   return EffectServiceResult::fail("Property not found");
  }

  for (const auto &effect : comp->getEffects()) {
   if (!effect || effect->effectID().toQString() != effectId) {
    continue;
   }
   const auto properties = effect->editableProperties();
   const auto propertyExists = std::any_of(
       properties.begin(), properties.end(),
       [&normalizedPropertyName](const auto &property) {
         return property && property->getName().compare(normalizedPropertyName, Qt::CaseInsensitive) == 0;
       });
   if (!propertyExists) {
    return EffectServiceResult::fail("Property not found");
   }
   const auto property = effect->editableProperty(normalizedPropertyName);
   if (!property) {
    return EffectServiceResult::fail("Property not found");
   }
   const QVariant oldValue = property->getValue();
   if (oldValue == value) {
    return EffectServiceResult::ok(effectId);
    }
    if (auto* undo = UndoManager::instance()) {
     const bool applied = pushUndoCommandAndVerify(
         std::make_unique<SetPropertyCommand>(
             effect, UniString::fromQString(normalizedPropertyName), oldValue,
             value),
         [&]() { return property->getValue() == value; });
     if (!applied) {
      return EffectServiceResult::fail("Composition effect property change was not applied");
     }
    } else if (!effect->setCommonPropertyValue(normalizedPropertyName, value)) {
     effect->setPropertyValue(
         UniString::fromQString(normalizedPropertyName), value);
     if (property->getValue() != value) {
      effect->setPropertyValue(
          UniString::fromQString(normalizedPropertyName), oldValue);
      return EffectServiceResult::fail("Composition effect property change was not applied");
     }
    } else if (property->getValue() != value) {
     effect->setPropertyValue(
         UniString::fromQString(normalizedPropertyName), oldValue);
     return EffectServiceResult::fail("Composition effect property change was not applied");
    }
   comp->changed();
   if (auto project = ps->getCurrentProjectSharedPtr()) {
    ArtifactCore::globalEventBus().publish<ProjectChangedEvent>({QString(), QString()});
    project->projectChanged();
   }
   return EffectServiceResult::ok(effectId);
  }

  return EffectServiceResult::fail("Effect not found");
 }

 EffectServiceResult ArtifactEffectService::setEffectModulationSnapshot(
  const LayerID& layerId, const QString& effectId,
  const ArtifactCore::Audio::Modulation::ModulationRouterSnapshot& snapshot)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");
  auto comp = ps->currentComposition().lock();
  if (!comp || layerId.isNil()) return EffectServiceResult::fail("Composition not available");
  auto layer = comp->layerById(layerId);
  if (!layer) return EffectServiceResult::fail("Layer not available");
  for (const auto& effect : layer->getEffects()) {
   if (!effect || effect->effectID().toQString() != effectId) continue;
   const auto before = effect->modulationRouter().snapshot();
    if (modulationSnapshotsEqual(before, snapshot)) {
     return EffectServiceResult::ok(effectId);
     }
     if (auto* undo = UndoManager::instance()) {
     const bool applied = pushUndoCommandAndVerify(
         std::make_unique<EffectModulationSnapshotCommand>(
             effect, before, snapshot),
         [&]() {
           return modulationSnapshotsEqual(
               effect->modulationRouter().snapshot(), snapshot);
         });
     if (!applied) {
      return EffectServiceResult::fail("Effect modulation change was not applied");
     }
    } else {
     effect->modulationRouter().restoreSnapshot(snapshot);
     if (!modulationSnapshotsEqual(
             effect->modulationRouter().snapshot(), snapshot)) {
      effect->modulationRouter().restoreSnapshot(before);
      return EffectServiceResult::fail("Effect modulation change was not applied");
     }
     layer->setDirty(LayerDirtyFlag::Effect);
   }
   ArtifactCore::globalEventBus().post<LayerChangedEvent>(LayerChangedEvent{
       comp->id().toString(), layerId.toString(),
       LayerChangedEvent::ChangeType::Modified});
   if (auto project = ps->getCurrentProjectSharedPtr()) {
    ArtifactCore::globalEventBus().publish<ProjectChangedEvent>({QString(), QString()});
    project->projectChanged();
   }
   ArtifactCore::globalEventBus().publish<EffectServiceChangedEvent>(
       EffectServiceChangedEvent{EffectServiceChangeKind::Changed,
                                 layerId.toString(), effectId});
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Effect not found");
 }

 EffectServiceResult ArtifactEffectService::setCompositionEffectModulationSnapshot(
  const QString& effectId,
  const ArtifactCore::Audio::Modulation::ModulationRouterSnapshot& snapshot)
 {
  auto* ps = ArtifactProjectService::instance();
  if (!ps) return EffectServiceResult::fail("Project service not available");
  auto comp = ps->currentComposition().lock();
  if (!comp || effectId.trimmed().isEmpty()) {
   return EffectServiceResult::fail("Composition not available");
  }
  for (const auto& effect : comp->getEffects()) {
   if (!effect || effect->effectID().toQString() != effectId) continue;
   const auto before = effect->modulationRouter().snapshot();
    if (modulationSnapshotsEqual(before, snapshot)) {
     return EffectServiceResult::ok(effectId);
     }
     if (auto* undo = UndoManager::instance()) {
     const bool applied = pushUndoCommandAndVerify(
         std::make_unique<EffectModulationSnapshotCommand>(
             effect, before, snapshot,
             QStringLiteral("Edit Composition Effect Modulation")),
         [&]() {
           return modulationSnapshotsEqual(
               effect->modulationRouter().snapshot(), snapshot);
         });
     if (!applied) {
      return EffectServiceResult::fail("Composition effect modulation change was not applied");
     }
    } else {
     effect->modulationRouter().restoreSnapshot(snapshot);
     if (!modulationSnapshotsEqual(
             effect->modulationRouter().snapshot(), snapshot)) {
      effect->modulationRouter().restoreSnapshot(before);
      return EffectServiceResult::fail("Composition effect modulation change was not applied");
     }
   }
   comp->changed();
   if (auto project = ps->getCurrentProjectSharedPtr()) {
    ArtifactCore::globalEventBus().publish<ProjectChangedEvent>({QString(), QString()});
    project->projectChanged();
   }
   return EffectServiceResult::ok(effectId);
  }
  return EffectServiceResult::fail("Effect not found");
 }

 bool ArtifactEffectService::saveEffectPreset(const ArtifactAbstractEffectPtr& effect, const QString& filePath) const
 {
  return ArtifactPresetManager::saveEffectPreset(effect, filePath);
 }

 bool ArtifactEffectService::loadEffectPreset(ArtifactAbstractEffectPtr& effect, const QString& filePath) const
 {
  return ArtifactPresetManager::loadEffectPreset(effect, filePath);
 }

}; // namespace Artifact
