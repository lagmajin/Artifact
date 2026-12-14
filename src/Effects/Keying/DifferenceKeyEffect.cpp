module;
#include <algorithm>
#include <cmath>
#include <cstring>
#include <QColor>
#include <QString>
#include <QVariant>
#include <opencv2/opencv.hpp>
#include <vector>
#include <memory>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>

module Artifact.Effect.Keying.DifferenceKey;

import Artifact.Effect.ImplBase;
import Image.ImageF32x4_RGBA;
import Image.ImageF32x4RGBAWithCache;
import Image.GpuImageUpload;
import Graphics.SurfaceColorContract;
import ImageProcessing;
import Property.Abstract;
import Utils.String.UniString;
import Core.Parallel;
import Graphics.Compute;
import Graphics.GPUcomputeContext;
import Artifact.Render.DiligentDeviceManager;
import Memory.SharedPtr;

namespace Artifact {
using namespace ArtifactCore;

namespace {
// Resident path for the standard Difference Key matte. P0..P2 reference RGB,
// P3 threshold, P4 softness, P5 choke, P6 matte blur, P7 view mode. The
// header only emits this node while choke and blur are both disabled.
static constexpr const char* kDifferenceKeyResidentHlsl = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID)
{
  if (dtid.x >= g_Width || dtid.y >= g_Height) return;
  float4 foreground = (g_InputTexture[dtid.xy]).bgra;
  const float sourceAlpha = saturate(foreground.a);
  const float3 straight = sourceAlpha > 1e-6f
      ? foreground.rgb / sourceAlpha
      : float3(0.0f, 0.0f, 0.0f);
  const float distance = length(straight - float3(g_P0, g_P1, g_P2));
  const float matte = saturate((distance - g_P3) / max(g_P4, 0.001f));
  if ((int)g_P7 == 1) {
    g_OutputTexture[dtid.xy] = (float4(matte, matte, matte, 1.0f)).bgra;
  } else {
    const float outputAlpha = saturate(sourceAlpha * matte);
    g_OutputTexture[dtid.xy] = (float4(straight * outputAlpha, outputAlpha)).bgra;
  }
}
)";
} // namespace

void DifferenceKeyEffectCPUImpl::applyCPU(const ImageF32x4RGBAWithCache& src,
                                          ImageF32x4RGBAWithCache& dst) {
  const auto& image = src.image();
  const float* data = image.rgba32fData();
  if (!data || image.width() <= 0 || image.height() <= 0) { dst = src; return; }
  ImageF32x4_RGBA result = image;
  float* out = result.rgba32fData();
  if (!out) { dst = src; return; }
  Keying::DifferenceKeyParams params;
  params.refR = referenceColor_.r();
  params.refG = referenceColor_.g();
  params.refB = referenceColor_.b();
  params.threshold = threshold_;
  params.softness = softness_;
  params.choke = choke_;
  params.matteBlur = matteBlur_;
  params.viewMode = viewMode_;
  const Keying::DifferenceKeyBuffers buffers{data, out, image.width(), image.height(),
      image.colorDescriptor().channelOrder, image.colorDescriptor().alphaMode};
  if (!Keying::processDifferenceKey(buffers, params)) { dst = src; return; }
  dst = ImageF32x4RGBAWithCache(result);
}

class DifferenceKeyEffectGPUImpl final : public ArtifactEffectImplBase {
public:
  Keying::DifferenceKeyParams params_{};

  void applyCPU(const ImageF32x4RGBAWithCache& src,
                ImageF32x4RGBAWithCache& dst) override {
    const auto& image = src.image();
    const float* data = image.rgba32fData();
    if (!data || image.width() <= 0 || image.height() <= 0) { dst = src; return; }
    ImageF32x4_RGBA result = image;
    float* out = result.rgba32fData();
    if (!out) { dst = src; return; }
    const Keying::DifferenceKeyBuffers buffers{data, out, image.width(), image.height(),
        image.colorDescriptor().channelOrder, image.colorDescriptor().alphaMode};
    if (!Keying::processDifferenceKey(buffers, params_)) { dst = src; return; }
    dst = ImageF32x4RGBAWithCache(result);
  }

