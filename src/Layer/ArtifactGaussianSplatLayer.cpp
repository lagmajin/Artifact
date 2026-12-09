module;
#include <utility>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QVariant>
#include <Graphics/InstanceData.h>

module Artifact.Layers.GaussianSplat;

import Artifact.Layer.CloneEffectSupport;
import Artifact.Layer.Abstract;
import Artifact.Layer.Type;
import Artifact.Composition.Access;
import Artifact.Composition.Abstract;
import Time.Rational;
import Frame.Position;
import Size;
import Artifact.Layers.Abstract._2D;
import Artifact.Render.IRenderer;
import Image.ImageF32x4_RGBA;
import Graphics.GaussianSplat;
import Mesh;
import Material.Material;
import Property.Abstract;
import Property.Group;
import Utils.String.UniString;
import Container.Debug.Registry;

namespace Artifact {

namespace {

int64_t effectiveSplatTimelineFrame(const ArtifactGaussianSplatLayer* layer) {
    if (!layer) return 0;
    if (auto* composition = static_cast<ArtifactAbstractComposition*>(
            layer->composition())) {
        return composition->framePosition().framePosition();
    }
    return layer->currentFrame();
}

int64_t effectiveSplatTimelineFps(const ArtifactGaussianSplatLayer* layer) {
    if (!layer) return 30;
    if (auto* composition = static_cast<ArtifactAbstractComposition*>(
            layer->composition())) {
        const double rawFps = composition->frameRate().framerate();
        if (std::isfinite(rawFps) && rawFps > 0.0) {
            return std::max<int64_t>(
                1, static_cast<int64_t>(std::llround(
                       std::clamp(rawFps, 1.0, 10000.0))));
        }
    }
    return 30;
}

float animatedSplatFloat(const ArtifactGaussianSplatLayer* layer,
                         const QString& path, const float fallback) {
    if (!layer) return fallback;
    const auto property = layer->getProperty(path);
    if (!property || !property->hasKeyFrames()) return fallback;
    const QVariant value = property->interpolateValue(
        RationalTime(effectiveSplatTimelineFrame(layer),
                     effectiveSplatTimelineFps(layer)));
    const double result = value.isValid() ? value.toDouble() : fallback;
    return std::isfinite(result) ? static_cast<float>(result) : fallback;
}

} // namespace

class ArtifactGaussianSplatLayer::Impl {
public:
    QString sourcePath_;
    GaussianSplatCloud cloud_;
    QString loadError_;
    float pointScale_ = 1.0f;
    QRectF bounds_; // world-space AABB of splat positions (x, y, w, h)
    bool rasterDirty_ = true;
    ImageF32x4_RGBA raster_;
    mutable ArtifactCore::Mesh quadMesh_;
    mutable ArtifactCore::Material quadMaterial_;
    mutable bool quadBuilt_ = false;
};

ArtifactGaussianSplatLayer::ArtifactGaussianSplatLayer()
    : impl_(new Impl()) {}

ArtifactGaussianSplatLayer::~ArtifactGaussianSplatLayer() {
    delete impl_;
    impl_ = nullptr;
}

QString ArtifactGaussianSplatLayer::sourcePath() const {
    return impl_->sourcePath_;
}

int ArtifactGaussianSplatLayer::splatCount() const {
    return static_cast<int>(impl_->cloud_.splats.size());
}

QString ArtifactGaussianSplatLayer::loadError() const {
    return impl_->loadError_;
}

void ArtifactGaussianSplatLayer::setSourcePath(const QString& path) {
    impl_->sourcePath_ = path.trimmed();
    impl_->cloud_.splats.clear();
    impl_->loadError_.clear();
    impl_->bounds_ = QRectF();
    impl_->rasterDirty_ = true;
    if (impl_->sourcePath_.isEmpty()) {
        setSourceSize(Size_2D(1, 1));
        return;
    }

    GaussianSplatCloud cloud;
    UniString error;
    if (!loadGaussianSplatPly(
            UniString(impl_->sourcePath_.toStdString()), cloud, error)) {
        impl_->loadError_ = QString::fromStdString(std::string(error));
        setSourceSize(Size_2D(1, 1));
        return;
    }
    impl_->cloud_ = std::move(cloud);

    double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
    bool first = true;
    for (const auto& splat : impl_->cloud_.splats) {
        if (first) {
            minX = maxX = splat.position[0];
            minY = maxY = splat.position[1];
            first = false;
        } else {
            minX = std::min(minX, static_cast<double>(splat.position[0]));
            minY = std::min(minY, static_cast<double>(splat.position[1]));
            maxX = std::max(maxX, static_cast<double>(splat.position[0]));
            maxY = std::max(maxY, static_cast<double>(splat.position[1]));
        }
    }
    if (!first) {
        impl_->bounds_ = QRectF(QPointF(minX, minY),
                                QPointF(maxX, maxY));
    }

    // Surface size: longest world axis maps to at most 512 px so the
    // CPU raster stays bounded regardless of source world units.
    const double extentX = std::max(0.0, impl_->bounds_.width());
    const double extentY = std::max(0.0, impl_->bounds_.height());
    const double longest = std::max(extentX, extentY);
    const double scale = longest > 0.0 ? std::min(1.0, 512.0 / longest) : 1.0;
    const int width = std::clamp(
        static_cast<int>(std::ceil(extentX * scale)), 1, 16384);
    const int height = std::clamp(
        static_cast<int>(std::ceil(extentY * scale)), 1, 16384);
    setSourceSize(Size_2D(width, height));
}

float ArtifactGaussianSplatLayer::pointScale() const {
    const float evaluated = animatedSplatFloat(
        this, QStringLiteral("gaussianSplat.pointScale"), impl_->pointScale_);
    return std::isfinite(evaluated)
        ? std::clamp(evaluated, 0.01f, 100.0f)
        : 1.0f;
}

void ArtifactGaussianSplatLayer::setPointScale(float value) {
    impl_->pointScale_ = std::isfinite(value)
        ? std::clamp(value, 0.01f, 100.0f)
        : 1.0f;
    impl_->rasterDirty_ = true;
}

const ImageF32x4_RGBA* ArtifactGaussianSplatLayer::rasterize() const {
    if (!impl_->rasterDirty_) {
        return impl_->cloud_.splats.empty() ? nullptr : &impl_->raster_;
    }
    impl_->rasterDirty_ = false;
    if (impl_->cloud_.splats.empty() || impl_->bounds_.isEmpty()) {
        return nullptr;
    }

    const auto size = sourceSize();
    const int width = std::clamp(size.width, 1, 16384);
    const int height = std::clamp(size.height, 1, 16384);
    const double extentX = std::max(1e-9, impl_->bounds_.width());
    const double extentY = std::max(1e-9, impl_->bounds_.height());
    const float scaleFactor = pointScale();

    // Painter's order: far (small z) first, camera at +Z looking -Z.
    std::vector<std::uint32_t> order(impl_->cloud_.splats.size());
    for (std::uint32_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
        return impl_->cloud_.splats[a].position[2] <
               impl_->cloud_.splats[b].position[2];
    });
    // Bound CPU work for very large clouds (slice limitation).
    constexpr std::size_t kMaxRasterizedSplats = 250000;
    const std::size_t stride = order.size() > kMaxRasterizedSplats
        ? (order.size() + kMaxRasterizedSplats - 1) / kMaxRasterizedSplats
        : 1;

