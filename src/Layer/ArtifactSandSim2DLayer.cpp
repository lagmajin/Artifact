module;
#include "Fluid/LiquidSurface.hpp"
#include "Fluid/SandSmoke2D.hpp"
#include <QByteArray>
#include <cmath>
#include <cstring>
#include <QJsonObject>
#include <QString>
#include <QVariant>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <algorithm>
#include <memory>
#include <vector>

module Artifact.Layer.SandSim2D;

import Artifact.Layer.Abstract;
import Size;
import Artifact.Render.IRenderer;
import Artifact.Render.DiligentDeviceManager;
import Physics.SandSim2D;
import Graphics.SandGPUCompute;
import Graphics.GPUcomputeContext;
import Image.ImageF32x4_RGBA;
import Property.Abstract;
import Property.Group;
import Memory.SharedPtr;

namespace Artifact {

using namespace ArtifactCore;

namespace {

    // Color palette for sand materials
    FloatRGBA materialColor(SandMaterial mat, uint8_t life, int maxLife) {
        switch (mat) {
        case SandMaterial::Empty: return FloatRGBA(0, 0, 0, 0);
        case SandMaterial::Sand:  return FloatRGBA(0.76f, 0.70f, 0.50f, 1.0f);
        case SandMaterial::Water: return FloatRGBA(0.0f, 0.3f, 0.8f, 0.7f);
        case SandMaterial::Stone: return FloatRGBA(0.5f, 0.5f, 0.5f, 1.0f);
        case SandMaterial::Wood:  return FloatRGBA(0.55f, 0.27f, 0.07f, 1.0f);
        case SandMaterial::Fire: {
            float t = (maxLife > 0) ? static_cast<float>(life) / maxLife : 0.5f;
            float r = 1.0f;
            float g = t * 0.8f + 0.2f;
            float b = 0.0f;
            return FloatRGBA(r, g, b, 1.0f);
        }
        case SandMaterial::Smoke: {
            float alpha = (maxLife > 0) ? std::min(1.0f, static_cast<float>(life) / maxLife) * 0.7f : 0.5f;
            return FloatRGBA(0.15f, 0.15f, 0.15f, alpha);
        }
        case SandMaterial::Acid: return FloatRGBA(0.0f, 1.0f, 0.2f, 1.0f);
        }
        return FloatRGBA(0, 0, 0, 1);
    }

    // Track optical depth per column. Submerged grains retain the water path.
    // Integer coordinates keep grain detail stable on paused frames.
    void shadeGrid(const SandSim2D& sim, float* bgra, std::vector<int>& depth,
                   bool fromGpu) {
        const int w = sim.width();
        const int h = sim.height();
        const auto& cells = sim.grid();
        depth.assign(w, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const int i = y * w + x;
                const auto mat = cells[i];
                const int above = depth[x];
                if (mat == SandMaterial::Water) depth[x] = above + 1;
                else if (mat != SandMaterial::Sand) depth[x] = 0;
                const auto neighbor = [&](int dx, int dy) {
                    return sim.getCell(x + dx, y + dy);
                };
                const auto color = [&]() -> FloatRGBA {
                    if (mat == SandMaterial::Water) {
                        const float d = static_cast<float>(above);
                        const float transmission = 1.0f / (1.0f + d * 0.046f);
                        const bool sky = y == 0 || neighbor(0, -1) == SandMaterial::Empty;
                        const bool side = neighbor(-1, 0) == SandMaterial::Empty ||
                                          neighbor(1, 0) == SandMaterial::Empty;
                        const bool bed = neighbor(0, 1) == SandMaterial::Sand ||
                                         neighbor(0, 1) == SandMaterial::Stone;
                        const float rim = sky ? 0.54f : (side ? 0.16f : 0.0f);
                        const float light = transmission * (bed ? 0.69f : 1.0f);
                        return FloatRGBA(0.02f + 0.085f * light + rim,
                                         0.16f + 0.55f * light + rim * 0.50f,
                                         0.34f + 0.53f * light + rim * 0.24f,
                                         sky ? 0.91f : 0.48f + 0.39f * (1.0f - transmission));
                    }
                    if (mat == SandMaterial::Sand) {
                        unsigned hash = static_cast<unsigned>(x) * 0x9e3779b9u ^
                                        static_cast<unsigned>(y) * 0x85ebca6bu;
                        hash ^= hash >> 16;
                        hash *= 0x7feb352du;
                        hash ^= hash >> 15;
                        const float grain = static_cast<float>(hash & 255u) / 255.0f;
                        const bool wet = neighbor(0, -1) == SandMaterial::Water || neighbor(-1, 0) == SandMaterial::Water ||
                                         neighbor(1, 0) == SandMaterial::Water ||
                                         neighbor(0, 1) == SandMaterial::Water;
                        const bool lit = neighbor(0, -1) == SandMaterial::Empty ||
                                         neighbor(-1, 0) == SandMaterial::Empty;
                        const float sparkle = (hash & 0x3f00u) == 0u ? 0.15f : 0.0f;
                        const float value = (0.74f + grain * 0.29f + (lit ? 0.14f : 0.0f)) *
                                            (wet ? 0.72f : 1.0f);
                        return FloatRGBA(std::min(1.0f, 0.91f * value + sparkle),
                                         0.70f * value + sparkle,
                                         0.39f * value + sparkle + (wet ? 0.07f : 0.0f), 1.0f);
                    }
                    // GPU grid carries material IDs only, without remaining lifetime.
                    return materialColor(mat, fromGpu ? 60 : sim.lifetime()[i], 80);
                }();
                bgra[4*i] = color.b();
                bgra[4*i+1] = color.g();
                bgra[4*i+2] = color.r();
                bgra[4*i+3] = color.a();
            }
        }
    }

