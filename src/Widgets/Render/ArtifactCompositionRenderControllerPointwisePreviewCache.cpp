module;
#include <DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>

#include <QColor>
#include <QDebug>
#include <QRectF>
#include <QSettings>
#include <QString>
#include <QtGlobal>

module Artifact.Widgets.CompositionRenderController;

import :PointwisePreviewCache;
import :RasterEffects;
import Artifact.Effect.Abstract;
import Artifact.Effect.Context;
import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layers.SolidImage;
import Artifact.Render.IRenderer;
import Artifact.Render.PointwiseEffectFusion;
import Color.Float;
import Container.NamedVector;
import ExposureEffect;
import Graphics.LayerBlendPipeline;
import Memory.SharedPtr;

namespace Artifact {

class SolidPointwisePreviewCache::Impl final {
  struct Entry {
    QString owner;
    QString signature;
    Diligent::RefCntAutoPtr<Diligent::ITexture> input;
    Diligent::RefCntAutoPtr<Diligent::ITexture> output;
    QRgb sourceRgba = 0;
    std::uint64_t effectRevision = 0;
    quint64 used = 0;
  };
  ArtifactCore::NamedVector<Entry> entries_;
  Diligent::RefCntAutoPtr<Diligent::IRenderDevice> device_;
  Diligent::RefCntAutoPtr<Diligent::IDeviceContext> context_;
  std::unique_ptr<ArtifactCore::LayerBlendPipeline> pipeline_;
  quint64 requests_ = 0, hits_ = 0, dispatches_ = 0, uploads_ = 0;
  const bool profilingEnabled_ =
      QSettings(QStringLiteral("ArtifactStudio"), QStringLiteral("Artifact"))
          .value(QStringLiteral("Diagnostics/EffectProfiling"),
                 qEnvironmentVariableIntValue("ARTIFACT_EFFECT_PROFILE") != 0)
          .toBool();

public:
  void clear(ArtifactIRenderer* renderer = nullptr) {
    if (renderer) renderer->flush();
    entries_.clear();
    pipeline_.reset();
    context_.Release();
    device_.Release();
  }