    std::vector<float> pixels(
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u,
        0.0f);
    for (std::size_t oi = 0; oi < order.size(); oi += stride) {
        const GaussianSplat& splat = impl_->cloud_.splats[order[oi]];
        const double px = ((splat.position[0] - impl_->bounds_.x()) / extentX) *
                          static_cast<double>(width - 1);
        const double py = (1.0 - (splat.position[1] - impl_->bounds_.y()) / extentY) *
                          static_cast<double>(height - 1);
        const float sigmaWorld =
            std::max(splat.scale[0], splat.scale[1]) * scaleFactor;
        const float sigmaPx = std::clamp(
            sigmaWorld * static_cast<float>(width) /
                static_cast<float>(extentX),
            0.5f, 128.0f);
        const int radius = static_cast<int>(std::ceil(3.0f * sigmaPx));
        const int cx = static_cast<int>(std::lround(px));
        const int cy = static_cast<int>(std::lround(py));
        const int x0 = std::max(0, cx - radius);
        const int x1 = std::min(width - 1, cx + radius);
        const int y0 = std::max(0, cy - radius);
        const int y1 = std::min(height - 1, cy + radius);
        const float invDenom = 1.0f / (2.0f * sigmaPx * sigmaPx);
        for (int y = y0; y <= y1; ++y) {
            float* dstRow = pixels.data() +
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(width)) * 4u;
            for (int x = x0; x <= x1; ++x) {
                const float dx = static_cast<float>(x) - static_cast<float>(px);
                const float dy = static_cast<float>(y) - static_cast<float>(py);
                const float weight =
                    std::exp(-(dx * dx + dy * dy) * invDenom) * splat.opacity;
                if (weight < 1e-4f) {
                    continue;
                }
                float* dst = dstRow + static_cast<std::size_t>(x) * 4u;
                const float transmit = 1.0f - dst[3];
                const float contribution = weight * transmit;
                dst[0] += splat.color[0] * contribution;
                dst[1] += splat.color[1] * contribution;
                dst[2] += splat.color[2] * contribution;
                dst[3] += contribution;
            }
        }
    }
    // Accumulation above is premultiplied; convert to straight alpha.
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
        const float alpha = pixels[i + 3];
        if (alpha > 1e-6f) {
            const float inv = 1.0f / alpha;
            pixels[i] = std::min(pixels[i] * inv, 1.0f);
            pixels[i + 1] = std::min(pixels[i + 1] * inv, 1.0f);
            pixels[i + 2] = std::min(pixels[i + 2] * inv, 1.0f);
        } else {
            pixels[i] = pixels[i + 1] = pixels[i + 2] = 0.0f;
        }
        pixels[i + 3] = std::min(alpha, 1.0f);
    }
    impl_->raster_.setFromRGBA32F(pixels.data(), width, height);
    return &impl_->raster_;
}