  void applyGPU(const ImageF32x4RGBAWithCache& src,
                ImageF32x4RGBAWithCache& dst) override {
    if (std::abs(params_.choke) > 1.0e-4f || params_.matteBlur > 1.0e-4f) {
      applyCPU(src, dst);
      return;
    }
    if (!acquireSharedRenderDeviceForCurrentBackend(device_, context_)) {
      applyCPU(src, dst);
      return;
    }
    const auto& srcImage = src.image();
    if (!srcImage.rgba32fData() || srcImage.width() <= 0 || srcImage.height() <= 0) {
      dst = src;
      return;
    }
    if (!gpuContext_) {
      gpuContext_ = std::make_unique<ArtifactCore::GpuContext>(device_, context_);
      executor_ = std::make_unique<ArtifactCore::ComputeExecutor>(*gpuContext_);
    }
    if (!executor_) {
      applyCPU(src, dst);
      return;
    }
    if (!paramsCB_) {
      Diligent::BufferDesc cbDesc;
      cbDesc.Name = "DifferenceKey/ParamsCB";
      cbDesc.Size = sizeof(ParamsCB);
      cbDesc.Usage = Diligent::USAGE_DYNAMIC;
      cbDesc.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
      cbDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
      device_->CreateBuffer(cbDesc, nullptr, &paramsCB_);
    }
    if (!paramsCB_) {
      applyCPU(src, dst);
      return;
    }
    static Diligent::ShaderResourceVariableDesc vars[] = {
      {Diligent::SHADER_TYPE_COMPUTE, "DiffParams", Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {Diligent::SHADER_TYPE_COMPUTE, "ForegroundTexture", Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {Diligent::SHADER_TYPE_COMPUTE, "OutputTexture", Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    if (!pipelineReady_) {
      ArtifactCore::ComputePipelineDesc desc;
      desc.name = "DifferenceKey/PSO";
      desc.shaderSource = kShader;
      desc.entryPoint = "main";
      desc.sourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
      desc.variables = vars;
      desc.variableCount = 3;
      desc.defaultVariableType = Diligent::SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
      if (!executor_->build(desc) || !executor_->createShaderResourceBinding(true) ||
          !executor_->setBuffer("DiffParams", paramsCB_)) {
        applyCPU(src, dst);
        return;
      }
      pipelineReady_ = true;
    }
    const auto upload = ArtifactCore::makeGpuImageUploadBuffer(srcImage.surfaceView(), ArtifactCore::GpuImageChannelOrder::Bgra);
    if (!upload.isValid()) { applyCPU(src, dst); return; }
    Diligent::RefCntAutoPtr<Diligent::ITexture> inputTex;
    if (!createFloatTexture(upload, srcImage.width(), srcImage.height(),
                            device_, &inputTex, "DifferenceKey/Input")) {
      applyCPU(src, dst);
      return;
    }
    Diligent::TextureDesc outDesc = inputTex->GetDesc();
    outDesc.Usage = Diligent::USAGE_DEFAULT;
    outDesc.BindFlags = Diligent::BIND_UNORDERED_ACCESS | Diligent::BIND_SHADER_RESOURCE;
    outDesc.Name = "DifferenceKey/Output";
    if (!outputTex_ || outputTex_->GetDesc().Width != outDesc.Width ||
        outputTex_->GetDesc().Height != outDesc.Height) {
      outputTex_.Release();
      device_->CreateTexture(outDesc, nullptr, &outputTex_);
    }
    if (!outputTex_) {
      applyCPU(src, dst);
      return;
    }
    void* mapped = nullptr;
    context_->MapBuffer(paramsCB_, Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD, mapped);
    if (!mapped) {
      applyCPU(src, dst);
      return;
    }
    ParamsCB cb{};
    cb.refR = params_.refR;
    cb.refG = params_.refG;
    cb.refB = params_.refB;
    cb.threshold = params_.threshold;
    cb.softness = std::max(params_.softness, 0.001f);
    cb.viewMode = params_.viewMode;
    cb.sourcePremultiplied = srcImage.colorDescriptor().alphaMode ==
        ArtifactCore::SurfaceAlphaMode::Premultiplied ? 1.0f : 0.0f;
    std::memcpy(mapped, &cb, sizeof(cb));
    context_->UnmapBuffer(paramsCB_, Diligent::MAP_WRITE);
    if (!executor_->setTextureView("ForegroundTexture",
            inputTex->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE)) ||
        !executor_->setTextureView("OutputTexture",
            outputTex_->GetDefaultView(Diligent::TEXTURE_VIEW_UNORDERED_ACCESS))) {
      applyCPU(src, dst);
      return;
    }
    auto attribs = ArtifactCore::ComputeExecutor::makeDispatchAttribs(
        outDesc.Width, outDesc.Height, 1, 16, 16, 1);
    executor_->dispatch(context_, attribs,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    if (!readbackTexture(device_, context_, outputTex_, dst,
                         "DifferenceKey/Staging", srcImage.colorDescriptor())) {
      applyCPU(src, dst);
    }
  }

private:
  Diligent::RefCntAutoPtr<Diligent::IRenderDevice> device_;
  Diligent::RefCntAutoPtr<Diligent::IDeviceContext> context_;
  Diligent::RefCntAutoPtr<Diligent::IBuffer> paramsCB_;
  Diligent::RefCntAutoPtr<Diligent::ITexture> outputTex_;
  std::unique_ptr<ArtifactCore::GpuContext> gpuContext_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> executor_;
  bool pipelineReady_ = false;

  struct ParamsCB {
    float refR = 0.0f;
    float refG = 0.0f;
    float refB = 0.0f;
    float threshold = 0.1f;
    float softness = 0.08f;
    int viewMode = 0;
    float sourcePremultiplied = 0.0f;
    float pad1 = 0.0f;
  };
  static_assert(sizeof(ParamsCB) == 32);

  static constexpr const char* kShader = R"(
Texture2D<float4> ForegroundTexture : register(t0);
RWTexture2D<float4> OutputTexture : register(u0);
cbuffer DiffParams : register(b0) {
  float3 RefColor; float Threshold; float Softness; int ViewMode;
  float SourcePremultiplied; float Pad;
};
[numthreads(16,16,1)] void main(uint3 id : SV_DispatchThreadID) {
  uint w, h; OutputTexture.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float4 fg = (ForegroundTexture[id.xy]).bgra;
  bool validAlpha = isfinite(fg.a);
  float sourceAlpha = validAlpha ? saturate(fg.a) : 0.0;
  bool validColor = all(isfinite(fg.rgb));
  float3 storedColor = validColor ? fg.rgb : 0.0;
  float3 straight = SourcePremultiplied > 0.5
      ? (sourceAlpha > 1e-6 ? storedColor / sourceAlpha : 0)
      : storedColor;
  float dist = length(straight - RefColor);
  float alpha = validColor && validAlpha
      ? saturate((dist - Threshold) / max(Softness, 0.001))
      : 0.0;
  if (ViewMode == 1) { OutputTexture[id.xy] = (float4(alpha, alpha, alpha, 1.0)).bgra; return; }
  float outputAlpha = sourceAlpha * alpha;
  float3 outputColor = SourcePremultiplied > 0.5
      ? straight * outputAlpha
      : storedColor;
  OutputTexture[id.xy] = (float4(outputColor, outputAlpha)).bgra;
})";

  static bool createFloatTexture(const ArtifactCore::GpuImageUploadBuffer& upload,
                                 int width, int height, Diligent::IRenderDevice* device,
                                 Diligent::ITexture** outTex, const char* name) {
    if (!upload.isValid() || width <= 0 || height <= 0 || !device || !outTex) return false;
    Diligent::TextureDesc desc;
    desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
    desc.Width = width;
    desc.Height = height;
    desc.Format = Diligent::TEX_FORMAT_RGBA32_FLOAT;
    desc.ArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleCount = 1;
    desc.Usage = Diligent::USAGE_IMMUTABLE;
    desc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
    desc.Name = name;
    Diligent::TextureSubResData sub{};
    sub.pData = upload.data();
    sub.Stride = static_cast<Diligent::Uint64>(upload.rowStride);
    Diligent::TextureData init{};
    init.pSubResources = &sub;
    init.NumSubresources = 1;
    device->CreateTexture(desc, &init, outTex);
    return *outTex != nullptr;
  }

  static bool readbackTexture(Diligent::IRenderDevice* device, Diligent::IDeviceContext* ctx,
                              Diligent::ITexture* src, ImageF32x4RGBAWithCache& dst,
                              const char* name, const auto& colorDescriptor) {
    if (!device || !ctx || !src) return false;
    const auto desc = src->GetDesc();
    Diligent::TextureDesc stagingDesc;
    stagingDesc.Type = Diligent::RESOURCE_DIM_TEX_2D;
    stagingDesc.Width = desc.Width;
    stagingDesc.Height = desc.Height;
    stagingDesc.Format = desc.Format;
    stagingDesc.ArraySize = 1;
    stagingDesc.MipLevels = 1;
    stagingDesc.SampleCount = 1;
    stagingDesc.Usage = Diligent::USAGE_STAGING;
    stagingDesc.CPUAccessFlags = Diligent::CPU_ACCESS_READ;
    stagingDesc.Name = name;
    Diligent::RefCntAutoPtr<Diligent::ITexture> staging;
    device->CreateTexture(stagingDesc, nullptr, &staging);
    if (!staging) return false;
    Diligent::CopyTextureAttribs copy(src, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                      staging, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    ctx->CopyTexture(copy);
    ctx->Flush();
    ctx->WaitForIdle();
    Diligent::MappedTextureSubresource mapped{};
    ctx->MapTextureSubresource(staging, 0, 0, Diligent::MAP_READ, Diligent::MAP_FLAG_NONE, nullptr, mapped);
    if (!mapped.pData || mapped.Stride == 0) return false;
    const bool copied = dst.image().setFromGpuBGRA32F(
        static_cast<const float*>(mapped.pData), static_cast<int>(desc.Width),
        static_cast<int>(desc.Height), static_cast<std::size_t>(mapped.Stride), colorDescriptor);
    ctx->UnmapTextureSubresource(staging, 0, 0);
    return copied;
  }
};

void DifferenceKeyEffect::syncGpuImpl() {
  auto* gpu = dynamic_cast<DifferenceKeyEffectGPUImpl*>(gpuImpl().get());
  if (!gpu) return;
  gpu->params_.refR = typedCpuImpl_->referenceColor().r();
  gpu->params_.refG = typedCpuImpl_->referenceColor().g();
  gpu->params_.refB = typedCpuImpl_->referenceColor().b();
  gpu->params_.threshold = typedCpuImpl_->threshold();
  gpu->params_.softness = typedCpuImpl_->softness();
  gpu->params_.choke = typedCpuImpl_->choke();
  gpu->params_.matteBlur = typedCpuImpl_->matteBlur();
  gpu->params_.viewMode = typedCpuImpl_->viewMode();
}

DifferenceKeyEffect::DifferenceKeyEffect() : ArtifactAbstractEffect() {
  typedCpuImpl_ = makeShared<DifferenceKeyEffectCPUImpl>();
  setCPUImpl(typedCpuImpl_);
  setGPUImpl(makeShared<DifferenceKeyEffectGPUImpl>());
  syncGpuImpl();
  setDisplayName("Difference Key");
  setEffectID("Effect.Keying.DifferenceKey");
  setPipelineStage(EffectPipelineStage::Rasterizer);
  setComputeMode(ComputeMode::AUTO);
  registerGpuGenericShader(
      DifferenceKeyEffect::kGpuGenericKey,
      GpuGenericShaderRecord{
          kDifferenceKeyResidentHlsl, "main", GpuGenericResourceKind::Filter});
}

std::vector<AbstractProperty> DifferenceKeyEffect::getProperties() const {
  std::vector<AbstractProperty> result;
  auto& color = result.emplace_back();
  color.setName("referenceColor");
  color.setDisplayLabel(QStringLiteral("Reference Color"));
  color.setType(PropertyType::Color);
  color.setTooltip(QStringLiteral(
      "RGB color to remove; pixels within the threshold distance become transparent."));
  const QColor current = QColor::fromRgbF(typedCpuImpl_->referenceColor().r(),
                                          typedCpuImpl_->referenceColor().g(),
                                          typedCpuImpl_->referenceColor().b(), 1.0);
  color.setDefaultValue(QVariant::fromValue(QColor(Qt::black)));
  color.setValue(QVariant::fromValue(current));
  const auto addFloat = [&](const char* name, float value, double defaultValue,
                            double hardMin, double hardMax, double step,
                            const QString& unit, const QString& label,
                            const QString& tooltip) {
    auto& property = result.emplace_back();
    property.setName(name);
    property.setDisplayLabel(label);
    property.setType(PropertyType::Float);
    property.setSoftRange(hardMin, hardMax);
    property.setHardRange(hardMin, hardMax);
    property.setStep(step);
    property.setUnit(unit);
    property.setTooltip(tooltip);
    property.setAnimatable(true);
    property.setDefaultValue(QVariant(defaultValue));
    property.setValue(QVariant(static_cast<double>(value)));
  };
  addFloat("threshold", typedCpuImpl_->threshold(), 0.1, 0.0, 1.732, 0.01,
           QString(), QStringLiteral("Threshold"),
           QStringLiteral("RGB distance from Reference Color where the matte transition begins."));
  addFloat("softness", typedCpuImpl_->softness(), 0.08, 0.001, 1.0, 0.001,
           QStringLiteral("%"), QStringLiteral("Softness"),
           QStringLiteral("Width of the transition from removed pixels to fully retained pixels."));
  addFloat("choke", typedCpuImpl_->choke(), 0.0, -1.0, 1.0, 0.01,
           QStringLiteral("%"), QStringLiteral("Choke"),
           QStringLiteral("Negative values dilate the matte; positive values erode it, up to about 3 px."));
  addFloat("matteBlur", typedCpuImpl_->matteBlur(), 0.0, 0.0, 2.0, 0.01,
           QStringLiteral("x"), QStringLiteral("Matte Blur"),
           QStringLiteral("Blend toward a 3x3 box-filtered matte; 0–2x maps to 0–100% blend."));
  auto& view = result.emplace_back();
  view.setName("viewMode");
  view.setDisplayLabel(QStringLiteral("View Mode"));
  view.setType(PropertyType::Integer);
  view.setSoftRange(0, 1);
  view.setHardRange(0, 1);
  view.setTooltip(QStringLiteral("Show the keyed result or the generated matte."));
  view.setAnimatable(false);
  view.setDefaultValue(QVariant(0));
  view.setValue(QVariant(typedCpuImpl_->viewMode()));
  return result;
}

void DifferenceKeyEffect::setPropertyValue(const UniString& name, const QVariant& value) {
  const QString property = name.toQString();
  bool synced = true;
  if (property == "referenceColor" && value.canConvert<QColor>()) {
    const QColor color = value.value<QColor>();
    if (!color.isValid()) {
      return;
    }
    typedCpuImpl_->setReferenceColor(FloatRGBA(color.redF(), color.greenF(), color.blueF(), color.alphaF()));
  } else if (property == "threshold") {
    const float raw = static_cast<float>(value.toDouble());
    typedCpuImpl_->setThreshold(std::isfinite(raw) ? std::clamp(raw, 0.0f, 1.732f) : 0.0f);
  } else if (property == "softness") {
    const float raw = static_cast<float>(value.toDouble());
    typedCpuImpl_->setSoftness(std::isfinite(raw) ? std::clamp(raw, 0.001f, 1.0f) : 0.001f);
  } else if (property == "choke") {
    const float raw = static_cast<float>(value.toDouble());
    typedCpuImpl_->setChoke(std::isfinite(raw) ? std::clamp(raw, -1.0f, 1.0f) : 0.0f);
  } else if (property == "matteBlur") {
    const float raw = static_cast<float>(value.toDouble());
    typedCpuImpl_->setMatteBlur(std::isfinite(raw) ? std::clamp(raw, 0.0f, 2.0f) : 0.0f);
  } else if (property == "viewMode") {
    typedCpuImpl_->setViewMode(value.toInt());
  } else {
    setCommonPropertyValue(property, value);
    synced = false;
  }
  if (synced) syncGpuImpl();
}

} // namespace Artifact