  Diligent::ITextureView* resolve(ArtifactAbstractLayer* layer,
                                 ArtifactIRenderer* renderer,
                                 const QRectF& bounds) {
    if (!layer || !renderer || layer->is3D() || layer->isAdjustmentLayer() ||
        layer->hasMasks() || layer->hasModifiers() ||
        layer->hasEnabledExternalMatteReference()) return nullptr;
    ArtifactCore::FloatColor color;
    if (auto* solid = dynamic_cast<ArtifactSolidImageLayer*>(layer)) {
      if (solid->fillType() != ArtifactSolidFillType::Solid) return nullptr;
      color = solid->color();
    } else {
      return nullptr;
    }
    // Legacy surfaces evaluate RGB in their premultiplied storage domain.
    // Only opaque sources are equivalent to the straight pointwise contract.
    if (color.a() != 1.0f) return nullptr;
    const QColor sourceColor = QColor::fromRgbF(
        color.r(), color.g(), color.b(), color.a());
    const std::array<float, 4> pixel{
        sourceColor.blue() / 255.0f, sourceColor.green() / 255.0f,
        sourceColor.red() / 255.0f, 1.0f};
    // Match the existing controller's ARGB32 -> CV_32FC4 storage order.
    // Channel-order normalization is a separate compatibility change.
    const auto device = renderer->device();
    const auto context = renderer->immediateContext();
    if (!device || !context) return nullptr;
    if (device_ != device || context_ != context) {
      renderer->flush();
      clear();
      device_ = device;
      context_ = context;
    }

    ++requests_;
    const QString owner = layer->id().toString();
    Entry *entry = nullptr;
    for (auto &candidate : entries_) {
      if (candidate.owner == owner) {
        entry = &candidate;
        break;
      }
    }
    const QRgb sourceRgba = sourceColor.rgba();
    const std::uint64_t effectRevision = layer->effectRevision();
    const auto layerEffectEnvelope = layer->effectEnvelope();
    const bool envelopeAffectsEffects =
        layerEffectEnvelope.enabled && layer->effectCount() > 0;
    if (!layer->hasAnimatedEffectProperties() && !envelopeAffectsEffects &&
        entry && entry->output &&
        entry->sourceRgba == sourceRgba &&
        entry->effectRevision == effectRevision) {
      ++hits_;
      entry->used = requests_;
      report();
      return entry->output->GetDefaultView(
          Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
    }

    ArtifactCore::PointwiseEffectStack stack;
    QString signature = QString::number(sourceRgba);
    if (envelopeAffectsEffects) {
      signature += QStringLiteral("|effectStrength=%1")
                       .arg(layerEffectEnvelope.sample(layer->currentFrame())
                                .effectStrength,
                            0, 'g', 9);
    }
    std::uint32_t slot = 0;
    const auto effects = layer->getEffects();
    // Reject the entire stack before evaluating or submitting any prefix.
    for (const auto& effect : effects) {
      if (!effect || !effect->isEnabled()) continue;
      if (!ArtifactCore::dynamicPointerCast<ExposureEffect>(effect) ||
          effect->pipelineStage() != EffectPipelineStage::Rasterizer ||
          effect->computeMode() == ComputeMode::CPU) return nullptr;
    }
    for (const auto& effect : effects) {
      if (!effect || !effect->isEnabled()) continue;
      effect->setContext(makeControllerEffectContext(layer,
          QRectF(0, 0, bounds.width(), bounds.height())));
      if (effect->mix() != 1.0f || effect->hasEffectRegion() ||
          effect->maskEnabled() || effect->effectMaskImageCount() != 0 ||
          effect->allowOverscan() || slot + 5 > stack.kParameterSlotCount)
        return nullptr;
      const auto exposure = ArtifactCore::dynamicPointerCast<ExposureEffect>(effect);
      const float ev = exposure->exposure();
      const float offset = exposure->offset();
      const float gamma = exposure->gammaCorrection();
      if (!std::isfinite(ev) || !std::isfinite(offset) || !std::isfinite(gamma))
        return nullptr;
      signature += QStringLiteral("|%1,%2,%3").arg(ev, 0, 'g', 9)
          .arg(offset, 0, 'g', 9).arg(gamma, 0, 'g', 9);
      stack.addNode(ArtifactCore::PointwiseNodeKind::Exposure, slot);
      stack.setParameter(slot++, ev);
      stack.addNode(ArtifactCore::PointwiseNodeKind::Offset, slot);
      stack.setParameter(slot++, offset);
      // Match ExposureEffect's GPU identity-gamma threshold exactly.
      if (std::abs(1.0f / std::max(0.0001f, gamma) - 1.0f) > 0.0001f) {
        stack.addNode(ArtifactCore::PointwiseNodeKind::Gamma, slot);
        stack.setParameter(slot++, gamma);
      }
      stack.addNode(ArtifactCore::PointwiseNodeKind::Clamp, slot);
      stack.setParameter(slot++, 0.0f);
      stack.setParameter(slot++, 1.0f);
    }
    if (stack.nodes().empty()) return nullptr;
    // Match convertImageForUpload(Rgba32LinearStraight) at the legacy
    // unknown-transfer boundary, after all effects have clamped to [0,1].
    stack.addNode(ArtifactCore::PointwiseNodeKind::SrgbToLinear);
    if (entry && entry->signature == signature && entry->output) {
      ++hits_;
      entry->used = requests_;
      entry->effectRevision = effectRevision;
      report();
      return entry->output->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
    }
    // Submit queued sprites before reusing/evicting a texture they reference.
    // Same-context resource transitions order subsequent compute and sampling;
    // no CPU readback or queue-idle wait is needed.
    renderer->flush();
    if (!pipeline_) {
      pipeline_ = renderer->createLayerBlendPipeline();
      if (!pipeline_ || !pipeline_->initialize()) {
        pipeline_.reset();
        return nullptr;
      }
    }
    if (!entry) {
      if (entries_.size() < 64) {
        entries_.push_back(Entry{});
        entry = entries_.last();
      } else {
        entry = &*std::min_element(entries_.begin(), entries_.end(),
            [](const Entry& a, const Entry& b) { return a.used < b.used; });
      }
      entry->owner = owner;
    }
    entry->signature.clear();
    entry->used = requests_;
    Diligent::TextureDesc desc;
    desc.Name = "Solid pointwise preview input";
    desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
    desc.Width = desc.Height = 1;
    desc.MipLevels = 1;
    desc.Format = Diligent::TEX_FORMAT_RGBA32_FLOAT;
    desc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
    desc.Usage = Diligent::USAGE_IMMUTABLE;
    Diligent::TextureSubResData data;
    data.pData = pixel.data();
    data.Stride = sizeof(pixel);
    Diligent::TextureData initial;
    initial.pSubResources = &data;
    initial.NumSubresources = 1;
    if (!entry->input || entry->sourceRgba != sourceRgba) {
      entry->input.Release();
      device->CreateTexture(desc, &initial, &entry->input);
      if (!entry->input) return nullptr;
      entry->sourceRgba = sourceRgba;
      ++uploads_;
    }
    if (!entry->output) {
      desc.Name = "Solid pointwise preview result";
      desc.Usage = Diligent::USAGE_DEFAULT;
      desc.BindFlags = Diligent::BIND_SHADER_RESOURCE | Diligent::BIND_UNORDERED_ACCESS;
      device->CreateTexture(desc, nullptr, &entry->output);
    }
    if (!entry->output) return nullptr;
    const auto segments = stack.segments(ArtifactCore::PointwiseAlphaMode::Straight);
    if (segments.size() != 1 || !stack.validate().valid) return nullptr;
    const auto plan = ArtifactCore::PointwiseEffectFusion::makeComputePlan(
        "diligent", "rgba32f", stack.nodes(), segments.front(), 1, 1);
    if (!pipeline_->updatePointwiseParameters(context, stack) ||
        !pipeline_->applyPointwise(context,
            entry->input->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE),
            entry->output->GetDefaultView(Diligent::TEXTURE_VIEW_UNORDERED_ACCESS),
            pipeline_->createPointwiseParameterBuffer(), plan)) return nullptr;
    entry->signature = signature;
    entry->effectRevision = effectRevision;
    ++dispatches_;
    report();
    return entry->output->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
  }

private:
  void report() const {
    if (requests_ != 1 && requests_ % 120 != 0) return;
    if (!profilingEnabled_) return;
    qInfo() << "[SolidPointwisePreview] requests=" << requests_ << "hits=" << hits_
            << "dispatches=" << dispatches_ << "uploadBytes=" << uploads_ * 16
            << "readbackBytes=0 idleWaits=0 entries=" << entries_.size();
  }
};

SolidPointwisePreviewCache::SolidPointwisePreviewCache()
    : impl_(new Impl) {}

SolidPointwisePreviewCache::~SolidPointwisePreviewCache() {
  delete impl_;
  impl_ = nullptr;
}

void SolidPointwisePreviewCache::clear(ArtifactIRenderer* renderer) {
  if (impl_) impl_->clear(renderer);
}

void* SolidPointwisePreviewCache::resolve(ArtifactAbstractLayer* layer,
                                          ArtifactIRenderer* renderer,
                                          const QRectF& bounds) {
  return impl_ ? impl_->resolve(layer, renderer, bounds) : nullptr;
}

} // namespace Artifact