    constexpr int DEFAULT_SIM_SIZE = 160;
    constexpr int DEFAULT_TOOL_RADIUS = 3;

} // anonymous namespace

class ArtifactSandSim2DLayer::Impl {
public:
    Impl() : sim_(DEFAULT_SIM_SIZE, DEFAULT_SIM_SIZE)
           , toolMat_(SandMaterial::Sand)
           , toolRadius_(DEFAULT_TOOL_RADIUS)
           , simRes_(DEFAULT_SIM_SIZE)
           , needsRender_(true)
    {
    }

    bool tryInitGPU() {
        if (gpuCompute_) return true;
        RefCntAutoPtr<IRenderDevice> dev;
        RefCntAutoPtr<IDeviceContext> ctx;
        if (!acquireSharedRenderDeviceForCurrentBackend(dev, ctx)) return false;
        gpuContext_ = std::make_unique<GpuContext>(dev, ctx);
        device_ = dev;
        context_ = ctx;
        gpuCompute_ = std::make_unique<SandGPUCompute>(*gpuContext_);
        bool ok = gpuCompute_->initialize(sim_.width(), sim_.height());
        if (ok) {
            std::vector<uint8_t> gridData;
            gridData.reserve(sim_.grid().size());
            for (const auto cell : sim_.grid()) {
                gridData.push_back(static_cast<uint8_t>(cell));
            }
            gpuCompute_->uploadFromCPU(context_.RawPtr(), gridData, sim_.width(), sim_.height());
        }
        releaseSharedRenderDevice();
        if (!ok) {
            gpuCompute_.reset();
            gpuContext_.reset();
        }
        return ok;
    }

    void uploadToGPU() {
        if (!gpuCompute_ || !context_) return;
        RefCntAutoPtr<IRenderDevice> dev;
        RefCntAutoPtr<IDeviceContext> ctx;
        if (!acquireSharedRenderDeviceForCurrentBackend(dev, ctx)) return;
        std::vector<uint8_t> gridData;
        gridData.reserve(sim_.grid().size());
        for (const auto cell : sim_.grid()) {
            gridData.push_back(static_cast<uint8_t>(cell));
        }
        gpuCompute_->uploadFromCPU(ctx.RawPtr(), gridData, sim_.width(), sim_.height());
        releaseSharedRenderDevice();
    }

    // Solver 1 treats the paint grid as an immutable initial condition.
    // Editing the grid invalidates checkpoints, including edits via simulation().
    int solverMode_ = 0;
    bool liquidLighting_ = true;
    Liquid::Playback liquid_;
    Liquid::LiquidSurface surface_;
    std::vector<SandMaterial> initialGrid_;

