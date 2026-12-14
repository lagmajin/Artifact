module;
#include "Render/MpmSurfaceVertex.hpp"
#include "ArtifactLocalFogShader.hpp"
#include "../../include/Render/LocalFogConstants.hpp"
#include "../../include/Render/HeightFogDeviceDepthPass.hpp"
#include "../../include/Render/HeightFogPerspectiveCamera.hpp"
#include <new>
#include <cstdio>
#include <utility>
#include <string>
#include <cstddef>
// ArtifactIRenderer maintenance rule:
// Do not rewrite the existing D3D12-specific path by guesswork.
// Do not replace this renderer with a Qt-only implementation.
// Extend backends carefully while preserving the current Diligent/D3D12 architecture.
#include <array>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <numbers>
#include <algorithm>
#include <atomic>
#include <limits>
#include <numeric>
#include <memory>
#include <optional>
#include <mutex>
#include <functional>
#include <exception>
#include <span>
#include <QImage>
#include <QByteArray>
#include <QThread>
#include <QFont>
#include <QColor>
#include <QPainter>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QElapsedTimer>
#include <QDebug>
#include <QLoggingCategory>
#include <QMutex>
#include <QMutexLocker>
#include <QRunnable>
#include <QWaitCondition>
#include <QThreadPool>
#include <QtConcurrent>
#include <QTransform>
#include <QMatrix4x4>
#include <QVector2D>
#include <QtGlobal>
#include <QVariant>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <wrl/client.h>
#include <windows.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Query.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/SwapChain.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngineD3D12/interface/EngineFactoryD3D12.h>
#include <DiligentCore/Graphics/GraphicsEngineD3D12/interface/RenderDeviceD3D12.h>
#include <DiligentCore/Graphics/GraphicsEngineVulkan/interface/EngineFactoryVk.h>
#include <DiligentCore/Common/interface/Float16.hpp>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Common/interface/BasicMath.hpp>
#include <Graphics/InstanceData.h>

module Artifact.Render.IRenderer;

import Graphics.Shader.Set;
import Graphics.Shader.Compile.Task;
import Graphics.Shader.Compute.HLSL.Blend;
import Mesh;
import Material.Material;
import Layer.Blend;
import Graphics.LayerBlendPipeline;
import Core.Scale.Zoom;
import Frame.Debug;
import Image.MultiChannelImage;
import Image.ImageF32x4_RGBA;
import Graphics.MeshRenderer;
import Light.IESProfile;
import Artifact.Render.DiligentDeviceManager;
import Artifact.Render.ShaderManager;
import Render.Shader.ViewerHelpers;
import Graphics.Compute;
import Artifact.Render.PrimitiveRenderer2D;
import Artifact.Render.PrimitiveRenderer3D;
import Artifact.Render.Config;
import Graphics.ParticleRenderer;
import Graphics.GPUcomputeContext;
import Artifact.Render.FinalPostProcess;
import Artifact.Render.DiligentImmediateSubmitter;
import Artifact.Render.RenderCommandBuffer;
import Core.Light;
import Math.Vec;
import Core.Parallel;
import ArtifactCore.Utils.PerformanceProfiler;
import Configuration.LayeredConfigStore;
import Color.TransferFunction;
import Memory.SharedPtr;

namespace Artifact
{
 using namespace Diligent;
 using namespace ArtifactCore;
 using float2 = Diligent::float2;

 Q_LOGGING_CATEGORY(particleRendererLog, "artifact.render.particles", QtInfoMsg)

 // Process-unique particle texture generation: renderer re-creation must never
 // let a cached layer id alias a texture owned by a different renderer.
 std::atomic<std::uint64_t> g_particleTextureGeneration{1};

namespace {
void waitForFenceCompletion(Diligent::IFence* fence, Diligent::Uint64 value)
{
  if (fence->GetCompletedValue() >= value) return;
  fence->Wait(value);
  // Some D3D12 dependency revisions retain a signaled manual-reset event
  // across Wait calls. An event wake alone is not proof of this copy's
  // completion. Keep the reusable readback slot mapped only after its value
  // has completed; yielding avoids a tight CPU loop on that compatibility path.
  while (fence->GetCompletedValue() < value)
    QThread::yieldCurrentThread();
}
  bool clonerGpuPlacementStartupEnabled()
  {
    static const bool enabled = [] {
      constexpr auto environmentName = "ARTIFACT_ENABLE_GPU_CLONER";
      constexpr auto configKey = "Render/ClonerGpuPlacement";
      const QByteArray environmentValue = qgetenv(environmentName);
      const QVariant configured = ArtifactCore::LayeredConfigStore::instance()
                                      .value(QString::fromLatin1(configKey));
      if (configured.isValid()) {
        if (!environmentValue.isEmpty()) {
          qWarning().noquote()
              << "[StartupFlags]" << environmentName << "is set in the environment but"
              << configKey << "is set in ArtifactStartup.json; the JSON value wins.";
        }
        return configured.toBool();
      }
      if (environmentValue.isEmpty()) {
        return false;
      }
      bool ok = false;
      const int parsed = environmentValue.toInt(&ok);
      return ok && parsed != 0;
    }();
    return enabled;
  }

  QImage extractRgbaChannelToGray(const QImage& image, int channelOffset)
  {
    if (image.isNull() || channelOffset < 0 || channelOffset >= 4) {
      return {};
    }

    const QImage rgba = (image.format() == QImage::Format_RGBA8888)
                            ? image
                            : image.convertToFormat(QImage::Format_RGBA8888);
    QImage channelImage(rgba.width(), rgba.height(), QImage::Format_Grayscale8);
    const auto* sourceBits = rgba.constBits();
    const int sourceStride = rgba.bytesPerLine();
    auto* outputBits = channelImage.bits();
    const int outputStride = channelImage.bytesPerLine();
    ArtifactCore::Parallel::ForPixels(0, rgba.height(), rgba.width(), rgba.height(), [&](int y) {
      const auto* sourceRow = sourceBits + y * sourceStride;
      auto* outputRow = outputBits + y * outputStride;
      for (int x = 0; x < rgba.width(); ++x) {
        outputRow[x] = sourceRow[x * 4 + channelOffset];
      }
    });
    return channelImage;
  }

  QImage extractRgbaMaxRgbToGray(const QImage& image)
  {
    if (image.isNull()) {
      return {};
    }

    const QImage rgba = (image.format() == QImage::Format_RGBA8888)
                            ? image
                            : image.convertToFormat(QImage::Format_RGBA8888);
    QImage channelImage(rgba.width(), rgba.height(), QImage::Format_Grayscale8);
    const auto* sourceBits = rgba.constBits();
    const int sourceStride = rgba.bytesPerLine();
    auto* outputBits = channelImage.bits();
    const int outputStride = channelImage.bytesPerLine();
    ArtifactCore::Parallel::ForPixels(0, rgba.height(), rgba.width(), rgba.height(), [&](int y) {
      const auto* sourceRow = sourceBits + y * sourceStride;
      auto* outputRow = outputBits + y * outputStride;
      for (int x = 0; x < rgba.width(); ++x) {
        outputRow[x] = std::max({sourceRow[x * 4 + 0], sourceRow[x * 4 + 1],
                                 sourceRow[x * 4 + 2]});
      }
    });
    return channelImage;
  }

  class ScopedGpuDebugGroup {
  public:
   ScopedGpuDebugGroup(IDeviceContext* context, const char* name)
       : context_(context)
   {
    if (context_ && name) context_->BeginDebugGroup(name);
   }
   ~ScopedGpuDebugGroup()
   {
    if (context_) context_->EndDebugGroup();
   }
   ScopedGpuDebugGroup(const ScopedGpuDebugGroup&) = delete;
   ScopedGpuDebugGroup& operator=(const ScopedGpuDebugGroup&) = delete;
  private:
   IDeviceContext* context_ = nullptr;
  };

  void reportLiveD3D12Objects(Diligent::IRenderDevice* device)
  {
#if D3D12_SUPPORTED
    if (device == nullptr) {
      return;
    }
    RefCntAutoPtr<IRenderDeviceD3D12> deviceD3D12{device, IID_RenderDeviceD3D12};
    if (!deviceD3D12) {
      return;
    }
    ID3D12Device* d3d12Device = deviceD3D12->GetD3D12Device();
    if (d3d12Device == nullptr) {
      return;
    }
    Microsoft::WRL::ComPtr<ID3D12DebugDevice> debugDevice;
    if (FAILED(d3d12Device->QueryInterface(IID_PPV_ARGS(&debugDevice))) || !debugDevice) {
      return;
    }
    debugDevice->ReportLiveDeviceObjects(D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL);
#else
    (void)device;
#endif
  }

  Diligent::float2 toDiligentFloat2(Detail::float2 value) { return { value.x, value.y }; }
  Detail::float2 toDetailFloat2(Diligent::float2 value)   { return { value.x, value.y }; }

  bool nearlyEqual(float a, float b, float epsilon = 0.0001f) {
    return std::abs(a - b) <= epsilon;
  }

  constexpr size_t kArtifactChannelCount =
      static_cast<size_t>(ArtifactIRenderer::ChannelType::Custom) + 1;

  constexpr bool isBaseRgbaChannel(ArtifactIRenderer::ChannelType type)
  {
    return type == ArtifactIRenderer::ChannelType::Red ||
           type == ArtifactIRenderer::ChannelType::Green ||
           type == ArtifactIRenderer::ChannelType::Blue ||
           type == ArtifactIRenderer::ChannelType::Alpha;
  }

  constexpr bool isAuxiliarySingleChannel(ArtifactIRenderer::ChannelType type)
  {
    return type == ArtifactIRenderer::ChannelType::Emission ||
           type == ArtifactIRenderer::ChannelType::ObjectId ||
           type == ArtifactIRenderer::ChannelType::MaterialId;
  }

  constexpr bool isAuxiliaryColorChannel(ArtifactIRenderer::ChannelType type)
  {
    return type == ArtifactIRenderer::ChannelType::NormalX ||
           type == ArtifactIRenderer::ChannelType::NormalY ||
           type == ArtifactIRenderer::ChannelType::NormalZ ||
           type == ArtifactIRenderer::ChannelType::VelocityX ||
           type == ArtifactIRenderer::ChannelType::VelocityY ||
           type == ArtifactIRenderer::ChannelType::AlbedoR ||
           type == ArtifactIRenderer::ChannelType::AlbedoG ||
           type == ArtifactIRenderer::ChannelType::AlbedoB ||
           type == ArtifactIRenderer::ChannelType::PositionX ||
           type == ArtifactIRenderer::ChannelType::PositionY ||
           type == ArtifactIRenderer::ChannelType::PositionZ ||
           type == ArtifactIRenderer::ChannelType::U ||
           type == ArtifactIRenderer::ChannelType::V ||
           type == ArtifactIRenderer::ChannelType::Custom;
  }

  constexpr std::array<bool, kArtifactChannelCount> makeDefaultChannelFlags()
  {
    std::array<bool, kArtifactChannelCount> flags{};
    flags[static_cast<size_t>(ArtifactIRenderer::ChannelType::Red)] = true;
    flags[static_cast<size_t>(ArtifactIRenderer::ChannelType::Green)] = true;
    flags[static_cast<size_t>(ArtifactIRenderer::ChannelType::Blue)] = true;
    flags[static_cast<size_t>(ArtifactIRenderer::ChannelType::Alpha)] = true;
    return flags;
  }

  ArtifactCore::ChannelType toCoreChannel(ArtifactIRenderer::ChannelType type)
  {
    switch (type) {
    case ArtifactIRenderer::ChannelType::Red:        return ArtifactCore::ChannelType::Red;
    case ArtifactIRenderer::ChannelType::Green:      return ArtifactCore::ChannelType::Green;
    case ArtifactIRenderer::ChannelType::Blue:       return ArtifactCore::ChannelType::Blue;
    case ArtifactIRenderer::ChannelType::Alpha:      return ArtifactCore::ChannelType::Alpha;
    case ArtifactIRenderer::ChannelType::Depth:      return ArtifactCore::ChannelType::Depth;
    case ArtifactIRenderer::ChannelType::NormalX:    return ArtifactCore::ChannelType::NormalX;
    case ArtifactIRenderer::ChannelType::NormalY:    return ArtifactCore::ChannelType::NormalY;
    case ArtifactIRenderer::ChannelType::NormalZ:    return ArtifactCore::ChannelType::NormalZ;
    case ArtifactIRenderer::ChannelType::VelocityX:  return ArtifactCore::ChannelType::VelocityX;
    case ArtifactIRenderer::ChannelType::VelocityY:  return ArtifactCore::ChannelType::VelocityY;
    case ArtifactIRenderer::ChannelType::ObjectId:   return ArtifactCore::ChannelType::ObjectId;
    case ArtifactIRenderer::ChannelType::MaterialId: return ArtifactCore::ChannelType::MaterialId;
    case ArtifactIRenderer::ChannelType::AlbedoR:    return ArtifactCore::ChannelType::AlbedoR;
    case ArtifactIRenderer::ChannelType::AlbedoG:    return ArtifactCore::ChannelType::AlbedoG;
    case ArtifactIRenderer::ChannelType::AlbedoB:    return ArtifactCore::ChannelType::AlbedoB;
    case ArtifactIRenderer::ChannelType::Emission:   return ArtifactCore::ChannelType::Emission;
    case ArtifactIRenderer::ChannelType::PositionX:  return ArtifactCore::ChannelType::PositionX;
    case ArtifactIRenderer::ChannelType::PositionY:  return ArtifactCore::ChannelType::PositionY;
    case ArtifactIRenderer::ChannelType::PositionZ:  return ArtifactCore::ChannelType::PositionZ;
    case ArtifactIRenderer::ChannelType::U:          return ArtifactCore::ChannelType::U;
    case ArtifactIRenderer::ChannelType::V:          return ArtifactCore::ChannelType::V;
    case ArtifactIRenderer::ChannelType::Custom:     return ArtifactCore::ChannelType::Custom;
    }
    return ArtifactCore::ChannelType::Custom;
  }

  int rgbaOffsetForChannel(ArtifactIRenderer::ChannelType type)
  {
    switch (type) {
    case ArtifactIRenderer::ChannelType::Red:   return 0;
    case ArtifactIRenderer::ChannelType::Green: return 1;
    case ArtifactIRenderer::ChannelType::Blue:  return 2;
    case ArtifactIRenderer::ChannelType::Alpha: return 3;
    case ArtifactIRenderer::ChannelType::NormalX: return 0;
    case ArtifactIRenderer::ChannelType::NormalY: return 1;
    case ArtifactIRenderer::ChannelType::NormalZ: return 2;
    case ArtifactIRenderer::ChannelType::VelocityX: return 0;
    case ArtifactIRenderer::ChannelType::VelocityY: return 1;
    case ArtifactIRenderer::ChannelType::AlbedoR: return 0;
    case ArtifactIRenderer::ChannelType::AlbedoG: return 1;
    case ArtifactIRenderer::ChannelType::AlbedoB: return 2;
    case ArtifactIRenderer::ChannelType::PositionX: return 0;
    case ArtifactIRenderer::ChannelType::PositionY: return 1;
    case ArtifactIRenderer::ChannelType::PositionZ: return 2;
    case ArtifactIRenderer::ChannelType::U: return 0;
    case ArtifactIRenderer::ChannelType::V: return 1;
    default: return -1;
    }
  }

  uint8_t linearToSrgb8(float value)
  {
    constexpr size_t kLutSize = 4096;
    static const std::array<uint8_t, kLutSize> lut = [] {
      std::array<uint8_t, kLutSize> table{};
      for (size_t i = 0; i < kLutSize; ++i) {
        const float x = static_cast<float>(i) / static_cast<float>(kLutSize - 1);
        table[i] = static_cast<uint8_t>(
            ArtifactCore::ColorTransferFunction::encode(
                x, ArtifactCore::TransferFunction::Gamma22) * 255.0f + 0.5f);
      }
      return table;
    }();

    const float clamped = std::clamp(value, 0.0f, 1.0f);
    const size_t index = static_cast<size_t>(clamped * static_cast<float>(kLutSize - 1) + 0.5f);
    return lut[std::min(index, kLutSize - 1)];
  }

  float polygonSignedArea(const std::vector<Detail::float2>& points)
  {
    if (points.size() < 3) {
      return 0.0f;
    }
    double area = 0.0;
    for (size_t i = 0; i < points.size(); ++i) {
      const auto& a = points[i];
      const auto& b = points[(i + 1) % points.size()];
      area += (static_cast<double>(a.x) * static_cast<double>(b.y)) -
              (static_cast<double>(b.x) * static_cast<double>(a.y));
    }
    return static_cast<float>(area * 0.5);
  }

  float cross2d(const Detail::float2& a, const Detail::float2& b, const Detail::float2& c)
  {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
  }

  bool pointInTriangle(const Detail::float2& p, const Detail::float2& a,
                       const Detail::float2& b, const Detail::float2& c)
  {
    const float area1 = cross2d(p, a, b);
    const float area2 = cross2d(p, b, c);
    const float area3 = cross2d(p, c, a);
    const bool hasNeg = (area1 < 0.0f) || (area2 < 0.0f) || (area3 < 0.0f);
    const bool hasPos = (area1 > 0.0f) || (area2 > 0.0f) || (area3 > 0.0f);
    return !(hasNeg && hasPos);
  }

  std::vector<std::array<int, 3>> triangulatePolygon(const std::vector<Detail::float2>& points)
  {
    std::vector<std::array<int, 3>> triangles;
    if (points.size() < 3) {
      return triangles;
    }

    std::vector<int> indices(points.size());
    std::iota(indices.begin(), indices.end(), 0);
    const bool ccw = polygonSignedArea(points) >= 0.0f;
    int guard = 0;
    while (indices.size() > 2 && guard < 4096) {
      ++guard;
      bool earFound = false;
      const int m = static_cast<int>(indices.size());
      for (int i = 0; i < m; ++i) {
        const int i0 = indices[(i + m - 1) % m];
        const int i1 = indices[i];
        const int i2 = indices[(i + 1) % m];
        const Detail::float2& a = points[static_cast<size_t>(i0)];
        const Detail::float2& b = points[static_cast<size_t>(i1)];
        const Detail::float2& c = points[static_cast<size_t>(i2)];
        const float cross = cross2d(a, b, c);
        if (ccw ? (cross <= 1e-6f) : (cross >= -1e-6f)) {
          continue;
        }
        bool containsPoint = false;
        for (int j = 0; j < m; ++j) {
          const int idx = indices[j];
          if (idx == i0 || idx == i1 || idx == i2) {
            continue;
          }
          if (pointInTriangle(points[static_cast<size_t>(idx)], a, b, c)) {
            containsPoint = true;
            break;
          }
        }
        if (containsPoint) {
          continue;
        }
        triangles.push_back({i0, i1, i2});
        indices.erase(indices.begin() + i);
        earFound = true;
        break;
      }
      if (!earFound) {
        break;
      }
    }

    if (triangles.empty()) {
      for (size_t i = 1; i + 1 < points.size(); ++i) {
        triangles.push_back({0, static_cast<int>(i), static_cast<int>(i + 1)});
      }
    }
    return triangles;
  }
 }

  bool resolveReadbackSourceTexture(
      ITextureView* sourceView,
      ITexture* layerTexture,
      int offlineWidth,
      int offlineHeight,
      ISwapChain* swapChain,
      ITexture*& outTexture,
      Uint32& outWidth,
      Uint32& outHeight)
  {
    outTexture = nullptr;
    outWidth = 0;
    outHeight = 0;

    if (sourceView) {
      outTexture = sourceView->GetTexture();
      if (!outTexture) {
        return false;
      }
      const auto& desc = outTexture->GetDesc();
      outWidth = desc.Width;
      outHeight = desc.Height;
      return outWidth > 0 && outHeight > 0;
    }

    if (layerTexture && offlineWidth > 0 && offlineHeight > 0) {
      outTexture = layerTexture;
      outWidth = static_cast<Uint32>(offlineWidth);
      outHeight = static_cast<Uint32>(offlineHeight);
      return true;
    }

    if (layerTexture) {
      outTexture = layerTexture;
      const auto& desc = outTexture->GetDesc();
      outWidth = desc.Width;
      outHeight = desc.Height;
      return outWidth > 0 && outHeight > 0;
    }

    if (swapChain) {
      if (auto* rtv = swapChain->GetCurrentBackBufferRTV()) {
        outTexture = rtv->GetTexture();
        if (!outTexture) {
          return false;
        }
        const auto& desc = outTexture->GetDesc();
        outWidth = desc.Width;
        outHeight = desc.Height;
        return outWidth > 0 && outHeight > 0;
      }
    }

    return false;
  }

 // ---------------------------------------------------------------------------
 // Impl
 // ---------------------------------------------------------------------------
 class ArtifactIRenderer::Impl
 {
 public:
  class ImmediateContextPassWorker final : public QRunnable {
  public:
    using Pass = bool (*)(void *);

    ImmediateContextPassWorker() {
      setAutoDelete(false);
      pool_.setMaxThreadCount(1);
      pool_.setExpiryTimeout(-1);
    }

    ~ImmediateContextPassWorker() override { shutdown(); }

    bool execute(void *userData, Pass pass) {
      if (!userData || !pass) return false;
      QMutexLocker lock(&mutex_);
      if (stopping_) return false;
      if (!started_) {
        started_ = true;
        pool_.start(this);
        while (!workerReady_ && !stopping_) ready_.wait(&mutex_);
      }
      if (stopping_) return false;
      while (jobPending_ || jobRunning_ || jobComplete_) {
        done_.wait(&mutex_);
      }
      callback_ = pass;
      userData_ = userData;
      jobComplete_ = false;
      jobPending_ = true;
      exception_ = nullptr;
      workReady_.wakeOne();
      while (!jobComplete_ && !stopping_) done_.wait(&mutex_);
      const bool succeeded = jobComplete_ && passResult_ && !exception_;
      const auto error = exception_;
      callback_ = nullptr;
      userData_ = nullptr;
      jobComplete_ = false;
      done_.wakeAll();
      lock.unlock();
      if (error) std::rethrow_exception(error);
      return succeeded;
    }

    quintptr lastExecutionThreadId() const noexcept {
      return lastExecutionThreadId_.load(std::memory_order_acquire);
    }

    void shutdown() {
      {
        QMutexLocker lock(&mutex_);
        if (!stopping_) {
          stopping_ = true;
          workReady_.wakeAll();
          ready_.wakeAll();
          done_.wakeAll();
        }
      }
      pool_.waitForDone();
    }

    void run() override {
      QMutexLocker lock(&mutex_);
      workerReady_ = true;
      ready_.wakeAll();
      while (!stopping_) {
        while (!stopping_ && !jobPending_) workReady_.wait(&mutex_);
        if (stopping_) break;
        const auto callback = callback_;
        void *const userData = userData_;
        jobPending_ = false;
        jobRunning_ = true;
        lastExecutionThreadId_.store(
            reinterpret_cast<quintptr>(QThread::currentThreadId()),
            std::memory_order_release);
        lock.unlock();
        std::exception_ptr error;
        bool passResult = false;
        try {
          passResult = callback && callback(userData);
        } catch (...) {
          error = std::current_exception();
        }
        lock.relock();
        jobRunning_ = false;
        passResult_ = passResult;
        exception_ = error;
        jobComplete_ = true;
        done_.wakeAll();
      }
      workerReady_ = false;
      done_.wakeAll();
    }

  private:
    QMutex mutex_;
    QWaitCondition workReady_;
    QWaitCondition ready_;
    QWaitCondition done_;
    QThreadPool pool_;
    Pass callback_ = nullptr;
    void *userData_ = nullptr;
    std::exception_ptr exception_;
    std::atomic<quintptr> lastExecutionThreadId_{0};
    bool passResult_ = false;
    bool started_ = false;
    bool workerReady_ = false;
    bool jobPending_ = false;
    bool jobRunning_ = false;
    bool jobComplete_ = false;
    bool stopping_ = false;
  };

  class DeferredPacketRecordWorker final : public QRunnable {
  public:
    using ContextWorkRecorder = ArtifactIRenderer::DeferredContextWorkRecorder;
    enum class JobKind : std::uint8_t { None, PacketBuffer, ContextWork };

    DeferredPacketRecordWorker() {
      setAutoDelete(false);
      pool_.setMaxThreadCount(1);
      pool_.setExpiryTimeout(-1);
    }

    ~DeferredPacketRecordWorker() override { shutdown(); }

    bool initialize(RefCntAutoPtr<IRenderDevice> device,
                    ShaderManager& shaderManager,
                    TEXTURE_FORMAT rtvFormat) {
      if (initialized_) return true;
      if (!device) return false;

      device_ = device;
      primitiveRenderer3D_.createBuffers(device, rtvFormat);
      primitiveRenderer3D_.setPSOs(shaderManager, true);
      submitter_.setPrimitiveRenderer3D(&primitiveRenderer3D_, true);
      submitter_.createBuffers(device, rtvFormat);
      submitter_.setPSOs(shaderManager);
      submitter_.setFrameCostStats(nullptr);
      if (!warmup()) {
        shutdown();
        return false;
      }
      initialized_ = true;
      return true;
    }

    bool canSubmit(const RenderCommandBuffer& buffer,
                   Uint32 additionalGizmoVertexCount = 0,
                   Uint32 minimumWorkUnits = 16) const noexcept {
      return initialized_ && submitter_.canRecordDeferred(
                                 buffer, additionalGizmoVertexCount,
                                 minimumWorkUnits);
    }

    bool contextWorkInProgress() const {
      return contextWorkActive_.load(std::memory_order_acquire);
    }
    quint64 contextWorkStartCount() const {
      return contextWorkStartCount_.load(std::memory_order_acquire);
    }

    void setParticleRenderer(ArtifactCore::ParticleRenderer* renderer) {
      submitter_.setParticleRenderer(renderer);
    }

    bool startRecording(RenderCommandBuffer& buffer,
                        IDeviceContext* immediateContext,
                        const RenderViewportState& viewportState,
                        const QMatrix4x4& viewMatrix,
                        const QMatrix4x4& projectionMatrix,
                        PrimitiveRenderer3D* pendingGizmoSource = nullptr,
                        Uint32 minimumWorkUnits = 16) {
      const Uint32 pendingGizmoVertexCount = pendingGizmoSource
          ? pendingGizmoSource->pendingGizmoVertexCount()
          : 0u;
      if (!immediateContext ||
          !canSubmit(buffer, pendingGizmoVertexCount, minimumWorkUnits)) {
        return false;
      }
      QMutexLocker lock(&mutex_);
      if (active_ && !completed_) return false;
      if (active_) {
        commandList_ = nullptr;
        buffer_ = nullptr;
        active_ = false;
      }
      if (pendingGizmoVertexCount > 0) {
        if (primitiveRenderer3D_.pendingGizmoVertexCount() != 0 ||
            !primitiveRenderer3D_.prepareGizmoGeometryCapacity(
                pendingGizmoVertexCount)) {
          return false;
        }
        pendingGizmoSource->swapPendingGizmoGeometry(primitiveRenderer3D_);
      }
      active_ = true;
      jobKind_ = JobKind::PacketBuffer;
      contextWorkRecorder_ = nullptr;
      contextWorkUserData_ = nullptr;
      warmupPending_ = false;
      buffer_ = &buffer;
      packetCount_ = buffer.packets().size();
      viewportState_ = viewportState;
      viewMatrix_ = viewMatrix;
      projectionMatrix_ = projectionMatrix;
      immediateContextId_ = immediateContext->GetDesc().ContextId;
      minimumWorkUnits_ = minimumWorkUnits;
      recordReady_ = false;
      executeAcknowledged_ = false;
      executeSucceeded_ = false;
      completed_ = false;
      recorded_ = false;
      commandList_ = nullptr;
      pool_.start(this);
      return true;
    }

    bool startContextWork(void *userData, ContextWorkRecorder recorder,
                          IDeviceContext *immediateContext) {
      if (!initialized_ || !userData || !recorder || !immediateContext ||
          !deferredWorkContext_) {
        return false;
      }
      QMutexLocker lock(&mutex_);
      if (active_ && !completed_) return false;
      if (active_) {
        commandList_ = nullptr;
        buffer_ = nullptr;
        active_ = false;
      }
      active_ = true;
      jobKind_ = JobKind::ContextWork;
      contextWorkActive_.store(false, std::memory_order_release);
      contextWorkRecorder_ = recorder;
      contextWorkUserData_ = userData;
      warmupPending_ = false;
      immediateContextId_ = immediateContext->GetDesc().ContextId;
      packetCount_ = 0;
      minimumWorkUnits_ = 0;
      recordReady_ = false;
      executeAcknowledged_ = false;
      executeSucceeded_ = false;
      completed_ = false;
      recorded_ = false;
      commandList_ = nullptr;
      pool_.start(this);
      return true;
    }

    bool executeAndWait(IDeviceContext* immediateContext) {
      if (!immediateContext) return false;
      QMutexLocker lock(&mutex_);
      if (!active_ || warmupPending_) return false;
      while (!recordReady_) ready_.wait(&mutex_);
      const bool recorded = recorded_ && commandList_;
      RenderCommandBuffer* const buffer = buffer_;
      ICommandList* commandList = commandList_.RawPtr();
      lock.unlock();
      if (recorded) {
        immediateContext->ExecuteCommandLists(1, &commandList);
      }
      lock.relock();
      executeAcknowledged_ = true;
      executeSucceeded_ = recorded;
      ready_.wakeAll();
      while (!completed_) done_.wait(&mutex_);

      commandList_ = nullptr;
      buffer_ = nullptr;
      active_ = false;
      jobKind_ = JobKind::None;
      contextWorkRecorder_ = nullptr;
      contextWorkUserData_ = nullptr;
      lock.unlock();
      if (recorded && buffer) buffer->reset();
      return recorded;
    }

    bool executeAndRelease(IDeviceContext* immediateContext) {
      if (!immediateContext) return false;
      QMutexLocker lock(&mutex_);
      if (!active_ || warmupPending_) return false;
      static const bool profileDeferredWorkerStages = [] {
        return qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") &&
               qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") !=
                   QStringLiteral("0");
      }();
      static thread_local unsigned int deferredWorkerReadyWaitSamples = 0;
      const bool sampleReadyWait = profileDeferredWorkerStages &&
                                   deferredWorkerReadyWaitSamples < 4096;
      QElapsedTimer readyWaitTimer;
      if (sampleReadyWait) readyWaitTimer.start();
      while (!recordReady_) ready_.wait(&mutex_);
      if (sampleReadyWait) {
        std::fprintf(stderr,
            "[VideoPreviewDeferredWorkerProfile] stage=recordReadyWait packets=%llu elapsedMs=%.3f\n",
            static_cast<unsigned long long>(packetCount_),
            readyWaitTimer.nsecsElapsed() / 1.0e6);
        ++deferredWorkerReadyWaitSamples;
      }
      const bool recorded = recorded_ && commandList_;
      RenderCommandBuffer* const buffer = buffer_;
      const auto packetCount = buffer ? buffer->packets().size() : 0;
      ICommandList* commandList = commandList_.RawPtr();
      lock.unlock();
      static thread_local unsigned int deferredWorkerExecuteSamples = 0;
      const bool sampleExecute = profileDeferredWorkerStages &&
                                 deferredWorkerExecuteSamples < 4096;
      QElapsedTimer executeTimer;
      if (sampleExecute) executeTimer.start();
      if (recorded) {
        immediateContext->ExecuteCommandLists(1, &commandList);
      }
      if (sampleExecute) {
        std::fprintf(stderr,
            "[VideoPreviewDeferredWorkerProfile] stage=executeSubmit packets=%llu elapsedMs=%.3f\n",
            static_cast<unsigned long long>(packetCount),
            executeTimer.nsecsElapsed() / 1.0e6);
        ++deferredWorkerExecuteSamples;
      }
      lock.relock();
      executeAcknowledged_ = true;
      executeSucceeded_ = recorded;
      ready_.wakeAll();
      if (!recorded) {
        while (!completed_) done_.wait(&mutex_);
        commandList_ = nullptr;
        buffer_ = nullptr;
        active_ = false;
        jobKind_ = JobKind::None;
        contextWorkRecorder_ = nullptr;
        contextWorkUserData_ = nullptr;
        lock.unlock();
        return false;
      }
      lock.unlock();

      // The worker no longer reads the packet buffer after publishing the
      // command list. It can finish its deferred frame while the immediate
      // owner submits later packets and presents this frame.
      if (buffer) buffer->reset();
      return true;
    }

    bool submit(RenderCommandBuffer& buffer, IDeviceContext* immediateContext,
                const RenderViewportState& viewportState,
                const QMatrix4x4& viewMatrix,
                const QMatrix4x4& projectionMatrix,
                PrimitiveRenderer3D* pendingGizmoSource = nullptr) {
      if (!startRecording(buffer, immediateContext, viewportState,
                          viewMatrix, projectionMatrix,
                          pendingGizmoSource)) return false;
      return executeAndWait(immediateContext);
    }

    Uint32 pendingGizmoVertexCount() const {
      return primitiveRenderer3D_.pendingGizmoVertexCount();
    }

    void flushPendingGizmo(IDeviceContext* context, ITextureView* targetRTV) {
      if (context && targetRTV &&
          primitiveRenderer3D_.pendingGizmoVertexCount() > 0) {
        primitiveRenderer3D_.flushGizmo3DWithContext(context, targetRTV);
      }
    }

    bool hasActiveJob() const {
      QMutexLocker lock(&mutex_);
      return active_ && !warmupPending_;
    }

    bool waitForPacketJobCompletion() {
      QMutexLocker lock(&mutex_);
      if (!active_) return true;
      if (jobKind_ != JobKind::PacketBuffer || warmupPending_) return false;
      while (!completed_) done_.wait(&mutex_);
      return true;
    }

    void shutdown() {
      cancelAndWait();
      pool_.waitForDone();
      submitter_.setParticleRenderer(nullptr);
      submitter_.setPrimitiveRenderer3D(nullptr);
      submitter_.destroy();
      primitiveRenderer3D_.destroy();
      deferredWorkContext_ = nullptr;
      device_ = nullptr;
      initialized_ = false;
    }

    void cancelAndWait() {
      QMutexLocker lock(&mutex_);
      if (!active_ || warmupPending_) return;
      if (!executeAcknowledged_) {
        while (!recordReady_) ready_.wait(&mutex_);
        executeSucceeded_ = false;
        executeAcknowledged_ = true;
        ready_.wakeAll();
      }
      while (!completed_) done_.wait(&mutex_);
      RenderCommandBuffer* const buffer = buffer_;
      commandList_ = nullptr;
      buffer_ = nullptr;
      active_ = false;
      jobKind_ = JobKind::None;
      contextWorkRecorder_ = nullptr;
      contextWorkUserData_ = nullptr;
      lock.unlock();
      if (buffer) buffer->reset();
    }

    void run() override {
      QMutexLocker lock(&mutex_);
      if (warmupPending_) {
        warmupPending_ = false;
        RefCntAutoPtr<IDeviceContext> deferredContext;
        RefCntAutoPtr<IDeviceContext> deferredWorkContext;
        if (device_) device_->CreateDeferredContext(&deferredContext);
        if (device_) device_->CreateDeferredContext(&deferredWorkContext);
        warmupSuccess_ = deferredContext != nullptr &&
                         deferredWorkContext != nullptr;
        if (warmupSuccess_) {
          submitter_.setDeferredContext(std::move(deferredContext));
          deferredWorkContext_ = std::move(deferredWorkContext);
        }
        completed_ = true;
        done_.wakeAll();
        return;
      }

      RenderCommandBuffer* buffer = buffer_;
      const auto packetCount = packetCount_;
      const Uint32 contextId = immediateContextId_;
      const Uint32 minimumWorkUnits = minimumWorkUnits_;
      const JobKind jobKind = jobKind_;
      const ContextWorkRecorder contextWorkRecorder = contextWorkRecorder_;
      void *const contextWorkUserData = contextWorkUserData_;
      const RenderViewportState viewportState = viewportState_;
      const QMatrix4x4 viewMatrix = viewMatrix_;
      const QMatrix4x4 projectionMatrix = projectionMatrix_;
      lock.unlock();

      if (jobKind == JobKind::ContextWork) {
        contextWorkActive_.store(true, std::memory_order_release);
        contextWorkStartCount_.fetch_add(1, std::memory_order_release);
      }
      RefCntAutoPtr<ICommandList> recordedCommandList;
      bool recorded = false;
      try {
        if (jobKind == JobKind::PacketBuffer && buffer) {
          primitiveRenderer3D_.setCameraMatrices(viewMatrix, projectionMatrix);
          submitter_.setViewportState(viewportState);
          recorded = submitter_.recordDeferred(
              *buffer, contextId, recordedCommandList, minimumWorkUnits);
        } else if (jobKind == JobKind::ContextWork && contextWorkRecorder &&
                   contextWorkUserData && deferredWorkContext_) {
          deferredWorkContext_->Begin(contextId);
          recorded = contextWorkRecorder(contextWorkUserData,
                                          deferredWorkContext_.RawPtr());
          deferredWorkContext_->FinishCommandList(&recordedCommandList);
          recorded = recorded && recordedCommandList != nullptr;
        }
      } catch (...) {
        recorded = false;
        if (jobKind == JobKind::ContextWork && deferredWorkContext_) {
          RefCntAutoPtr<ICommandList> discardedCommandList;
          deferredWorkContext_->FinishCommandList(&discardedCommandList);
        }
      }
      if (jobKind == JobKind::ContextWork) {
        contextWorkActive_.store(false, std::memory_order_release);
      }

      lock.relock();
      commandList_ = std::move(recordedCommandList);
      recorded_ = recorded;
      recordReady_ = true;
      ready_.wakeAll();
      while (!executeAcknowledged_) ready_.wait(&mutex_);
      const bool finishRecordedFrame = recorded && executeSucceeded_;
      const bool finishPacketFrame = jobKind == JobKind::PacketBuffer;
      lock.unlock();
      if (finishRecordedFrame && finishPacketFrame) {
        static const bool profileDeferredWorkerFinish = [] {
          return qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") &&
                 qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") !=
                     QStringLiteral("0");
        }();
        static thread_local unsigned int deferredWorkerFinishSamples = 0;
        const bool sampleFinish = profileDeferredWorkerFinish &&
                                  deferredWorkerFinishSamples < 4096;
        QElapsedTimer finishTimer;
        if (sampleFinish) finishTimer.start();
        submitter_.finishDeferredFrame();
        if (sampleFinish) {
          std::fprintf(stderr,
              "[VideoPreviewDeferredWorkerProfile] stage=finishFrame packets=%llu elapsedMs=%.3f\n",
              static_cast<unsigned long long>(packetCount),
              finishTimer.nsecsElapsed() / 1.0e6);
          ++deferredWorkerFinishSamples;
        }
      }
      lock.relock();
      completed_ = true;
      done_.wakeAll();
    }

  private:
    bool warmup() {
      QMutexLocker lock(&mutex_);
      active_ = true;
      warmupPending_ = true;
      completed_ = false;
      warmupSuccess_ = false;
      pool_.start(this);
      while (!completed_) done_.wait(&mutex_);
      active_ = false;
      return warmupSuccess_;
    }

    DiligentImmediateSubmitter submitter_;
    PrimitiveRenderer3D primitiveRenderer3D_;
    RefCntAutoPtr<IDeviceContext> deferredWorkContext_;
    mutable QMutex mutex_;
    QWaitCondition ready_;
    QWaitCondition done_;
    QThreadPool pool_;
    RefCntAutoPtr<IRenderDevice> device_;
    RenderCommandBuffer* buffer_ = nullptr;
    std::size_t packetCount_ = 0;
    RefCntAutoPtr<ICommandList> commandList_;
    RenderViewportState viewportState_;
    QMatrix4x4 viewMatrix_;
    QMatrix4x4 projectionMatrix_;
    Uint32 immediateContextId_ = 0;
    Uint32 minimumWorkUnits_ = 16;
    JobKind jobKind_ = JobKind::None;
    ContextWorkRecorder contextWorkRecorder_ = nullptr;
    void *contextWorkUserData_ = nullptr;
    bool initialized_ = false;
    bool active_ = false;
    bool warmupPending_ = false;
    bool recordReady_ = false;
    bool executeAcknowledged_ = false;
    bool executeSucceeded_ = false;
    bool completed_ = false;
    bool recorded_ = false;
    bool warmupSuccess_ = false;
    std::atomic<bool> contextWorkActive_{false};
    std::atomic<quint64> contextWorkStartCount_{0};
  };

  // Reusable fixed worker slots and owner-queue headroom for bounded parallel
  // primitive geometry recording.
  static constexpr std::size_t kParallelGeometryMaxWorkers = 16;
  static constexpr std::size_t kParallelGeometryPacketsPerWorker = 512;
  static constexpr std::size_t kParallelGeometryMaxPackets =
      kParallelGeometryMaxWorkers * kParallelGeometryPacketsPerWorker;
  static constexpr std::size_t kParallelGeometryQueueCapacity =
      kParallelGeometryMaxPackets * 2;

  DiligentDeviceManager deviceManager_;
  ShaderManager shaderManager_;
  mutable PrimitiveRenderer2D primitiveRenderer_;
  mutable PrimitiveRenderer3D primitiveRenderer3D_;
  mutable std::map<QString, std::unique_ptr<ArtifactCore::MeshRenderer>> meshRenderers_;

  // IES photometric LUTs keyed by normalized .ies path. Each entry owns the
  // texture and its SRV so a MeshRenderer can bind it without taking
  // ownership; entries persist for the renderer lifetime.
  struct IesLutResources {
    Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
    Diligent::RefCntAutoPtr<Diligent::ITextureView> srv;
    std::string key;
    bool valid = false;
  };
  std::map<QString, IesLutResources> iesLuts_;
  // Scratch for refreshIesLightProfiles(); member-owned so the per-frame
  // path reuses capacity instead of allocating.
  std::vector<QString> wantedIesPaths_;

  // Re-applies cached LUT bindings to every mesh renderer. MeshRenderer's
  // setSceneLights() rebuilds its GPU light array, so callers must re-run
  // this after it. Cheap registry walk; no parsing or texture creation.
  void rebindIesLuts() {
    for (const auto& entry : iesLuts_) {
      const IesLutResources& lut = entry.second;
      if (!lut.valid || !lut.srv) {
        continue;
      }
      ArtifactCore::MeshRenderer::IesLutTextureInput input;
      input.sourceKey = lut.key;
      input.srv = lut.srv.RawPtr();
      for (auto& renderer : meshRenderers_) {
        if (renderer.second) {
          renderer.second->setIesLutTexture(input);
        }
      }
    }
  }
  struct MeshGeometryState {
   const ArtifactCore::Mesh* meshIdentity = nullptr;
   std::uint64_t meshRevision = 0;
   size_t vertexCount = 0;
   size_t indexCount = 0;
   std::uint64_t contentHash = 0;
  };
  mutable std::map<QString, MeshGeometryState> meshRendererGeometry_;
  // Per-cacheKey material index spans, rebuilt only when the mesh's slots
  // change.  Keeps the multi-material draw path allocation-free per frame.
  mutable std::map<QString,
                   std::vector<ArtifactCore::MeshRenderer::MaterialRange>>
      materialRangeCache_;
  std::unique_ptr<ArtifactCore::IRayTracingManager> rayTracingManager_;
  GlobalIlluminationSettings globalIlluminationSettings_;
  std::unique_ptr<ArtifactCore::GpuContext> gpuContext_;
  std::unique_ptr<ArtifactFinalPostProcess> viewportDisplayPostProcess_;
  QVector<float> viewportDisplayLut_;
  int viewportDisplayLutEdge_ = 0;
  float viewportDisplayLutInputMin_ = 0.0f;
  float viewportDisplayLutInputMax_ = 4.0f;
  bool viewportDisplayLutEnabled_ = false;
  bool viewportDisplayLutNeedsUpload_ = false;
  std::unique_ptr<ArtifactCore::ParticleRenderer> particleRenderer_;
  // Process-unique token for the current particle renderer instance. Layer
  // caches compare it to know when registered texture ids are stale.
  std::uint64_t particleTextureGeneration_ = 0;
  QString lastParticleDebug_;
  bool lastParticleDrawQueued_ = false;
  std::size_t lastParticleDrawCount_ = 0;
  ArtifactCore::ParticleVertex lastParticleSample_{};
  Diligent::TEXTURE_FORMAT lastParticleTargetFormat_ = Diligent::TEX_FORMAT_UNKNOWN;
  QString lastParticleCameraMode_;
  float lastParticleZoom_ = 1.0f;
  float lastParticlePanX_ = 0.0f;
  float lastParticlePanY_ = 0.0f;
  float lastParticleViewportWidth_ = 0.0f;
  float lastParticleViewportHeight_ = 0.0f;

  mutable DiligentImmediateSubmitter submitter_;
  ImmediateContextPassWorker shadowMapPassWorker_;
  mutable DeferredPacketRecordWorker deferredPacketRecordWorker_;
  mutable RenderCommandBuffer cmdBuf_;
  mutable RenderCommandBuffer deferredPacketRecordBuffer_;
  mutable bool deferredPacketRecordPending_ = false;
  RenderCommandBufferPool parallelGeometryBuffers_;
  bool parallelGeometryRecordingReady_ = false;
  std::size_t parallelGeometryWorkerCount_ = 0;
  mutable quint64 deferredWorkerSubmitCount_ = 0;
  quint64 deferredWorkerShadowMapOverlapCount_ = 0;
  quint64 deferredContextWorkCount_ = 0;
  quint8 deferredContextWorkStatus_ = 0;
  ArtifactCore::RenderCostStats m_lastFrameCostStats_;
  ArtifactCore::RenderCostStats m_currentFrameCostStats_;
  bool m_frameCostCaptureActive_ = false;
  bool m_frameDebugCaptureActive_ = false;

  // Display-only viewport exposure (P1-5). Self-contained so it does not
  // depend on ArtifactCore::LayerBlendPipeline, whose owner lives in the
  // ArtifactCore child repository. Built once during initialize(); a null
  // executor means the stage is unavailable and callers fall back to the
  // unexposed surface.
  std::unique_ptr<ArtifactCore::ComputeExecutor> viewportExposureExecutor_;
  Diligent::RefCntAutoPtr<Diligent::IBuffer> viewportExposureParams_;
  mutable bool viewportExposureReady_ = false;

  // The output ring keeps queued transformed-sprite packets from observing a
  // volume texture overwritten by a later layer in the same render batch.
  struct SmokeVolumeOutputSlot {
    RefCntAutoPtr<ITexture> texture;
    RefCntAutoPtr<ITextureView> srv;
    RefCntAutoPtr<ITextureView> uav;
    Uint32 width = 0;
    Uint32 height = 0;
  };
  static constexpr Uint32 kSmokeVolumeOutputSlotCount = 4;
  static constexpr Uint32 kSmokeVolumeMaximumOutputDimension = 1024;
  std::unique_ptr<ArtifactCore::ComputeExecutor> smokeVolumeExecutor_;
  RefCntAutoPtr<IBuffer> smokeVolumeParams_;
  RefCntAutoPtr<ITexture> smokeVolumeDensityTexture_;
  RefCntAutoPtr<ITextureView> smokeVolumeDensitySRV_;
  RefCntAutoPtr<ITexture> smokeVolumeFlameTexture_;
  RefCntAutoPtr<ITextureView> smokeVolumeFlameSRV_;
  RefCntAutoPtr<ISampler> smokeVolumeSampler_;
  std::array<SmokeVolumeOutputSlot, kSmokeVolumeOutputSlotCount>
      smokeVolumeOutputs_;
  Uint32 smokeVolumeFieldWidth_ = 0;
  Uint32 smokeVolumeFieldHeight_ = 0;
  Uint32 smokeVolumeOutputCursor_ = 0;
  bool smokeVolumeInitializationFailed_ = false;

  // Cloner GPU-1 resources are opt-in. Its bounded output arena is partitioned
  // in recording order and recycled after the corresponding submit batch.
  std::unique_ptr<ArtifactCore::ComputeExecutor> clonerGridExecutor_;
  Diligent::RefCntAutoPtr<Diligent::IBuffer> clonerGridParams_;
  Diligent::RefCntAutoPtr<Diligent::IBuffer> clonerGridOutput_;
  mutable std::uint32_t clonerGridOutputCursor_ = 0;
  mutable std::uint64_t clonerGridBatchGeneration_ = 0;
  static constexpr std::uint32_t kClonerGridOutputCapacity = 65536;
  bool clonerGridReady_ = false;

  RefCntAutoPtr<ITexture> m_layerRT;
  RefCntAutoPtr<ITexture> m_layerDepthTex;
  RefCntAutoPtr<ITextureView> m_layerDepthDSV;
  RefCntAutoPtr<ITextureView> m_layerDepthSRV;
  RefCntAutoPtr<ITexture> m_shadowMapTex;
  RefCntAutoPtr<ITextureView> m_shadowMapDSV;
  RefCntAutoPtr<ITextureView> m_shadowMapSRV;
  QMatrix4x4 m_shadowLightViewProjection;
  std::optional<ArtifactCore::Light> m_shadowLight;
  // One entry per registered caster. The instance count is captured when the
  // mesh is registered so the shadow prepass draws the same number of
  // instances as the color pass (a CloneLayer with N clones used to cast a
  // single shadow because the prepass hardcoded 1).
  struct ShadowCaster {
    ArtifactCore::MeshRenderer* renderer = nullptr;
    size_t instanceCount = 1;
    bool hasMaterialSlots = false;
  };
  // Cheap comparable form of the [RendererSubmitReport] diagnostic.  Building
  // the diagnostic string costs nine QString::arg() calls, so the steady-state
  // frame keeps only this tuple and formats the string when the tuple changes.
  struct SubmitDiagnosticKey {
   std::size_t packetCount = 0;
   std::size_t solidRectCount = 0;
   std::size_t solidRectXformCount = 0;
   std::size_t spriteCount = 0;
   std::size_t spriteXformCount = 0;
   unsigned targetNull = 0;
   unsigned targetIsBackBuffer = 0;
   unsigned targetIsActive = 0;
   unsigned activeIsBackBuffer = 0;
   friend bool operator==(const SubmitDiagnosticKey&, const SubmitDiagnosticKey&) = default;
  };
  std::vector<ShadowCaster> m_shadowCasters;
  bool m_shadowMapEnabled = false;
  bool m_collectFogCasters = false;
  bool m_shadowMapReady = false;
  bool m_shadowMapProducedThisFrame = false;
  static constexpr Uint32 kShadowMapResolution = 1024;
  ITextureView* m_overrideColorRTV = nullptr;
  ITextureView* m_overrideDepthDSV = nullptr;
  struct RenderTargetStackEntry {
   ITextureView* colorRTV = nullptr;
   ITextureView* depthDSV = nullptr;
  };
  std::vector<RenderTargetStackEntry> m_renderTargetStack;
  Uint32 m_layerRTWidth = 0;
  Uint32 m_layerRTHeight = 0;
  bool m_upscaleEnabled = false;
  float m_upscaleSharpness = 1.0f;
  float m_upscaleScale = 1.0f;
  // ---- Readback ring -------------------------------------------------------
  // Sync color readback historically used a single staging texture + fence, which
  // serializes the GPU when two readbacks land in the same frame (e.g. thumbnail +
  // main capture). A 2-slot ring lets the second copy proceed while the CPU maps
  // the previous slot, hiding the fence wait on back-to-back captures.
  struct ReadbackSlot {
   RefCntAutoPtr<ITexture> staging;
   RefCntAutoPtr<IFence>   fence;
   Uint64 signaledValue  = 0;  // value last EnqueueSignal()'d
   Uint64 completedValue = 0;  // value last observed as completed
   Uint32 width = 0;
   Uint32 height = 0;
   TEXTURE_FORMAT format = TEX_FORMAT_UNKNOWN;
  };
  struct AsyncReadbackSlot {
   RefCntAutoPtr<ITexture> staging;
   ArtifactCore::SharedPtr<ArtifactCore::ImageUploadBuffer> pixels;
   RefCntAutoPtr<IFence>   fence;
   ArtifactCore::SharedPtr<std::atomic_bool> busy = ArtifactCore::makeShared<std::atomic_bool>(false);
   Uint64 signaledValue = 0;
   Uint32 width = 0;
   Uint32 height = 0;
   TEXTURE_FORMAT format = TEX_FORMAT_UNKNOWN;
  };
  static constexpr Uint32 kReadbackRingSize = 2;
  static constexpr Uint32 kAsyncReadbackRingSize = 3;
  mutable std::array<ReadbackSlot, kReadbackRingSize> m_readbackRing;
  mutable std::array<AsyncReadbackSlot, kAsyncReadbackRingSize> m_asyncReadbackRing;
  mutable Uint32       m_readbackRingIndex = 0;
  mutable Uint32       m_asyncReadbackRingIndex = 0;
  mutable Uint32       m_asyncReadbackStagingWidth = 0;
  mutable Uint32       m_asyncReadbackStagingHeight = 0;
  mutable TEXTURE_FORMAT m_asyncReadbackStagingFormat = TEX_FORMAT_UNKNOWN;

  // Depth readback is a different format/usage and historically allocated a fresh
  // staging texture + fence on every call. Caching them removes per-call device
  // traffic from the depth inspection path.
  mutable RefCntAutoPtr<ITexture> m_depthReadbackStaging;
  mutable RefCntAutoPtr<IFence>   m_depthReadbackFence;
  mutable Uint32 m_depthReadbackWidth = 0;
  mutable Uint32 m_depthReadbackHeight = 0;
  mutable Uint64 m_depthReadbackFenceValue = 0;
  mutable std::mutex m_readbackMutex;
  QWidget* widget_ = nullptr;

  bool m_initialized = false;
  bool m_frameQueryInitialized = false;
  bool m_frameQueryActive = false;
  bool m_hasGpuFrameTiming = false;
  double m_lastGpuFrameTimeMs = 0.0;
  Uint64 m_activeFrameQueryExecutionId = 0;
  Uint64 m_lastGpuFrameTimingExecutionId = 0;
  Uint32 m_frameQueryIndex = 0;
  static constexpr Uint32 FrameQueryCount = 3;
  std::array<RefCntAutoPtr<IQuery>, FrameQueryCount> m_frameQueries;
  std::array<bool, FrameQueryCount> m_frameQuerySubmitted{};
  std::array<Uint64, FrameQueryCount> m_frameQueryExecutionIds{};
  // Pass-level GPU timestamps. Each pass bracket owns one start/end timestamp
  // query pair per ring slot; results are collected a few frames late because a
  // timestamp is only readable once its command list has completed.
  static constexpr Uint32 GpuPassSlotCount = 3;
  // One bracket per GPU submission, not per pass: a pass that flushes mid-frame
  // produces several brackets under the same label.
  static constexpr Uint32 GpuPassMaxPasses = 24;
  struct GpuPassTimestampPair {
    RefCntAutoPtr<IQuery> start;
    RefCntAutoPtr<IQuery> end;
  };
  struct GpuPassSlot {
    std::array<GpuPassTimestampPair, GpuPassMaxPasses> pairs;
    // Literal names from the call site: stored by pointer, never copied, so the
    // per-pass bracket stays allocation free.
    std::array<const char*, GpuPassMaxPasses> names{};
    Uint32 passCount = 0;
    bool submitted = false;
    Uint64 executionId = 0;
  };
  bool m_gpuPassTimingInitialized = false;
  // Written from the const submit path (submitQueuedDraws is const).
  mutable Uint32 m_gpuPassSlotIndex = 0;
  mutable GpuPassSlot m_gpuPassSlots[GpuPassSlotCount];
  GpuPassSlot m_lastGpuPassResult;
  std::array<double, GpuPassMaxPasses> m_lastGpuPassTimesMs{};
  Uint32 m_lastGpuPassCount = 0;
  bool m_hasGpuPassTiming = false;
  // Label of the pass currently executing. Draws are buffered into cmdBuf_ and
  // only reach the GPU inside submitQueuedDraws(), so timing has to be opened
  // there, not at the pass boundary. The label is a literal pointer owned by
  // the caller; it is never copied.
  mutable const char* m_currentGpuPassLabel = nullptr;
  int m_offlineWidth  = 0;
  int m_offlineHeight = 0;
  TEXTURE_FORMAT offlineColorFormat_ = RenderConfig::MainRTVFormat;
  float m_viewportWidth  = 0.0f;
  float m_viewportHeight = 0.0f;
  RenderViewportState m_renderViewportState_;
  float m_canvasWidth = -1.0f;
  float m_canvasHeight = -1.0f;
  QMatrix4x4 meshViewMatrix_;
  HeightFogDeviceDepthPass heightFogPass_;
  FogComputePass<LocalFogConstants> localFogPass_;
  QMatrix4x4 meshProjMatrix_;
  QMatrix4x4 previousMeshViewMatrix_;
  QMatrix4x4 previousMeshProjMatrix_;

  FloatColor clearColor_{ 0.10f, 0.10f, 0.10f, 1.0f };
  bool m_multiChannelEnabled = false;
  std::array<bool, kArtifactChannelCount> m_channelEnabled = makeDefaultChannelFlags();
  std::array<ITextureView*, kArtifactChannelCount> m_auxiliaryChannelSources{};
  bool meshEmissionOnlyPass_ = false;
  bool meshNormalOnlyPass_ = false;
  bool meshVelocityOnlyPass_ = false;
  bool meshAlbedoOnlyPass_ = false;
  bool meshPositionOnlyPass_ = false;
  bool meshUvOnlyPass_ = false;
  ArtifactIRenderer::ChannelType meshIdPassChannel_ =
      ArtifactIRenderer::ChannelType::Custom;
  float meshIdPassEncodedValue_ = 0.0f;
  // P1-4: viewport-wide mesh shading mode (0=Shaded, 1=Wireframe,
  // 2=Wireframe on Shaded). Viewport-only display state; Render Queue
  // jobs render through their own ArtifactIRenderer instances.
  int meshViewportShadingMode_ = 0;
  // P1-4: viewport-only backface culling flag forwarded to MeshRenderer.
  bool meshBackfaceCulling_ = false;
  quint64 presentAttemptCount_ = 0;
  quint64 presentSuccessCount_ = 0;
  quint64 flushCount_ = 0;
  qint64 flushContextTimeUs_ = 0;
  quint64 flushCount() const;
  qint64 flushContextTimeUs() const;
  quint64 presentFailureCount_ = 0;
  quint64 presentSkippedCount_ = 0;
  QString lastPresentStatus_ = QStringLiteral("never-presented");
  bool deviceRecoveryAttempted_ = false;
  quint64 deviceRecoveryAttemptCount_ = 0;
  quint64 deviceRecoverySuccessCount_ = 0;
  quint64 deviceRecoveryFailureCount_ = 0;
  QString deviceRecoveryPreviousAdapter_ = QStringLiteral("<none>");
  QString deviceRecoveryCurrentAdapter_ = QStringLiteral("<none>");
  bool deviceLossTeardown_ = false;
  std::vector<ArtifactCore::Light> m_sceneLights;
  QString environmentMapPath_;
  float environmentMapIntensity_ = 1.0f;
  float environmentMapRotation_ = 0.0f;
  bool environmentMapBackgroundVisible_ = false;
  LODManager::DetailLevel detailLevel_ = LODManager::DetailLevel::High;
  bool particle3DCameraActive_ = false;
  QMatrix4x4 particleViewMatrix_;
  QMatrix4x4 particleProjMatrix_;
  bool stereoCameraActive_ = false;
  QMatrix4x4 stereoLeftViewMatrix_;
  QMatrix4x4 stereoRightViewMatrix_;
  QMatrix4x4 stereoProjectionMatrix_;
  SubmitDiagnosticKey lastSubmitDiagnosticKey_;
  // This single non-expiring worker owns its deferred context. Keep the pool as
  // the final data member so its destructor joins before renderer state is torn
  // down; the context remains alive until that join completes.
  mutable RefCntAutoPtr<IDeviceContext> m_asyncReadbackContext;
  mutable IRenderDevice* m_asyncReadbackContextDevice = nullptr;
  mutable QThreadPool m_asyncReadbackPool;


  void initFrameQueries();
  void collectFrameQueryResults();
  void createLayerRT(QWidget* window);
  ITextureView* activeColorView() const;
  ITextureView* activeDepthView() const;
  void bindActiveRenderTargets(IDeviceContext* context) const;
  void applyRenderViewportState(IDeviceContext* context) const;
  void setRenderTargetOverrides(ITextureView* colorRTV, ITextureView* depthDSV);
  float upscaleRenderScale() const { return m_upscaleEnabled ? m_upscaleScale : 1.0f; }
  void submitQueuedDraws(IDeviceContext* ctx, bool restoreRenderTarget = true) const
  {
   if (!ctx) {
    return;
   }
   completeDeferredPacketRecording(ctx);
   static const bool profileSubmit =
       qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") &&
       qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") != QStringLiteral("0");
   static thread_local unsigned int profileSubmitCount = 0;
    const bool sampleSubmit = profileSubmit && profileSubmitCount < 4096 &&
        (!cmdBuf_.empty() || primitiveRenderer3D_.pendingGizmoVertexCount() > 0);
   const auto packetCount = sampleSubmit ? cmdBuf_.packets().size() : 0;
   QElapsedTimer submitTimer;
   if (sampleSubmit) submitTimer.start();
    // The submitter records pending gizmo topology runs after the 2D packets
    // on the same immediate or deferred context before executing the batch.
   const bool hadQueuedPackets = !cmdBuf_.empty();
    // ParticleRenderer has mutable GPU buffers/PSO state. The owner thread is
    // synchronously blocked for this recording/execute handoff, so the same
    // instance can be used serially on the worker without creating a second
    // particle resource set or racing the immediate submitter.
    deferredPacketRecordWorker_.setParticleRenderer(particleRenderer_.get());
    // The async worker path only records here; its command list executes in a
    // later submitQueuedDraws()/completeDeferredPacketRecording() call, which is
    // where the GPU bracket is opened.
    const bool workerRecorded = !m_frameCostCaptureActive_ &&
        !m_frameDebugCaptureActive_ &&
        deferredPacketRecordWorker_.submit(
            cmdBuf_, ctx, m_renderViewportState_, meshViewMatrix_,
            meshProjMatrix_, &primitiveRenderer3D_);
    if (!workerRecorded) {
      const auto targetRTV = cmdBuf_.targetRTV();
      const bool workerHasPendingGizmo =
          deferredPacketRecordWorker_.pendingGizmoVertexCount() > 0;
      if (workerHasPendingGizmo) {
        submitter_.setPrimitiveRenderer3D(nullptr);
      }
      openGpuPassBracket(ctx);
      submitter_.submit(cmdBuf_, ctx);
      closeGpuPassBracket(ctx);
      if (workerHasPendingGizmo) {
        deferredPacketRecordWorker_.flushPendingGizmo(ctx, targetRTV);
        submitter_.setPrimitiveRenderer3D(&primitiveRenderer3D_);
      }
    } else {
      ++deferredWorkerSubmitCount_;
    }
   primitiveRenderer_.noteCommandBufferSubmitted();
   clonerGridOutputCursor_ = 0;
   if (hadQueuedPackets) {
     ++clonerGridBatchGeneration_;
   }
   if (sampleSubmit) {
     std::fprintf(stderr,
          "[VideoPreviewSubmitProfile] packets=%llu submitAndGizmoMs=%.3f\n",
          static_cast<unsigned long long>(packetCount),
          submitTimer.nsecsElapsed() / 1.0e6);
     ++profileSubmitCount;
   }
   // RenderCommandBuffer::reset() clears targetRTV. Mid-frame barriers (mesh
   // draws, render-target changes, overlays) must leave the shared 2D command
   // buffer armed for the target that is still active.
   if (restoreRenderTarget) {
    cmdBuf_.setTargetRTV(primitiveRenderer_.currentRTV());
   }
  }
  void initializeDeferredPacketRecordWorker() {
    // Reserve the bounded in-flight slot during initialization so the first
    // Composition frame does not allocate while handing packets to the worker.
    cmdBuf_.reserve(kParallelGeometryQueueCapacity);
    deferredPacketRecordBuffer_.reserve(kParallelGeometryQueueCapacity);
    cmdBuf_.reservePreparedGlyphs();
    deferredPacketRecordBuffer_.reservePreparedGlyphs();
    if (!deferredPacketRecordWorker_.initialize(
            deviceManager_.device(), shaderManager_, offlineColorFormat_)) {
      qWarning() << "[ArtifactIRenderer] worker deferred packet recorder unavailable;"
                     " queued draws will use the immediate submit path";
    }
  }
  bool completeDeferredPacketRecording(IDeviceContext* ctx) const {
    if (!deferredPacketRecordPending_) return true;
    // This is where the worker's recorded command list actually reaches the
    // GPU, so the pass bracket belongs here rather than at dispatch time.
    openGpuPassBracket(ctx);
    const bool workerRecorded =
        deferredPacketRecordWorker_.executeAndRelease(ctx);
    closeGpuPassBracket(ctx);
    deferredPacketRecordPending_ = false;
    if (!workerRecorded) {
      // Recording can be rejected after the conservative preflight (for
      // example, a resource became unavailable). Preserve the packet batch by
      // submitting it on the owner context before releasing its references.
      const auto targetRTV = deferredPacketRecordBuffer_.targetRTV();
      const bool workerHasPendingGizmo =
          deferredPacketRecordWorker_.pendingGizmoVertexCount() > 0;
      if (workerHasPendingGizmo) {
        submitter_.setPrimitiveRenderer3D(nullptr);
      }
      openGpuPassBracket(ctx);
      submitter_.submit(deferredPacketRecordBuffer_, ctx);
      closeGpuPassBracket(ctx);
      if (workerHasPendingGizmo) {
        deferredPacketRecordWorker_.flushPendingGizmo(ctx, targetRTV);
        submitter_.setPrimitiveRenderer3D(&primitiveRenderer3D_);
      }
    } else {
      ++deferredWorkerSubmitCount_;
    }
    primitiveRenderer_.noteCommandBufferSubmitted();
    clonerGridOutputCursor_ = 0;
    ++clonerGridBatchGeneration_;
    return workerRecorded;
  }
  bool flushDeferredPacketsAsync() {
    static const bool profileDeferredFlushDecisions = [] {
      return qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") &&
             qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") !=
                 QStringLiteral("0");
    }();
    static thread_local unsigned int deferredFlushDecisionSamples = 0;
    const bool sampleDeferredFlushDecision =
        profileDeferredFlushDecisions && deferredFlushDecisionSamples < 1024;
    const auto logDeferredFlushDecision =
        [&](const char* result, std::size_t packetCount,
            bool frameCaptureSuppressed, bool glyphPacketsPrepared,
            bool workerEligible, Uint32 pendingGizmoVertexCount) {
          if (!sampleDeferredFlushDecision) return;
          std::fprintf(stderr,
              "[VideoPreviewDeferredFlush] result=%s packets=%zu "
              "frameCapture=%d glyphPrepared=%d workerEligible=%d "
              "pendingGizmoVertices=%u\n",
              result, packetCount, frameCaptureSuppressed ? 1 : 0,
              glyphPacketsPrepared ? 1 : 0, workerEligible ? 1 : 0,
              pendingGizmoVertexCount);
          ++deferredFlushDecisionSamples;
        };
    auto ctx = deviceManager_.immediateContext();
    if (!ctx) {
      logDeferredFlushDecision("no-context", cmdBuf_.packets().size(),
                               false, false, false, 0);
      return false;
    }
    if (deferredPacketRecordPending_) {
      completeDeferredPacketRecording(ctx.RawPtr());
    }
    if (cmdBuf_.empty()) {
      logDeferredFlushDecision("empty", 0, false, false, false, 0);
      QElapsedTimer flushTimer;
      flushTimer.start();
      ctx->Flush();
      flushContextTimeUs_ += flushTimer.nsecsElapsed() / 1000;
      ++flushCount_;
      return false;
    }
    // canSubmit() inspects ParticlePkt eligibility, so provide the renderer
    // before preflight. Any earlier async job was joined above before reuse.
    deferredPacketRecordWorker_.setParticleRenderer(particleRenderer_.get());
    // Small tail batches are only allowed here because the owner can record
    // viewport overlays while this bounded command list is being produced.
    constexpr Uint32 kMinimumAsyncDeferredWorkUnits = 3;
    const bool frameCaptureSuppressed =
        m_frameCostCaptureActive_ || m_frameDebugCaptureActive_;
    const bool glyphPacketsPrepared =
        !frameCaptureSuppressed &&
        submitter_.prepareDeferredGlyphPackets(cmdBuf_, ctx.RawPtr());
    const auto pendingGizmoVertexCount =
        primitiveRenderer3D_.pendingGizmoVertexCount();
    const bool workerEligible = glyphPacketsPrepared &&
        deferredPacketRecordWorker_.canSubmit(
            cmdBuf_, pendingGizmoVertexCount,
            kMinimumAsyncDeferredWorkUnits);
    if (frameCaptureSuppressed || !glyphPacketsPrepared || !workerEligible) {
      logDeferredFlushDecision(
          frameCaptureSuppressed ? "capture-suppressed"
          : !glyphPacketsPrepared ? "glyph-prepare-rejected"
                                  : "work-ineligible",
          cmdBuf_.packets().size(), frameCaptureSuppressed,
          glyphPacketsPrepared, workerEligible, pendingGizmoVertexCount);
      flush();
      return false;
    }
    const auto activeTarget = cmdBuf_.targetRTV();
    cmdBuf_.swapContents(deferredPacketRecordBuffer_);
    cmdBuf_.setTargetRTV(activeTarget);
    if (!deferredPacketRecordWorker_.startRecording(
            deferredPacketRecordBuffer_, ctx.RawPtr(), m_renderViewportState_,
            meshViewMatrix_, meshProjMatrix_, &primitiveRenderer3D_,
            kMinimumAsyncDeferredWorkUnits)) {
      logDeferredFlushDecision(
          "start-recording-rejected",
          deferredPacketRecordBuffer_.packets().size(),
          frameCaptureSuppressed, glyphPacketsPrepared, workerEligible,
          pendingGizmoVertexCount);
      deferredPacketRecordBuffer_.swapContents(cmdBuf_);
      cmdBuf_.setTargetRTV(activeTarget);
      flush();
      return false;
    }
    logDeferredFlushDecision(
        "recording-started", deferredPacketRecordBuffer_.packets().size(),
        frameCaptureSuppressed, glyphPacketsPrepared, workerEligible,
        pendingGizmoVertexCount);
    deferredPacketRecordPending_ = true;
    clonerGridOutputCursor_ = 0;
    ++clonerGridBatchGeneration_;
    ++flushCount_;
    return true;
  }

  bool startDeferredContextWork(
      void *userData, ArtifactIRenderer::DeferredContextWorkRecorder recorder) {
    if (!userData || !recorder || m_frameCostCaptureActive_ ||
        m_frameDebugCaptureActive_) {
      deferredContextWorkStatus_ = 1;
      return false;
    }
    auto context = deviceManager_.immediateContext();
    if (!context) {
      deferredContextWorkStatus_ = 2;
      return false;
    }
    if (deferredPacketRecordPending_) {
      completeDeferredPacketRecording(context.RawPtr());
    }
    if (!deferredPacketRecordWorker_.waitForPacketJobCompletion()) {
      deferredContextWorkStatus_ = 3;
      return false;
    }
    const bool started = deferredPacketRecordWorker_.startContextWork(
        userData, recorder, context.RawPtr());
    deferredContextWorkStatus_ = started ? 5 : 4;
    return started;
  }

  bool executeDeferredContextWork() {
    auto context = deviceManager_.immediateContext();
    if (!context) {
      deferredContextWorkStatus_ = 6;
      deferredPacketRecordWorker_.cancelAndWait();
      return false;
    }
    const bool executed =
        deferredPacketRecordWorker_.executeAndWait(context.RawPtr());
    if (executed) {
      ++deferredContextWorkCount_;
      deferredContextWorkStatus_ = 8;
    } else {
      deferredContextWorkStatus_ = 7;
    }
    return executed;
  }
  static bool submitQueuedDrawsBeforeTextureOverwrite(void* userData)
  {
   auto* self = static_cast<Impl*>(userData);
   if (!self) return false;
   if (self->cmdBuf_.empty() && !self->deferredPacketRecordPending_) return true;
   if (auto context = self->deviceManager_.immediateContext()) {
    self->submitQueuedDraws(context.RawPtr());
    return self->cmdBuf_.empty();
   }
   return false;
  }

  ArtifactCore::MeshRenderer* meshRendererFor(const QString& key)
  {
    auto it = meshRenderers_.find(key);
    if (it != meshRenderers_.end()) {
      return it->second.get();
    }
    if (!gpuContext_) {
      if (!deviceManager_.device() || !deviceManager_.immediateContext()) {
        return nullptr;
      }
      gpuContext_ = std::make_unique<ArtifactCore::GpuContext>(deviceManager_.device(),
                                                               deviceManager_.immediateContext());
    }
    auto renderer = std::make_unique<ArtifactCore::MeshRenderer>(*gpuContext_);
    renderer->setPipelineStateCache(shaderManager_.pipelineStateCache());
    auto* raw = renderer.get();
    meshRenderers_.emplace(key, std::move(renderer));
    // A renderer created after the last refreshIesLightProfiles() still needs
    // the LUT bindings; the registry is cheap to replay.
    rebindIesLuts();
    return raw;
  }

  void beginShadowMapFrame(const QMatrix4x4& lightViewProjection,
                           const ArtifactCore::Light* shadowLight,
                           bool collectFogCasters)
  {
    m_shadowMapProducedThisFrame = false;
    m_shadowLightViewProjection = lightViewProjection;
    m_shadowLight = shadowLight ? std::optional<ArtifactCore::Light>(*shadowLight)
                                : std::nullopt;
    m_shadowMapEnabled = m_shadowLight.has_value();
    m_collectFogCasters = m_shadowMapEnabled && collectFogCasters;
    m_shadowCasters.clear();
  }

  static bool runShadowMapPass(void *opaque) {
    auto *const self = static_cast<Impl *>(opaque);
    if (!self) return false;
    self->renderShadowMapFrameInline();
    return true;
  }

  void renderShadowMapFrame() {
    if (!shadowMapPassWorker_.execute(this, &Impl::runShadowMapPass)) {
      renderShadowMapFrameInline();
    }
  }

  quintptr lastShadowMapExecutionThreadId() const noexcept {
    return shadowMapPassWorker_.lastExecutionThreadId();
  }

  void renderShadowMapFrameInline()
  {
    static const bool profileDeferredOverlap = [] {
      return qEnvironmentVariableIsSet("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") &&
             qEnvironmentVariable("ARTIFACT_VIDEO_PREVIEW_PROFILE_SETUP") !=
                 QStringLiteral("0");
    }();
    static thread_local unsigned int deferredOverlapSamples = 0;
    const bool sampleDeferredOverlap =
        profileDeferredOverlap && deferredOverlapSamples < 256;
    const bool contextWorkActiveAtShadowMapEntry =
        deferredPacketRecordWorker_.contextWorkInProgress();
    const quint64 contextWorkStartsAtShadowMapEntry =
        deferredPacketRecordWorker_.contextWorkStartCount();
    if (sampleDeferredOverlap) {
      std::fprintf(stderr,
                   "[VideoPreviewShadowMap] enabled=%d casters=%zu\n",
                   m_shadowMapEnabled ? 1 : 0, m_shadowCasters.size());
      ++deferredOverlapSamples;
    }
    if (!m_shadowMapEnabled || m_shadowCasters.empty()) {
      return;
    }
    auto device = deviceManager_.device();
    auto context = deviceManager_.immediateContext();
    if (!device || !context) {
      return;
    }
    // Composition can reach the shadow pass with layer packets still queued.
    // Preserve the packet-before-target-switch barrier. The packet batch's
    // deferred resource state is not yet proven independent of the immediate
    // shadow-map pass; only standalone context work can overlap below.
    submitQueuedDraws(context.RawPtr());
    if (!m_shadowMapTex) {
      TextureDesc desc;
      desc.Name = "Composition Shadow Map";
      desc.Type = RESOURCE_DIM_TEX_2D;
      desc.Width = kShadowMapResolution;
      desc.Height = kShadowMapResolution;
      desc.MipLevels = 1;
      desc.Format = TEX_FORMAT_D32_FLOAT;
      desc.Usage = USAGE_DEFAULT;
      desc.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
      device->CreateTexture(desc, nullptr, &m_shadowMapTex);
      if (m_shadowMapTex) {
        TextureViewDesc dsvDesc{"Composition Shadow Map DSV",
                                TEXTURE_VIEW_DEPTH_STENCIL,
                                RESOURCE_DIM_TEX_2D, TEX_FORMAT_D32_FLOAT};
        TextureViewDesc srvDesc{"Composition Shadow Map SRV",
                                TEXTURE_VIEW_SHADER_RESOURCE,
                                RESOURCE_DIM_TEX_2D, TEX_FORMAT_R32_FLOAT};
        m_shadowMapTex->CreateView(dsvDesc, &m_shadowMapDSV);
        m_shadowMapTex->CreateView(srvDesc, &m_shadowMapSRV);
      }
    }
    if (!m_shadowMapDSV || !m_shadowMapSRV) {
      return;
    }
    context->SetRenderTargets(0, nullptr, m_shadowMapDSV,
                              RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    context->ClearDepthStencil(m_shadowMapDSV, CLEAR_DEPTH_FLAG, 1.0f, 0,
                               RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    Viewport viewport;
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = static_cast<float>(kShadowMapResolution);
    viewport.Height = static_cast<float>(kShadowMapResolution);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    context->SetViewports(1, &viewport, kShadowMapResolution,
                          kShadowMapResolution);
    for (const ShadowCaster& caster : m_shadowCasters) {
      if (!caster.renderer) {
        continue;
      }
      caster.renderer->prepareShadow(context,
                                     m_shadowLightViewProjection.constData());
      if (caster.hasMaterialSlots) {
        caster.renderer->drawShadowMaterialSlots(context, caster.instanceCount);
      } else {
        caster.renderer->drawShadow(context, caster.instanceCount);
      }
    }
    m_shadowMapReady = true;
    m_shadowMapProducedThisFrame = true;
    bindActiveRenderTargets(context);
    if (!m_renderViewportState_.enabled ||
        m_renderViewportState_.targetWidth == 0 ||
        m_renderViewportState_.targetHeight == 0) {
      // A renderer using only setViewportSize() has no captured scissor/view
      // state. Preserve its historical full logical viewport restoration.
      const auto restoreWidth = static_cast<Uint32>(
          std::max(1.0f, std::round(m_viewportWidth)));
      const auto restoreHeight = static_cast<Uint32>(
          std::max(1.0f, std::round(m_viewportHeight)));
      Viewport restoreViewport;
      restoreViewport.TopLeftX = 0.0f;
      restoreViewport.TopLeftY = 0.0f;
      restoreViewport.Width = static_cast<float>(restoreWidth);
      restoreViewport.Height = static_cast<float>(restoreHeight);
      restoreViewport.MinDepth = 0.0f;
      restoreViewport.MaxDepth = 1.0f;
      context->SetViewports(1, &restoreViewport, restoreWidth, restoreHeight);
    }
    const bool contextWorkStartedDuringShadowMap =
        deferredPacketRecordWorker_.contextWorkStartCount() >
        contextWorkStartsAtShadowMapEntry;
    if (contextWorkActiveAtShadowMapEntry ||
        contextWorkStartedDuringShadowMap) {
      ++deferredWorkerShadowMapOverlapCount_;
      if (sampleDeferredOverlap) {
        std::fprintf(stderr,
                     "[VideoPreviewDeferredOverlap] deferred-context-work=1 "
                     "shadow-map=1 active-at-entry=%d started-during=%d "
                     "packet-drain=preserved\n",
                     contextWorkActiveAtShadowMapEntry ? 1 : 0,
                     contextWorkStartedDuringShadowMap ? 1 : 0);
      }
    }
  }

  void drawMesh(const QString& cacheKey, const ArtifactCore::Mesh& mesh,
                const ArtifactCore::Material& material,
                const QMatrix4x4& modelMatrix, float opacity,
                int shadingMode,
                const QMatrix4x4* previousModelMatrix,
                Diligent::ITextureView* baseColorTextureView,
                const ArtifactCore::InstanceData* instancedData = nullptr,
                size_t instancedCount = 0,
                const std::vector<ArtifactCore::Material>* multiMaterials = nullptr)
  {
    static const bool traceEnabled =
        !qEnvironmentVariableIsSet("ARTIFACT_DISABLE_3D_RENDER_TRACE");
    const auto traceResult = [&](const QString& outcome,
                                 size_t vertexCount = 0,
                                 size_t indexCount = 0) {
      if (!traceEnabled) {
        return;
      }
      const QString signature =
          outcome + QLatin1Char('|') + QString::number(mesh.revision()) +
          QLatin1Char('|') +
          QString::number(static_cast<qulonglong>(vertexCount)) +
          QLatin1Char('|') +
          QString::number(static_cast<qulonglong>(indexCount));
      {
        static std::mutex traceMutex;
        static std::map<QString, QString> processTraceSignatures;
        const std::lock_guard<std::mutex> lock(traceMutex);
        if (processTraceSignatures[cacheKey] == signature) {
          return;
        }
        processTraceSignatures[cacheKey] = signature;
      }
      qInfo().noquote()
          << QStringLiteral(
                 "[ArtifactIRenderer][MeshTrace] key=\"%1\" outcome=%2 "
                 "vertices=%3 indices=%4 opacity=%5 shading=%6")
                 .arg(cacheKey, outcome)
                 .arg(static_cast<qulonglong>(vertexCount))
                 .arg(static_cast<qulonglong>(indexCount))
                 .arg(opacity, 0, 'f', 3)
                 .arg(shadingMode);
    };

    auto* renderer = meshRendererFor(cacheKey);
    if (!renderer) {
      traceResult(QStringLiteral("skip:no-mesh-renderer"));
      return;
    }

    // Instanced draw (CloneLayer 3D source): caller supplies per-instance
    // model matrices. Clamped to a fixed budget; count==0 keeps the legacy
    // single-instance path built from modelMatrix.
    static constexpr size_t kMaxInstancedMeshDraw = 4096;
    size_t wantedInstances = 1;
    if (instancedData && instancedCount > 0) {
      wantedInstances = std::min(instancedCount, kMaxInstancedMeshDraw);
      if (instancedCount > kMaxInstancedMeshDraw) {
        traceResult(QStringLiteral("instances-clamped"),
                    wantedInstances, instancedCount);
      }
    }

    const auto cachedGeometry = meshRendererGeometry_.find(cacheKey);
    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<float> uvs;
    std::vector<float> uvs1;
    std::vector<float> tangents;
    std::vector<float> colors;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> rayTracingMaterialIndices;
    bool rayTracingHasVertexNormals = false;
    bool rayTracingHasUvs = false;
    const bool rayTracingGeometryTracking =
        rayTracingManager_ && rayTracingManager_->isSupported();
    std::uint64_t rayTracingGeometryRevision = 1469598103934665603ull;
    std::uint64_t rayTracingTopologyRevision = 1469598103934665603ull;
    const auto meshRevision = mesh.revision();
    const bool geometryCacheCurrent =
        cachedGeometry != meshRendererGeometry_.end() &&
        cachedGeometry->second.meshIdentity == &mesh &&
        cachedGeometry->second.meshRevision == meshRevision;
    bool geometryChangedForRayTracing = !geometryCacheCurrent;
    if (!geometryCacheCurrent) {
      const auto data = mesh.generateRenderData();
      if (data.positions.isEmpty()) {
        traceResult(QStringLiteral("skip:no-render-data"));
        return;
      }

    const size_t vertexCount = static_cast<size_t>(data.positions.size());
    const size_t indexCount = static_cast<size_t>(data.indices.size());
    std::uint64_t geometryHash = 1469598103934665603ull;
    const auto hashBytesInto = [](std::uint64_t& hash, const void* bytes,
                                  size_t size) {
      const auto* dataBytes = static_cast<const std::uint8_t*>(bytes);
      for (size_t i = 0; i < size; ++i) {
        hash ^= dataBytes[i];
        hash *= 1099511628211ull;
      }
    };
    const auto hashBytes = [&geometryHash, &hashBytesInto](const void* bytes,
                                                           size_t size) {
      hashBytesInto(geometryHash, bytes, size);
    };
    if (rayTracingGeometryTracking) {
      hashBytesInto(rayTracingGeometryRevision, &vertexCount,
                    sizeof(vertexCount));
    }
    for (const auto& position : data.positions) {
      const float values[] = {position.x(), position.y(), position.z()};
      hashBytes(values, sizeof(values));
      if (rayTracingGeometryTracking) {
        hashBytesInto(rayTracingGeometryRevision, values, sizeof(values));
      }
    }
    for (const auto& normal : data.normals) {
      const float values[] = {normal.x(), normal.y(), normal.z()};
      hashBytes(values, sizeof(values));
    }
    for (const auto& tangent : data.tangents) {
      const float values[] = {tangent.x(), tangent.y(), tangent.z(),
                              tangent.w()};
      hashBytes(values, sizeof(values));
    }
    for (const auto& uv : data.uvs) {
      const float values[] = {uv.x(), uv.y()};
      hashBytes(values, sizeof(values));
    }
    for (const auto& uv : data.uvs1) {
      const float values[] = {uv.x(), uv.y()};
      hashBytes(values, sizeof(values));
      if (rayTracingGeometryTracking) {
        hashBytesInto(rayTracingGeometryRevision, values, sizeof(values));
      }
    }
    for (const auto& color : data.colors) {
      const float values[] = {color.x(), color.y(), color.z(), color.w()};
      hashBytes(values, sizeof(values));
    }
      for (const auto materialIndex : data.triangleMaterialIndices) {
        hashBytes(&materialIndex, sizeof(materialIndex));
        if (rayTracingGeometryTracking) {
          hashBytesInto(rayTracingGeometryRevision, &materialIndex,
                        sizeof(materialIndex));
        }
      }
    for (const auto index : data.indices) {
      hashBytes(&index, sizeof(index));
      if (rayTracingGeometryTracking) {
        hashBytesInto(rayTracingTopologyRevision, &index, sizeof(index));
      }
    }
    const int materialSlotCount = mesh.materialSlotCount();
    hashBytes(&materialSlotCount, sizeof(materialSlotCount));
    for (const auto& slot : mesh.materialSlots()) {
      const int slotValues[] = {slot.firstIndex, slot.indexCount,
                                slot.materialIndex};
      hashBytes(slotValues, sizeof(slotValues));
    }
    const auto geometryIt = cachedGeometry;
    const bool instanceCapacityChanged =
        geometryIt != meshRendererGeometry_.end() &&
        renderer->maxInstances() < wantedInstances;
    const bool geometrySizeChanged =
        geometryIt == meshRendererGeometry_.end() ||
        geometryIt->second.vertexCount != vertexCount ||
        geometryIt->second.indexCount != indexCount ||
        instanceCapacityChanged;
    const bool geometryContentChanged =
        geometrySizeChanged || geometryIt->second.contentHash != geometryHash;
    geometryChangedForRayTracing = geometryContentChanged;
    if (geometrySizeChanged) {
      renderer->setFrameCostStats(&m_currentFrameCostStats_);
      renderer->initialize(wantedInstances, vertexCount, indexCount);
    }

    // Persistent GPU vertex buffers are refreshed only when this mesh's
    // revision changes; unchanged meshes bypass this conversion/upload block.
      positions.reserve(vertexCount * 3u);
      for (const auto& p : data.positions) {
        positions.push_back(p.x());
        positions.push_back(p.y());
        positions.push_back(p.z());
      }

      const bool hasNormals = data.normals.size() == data.positions.size() && !data.normals.isEmpty();
      rayTracingHasVertexNormals = hasNormals;
      normals.assign(vertexCount * 3u, 0.0f);
      if (hasNormals) {
        normals.reserve(vertexCount * 3u);
        normals.clear();
        for (const auto& n : data.normals) {
          normals.push_back(n.x());
          normals.push_back(n.y());
          normals.push_back(n.z());
        }
      } else {
        for (size_t i = 0; i < vertexCount; ++i) {
          normals[i * 3u + 0u] = 0.0f;
          normals[i * 3u + 1u] = 0.0f;
          normals[i * 3u + 2u] = 1.0f;
        }
      }

      const bool hasUvs = data.uvs.size() == data.positions.size() && !data.uvs.isEmpty();
      rayTracingHasUvs = hasUvs;
      uvs.assign(vertexCount * 2u, 0.0f);
      if (hasUvs) {
        uvs.clear();
        uvs.reserve(vertexCount * 2u);
        for (const auto& uv : data.uvs) {
          uvs.push_back(uv.x());
          uvs.push_back(uv.y());
        }
      }
      const bool hasUvs1 = data.uvs1.size() == data.positions.size() &&
                           !data.uvs1.isEmpty();
      uvs1.assign(vertexCount * 2u, 0.0f);
      if (hasUvs1) {
        uvs1.clear();
        uvs1.reserve(vertexCount * 2u);
        for (const auto& uv : data.uvs1) {
          uvs1.push_back(uv.x());
          uvs1.push_back(uv.y());
        }
      } else if (hasUvs) {
        uvs1 = uvs;
      }

      tangents.assign(vertexCount * 4u, 0.0f);
      const bool hasTangents = data.tangents.size() == data.positions.size() &&
                               !data.tangents.isEmpty();
      if (hasTangents) {
        tangents.clear();
        tangents.reserve(vertexCount * 4u);
        for (const auto& tangent : data.tangents) {
          tangents.push_back(tangent.x());
          tangents.push_back(tangent.y());
          tangents.push_back(tangent.z());
          tangents.push_back(tangent.w());
        }
      }

      colors.assign(vertexCount * 4u, 1.0f);
      const bool hasColors = data.colors.size() == data.positions.size() && !data.colors.isEmpty();
      if (hasColors) {
        colors.reserve(vertexCount * 4u);
        colors.clear();
        for (const auto& c : data.colors) {
          colors.push_back(c.x());
          colors.push_back(c.y());
          colors.push_back(c.z());
          colors.push_back(c.w());
        }
      } else {
        for (size_t i = 0; i < vertexCount; ++i) {
          colors[i * 4u + 0u] = 1.0f;
          colors[i * 4u + 1u] = 1.0f;
          colors[i * 4u + 2u] = 1.0f;
          colors[i * 4u + 3u] = 1.0f;
        }
      }

      indices.reserve(indexCount);
      for (const auto idx : data.indices) {
        indices.push_back(static_cast<uint32_t>(idx));
      }
      const bool hasRayTracingMaterialSlots =
          multiMaterials && multiMaterials->size() > 1 &&
          data.triangleMaterialIndices.size() == indexCount / 3u;
      if (hasRayTracingMaterialSlots) {
        rayTracingMaterialIndices.reserve(data.triangleMaterialIndices.size());
        for (const auto materialIndex : data.triangleMaterialIndices) {
          rayTracingMaterialIndices.push_back(materialIndex);
        }
      }
      renderer->updateMeshGeometry(positions.data(), normals.data(), uvs.data(),
                                   indices.data(), colors.data(), uvs1.data(),
                                   tangents.data());

      // Prepare the mesh-shader resources alongside the indexed fallback.
      // The packed index stream is already expanded per meshlet by Mesh, so
      // the first integration pass can address source positions directly.
      const auto meshletData = mesh.generateMeshletLODData();
      if (meshletData.isValid()) {
        std::vector<ArtifactCore::MeshRenderer::MeshletGpu> gpuMeshlets;
        gpuMeshlets.reserve(static_cast<size_t>(meshletData.meshlets.size()));
        for (const auto& meshlet : meshletData.meshlets) {
          ArtifactCore::MeshRenderer::MeshletGpu gpuMeshlet{};
          gpuMeshlet.indexOffset = meshlet.firstIndex;
          gpuMeshlet.indexCount = meshlet.indexCount;
          gpuMeshlet.vertexOffset = 0;
          gpuMeshlet.vertexCount = meshlet.indexCount;
          gpuMeshlet.boundsCenter[0] = meshlet.boundsCenter.x();
          gpuMeshlet.boundsCenter[1] = meshlet.boundsCenter.y();
          gpuMeshlet.boundsCenter[2] = meshlet.boundsCenter.z();
          gpuMeshlet.boundsRadius = meshlet.boundsRadius;
          gpuMeshlets.push_back(gpuMeshlet);
        }

        std::vector<uint32_t> meshletIndices;
        meshletIndices.reserve(static_cast<size_t>(meshletData.lodIndices.size()));
        for (const auto index : meshletData.lodIndices) {
          meshletIndices.push_back(static_cast<uint32_t>(index));
        }

        std::vector<ArtifactCore::MeshRenderer::MeshletLodGpu> gpuLods;
        gpuLods.reserve(static_cast<size_t>(meshletData.levels.size()));
        for (const auto& level : meshletData.levels) {
          ArtifactCore::MeshRenderer::MeshletLodGpu gpuLod{};
          gpuLod.meshletOffset = static_cast<uint32_t>(level.meshletOffset);
          gpuLod.meshletCount = static_cast<uint32_t>(level.meshletCount);
          gpuLod.switchPixels = level.switchDistancePixels;
          gpuLods.push_back(gpuLod);
        }
        renderer->updateMeshletGeometry(
            gpuMeshlets.data(), gpuMeshlets.size(), meshletIndices.data(),
            meshletIndices.size(), gpuLods.data(), gpuLods.size());
      }
      auto& state = meshRendererGeometry_[cacheKey];
      state.meshIdentity = &mesh;
      state.meshRevision = meshRevision;
      state.vertexCount = vertexCount;
      state.indexCount = indexCount;
      state.contentHash = geometryHash;
    }

    const auto supportsRayTracingAlpha = [](const ArtifactCore::Material& candidate) {
      if (candidate.alphaMode() == ArtifactCore::MaterialAlphaMode::Masked) {
        return true;
      }
      return candidate.alphaMode() == ArtifactCore::MaterialAlphaMode::Opaque &&
             candidate.opacity() >= 0.9999f &&
             candidate.baseColor().alphaF() >= 0.9999f;
    };
    bool rayTracingOpaque = wantedInstances == 1 && opacity >= 0.9999f &&
                            supportsRayTracingAlpha(material);
    if (rayTracingOpaque && multiMaterials && multiMaterials->size() > 1 &&
        mesh.materialSlotCount() > 0) {
      for (const auto& slotMaterial : *multiMaterials) {
        if (!supportsRayTracingAlpha(slotMaterial)) {
          rayTracingOpaque = false;
          break;
        }
      }
    }
    // Instanced draws skip ray-tracing registration: one BLAS/TLAS entry per
    // mesh cannot represent N instance transforms (future work).
    if (wantedInstances == 1 && rayTracingGeometryTracking) {
      const ArtifactCore::UniString rayTracingId(cacheKey);
      if (!rayTracingOpaque) {
        if (rayTracingManager_->setInstanceActive(rayTracingId, false)) {
          rayTracingManager_->buildTLAS(deviceManager_.immediateContext());
        }
      } else if (renderer->positionBuffer() && renderer->vertexCount() > 0) {
        Diligent::float4x4 transform = Diligent::float4x4::Identity();
        const float* transformData = modelMatrix.constData();
        for (int row = 0; row < 4; ++row) {
          for (int column = 0; column < 4; ++column) {
            transform.Data()[row * 4 + column] =
                transformData[column * 4 + row];
          }
        }
        bool tlasDirty = false;
        if (geometryChangedForRayTracing ||
            !rayTracingManager_->hasBLAS(rayTracingId)) {
          ArtifactCore::RTGeometryData geometry;
          geometry.pVertexBuffer = renderer->positionBuffer();
          geometry.vertexCount = static_cast<Uint32>(renderer->vertexCount());
          geometry.pIndexBuffer = renderer->indexBuffer();
          geometry.indexCount = static_cast<Uint32>(renderer->indexCount());
          geometry.transform = transform;
          geometry.geometryRevision = rayTracingGeometryRevision;
          geometry.topologyRevision = rayTracingTopologyRevision;
          tlasDirty = rayTracingManager_->createOrUpdateBLAS(
              rayTracingId, geometry);
          if (geometryChangedForRayTracing) {
            rayTracingManager_->updateShadingGeometry(
                rayTracingId, positions.data(),
                static_cast<Uint32>(renderer->vertexCount()), indices.data(),
                static_cast<Uint32>(renderer->indexCount()),
                rayTracingHasVertexNormals ? normals.data() : nullptr,
                rayTracingMaterialIndices.empty()
                    ? nullptr : rayTracingMaterialIndices.data(),
                rayTracingHasUvs ? uvs.data() : nullptr,
                colors.data(),
                uvs1.data());
            tlasDirty = true;
          }
        } else {
          tlasDirty = rayTracingManager_->updateInstanceTransform(
              rayTracingId, transform);
        }
        const auto makeRayTracingPbrMaterial = [opacity](const ArtifactCore::Material& source) {
          ArtifactCore::RTPbrMaterial result;
          const QColor baseColor = source.baseColor();
          result.baseColor[0] = baseColor.redF();
          result.baseColor[1] = baseColor.greenF();
          result.baseColor[2] = baseColor.blueF();
          result.baseColorAlpha = baseColor.alphaF();
          result.baseColorUvScale = source.baseColorUvScale();
          result.baseColorUvRotationDegrees =
              source.baseColorUvRotationDegrees();
          result.baseColorUvOffsetU = source.baseColorUvOffsetU();
          result.baseColorUvOffsetV = source.baseColorUvOffsetV();
          result.baseColorUvSet = source.baseColorUvSet();
          result.metallicRoughnessUvScale =
              source.metallicRoughnessUvScale();
          result.metallicRoughnessUvOffsetU =
              source.metallicRoughnessUvOffsetU();
          result.metallicRoughnessUvOffsetV =
              source.metallicRoughnessUvOffsetV();
          result.metallicRoughnessUvRotationDegrees =
              source.metallicRoughnessUvRotationDegrees();
          result.metallicRoughnessUvSet =
              source.metallicRoughnessUvSet();
          result.metallic = source.metallic();
          result.roughness = source.roughness();
          result.diffuseRoughness = source.diffuseRoughness();
          result.specular = source.specular();
          const QColor specularTint = source.specularTint();
          result.specularTint[0] = specularTint.redF();
          result.specularTint[1] = specularTint.greenF();
          result.specularTint[2] = specularTint.blueF();
          result.thinFilmThickness = source.thinFilmThickness();
          result.thinFilmIOR = source.thinFilmIOR();
          result.ior = source.ior();
          result.transmission = source.transmission();
          result.clearcoat = source.clearcoat();
          result.clearcoatRoughness = source.clearcoatRoughness();
          result.clearcoatIOR = source.clearcoatIOR();
          result.clearcoatTexture = source.clearcoatTexture();
          result.clearcoatTextureUvScale =
              source.clearcoatTextureUvScale();
          result.clearcoatTextureUvOffsetU =
              source.clearcoatTextureUvOffsetU();
          result.clearcoatTextureUvOffsetV =
              source.clearcoatTextureUvOffsetV();
          result.clearcoatTextureUvRotationDegrees =
              source.clearcoatTextureUvRotationDegrees();
          result.clearcoatTextureUvSet = source.clearcoatTextureUvSet();
          result.clearcoatRoughnessTexture =
              source.clearcoatRoughnessTexture();
          result.clearcoatRoughnessTextureUvScale =
              source.clearcoatRoughnessTextureUvScale();
          result.clearcoatRoughnessTextureUvOffsetU =
              source.clearcoatRoughnessTextureUvOffsetU();
          result.clearcoatRoughnessTextureUvOffsetV =
              source.clearcoatRoughnessTextureUvOffsetV();
          result.clearcoatRoughnessTextureUvRotationDegrees =
              source.clearcoatRoughnessTextureUvRotationDegrees();
          result.clearcoatRoughnessTextureUvSet =
              source.clearcoatRoughnessTextureUvSet();
          const QColor clearcoatTint = source.clearcoatTint();
          result.clearcoatTint[0] = clearcoatTint.redF();
          result.clearcoatTint[1] = clearcoatTint.greenF();
          result.clearcoatTint[2] = clearcoatTint.blueF();
          result.clearcoatNormalStrength =
              source.clearcoatNormalStrength();
          result.clearcoatNormalTexture = source.clearcoatNormalTexture();
          result.clearcoatNormalUvRotationDegrees =
              source.clearcoatNormalUvRotationDegrees();
          result.clearcoatNormalUvScale = source.clearcoatNormalUvScale();
          result.clearcoatNormalUvOffsetU =
              source.clearcoatNormalUvOffsetU();
          result.clearcoatNormalUvOffsetV =
              source.clearcoatNormalUvOffsetV();
          result.clearcoatNormalUvSet = source.clearcoatNormalUvSet();
          result.sheen = source.sheen();
          result.subsurface = source.subsurface();
          result.subsurfaceIOR = source.subsurfaceIOR();
          result.subsurfaceAnisotropy = source.subsurfaceAnisotropy();
          const QColor subsurfaceColor = source.subsurfaceColor();
          result.subsurfaceColor[0] = subsurfaceColor.redF();
          result.subsurfaceColor[1] = subsurfaceColor.greenF();
          result.subsurfaceColor[2] = subsurfaceColor.blueF();
          const QVector3D subsurfaceRadius = source.subsurfaceRadius();
          result.subsurfaceRadius[0] = subsurfaceRadius.x();
          result.subsurfaceRadius[1] = subsurfaceRadius.y();
          result.subsurfaceRadius[2] = subsurfaceRadius.z();
          result.sheenRoughness = source.sheenRoughness();
          const QColor sheenTint = source.sheenTint();
          result.sheenTint[0] = sheenTint.redF();
          result.sheenTint[1] = sheenTint.greenF();
          result.sheenTint[2] = sheenTint.blueF();
          result.sheenColorTexture = source.sheenColorTexture();
          const auto sheenColorUv = source.sheenColorTextureUvTransform();
          result.sheenColorTextureUvScaleU = sheenColorUv.scaleU;
          result.sheenColorTextureUvScaleV = sheenColorUv.scaleV;
          result.sheenColorTextureUvRotationDegrees =
              sheenColorUv.rotationDegrees;
          result.sheenColorTextureUvOffsetU = sheenColorUv.offsetU;
          result.sheenColorTextureUvOffsetV = sheenColorUv.offsetV;
          result.sheenColorTextureUvSet = sheenColorUv.uvSet;
          result.sheenRoughnessTexture = source.sheenRoughnessTexture();
          const auto sheenRoughnessUv =
              source.sheenRoughnessTextureUvTransform();
          result.sheenRoughnessTextureUvScaleU = sheenRoughnessUv.scaleU;
          result.sheenRoughnessTextureUvScaleV = sheenRoughnessUv.scaleV;
          result.sheenRoughnessTextureUvRotationDegrees =
              sheenRoughnessUv.rotationDegrees;
          result.sheenRoughnessTextureUvOffsetU = sheenRoughnessUv.offsetU;
          result.sheenRoughnessTextureUvOffsetV = sheenRoughnessUv.offsetV;
          result.sheenRoughnessTextureUvSet = sheenRoughnessUv.uvSet;
          result.anisotropy = source.anisotropy();
          result.anisotropyRotationDegrees =
              source.anisotropyRotationDegrees();
          result.anisotropyTexture = source.anisotropyTexture();
          const auto anisotropyUv = source.anisotropyTextureUvTransform();
          result.anisotropyTextureUvScaleU = anisotropyUv.scaleU;
          result.anisotropyTextureUvScaleV = anisotropyUv.scaleV;
          result.anisotropyTextureUvRotationDegrees =
              anisotropyUv.rotationDegrees;
          result.anisotropyTextureUvOffsetU = anisotropyUv.offsetU;
          result.anisotropyTextureUvOffsetV = anisotropyUv.offsetV;
          result.anisotropyTextureUvSet = anisotropyUv.uvSet;
          const QColor emissionColor = source.emissionColor();
          result.emissionColor[0] = emissionColor.redF();
          result.emissionColor[1] = emissionColor.greenF();
          result.emissionColor[2] = emissionColor.blueF();
          result.emissionStrength = source.emissionStrength();
          result.opacity = std::clamp(
              opacity * source.opacity(), 0.0f, 1.0f);
          result.alphaCutoff = source.alphaCutoff();
          result.alphaMode = static_cast<Uint32>(source.alphaMode());
          result.thinWall = source.thinWall() ? 1.0f : 0.0f;
          result.emissionTexture = source.emissionTexture();
          result.opacityTexture = source.opacityTexture();
          result.opacityTextureUvScale = source.opacityTextureUvScale();
          result.opacityTextureUvOffsetU =
              source.opacityTextureUvOffsetU();
          result.opacityTextureUvOffsetV =
              source.opacityTextureUvOffsetV();
          result.opacityTextureUvRotationDegrees =
              source.opacityTextureUvRotationDegrees();
          result.opacityTextureUvSet = source.opacityTextureUvSet();
          result.baseColorTexture = source.baseColorTexture();
          result.metallicRoughnessTexture = source.metallicRoughnessTexture();
          result.metallicTexture = source.metallicTexture();
          const auto metallicTextureUv = source.metallicTextureUvTransform();
          result.metallicTextureUvScaleU = metallicTextureUv.scaleU;
          result.metallicTextureUvScaleV = metallicTextureUv.scaleV;
          result.metallicTextureUvRotationDegrees =
              metallicTextureUv.rotationDegrees;
          result.metallicTextureUvOffsetU = metallicTextureUv.offsetU;
          result.metallicTextureUvOffsetV = metallicTextureUv.offsetV;
          result.metallicTextureUvSet = metallicTextureUv.uvSet;
          result.roughnessTexture = source.roughnessTexture();
          const auto roughnessTextureUv = source.roughnessTextureUvTransform();
          result.roughnessTextureUvScaleU = roughnessTextureUv.scaleU;
          result.roughnessTextureUvScaleV = roughnessTextureUv.scaleV;
          result.roughnessTextureUvRotationDegrees =
              roughnessTextureUv.rotationDegrees;
          result.roughnessTextureUvOffsetU = roughnessTextureUv.offsetU;
          result.roughnessTextureUvOffsetV = roughnessTextureUv.offsetV;
          result.roughnessTextureUvSet = roughnessTextureUv.uvSet;
          result.normalTexture = source.normalTexture();
          result.normalStrength = source.normalStrength();
          result.normalUvRotationDegrees =
              source.normalUvRotationDegrees();
          result.normalUvScale = source.normalUvScale();
          result.normalUvOffsetU = source.normalUvOffsetU();
          result.normalUvOffsetV = source.normalUvOffsetV();
          result.normalUvSet = source.normalUvSet();
          result.occlusionTexture = source.occlusionTexture();
          result.occlusionTextureUvScale =
              source.occlusionTextureUvScale();
          result.occlusionTextureUvOffsetU =
              source.occlusionTextureUvOffsetU();
          result.occlusionTextureUvOffsetV =
              source.occlusionTextureUvOffsetV();
          result.occlusionTextureUvRotationDegrees =
              source.occlusionTextureUvRotationDegrees();
          result.occlusionTextureUvSet =
              source.occlusionTextureUvSet();
          result.emissionTextureUvScale =
              source.emissionTextureUvScale();
          result.emissionTextureUvOffsetU =
              source.emissionTextureUvOffsetU();
          result.emissionTextureUvOffsetV =
              source.emissionTextureUvOffsetV();
          result.emissionTextureUvRotationDegrees =
              source.emissionTextureUvRotationDegrees();
          result.emissionTextureUvSet = source.emissionTextureUvSet();
          result.occlusionStrength = source.occlusionStrength();
          result.uvOffsetU = source.uvOffsetU();
          result.uvOffsetV = source.uvOffsetV();
          result.uvScaleU = source.uvScaleU();
          result.uvScaleV = source.uvScaleV();
          result.uvRotationDegrees = source.uvRotationDegrees();
          return result;
        };
        rayTracingManager_->setEnvironmentLighting(
            deviceManager_.immediateContext(), renderer->irradianceMapView(),
            renderer->environmentMapView(), renderer->brdfLutView(),
            renderer->hasEnvironmentMap(), environmentMapIntensity_,
            environmentMapRotation_, renderer->sheenEnvironmentMapView());
        if (multiMaterials && multiMaterials->size() > 1 &&
            mesh.materialSlotCount() > 0) {
          for (size_t materialIndex = 0;
               materialIndex < multiMaterials->size(); ++materialIndex) {
            tlasDirty = rayTracingManager_->setInstancePbrMaterial(
                            rayTracingId,
                            makeRayTracingPbrMaterial((*multiMaterials)[materialIndex]),
                            static_cast<Uint32>(materialIndex)) || tlasDirty;
          }
        } else {
          tlasDirty = rayTracingManager_->setInstancePbrMaterial(
                          rayTracingId, makeRayTracingPbrMaterial(material)) ||
                      tlasDirty;
        }
        if (tlasDirty) {
          rayTracingManager_->buildTLAS(deviceManager_.immediateContext());
        }
      }
    }

    renderer->setViewMatrix(meshViewMatrix_.constData());
    renderer->setProjectionMatrix(meshProjMatrix_.constData());
    renderer->setMeshletMatrices(meshViewMatrix_.constData(),
                                 meshProjMatrix_.constData(),
                                 modelMatrix.constData());
    renderer->setPreviousViewMatrix(previousMeshViewMatrix_.constData());
    renderer->setPreviousProjectionMatrix(previousMeshProjMatrix_.constData());
    const bool lowMaterialLOD = detailLevel_ == LODManager::DetailLevel::Low;
    const bool usesMaterialSlots =
        multiMaterials && multiMaterials->size() > 1 &&
        mesh.materialSlotCount() > 0;
    // A mesh that concatenates several source primitives (a USD stage with
    // multiple UsdGeomMesh prims) carries material slots.  Publish the spans so
    // the renderer can issue one draw per material instead of a single draw
    // over the whole index buffer.  Spans come from the mesh and only change
    // when the geometry does, so this runs outside the per-frame hot path.
    if (usesMaterialSlots) {
      std::vector<ArtifactCore::MeshRenderer::MaterialRange>& ranges =
          materialRangeCache_[cacheKey];
      bool rangesDirty = ranges.size() !=
                         static_cast<std::size_t>(mesh.materialSlotCount());
      if (!rangesDirty) {
        for (std::size_t i = 0; i < ranges.size(); ++i) {
          const auto& slot = mesh.materialSlots()[static_cast<int>(i)];
          if (slot.indexCount <= 0 ||
              ranges[i].firstIndex != static_cast<std::uint32_t>(slot.firstIndex) ||
              ranges[i].indexCount != static_cast<std::uint32_t>(slot.indexCount) ||
              ranges[i].materialIndex !=
                  static_cast<std::uint32_t>(slot.materialIndex)) {
            rangesDirty = true;
            break;
          }
        }
      }
      if (rangesDirty) {
        ranges.clear();
        ranges.reserve(static_cast<std::size_t>(mesh.materialSlotCount()));
        for (int slotIndex = 0; slotIndex < mesh.materialSlotCount(); ++slotIndex) {
          const auto& slot = mesh.materialSlots()[slotIndex];
          if (slot.indexCount <= 0) {
            continue;
          }
          ArtifactCore::MeshRenderer::MaterialRange range;
          range.firstIndex = static_cast<std::uint32_t>(slot.firstIndex);
          range.indexCount = static_cast<std::uint32_t>(slot.indexCount);
          range.materialIndex = static_cast<std::uint32_t>(slot.materialIndex);
          ranges.push_back(range);
        }
      }
      for (auto& range : ranges) {
        if (range.materialIndex >= multiMaterials->size()) {
          continue;
        }
        const auto& slotMaterial = (*multiMaterials)[range.materialIndex];
        const QColor slotColor = slotMaterial.baseColor();
        auto& state = range.material;
        range.baseColorTexturePath =
            slotMaterial.baseColorTexture().toQString().trimmed();
        range.metallicRoughnessTexturePath =
            slotMaterial.metallicRoughnessTexture().toQString().trimmed();
        range.metallicTexturePath =
            slotMaterial.metallicTexture().toQString().trimmed();
        range.roughnessTexturePath =
            slotMaterial.roughnessTexture().toQString().trimmed();
        range.normalTexturePath =
            lowMaterialLOD ? QString()
                           : slotMaterial.normalTexture().toQString().trimmed();
        range.clearcoatTexturePath =
            slotMaterial.clearcoatTexture().toQString().trimmed();
        range.clearcoatRoughnessTexturePath =
            slotMaterial.clearcoatRoughnessTexture().toQString().trimmed();
        range.sheenColorTexturePath =
            slotMaterial.sheenColorTexture().toQString().trimmed();
        range.sheenRoughnessTexturePath =
            slotMaterial.sheenRoughnessTexture().toQString().trimmed();
        range.anisotropyTexturePath =
            slotMaterial.anisotropyTexture().toQString().trimmed();
        range.clearcoatNormalTexturePath = lowMaterialLOD
            ? QString()
            : slotMaterial.clearcoatNormalTexture().toQString().trimmed();
        range.occlusionTexturePath =
            lowMaterialLOD ? QString()
                           : slotMaterial.occlusionTexture().toQString().trimmed();
        range.emissionTexturePath =
            slotMaterial.emissionTexture().toQString().trimmed();
        range.opacityTexturePath =
            slotMaterial.opacityTexture().toQString().trimmed();
        range.transparent =
            slotMaterial.alphaMode() ==
                ArtifactCore::MaterialAlphaMode::Blended ||
            (slotMaterial.alphaMode() ==
                 ArtifactCore::MaterialAlphaMode::Opaque &&
             (slotMaterial.opacity() * slotColor.alphaF() < 0.9999f ||
              slotMaterial.hasOpacityTexture()));
        state.baseColorFactor = {
            slotColor.redF(), slotColor.greenF(), slotColor.blueF(),
            slotMaterial.opacity() * slotColor.alphaF()};

        const QColor emission = slotMaterial.emissionColor();
        state.emissionColorStrength = {
            emission.redF(), emission.greenF(), emission.blueF(),
            slotMaterial.emissionStrength()};
        state.pbrFactors = {
            slotMaterial.metallic(), slotMaterial.roughness(),
            slotMaterial.normalStrength(), slotMaterial.occlusionStrength()};
        state.pbrTextureFlags = {
            slotMaterial.hasMetallicRoughnessTexture() ? 1.0f : 0.0f,
            lowMaterialLOD || !slotMaterial.hasNormalTexture() ? 0.0f : 1.0f,
            lowMaterialLOD || !slotMaterial.hasOcclusionTexture() ? 0.0f : 1.0f,
            slotMaterial.alphaMode() ==
                    ArtifactCore::MaterialAlphaMode::Masked
                ? 1.0f : 0.0f};
        const auto metallicTextureUv =
            slotMaterial.metallicTextureUvTransform();
        const auto roughnessTextureUv =
            slotMaterial.roughnessTextureUvTransform();
        state.pbrTextureFlags2 = {
            slotMaterial.hasMetallicTexture() ? 1.0f : 0.0f,
            slotMaterial.hasRoughnessTexture() ? 1.0f : 0.0f,
            metallicTextureUv.uvSet == 1 ? 1.0f : 0.0f,
            roughnessTextureUv.uvSet == 1 ? 1.0f : 0.0f};
        state.metallicTextureUvTransform = {
            metallicTextureUv.scaleU, metallicTextureUv.scaleV,
            metallicTextureUv.offsetU, metallicTextureUv.offsetV};
        state.roughnessTextureUvTransform = {
            roughnessTextureUv.scaleU, roughnessTextureUv.scaleV,
            roughnessTextureUv.offsetU, roughnessTextureUv.offsetV};
        state.independentPbrTextureUvRotation = {
            metallicTextureUv.rotationDegrees *
                (3.14159265358979323846f / 180.0f),
            roughnessTextureUv.rotationDegrees *
                (3.14159265358979323846f / 180.0f),
            0.0f, 0.0f};
        state.principledFactors = {
            slotMaterial.specular(), slotMaterial.ior(),
            slotMaterial.transmission(), slotMaterial.sheen()};
        state.transmissionMode = {
            slotMaterial.thinWall() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
        const QColor specularTint = slotMaterial.specularTint();
        state.specularTintFactors = {specularTint.redF(), specularTint.greenF(),
                                     specularTint.blueF(), 0.0f};
        state.thinFilmFactors = {slotMaterial.thinFilmThickness(),
                                 slotMaterial.thinFilmIOR(), 0.0f, 0.0f};
        state.clearcoatFactors = {
            slotMaterial.clearcoat(), slotMaterial.clearcoatRoughness(),
            slotMaterial.clearcoatIOR(),
            slotMaterial.clearcoatNormalTexture().toQString().trimmed().isEmpty()
                ? 0.0f : 1.0f};
        state.clearcoatTextureFactors = {
            slotMaterial.hasClearcoatTexture() ? 1.0f : 0.0f,
            slotMaterial.clearcoatTextureUvSet() == 1 ? 1.0f : 0.0f,
            slotMaterial.clearcoatTextureUvScale(),
            slotMaterial.clearcoatTextureUvRotationDegrees() *
                std::numbers::pi_v<float> / 180.0f};
        state.clearcoatTextureUvOffset = {
            slotMaterial.clearcoatTextureUvOffsetU(),
            slotMaterial.clearcoatTextureUvOffsetV(), 0.0f, 0.0f};
        state.clearcoatRoughnessTextureFactors = {
            slotMaterial.clearcoatRoughnessTexture().toQString().trimmed().isEmpty()
                ? 0.0f : 1.0f,
            slotMaterial.clearcoatRoughnessTextureUvSet() == 1 ? 1.0f : 0.0f,
            slotMaterial.clearcoatRoughnessTextureUvScale(),
            slotMaterial.clearcoatRoughnessTextureUvRotationDegrees() *
                std::numbers::pi_v<float> / 180.0f};
        state.clearcoatRoughnessTextureUvOffset = {
            slotMaterial.clearcoatRoughnessTextureUvOffsetU(),
            slotMaterial.clearcoatRoughnessTextureUvOffsetV(), 0.0f, 0.0f};
        const auto sheenUv = slotMaterial.sheenColorTextureUvTransform();
        state.sheenColorTextureFactors = {
            0.0f, sheenUv.uvSet == 1 ? 1.0f : 0.0f,
            sheenUv.scaleU, sheenUv.scaleV};
        state.sheenColorTextureUvOffset = {
            sheenUv.offsetU, sheenUv.offsetV,
            sheenUv.rotationDegrees * std::numbers::pi_v<float> / 180.0f,
            0.0f};
        const auto sheenRoughnessUv =
            slotMaterial.sheenRoughnessTextureUvTransform();
        state.sheenRoughnessTextureFactors = {
            0.0f, sheenRoughnessUv.uvSet == 1 ? 1.0f : 0.0f,
            sheenRoughnessUv.scaleU, sheenRoughnessUv.scaleV};
        state.sheenRoughnessTextureUvOffset = {
            sheenRoughnessUv.offsetU, sheenRoughnessUv.offsetV,
            sheenRoughnessUv.rotationDegrees * std::numbers::pi_v<float> / 180.0f,
            0.0f};
        const QColor clearcoatTint = slotMaterial.clearcoatTint();
        state.clearcoatTintFactors = {
            clearcoatTint.redF(), clearcoatTint.greenF(),
            clearcoatTint.blueF(), slotMaterial.clearcoatNormalStrength()};
        state.alphaSettings[0] = slotMaterial.alphaCutoff();
        state.uvTransformA = {
            slotMaterial.uvOffsetU(), slotMaterial.uvOffsetV(),
            slotMaterial.uvScaleU(), slotMaterial.uvScaleV()};
        state.uvTransformB[0] =
            slotMaterial.uvRotationDegrees() * std::numbers::pi_v<float> /
            180.0f;
        state.uvTransformB[1] =
            slotMaterial.normalUvRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        state.uvTransformB[2] = slotMaterial.normalUvScale();
        state.uvTransformB[3] = slotMaterial.baseColorUvScale();
        state.baseColorTextureUvTransform[0] =
            slotMaterial.baseColorUvOffsetU();
        state.baseColorTextureUvTransform[1] =
            slotMaterial.baseColorUvOffsetV();
        state.baseColorTextureUvTransform[2] =
            slotMaterial.baseColorUvRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        state.baseColorTextureUvTransform[3] =
            slotMaterial.baseColorUvSet() == 1 ? 1.0f : 0.0f;
        state.normalTextureUvOffset[0] = slotMaterial.normalUvOffsetU();
        state.normalTextureUvOffset[1] = slotMaterial.normalUvOffsetV();
        state.normalTextureUvOffset[2] =
            slotMaterial.normalUvSet() == 1 ? 1.0f : 0.0f;
        state.normalTextureUvOffset[3] =
            slotMaterial.clearcoatNormalUvSet() == 1 ? 1.0f : 0.0f;
        state.textureUvSetSelectors[0] =
            slotMaterial.metallicRoughnessUvSet() == 1 ? 1.0f : 0.0f;
        state.textureUvSetSelectors[1] =
            slotMaterial.occlusionTextureUvSet() == 1 ? 1.0f : 0.0f;
        state.textureUvSetSelectors[2] =
            slotMaterial.emissionTextureUvSet() == 1 ? 1.0f : 0.0f;
        state.textureUvSetSelectors[3] =
            slotMaterial.opacityTextureUvSet() == 1 ? 1.0f : 0.0f;
        state.occlusionTextureUvTransform[0] =
            slotMaterial.occlusionTextureUvScale();
        state.occlusionTextureUvTransform[1] =
            slotMaterial.occlusionTextureUvOffsetU();
        state.occlusionTextureUvTransform[2] =
            slotMaterial.occlusionTextureUvOffsetV();
        state.occlusionTextureUvTransform[3] =
            slotMaterial.occlusionTextureUvRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        state.emissionTextureUvTransform[0] =
            slotMaterial.emissionTextureUvScale();
        state.emissionTextureUvTransform[1] =
            slotMaterial.emissionTextureUvOffsetU();
        state.emissionTextureUvTransform[2] =
            slotMaterial.emissionTextureUvOffsetV();
        state.emissionTextureUvRotation[0] =
            slotMaterial.emissionTextureUvRotationDegrees() *
            (3.14159265358979323846f / 180.0f);
        state.opacityTextureUvTransform[0] =
            slotMaterial.opacityTextureUvScale();
        state.opacityTextureUvOffset[0] =
            slotMaterial.opacityTextureUvOffsetU();
        state.opacityTextureUvOffset[1] =
            slotMaterial.opacityTextureUvOffsetV();
        state.opacityTextureUvTransform[3] =
            slotMaterial.opacityTextureUvRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        state.surfaceTextureUvTransform[0] =
            slotMaterial.metallicRoughnessUvScale();
        state.surfaceTextureUvTransform[1] =
            slotMaterial.metallicRoughnessUvOffsetU();
        state.surfaceTextureUvTransform[2] =
            slotMaterial.metallicRoughnessUvOffsetV();
        state.surfaceTextureUvTransform[3] =
            slotMaterial.metallicRoughnessUvRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        state.clearcoatNormalUvTransform[0] =
            slotMaterial.clearcoatNormalUvRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        state.clearcoatNormalUvTransform[1] =
            slotMaterial.clearcoatNormalUvScale();
        state.clearcoatNormalUvTransform[2] =
            slotMaterial.clearcoatNormalUvOffsetU();
        state.clearcoatNormalUvTransform[3] =
            slotMaterial.clearcoatNormalUvOffsetV();
        state.envFactors[0] = slotMaterial.environmentIntensity();
        const QColor sheenTint = slotMaterial.sheenTint();
        state.sheenFactors = {
            slotMaterial.sheenRoughness(), sheenTint.redF(),
            sheenTint.greenF(), sheenTint.blueF()};
        state.anisotropyFactors[0] = slotMaterial.anisotropy();
        state.anisotropyFactors[1] =
            slotMaterial.anisotropyRotationDegrees() *
            std::numbers::pi_v<float> / 180.0f;
        const auto anisotropyUv = slotMaterial.anisotropyTextureUvTransform();
        state.anisotropyTextureFactors = {
            0.0f, anisotropyUv.uvSet == 1 ? 1.0f : 0.0f,
            anisotropyUv.scaleU, anisotropyUv.scaleV};
        state.anisotropyTextureUvOffset = {
            anisotropyUv.offsetU, anisotropyUv.offsetV,
            anisotropyUv.rotationDegrees * std::numbers::pi_v<float> / 180.0f,
            0.0f};
        const QColor subsurfaceColor = slotMaterial.subsurfaceColor();
        state.subsurfaceFactors = {
            slotMaterial.subsurface(), subsurfaceColor.redF(),
            subsurfaceColor.greenF(), subsurfaceColor.blueF()};
        const QVector3D subsurfaceRadius = slotMaterial.subsurfaceRadius();
        state.subsurfaceRadius = {subsurfaceRadius.x(), subsurfaceRadius.y(),
                                  subsurfaceRadius.z(),
                                  slotMaterial.subsurfaceIOR()};
        state.subsurfaceScatteringFactors = {
            slotMaterial.subsurfaceAnisotropy(),
            slotMaterial.diffuseRoughness(), 0.0f, 0.0f};
      }
      renderer->setMaterialRanges(ranges.data(), ranges.size());
    } else {
      materialRangeCache_.erase(cacheKey);
      renderer->clearMaterialRanges();
    }
    // Keep the path-backed material as the fallback while allowing callers
    // such as image layers to bind a processed runtime surface for this draw.
    renderer->setBaseColorTexture(material.baseColorTexture().toQString());
    renderer->setBaseColorTextureView(baseColorTextureView);
    renderer->setBaseColorUvSet(material.baseColorUvSet());
    renderer->setPbrMapUvSets(
        material.metallicRoughnessUvSet(), material.occlusionTextureUvSet(),
        material.emissionTextureUvSet(), material.opacityTextureUvSet(),
        material.clearcoatNormalUvSet());
    renderer->setOpacityTexture(material.opacityTexture().toQString());
    renderer->setEmissionTexture(material.emissionTexture().toQString());
    renderer->setEmissionColor(material.emissionColor(),
                               material.emissionStrength());
    renderer->setPbrFactors(material.metallic(), material.roughness(),
                            material.normalStrength(),
                            material.occlusionStrength());
    renderer->setDiffuseRoughness(material.diffuseRoughness());
    renderer->setPrincipledFactors(material.specular(), material.ior(),
                                   material.transmission(), material.clearcoat(),
                                   material.clearcoatRoughness(), material.sheen(),
                                   material.clearcoatIOR(), material.thinWall());
    renderer->setSpecularTint(material.specularTint());
    renderer->setThinFilm(material.thinFilmThickness(), material.thinFilmIOR());
    renderer->setClearcoatTint(material.clearcoatTint(),
                               material.clearcoatNormalStrength());
    renderer->setClearcoatTexture(
        material.clearcoatTexture().toQString(),
        material.clearcoatTextureUvScale(),
        material.clearcoatTextureUvRotationDegrees(),
        material.clearcoatTextureUvOffsetU(),
        material.clearcoatTextureUvOffsetV(),
        material.clearcoatTextureUvSet());
    renderer->setClearcoatRoughnessTexture(
        material.clearcoatRoughnessTexture().toQString(),
        material.clearcoatRoughnessTextureUvScale(),
        material.clearcoatRoughnessTextureUvRotationDegrees(),
        material.clearcoatRoughnessTextureUvOffsetU(),
        material.clearcoatRoughnessTextureUvOffsetV(),
        material.clearcoatRoughnessTextureUvSet());
    const auto sheenColorUv = material.sheenColorTextureUvTransform();
    renderer->setSheenColorTexture(
        material.sheenColorTexture().toQString(), sheenColorUv.scaleU,
        sheenColorUv.scaleV, sheenColorUv.rotationDegrees,
        sheenColorUv.offsetU, sheenColorUv.offsetV, sheenColorUv.uvSet);
    const auto sheenRoughnessUv = material.sheenRoughnessTextureUvTransform();
    renderer->setSheenRoughnessTexture(
        material.sheenRoughnessTexture().toQString(), sheenRoughnessUv.scaleU,
        sheenRoughnessUv.scaleV, sheenRoughnessUv.rotationDegrees,
        sheenRoughnessUv.offsetU, sheenRoughnessUv.offsetV,
        sheenRoughnessUv.uvSet);
    renderer->setClearcoatNormalTexture(
        lowMaterialLOD ? QString()
                       : material.clearcoatNormalTexture().toQString());
    renderer->setSheenFactors(material.sheenRoughness(), material.sheenTint());
    renderer->setSubsurfaceFactors(material.subsurface(),
                                   material.subsurfaceColor(),
                                   material.subsurfaceRadius(),
                                   material.subsurfaceIOR(),
                                   material.subsurfaceAnisotropy());
    renderer->setAnisotropy(material.anisotropy(),
                            material.anisotropyRotationDegrees());
    const auto anisotropyUv = material.anisotropyTextureUvTransform();
    renderer->setAnisotropyTexture(
        material.anisotropyTexture().toQString(), anisotropyUv.scaleU,
        anisotropyUv.scaleV, anisotropyUv.rotationDegrees,
        anisotropyUv.offsetU, anisotropyUv.offsetV, anisotropyUv.uvSet);
    renderer->setUvTransform(material.uvOffsetU(), material.uvOffsetV(),
                             material.uvScaleU(), material.uvScaleV(),
                             material.uvRotationDegrees(),
                             material.normalUvRotationDegrees(),
                             material.normalUvScale(),
                             material.baseColorUvScale(),
                             material.baseColorUvOffsetU(),
                             material.baseColorUvOffsetV(),
                             material.baseColorUvRotationDegrees());
    renderer->setMetallicRoughnessUvScale(
        material.metallicRoughnessUvScale(),
        material.metallicRoughnessUvOffsetU(),
        material.metallicRoughnessUvOffsetV());
    renderer->setMetallicRoughnessUvRotation(
        material.metallicRoughnessUvRotationDegrees());
    renderer->setNormalUvOffset(material.normalUvOffsetU(),
                                material.normalUvOffsetV(),
                                material.normalUvSet());
    renderer->setOcclusionTextureUvScale(
        material.occlusionTextureUvScale(),
        material.occlusionTextureUvOffsetU(),
        material.occlusionTextureUvOffsetV());
    renderer->setOcclusionTextureUvRotation(
        material.occlusionTextureUvRotationDegrees());
    renderer->setEmissionTextureUvScale(
        material.emissionTextureUvScale(),
        material.emissionTextureUvOffsetU(),
        material.emissionTextureUvOffsetV());
    renderer->setEmissionTextureUvRotation(
        material.emissionTextureUvRotationDegrees());
    renderer->setOpacityTextureUvScale(
        material.opacityTextureUvScale(),
        material.opacityTextureUvOffsetU(),
        material.opacityTextureUvOffsetV());
    renderer->setOpacityTextureUvRotation(
        material.opacityTextureUvRotationDegrees());
    renderer->setClearcoatNormalUvTransform(
        material.clearcoatNormalUvRotationDegrees(),
        material.clearcoatNormalUvScale(),
        material.clearcoatNormalUvOffsetU(),
        material.clearcoatNormalUvOffsetV());
    renderer->setEnvironmentIntensity(material.environmentIntensity());
    renderer->setMetallicRoughnessTexture(
        material.metallicRoughnessTexture().toQString());
    renderer->setMetallicTexture(material.metallicTexture().toQString());
    renderer->setRoughnessTexture(material.roughnessTexture().toQString());
    const auto metallicTextureUv = material.metallicTextureUvTransform();
    renderer->setMetallicTextureUvTransform(
        metallicTextureUv.scaleU, metallicTextureUv.scaleV,
        metallicTextureUv.rotationDegrees, metallicTextureUv.offsetU,
        metallicTextureUv.offsetV, metallicTextureUv.uvSet);
    const auto roughnessTextureUv = material.roughnessTextureUvTransform();
    renderer->setRoughnessTextureUvTransform(
        roughnessTextureUv.scaleU, roughnessTextureUv.scaleV,
        roughnessTextureUv.rotationDegrees, roughnessTextureUv.offsetU,
        roughnessTextureUv.offsetV, roughnessTextureUv.uvSet);
    // Layer-owned material graph: MeshRenderer recompiles only when the
    // payload differs, so the per-frame call stays a string compare.
    renderer->setMaterialGraphJson(
        static_cast<std::string>(material.materialGraphJson()));
    renderer->setNormalTexture(lowMaterialLOD ? QString() : material.normalTexture().toQString());
    renderer->setOcclusionTexture(lowMaterialLOD ? QString() : material.occlusionTexture().toQString());
    bool sharedEnvironment = false;
    if (!environmentMapPath_.isEmpty()) {
      for (const auto& entry : meshRenderers_) {
        if (entry.second && entry.second.get() != renderer &&
            entry.second->hasEnvironmentMap()) {
          renderer->shareEnvironmentMapsFrom(*entry.second);
          sharedEnvironment = true;
          break;
        }
      }
    }
    if (!sharedEnvironment) {
      renderer->setEnvironmentMap(environmentMapPath_, environmentMapIntensity_);
    }
    renderer->setEnvironmentRotation(environmentMapRotation_);
    renderer->setSceneLights(m_sceneLights);
    const bool alphaMasked =
        material.alphaMode() == ArtifactCore::MaterialAlphaMode::Masked;
    renderer->setAlphaMasked(alphaMasked);
    renderer->setAlphaCutoff(material.alphaCutoff());
    // P1-4: viewport-only flag; MeshRenderer switches to prebuilt PSO
    // variants without rebuilding pipelines in the frame loop.
    renderer->setBackfaceCulling(meshBackfaceCulling_);
    const QColor color = material.baseColor();
    const int effectiveShadingMode =
        meshIdPassChannel_ == ArtifactIRenderer::ChannelType::ObjectId ? 5 :
        meshIdPassChannel_ == ArtifactIRenderer::ChannelType::MaterialId ? 6 :
        meshEmissionOnlyPass_ ? 4 :
        meshNormalOnlyPass_ ? 2 :
        meshVelocityOnlyPass_ ? 7 :
        meshAlbedoOnlyPass_ ? 1 :
        meshPositionOnlyPass_ ? 9 :
        meshUvOnlyPass_ ? 10
                            : std::clamp(shadingMode, 1, 8);
    const bool auxiliaryMeshPass =
        meshEmissionOnlyPass_ || meshIdPassChannel_ == ArtifactIRenderer::ChannelType::ObjectId ||
        meshIdPassChannel_ == ArtifactIRenderer::ChannelType::MaterialId || meshNormalOnlyPass_ ||
        meshVelocityOnlyPass_ || meshAlbedoOnlyPass_ || meshPositionOnlyPass_ ||
        meshUvOnlyPass_;
    const auto needsTransparentMaterialPass =
        [&](float instanceOpacity) {
          if (!usesMaterialSlots) {
            return !alphaMasked &&
                   (material.alphaMode() ==
                        ArtifactCore::MaterialAlphaMode::Blended ||
                    opacity * material.opacity() * color.alphaF() *
                            instanceOpacity < 0.9999f);
          }
          // Slot-local alpha lives in MaterialRange::transparent. This flag
          // now represents only object/instance opacity shared by all ranges.
          return opacity * instanceOpacity < 0.9999f;
        };
    float combinedAlpha = 1.0f;
    if (wantedInstances > 1 && instancedData) {
      // Caller-owned matrices/colors (CloneLayer world instances). Reuse the
      // buffer directly: no per-frame allocation on this path.
      float minInstanceAlpha = 1.0f;
      for (size_t i = 0; i < wantedInstances; ++i) {
        minInstanceAlpha = std::min(minInstanceAlpha, instancedData[i].color[3]);
      }
      combinedAlpha = std::clamp(opacity * material.opacity() * color.alphaF() *
                                 minInstanceAlpha, 0.0f, 1.0f);
      if (usesMaterialSlots) {
        float minMaterialAlpha = 1.0f;
        for (const auto& slotMaterial : *multiMaterials) {
          minMaterialAlpha = std::min(
              minMaterialAlpha,
              slotMaterial.opacity() * slotMaterial.baseColor().alphaF());
        }
        combinedAlpha = std::clamp(opacity * minMaterialAlpha *
                                       minInstanceAlpha,
                                   0.0f, 1.0f);
      }
      renderer->setTransparentPass(
          needsTransparentMaterialPass(minInstanceAlpha));
      if (meshIdPassChannel_ == ArtifactIRenderer::ChannelType::ObjectId ||
          meshIdPassChannel_ == ArtifactIRenderer::ChannelType::MaterialId) {
        // Debug ID passes need uniform colors: copy once (rare path only).
        std::vector<ArtifactCore::InstanceData> idInstances(
            instancedData, instancedData + wantedInstances);
        for (auto& idInstance : idInstances) {
          idInstance.color[0] = meshIdPassEncodedValue_;
          idInstance.color[1] = meshIdPassEncodedValue_;
          idInstance.color[2] = meshIdPassEncodedValue_;
          idInstance.color[3] = 1.0f;
          idInstance.timeOffset = static_cast<float>(effectiveShadingMode);
        }
        renderer->updateInstanceData(idInstances.data(), wantedInstances);
      } else {
        renderer->updateInstanceData(instancedData, wantedInstances);
      }
    } else {
    ArtifactCore::InstanceData instance{};
    const float* modelData = modelMatrix.constData();
    const QMatrix4x4& previousMatrix =
        previousModelMatrix ? *previousModelMatrix : modelMatrix;
    const float* previousModelData = previousMatrix.constData();
    for (int row = 0; row < 4; ++row) {
      for (int col = 0; col < 4; ++col) {
        instance.transform[row * 4 + col] = modelData[col * 4 + row];
        instance.previousTransform[row * 4 + col] =
            previousModelData[col * 4 + row];
      }
    }
    const float alpha = std::clamp(
        usesMaterialSlots ? opacity
                          : opacity * material.opacity() * color.alphaF(),
        0.0f, 1.0f);
    combinedAlpha = alpha;
    if (usesMaterialSlots) {
      float minMaterialAlpha = 1.0f;
      for (const auto& slotMaterial : *multiMaterials) {
        minMaterialAlpha = std::min(
            minMaterialAlpha,
            slotMaterial.opacity() * slotMaterial.baseColor().alphaF());
      }
      combinedAlpha = std::clamp(opacity * minMaterialAlpha, 0.0f, 1.0f);
    }
    renderer->setTransparentPass(
        needsTransparentMaterialPass(1.0f));
    if (meshIdPassChannel_ == ArtifactIRenderer::ChannelType::ObjectId ||
        meshIdPassChannel_ == ArtifactIRenderer::ChannelType::MaterialId) {
      instance.color[0] = meshIdPassEncodedValue_;
      instance.color[1] = meshIdPassEncodedValue_;
      instance.color[2] = meshIdPassEncodedValue_;
      instance.color[3] = 1.0f;
    } else {
      instance.color[0] = usesMaterialSlots ? 1.0f : color.redF();
      instance.color[1] = usesMaterialSlots ? 1.0f : color.greenF();
      instance.color[2] = usesMaterialSlots ? 1.0f : color.blueF();
      instance.color[3] = alpha;
    }
    instance.weight = 1.0f;
    instance.timeOffset = static_cast<float>(effectiveShadingMode);
    renderer->updateInstanceData(&instance, 1);
    }
    int shadowLightIndex = -1;
    if (m_shadowMapEnabled && m_shadowLight && !m_collectFogCasters) {
      const auto targetPosition = m_shadowLight->position();
      const auto targetDirection = m_shadowLight->direction();
      for (size_t lightIndex = 0; lightIndex < m_sceneLights.size(); ++lightIndex) {
        const auto& candidate = m_sceneLights[lightIndex];
        const auto candidatePosition = candidate.position();
        const auto candidateDirection = candidate.direction();
        const float positionDelta = std::abs(candidatePosition.x - targetPosition.x) +
            std::abs(candidatePosition.y - targetPosition.y) +
            std::abs(candidatePosition.z - targetPosition.z);
        const float directionDelta = std::abs(candidateDirection.x - targetDirection.x) +
            std::abs(candidateDirection.y - targetDirection.y) +
            std::abs(candidateDirection.z - targetDirection.z);
        if (candidate.type() == m_shadowLight->type() &&
            positionDelta < 1.0e-4f && directionDelta < 1.0e-4f) {
          shadowLightIndex = static_cast<int>(lightIndex);
          break;
        }
      }
    }
    renderer->setShadowMap(m_shadowMapSRV.RawPtr(),
                           m_shadowLightViewProjection.constData(),
                           m_shadowMapEnabled && m_shadowMapReady &&
                               shadowLightIndex >= 0,
                           shadowLightIndex,
                           0.0015f,
                           (m_shadowLight && m_shadowLight->castsShadows())
                               ? m_shadowLight->shadowSoftness()
                               : 0.0f);
    if (m_shadowMapEnabled && (shadowLightIndex >= 0 || m_collectFogCasters) &&
        combinedAlpha >= 0.9999f &&
        !material.hasOpacityTexture()) {
      const bool usesMaterialSlots = multiMaterials && multiMaterials->size() > 1;
      // Re-registration updates the instance count rather than adding a second
      // entry, because one MeshRenderer can be reused by several layers and the
      // prepass must see the largest instance count it was asked to draw.
      const auto existing = std::find_if(
          m_shadowCasters.begin(), m_shadowCasters.end(),
          [renderer](const ShadowCaster& caster) {
            return caster.renderer == renderer;
          });
      if (existing != m_shadowCasters.end()) {
        existing->instanceCount =
            std::max(existing->instanceCount, wantedInstances);
        existing->hasMaterialSlots = existing->hasMaterialSlots || usesMaterialSlots;
      } else {
        ShadowCaster caster;
        caster.renderer = renderer;
        caster.instanceCount = wantedInstances;
        caster.hasMaterialSlots = usesMaterialSlots;
        m_shadowCasters.push_back(caster);
      }
    }

    auto ctx = deviceManager_.immediateContext();
    if (!ctx) {
      const auto state = meshRendererGeometry_.find(cacheKey);
      traceResult(QStringLiteral("skip:no-immediate-context"),
                  state != meshRendererGeometry_.end()
                      ? state->second.vertexCount
                      : 0,
                  state != meshRendererGeometry_.end()
                      ? state->second.indexCount
                      : 0);
      return;
    }
    // 2D composition commands are buffered, while MeshRenderer issues an
    // immediate draw. Drain older commands first so a delayed background pass
    // cannot execute after the mesh and cover it.
    submitQueuedDraws(ctx.RawPtr());
    ScopedGpuDebugGroup debugGroup(ctx.RawPtr(), "ArtifactIRenderer.Mesh");
    bindActiveRenderTargets(ctx.RawPtr());
    if (auto* colorView = activeColorView()) {
      // The RTV may reinterpret an UNORM resource as SRGB. PSOs must match
      // the bound view's format rather than the underlying resource format.
      renderer->setRenderTargetFormat(colorView->GetDesc().Format);
    }
    bool meshShaderDrawn = false;
    // The mesh-shader path currently shades only the beauty output; AOV and
    // diagnostic passes must use the indexed path that honors the selected
    // effectiveShadingMode.
    if (wantedInstances == 1 && renderer->meshShaderReady() &&
        !auxiliaryMeshPass) {
      const QVector3D boundsMin = mesh.boundingBoxMin();
      const QVector3D boundsMax = mesh.boundingBoxMax();
      const QVector3D boundsCenter = (boundsMin + boundsMax) * 0.5f;
      const float boundsRadius = (boundsMax - boundsCenter).length();
      const QVector4D clipCenter =
          meshProjMatrix_ * meshViewMatrix_ * modelMatrix *
          QVector4D(boundsCenter, 1.0f);
      const float clipW = std::max(0.0001f, std::abs(clipCenter.w()));
      const float projectedRadiusPixels =
          boundsRadius * std::abs(meshProjMatrix_(1, 1)) *
          std::max(1.0f, m_viewportHeight) / (2.0f * clipW);
      meshShaderDrawn = renderer->prepareMeshShaderForProjectedSize(
                            ctx.RawPtr(), projectedRadiusPixels) &&
                        renderer->drawMeshletsGpuDriven(ctx.RawPtr());
    }
    if (!meshShaderDrawn) {
      renderer->prepare(ctx.RawPtr());
      if (!multiMaterials || multiMaterials->size() <= 1) {
        renderer->draw(ctx.RawPtr(), wantedInstances);
      } else {
        renderer->drawMaterialSlots(ctx.RawPtr(), wantedInstances);
      }
    }
    const auto state = meshRendererGeometry_.find(cacheKey);
    traceResult(QStringLiteral("gpu-draw-issued"),
                state != meshRendererGeometry_.end()
                    ? state->second.vertexCount
                    : 0,
                state != meshRendererGeometry_.end()
                    ? state->second.indexCount
                    : 0);
  }

 public:
  explicit Impl(RefCntAutoPtr<IRenderDevice> device,
                RefCntAutoPtr<IDeviceContext> context, QWidget* widget);
  Impl();
  void present();
  ~Impl();

  void initialize(QWidget* parent);
  void initializeRendererResources();
  void initializeOnRenderThread(HWND renderHwnd, int physicalWidth,
                                int physicalHeight, bool independentDevice,
                                int adapterId);
  void initializeHeadless(
      int width, int height, bool enableGpuClonerPlacement = false,
      ArtifactIRenderer::HeadlessOutputPrecision outputPrecision =
          ArtifactIRenderer::HeadlessOutputPrecision::Sdr8);
  void initializeHeadlessWithAdapter(
      int width, int height, int adapterId,
      bool enableGpuClonerPlacement = false,
      ArtifactIRenderer::HeadlessOutputPrecision outputPrecision =
          ArtifactIRenderer::HeadlessOutputPrecision::Sdr8);
  bool initializeViewportExposure();
  bool ensureViewportDisplayPostProcess();
  void updateViewportDisplayLut(const float *data, int edge,
                                float inputMin, float inputMax);
  void clearViewportDisplayLut();
  ITextureView *applyViewportDisplayTransform(ITextureView *source,
                                              ITextureView *destination,
                                              int width, int height);
  bool drawSmokeVolumeField(const float *densityField,
                            const float *flameLifetimeField,
                            int fieldWidth, int fieldHeight,
                            const QRectF &localBounds,
                            const QMatrix4x4 &transform,
                            const FloatColor &smokeColor,
                            float opacity,
                            float temporalPhaseSeconds,
                            float detailStrength,
                            const SmokeVolumeLook& look);
  bool initializeSmokeVolumePass();
  void resetSmokeVolumePass();
  bool initializeClonerGridPlacement();
  QImage readbackToImage() const;
  ArtifactCore::ImageF32x4_RGBA readbackToImageF32() const;
  QImage readbackDepthToImage() const;
  QImage readbackChannelToImage(ArtifactIRenderer::ChannelType channel) const;
  bool readbackDepthToFloatBuffer(std::vector<float>& outDepth,
                                  int& outWidth,
                                  int& outHeight) const;
  bool readbackTextureViewToFloatBuffer(ITextureView* textureView,
                                        std::vector<float>& outRgba,
                                        int& outWidth,
                                        int& outHeight) const;
  QImage readbackTextureViewToImage(
      ITextureView* textureView,
      ArtifactCore::SurfaceChannelOrder channelOrder) const;
  void createSwapChain(QWidget* widget);
  void recreateSwapChain(QWidget* widget);
  void beginFrameGpuProfiling(quint64 executionId);
  void endFrameGpuProfiling();
   double lastFrameGpuTimeMs() const;
  // Pass-level GPU timestamps. Per-pass brackets use QUERY_TYPE_TIMESTAMP only:
  // BeginQuery on a timestamp query does not increment Diligent's active-query
  // counter, so an intermediate ctx->Flush() inside the bracket stays legal on
  // D3D12 (DeviceContextD3D12Impl::BeginQuery increments it for every other
  // type, and Flush() asserts that counter is zero).
  bool beginGpuPassTiming(const char* passName);
  void endGpuPassTiming();
  bool hasFrameGpuTiming() const { return m_hasGpuFrameTiming; }
  quint64 lastFrameGpuTimingExecutionId() const {
    return m_lastGpuFrameTimingExecutionId;
  }
  quint64 presentAttemptCount() const { return presentAttemptCount_; }
  quint64 presentSuccessCount() const { return presentSuccessCount_; }
  quint64 presentFailureCount() const { return presentFailureCount_; }
  quint64 presentSkippedCount() const { return presentSkippedCount_; }
  quint64 deferredWorkerSubmitCount() const {
    return deferredWorkerSubmitCount_;
  }
  quint64 deferredWorkerShadowMapOverlapCount() const {
    return deferredWorkerShadowMapOverlapCount_;
  }
  quint64 deferredContextWorkCount() const {
    return deferredContextWorkCount_;
  }
  QString deferredContextWorkDebugState() const {
    switch (deferredContextWorkStatus_) {
    case 1: return QStringLiteral("rejected-invalid-request-or-capture");
    case 2: return QStringLiteral("rejected-no-immediate-context");
    case 3: return QStringLiteral("rejected-worker-not-idle");
    case 4: return QStringLiteral("rejected-worker-start");
    case 5: return QStringLiteral("recording-started");
    case 6: return QStringLiteral("execute-no-immediate-context");
    case 7: return QStringLiteral("recording-or-command-list-failed");
    case 8: return QStringLiteral("executed");
    default: return QStringLiteral("not-attempted");
    }
  }
  QString lastPresentStatus() const { return lastPresentStatus_; }
  QString gpuAdapterRecoveryDebugState() const {
    return QStringLiteral(
               "recoveryAttempts=%1 recoverySuccesses=%2 recoveryFailures=%3 "
               "previous={%4} current={%5}")
        .arg(deviceRecoveryAttemptCount_)
        .arg(deviceRecoverySuccessCount_)
        .arg(deviceRecoveryFailureCount_)
        .arg(deviceRecoveryPreviousAdapter_)
        .arg(deviceRecoveryCurrentAdapter_);
  }
  void beginFrameCostCapture();
  void endFrameCostCapture();
  ArtifactCore::RenderCostStats frameCostStats() const;
  QString pipelineStateCacheDebugState() const;
  void initGpuPassQueries();
  void collectGpuPassResults();
  void endGpuPassFrame(quint64 executionId);
  void openGpuPassBracket(IDeviceContext* ctx) const;
  void closeGpuPassBracket(IDeviceContext* ctx) const;
  QString gpuPassTimingDebugState() const;
  QString shadowMapDebugState() const;
  std::vector<ArtifactCore::FrameDebugPassRecord> frameDebugPasses() const;
   bool isInitialized() const { return m_initialized; }
  QImage readbackToImage(
      ArtifactCore::SurfaceChannelOrder channelOrder) const;
  bool readbackToImageAsync(ArtifactIRenderer::ReadbackCallback callback) const;
  bool readbackTextureViewToImageAsync(
      ITextureView* textureView,
      ArtifactCore::SurfaceChannelOrder channelOrder,
      ArtifactIRenderer::ReadbackCallback callback,
      ArtifactIRenderer::ReadbackBufferCallback bufferCallback = {},
      bool allowColdAllocation = false) const;

   void clear();
  void setClearColor(const FloatColor& color);
  void setMultiChannelEnabled(bool enabled);
  bool isMultiChannelEnabled() const { return m_multiChannelEnabled; }
  void setChannelEnabled(ArtifactIRenderer::ChannelType channel, bool enabled);
  bool isChannelEnabled(ArtifactIRenderer::ChannelType channel) const;
  void setAuxiliaryChannelSource(ArtifactIRenderer::ChannelType channel,
                                 ITextureView* textureView);
  void setMeshEmissionOnlyPass(bool enabled) { meshEmissionOnlyPass_ = enabled; }
  bool isMeshEmissionOnlyPass() const { return meshEmissionOnlyPass_; }
  void setMeshIdPass(ArtifactIRenderer::ChannelType channel, float encodedId) {
    meshIdPassChannel_ = channel;
    meshIdPassEncodedValue_ = encodedId;
  }
  void setMeshNormalOnlyPass(bool enabled) { meshNormalOnlyPass_ = enabled; }
  bool isMeshNormalOnlyPass() const { return meshNormalOnlyPass_; }
  void setMeshVelocityOnlyPass(bool enabled) { meshVelocityOnlyPass_ = enabled; }
  bool isMeshVelocityOnlyPass() const { return meshVelocityOnlyPass_; }
  void setMeshAlbedoOnlyPass(bool enabled) { meshAlbedoOnlyPass_ = enabled; }
  bool isMeshAlbedoOnlyPass() const { return meshAlbedoOnlyPass_; }
  void setMeshPositionOnlyPass(bool enabled) { meshPositionOnlyPass_ = enabled; }
  bool isMeshPositionOnlyPass() const { return meshPositionOnlyPass_; }
  void setMeshUvOnlyPass(bool enabled) { meshUvOnlyPass_ = enabled; }
  bool isMeshUvOnlyPass() const { return meshUvOnlyPass_; }
  void setMeshViewportShadingMode(int mode) {
    meshViewportShadingMode_ = std::clamp(mode, 0, 2);
  }
  void setMeshBackfaceCulling(bool enabled) {
    meshBackfaceCulling_ = enabled;
  }
  bool isMeshBackfaceCulling() const { return meshBackfaceCulling_; }
  int meshViewportShadingMode() const {
    // Auxiliary mesh passes (AOV channel passes) keep the layer's own solid
    // request so the pass data stays valid while a viewport shading mode is
    // active.
    const bool auxiliaryMeshPass =
        meshEmissionOnlyPass_ || meshNormalOnlyPass_ || meshVelocityOnlyPass_ ||
        meshAlbedoOnlyPass_ || meshPositionOnlyPass_ || meshUvOnlyPass_ ||
        meshIdPassChannel_ == ArtifactIRenderer::ChannelType::ObjectId ||
        meshIdPassChannel_ == ArtifactIRenderer::ChannelType::MaterialId;
    return auxiliaryMeshPass ? 0 : meshViewportShadingMode_;
  }
  FloatColor getClearColor() const { return clearColor_; }
  void reserveRenderCommandPackets(std::size_t totalCapacity);
  bool prepareParallelGeometryRecording();
  bool tryMergeCompletedWorkerBuffers(RenderCommandBufferPool& pool);
  void flushAndWait(bool restoreRenderTarget = true);
  void flush();
  void destroy();

  // Viewport
  void setViewportSize(float w, float h) { primitiveRenderer_.setViewportSize(w, h); m_viewportWidth = w; m_viewportHeight = h; }
  void setRenderViewportState(RenderViewportState state) {
    state.enabled = true;
    const bool changed =
        !m_renderViewportState_.enabled ||
        m_renderViewportState_.x != state.x ||
        m_renderViewportState_.y != state.y ||
        m_renderViewportState_.width != state.width ||
        m_renderViewportState_.height != state.height ||
        m_renderViewportState_.targetWidth != state.targetWidth ||
        m_renderViewportState_.targetHeight != state.targetHeight;
    if (changed) {
      if (auto ctx = deviceManager_.immediateContext();
          ctx && (!cmdBuf_.empty() || deferredPacketRecordPending_ ||
                  primitiveRenderer3D_.pendingGizmoVertexCount() > 0)) {
        // Submit packets against the viewport they were recorded for before
        // changing the state that a later deferred command list will replay.
        submitQueuedDraws(ctx.RawPtr());
      }
    }

    setViewportSize(state.width, state.height);
    m_renderViewportState_ = state;
    submitter_.setViewportState(state);
    if (auto ctx = deviceManager_.immediateContext()) {
      applyRenderViewportState(ctx.RawPtr());
    }
  }
  void setViewportRect(float w, float h) {
    RenderViewportState state;
    state.width = w;
    state.height = h;
    state.targetWidth = static_cast<Uint32>(w);
    state.targetHeight = static_cast<Uint32>(h);
    setRenderViewportState(state);
  }
  void setViewportRect(float x, float y, float w, float h,
                       float renderTargetW, float renderTargetH) {
    RenderViewportState state;
    state.x = x;
    state.y = y;
    state.width = w;
    state.height = h;
    state.targetWidth = static_cast<Uint32>(
        std::max(1.0f, std::round(renderTargetW)));
    state.targetHeight = static_cast<Uint32>(
        std::max(1.0f, std::round(renderTargetH)));
    setRenderViewportState(state);
  }
  void unbindColorTargetsForCompute() {
    if (auto ctx = deviceManager_.immediateContext()) {
      submitQueuedDraws(ctx.RawPtr());
      ctx->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }
  }
  void setCanvasSize(float w, float h) {
    if (nearlyEqual(m_canvasWidth, w) && nearlyEqual(m_canvasHeight, h)) {
      return;
    }
    primitiveRenderer_.setCanvasSize(w, h);
    m_canvasWidth = w;
    m_canvasHeight = h;
  }
  void setPan(float x, float y) {
    float currentX = 0.0f;
    float currentY = 0.0f;
    primitiveRenderer_.getPan(currentX, currentY);
    if (nearlyEqual(currentX, x) && nearlyEqual(currentY, y)) {
      return;
    }
    primitiveRenderer_.setPan(x, y);
  }
  void getPan(float& x, float& y) const  { primitiveRenderer_.getPan(x, y); }
  void setZoom(float zoom) {
    if (nearlyEqual(primitiveRenderer_.getZoom(), zoom)) {
      return;
    }
    primitiveRenderer_.setZoom(zoom);
  }
  float getZoom() const                  { return primitiveRenderer_.getZoom(); }
  void panBy(float dx, float dy)         { primitiveRenderer_.panBy(dx, dy); }
  void resetView()                       { primitiveRenderer_.resetView(); }
  void fitToViewport(float margin)       { primitiveRenderer_.fitToViewport(margin); }

  // LOD
  void setDetailLevel(LODManager::DetailLevel lod) { detailLevel_ = lod; }
  LODManager::DetailLevel detailLevel() const { return detailLevel_; }
  void fillToViewport(float margin)      { primitiveRenderer_.fillToViewport(margin); }
  void setViewMatrix(const QMatrix4x4& view) {
    primitiveRenderer_.setViewMatrix(view);
    primitiveRenderer3D_.setViewMatrix(view);
    meshViewMatrix_ = view;
  }
  void setProjectionMatrix(const QMatrix4x4& proj) {
    primitiveRenderer_.setProjectionMatrix(proj);
    primitiveRenderer3D_.setProjectionMatrix(proj);
    meshProjMatrix_ = proj;
  }
  void setUseExternalMatrices(bool use)  { primitiveRenderer_.setUseExternalMatrices(use); }
  void setGizmoCameraMatrices(const QMatrix4x4& view, const QMatrix4x4& proj) { primitiveRenderer3D_.setCameraMatrices(view, proj); }
  void resetGizmoCameraMatrices() { primitiveRenderer3D_.resetMatrices(); }
  void set3DCameraMatrices(const QMatrix4x4& view, const QMatrix4x4& proj) {
    primitiveRenderer3D_.setCameraMatrices(view, proj);
    meshViewMatrix_ = view;
    meshProjMatrix_ = proj;
    previousMeshViewMatrix_ = view;
    previousMeshProjMatrix_ = proj;
    particle3DCameraActive_ = true;
    particleViewMatrix_ = view;
    particleProjMatrix_ = proj;
  }
  void setPrevious3DCameraMatrices(const QMatrix4x4& view,
                                   const QMatrix4x4& proj) {
    previousMeshViewMatrix_ = view;
    previousMeshProjMatrix_ = proj;
  }
  void reset3DCameraMatrices() {
    primitiveRenderer3D_.resetMatrices();
    meshViewMatrix_.setToIdentity();
    meshProjMatrix_.setToIdentity();
    previousMeshViewMatrix_.setToIdentity();
    previousMeshProjMatrix_.setToIdentity();
    particle3DCameraActive_ = false;
    particleViewMatrix_.setToIdentity();
    particleProjMatrix_.setToIdentity();
  }
  void setStereoCameraMatrices(const QMatrix4x4& leftView,
                               const QMatrix4x4& rightView,
                               const QMatrix4x4& proj) {
    stereoCameraActive_ = true;
    stereoLeftViewMatrix_ = leftView;
    stereoRightViewMatrix_ = rightView;
    stereoProjectionMatrix_ = proj;
    set3DCameraMatrices(leftView, proj);
  }
  void resetStereoCameraMatrices() {
    stereoCameraActive_ = false;
    stereoLeftViewMatrix_.setToIdentity();
    stereoRightViewMatrix_.setToIdentity();
    stereoProjectionMatrix_.setToIdentity();
  }
  void zoomAroundViewportPoint(Detail::float2 pos, float newZoom)
  {
   primitiveRenderer_.zoomAroundViewportPoint(toDiligentFloat2(pos), newZoom);
  }
  Detail::float2 canvasToViewport(Detail::float2 pos) const
  {
   return toDetailFloat2(primitiveRenderer_.canvasToViewport(toDiligentFloat2(pos)));
  }
  Detail::float2 viewportToCanvas(Detail::float2 pos) const
  {
   return toDetailFloat2(primitiveRenderer_.viewportToCanvas(toDiligentFloat2(pos)));
  }

  // Draw (all delegate to primitiveRenderer_)
  void drawRectLocal(float x, float y, float w, float h, const FloatColor& color, float opacity)
  { primitiveRenderer_.drawRectLocal(x, y, w, h, color, opacity); }
  void drawRectOutlineLocal(float x, float y, float w, float h, const FloatColor& color)
  { primitiveRenderer_.drawRectOutlineLocal(x, y, w, h, color); }
  void drawRectOutline(float x, float y, float w, float h, const FloatColor& color)
  { primitiveRenderer_.drawRectOutlineLocal(x, y, w, h, color); }
  void drawRectOutline(float2 pos, float2 size, const FloatColor& color)
  { primitiveRenderer_.drawRectOutlineLocal(pos.x, pos.y, size.x, size.y, color); }
  void drawDashedRectOutline(float x, float y, float w, float h, const FloatColor& color,
                             float thickness, float dashLength, float gapLength)
  {
    const Detail::float2 topLeft{x, y};
    const Detail::float2 topRight{x + w, y};
    const Detail::float2 bottomRight{x + w, y + h};
    const Detail::float2 bottomLeft{x, y + h};
    primitiveRenderer_.drawDashedLineLocal(toDiligentFloat2(topLeft), toDiligentFloat2(topRight),
                                           thickness, dashLength, gapLength, color);
    primitiveRenderer_.drawDashedLineLocal(toDiligentFloat2(topRight), toDiligentFloat2(bottomRight),
                                           thickness, dashLength, gapLength, color);
    primitiveRenderer_.drawDashedLineLocal(toDiligentFloat2(bottomRight), toDiligentFloat2(bottomLeft),
                                           thickness, dashLength, gapLength, color);
    primitiveRenderer_.drawDashedLineLocal(toDiligentFloat2(bottomLeft), toDiligentFloat2(topLeft),
                                           thickness, dashLength, gapLength, color);
  }
  void drawDashedRectOutline(float2 pos, float2 size, const FloatColor& color,
                             float thickness, float dashLength, float gapLength)
  { drawDashedRectOutline(pos.x, pos.y, size.x, size.y, color, thickness, dashLength, gapLength); }
  void drawOverlayPanel(float x, float y, float w, float h, const FloatColor& fillColor,
                        const FloatColor& outlineColor, float opacity)
  {
    primitiveRenderer_.drawRectLocal(x, y, w, h, fillColor, opacity);
    primitiveRenderer_.drawRectOutlineLocal(x, y, w, h, outlineColor);
  }
  void drawOverlayPanel(float2 pos, float2 size, const FloatColor& fillColor,
                        const FloatColor& outlineColor, float opacity)
  { drawOverlayPanel(pos.x, pos.y, size.x, size.y, fillColor, outlineColor, opacity); }
  void drawRoundedPanel(float x, float y, float w, float h, float radius,
                        const FloatColor& fillColor,
                        const FloatColor& outlineColor,
                        float opacity,
                        float outlineThickness)
  {
    if (w <= 0.0f || h <= 0.0f) {
      return;
    }

    radius = std::max(0.0f, std::min(radius, std::min(w, h) * 0.5f));
    if (radius <= 0.01f) {
      drawOverlayPanel(x, y, w, h, fillColor, outlineColor, opacity);
      return;
    }

    const float inset = radius;
    const float innerW = std::max(0.0f, w - inset * 2.0f);
    const float innerH = std::max(0.0f, h - inset * 2.0f);
    if (innerW > 0.0f) {
      primitiveRenderer_.drawRectLocal(x + inset, y, innerW, h, fillColor, opacity);
    }
    if (innerH > 0.0f) {
      primitiveRenderer_.drawRectLocal(x, y + inset, w, innerH, fillColor, opacity);
    }
    primitiveRenderer_.drawCircle(x + inset, y + inset, radius, fillColor, 1.0f, true);
    primitiveRenderer_.drawCircle(x + w - inset, y + inset, radius, fillColor, 1.0f, true);
    primitiveRenderer_.drawCircle(x + w - inset, y + h - inset, radius, fillColor, 1.0f, true);
    primitiveRenderer_.drawCircle(x + inset, y + h - inset, radius, fillColor, 1.0f, true);

    const float left = x;
    const float right = x + w;
    const float top = y;
    const float bottom = y + h;
    const float cxL = left + radius;
    const float cxR = right - radius;
    const float cyT = top + radius;
    const float cyB = bottom - radius;

    primitiveRenderer_.drawThickLineLocal({cxL, top}, {cxR, top}, outlineThickness, outlineColor);
    primitiveRenderer_.drawThickLineLocal({right, cyT}, {right, cyB}, outlineThickness, outlineColor);
    primitiveRenderer_.drawThickLineLocal({cxR, bottom}, {cxL, bottom}, outlineThickness, outlineColor);
    primitiveRenderer_.drawThickLineLocal({left, cyB}, {left, cyT}, outlineThickness, outlineColor);

    primitiveRenderer_.drawArcLocal({cxR, cyT}, radius, -90.0f, 0.0f,
                                    outlineThickness, outlineColor);
    primitiveRenderer_.drawArcLocal({cxR, cyB}, radius, 0.0f, 90.0f,
                                    outlineThickness, outlineColor);
    primitiveRenderer_.drawArcLocal({cxL, cyB}, radius, 90.0f, 180.0f,
                                    outlineThickness, outlineColor);
    primitiveRenderer_.drawArcLocal({cxL, cyT}, radius, 180.0f, 270.0f,
                                    outlineThickness, outlineColor);
  }
  void drawRoundedPanel(float2 pos, float2 size, float radius,
                        const FloatColor& fillColor,
                        const FloatColor& outlineColor,
                        float opacity, float outlineThickness)
  { drawRoundedPanel(pos.x, pos.y, size.x, size.y, radius, fillColor, outlineColor, opacity, outlineThickness); }
  void drawSolidLine(Detail::float2 start, Detail::float2 end, const FloatColor& color, float thickness)
  { primitiveRenderer_.drawThickLineLocal(toDiligentFloat2(start), toDiligentFloat2(end), thickness, color); }
  void drawPolyline(const std::vector<Detail::float2>& points, const FloatColor& color, float thickness)
  {
    if (points.size() < 2) return;
    for (size_t i = 0; i < points.size() - 1; ++i) {
      primitiveRenderer_.drawThickLineLocal(toDiligentFloat2(points[i]), toDiligentFloat2(points[i+1]), thickness, color);
    }
  }
  void drawQuadLocal(float2 p0, float2 p1, float2 p2, float2 p3, const FloatColor& color)
  { primitiveRenderer_.drawQuadLocal(p0, p1, p2, p3, color); }
  void drawSolidRect(float2 pos, float2 size, const FloatColor& color, float opacity)
  { primitiveRenderer_.drawRectLocal(pos.x, pos.y, size.x, size.y, color, opacity); }
  void drawSolidRect(float x, float y, float w, float h, const FloatColor& color, float opacity)
  { primitiveRenderer_.drawRectLocal(x, y, w, h, color, opacity); }
  void drawPoint(float x, float y, float size, const FloatColor& color)
  { primitiveRenderer_.drawPoint(x, y, size, color); }
  void drawSprite(float x, float y, float w, float h)
  { primitiveRenderer_.drawSpriteLocal(x, y, w, h, QImage()); }
  void drawSprite(float2 pos, float2 size)
  { primitiveRenderer_.drawSpriteLocal(pos.x, pos.y, size.x, size.y, QImage()); }
  void drawSpriteLocal(float x, float y, float w, float h, const QImage& image, float opacity)
  { primitiveRenderer_.drawSpriteLocal(x, y, w, h, image, opacity); }
  void drawSolidRectTransformed(float x, float y, float w, float h, const QTransform& transform,
                                const FloatColor& color, float opacity)
  { primitiveRenderer_.drawSolidRectTransformed(x, y, w, h, transform, color, opacity); }
  void drawThickLineLocal(float2 p1, float2 p2, float thickness, const FloatColor& color)
  { primitiveRenderer_.drawThickLineLocal(p1, p2, thickness, color); }
  void drawDotLineLocal(float2 p1, float2 p2, float thickness, float spacing, const FloatColor& color)
  { primitiveRenderer_.drawDotLineLocal(p1, p2, thickness, spacing, color); }
  void drawBezierLocal(float2 p0, float2 p1, float2 p2, float thickness, const FloatColor& color)
  { primitiveRenderer_.drawBezierLocal(p0, p1, p2, thickness, color); }
  void drawBezierLocal(float2 p0, float2 p1, float2 p2, float2 p3, float thickness, const FloatColor& color)
  { primitiveRenderer_.drawBezierLocal(p0, p1, p2, p3, thickness, color); }
  void drawSolidTriangleLocal(float2 p0, float2 p1, float2 p2, const FloatColor& color)
  { primitiveRenderer_.drawSolidTriangleLocal(p0, p1, p2, color); }
  void drawGradientTriangleLocal(float2 p0, float2 p1, float2 p2,
                                const FloatColor& color0,
                                const FloatColor& color1,
                                const FloatColor& color2)
  { primitiveRenderer_.drawGradientTriangleLocal(p0, p1, p2, color0, color1, color2); }
  bool acquireMpmSurfaceBuffer(ArtifactArray<MpmSurfaceVertex>& vertices,
                               std::size_t minimumCapacity)
  { return primitiveRenderer_.acquireMpmSurfaceBuffer(vertices, minimumCapacity); }
  bool drawMpmSurface(ArtifactArray<MpmSurfaceVertex>& vertices,
                      const FloatColor& color)
  {
   if (primitiveRenderer_.drawMpmSurface(vertices, color)) return true;
   if (cmdBuf_.capacity() == 0 || cmdBuf_.size() < cmdBuf_.capacity() ||
       vertices.isEmpty() || vertices.size() % 3 != 0) {
    return false;
   }
   auto context = deviceManager_.immediateContext();
   if (!context) return false;
   // Preserve packet order while making room for the bounded MPM surface.
   // submitQueuedDraws restores the active render target after resetting the
   // owner queue, so the retry remains in the same composition pass.
   submitQueuedDraws(context.RawPtr());
   return primitiveRenderer_.drawMpmSurface(vertices, color);
  }
  void drawCircle(float x, float y, float radius, const FloatColor& color, float thickness, bool fill)
  { primitiveRenderer_.drawCircle(x, y, radius, color, thickness, fill); }
  void drawCheckerboard(float x, float y, float w, float h,
                        float tileSize, const FloatColor& c1, const FloatColor& c2)
  { primitiveRenderer_.drawCheckerboard(x, y, w, h, tileSize, c1, c2); }
  void drawGrid(float x, float y, float w, float h,
                float spacing, float thickness, const FloatColor& color)
  { primitiveRenderer_.drawGrid(x, y, w, h, spacing, thickness, color); }

  bool ensureParticleRenderer() {
    if (particleRenderer_) {
      return true;
    }
    if (!deviceManager_.device()) {
      return false;
    }
    if (!gpuContext_) {
      gpuContext_ = std::make_unique<ArtifactCore::GpuContext>(
          deviceManager_.device(), deviceManager_.immediateContext());
    }
    particleRenderer_ = std::make_unique<ArtifactCore::ParticleRenderer>(*gpuContext_);
    particleRenderer_->setFrameCostStats(nullptr);
    particleRenderer_->initialize(100000); // Support up to 100k particles
    submitter_.setParticleRenderer(particleRenderer_.get());
    particleTextureGeneration_ = g_particleTextureGeneration.fetch_add(1);
    qCInfo(particleRendererLog) << "[ParticleRenderer] Initialized (max 100k particles)";
    return true;
  }

  void drawParticles(const ArtifactCore::ParticleRenderData& data,
                     ArtifactCore::ParticleRenderData* transferableData = nullptr) {
    lastParticleDrawQueued_ = false;
    if (data.particles.empty()) {
      lastParticleDebug_ = QStringLiteral(
          "state=empty skipped=empty count=0 path=particle render=none");
      qCDebug(particleRendererLog) << "[ParticleRenderer] drawParticles skipped: empty particle buffer";
      return;
    }

    if (!particleRenderer_) {
      if (!ensureParticleRenderer()) {
        lastParticleDebug_ =
            QStringLiteral("state=device-null skipped=device-null count=%1 path=particle")
                .arg(data.particles.size());
        qWarning() << "[ParticleRenderer] drawParticles skipped: device is null"
                   << "count=" << data.particles.size();
        return;
      }
    }

    // Offline/headless export must know whether the PSO is usable before the
    // layer decides between GPU draw and its software fallback. In an
    // interactive viewport PSO compilation stays asynchronous.
    if (m_offlineWidth > 0 &&
        !particleRenderer_->ensureGraphicsPipeline(data.options)) {
      lastParticleDebug_ = QStringLiteral(
          "state=pso-unavailable skipped=pso-unavailable count=%1 path=particle")
                               .arg(data.particles.size());
      return;
    }

    if (m_viewportWidth <= 0.0f || m_viewportHeight <= 0.0f) {
      lastParticleDebug_ = QStringLiteral(
                               "state=invalid-viewport skipped=invalid-viewport count=%1 viewport=%2x%3 path=particle")
                               .arg(data.particles.size())
                               .arg(m_viewportWidth)
                               .arg(m_viewportHeight);
      qWarning() << "[ParticleRenderer] drawParticles skipped: invalid viewport"
                 << "count=" << data.particles.size()
                 << "viewport=(" << m_viewportWidth << "x" << m_viewportHeight << ")";
      return;
    }

    float panX = 0.0f;
    float panY = 0.0f;
    primitiveRenderer_.getPan(panX, panY);
    const float zoom = primitiveRenderer_.getZoom();

    qCDebug(particleRendererLog) << "[ParticleRenderer] Drawing" << data.particles.size()
             << "particles camera3D=" << particle3DCameraActive_
             << "zoom=" << zoom << "pan=(" << panX << "," << panY << ")"
             << "viewport=(" << m_viewportWidth << "x" << m_viewportHeight << ")";

    QMatrix4x4 view;
    QMatrix4x4 proj;
    QString cameraMode = QStringLiteral("2d");
    if (particle3DCameraActive_) {
      // Harden the 3D camera dependency: stale identity or non-finite
      // matrices used to make particles silently disappear or jump.
      // Fall back to the 2D canvas path and say so in the diagnostics.
      const auto matrixUsable = [](const QMatrix4x4& m) {
        const float* d = m.constData();
        for (int i = 0; i < 16; ++i) {
          if (!std::isfinite(d[i])) {
            return false;
          }
        }
        QMatrix4x4 identity;
        return m != identity;
      };
      if (matrixUsable(particleViewMatrix_) &&
          matrixUsable(particleProjMatrix_)) {
        view = particleViewMatrix_;
        proj = particleProjMatrix_;
        cameraMode = QStringLiteral("3d");
      } else {
        cameraMode = QStringLiteral("3d-invalid-fallback");
        qWarning() << "[ParticleRenderer] 3D camera matrices invalid"
                   << "— falling back to 2D canvas path";
      }
    }
    if (cameraMode != QStringLiteral("3d")) {
      // 2D fallback: mirror PrimitiveRenderer2D's canvas->NDC path exactly.
      view.setToIdentity();
      proj.setToIdentity();
      proj.translate(-1.0f, 1.0f, 0.0f);
      proj.scale(2.0f / m_viewportWidth, -2.0f / m_viewportHeight, 1.0f);
      const bool disablePanZoom =
          qEnvironmentVariableIsSet("ARTIFACT_DEBUG_PARTICLE_NO_PAN_ZOOM");
      if (!disablePanZoom) {
        proj.scale(zoom, zoom, 1.0f);
        proj.translate(panX / std::max(zoom, 0.001f),
                       panY / std::max(zoom, 0.001f),
                       0.0f);
      }
    }

    qCDebug(particleRendererLog) << "[ParticleRenderer] matrices"
            << "viewRow0=" << view.row(0)
            << "viewRow1=" << view.row(1)
            << "viewRow2=" << view.row(2)
            << "viewRow3=" << view.row(3)
            << "projRow0=" << proj.row(0)
            << "projRow1=" << proj.row(1)
            << "projRow2=" << proj.row(2)
            << "projRow3=" << proj.row(3)
            << "panZoomDisabled="
            << (qEnvironmentVariableIsSet("ARTIFACT_DEBUG_PARTICLE_NO_PAN_ZOOM") ? 1 : 0);

    auto* pRTV = primitiveRenderer_.currentRTV();
    if (!pRTV) {
      lastParticleDebug_ = QStringLiteral(
                               "state=no-rtv skipped=no-rtv count=%1 cameraMode=%2 viewport=%3x%4 path=particle")
                               .arg(data.particles.size())
                               .arg(cameraMode)
                               .arg(m_viewportWidth)
                               .arg(m_viewportHeight);
      qWarning() << "[ParticleRenderer] No active RTV — skipping particle draw"
                 << "count=" << data.particles.size()
                 << "camera3D=" << particle3DCameraActive_
                 << "viewport=(" << m_viewportWidth << "x" << m_viewportHeight << ")";
      return;
    }

    // Rvalue draws are used by callers that fall back to software rendering
    // when packet recording is rejected. Do not move their payload unless the
    // command buffer can accept it without growing on this frame path.
    if (transferableData && cmdBuf_.size() >= cmdBuf_.capacity()) {
      lastParticleDebug_ = QStringLiteral(
          "state=packet-capacity skipped=packet-capacity path=particle");
      return;
    }

    lastParticleDrawCount_ = data.particles.size();
    lastParticleTargetFormat_ = pRTV->GetDesc().Format;
    // Fixed-size snapshot only; format it when a diagnostic report is requested.
    lastParticleSample_ = data.particles.front();
    lastParticleCameraMode_ = cameraMode;
    lastParticleZoom_ = zoom;
    lastParticlePanX_ = panX;
    lastParticlePanY_ = panY;
    lastParticleViewportWidth_ = m_viewportWidth;
    lastParticleViewportHeight_ = m_viewportHeight;
    lastParticleDrawQueued_ = true;
    cmdBuf_.setTargetRTV(pRTV);
    ParticlePkt pkt;
    if (transferableData) {
      pkt.data = std::move(*transferableData);
      transferableData->particles = cmdBuf_.takeRecycledParticleBuffer();
    } else {
      pkt.data = data;
    }
    // Resolve the renderer-owned atlas on the GUI thread and let the packet
    // hold the view: deferred submission may run on a worker thread and must
    // not touch the registry map. An unknown/stale id degrades to procedural.
    if (pkt.data.textureId != 0) {
      pkt.retainedParticleTexture =
          particleRenderer_ ? particleRenderer_->textureView(pkt.data.textureId)
                            : nullptr;
      if (!pkt.retainedParticleTexture) {
        qCDebug(particleRendererLog)
            << "[ParticleRenderer] stale particle texture id" << pkt.data.textureId
            << "— rendering procedurally";
      }
    }
    // 2D particle targets do not participate in scene depth. For 3D particles,
    // capture the active DSV with the packet so deferred submission uses the
    // matching attachment; only enable depth when that attachment exists.
    if (cameraMode == QStringLiteral("3d") &&
        (pkt.data.options.depthTest || pkt.data.options.depthWrite)) {
      pkt.depthDSV = activeDepthView();
    }
    if (!pkt.depthDSV) {
      pkt.data.options.depthTest = false;
      pkt.data.options.depthWrite = false;
    }
    pkt.viewMatrix = view;
    pkt.projMatrix = proj;
    cmdBuf_.append(std::move(pkt));
  }
 };

 // ---------------------------------------------------------------------------
 // Impl constructors / destructor
 // ---------------------------------------------------------------------------

 ArtifactIRenderer::Impl::Impl(RefCntAutoPtr<IRenderDevice> device,
                                RefCntAutoPtr<IDeviceContext> context,
                                QWidget* widget)
  : deviceManager_(device, context), widget_(widget)
 {
  m_asyncReadbackPool.setMaxThreadCount(1);
  m_asyncReadbackPool.setExpiryTimeout(-1);
 }

 ArtifactIRenderer::Impl::Impl()
  : deviceManager_()
 {
  m_asyncReadbackPool.setMaxThreadCount(1);
  m_asyncReadbackPool.setExpiryTimeout(-1);
 }

 ArtifactIRenderer::Impl::~Impl() {}
 // ---------------------------------------------------------------------------
 // initialize
 // ---------------------------------------------------------------------------

  void ArtifactIRenderer::Impl::initialize(QWidget* widget)
  {
   if (auto context = deviceManager_.immediateContext()) {
     completeDeferredPacketRecording(context.RawPtr());
   }
   deferredPacketRecordWorker_.shutdown();
   ScopedStartupTimer totalTimer("ArtifactIRenderer::initialize",
                                  StartupPhase::TotalStartup);
   widget_ = widget;
   meshRenderers_.clear();
   meshRendererGeometry_.clear();
   materialRangeCache_.clear();
   resetSmokeVolumePass();
   viewportExposureExecutor_.reset();
   viewportExposureParams_.Release();
   viewportExposureReady_ = false;
   clonerGridExecutor_.reset();
   clonerGridParams_.Release();
   clonerGridOutput_.Release();
   clonerGridOutputCursor_ = 0;
   ++clonerGridBatchGeneration_;
   clonerGridReady_ = false;
   viewportDisplayPostProcess_.reset();
   viewportDisplayLutNeedsUpload_ = viewportDisplayLutEnabled_;
   gpuContext_.reset();

   {
    ScopedStartupTimer t("DeviceManager::initialize", StartupPhase::DeviceCreation);
    deviceManager_.initialize(widget);
   }

   if (!deviceManager_.isInitialized()) {
    qWarning() << "[ArtifactIRenderer] initialize() failed: deviceManager not initialized"
               << "widget=" << widget << "size=" << (widget ? widget->size() : QSize());
    return;
   }

  initializeRendererResources();
 }


 void ArtifactIRenderer::Impl::initializeRendererResources()
 {
  offlineColorFormat_ = RenderConfig::MainRTVFormat;
  shaderManager_.initialize(deviceManager_.device(), RenderConfig::MainRTVFormat);
  shaderManager_.setClonerGpuPlacementEnabled(
      clonerGpuPlacementStartupEnabled());
  shaderManager_.createShaders();
  shaderManager_.createPSOs();

  {
   ScopedStartupTimer t("RayTracingManager::initialize", StartupPhase::RayTracingInit);
   rayTracingManager_ = ArtifactCore::createRayTracingManager();
   if (rayTracingManager_->initialize(deviceManager_.device()) &&
       rayTracingManager_->isSupported()) {
    const bool builtTLAS = rayTracingManager_->buildTLAS(deviceManager_.immediateContext());
    const bool prepared = rayTracingManager_->ensurePipelineAndSBT(deviceManager_.immediateContext());
    const bool traced = rayTracingManager_->traceUnitQuad(deviceManager_.immediateContext(), 1, 1);
    qDebug() << "[ArtifactIRenderer] RayTracing init"
             << "supported=" << rayTracingManager_->isSupported()
             << "tlas=" << builtTLAS
             << "pipeline=" << prepared
             << "traceWarmup=" << traced;
    qDebug() << "[ArtifactIRenderer] RayTracing capacities"
             << "registeredBLAS=" << rayTracingManager_->capabilities().registeredBLASCount
             << "activeInstances=" << rayTracingManager_->capabilities().activeInstanceCount
             << "lastBuildSucceeded=" << rayTracingManager_->capabilities().lastBuildSucceeded;
   } else if (rayTracingManager_) {
    qDebug() << "[ArtifactIRenderer] RayTracing init skipped"
             << "supported=" << rayTracingManager_->isSupported();
   }
  }

  {
   ScopedStartupTimer t("PrimitiveRenderer2D::init", StartupPhase::Custom);
   primitiveRenderer_.createBuffers(deviceManager_.device(), RenderConfig::MainRTVFormat);
   primitiveRenderer_.setPSOs(shaderManager_);
   primitiveRenderer_.setContext(deviceManager_.immediateContext(),
                                 deviceManager_.swapChain());
   submitter_.createBuffers(deviceManager_.device(), RenderConfig::MainRTVFormat);
   submitter_.setPSOs(shaderManager_);
   initializeDeferredPacketRecordWorker();
   submitter_.setFrameCostStats(nullptr);
   submitter_.setDeferredContext(deviceManager_.deferredContext());
   submitter_.setPrimitiveRenderer3D(&primitiveRenderer3D_);
   primitiveRenderer_.setCommandBuffer(&cmdBuf_);
   primitiveRenderer_.setBeforeTextureOverwriteCallback(
       &Impl::submitQueuedDrawsBeforeTextureOverwrite, this);
  }

  gpuContext_ = std::make_unique<ArtifactCore::GpuContext>(deviceManager_.device(),
                                                           deviceManager_.immediateContext());
  initializeViewportExposure();
  meshViewMatrix_.setToIdentity();
  meshProjMatrix_.setToIdentity();
  previousMeshViewMatrix_.setToIdentity();
  previousMeshProjMatrix_.setToIdentity();

  {
    ScopedStartupTimer t("PrimitiveRenderer3D::init", StartupPhase::Custom);
    primitiveRenderer3D_.createBuffers(deviceManager_.device());
    primitiveRenderer3D_.setPSOs(shaderManager_);
    primitiveRenderer3D_.setCommandBuffer(&cmdBuf_);
    primitiveRenderer3D_.setContext(deviceManager_.immediateContext(),
                                    deviceManager_.swapChain());
  }

  m_initialized = true;

  if (clonerGpuPlacementStartupEnabled() &&
      !initializeClonerGridPlacement()) {
    qWarning() << "[ArtifactIRenderer] GPU Cloner placement initialization failed;"
                   "the Composition View will keep using CPU clone drawing.";
  }

  // Log startup profile summary
  const auto startupReport = StartupProfiler::instance().generateReport();
  qInfo().noquote() << QString::fromUtf8(
      startupReport.data(), static_cast<int>(startupReport.length()));

 }
 void ArtifactIRenderer::Impl::initializeOnRenderThread(
     HWND renderHwnd, int physicalWidth, int physicalHeight,
     bool independentDevice, int adapterId)
 {
  if (auto context = deviceManager_.immediateContext()) {
   completeDeferredPacketRecording(context.RawPtr());
  }
  deferredPacketRecordWorker_.shutdown();
  ScopedStartupTimer totalTimer("ArtifactIRenderer::initializeOnRenderThread",
                                StartupPhase::TotalStartup);
  widget_ = nullptr;
  m_offlineWidth = physicalWidth;
  m_offlineHeight = physicalHeight;
  meshRenderers_.clear();
  meshRendererGeometry_.clear();
  materialRangeCache_.clear();
  resetSmokeVolumePass();
  viewportExposureExecutor_.reset();
  viewportExposureParams_.Release();
  viewportExposureReady_ = false;
  clonerGridExecutor_.reset();
  clonerGridParams_.Release();
  clonerGridOutput_.Release();
  clonerGridOutputCursor_ = 0;
  ++clonerGridBatchGeneration_;
  clonerGridReady_ = false;
  viewportDisplayPostProcess_.reset();
  viewportDisplayLutNeedsUpload_ = viewportDisplayLutEnabled_;
  gpuContext_.reset();
  {
   ScopedStartupTimer t("DeviceManager::initializeOnRenderThread",
                        StartupPhase::DeviceCreation);
   if (independentDevice) {
    deviceManager_.initializeIndependentOnRenderThread(
        renderHwnd, physicalWidth, physicalHeight,
        QStringLiteral("ArtifactIRenderer"), adapterId);
   } else {
    deviceManager_.initializeOnRenderThread(
        renderHwnd, physicalWidth, physicalHeight,
        QStringLiteral("ArtifactIRenderer"));
   }
  }
  if (!deviceManager_.isInitialized()) {
   qWarning() << "[ArtifactIRenderer] render-thread initialization failed"
              << "renderHwnd=" << renderHwnd
              << "size=" << QSize(physicalWidth, physicalHeight);
   return;
  }
  initializeRendererResources();
 }

 void ArtifactIRenderer::Impl::initializeHeadless(
     int width, int height, bool enableGpuClonerPlacement,
     ArtifactIRenderer::HeadlessOutputPrecision outputPrecision)
 {
  initializeHeadlessWithAdapter(width, height, -1,
                                enableGpuClonerPlacement, outputPrecision);
 }

 void ArtifactIRenderer::Impl::initializeHeadlessWithAdapter(int width, int height,
                                                              int adapterId,
                                                              bool enableGpuClonerPlacement,
                                                              ArtifactIRenderer::HeadlessOutputPrecision outputPrecision)
 {
  deferredPacketRecordWorker_.shutdown();
  m_offlineWidth  = width;
  m_offlineHeight = height;
  offlineColorFormat_ = outputPrecision ==
          ArtifactIRenderer::HeadlessOutputPrecision::LinearFloat32
      ? TEX_FORMAT_RGBA32_FLOAT
      : RenderConfig::MainRTVFormat;
  meshRenderers_.clear();
  meshRendererGeometry_.clear();
  materialRangeCache_.clear();
  resetSmokeVolumePass();
  viewportExposureExecutor_.reset();
  viewportExposureParams_.Release();
  viewportExposureReady_ = false;
  clonerGridExecutor_.reset();
  clonerGridParams_.Release();
  clonerGridOutput_.Release();
  clonerGridOutputCursor_ = 0;
  ++clonerGridBatchGeneration_;
  clonerGridReady_ = false;
  viewportDisplayPostProcess_.reset();
  viewportDisplayLutNeedsUpload_ = viewportDisplayLutEnabled_;
  gpuContext_.reset();

  if (adapterId >= 0) {
   deviceManager_.initializeHeadlessWithAdapter(adapterId);
  } else {
   deviceManager_.initializeHeadless();
  }
  if (!deviceManager_.isInitialized()) return;

  shaderManager_.initialize(deviceManager_.device(), offlineColorFormat_);
  shaderManager_.setClonerGpuPlacementEnabled(enableGpuClonerPlacement);
  shaderManager_.createShaders();
  shaderManager_.createPSOs();

  rayTracingManager_ = ArtifactCore::createRayTracingManager();
  if (rayTracingManager_->initialize(deviceManager_.device()) &&
      rayTracingManager_->isSupported()) {
   const bool builtTLAS = rayTracingManager_->buildTLAS(deviceManager_.immediateContext());
   const bool prepared = rayTracingManager_->ensurePipelineAndSBT(deviceManager_.immediateContext());
   const bool traced = rayTracingManager_->traceUnitQuad(deviceManager_.immediateContext(), 1, 1);
   qDebug() << "[ArtifactIRenderer] RayTracing init(headless)"
            << "supported=" << rayTracingManager_->isSupported()
            << "tlas=" << builtTLAS
            << "pipeline=" << prepared
            << "traceWarmup=" << traced;
  } else if (rayTracingManager_) {
   qDebug() << "[ArtifactIRenderer] RayTracing init(headless) skipped"
            << "supported=" << rayTracingManager_->isSupported();
  }

  primitiveRenderer_.createBuffers(deviceManager_.device(), offlineColorFormat_);
  primitiveRenderer_.setPSOs(shaderManager_);
  submitter_.createBuffers(deviceManager_.device(), offlineColorFormat_);
  submitter_.setPSOs(shaderManager_);
  initializeDeferredPacketRecordWorker();
  submitter_.setFrameCostStats(nullptr);
  submitter_.setDeferredContext(deviceManager_.deferredContext());
  submitter_.setPrimitiveRenderer3D(&primitiveRenderer3D_);
  primitiveRenderer_.setCommandBuffer(&cmdBuf_);
  primitiveRenderer_.setBeforeTextureOverwriteCallback(
      &Impl::submitQueuedDrawsBeforeTextureOverwrite, this);

  gpuContext_ = std::make_unique<ArtifactCore::GpuContext>(deviceManager_.device(),
                                                           deviceManager_.immediateContext());
  meshViewMatrix_.setToIdentity();
  meshProjMatrix_.setToIdentity();
  previousMeshViewMatrix_.setToIdentity();
  previousMeshProjMatrix_.setToIdentity();

  primitiveRenderer3D_.createBuffers(deviceManager_.device(), offlineColorFormat_);
  primitiveRenderer3D_.setPSOs(shaderManager_);
  primitiveRenderer3D_.setCommandBuffer(&cmdBuf_);

  TextureDesc TexDesc;
  TexDesc.Name      = "OfflineRenderTarget";
  TexDesc.Type      = RESOURCE_DIM_TEX_2D;
  TexDesc.Width     = static_cast<Uint32>(width);
  TexDesc.Height    = static_cast<Uint32>(height);
  TexDesc.MipLevels = 1;
  TexDesc.Format    = offlineColorFormat_;
  TexDesc.BindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
  deviceManager_.device()->CreateTexture(TexDesc, nullptr, &m_layerRT);
  if (offlineColorFormat_ == TEX_FORMAT_RGBA32_FLOAT && !m_layerRT) {
   qWarning() << "[ArtifactIRenderer] failed to create the float32 headless target";
   return;
  }

  TextureDesc depthDesc;
  depthDesc.Name      = "OfflineDepthTarget";
  depthDesc.Type      = RESOURCE_DIM_TEX_2D;
  depthDesc.Width     = static_cast<Uint32>(width);
  depthDesc.Height    = static_cast<Uint32>(height);
  depthDesc.MipLevels = 1;
  depthDesc.Format    = TEX_FORMAT_D32_FLOAT;
  depthDesc.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
  deviceManager_.device()->CreateTexture(depthDesc, nullptr, &m_layerDepthTex);
  if (m_layerDepthTex) {
   TextureViewDesc dsvDesc{"OfflineDepthTarget DSV", TEXTURE_VIEW_DEPTH_STENCIL,
                           RESOURCE_DIM_TEX_2D, TEX_FORMAT_D32_FLOAT};
   TextureViewDesc srvDesc{"OfflineDepthTarget SRV", TEXTURE_VIEW_SHADER_RESOURCE,
                           RESOURCE_DIM_TEX_2D, TEX_FORMAT_R32_FLOAT};
   m_layerDepthTex->CreateView(dsvDesc, &m_layerDepthDSV);
   m_layerDepthTex->CreateView(srvDesc, &m_layerDepthSRV);
   if (!m_layerDepthDSV || !m_layerDepthSRV) {
    qWarning() << "[ArtifactIRenderer] failed to create explicit offline depth views";
    m_layerDepthDSV.Release();
    m_layerDepthSRV.Release();
    m_layerDepthTex.Release();
   }
  }

  auto* rtv = m_layerRT ? m_layerRT->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET) : nullptr;
  primitiveRenderer_.setOverrideRTV(rtv);
  primitiveRenderer3D_.setOverrideRTV(rtv);
  primitiveRenderer3D_.setOverrideDSV(m_layerDepthDSV);
  primitiveRenderer_.setContext(deviceManager_.immediateContext(), nullptr);
  primitiveRenderer3D_.setContext(deviceManager_.immediateContext());
  setViewportRect(float(width), float(height));
  setCanvasSize(float(width), float(height));
  primitiveRenderer_.resetView();
  m_initialized = true;
  if (enableGpuClonerPlacement && !initializeClonerGridPlacement()) {
   qWarning() << "[ArtifactIRenderer] headless GPU Cloner placement initialization failed";
  }
 }

QImage ArtifactIRenderer::Impl::readbackToImage() const
{
  return readbackTextureViewToImage(
      activeColorView(), ArtifactCore::SurfaceChannelOrder::RGBA);
}

QImage ArtifactIRenderer::Impl::readbackToImage(
    ArtifactCore::SurfaceChannelOrder channelOrder) const
{
  return readbackTextureViewToImage(activeColorView(), channelOrder);
}

ArtifactCore::ImageF32x4_RGBA ArtifactIRenderer::Impl::readbackToImageF32() const
{
  // Readback is serialized per renderer, while render workers may use
  // different threads. Keep one reusable staging vector per calling thread so
  // steady-state frames retain capacity without sharing mutable CPU storage.
  thread_local std::vector<float> rgba;
  int width = 0;
  int height = 0;
  if (!readbackTextureViewToFloatBuffer(activeColorView(), rgba, width, height) ||
      width <= 0 || height <= 0 ||
      rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) {
    return {};
  }

  ArtifactCore::SurfaceColorDescriptor colorDescriptor =
      ArtifactCore::SurfaceColorDescriptor::unknownRgba32Float();
  if (const auto* colorView = activeColorView()) {
    switch (colorView->GetDesc().Format) {
    case TEX_FORMAT_RGBA8_UNORM_SRGB:
      colorDescriptor =
          ArtifactCore::SurfaceColorDescriptor::encodedSrgbRgba8Premultiplied();
      break;
    case TEX_FORMAT_RGBA16_FLOAT:
    case TEX_FORMAT_RGBA32_FLOAT:
      colorDescriptor =
          ArtifactCore::SurfaceColorDescriptor::canonicalLinearPremultiplied();
      break;
    default:
      break;
    }
  }

  ArtifactCore::ImageF32x4_RGBA result;
  // readbackTextureViewToFloatBuffer copies the active RGBA texture's raw
  // channel order into this buffer. Convert that external RGBA payload into
  // ImageF32x4_RGBA's canonical BGRA backing at the image boundary, while
  // preserving the active render target's transfer and alpha semantics.
  result.setFromRGBA32F(rgba.data(), width, height, colorDescriptor);
  return result;
}

 QImage ArtifactIRenderer::Impl::readbackTextureViewToImage(
     ITextureView* textureView,
     ArtifactCore::SurfaceChannelOrder channelOrder) const
 {
  std::lock_guard<std::mutex> guard(m_readbackMutex);

  auto ctx    = deviceManager_.immediateContext();
  auto device = deviceManager_.device();
  if (!ctx || !device ||
      (channelOrder != ArtifactCore::SurfaceChannelOrder::RGBA &&
       channelOrder != ArtifactCore::SurfaceChannelOrder::BGRA)) return {};

  ITexture* srcTex  = nullptr;
  Uint32 srcWidth   = 0;
  Uint32 srcHeight  = 0;
  if (!resolveReadbackSourceTexture(textureView, m_layerRT,
                                    m_offlineWidth, m_offlineHeight,
                                    deviceManager_.swapChain(),
                                    srcTex, srcWidth, srcHeight)) {
    return {};
  }

  const TEXTURE_FORMAT srcFormat = srcTex->GetDesc().Format;
  const bool useFloat16Readback = (srcFormat == TEX_FORMAT_RGBA16_FLOAT);
  const bool useFloat32Readback = (srcFormat == TEX_FORMAT_RGBA32_FLOAT);
  const bool useFloatReadback = useFloat16Readback || useFloat32Readback;
  const TEXTURE_FORMAT stagingFormat =
      useFloatReadback ? srcFormat : TEX_FORMAT_RGBA8_UNORM;

  // Each ring slot owns its format and dimensions. Layer and accumulator
  // diagnostics alternate between RGBA8 and RGBA32F, so a single global format
  // descriptor would recreate both slots on every readback.
  ReadbackSlot& slot = m_readbackRing[m_readbackRingIndex];
  m_readbackRingIndex = (m_readbackRingIndex + 1) % kReadbackRingSize;
  if (slot.fence && slot.signaledValue > slot.completedValue) {
    waitForFenceCompletion(slot.fence, slot.signaledValue);
    slot.completedValue = slot.signaledValue;
  }
  const bool slotNeedsRealloc =
      !slot.staging || !slot.fence || slot.width != srcWidth ||
      slot.height != srcHeight || slot.format != stagingFormat;
  if (slotNeedsRealloc) {
    // Diligent requires output RefCntAutoPtr values to be empty before Create*.
    slot.staging = nullptr;
    slot.fence = nullptr;
    slot.signaledValue = 0;
    slot.completedValue = 0;

    TextureDesc stagDesc = srcTex->GetDesc();
    stagDesc.Name = "ReadbackStagingTexture";
    stagDesc.Width = srcWidth;
    stagDesc.Height = srcHeight;
    stagDesc.MipLevels = 1;
    stagDesc.Format = stagingFormat;
    stagDesc.Usage = USAGE_STAGING;
    stagDesc.CPUAccessFlags = CPU_ACCESS_READ;
    stagDesc.BindFlags = BIND_NONE;
    stagDesc.SampleCount = 1;
    stagDesc.ClearValue.Format = TEX_FORMAT_UNKNOWN;
    device->CreateTexture(stagDesc, nullptr, &slot.staging);
    if (!slot.staging) return {};

    FenceDesc fDesc;
    fDesc.Name = "ReadbackFence";
    fDesc.Type = FENCE_TYPE_GENERAL;
    device->CreateFence(fDesc, &slot.fence);
    if (!slot.fence) {
      slot.staging = nullptr;
      return {};
    }
    slot.width = srcWidth;
    slot.height = srcHeight;
    slot.format = stagingFormat;
  }

  // Flush queued draws before reading back so both the 2D command buffer and
  // the 3D gizmo batch are materialized in the source texture.
  submitQueuedDraws(ctx);

  // Transition both textures to the required states and issue the copy.
  // Unbind the render target first so Vulkan doesn't complain about copying
  // from a texture that is still attached as an RTV.
  ctx->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);

  CopyTextureAttribs copyAttribs;
  copyAttribs.pSrcTexture              = srcTex;
  copyAttribs.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  copyAttribs.pDstTexture              = slot.staging;
  copyAttribs.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  ctx->CopyTexture(copyAttribs);

  // Per-slot fence: CPU waits until this slot's GPU copy completes before mapping.
  const Uint64 waitValue = ++slot.signaledValue;
  ctx->EnqueueSignal(slot.fence, waitValue);
  ctx->Flush();
  waitForFenceCompletion(slot.fence, waitValue);
  slot.completedValue = waitValue;

  // Map the staging texture. The fence wait above guarantees the GPU copy has
  // finished, so DO_NOT_WAIT is safe and avoids Vulkan backend warnings.
  MappedTextureSubresource mapped = {};
  ctx->MapTextureSubresource(slot.staging, 0, 0, MAP_READ, MAP_FLAG_DO_NOT_WAIT, nullptr, mapped);
  if (!mapped.pData) return {};

  QImage result(static_cast<int>(srcWidth), static_cast<int>(srcHeight),
                QImage::Format_RGBA8888);
  const size_t copyRowBytes = static_cast<size_t>(srcWidth) * 4u;
  const size_t sourceRowBytes =
      useFloat16Readback
          ? static_cast<size_t>(srcWidth) * 8u
          : (useFloat32Readback ? static_cast<size_t>(srcWidth) * 16u
                                : copyRowBytes);
  if (mapped.Stride < sourceRowBytes) {
   ctx->UnmapTextureSubresource(slot.staging, 0, 0);
   return {};
  }
  const Uint32 redIndex =
      channelOrder == ArtifactCore::SurfaceChannelOrder::BGRA ? 2u : 0u;
  const Uint32 blueIndex =
      channelOrder == ArtifactCore::SurfaceChannelOrder::BGRA ? 0u : 2u;
  if (!useFloatReadback) {
   const auto* sourceBits = static_cast<const uint8_t*>(mapped.pData);
   auto* resultBits = result.bits();
   const int resultStride = result.bytesPerLine();
   ArtifactCore::Parallel::ForPixels(0, result.height(), result.width(), result.height(), [&](int row) {
    const auto* src = sourceBits + static_cast<size_t>(row) * mapped.Stride;
    auto* dst = resultBits + row * resultStride;
    if (channelOrder == ArtifactCore::SurfaceChannelOrder::RGBA) {
     std::memcpy(dst, src, copyRowBytes);
    } else {
     for (Uint32 x = 0; x < srcWidth; ++x) {
      dst[x * 4 + 0] = src[x * 4 + 2];
      dst[x * 4 + 1] = src[x * 4 + 1];
      dst[x * 4 + 2] = src[x * 4 + 0];
      dst[x * 4 + 3] = src[x * 4 + 3];
     }
    }
   });
  } else if (useFloat16Readback) {
   const auto* sourceBits = static_cast<const uint8_t*>(mapped.pData);
   auto* resultBits = result.bits();
   const int resultStride = result.bytesPerLine();
   std::atomic<std::size_t> nonFiniteCount = 0;
   const auto sanitize = [&nonFiniteCount](const float value) {
    if (!std::isfinite(value)) {
     nonFiniteCount.fetch_add(1, std::memory_order_relaxed);
     return 0.0f;
    }
    return std::clamp(value, 0.0f, 1.0f);
   };
   ArtifactCore::Parallel::ForPixels(0, result.height(), result.width(), result.height(), [&](int row) {
    auto* dst = resultBits + row * resultStride;
    const auto* srcHalf = reinterpret_cast<const uint16_t*>(
        sourceBits + static_cast<size_t>(row) * mapped.Stride);
    for (Uint32 x = 0; x < srcWidth; ++x) {
     // Half-float -> 8-bit sRGB for the HDR swap chain path.
     const float r = sanitize(Float16::HalfBitsToFloat(srcHalf[x * 4 + redIndex]));
     const float g = sanitize(Float16::HalfBitsToFloat(srcHalf[x * 4 + 1]));
     const float b = sanitize(Float16::HalfBitsToFloat(srcHalf[x * 4 + blueIndex]));
     const float a = sanitize(Float16::HalfBitsToFloat(srcHalf[x * 4 + 3]));
     dst[x * 4 + 0] = linearToSrgb8(r);
     dst[x * 4 + 1] = linearToSrgb8(g);
     dst[x * 4 + 2] = linearToSrgb8(b);
     dst[x * 4 + 3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
    }
   });
   if (nonFiniteCount.load(std::memory_order_relaxed) > 0) {
    qWarning() << "[ArtifactIRenderer] RGBA16F readback contained"
               << nonFiniteCount.load(std::memory_order_relaxed)
               << "non-finite channel values";
   }
  } else {
   const auto* sourceBits = static_cast<const uint8_t*>(mapped.pData);
   auto* resultBits = result.bits();
   const int resultStride = result.bytesPerLine();
   std::atomic<std::size_t> nonFiniteCount = 0;
   const auto sanitize = [&nonFiniteCount](const float value) {
    if (!std::isfinite(value)) {
     nonFiniteCount.fetch_add(1, std::memory_order_relaxed);
     return 0.0f;
    }
    return std::clamp(value, 0.0f, 1.0f);
   };
   ArtifactCore::Parallel::ForPixels(0, result.height(), result.width(), result.height(), [&](int row) {
    auto* dst = resultBits + row * resultStride;
    const auto* srcFloat = reinterpret_cast<const float*>(
        sourceBits + static_cast<size_t>(row) * mapped.Stride);
    for (Uint32 x = 0; x < srcWidth; ++x) {
     const float r = sanitize(srcFloat[x * 4 + redIndex]);
     const float g = sanitize(srcFloat[x * 4 + 1]);
     const float b = sanitize(srcFloat[x * 4 + blueIndex]);
     const float a = sanitize(srcFloat[x * 4 + 3]);
     dst[x * 4 + 0] = linearToSrgb8(r);
     dst[x * 4 + 1] = linearToSrgb8(g);
     dst[x * 4 + 2] = linearToSrgb8(b);
     dst[x * 4 + 3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
    }
   });
   if (nonFiniteCount.load(std::memory_order_relaxed) > 0) {
    qWarning() << "[ArtifactIRenderer] RGBA32F readback contained"
               << nonFiniteCount.load(std::memory_order_relaxed)
               << "non-finite channel values";
   }
  }
  ctx->UnmapTextureSubresource(slot.staging, 0, 0);
  return result;
 }

QImage ArtifactIRenderer::Impl::readbackDepthToImage() const
{
  std::vector<float> depthValues;
  int srcWidth = 0;
  int srcHeight = 0;
  if (!readbackDepthToFloatBuffer(depthValues, srcWidth, srcHeight) ||
      srcWidth <= 0 || srcHeight <= 0) {
   return {};
  }

  QImage result(srcWidth, srcHeight, QImage::Format_Grayscale8);
  auto* resultBits = result.bits();
  const int resultStride = result.bytesPerLine();
  ArtifactCore::Parallel::ForPixels(0, srcHeight, srcWidth, srcHeight, [&](int y) {
   auto* dst = resultBits + y * resultStride;
   const auto* src = depthValues.data() +
                     static_cast<size_t>(y) * static_cast<size_t>(srcWidth);
   for (int x = 0; x < srcWidth; ++x) {
    const float depth = std::clamp(src[x], 0.0f, 1.0f);
    dst[x] = static_cast<uint8_t>((1.0f - depth) * 255.0f + 0.5f);
   }
  });
  return result;
}

bool ArtifactIRenderer::Impl::readbackTextureViewToFloatBuffer(
    ITextureView* textureView, std::vector<float>& outRgba,
    int& outWidth, int& outHeight) const
{
  outRgba.clear();
  outWidth = 0;
  outHeight = 0;
  std::lock_guard<std::mutex> guard(m_readbackMutex);

  auto ctx = deviceManager_.immediateContext();
  auto device = deviceManager_.device();
  if (!ctx || !device) return false;

  ITexture* srcTex = nullptr;
  Uint32 srcWidth = 0;
  Uint32 srcHeight = 0;
  if (!resolveReadbackSourceTexture(textureView, m_layerRT,
                                    m_offlineWidth, m_offlineHeight,
                                    deviceManager_.swapChain(),
                                    srcTex, srcWidth, srcHeight)) {
    return false;
  }
  if (srcWidth > static_cast<Uint32>(std::numeric_limits<int>::max()) ||
      srcHeight > static_cast<Uint32>(std::numeric_limits<int>::max())) {
    return false;
  }

  const TEXTURE_FORMAT srcFormat = srcTex->GetDesc().Format;
  const bool isRgba8 = srcFormat == TEX_FORMAT_RGBA8_UNORM ||
                       srcFormat == TEX_FORMAT_RGBA8_UNORM_SRGB;
  const bool isRgba16f = srcFormat == TEX_FORMAT_RGBA16_FLOAT;
  const bool isRgba32f = srcFormat == TEX_FORMAT_RGBA32_FLOAT;
  if (!isRgba8 && !isRgba16f && !isRgba32f) {
    return false;
  }

  ReadbackSlot& slot = m_readbackRing[m_readbackRingIndex];
  m_readbackRingIndex = (m_readbackRingIndex + 1) % kReadbackRingSize;
  if (slot.fence && slot.signaledValue > slot.completedValue) {
    waitForFenceCompletion(slot.fence, slot.signaledValue);
    slot.completedValue = slot.signaledValue;
  }
  const bool slotNeedsRealloc =
      !slot.staging || !slot.fence || slot.width != srcWidth ||
      slot.height != srcHeight || slot.format != srcFormat;
  if (slotNeedsRealloc) {
    slot.staging = nullptr;
    slot.fence = nullptr;
    slot.signaledValue = 0;
    slot.completedValue = 0;

    TextureDesc desc = srcTex->GetDesc();
    desc.Name = "MultiChannelFloatReadback";
    desc.Width = srcWidth;
    desc.Height = srcHeight;
    desc.MipLevels = 1;
    desc.Usage = USAGE_STAGING;
    desc.CPUAccessFlags = CPU_ACCESS_READ;
    desc.BindFlags = BIND_NONE;
    desc.SampleCount = 1;
    desc.ClearValue.Format = TEX_FORMAT_UNKNOWN;
    device->CreateTexture(desc, nullptr, &slot.staging);
    if (!slot.staging) return false;

    FenceDesc fenceDesc;
    fenceDesc.Name = "MultiChannelFloatReadbackFence";
    fenceDesc.Type = FENCE_TYPE_GENERAL;
    device->CreateFence(fenceDesc, &slot.fence);
    if (!slot.fence) {
      slot.staging = nullptr;
      return false;
    }
    slot.width = srcWidth;
    slot.height = srcHeight;
    slot.format = srcFormat;
  }

  submitQueuedDraws(ctx);
  ctx->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
  CopyTextureAttribs copyAttribs;
  copyAttribs.pSrcTexture = srcTex;
  copyAttribs.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  copyAttribs.pDstTexture = slot.staging;
  copyAttribs.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  ctx->CopyTexture(copyAttribs);

  const Uint64 waitValue = ++slot.signaledValue;
  ctx->EnqueueSignal(slot.fence, waitValue);
  ctx->Flush();
  waitForFenceCompletion(slot.fence, waitValue);
  slot.completedValue = waitValue;

  MappedTextureSubresource mapped = {};
  ctx->MapTextureSubresource(slot.staging, 0, 0, MAP_READ,
                             MAP_FLAG_DO_NOT_WAIT, nullptr, mapped);
  if (!mapped.pData) return false;

  const size_t bytesPerPixel = isRgba8 ? 4u : isRgba16f ? 8u : 16u;
  const size_t rowBytes = static_cast<size_t>(srcWidth) * bytesPerPixel;
  if (mapped.Stride < rowBytes) {
    ctx->UnmapTextureSubresource(slot.staging, 0, 0);
    return false;
  }

  outRgba.resize(static_cast<size_t>(srcWidth) * srcHeight * 4u);
   ArtifactCore::Parallel::ForPixels(0, static_cast<int>(srcHeight),
                                     static_cast<int>(srcWidth),
                                     static_cast<int>(srcHeight), [&](int y) {
    const auto* row = static_cast<const uint8_t*>(mapped.pData) +
                      static_cast<size_t>(y) * mapped.Stride;
    float* dst = outRgba.data() + static_cast<size_t>(y) * srcWidth * 4u;
    const size_t rowComponents = static_cast<size_t>(srcWidth) * 4u;
    if (isRgba8) {
      for (size_t x = 0; x < rowComponents; ++x) {
        dst[x] = static_cast<float>(row[x]) / 255.0f;
      }
    } else if (isRgba16f) {
      const auto* src = reinterpret_cast<const uint16_t*>(row);
      for (size_t x = 0; x < rowComponents; ++x) {
        const float value = Float16::HalfBitsToFloat(src[x]);
        dst[x] = std::isfinite(value) ? value : 0.0f;
      }
    } else {
      const auto* src = reinterpret_cast<const float*>(row);
      for (size_t x = 0; x < rowComponents; ++x) {
        dst[x] = std::isfinite(src[x]) ? src[x] : 0.0f;
      }
    }
  });
  ctx->UnmapTextureSubresource(slot.staging, 0, 0);
  outWidth = static_cast<int>(srcWidth);
  outHeight = static_cast<int>(srcHeight);
  return true;
}

bool ArtifactIRenderer::Impl::readbackDepthToFloatBuffer(
    std::vector<float>& outDepth, int& outWidth, int& outHeight) const
{
  std::lock_guard<std::mutex> guard(m_readbackMutex);

  outDepth.clear();
  outWidth = 0;
  outHeight = 0;

  auto ctx = deviceManager_.immediateContext();
  auto device = deviceManager_.device();
  if (!ctx || !device) return false;

  ITexture* srcTex = nullptr;
  Uint32 srcWidth = 0;
  Uint32 srcHeight = 0;

  if (m_overrideDepthDSV && m_overrideDepthDSV->GetTexture()) {
   srcTex = m_overrideDepthDSV->GetTexture();
   const auto& desc = srcTex->GetDesc();
   srcWidth = desc.Width;
   srcHeight = desc.Height;
  } else if (m_layerDepthTex && m_offlineWidth > 0 && m_offlineHeight > 0) {
   srcTex = m_layerDepthTex;
   srcWidth = static_cast<Uint32>(m_offlineWidth);
   srcHeight = static_cast<Uint32>(m_offlineHeight);
  } else if (m_layerDepthTex) {
   const auto& desc = m_layerDepthTex->GetDesc();
   srcTex = m_layerDepthTex;
   srcWidth = desc.Width;
   srcHeight = desc.Height;
  } else if (auto sc = deviceManager_.swapChain()) {
   if (auto* dsv = sc->GetDepthBufferDSV()) {
    srcTex = dsv->GetTexture();
    if (srcTex) {
     const auto& desc = srcTex->GetDesc();
     srcWidth = desc.Width;
     srcHeight = desc.Height;
    }
   }
  }

  if (!srcTex || srcWidth == 0 || srcHeight == 0) return false;
  if (srcWidth > static_cast<Uint32>(std::numeric_limits<int>::max()) ||
      srcHeight > static_cast<Uint32>(std::numeric_limits<int>::max())) {
    return false;
  }

  constexpr TEXTURE_FORMAT depthReadbackFormat = TEX_FORMAT_D32_FLOAT;
  if (!m_depthReadbackStaging ||
      m_depthReadbackWidth != srcWidth ||
      m_depthReadbackHeight != srcHeight ||
      m_depthReadbackStaging->GetDesc().Format != depthReadbackFormat) {
    m_depthReadbackStaging = nullptr;
    TextureDesc stagDesc;
    stagDesc.Name           = "DepthReadbackStagingTexture";
    stagDesc.Type           = RESOURCE_DIM_TEX_2D;
    stagDesc.Width          = srcWidth;
    stagDesc.Height         = srcHeight;
    stagDesc.MipLevels      = 1;
    // Vulkan derives the copy aspect from the destination format. A color
    // R32 staging texture makes vkCmdCopyImageToBuffer use COLOR for the
    // D32 source image, which is invalid. Keep the staging resource depth-
    // typed; the mapped payload is still one 32-bit float per pixel.
    stagDesc.Format         = depthReadbackFormat;
    stagDesc.Usage          = USAGE_STAGING;
    stagDesc.CPUAccessFlags = CPU_ACCESS_READ;
    stagDesc.BindFlags      = BIND_NONE;
    device->CreateTexture(stagDesc, nullptr, &m_depthReadbackStaging);
    if (!m_depthReadbackStaging) return false;
    m_depthReadbackWidth  = srcWidth;
    m_depthReadbackHeight = srcHeight;
  }
  ITexture* stagingTex = m_depthReadbackStaging;

  if (!m_depthReadbackFence) {
    FenceDesc fenceDesc;
    fenceDesc.Name = "DepthReadbackFence";
    fenceDesc.Type = FENCE_TYPE_GENERAL;
    device->CreateFence(fenceDesc, &m_depthReadbackFence);
    if (!m_depthReadbackFence) return false;
    m_depthReadbackFenceValue = 0;
  }
  IFence* fence = m_depthReadbackFence;

  submitQueuedDraws(ctx);
  ctx->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);

  CopyTextureAttribs copyAttribs;
  copyAttribs.pSrcTexture = srcTex;
  copyAttribs.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  copyAttribs.pDstTexture = stagingTex;
  copyAttribs.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  ctx->CopyTexture(copyAttribs);
  const Uint64 fenceValue = ++m_depthReadbackFenceValue;
  ctx->EnqueueSignal(fence, fenceValue);
  ctx->Flush();
  fence->Wait(fenceValue);

  MappedTextureSubresource mapped = {};
  ctx->MapTextureSubresource(stagingTex, 0, 0, MAP_READ, MAP_FLAG_DO_NOT_WAIT, nullptr, mapped);
  if (!mapped.pData) return false;
  if (mapped.Stride < static_cast<size_t>(srcWidth) * sizeof(float)) {
   ctx->UnmapTextureSubresource(stagingTex, 0, 0);
   return false;
  }

  outDepth.resize(static_cast<size_t>(srcWidth) * static_cast<size_t>(srcHeight));
  const auto* sourceBits = static_cast<const uint8_t*>(mapped.pData);
  const size_t rowBytes = static_cast<size_t>(srcWidth) * sizeof(float);
   ArtifactCore::Parallel::ForPixels(0, static_cast<int>(srcHeight),
                                     static_cast<int>(srcWidth),
                                     static_cast<int>(srcHeight), [&](int row) {
   auto* dst = outDepth.data() +
               static_cast<size_t>(row) * static_cast<size_t>(srcWidth);
   std::memcpy(dst, sourceBits + static_cast<size_t>(row) * mapped.Stride,
               rowBytes);
  });

  ctx->UnmapTextureSubresource(stagingTex, 0, 0);
  outWidth = static_cast<int>(srcWidth);
  outHeight = static_cast<int>(srcHeight);
  return true;
}

QImage ArtifactIRenderer::Impl::readbackChannelToImage(ArtifactIRenderer::ChannelType channel) const
{
  if (channel == ArtifactIRenderer::ChannelType::Depth) {
   return readbackDepthToImage();
  }

  if (isAuxiliaryColorChannel(channel)) {
   const auto index = static_cast<size_t>(channel);
   if (index >= m_auxiliaryChannelSources.size()) {
    return {};
   }
   auto* sourceView = m_auxiliaryChannelSources[index];
   if (!sourceView) {
    return {};
   }
   const QImage colorImage = readbackTextureViewToImage(
       sourceView, ArtifactCore::SurfaceChannelOrder::RGBA);
    if (channel == ArtifactIRenderer::ChannelType::NormalX ||
        channel == ArtifactIRenderer::ChannelType::NormalY ||
        channel == ArtifactIRenderer::ChannelType::NormalZ ||
        channel == ArtifactIRenderer::ChannelType::AlbedoR ||
        channel == ArtifactIRenderer::ChannelType::AlbedoG ||
        channel == ArtifactIRenderer::ChannelType::AlbedoB ||
        channel == ArtifactIRenderer::ChannelType::PositionX ||
        channel == ArtifactIRenderer::ChannelType::PositionY ||
        channel == ArtifactIRenderer::ChannelType::PositionZ ||
        channel == ArtifactIRenderer::ChannelType::U ||
        channel == ArtifactIRenderer::ChannelType::V) {
    const int offset = rgbaOffsetForChannel(channel);
    if (offset < 0 || colorImage.isNull()) {
      return {};
    }
    return extractRgbaChannelToGray(colorImage, offset);
   }
   return colorImage;
  }

  if (isAuxiliarySingleChannel(channel)) {
   const auto index = static_cast<size_t>(channel);
   if (index >= m_auxiliaryChannelSources.size()) {
    return {};
   }
   auto* sourceView = m_auxiliaryChannelSources[index];
   if (!sourceView) {
    return {};
   }
   const QImage auxColor = readbackTextureViewToImage(
       sourceView, ArtifactCore::SurfaceChannelOrder::RGBA);
   if (auxColor.isNull()) {
    return {};
   }
   return extractRgbaMaxRgbToGray(auxColor);
  }

  const int offset = rgbaOffsetForChannel(channel);
  if (offset < 0) {
   return {};
  }

  const QImage color = readbackToImage();
  if (color.isNull()) {
   return {};
  }

  return extractRgbaChannelToGray(color, offset);
}

 bool ArtifactIRenderer::Impl::readbackToImageAsync(ReadbackCallback callback) const
 {
  return readbackTextureViewToImageAsync(
      activeColorView(), ArtifactCore::SurfaceChannelOrder::RGBA,
      std::move(callback));
 }

 bool ArtifactIRenderer::Impl::readbackTextureViewToImageAsync(
     ITextureView* textureView,
     ArtifactCore::SurfaceChannelOrder channelOrder,
     ReadbackCallback callback,
     ArtifactIRenderer::ReadbackBufferCallback bufferCallback,
     bool allowColdAllocation) const
 {
  if (!deviceManager_.device() || !deviceManager_.immediateContext() ||
      (channelOrder != ArtifactCore::SurfaceChannelOrder::RGBA &&
       channelOrder != ArtifactCore::SurfaceChannelOrder::BGRA)) {
    if (callback) callback(QImage());
    if (bufferCallback) bufferCallback({});
    return true;
  }

  auto ctx = deviceManager_.immediateContext();
  auto device = deviceManager_.device();

  ITexture* srcTexPtr = nullptr;
  Uint32 srcWidth = 0, srcHeight = 0;
  if (!resolveReadbackSourceTexture(textureView, m_layerRT,
                                    m_offlineWidth, m_offlineHeight,
                                    deviceManager_.swapChain(),
                                    srcTexPtr, srcWidth, srcHeight)) {
    if (callback) callback(QImage());
    if (bufferCallback) bufferCallback({});
    return true;
  }

  const TEXTURE_FORMAT srcFormat = srcTexPtr->GetDesc().Format;
  const bool useFloat16Readback = (srcFormat == TEX_FORMAT_RGBA16_FLOAT);
  const bool useFloat32Readback = (srcFormat == TEX_FORMAT_RGBA32_FLOAT);
  const bool useFloatReadback = useFloat16Readback || useFloat32Readback;
  const TEXTURE_FORMAT stagingFormat =
      useFloatReadback ? srcFormat : TEX_FORMAT_RGBA8_UNORM;

  RefCntAutoPtr<ITexture> stagingTex;
  RefCntAutoPtr<IFence> fence;
  ArtifactCore::SharedPtr<std::atomic_bool> busyFlag;
  bool cachedSlot = false;
  ArtifactCore::SharedPtr<ArtifactCore::ImageUploadBuffer> outputPixels;
  const std::uint64_t outputBytes = static_cast<std::uint64_t>(srcWidth) * srcHeight * 4u;
  if (bufferCallback && (outputBytes == 0 || outputBytes > 64ull * 1024ull * 1024ull)) return false;
  Uint64 waitValue = 1;

  auto createAsyncResources = [&](RefCntAutoPtr<ITexture>& outStaging,
                                  RefCntAutoPtr<IFence>& outFence,
                                  const char* name) -> bool {
    // The caller only selects an idle ring slot, so resources from a previous
    // viewport size can be released before creating the resized pair. Diligent
    // requires empty output references and rejects overwriting RefCntAutoPtr.
    outStaging = nullptr;
    outFence = nullptr;
    TextureDesc stagDesc;
    stagDesc.Name           = name;
    stagDesc.Type           = RESOURCE_DIM_TEX_2D;
    stagDesc.Width          = srcWidth;
    stagDesc.Height         = srcHeight;
    stagDesc.MipLevels      = 1;
    stagDesc.Format         = stagingFormat;
    stagDesc.Usage          = USAGE_STAGING;
    stagDesc.CPUAccessFlags = CPU_ACCESS_READ;
    stagDesc.BindFlags      = BIND_NONE;
    device->CreateTexture(stagDesc, nullptr, &outStaging);
    if (!outStaging) {
      return false;
    }
    FenceDesc fDesc;
    fDesc.Name = name;
    fDesc.Type = FENCE_TYPE_GENERAL;
    device->CreateFence(fDesc, &outFence);
    return outFence != nullptr;
  };

  {
    std::lock_guard<std::mutex> guard(m_readbackMutex);
    const bool formatChanged =
        m_asyncReadbackStagingWidth != srcWidth ||
        m_asyncReadbackStagingHeight != srcHeight ||
        m_asyncReadbackStagingFormat != stagingFormat;
    if (formatChanged) {
      bool anyBusy = false;
      for (const auto& slot : m_asyncReadbackRing) {
        anyBusy = anyBusy || (slot.busy && slot.busy->load()) ||
            (slot.pixels && slot.pixels.useCount() > 1);
      }
      if (bufferCallback && !allowColdAllocation) return false;
      if (!anyBusy) {
        for (auto& slot : m_asyncReadbackRing) {
          slot.pixels.reset();
          slot.staging = nullptr;
          slot.fence = nullptr;
          slot.signaledValue = 0;
          slot.width = 0;
          slot.height = 0;
          slot.format = TEX_FORMAT_UNKNOWN;
          if (!slot.busy) {
            slot.busy = ArtifactCore::makeShared<std::atomic_bool>(false);
          }
          slot.busy->store(false);
        }
        m_asyncReadbackStagingWidth = srcWidth;
        m_asyncReadbackStagingHeight = srcHeight;
        m_asyncReadbackStagingFormat = stagingFormat;
        m_asyncReadbackRingIndex = 0;
      }
    }

    for (Uint32 attempt = 0; attempt < kAsyncReadbackRingSize; ++attempt) {
      const Uint32 index = (m_asyncReadbackRingIndex + attempt) % kAsyncReadbackRingSize;
      auto& slot = m_asyncReadbackRing[index];
      if ((slot.busy && slot.busy->load()) ||
          (slot.pixels && slot.pixels.useCount() > 1)) {
        continue;
      }
      if (bufferCallback && (!slot.pixels || slot.pixels->width != srcWidth ||
          slot.pixels->height != srcHeight)) {
        if (!allowColdAllocation) continue;
        try {
          auto pixels = ArtifactCore::makeShared<ArtifactCore::ImageUploadBuffer>();
          pixels->width = srcWidth;
          pixels->height = srcHeight;
          pixels->rowStride = static_cast<std::uint64_t>(srcWidth) * 4u;
          pixels->descriptor = ArtifactCore::SurfaceColorDescriptor::encodedSrgbRgba8Straight();
          pixels->bytes.resize(static_cast<std::size_t>(outputBytes));
          slot.pixels = std::move(pixels);
        } catch (const std::bad_alloc&) {
          // Do not publish a partially initialized pool buffer.
          return false;
        }
      }
      if (!slot.busy) {
        slot.busy = ArtifactCore::makeShared<std::atomic_bool>(false);
      }
      if (!slot.staging || !slot.fence ||
          slot.width != srcWidth ||
          slot.height != srcHeight ||
          slot.format != stagingFormat) {
        if (bufferCallback && !allowColdAllocation) continue;
        if (!createAsyncResources(slot.staging, slot.fence, "AsyncReadbackRing")) {
          slot.staging = nullptr;
          slot.fence = nullptr;
          slot.signaledValue = 0;
          slot.width = 0;
          slot.height = 0;
          slot.format = TEX_FORMAT_UNKNOWN;
          continue;
        }
        slot.signaledValue = 0;
        slot.width = srcWidth;
        slot.height = srcHeight;
        slot.format = stagingFormat;
      }
      slot.busy->store(true);
      stagingTex = slot.staging;
      fence = slot.fence;
      busyFlag = slot.busy;
      if (bufferCallback) outputPixels = slot.pixels;
      cachedSlot = true;
      waitValue = ++slot.signaledValue;
      m_asyncReadbackRingIndex = (index + 1) % kAsyncReadbackRingSize;
      m_asyncReadbackStagingWidth = srcWidth;
      m_asyncReadbackStagingHeight = srcHeight;
      m_asyncReadbackStagingFormat = stagingFormat;
      break;
    }
  }

  if (!stagingTex || !fence) {
    // Keep steady-state playback bounded. When all ring slots are in flight,
    // let the caller defer this frame instead of allocating another staging
    // texture and fence on the hot path.
    return false;
  }

  // The requested source can be the active render target. Submit packet draws
  // first so the readback copy cannot overtake the frame that produced it.
  submitQueuedDraws(ctx);

  // Unbind render target, then copy
  ctx->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);

  CopyTextureAttribs copyAttribs;
  copyAttribs.pSrcTexture              = srcTexPtr;
  copyAttribs.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  copyAttribs.pDstTexture              = stagingTex;
  copyAttribs.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  ctx->CopyTexture(copyAttribs);

  // Signal fence and flush (non-blocking)
  ctx->EnqueueSignal(fence, waitValue);
  ctx->Flush();

  // Capture data for background thread
  const Uint32 w = srcWidth;
  const Uint32 h = srcHeight;
  const bool float16Readback = useFloat16Readback;
  const bool float32Readback = useFloat32Readback;

  // Run fence wait + pixel conversion in background thread
    [[maybe_unused]] auto future = QtConcurrent::run(&m_asyncReadbackPool,
                                                       [this, device, fence, stagingTex, w, h,
                                                       float16Readback, float32Readback,
                                                       channelOrder,
                                                       waitValue, busyFlag, cachedSlot,
                                                       cb = std::move(callback),
                                                       bufferCb = std::move(bufferCallback),
                                                       outputPixels]() mutable {
    auto releaseSlot = [&]() {
      if (cachedSlot && busyFlag) {
        busyFlag->store(false);
      }
    };
    // Wait for GPU copy to complete
    fence->Wait(waitValue);

    // This worker is the sole owner of its deferred context. Never use the
    // renderer's immediate context from this background thread.
    if (m_asyncReadbackContextDevice != device.RawPtr()) {
      m_asyncReadbackContext.Release();
      m_asyncReadbackContextDevice = nullptr;
    }
    if (!m_asyncReadbackContext) {
      device->CreateDeferredContext(&m_asyncReadbackContext);
      if (m_asyncReadbackContext) {
        m_asyncReadbackContextDevice = device.RawPtr();
      }
    }
    if (!m_asyncReadbackContext) {
      releaseSlot();
      if (cb) cb(QImage());
      if (bufferCb) bufferCb({});
      return;
    }

    // Map staging texture
    MappedTextureSubresource mapped = {};
    m_asyncReadbackContext->MapTextureSubresource(
        stagingTex, 0, 0, MAP_READ, MAP_FLAG_DO_NOT_WAIT, nullptr, mapped);
    if (!mapped.pData) {
      releaseSlot();
      if (cb) cb(QImage());
      if (bufferCb) bufferCb({});
      return;
    }

    // Native consumers write directly into a leased, preallocated buffer.
    // The Qt image allocation remains only for existing compatibility callers.
    QImage result;
    if (!outputPixels) result = QImage(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGBA8888);
    uint8_t* resultBits = outputPixels ? outputPixels->bytes.data() : result.bits();
    const size_t resultStride = outputPixels ? static_cast<size_t>(outputPixels->rowStride)
                                            : static_cast<size_t>(result.bytesPerLine());
    const size_t copyRowBytes = static_cast<size_t>(w) * 4u;
    const size_t sourceRowBytes =
        float16Readback ? static_cast<size_t>(w) * 8u
                        : (float32Readback ? static_cast<size_t>(w) * 16u
                                           : copyRowBytes);

    if (mapped.Stride < sourceRowBytes) {
      m_asyncReadbackContext->UnmapTextureSubresource(stagingTex, 0, 0);
      releaseSlot();
      if (cb) cb(QImage());
      if (bufferCb) bufferCb({});
      return;
    }
    const Uint32 redIndex =
        channelOrder == ArtifactCore::SurfaceChannelOrder::BGRA ? 2u : 0u;
    const Uint32 blueIndex =
        channelOrder == ArtifactCore::SurfaceChannelOrder::BGRA ? 0u : 2u;

    if (!float16Readback && !float32Readback) {
      ArtifactCore::Parallel::ForPixels(0, static_cast<int>(h), static_cast<int>(w),
                                        static_cast<int>(h), [&](int row) {
        const auto* source = static_cast<const uint8_t*>(mapped.pData) +
                             static_cast<size_t>(row) * mapped.Stride;
        auto* destination = resultBits + static_cast<size_t>(row) * resultStride;
        if (channelOrder == ArtifactCore::SurfaceChannelOrder::RGBA) {
          std::memcpy(destination, source, copyRowBytes);
        } else {
          for (Uint32 x = 0; x < w; ++x) {
            destination[x * 4 + 0] = source[x * 4 + 2];
            destination[x * 4 + 1] = source[x * 4 + 1];
            destination[x * 4 + 2] = source[x * 4 + 0];
            destination[x * 4 + 3] = source[x * 4 + 3];
          }
        }
      });
    } else if (float16Readback) {
      ArtifactCore::Parallel::ForPixels(0, static_cast<int>(h), static_cast<int>(w),
                                        static_cast<int>(h), [&](int row) {
        const auto* srcRow = reinterpret_cast<const uint16_t*>(
            static_cast<const uint8_t*>(mapped.pData) +
            static_cast<size_t>(row) * mapped.Stride);
        auto* dst = resultBits + static_cast<size_t>(row) * resultStride;
        for (Uint32 x = 0; x < w; ++x) {
          const float r = std::clamp(Float16::HalfBitsToFloat(srcRow[x * 4 + redIndex]), 0.0f, 1.0f);
          const float g = std::clamp(Float16::HalfBitsToFloat(srcRow[x * 4 + 1]), 0.0f, 1.0f);
          const float b = std::clamp(Float16::HalfBitsToFloat(srcRow[x * 4 + blueIndex]), 0.0f, 1.0f);
          const float a = std::clamp(Float16::HalfBitsToFloat(srcRow[x * 4 + 3]), 0.0f, 1.0f);
          dst[x * 4 + 0] = linearToSrgb8(r);
          dst[x * 4 + 1] = linearToSrgb8(g);
          dst[x * 4 + 2] = linearToSrgb8(b);
          dst[x * 4 + 3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
        }
      });
    } else {
      ArtifactCore::Parallel::ForPixels(0, static_cast<int>(h), static_cast<int>(w),
                                        static_cast<int>(h), [&](int row) {
        const auto* srcFloat = reinterpret_cast<const float*>(
            static_cast<const uint8_t*>(mapped.pData) +
            static_cast<size_t>(row) * mapped.Stride);
        auto* dst = resultBits + static_cast<size_t>(row) * resultStride;
        for (Uint32 x = 0; x < w; ++x) {
          const float r = std::isfinite(srcFloat[x * 4 + redIndex])
                              ? std::clamp(srcFloat[x * 4 + redIndex], 0.0f, 1.0f)
                              : 0.0f;
          const float g = std::isfinite(srcFloat[x * 4 + 1])
                              ? std::clamp(srcFloat[x * 4 + 1], 0.0f, 1.0f)
                              : 0.0f;
          const float b = std::isfinite(srcFloat[x * 4 + blueIndex])
                              ? std::clamp(srcFloat[x * 4 + blueIndex], 0.0f, 1.0f)
                              : 0.0f;
          const float a = std::isfinite(srcFloat[x * 4 + 3])
                              ? std::clamp(srcFloat[x * 4 + 3], 0.0f, 1.0f)
                              : 0.0f;
          dst[x * 4 + 0] = linearToSrgb8(r);
          dst[x * 4 + 1] = linearToSrgb8(g);
          dst[x * 4 + 2] = linearToSrgb8(b);
          dst[x * 4 + 3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
        }
      });
    }

    m_asyncReadbackContext->UnmapTextureSubresource(stagingTex, 0, 0);
    releaseSlot();

    // Invoke callback on the caller's thread (or thread pool)
      if (bufferCb) bufferCb(outputPixels);
      else if (cb) cb(result);
    });
  return true;
 }

 // ---------------------------------------------------------------------------
 // createSwapChain / recreateSwapChain
 // ---------------------------------------------------------------------------

 void ArtifactIRenderer::Impl::createLayerRT(QWidget* window)
 {
  if (!window || !deviceManager_.device()) return;

  const Uint32 newWidth = static_cast<Uint32>(window->width() * window->devicePixelRatio());
  const Uint32 newHeight = static_cast<Uint32>(window->height() * window->devicePixelRatio());
  const float upscaleScale = std::clamp(upscaleRenderScale(), 0.25f, 1.0f);
  const Uint32 targetWidth =
      std::max<Uint32>(1, static_cast<Uint32>(std::round(static_cast<float>(newWidth) * upscaleScale)));
  const Uint32 targetHeight =
      std::max<Uint32>(1, static_cast<Uint32>(std::round(static_cast<float>(newHeight) * upscaleScale)));

  if (m_layerRT && m_layerRTWidth == targetWidth && m_layerRTHeight == targetHeight) {
    return;
  }

  if (m_layerRT) m_layerRT.Release();
  m_layerDepthDSV.Release();
  m_layerDepthSRV.Release();
  if (m_layerDepthTex) m_layerDepthTex.Release();

  TextureDesc TexDesc;
  TexDesc.Name      = "LayerRenderTarget";
  TexDesc.Type      = RESOURCE_DIM_TEX_2D;
  TexDesc.Width     = targetWidth;
  TexDesc.Height    = targetHeight;
  TexDesc.MipLevels = 1;
  TexDesc.Format    = offlineColorFormat_;
  TexDesc.BindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
  deviceManager_.device()->CreateTexture(TexDesc, nullptr, &m_layerRT);

  TextureDesc depthDesc;
  depthDesc.Name      = "LayerDepthTarget";
  depthDesc.Type      = RESOURCE_DIM_TEX_2D;
  depthDesc.Width     = targetWidth;
  depthDesc.Height    = targetHeight;
  depthDesc.MipLevels = 1;
  depthDesc.Format    = TEX_FORMAT_D32_FLOAT;
  depthDesc.BindFlags = BIND_DEPTH_STENCIL | BIND_SHADER_RESOURCE;
  deviceManager_.device()->CreateTexture(depthDesc, nullptr, &m_layerDepthTex);
  if (m_layerDepthTex) {
    TextureViewDesc dsvDesc{"LayerDepthTarget DSV", TEXTURE_VIEW_DEPTH_STENCIL,
                            RESOURCE_DIM_TEX_2D, TEX_FORMAT_D32_FLOAT};
    TextureViewDesc srvDesc{"LayerDepthTarget SRV", TEXTURE_VIEW_SHADER_RESOURCE,
                            RESOURCE_DIM_TEX_2D, TEX_FORMAT_R32_FLOAT};
    m_layerDepthTex->CreateView(dsvDesc, &m_layerDepthDSV);
    m_layerDepthTex->CreateView(srvDesc, &m_layerDepthSRV);
    if (!m_layerDepthDSV || !m_layerDepthSRV) {
      qWarning() << "[ArtifactIRenderer] failed to create explicit layer depth views";
      m_layerDepthDSV.Release();
      m_layerDepthSRV.Release();
      m_layerDepthTex.Release();
    }
  }
  m_layerRTWidth = targetWidth;
  m_layerRTHeight = targetHeight;
 }

Diligent::ITextureView* ArtifactIRenderer::Impl::activeDepthView() const
{
  if (m_overrideDepthDSV) {
   return m_overrideDepthDSV;
  }
  if (auto sc = deviceManager_.swapChain()) {
   return sc->GetDepthBufferDSV();
  }
  if (m_layerDepthTex) {
   return m_layerDepthDSV;
  }
  return nullptr;
}

void ArtifactIRenderer::Impl::applyRenderViewportState(
    IDeviceContext* context) const
{
  if (!context || !m_renderViewportState_.enabled ||
      m_renderViewportState_.targetWidth == 0 ||
      m_renderViewportState_.targetHeight == 0) {
    return;
  }

  Viewport viewport{};
  viewport.TopLeftX = m_renderViewportState_.x;
  viewport.TopLeftY = m_renderViewportState_.y;
  viewport.Width = m_renderViewportState_.width;
  viewport.Height = m_renderViewportState_.height;
  viewport.MinDepth = 0.0f;
  viewport.MaxDepth = 1.0f;
  context->SetViewports(1, &viewport, m_renderViewportState_.targetWidth,
                        m_renderViewportState_.targetHeight);

  const Rect scissor{
      static_cast<Int32>(std::lround(m_renderViewportState_.x)),
      static_cast<Int32>(std::lround(m_renderViewportState_.y)),
      static_cast<Int32>(std::lround(m_renderViewportState_.x +
                                     m_renderViewportState_.width)),
      static_cast<Int32>(std::lround(m_renderViewportState_.y +
                                     m_renderViewportState_.height))};
  context->SetScissorRects(1, &scissor, m_renderViewportState_.targetWidth,
                           m_renderViewportState_.targetHeight);
}

void ArtifactIRenderer::Impl::bindActiveRenderTargets(IDeviceContext* context) const
{
  if (!context) return;
  auto* rtv = activeColorView();
  auto* dsv = activeDepthView();
  if (rtv) {
    context->SetRenderTargets(1, &rtv, dsv,
                              RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  } else {
    context->SetRenderTargets(0, nullptr, dsv,
                              RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  }
  applyRenderViewportState(context);
}

void ArtifactIRenderer::Impl::setRenderTargetOverrides(ITextureView* colorRTV,
                                                        ITextureView* depthDSV)
{
  if (auto context = deviceManager_.immediateContext()) {
    const bool isolatedAsyncBatch = deferredPacketRecordPending_ &&
        cmdBuf_.empty() &&
        primitiveRenderer3D_.pendingGizmoVertexCount() == 0;
    if (!isolatedAsyncBatch) {
      submitQueuedDraws(context);
    }
  }
  m_overrideColorRTV = colorRTV;
  m_overrideDepthDSV = depthDSV;
  primitiveRenderer_.setOverrideRTV(colorRTV);
  primitiveRenderer3D_.setOverrideRTV(colorRTV);
  primitiveRenderer3D_.setOverrideDSV(depthDSV);
  if (auto* colorView = activeColorView()) {
    primitiveRenderer3D_.setRenderTargetFormat(colorView->GetDesc().Format);
  }
  if (deferredPacketRecordPending_ && cmdBuf_.empty()) {
    // The in-flight buffer retains its original target independently. Arm the
    // fresh owner buffer for subsequent overlay packets without joining the
    // recording worker.
    cmdBuf_.setTargetRTV(primitiveRenderer_.currentRTV());
  }
}

 Diligent::ITextureView* ArtifactIRenderer::Impl::activeColorView() const
 {
  if (m_overrideColorRTV) {
   return m_overrideColorRTV;
  }
  if (auto sc = deviceManager_.swapChain()) {
   return sc->GetCurrentBackBufferRTV();
  }
  if (m_layerRT) {
   return m_layerRT->GetDefaultView(Diligent::TEXTURE_VIEW_RENDER_TARGET);
  }
  return nullptr;
 }

 void ArtifactIRenderer::Impl::createSwapChain(QWidget* window)
 {
  if (!window || !deviceManager_.device()) return;

  widget_ = window;
  deviceManager_.createSwapChain(window);

  if (!m_initialized) {
   offlineColorFormat_ = RenderConfig::MainRTVFormat;
   shaderManager_.initialize(deviceManager_.device(), RenderConfig::MainRTVFormat);
   shaderManager_.setClonerGpuPlacementEnabled(
       clonerGpuPlacementStartupEnabled());
   shaderManager_.createShaders();
   shaderManager_.createPSOs();
   primitiveRenderer_.createBuffers(deviceManager_.device(), RenderConfig::MainRTVFormat);
   primitiveRenderer_.setPSOs(shaderManager_);
   primitiveRenderer3D_.createBuffers(deviceManager_.device());
   primitiveRenderer3D_.setPSOs(shaderManager_);
   submitter_.createBuffers(deviceManager_.device(), RenderConfig::MainRTVFormat);
   submitter_.setPSOs(shaderManager_);
   initializeDeferredPacketRecordWorker();
   submitter_.setFrameCostStats(nullptr);
   submitter_.setDeferredContext(deviceManager_.deferredContext());
   primitiveRenderer_.setCommandBuffer(&cmdBuf_);
   primitiveRenderer_.setBeforeTextureOverwriteCallback(
       &Impl::submitQueuedDrawsBeforeTextureOverwrite, this);
   m_initialized = true;

   // Eager particle renderer + async prewarm: without this the first
   // particle draw pays synchronous dxc compiles on the GUI thread (the
   // layer-addition freeze). Enqueuing here only schedules background work;
   // layers arriving later find the common pipelines already built.
   ensureParticleRenderer();
   if (particleRenderer_) {
     particleRenderer_->prewarmCommonPipelines();
   }
  }

  primitiveRenderer_.setContext(deviceManager_.immediateContext(),
                                 deviceManager_.swapChain());
  primitiveRenderer3D_.setContext(deviceManager_.immediateContext(),
                                  deviceManager_.swapChain());
  primitiveRenderer3D_.setOverrideDSV(nullptr);
  createLayerRT(window);
  cmdBuf_.setTargetRTV(primitiveRenderer_.currentRTV());
 }

 void ArtifactIRenderer::Impl::recreateSwapChain(QWidget* widget)
 {
  if (!widget || !deviceManager_.device()) return;

  const int newWidth  = static_cast<int>(widget->width()  * widget->devicePixelRatio());
  const int newHeight = static_cast<int>(widget->height() * widget->devicePixelRatio());
  if (newWidth <= 0 || newHeight <= 0) return;

  // If swapchain doesn't exist yet (deferred from 0×0 init), create from scratch
  if (!deviceManager_.swapChain()) {
    qDebug() << "[ArtifactIRenderer] recreateSwapChain: no swapchain — calling createSwapChain";
    createSwapChain(widget);
    return;
  }

  // The command buffer deliberately retains its target RTV between frames.
  // Release both the context binding and that retained reference before the
  // swap chain drops its old back buffers during Resize().
  if (auto context = deviceManager_.immediateContext()) {
   submitQueuedDraws(context.RawPtr(), false);
   context->SetRenderTargets(0, nullptr, nullptr,
                            RESOURCE_STATE_TRANSITION_MODE_NONE);
  }
  cmdBuf_.setTargetRTV(nullptr);

  deviceManager_.recreateSwapChain(widget);
  primitiveRenderer_.setContext(deviceManager_.immediateContext(),
                                 deviceManager_.swapChain());
  primitiveRenderer3D_.setContext(deviceManager_.immediateContext(),
                                  deviceManager_.swapChain());
  primitiveRenderer3D_.setOverrideDSV(nullptr);
  createLayerRT(widget);
  cmdBuf_.setTargetRTV(primitiveRenderer_.currentRTV());
 }

 // ---------------------------------------------------------------------------
 // GPU frame profiling
 // ---------------------------------------------------------------------------

 void ArtifactIRenderer::Impl::initFrameQueries()
 {
  if (m_frameQueryInitialized || !deviceManager_.device()) return;

  QueryDesc desc;
  desc.Name = "FrameDurationQuery";
  desc.Type = QUERY_TYPE_DURATION;
  for (auto& query : m_frameQueries)
   deviceManager_.device()->CreateQuery(desc, &query);
  m_frameQueryInitialized = true;
 }

 void ArtifactIRenderer::Impl::collectFrameQueryResults()
 {
  for (Uint32 index = 0; index < FrameQueryCount; ++index) {
   if (!m_frameQuerySubmitted[index] || !m_frameQueries[index]) continue;
   QueryDataDuration data;
   if (!m_frameQueries[index]->GetData(&data, sizeof(data), True) ||
       data.Frequency == 0) {
    continue;
   }
   m_frameQuerySubmitted[index] = false;
   const auto executionId = m_frameQueryExecutionIds[index];
   if (!m_hasGpuFrameTiming ||
       executionId >= m_lastGpuFrameTimingExecutionId) {
    m_lastGpuFrameTimeMs = static_cast<double>(data.Duration) * 1000.0
                           / static_cast<double>(data.Frequency);
    m_lastGpuFrameTimingExecutionId = executionId;
    m_hasGpuFrameTiming = true;
   }
  }
 }

 void ArtifactIRenderer::Impl::beginFrameGpuProfiling(const quint64 executionId)
 {
  if (!qEnvironmentVariableIsSet("ARTIFACT_ENABLE_GPU_FRAME_QUERY")) {
   return;
  }
  initFrameQueries();
  collectFrameQueryResults();
  if (m_frameQuerySubmitted[m_frameQueryIndex]) {
   return;
  }
  auto& query = m_frameQueries[m_frameQueryIndex];
  if (!query || !deviceManager_.immediateContext()) return;
  deviceManager_.immediateContext()->BeginQuery(query);
  m_activeFrameQueryExecutionId = executionId;
  m_frameQueryActive = true;
 }

 void ArtifactIRenderer::Impl::endFrameGpuProfiling()
 {
  if (!m_frameQueryActive) {
   return;
  }
  m_frameQueryActive = false;
  auto& query = m_frameQueries[m_frameQueryIndex];
  if (!query || !deviceManager_.immediateContext()) return;
  deviceManager_.immediateContext()->EndQuery(query);
  m_frameQuerySubmitted[m_frameQueryIndex] = true;
  m_frameQueryExecutionIds[m_frameQueryIndex] = m_activeFrameQueryExecutionId;
  m_frameQueryIndex = (m_frameQueryIndex + 1) % FrameQueryCount;
  collectFrameQueryResults();
 }

 double ArtifactIRenderer::Impl::lastFrameGpuTimeMs() const
 {
  return m_lastGpuFrameTimeMs;
 }

 void ArtifactIRenderer::Impl::initGpuPassQueries()
 {
  if (m_gpuPassTimingInitialized || !deviceManager_.device()) return;

  QueryDesc desc;
  desc.Type = QUERY_TYPE_TIMESTAMP;
  for (auto& slot : m_gpuPassSlots) {
   slot.passCount = 0;
   slot.submitted = false;
   for (auto& pair : slot.pairs) {
    desc.Name = "GpuPassStartTimestamp";
    if (!pair.start) {
     deviceManager_.device()->CreateQuery(desc, &pair.start);
    }
    if (!pair.start) {
     return;
    }
    desc.Name = "GpuPassEndTimestamp";
    if (!pair.end) {
     deviceManager_.device()->CreateQuery(desc, &pair.end);
    }
    if (!pair.end) {
     return;
    }
   }
  }
  m_gpuPassTimingInitialized = true;
 }

 void ArtifactIRenderer::Impl::collectGpuPassResults()
 {
  for (auto& slot : m_gpuPassSlots) {
   if (!slot.submitted) continue;
   bool complete = true;
   std::array<double, GpuPassMaxPasses> durationsMs{};
   for (Uint32 i = 0; i < slot.passCount; ++i) {
    QueryDataTimestamp startData;
    QueryDataTimestamp endData;
    // Read both edges with AutoInvalidate=false so a partially resolved slot can
    // be retried on a later frame without losing an edge that already reported.
    if (!slot.pairs[i].start->GetData(&startData, sizeof(startData), false) ||
        !slot.pairs[i].end->GetData(&endData, sizeof(endData), false) ||
        startData.Frequency == 0 || endData.Frequency == 0) {
     complete = false;
     break;
    }
    durationsMs[i] =
        (static_cast<double>(endData.Counter) / static_cast<double>(endData.Frequency) -
         static_cast<double>(startData.Counter) / static_cast<double>(startData.Frequency)) *
        1000.0;
   }
   if (!complete) continue;

   // The whole slot reported, so release every query for reuse.
   for (Uint32 i = 0; i < slot.passCount; ++i) {
    slot.pairs[i].start->Invalidate();
    slot.pairs[i].end->Invalidate();
   }
   m_lastGpuPassResult = slot;
   m_lastGpuPassTimesMs = durationsMs;
   m_lastGpuPassCount = slot.passCount;
   m_hasGpuPassTiming = true;
   slot.submitted = false;
  }
 }

 bool ArtifactIRenderer::Impl::beginGpuPassTiming(const char* passName)
 {
  // Records the pass label only. The GPU bracket is opened in
  // submitQueuedDraws(), because renderer draw calls append packets to cmdBuf_
  // and do no GPU work themselves. Timing here would report ~0 ms for every
  // buffered pass.
  m_currentGpuPassLabel = nullptr;
  static const bool enabled = [] {
    constexpr auto environmentName = "ARTIFACT_ENABLE_GPU_PASS_TIMING";
    constexpr auto configKey = "Diagnostics/GpuPassTiming";
    const QByteArray environmentValue = qgetenv(environmentName);
    const QVariant configured =
        ArtifactCore::LayeredConfigStore::instance().value(
            QString::fromLatin1(configKey));
    if (configured.isValid()) {
      if (!environmentValue.isEmpty()) {
        qWarning().noquote()
            << "[StartupFlags]" << environmentName << "is set in the environment but"
            << configKey << "is set in ArtifactStartup.json; the JSON value wins.";
      }
      return configured.toBool();
    }
    if (environmentValue.isEmpty()) {
      return false;
    }
    bool ok = false;
    const int parsed = environmentValue.toInt(&ok);
    return ok && parsed != 0;
  }();
  if (!enabled || !passName) return false;

  initGpuPassQueries();
  if (!m_gpuPassTimingInitialized) return false;
  collectGpuPassResults();

  GpuPassSlot& slot = m_gpuPassSlots[m_gpuPassSlotIndex];
  if (slot.submitted || slot.passCount >= GpuPassMaxPasses) return false;

  m_currentGpuPassLabel = passName;
  return true;
 }

 void ArtifactIRenderer::Impl::endGpuPassTiming()
 {
  m_currentGpuPassLabel = nullptr;
 }

 void ArtifactIRenderer::Impl::endGpuPassFrame(const quint64 executionId)
 {
  m_currentGpuPassLabel = nullptr;
  GpuPassSlot& slot = m_gpuPassSlots[m_gpuPassSlotIndex];
  if (slot.passCount > 0) {
   slot.submitted = true;
   slot.executionId = executionId;
   m_gpuPassSlotIndex = (m_gpuPassSlotIndex + 1) % GpuPassSlotCount;
   GpuPassSlot& next = m_gpuPassSlots[m_gpuPassSlotIndex];
   if (!next.submitted) {
    next.passCount = 0;
    next.names = {};
   }
  }
 }

 // Called from submitQueuedDraws() right before the queued packets are
 // submitted. Opens the GPU bracket for the current pass label, if one is
 // active. Called twice per submission (start/end) via the scripted helper.
 void ArtifactIRenderer::Impl::openGpuPassBracket(IDeviceContext* ctx) const
 {
  if (!ctx || !m_currentGpuPassLabel) return;
  GpuPassSlot& slot = m_gpuPassSlots[m_gpuPassSlotIndex];
  if (slot.submitted || slot.passCount >= GpuPassMaxPasses) return;
  auto& pair = slot.pairs[slot.passCount];
  if (!pair.start || !pair.end) return;
  // QUERY_TYPE_TIMESTAMP takes its sample at EndQuery, and BeginQuery is
  // disabled for that type; the start edge is the first EndQuery.
  ctx->EndQuery(pair.start);
  slot.names[slot.passCount] = m_currentGpuPassLabel;
 }

 void ArtifactIRenderer::Impl::closeGpuPassBracket(IDeviceContext* ctx) const
 {
  if (!ctx || !m_currentGpuPassLabel) return;
  GpuPassSlot& slot = m_gpuPassSlots[m_gpuPassSlotIndex];
  if (slot.submitted || slot.passCount >= GpuPassMaxPasses) return;
  auto& pair = slot.pairs[slot.passCount];
  if (!pair.start || !pair.end) return;
  ctx->EndQuery(pair.end);
  ++slot.passCount;
  // A pass may submit more than once (mid-frame flush). Keep the same label so
  // the extra submission gets its own bracket pair.
 }

 QString ArtifactIRenderer::Impl::gpuPassTimingDebugState() const
 {
  if (!m_hasGpuPassTiming || m_lastGpuPassCount == 0) {
   return {};
  }
  QString state = QStringLiteral("gpuPassTiming=available passes=%1")
                      .arg(m_lastGpuPassCount);
  for (Uint32 i = 0; i < m_lastGpuPassCount; ++i) {
   const char* name = m_lastGpuPassResult.names[i];
   state += QStringLiteral(" | %1=%2ms")
                .arg(QString::fromLatin1(name ? name : "unknown"))
                .arg(m_lastGpuPassTimesMs[i], 0, 'f', 3);
  }
  return state;
 }

void ArtifactIRenderer::Impl::beginFrameCostCapture()
{
  m_frameCostCaptureActive_ = true;
  m_currentFrameCostStats_ = {};
  lastParticleDebug_.clear();
  lastParticleDrawQueued_ = false;
  submitter_.beginFrameDebugCapture();
  // Building a FrameDebugPassRecord formats up to twenty QString::number()
  // values per submit.  Those records are only read when a diagnostics surface
  // polls frameDebugSnapshot(), so gate the construction on the same opt-in
  // flag the render controller uses for continuous render diagnostics.
  // ARTIFACT_ENABLE_CONTINUOUS_RENDER_DIAGNOSTICS=1 restores the full content.
  static const bool frameDebugEnabled =
      qEnvironmentVariableIsSet("ARTIFACT_ENABLE_CONTINUOUS_RENDER_DIAGNOSTICS") &&
      qEnvironmentVariable("ARTIFACT_ENABLE_CONTINUOUS_RENDER_DIAGNOSTICS") != QStringLiteral("0");
  m_frameDebugCaptureActive_ = frameDebugEnabled;
  submitter_.setFrameDebugCaptureEnabled(frameDebugEnabled);
  submitter_.setFrameCostStats(&m_currentFrameCostStats_);
  primitiveRenderer3D_.setFrameCostStats(&m_currentFrameCostStats_);
}

void ArtifactIRenderer::Impl::endFrameCostCapture()
{
  m_frameCostCaptureActive_ = false;
  m_frameDebugCaptureActive_ = false;
  submitter_.setFrameCostStats(nullptr);
  primitiveRenderer3D_.setFrameCostStats(nullptr);
  submitter_.endFrameDebugCapture();
  m_lastFrameCostStats_ = m_currentFrameCostStats_;
}

ArtifactCore::RenderCostStats ArtifactIRenderer::Impl::frameCostStats() const
{
 return m_lastFrameCostStats_;
}

QString ArtifactIRenderer::Impl::pipelineStateCacheDebugState() const
{
 return shaderManager_.pipelineStateCacheDebugState();
}

QString ArtifactIRenderer::Impl::shadowMapDebugState() const
{
 return QStringLiteral("enabled=%1 ready=%2 casters=%3 texture=%4 srv=%5")
     .arg(m_shadowMapEnabled ? QStringLiteral("true") : QStringLiteral("false"))
     .arg(m_shadowMapReady ? QStringLiteral("true") : QStringLiteral("false"))
     .arg(m_shadowCasters.size())
     .arg(m_shadowMapTex ? QStringLiteral("true") : QStringLiteral("false"))
     .arg(m_shadowMapSRV ? QStringLiteral("true") : QStringLiteral("false"));
}

std::vector<ArtifactCore::FrameDebugPassRecord> ArtifactIRenderer::Impl::frameDebugPasses() const
{
  return submitter_.frameDebugPasses();
}

 // ---------------------------------------------------------------------------
 // clear / flush / destroy
 // ---------------------------------------------------------------------------

 void ArtifactIRenderer::Impl::clear()
 {
  if (auto ctx = deviceManager_.immediateContext()) {
   submitQueuedDraws(ctx.RawPtr());
  }
  ScopedGpuDebugGroup debugGroup(deviceManager_.immediateContext(),
                                 "ArtifactIRenderer.Clear");
  primitiveRenderer_.clear(deviceManager_.immediateContext(), clearColor_);
  if (auto ctx = deviceManager_.immediateContext()) {
   bindActiveRenderTargets(ctx);
   if (auto* dsv = activeDepthView()) {
    ctx->ClearDepthStencil(dsv, Diligent::CLEAR_DEPTH_FLAG, 1.0f, 0,
                           Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   }
  }
 }

 void ArtifactIRenderer::Impl::setClearColor(const FloatColor& color)
 {
  clearColor_ = color;
 }

 void ArtifactIRenderer::Impl::setMultiChannelEnabled(bool enabled)
 {
  m_multiChannelEnabled = enabled;
 }

void ArtifactIRenderer::Impl::setChannelEnabled(ArtifactIRenderer::ChannelType channel, bool enabled)
{
  const auto index = static_cast<size_t>(channel);
  if (index >= m_channelEnabled.size()) {
   return;
  }
  m_channelEnabled[index] = enabled;
}

bool ArtifactIRenderer::Impl::isChannelEnabled(ArtifactIRenderer::ChannelType channel) const
 {
  if (!m_multiChannelEnabled) {
   return isBaseRgbaChannel(channel);
  }
  const auto index = static_cast<size_t>(channel);
  if (index >= m_channelEnabled.size()) {
   return false;
  }
  return m_channelEnabled[index];
}

void ArtifactIRenderer::Impl::setAuxiliaryChannelSource(
    ArtifactIRenderer::ChannelType channel, ITextureView* textureView)
{
  const auto index = static_cast<size_t>(channel);
  if (index >= m_auxiliaryChannelSources.size() ||
      (!isAuxiliarySingleChannel(channel) && !isAuxiliaryColorChannel(channel))) {
   return;
  }
  m_auxiliaryChannelSources[index] = textureView;
}

 void ArtifactIRenderer::Impl::flush()
 {
  if (auto ctx = deviceManager_.immediateContext()) {
   ++flushCount_;
   submitQueuedDraws(ctx);
   QElapsedTimer flushTimer;
   flushTimer.start();
   ctx->Flush();
   flushContextTimeUs_ += flushTimer.nsecsElapsed() / 1000;
  }
 }

 void ArtifactIRenderer::Impl::reserveRenderCommandPackets(
     const std::size_t totalCapacity)
 {
   cmdBuf_.reserve(totalCapacity);
 }

 bool ArtifactIRenderer::Impl::prepareParallelGeometryRecording()
 {
   if (parallelGeometryRecordingReady_) return true;
   try {
     // Reserve the owner queue even when parallel worker setup is unavailable;
     // ordinary serial draw recording uses the same frame command stream.
     cmdBuf_.reserve(kParallelGeometryQueueCapacity);
     const int arenaConcurrency = ArtifactCore::Parallel::InitializeSharedArena(
         std::max(1, QThread::idealThreadCount()));
     const std::size_t workerCount = std::min<std::size_t>(
         kParallelGeometryMaxWorkers,
         static_cast<std::size_t>(std::max(0, arenaConcurrency)));
     if (workerCount < 2) return false;
     if (!parallelGeometryBuffers_.reserveForWorkerCount(
             workerCount, kParallelGeometryPacketsPerWorker)) {
       return false;
     }
     parallelGeometryWorkerCount_ = workerCount;
     parallelGeometryRecordingReady_ = true;
     return true;
   } catch (...) {
     (void)parallelGeometryBuffers_.reset();
     return false;
   }
 }

 bool ArtifactIRenderer::Impl::tryMergeCompletedWorkerBuffers(
     RenderCommandBufferPool& pool)
 {
   return pool.tryMergeInto(cmdBuf_);
 }

 quint64 ArtifactIRenderer::Impl::flushCount() const
 {
  return flushCount_;
 }

 qint64 ArtifactIRenderer::Impl::flushContextTimeUs() const
 {
  return flushContextTimeUs_;
 }

 void ArtifactIRenderer::Impl::flushAndWait(bool restoreRenderTarget)
 {
  auto device = deviceManager_.device();
  auto ctx    = deviceManager_.immediateContext();
  if (!device || !ctx) return;

  RefCntAutoPtr<IFence> fence;
  FenceDesc desc;
  desc.Name = "StopRenderLoopFence";
  desc.Type = FENCE_TYPE_GENERAL;
  device->CreateFence(desc, &fence);
  submitQueuedDraws(ctx, restoreRenderTarget);
  ctx->Flush();
  ctx->EnqueueSignal(fence, 1);
  ctx->Flush();
  fence->Wait(1);
 }

  void ArtifactIRenderer::Impl::destroy()
  {
  m_shadowMapProducedThisFrame = false;
  if (auto context = deviceManager_.immediateContext()) {
   completeDeferredPacketRecording(context.RawPtr());
  }
  deferredPacketRecordWorker_.shutdown();
  if (particleRenderer_) {
   particleRenderer_->setFrameCostStats(nullptr);
  }
  submitter_.setParticleRenderer(nullptr);
  submitter_.setPrimitiveRenderer3D(nullptr);
  submitter_.destroy();
  cmdBuf_.reset();
  primitiveRenderer_.noteCommandBufferSubmitted();
  meshRenderers_.clear();
  meshRendererGeometry_.clear();
  materialRangeCache_.clear();
  for (auto& slot : m_readbackRing) {
   slot.staging = nullptr;
   slot.fence   = nullptr;
   slot.signaledValue  = 0;
   slot.completedValue = 0;
   slot.width = 0;
   slot.height = 0;
   slot.format = TEX_FORMAT_UNKNOWN;
  }
  for (auto& slot : m_asyncReadbackRing) {
   slot.staging = nullptr;
   slot.fence = nullptr;
   slot.signaledValue = 0;
   slot.width = 0;
   slot.height = 0;
   slot.format = TEX_FORMAT_UNKNOWN;
   if (slot.busy) {
    slot.busy->store(false);
   }
  }
  m_readbackRingIndex    = 0;
  m_asyncReadbackRingIndex = 0;
  m_asyncReadbackStagingWidth = 0;
  m_asyncReadbackStagingHeight = 0;
  m_asyncReadbackStagingFormat = TEX_FORMAT_UNKNOWN;
  m_depthReadbackStaging    = nullptr;
  m_depthReadbackFence      = nullptr;
  m_depthReadbackWidth      = 0;
  m_depthReadbackHeight     = 0;
  m_depthReadbackFenceValue = 0;
  m_renderTargetStack.clear();
  m_layerRT = nullptr;
  m_layerDepthDSV = nullptr;
  m_layerDepthSRV = nullptr;
  m_layerDepthTex = nullptr;
  for (auto& query : m_frameQueries) query = nullptr;
  m_frameQuerySubmitted.fill(false);
  m_frameQueryExecutionIds.fill(0);
  m_frameQueryActive = false;
  m_hasGpuFrameTiming = false;
  m_activeFrameQueryExecutionId = 0;
  m_lastGpuFrameTimingExecutionId = 0;
  resetSmokeVolumePass();
  viewportExposureExecutor_.reset();
  viewportExposureParams_.Release();
  viewportExposureReady_ = false;
  clonerGridExecutor_.reset();
  clonerGridParams_.Release();
  clonerGridOutput_.Release();
  clonerGridOutputCursor_ = 0;
  ++clonerGridBatchGeneration_;
  clonerGridReady_ = false;
  primitiveRenderer_.destroy();
  primitiveRenderer3D_.destroy();
  particleRenderer_.reset();
  // Registered particle atlas ids die with the renderer. Bump the generation
  // so a layer cache re-registers instead of handing a dead id to the next
  // draw (ensureParticleRenderer() assigns a fresh token on re-creation).
  particleTextureGeneration_ = g_particleTextureGeneration.fetch_add(1);
  viewportDisplayPostProcess_.reset();
  viewportDisplayLutNeedsUpload_ = viewportDisplayLutEnabled_;
  gpuContext_.reset();
  if (deviceLossTeardown_) {
   shaderManager_.abandonDeviceResources();
  } else {
   shaderManager_.destroy();
   reportLiveD3D12Objects(deviceManager_.device().RawPtr());
  }
  heightFogPass_ = {};
  localFogPass_ = {};
  deviceManager_.destroy();
  deviceLossTeardown_ = false;
  widget_                = nullptr;
  m_initialized          = false;
  m_frameQueryInitialized = false;
 }

  void ArtifactIRenderer::Impl::present()
   {
    ++presentAttemptCount_;
    if (auto sc = deviceManager_.swapChain())
    {
     // [RendererSubmitReport] walks every queued packet to derive its
     // signature. Keep that steady-state scan off unless continuous render
     // diagnostics were explicitly requested, matching the gate used for
     // frameDebugPasses() in beginFrameCostCapture().
     static const bool submitDiagnosticEnabled =
         qEnvironmentVariableIsSet("ARTIFACT_ENABLE_CONTINUOUS_RENDER_DIAGNOSTICS") &&
         qEnvironmentVariable("ARTIFACT_ENABLE_CONTINUOUS_RENDER_DIAGNOSTICS") != QStringLiteral("0");
     if (submitDiagnosticEnabled) {
      std::size_t solidRectCount = 0;
      std::size_t transformedSolidRectCount = 0;
      std::size_t spriteCount = 0;
      std::size_t transformedSpriteCount = 0;
      for (const auto& packet : cmdBuf_.packets()) {
       if (std::holds_alternative<SolidRectPkt>(packet)) {
        ++solidRectCount;
       } else if (std::holds_alternative<SolidRectXformPkt>(packet)) {
        ++transformedSolidRectCount;
       } else if (std::holds_alternative<SpritePkt>(packet)) {
        ++spriteCount;
       } else if (std::holds_alternative<SpriteXformPkt>(packet)) {
        ++transformedSpriteCount;
       }
      }
      auto* const queuedTarget = cmdBuf_.targetRTV();
      auto* const backBufferTarget = sc->GetCurrentBackBufferRTV();
      auto* const activeTarget = activeColorView();
      // Compare the cheap integer tuple first: the diagnostic string is only
      // built when something actually changed, so the steady-state frame does
      // not pay for nine QString::arg() calls that would be discarded.
      const SubmitDiagnosticKey submitKey{
       cmdBuf_.packets().size(), solidRectCount, transformedSolidRectCount,
       spriteCount, transformedSpriteCount, queuedTarget ? 1u : 0u,
       queuedTarget == backBufferTarget ? 1u : 0u,
       queuedTarget == activeTarget ? 1u : 0u,
       activeTarget == backBufferTarget ? 1u : 0u};
      if (submitKey != lastSubmitDiagnosticKey_) {
       const QString submitSignature =
           QStringLiteral("packets=%1 targetNull=%2 targetIsBackBuffer=%3 "
                          "targetIsActive=%4 activeIsBackBuffer=%5 "
                          "solid=%6 solidXform=%7 sprite=%8 spriteXform=%9")
               .arg(cmdBuf_.packets().size())
               .arg(queuedTarget ? 0 : 1)
               .arg(queuedTarget == backBufferTarget ? 1 : 0)
               .arg(queuedTarget == activeTarget ? 1 : 0)
               .arg(activeTarget == backBufferTarget ? 1 : 0)
               .arg(solidRectCount)
               .arg(transformedSolidRectCount)
               .arg(spriteCount)
               .arg(transformedSpriteCount);
       lastSubmitDiagnosticKey_ = submitKey;
       qWarning().noquote()
           << "[CompositionView][RendererSubmitReport]" << submitSignature;
      }
     }
     submitQueuedDraws(deviceManager_.immediateContext());
      try {
       sc->Present();
       // The backend swap chain owns frame completion. Diligent's Vulkan and
       // D3D12 swap chains both call FinishFrame() from Present(); calling it
       // again here observes commands recorded while acquiring the next
       // backbuffer and reports them as unfinished frame work.
       ++presentSuccessCount_;
       lastPresentStatus_ = QStringLiteral("ok");
       deviceRecoveryAttempted_ = false;
     } catch (const std::exception& ex) {
     ++presentFailureCount_;
     const QString msg = QString::fromLocal8Bit(ex.what());
     lastPresentStatus_ = msg;
     qWarning() << "[ArtifactIRenderer] present() failed:" << msg;

     const bool surfaceLost =
         msg.contains(QStringLiteral("ERROR_SURFACE_LOST_KHR"), Qt::CaseInsensitive) ||
         msg.contains(QStringLiteral("surface lost"), Qt::CaseInsensitive) ||
         msg.contains(QStringLiteral("Failed to query physical device surface capabilities"), Qt::CaseInsensitive);
     const bool deviceLost =
         msg.contains(QStringLiteral("DXGI_ERROR_DEVICE_REMOVED"), Qt::CaseInsensitive) ||
         msg.contains(QStringLiteral("DXGI_ERROR_DEVICE_RESET"), Qt::CaseInsensitive) ||
         msg.contains(QStringLiteral("DXGI_ERROR_DEVICE_HUNG"), Qt::CaseInsensitive) ||
         msg.contains(QStringLiteral("VK_ERROR_DEVICE_LOST"), Qt::CaseInsensitive) ||
         msg.contains(QStringLiteral("device lost"), Qt::CaseInsensitive);

     if (auto context = deviceManager_.immediateContext()) {
      context->InsertDebugLabel(deviceLost ? "ArtifactIRenderer.DeviceLost"
                                           : "ArtifactIRenderer.PresentFailure");
     }

     if (deviceLost && widget_ && !deviceRecoveryAttempted_) {
      deviceRecoveryAttempted_ = true;
      ++deviceRecoveryAttemptCount_;
      deviceRecoveryPreviousAdapter_ =
          deviceManager_.selectedAdapterDebugState();
      QWidget* recoveryWidget = widget_;
      qWarning() << "[ArtifactIRenderer] attempting one-shot renderer recovery after device loss";
      try {
       auto lostDevice = deviceManager_.device();
       if (!invalidateSharedRenderDeviceIfExclusive(lostDevice.RawPtr())) {
        ++deviceRecoveryFailureCount_;
        lastPresentStatus_ = QStringLiteral("device-recovery-deferred-shared");
        qWarning() << "[ArtifactIRenderer] device recovery deferred because the lost shared device"
                      " still has other owners";
        return;
       }
       deviceManager_.markDeviceLost();
       deviceLossTeardown_ = true;
       destroy();
       initialize(recoveryWidget);
       deviceRecoveryCurrentAdapter_ =
           deviceManager_.selectedAdapterDebugState();
       if (isInitialized()) {
        ++deviceRecoverySuccessCount_;
        lastPresentStatus_ = QStringLiteral("device-recovered");
       } else {
        ++deviceRecoveryFailureCount_;
        lastPresentStatus_ = QStringLiteral("device-recovery-failed");
       }
      } catch (const std::exception& recoveryEx) {
       ++deviceRecoveryFailureCount_;
       deviceRecoveryCurrentAdapter_ =
           deviceManager_.selectedAdapterDebugState();
       lastPresentStatus_ = QStringLiteral("device-recovery-exception: %1")
                                .arg(QString::fromLocal8Bit(recoveryEx.what()));
       qWarning() << "[ArtifactIRenderer] device recovery failed:"
                  << QString::fromLocal8Bit(recoveryEx.what());
      }
     }

     if (!deviceLost && surfaceLost && widget_ && deviceManager_.device()) {
      qWarning() << "[ArtifactIRenderer] attempting swapchain recreation after surface loss";
      try {
       recreateSwapChain(widget_);
      } catch (const std::exception& recreateEx) {
       qWarning() << "[ArtifactIRenderer] swapchain recreation failed:"
                  << QString::fromLocal8Bit(recreateEx.what());
      }
     }
    }
   }
   else {
    ++presentSkippedCount_;
    lastPresentStatus_ = QStringLiteral("skipped-no-swapchain");
    static bool warned = false;
    if (!warned) {
     warned = true;
     qWarning() << "[ArtifactIRenderer] present() skipped: swapChain is null";
    }
   }
  }

 // ---------------------------------------------------------------------------
 // ArtifactIRenderer public methods
 // ---------------------------------------------------------------------------

 ArtifactIRenderer::ArtifactIRenderer(RefCntAutoPtr<IRenderDevice> pDevice,
                                      RefCntAutoPtr<IDeviceContext> pImmediateContext,
                                      QWidget* widget)
  : impl_(std::make_unique<Impl>(pDevice, pImmediateContext, widget))
 {
 }

 ArtifactIRenderer::ArtifactIRenderer()
  : impl_(std::make_unique<Impl>())
 {
 }

 ArtifactIRenderer::~ArtifactIRenderer() = default;

 void ArtifactIRenderer::initialize(QWidget* widget)
 {
   impl_->initialize(widget);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeOnRenderThread(HWND renderHwnd,
                                                  int physicalWidth,
                                                  int physicalHeight)
 {
   impl_->initializeOnRenderThread(renderHwnd, physicalWidth, physicalHeight,
                                   false, -1);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeIndependentOnRenderThread(
     HWND renderHwnd, int physicalWidth, int physicalHeight, int adapterId)
 {
   impl_->initializeOnRenderThread(renderHwnd, physicalWidth, physicalHeight,
                                   true, adapterId);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeHeadless(int w, int h)
 {
   impl_->initializeHeadless(w, h);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeHeadless(
     int w, int h, HeadlessOutputPrecision outputPrecision)
 {
   impl_->initializeHeadless(w, h, false, outputPrecision);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeHeadless(int w, int h,
                                            bool enableGpuClonerPlacement)
 {
   impl_->initializeHeadless(w, h, enableGpuClonerPlacement);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeHeadless(
     int w, int h, bool enableGpuClonerPlacement,
     HeadlessOutputPrecision outputPrecision)
 {
   impl_->initializeHeadless(w, h, enableGpuClonerPlacement, outputPrecision);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeHeadlessWithAdapter(int w, int h, int adapterId)
 {
   impl_->initializeHeadlessWithAdapter(w, h, adapterId);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::initializeHeadlessWithAdapter(
     int w, int h, int adapterId, HeadlessOutputPrecision outputPrecision)
 {
   impl_->initializeHeadlessWithAdapter(
       w, h, adapterId, false, outputPrecision);
   if (impl_->isInitialized()) (void)impl_->prepareParallelGeometryRecording();
 }
 void ArtifactIRenderer::createSwapChain(QWidget* widget)  { impl_->createSwapChain(widget); }
 void ArtifactIRenderer::recreateSwapChain(QWidget* widget){ impl_->recreateSwapChain(widget); }

  void ArtifactIRenderer::clear()        { impl_->clear(); }
  void ArtifactIRenderer::flush()        { impl_->flush(); }
  void ArtifactIRenderer::updateViewportDisplayLut(
      const float *data, const int edge, const float inputMin,
      const float inputMax) {
    impl_->updateViewportDisplayLut(data, edge, inputMin, inputMax);
  }
  void ArtifactIRenderer::clearViewportDisplayLut() {
    impl_->clearViewportDisplayLut();
  }
  Diligent::ITextureView *ArtifactIRenderer::applyViewportDisplayTransform(
      Diligent::ITextureView *source,
      Diligent::ITextureView *destination, const int width,
      const int height) {
    return impl_->applyViewportDisplayTransform(source, destination, width,
                                                 height);
  }
  bool ArtifactIRenderer::flushDeferredPacketsAsync()
  { return impl_->flushDeferredPacketsAsync(); }
  bool ArtifactIRenderer::startDeferredContextWork(
      void *userData, DeferredContextWorkRecorder recorder) {
    return impl_->startDeferredContextWork(userData, recorder);
  }
  bool ArtifactIRenderer::executeDeferredContextWork() {
    return impl_->executeDeferredContextWork();
  }
 void ArtifactIRenderer::flushAndWait(bool restoreRenderTarget) {
  impl_->flushAndWait(restoreRenderTarget);
 }
  void ArtifactIRenderer::reserveRenderCommandPackets(std::size_t totalCapacity)
  { impl_->reserveRenderCommandPackets(totalCapacity); }
  bool ArtifactIRenderer::tryMergeCompletedWorkerBuffers(
      RenderCommandBufferPool& pool)
  { return impl_->tryMergeCompletedWorkerBuffers(pool); }
  bool ArtifactIRenderer::recordParallelCommandsErased(
      RenderCommandBufferPool& pool, const std::size_t workerCount,
      const std::size_t packetCapacityPerWorker,
      const std::size_t estimatedWorkItems, void* context,
      const ParallelCommandRecorder recorder)
  {
    if (!recorder || workerCount == 0 ||
        workerCount > RenderCommandBufferPool::kMaximumBuffers ||
        workerCount > std::numeric_limits<std::size_t>::max() /
                          std::max<std::size_t>(1, packetCapacityPerWorker)) {
      return false;
    }
    const std::size_t packetCapacity = workerCount * packetCapacityPerWorker;
    const std::size_t queuedPackets = impl_->cmdBuf_.size();
    if (packetCapacity > std::numeric_limits<std::size_t>::max() - queuedPackets ||
        queuedPackets + packetCapacity > impl_->cmdBuf_.capacity()) {
      return false;
    }
    if (!pool.beginFrameWithReservedCapacity(workerCount,
                                             packetCapacityPerWorker)) {
      return false;
    }

    ITextureView* target = impl_->primitiveRenderer_.currentRTV();
    if (!target) target = impl_->cmdBuf_.targetRTV();
    if (!target) {
      (void)pool.reset();
      return false;
    }

    const std::size_t scheduledWorkItems = std::max(packetCapacity,
                                                     estimatedWorkItems);
    const int workItems = scheduledWorkItems >
            static_cast<std::size_t>(std::numeric_limits<int>::max())
        ? std::numeric_limits<int>::max()
        : static_cast<int>(scheduledWorkItems);
    std::atomic<bool> succeeded{true};
    try {
      ArtifactCore::Parallel::For(
          0, static_cast<int>(workerCount), workItems,
          [&](const int workerIndex) {
            auto lease = pool.acquireWorkerBuffer(
                static_cast<std::size_t>(workerIndex));
            if (!lease) {
              succeeded.store(false, std::memory_order_release);
              return;
            }
            lease.setTargetRTV(target);
            try {
              if (!recorder(context, static_cast<std::size_t>(workerIndex),
                            workerCount, lease)) {
                succeeded.store(false, std::memory_order_release);
              }
            } catch (...) {
              succeeded.store(false, std::memory_order_release);
            }
          });
    } catch (...) {
      succeeded.store(false, std::memory_order_release);
    }

    if (!succeeded.load(std::memory_order_acquire)) {
      (void)pool.reset();
      return false;
    }
    if (pool.tryMergeInto(impl_->cmdBuf_)) return true;
    (void)pool.reset();
    return false;
  }
  quint64 ArtifactIRenderer::flushCount() const { return impl_->flushCount(); }
  qint64 ArtifactIRenderer::flushContextTimeUs() const { return impl_->flushContextTimeUs(); }
 void ArtifactIRenderer::destroy()      { impl_->destroy(); }
 bool ArtifactIRenderer::isInitialized() const { return impl_->isInitialized(); }
 bool ArtifactIRenderer::hasSwapChain() const { return impl_->deviceManager_.swapChain() != nullptr; }
 quint64 ArtifactIRenderer::presentAttemptCount() const { return impl_->presentAttemptCount(); }
 quint64 ArtifactIRenderer::presentSuccessCount() const { return impl_->presentSuccessCount(); }
 quint64 ArtifactIRenderer::presentFailureCount() const { return impl_->presentFailureCount(); }
 quint64 ArtifactIRenderer::presentSkippedCount() const { return impl_->presentSkippedCount(); }
 quint64 ArtifactIRenderer::deferredWorkerSubmitCount() const
 { return impl_->deferredWorkerSubmitCount(); }
 quint64 ArtifactIRenderer::deferredWorkerShadowMapOverlapCount() const
 { return impl_->deferredWorkerShadowMapOverlapCount(); }
quintptr ArtifactIRenderer::lastShadowMapExecutionThreadId() const noexcept
{ return impl_->lastShadowMapExecutionThreadId(); }
 quint64 ArtifactIRenderer::deferredContextWorkCount() const
 { return impl_->deferredContextWorkCount(); }
 QString ArtifactIRenderer::deferredContextWorkDebugState() const
 { return impl_->deferredContextWorkDebugState(); }
 QString ArtifactIRenderer::lastPresentStatus() const { return impl_->lastPresentStatus(); }
 void ArtifactIRenderer::beginFrameCostCapture() { impl_->beginFrameCostCapture(); }
 void ArtifactIRenderer::endFrameCostCapture() { impl_->endFrameCostCapture(); }
 void ArtifactIRenderer::beginFrameGpuProfiling(quint64 executionId) { impl_->beginFrameGpuProfiling(executionId); }
 void ArtifactIRenderer::endFrameGpuProfiling() { impl_->endFrameGpuProfiling(); }
 ArtifactCore::RenderCostStats ArtifactIRenderer::frameCostStats() const { return impl_->frameCostStats(); }
 std::vector<ArtifactCore::FrameDebugPassRecord> ArtifactIRenderer::frameDebugPasses() const { return impl_->frameDebugPasses(); }
  double ArtifactIRenderer::lastFrameGpuTimeMs() const { return impl_->lastFrameGpuTimeMs(); }
  bool ArtifactIRenderer::beginGpuPassTiming(const char* passName) { return impl_->beginGpuPassTiming(passName); }
  void ArtifactIRenderer::endGpuPassTiming() { impl_->endGpuPassTiming(); }
  void ArtifactIRenderer::endGpuPassFrame(quint64 executionId) { impl_->endGpuPassFrame(executionId); }
  QString ArtifactIRenderer::gpuPassTimingDebugState() const { return impl_->gpuPassTimingDebugState(); }
 bool ArtifactIRenderer::hasFrameGpuTiming() const { return impl_->hasFrameGpuTiming(); }
 quint64 ArtifactIRenderer::lastFrameGpuTimingExecutionId() const { return impl_->lastFrameGpuTimingExecutionId(); }

QImage ArtifactIRenderer::readbackToImage() const { return impl_->readbackToImage(); }
QImage ArtifactIRenderer::readbackToImage(
    ArtifactCore::SurfaceChannelOrder channelOrder) const {
  return impl_->readbackToImage(channelOrder);
}
ArtifactCore::ImageF32x4_RGBA ArtifactIRenderer::readbackToImageF32() const {
  return impl_->readbackToImageF32();
}
QImage ArtifactIRenderer::readbackTextureViewToImage(
     Diligent::ITextureView* textureView) const
 {
  return impl_->readbackTextureViewToImage(
      textureView, ArtifactCore::SurfaceChannelOrder::RGBA);
 }
QImage ArtifactIRenderer::readbackTextureViewToImage(
     Diligent::ITextureView* textureView,
     ArtifactCore::SurfaceChannelOrder channelOrder) const
 {
  return impl_->readbackTextureViewToImage(textureView, channelOrder);
 }
 QImage ArtifactIRenderer::readbackDepthToImage() const { return impl_->readbackDepthToImage(); }
 Diligent::ITextureView* ArtifactIRenderer::liveDepthStencilView() const
 {
  return impl_->activeDepthView();
 }
 Diligent::ITextureView* ArtifactIRenderer::liveDepthShaderResourceView() const
 {
  auto* dsv = impl_->activeDepthView();
  auto* texture = dsv ? dsv->GetTexture() : nullptr;
  if (!texture ||
      (texture->GetDesc().BindFlags & Diligent::BIND_SHADER_RESOURCE) == 0) {
   return nullptr;
  }
  if (texture == impl_->m_layerDepthTex.RawPtr()) {
   return impl_->m_layerDepthSRV;
  }
  return texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
 }
 bool ArtifactIRenderer::readbackTextureViewToImageAsync(
     Diligent::ITextureView* textureView,
     ReadbackCallback callback) const
 {
  return readbackTextureViewToImageAsync(
      textureView, ArtifactCore::SurfaceChannelOrder::RGBA,
      std::move(callback));
 }
 bool ArtifactIRenderer::readbackTextureViewToImageAsync(
     Diligent::ITextureView* textureView,
     ArtifactCore::SurfaceChannelOrder channelOrder,
     ReadbackCallback callback) const
 {
  return impl_->readbackTextureViewToImageAsync(
      textureView, channelOrder, std::move(callback));
 }
 bool ArtifactIRenderer::readbackTextureViewToBufferAsync(
     Diligent::ITextureView* textureView, ReadbackBufferCallback callback,
     bool allowColdAllocation) const
 {
  return readbackTextureViewToBufferAsync(
      textureView, ArtifactCore::SurfaceChannelOrder::RGBA,
      std::move(callback), allowColdAllocation);
 }
 bool ArtifactIRenderer::readbackTextureViewToBufferAsync(
     Diligent::ITextureView* textureView,
     ArtifactCore::SurfaceChannelOrder channelOrder,
     ReadbackBufferCallback callback,
     bool allowColdAllocation) const
 {
  return impl_->readbackTextureViewToImageAsync(
      textureView ? textureView : impl_->activeColorView(), channelOrder, {},
      std::move(callback), allowColdAllocation);
 }
 QImage ArtifactIRenderer::readbackChannelToImage(ChannelType channel) const
 {
  return impl_->readbackChannelToImage(channel);
 }
ArtifactCore::MultiChannelImage ArtifactIRenderer::readbackToMultiChannelImage() const
{
  const bool needRgba =
      impl_->isChannelEnabled(ChannelType::Red) ||
      impl_->isChannelEnabled(ChannelType::Green) ||
      impl_->isChannelEnabled(ChannelType::Blue) ||
      impl_->isChannelEnabled(ChannelType::Alpha);
  const bool needDepth = impl_->isChannelEnabled(ChannelType::Depth);
  const bool needEmission = impl_->isChannelEnabled(ChannelType::Emission);
  const bool needObjectId = impl_->isChannelEnabled(ChannelType::ObjectId);
  const bool needMaterialId = impl_->isChannelEnabled(ChannelType::MaterialId);
  const bool needAlbedo =
      impl_->isChannelEnabled(ChannelType::AlbedoR) ||
      impl_->isChannelEnabled(ChannelType::AlbedoG) ||
      impl_->isChannelEnabled(ChannelType::AlbedoB);
  const bool needNormal =
      impl_->isChannelEnabled(ChannelType::NormalX) ||
      impl_->isChannelEnabled(ChannelType::NormalY) ||
      impl_->isChannelEnabled(ChannelType::NormalZ);
  const bool needVelocity =
      impl_->isChannelEnabled(ChannelType::VelocityX) ||
      impl_->isChannelEnabled(ChannelType::VelocityY);
  const bool needPosition =
      impl_->isChannelEnabled(ChannelType::PositionX) ||
      impl_->isChannelEnabled(ChannelType::PositionY) ||
      impl_->isChannelEnabled(ChannelType::PositionZ);
  const bool needUv =
      impl_->isChannelEnabled(ChannelType::U) ||
      impl_->isChannelEnabled(ChannelType::V);

  struct FloatReadback {
    std::vector<float> rgba;
    int width = 0;
    int height = 0;
    bool valid() const {
      return width > 0 && height > 0 &&
          rgba.size() == static_cast<size_t>(width) * height * 4u;
    }
  };
  auto readFloat = [&](ITextureView* view,
                       ArtifactCore::SurfaceChannelOrder channelOrder) {
    FloatReadback result;
    if (!view) return result;
    impl_->readbackTextureViewToFloatBuffer(
        view, result.rgba, result.width, result.height);
    if (channelOrder == ArtifactCore::SurfaceChannelOrder::BGRA &&
        result.valid()) {
      ArtifactCore::Parallel::ForPixels(
          0, result.height, result.width, result.height, [&](int y) {
        float* row = result.rgba.data() +
            static_cast<size_t>(y) * static_cast<size_t>(result.width) * 4u;
        for (int x = 0; x < result.width; ++x) {
          std::swap(row[x * 4], row[x * 4 + 2]);
        }
      });
    }
    return result;
  };
  auto auxiliaryView = [&](ChannelType channel) -> ITextureView* {
    const auto index = static_cast<size_t>(channel);
    return index < impl_->m_auxiliaryChannelSources.size()
        ? impl_->m_auxiliaryChannelSources[index] : nullptr;
  };

  FloatReadback beauty;
  if (needRgba) {
    beauty = readFloat(impl_->activeColorView(),
                       ArtifactCore::SurfaceChannelOrder::BGRA);
  }
  FloatReadback emission;
  if (needEmission) {
    emission = readFloat(auxiliaryView(ChannelType::Emission),
                         ArtifactCore::SurfaceChannelOrder::RGBA);
  }
  FloatReadback objectId;
  if (needObjectId) {
    objectId = readFloat(auxiliaryView(ChannelType::ObjectId),
                         ArtifactCore::SurfaceChannelOrder::RGBA);
  }
  FloatReadback materialId;
  if (needMaterialId) {
    materialId = readFloat(auxiliaryView(ChannelType::MaterialId),
                           ArtifactCore::SurfaceChannelOrder::RGBA);
  }
  FloatReadback albedo;
  if (needAlbedo) {
    albedo = readFloat(auxiliaryView(ChannelType::AlbedoR),
                       ArtifactCore::SurfaceChannelOrder::BGRA);
  }
  FloatReadback normal;
  if (needNormal) {
    normal = readFloat(auxiliaryView(ChannelType::NormalX),
                       ArtifactCore::SurfaceChannelOrder::RGBA);
  }
  FloatReadback velocity;
  if (needVelocity) {
    velocity = readFloat(auxiliaryView(ChannelType::VelocityX),
                         ArtifactCore::SurfaceChannelOrder::RGBA);
  }
  FloatReadback position;
  if (needPosition) {
    position = readFloat(auxiliaryView(ChannelType::PositionX),
                         ArtifactCore::SurfaceChannelOrder::RGBA);
  }
  FloatReadback uv;
  if (needUv) {
    uv = readFloat(auxiliaryView(ChannelType::U),
                   ArtifactCore::SurfaceChannelOrder::RGBA);
  }

  std::vector<float> depthValues;
  int depthWidth = 0;
  int depthHeight = 0;
  if (needDepth) {
    impl_->readbackDepthToFloatBuffer(depthValues, depthWidth, depthHeight);
  }

  int width = 0;
  int height = 0;
  const auto adoptSize = [&](const FloatReadback& source) {
    if (width == 0 && source.valid()) {
      width = source.width;
      height = source.height;
    }
  };
  adoptSize(beauty);
  if (width == 0 && depthWidth > 0 && depthHeight > 0) {
    width = depthWidth;
    height = depthHeight;
  }
  adoptSize(emission);
  adoptSize(objectId);
  adoptSize(materialId);
  adoptSize(albedo);
  adoptSize(normal);
  adoptSize(velocity);
  adoptSize(position);
  adoptSize(uv);
  if (width <= 0 || height <= 0) return {};

  ArtifactCore::MultiChannelImage floatImage(width, height);
  constexpr std::array<ChannelType, 4> baseChannels = {
      ChannelType::Red, ChannelType::Green, ChannelType::Blue, ChannelType::Alpha};
  for (const ChannelType channel : baseChannels) {
    if (!impl_->isChannelEnabled(channel)) {
      floatImage.removeChannel(toCoreChannel(channel));
    }
  }
  const auto writeComponent = [&](ChannelType channel, const FloatReadback& source,
                                  int component, float scale = 1.0f,
                                  float bias = 0.0f) {
    if (!impl_->isChannelEnabled(channel) || !source.valid() ||
        source.width != width || source.height != height) return;
    const auto coreChannel = toCoreChannel(channel);
    if (!floatImage.hasChannel(coreChannel)) floatImage.addChannel(coreChannel);
    auto destination = floatImage.getChannel(coreChannel);
    if (!destination) return;
    float* destinationData = destination->data();
    if (!destinationData) return;
    ArtifactCore::Parallel::ForPixels(0, height, width, height, [&](int y) {
      const size_t rowStart = static_cast<size_t>(y) *
                              static_cast<size_t>(width);
      for (int x = 0; x < width; ++x) {
        const size_t pixel = rowStart + static_cast<size_t>(x);
        destinationData[pixel] =
            source.rgba[pixel * 4u + static_cast<size_t>(component)] * scale + bias;
      }
    });
  };

  writeComponent(ChannelType::Red, beauty, 0);
  writeComponent(ChannelType::Green, beauty, 1);
  writeComponent(ChannelType::Blue, beauty, 2);
  writeComponent(ChannelType::Alpha, beauty, 3);
  writeComponent(ChannelType::Emission, emission, 0);
  writeComponent(ChannelType::ObjectId, objectId, 0);
  writeComponent(ChannelType::MaterialId, materialId, 0);
  writeComponent(ChannelType::AlbedoR, albedo, 0);
  writeComponent(ChannelType::AlbedoG, albedo, 1);
  writeComponent(ChannelType::AlbedoB, albedo, 2);
  writeComponent(ChannelType::NormalX, normal, 0, 2.0f, -1.0f);
  writeComponent(ChannelType::NormalY, normal, 1, 2.0f, -1.0f);
  writeComponent(ChannelType::NormalZ, normal, 2, 2.0f, -1.0f);
  writeComponent(ChannelType::VelocityX, velocity, 0, 2.0f, -1.0f);
  writeComponent(ChannelType::VelocityY, velocity, 1, 2.0f, -1.0f);
  // Position/UV targets already hold raw values; no decode needed.
  writeComponent(ChannelType::PositionX, position, 0);
  writeComponent(ChannelType::PositionY, position, 1);
  writeComponent(ChannelType::PositionZ, position, 2);
  writeComponent(ChannelType::U, uv, 0);
  writeComponent(ChannelType::V, uv, 1);
  if (needDepth && depthWidth == width && depthHeight == height &&
      depthValues.size() == static_cast<size_t>(width) * height) {
    floatImage.addChannel(ArtifactCore::ChannelType::Depth);
    if (auto depth = floatImage.getChannel(ArtifactCore::ChannelType::Depth)) {
      std::memcpy(depth->data(), depthValues.data(),
                  depthValues.size() * sizeof(float));
    }
  }
  return floatImage;

#if 0 // Legacy QImage AOV conversion retained temporarily for reference.

  QImage rgba;
  if (needRgba) {
   const QImage color = impl_->readbackToImage();
   if (!color.isNull()) {
    rgba = (color.format() == QImage::Format_RGBA8888)
               ? color
               : color.convertToFormat(QImage::Format_RGBA8888);
   }
  }

  QImage depth;
  std::vector<float> depthValues;
  int depthWidth = 0;
  int depthHeight = 0;
  if (needDepth) {
   impl_->readbackDepthToFloatBuffer(depthValues, depthWidth, depthHeight);
   if (depthWidth > 0 && depthHeight > 0) {
    depth = QImage(depthWidth, depthHeight, QImage::Format_Grayscale8);
   }
  }

  QImage emission;
  if (needEmission) {
   emission = impl_->readbackChannelToImage(ChannelType::Emission);
  }
  QImage objectId;
  if (needObjectId) {
   objectId = impl_->readbackChannelToImage(ChannelType::ObjectId);
  }
  QImage materialId;
  if (needMaterialId) {
   materialId = impl_->readbackChannelToImage(ChannelType::MaterialId);
  }
  QImage albedo;
  if (needAlbedo) {
   const auto index = static_cast<size_t>(ChannelType::AlbedoR);
   if (index < impl_->m_auxiliaryChannelSources.size() &&
       impl_->m_auxiliaryChannelSources[index]) {
    albedo = impl_->readbackTextureViewToImage(
        impl_->m_auxiliaryChannelSources[index],
        ArtifactCore::SurfaceChannelOrder::RGBA);
   }
  }
  QImage normal;
  if (needNormal) {
   const auto index = static_cast<size_t>(ChannelType::NormalX);
   if (index < impl_->m_auxiliaryChannelSources.size() &&
       impl_->m_auxiliaryChannelSources[index]) {
    normal = impl_->readbackTextureViewToImage(
        impl_->m_auxiliaryChannelSources[index],
        ArtifactCore::SurfaceChannelOrder::RGBA);
   }
  }
  QImage velocity;
  if (needVelocity) {
   const auto index = static_cast<size_t>(ChannelType::VelocityX);
   if (index < impl_->m_auxiliaryChannelSources.size() &&
       impl_->m_auxiliaryChannelSources[index]) {
    velocity = impl_->readbackTextureViewToImage(
        impl_->m_auxiliaryChannelSources[index],
        ArtifactCore::SurfaceChannelOrder::RGBA);
   }
  }

  QSize imageSize;
  if (!rgba.isNull()) {
   imageSize = rgba.size();
  } else if (depthWidth > 0 && depthHeight > 0) {
   imageSize = QSize(depthWidth, depthHeight);
  } else if (!emission.isNull()) {
   imageSize = emission.size();
  } else if (!objectId.isNull()) {
   imageSize = objectId.size();
  } else if (!materialId.isNull()) {
   imageSize = materialId.size();
  } else if (!albedo.isNull()) {
   imageSize = albedo.size();
  } else if (!normal.isNull()) {
   imageSize = normal.size();
  } else if (!velocity.isNull()) {
   imageSize = velocity.size();
  } else {
   return {};
  }

  ArtifactCore::MultiChannelImage image(imageSize.width(), imageSize.height());
  constexpr std::array<ChannelType, 4> baseChannels = {
      ChannelType::Red, ChannelType::Green, ChannelType::Blue, ChannelType::Alpha};
  for (ChannelType baseChannel : baseChannels) {
   if (!impl_->isChannelEnabled(baseChannel)) {
    image.removeChannel(toCoreChannel(baseChannel));
   }
  }

  auto writeRgbaChannel = [&](ChannelType channelType, int offset) {
   if (!impl_->isChannelEnabled(channelType) || rgba.isNull() || rgba.size() != imageSize) {
    return;
   }
   const ArtifactCore::ChannelType type = toCoreChannel(channelType);
   auto outChannel = image.getChannel(type);
   if (!outChannel) {
    image.addChannel(type);
    outChannel = image.getChannel(type);
   }
   if (!outChannel) {
    return;
   }
   const auto* sourceBits = rgba.constBits();
   const int sourceStride = rgba.bytesPerLine();
   float* destination = outChannel->data();
   ArtifactCore::Parallel::ForPixels(0, rgba.height(), rgba.width(), rgba.height(), [&](int y) {
    const auto* src = sourceBits + y * sourceStride;
    auto* dst = destination + static_cast<size_t>(y) *
                              static_cast<size_t>(rgba.width());
    for (int x = 0; x < rgba.width(); ++x) {
     dst[x] = static_cast<float>(src[x * 4 + offset]) / 255.0f;
    }
   });
  };

  writeRgbaChannel(ChannelType::Red, 0);
  writeRgbaChannel(ChannelType::Green, 1);
  writeRgbaChannel(ChannelType::Blue, 2);
  writeRgbaChannel(ChannelType::Alpha, 3);

  if (needDepth && depthWidth == imageSize.width() && depthHeight == imageSize.height() &&
      !depthValues.empty()) {
   auto depthChannel = image.getChannel(ArtifactCore::ChannelType::Depth);
   if (!depthChannel) {
    image.addChannel(ArtifactCore::ChannelType::Depth);
    depthChannel = image.getChannel(ArtifactCore::ChannelType::Depth);
   }
   if (depthChannel) {
    std::memcpy(depthChannel->data(), depthValues.data(),
                depthValues.size() * sizeof(float));
   }
  }

  if (needEmission && !emission.isNull() && emission.size() == imageSize) {
   auto emissionChannel = image.getChannel(ArtifactCore::ChannelType::Emission);
   if (!emissionChannel) {
    image.addChannel(ArtifactCore::ChannelType::Emission);
    emissionChannel = image.getChannel(ArtifactCore::ChannelType::Emission);
   }
   if (emissionChannel) {
    const auto* sourceBits = emission.constBits();
    const int sourceStride = emission.bytesPerLine();
    float* destination = emissionChannel->data();
    ArtifactCore::Parallel::ForPixels(0, emission.height(), emission.width(), emission.height(), [&](int y) {
     const auto* src = sourceBits + y * sourceStride;
     auto* dst = destination +
                 static_cast<size_t>(y) * static_cast<size_t>(emission.width());
     for (int x = 0; x < emission.width(); ++x) {
      dst[x] = static_cast<float>(src[x]) / 255.0f;
     }
    });
   }
  }

  if (needAlbedo && !albedo.isNull() && albedo.size() == imageSize) {
   const QImage rgba = (albedo.format() == QImage::Format_RGBA8888)
                           ? albedo
                           : albedo.convertToFormat(QImage::Format_RGBA8888);
   auto writeAlbedoChannel = [&](ChannelType channelType, int offset) {
    if (!impl_->isChannelEnabled(channelType)) {
      return;
    }
    const ArtifactCore::ChannelType type = toCoreChannel(channelType);
    auto outChannel = image.getChannel(type);
    if (!outChannel) {
      image.addChannel(type);
      outChannel = image.getChannel(type);
    }
    if (!outChannel) {
      return;
    }
    const auto* sourceBits = rgba.constBits();
    const int sourceStride = rgba.bytesPerLine();
    float* destination = outChannel->data();
    ArtifactCore::Parallel::ForPixels(0, rgba.height(), rgba.width(), rgba.height(), [&](int y) {
      const auto* src = sourceBits + y * sourceStride;
      auto* dst = destination +
                  static_cast<size_t>(y) * static_cast<size_t>(rgba.width());
      for (int x = 0; x < rgba.width(); ++x) {
        dst[x] = static_cast<float>(src[x * 4 + offset]) / 255.0f;
      }
    });
   };
   writeAlbedoChannel(ChannelType::AlbedoR, 0);
   writeAlbedoChannel(ChannelType::AlbedoG, 1);
   writeAlbedoChannel(ChannelType::AlbedoB, 2);
  }

  if (needNormal && !normal.isNull() && normal.size() == imageSize) {
   const QImage rgba = (normal.format() == QImage::Format_RGBA8888)
                           ? normal
                           : normal.convertToFormat(QImage::Format_RGBA8888);
   auto writeNormalChannel = [&](ChannelType channelType, int offset) {
    if (!impl_->isChannelEnabled(channelType)) {
      return;
    }
    const ArtifactCore::ChannelType type = toCoreChannel(channelType);
    auto outChannel = image.getChannel(type);
    if (!outChannel) {
      image.addChannel(type);
      outChannel = image.getChannel(type);
    }
    if (!outChannel) {
      return;
    }
    const auto* sourceBits = rgba.constBits();
    const int sourceStride = rgba.bytesPerLine();
    float* destination = outChannel->data();
    ArtifactCore::Parallel::ForPixels(0, rgba.height(), rgba.width(), rgba.height(), [&](int y) {
      const auto* src = sourceBits + y * sourceStride;
      auto* dst = destination +
                  static_cast<size_t>(y) * static_cast<size_t>(rgba.width());
      for (int x = 0; x < rgba.width(); ++x) {
        const float encoded =
            static_cast<float>(src[x * 4 + offset]) / 255.0f;
        dst[x] = encoded * 2.0f - 1.0f;
      }
    });
   };
   writeNormalChannel(ChannelType::NormalX, 0);
   writeNormalChannel(ChannelType::NormalY, 1);
   writeNormalChannel(ChannelType::NormalZ, 2);
  }

  if (needVelocity && !velocity.isNull() && velocity.size() == imageSize) {
   const QImage rgba = (velocity.format() == QImage::Format_RGBA8888)
                           ? velocity
                           : velocity.convertToFormat(QImage::Format_RGBA8888);
   auto writeVelocityChannel = [&](ChannelType channelType, int offset) {
    if (!impl_->isChannelEnabled(channelType)) {
      return;
    }
    const ArtifactCore::ChannelType type = toCoreChannel(channelType);
    auto outChannel = image.getChannel(type);
    if (!outChannel) {
      image.addChannel(type);
      outChannel = image.getChannel(type);
    }
    if (!outChannel) {
      return;
    }
    const auto* sourceBits = rgba.constBits();
    const int sourceStride = rgba.bytesPerLine();
    float* destination = outChannel->data();
    ArtifactCore::Parallel::ForPixels(0, rgba.height(), rgba.width(), rgba.height(), [&](int y) {
      const auto* src = sourceBits + y * sourceStride;
      auto* dst = destination +
                  static_cast<size_t>(y) * static_cast<size_t>(rgba.width());
      for (int x = 0; x < rgba.width(); ++x) {
        const float encoded =
            static_cast<float>(src[x * 4 + offset]) / 255.0f;
        dst[x] = (encoded - 0.5f) * 2.0f;
      }
    });
   };
   writeVelocityChannel(ChannelType::VelocityX, 0);
   writeVelocityChannel(ChannelType::VelocityY, 1);
  }

  auto writeAuxGrayChannel = [&](const QImage& srcImage,
                                 ArtifactCore::ChannelType dstType) {
   if (srcImage.isNull() || srcImage.size() != imageSize) {
    return;
   }
   auto dstChannel = image.getChannel(dstType);
   if (!dstChannel) {
    image.addChannel(dstType);
    dstChannel = image.getChannel(dstType);
   }
   if (!dstChannel) {
    return;
   }
   const auto* sourceBits = srcImage.constBits();
   const int sourceStride = srcImage.bytesPerLine();
   float* destination = dstChannel->data();
   ArtifactCore::Parallel::ForPixels(0, srcImage.height(), srcImage.width(), srcImage.height(), [&](int y) {
    const auto* src = sourceBits + y * sourceStride;
    auto* dst = destination +
                static_cast<size_t>(y) * static_cast<size_t>(srcImage.width());
    for (int x = 0; x < srcImage.width(); ++x) {
      dst[x] = static_cast<float>(src[x]) / 255.0f;
    }
   });
  };

  if (needObjectId) {
   writeAuxGrayChannel(objectId, ArtifactCore::ChannelType::ObjectId);
  }
  if (needMaterialId) {
   writeAuxGrayChannel(materialId, ArtifactCore::ChannelType::MaterialId);
  }

  return image;
#endif
}

 bool ArtifactIRenderer::readbackToImageAsync(ReadbackCallback callback) const {
  return impl_->readbackToImageAsync(std::move(callback));
 }

 void ArtifactIRenderer::present()
 {
  impl_->present();
 }

void ArtifactIRenderer::setClearColor(const FloatColor& color) { impl_->setClearColor(color); }
void ArtifactIRenderer::setMultiChannelEnabled(bool enabled) { impl_->setMultiChannelEnabled(enabled); }
bool ArtifactIRenderer::isMultiChannelEnabled() const { return impl_->isMultiChannelEnabled(); }
void ArtifactIRenderer::setChannelEnabled(ArtifactIRenderer::ChannelType channel, bool enabled) { impl_->setChannelEnabled(channel, enabled); }
bool ArtifactIRenderer::isChannelEnabled(ArtifactIRenderer::ChannelType channel) const { return impl_->isChannelEnabled(channel); }
void ArtifactIRenderer::setAuxiliaryChannelSource(
    ArtifactIRenderer::ChannelType channel, Diligent::ITextureView* textureView) {
  impl_->setAuxiliaryChannelSource(channel, textureView);
}
void ArtifactIRenderer::setMeshEmissionOnlyPass(bool enabled) {
  impl_->setMeshEmissionOnlyPass(enabled);
}
bool ArtifactIRenderer::isMeshEmissionOnlyPass() const {
  return impl_->isMeshEmissionOnlyPass();
}
void ArtifactIRenderer::setMeshIdPass(ChannelType channel, float encodedId) {
  impl_->setMeshIdPass(channel, encodedId);
}
void ArtifactIRenderer::setMeshNormalOnlyPass(bool enabled) {
  impl_->setMeshNormalOnlyPass(enabled);
}
bool ArtifactIRenderer::isMeshNormalOnlyPass() const {
  return impl_->isMeshNormalOnlyPass();
}
void ArtifactIRenderer::setMeshVelocityOnlyPass(bool enabled) {
  impl_->setMeshVelocityOnlyPass(enabled);
}
bool ArtifactIRenderer::isMeshVelocityOnlyPass() const {
  return impl_->isMeshVelocityOnlyPass();
}
void ArtifactIRenderer::setMeshAlbedoOnlyPass(bool enabled) {
  impl_->setMeshAlbedoOnlyPass(enabled);
}
bool ArtifactIRenderer::isMeshAlbedoOnlyPass() const {
  return impl_->isMeshAlbedoOnlyPass();
}
void ArtifactIRenderer::setMeshPositionOnlyPass(bool enabled) {
  impl_->setMeshPositionOnlyPass(enabled);
}
bool ArtifactIRenderer::isMeshPositionOnlyPass() const {
  return impl_->isMeshPositionOnlyPass();
}
void ArtifactIRenderer::setMeshUvOnlyPass(bool enabled) {
  impl_->setMeshUvOnlyPass(enabled);
}
bool ArtifactIRenderer::isMeshUvOnlyPass() const {
  return impl_->isMeshUvOnlyPass();
}
void ArtifactIRenderer::setMeshViewportShadingMode(int mode) {
  impl_->setMeshViewportShadingMode(mode);
}
int ArtifactIRenderer::meshViewportShadingMode() const {
  return impl_->meshViewportShadingMode();
}
void ArtifactIRenderer::setMeshBackfaceCulling(bool enabled) {
  impl_->setMeshBackfaceCulling(enabled);
}
bool ArtifactIRenderer::isMeshBackfaceCulling() const {
  return impl_->isMeshBackfaceCulling();
}
  FloatColor ArtifactIRenderer::getClearColor() const { return impl_->getClearColor(); }
  void ArtifactIRenderer::setViewportSize(float w, float h) { impl_->setViewportSize(w, h); }
  void ArtifactIRenderer::setViewportRect(float w, float h) { impl_->setViewportRect(w, h); }
  void ArtifactIRenderer::setViewportRect(float x, float y, float w, float h,
                                          float renderTargetW, float renderTargetH) {
    impl_->setViewportRect(x, y, w, h, renderTargetW, renderTargetH);
  }
  void ArtifactIRenderer::unbindColorTargetsForCompute() { impl_->unbindColorTargetsForCompute(); }
  bool ArtifactIRenderer::prepareHeightFog()
  {
    auto dev = device();
    return dev && impl_->heightFogPass_.initialize(*dev);
  }
  bool ArtifactIRenderer::prepareLocalFog()
  {
    auto dev = device();
    return dev && impl_->localFogPass_.initialize(*dev, localFogShader, "LocalFogConstants", true);
  }
  bool ArtifactIRenderer::applySceneLocalFog(
      Diligent::ITextureView* colorSRV, Diligent::ITextureView* depthSRV,
      Diligent::ITextureView* outputUAV, const QMatrix4x4& view,
      const QMatrix4x4& projection, const QVector3D& minimum,
      const QVector3D& maximum, const QVector3D& tint, float density,
      float windSpeed, float timeSeconds, bool useSceneLight,
      ArtifactCore::SurfaceChannelOrder colorChannelOrder,
      bool outputStraightRgba)
  {
    auto dev = device();
    if (!dev || !colorSRV || density <= 0.f || !std::isfinite(timeSeconds))
      return false;
    if (colorChannelOrder != ArtifactCore::SurfaceChannelOrder::RGBA &&
        colorChannelOrder != ArtifactCore::SurfaceChannelOrder::BGRA)
      return false;
    const auto& ndc = dev->GetDeviceInfo().NDC;
    LocalFogConstants params{};
    float maximumRayOriginOffset = 0.f;
    if (!setLocalFogCamera(params, view, projection, ndc, 1.f,
                           maximumRayOriginOffset))
      return false;
    const auto& target = colorSRV->GetTexture()->GetDesc();
    params.w = target.Width;
    params.h = target.Height;
    params.mode = windSpeed == 0.f ? 0u : 1u;
    params.time = timeSeconds;
    params.premultiplied = 1;
    params.outputStraightRgba = outputStraightRgba ? 1u : 0u;
    params.sampleCount = 128;
    params.extinctionAtFullDensity = density;
    params.windSpeed = windSpeed;
    float farthestAxis[3]{};
    for (int axis = 0; axis < 3; ++axis) {
      params.volumeLow[axis] = minimum[axis];
      params.volumeHigh[axis] = maximum[axis];
      // Keep the tint in the same value order as the source/output textures;
      // the resource format name does not define their semantic channel order.
      params.fogTint[axis] = colorChannelOrder ==
              ArtifactCore::SurfaceChannelOrder::BGRA
          ? tint[2 - axis]
          : tint[axis];
      farthestAxis[axis] = std::max(std::abs(minimum[axis] - params.cameraPosition[axis]),
                                   std::abs(maximum[axis] - params.cameraPosition[axis]));
    }
    params.rayLimit = std::hypot(farthestAxis[0], farthestAxis[1], farthestAxis[2]) +
                      maximumRayOriginOffset;
    if (!std::isfinite(params.rayLimit) || params.rayLimit <= 0.f)
      return false;

    Diligent::ITextureView* lightDepth = nullptr;
    if (useSceneLight && impl_->m_shadowLight) {
      QMatrix4x4 lightViewProjection;
      lightDepth = currentShadowMap(lightViewProjection);
      if (lightDepth) {
        const auto& light = *impl_->m_shadowLight;
        const auto color = light.color();
        const float intensity = std::max(0.f, light.intensity());
        params.mode = 4;
        params.beamTint[0] = color.x * intensity;
        params.beamTint[1] = color.y * intensity;
        params.beamTint[2] = color.z * intensity;
        std::memcpy(params.worldToLightClip, lightViewProjection.constData(),
                    sizeof(params.worldToLightClip));
        params.lightClipToTexture[0] = 0.5f;
        params.lightClipToTexture[1] = ndc.YtoVScale;
        params.lightClipToTexture[2] = ndc.ZtoDepthScale;
        params.lightClipToTexture[3] = ndc.GetZtoDepthBias();
      }
    }
    return applyLocalFog(colorSRV, depthSRV, outputUAV, lightDepth, params);
  }
  bool ArtifactIRenderer::applyLocalFog(
      Diligent::ITextureView* colorSRV, Diligent::ITextureView* depthSRV,
      Diligent::ITextureView* outputUAV, Diligent::ITextureView* lightDepthSRV,
      const LocalFogConstants& params)
  {
    using namespace Diligent;
    auto context = immediateContext();
    if (!context || !colorSRV || !depthSRV || !outputUAV ||
        params.useDeviceDepth != 1 || params.mode > 4 ||
        (params.mode >= 3 && !lightDepthSRV))
      return false;
    // The shader reads light depth only in shadowed mode. Bind the camera
    // depth to the unused slot in other modes to keep the descriptor valid.
    if (!lightDepthSRV)
      lightDepthSRV = depthSRV;
    const auto linearFloat = [](TEXTURE_FORMAT format) {
      return format == TEX_FORMAT_RGBA16_FLOAT || format == TEX_FORMAT_RGBA32_FLOAT;
    };
    if (!linearFloat(colorSRV->GetDesc().Format) || !linearFloat(outputUAV->GetDesc().Format) ||
        colorSRV->GetDesc().ViewType != TEXTURE_VIEW_SHADER_RESOURCE ||
        depthSRV->GetDesc().ViewType != TEXTURE_VIEW_SHADER_RESOURCE ||
        depthSRV->GetDesc().Format != TEX_FORMAT_R32_FLOAT ||
        lightDepthSRV->GetDesc().ViewType != TEXTURE_VIEW_SHADER_RESOURCE ||
        lightDepthSRV->GetDesc().Format != TEX_FORMAT_R32_FLOAT ||
        outputUAV->GetDesc().ViewType != TEXTURE_VIEW_UNORDERED_ACCESS)
      return false;
    impl_->unbindColorTargetsForCompute();
    return impl_->localFogPass_.dispatch(*context, *colorSRV, *depthSRV, *outputUAV,
                                        params, lightDepthSRV);
  }
  bool ArtifactIRenderer::applyHeightFog(
      Diligent::ITextureView* colorSRV, Diligent::ITextureView* depthSRV,
      Diligent::ITextureView* outputUAV, const QMatrix4x4& view,
      const QMatrix4x4& projection, const QVector3D& fogColor, float extinctionAtGround,
      float heightFalloff, float groundHeight, float clearDepth, bool premultiplied)
  {
    using namespace Diligent;
    if (!colorSRV || !depthSRV || !outputUAV || !std::isfinite(extinctionAtGround) ||
        !std::isfinite(heightFalloff) || !std::isfinite(groundHeight) ||
        !std::isfinite(clearDepth) || extinctionAtGround < 0.f || heightFalloff < 0.f ||
        clearDepth < 0.f || clearDepth > 1.f || !std::isfinite(fogColor.x()) ||
        !std::isfinite(fogColor.y()) || !std::isfinite(fogColor.z()))
      return false;
    const auto linearFloat = [](TEXTURE_FORMAT format) {
      return format == TEX_FORMAT_RGBA16_FLOAT || format == TEX_FORMAT_RGBA32_FLOAT;
    };
    if (!linearFloat(colorSRV->GetDesc().Format) || !linearFloat(outputUAV->GetDesc().Format) ||
        colorSRV->GetDesc().ViewType != TEXTURE_VIEW_SHADER_RESOURCE ||
        depthSRV->GetDesc().ViewType != TEXTURE_VIEW_SHADER_RESOURCE ||
        depthSRV->GetDesc().Format != TEX_FORMAT_R32_FLOAT ||
        outputUAV->GetDesc().ViewType != TEXTURE_VIEW_UNORDERED_ACCESS)
      return false;
    auto dev = device();
    auto context = immediateContext();
    if (!dev || !context)
      return false;
    HeightFogDeviceDepthConstants params{};
    if (!setHeightFogPerspectiveCamera(params, view, projection, dev->GetDeviceInfo().NDC))
      return false;
    const auto& desc = outputUAV->GetTexture()->GetDesc();
    params.w = desc.Width;
    params.h = desc.Height;
    params.extinction = extinctionAtGround;
    params.fog[0] = fogColor.x();
    params.fog[1] = fogColor.y();
    params.fog[2] = fogColor.z();
    params.falloff = heightFalloff;
    params.ground = groundHeight;
    params.clearDepth = clearDepth;
    params.premultiplied = premultiplied ? 1u : 0u;
    impl_->unbindColorTargetsForCompute();
    return impl_->heightFogPass_.dispatch(*context, *colorSRV, *depthSRV, *outputUAV, params);
  }
  void ArtifactIRenderer::setDevicePixelRatio(float dpr) { impl_->primitiveRenderer_.setDevicePixelRatio(dpr); }
  void ArtifactIRenderer::setCanvasSize(float w, float h)        { impl_->setCanvasSize(w, h); }
 void ArtifactIRenderer::setPan(float x, float y)               { impl_->setPan(x, y); }
 void ArtifactIRenderer::getPan(float& x, float& y) const       { impl_->getPan(x, y); }
 void ArtifactIRenderer::setZoom(float zoom)                    { impl_->setZoom(zoom); }
 void ArtifactIRenderer::setRotation(float degrees)              { impl_->primitiveRenderer_.setRotation(degrees); }
 float ArtifactIRenderer::getRotation() const                    { return impl_->primitiveRenderer_.getRotation(); }
 float ArtifactIRenderer::getZoom() const                       { return impl_->getZoom(); }
 void ArtifactIRenderer::panBy(float dx, float dy)              { impl_->panBy(dx, dy); }
 void ArtifactIRenderer::resetView()                            { impl_->resetView(); }
 void ArtifactIRenderer::fitToViewport(float margin)            { impl_->fitToViewport(margin); }
 void ArtifactIRenderer::fillToViewport(float margin)            { impl_->fillToViewport(margin); }
 void ArtifactIRenderer::setViewMatrix(const QMatrix4x4& view)  { impl_->setViewMatrix(view); }
 void ArtifactIRenderer::setProjectionMatrix(const QMatrix4x4& proj) { impl_->setProjectionMatrix(proj); }
 void ArtifactIRenderer::setUseExternalMatrices(bool use)  { impl_->setUseExternalMatrices(use); }
void ArtifactIRenderer::setGizmoCameraMatrices(const QMatrix4x4& view, const QMatrix4x4& proj)
{ impl_->setGizmoCameraMatrices(view, proj); }
void ArtifactIRenderer::resetGizmoCameraMatrices()
{ impl_->resetGizmoCameraMatrices(); }
void ArtifactIRenderer::set3DCameraMatrices(const QMatrix4x4& view, const QMatrix4x4& proj)
 { impl_->set3DCameraMatrices(view, proj); }
void ArtifactIRenderer::setPrevious3DCameraMatrices(const QMatrix4x4& view,
                                                    const QMatrix4x4& proj)
 { impl_->setPrevious3DCameraMatrices(view, proj); }
void ArtifactIRenderer::reset3DCameraMatrices()
{ impl_->reset3DCameraMatrices(); }
void ArtifactIRenderer::setStereoCameraMatrices(const QMatrix4x4& leftView,
                                               const QMatrix4x4& rightView,
                                               const QMatrix4x4& proj)
{ impl_->setStereoCameraMatrices(leftView, rightView, proj); }
void ArtifactIRenderer::resetStereoCameraMatrices()
{ impl_->resetStereoCameraMatrices(); }
void ArtifactIRenderer::setSceneLights(const std::vector<ArtifactCore::Light>& lights)
{
 impl_->m_sceneLights = lights;
 // Bind any IES photometric LUTs the new light set references. Without this
 // the mesh renderers keep the previous binding (or none), and the Spot cone
 // would ignore the authored .ies profile.
 refreshIesLightProfiles();
 if (!impl_->rayTracingManager_) return;
 std::array<ArtifactCore::RTSceneLight, 8> rayTracingLights{};
 size_t count = 0;
 for (const auto& light : lights) {
  if (!light.enabled() || count >= rayTracingLights.size()) continue;
  auto& target = rayTracingLights[count++];
  const auto position = light.position();
  const auto direction = light.direction();
  const auto color = light.color();
  target.positionType[0] = position.x;
  target.positionType[1] = position.y;
  target.positionType[2] = position.z;
  target.positionType[3] = static_cast<float>(light.type());
  target.directionIntensity[0] = direction.x;
  target.directionIntensity[1] = direction.y;
  target.directionIntensity[2] = direction.z;
  target.directionIntensity[3] = std::max(light.intensity(), 0.0f);
  target.colorAttenuationConstant[0] = color.x;
  target.colorAttenuationConstant[1] = color.y;
  target.colorAttenuationConstant[2] = color.z;
  target.colorAttenuationConstant[3] = light.attenuationConstant();
  target.attenuationSpot[0] = light.attenuationLinear();
  target.attenuationSpot[1] = light.attenuationQuadratic();
  target.attenuationSpot[2] = std::cos(
      light.spotInnerCutoff().value * std::numbers::pi_v<float> / 180.0f);
  target.attenuationSpot[3] = std::cos(
      light.spotOuterCutoff().value * std::numbers::pi_v<float> / 180.0f);
  target.shadowParams[0] = light.castsShadows()
      ? std::clamp(light.shadowSoftness(), 0.0f, 2.0f) : -1.0f;
  target.shadowParams[1] = std::max(light.areaWidth().value, 0.0f);
  target.shadowParams[2] = std::max(light.areaHeight().value, 0.0f);
  target.shadowParams[3] = static_cast<float>(light.areaShape());
 }
 impl_->rayTracingManager_->setSceneLights(
     impl_->deviceManager_.immediateContext(), rayTracingLights.data(),
     static_cast<Uint32>(count));
}
void ArtifactIRenderer::setEnvironmentMap(const QString& path, float intensity)
{
 impl_->environmentMapPath_ = path.trimmed();
 impl_->environmentMapIntensity_ = std::isfinite(intensity) ? std::max(0.0f, intensity) : 0.0f;
 ArtifactCore::MeshRenderer* environmentSource = nullptr;
 for (auto &entry : impl_->meshRenderers_) {
  if (entry.second) {
   if (!environmentSource) {
    entry.second->setEnvironmentMap(impl_->environmentMapPath_,
                                    impl_->environmentMapIntensity_);
    environmentSource = entry.second.get();
   } else if (!impl_->environmentMapPath_.isEmpty()) {
    entry.second->shareEnvironmentMapsFrom(*environmentSource);
   } else {
    entry.second->setEnvironmentMap(QString(), 0.0f);
   }
  }
 }
}

void ArtifactIRenderer::setEnvironmentRotation(float degrees)
{
 if (!std::isfinite(degrees)) {
  degrees = 0.0f;
 }
 degrees = std::fmod(degrees, 360.0f);
 if (degrees < 0.0f) {
  degrees += 360.0f;
 }
 impl_->environmentMapRotation_ = degrees;
 for (auto &entry : impl_->meshRenderers_) {
  if (entry.second) {
   entry.second->setEnvironmentRotation(impl_->environmentMapRotation_);
  }
 }
}

void ArtifactIRenderer::setEnvironmentBackgroundVisible(bool visible)
{
 impl_->environmentMapBackgroundVisible_ = visible;
}

void ArtifactIRenderer::refreshIesLightProfiles()
{
  auto device = impl_->deviceManager_.device();
  if (!device) {
    return;
  }

  // Distinct profile paths in the current scene lights. Reuse the member
  // scratch so the per-frame fallback path performs no allocation.
  std::vector<QString>& wantedPaths = impl_->wantedIesPaths_;
  wantedPaths.clear();
  for (const auto& light : impl_->m_sceneLights) {
    const auto& path = light.iesProfilePath();
    if (path.empty()) {
      continue;
    }
    const QString key = QString::fromStdString(path);
    if (std::find(wantedPaths.begin(), wantedPaths.end(), key) ==
        wantedPaths.end()) {
      wantedPaths.push_back(key);
    }
  }

  // Fast path: nothing new to parse. Renderers created since the last call
  // are already served by meshRendererFor()'s rebind, so no work is needed.
  if (std::all_of(wantedPaths.begin(), wantedPaths.end(),
                  [this](const QString& key) {
                    return impl_->iesLuts_.find(key) != impl_->iesLuts_.end();
                  })) {
    return;
  }

  // Build any LUT that is not cached yet. Cached textures stay resident: a
  // light whose profile is cleared rewrites areaSize.w = 0 in setSceneLights,
  // so a stale binding is never sampled.
  for (const QString& key : wantedPaths) {
    auto it = impl_->iesLuts_.find(key);
    if (it == impl_->iesLuts_.end()) {
      it = impl_->iesLuts_.emplace(key, Impl::IesLutResources{}).first;
    }
    auto& lut = it->second;
    if (!lut.valid) {
      // Parsed at most once per distinct path; a failed profile leaves the
      // entry invalid so the registry fast path above stops retrying it.
      ArtifactCore::IESParser parser;
      const ArtifactCore::IESProfile profile =
          parser.parseFile(key.toStdString());
      if (!profile.isValid()) {
        // Warn once: an unreadable or malformed profile otherwise just looks
        // like "the light ignores my .ies file" with nothing in the log.
        qWarning().noquote()
            << QStringLiteral("[IES] Could not read photometric profile: %1")
                   .arg(key);
        continue;
      }
      ArtifactCore::IESLutTexture lutData;
      lutData.buildFromProfile(profile);
      if (lutData.data.empty()) {
        continue;
      }

      // The builder emits RGBA float32 with the profile already normalized to
      // 0..1 in R. Pack just that channel into an R32_FLOAT LUT so the shader
      // reads .r and a missing/unusable file costs nothing.
      const Uint32 width = static_cast<Uint32>(lutData.width);
      const Uint32 height = static_cast<Uint32>(lutData.height);
      const std::size_t pixelCount =
          static_cast<std::size_t>(width) * height;
      std::vector<float> samples(pixelCount);
      for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
        samples[pixel] = lutData.data[pixel * 4 + 0];
      }

      Diligent::TextureDesc desc;
      desc.Name = "IES LUT";
      desc.Type = RESOURCE_DIM_TEX_2D;
      desc.Width = width;
      desc.Height = height;
      desc.MipLevels = 1;
      desc.Format = TEX_FORMAT_R32_FLOAT;
      desc.Usage = USAGE_IMMUTABLE;
      desc.BindFlags = BIND_SHADER_RESOURCE;
      Diligent::TextureSubResData subResource;
      subResource.pData = samples.data();
      subResource.Stride = width * sizeof(float);
      Diligent::TextureData initData(&subResource, 1);
      device->CreateTexture(desc, &initData, &lut.texture);
      if (!lut.texture) {
        continue;
      }
      Diligent::TextureViewDesc viewDesc(
          "IES LUT SRV", TEXTURE_VIEW_SHADER_RESOURCE,
          RESOURCE_DIM_TEX_2D, TEX_FORMAT_R32_FLOAT);
      lut.texture->CreateView(viewDesc, &lut.srv);
      if (!lut.srv) {
        lut.texture.Release();
        continue;
      }
      lut.key = key.toStdString();
      lut.valid = true;
    }
  }
  // Bind every ready LUT to the mesh renderers. MeshRenderer resolves the
  // binding by profile path inside setSceneLights(), so this only has to
  // publish the SRVs; call order relative to setSceneLights() is irrelevant.
  impl_->rebindIesLuts();
}

Diligent::ITextureView *ArtifactIRenderer::environmentMapView() const
{
  // MeshRenderer owns the shared environment resources. Find the first
  // renderer that has completed environment loading; cache entries may be
  // created before their material/geometry path has been prepared.
  for (const auto &entry : impl_->meshRenderers_) {
    if (!entry.second) {
      continue;
    }
    if (!entry.second->hasEnvironmentMap()) {
      continue;
    }
    if (auto *view = entry.second->environmentMapView()) {
      return view;
    }
  }
  return nullptr;
}

void ArtifactIRenderer::drawEnvironmentSkybox()
{
  if (!impl_->environmentMapBackgroundVisible_) {
    return;
  }
  auto *environmentMap = environmentMapView();
  auto context = immediateContext();
  if (!environmentMap || !context) {
    return;
  }
  bool invertible = false;
  const QMatrix4x4 inverseViewProjection =
      (impl_->meshProjMatrix_ * impl_->meshViewMatrix_).inverted(&invertible);
  if (!invertible) {
    return;
  }
  impl_->submitQueuedDraws(context.RawPtr());
  impl_->shaderManager_.drawSkybox(context.RawPtr(), environmentMap,
                                   inverseViewProjection.constData(),
                                   impl_->environmentMapIntensity_,
                                   impl_->environmentMapRotation_ *
                                       std::numbers::pi_v<float> / 180.0f);
}
const std::vector<ArtifactCore::Light>& ArtifactIRenderer::getSceneLights() const
{ return impl_->m_sceneLights; }
void ArtifactIRenderer::beginShadowMapFrame(
    const QMatrix4x4& lightViewProjection,
    const ArtifactCore::Light* shadowLight, bool collectFogCasters)
{ impl_->beginShadowMapFrame(lightViewProjection, shadowLight, collectFogCasters); }
void ArtifactIRenderer::renderShadowMapFrame()
{ impl_->renderShadowMapFrame(); }
Diligent::ITextureView* ArtifactIRenderer::currentShadowMap(
    QMatrix4x4& lightViewProjection) const
{
  if (!impl_->m_shadowMapProducedThisFrame || !impl_->m_shadowMapSRV)
    return nullptr;
  lightViewProjection = impl_->m_shadowLightViewProjection;
  return impl_->m_shadowMapSRV.RawPtr();
}

 QMatrix4x4 ArtifactIRenderer::getViewMatrix() const { return impl_->primitiveRenderer_.getViewMatrix(); }
 QMatrix4x4 ArtifactIRenderer::getProjectionMatrix() const { return impl_->primitiveRenderer_.getProjectionMatrix(); }

 void ArtifactIRenderer::zoomAroundViewportPoint(Artifact::Detail::float2 pos, float newZoom)
 { impl_->zoomAroundViewportPoint(pos, newZoom); }
 Artifact::Detail::float2 ArtifactIRenderer::canvasToViewport(Artifact::Detail::float2 pos) const
 { return impl_->canvasToViewport(pos); }
 Artifact::Detail::float2 ArtifactIRenderer::viewportToCanvas(Artifact::Detail::float2 pos) const
 { return impl_->viewportToCanvas(pos); }

 // LOD Implementation
 void ArtifactIRenderer::setDetailLevel(LODManager::DetailLevel lod)
 { impl_->setDetailLevel(lod); }
 LODManager::DetailLevel ArtifactIRenderer::detailLevel() const
 { return impl_->detailLevel(); }

 void ArtifactIRenderer::drawRectOutline(float x, float y, float w, float h, const FloatColor& color)
 { impl_->drawRectOutline(x, y, w, h, color); }
 void ArtifactIRenderer::drawRectOutline(Detail::float2 pos, Detail::float2 size, const FloatColor& color)
 { impl_->drawRectOutline(toDiligentFloat2(pos), toDiligentFloat2(size), color); }
 void ArtifactIRenderer::drawDashedRectOutline(float x, float y, float w, float h,
                                              const FloatColor& color, float thickness,
                                              float dashLength, float gapLength)
 { impl_->drawDashedRectOutline(x, y, w, h, color, thickness, dashLength, gapLength); }
 void ArtifactIRenderer::drawDashedRectOutline(Detail::float2 pos, Detail::float2 size,
                                              const FloatColor& color, float thickness,
                                              float dashLength, float gapLength)
 { impl_->drawDashedRectOutline(toDiligentFloat2(pos), toDiligentFloat2(size), color, thickness, dashLength, gapLength); }
 void ArtifactIRenderer::drawOverlayPanel(float x, float y, float w, float h,
                                         const FloatColor& fillColor,
                                         const FloatColor& outlineColor,
                                         float opacity)
 { impl_->drawOverlayPanel(x, y, w, h, fillColor, outlineColor, opacity); }
 void ArtifactIRenderer::drawOverlayPanel(Detail::float2 pos, Detail::float2 size,
                                         const FloatColor& fillColor,
                                         const FloatColor& outlineColor,
                                         float opacity)
 { impl_->drawOverlayPanel(toDiligentFloat2(pos), toDiligentFloat2(size), fillColor, outlineColor, opacity); }
 void ArtifactIRenderer::drawRoundedPanel(float x, float y, float w, float h, float radius,
                                          const FloatColor& fillColor,
                                          const FloatColor& outlineColor,
                                          float opacity,
                                          float outlineThickness)
 { impl_->drawRoundedPanel(x, y, w, h, radius, fillColor, outlineColor, opacity, outlineThickness); }
 void ArtifactIRenderer::drawRoundedPanel(Detail::float2 pos, Detail::float2 size, float radius,
                                          const FloatColor& fillColor,
                                          const FloatColor& outlineColor,
                                          float opacity,
                                          float outlineThickness)
 { impl_->drawRoundedPanel(toDiligentFloat2(pos), toDiligentFloat2(size), radius, fillColor, outlineColor, opacity, outlineThickness); }
 void ArtifactIRenderer::drawSolidLine(Artifact::Detail::float2 start, Artifact::Detail::float2 end,
                                       const FloatColor& color, float thickness)
 { impl_->drawSolidLine(start, end, color, thickness); }
 void ArtifactIRenderer::drawArcLocal(Detail::float2 center, float radius,
                                      float startAngleDeg, float endAngleDeg,
                                      float thickness, const FloatColor& color)
 { impl_->primitiveRenderer_.drawArcLocal(toDiligentFloat2(center), radius,
                                          startAngleDeg, endAngleDeg,
                                          thickness, color); }
 void ArtifactIRenderer::drawPolyline(const std::vector<Detail::float2>& points,
                                      const FloatColor& color, float thickness)
 {
   if (points.size() < 257 || thickness <= 0.0f) {
     impl_->drawPolyline(points, color, thickness);
     return;
   }
   const std::size_t segmentCount = points.size() - 1;
   if (!impl_->parallelGeometryRecordingReady_ ||
       segmentCount > Impl::kParallelGeometryMaxPackets) {
     impl_->drawPolyline(points, color, thickness);
     return;
   }
   const std::size_t workerCount = std::min<std::size_t>(
       impl_->parallelGeometryWorkerCount_, segmentCount);
   if (workerCount < 2) {
     impl_->drawPolyline(points, color, thickness);
     return;
   }
   const std::size_t perWorkerCapacity =
       segmentCount / workerCount + (segmentCount % workerCount != 0);
   if (perWorkerCapacity > Impl::kParallelGeometryPacketsPerWorker) {
     impl_->drawPolyline(points, color, thickness);
     return;
   }

   const auto viewport = impl_->primitiveRenderer_.getZoom();
   float panX = 0.0f;
   float panY = 0.0f;
   impl_->primitiveRenderer_.getPan(panX, panY);
   const float zoom = std::max(viewport, 0.001f);
   const float effectiveThickness = std::max(thickness, 1.0f / zoom);
   const float screenWidth = impl_->m_viewportWidth;
   const float screenHeight = impl_->m_viewportHeight;
   const float4 packetColor{color.r(), color.g(), color.b(), color.a()};
   const std::size_t workItems = segmentCount >
           std::numeric_limits<std::size_t>::max() / 16u
       ? std::numeric_limits<std::size_t>::max()
       : segmentCount * 16u;
   const bool recorded = recordParallelCommands(
       impl_->parallelGeometryBuffers_, workerCount, perWorkerCapacity,
       workItems,
       [&](const std::size_t workerIndex, const std::size_t workerTotal,
           RenderCommandBufferPool::WorkerBufferLease& lease) {
         const std::size_t baseCount = segmentCount / workerTotal;
         const std::size_t remainder = segmentCount % workerTotal;
         const std::size_t first = workerIndex * baseCount +
                                   std::min(workerIndex, remainder);
         const std::size_t last = first + baseCount +
                                  (workerIndex < remainder ? 1u : 0u);
         for (std::size_t index = first; index < last; ++index) {
           const auto p1 = points[index];
           const auto p2 = points[index + 1];
           const float dx = p2.x - p1.x;
           const float dy = p2.y - p1.y;
           const float length = std::sqrt(dx * dx + dy * dy);
           if (length < 1.0e-5f) continue;
           const float half = effectiveThickness * 0.5f;
           const float nx = -dy / length * half;
           const float ny = dx / length * half;

           QuadPkt packet;
           packet.xform.offset = {panX, panY};
           packet.xform.scale = {zoom, zoom};
           packet.xform.screenSize = {screenWidth, screenHeight};
           packet.p0 = {p1.x + nx, p1.y + ny};
           packet.p1 = {p1.x - nx, p1.y - ny};
           packet.p2 = {p2.x + nx, p2.y + ny};
           packet.p3 = {p2.x - nx, p2.y - ny};
           packet.color = packetColor;
           if (!lease.tryAppend(std::move(packet))) return false;
         }
         return true;
       });
   if (!recorded) {
     (void)impl_->parallelGeometryBuffers_.reset();
     impl_->drawPolyline(points, color, thickness);
   }
 }
  void ArtifactIRenderer::drawStyledPolyline(
      const std::vector<Detail::float2>& points, const PolylineStyle& style,
      const FloatColor& color)
  {
    if (points.size() < 2 || style.thickness <= 0.0f) return;
    const std::size_t segmentCount = style.closed ? points.size() : points.size() - 1;
    const auto pointAt = [&points](std::size_t index) {
      return points[index % points.size()];
    };
    // Along-path parameter for gradient strokes: cumulative lengths.
    std::vector<float> segStart;
    float totalLen = 0.0f;
    if (style.gradientEnabled) {
      segStart.reserve(segmentCount + 1);
      segStart.push_back(0.0f);
      for (std::size_t i = 0; i < segmentCount; ++i) {
        const Detail::float2 p0 = pointAt(i);
        const Detail::float2 p1 = pointAt(i + 1);
        const float dx = p1.x - p0.x;
        const float dy = p1.y - p0.y;
        totalLen += std::sqrt(dx * dx + dy * dy);
        segStart.push_back(totalLen);
      }
    }
    const auto colorAt = [&](float t) -> FloatColor {
      if (!style.gradientEnabled) {
        return color;
      }
      const float clamped = std::clamp(t, 0.0f, 1.0f);
      return FloatColor(
          style.gradientStart.r() + (style.gradientEnd.r() - style.gradientStart.r()) * clamped,
          style.gradientStart.g() + (style.gradientEnd.g() - style.gradientStart.g()) * clamped,
          style.gradientStart.b() + (style.gradientEnd.b() - style.gradientStart.b()) * clamped,
          style.gradientStart.a() + (style.gradientEnd.a() - style.gradientStart.a()) * clamped);
    };
    std::vector<float> dashPattern;
    for (const float value : style.dashPattern) {
      if (std::isfinite(value) && value > 0.001f) dashPattern.push_back(value);
    }
    if (dashPattern.size() % 2 == 1) {
      dashPattern.insert(dashPattern.end(), dashPattern.begin(), dashPattern.end());
    }
    std::size_t dashIndex = 0;
    float dashRemaining = dashPattern.empty() ? 0.0f : dashPattern.front();
    bool drawingDash = true;
    bool dashRunStart = true;
    if (!dashPattern.empty()) {
      float cycle = 0.0f;
      for (const float value : dashPattern) cycle += value;
      float off = 0.0f;
      if (cycle > 0.0f && std::isfinite(style.dashOffset)) {
        off = std::fmod(style.dashOffset, cycle);
        if (off < 0.0f) off += cycle;
      }
      if (off > 0.0001f) dashRunStart = false;
      float rest = off;
      while (rest > 0.0001f) {
        const float step = std::min(rest, dashRemaining);
        dashRemaining -= step;
        rest -= step;
        if (dashRemaining <= 0.0001f) {
          dashIndex = (dashIndex + 1) % dashPattern.size();
          dashRemaining = dashPattern[dashIndex];
          drawingDash = !drawingDash;
        }
      }
    }
    bool parallelSegmentsRecorded = false;
    if (dashPattern.empty() && segmentCount >= 256) {
      const std::size_t workerCount = std::min<std::size_t>(
          impl_->parallelGeometryWorkerCount_, segmentCount);
      if (workerCount > 1) {
        const std::size_t perWorkerCapacity =
            segmentCount / workerCount + (segmentCount % workerCount != 0);
        if (impl_->parallelGeometryRecordingReady_ &&
            segmentCount <= Impl::kParallelGeometryMaxPackets &&
            perWorkerCapacity <= Impl::kParallelGeometryPacketsPerWorker) {
            float panX = 0.0f;
            float panY = 0.0f;
            impl_->primitiveRenderer_.getPan(panX, panY);
            const float zoom = std::max(
                impl_->primitiveRenderer_.getZoom(), 0.001f);
            const float effectiveThickness =
                std::max(style.thickness, 1.0f / zoom);
            const float screenWidth = impl_->m_viewportWidth;
            const float screenHeight = impl_->m_viewportHeight;
            const std::size_t estimatedWorkItems = segmentCount >
                    std::numeric_limits<std::size_t>::max() / 16u
                ? std::numeric_limits<std::size_t>::max()
                : segmentCount * 16u;
            parallelSegmentsRecorded = recordParallelCommands(
                impl_->parallelGeometryBuffers_, workerCount,
                perWorkerCapacity, estimatedWorkItems,
                [&](const std::size_t workerIndex,
                    const std::size_t workerTotal,
                    RenderCommandBufferPool::WorkerBufferLease& lease) {
                  const std::size_t baseCount = segmentCount / workerTotal;
                  const std::size_t remainder = segmentCount % workerTotal;
                  const std::size_t first = workerIndex * baseCount +
                                            std::min(workerIndex, remainder);
                  const std::size_t last = first + baseCount +
                      (workerIndex < remainder ? 1u : 0u);
                  for (std::size_t index = first; index < last; ++index) {
                    Detail::float2 p0 = pointAt(index);
                    Detail::float2 p1 = pointAt(index + 1);
                    const float dx = p1.x - p0.x;
                    const float dy = p1.y - p0.y;
                    const float length = std::sqrt(dx * dx + dy * dy);
                    if (length <= 0.001f) continue;
                    const float nx = dx / length;
                    const float ny = dy / length;
                    if (!style.closed && style.cap == PolylineCap::Square &&
                        (index == 0 || index + 1 == segmentCount)) {
                      if (index == 0) {
                        p0.x -= nx * style.thickness * 0.5f;
                        p0.y -= ny * style.thickness * 0.5f;
                      }
                      if (index + 1 == segmentCount) {
                        p1.x += nx * style.thickness * 0.5f;
                        p1.y += ny * style.thickness * 0.5f;
                      }
                    }
                    const float midT =
                        style.gradientEnabled && totalLen > 0.0f
                        ? (segStart[index] + segStart[index + 1]) *
                              0.5f / totalLen
                        : 0.0f;
                    const FloatColor segmentColor = colorAt(midT);
                    const float lineX = p1.x - p0.x;
                    const float lineY = p1.y - p0.y;
                    const float lineLength =
                        std::sqrt(lineX * lineX + lineY * lineY);
                    if (lineLength < 1.0e-5f) continue;
                    const float half = effectiveThickness * 0.5f;
                    const float normalX = -lineY / lineLength * half;
                    const float normalY = lineX / lineLength * half;
                    QuadPkt packet;
                    packet.xform.offset = {panX, panY};
                    packet.xform.scale = {zoom, zoom};
                    packet.xform.screenSize = {screenWidth, screenHeight};
                    packet.p0 = {p0.x + normalX, p0.y + normalY};
                    packet.p1 = {p0.x - normalX, p0.y - normalY};
                    packet.p2 = {p1.x + normalX, p1.y + normalY};
                    packet.p3 = {p1.x - normalX, p1.y - normalY};
                    packet.color = {segmentColor.r(), segmentColor.g(),
                                    segmentColor.b(), segmentColor.a()};
                    if (!lease.tryAppend(std::move(packet))) return false;
                  }
                  return true;
                });
        }
      }
    }
    if (!parallelSegmentsRecorded && dashPattern.empty() &&
        segmentCount >= 256) {
      (void)impl_->parallelGeometryBuffers_.reset();
    }
   if (!parallelSegmentsRecorded) for (std::size_t i = 0; i < segmentCount; ++i) {
     Detail::float2 p0 = pointAt(i);
     Detail::float2 p1 = pointAt(i + 1);
     const float dx = p1.x - p0.x;
     const float dy = p1.y - p0.y;
     const float length = std::sqrt(dx * dx + dy * dy);
     if (length <= 0.001f) continue;
     const float nx = dx / length;
     const float ny = dy / length;
     if (dashPattern.empty() && !style.closed && style.cap == PolylineCap::Square &&
         (i == 0 || i + 1 == segmentCount)) {
       if (i == 0) { p0.x -= nx * style.thickness * 0.5f; p0.y -= ny * style.thickness * 0.5f; }
       if (i + 1 == segmentCount) { p1.x += nx * style.thickness * 0.5f; p1.y += ny * style.thickness * 0.5f; }
     }
      if (dashPattern.empty()) {
        const float midT = (style.gradientEnabled && totalLen > 0.0f)
            ? (segStart[i] + segStart[i + 1]) * 0.5f / totalLen
            : 0.0f;
        impl_->primitiveRenderer_.drawThickLineLocal(toDiligentFloat2(p0),
                                                     toDiligentFloat2(p1),
                                                     style.thickness, colorAt(midT));
        continue;
      }
     const float drawLength = std::sqrt((p1.x - p0.x) * (p1.x - p0.x) +
                                        (p1.y - p0.y) * (p1.y - p0.y));
     float consumed = 0.0f;
     while (consumed < drawLength - 0.001f) {
       const float step = std::min(dashRemaining, drawLength - consumed);
       const bool reachesPatternBoundary =
           step >= dashRemaining - 0.001f;
       const bool dashRunEnd = drawingDash &&
           (reachesPatternBoundary ||
            (!style.closed && i + 1 == segmentCount &&
             consumed + step >= drawLength - 0.001f));
        if (drawingDash && step > 0.0f) {
        const float t0 = consumed / drawLength;
        const float t1 = (consumed + step) / drawLength;
        const float midT = (style.gradientEnabled && totalLen > 0.0f)
            ? (segStart[i] + consumed + step * 0.5f) / totalLen
            : 0.0f;
        const FloatColor dashColor = colorAt(midT);
          Detail::float2 dashP0{p0.x + (p1.x - p0.x) * t0,
                                p0.y + (p1.y - p0.y) * t0};
          Detail::float2 dashP1{p0.x + (p1.x - p0.x) * t1,
                                p0.y + (p1.y - p0.y) * t1};
         if (style.cap == PolylineCap::Square) {
           if (dashRunStart) {
             dashP0.x -= nx * style.thickness * 0.5f;
             dashP0.y -= ny * style.thickness * 0.5f;
           }
           if (dashRunEnd) {
             dashP1.x += nx * style.thickness * 0.5f;
             dashP1.y += ny * style.thickness * 0.5f;
           }
         }
          impl_->primitiveRenderer_.drawThickLineLocal(
              toDiligentFloat2(dashP0), toDiligentFloat2(dashP1),
              style.thickness, dashColor);
          if (style.cap == PolylineCap::Round) {
            if (dashRunStart) {
              impl_->primitiveRenderer_.drawSolidCircle(
                  dashP0.x, dashP0.y, style.thickness * 0.5f, dashColor);
            }
            if (dashRunEnd) {
              impl_->primitiveRenderer_.drawSolidCircle(
                  dashP1.x, dashP1.y, style.thickness * 0.5f, dashColor);
            }
          }
       }
       consumed += step;
       dashRemaining -= step;
       if (reachesPatternBoundary) {
         dashIndex = (dashIndex + 1) % dashPattern.size();
         dashRemaining = dashPattern[dashIndex];
         drawingDash = !drawingDash;
         dashRunStart = drawingDash;
       } else {
         dashRunStart = false;
       }
      }
   }
   if (dashPattern.empty() &&
       (style.join == PolylineJoin::Miter || style.join == PolylineJoin::Bevel)) {
     const float halfThickness = style.thickness * 0.5f;
     const std::size_t first = style.closed ? 0 : 1;
     const std::size_t last = style.closed ? points.size() : points.size() - 1;
      for (std::size_t i = first; i < last; ++i) {
        const auto previous = pointAt(i + points.size() - 1);
        const auto current = pointAt(i);
        const auto next = pointAt(i + 1);
        const float jointT = (style.gradientEnabled && totalLen > 0.0f &&
                              i < segStart.size())
            ? segStart[i] / totalLen
            : 0.0f;
        const FloatColor jointColor = colorAt(jointT);
       const float ax = current.x - previous.x;
       const float ay = current.y - previous.y;
       const float bx = next.x - current.x;
       const float by = next.y - current.y;
       const float aLength = std::sqrt(ax * ax + ay * ay);
       const float bLength = std::sqrt(bx * bx + by * by);
       if (aLength <= 0.001f || bLength <= 0.001f) continue;
       const float adx = ax / aLength;
       const float ady = ay / aLength;
       const float bdx = bx / bLength;
       const float bdy = by / bLength;
       const float turn = adx * bdy - ady * bdx;
       if (std::abs(turn) <= 0.001f) continue;
       const float side = turn > 0.0f ? -1.0f : 1.0f;
       const Detail::float2 a{current.x + (-ady * side) * halfThickness,
                              current.y + (adx * side) * halfThickness};
       const Detail::float2 b{current.x + (-bdy * side) * halfThickness,
                              current.y + (bdx * side) * halfThickness};
       if (style.join == PolylineJoin::Bevel) {
          impl_->primitiveRenderer_.drawSolidTriangleLocal(
              toDiligentFloat2(a), toDiligentFloat2(current),
              toDiligentFloat2(b), jointColor);
          continue;
       }
       const float denominator = adx * bdy - ady * bdx;
       if (std::abs(denominator) <= 0.001f) continue;
       const float t = ((b.x - a.x) * bdy - (b.y - a.y) * bdx) / denominator;
       const Detail::float2 miter{a.x + adx * t, a.y + ady * t};
       const float mx = miter.x - current.x;
       const float my = miter.y - current.y;
        if (mx * mx + my * my > style.thickness * style.thickness * 16.0f) {
          impl_->primitiveRenderer_.drawSolidTriangleLocal(
              toDiligentFloat2(a), toDiligentFloat2(current),
              toDiligentFloat2(b), jointColor);
        } else {
          impl_->primitiveRenderer_.drawSolidTriangleLocal(
              toDiligentFloat2(a), toDiligentFloat2(miter),
              toDiligentFloat2(b), jointColor);
        }
     }
   }
   if (dashPattern.empty() && style.join == PolylineJoin::Round) {
     const std::size_t first = style.closed ? 0 : 1;
     const std::size_t last = style.closed ? points.size() : points.size() - 1;
      for (std::size_t i = first; i < last; ++i) {
        const auto p = pointAt(i);
        const float roundT = (style.gradientEnabled && totalLen > 0.0f &&
                              i < segStart.size())
            ? segStart[i] / totalLen
            : 0.0f;
        impl_->primitiveRenderer_.drawSolidCircle(
            p.x, p.y, style.thickness * 0.5f, colorAt(roundT));
      }
    }
    if (dashPattern.empty() && !style.closed && style.cap == PolylineCap::Round) {
      const auto p0 = points.front();
      const auto p1 = points.back();
      impl_->primitiveRenderer_.drawSolidCircle(
          p0.x, p0.y, style.thickness * 0.5f, colorAt(0.0f));
      impl_->primitiveRenderer_.drawSolidCircle(
          p1.x, p1.y, style.thickness * 0.5f, colorAt(1.0f));
    }
 }
 void ArtifactIRenderer::drawSolidRect(float x, float y, float w, float h)
 { impl_->drawSolidRect(float2(x, y), float2(w, h), {1.0f, 1.0f, 1.0f, 1.0f}, 1.0f); }
 void ArtifactIRenderer::drawSolidRect(float x, float y, float w, float h, const FloatColor& color, float opacity)
 { impl_->drawSolidRect(float2(x, y), float2(w, h), color, opacity); }
 void ArtifactIRenderer::drawSolidRect(Detail::float2 pos, Detail::float2 size, const FloatColor& color, float opacity)
 { impl_->drawSolidRect(toDiligentFloat2(pos), toDiligentFloat2(size), color, opacity); }
 void ArtifactIRenderer::drawPoint(float x, float y, float size, const FloatColor& color)
 { impl_->drawPoint(x, y, size, color); }

 void ArtifactIRenderer::drawSprite(float x, float y, float w, float h)
 { impl_->drawSprite(x, y, w, h); }
 void ArtifactIRenderer::drawSprite(Detail::float2 pos, Detail::float2 size)
 { impl_->drawSprite(toDiligentFloat2(pos), toDiligentFloat2(size)); }
 void ArtifactIRenderer::drawSprite(float x, float y, float w, float h, Diligent::ITextureView* pSRV, float opacity)
 { impl_->primitiveRenderer_.drawTextureLocal(x, y, w, h, pSRV, opacity); }
void ArtifactIRenderer::drawSprite(float x, float y, float w, float h, const QImage& image, float opacity)
 { impl_->drawSpriteLocal(x, y, w, h, image, opacity); }
 void ArtifactIRenderer::drawText(const QRectF& rect, const QString& text,
                                  const QFont& font, const FloatColor& color,
                                  Qt::Alignment alignment, float opacity,
                                  const FloatColor& outlineColor, float outlineThickness)
 { impl_->primitiveRenderer_.drawText(rect, text, font, color, alignment, opacity, outlineColor, outlineThickness); }
 void ArtifactIRenderer::drawTextTransformed(const QRectF& rect, const QString& text,
                                             const QFont& font, const FloatColor& color,
                                             const QMatrix4x4& transform,
                                             Qt::Alignment alignment, float opacity,
                                             const FloatColor& outlineColor, float outlineThickness)
 { impl_->primitiveRenderer_.drawTextTransformed(rect, text, font, color, transform, alignment, opacity, outlineColor, outlineThickness); }
 void ArtifactIRenderer::drawGlyphText(float x, float y,
                                        const ArtifactCore::UniString& text,
                                        const ArtifactCore::TextStyle& style,
                                        const FloatColor& color, float opacity)
 { impl_->primitiveRenderer_.drawGlyphText(x, y, text, style, color, opacity); }
 void ArtifactIRenderer::drawGlyphs(
     std::span<const ArtifactCore::GlyphItem> glyphs,
     const ArtifactCore::TextStyle& style, const FloatColor& color,
     float opacity)
 { impl_->primitiveRenderer_.drawGlyphs(glyphs, style, color, opacity); }
 void ArtifactIRenderer::drawGlyphsTransformed(
     std::span<const ArtifactCore::GlyphItem> glyphs,
     const ArtifactCore::TextStyle& style,
     const FloatColor& color,
     const QMatrix4x4& transform,
     const QPointF& origin,
     float opacity,
     const FloatColor& outlineColor,
     float outlineThickness,
     float blurRadius,
     bool useGlyphColorOverrides,
     bool useTwoPointFiveD,
     float twoPointFiveDCameraDistance,
     bool useTwoPointFiveDDepthOfField,
     float twoPointFiveDFocusDepth,
     float twoPointFiveDFocusRange,
     float twoPointFiveDMaxBlur)
 {
  impl_->primitiveRenderer_.drawGlyphsTransformed(
      glyphs, style, color, transform, origin, opacity, outlineColor,
      outlineThickness, blurRadius, useGlyphColorOverrides, useTwoPointFiveD,
      twoPointFiveDCameraDistance, useTwoPointFiveDDepthOfField,
      twoPointFiveDFocusDepth, twoPointFiveDFocusRange,
      twoPointFiveDMaxBlur);
 }
 void ArtifactIRenderer::drawSpriteTransformed(float x, float y, float w, float h, const QTransform& transform, const QImage& image, float opacity)
 {
  // Direct delegation to primitive renderer for transformed sprite drawing
  impl_->primitiveRenderer_.drawSpriteTransformed(x, y, w, h, transform, image, opacity);
 }
 void ArtifactIRenderer::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const QImage& image, float opacity, const QRectF& uvRect)
 {
  impl_->primitiveRenderer_.drawSpriteTransformed(x, y, w, h, transform, image, opacity, uvRect);
 }
 void ArtifactIRenderer::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const ArtifactCore::ImageF32x4_RGBA& image, float opacity, const QRectF& uvRect)
 {
  impl_->primitiveRenderer_.drawSpriteTransformed(x, y, w, h, transform, image, opacity, uvRect);
 }
 void ArtifactIRenderer::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, Diligent::ITextureView* texture, float opacity)
 {
  impl_->primitiveRenderer_.drawSpriteTransformed(x, y, w, h, transform, texture, opacity);
 }
bool ArtifactIRenderer::drawSmokeVolumeField(
    const float *densityField, const float *flameLifetimeField,
    const int fieldWidth, const int fieldHeight,
    const QRectF &localBounds, const QMatrix4x4 &transform,
    const FloatColor &smokeColor, const float opacity,
    const float temporalPhaseSeconds, const float detailStrength,
    const SmokeVolumeLook& look) {
  return impl_->drawSmokeVolumeField(
      densityField, flameLifetimeField, fieldWidth, fieldHeight,
      localBounds, transform, smokeColor, opacity,
      temporalPhaseSeconds, detailStrength, look);
}
 void ArtifactIRenderer::drawSpriteTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, Diligent::ITextureView* texture, float opacity, const QRectF& uvRect)
 {
  impl_->primitiveRenderer_.drawSpriteTransformed(x, y, w, h, transform, texture, opacity, uvRect);
 }
 bool ArtifactIRenderer::drawSpriteTransformedClonerGrid(
     float x, float y, float w, float h, const QMatrix4x4& baseTransform,
     const QMatrix4x4& cpuFallbackTransform,
     Diligent::ITextureView* texture, float opacity,
     const ClonerGridPlacementRange& placementRange,
     std::uint32_t placementIndex) {
  if (!impl_->shaderManager_.hasClonerSpriteTransformPipeline() ||
      !impl_->submitter_.clonerSpriteGpuReady() ||
      !placementRange.buffer || placementRange.count == 0 ||
      placementRange.batchGeneration != impl_->clonerGridBatchGeneration_ ||
      placementIndex < placementRange.firstIndex ||
      placementIndex - placementRange.firstIndex >= placementRange.count) {
   return false;
  }
  const auto& placementDesc = placementRange.buffer->GetDesc();
  if (placementDesc.Mode != Diligent::BUFFER_MODE_STRUCTURED ||
      placementDesc.ElementByteStride != sizeof(ClonerGridPlacementRecord) ||
      (placementDesc.BindFlags & Diligent::BIND_SHADER_RESOURCE) == 0) {
   return false;
  }
  const auto placementCapacity = static_cast<std::uint64_t>(
      placementDesc.Size / placementDesc.ElementByteStride);
  if (placementRange.firstIndex > placementCapacity ||
      placementRange.count > placementCapacity - placementRange.firstIndex ||
      placementIndex >= placementCapacity) {
   return false;
  }
  return impl_->primitiveRenderer_.drawSpriteTransformedClonerGrid(
      x, y, w, h, baseTransform, cpuFallbackTransform, texture, opacity,
      placementRange.buffer,
      placementIndex, placementRange.rotationAware,
      placementRange.dispatchPacketIndex);
 }
 void ArtifactIRenderer::drawMaskedTextureLocal(float x, float y, float w, float h, Diligent::ITextureView* sceneTexture, const QImage& maskImage, float opacity)
 {
  impl_->primitiveRenderer_.drawMaskedTextureLocal(x, y, w, h, sceneTexture, maskImage, opacity);
 }
 void ArtifactIRenderer::drawRectLocal(float x, float y, float w, float h, const FloatColor& color, float opacity)
 { impl_->drawRectLocal(x, y, w, h, color, opacity); }
 void ArtifactIRenderer::drawSolidRectTransformed(float x, float y, float w, float h, const QTransform& transform, const FloatColor& color, float opacity)
 { impl_->drawSolidRectTransformed(x, y, w, h, transform, color, opacity); }
 void ArtifactIRenderer::drawSolidRectTransformed(float x, float y, float w, float h, const QMatrix4x4& transform, const FloatColor& color, float opacity)
 { impl_->primitiveRenderer_.drawSolidRectTransformed(x, y, w, h, transform, color, opacity); }
 void ArtifactIRenderer::drawGradientRectTransformed(float x, float y, float w, float h,
                                                     const QMatrix4x4& transform,
                                                     const FloatColor& startColor,
                                                     const FloatColor& endColor,
                                                     int fillType,
                                                     float angleDegrees,
                                                     bool reverse,
                                                     float centerX,
                                                     float centerY,
                                                     float scale,
                                                     float offset,
                                                     float opacity,
                                                     bool linearColorInterpolation)
 { impl_->primitiveRenderer_.drawGradientRectTransformed(x, y, w, h, transform, startColor, endColor,
                                                          fillType, angleDegrees, reverse, centerX, centerY,
                                                          scale, offset, opacity,
                                                          linearColorInterpolation); }
 void ArtifactIRenderer::drawRectOutlineLocal(float x, float y, float w, float h, const FloatColor& color)
 { impl_->drawRectOutlineLocal(x, y, w, h, color); }
void ArtifactIRenderer::drawThickLineLocal(Detail::float2 p1, Detail::float2 p2,
                                           float thickness, const FloatColor& color)
{ impl_->drawThickLineLocal(toDiligentFloat2(p1), toDiligentFloat2(p2), thickness, color); }
void ArtifactIRenderer::drawQuadLocal(Detail::float2 p0, Detail::float2 p1,
                                      Detail::float2 p2, Detail::float2 p3,
                                      const FloatColor& color)
{ impl_->primitiveRenderer_.drawQuadLocal(toDiligentFloat2(p0), toDiligentFloat2(p1), toDiligentFloat2(p2), toDiligentFloat2(p3), color); }
void ArtifactIRenderer::drawDotLineLocal(Detail::float2 p1, Detail::float2 p2,
                                          float thickness, float spacing, const FloatColor& color)
{ impl_->drawDotLineLocal(toDiligentFloat2(p1), toDiligentFloat2(p2), thickness, spacing, color); }
void ArtifactIRenderer::drawDashedLineLocal(Detail::float2 p1, Detail::float2 p2,
                                            float thickness, float dashLength, float gapLength, const FloatColor& color)
{ impl_->primitiveRenderer_.drawDashedLineLocal(toDiligentFloat2(p1), toDiligentFloat2(p2), thickness, dashLength, gapLength, color); }
 void ArtifactIRenderer::drawBezierLocal(Detail::float2 p0, Detail::float2 p1,
                                         Detail::float2 p2, float thickness, const FloatColor& color)
 { impl_->drawBezierLocal(toDiligentFloat2(p0), toDiligentFloat2(p1),
                          toDiligentFloat2(p2), thickness, color); }
 void ArtifactIRenderer::drawBezierLocal(Detail::float2 p0, Detail::float2 p1,
                                         Detail::float2 p2, Detail::float2 p3,
                                         float thickness, const FloatColor& color)
 { impl_->drawBezierLocal(toDiligentFloat2(p0), toDiligentFloat2(p1),
                          toDiligentFloat2(p2), toDiligentFloat2(p3), thickness, color); }
void ArtifactIRenderer::drawSolidTriangleLocal(Detail::float2 p0, Detail::float2 p1,
                                                Detail::float2 p2, const FloatColor& color)
{ impl_->drawSolidTriangleLocal(toDiligentFloat2(p0), toDiligentFloat2(p1),
                                 toDiligentFloat2(p2), color); }
void ArtifactIRenderer::drawGradientTriangleLocal(
    Detail::float2 p0, Detail::float2 p1, Detail::float2 p2,
    const FloatColor& color0, const FloatColor& color1,
    const FloatColor& color2)
{
  impl_->drawGradientTriangleLocal(
      toDiligentFloat2(p0), toDiligentFloat2(p1), toDiligentFloat2(p2),
      color0, color1, color2);
}
void ArtifactIRenderer::drawSolidPolygonLocal(const std::vector<Detail::float2>& points,
                                              const FloatColor& color)
{
  const auto triangles = triangulatePolygon(points);
  const std::size_t triangleCount = triangles.size();
  if (triangleCount >= 256 && impl_->parallelGeometryRecordingReady_ &&
      triangleCount <= Impl::kParallelGeometryMaxPackets) {
    const std::size_t workerCount = std::min<std::size_t>(
        impl_->parallelGeometryWorkerCount_, triangleCount);
    if (workerCount > 1) {
      const std::size_t perWorkerCapacity =
          triangleCount / workerCount + (triangleCount % workerCount != 0);
      float panX = 0.0f;
      float panY = 0.0f;
      impl_->primitiveRenderer_.getPan(panX, panY);
      const float zoom = std::max(
          impl_->primitiveRenderer_.getZoom(), 0.001f);
      const float screenWidth = impl_->m_viewportWidth;
      const float screenHeight = impl_->m_viewportHeight;
      const float4 packetColor{
          color.r(), color.g(), color.b(), color.a()};
      const bool recorded = recordParallelCommands(
          impl_->parallelGeometryBuffers_, workerCount, perWorkerCapacity,
          triangleCount * 3,
          [&](const std::size_t workerIndex,
              const std::size_t workerTotal,
              RenderCommandBufferPool::WorkerBufferLease& lease) {
            const std::size_t baseCount = triangleCount / workerTotal;
            const std::size_t remainder = triangleCount % workerTotal;
            const std::size_t first = workerIndex * baseCount +
                                      std::min(workerIndex, remainder);
            const std::size_t last = first + baseCount +
                                     (workerIndex < remainder ? 1u : 0u);
            for (std::size_t index = first; index < last; ++index) {
              const auto& triangle = triangles[index];
              SolidTriPkt packet;
              packet.xform.offset = {panX, panY};
              packet.xform.scale = {zoom, zoom};
              packet.xform.screenSize = {screenWidth, screenHeight};
              packet.p0 = toDiligentFloat2(
                  points[static_cast<std::size_t>(triangle[0])]);
              packet.p1 = toDiligentFloat2(
                  points[static_cast<std::size_t>(triangle[1])]);
              packet.p2 = toDiligentFloat2(
                  points[static_cast<std::size_t>(triangle[2])]);
              packet.color = packetColor;
              if (!lease.tryAppend(std::move(packet))) return false;
            }
            return true;
          });
      if (recorded) return;
      (void)impl_->parallelGeometryBuffers_.reset();
    }
  }

  for (const auto& triangle : triangles) {
    impl_->drawSolidTriangleLocal(
        toDiligentFloat2(points[static_cast<std::size_t>(triangle[0])]),
        toDiligentFloat2(points[static_cast<std::size_t>(triangle[1])]),
        toDiligentFloat2(points[static_cast<std::size_t>(triangle[2])]),
        color);
  }
}
void ArtifactIRenderer::drawTexturedTriangleTransformed(
    Detail::float2 p0, Detail::float2 p1, Detail::float2 p2, Detail::float2 uv0,
    Detail::float2 uv1, Detail::float2 uv2, const QMatrix4x4 &transform,
    Diligent::ITextureView *texture, float opacity)
{
  impl_->primitiveRenderer_.drawTexturedTriangleTransformed(
      toDiligentFloat2(p0), toDiligentFloat2(p1), toDiligentFloat2(p2),
      toDiligentFloat2(uv0), toDiligentFloat2(uv1), toDiligentFloat2(uv2),
      transform, texture, opacity);
}

Diligent::ITextureView* ArtifactIRenderer::textureForImage(
    const ArtifactCore::ImageF32x4_RGBA& image) {
  return impl_->primitiveRenderer_.textureForImage(image);
}

Diligent::ITextureView* ArtifactIRenderer::textureForImage(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& sourceIdentityId,
    quint64 sourceVersion, qint64 sourceFrameContentKey) {
  return impl_->primitiveRenderer_.textureForImage(
      image, sourceIdentityId, sourceVersion, sourceFrameContentKey);
}

Diligent::ITextureView* ArtifactIRenderer::textureForVideoFrame(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& videoLayerId,
    qint64 frameContentKey,
    const ArtifactCore::ImageUploadBuffer* preparedUpload) {
    return textureForVideoFrame(image, videoLayerId, frameContentKey,
                                preparedUpload, false);
}

Diligent::ITextureView* ArtifactIRenderer::textureForVideoFrame(
    const ArtifactCore::ImageF32x4_RGBA& image, const QUuid& videoLayerId,
    qint64 frameContentKey,
    const ArtifactCore::ImageUploadBuffer* preparedUpload, bool residentOnly) {
  return impl_->primitiveRenderer_.textureForVideoFrame(
      image, videoLayerId, frameContentKey, preparedUpload, residentOnly,
      &Impl::submitQueuedDrawsBeforeTextureOverwrite, impl_.get());
}

Diligent::ITextureView* ArtifactIRenderer::textureForVideoFrame(
    const int width, const int height, const QUuid& videoLayerId,
    const qint64 frameContentKey, const quint64 contentRevision,
    const ArtifactCore::ImageUploadBuffer& preparedUpload,
    const bool residentOnly) {
  return impl_->primitiveRenderer_.textureForVideoFrame(
      width, height, videoLayerId, frameContentKey, contentRevision,
      preparedUpload, residentOnly,
      &Impl::submitQueuedDrawsBeforeTextureOverwrite, impl_.get());
}

Diligent::ITextureView* ArtifactIRenderer::textureForImage(
    const QImage& image) {
  return impl_->primitiveRenderer_.textureForImage(image);
}
void ArtifactIRenderer::drawCircle(float x, float y, float radius, const FloatColor& color, float thickness, bool fill)
{ impl_->primitiveRenderer_.drawCircle(x, y, radius, color, thickness, fill); }
 void ArtifactIRenderer::drawCrosshair(float x, float y, float size, const FloatColor& color)
 { impl_->primitiveRenderer_.drawCrosshair(x, y, size, color); }
void ArtifactIRenderer::drawCheckerboard(float x, float y, float w, float h,
                                          float tileSize, const FloatColor& c1, const FloatColor& c2)
{ impl_->drawCheckerboard(x, y, w, h, tileSize, c1, c2); }
void ArtifactIRenderer::drawGrid(float x, float y, float w, float h,
                                 float spacing, float thickness, const FloatColor& color)
{ impl_->drawGrid(x, y, w, h, spacing, thickness, color); }
void ArtifactIRenderer::drawParticles(const ArtifactCore::ParticleRenderData& data) {
  impl_->drawParticles(data);
}
void ArtifactIRenderer::drawParticles(ArtifactCore::ParticleRenderData&& data) {
  impl_->drawParticles(data, &data);
}
ArtifactCore::ParticleTextureId ArtifactIRenderer::registerParticleTexture(
    const ArtifactCore::ParticleTextureUpload& upload) {
  if (!impl_->ensureParticleRenderer()) {
    return 0;
  }
  return impl_->particleRenderer_->createTexture(upload);
}
void ArtifactIRenderer::releaseParticleTexture(
    ArtifactCore::ParticleTextureId id) {
  if (impl_->particleRenderer_) {
    impl_->particleRenderer_->releaseTexture(id);
  }
}
std::uint64_t ArtifactIRenderer::particleTextureGeneration() const {
  return impl_->particleTextureGeneration_;
}
bool ArtifactIRenderer::drawMpmSurface(
    ArtifactArray<MpmSurfaceVertex>& vertices, const FloatColor& color) {
  return impl_->drawMpmSurface(vertices, color);
}
bool ArtifactIRenderer::acquireMpmSurfaceBuffer(
    ArtifactArray<MpmSurfaceVertex>& vertices, std::size_t minimumCapacity) {
  return impl_->acquireMpmSurfaceBuffer(vertices, minimumCapacity);
}

QString ArtifactIRenderer::particleDebugState() const {
  if (!impl_) {
    return QStringLiteral("<no renderer>");
  }
  QString state = impl_->lastParticleDrawQueued_
                      ? QStringLiteral(
                            "state=queued count=%1 cameraMode=%2 zoom=%3 pan=%4,%5 viewport=%6x%7 rtv=bound path=particle")
                            .arg(impl_->lastParticleDrawCount_)
                            .arg(impl_->lastParticleCameraMode_)
                            .arg(QString::number(impl_->lastParticleZoom_, 'f', 3))
                            .arg(QString::number(impl_->lastParticlePanX_, 'f', 1))
                            .arg(QString::number(impl_->lastParticlePanY_, 'f', 1))
                            .arg(impl_->lastParticleViewportWidth_)
                            .arg(impl_->lastParticleViewportHeight_)
                      : impl_->lastParticleDebug_.isEmpty()
                      ? QStringLiteral("<none>")
                      : impl_->lastParticleDebug_;
  if (impl_->lastParticleDrawQueued_) {
    const auto& sample = impl_->lastParticleSample_;
    state.append(QStringLiteral(" sampleRGBA=%1,%2,%3,%4 sampleSize=%5 sampleAge=%6/%7")
                     .arg(sample.r).arg(sample.g).arg(sample.b).arg(sample.a)
                     .arg(sample.size).arg(sample.age).arg(sample.lifetime));
    state.append(QStringLiteral(" targetFormat=%1 particlePsoFormat=%2 formatMatch=%3")
                     .arg(static_cast<int>(impl_->lastParticleTargetFormat_))
                     .arg(static_cast<int>(ArtifactCore::DefaultParticleRTVFormat))
                     .arg(impl_->lastParticleTargetFormat_ == ArtifactCore::DefaultParticleRTVFormat ? 1 : 0));
  }
  if (impl_->particleRenderer_ &&
      !impl_->deferredPacketRecordWorker_.hasActiveJob()) {
    const QString rendererState = impl_->particleRenderer_->debugStateText();
    if (!rendererState.isEmpty()) {
      if (state == QStringLiteral("<none>")) {
        state = rendererState;
      } else {
        state.append(QStringLiteral(" | "));
        state.append(rendererState);
      }
    }
  }
  return state;
}

bool ArtifactIRenderer::particleDrawQueued() const {
  return impl_ && impl_->lastParticleDrawQueued_;
}

QString ArtifactIRenderer::glyphAtlasDebugState() const {
  if (!impl_) {
    return QStringLiteral("<no renderer>");
  }
  const QString state = impl_->primitiveRenderer_.glyphAtlasDebugState();
  return state.isEmpty() ? QStringLiteral("<none>") : state;
}

namespace {
QString rayTracingDeviceTypeName(Diligent::RENDER_DEVICE_TYPE type)
{
  switch (type) {
  case Diligent::RENDER_DEVICE_TYPE_D3D12:
    return QStringLiteral("D3D12");
  case Diligent::RENDER_DEVICE_TYPE_VULKAN:
    return QStringLiteral("Vulkan");
  case Diligent::RENDER_DEVICE_TYPE_D3D11:
    return QStringLiteral("D3D11");
  case Diligent::RENDER_DEVICE_TYPE_GL:
    return QStringLiteral("GL");
  case Diligent::RENDER_DEVICE_TYPE_GLES:
    return QStringLiteral("GLES");
  case Diligent::RENDER_DEVICE_TYPE_METAL:
    return QStringLiteral("Metal");
  case Diligent::RENDER_DEVICE_TYPE_WEBGPU:
    return QStringLiteral("WebGPU");
  default:
    return QStringLiteral("Undefined");
  }
}

QString rayTracingFeatureStateName(Diligent::DEVICE_FEATURE_STATE state)
{
  switch (state) {
  case Diligent::DEVICE_FEATURE_STATE_ENABLED:
    return QStringLiteral("enabled");
  case Diligent::DEVICE_FEATURE_STATE_OPTIONAL:
    return QStringLiteral("optional");
  case Diligent::DEVICE_FEATURE_STATE_DISABLED:
  default:
    return QStringLiteral("disabled");
  }
}
} // namespace

QString ArtifactIRenderer::rayTracingDebugState() const
{
  if (!impl_ || !impl_->rayTracingManager_) {
    return QStringLiteral("<no rt manager>");
  }

  const auto caps = impl_->rayTracingManager_->capabilities();
  return QStringLiteral(
             "device=%1 feature=%2 supported=%3 TLAS=%4 TLASBuilt=%5 "
             "blasBuilds=%6 blasUpdates=%7 blasRebuilds=%8 tlasBuilds=%9 "
             "tlasUpdates=%10 tlasRebuilds=%11 pipeline=%12 sbt=%13 sbtBound=%14 "
             "outputTexture=%15 outputBound=%16 traceDispatches=%17 lastTrace=%18x%19 "
             "registeredBLAS=%20 activeInstances=%21 maxDepth=%22 maxRayGen=%23 "
             "maxTLASInstances=%24 maxBLASPrimitives=%25 maxBLASGeometries=%26 "
             "scratchAlign=%27 instanceAlign=%28")
      .arg(rayTracingDeviceTypeName(caps.deviceType))
      .arg(rayTracingFeatureStateName(caps.featureState))
      .arg(caps.supported)
      .arg(caps.tlasCreated)
      .arg(caps.tlasBuilt)
      .arg(caps.blasBuildCount)
      .arg(caps.blasUpdateCount)
      .arg(caps.blasRebuildCount)
      .arg(caps.tlasBuildCount)
      .arg(caps.tlasUpdateCount)
      .arg(caps.tlasRebuildCount)
      .arg(caps.pipelineCreated)
      .arg(caps.sbtCreated)
      .arg(caps.sbtBound)
      .arg(caps.outputTextureCreated)
      .arg(caps.outputResourcesBound)
      .arg(caps.traceDispatchCount)
      .arg(caps.lastTraceWidth)
      .arg(caps.lastTraceHeight)
      .arg(caps.registeredBLASCount)
      .arg(caps.activeInstanceCount)
      .arg(caps.maxRecursionDepth)
      .arg(caps.maxRayGenThreads)
      .arg(caps.maxInstancesPerTLAS)
      .arg(caps.maxPrimitivesPerBLAS)
      .arg(caps.maxGeometriesPerBLAS)
      .arg(caps.scratchBufferAlignment)
      .arg(caps.instanceBufferAlignment);
}

QString ArtifactIRenderer::gpuAdapterDebugState() const
{
  if (!impl_) {
    return QStringLiteral("adapter=<no renderer>");
  }
  return QStringLiteral("%1 %2")
      .arg(impl_->deviceManager_.selectedAdapterDebugState())
      .arg(QStringLiteral("%1 %2")
               .arg(impl_->gpuAdapterRecoveryDebugState())
               .arg(impl_->deviceManager_.d3d12AgilityDebugState()));
}

QString ArtifactIRenderer::gpuValidationDebugState() const
{
  return impl_ ? impl_->deviceManager_.validationDebugState()
               : QStringLiteral("validation=<no renderer>");
}

QString ArtifactIRenderer::gpuAdapterRegistryDebugState() const
{
  return impl_ ? impl_->deviceManager_.availableAdaptersDebugState()
               : QStringLiteral("adapters=<no renderer>");
}

void ArtifactIRenderer::setGlobalIlluminationSettings(
    const GlobalIlluminationSettings& settings)
{
  if (!impl_) {
    return;
  }
  impl_->globalIlluminationSettings_ = settings;
  impl_->globalIlluminationSettings_.targetGpuTimeMs =
      std::clamp(settings.targetGpuTimeMs, 0.5f, 16.0f);
  impl_->globalIlluminationSettings_.ssgiResolutionScale =
      std::clamp(settings.ssgiResolutionScale, 0.25f, 1.0f);
  impl_->globalIlluminationSettings_.ssgiRaySteps =
      std::clamp(settings.ssgiRaySteps, 4u, 128u);
  impl_->globalIlluminationSettings_.ddgiRaysPerProbe =
      std::clamp(settings.ddgiRaysPerProbe, 16u, 512u);
  impl_->globalIlluminationSettings_.ddgiProbeUpdateBudget =
      std::clamp(settings.ddgiProbeUpdateBudget, 1u, 4096u);
}

GlobalIlluminationSettings
ArtifactIRenderer::recommendedGlobalIlluminationSettings(
    GlobalIlluminationQuality quality)
{
  GlobalIlluminationSettings settings;
  settings.enabled = true;
  settings.mode = GlobalIlluminationMode::Auto;
  settings.quality = quality;
  settings.temporalAccumulation = true;
  settings.denoise = true;
  settings.adaptiveBudget = true;

  switch (quality) {
  case GlobalIlluminationQuality::Performance:
    settings.targetGpuTimeMs = 1.5f;
    settings.ssgiResolutionScale = 0.25f;
    settings.ssgiRaySteps = 6;
    settings.ddgiRaysPerProbe = 24;
    settings.ddgiProbeUpdateBudget = 64;
    break;
  case GlobalIlluminationQuality::Balanced:
    settings.targetGpuTimeMs = 3.0f;
    settings.ssgiResolutionScale = 0.5f;
    settings.ssgiRaySteps = 10;
    settings.ddgiRaysPerProbe = 48;
    settings.ddgiProbeUpdateBudget = 128;
    break;
  case GlobalIlluminationQuality::Quality:
    settings.targetGpuTimeMs = 6.0f;
    settings.ssgiResolutionScale = 0.5f;
    settings.ssgiRaySteps = 18;
    settings.ddgiRaysPerProbe = 96;
    settings.ddgiProbeUpdateBudget = 256;
    break;
  }
  return settings;
}

GlobalIlluminationSettings ArtifactIRenderer::globalIlluminationSettings() const
{
  return impl_ ? impl_->globalIlluminationSettings_
               : GlobalIlluminationSettings{};
}

GlobalIlluminationState ArtifactIRenderer::globalIlluminationState() const
{
  GlobalIlluminationState state;
  if (!impl_) {
    return state;
  }

  const auto& settings = impl_->globalIlluminationSettings_;
  state.requestedMode = settings.mode;
  state.quality = settings.quality;
  state.rayTracingSupported = impl_->rayTracingManager_ &&
                              impl_->rayTracingManager_->isSupported();

  if (!settings.enabled || settings.mode == GlobalIlluminationMode::Off) {
    state.selectedMode = GlobalIlluminationMode::Off;
    return state;
  }

  switch (settings.mode) {
  case GlobalIlluminationMode::SSGI:
    state.selectedMode = GlobalIlluminationMode::SSGI;
    break;
  case GlobalIlluminationMode::DDGI:
    state.selectedMode = state.rayTracingSupported
                             ? GlobalIlluminationMode::DDGI
                             : GlobalIlluminationMode::SSGI;
    state.usingFallback = !state.rayTracingSupported;
    break;
  case GlobalIlluminationMode::Hybrid:
    state.selectedMode = state.rayTracingSupported
                             ? GlobalIlluminationMode::Hybrid
                             : GlobalIlluminationMode::SSGI;
    state.usingFallback = !state.rayTracingSupported;
    break;
  case GlobalIlluminationMode::Auto:
    if (settings.quality == GlobalIlluminationQuality::Performance ||
        !state.rayTracingSupported) {
      state.selectedMode = GlobalIlluminationMode::SSGI;
      state.usingFallback = !state.rayTracingSupported &&
                            settings.quality != GlobalIlluminationQuality::Performance;
    } else if (settings.quality == GlobalIlluminationQuality::Quality ||
               settings.quality == GlobalIlluminationQuality::Balanced) {
      state.selectedMode = GlobalIlluminationMode::Hybrid;
    }
    break;
  case GlobalIlluminationMode::Off:
    state.selectedMode = GlobalIlluminationMode::Off;
    break;
  }
  return state;
}

QString ArtifactIRenderer::globalIlluminationDebugState() const
{
  const auto settings = globalIlluminationSettings();
  const auto state = globalIlluminationState();
  const auto modeName = [](GlobalIlluminationMode mode) {
    switch (mode) {
    case GlobalIlluminationMode::Off: return QStringLiteral("off");
    case GlobalIlluminationMode::Auto: return QStringLiteral("auto");
    case GlobalIlluminationMode::SSGI: return QStringLiteral("ssgi");
    case GlobalIlluminationMode::DDGI: return QStringLiteral("ddgi");
    case GlobalIlluminationMode::Hybrid: return QStringLiteral("hybrid");
    }
    return QStringLiteral("unknown");
  };
  const auto qualityName = [](GlobalIlluminationQuality quality) {
    switch (quality) {
    case GlobalIlluminationQuality::Performance: return QStringLiteral("performance");
    case GlobalIlluminationQuality::Balanced: return QStringLiteral("balanced");
    case GlobalIlluminationQuality::Quality: return QStringLiteral("quality");
    }
    return QStringLiteral("unknown");
  };

  return QStringLiteral(
             "enabled=%1 requested=%2 selected=%3 quality=%4 rt=%5 fallback=%6 "
             "temporal=%7 denoise=%8 adaptive=%9 targetMs=%10 ssgiScale=%11 "
             "ssgiSteps=%12 ddgiRays=%13 ddgiProbeBudget=%14")
      .arg(settings.enabled)
      .arg(modeName(state.requestedMode))
      .arg(modeName(state.selectedMode))
      .arg(qualityName(state.quality))
      .arg(state.rayTracingSupported)
      .arg(state.usingFallback)
      .arg(settings.temporalAccumulation)
      .arg(settings.denoise)
      .arg(settings.adaptiveBudget)
      .arg(settings.targetGpuTimeMs, 0, 'f', 2)
      .arg(settings.ssgiResolutionScale, 0, 'f', 2)
      .arg(settings.ssgiRaySteps)
      .arg(settings.ddgiRaysPerProbe)
      .arg(settings.ddgiProbeUpdateBudget);
}

QString ArtifactIRenderer::pipelineStateCacheDebugState() const
{
 return impl_->pipelineStateCacheDebugState();
}

QString ArtifactIRenderer::shadowMapDebugState() const
{
 return impl_->shadowMapDebugState();
}
void ArtifactIRenderer::drawGizmoLine(Detail::float3 start, Detail::float3 end, const FloatColor& color, float thickness)
{ impl_->primitiveRenderer3D_.draw3DLine({start.x, start.y, start.z}, {end.x, end.y, end.z}, color, thickness); }
void ArtifactIRenderer::drawGizmoArrow(Detail::float3 start, Detail::float3 end, const FloatColor& color, float size)
{ impl_->primitiveRenderer3D_.draw3DArrow({start.x, start.y, start.z}, {end.x, end.y, end.z}, color, size); }
void ArtifactIRenderer::drawGizmoRing(Detail::float3 center, Detail::float3 normal, float radius, const FloatColor& color, float thickness)
{ impl_->primitiveRenderer3D_.draw3DCircle({center.x, center.y, center.z}, {normal.x, normal.y, normal.z}, radius, color, thickness); }
void ArtifactIRenderer::drawGizmoTorus(Detail::float3 center, Detail::float3 normal, float majorRadius, float minorRadius, const FloatColor& color)
{ impl_->primitiveRenderer3D_.draw3DTorus({center.x, center.y, center.z}, {normal.x, normal.y, normal.z}, majorRadius, minorRadius, color); }
void ArtifactIRenderer::drawGizmoCube(Detail::float3 center, float halfExtent, const FloatColor& color)
{ impl_->primitiveRenderer3D_.draw3DCube({center.x, center.y, center.z}, halfExtent, color); }
void ArtifactIRenderer::flushGizmo3D()
{
 if (auto ctx = impl_->deviceManager_.immediateContext()) {
  // Submit queued composition packets before the gizmo overlay on one context
  // before present().
  impl_->submitQueuedDraws(ctx.RawPtr());
 }
}
void ArtifactIRenderer::draw3DLine(Detail::float3 start, Detail::float3 end, const FloatColor& color, float thickness)
{ drawGizmoLine(start, end, color, thickness); }
void ArtifactIRenderer::draw3DArrow(Detail::float3 start, Detail::float3 end, const FloatColor& color, float size)
{ drawGizmoArrow(start, end, color, size); }
void ArtifactIRenderer::draw3DCircle(Detail::float3 center, Detail::float3 normal, float radius, const FloatColor& color, float thickness)
{ drawGizmoRing(center, normal, radius, color, thickness); }
void ArtifactIRenderer::draw3DQuad(Detail::float3 v0, Detail::float3 v1, Detail::float3 v2, Detail::float3 v3, const FloatColor& color)
{ impl_->primitiveRenderer3D_.draw3DQuad({v0.x, v0.y, v0.z}, {v1.x, v1.y, v1.z}, {v2.x, v2.y, v2.z}, {v3.x, v3.y, v3.z}, color); }
void ArtifactIRenderer::draw3DCard(const QRectF& localRect,
                                   const QMatrix4x4& modelMatrix,
                                   const FloatColor& color, float opacity,
                                   bool writeDepth)
{
 auto ctx = impl_->deviceManager_.immediateContext();
 if (ctx) impl_->submitQueuedDraws(ctx.RawPtr());
 if (!impl_->primitiveRenderer3D_.hasActiveProjector()) {
  CardPkt packet;
  packet.localRect = localRect;
  packet.modelMatrix = modelMatrix;
  packet.viewMatrix = impl_->meshViewMatrix_;
  packet.projectionMatrix = impl_->meshProjMatrix_;
  packet.depthDSV = impl_->activeDepthView();
  packet.tint = {color.r(), color.g(), color.b(), color.a()};
  packet.opacity = opacity;
  packet.writeDepth = writeDepth;
  impl_->cmdBuf_.setTargetRTV(impl_->primitiveRenderer_.currentRTV());
  if (impl_->cmdBuf_.tryAppend(std::move(packet))) return;
 }
 // Preserve the historical barrier for projector draws and bounded queue
 // exhaustion: earlier worker recording must execute before this immediate draw.
 if (ctx) impl_->completeDeferredPacketRecording(ctx.RawPtr());
 impl_->primitiveRenderer3D_.setOverrideDSV(impl_->activeDepthView());
 impl_->primitiveRenderer3D_.drawCardQuadImmediate(
     localRect, modelMatrix, color, opacity, writeDepth);
 impl_->primitiveRenderer3D_.setOverrideDSV(impl_->m_overrideDepthDSV);
}
void ArtifactIRenderer::draw3DTexturedCard(
    const QRectF& localRect, const QMatrix4x4& modelMatrix,
    Diligent::ITextureView* texture, float opacity)
{
 auto ctx = impl_->deviceManager_.immediateContext();
 if (ctx) impl_->submitQueuedDraws(ctx.RawPtr());
 if (!impl_->primitiveRenderer3D_.hasActiveProjector()) {
  TexturedCardPkt packet;
  packet.localRect = localRect;
  packet.modelMatrix = modelMatrix;
  packet.viewMatrix = impl_->meshViewMatrix_;
  packet.projectionMatrix = impl_->meshProjMatrix_;
  packet.pSRV = texture;
  packet.depthDSV = impl_->activeDepthView();
  packet.opacity = opacity;
  impl_->cmdBuf_.setTargetRTV(impl_->primitiveRenderer_.currentRTV());
  if (impl_->cmdBuf_.tryAppend(std::move(packet))) return;
 }
 // Projector state lives on the owner renderer and the bounded packet queue
 // must not grow on the frame path, so these cases keep the historical barrier.
 if (ctx) impl_->completeDeferredPacketRecording(ctx.RawPtr());
 impl_->primitiveRenderer3D_.setOverrideDSV(impl_->activeDepthView());
  impl_->primitiveRenderer3D_.drawTexturedCardQuadImmediate(
      localRect, modelMatrix, texture,
      FloatColor{1.0f, 1.0f, 1.0f, 1.0f}, opacity);
  impl_->primitiveRenderer3D_.setOverrideDSV(impl_->m_overrideDepthDSV);
}
void ArtifactIRenderer::draw3DBillboardQuad(
    Detail::float3 center, Detail::float2 size,
    Diligent::ITextureView* texture, const FloatColor& tint,
    float opacity, float rollDegrees)
{
 impl_->primitiveRenderer3D_.drawBillboardQuad(
     QVector3D(center.x, center.y, center.z),
     QVector2D(size.x, size.y), texture, tint, opacity, rollDegrees);
}
void ArtifactIRenderer::setProjectorSource(Diligent::ITextureView* textureView)
{
  impl_->primitiveRenderer3D_.setProjectorSource(textureView);
}
void ArtifactIRenderer::setProjectorMatrices(const QMatrix4x4& view, const QMatrix4x4& proj)
{
  impl_->primitiveRenderer3D_.setProjectorMatrices(view, proj);
}
void ArtifactIRenderer::setProjectorEnabled(bool enabled)
{
  impl_->primitiveRenderer3D_.setProjectorEnabled(enabled);
}
void ArtifactIRenderer::resetProjector()
{
  impl_->primitiveRenderer3D_.resetProjector();
}
void ArtifactIRenderer::draw3DShape(
    const std::vector<Detail::float2>& points,
    const QMatrix4x4& modelMatrix, const FloatColor& color,
    float opacity, bool writeDepth)
{
 const auto triangles = triangulatePolygon(points);
 std::vector<QVector2D> vertices;
 vertices.reserve(triangles.size() * 3);
 for (const auto& triangle : triangles) {
  for (const int index : triangle) {
   const auto& point = points[static_cast<size_t>(index)];
   vertices.emplace_back(point.x, point.y);
  }
 }
 auto ctx = impl_->deviceManager_.immediateContext();
 if (ctx && !vertices.empty() &&
     vertices.size() <= PrimitiveRenderer3D::kInitialShapeVertexCapacity) {
  ShapeTrianglesPkt packet;
  packet.vertices = std::move(vertices);
  packet.modelMatrix = modelMatrix;
  packet.viewMatrix = impl_->meshViewMatrix_;
  packet.projectionMatrix = impl_->meshProjMatrix_;
  packet.depthDSV = impl_->activeDepthView();
  packet.tint = {color.r(), color.g(), color.b(), color.a()};
  packet.opacity = opacity;
  packet.writeDepth = writeDepth;
  impl_->cmdBuf_.setTargetRTV(impl_->primitiveRenderer_.currentRTV());
  if (impl_->cmdBuf_.tryAppend(std::move(packet))) return;
  vertices = std::move(packet.vertices);
 }
 if (ctx) {
  impl_->submitQueuedDraws(ctx.RawPtr());
  impl_->completeDeferredPacketRecording(ctx.RawPtr());
 }
 impl_->primitiveRenderer3D_.setOverrideDSV(impl_->activeDepthView());
 impl_->primitiveRenderer3D_.drawShapeTrianglesImmediate(
     vertices, modelMatrix, color, opacity, writeDepth);
 impl_->primitiveRenderer3D_.setOverrideDSV(impl_->m_overrideDepthDSV);
}
void ArtifactIRenderer::drawMesh(const QString& cacheKey, const ArtifactCore::Mesh& mesh,
                                 const ArtifactCore::Material& material,
                                 const QMatrix4x4& modelMatrix, float opacity,
                                 int shadingMode,
                                 const QMatrix4x4* previousModelMatrix,
                                 Diligent::ITextureView* baseColorTextureView)
{ impl_->drawMesh(cacheKey, mesh, material, modelMatrix, opacity, shadingMode,
                 previousModelMatrix, baseColorTextureView); }
void ArtifactIRenderer::drawMeshInstanced(
    const QString& cacheKey, const ArtifactCore::Mesh& mesh,
    const ArtifactCore::Material& material,
    const std::vector<ArtifactCore::InstanceData>& instances, float opacity,
    int shadingMode)
{
  if (instances.empty()) {
    return;
  }
  // Identity model matrix: instance transforms are already world-space.
  const QMatrix4x4 identity;
  impl_->drawMesh(cacheKey, mesh, material, identity, opacity, shadingMode,
                 nullptr, nullptr, instances.data(), instances.size());
}
void ArtifactIRenderer::drawMeshMulti(
    const QString& cacheKey, const ArtifactCore::Mesh& mesh,
    const std::vector<ArtifactCore::Material>& materials,
    const std::vector<ArtifactCore::InstanceData>& instances, float opacity,
    int shadingMode)
{
  if (instances.empty() || materials.empty()) {
    return;
  }
  // Identity model matrix: each instance already carries the world transform
  // resolved from the source hierarchy (a USD Xform chain, for example).
  const QMatrix4x4 identity;
  impl_->drawMesh(cacheKey, mesh, materials.front(), identity, opacity,
                  shadingMode, nullptr, nullptr, instances.data(),
                  instances.size(), &materials);
}
void ArtifactIRenderer::setUpscaleConfig(bool enable, float sharpness)
 {
  impl_->m_upscaleEnabled = enable;
  impl_->m_upscaleSharpness = std::clamp(sharpness, 0.0f, 1.0f);
  // Higher sharpness means we keep a slightly larger internal render target.
  // 0.0 => 70% scale, 1.0 => 100% scale.
  impl_->m_upscaleScale = enable ? (0.70f + 0.30f * impl_->m_upscaleSharpness) : 1.0f;
  if (impl_->widget_) {
   impl_->createLayerRT(impl_->widget_);
  }
 }
 std::unique_ptr<ArtifactCore::LayerBlendPipeline>
 ArtifactIRenderer::createLayerBlendPipeline() const
 {
 auto device = impl_->deviceManager_.device();
 auto ctx = impl_->deviceManager_.immediateContext();
 if (!device || !ctx) {
  return {};
 }
 auto context = ArtifactCore::makeShared<ArtifactCore::GpuContext>(device, ctx);
 return std::make_unique<ArtifactCore::LayerBlendPipeline>(std::move(context));
}
bool ArtifactIRenderer::blendLayers(ArtifactCore::LayerBlendPipeline *pipeline,
                                    Diligent::ITextureView *srcSRV,
                                    Diligent::ITextureView *dstSRV,
                                    Diligent::ITextureView *outUAV,
                                    ArtifactCore::BlendMode mode,
                                    float opacity) const
 {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!pipeline || !ctx) {
   return false;
  }
  impl_->submitQueuedDraws(ctx.RawPtr());
  return pipeline->blend(ctx, srcSRV, dstSRV, outUAV, mode, opacity);
 }
bool ArtifactIRenderer::blendLayers(ArtifactCore::LayerBlendPipeline *pipeline,
                                    Diligent::ITextureView *srcSRV,
                                    Diligent::ITextureView *dstSRV,
                                    Diligent::ITextureView *outUAV,
                                    ArtifactCore::BlendMode mode,
                                    float opacity,
                                    const ArtifactCore::ComputeRegion &region) const
 {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!pipeline || !ctx) {
   return false;
  }
  impl_->submitQueuedDraws(ctx.RawPtr());
  return pipeline->blend(ctx, srcSRV, dstSRV, outUAV, mode, opacity, region);
 }
bool ArtifactIRenderer::crossfadeLayers(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *leftSRV,
    Diligent::ITextureView *rightSRV,
    Diligent::ITextureView *outUAV,
    float progress,
    const ArtifactCore::ComputeRegion &region,
    float leftOpacity,
    float rightOpacity) const {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!pipeline || !ctx) return false;
  impl_->submitQueuedDraws(ctx.RawPtr());
  return pipeline->crossfade(ctx.RawPtr(), leftSRV, rightSRV, outUAV,
                             progress, region, leftOpacity, rightOpacity);
}
bool ArtifactIRenderer::convertBgraAccumulatorToStraightRgba(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *sourceSRV,
    Diligent::ITextureView *destinationUAV,
    const Diligent::Uint32 width, const Diligent::Uint32 height) const {
  const auto context = impl_->deviceManager_.immediateContext();
  return pipeline && context && sourceSRV && destinationUAV &&
         pipeline->convertBgraAccumulatorToStraightRgba(
             context.RawPtr(), sourceSRV, destinationUAV, width, height);
}
bool ArtifactIRenderer::displayTextureComponent(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *sourceSRV,
    Diligent::ITextureView *destinationUAV,
    const Diligent::Uint32 component, const Diligent::Uint32 width,
    const Diligent::Uint32 height) const {
  const auto context = impl_->deviceManager_.immediateContext();
  return pipeline && context && sourceSRV && destinationUAV &&
         pipeline->displayComponent(context.RawPtr(), sourceSRV,
                                    destinationUAV, component, width, height);
}
bool ArtifactIRenderer::displayCompositeChannel(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *sourceSRV,
    Diligent::ITextureView *destinationUAV,
    const Diligent::Uint32 mode, const Diligent::Uint32 componentY,
    const Diligent::Uint32 componentZ, const Diligent::Uint32 width,
    const Diligent::Uint32 height) const {
  const auto context = impl_->deviceManager_.immediateContext();
  return pipeline && context && sourceSRV && destinationUAV &&
         pipeline->displayComposite(context.RawPtr(), sourceSRV,
                                   destinationUAV, mode, componentY,
                                   componentZ, width, height);
}
bool ArtifactIRenderer::copyTextureOutsideRegion(
    Diligent::ITextureView *sourceSRV,
    Diligent::ITextureView *destinationUAV,
    const ArtifactCore::ComputeRegion &region) const
{
 auto context = impl_->deviceManager_.immediateContext();
 if (!context || !sourceSRV || !destinationUAV) {
  return false;
 }

 auto *sourceTexture = sourceSRV->GetTexture();
 auto *destinationTexture = destinationUAV->GetTexture();
 if (!sourceTexture || !destinationTexture ||
     sourceTexture == destinationTexture) {
  return false;
 }

 const auto &sourceDesc = sourceTexture->GetDesc();
 const auto &destinationDesc = destinationTexture->GetDesc();
 const auto &sourceViewDesc = sourceSRV->GetDesc();
 const auto &destinationViewDesc = destinationUAV->GetDesc();
 if (sourceViewDesc.ViewType != Diligent::TEXTURE_VIEW_SHADER_RESOURCE ||
     destinationViewDesc.ViewType != Diligent::TEXTURE_VIEW_UNORDERED_ACCESS ||
     sourceViewDesc.MostDetailedMip != 0 ||
     destinationViewDesc.MostDetailedMip != 0 ||
     sourceDesc.Type != Diligent::RESOURCE_DIM_TEX_2D ||
     destinationDesc.Type != Diligent::RESOURCE_DIM_TEX_2D ||
     sourceDesc.ArraySize != 1 || destinationDesc.ArraySize != 1 ||
     sourceDesc.Width != destinationDesc.Width ||
     sourceDesc.Height != destinationDesc.Height ||
     sourceDesc.Format != destinationDesc.Format ||
     (sourceDesc.Format != Diligent::TEX_FORMAT_RGBA16_FLOAT &&
      sourceDesc.Format != Diligent::TEX_FORMAT_RGBA32_FLOAT) ||
     sourceDesc.SampleCount != 1 || destinationDesc.SampleCount != 1 ||
     !region.validFor(sourceDesc.Width, sourceDesc.Height)) {
  return false;
 }

 impl_->submitQueuedDraws(context.RawPtr());

 const auto copyBox = [&](Diligent::Uint32 minX, Diligent::Uint32 maxX,
                          Diligent::Uint32 minY, Diligent::Uint32 maxY) {
  if (minX == maxX || minY == maxY) {
   return;
  }
  const Diligent::Box sourceBox{minX, maxX, minY, maxY};
  Diligent::CopyTextureAttribs copyAttrs = {};
  copyAttrs.pSrcTexture = sourceTexture;
  copyAttrs.pSrcBox = &sourceBox;
  copyAttrs.SrcTextureTransitionMode =
      Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  copyAttrs.pDstTexture = destinationTexture;
  copyAttrs.DstX = minX;
  copyAttrs.DstY = minY;
  copyAttrs.DstTextureTransitionMode =
      Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  context->CopyTexture(copyAttrs);
 };

 const Diligent::Uint32 right = region.x + region.width;
 const Diligent::Uint32 bottom = region.y + region.height;
 copyBox(0, sourceDesc.Width, 0, region.y);
 copyBox(0, sourceDesc.Width, bottom, sourceDesc.Height);
 copyBox(0, region.x, region.y, bottom);
 copyBox(right, sourceDesc.Width, region.y, bottom);
 return true;
}
bool ArtifactIRenderer::clearTextureRegion(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *outUAV,
    const ArtifactCore::ComputeRegion &region) const
{
 auto context = impl_->deviceManager_.immediateContext();
 if (!pipeline || !context) {
  return false;
 }
 impl_->submitQueuedDraws(context.RawPtr());
 return pipeline->clearRegion(context, outUAV, region);
}
bool ArtifactIRenderer::convertLayerToFloat(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *srcSRV,
    Diligent::ITextureView *outUAV,
    Diligent::Uint32 width,
    Diligent::Uint32 height) const
{
 auto ctx = impl_->deviceManager_.immediateContext();
 if (!pipeline || !ctx) {
  return false;
 }
 impl_->submitQueuedDraws(ctx.RawPtr());
 return pipeline->convertLayerToFloat(ctx, srcSRV, outUAV, width, height);
}
bool ArtifactIRenderer::convertLayerToFloat(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *srcSRV,
    Diligent::ITextureView *outUAV,
    Diligent::Uint32 width,
    Diligent::Uint32 height,
    const ArtifactCore::ComputeRegion &region) const
{
 auto ctx = impl_->deviceManager_.immediateContext();
 if (!pipeline || !ctx) {
  return false;
 }
 impl_->submitQueuedDraws(ctx.RawPtr());
 return pipeline->convertLayerToFloat(ctx, srcSRV, outUAV, width, height,
                                      region);
}
bool ArtifactIRenderer::applyTrackMatte(
    ArtifactCore::LayerBlendPipeline *pipeline,
    Diligent::ITextureView *layerSRV,
    Diligent::ITextureView *matteSrc0SRV,
    Diligent::ITextureView *matteSrc1SRV,
    Diligent::ITextureView *matteSrc2SRV,
    Diligent::ITextureView *outUAV,
    const ArtifactCore::MatteTrackParams &params,
    Diligent::Uint32 width,
    Diligent::Uint32 height,
    Diligent::ITextureView *priorMaskSRV,
    bool outputMaskOnly) const
{
 auto ctx = impl_->deviceManager_.immediateContext();
 if (!pipeline || !ctx) {
  return false;
 }
 impl_->submitQueuedDraws(ctx.RawPtr());
 return pipeline->applyTrackMatte(ctx, layerSRV, matteSrc0SRV,
                                  matteSrc1SRV, matteSrc2SRV,
                                  outUAV, params, width, height,
                                  priorMaskSRV, outputMaskOnly);
}
namespace {
static_assert(sizeof(ClonerGridDispatchParams) == 96);
static_assert(offsetof(ClonerGridDispatchParams, outputCapacity) == 28);
static_assert(offsetof(ClonerGridDispatchParams, outputOffset) == 32);
static_assert(offsetof(ClonerGridDispatchParams, distributionParamX) == 48);
static_assert(offsetof(ClonerGridDispatchParams, placementRotationStep) == 60);
static_assert(offsetof(ClonerGridDispatchParams, modifierTranslationX) == 64);
static_assert(offsetof(ClonerGridDispatchParams, modifierRotationDegrees) == 76);
static_assert(offsetof(ClonerGridDispatchParams, modifierScaleX) == 80);
static_assert(offsetof(ClonerGridDispatchParams, modifierScaleY) == 84);

constexpr char kClonerGridPlacementHlsl[] = R"hlsl(
struct CloneGridPlacementRecord
{
    float3 Offset;
    uint CloneIndex;
    uint Valid;
    float RotationDegrees;
    float2 LocalScale;
};

cbuffer ClonerGridParams
{
    uint Columns;
    uint Rows;
    uint Depth;
    uint CandidateCount;
    float SpacingX;
    float SpacingY;
    float SpacingZ;
    uint OutputCapacity;
    uint OutputOffset;
    float OutputOffsetPadding0;
    float OutputOffsetPadding1;
    float OutputOffsetPadding2;
    float3 DistributionParams;
    float RotationStep;
    float3 ModifierTranslation;
    float ModifierRotationDegrees;
    float2 ModifierScale;
    float Padding2;
    float Padding3;
};

RWStructuredBuffer<CloneGridPlacementRecord> g_ClonerGridOutput;

[numthreads(64, 1, 1)]
void main(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint candidateIndex = dispatchThreadId.x;
    if (candidateIndex == 0 && OutputOffset < OutputCapacity)
    {
        CloneGridPlacementRecord baseRecord;
        baseRecord.Offset = float3(0.0, 0.0, 0.0);
        baseRecord.CloneIndex = 0xffffffff;
        baseRecord.Valid = 1;
        baseRecord.RotationDegrees = 0.0;
        baseRecord.LocalScale = float2(1.0, 1.0);
        g_ClonerGridOutput[OutputOffset] = baseRecord;
    }
    if (candidateIndex >= CandidateCount)
        return;

    uint outputIndex = OutputOffset + candidateIndex + 1;
    if (outputIndex >= OutputCapacity)
        return;

    float3 offset;
    float rotationDegrees = 0.0;
    if (Rows == 0 && Depth == 0)
    {
        offset = DistributionParams * (candidateIndex + 1);
        rotationDegrees = RotationStep * (candidateIndex + 1);
    }
    else if (Rows == 0)
    {
        float angleStep = CandidateCount > 1
            ? (DistributionParams.z - DistributionParams.y) / (CandidateCount - 1)
            : 0.0;
        float placementAngle =
            DistributionParams.y + angleStep * candidateIndex;
        rotationDegrees = placementAngle + RotationStep * candidateIndex;
        float angleRadians = placementAngle * 0.017453292519943295;
        offset = float3(cos(angleRadians), sin(angleRadians), 0.0) *
                 DistributionParams.x;
    }
    else
    {
        uint x = candidateIndex % Columns;
        uint y = (candidateIndex / Columns) % Rows;
        uint z = candidateIndex / (Columns * Rows);
        float3 gridSize = float3((Columns - 1) * SpacingX,
                                 (Rows - 1) * SpacingY,
                                 (Depth - 1) * SpacingZ);
        offset = -0.5 * gridSize +
                 float3(x * SpacingX, y * SpacingY, z * SpacingZ);
        rotationDegrees = RotationStep;
    }

    if (any(ModifierTranslation != 0.0))
    {
        float2 modifierOffset = ModifierTranslation.xy;
        if (rotationDegrees != 0.0)
        {
            float modifierSine;
            float modifierCosine;
            sincos(rotationDegrees * 0.017453292519943295,
                   modifierSine, modifierCosine);
            modifierOffset = float2(
                ModifierTranslation.x * modifierCosine -
                    ModifierTranslation.y * modifierSine,
                ModifierTranslation.x * modifierSine +
                    ModifierTranslation.y * modifierCosine);
        }
        offset += float3(modifierOffset, ModifierTranslation.z);
    }
    rotationDegrees += ModifierRotationDegrees;

    CloneGridPlacementRecord record;
    record.Offset = offset;
    record.CloneIndex = candidateIndex;
    // CPU clone enumeration decides whether an identity transform is drawn.
    // Keep every in-range slot valid here so shader float rounding cannot
    // disagree with QMatrix4x4::isIdentity() and clip a CPU-selected clone.
    record.Valid = 1;
    record.RotationDegrees = rotationDegrees;
    record.LocalScale = ModifierScale;
    g_ClonerGridOutput[outputIndex] = record;
}
)hlsl";

const Diligent::ShaderResourceVariableDesc *clonerGridVariables(
    Diligent::Uint32 &count) {
  static Diligent::ShaderResourceVariableDesc vars[] = {
      {Diligent::SHADER_TYPE_COMPUTE, "ClonerGridParams",
       Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {Diligent::SHADER_TYPE_COMPUTE, "g_ClonerGridOutput",
       Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
  count = 2;
  return vars;
}

// Fixed-size parameter block for the viewport exposure/clipping stage.
struct ViewportExposureParams {
  float gain;
  float gamma;
  float saturation;
  float clippingWarningsEnabled;
  float underThreshold;
  float overThreshold;
  float pad0;
  float pad1;
};
static_assert(sizeof(ViewportExposureParams) == 32,
              "ViewportExposureParams must match the HLSL cbuffer layout");

// Returns a pointer to a function-local array so the raw pointer stored in
// ComputePipelineDesc stays valid for the duration of the build() call.
const ShaderResourceVariableDesc *viewportExposureVariables(Uint32 &count) {
  static ShaderResourceVariableDesc vars[] = {
      {SHADER_TYPE_COMPUTE, "ExposureParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_ExposureSrc", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_ExposureDst", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
  count = 3;
  return vars;
}

struct alignas(16) SmokeVolumeParams {
  Uint32 width;
  Uint32 height;
  Uint32 fieldWidth;
  Uint32 fieldHeight;
  float densityScale;
  float extinction;
  float flameScale;
  float flameGamma;
  float smokeR;
  float smokeG;
  float smokeB;
  float opacity;
  float ambientFill;
  float lightX;
  float lightY;
  float lightZ;
  float temporalPhaseSeconds;
  float detailStrength;
  float detailFrequency;
  float detailContrast;
  float denseR;
  float denseG;
  float denseB;
  float densityRampStart;
  float densityRampEnd;
  float densityRampStrength;
  float scatteringBrightness;
  float shadowDensity;
};
static_assert(sizeof(SmokeVolumeParams) == 112);

constexpr char kSmokeVolumeRaymarchHlsl[] = R"(
Texture2D<float> g_Density : register(t0);
Texture2D<float> g_Flame : register(t1);
RWTexture2D<float4> g_Output : register(u0);
SamplerState g_Sampler : register(s0);

cbuffer g_Params : register(b0) {
    uint Width;
    uint Height;
    uint FieldWidth;
    uint FieldHeight;
    float DensityScale;
    float Extinction;
    float FlameScale;
    float FlameGamma;
    float SmokeR;
    float SmokeG;
    float SmokeB;
    float Opacity;
    float AmbientFill;
    float LightX;
    float LightY;
    float LightZ;
    float TemporalPhaseSeconds;
    float DetailStrength;
    float DetailFrequency;
    float DetailContrast;
    float DenseR;
    float DenseG;
    float DenseB;
    float DensityRampStart;
    float DensityRampEnd;
    float DensityRampStrength;
    float ScatteringBrightness;
    float ShadowDensity;
};

float hashValueNoise(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

float valueNoise2(float2 p) {
    float2 cell = floor(p);
    float2 blend = frac(p);
    blend = blend * blend * (3.0 - 2.0 * blend);
    float a = hashValueNoise(float3(cell, 0.371));
    float b = hashValueNoise(float3(cell + float2(1.0, 0.0), 0.371));
    float c = hashValueNoise(float3(cell + float2(0.0, 1.0), 0.371));
    float d = hashValueNoise(float3(cell + 1.0, 0.371));
    return lerp(lerp(a, b, blend.x), lerp(c, d, blend.x), blend.y);
}

float2 warpedFieldUv(float3 position) {
    float zNorm = position.z * 2.0 - 1.0;
    float2 fieldCell = position.xy * (float2(FieldWidth, FieldHeight) - 1.0);
    float2 broad = float2(
        valueNoise2(0.13 * fieldCell + float2(4.0, -2.0) * zNorm + 7.0),
        valueNoise2(0.13 * fieldCell + float2(-2.0, 4.0) * zNorm + 21.0));
    float2 fine = float2(
        valueNoise2(0.4 * fieldCell + float2(-7.0, 3.0) * zNorm),
        valueNoise2(0.4 * fieldCell + float2(3.0, -7.0) * zNorm));
    float2 warp = (broad - 0.5) * 5.0 + (fine - 0.5) * 1.6;
    return position.xy + warp / max(float2(FieldWidth, FieldHeight) - 1.0, 1.0);
}

float depthEnvelope(float z) {
    float zNorm = z * 2.0 - 1.0;
    return exp(-2.5 * zNorm * zNorm);
}

float sampleDensity(float3 position, out float rawFieldDensity) {
    float2 fieldUv = warpedFieldUv(position);
    float baseDensity = g_Density.SampleLevel(g_Sampler, fieldUv, 0);
    rawFieldDensity = baseDensity;
    float detailMultiplier = 1.0;
    if (DetailStrength > 0.0001) {
        float zNorm = position.z * 2.0 - 1.0;
        float2 fieldCell = fieldUv * (float2(FieldWidth, FieldHeight) - 1.0);
        float2 detailCoord = fieldCell * DetailFrequency +
            float2(zNorm * 4.7 + TemporalPhaseSeconds * 0.31,
                   -zNorm * 3.9 - TemporalPhaseSeconds * 0.23);
        float detailNoise = valueNoise2(detailCoord);
        float detailShape = saturate(
            (detailNoise - 0.5) * (1.0 + DetailContrast * 4.0) + 0.5);
        detailMultiplier = lerp(
            1.0, lerp(0.35, 1.65, detailShape), saturate(DetailStrength));
    }
    return baseDensity * detailMultiplier * depthEnvelope(position.z) / 0.55;
}

float sampleFlame(float3 position) {
    return g_Flame.SampleLevel(g_Sampler, warpedFieldUv(position), 0) *
           depthEnvelope(position.z);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= Width || id.y >= Height) return;
    float2 uv = (float2(id.xy) + 0.5) / float2(Width, Height);
    float3 lightDir = normalize(float3(LightX, LightY, LightZ));
    float transmittance = 1.0;
    float flameTransmittance = 1.0;
    float3 radiance = 0.0;
    // The source field is 2D, so depth samples also provide the parallax
    // structure that keeps the volume from reading as a flat sprite. Use
    // enough slices to resolve the depth-dependent warp at viewport size.
    const uint depthSteps = 32;
    const uint shadowSteps = 4;
    const float rayStep = 1.0 / float(depthSteps);
    [loop]
    for (uint step = 0; step < depthSteps; ++step) {
        float z = (float(step) + 0.5) * rayStep;
        float3 position = float3(uv, z);
        float rawFieldDensity = 0.0;
        float density = sampleDensity(position, rawFieldDensity) * DensityScale;
        float flame = pow(saturate(sampleFlame(position)),
                          max(0.1, FlameGamma)) * FlameScale;
        float flameAlpha = 1.0 - exp(-flame * rayStep);
        radiance += transmittance * flameAlpha *
                    float3(1.0, 0.24, 0.025) * 2.5;
        flameTransmittance *= 1.0 - flameAlpha;
        if (density > 1.0e-5) {
            float opticalDepth = 0.0;
            [unroll]
            for (uint shadowStep = 1; shadowStep <= shadowSteps;
                 ++shadowStep) {
                float3 shadowPosition = position + lightDir *
                    (float(shadowStep) * 0.055);
                if (any(shadowPosition < 0.0) ||
                    any(shadowPosition > 1.0)) break;
                float shadowFieldDensity = 0.0;
                opticalDepth += sampleDensity(shadowPosition,
                    shadowFieldDensity) * ShadowDensity * 0.055;
            }
            float lightTransmittance = exp(-opticalDepth);
            float illumination = AmbientFill +
                (1.0 - AmbientFill) * lightTransmittance;
            float alpha = 1.0 - exp(-density * Extinction * rayStep);
            float rampRange = max(1.0e-4,
                DensityRampEnd - DensityRampStart);
            float denseMix = saturate((rawFieldDensity - DensityRampStart) /
                rampRange) * saturate(DensityRampStrength);
            float3 smokeTint = lerp(float3(SmokeR, SmokeG, SmokeB),
                float3(DenseR, DenseG, DenseB), denseMix);
            radiance += transmittance * alpha * illumination *
                        smokeTint * ScatteringBrightness;
            transmittance *= 1.0 - alpha;
        }
    }
    float alpha = (1.0 - transmittance * flameTransmittance) * Opacity;
    float3 straightColor = alpha > 1.0e-5
        ? radiance / max(1.0e-5, 1.0 - transmittance * flameTransmittance)
        : 0.0;
    g_Output[id.xy] = float4(straightColor, alpha);
}
)";

const ShaderResourceVariableDesc *smokeVolumeVariables(Uint32 &count) {
  static ShaderResourceVariableDesc vars[] = {
      {SHADER_TYPE_COMPUTE, "g_Params", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Density", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Flame", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Output", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Sampler", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
  count = 5;
  return vars;
}
} // namespace

bool ArtifactIRenderer::Impl::initializeClonerGridPlacement() {
  if (clonerGridReady_ && clonerGridExecutor_ &&
      clonerGridExecutor_->ready() && clonerGridParams_ && clonerGridOutput_) {
    return true;
  }
  if (!shaderManager_.hasClonerSpriteTransformPipeline() ||
      !submitter_.clonerSpriteGpuReady()) {
    return false;
  }
  auto device = deviceManager_.device();
  if (!device || !gpuContext_) {
    return false;
  }

  Diligent::Uint32 variableCount = 0;
  ArtifactCore::ComputePipelineDesc desc;
  desc.name = "Cloner Grid Placement/PSO";
  desc.shaderSource = kClonerGridPlacementHlsl;
  desc.entryPoint = "main";
  desc.sourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
  desc.variables = clonerGridVariables(variableCount);
  desc.variableCount = variableCount;
  desc.defaultVariableType =
      Diligent::SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  auto executor =
      std::make_unique<ArtifactCore::ComputeExecutor>(*gpuContext_);
  if (!executor->build(desc) ||
      !executor->createShaderResourceBinding(true)) {
    return false;
  }

  Diligent::BufferDesc paramsDesc;
  paramsDesc.Name = "Cloner Grid Placement/Params";
  paramsDesc.Size = sizeof(ClonerGridDispatchParams);
  paramsDesc.Usage = Diligent::USAGE_DYNAMIC;
  paramsDesc.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
  paramsDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
  Diligent::RefCntAutoPtr<Diligent::IBuffer> paramsBuffer;
  device->CreateBuffer(paramsDesc, nullptr, &paramsBuffer);
  if (!paramsBuffer) {
    return false;
  }

  Diligent::BufferDesc outputDesc;
  outputDesc.Name = "Cloner Grid Placement/Output";
  outputDesc.Size = static_cast<Diligent::Uint64>(
      kClonerGridOutputCapacity) * sizeof(ClonerGridPlacementRecord);
  outputDesc.Usage = Diligent::USAGE_DEFAULT;
  outputDesc.BindFlags = Diligent::BIND_SHADER_RESOURCE |
                         Diligent::BIND_UNORDERED_ACCESS;
  outputDesc.Mode = Diligent::BUFFER_MODE_STRUCTURED;
  outputDesc.ElementByteStride = sizeof(ClonerGridPlacementRecord);
  Diligent::RefCntAutoPtr<Diligent::IBuffer> outputBuffer;
  device->CreateBuffer(outputDesc, nullptr, &outputBuffer);
  if (!outputBuffer) {
    return false;
  }

  auto *outputUav = outputBuffer->GetDefaultView(
      Diligent::BUFFER_VIEW_UNORDERED_ACCESS);
  if (!outputUav ||
      !executor->setBuffer("ClonerGridParams", paramsBuffer.RawPtr()) ||
      !executor->setBufferView("g_ClonerGridOutput", outputUav)) {
    return false;
  }

  clonerGridExecutor_ = std::move(executor);
  clonerGridParams_ = std::move(paramsBuffer);
  clonerGridOutput_ = std::move(outputBuffer);
  clonerGridOutputCursor_ = 0;
  ++clonerGridBatchGeneration_;
  clonerGridReady_ = true;
  return true;
}

bool ArtifactIRenderer::Impl::initializeViewportExposure() {
  auto device = deviceManager_.device();
  if (!device || !gpuContext_) {
    return false;
  }

  Diligent::Uint32 variableCount = 0;
  auto *variables = viewportExposureVariables(variableCount);
  ArtifactCore::ComputePipelineDesc desc;
  desc.name = "Viewport Exposure PSO";
  desc.shaderSource = g_viewportExposureCS.constData();
  desc.entryPoint = "main";
  desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
  desc.variables = variables;
  desc.variableCount = variableCount;
  desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  auto executor = std::make_unique<ArtifactCore::ComputeExecutor>(*gpuContext_);
  if (!executor->build(desc) || !executor->createShaderResourceBinding(true)) {
    qWarning() << "[ArtifactIRenderer] viewport display-adjustment PSO build failed; "
                  "exposure and clipping warnings disabled";
    return false;
  }

  BufferDesc cbDesc;
  cbDesc.Name = "Viewport Exposure/Params";
  cbDesc.Size = sizeof(ViewportExposureParams);
  cbDesc.Usage = USAGE_DYNAMIC;
  cbDesc.BindFlags = BIND_UNIFORM_BUFFER;
  cbDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
  Diligent::RefCntAutoPtr<Diligent::IBuffer> paramsBuffer;
  device->CreateBuffer(cbDesc, nullptr, &paramsBuffer);
  if (!paramsBuffer) {
    qWarning() << "[ArtifactIRenderer] viewport display-adjustment params buffer "
                  "creation failed; exposure and clipping warnings disabled";
    return false;
  }

  viewportExposureExecutor_ = std::move(executor);
  viewportExposureParams_ = std::move(paramsBuffer);
  viewportExposureReady_ = true;
  return true;
}

void ArtifactIRenderer::Impl::resetSmokeVolumePass() {
  smokeVolumeExecutor_.reset();
  smokeVolumeParams_.Release();
  smokeVolumeDensitySRV_.Release();
  smokeVolumeDensityTexture_.Release();
  smokeVolumeFlameSRV_.Release();
  smokeVolumeFlameTexture_.Release();
  smokeVolumeSampler_.Release();
  for (auto &slot : smokeVolumeOutputs_) slot = SmokeVolumeOutputSlot{};
  smokeVolumeFieldWidth_ = 0;
  smokeVolumeFieldHeight_ = 0;
  smokeVolumeOutputCursor_ = 0;
  smokeVolumeInitializationFailed_ = false;
}

bool ArtifactIRenderer::Impl::initializeSmokeVolumePass() {
  if (smokeVolumeExecutor_ && smokeVolumeParams_ && smokeVolumeSampler_)
    return true;
  if (smokeVolumeInitializationFailed_) return false;
  auto device = deviceManager_.device();
  if (!device || !gpuContext_) return false;

  Uint32 variableCount = 0;
  auto *variables = smokeVolumeVariables(variableCount);
  ArtifactCore::ComputePipelineDesc desc;
  desc.name = "Layer Smoke 2.5D Volume PSO";
  desc.shaderSource = kSmokeVolumeRaymarchHlsl;
  desc.entryPoint = "CSMain";
  desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
  desc.variables = variables;
  desc.variableCount = variableCount;
  desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  auto executor = std::make_unique<ArtifactCore::ComputeExecutor>(*gpuContext_);
  if (!executor->build(desc) || !executor->createShaderResourceBinding(true)) {
    smokeVolumeInitializationFailed_ = true;
    qWarning() << "[ArtifactIRenderer] smoke volume PSO build failed;"
                  " particle rendering remains active";
    return false;
  }

  BufferDesc paramsDesc;
  paramsDesc.Name = "Layer Smoke 2.5D Volume/Params";
  paramsDesc.Size = sizeof(SmokeVolumeParams);
  paramsDesc.Usage = USAGE_DYNAMIC;
  paramsDesc.BindFlags = BIND_UNIFORM_BUFFER;
  paramsDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
  RefCntAutoPtr<IBuffer> params;
  device->CreateBuffer(paramsDesc, nullptr, &params);
  if (!params) {
    smokeVolumeInitializationFailed_ = true;
    qWarning() << "[ArtifactIRenderer] smoke volume parameter buffer creation failed;"
                  " particle rendering remains active";
    return false;
  }

  SamplerDesc samplerDesc;
  samplerDesc.MinFilter = FILTER_TYPE_LINEAR;
  samplerDesc.MagFilter = FILTER_TYPE_LINEAR;
  samplerDesc.MipFilter = FILTER_TYPE_LINEAR;
  samplerDesc.AddressU = TEXTURE_ADDRESS_CLAMP;
  samplerDesc.AddressV = TEXTURE_ADDRESS_CLAMP;
  samplerDesc.AddressW = TEXTURE_ADDRESS_CLAMP;
  RefCntAutoPtr<ISampler> sampler;
  device->CreateSampler(samplerDesc, &sampler);
  if (!sampler || !executor->setBuffer("g_Params", params) ||
      !executor->setSampler("g_Sampler", sampler)) {
    smokeVolumeInitializationFailed_ = true;
    qWarning() << "[ArtifactIRenderer] smoke volume sampler setup failed;"
                  " particle rendering remains active";
    return false;
  }

  smokeVolumeExecutor_ = std::move(executor);
  smokeVolumeParams_ = std::move(params);
  smokeVolumeSampler_ = std::move(sampler);
  return true;
}

bool ArtifactIRenderer::Impl::drawSmokeVolumeField(
    const float *densityField, const float *flameLifetimeField,
    const int fieldWidth, const int fieldHeight,
    const QRectF &localBounds, const QMatrix4x4 &transform,
    const FloatColor &smokeColor, const float opacity,
    const float temporalPhaseSeconds, const float detailStrength,
    const SmokeVolumeLook& look) {
  if (!densityField || !flameLifetimeField ||
      fieldWidth <= 1 || fieldHeight <= 1 ||
      fieldWidth > 4096 || fieldHeight > 4096 || !localBounds.isValid() ||
      localBounds.width() <= 0.0 || localBounds.height() <= 0.0 ||
      !std::isfinite(opacity) || opacity <= 0.0f ||
      !std::isfinite(temporalPhaseSeconds) ||
      !std::isfinite(detailStrength) ||
      !std::isfinite(look.denseColor.r()) ||
      !std::isfinite(look.denseColor.g()) ||
      !std::isfinite(look.denseColor.b()) ||
      !std::isfinite(look.densityRampStart) ||
      !std::isfinite(look.densityRampEnd) ||
      !std::isfinite(look.densityRampStrength) ||
      !std::isfinite(look.scatteringBrightness) ||
      !std::isfinite(look.shadowDensity) ||
      !std::isfinite(look.detailFrequency) ||
        !std::isfinite(look.detailContrast) ||
      deferredPacketRecordWorker_.contextWorkInProgress()) {
    return false;
  }
  if (!initializeSmokeVolumePass()) return false;
  auto device = deviceManager_.device();
  auto context = deviceManager_.immediateContext();
  if (!device || !context) return false;

  const Uint32 safeFieldWidth = static_cast<Uint32>(fieldWidth);
  const Uint32 safeFieldHeight = static_cast<Uint32>(fieldHeight);
  if (!smokeVolumeDensityTexture_ || !smokeVolumeFlameTexture_ ||
      smokeVolumeFieldWidth_ != safeFieldWidth ||
      smokeVolumeFieldHeight_ != safeFieldHeight) {
    TextureDesc fieldDesc;
    fieldDesc.Name = "Layer Smoke 2.5D Volume/Source Field";
    fieldDesc.Type = RESOURCE_DIM_TEX_2D;
    fieldDesc.Width = safeFieldWidth;
    fieldDesc.Height = safeFieldHeight;
    fieldDesc.MipLevels = 1;
    fieldDesc.Format = TEX_FORMAT_R32_FLOAT;
    fieldDesc.Usage = USAGE_DEFAULT;
    fieldDesc.BindFlags = BIND_SHADER_RESOURCE;
    RefCntAutoPtr<ITexture> densityTexture;
    RefCntAutoPtr<ITexture> flameTexture;
    device->CreateTexture(fieldDesc, nullptr, &densityTexture);
    device->CreateTexture(fieldDesc, nullptr, &flameTexture);
    if (!densityTexture || !flameTexture) return false;
    smokeVolumeDensitySRV_ = densityTexture->GetDefaultView(
        TEXTURE_VIEW_SHADER_RESOURCE);
    smokeVolumeFlameSRV_ = flameTexture->GetDefaultView(
        TEXTURE_VIEW_SHADER_RESOURCE);
    if (!smokeVolumeDensitySRV_ || !smokeVolumeFlameSRV_) return false;
    smokeVolumeDensityTexture_ = std::move(densityTexture);
    smokeVolumeFlameTexture_ = std::move(flameTexture);
    smokeVolumeFieldWidth_ = safeFieldWidth;
    smokeVolumeFieldHeight_ = safeFieldHeight;
  }

  const auto outputDimension = [](const double value) {
    return static_cast<Uint32>(std::clamp(
        std::ceil(value), 1.0,
        static_cast<double>(kSmokeVolumeMaximumOutputDimension)));
  };
  const Uint32 outputWidth = outputDimension(localBounds.width());
  const Uint32 outputHeight = outputDimension(localBounds.height());
  if (smokeVolumeOutputCursor_ >= kSmokeVolumeOutputSlotCount) {
    if (!submitQueuedDrawsBeforeTextureOverwrite(this)) return false;
    smokeVolumeOutputCursor_ = 0;
  }
  auto &slot = smokeVolumeOutputs_[smokeVolumeOutputCursor_++];
  if (!slot.texture || slot.width != outputWidth ||
      slot.height != outputHeight) {
    if (!submitQueuedDrawsBeforeTextureOverwrite(this)) return false;
    TextureDesc outputDesc;
    outputDesc.Name = "Layer Smoke 2.5D Volume/Output";
    outputDesc.Type = RESOURCE_DIM_TEX_2D;
    outputDesc.Width = outputWidth;
    outputDesc.Height = outputHeight;
    outputDesc.MipLevels = 1;
    outputDesc.Format = TEX_FORMAT_RGBA16_FLOAT;
    outputDesc.Usage = USAGE_DEFAULT;
    outputDesc.BindFlags = BIND_UNORDERED_ACCESS | BIND_SHADER_RESOURCE;
    RefCntAutoPtr<ITexture> texture;
    device->CreateTexture(outputDesc, nullptr, &texture);
    if (!texture) return false;
    auto *uav = texture->GetDefaultView(TEXTURE_VIEW_UNORDERED_ACCESS);
    auto *srv = texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
    if (!uav || !srv) return false;
    slot.texture = std::move(texture);
    slot.uav = uav;
    slot.srv = srv;
    slot.width = outputWidth;
    slot.height = outputHeight;
  }

  const Box fieldBox(0, safeFieldWidth, 0, safeFieldHeight, 0, 1);
  TextureSubResData densityData;
  densityData.pData = const_cast<float *>(densityField);
  densityData.Stride = safeFieldWidth * sizeof(float);
  context->UpdateTexture(
      smokeVolumeDensityTexture_.RawPtr(), 0, 0, fieldBox, densityData,
      RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
      RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  TextureSubResData flameData;
  flameData.pData = const_cast<float *>(flameLifetimeField);
  flameData.Stride = safeFieldWidth * sizeof(float);
  context->UpdateTexture(
      smokeVolumeFlameTexture_.RawPtr(), 0, 0, fieldBox, flameData,
      RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
      RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

  SmokeVolumeParams params{
      outputWidth, outputHeight, safeFieldWidth, safeFieldHeight,
      6.0f, 1.7f, 3.0f, 1.4f,
      smokeColor.r(), smokeColor.g(), smokeColor.b(),
      std::clamp(opacity, 0.0f, 1.0f),
      0.3f, -0.42f, 0.62f, 0.66f,
      temporalPhaseSeconds, std::clamp(detailStrength, 0.0f, 1.0f),
      std::clamp(look.detailFrequency, 0.1f, 2.0f),
      std::clamp(look.detailContrast, 0.0f, 1.0f),
      look.denseColor.r(), look.denseColor.g(), look.denseColor.b(),
      look.densityRampStart, look.densityRampEnd,
      std::clamp(look.densityRampStrength, 0.0f, 1.0f),
      std::clamp(look.scatteringBrightness, 0.0f, 8.0f),
      std::clamp(look.shadowDensity, 0.0f, 8.0f)};
  void *mapped = nullptr;
  context->MapBuffer(
      smokeVolumeParams_.RawPtr(), MAP_WRITE, MAP_FLAG_DISCARD, mapped);
  if (!mapped) return false;
  std::memcpy(mapped, &params, sizeof(params));
  context->UnmapBuffer(smokeVolumeParams_.RawPtr(), MAP_WRITE);
  auto *outputUav = slot.uav.RawPtr();
  if (!smokeVolumeExecutor_->setBuffer(
          "g_Params", smokeVolumeParams_.RawPtr()) ||
      !smokeVolumeExecutor_->setTextureView(
          "g_Density", smokeVolumeDensitySRV_) ||
      !smokeVolumeExecutor_->setTextureView("g_Flame", smokeVolumeFlameSRV_) ||
      !smokeVolumeExecutor_->setTextureView("g_Output", outputUav)) {
    return false;
  }
  smokeVolumeExecutor_->dispatch(
      context.RawPtr(), ArtifactCore::ComputeExecutor::makeDispatchAttribs(
          outputWidth, outputHeight, 1, 8, 8, 1),
      RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  primitiveRenderer_.drawSpriteTransformed(
      static_cast<float>(localBounds.x()),
      static_cast<float>(localBounds.y()),
      static_cast<float>(localBounds.width()),
      static_cast<float>(localBounds.height()), transform,
      slot.srv.RawPtr(), 1.0f);
  return true;
}

bool ArtifactIRenderer::Impl::ensureViewportDisplayPostProcess() {
  if (!viewportDisplayLutEnabled_ || viewportDisplayLutEdge_ <= 1 ||
      viewportDisplayLut_.isEmpty()) {
    return false;
  }

  auto device = deviceManager_.device();
  auto context = deviceManager_.immediateContext();
  if (!device || !context) return false;

  if (!gpuContext_) {
    gpuContext_ = std::make_unique<ArtifactCore::GpuContext>(device, context);
  }
  if (!viewportDisplayPostProcess_) {
    viewportDisplayPostProcess_ =
        std::make_unique<ArtifactFinalPostProcess>(*gpuContext_);
    viewportDisplayLutNeedsUpload_ = true;
  }
  if (viewportDisplayLutNeedsUpload_) {
    viewportDisplayPostProcess_->updateFromColorLUT(
        viewportDisplayLut_.constData(), viewportDisplayLutEdge_);
    viewportDisplayPostProcess_->setLUTInputDomain(
        viewportDisplayLutInputMin_, viewportDisplayLutInputMax_);
    viewportDisplayPostProcess_->setViewTransformEnabled(true);
    viewportDisplayLutNeedsUpload_ = false;
  }
  return viewportDisplayPostProcess_->hasActiveLUT();
}

void ArtifactIRenderer::Impl::updateViewportDisplayLut(
    const float *data, const int edge, const float inputMin,
    const float inputMax) {
  constexpr int kMaximumViewportDisplayLutEdge = 65;
  if (!data || edge <= 1 || edge > kMaximumViewportDisplayLutEdge ||
      !std::isfinite(inputMin) || !std::isfinite(inputMax) ||
      inputMax <= inputMin) {
    clearViewportDisplayLut();
    return;
  }

  const auto edgeSize = static_cast<std::size_t>(edge);
  const auto valueCount = edgeSize * edgeSize * edgeSize * 3;
  viewportDisplayLut_.resize(static_cast<qsizetype>(valueCount));
  std::copy_n(data, valueCount, viewportDisplayLut_.begin());
  viewportDisplayLutEdge_ = edge;
  viewportDisplayLutInputMin_ = inputMin;
  viewportDisplayLutInputMax_ = inputMax;
  viewportDisplayLutEnabled_ = true;
  viewportDisplayLutNeedsUpload_ = true;
  (void)ensureViewportDisplayPostProcess();
}

void ArtifactIRenderer::Impl::clearViewportDisplayLut() {
  viewportDisplayLut_.clear();
  viewportDisplayLutEdge_ = 0;
  viewportDisplayLutEnabled_ = false;
  viewportDisplayLutNeedsUpload_ = false;
  if (viewportDisplayPostProcess_) {
    viewportDisplayPostProcess_->clearLUT();
    viewportDisplayPostProcess_->setViewTransformEnabled(false);
  }
}

ITextureView *ArtifactIRenderer::Impl::applyViewportDisplayTransform(
    ITextureView *source, ITextureView *destination, const int width,
    const int height) {
  if (!source || !destination || width <= 0 || height <= 0 ||
      !ensureViewportDisplayPostProcess()) {
    return source;
  }
  auto context = deviceManager_.immediateContext();
  if (!context) return source;
  return viewportDisplayPostProcess_->apply(context.RawPtr(), source,
                                             destination, width, height)
      ? destination
      : source;
}

bool ArtifactIRenderer::applyViewportExposure(
    Diligent::ITextureView *srcSRV,
    Diligent::ITextureView *dstUAV,
    Diligent::Uint32 width,
    Diligent::Uint32 height,
    float gainStops,
    float gamma,
    float saturation,
    bool clippingWarningsEnabled,
    float underThreshold,
    float overThreshold) const {
  if (!srcSRV || !dstUAV || width == 0 || height == 0) {
    return false;
  }
  // Aliasing src and dst would make the dispatch read what it writes.
  if (srcSRV == dstUAV) {
    return false;
  }
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!ctx) {
    return false;
  }

  auto &executor = impl_->viewportExposureExecutor_;
  auto paramsBuffer = impl_->viewportExposureParams_.RawPtr();
  if (!impl_->viewportExposureReady_ || !executor || !paramsBuffer) {
    return false;
  }

  // Exact identity at the documented exposure defaults when clipping warnings
  // are disabled, so the stage can stay enabled without changing presentation.
  auto *destinationTexture = dstUAV->GetTexture();
  if (!destinationTexture) {
    return false;
  }
  const auto &destinationDesc = destinationTexture->GetDesc();
  const bool preserveHdr = destinationDesc.Format == TEX_FORMAT_RGBA16_FLOAT ||
                           destinationDesc.Format == TEX_FORMAT_RGBA32_FLOAT;
  const ViewportExposureParams params{
      gainStops, gamma, saturation, clippingWarningsEnabled ? 1.0f : 0.0f,
      underThreshold, overThreshold, preserveHdr ? 1.0f : 0.0f, 0.0f};
  void *mapped = nullptr;
  ctx->MapBuffer(paramsBuffer, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
  if (!mapped) {
    return false;
  }
  std::memcpy(mapped, &params, sizeof(params));
  ctx->UnmapBuffer(paramsBuffer, MAP_WRITE);

  if (!executor->setBuffer("ExposureParams", paramsBuffer) ||
      !executor->setTextureView("g_ExposureSrc", srcSRV) ||
      !executor->setTextureView("g_ExposureDst", dstUAV)) {
    return false;
  }
  impl_->submitQueuedDraws(ctx.RawPtr());
  executor->dispatch(ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                               width, height, 1, 8, 8, 1),
                     RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  return true;
}

bool ArtifactIRenderer::initializeClonerGridPlacementGpu() {
  return impl_ && impl_->initializeClonerGridPlacement();
}

bool ArtifactIRenderer::clonerGridPlacementGpuReady() const {
  return impl_ && impl_->clonerGridReady_ && impl_->clonerGridExecutor_ &&
         impl_->clonerGridExecutor_->ready() &&
         impl_->clonerGridParams_ && impl_->clonerGridOutput_ &&
         impl_->shaderManager_.hasClonerSpriteTransformPipeline() &&
         impl_->submitter_.clonerSpriteGpuReady();
}

bool ArtifactIRenderer::dispatchClonerGridPlacement(
    std::uint32_t columns, std::uint32_t rows, std::uint32_t depth,
    float spacingX, float spacingY, float spacingZ,
    float placementRotationStep,
    float modifierTranslationX, float modifierTranslationY,
    float modifierTranslationZ,
    float modifierRotationDegrees,
    float modifierScaleX, float modifierScaleY,
    ClonerGridPlacementRange &outputRange) const {
  outputRange = {};
  const bool linear = rows == 0 && depth == 0;
  const bool radial = rows == 0 && depth == 1;
  if (!impl_ || !impl_->clonerGridReady_ ||
      !impl_->clonerGridExecutor_ || !impl_->clonerGridExecutor_->ready() ||
      !impl_->clonerGridParams_ || !impl_->clonerGridOutput_ ||
      columns == 0 || (!linear && !radial && (rows == 0 || depth == 0))) {
    return false;
  }
  if (!std::isfinite(spacingX) || !std::isfinite(spacingY) ||
      !std::isfinite(spacingZ) || !std::isfinite(placementRotationStep) ||
      !std::isfinite(modifierTranslationX) ||
      !std::isfinite(modifierTranslationY) ||
      !std::isfinite(modifierTranslationZ) ||
      !std::isfinite(modifierRotationDegrees) ||
      !std::isfinite(modifierScaleX) || !std::isfinite(modifierScaleY)) {
    return false;
  }
  const auto hasFiniteGridExtent = [](std::uint32_t count, float spacing) {
    const double extent = static_cast<double>(count - 1u) *
                          static_cast<double>(spacing);
    return std::isfinite(extent) &&
           std::abs(extent) <=
               static_cast<double>(std::numeric_limits<float>::max());
  };
  if (!(linear
            ? std::isfinite(static_cast<double>(columns) * spacingX) &&
                  std::abs(static_cast<double>(columns) * spacingX) <=
                      static_cast<double>(std::numeric_limits<float>::max()) &&
                  std::isfinite(static_cast<double>(columns) * spacingY) &&
                  std::abs(static_cast<double>(columns) * spacingY) <=
                      static_cast<double>(std::numeric_limits<float>::max()) &&
                  std::isfinite(static_cast<double>(columns) * spacingZ) &&
                  std::abs(static_cast<double>(columns) * spacingZ) <=
                      static_cast<double>(std::numeric_limits<float>::max())
            : radial
                  ? std::isfinite(spacingX) && std::isfinite(spacingY) &&
                        std::isfinite(spacingZ)
                  : hasFiniteGridExtent(columns, spacingX) &&
                  hasFiniteGridExtent(rows, spacingY) &&
                  hasFiniteGridExtent(depth, spacingZ))) {
    return false;
  }

  constexpr auto maxUint64 = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t candidateCount64 = columns;
  if (!linear && !radial) {
    if (rows > maxUint64 / candidateCount64) {
      return false;
    }
    candidateCount64 *= rows;
    if (depth > maxUint64 / candidateCount64) {
      return false;
    }
    candidateCount64 *= depth;
  }
  if (candidateCount64 > std::numeric_limits<std::uint32_t>::max() - 1u ||
      impl_->clonerGridOutputCursor_ > Impl::kClonerGridOutputCapacity ||
      candidateCount64 + 1u >
          Impl::kClonerGridOutputCapacity - impl_->clonerGridOutputCursor_) {
    return false;
  }
  auto *outputBuffer = impl_->clonerGridOutput_.RawPtr();
  const auto &outputDesc = outputBuffer->GetDesc();
  const auto outputCapacity = Impl::kClonerGridOutputCapacity;
  const std::uint64_t requiredBytes =
      static_cast<std::uint64_t>(outputCapacity) *
      sizeof(ClonerGridPlacementRecord);
  if (outputDesc.Mode != Diligent::BUFFER_MODE_STRUCTURED ||
      outputDesc.ElementByteStride != sizeof(ClonerGridPlacementRecord) ||
      outputDesc.Size < requiredBytes ||
      (outputDesc.BindFlags & (Diligent::BIND_SHADER_RESOURCE |
                               Diligent::BIND_UNORDERED_ACCESS)) !=
          (Diligent::BIND_SHADER_RESOURCE |
           Diligent::BIND_UNORDERED_ACCESS)) {
    return false;
  }

  const auto candidateCount =
      static_cast<std::uint32_t>(candidateCount64);
  const ClonerGridDispatchParams params{
      columns, rows, depth, candidateCount,
      spacingX, spacingY, spacingZ, outputCapacity,
      impl_->clonerGridOutputCursor_, 0.0f, 0.0f, 0.0f,
      (linear || radial) ? spacingX : 0.0f,
      (linear || radial) ? spacingY : 0.0f,
      (linear || radial) ? spacingZ : 0.0f,
      placementRotationStep, modifierTranslationX, modifierTranslationY,
      modifierTranslationZ, modifierRotationDegrees, modifierScaleX,
      modifierScaleY, 0.0f};
  auto &executor = impl_->clonerGridExecutor_;
  ClonerGridDispatchPkt dispatchPacket;
  dispatchPacket.params = params;
  dispatchPacket.pPSO = executor->pipelineState();
  dispatchPacket.pSRB = executor->shaderResourceBinding();
  dispatchPacket.paramsBuffer = impl_->clonerGridParams_.RawPtr();
  dispatchPacket.outputBuffer = outputBuffer;
  if (!dispatchPacket.pPSO || !dispatchPacket.pSRB) {
    return false;
  }

  const std::size_t dispatchPacketIndex = impl_->cmdBuf_.size();
  if (!impl_->cmdBuf_.tryAppend(std::move(dispatchPacket))) {
    return false;
  }
  outputRange.buffer = outputBuffer;
  outputRange.firstIndex = impl_->clonerGridOutputCursor_;
  outputRange.count = candidateCount + 1u;
  outputRange.dispatchPacketIndex = dispatchPacketIndex;
  outputRange.batchGeneration = impl_->clonerGridBatchGeneration_;
  outputRange.rotationAware = radial || placementRotationStep != 0.0f ||
      modifierRotationDegrees != 0.0f || modifierScaleX != 1.0f ||
      modifierScaleY != 1.0f;
  impl_->clonerGridOutputCursor_ += outputRange.count;
  return true;
}

 Diligent::RefCntAutoPtr<Diligent::IRenderDevice> ArtifactIRenderer::device() const
 { return impl_->deviceManager_.device(); }
 Diligent::RefCntAutoPtr<Diligent::IDeviceContext> ArtifactIRenderer::immediateContext() const
 { return impl_->deviceManager_.immediateContext(); }
 Diligent::ITextureView* ArtifactIRenderer::layerTextureView() const
 {
  if (auto* rtv = impl_->activeColorView()) {
   if (auto* tex = rtv->GetTexture()) {
    return tex->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
   }
  }
  return nullptr;
 }
 Diligent::ITextureView* ArtifactIRenderer::layerRenderTargetView() const
 { return impl_->activeColorView(); }
 Diligent::ITextureView* ArtifactIRenderer::rayTracingOutputTextureView() const
 { return impl_->rayTracingManager_ ? impl_->rayTracingManager_->traceOutputSRV() : nullptr; }
 ArtifactCore::IRayTracingManager* ArtifactIRenderer::rayTracingManager() const
 { return impl_->rayTracingManager_.get(); }
 void ArtifactIRenderer::setOverrideRTV(Diligent::ITextureView* rtv)
 {
  impl_->setRenderTargetOverrides(rtv, impl_->m_overrideDepthDSV);
 }

 void ArtifactIRenderer::setOverrideDSV(Diligent::ITextureView* dsv)
 {
  impl_->setRenderTargetOverrides(impl_->m_overrideColorRTV, dsv);
 }

 // Offscreen rendering for group layers
 void* ArtifactIRenderer::createOffscreenTexture(int width, int height)
 {
  if (!impl_->deviceManager_.device()) return nullptr;

  Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
  Diligent::TextureDesc desc;
  desc.Name = "GroupOffscreenTexture";
  desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Diligent::Uint32>(width);
  desc.Height = static_cast<Diligent::Uint32>(height);
  desc.MipLevels = 1;
 desc.Format = Diligent::TEX_FORMAT_RGBA8_UNORM_SRGB;
  desc.Usage = Diligent::USAGE_DEFAULT;
  desc.BindFlags = Diligent::BIND_RENDER_TARGET |
                   Diligent::BIND_SHADER_RESOURCE;

  impl_->deviceManager_.device()->CreateTexture(desc, nullptr, &texture);
  if (!texture) return nullptr;

  auto* view = texture->GetDefaultView(Diligent::TEXTURE_VIEW_RENDER_TARGET);
  view->AddRef();
 return static_cast<void*>(view);
 }

 void* ArtifactIRenderer::createOffscreenComputeTexture(int width, int height)
 {
  if (!impl_->deviceManager_.device() || width <= 0 || height <= 0) {
   return nullptr;
  }

  Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
  Diligent::TextureDesc desc;
  desc.Name = "ComputePostProcessTexture";
  desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Diligent::Uint32>(width);
  desc.Height = static_cast<Diligent::Uint32>(height);
  desc.MipLevels = 1;
  desc.Format = Diligent::TEX_FORMAT_RGBA16_FLOAT;
  desc.Usage = Diligent::USAGE_DEFAULT;
  desc.BindFlags = Diligent::BIND_RENDER_TARGET |
                   Diligent::BIND_SHADER_RESOURCE |
                   Diligent::BIND_UNORDERED_ACCESS;

  impl_->deviceManager_.device()->CreateTexture(desc, nullptr, &texture);
  if (!texture) return nullptr;

  auto* view = texture->GetDefaultView(Diligent::TEXTURE_VIEW_RENDER_TARGET);
  if (!view) return nullptr;
  view->AddRef();
  return static_cast<void*>(view);
 }

 void* ArtifactIRenderer::createOffscreenDepthTexture(int width, int height)
 {
  if (!impl_->deviceManager_.device()) return nullptr;

  Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
  Diligent::TextureDesc desc;
  desc.Name = "GroupOffscreenDepthTexture";
  desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Diligent::Uint32>(width);
  desc.Height = static_cast<Diligent::Uint32>(height);
  desc.MipLevels = 1;
  desc.Format = Diligent::TEX_FORMAT_D32_FLOAT;
  desc.Usage = Diligent::USAGE_DEFAULT;
  desc.BindFlags = Diligent::BIND_DEPTH_STENCIL | Diligent::BIND_SHADER_RESOURCE;

  impl_->deviceManager_.device()->CreateTexture(desc, nullptr, &texture);
  if (!texture) return nullptr;

  Diligent::RefCntAutoPtr<Diligent::ITextureView> view;
  Diligent::TextureViewDesc viewDesc{
      "GroupOffscreenDepthTexture DSV", Diligent::TEXTURE_VIEW_DEPTH_STENCIL,
      Diligent::RESOURCE_DIM_TEX_2D, Diligent::TEX_FORMAT_D32_FLOAT};
  texture->CreateView(viewDesc, &view);
  if (!view) return nullptr;
  view->AddRef();
  return static_cast<void*>(view.RawPtr());
 }

 void* ArtifactIRenderer::createOffscreenMultisampleTexture(
     int width, int height, Diligent::TEXTURE_FORMAT format,
     Diligent::Uint32 sampleCount)
 {
  if (!impl_->deviceManager_.device() || width <= 0 || height <= 0 ||
      sampleCount < 2) return nullptr;
  Diligent::TextureDesc desc;
  desc.Name = "CompositionMSAAColor";
  desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Diligent::Uint32>(width);
  desc.Height = static_cast<Diligent::Uint32>(height);
  desc.MipLevels = 1;
  desc.Format = format;
  desc.SampleCount = sampleCount;
  desc.Usage = Diligent::USAGE_DEFAULT;
  desc.BindFlags = Diligent::BIND_RENDER_TARGET;
  Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
  impl_->deviceManager_.device()->CreateTexture(desc, nullptr, &texture);
  auto* view = texture ? texture->GetDefaultView(Diligent::TEXTURE_VIEW_RENDER_TARGET) : nullptr;
  if (!view) return nullptr;
  view->AddRef();
  return static_cast<void*>(view);
 }

 void* ArtifactIRenderer::createOffscreenMultisampleDepthTexture(
     int width, int height, Diligent::Uint32 sampleCount)
 {
  if (!impl_->deviceManager_.device() || width <= 0 || height <= 0 ||
      sampleCount < 2) return nullptr;
  Diligent::TextureDesc desc;
  desc.Name = "CompositionMSAADepth";
  desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Diligent::Uint32>(width);
  desc.Height = static_cast<Diligent::Uint32>(height);
  desc.MipLevels = 1;
  desc.Format = Diligent::TEX_FORMAT_D32_FLOAT;
  desc.SampleCount = sampleCount;
  desc.Usage = Diligent::USAGE_DEFAULT;
  desc.BindFlags = Diligent::BIND_DEPTH_STENCIL;
  Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
  impl_->deviceManager_.device()->CreateTexture(desc, nullptr, &texture);
  auto* view = texture ? texture->GetDefaultView(Diligent::TEXTURE_VIEW_DEPTH_STENCIL) : nullptr;
  if (!view) return nullptr;
  view->AddRef();
  return static_cast<void*>(view);
 }

 bool ArtifactIRenderer::resolveOffscreenMultisampleTexture(
     void* sourceTextureView, void* destinationTextureView)
 {
  auto* source = static_cast<Diligent::ITextureView*>(sourceTextureView);
  auto* destination = static_cast<Diligent::ITextureView*>(destinationTextureView);
  auto context = impl_->deviceManager_.immediateContext();
  if (!source || !destination || !context || !source->GetTexture() ||
      !destination->GetTexture()) return false;
  impl_->submitQueuedDraws(context.RawPtr());
  Diligent::ResolveTextureSubresourceAttribs attribs;
  attribs.SrcTextureTransitionMode = Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  attribs.DstTextureTransitionMode = Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  context->ResolveTextureSubresource(source->GetTexture(), destination->GetTexture(), attribs);
  return true;
 }

 Diligent::ITextureView* ArtifactIRenderer::offscreenTextureShaderResourceView(
     void* textureView) const
 {
  auto* rtv = static_cast<Diligent::ITextureView*>(textureView);
  auto* texture = rtv ? rtv->GetTexture() : nullptr;
 return texture ? texture->GetDefaultView(
                       Diligent::TEXTURE_VIEW_SHADER_RESOURCE)
                 : nullptr;
 }

 Diligent::ITextureView* ArtifactIRenderer::offscreenTextureUnorderedAccessView(
     void* textureView) const
 {
  auto* rtv = static_cast<Diligent::ITextureView*>(textureView);
  auto* texture = rtv ? rtv->GetTexture() : nullptr;
  return texture ? texture->GetDefaultView(
                       Diligent::TEXTURE_VIEW_UNORDERED_ACCESS)
                 : nullptr;
 }

 void ArtifactIRenderer::destroyOffscreenTexture(void* textureView)
 {
  if (textureView) {
   auto* view = static_cast<Diligent::ITextureView*>(textureView);
   view->Release();
  }
 }

 void ArtifactIRenderer::pushRenderTarget(void* textureView)
 {
  pushRenderTarget(textureView, nullptr);
 }

 void ArtifactIRenderer::pushRenderTarget(void* textureView, void* depthTextureView)
 {
  if (!textureView && !depthTextureView) return;
  impl_->m_renderTargetStack.push_back(
      {impl_->m_overrideColorRTV, impl_->m_overrideDepthDSV});
  impl_->setRenderTargetOverrides(
      static_cast<Diligent::ITextureView*>(textureView),
      static_cast<Diligent::ITextureView*>(depthTextureView));
 }

 void ArtifactIRenderer::popRenderTarget()
 {
  if (impl_->m_renderTargetStack.empty()) {
   impl_->setRenderTargetOverrides(nullptr, nullptr);
   return;
  }
  const auto previous = impl_->m_renderTargetStack.back();
  impl_->m_renderTargetStack.pop_back();
  impl_->setRenderTargetOverrides(previous.colorRTV, previous.depthDSV);
 }

 void ArtifactIRenderer::clearRenderTarget(const FloatColor& color)
 {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!ctx) return;
  // Preserve call order when this immediate clear follows queued composition
  // packets targeting the active render target.
  impl_->submitQueuedDraws(ctx.RawPtr());
  auto* rtv = impl_->activeColorView();
  if (!rtv) return;
  const float clearColor[] = { color.r(), color.g(), color.b(), color.a() };
  impl_->bindActiveRenderTargets(ctx);
  ctx->ClearRenderTarget(rtv, clearColor, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 }

 void ArtifactIRenderer::clearRenderTarget(void* textureView, const FloatColor& color)
 {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!ctx || !textureView) return;
  // The explicit target clear is immediate; drain earlier packet work first
  // so it cannot overtake that work when the queued batch is submitted later.
  impl_->submitQueuedDraws(ctx.RawPtr());
  auto* rtv = static_cast<Diligent::ITextureView*>(textureView);
  const float clearColor[] = { color.r(), color.g(), color.b(), color.a() };
  ctx->SetRenderTargets(1, &rtv, nullptr,
                        Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  ctx->ClearRenderTarget(rtv, clearColor,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 }

 void ArtifactIRenderer::clearDepthRenderTarget(void* depthTextureView, float depth)
 {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!ctx || !depthTextureView) return;
  // Depth clears share the immediate context with queued color/depth draws.
  impl_->submitQueuedDraws(ctx.RawPtr());
  auto* dsv = static_cast<Diligent::ITextureView*>(depthTextureView);
  auto clearDepth = std::clamp(depth, 0.0f, 1.0f);
  // Keep the depth view bound while clearing. Some backends require this and
  // Vulkan can otherwise take the generic texture-transition path for a
  // typeless depth resource.
  auto* rtv = impl_->activeColorView();
  const auto* colorTexture = rtv ? rtv->GetTexture() : nullptr;
  const auto* depthTexture = dsv->GetTexture();
  const bool attachmentsMatch = colorTexture && depthTexture &&
      colorTexture->GetDesc().Width == depthTexture->GetDesc().Width &&
      colorTexture->GetDesc().Height == depthTexture->GetDesc().Height;
  if (attachmentsMatch) {
   ctx->SetRenderTargets(1, &rtv, dsv,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  } else {
   if (rtv && colorTexture && depthTexture) {
    qWarning() << "[ArtifactIRenderer] depth clear ignored mismatched color target"
               << "color="
               << QSize(static_cast<int>(colorTexture->GetDesc().Width),
                        static_cast<int>(colorTexture->GetDesc().Height))
               << "depth="
               << QSize(static_cast<int>(depthTexture->GetDesc().Width),
                        static_cast<int>(depthTexture->GetDesc().Height));
   }
   ctx->SetRenderTargets(0, nullptr, dsv,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  }
  ctx->ClearDepthStencil(dsv, Diligent::CLEAR_DEPTH_FLAG, clearDepth, 0,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 }

 void ArtifactIRenderer::clearDepthRenderTargetForColor(
     void* colorTextureView, void* depthTextureView, float depth)
 {
  auto ctx = impl_->deviceManager_.immediateContext();
  if (!ctx || !depthTextureView) return;
  impl_->submitQueuedDraws(ctx.RawPtr());
  auto* rtv = static_cast<Diligent::ITextureView*>(colorTextureView);
  auto* dsv = static_cast<Diligent::ITextureView*>(depthTextureView);
  const auto clearDepth = std::clamp(depth, 0.0f, 1.0f);
  const auto* colorTexture = rtv ? rtv->GetTexture() : nullptr;
  const auto* depthTexture = dsv->GetTexture();
  const bool attachmentsMatch = colorTexture && depthTexture &&
      colorTexture->GetDesc().Width == depthTexture->GetDesc().Width &&
      colorTexture->GetDesc().Height == depthTexture->GetDesc().Height;
  if (attachmentsMatch) {
   ctx->SetRenderTargets(1, &rtv, dsv,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  } else {
   ctx->SetRenderTargets(0, nullptr, dsv,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  }
  ctx->ClearDepthStencil(dsv, Diligent::CLEAR_DEPTH_FLAG, clearDepth, 0,
                         Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 }

 void ArtifactIRenderer::drawOffscreenTexture(void* textureView, const QRectF& bounds, float opacity)
 {
  if (!textureView) return;
  auto* view = static_cast<Diligent::ITextureView*>(textureView);

  drawSprite(
   static_cast<float>(bounds.x()),
   static_cast<float>(bounds.y()),
   static_cast<float>(bounds.width()),
   static_cast<float>(bounds.height()),
   view,
   opacity
  );
 }

} // namespace Artifact
