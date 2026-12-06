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

import :PropertyPreset;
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
import Artifact.Layer.Abstract;
import Artifact.Event.Effects.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Project.State.Types;
import Event.Bus;
import Undo.UndoManager;
import Core.Diagnostics.FallbackPolicy;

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
  if (auto effect = EffectFactoryDetail::createColorBase(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createColorTone(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createKeying(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createLayerStyle(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createTemporal(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createMotion(effectId)) return effect;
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
  if (auto effect = EffectFactoryDetail::createGlow(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createTransform(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createCreative(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createBuiltinSpecial(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createRasterizer(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createDistortion(effectId)) return effect;
  if (auto effect = EffectFactoryDetail::createAdvanced(effectId)) return effect;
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
      const auto presetCategory =
          EffectServicePropertyPreset::classify(*effect, normalizedPropertyName);
     const bool isPresetProperty =
         normalizedPropertyName.compare(QStringLiteral("Preset"), Qt::CaseInsensitive) == 0;
      const bool isSelectiveColorProperty =
          presetCategory == EffectServicePropertyPreset::Category::SelectiveColor;
      const bool isWhiteBalanceProperty =
          presetCategory == EffectServicePropertyPreset::Category::WhiteBalance;
      const bool isDirectionalGlow =
          presetCategory == EffectServicePropertyPreset::Category::DirectionalGlow;
     if (isSelectiveColorProperty) {
       const QString selectiveColorPresetPinSnapshotKey =
          QStringLiteral("_artifact_undo_selective_color_custom_preset_pinned");
       const bool beforeSelectiveColorCustomPresetPinned =
           EffectServicePropertyPreset::customPresetPinned(*effect,
                                                           presetCategory);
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
          EffectServicePropertyPreset::restoreCustomPresetPinned(
              *effect, presetCategory,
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
              EffectServicePropertyPreset::customPresetPinned(
                  *effect, presetCategory));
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
      } else if (isDirectionalGlow || isWhiteBalanceProperty) {
        const QString presetEffectName =
            EffectServicePropertyPreset::displayName(presetCategory, *effect);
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
                 EffectServicePropertyPreset::hasPresetPin(presetCategory)) {
        const QString presetEffectName =
            EffectServicePropertyPreset::displayName(presetCategory, *effect);
        const QString customPresetPinSnapshotKey =
            EffectServicePropertyPreset::snapshotKey(presetCategory);
       const auto isCustomPresetPinned = [&]() {
          return EffectServicePropertyPreset::customPresetPinned(
              *effect, presetCategory);
       };
       const auto restoreCustomPresetPinned = [&](bool pinned) {
          EffectServicePropertyPreset::restoreCustomPresetPinned(
              *effect, presetCategory, pinned);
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