    int moisturePercent_ = 0;
    int friction_ = 48;
    int bounce_ = 28;
    int sandFriction_ = 0;
    int fractureStrength_ = 0;
    Atmosphere::SandSmoke2D atmosphere_;
    std::vector<SandMaterial> atmosphereSeed_;

    void renderSandSmoke(long long frame,double fps) {
        using Seed=Atmosphere::SandSmoke2D::Seed;
        const int w=sim_.width(),h=sim_.height();
        if (atmosphere_.width()!=w || atmosphere_.height()!=h ||
            atmosphere_.friction()!=friction_ ||
            atmosphere_.bounce()!=bounce_ ||
            atmosphere_.sandFriction()!=sandFriction_ ||
            atmosphere_.fractureStrength()!=fractureStrength_ ||
            atmosphere_.moisturePercent()!=moisturePercent_ || atmosphereSeed_!=sim_.grid()) {
            atmosphereSeed_=sim_.grid();
            atmosphere_.reset(w,h,[&](int x,int y){
                switch (sim_.getCell(x,y)) {
                case SandMaterial::Empty: return Seed::Air;
                case SandMaterial::Sand: return Seed::Sand;
                case SandMaterial::Smoke: return Seed::Smoke;
                case SandMaterial::Fire: return Seed::Fire;
                case SandMaterial::Wood: return fractureStrength_>0 ? Seed::Wood : Seed::Wall;
                default: return Seed::Wall;
                }
            },moisturePercent_,fractureStrength_,friction_,bounce_,sandFriction_);
        }
        if (!std::isfinite(fps) || fps<=0) fps=30;
        atmosphere_.seek(std::llround(std::max(0LL,frame)*60.0/fps));
        const int scale=std::max(w,h)<=256 ? 4 : 2;
        if (renderBuffer_.width()!=w*scale || renderBuffer_.height()!=h*scale)
            renderBuffer_.resize(w*scale,h*scale);
        atmosphere_.render(scale,renderBuffer_.rgba32fData(),[&](int x,int y,float* out){
            const auto c=materialColor(sim_.getCell(x,y),60,80);
            out[0]=c.b(); out[1]=c.g(); out[2]=c.r(); out[3]=c.a();
        });
    }

    void renderLiquid(long long frame, double fps) {
        const int w=sim_.width(), h=sim_.height();
        const auto& grid=sim_.grid();
        if (liquid_.solver().width()!=w || liquid_.solver().height()!=h || initialGrid_!=grid) {
            initialGrid_=grid;
            liquid_.reset(w,h,
                [&](int x,int y){ return sim_.getCell(x,y)==SandMaterial::Water; },
                [&](int x,int y){
                    const auto m=sim_.getCell(x,y);
                    return m!=SandMaterial::Empty && m!=SandMaterial::Water;
                });
        }
        if (!std::isfinite(fps) || fps<=0) fps=30;
        liquid_.seek(std::llround(std::max(0LL,frame)*120.0/fps));
        const int scale=std::clamp(1024/std::max(w,h),2,4);
        if (renderBuffer_.width()!=w*scale || renderBuffer_.height()!=h*scale)
            renderBuffer_.resize(w*scale,h*scale);
        surface_.render(liquid_.solver(),scale,renderBuffer_.rgba32fData(),
            [&](int x,int y,float* out){
                const auto c=materialColor(sim_.getCell(x,y),60,80);
                out[0]=c.b(); out[1]=c.g(); out[2]=c.r(); out[3]=c.a();
            },liquidLighting_);
    }

    SandSim2D sim_;
    std::vector<int> waterDepth_;
    SandMaterial toolMat_ = SandMaterial::Sand;
    int toolRadius_ = DEFAULT_TOOL_RADIUS;
    int simRes_ = DEFAULT_SIM_SIZE;
    bool needsRender_ = true;
    bool paintPending_ = false;
    ImageF32x4_RGBA renderBuffer_;

    // GPU compute path
    std::unique_ptr<SandGPUCompute> gpuCompute_;
    std::unique_ptr<GpuContext> gpuContext_;
    RefCntAutoPtr<IRenderDevice> device_;
    RefCntAutoPtr<IDeviceContext> context_;
};

ArtifactSandSim2DLayer::ArtifactSandSim2DLayer()
    : impl_(new Impl())
{
    setSourceSize(Size_2D(640, 480));
}