const ImageF32x4_RGBA* ArtifactGaussianSplatLayer::resolveLayerSourceOverride() const {
    return rasterize();
}

std::vector<ArtifactCore::InstanceData>
ArtifactGaussianSplatLayer::buildBillboardInstances(
    const QMatrix4x4& viewMatrix) const {
    std::vector<ArtifactCore::InstanceData> result;
    const auto& splats = impl_->cloud_.splats;
    if (splats.empty()) {
        return result;
    }

    const QMatrix4x4 global = getGlobalTransform4x4();
    const QMatrix4x4 inverseView = viewMatrix.inverted();
    const QVector3D rightRaw(inverseView.column(0));
    const QVector3D right = rightRaw.lengthSquared() > 1e-12f
        ? rightRaw.normalized()
        : QVector3D(1.0f, 0.0f, 0.0f);
    const QVector3D upRaw(inverseView.column(1));
    const QVector3D up = upRaw.lengthSquared() > 1e-12f
        ? upRaw.normalized()
        : QVector3D(0.0f, 1.0f, 0.0f);
    const float scaleFactor = pointScale();
    const float layerOpacity = opacity();

    struct Entry {
        const GaussianSplat* splat;
        QVector3D world;
        float depth;
    };
    const std::size_t stride = splats.size() > kMaxBillboardInstances
        ? (splats.size() + kMaxBillboardInstances - 1) / kMaxBillboardInstances
        : 1;
    std::vector<Entry> entries;
    entries.reserve((splats.size() + stride - 1) / stride);
    for (std::size_t i = 0; i < splats.size(); i += stride) {
        const GaussianSplat& splat = splats[i];
        const QVector3D world = global.map(
            QVector3D(splat.position[0], splat.position[1], splat.position[2]));
        const QVector4D viewPos = viewMatrix * QVector4D(world, 1.0f);
        entries.push_back({&splat, world, -viewPos.z()});
    }
    // Far first: painter's order for alpha blending.
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.depth > b.depth; });

    result.reserve(entries.size());
    for (const Entry& entry : entries) {
        const float half = std::max(
            0.0f, std::max(entry.splat->scale[0], entry.splat->scale[1]) *
                      scaleFactor * 3.0f);
        QMatrix4x4 matrix;
        matrix.setColumn(0, QVector4D(right * half, 0.0f));
        matrix.setColumn(1, QVector4D(up * half, 0.0f));
        matrix.setColumn(2, QVector4D(QVector3D::crossProduct(right, up) * half, 0.0f));
        matrix.setColumn(3, QVector4D(entry.world, 1.0f));

        ArtifactCore::InstanceData instance{};
        const float* data = matrix.constData();
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                const float value = data[col * 4 + row];
                instance.transform[row * 4 + col] = value;
                instance.previousTransform[row * 4 + col] = value;
            }
        }
        instance.color[0] = entry.splat->color[0];
        instance.color[1] = entry.splat->color[1];
        instance.color[2] = entry.splat->color[2];
        instance.color[3] = std::clamp(entry.splat->opacity * layerOpacity, 0.0f, 1.0f);
        instance.weight = 1.0f;
        result.push_back(instance);
    }
    return result;
}