ArtifactSandSim2DLayer::~ArtifactSandSim2DLayer()
{
    delete impl_;
}

void ArtifactSandSim2DLayer::draw(ArtifactIRenderer* renderer)
{
    int w = impl_->sim_.width();
    int h = impl_->sim_.height();

    if (impl_->solverMode_!=0) {
        if (impl_->solverMode_==2)
            impl_->renderSandSmoke(currentFrame(),compositionFrameRate());
        else
            impl_->renderLiquid(currentFrame(),compositionFrameRate());
        const auto size=sourceSize();
        renderer->drawSpriteTransformed(0,0,static_cast<float>(size.width),
            static_cast<float>(size.height),getGlobalTransform4x4(),impl_->renderBuffer_,opacity());
        return;
    }

    // Rebuild render buffer if size changed
    if (impl_->renderBuffer_.width() != w || impl_->renderBuffer_.height() != h) {
        impl_->renderBuffer_.resize(w, h);
    }

    // Try GPU compute path if available
    bool gpuSimulated = false;
    if (impl_->tryInitGPU()) {
        RefCntAutoPtr<IRenderDevice> dev;
        RefCntAutoPtr<IDeviceContext> ctx;
        if (acquireSharedRenderDeviceForCurrentBackend(dev, ctx)) {
            // Sync pending CPU paint → GPU before simulation
            if (impl_->paintPending_) {
                std::vector<uint8_t> gridData;
                gridData.reserve(impl_->sim_.grid().size());
                for (const auto cell : impl_->sim_.grid()) {
                    gridData.push_back(static_cast<uint8_t>(cell));
                }
                impl_->gpuCompute_->uploadFromCPU(ctx.RawPtr(), gridData, w, h);
                impl_->paintPending_ = false;
            }

            // GPU simulate (2 substeps for smoother motion)
            impl_->gpuCompute_->simulate(ctx.RawPtr(), 2);

            // Readback GPU grid → CPU grid (keeps both in sync)
            std::vector<uint8_t> gpuGrid;
            impl_->gpuCompute_->readbackToCPU(ctx.RawPtr(), gpuGrid);

            releaseSharedRenderDevice();

            if (!gpuGrid.empty() && static_cast<int>(gpuGrid.size()) == w * h) {
                // Write GPU results back to CPU sim grid for sync
                for (int i = 0; i < w * h; ++i) {
                    impl_->sim_.setCell(i % w, i / w, static_cast<SandMaterial>(gpuGrid[i]));
                }

                gpuSimulated = true;
            }
        }
    }

    if (!gpuSimulated) {
        // CPU fallback: update simulation (1 substep)
        impl_->sim_.update(1);

        // Resync before returning to GPU after a transient readback failure.
        impl_->paintPending_ = true;
    }
    shadeGrid(impl_->sim_, impl_->renderBuffer_.rgba32fData(),
              impl_->waterDepth_, gpuSimulated);

    // Draw the rendered buffer through the renderer
    Size_2D srcSize = sourceSize();
    QMatrix4x4 transform = getGlobalTransform4x4();
    renderer->drawSpriteTransformed(0, 0, static_cast<float>(srcSize.width), static_cast<float>(srcSize.height),
                                     transform, impl_->renderBuffer_, opacity());
}

QImage ArtifactSandSim2DLayer::toQImage() const
{
    return impl_->renderBuffer_.toQImage();
}

QImage ArtifactSandSim2DLayer::getThumbnail(int width, int height) const
{
  const QSize targetSize(std::max(1, width), std::max(1, height));
  const QImage image = toQImage();
  return image.isNull()
      ? ArtifactAbstractLayer::getThumbnail(targetSize.width(), targetSize.height())
      : image.scaled(targetSize, Qt::KeepAspectRatio,
                     Qt::SmoothTransformation);
}

QJsonObject ArtifactSandSim2DLayer::toJson() const
{
    QJsonObject obj = ArtifactAbstractLayer::toJson();
    obj["type"] = static_cast<int>(LayerType::SandSim2D);
    obj["simResolution"] = impl_->simRes_;
    obj["toolMaterial"] = static_cast<int>(impl_->toolMat_);
    obj["toolRadius"] = impl_->toolRadius_;
    obj["debrisFriction"] = impl_->friction_;
    obj["debrisBounce"] = impl_->bounce_;
    obj["sandFriction"] = impl_->sandFriction_;
    obj["sandFractureStrength"] = impl_->fractureStrength_;
    obj["sandMoisture"] = impl_->moisturePercent_;
    obj["sandSolver"] = impl_->solverMode_;
    obj["liquidLighting"] = impl_->liquidLighting_;
    if (impl_->solverMode_!=0) {
        const auto& grid=impl_->sim_.grid();
        const QByteArray ids(reinterpret_cast<const char*>(grid.data()),grid.size());
        obj["liquidSeed"] = QString::fromLatin1(ids.toBase64());
        obj["liquidWidth"] = impl_->sim_.width();
        obj["liquidHeight"] = impl_->sim_.height();
    }
    return obj;
}

void ArtifactSandSim2DLayer::fromJsonProperties(const QJsonObject& obj)
{
    ArtifactAbstractLayer::fromJsonProperties(obj);
    if (obj.contains("simResolution")) {
        setSimResolution(obj["simResolution"].toInt());
    }
    impl_->liquidLighting_=obj["liquidLighting"].toBool(true);
    impl_->friction_=std::clamp(obj["debrisFriction"].toInt(48),0,100);
    impl_->bounce_=std::clamp(obj["debrisBounce"].toInt(28),0,100);
    impl_->sandFriction_=std::clamp(obj["sandFriction"].toInt(0),0,100);
    impl_->fractureStrength_=std::clamp(obj["sandFractureStrength"].toInt(),0,1000);
    impl_->moisturePercent_=std::clamp(obj["sandMoisture"].toInt(),0,100);
    const int mode=obj["sandSolver"].toInt();
    impl_->solverMode_=(mode==1 || mode==2) ? mode : 0;
    if (impl_->solverMode_!=0) {
        const int w=obj["liquidWidth"].toInt(), h=obj["liquidHeight"].toInt();
        const auto encoded=obj["liquidSeed"].toString();
        if (w>0 && h>0 && std::max(w,h)==impl_->simRes_ && encoded.size()<=4*((w*h+2)/3)) {
            const auto ids=QByteArray::fromBase64(encoded.toLatin1());
            if (ids.size()==w*h && std::all_of(ids.begin(),ids.end(),
                    [](unsigned char id){ return id<=7; })) {
                impl_->sim_=SandSim2D(w,h);
                for (int i=0;i<w*h;++i)
                    impl_->sim_.setCell(i%w,i/w,static_cast<SandMaterial>(ids[i]));
                impl_->gpuCompute_.reset();
                impl_->gpuContext_.reset();
                impl_->paintPending_=true;
            }
        }
    }
    if (obj.contains("toolMaterial")) {
        setToolMaterial(static_cast<SandMaterial>(obj["toolMaterial"].toInt()));
    }
    if (obj.contains("toolRadius")) {
        impl_->toolRadius_ = obj["toolRadius"].toInt();
    }
}

SharedPtr<ArtifactSandSim2DLayer> ArtifactSandSim2DLayer::fromJson(const QJsonObject& obj)
{
    auto layer = ArtifactCore::makeShared<ArtifactSandSim2DLayer>();
    layer->fromJsonProperties(obj);
    return layer;
}

bool ArtifactSandSim2DLayer::isAdjustmentLayer() const
{
    return false;
}

bool ArtifactSandSim2DLayer::isNullLayer() const
{
    return false;
}

std::vector<ArtifactCore::PropertyGroup> ArtifactSandSim2DLayer::getLayerPropertyGroups() const
{
    auto groups = ArtifactAbstractLayer::getLayerPropertyGroups();

    ArtifactCore::PropertyGroup simGroup(QStringLiteral("Sand Simulation"));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.resolution"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->simRes_), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.toolMaterial"),
        ArtifactCore::PropertyType::Integer,
        QVariant(static_cast<int>(impl_->toolMat_)), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.toolRadius"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->toolRadius_), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.liquidFlip"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->solverMode_==1 ? 1 : 0), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.sandSmoke"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->solverMode_==2 ? 1 : 0), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.liquidLighting"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->liquidLighting_ ? 1 : 0), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.moisture"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->moisturePercent_), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.fractureStrength"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->fractureStrength_), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.debrisFriction"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->friction_), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.debrisBounce"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->bounce_), 0));
    simGroup.addProperty(persistentLayerProperty(
        QStringLiteral("sandSim.sandFriction"),
        ArtifactCore::PropertyType::Integer,
        QVariant(impl_->sandFriction_), 0));
    groups.push_back(simGroup);

    return groups;
}