void ArtifactGaussianSplatLayer::draw(ArtifactIRenderer* renderer) {
    if (!renderer) return;
    // GPU billboard path: camera-facing instanced quads through the
    // shared mesh instancing route. Falls back to the CPU raster
    // below when there is nothing to instance.
    if (!impl_->cloud_.splats.empty()) {
        auto instances = buildBillboardInstances(renderer->getViewMatrix());
        if (!instances.empty()) {
            if (!impl_->quadBuilt_) {
                ArtifactCore::Mesh& quad = impl_->quadMesh_;
                quad.setVertexCount(4);
                auto positions = quad.vertexAttributes().add<QVector3D>("position");
                auto normals = quad.vertexAttributes().add<QVector3D>("normal");
                auto uvs = quad.vertexAttributes().add<QVector2D>("uv");
                (*positions)[0] = QVector3D(-0.5f, -0.5f, 0.0f);
                (*positions)[1] = QVector3D(0.5f, -0.5f, 0.0f);
                (*positions)[2] = QVector3D(0.5f, 0.5f, 0.0f);
                (*positions)[3] = QVector3D(-0.5f, 0.5f, 0.0f);
                for (int i = 0; i < 4; ++i) {
                    (*normals)[i] = QVector3D(0.0f, 0.0f, 1.0f);
                }
                (*uvs)[0] = QVector2D(0.0f, 0.0f);
                (*uvs)[1] = QVector2D(1.0f, 0.0f);
                (*uvs)[2] = QVector2D(1.0f, 1.0f);
                (*uvs)[3] = QVector2D(0.0f, 1.0f);
                quad.addPolygon({0, 1, 2});
                quad.addPolygon({0, 2, 3});
                quad.updateBounds();
                impl_->quadMaterial_.setBaseColor(QColor(255, 255, 255));
                impl_->quadMaterial_.setEmissionColor(QColor(255, 255, 255));
                impl_->quadMaterial_.setEmissionStrength(1.0f);
                impl_->quadMaterial_.setMetallic(0.0f);
                impl_->quadMaterial_.setRoughness(1.0f);
                impl_->quadMaterial_.setOpacity(1.0f);
                impl_->quadBuilt_ = true;
            }
            renderer->drawMeshInstanced(
                QStringLiteral("gaussianSplatQuad"), impl_->quadMesh_,
                impl_->quadMaterial_, instances, 1.0f, 3);
            return;
        }
    }
    const auto* overrideImage = resolveLayerSourceOverride();
    if (!overrideImage) return;
    const auto size = sourceSize();
    const int width = std::clamp(size.width, 1, 16384);
    const int height = std::clamp(size.height, 1, 16384);
    const QMatrix4x4 baseTransform = getGlobalTransform4x4();
    drawWithClonerEffect(this, baseTransform,
        [renderer, width, height, overrideImage, this]
        (const QMatrix4x4& transform, float weight) {
            renderer->drawSpriteTransformed(
                0.0f, 0.0f, static_cast<float>(width),
                static_cast<float>(height), transform, *overrideImage,
                opacity() * weight);
        });
}