bool ArtifactSandSim2DLayer::setLayerPropertyValue(const QString& propertyPath, const QVariant& value)
{
    if (propertyPath == QStringLiteral("sandSim.liquidLighting")) {
        impl_->liquidLighting_=value.toInt()!=0;
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.liquidFlip")) {
        if (value.toInt()==1) impl_->solverMode_=1;
        else if (impl_->solverMode_==1) impl_->solverMode_=0;
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.debrisFriction")) {
        impl_->friction_=std::clamp(value.toInt(),0,100);
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.debrisBounce")) {
        impl_->bounce_=std::clamp(value.toInt(),0,100);
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.sandFriction")) {
        impl_->sandFriction_=std::clamp(value.toInt(),0,100);
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.fractureStrength")) {
        impl_->fractureStrength_=std::clamp(value.toInt(),0,1000);
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.moisture")) {
        impl_->moisturePercent_=std::clamp(value.toInt(),0,100);
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.sandSmoke")) {
        if (value.toInt()==1) impl_->solverMode_=2;
        else if (impl_->solverMode_==2) impl_->solverMode_=0;
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.resolution")) {
        setSimResolution(value.toInt());
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.toolMaterial")) {
        setToolMaterial(static_cast<SandMaterial>(value.toInt()));
        return true;
    }
    if (propertyPath == QStringLiteral("sandSim.toolRadius")) {
        impl_->toolRadius_ = value.toInt();
        return true;
    }
    return ArtifactAbstractLayer::setLayerPropertyValue(propertyPath, value);
}

// Sand simulation controls
void ArtifactSandSim2DLayer::setSimResolution(int cellsPerDimension)
{
    int res = std::clamp(cellsPerDimension, 32, 512);
    if (res != impl_->simRes_) {
        impl_->simRes_ = res;
        int aspectW = sourceSize().width;
        int aspectH = sourceSize().height;
        if (aspectW > aspectH) {
            impl_->sim_ = SandSim2D(res, std::max(1, res * aspectH / aspectW));
        } else {
            impl_->sim_ = SandSim2D(std::max(1, res * aspectW / aspectH), res);
        }
        impl_->needsRender_ = true;
        impl_->paintPending_ = true;
        // Reset GPU compute so it re-initializes on next frame
        impl_->gpuCompute_.reset();
        impl_->gpuContext_.reset();
    }
}

int ArtifactSandSim2DLayer::simResolution() const
{
    return impl_->simRes_;
}

void ArtifactSandSim2DLayer::setToolMaterial(ArtifactCore::SandMaterial mat)
{
    impl_->toolMat_ = static_cast<SandMaterial>(
        std::clamp(static_cast<int>(mat), 0, 7));
}

ArtifactCore::SandMaterial ArtifactSandSim2DLayer::toolMaterial() const
{
    return impl_->toolMat_;
}

void ArtifactSandSim2DLayer::setToolRadius(int radius)
{
    impl_->toolRadius_ = std::clamp(radius, 1, 50);
}

int ArtifactSandSim2DLayer::toolRadius() const
{
    return impl_->toolRadius_;
}

void ArtifactSandSim2DLayer::paintAt(int x, int y)
{
    // Map screen coordinates to sim grid coordinates
    Size_2D srcSize = sourceSize();
    if (srcSize.width <= 0 || srcSize.height <= 0) return;

    float sx = static_cast<float>(x) / srcSize.width * impl_->sim_.width();
    float sy = static_cast<float>(y) / srcSize.height * impl_->sim_.height();

    impl_->sim_.fillCircle(static_cast<int>(sx), static_cast<int>(sy),
                           impl_->toolRadius_, impl_->toolMat_);
    impl_->paintPending_ = true;
}

void ArtifactSandSim2DLayer::clearSim()
{
    impl_->sim_.clear();
    impl_->paintPending_ = true;
}

ArtifactCore::SandSim2D* ArtifactSandSim2DLayer::simulation()
{
    return &impl_->sim_;
}

} // namespace Artifact