QImage ArtifactGaussianSplatLayer::toQImage() const {
    const auto* buffer = resolveLayerSourceOverride();
    return buffer ? buffer->toQImage() : QImage();
}

QImage ArtifactGaussianSplatLayer::getThumbnail(int width, int height) const {
    const QSize targetSize(std::clamp(width, 1, 16384),
                           std::clamp(height, 1, 16384));
    const QImage image = toQImage();
    if (image.isNull()) {
        return image;
    }
    return image.scaled(targetSize, Qt::KeepAspectRatio,
                        Qt::SmoothTransformation);
}

QJsonObject ArtifactGaussianSplatLayer::toJson() const {
    QJsonObject obj = ArtifactAbstract2DLayer::toJson();
    obj["type"] = static_cast<int>(LayerType::GaussianSplat);
    obj["gaussianSplatSourcePath"] = impl_->sourcePath_;
    obj["gaussianSplatPointScale"] = static_cast<double>(impl_->pointScale_);
    return obj;
}

void ArtifactGaussianSplatLayer::fromJsonProperties(const QJsonObject& obj) {
    ArtifactAbstract2DLayer::fromJsonProperties(obj);
    // Load the cloud first so pointScale evaluation does not depend on
    // property seeding order.
    setSourcePath(obj.value(QStringLiteral("gaussianSplatSourcePath")).toString());
    setPointScale(static_cast<float>(
        obj.value(QStringLiteral("gaussianSplatPointScale")).toDouble(1.0)));
}

std::vector<ArtifactCore::PropertyGroup>
ArtifactGaussianSplatLayer::getLayerPropertyGroups() const {
    auto groups = ArtifactAbstract2DLayer::getLayerPropertyGroups();
    ArtifactCore::PropertyGroup group(QStringLiteral("Gaussian Splat"));

    auto pathProperty = persistentLayerProperty(
        QStringLiteral("gaussianSplat.sourcePath"),
        ArtifactCore::PropertyType::String, sourcePath(), -120);
    pathProperty->setValue(sourcePath());
    pathProperty->setDisplayLabel(QStringLiteral("Source Path"));
    pathProperty->setTooltip(
        QStringLiteral("3D Gaussian splat .ply file"));
    group.addProperty(pathProperty);

    auto scaleProperty = persistentLayerProperty(
        QStringLiteral("gaussianSplat.pointScale"),
        ArtifactCore::PropertyType::Float, pointScale(), -119);
    scaleProperty->setValue(pointScale());
    scaleProperty->setHardRange(0.01, 100.0);
    scaleProperty->setDisplayLabel(QStringLiteral("Point Scale"));
    scaleProperty->setTooltip(
        QStringLiteral("Multiplier for splat radius in the CPU rasterizer"));
    scaleProperty->setAnimatable(true);
    group.addProperty(scaleProperty);

    groups.push_back(group);
    return groups;
}

bool ArtifactGaussianSplatLayer::setLayerPropertyValue(
    const QString& propertyPath, const QVariant& value) {
    const auto notifySplatPropertyChanged = [this]() {
        setDirty(LayerDirtyFlag::Effect);
        addDirtyReason(LayerDirtyReason::PropertyChanged);
        Q_EMIT changed();
    };
    if (propertyPath == QStringLiteral("gaussianSplat.sourcePath")) {
        setSourcePath(value.toString());
        notifySplatPropertyChanged();
        return true;
    }
    if (propertyPath == QStringLiteral("gaussianSplat.pointScale")) {
        setPointScale(value.toFloat());
        notifySplatPropertyChanged();
        return true;
    }
    return ArtifactAbstract2DLayer::setLayerPropertyValue(propertyPath, value);
}

} // namespace Artifact
